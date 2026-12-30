/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#include "core/dsp_engine.hpp"
#include "core/morph_director.hpp"
#include "core/settings_model.hpp"
#include "core/spsc_ring_buffer.hpp"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;

int g_failures = 0;
int g_checks = 0;

void check_impl(bool cond, const char *expr, const char *file, int line)
{
	++g_checks;
	if (!cond) {
		++g_failures;
		std::cerr << "  [FAIL] " << file << ":" << line << " -> " << expr << "\n";
	}
}

#define CHECK(expr) check_impl(static_cast<bool>(expr), #expr, __FILE__, __LINE__)

bool near_f(float a, float b, float eps = 1e-3f)
{
	return std::fabs(a - b) <= eps;
}

std::vector<float> make_sine(float freqHz, float sampleRate, size_t count, float amp = 0.8f,
			     size_t phaseOffsetSamples = 0)
{
	std::vector<float> buf(count, 0.0f);
	for (size_t i = 0; i < count; ++i) {
		const float t = static_cast<float>(i + phaseOffsetSamples) / sampleRate;
		buf[i] = amp * std::sin(kTwoPi * freqHz * t);
	}
	return buf;
}

void test_spsc_basic_wrap_and_overflow()
{
	std::cout << "[TEST] SpscRingBuffer basic, wraparound, overflow, clear\n";
	sonicmorph::SpscRingBuffer<16> rb;
	CHECK(rb.capacity() == 16);
	CHECK(rb.available() == 0);

	// Null / zero edge cases
	float dummy[4] = {1.0f, 2.0f, 3.0f, 4.0f};
	CHECK(rb.push(nullptr, 4) == 0);
	CHECK(rb.push(dummy, 0) == 0);
	CHECK(rb.pop(nullptr, 4) == 0);
	CHECK(rb.pop(dummy, 0) == 0);

	// Basic push & pop
	float in1[10];
	for (size_t i = 0; i < 10; ++i) {
		in1[i] = static_cast<float>(i + 1);
	}
	CHECK(rb.push(in1, 10) == 10);
	CHECK(rb.available() == 10);

	float out1[6]{};
	CHECK(rb.pop(out1, 6) == 6);
	CHECK(rb.available() == 4);
	for (size_t i = 0; i < 6; ++i) {
		CHECK(near_f(out1[i], static_cast<float>(i + 1), 1e-6f));
	}

	// Push across wrap boundary + test overflow drop safety
	float in2[20];
	for (size_t i = 0; i < 20; ++i) {
		in2[i] = static_cast<float>(100 + i);
	}
	// 4 elements already present -> free space is 12 -> excess 8 dropped safely
	CHECK(rb.push(in2, 20) == 12);
	CHECK(rb.available() == 16);
	CHECK(rb.push(in2, 4) == 0); // Full -> drops without blocking

	float out2[16]{};
	CHECK(rb.pop(out2, 16) == 16);
	CHECK(rb.available() == 0);
	// First 4 should be 7,8,9,10
	for (size_t i = 0; i < 4; ++i) {
		CHECK(near_f(out2[i], static_cast<float>(7 + i), 1e-6f));
	}
	// Next 12 should be 100..111
	for (size_t i = 0; i < 12; ++i) {
		CHECK(near_f(out2[4 + i], static_cast<float>(100 + i), 1e-6f));
	}

	// Multiple wraparound cycles + clear()
	for (int cycle = 0; cycle < 8; ++cycle) {
		float chunk[7];
		for (size_t i = 0; i < 7; ++i) {
			chunk[i] = static_cast<float>(cycle * 10 + static_cast<int>(i));
		}
		CHECK(rb.push(chunk, 7) == 7);
		float readBack[7]{};
		CHECK(rb.pop(readBack, 7) == 7);
		for (size_t i = 0; i < 7; ++i) {
			CHECK(near_f(readBack[i], chunk[i], 1e-6f));
		}
	}

	CHECK(rb.push(dummy, 4) == 4);
	CHECK(rb.available() == 4);
	rb.clear();
	CHECK(rb.available() == 0);
	CHECK(rb.pop(out1, 4) == 0);
}

