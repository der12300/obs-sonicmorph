/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#include "core/morph_director.hpp"

#include <algorithm>
#include <cmath>

namespace sonicmorph {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kMaxPendingBeatWaitSec = 2.5f;

float wrap_unit(float x)
{
	x -= std::floor(x);
	if (x < 0.0f) {
		x += 1.0f;
	}
	if (x >= 1.0f) {
		x = 0.0f;
	}
	return x;
}

VisualMode sanitize_mode(VisualMode m)
{
	const int idx = static_cast<int>(m);
	const int count = static_cast<int>(VisualMode::Count);
	if (idx < 0 || idx >= count) {
		return VisualMode::AuroraPlasma;
	}
	return m;
}

} // namespace

MorphDirector::MorphDirector()
{
	const auto cols = palette_colors(PalettePreset::CyberNeon, 0.0f);
	state_.modeA = static_cast<int>(modeA_);
	state_.modeB = static_cast<int>(modeB_);
	state_.modeBlend = 0.0f;
	state_.colorPrimary = cols[0];
	state_.colorSecondary = cols[1];
	state_.colorAccent = cols[2];
	state_.newActiveMode = modeA_;
}

uint32_t MorphDirector::next_rand()
{
	uint32_t x = rngState_;
	if (x == 0u) {
		x = 0x51A7C0DEu;
	}
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	rngState_ = x;
	return x;
}

VisualMode MorphDirector::pick_next_mode(VisualMode current)
{
	constexpr int kCount = static_cast<int>(VisualMode::Count);
	const int cur = static_cast<int>(sanitize_mode(current));
	const int offset = 1 + static_cast<int>(next_rand() % static_cast<uint32_t>(kCount - 1));
	return static_cast<VisualMode>((cur + offset) % kCount);
}

ColorRgba MorphDirector::shift_hue(const ColorRgba &c, float deltaHue) const
{
	const float shift = wrap_unit(deltaHue);
	if (shift < 1e-5f || shift > 1.0f - 1e-5f) {
		return c;
	}

	const float r = std::clamp(c.r, 0.0f, 1.0f);
	const float g = std::clamp(c.g, 0.0f, 1.0f);
	const float b = std::clamp(c.b, 0.0f, 1.0f);

	const float cMax = (std::max)(r, (std::max)(g, b));
	const float cMin = (std::min)(r, (std::min)(g, b));
	const float delta = cMax - cMin;

	float h = 0.0f;
	const float s = (cMax > 1e-6f) ? (delta / cMax) : 0.0f;
	const float v = cMax;

	if (delta > 1e-6f) {
		if (cMax == r) {
			h = (g - b) / delta;
			if (g < b) {
				h += 6.0f;
			}
		} else if (cMax == g) {
			h = 2.0f + (b - r) / delta;
		} else {
			h = 4.0f + (r - g) / delta;
		}
		h /= 6.0f;
	}

	h = wrap_unit(h + shift);

	const float h6 = h * 6.0f;
	const int sector = static_cast<int>(std::floor(h6)) % 6;
	const float f = h6 - std::floor(h6);
	const float p = v * (1.0f - s);
	const float q = v * (1.0f - s * f);
	const float t = v * (1.0f - s * (1.0f - f));

	ColorRgba out{};
	out.a = c.a;
	switch (sector) {
	case 0:
		out.r = v;
		out.g = t;
		out.b = p;
		break;
	case 1:
		out.r = q;
		out.g = v;
		out.b = p;
		break;
	case 2:
		out.r = p;
		out.g = v;
		out.b = t;
		break;
	case 3:
		out.r = p;
		out.g = q;
		out.b = v;
		break;
	case 4:
		out.r = t;
		out.g = p;
		out.b = v;
		break;
	default:
		out.r = v;
		out.g = p;
		out.b = q;
		break;
	}
	return out;
}

