/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#include "core/dsp_engine.hpp"

#include <algorithm>
#include <cmath>

namespace sonicmorph {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr double kPiDouble = 3.14159265358979323846;

uint32_t sanitize_sample_rate(uint32_t sr)
{
	if (sr == 0u) {
		return 48000u;
	}
	return std::clamp(sr, 8000u, 384000u);
}

void update_spectrum_texture_row(AudioFeatures &features)
{
	constexpr size_t kWidth = AudioFeatures::kTexWidth;
	constexpr size_t kBands = AudioFeatures::kSpectrumBands;
	for (size_t x = 0; x < kWidth; ++x) {
		const float pos = (static_cast<float>(x) / static_cast<float>(kWidth - 1)) *
				  static_cast<float>(kBands - 1);
		const size_t i0 = static_cast<size_t>(pos);
		const size_t i1 = (std::min)(i0 + 1, kBands - 1);
		const float frac = pos - static_cast<float>(i0);
		features.gpuTextureData[x] =
			features.bands[i0] + (features.bands[i1] - features.bands[i0]) * frac;
	}
}

} // namespace

SonicDspEngine::SonicDspEngine(uint32_t sampleRate) : sampleRate_(sanitize_sample_rate(sampleRate))
{
	rebuild_tables();
	reset();
}

void SonicDspEngine::set_sample_rate(uint32_t sampleRate)
{
	const uint32_t sanitized = sanitize_sample_rate(sampleRate);
	if (sanitized != sampleRate_) {
		sampleRate_ = sanitized;
		rebuild_tables();
	}
}

void SonicDspEngine::reset()
{
	timeRing_.fill(0.0f);
	timeWriteIdx_ = 0;
	fftReal_.fill(0.0f);
	fftImag_.fill(0.0f);
	prevMag_.fill(0.0f);
	fluxHistory_.fill(0.0f);
	fluxHistoryIdx_ = 0;
	beatCooldownSec_ = 0.0f;
	features_ = AudioFeatures{};
}

void SonicDspEngine::rebuild_tables()
{
	// Precompute Hann window
	const float denom = static_cast<float>(kFftSize - 1);
	for (size_t i = 0; i < kFftSize; ++i) {
		window_[i] = 0.5f * (1.0f - std::cos(2.0f * kPi * static_cast<float>(i) / denom));
	}

	// Precompute bit-reversal table for iterative radix-2 Cooley-Tukey FFT
	size_t bits = 0;
	for (size_t n = kFftSize; n > 1; n >>= 1) {
		++bits;
	}
	for (size_t i = 0; i < kFftSize; ++i) {
		size_t x = i;
		size_t rev = 0;
		for (size_t b = 0; b < bits; ++b) {
			rev = (rev << 1) | (x & 1u);
			x >>= 1;
		}
		bitRev_[i] = rev;
	}

	// Precompute 64 log-spaced band bin boundaries from 20 Hz to min(16000 Hz, sr / 2)
	const double sr = static_cast<double>(sampleRate_);
	const double fMin = 20.0;
	const double fMax = (std::max)(fMin + 10.0, (std::min)(16000.0, sr * 0.5));
	const double binHz = sr / static_cast<double>(kFftSize);
	const double ratio = fMax / fMin;

	for (size_t b = 0; b <= AudioFeatures::kSpectrumBands; ++b) {
		const double t = static_cast<double>(b) / static_cast<double>(AudioFeatures::kSpectrumBands);
		const double freq = fMin * std::pow(ratio, t);
		const size_t rawBin = static_cast<size_t>(std::floor(freq / binHz));
		if (b < AudioFeatures::kSpectrumBands) {
			bandEdges_[b] = std::clamp<size_t>(rawBin, 1u, kHalfFft - 1u);
		} else {
			bandEdges_[b] = std::clamp<size_t>(rawBin + 1u, 2u, kHalfFft);
		}
	}
}

