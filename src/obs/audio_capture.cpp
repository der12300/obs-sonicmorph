/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#include "obs/audio_capture.hpp"
#include "plugin-support.h"

#include <callback/calldata.h>
#include <callback/signal.h>
#include <media-io/audio-io.h>

#include <algorithm>
#include <cmath>

namespace sonicmorph {

AudioCapture::AudioCapture()
{
	audio_t *audio = obs_get_audio();
	if (audio) {
		const uint32_t sr = audio_output_get_sample_rate(audio);
		const size_t ch = audio_output_get_channels(audio);
		if (sr > 0)
			sampleRate_.store(sr, std::memory_order_relaxed);
		if (ch > 0)
			channels_.store(static_cast<uint32_t>(ch), std::memory_order_relaxed);
	}
}

AudioCapture::~AudioCapture()
{
	detach();
}

void AudioCapture::configure(const std::string &sourceUuid, int mixTrack, bool followVolume)
{
	const int clampedTrack = std::clamp(mixTrack, 0, 5);
	followVolume_.store(followVolume, std::memory_order_relaxed);

	bool sameConfig = false;
	{
		std::lock_guard<std::mutex> lock(attachMutex_);
		const bool alreadyActive = sourceUuid.empty() ? attachedToMaster_ : attachedToSource_;
		if (targetUuid_ == sourceUuid && targetMixTrack_ == clampedTrack && alreadyActive) {
			sameConfig = true;
		}
	}

	if (sameConfig)
		return;

	detach();

	{
		std::lock_guard<std::mutex> lock(attachMutex_);
		targetUuid_ = sourceUuid;
		targetMixTrack_ = clampedTrack;
		reconnectTimerSec_ = 0.0f;
	}

	attach_locked_target();
}

void AudioCapture::attach_locked_target()
{
	std::string uuidCopy;
	int mixTrackCopy = 0;
	{
		std::lock_guard<std::mutex> lock(attachMutex_);
		uuidCopy = targetUuid_;
		mixTrackCopy = targetMixTrack_;
	}

	audio_t *audio = obs_get_audio();
	if (audio) {
		const uint32_t sr = audio_output_get_sample_rate(audio);
		const size_t ch = audio_output_get_channels(audio);
		if (sr > 0)
			sampleRate_.store(sr, std::memory_order_relaxed);
		if (ch > 0)
			channels_.store(static_cast<uint32_t>(ch), std::memory_order_relaxed);
	}

	if (uuidCopy.empty()) {
		if (!audio)
			return;

		const size_t trackIdx = static_cast<size_t>(std::clamp(mixTrackCopy, 0, 5));
		if (audio_output_connect(audio, trackIdx, nullptr, &AudioCapture::on_master_mix_audio, this)) {
			std::lock_guard<std::mutex> lock(attachMutex_);
			attachedToMaster_ = true;
			connectedMixTrack_ = trackIdx;
			needsSourceReconnect_ = false;
		} else {
			obs_log(LOG_WARNING, "AudioCapture: failed to connect to OBS master mix track %zu",
				trackIdx + 1);
		}
		return;
	}

	obs_source_t *src = obs_get_source_by_uuid(uuidCopy.c_str());
	if (!src) {
		std::lock_guard<std::mutex> lock(attachMutex_);
		needsSourceReconnect_ = true;
		return;
	}

	const uint32_t flags = obs_source_get_output_flags(src);
	if ((flags & OBS_SOURCE_AUDIO) == 0) {
		obs_log(LOG_WARNING, "AudioCapture: source '%s' does not expose audio output",
			obs_source_get_name(src));
		obs_source_release(src);
		std::lock_guard<std::mutex> lock(attachMutex_);
		needsSourceReconnect_ = false;
		return;
	}

	obs_weak_source_t *weak = obs_source_get_weak_source(src);
	{
		std::lock_guard<std::mutex> lock(attachMutex_);
		weakSource_ = weak;
		attachedToSource_ = true;
		needsSourceReconnect_ = false;
	}

	signal_handler_t *sh = obs_source_get_signal_handler(src);
	if (sh) {
		signal_handler_connect(sh, "destroy", &AudioCapture::on_source_removed, this);
		signal_handler_connect(sh, "remove", &AudioCapture::on_source_removed, this);
	}

	obs_source_add_audio_capture_callback(src, &AudioCapture::on_source_audio, this);
	obs_source_release(src);
}

void AudioCapture::detach()
{
	bool wasMaster = false;
	size_t oldTrack = 0;
	obs_weak_source_t *weakToRelease = nullptr;

	{
		std::lock_guard<std::mutex> lock(attachMutex_);
		wasMaster = attachedToMaster_;
		oldTrack = connectedMixTrack_;
		attachedToMaster_ = false;

		weakToRelease = weakSource_;
		weakSource_ = nullptr;
		attachedToSource_ = false;
		needsSourceReconnect_ = false;
	}

	if (wasMaster) {
		audio_t *audio = obs_get_audio();
		if (audio) {
			audio_output_disconnect(audio, oldTrack, &AudioCapture::on_master_mix_audio, this);
		}
	}

	if (weakToRelease) {
		obs_source_t *src = obs_weak_source_get_source(weakToRelease);
		if (src) {
			signal_handler_t *sh = obs_source_get_signal_handler(src);
			if (sh) {
				signal_handler_disconnect(sh, "destroy", &AudioCapture::on_source_removed, this);
				signal_handler_disconnect(sh, "remove", &AudioCapture::on_source_removed, this);
			}
			obs_source_remove_audio_capture_callback(src, &AudioCapture::on_source_audio, this);
			obs_source_release(src);
		}
		obs_weak_source_release(weakToRelease);
	}

	ring_.clear();
}

void AudioCapture::poll_reconnect(float dtSec)
{
	bool shouldRetry = false;
	{
		std::lock_guard<std::mutex> lock(attachMutex_);
		if (!needsSourceReconnect_ || targetUuid_.empty())
			return;
		reconnectTimerSec_ += dtSec;
		if (reconnectTimerSec_ >= 1.0f) {
			reconnectTimerSec_ = 0.0f;
			shouldRetry = true;
		}
	}

	if (shouldRetry) {
		attach_locked_target();
	}
}

size_t AudioCapture::drain(float *dst, size_t maxSamples)
{
	if (!dst || maxSamples == 0)
		return 0;
	return ring_.pop(dst, maxSamples);
}

void AudioCapture::downmix_and_push(const struct audio_data *audioData, float gain)
{
	if (!audioData || audioData->frames == 0)
		return;

	const size_t configuredChannels = static_cast<size_t>(channels_.load(std::memory_order_relaxed));
	const size_t maxPlanes =
		(std::min)(static_cast<size_t>(MAX_AV_PLANES), configuredChannels > 0 ? configuredChannels : 2u);

	const float *planes[MAX_AV_PLANES] = {};
	size_t validPlanes = 0;
	for (size_t ch = 0; ch < maxPlanes; ++ch) {
		if (audioData->data[ch] != nullptr) {
			planes[validPlanes++] = reinterpret_cast<const float *>(audioData->data[ch]);
		}
	}

	if (validPlanes == 0)
		return;

	const float scale = gain / static_cast<float>(validPlanes);
	float monoBuf[1024];

	const size_t totalFrames = static_cast<size_t>(audioData->frames);
	size_t offset = 0;
	while (offset < totalFrames) {
		const size_t chunk = (std::min)(sizeof(monoBuf) / sizeof(monoBuf[0]), totalFrames - offset);
		for (size_t i = 0; i < chunk; ++i) {
			float sum = 0.0f;
			for (size_t p = 0; p < validPlanes; ++p) {
				sum += planes[p][offset + i];
			}
			const float sample = sum * scale;
			monoBuf[i] = std::isfinite(sample) ? sample : 0.0f;
		}
		ring_.push(monoBuf, chunk);
		offset += chunk;
	}
}

void AudioCapture::on_master_mix_audio(void *param, size_t mixIdx, struct audio_data *audioData)
{
	UNUSED_PARAMETER(mixIdx);
	auto *self = static_cast<AudioCapture *>(param);
	if (!self || !audioData)
		return;

	self->downmix_and_push(audioData, 1.0f);
}

void AudioCapture::on_source_audio(void *param, obs_source_t *source, const struct audio_data *audioData, bool muted)
{
	auto *self = static_cast<AudioCapture *>(param);
	if (!self || !audioData)
		return;

	const bool followVol = self->followVolume_.load(std::memory_order_relaxed);
	if (muted && followVol)
		return;

	float gain = 1.0f;
	if (followVol && source) {
		gain = obs_source_get_volume(source);
		if (!std::isfinite(gain) || gain <= 0.0f)
			return;
	}

	self->downmix_and_push(audioData, gain);
}

void AudioCapture::on_source_removed(void *param, calldata_t *cd)
{
	auto *self = static_cast<AudioCapture *>(param);
	if (!self)
		return;

	obs_weak_source_t *weakToRelease = nullptr;
	{
		std::lock_guard<std::mutex> lock(self->attachMutex_);
		weakToRelease = self->weakSource_;
		self->weakSource_ = nullptr;
		self->attachedToSource_ = false;
		self->needsSourceReconnect_ = !self->targetUuid_.empty();
	}

	auto *src = static_cast<obs_source_t *>(calldata_ptr(cd, "source"));
	if (src) {
		signal_handler_t *sh = obs_source_get_signal_handler(src);
		if (sh) {
			signal_handler_disconnect(sh, "destroy", &AudioCapture::on_source_removed, self);
			signal_handler_disconnect(sh, "remove", &AudioCapture::on_source_removed, self);
		}
		obs_source_remove_audio_capture_callback(src, &AudioCapture::on_source_audio, self);
	}

	if (weakToRelease) {
		obs_weak_source_release(weakToRelease);
	}
}

} // namespace sonicmorph
