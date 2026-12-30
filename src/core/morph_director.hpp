/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#pragma once

#include "core/dsp_engine.hpp"
#include "core/settings_model.hpp"

#include <cstdint>

namespace sonicmorph {

struct MorphFrameState {
	float elapsedSec = 0.0f;      // audio-modulated continuous time
	float wallTimeSec = 0.0f;     // steady wall time
	float evolutionPhase = 0.0f;  // ever-drifting creative phase
	float hueShift = 0.0f;        // normalized [0..1) hue drift
	float symmetryDrift = 0.0f;   // smooth fold/geometry drift
	float cameraAngle = 0.0f;     // subtle slow rotation + audio kick

	int modeA = 0;                // active primary VisualMode
	int modeB = 1;                // target VisualMode during cross-fade
	float modeBlend = 0.0f;       // 0 = pure modeA, 1 = pure modeB

	ColorRgba colorPrimary{};
	ColorRgba colorSecondary{};
	ColorRgba colorAccent{};

	// Active one-shot burst state (Streamer.bot or Dock triggered)
	int burstType = 0;            // BurstType enum as int
	float burstProgress = 0.0f;   // 0..1 normalized progress
	float burstEnvelope = 0.0f;   // intensity-weighted envelope
	ColorRgba burstColor{};
	float logoExtraSpinRad = 0.0f;

	// True on the frame a mode transition completes (useful for VendorEvent emission)
	bool modeChangedEvent = false;
	VisualMode newActiveMode = VisualMode::AuroraPlasma;
};

class MorphDirector {
public:
	MorphDirector();

	void reset(const SonicConfig &cfg);
	void sync_config(const SonicConfig &cfg);

	// Immediately initiates a smooth morph to targetMode (or next mode if targetMode is nullopt)
	void trigger_morph(std::optional<VisualMode> targetMode, float transitionSec);

	// Triggers a one-shot burst effect (shockwave, flash, warp, strobe, palette_shift, logo_spin)
	void trigger_burst(const BurstRequest &req);

	// Advances evolution, auto-morph transitions, color drift, and active bursts
	void tick(float dtSec, const SonicConfig &cfg, const AudioFeatures &audio);

	const MorphFrameState &state() const { return state_; }
	VisualMode current_mode() const { return modeA_; }

private:
	uint32_t next_rand();
	VisualMode pick_next_mode(VisualMode current);
	ColorRgba shift_hue(const ColorRgba &c, float deltaHue) const;

	uint32_t rngState_ = 0x51A7C0DEu;
	VisualMode modeA_ = VisualMode::AuroraPlasma;
	VisualMode modeB_ = VisualMode::NeonTunnel;
	bool transitioning_ = false;
	float transitionElapsed_ = 0.0f;
	float transitionDuration_ = 2.5f;
	float autoMorphTimer_ = 0.0f;
	float pendingMorphBeatWait_ = 0.0f;
	bool pendingAutoMorph_ = false;

	// Burst state
	BurstRequest activeBurst_{};
	bool burstActive_ = false;
	float burstElapsed_ = 0.0f;
	float paletteShiftOffset_ = 0.0f;

	MorphFrameState state_{};
};

} // namespace sonicmorph