void SonicDspEngine::run_fft()
{
	// Copy chronological Hann-windowed samples directly into bit-reversed order
	constexpr size_t kMask = kFftSize - 1;
	for (size_t i = 0; i < kFftSize; ++i) {
		const size_t srcIdx = (timeWriteIdx_ + i) & kMask;
		const size_t rev = bitRev_[i];
		fftReal_[rev] = timeRing_[srcIdx] * window_[i];
		fftImag_[rev] = 0.0f;
	}

	// Iterative radix-2 decimation-in-time Cooley-Tukey butterflies
	for (size_t len = 2; len <= kFftSize; len <<= 1) {
		const double ang = -2.0 * kPiDouble / static_cast<double>(len);
		const double wLenRe = std::cos(ang);
		const double wLenIm = std::sin(ang);
		const size_t halfLen = len >> 1;

		for (size_t i = 0; i < kFftSize; i += len) {
			double wRe = 1.0;
			double wIm = 0.0;
			for (size_t j = 0; j < halfLen; ++j) {
				const size_t uIdx = i + j;
				const size_t vIdx = uIdx + halfLen;

				const float twRe = static_cast<float>(wRe);
				const float twIm = static_cast<float>(wIm);

				const float uRe = fftReal_[uIdx];
				const float uIm = fftImag_[uIdx];
				const float vRe = fftReal_[vIdx] * twRe - fftImag_[vIdx] * twIm;
				const float vIm = fftReal_[vIdx] * twIm + fftImag_[vIdx] * twRe;

				fftReal_[uIdx] = uRe + vRe;
				fftImag_[uIdx] = uIm + vIm;
				fftReal_[vIdx] = uRe - vRe;
				fftImag_[vIdx] = uIm - vIm;

				const double nextWRe = wRe * wLenRe - wIm * wLenIm;
				const double nextWIm = wRe * wLenIm + wIm * wLenRe;
				wRe = nextWRe;
				wIm = nextWIm;
			}
		}
	}
}

