/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace sonicmorph {

struct AudioFeatures {
	static constexpr size_t kSpectrumBands = 64;
	static constexpr size_t kTexWidth = 256;
	static constexpr size_t kTexHeight = 2;

	float subBass = 0.0f;          // ~20-90 Hz
	float bass = 0.0f;             // ~90-250 Hz
	float mid = 0.0f;              // ~250-2000 Hz
	float high = 0.0f;             // ~2000-16000 Hz
	float rms = 0.0f;              // smoothed RMS loudness
	float peak = 0.0f;             // smoothed peak energy
	float spectralCentroid = 0.5f; // normalized 0..1 brightness
	float beatPulse = 0.0f;        // decaying 0..1 onset pulse
	bool isBeatFrame = false;      // true on onset trigger frame

	std::array<float, kSpectrumBands> bands{};
	// Row 0 (0..255): interpolated spectrum [0..1+]; Row 1 (256..511): waveform [-1..1]
	std::array<float, kTexWidth * kTexHeight> gpuTextureData{};
};

struct DspParams {
	float sensitivity = 1.25f;
	float bassBoost = 1.35f;
	float smoothing = 0.65f;
};

class SonicDspEngine {
public:
	static constexpr size_t kFftSize = 1024;
	static constexpr size_t kHalfFft = kFftSize / 2;

	explicit SonicDspEngine(uint32_t sampleRate = 48000);

	void set_sample_rate(uint32_t sampleRate);
	uint32_t sample_rate() const { return sampleRate_; }
	void reset();

	// Feeds new mono float samples (e.g. drained from SpscRingBuffer) and advances DSP by dtSec.
	void process(const float *samples, size_t count, float dtSec, const DspParams &params);

	const AudioFeatures &features() const { return features_; }

private:
	void rebuild_tables();
	void run_fft();

	uint32_t sampleRate_ = 48000;
	std::array<float, kFftSize> timeRing_{};
	size_t timeWriteIdx_ = 0;

	std::array<float, kFftSize> window_{};
	std::array<size_t, kFftSize> bitRev_{};
	std::array<float, kFftSize> fftReal_{};
	std::array<float, kFftSize> fftImag_{};
	std::array<float, kHalfFft> prevMag_{};

	// Band bin bounds for 64 log-spaced bands
	std::array<size_t, AudioFeatures::kSpectrumBands + 1> bandEdges_{};

	// Adaptive spectral flux history for beat detection
	static constexpr size_t kFluxHistorySize = 48;
	std::array<float, kFluxHistorySize> fluxHistory_{};
	size_t fluxHistoryIdx_ = 0;
	float beatCooldownSec_ = 0.0f;

	AudioFeatures features_{};
};

} // namespace sonicmorph