void MorphDirector::reset(const SonicConfig &cfg)
{
	modeA_ = sanitize_mode(cfg.visualMode);
	modeB_ = pick_next_mode(modeA_);
	transitioning_ = false;
	transitionElapsed_ = 0.0f;
	transitionDuration_ = (std::max)(0.2f, cfg.morphTransitionSec);
	autoMorphTimer_ = 0.0f;
	pendingMorphBeatWait_ = 0.0f;
	pendingAutoMorph_ = false;

	activeBurst_ = BurstRequest{};
	burstActive_ = false;
	burstElapsed_ = 0.0f;
	paletteShiftOffset_ = 0.0f;

	state_ = MorphFrameState{};
	state_.modeA = static_cast<int>(modeA_);
	state_.modeB = static_cast<int>(modeB_);
	state_.modeBlend = 0.0f;
	state_.newActiveMode = modeA_;

	if (cfg.palettePreset == PalettePreset::Custom) {
		state_.colorPrimary = cfg.primaryColor;
		state_.colorSecondary = cfg.secondaryColor;
		state_.colorAccent = cfg.accentColor;
	} else {
		const auto cols = palette_colors(cfg.palettePreset, 0.0f);
		state_.colorPrimary = cols[0];
		state_.colorSecondary = cols[1];
		state_.colorAccent = cols[2];
	}
}

void MorphDirector::sync_config(const SonicConfig &cfg)
{
	transitionDuration_ = (std::max)(0.2f, cfg.morphTransitionSec);
	if (!cfg.autoMorph) {
		pendingAutoMorph_ = false;
		pendingMorphBeatWait_ = 0.0f;
		autoMorphTimer_ = 0.0f;
	}

	const VisualMode desired = sanitize_mode(cfg.visualMode);
	if (desired != modeA_ && (!transitioning_ || desired != modeB_)) {
		if (!transitioning_) {
			modeA_ = desired;
			modeB_ = pick_next_mode(modeA_);
			state_.modeA = static_cast<int>(modeA_);
			state_.modeB = static_cast<int>(modeB_);
			state_.modeBlend = 0.0f;
			state_.newActiveMode = modeA_;
			autoMorphTimer_ = 0.0f;
			pendingAutoMorph_ = false;
			pendingMorphBeatWait_ = 0.0f;
		} else {
			modeB_ = desired;
			state_.modeB = static_cast<int>(modeB_);
		}
	}
}

void MorphDirector::trigger_morph(std::optional<VisualMode> targetMode, float transitionSec)
{
	if (transitioning_ && state_.modeBlend >= 0.5f) {
		modeA_ = modeB_;
	}

	VisualMode dest = targetMode.has_value() ? sanitize_mode(*targetMode)
						 : pick_next_mode(transitioning_ ? modeB_ : modeA_);

	if (dest == modeA_) {
		transitioning_ = false;
		transitionElapsed_ = 0.0f;
		state_.modeA = static_cast<int>(modeA_);
		state_.modeB = static_cast<int>(modeB_);
		state_.modeBlend = 0.0f;
		return;
	}

	modeB_ = dest;
	transitioning_ = true;
	transitionElapsed_ = 0.0f;
	transitionDuration_ = (std::max)(0.05f, transitionSec);
	autoMorphTimer_ = 0.0f;
	pendingAutoMorph_ = false;
	pendingMorphBeatWait_ = 0.0f;

	state_.modeA = static_cast<int>(modeA_);
	state_.modeB = static_cast<int>(modeB_);
	state_.modeBlend = 0.0f;
}

void MorphDirector::trigger_burst(const BurstRequest &req)
{
	if (req.type == BurstType::None) {
		burstActive_ = false;
		burstElapsed_ = 0.0f;
		state_.burstType = static_cast<int>(BurstType::None);
		state_.burstProgress = 0.0f;
		state_.burstEnvelope = 0.0f;
		state_.logoExtraSpinRad = 0.0f;
		return;
	}

	activeBurst_ = req;
	activeBurst_.intensity = std::clamp(req.intensity, 0.05f, 3.0f);
	activeBurst_.durationSec = std::clamp(req.durationSec, 0.08f, 10.0f);
	burstActive_ = true;
	burstElapsed_ = 0.0f;

	if (activeBurst_.type == BurstType::PaletteShift) {
		// Permanently nudge hue offset so palette colors stay shifted after the burst ends
		const float step = 0.27f * std::clamp(activeBurst_.intensity, 0.35f, 2.0f);
		paletteShiftOffset_ = wrap_unit(paletteShiftOffset_ + step);
		state_.hueShift = wrap_unit(state_.hueShift + step);
	}

	state_.burstType = static_cast<int>(activeBurst_.type);
	state_.burstProgress = 0.0f;
	state_.burstEnvelope = activeBurst_.intensity;
	state_.burstColor = activeBurst_.useCustomColor ? activeBurst_.color : state_.colorAccent;
}