void SonicDspEngine::process(const float *samples, size_t count, float dtSec, const DspParams &params)
{
	const float dt = std::clamp(dtSec, 0.0001f, 0.25f);
	const float sensitivity = std::clamp(params.sensitivity, 0.1f, 5.0f);
	const float bassBoost = std::clamp(params.bassBoost, 0.25f, 3.0f);
	const float smoothing = std::clamp(params.smoothing, 0.0f, 0.98f);

	features_.isBeatFrame = false;
	beatCooldownSec_ = (std::max)(0.0f, beatCooldownSec_ - dt);

	// Frame-rate independent asymmetric attack (fast) / release (smooth) coefficients
	const float tauAttack = 0.012f;
	const float tauRelease = 0.025f + smoothing * smoothing * 0.40f;
	const float alphaAttack = 1.0f - std::exp(-dt / tauAttack);
	const float alphaRelease = 1.0f - std::exp(-dt / tauRelease);

	auto smoothEnv = [alphaAttack, alphaRelease](float current, float target) -> float {
		const float alpha = (target > current) ? alphaAttack : alphaRelease;
		const float next = current + (target - current) * alpha;
		return (next < 1e-5f) ? 0.0f : next;
	};

	// Exponential beatPulse decay
	features_.beatPulse *= std::exp(-dt / 0.14f);
	if (features_.beatPulse < 1e-4f) {
		features_.beatPulse = 0.0f;
	}

	// Graceful decay when audio pauses or no new samples arrive
	if (samples == nullptr || count == 0) {
		features_.subBass = smoothEnv(features_.subBass, 0.0f);
		features_.bass = smoothEnv(features_.bass, 0.0f);
		features_.mid = smoothEnv(features_.mid, 0.0f);
		features_.high = smoothEnv(features_.high, 0.0f);
		features_.rms = smoothEnv(features_.rms, 0.0f);
		features_.peak = smoothEnv(features_.peak, 0.0f);
		features_.spectralCentroid += (0.5f - features_.spectralCentroid) * alphaRelease;

		for (size_t b = 0; b < AudioFeatures::kSpectrumBands; ++b) {
			features_.bands[b] = smoothEnv(features_.bands[b], 0.0f);
		}

		const float magDecay = std::exp(-dt / 0.10f);
		for (size_t k = 0; k < kHalfFft; ++k) {
			prevMag_[k] *= magDecay;
		}

		update_spectrum_texture_row(features_);

		const float waveDecay = std::exp(-dt / 0.08f);
		for (size_t x = 0; x < AudioFeatures::kTexWidth; ++x) {
			float &w = features_.gpuTextureData[AudioFeatures::kTexWidth + x];
			w *= waveDecay;
			if (std::fabs(w) < 1e-4f) {
				w = 0.0f;
			}
		}
		return;
	}

	// Ingest new mono samples into time-domain ring buffer and measure block RMS/peak
	constexpr size_t kMask = kFftSize - 1;
	double sumSq = 0.0;
	float rawPeak = 0.0f;
	for (size_t i = 0; i < count; ++i) {
		float s = samples[i];
		if (!std::isfinite(s)) {
			s = 0.0f;
		}
		s = std::clamp(s, -4.0f, 4.0f);
		timeRing_[timeWriteIdx_] = s;
		timeWriteIdx_ = (timeWriteIdx_ + 1) & kMask;

		const float absS = std::fabs(s);
		if (absS > rawPeak) {
			rawPeak = absS;
		}
		sumSq += static_cast<double>(s) * static_cast<double>(s);
	}
	const float rawRms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(count)));

	// Run FFT and compute coherent-gain-normalized magnitudes
	run_fft();

	std::array<float, kHalfFft> mag{};
	constexpr float kFftNorm = 1.0f / (static_cast<float>(kFftSize) * 0.25f);
	mag[0] = 0.0f;
	for (size_t k = 1; k < kHalfFft; ++k) {
		const float re = fftReal_[k];
		const float im = fftImag_[k];
		mag[k] = std::sqrt(re * re + im * im) * kFftNorm;
	}

	const float sr = static_cast<float>(sampleRate_);
	const float binHz = sr / static_cast<float>(kFftSize);
	const float fMin = 20.0f;
	const float fMax = (std::max)(fMin + 10.0f, (std::min)(16000.0f, sr * 0.5f));
	const float logRatio = std::log(fMax / fMin);

	// Frequency band summaries using exact fractional FFT bin-interval overlap
	// (Parseval-balanced energy so single tones & broadband music scale cleanly across sample rates)
	float subSumSq = 0.0f;
	float bassSumSq = 0.0f;
	float midSumSq = 0.0f;
	float highSumSq = 0.0f;
	float subBinWeight = 0.0f;
	float bassBinWeight = 0.0f;
	float midBinWeight = 0.0f;
	float highBinWeight = 0.0f;

	double weightedFreqSum = 0.0;
	double magSum = 0.0;

	auto binOverlap = [binHz](float binLo, float binHi, float rLo, float rHi) -> float {
		const float lo = (std::max)(binLo, rLo);
		const float hi = (std::min)(binHi, rHi);
		return (hi > lo) ? ((hi - lo) / binHz) : 0.0f;
	};

	const float halfBin = 0.5f * binHz;
	for (size_t k = 1; k < kHalfFft; ++k) {
		const float freq = static_cast<float>(k) * binHz;
		const float binLo = freq - halfBin;
		const float binHi = freq + halfBin;
		if (binLo > fMax) {
			break;
		}
		const float m = mag[k];
		const float m2 = m * m;

		const float wSub = binOverlap(binLo, binHi, 20.0f, 90.0f);
		if (wSub > 0.0f) {
			subSumSq += m2 * wSub;
			subBinWeight += wSub;
		}
		const float wBass = binOverlap(binLo, binHi, 90.0f, 250.0f);
		if (wBass > 0.0f) {
			bassSumSq += m2 * wBass;
			bassBinWeight += wBass;
		}
		const float wMid = binOverlap(binLo, binHi, 250.0f, 2000.0f);
		if (wMid > 0.0f) {
			midSumSq += m2 * wMid;
			midBinWeight += wMid;
		}
		const float wHigh = binOverlap(binLo, binHi, 2000.0f, fMax);
		if (wHigh > 0.0f) {
			highSumSq += m2 * wHigh;
			highBinWeight += wHigh;
		}

		if (freq >= 20.0f && freq <= fMax) {
			weightedFreqSum += static_cast<double>(freq) * static_cast<double>(m);
			magSum += static_cast<double>(m);
		}
	}

	auto computeRangeEnergy = [](float bandEnergySq, float effectiveBins) -> float {
		if (effectiveBins <= 0.0f) {
			return 0.0f;
		}
		// Hann window spreads a pure tone across ~3 bins with sum(mag^2) ~= 1.5 * A^2.
		const float normDiv = std::clamp(effectiveBins, 1.0f, 1.5f);
		return std::sqrt(bandEnergySq / normDiv);
	};

	const float rawSub = computeRangeEnergy(subSumSq, subBinWeight);
	const float rawBass = computeRangeEnergy(bassSumSq, bassBinWeight);
	const float rawMid = computeRangeEnergy(midSumSq, midBinWeight);
	const float rawHigh = computeRangeEnergy(highSumSq, highBinWeight);

	const float bassTilt = 0.5f * (1.0f + bassBoost);
	features_.subBass =
		smoothEnv(features_.subBass, std::clamp(rawSub * sensitivity * bassBoost, 0.0f, 2.0f));
	features_.bass =
		smoothEnv(features_.bass, std::clamp(rawBass * sensitivity * bassTilt, 0.0f, 2.0f));
	features_.mid = smoothEnv(features_.mid, std::clamp(rawMid * sensitivity, 0.0f, 2.0f));
	features_.high = smoothEnv(features_.high, std::clamp(rawHigh * sensitivity, 0.0f, 2.0f));
	features_.rms = smoothEnv(features_.rms, std::clamp(rawRms * sensitivity, 0.0f, 2.0f));
	features_.peak = smoothEnv(features_.peak, std::clamp(rawPeak * sensitivity, 0.0f, 2.0f));

	// Perceptual log-frequency spectral centroid normalized to [0..1]
	float targetCentroid = 0.5f;
	if (magSum > 1e-5) {
		const float centroidHz =
			std::clamp(static_cast<float>(weightedFreqSum / magSum), fMin, fMax);
		targetCentroid = std::clamp(std::log(centroidHz / fMin) / logRatio, 0.0f, 1.0f);
	}
	features_.spectralCentroid += (targetCentroid - features_.spectralCentroid) *
				      (1.0f - std::exp(-dt / 0.08f));

	// 64 log-spaced spectrum bands with fractional interpolation for narrow low bands
	for (size_t b = 0; b < AudioFeatures::kSpectrumBands; ++b) {
		const size_t lo = bandEdges_[b];
		const size_t hi = bandEdges_[b + 1];
		float rawBand = 0.0f;

		if (hi <= lo + 1) {
			const double tCenter =
				(static_cast<double>(b) + 0.5) / static_cast<double>(AudioFeatures::kSpectrumBands);
			const double fCenter =
				static_cast<double>(fMin) *
				std::pow(static_cast<double>(fMax) / static_cast<double>(fMin), tCenter);
			const double exactBin = std::clamp(
				fCenter / static_cast<double>(binHz), 1.0, static_cast<double>(kHalfFft - 1));
			const size_t k0 = static_cast<size_t>(exactBin);
			const size_t k1 = (std::min)(k0 + 1, kHalfFft - 1);
			const float frac = static_cast<float>(exactBin - static_cast<double>(k0));
			rawBand = mag[k0] + (mag[k1] - mag[k0]) * frac;
		} else {
			float bandSq = 0.0f;
			for (size_t k = lo; k < hi && k < kHalfFft; ++k) {
				bandSq += mag[k] * mag[k];
			}
			rawBand = std::sqrt(bandSq / 1.5f);
		}

		float lowBoost = 1.0f;
		if (b < 24) {
			const float t = 1.0f - static_cast<float>(b) / 24.0f;
			lowBoost = 1.0f + (bassBoost - 1.0f) * t;
		}
		const float targetBand = std::clamp(rawBand * sensitivity * lowBoost, 0.0f, 2.0f);
		features_.bands[b] = smoothEnv(features_.bands[b], targetBand);
	}

	// Positive spectral-flux onset/beat detector with adaptive mean + stdDev threshold
	float flux = 0.0f;
	for (size_t k = 1; k < kHalfFft; ++k) {
		const float diff = mag[k] - prevMag_[k];
		if (diff > 0.0f) {
			const float freq = static_cast<float>(k) * binHz;
			const float w = (freq < 250.0f) ? 2.5f : ((freq < 2000.0f) ? 1.2f : 0.6f);
			flux += diff * w;
		}
		prevMag_[k] = mag[k];
	}

	double fluxMean = 0.0;
	for (float v : fluxHistory_) {
		fluxMean += static_cast<double>(v);
	}
	fluxMean /= static_cast<double>(kFluxHistorySize);

	double fluxVar = 0.0;
	for (float v : fluxHistory_) {
		const double d = static_cast<double>(v) - fluxMean;
		fluxVar += d * d;
	}
	const double fluxStdDev = std::sqrt(fluxVar / static_cast<double>(kFluxHistorySize));

	const float minFluxFloor = 0.15f / (std::max)(0.5f, sensitivity);
	const float adaptiveThreshold =
		(std::max)(minFluxFloor, static_cast<float>(fluxMean + 1.45 * fluxStdDev + 0.05));

	if (flux > adaptiveThreshold && rawRms > 0.01f && beatCooldownSec_ <= 0.0f) {
		features_.isBeatFrame = true;
		features_.beatPulse = 1.0f;
		beatCooldownSec_ = 0.14f;
	}

	fluxHistory_[fluxHistoryIdx_] = flux;
	fluxHistoryIdx_ = (fluxHistoryIdx_ + 1) % kFluxHistorySize;

	// Populate GPU audio texture:
	// Row 0 (0..255): linearly interpolated 64-band spectrum
	// Row 1 (256..511): latest 256 waveform samples normalized [-1, 1]
	update_spectrum_texture_row(features_);

	const size_t waveStart = (timeWriteIdx_ + kFftSize - AudioFeatures::kTexWidth) & kMask;
	for (size_t x = 0; x < AudioFeatures::kTexWidth; ++x) {
		const size_t idx = (waveStart + x) & kMask;
		features_.gpuTextureData[AudioFeatures::kTexWidth + x] =
			std::clamp(timeRing_[idx], -1.0f, 1.0f);
	}
}

} // namespace sonicmorph
