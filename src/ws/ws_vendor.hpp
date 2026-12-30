/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#pragma once

#include <string>

namespace sonicmorph {

constexpr const char *kVendorName = "obs-sonicmorph";

// Call ONLY inside obs_module_post_load(). Safely no-ops if obs-websocket is absent.
void ws_vendor_init();

// Call ONLY from OBS_FRONTEND_EVENT_SCRIPTING_SHUTDOWN (NOT obs_module_unload!).
void ws_vendor_shutdown();

// Thread-safe VendorEvent emitters (no-op cleanly if shutting down or obs-websocket unavailable).
void ws_vendor_emit_mode_changed(const std::string &sourceName, const std::string &modeId);
void ws_vendor_emit_preset_changed(const std::string &sourceName, const std::string &presetName);
void ws_vendor_emit_burst_triggered(const std::string &sourceName, const std::string &effectId,
				    const std::string &hexColor);
void ws_vendor_emit_logo_changed(const std::string &sourceName, const std::string &logoPath);

} // namespace sonicmorph