void test_spsc_multithread_stress()
{
	std::cout << "[TEST] SpscRingBuffer 2-thread producer/consumer stress\n";
	sonicmorph::SpscRingBuffer<4096> rb;
	constexpr uint32_t kTotalSamples = 200000u;

	// Test 1: Lossless ordered streaming across producer/consumer threads
	std::atomic<bool> producerDone{false};
	std::thread producer([&]() {
		uint32_t sent = 0;
		float batch[137];
		while (sent < kTotalSamples) {
			const uint32_t remain = kTotalSamples - sent;
			const size_t n = static_cast<size_t>((std::min)(remain, 137u));
			for (size_t i = 0; i < n; ++i) {
				batch[i] = static_cast<float>(sent + static_cast<uint32_t>(i));
			}
			size_t offset = 0;
			while (offset < n) {
				const size_t written = rb.push(batch + offset, n - offset);
				if (written == 0) {
					std::this_thread::yield();
				} else {
					offset += written;
				}
			}
			sent += static_cast<uint32_t>(n);
		}
		producerDone.store(true, std::memory_order_release);
	});

	uint32_t received = 0;
	bool orderOk = true;
	float out[211];
	while (received < kTotalSamples) {
		const size_t got = rb.pop(out, 211);
		if (got == 0) {
			if (producerDone.load(std::memory_order_acquire) && rb.available() == 0) {
				break;
			}
			std::this_thread::yield();
			continue;
		}
		for (size_t i = 0; i < got; ++i) {
			const uint32_t expected = received + static_cast<uint32_t>(i);
			if (static_cast<uint32_t>(out[i]) != expected) {
				orderOk = false;
			}
		}
		received += static_cast<uint32_t>(got);
	}

	producer.join();
	CHECK(received == kTotalSamples);
	CHECK(orderOk);
	CHECK(rb.available() == 0);

	// Test 2: Non-blocking overflow stress (producer never waits; consumer verifies monotonicity)
	sonicmorph::SpscRingBuffer<256> smallRb;
	std::atomic<bool> fastDone{false};
	std::thread fastProducer([&]() {
		float block[64];
		uint32_t seq = 1u;
		for (int iter = 0; iter < 4000; ++iter) {
			for (size_t i = 0; i < 64; ++i) {
				block[i] = static_cast<float>(seq++);
			}
			(void)smallRb.push(block, 64);
		}
		fastDone.store(true, std::memory_order_release);
	});

	float lastVal = 0.0f;
	bool monotonic = true;
	size_t totalPopped = 0;
	float rx[48];
	while (true) {
		const size_t n = smallRb.pop(rx, 48);
		if (n > 0) {
			totalPopped += n;
			for (size_t i = 0; i < n; ++i) {
				if (!(rx[i] > lastVal)) {
					monotonic = false;
				}
				lastVal = rx[i];
			}
		} else if (fastDone.load(std::memory_order_acquire)) {
			break;
		} else {
			std::this_thread::yield();
		}
	}
	fastProducer.join();
	CHECK(totalPopped > 0);
	CHECK(monotonic);
}

