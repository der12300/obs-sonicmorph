/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#pragma once

#include <graphics/graphics.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace sonicmorph {

// OBS 33+ ABI-safe asynchronous image loader using gs_create_texture_file_data3
// (avoids removed gs_image_file_t..gs_image_file4_t APIs and keeps all disk/FFmpeg
// decoding off the OBS graphics thread).
class AsyncLogoLoader {
public:
	AsyncLogoLoader();
	~AsyncLogoLoader();

	AsyncLogoLoader(const AsyncLogoLoader &) = delete;
	AsyncLogoLoader &operator=(const AsyncLogoLoader &) = delete;
	AsyncLogoLoader(AsyncLogoLoader &&) = delete;
	AsyncLogoLoader &operator=(AsyncLogoLoader &&) = delete;

	// Schedules async decode of path (or clears logo when path is empty).
	// Safe to call from any thread.
	void request_load(const std::string &path, bool forceReload = false);

	// Stops the worker thread and releases any unconsumed CPU pixel buffer.
	void shutdown();

	// Must be called ONLY inside OBS graphics context (e.g. video_render).
	void sync_gpu();

	// Must be called ONLY inside OBS graphics context (e.g. obs_enter_graphics in destroy).
	void destroy_gpu();

	// Graphics-thread accessors:
	gs_texture_t *texture() const { return texture_; }
	uint32_t width() const { return width_; }
	uint32_t height() const { return height_; }
	float aspect_ratio() const { return height_ > 0 ? static_cast<float>(width_) / static_cast<float>(height_) : 1.0f; }
	enum gs_color_space color_space() const { return colorSpace_; }

	// Thread-safe atomic status for telemetry / UI dock:
	bool has_texture() const { return hasTexture_.load(std::memory_order_acquire); }

private:
	struct DecodedBuffer {
		uint8_t *pixels = nullptr;
		enum gs_color_format format = GS_RGBA;
		uint32_t width = 0;
		uint32_t height = 0;
		enum gs_color_space space = GS_CS_SRGB;
		bool clearTexture = false;
	};

	void worker_loop();

	std::mutex mutex_;
	std::condition_variable cv_;
	std::thread worker_;
	bool stopping_ = false;

	std::string lastRequestedPath_;
	std::string queuedPath_;
	bool hasJob_ = false;
	uint64_t requestGen_ = 0;

	DecodedBuffer pending_{};
	std::atomic<bool> hasPendingGpu_{false};

	// Owned strictly by the OBS graphics thread:
	gs_texture_t *texture_ = nullptr;
	uint32_t width_ = 0;
	uint32_t height_ = 0;
	enum gs_color_space colorSpace_ = GS_CS_SRGB;
	std::atomic<bool> hasTexture_{false};
};

} // namespace sonicmorph
