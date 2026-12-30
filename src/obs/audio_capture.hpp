/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#pragma once

#include "core/spsc_ring_buffer.hpp"

#include <obs-module.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>

namespace sonicmorph {

class AudioCapture {
public:
	static constexpr size_t kRingCapacity = 4096;

	AudioCapture();
	~AudioCapture();

	AudioCapture(const AudioCapture &) = delete;
	AudioCapture &operator=(const AudioCapture &) = delete;
	AudioCapture(AudioCapture &&) = delete;
	AudioCapture &operator=(AudioCapture &&) = delete;

	// Binds to OBS Master Mix (when sourceUuid is empty) or a specific OBS audio source UUID.
	void configure(const std::string &sourceUuid, int mixTrack, bool followVolume);

	// Safely detaches any active audio callback and signal handlers.
	void detach();

	// Called from video_tick to retry binding if a named audio source was not yet created.
	void poll_reconnect(float dtSec);

	// Drains mono float samples from the lock-free ring buffer (called on video thread).
	size_t drain(float *dst, size_t maxSamples);

	uint32_t sample_rate() const { return sampleRate_.load(std::memory_order_relaxed); }

private:
	void attach_locked_target();
	void downmix_and_push(const struct audio_data *audioData, float gain);

	static void on_master_mix_audio(void *param, size_t mixIdx, struct audio_data *audioData);
	static void on_source_audio(void *param, obs_source_t *source, const struct audio_data *audioData, bool muted);
	static void on_source_removed(void *param, calldata_t *cd);

	mutable std::mutex attachMutex_;
	std::string targetUuid_;
	int targetMixTrack_ = 0;

	bool attachedToMaster_ = false;
	size_t connectedMixTrack_ = 0;

	bool attachedToSource_ = false;
	bool needsSourceReconnect_ = false;
	float reconnectTimerSec_ = 0.0f;
	obs_weak_source_t *weakSource_ = nullptr;

	std::atomic<bool> followVolume_{true};
	std::atomic<uint32_t> sampleRate_{48000};
	std::atomic<uint32_t> channels_{2};

	SpscRingBuffer<kRingCapacity> ring_;
};

} // namespace sonicmorph
