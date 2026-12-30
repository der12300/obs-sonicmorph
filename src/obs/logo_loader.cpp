/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#include "obs/logo_loader.hpp"
#include "plugin-support.h"

#include <obs-module.h>
#include <util/platform.h>

namespace sonicmorph {

AsyncLogoLoader::AsyncLogoLoader()
{
	worker_ = std::thread(&AsyncLogoLoader::worker_loop, this);
}

AsyncLogoLoader::~AsyncLogoLoader()
{
	shutdown();
}

void AsyncLogoLoader::request_load(const std::string &path, bool forceReload)
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (stopping_)
			return;
		if (!forceReload && path == lastRequestedPath_)
			return;

		lastRequestedPath_ = path;
		++requestGen_;

		if (path.empty()) {
			queuedPath_.clear();
			hasJob_ = false;
			if (pending_.pixels) {
				bfree(pending_.pixels);
				pending_.pixels = nullptr;
			}
			pending_.width = 0;
			pending_.height = 0;
			pending_.clearTexture = true;
			hasPendingGpu_.store(true, std::memory_order_release);
			return;
		}

		queuedPath_ = path;
		hasJob_ = true;
	}
	cv_.notify_one();
}

void AsyncLogoLoader::shutdown()
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (stopping_) {
			if (pending_.pixels) {
				bfree(pending_.pixels);
				pending_.pixels = nullptr;
			}
			return;
		}
		stopping_ = true;
		hasJob_ = false;
	}
	cv_.notify_all();

	if (worker_.joinable()) {
		worker_.join();
	}

	std::lock_guard<std::mutex> lock(mutex_);
	if (pending_.pixels) {
		bfree(pending_.pixels);
		pending_.pixels = nullptr;
	}
	hasPendingGpu_.store(false, std::memory_order_release);
}

void AsyncLogoLoader::worker_loop()
{
	for (;;) {
		std::string pathToLoad;
		uint64_t jobGen = 0;

		{
			std::unique_lock<std::mutex> lock(mutex_);
			cv_.wait(lock, [this]() { return stopping_ || hasJob_; });
			if (stopping_)
				break;

			pathToLoad = queuedPath_;
			jobGen = requestGen_;
			hasJob_ = false;
		}

		DecodedBuffer decoded{};
		if (!pathToLoad.empty() && os_file_exists(pathToLoad.c_str())) {
			enum gs_color_format fmt = GS_RGBA;
			uint32_t cx = 0;
			uint32_t cy = 0;
			enum gs_color_space space = GS_CS_SRGB;

			uint8_t *pixels = gs_create_texture_file_data3(
				pathToLoad.c_str(), GS_IMAGE_ALPHA_PREMULTIPLY_SRGB, &fmt, &cx, &cy, &space);

			if (pixels && cx > 0 && cy > 0) {
				decoded.pixels = pixels;
				decoded.format = fmt;
				decoded.width = cx;
				decoded.height = cy;
				decoded.space = space;
				decoded.clearTexture = false;
			} else {
				if (pixels)
					bfree(pixels);
				decoded.clearTexture = true;
				obs_log(LOG_WARNING, "AsyncLogoLoader: failed to decode image '%s'",
					pathToLoad.c_str());
			}
		} else {
			decoded.clearTexture = true;
			if (!pathToLoad.empty()) {
				obs_log(LOG_WARNING, "AsyncLogoLoader: image file does not exist '%s'",
					pathToLoad.c_str());
			}
		}

		std::lock_guard<std::mutex> lock(mutex_);
		if (stopping_ || jobGen != requestGen_) {
			// A newer request superseded this decode, or we are shutting down.
			if (decoded.pixels) {
				bfree(decoded.pixels);
			}
			continue;
		}

		if (pending_.pixels) {
			bfree(pending_.pixels);
			pending_.pixels = nullptr;
		}
		pending_ = decoded;
		hasPendingGpu_.store(true, std::memory_order_release);
	}
}

void AsyncLogoLoader::sync_gpu()
{
	if (!hasPendingGpu_.load(std::memory_order_acquire))
		return;

	DecodedBuffer next{};
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (!hasPendingGpu_.load(std::memory_order_relaxed))
			return;
		next = pending_;
		pending_ = DecodedBuffer{};
		hasPendingGpu_.store(false, std::memory_order_release);
	}

	if (texture_) {
		gs_texture_destroy(texture_);
		texture_ = nullptr;
	}
	width_ = 0;
	height_ = 0;
	colorSpace_ = GS_CS_SRGB;

	if (!next.clearTexture && next.pixels && next.width > 0 && next.height > 0) {
		const uint8_t *constData = next.pixels;
		texture_ = gs_texture_create(next.width, next.height, next.format, 1, &constData, 0);
		bfree(next.pixels);
		if (texture_) {
			width_ = next.width;
			height_ = next.height;
			colorSpace_ = next.space;
		} else {
			obs_log(LOG_WARNING, "AsyncLogoLoader: gs_texture_create failed (%ux%u)", next.width,
				next.height);
		}
	} else if (next.pixels) {
		bfree(next.pixels);
	}

	hasTexture_.store(texture_ != nullptr, std::memory_order_release);
}

void AsyncLogoLoader::destroy_gpu()
{
	if (texture_) {
		gs_texture_destroy(texture_);
		texture_ = nullptr;
	}
	width_ = 0;
	height_ = 0;
	hasTexture_.store(false, std::memory_order_release);
}

} // namespace sonicmorph
