/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#pragma once

#include <string>

namespace sonicmorph {

// Creates and registers the OBS Qt6 dock via obs_frontend_add_dock_by_id() during obs_module_load().
void dock_init();

// Removes the OBS Qt6 dock via obs_frontend_remove_dock() during obs_module_unload().
void dock_shutdown();

// Thread-safe notification that a SonicMorph source's settings or list changed.
void dock_notify_source_changed(const std::string &sourceName);

} // namespace sonicmorph