void test_dsp_frequency_bins_and_decay()
{
	std::cout << "[TEST] SonicDspEngine sine accuracy, GPU texture, and silence decay\n";
	constexpr uint32_t kSr = 48000u;
	constexpr float kDt = 1.0f / 60.0f;
	constexpr size_t kBlock = 800; // 48000 / 60

	sonicmorph::DspParams params;
	params.sensitivity = 1.0f;
	params.bassBoost = 1.0f;
	params.smoothing = 0.5f;

	// Helper: feed ~0.25s of steady sine wave so envelopes settle
	auto analyzeTone = [&](float freqHz) -> sonicmorph::AudioFeatures {
		sonicmorph::SonicDspEngine dsp(kSr);
		size_t samplePos = 0;
		for (int frame = 0; frame < 18; ++frame) {
			const auto block = make_sine(freqHz, static_cast<float>(kSr), kBlock, 0.8f, samplePos);
			samplePos += kBlock;
			dsp.process(block.data(), block.size(), kDt, params);
		}
		return dsp.features();
	};

	// 60 Hz -> subBass dominant
	const auto f60 = analyzeTone(60.0f);
	CHECK(f60.subBass > 0.45f);
	CHECK(f60.subBass > f60.bass * 1.8f);
	CHECK(f60.subBass > f60.mid * 5.0f);
	CHECK(f60.subBass > f60.high * 5.0f);
	CHECK(f60.spectralCentroid < 0.30f);

	// 150 Hz -> bass dominant
	const auto f150 = analyzeTone(150.0f);
	CHECK(f150.bass > 0.45f);
	CHECK(f150.bass > f150.subBass * 2.0f);
	CHECK(f150.bass > f150.mid * 3.0f);
	CHECK(f150.bass > f150.high * 5.0f);

	// 440 Hz -> mid dominant
	const auto f440 = analyzeTone(440.0f);
	CHECK(f440.mid > 0.50f);
	CHECK(f440.mid > f440.subBass * 5.0f);
	CHECK(f440.mid > f440.bass * 5.0f);
	CHECK(f440.mid > f440.high * 5.0f);
	CHECK(f440.spectralCentroid > 0.35f && f440.spectralCentroid < 0.65f);

	// 6000 Hz -> high dominant
	const auto f6000 = analyzeTone(6000.0f);
	CHECK(f6000.high > 0.50f);
	CHECK(f6000.high > f6000.subBass * 5.0f);
	CHECK(f6000.high > f6000.bass * 5.0f);
	CHECK(f6000.high > f6000.mid * 5.0f);
	CHECK(f6000.spectralCentroid > 0.75f);

	// Check GPU texture Row 0 (spectrum) & Row 1 (waveform)
	float maxSpecTex = 0.0f;
	float maxWaveTex = 0.0f;
	bool waveInBounds = true;
	for (size_t x = 0; x < sonicmorph::AudioFeatures::kTexWidth; ++x) {
		maxSpecTex = (std::max)(maxSpecTex, f440.gpuTextureData[x]);
		const float w = f440.gpuTextureData[sonicmorph::AudioFeatures::kTexWidth + x];
		maxWaveTex = (std::max)(maxWaveTex, std::fabs(w));
		if (w < -1.0001f || w > 1.0001f) {
			waveInBounds = false;
		}
	}
	CHECK(maxSpecTex > 0.35f);
	CHECK(maxWaveTex > 0.65f);
	CHECK(waveInBounds);

	// Silence decay when count == 0
	sonicmorph::SonicDspEngine dsp(kSr);
	size_t samplePos = 0;
	for (int frame = 0; frame < 15; ++frame) {
		const auto block = make_sine(440.0f, static_cast<float>(kSr), kBlock, 0.85f, samplePos);
		samplePos += kBlock;
		dsp.process(block.data(), block.size(), kDt, params);
	}
	const float activeMid = dsp.features().mid;
	const float activeRms = dsp.features().rms;
	CHECK(activeMid > 0.45f);
	CHECK(activeRms > 0.40f);

	// Pause audio (count == 0) for 90 frames (1.5 seconds)
	for (int frame = 0; frame < 90; ++frame) {
		dsp.process(nullptr, 0, kDt, params);
	}
	CHECK(dsp.features().mid < activeMid * 0.05f);
	CHECK(dsp.features().rms < activeRms * 0.05f);
	CHECK(dsp.features().peak < 0.05f);
	CHECK(dsp.features().gpuTextureData[sonicmorph::AudioFeatures::kTexWidth] < 0.05f);

	// NaN/Inf resilience & sample rate update
	dsp.set_sample_rate(44100u);
	CHECK(dsp.sample_rate() == 44100u);
	float badSamples[16];
	for (size_t i = 0; i < 16; ++i) {
		badSamples[i] = (i % 2 == 0) ? std::numeric_limits<float>::quiet_NaN()
					     : std::numeric_limits<float>::infinity();
	}
	dsp.process(badSamples, 16, kDt, params);
	CHECK(std::isfinite(dsp.features().rms));
	CHECK(std::isfinite(dsp.features().mid));
	CHECK(std::isfinite(dsp.features().spectralCentroid));
}

void test_dsp_beat_detection()
{
	std::cout << "[TEST] SonicDspEngine spectral-flux kick beat detection\n";
	constexpr uint32_t kSr = 48000u;
	constexpr float kDt = 1.0f / 60.0f;
	constexpr size_t kBlock = 800;

	sonicmorph::SonicDspEngine dsp(kSr);
	sonicmorph::DspParams params;
	params.sensitivity = 1.25f;
	params.bassBoost = 1.35f;
	params.smoothing = 0.65f;

	std::vector<float> quiet(kBlock, 0.0f);
	int falseBeats = 0;
	for (int f = 0; f < 30; ++f) {
		dsp.process(quiet.data(), quiet.size(), kDt, params);
		if (dsp.features().isBeatFrame) {
			++falseBeats;
		}
	}
	CHECK(falseBeats == 0);

	// Inject two distinct kick bursts 0.5 seconds (30 frames) apart
	int beatFramesDetected = 0;
	int framesSinceLastBeat = 999;
	bool respectedCooldown = true;
	float maxBeatPulse = 0.0f;

	for (int f = 0; f < 80; ++f) {
		std::vector<float> block(kBlock, 0.0f);
		const bool isKick1 = (f >= 5 && f < 8);
		const bool isKick2 = (f >= 35 && f < 38);
		if (isKick1 || isKick2) {
			const int kickFrame = isKick1 ? (f - 5) : (f - 35);
			const float env = (kickFrame == 0) ? 0.95f : ((kickFrame == 1) ? 0.55f : 0.25f);
			block = make_sine(68.0f, static_cast<float>(kSr), kBlock, env,
					  static_cast<size_t>(kickFrame) * kBlock);
		}

		dsp.process(block.data(), block.size(), kDt, params);
		if (dsp.features().isBeatFrame) {
			++beatFramesDetected;
			if (framesSinceLastBeat < 8) { // 8 frames @ 60fps = 0.133s < 0.14s cooldown
				respectedCooldown = false;
			}
			framesSinceLastBeat = 0;
			CHECK(near_f(dsp.features().beatPulse, 1.0f, 1e-4f));
		} else {
			++framesSinceLastBeat;
		}
		maxBeatPulse = (std::max)(maxBeatPulse, dsp.features().beatPulse);
	}

	CHECK(beatFramesDetected >= 2);
	CHECK(respectedCooldown);
	CHECK(near_f(maxBeatPulse, 1.0f, 1e-4f));
	// After 40+ quiet frames at end, beatPulse should have decayed close to zero
	CHECK(dsp.features().beatPulse < 0.05f);
}