void MorphDirector::tick(float dtSec, const SonicConfig &cfg, const AudioFeatures &audio)
{
	const float dt = std::clamp(dtSec, 0.0f, 0.25f);
	const float speed = std::clamp(cfg.motionSpeed, 0.05f, 4.0f);

	state_.modeChangedEvent = false;

	// 1. Continuous autonomous & audio-accelerated evolution
	state_.wallTimeSec += dt;

	const float audioAccel =
		1.0f + audio.bass * 0.85f + audio.rms * 0.65f + audio.beatPulse * 0.90f;
	state_.elapsedSec += dt * speed * audioAccel;

	state_.evolutionPhase +=
		dt * (0.18f + 0.22f * audio.mid + 0.15f * audio.spectralCentroid) * speed;

	if (cfg.autoHueDrift || cfg.palettePreset == PalettePreset::AutoRainbow) {
		const float driftRate =
			(cfg.palettePreset == PalettePreset::AutoRainbow) ? 0.055f : 0.025f;
		const float hueDelta =
			dt * (driftRate + 0.035f * audio.high + 0.020f * audio.beatPulse) * speed;
		state_.hueShift = wrap_unit(state_.hueShift + hueDelta);
	}

	state_.symmetryDrift =
		0.5f + 0.5f * std::sin(state_.evolutionPhase * 0.45f +
				       0.30f * std::cos(state_.wallTimeSec * 0.17f));

	state_.cameraAngle += dt * (0.08f + 0.25f * audio.bass + 0.45f * audio.beatPulse) * speed;
	if (state_.cameraAngle >= kTwoPi) {
		state_.cameraAngle -= kTwoPi * std::floor(state_.cameraAngle / kTwoPi);
	}

	// 2. Resolve active palette colors with accumulated hue shift + paletteShiftOffset_
	const float effectiveHue = state_.hueShift;
	if (cfg.palettePreset == PalettePreset::AutoRainbow) {
		const auto cols = palette_colors(PalettePreset::AutoRainbow, effectiveHue);
		state_.colorPrimary = cols[0];
		state_.colorSecondary = cols[1];
		state_.colorAccent = cols[2];
	} else {
		ColorRgba basePrimary = cfg.primaryColor;
		ColorRgba baseSecondary = cfg.secondaryColor;
		ColorRgba baseAccent = cfg.accentColor;
		if (cfg.palettePreset != PalettePreset::Custom) {
			const auto cols = palette_colors(cfg.palettePreset, 0.0f);
			basePrimary = cols[0];
			baseSecondary = cols[1];
			baseAccent = cols[2];
		}

		if (effectiveHue > 1e-5f) {
			state_.colorPrimary = shift_hue(basePrimary, effectiveHue);
			state_.colorSecondary = shift_hue(baseSecondary, effectiveHue);
			state_.colorAccent = shift_hue(baseAccent, effectiveHue);
		} else {
			state_.colorPrimary = basePrimary;
			state_.colorSecondary = baseSecondary;
			state_.colorAccent = baseAccent;
		}
	}

	// 3. Smooth auto-morph scheduling & beat-synced cross-fade
	if (!transitioning_) {
		if (cfg.autoMorph) {
			const float interval = (std::max)(1.0f, cfg.morphIntervalSec);
			if (!pendingAutoMorph_) {
				autoMorphTimer_ += dt;
				if (autoMorphTimer_ >= interval) {
					pendingAutoMorph_ = true;
					pendingMorphBeatWait_ = 0.0f;
				}
			}

			if (pendingAutoMorph_) {
				pendingMorphBeatWait_ += dt;
				if (audio.isBeatFrame || pendingMorphBeatWait_ >= kMaxPendingBeatWaitSec) {
					trigger_morph(std::nullopt, cfg.morphTransitionSec);
				}
			}
		} else {
			autoMorphTimer_ = 0.0f;
			pendingAutoMorph_ = false;
			pendingMorphBeatWait_ = 0.0f;
		}
	}

	if (transitioning_) {
		transitionElapsed_ += dt;
		const float dur = (std::max)(0.05f, transitionDuration_);
		const float u = std::clamp(transitionElapsed_ / dur, 0.0f, 1.0f);
		const float smoothBlend = u * u * (3.0f - 2.0f * u);

		if (transitionElapsed_ >= dur) {
			modeA_ = modeB_;
			modeB_ = pick_next_mode(modeA_);
			transitioning_ = false;
			transitionElapsed_ = 0.0f;
			autoMorphTimer_ = 0.0f;
			pendingAutoMorph_ = false;
			pendingMorphBeatWait_ = 0.0f;

			state_.modeA = static_cast<int>(modeA_);
			state_.modeB = static_cast<int>(modeB_);
			state_.modeBlend = 0.0f;
			state_.modeChangedEvent = true;
			state_.newActiveMode = modeA_;
		} else {
			state_.modeA = static_cast<int>(modeA_);
			state_.modeB = static_cast<int>(modeB_);
			state_.modeBlend = smoothBlend;
		}
	} else {
		state_.modeA = static_cast<int>(modeA_);
		state_.modeB = static_cast<int>(modeB_);
		state_.modeBlend = 0.0f;
	}

	// 4. Active one-shot burst evolution
	state_.logoExtraSpinRad = 0.0f;
	if (burstActive_) {
		burstElapsed_ += dt;
		const float dur = (std::max)(0.08f, activeBurst_.durationSec);

		if (burstElapsed_ >= dur) {
			burstActive_ = false;
			burstElapsed_ = 0.0f;
			state_.burstType = static_cast<int>(BurstType::None);
			state_.burstProgress = 0.0f;
			state_.burstEnvelope = 0.0f;
			state_.logoExtraSpinRad = 0.0f;
		} else {
			const float p = std::clamp(burstElapsed_ / dur, 0.0f, 1.0f);
			state_.burstType = static_cast<int>(activeBurst_.type);
			state_.burstProgress = p;
			state_.burstColor =
				activeBurst_.useCustomColor ? activeBurst_.color : state_.colorAccent;

			switch (activeBurst_.type) {
			case BurstType::Shockwave: {
				const float attack = std::clamp(p * 14.0f, 0.25f, 1.0f);
				const float decay = std::pow(1.0f - p, 1.35f);
				state_.burstEnvelope = activeBurst_.intensity * attack * decay;
				break;
			}
			case BurstType::Flash: {
				state_.burstEnvelope =
					activeBurst_.intensity * std::pow(1.0f - p, 2.2f);
				break;
			}
			case BurstType::Warp: {
				state_.burstEnvelope =
					activeBurst_.intensity * std::sin(p * kPi);
				break;
			}
			case BurstType::Strobe: {
				const float pulse = 0.5f + 0.5f * std::sin(p * kTwoPi * 6.0f);
				state_.burstEnvelope = activeBurst_.intensity * pulse * (1.0f - p);
				break;
			}
			case BurstType::PaletteShift: {
				state_.burstEnvelope =
					activeBurst_.intensity * 0.65f * std::sin(p * kPi);
				break;
			}
			case BurstType::LogoSpin: {
				// Quintic smootherstep from 0 -> 2*pi
				const float ease = p * p * p * (p * (p * 6.0f - 15.0f) + 10.0f);
				state_.logoExtraSpinRad = ease * kTwoPi;
				state_.burstEnvelope = activeBurst_.intensity * std::sin(p * kPi);
				break;
			}
			case BurstType::None:
			case BurstType::Count:
			default:
				state_.burstEnvelope = 0.0f;
				break;
			}
		}
	} else {
		state_.burstType = static_cast<int>(BurstType::None);
		state_.burstProgress = 0.0f;
		state_.burstEnvelope = 0.0f;
	}
}

} // namespace sonicmorph
