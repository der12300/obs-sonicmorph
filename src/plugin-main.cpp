/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#include <obs-frontend-api.h>
#include <obs-module.h>

#include "obs/sonicmorph_source.hpp"
#include "plugin-support.h"
#include "ui/sonicmorph_dock.hpp"
#include "ws/ws_vendor.hpp"

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE(PLUGIN_NAME, "en-US")

namespace {

void on_frontend_event(enum obs_frontend_event event, void *priv_data)
{
	UNUSED_PARAMETER(priv_data);
	switch (event) {
	case OBS_FRONTEND_EVENT_SCRIPTING_SHUTDOWN:
		// Must unregister obs-websocket vendor requests here, NEVER in obs_module_unload().
		sonicmorph::ws_vendor_shutdown();
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
		sonicmorph::dock_notify_source_changed("");
		break;
	default:
		break;
	}
}

} // namespace

const char *obs_module_description(void)
{
	return "Ever-changing GPU sound-reactive visual screen for OBS Studio 33+ with live customization, "
	       "PNG/shape overlays, and Streamer.bot control.";
}

bool obs_module_load(void)
{
	sonicmorph::register_sonicmorph_source();
	sonicmorph::SonicSourceRegistry::instance().set_change_listener(
		[](const std::string &sourceName) { sonicmorph::dock_notify_source_changed(sourceName); });
	sonicmorph::dock_init();
	obs_frontend_add_event_callback(on_frontend_event, nullptr);

	obs_log(LOG_INFO, "plugin loaded successfully (version %s)", PLUGIN_VERSION);
	return true;
}

void obs_module_post_load(void)
{
	sonicmorph::ws_vendor_init();
}

void obs_module_unload(void)
{
	obs_frontend_remove_event_callback(on_frontend_event, nullptr);
	sonicmorph::SonicSourceRegistry::instance().set_change_listener(nullptr);
	sonicmorph::dock_shutdown();

	obs_log(LOG_INFO, "plugin unloaded");
}
