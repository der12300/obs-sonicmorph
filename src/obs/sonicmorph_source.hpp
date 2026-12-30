/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#pragma once

#include "core/settings_model.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace sonicmorph {

struct SonicSourceTelemetry {
	float subBass = 0.0f;
	float bass = 0.0f;
	float mid = 0.0f;
	float high = 0.0f;
	float rms = 0.0f;
	float beatPulse = 0.0f;
	int activeModeA = 0;
	int activeModeB = 0;
	float modeBlend = 0.0f;
	bool hasLogoTexture = false;
	bool isShowing = false;
};

struct SonicSourceSnapshot {
	std::string sourceName;
	std::string sourceUuid;
	SonicConfig config;
	SonicSourceTelemetry telemetry;
};

// Registers the OBS source type ("sonicmorph_source") during obs_module_load().
void register_sonicmorph_source();

// Thread-safe registry for Dock & obs-websocket Vendor API to inspect/control live sources.
class SonicSourceRegistry {
public:
	static SonicSourceRegistry &instance();

	std::vector<std::string> list_source_names() const;
	std::optional<SonicSourceSnapshot> get_snapshot(const std::string &sourceName = "") const;

	// Mutates a target source (or the first/active source when sourceName is empty)
	// and pushes changes through obs_source_update() so OBS Properties, Scene Collection,
	// and Dock stay synchronized.
	bool apply_config_update(const std::string &sourceName,
				 const std::function<void(SonicConfig &)> &mutator,
				 std::string *resolvedNameOut = nullptr);

	bool trigger_burst(const std::string &sourceName, const BurstRequest &burst,
			   std::string *resolvedNameOut = nullptr);

	bool force_next_mode(const std::string &sourceName, std::optional<VisualMode> targetMode,
			     float transitionSec, std::string *resolvedNameOut = nullptr);

	bool randomize(const std::string &sourceName, std::string *resolvedNameOut = nullptr);

	// Preset persistence helpers (stored in OBS module config directory presets.json)
	std::vector<NamedPreset> all_presets() const;
	bool save_user_preset(const std::string &name, const SonicConfig &cfg);
	bool delete_user_preset(const std::string &name);
	bool apply_preset(const std::string &sourceName, const std::string &presetName,
			  std::string *resolvedNameOut = nullptr);

	// Internal hooks called by sonicmorph_source lifecycle
	void register_instance(void *sourceData);
	void unregister_instance(void *sourceData);
	void notify_external_change(const std::string &sourceName);

	// Optional listener for UI dock refreshes (called from arbitrary threads; dock must marshal)
	void set_change_listener(std::function<void(const std::string &)> listener);
};

} // namespace sonicmorph