void test_morph_director()
{
	std::cout << "[TEST] MorphDirector auto-morph, manual morph, hue drift, bursts\n";
	sonicmorph::SonicConfig cfg;
	cfg.visualMode = sonicmorph::VisualMode::AuroraPlasma;
	cfg.autoMorph = true;
	cfg.morphIntervalSec = 3.0f;
	cfg.morphTransitionSec = 1.0f;
	cfg.autoHueDrift = true;
	cfg.motionSpeed = 1.0f;

	sonicmorph::MorphDirector dir;
	dir.reset(cfg);
	CHECK(dir.current_mode() == sonicmorph::VisualMode::AuroraPlasma);

	sonicmorph::AudioFeatures audio;
	audio.bass = 0.5f;
	audio.mid = 0.4f;
	audio.high = 0.3f;
	audio.rms = 0.45f;
	audio.spectralCentroid = 0.5f;
	audio.isBeatFrame = false;

	// Run past morphIntervalSec (3.0s) in silence/no-beat -> should wait up to 2.5s then auto-morph & complete!
	constexpr float kDt = 0.05f;
	bool sawBlending = false;
	int modeChangeCount = 0;
	sonicmorph::VisualMode switchedTo = sonicmorph::VisualMode::AuroraPlasma;

	for (int step = 0; step < 160; ++step) { // 8.0 seconds total
		dir.tick(kDt, cfg, audio);
		const auto &st = dir.state();
		if (st.modeBlend > 0.01f && st.modeBlend < 0.99f) {
			sawBlending = true;
		}
		if (st.modeChangedEvent) {
			++modeChangeCount;
			switchedTo = st.newActiveMode;
		}
	}
	CHECK(sawBlending);
	CHECK(modeChangeCount >= 1);
	CHECK(switchedTo != sonicmorph::VisualMode::AuroraPlasma);
	CHECK(dir.current_mode() == switchedTo);
	CHECK(dir.state().wallTimeSec > 7.9f);
	CHECK(dir.state().elapsedSec > dir.state().wallTimeSec); // Audio-accelerated
	CHECK(dir.state().hueShift > 0.01f);                     // Hue drift active
	CHECK(dir.state().symmetryDrift >= 0.0f && dir.state().symmetryDrift <= 1.0f);

	// Manual trigger_morph to specific target
	cfg.autoMorph = false;
	dir.reset(cfg);
	dir.trigger_morph(sonicmorph::VisualMode::SpectrumHalo, 0.5f);
	float prevBlend = -1.0f;
	bool monotonicBlend = true;
	int manualCompletions = 0;
	for (int step = 0; step < 15; ++step) {
		dir.tick(0.05f, cfg, audio);
		const auto &st = dir.state();
		if (st.modeChangedEvent) {
			++manualCompletions;
			CHECK(st.newActiveMode == sonicmorph::VisualMode::SpectrumHalo);
			CHECK(near_f(st.modeBlend, 0.0f, 1e-5f));
		} else if (manualCompletions == 0) {
			if (st.modeBlend < prevBlend) {
				monotonicBlend = false;
			}
			prevBlend = st.modeBlend;
		}
	}
	CHECK(monotonicBlend);
	CHECK(manualCompletions == 1);
	CHECK(dir.current_mode() == sonicmorph::VisualMode::SpectrumHalo);
	// Next frame must reset modeChangedEvent to false
	dir.tick(0.05f, cfg, audio);
	CHECK(!dir.state().modeChangedEvent);

	// Burst 1: Shockwave with custom color
	sonicmorph::BurstRequest shock;
	shock.type = sonicmorph::BurstType::Shockwave;
	shock.useCustomColor = true;
	shock.color = sonicmorph::ColorRgba{1.0f, 0.2f, 0.4f, 1.0f};
	shock.intensity = 1.2f;
	shock.durationSec = 0.5f;
	dir.trigger_burst(shock);
	dir.tick(0.1f, cfg, audio);
	CHECK(dir.state().burstType == static_cast<int>(sonicmorph::BurstType::Shockwave));
	CHECK(dir.state().burstEnvelope > 0.2f);
	CHECK(near_f(dir.state().burstColor.r, 1.0f));
	CHECK(near_f(dir.state().burstColor.g, 0.2f));
	// Advance past burst end
	for (int i = 0; i < 12; ++i) {
		dir.tick(0.05f, cfg, audio);
	}
	CHECK(dir.state().burstType == static_cast<int>(sonicmorph::BurstType::None));
	CHECK(near_f(dir.state().burstEnvelope, 0.0f, 1e-5f));

	// Burst 2: LogoSpin smooth easing 0 -> 2*pi
	sonicmorph::BurstRequest spin;
	spin.type = sonicmorph::BurstType::LogoSpin;
	spin.durationSec = 1.0f;
	spin.intensity = 1.0f;
	dir.trigger_burst(spin);
	float prevSpin = 0.0f;
	float maxSpin = 0.0f;
	bool spinMonotonic = true;
	for (int i = 0; i < 19; ++i) { // 0.95s
		dir.tick(0.05f, cfg, audio);
		const float rad = dir.state().logoExtraSpinRad;
		if (rad < prevSpin) {
			spinMonotonic = false;
		}
		prevSpin = rad;
		maxSpin = (std::max)(maxSpin, rad);
	}
	CHECK(spinMonotonic);
	CHECK(maxSpin > kTwoPi * 0.95f && maxSpin <= kTwoPi + 1e-3f);
	dir.tick(0.10f, cfg, audio); // Finish spin
	CHECK(near_f(dir.state().logoExtraSpinRad, 0.0f, 1e-5f));

	// Burst 3: PaletteShift permanently nudges hue & colors even with autoHueDrift == false
	cfg.autoHueDrift = false;
	cfg.palettePreset = sonicmorph::PalettePreset::CyberNeon;
	dir.reset(cfg);
	dir.tick(0.05f, cfg, audio);
	const float hueBefore = dir.state().hueShift;
	const auto primaryBefore = dir.state().colorPrimary;

	sonicmorph::BurstRequest pshift;
	pshift.type = sonicmorph::BurstType::PaletteShift;
	pshift.intensity = 1.0f;
	pshift.durationSec = 0.4f;
	dir.trigger_burst(pshift);
	// Run past completion of the burst
	for (int i = 0; i < 15; ++i) {
		dir.tick(0.05f, cfg, audio);
	}
	CHECK(dir.state().burstType == static_cast<int>(sonicmorph::BurstType::None));
	CHECK(std::fabs(dir.state().hueShift - hueBefore) > 0.1f);
	const float colorDelta = std::fabs(dir.state().colorPrimary.r - primaryBefore.r) +
				 std::fabs(dir.state().colorPrimary.g - primaryBefore.g) +
				 std::fabs(dir.state().colorPrimary.b - primaryBefore.b);
	CHECK(colorDelta > 0.25f);

	// Burst 4: Flash, Warp, Strobe sanity
	for (sonicmorph::BurstType bt : {sonicmorph::BurstType::Flash, sonicmorph::BurstType::Warp,
					 sonicmorph::BurstType::Strobe}) {
		sonicmorph::BurstRequest req;
		req.type = bt;
		req.durationSec = 0.4f;
		req.intensity = 1.0f;
		dir.trigger_burst(req);
		dir.tick(0.1f, cfg, audio);
		CHECK(dir.state().burstType == static_cast<int>(bt));
		CHECK(dir.state().burstEnvelope > 0.0f);
	}
}

void test_settings_model()
{
	std::cout << "[TEST] SettingsModel colors, ABGR, tolerant parsing, enums, presets & JSON\n";

	// Hex color parsing (#RGB, #RRGGBB, #RRGGBBAA, without #, whitespace, invalid)
	const auto cShort = sonicmorph::parse_hex_color("  #0fA \t");
	CHECK(cShort.has_value());
	if (cShort.has_value()) {
		CHECK(near_f(cShort->r, 0.0f));
		CHECK(near_f(cShort->g, 1.0f));
		CHECK(near_f(cShort->b, 170.0f / 255.0f));
		CHECK(near_f(cShort->a, 1.0f));
	}

	const auto c6 = sonicmorph::parse_hex_color("00F5FF");
	CHECK(c6.has_value());
	if (c6.has_value()) {
		CHECK(sonicmorph::format_hex_color(*c6, false) == "#00F5FF");
		CHECK(sonicmorph::format_hex_color(*c6, true) == "#00F5FFFF");
	}

	const auto c8 = sonicmorph::parse_hex_color("#FF00AA80");
	CHECK(c8.has_value());
	if (c8.has_value()) {
		CHECK(sonicmorph::format_hex_color(*c8, true) == "#FF00AA80");
		const uint32_t abgr = sonicmorph::rgba_to_abgr(*c8);
		CHECK(abgr == 0x80AA00FFu);
		const auto rt = sonicmorph::abgr_to_rgba(abgr);
		CHECK(near_f(rt.r, c8->r, 1.0f / 255.0f));
		CHECK(near_f(rt.g, c8->g, 1.0f / 255.0f));
		CHECK(near_f(rt.b, c8->b, 1.0f / 255.0f));
		CHECK(near_f(rt.a, c8->a, 1.0f / 255.0f));
	}

	CHECK(!sonicmorph::parse_hex_color("").has_value());
	CHECK(!sonicmorph::parse_hex_color("#12345").has_value());
	CHECK(!sonicmorph::parse_hex_color("#GGGGGG").has_value());
	CHECK(!sonicmorph::parse_hex_color("%color%").has_value());

	// Tolerant Streamer.bot "%var%" numeric & bool parsers
	CHECK(sonicmorph::parse_double_tolerant(" 1.75 ").has_value());
	CHECK(near_f(static_cast<float>(*sonicmorph::parse_double_tolerant(" 1.75 ")), 1.75f));
	CHECK(near_f(static_cast<float>(*sonicmorph::parse_double_tolerant("-0.5e2")), -50.0f));
	CHECK(near_f(static_cast<float>(*sonicmorph::parse_double_tolerant("+.25")), 0.25f));
	CHECK(!sonicmorph::parse_double_tolerant("%sensitivity%").has_value());
	CHECK(!sonicmorph::parse_double_tolerant("1.25px").has_value());
	CHECK(!sonicmorph::parse_double_tolerant("").has_value());

	CHECK(sonicmorph::parse_int_tolerant("42") == 42);
	CHECK(sonicmorph::parse_int_tolerant(" -7 ") == -7);
	CHECK(sonicmorph::parse_int_tolerant("3.0") == 3);
	CHECK(!sonicmorph::parse_int_tolerant("3.7").has_value());
	CHECK(!sonicmorph::parse_int_tolerant("%mixTrack%").has_value());

	CHECK(sonicmorph::parse_bool_tolerant("true") == true);
	CHECK(sonicmorph::parse_bool_tolerant(" TRUE ") == true);
	CHECK(sonicmorph::parse_bool_tolerant("1") == true);
	CHECK(sonicmorph::parse_bool_tolerant("Yes") == true);
	CHECK(sonicmorph::parse_bool_tolerant("ON") == true);
	CHECK(sonicmorph::parse_bool_tolerant("false") == false);
	CHECK(sonicmorph::parse_bool_tolerant("0") == false);
	CHECK(sonicmorph::parse_bool_tolerant("no") == false);
	CHECK(sonicmorph::parse_bool_tolerant("Off") == false);
	CHECK(!sonicmorph::parse_bool_tolerant("%autoMorph%").has_value());
	CHECK(!sonicmorph::parse_bool_tolerant("maybe").has_value());

	// Enum round-trips + flexible formatting
	for (int i = 0; i < static_cast<int>(sonicmorph::VisualMode::Count); ++i) {
		const auto m = static_cast<sonicmorph::VisualMode>(i);
		CHECK(sonicmorph::visual_mode_from_id(sonicmorph::visual_mode_to_id(m)) == m);
	}
	CHECK(sonicmorph::visual_mode_from_id("Neon Tunnel") == sonicmorph::VisualMode::NeonTunnel);
	CHECK(sonicmorph::visual_mode_from_id("KALEIDOSCOPE-MANDALA") ==
	      sonicmorph::VisualMode::KaleidoscopeMandala);
	CHECK(!sonicmorph::visual_mode_from_id("unknown_mode").has_value());

	for (int i = 0; i < static_cast<int>(sonicmorph::PalettePreset::Count); ++i) {
		const auto p = static_cast<sonicmorph::PalettePreset>(i);
		CHECK(sonicmorph::palette_from_id(sonicmorph::palette_to_id(p)) == p);
	}
	CHECK(sonicmorph::palette_from_id("Auto-Rainbow") == sonicmorph::PalettePreset::AutoRainbow);

	for (int i = 0; i < static_cast<int>(sonicmorph::LogoReactMode::Count); ++i) {
		const auto m = static_cast<sonicmorph::LogoReactMode>(i);
		CHECK(sonicmorph::logo_react_from_id(sonicmorph::logo_react_to_id(m)) == m);
	}
	CHECK(sonicmorph::logo_react_from_id("Pulse And Glow") ==
	      sonicmorph::LogoReactMode::PulseAndGlow);

	for (int i = 0; i < static_cast<int>(sonicmorph::LogoBlendMode::Count); ++i) {
		const auto m = static_cast<sonicmorph::LogoBlendMode>(i);
		CHECK(sonicmorph::logo_blend_from_id(sonicmorph::logo_blend_to_id(m)) == m);
	}

	for (int i = 0; i < static_cast<int>(sonicmorph::ShapeMode::Count); ++i) {
		const auto m = static_cast<sonicmorph::ShapeMode>(i);
		CHECK(sonicmorph::shape_mode_from_id(sonicmorph::shape_mode_to_id(m)) == m);
	}
	CHECK(sonicmorph::shape_mode_from_id("Always Behind Logo") ==
	      sonicmorph::ShapeMode::AlwaysBehindLogo);

	for (int i = 0; i < static_cast<int>(sonicmorph::ShapeType::Count); ++i) {
		const auto t = static_cast<sonicmorph::ShapeType>(i);
		CHECK(sonicmorph::shape_type_from_id(sonicmorph::shape_type_to_id(t)) == t);
	}
	CHECK(sonicmorph::shape_type_from_id("triangle-prism") ==
	      sonicmorph::ShapeType::TrianglePrism);

	for (int i = 0; i < static_cast<int>(sonicmorph::BurstType::Count); ++i) {
		const auto b = static_cast<sonicmorph::BurstType>(i);
		CHECK(sonicmorph::burst_type_from_id(sonicmorph::burst_type_to_id(b)) == b);
	}
	CHECK(sonicmorph::burst_type_from_id("Logo Spin") == sonicmorph::BurstType::LogoSpin);
	CHECK(sonicmorph::burst_type_from_id("palette-shift") == sonicmorph::BurstType::PaletteShift);

	// Clamp test
	sonicmorph::SonicConfig wild;
	wild.width = 4;
	wild.height = 99999;
	wild.renderScale = 0.01f;
	wild.mixTrack = 99;
	wild.sensitivity = -5.0f;
	wild.smoothing = 2.0f;
	wild.visualMode = static_cast<sonicmorph::VisualMode>(99);
	wild.primaryColor = sonicmorph::ColorRgba{-1.0f, 3.0f, 0.5f, 2.0f};
	wild.clamp();
	CHECK(wild.width == 64u);
	CHECK(wild.height == 4320u);
	CHECK(near_f(wild.renderScale, 0.50f));
	CHECK(wild.mixTrack == 5);
	CHECK(near_f(wild.sensitivity, 0.1f));
	CHECK(near_f(wild.smoothing, 0.98f));
	CHECK(wild.visualMode == sonicmorph::VisualMode::AuroraPlasma);
	CHECK(near_f(wild.primaryColor.r, 0.0f));
	CHECK(near_f(wild.primaryColor.g, 1.0f));

	// Built-in presets
	const auto builtins = sonicmorph::builtin_presets();
	CHECK(builtins.size() == 6);
	for (const char *expectedName : {"Cyber Pulse", "Chill Aurora", "Hype Tunnel",
					 "Minimal Halo", "Liquid Dream", "Stream Branded"}) {
		const auto found = sonicmorph::find_preset_by_name(builtins, expectedName);
		CHECK(found.has_value());
		if (found.has_value()) {
			CHECK(found->builtin);
		}
	}
	CHECK(sonicmorph::find_preset_by_name(builtins, "  hype tunnel ").has_value());

	// AutoRainbow palette variation
	const auto r0 = sonicmorph::palette_colors(sonicmorph::PalettePreset::AutoRainbow, 0.0f);
	const auto r1 = sonicmorph::palette_colors(sonicmorph::PalettePreset::AutoRainbow, 0.4f);
	CHECK(std::fabs(r0[0].r - r1[0].r) + std::fabs(r0[0].g - r1[0].g) +
		      std::fabs(r0[0].b - r1[0].b) >
	      0.5f);

	// JSON escape + full preset serialize/deserialize round-trip
	CHECK(sonicmorph::json_escape("a\"b\\c\nd") == "a\\\"b\\\\c\\nd");

	std::vector<sonicmorph::NamedPreset> customPresets;
	{
		sonicmorph::NamedPreset p;
		p.name = "My \"Neon\" Stage";
		p.builtin = false;
		p.config.width = 2560;
		p.config.height = 1440;
		p.config.renderScale = 0.75f;
		p.config.hdr16f = true;
		p.config.rtxLowLoadMode = true;
		p.config.audioSourceUuid = "abc-123-def";
		p.config.mixTrack = 3;
		p.config.followSourceVolume = false;
		p.config.sensitivity = 1.85f;
		p.config.bassBoost = 1.60f;
		p.config.smoothing = 0.45f;
		p.config.visualMode = sonicmorph::VisualMode::KaleidoscopeMandala;
		p.config.autoMorph = false;
		p.config.morphIntervalSec = 42.0f;
		p.config.morphTransitionSec = 3.25f;
		p.config.motionSpeed = 1.35f;
		p.config.feedbackStrength = 0.62f;
		p.config.bgOpacity = 0.85f;
		p.config.palettePreset = sonicmorph::PalettePreset::Custom;
		p.config.primaryColor = *sonicmorph::parse_hex_color("#112233CC");
		p.config.secondaryColor = *sonicmorph::parse_hex_color("#AABBCCFF");
		p.config.accentColor = *sonicmorph::parse_hex_color("#FF8800EE");
		p.config.autoHueDrift = false;
		p.config.logoPath = "C:\\Users\\Streamer\\Logos\\My \"Main\" Logo.png";
		p.config.logoScale = 0.55f;
		p.config.logoOpacity = 0.90f;
		p.config.logoOffsetX = -0.25f;
		p.config.logoOffsetY = 0.15f;
		p.config.logoReactMode = sonicmorph::LogoReactMode::BeatSpin;
		p.config.logoBlendMode = sonicmorph::LogoBlendMode::Additive;
		p.config.logoGlowIntensity = 1.25f;
		p.config.shapeMode = sonicmorph::ShapeMode::AlwaysBehindLogo;
		p.config.shapeType = sonicmorph::ShapeType::Starburst;
		p.config.shapeScale = 0.68f;
		p.config.shapeGlow = 1.10f;
		p.config.activePreset = p.name;
		customPresets.push_back(std::move(p));
	}
	{
		sonicmorph::NamedPreset p = builtins[2];
		p.name = "Second Preset";
		p.builtin = false;
		p.config.activePreset = p.name;
		customPresets.push_back(std::move(p));
	}

	const std::string json = sonicmorph::serialize_presets_json(customPresets);
	const auto parsed = sonicmorph::deserialize_presets_json(json);
	CHECK(parsed.size() == 2);
	if (parsed.size() == 2) {
		const auto &a = customPresets[0];
		const auto &b = parsed[0];
		CHECK(b.name == a.name);
		CHECK(b.builtin == a.builtin);
		CHECK(b.config.width == a.config.width);
		CHECK(b.config.height == a.config.height);
		CHECK(near_f(b.config.renderScale, a.config.renderScale));
		CHECK(b.config.hdr16f == a.config.hdr16f);
		CHECK(b.config.rtxLowLoadMode == a.config.rtxLowLoadMode);
		CHECK(b.config.audioSourceUuid == a.config.audioSourceUuid);
		CHECK(b.config.mixTrack == a.config.mixTrack);
		CHECK(b.config.followSourceVolume == a.config.followSourceVolume);
		CHECK(near_f(b.config.sensitivity, a.config.sensitivity));
		CHECK(near_f(b.config.bassBoost, a.config.bassBoost));
		CHECK(near_f(b.config.smoothing, a.config.smoothing));
		CHECK(b.config.visualMode == a.config.visualMode);
		CHECK(b.config.autoMorph == a.config.autoMorph);
		CHECK(near_f(b.config.morphIntervalSec, a.config.morphIntervalSec));
		CHECK(near_f(b.config.morphTransitionSec, a.config.morphTransitionSec));
		CHECK(near_f(b.config.motionSpeed, a.config.motionSpeed));
		CHECK(near_f(b.config.feedbackStrength, a.config.feedbackStrength));
		CHECK(near_f(b.config.bgOpacity, a.config.bgOpacity));
		CHECK(b.config.palettePreset == a.config.palettePreset);
		CHECK(sonicmorph::format_hex_color(b.config.primaryColor, true) == "#112233CC");
		CHECK(sonicmorph::format_hex_color(b.config.secondaryColor, true) == "#AABBCCFF");
		CHECK(sonicmorph::format_hex_color(b.config.accentColor, true) == "#FF8800EE");
		CHECK(b.config.autoHueDrift == a.config.autoHueDrift);
		CHECK(b.config.logoPath == a.config.logoPath);
		CHECK(near_f(b.config.logoScale, a.config.logoScale));
		CHECK(near_f(b.config.logoOpacity, a.config.logoOpacity));
		CHECK(near_f(b.config.logoOffsetX, a.config.logoOffsetX));
		CHECK(near_f(b.config.logoOffsetY, a.config.logoOffsetY));
		CHECK(b.config.logoReactMode == a.config.logoReactMode);
		CHECK(b.config.logoBlendMode == a.config.logoBlendMode);
		CHECK(near_f(b.config.logoGlowIntensity, a.config.logoGlowIntensity));
		CHECK(b.config.shapeMode == a.config.shapeMode);
		CHECK(b.config.shapeType == a.config.shapeType);
		CHECK(near_f(b.config.shapeScale, a.config.shapeScale));
		CHECK(near_f(b.config.shapeGlow, a.config.shapeGlow));
		CHECK(b.config.activePreset == a.config.activePreset);
		CHECK(parsed[1].name == "Second Preset");
	}

	// Malformed JSON resilience
	CHECK(sonicmorph::deserialize_presets_json("{not valid json").empty());
	CHECK(sonicmorph::deserialize_presets_json("").empty());
}

} // namespace

int main()
{
	test_spsc_basic_wrap_and_overflow();
	test_spsc_multithread_stress();
	test_dsp_frequency_bins_and_decay();
	test_dsp_beat_detection();
	test_morph_director();
	test_settings_model();

	if (g_failures == 0) {
		std::cout << "\nALL TESTS PASSED (" << g_checks << " checks, 0 failures)\n";
		return 0;
	}
	std::cerr << "\nTESTS FAILED (" << g_failures << " failures out of " << g_checks
		  << " checks)\n";
	return 1;
}
