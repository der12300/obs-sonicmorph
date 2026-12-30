/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#include "ws/ws_vendor.hpp"

#include "core/settings_model.hpp"
#include "obs/sonicmorph_source.hpp"
#include "plugin-support.h"

#include <obs-module.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// ONLY translation unit including obs-websocket-api.h (defines static proc_handler_t *_ph)
#include "ws/obs-websocket-api.h"

namespace sonicmorph {

namespace {

std::mutex g_wsMutex;
std::atomic<bool> g_shuttingDown{false};
obs_websocket_vendor g_vendor = nullptr;

struct ScopedDataItem {
	obs_data_item_t *item = nullptr;
	explicit ScopedDataItem(obs_data_item_t *p) : item(p) {}
	~ScopedDataItem()
	{
		if (item)
			obs_data_item_release(&item);
	}
	ScopedDataItem(const ScopedDataItem &) = delete;
	ScopedDataItem &operator=(const ScopedDataItem &) = delete;
};

constexpr std::array<const char *, 14> kRequestNames = {
	"GetState",
	"ListPresets",
	"SetPreset",
	"SetMode",
	"NextMode",
	"SetAutoMorph",
	"SetColors",
	"SetPalette",
	"SetLogo",
	"ClearLogo",
	"SetShape",
	"SetReactivity",
	"TriggerBurst",
	"Randomize",
};

void set_error(obs_data_t *resp, const std::string &msg)
{
	if (!resp)
		return;
	obs_data_set_bool(resp, "success", false);
	obs_data_set_string(resp, "error", msg.c_str());
}

void set_ok(obs_data_t *resp, const std::string &resolvedSource = std::string())
{
	if (!resp)
		return;
	obs_data_set_bool(resp, "success", true);
	if (!resolvedSource.empty())
		obs_data_set_string(resp, "sourceName", resolvedSource.c_str());
}

bool has_non_null_key(obs_data_t *data, const char *key)
{
	if (!data || !key)
		return false;
	ScopedDataItem scoped(obs_data_item_byname(data, key));
	return scoped.item != nullptr && obs_data_item_gettype(scoped.item) != OBS_DATA_NULL;
}

std::optional<std::string> get_string_param(obs_data_t *data, const char *key)
{
	if (!data || !key)
		return std::nullopt;
	ScopedDataItem scoped(obs_data_item_byname(data, key));
	if (!scoped.item)
		return std::nullopt;

	const enum obs_data_type type = obs_data_item_gettype(scoped.item);
	if (type == OBS_DATA_STRING) {
		const char *s = obs_data_item_get_string(scoped.item);
		return s ? std::optional<std::string>(std::string(s)) : std::nullopt;
	}
	if (type == OBS_DATA_NUMBER) {
		if (obs_data_item_numtype(scoped.item) == OBS_DATA_NUM_INT)
			return std::to_string(obs_data_item_get_int(scoped.item));
		return std::to_string(obs_data_item_get_double(scoped.item));
	}
	if (type == OBS_DATA_BOOLEAN) {
		return obs_data_item_get_bool(scoped.item) ? std::string("true") : std::string("false");
	}
	return std::nullopt;
}

std::optional<double> get_double_param(obs_data_t *data, const char *key)
{
	if (!data || !key)
		return std::nullopt;
	ScopedDataItem scoped(obs_data_item_byname(data, key));
	if (!scoped.item)
		return std::nullopt;

	const enum obs_data_type type = obs_data_item_gettype(scoped.item);
	if (type == OBS_DATA_NUMBER) {
		if (obs_data_item_numtype(scoped.item) == OBS_DATA_NUM_INT)
			return static_cast<double>(obs_data_item_get_int(scoped.item));
		return obs_data_item_get_double(scoped.item);
	}
	if (type == OBS_DATA_STRING) {
		const char *s = obs_data_item_get_string(scoped.item);
		if (!s)
			return std::nullopt;
		return parse_double_tolerant(s);
	}
	return std::nullopt;
}

std::optional<int> get_int_param(obs_data_t *data, const char *key)
{
	if (!data || !key)
		return std::nullopt;
	ScopedDataItem scoped(obs_data_item_byname(data, key));
	if (!scoped.item)
		return std::nullopt;

	const enum obs_data_type type = obs_data_item_gettype(scoped.item);
	if (type == OBS_DATA_NUMBER) {
		if (obs_data_item_numtype(scoped.item) == OBS_DATA_NUM_INT)
			return static_cast<int>(obs_data_item_get_int(scoped.item));
		return static_cast<int>(std::llround(obs_data_item_get_double(scoped.item)));
	}
	if (type == OBS_DATA_STRING) {
		const char *s = obs_data_item_get_string(scoped.item);
		if (!s)
			return std::nullopt;
		return parse_int_tolerant(s);
	}
	return std::nullopt;
}

std::optional<bool> get_bool_param(obs_data_t *data, const char *key)
{
	if (!data || !key)
		return std::nullopt;
	ScopedDataItem scoped(obs_data_item_byname(data, key));
	if (!scoped.item)
		return std::nullopt;

	const enum obs_data_type type = obs_data_item_gettype(scoped.item);
	if (type == OBS_DATA_BOOLEAN)
		return obs_data_item_get_bool(scoped.item);
	if (type == OBS_DATA_NUMBER) {
		if (obs_data_item_numtype(scoped.item) == OBS_DATA_NUM_INT)
			return obs_data_item_get_int(scoped.item) != 0;
		return obs_data_item_get_double(scoped.item) != 0.0;
	}
	if (type == OBS_DATA_STRING) {
		const char *s = obs_data_item_get_string(scoped.item);
		if (!s)
			return std::nullopt;
		return parse_bool_tolerant(s);
	}
	return std::nullopt;
}

std::optional<ColorRgba> parse_decimal_abgr_string(std::string_view input)
{
	size_t start = 0;
	while (start < input.size() && std::isspace(static_cast<unsigned char>(input[start])))
		++start;
	size_t end = input.size();
	while (end > start && std::isspace(static_cast<unsigned char>(input[end - 1])))
		--end;
	if (start >= end)
		return std::nullopt;

	std::string trimmed(input.substr(start, end - start));
	for (char c : trimmed) {
		if (!std::isdigit(static_cast<unsigned char>(c)))
			return std::nullopt;
	}

	char *parseEnd = nullptr;
	const unsigned long long val = std::strtoull(trimmed.c_str(), &parseEnd, 10);
	if (!parseEnd || *parseEnd != '\0' || val > 0xFFFFFFFFull)
		return std::nullopt;

	uint32_t abgr = static_cast<uint32_t>(val);
	if ((abgr & 0xFF000000u) == 0u)
		abgr |= 0xFF000000u;
	return abgr_to_rgba(abgr);
}

std::optional<ColorRgba> get_color_param(obs_data_t *data, const char *key)
{
	if (!data || !key)
		return std::nullopt;
	ScopedDataItem scoped(obs_data_item_byname(data, key));
	if (!scoped.item)
		return std::nullopt;

	const enum obs_data_type type = obs_data_item_gettype(scoped.item);
	if (type == OBS_DATA_NUMBER) {
		long long raw = 0;
		if (obs_data_item_numtype(scoped.item) == OBS_DATA_NUM_INT)
			raw = obs_data_item_get_int(scoped.item);
		else
			raw = std::llround(obs_data_item_get_double(scoped.item));
		uint32_t abgr = static_cast<uint32_t>(raw);
		if ((abgr & 0xFF000000u) == 0u)
			abgr |= 0xFF000000u;
		return abgr_to_rgba(abgr);
	}
	if (type == OBS_DATA_STRING) {
		const char *s = obs_data_item_get_string(scoped.item);
		if (!s || !*s)
			return std::nullopt;
		if (auto hex = parse_hex_color(s))
			return hex;
		return parse_decimal_abgr_string(s);
	}
	return std::nullopt;
}

std::string get_source_name(obs_data_t *requestData)
{
	if (!requestData)
		return {};
	if (auto name = get_string_param(requestData, "sourceName"))
		return *name;
	if (auto alt = get_string_param(requestData, "inputName"))
		return *alt;
	return {};
}

std::optional<VisualMode> parse_visual_mode_param(obs_data_t *data, const char *key)
{
	if (auto s = get_string_param(data, key)) {
		if (auto parsed = visual_mode_from_id(*s))
			return parsed;
	}
	if (auto idx = get_int_param(data, key)) {
		if (*idx >= 0 && *idx < static_cast<int>(VisualMode::Count))
			return static_cast<VisualMode>(*idx);
	}
	return std::nullopt;
}

std::optional<PalettePreset> parse_palette_param(obs_data_t *data, const char *key)
{
	if (auto s = get_string_param(data, key)) {
		if (auto parsed = palette_from_id(*s))
			return parsed;
	}
	if (auto idx = get_int_param(data, key)) {
		if (*idx >= 0 && *idx < static_cast<int>(PalettePreset::Count))
			return static_cast<PalettePreset>(*idx);
	}
	return std::nullopt;
}

std::optional<LogoReactMode> parse_logo_react_param(obs_data_t *data, const char *key)
{
	if (auto s = get_string_param(data, key)) {
		if (auto parsed = logo_react_from_id(*s))
			return parsed;
	}
	if (auto idx = get_int_param(data, key)) {
		if (*idx >= 0 && *idx < static_cast<int>(LogoReactMode::Count))
			return static_cast<LogoReactMode>(*idx);
	}
	return std::nullopt;
}

std::optional<LogoBlendMode> parse_logo_blend_param(obs_data_t *data, const char *key)
{
	if (auto s = get_string_param(data, key)) {
		if (auto parsed = logo_blend_from_id(*s))
			return parsed;
	}
	if (auto idx = get_int_param(data, key)) {
		if (*idx >= 0 && *idx < static_cast<int>(LogoBlendMode::Count))
			return static_cast<LogoBlendMode>(*idx);
	}
	return std::nullopt;
}

std::optional<ShapeMode> parse_shape_mode_param(obs_data_t *data, const char *key)
{
	if (auto s = get_string_param(data, key)) {
		if (auto parsed = shape_mode_from_id(*s))
			return parsed;
	}
	if (auto idx = get_int_param(data, key)) {
		if (*idx >= 0 && *idx < static_cast<int>(ShapeMode::Count))
			return static_cast<ShapeMode>(*idx);
	}
	return std::nullopt;
}

std::optional<ShapeType> parse_shape_type_param(obs_data_t *data, const char *key)
{
	if (auto s = get_string_param(data, key)) {
		if (auto parsed = shape_type_from_id(*s))
			return parsed;
	}
	if (auto idx = get_int_param(data, key)) {
		if (*idx >= 0 && *idx < static_cast<int>(ShapeType::Count))
			return static_cast<ShapeType>(*idx);
	}
	return std::nullopt;
}

std::optional<BurstType> parse_burst_type_param(obs_data_t *data, const char *key)
{
	if (auto s = get_string_param(data, key)) {
		if (auto parsed = burst_type_from_id(*s)) {
			if (*parsed != BurstType::None)
				return parsed;
		}
	}
	if (auto idx = get_int_param(data, key)) {
		if (*idx > static_cast<int>(BurstType::None) && *idx < static_cast<int>(BurstType::Count))
			return static_cast<BurstType>(*idx);
	}
	return std::nullopt;
}

bool check_shutting_down(obs_data_t *responseData)
{
	if (g_shuttingDown.load(std::memory_order_acquire)) {
		set_error(responseData, "SonicMorph is shutting down");
		return true;
	}
	return false;
}

std::string source_not_found_error(const std::string &sourceName)
{
	if (sourceName.empty())
		return "No SonicMorph source found in the current OBS scene collection";
	return "SonicMorph source not found: " + sourceName;
}

float resolve_transition_sec(obs_data_t *requestData, const std::string &sourceName)
{
	if (auto ms = get_double_param(requestData, "transitionMs"))
		return std::clamp(static_cast<float>(*ms / 1000.0), 0.0f, 15.0f);
	if (auto sec = get_double_param(requestData, "transitionSec"))
		return std::clamp(static_cast<float>(*sec), 0.0f, 15.0f);
	if (auto snap = SonicSourceRegistry::instance().get_snapshot(sourceName))
		return std::clamp(snap->config.morphTransitionSec, 0.0f, 15.0f);
	return 2.5f;
}

// ============================================================================
// 14 Vendor Request Handlers
// ============================================================================

void handle_get_state(obs_data_t *requestData, obs_data_t *responseData, void *privData)
{
	(void)privData;
	if (!responseData || check_shutting_down(responseData))
		return;

	const std::string requestedSource = get_source_name(requestData);
	const auto &registry = SonicSourceRegistry::instance();
	const std::vector<std::string> names = registry.list_source_names();

	// Always return arrays of obs_data_t objects (obs-websocket drops primitive arrays).
	obs_data_array_t *sourcesArr = obs_data_array_create();
	for (const auto &name : names) {
		obs_data_t *item = obs_data_create();
		obs_data_set_string(item, "name", name.c_str());
		obs_data_array_push_back(sourcesArr, item);
		obs_data_release(item);
	}
	obs_data_set_array(responseData, "sources", sourcesArr);
	obs_data_array_release(sourcesArr);
	obs_data_set_int(responseData, "sourceCount", static_cast<long long>(names.size()));

	const auto snap = registry.get_snapshot(requestedSource);
	if (!snap) {
		set_error(responseData, source_not_found_error(requestedSource));
		return;
	}

	const SonicConfig &cfg = snap->config;
	const SonicSourceTelemetry &tel = snap->telemetry;

	set_ok(responseData, snap->sourceName);
	obs_data_set_string(responseData, "sourceUuid", snap->sourceUuid.c_str());
	obs_data_set_string(responseData, "activePreset", cfg.activePreset.c_str());
	obs_data_set_string(responseData, "mode", visual_mode_to_id(cfg.visualMode));
	obs_data_set_string(responseData, "activeModeA",
			    visual_mode_to_id(static_cast<VisualMode>(
				    std::clamp(tel.activeModeA, 0, static_cast<int>(VisualMode::Count) - 1))));
	obs_data_set_string(responseData, "activeModeB",
			    visual_mode_to_id(static_cast<VisualMode>(
				    std::clamp(tel.activeModeB, 0, static_cast<int>(VisualMode::Count) - 1))));
	obs_data_set_double(responseData, "modeBlend", static_cast<double>(tel.modeBlend));

	obs_data_set_bool(responseData, "autoMorph", cfg.autoMorph);
	obs_data_set_double(responseData, "morphIntervalSec", static_cast<double>(cfg.morphIntervalSec));
	obs_data_set_double(responseData, "morphTransitionSec", static_cast<double>(cfg.morphTransitionSec));
	obs_data_set_double(responseData, "motionSpeed", static_cast<double>(cfg.motionSpeed));
	obs_data_set_double(responseData, "feedbackStrength", static_cast<double>(cfg.feedbackStrength));
	obs_data_set_double(responseData, "bgOpacity", static_cast<double>(cfg.bgOpacity));

	obs_data_set_string(responseData, "palette", palette_to_id(cfg.palettePreset));
	obs_data_set_string(responseData, "primaryColor", format_hex_color(cfg.primaryColor, false).c_str());
	obs_data_set_string(responseData, "secondaryColor", format_hex_color(cfg.secondaryColor, false).c_str());
	obs_data_set_string(responseData, "accentColor", format_hex_color(cfg.accentColor, false).c_str());
	obs_data_set_bool(responseData, "autoHueDrift", cfg.autoHueDrift);

	obs_data_set_string(responseData, "logoPath", cfg.logoPath.c_str());
	obs_data_set_bool(responseData, "hasLogoTexture", tel.hasLogoTexture);
	obs_data_set_double(responseData, "logoScale", static_cast<double>(cfg.logoScale));
	obs_data_set_double(responseData, "logoOpacity", static_cast<double>(cfg.logoOpacity));
	obs_data_set_double(responseData, "logoOffsetX", static_cast<double>(cfg.logoOffsetX));
	obs_data_set_double(responseData, "logoOffsetY", static_cast<double>(cfg.logoOffsetY));
	obs_data_set_string(responseData, "logoReactMode", logo_react_to_id(cfg.logoReactMode));
	obs_data_set_string(responseData, "logoBlendMode", logo_blend_to_id(cfg.logoBlendMode));
	obs_data_set_double(responseData, "logoGlow", static_cast<double>(cfg.logoGlowIntensity));

	obs_data_set_string(responseData, "shapeMode", shape_mode_to_id(cfg.shapeMode));
	obs_data_set_string(responseData, "shapeType", shape_type_to_id(cfg.shapeType));
	obs_data_set_double(responseData, "shapeScale", static_cast<double>(cfg.shapeScale));
	obs_data_set_double(responseData, "shapeGlow", static_cast<double>(cfg.shapeGlow));

	obs_data_set_string(responseData, "audioSourceUuid", cfg.audioSourceUuid.c_str());
	obs_data_set_int(responseData, "mixTrack", static_cast<long long>(cfg.mixTrack));
	obs_data_set_bool(responseData, "followSourceVolume", cfg.followSourceVolume);
	obs_data_set_double(responseData, "sensitivity", static_cast<double>(cfg.sensitivity));
	obs_data_set_double(responseData, "bassBoost", static_cast<double>(cfg.bassBoost));
	obs_data_set_double(responseData, "smoothing", static_cast<double>(cfg.smoothing));

	obs_data_set_int(responseData, "width", static_cast<long long>(cfg.width));
	obs_data_set_int(responseData, "height", static_cast<long long>(cfg.height));
	obs_data_set_double(responseData, "renderScale", static_cast<double>(cfg.renderScale));
	obs_data_set_bool(responseData, "hdr16f", cfg.hdr16f);
	obs_data_set_bool(responseData, "rtxLowLoadMode", cfg.rtxLowLoadMode);
	obs_data_set_bool(responseData, "isShowing", tel.isShowing);

	obs_data_t *telObj = obs_data_create();
	obs_data_set_double(telObj, "subBass", static_cast<double>(tel.subBass));
	obs_data_set_double(telObj, "bass", static_cast<double>(tel.bass));
	obs_data_set_double(telObj, "mid", static_cast<double>(tel.mid));
	obs_data_set_double(telObj, "high", static_cast<double>(tel.high));
	obs_data_set_double(telObj, "rms", static_cast<double>(tel.rms));
	obs_data_set_double(telObj, "beatPulse", static_cast<double>(tel.beatPulse));
	obs_data_set_obj(responseData, "telemetry", telObj);
	obs_data_release(telObj);
}

void handle_list_presets(obs_data_t *requestData, obs_data_t *responseData, void *privData)
{
	(void)requestData;
	(void)privData;
	if (!responseData || check_shutting_down(responseData))
		return;

	const std::vector<NamedPreset> presets = SonicSourceRegistry::instance().all_presets();
	obs_data_array_t *arr = obs_data_array_create();
	for (const auto &p : presets) {
		obs_data_t *obj = obs_data_create();
		obs_data_set_string(obj, "name", p.name.c_str());
		obs_data_set_bool(obj, "builtin", p.builtin);
		obs_data_set_string(obj, "mode", visual_mode_to_id(p.config.visualMode));
		obs_data_set_string(obj, "palette", palette_to_id(p.config.palettePreset));
		obs_data_set_string(obj, "primaryColor", format_hex_color(p.config.primaryColor, false).c_str());
		obs_data_set_string(obj, "secondaryColor", format_hex_color(p.config.secondaryColor, false).c_str());
		obs_data_set_string(obj, "accentColor", format_hex_color(p.config.accentColor, false).c_str());
		obs_data_set_string(obj, "shapeType", shape_type_to_id(p.config.shapeType));
		obs_data_array_push_back(arr, obj);
		obs_data_release(obj);
	}

	set_ok(responseData);
	obs_data_set_int(responseData, "count", static_cast<long long>(presets.size()));
	obs_data_set_array(responseData, "presets", arr);
	obs_data_array_release(arr);
}

void handle_set_preset(obs_data_t *requestData, obs_data_t *responseData, void *privData)
{
	(void)privData;
	if (!responseData || check_shutting_down(responseData))
		return;

	const std::string sourceName = get_source_name(requestData);
	auto presetName = get_string_param(requestData, "preset");
	if (!presetName || presetName->empty())
		presetName = get_string_param(requestData, "presetName");
	if (!presetName || presetName->empty())
		presetName = get_string_param(requestData, "name");

	if (!presetName || presetName->empty()) {
		set_error(responseData, "Missing required parameter 'preset'");
		return;
	}

	auto &registry = SonicSourceRegistry::instance();
	const auto allPresets = registry.all_presets();
	const auto matched = find_preset_by_name(allPresets, *presetName);
	if (!matched) {
		set_error(responseData, "Preset not found: " + *presetName);
		return;
	}

	std::string resolvedName;
	if (!registry.apply_preset(sourceName, matched->name, &resolvedName)) {
		set_error(responseData, source_not_found_error(sourceName));
		return;
	}

	set_ok(responseData, resolvedName);
	obs_data_set_string(responseData, "preset", matched->name.c_str());
	obs_data_set_string(responseData, "mode", visual_mode_to_id(matched->config.visualMode));
}

void handle_set_mode(obs_data_t *requestData, obs_data_t *responseData, void *privData)
{
	(void)privData;
	if (!responseData || check_shutting_down(responseData))
		return;

	const std::string sourceName = get_source_name(requestData);
	const auto parsedMode = parse_visual_mode_param(requestData, "mode");
	if (!parsedMode) {
		set_error(responseData,
			  "Invalid or missing 'mode'. Valid values: aurora_plasma, neon_tunnel, "
			  "kaleidoscope_mandala, spectrum_halo, liquid_feedback (or 0-4)");
		return;
	}

	const float transitionSec = resolve_transition_sec(requestData, sourceName);
	std::string resolvedName;
	if (!SonicSourceRegistry::instance().force_next_mode(sourceName, *parsedMode, transitionSec, &resolvedName)) {
		set_error(responseData, source_not_found_error(sourceName));
		return;
	}

	set_ok(responseData, resolvedName);
	obs_data_set_string(responseData, "mode", visual_mode_to_id(*parsedMode));
	obs_data_set_int(responseData, "transitionMs", static_cast<long long>(std::llround(transitionSec * 1000.0f)));
}

void handle_next_mode(obs_data_t *requestData, obs_data_t *responseData, void *privData)
{
	(void)privData;
	if (!responseData || check_shutting_down(responseData))
		return;

	const std::string sourceName = get_source_name(requestData);
	const float transitionSec = resolve_transition_sec(requestData, sourceName);
	std::string resolvedName;
	if (!SonicSourceRegistry::instance().force_next_mode(sourceName, std::nullopt, transitionSec, &resolvedName)) {
		set_error(responseData, source_not_found_error(sourceName));
		return;
	}

	set_ok(responseData, resolvedName);
	obs_data_set_int(responseData, "transitionMs", static_cast<long long>(std::llround(transitionSec * 1000.0f)));
}

void handle_set_auto_morph(obs_data_t *requestData, obs_data_t *responseData, void *privData)
{
	(void)privData;
	if (!responseData || check_shutting_down(responseData))
		return;

	const std::string sourceName = get_source_name(requestData);

	std::optional<bool> enabled = get_bool_param(requestData, "enabled");
	if (!enabled)
		enabled = get_bool_param(requestData, "autoMorph");

	std::optional<double> intervalSec = get_double_param(requestData, "intervalSec");
	if (!intervalSec)
		intervalSec = get_double_param(requestData, "morphIntervalSec");

	std::optional<double> transitionSec = get_double_param(requestData, "transitionSec");
	if (!transitionSec)
		transitionSec = get_double_param(requestData, "morphTransitionSec");
	if (!transitionSec) {
		if (auto ms = get_double_param(requestData, "transitionMs"))
			transitionSec = *ms / 1000.0;
	}

	if (!enabled && !intervalSec && !transitionSec) {
		set_error(responseData, "Provide at least one of: enabled, intervalSec, transitionSec, transitionMs");
		return;
	}

	SonicConfig updated;
	std::string resolvedName;
	const bool ok = SonicSourceRegistry::instance().apply_config_update(
		sourceName,
		[&](SonicConfig &cfg) {
			if (enabled)
				cfg.autoMorph = *enabled;
			if (intervalSec)
				cfg.morphIntervalSec = static_cast<float>(*intervalSec);
			if (transitionSec)
				cfg.morphTransitionSec = static_cast<float>(*transitionSec);
			cfg.clamp();
			updated = cfg;
		},
		&resolvedName);

	if (!ok) {
		set_error(responseData, source_not_found_error(sourceName));
		return;
	}

	set_ok(responseData, resolvedName);
	obs_data_set_bool(responseData, "autoMorph", updated.autoMorph);
	obs_data_set_double(responseData, "morphIntervalSec", static_cast<double>(updated.morphIntervalSec));
	obs_data_set_double(responseData, "morphTransitionSec", static_cast<double>(updated.morphTransitionSec));
}

void handle_set_colors(obs_data_t *requestData, obs_data_t *responseData, void *privData)
{
	(void)privData;
	if (!responseData || check_shutting_down(responseData))
		return;

	const std::string sourceName = get_source_name(requestData);

	const bool hasPrimary = has_non_null_key(requestData, "primary") || has_non_null_key(requestData, "primaryColor");
	const bool hasSecondary =
		has_non_null_key(requestData, "secondary") || has_non_null_key(requestData, "secondaryColor");
	const bool hasAccent = has_non_null_key(requestData, "accent") || has_non_null_key(requestData, "accentColor");
	const auto autoHueDrift = get_bool_param(requestData, "autoHueDrift");

	std::optional<ColorRgba> primary = get_color_param(requestData, "primary");
	if (!primary)
		primary = get_color_param(requestData, "primaryColor");
	if (hasPrimary && !primary) {
		set_error(responseData, "Invalid color for 'primary'. Use #RRGGBB, #RRGGBBAA, #RGB, or OBS ABGR integer");
		return;
	}

	std::optional<ColorRgba> secondary = get_color_param(requestData, "secondary");
	if (!secondary)
		secondary = get_color_param(requestData, "secondaryColor");
	if (hasSecondary && !secondary) {
		set_error(responseData,
			  "Invalid color for 'secondary'. Use #RRGGBB, #RRGGBBAA, #RGB, or OBS ABGR integer");
		return;
	}

	std::optional<ColorRgba> accent = get_color_param(requestData, "accent");
	if (!accent)
		accent = get_color_param(requestData, "accentColor");
	if (hasAccent && !accent) {
		set_error(responseData, "Invalid color for 'accent'. Use #RRGGBB, #RRGGBBAA, #RGB, or OBS ABGR integer");
		return;
	}

	if (!primary && !secondary && !accent && !autoHueDrift) {
		set_error(responseData, "Provide at least one of: primary, secondary, accent, autoHueDrift");
		return;
	}

	SonicConfig updated;
	std::string resolvedName;
	const bool ok = SonicSourceRegistry::instance().apply_config_update(
		sourceName,
		[&](SonicConfig &cfg) {
			if (primary || secondary || accent)
				cfg.palettePreset = PalettePreset::Custom;
			if (primary)
				cfg.primaryColor = *primary;
			if (secondary)
				cfg.secondaryColor = *secondary;
			if (accent)
				cfg.accentColor = *accent;
			if (autoHueDrift)
				cfg.autoHueDrift = *autoHueDrift;
			cfg.clamp();
			updated = cfg;
		},
		&resolvedName);

	if (!ok) {
		set_error(responseData, source_not_found_error(sourceName));
		return;
	}

	set_ok(responseData, resolvedName);
	obs_data_set_string(responseData, "palette", palette_to_id(updated.palettePreset));
	obs_data_set_string(responseData, "primaryColor", format_hex_color(updated.primaryColor, false).c_str());
	obs_data_set_string(responseData, "secondaryColor", format_hex_color(updated.secondaryColor, false).c_str());
	obs_data_set_string(responseData, "accentColor", format_hex_color(updated.accentColor, false).c_str());
	obs_data_set_bool(responseData, "autoHueDrift", updated.autoHueDrift);
}

void handle_set_palette(obs_data_t *requestData, obs_data_t *responseData, void *privData)
{
	(void)privData;
	if (!responseData || check_shutting_down(responseData))
		return;

	const std::string sourceName = get_source_name(requestData);
	const auto palette = parse_palette_param(requestData, "palette");
	if (!palette) {
		set_error(responseData,
			  "Invalid or missing 'palette'. Valid values: cyber_neon, sunset_vapor, emerald_pulse, "
			  "solar_flare, arctic_aurora, deep_violet, auto_rainbow, custom (or 0-7)");
		return;
	}

	const auto autoHueDrift = get_bool_param(requestData, "autoHueDrift");

	SonicConfig updated;
	std::string resolvedName;
	const bool ok = SonicSourceRegistry::instance().apply_config_update(
		sourceName,
		[&](SonicConfig &cfg) {
			apply_palette_to_config(cfg, *palette);
			if (autoHueDrift)
				cfg.autoHueDrift = *autoHueDrift;
			cfg.clamp();
			updated = cfg;
		},
		&resolvedName);

	if (!ok) {
		set_error(responseData, source_not_found_error(sourceName));
		return;
	}

	set_ok(responseData, resolvedName);
	obs_data_set_string(responseData, "palette", palette_to_id(updated.palettePreset));
	obs_data_set_string(responseData, "primaryColor", format_hex_color(updated.primaryColor, false).c_str());
	obs_data_set_string(responseData, "secondaryColor", format_hex_color(updated.secondaryColor, false).c_str());
	obs_data_set_string(responseData, "accentColor", format_hex_color(updated.accentColor, false).c_str());
	obs_data_set_bool(responseData, "autoHueDrift", updated.autoHueDrift);
}

void handle_set_logo(obs_data_t *requestData, obs_data_t *responseData, void *privData)
{
	(void)privData;
	if (!responseData || check_shutting_down(responseData))
		return;

	const std::string sourceName = get_source_name(requestData);

	std::optional<std::string> path = get_string_param(requestData, "path");
	if (!path)
		path = get_string_param(requestData, "logoPath");

	std::optional<double> scale = get_double_param(requestData, "scale");
	if (!scale)
		scale = get_double_param(requestData, "logoScale");

	std::optional<double> opacity = get_double_param(requestData, "opacity");
	if (!opacity)
		opacity = get_double_param(requestData, "logoOpacity");

	std::optional<double> offsetX = get_double_param(requestData, "offsetX");
	if (!offsetX)
		offsetX = get_double_param(requestData, "logoOffsetX");

	std::optional<double> offsetY = get_double_param(requestData, "offsetY");
	if (!offsetY)
		offsetY = get_double_param(requestData, "logoOffsetY");

	std::optional<double> glow = get_double_param(requestData, "glow");
	if (!glow)
		glow = get_double_param(requestData, "logoGlow");
	if (!glow)
		glow = get_double_param(requestData, "logoGlowIntensity");

	const bool hasReact =
		has_non_null_key(requestData, "reactMode") || has_non_null_key(requestData, "logoReactMode");
	std::optional<LogoReactMode> reactMode = parse_logo_react_param(requestData, "reactMode");
	if (!reactMode)
		reactMode = parse_logo_react_param(requestData, "logoReactMode");
	if (hasReact && !reactMode) {
		set_error(responseData,
			  "Invalid 'reactMode'. Valid values: pulse_and_glow, pulse_only, float_orbit, "
			  "beat_bounce, beat_spin, static (or 0-5)");
		return;
	}

	const bool hasBlend =
		has_non_null_key(requestData, "blendMode") || has_non_null_key(requestData, "logoBlendMode");
	std::optional<LogoBlendMode> blendMode = parse_logo_blend_param(requestData, "blendMode");
	if (!blendMode)
		blendMode = parse_logo_blend_param(requestData, "logoBlendMode");
	if (hasBlend && !blendMode) {
		set_error(responseData, "Invalid 'blendMode'. Valid values: normal, additive, screen (or 0-2)");
		return;
	}

	if (!path && !scale && !opacity && !offsetX && !offsetY && !glow && !reactMode && !blendMode) {
		set_error(responseData,
			  "Provide at least one of: path, scale, opacity, offsetX, offsetY, reactMode, blendMode, glow");
		return;
	}

	SonicConfig updated;
	std::string resolvedName;
	const bool ok = SonicSourceRegistry::instance().apply_config_update(
		sourceName,
		[&](SonicConfig &cfg) {
			if (path)
				cfg.logoPath = *path;
			if (scale)
				cfg.logoScale = static_cast<float>(*scale);
			if (opacity)
				cfg.logoOpacity = static_cast<float>(*opacity);
			if (offsetX)
				cfg.logoOffsetX = static_cast<float>(*offsetX);
			if (offsetY)
				cfg.logoOffsetY = static_cast<float>(*offsetY);
			if (glow)
				cfg.logoGlowIntensity = static_cast<float>(*glow);
			if (reactMode)
				cfg.logoReactMode = *reactMode;
			if (blendMode)
				cfg.logoBlendMode = *blendMode;
			cfg.clamp();
			updated = cfg;
		},
		&resolvedName);

	if (!ok) {
		set_error(responseData, source_not_found_error(sourceName));
		return;
	}

	set_ok(responseData, resolvedName);
	obs_data_set_string(responseData, "logoPath", updated.logoPath.c_str());
	obs_data_set_double(responseData, "logoScale", static_cast<double>(updated.logoScale));
	obs_data_set_double(responseData, "logoOpacity", static_cast<double>(updated.logoOpacity));
	obs_data_set_double(responseData, "logoOffsetX", static_cast<double>(updated.logoOffsetX));
	obs_data_set_double(responseData, "logoOffsetY", static_cast<double>(updated.logoOffsetY));
	obs_data_set_string(responseData, "logoReactMode", logo_react_to_id(updated.logoReactMode));
	obs_data_set_string(responseData, "logoBlendMode", logo_blend_to_id(updated.logoBlendMode));
	obs_data_set_double(responseData, "logoGlow", static_cast<double>(updated.logoGlowIntensity));
}

void handle_clear_logo(obs_data_t *requestData, obs_data_t *responseData, void *privData)
{
	(void)privData;
	if (!responseData || check_shutting_down(responseData))
		return;

	const std::string sourceName = get_source_name(requestData);
	std::string resolvedName;
	const bool ok = SonicSourceRegistry::instance().apply_config_update(
		sourceName, [](SonicConfig &cfg) { cfg.logoPath.clear(); }, &resolvedName);

	if (!ok) {
		set_error(responseData, source_not_found_error(sourceName));
		return;
	}

	set_ok(responseData, resolvedName);
	obs_data_set_string(responseData, "logoPath", "");
}

void handle_set_shape(obs_data_t *requestData, obs_data_t *responseData, void *privData)
{
	(void)privData;
	if (!responseData || check_shutting_down(responseData))
		return;

	const std::string sourceName = get_source_name(requestData);

	const bool hasMode = has_non_null_key(requestData, "mode") || has_non_null_key(requestData, "shapeMode");
	std::optional<ShapeMode> mode = parse_shape_mode_param(requestData, "mode");
	if (!mode)
		mode = parse_shape_mode_param(requestData, "shapeMode");
	if (hasMode && !mode) {
		set_error(responseData,
			  "Invalid shape 'mode'. Valid values: auto_fallback, always_behind_logo, shapes_only, off "
			  "(or 0-3)");
		return;
	}

	const bool hasType = has_non_null_key(requestData, "type") || has_non_null_key(requestData, "shapeType");
	std::optional<ShapeType> type = parse_shape_type_param(requestData, "type");
	if (!type)
		type = parse_shape_type_param(requestData, "shapeType");
	if (hasType && !type) {
		set_error(responseData,
			  "Invalid shape 'type'. Valid values: waveform_ring, ring, hexagon, diamond, starburst, "
			  "triangle_prism, double_orbit (or 0-6)");
		return;
	}

	std::optional<double> scale = get_double_param(requestData, "scale");
	if (!scale)
		scale = get_double_param(requestData, "shapeScale");

	std::optional<double> glow = get_double_param(requestData, "glow");
	if (!glow)
		glow = get_double_param(requestData, "shapeGlow");

	if (!mode && !type && !scale && !glow) {
		set_error(responseData, "Provide at least one of: mode, type, scale, glow");
		return;
	}

	SonicConfig updated;
	std::string resolvedName;
	const bool ok = SonicSourceRegistry::instance().apply_config_update(
		sourceName,
		[&](SonicConfig &cfg) {
			if (mode)
				cfg.shapeMode = *mode;
			if (type)
				cfg.shapeType = *type;
			if (scale)
				cfg.shapeScale = static_cast<float>(*scale);
			if (glow)
				cfg.shapeGlow = static_cast<float>(*glow);
			cfg.clamp();
			updated = cfg;
		},
		&resolvedName);

	if (!ok) {
		set_error(responseData, source_not_found_error(sourceName));
		return;
	}

	set_ok(responseData, resolvedName);
	obs_data_set_string(responseData, "shapeMode", shape_mode_to_id(updated.shapeMode));
	obs_data_set_string(responseData, "shapeType", shape_type_to_id(updated.shapeType));
	obs_data_set_double(responseData, "shapeScale", static_cast<double>(updated.shapeScale));
	obs_data_set_double(responseData, "shapeGlow", static_cast<double>(updated.shapeGlow));
}

void handle_set_reactivity(obs_data_t *requestData, obs_data_t *responseData, void *privData)
{
	(void)privData;
	if (!responseData || check_shutting_down(responseData))
		return;

	const std::string sourceName = get_source_name(requestData);

	const auto sensitivity = get_double_param(requestData, "sensitivity");
	const auto bassBoost = get_double_param(requestData, "bassBoost");
	const auto smoothing = get_double_param(requestData, "smoothing");
	const auto motionSpeed = get_double_param(requestData, "motionSpeed");
	const auto feedbackStrength = get_double_param(requestData, "feedbackStrength");
	const auto bgOpacity = get_double_param(requestData, "bgOpacity");
	const auto renderScale = get_double_param(requestData, "renderScale");
	const auto hdr16f = get_bool_param(requestData, "hdr16f");

	std::optional<bool> rtxLowLoad = get_bool_param(requestData, "rtxLowLoadMode");
	if (!rtxLowLoad)
		rtxLowLoad = get_bool_param(requestData, "rtxLowLoad");

	if (!sensitivity && !bassBoost && !smoothing && !motionSpeed && !feedbackStrength && !bgOpacity &&
	    !renderScale && !hdr16f && !rtxLowLoad) {
		set_error(responseData,
			  "Provide at least one of: sensitivity, bassBoost, smoothing, motionSpeed, "
			  "feedbackStrength, bgOpacity, renderScale, hdr16f, rtxLowLoadMode");
		return;
	}

	SonicConfig updated;
	std::string resolvedName;
	const bool ok = SonicSourceRegistry::instance().apply_config_update(
		sourceName,
		[&](SonicConfig &cfg) {
			if (sensitivity)
				cfg.sensitivity = static_cast<float>(*sensitivity);
			if (bassBoost)
				cfg.bassBoost = static_cast<float>(*bassBoost);
			if (smoothing)
				cfg.smoothing = static_cast<float>(*smoothing);
			if (motionSpeed)
				cfg.motionSpeed = static_cast<float>(*motionSpeed);
			if (feedbackStrength)
				cfg.feedbackStrength = static_cast<float>(*feedbackStrength);
			if (bgOpacity)
				cfg.bgOpacity = static_cast<float>(*bgOpacity);
			if (renderScale)
				cfg.renderScale = static_cast<float>(*renderScale);
			if (hdr16f)
				cfg.hdr16f = *hdr16f;
			if (rtxLowLoad)
				cfg.rtxLowLoadMode = *rtxLowLoad;
			cfg.clamp();
			updated = cfg;
		},
		&resolvedName);

	if (!ok) {
		set_error(responseData, source_not_found_error(sourceName));
		return;
	}

	set_ok(responseData, resolvedName);
	obs_data_set_double(responseData, "sensitivity", static_cast<double>(updated.sensitivity));
	obs_data_set_double(responseData, "bassBoost", static_cast<double>(updated.bassBoost));
	obs_data_set_double(responseData, "smoothing", static_cast<double>(updated.smoothing));
	obs_data_set_double(responseData, "motionSpeed", static_cast<double>(updated.motionSpeed));
	obs_data_set_double(responseData, "feedbackStrength", static_cast<double>(updated.feedbackStrength));
	obs_data_set_double(responseData, "bgOpacity", static_cast<double>(updated.bgOpacity));
	obs_data_set_double(responseData, "renderScale", static_cast<double>(updated.renderScale));
	obs_data_set_bool(responseData, "hdr16f", updated.hdr16f);
	obs_data_set_bool(responseData, "rtxLowLoadMode", updated.rtxLowLoadMode);
}

void handle_trigger_burst(obs_data_t *requestData, obs_data_t *responseData, void *privData)
{
	(void)privData;
	if (!responseData || check_shutting_down(responseData))
		return;

	const std::string sourceName = get_source_name(requestData);

	BurstRequest burst{};
	burst.type = BurstType::Shockwave;

	const bool hasEffect = has_non_null_key(requestData, "effect") || has_non_null_key(requestData, "type");
	if (hasEffect) {
		auto parsed = parse_burst_type_param(requestData, "effect");
		if (!parsed)
			parsed = parse_burst_type_param(requestData, "type");
		if (!parsed) {
			set_error(responseData,
				  "Invalid burst 'effect'. Valid values: shockwave, flash, warp, strobe, "
				  "palette_shift, logo_spin (or 1-6)");
			return;
		}
		burst.type = *parsed;
	}

	if (has_non_null_key(requestData, "color")) {
		auto col = get_color_param(requestData, "color");
		if (!col) {
			set_error(responseData,
				  "Invalid 'color'. Use #RRGGBB, #RRGGBBAA, #RGB, or OBS ABGR integer");
			return;
		}
		burst.color = *col;
		burst.useCustomColor = true;
	}

	if (auto intensity = get_double_param(requestData, "intensity"))
		burst.intensity = std::clamp(static_cast<float>(*intensity), 0.1f, 3.0f);

	if (auto durationMs = get_double_param(requestData, "durationMs"))
		burst.durationSec = std::clamp(static_cast<float>(*durationMs / 1000.0), 0.1f, 6.0f);
	else if (auto durationSec = get_double_param(requestData, "durationSec"))
		burst.durationSec = std::clamp(static_cast<float>(*durationSec), 0.1f, 6.0f);

	std::string resolvedName;
	if (!SonicSourceRegistry::instance().trigger_burst(sourceName, burst, &resolvedName)) {
		set_error(responseData, source_not_found_error(sourceName));
		return;
	}

	set_ok(responseData, resolvedName);
	obs_data_set_string(responseData, "effect", burst_type_to_id(burst.type));
	obs_data_set_double(responseData, "intensity", static_cast<double>(burst.intensity));
	obs_data_set_int(responseData, "durationMs",
			 static_cast<long long>(std::llround(burst.durationSec * 1000.0f)));
	if (burst.useCustomColor)
		obs_data_set_string(responseData, "color", format_hex_color(burst.color, false).c_str());
}

void handle_randomize(obs_data_t *requestData, obs_data_t *responseData, void *privData)
{
	(void)privData;
	if (!responseData || check_shutting_down(responseData))
		return;

	const std::string sourceName = get_source_name(requestData);
	std::string resolvedName;
	if (!SonicSourceRegistry::instance().randomize(sourceName, &resolvedName)) {
		set_error(responseData, source_not_found_error(sourceName));
		return;
	}

	set_ok(responseData, resolvedName);
	if (const auto snap = SonicSourceRegistry::instance().get_snapshot(resolvedName)) {
		obs_data_set_string(responseData, "mode", visual_mode_to_id(snap->config.visualMode));
		obs_data_set_string(responseData, "palette", palette_to_id(snap->config.palettePreset));
		obs_data_set_string(responseData, "shapeType", shape_type_to_id(snap->config.shapeType));
		obs_data_set_string(responseData, "primaryColor",
				    format_hex_color(snap->config.primaryColor, false).c_str());
		obs_data_set_string(responseData, "secondaryColor",
				    format_hex_color(snap->config.secondaryColor, false).c_str());
		obs_data_set_string(responseData, "accentColor",
				    format_hex_color(snap->config.accentColor, false).c_str());
	}
}

void emit_vendor_event_and_release(const char *eventName, obs_data_t *eventData)
{
	if (!eventData)
		return;

	if (!g_shuttingDown.load(std::memory_order_acquire)) {
		std::lock_guard<std::mutex> lock(g_wsMutex);
		if (!g_shuttingDown.load(std::memory_order_acquire) && g_vendor != nullptr) {
			obs_websocket_vendor_emit_event(g_vendor, eventName, eventData);
		}
	}

	obs_data_release(eventData);
}

} // namespace

void ws_vendor_init()
{
	std::lock_guard<std::mutex> lock(g_wsMutex);
	if (g_shuttingDown.load(std::memory_order_acquire) || g_vendor != nullptr)
		return;

	const unsigned int apiVer = obs_websocket_get_api_version();
	if (apiVer == 0) {
		obs_log(LOG_INFO, "obs-websocket not found; SonicMorph Vendor API inactive.");
		return;
	}

	g_vendor = obs_websocket_register_vendor(kVendorName);
	if (!g_vendor) {
		obs_log(LOG_WARNING, "Failed to register obs-websocket vendor '%s'.", kVendorName);
		return;
	}

	struct RequestEntry {
		const char *name;
		obs_websocket_request_callback_function handler;
	};
	const std::array<RequestEntry, 14> entries = {{
		{"GetState", handle_get_state},
		{"ListPresets", handle_list_presets},
		{"SetPreset", handle_set_preset},
		{"SetMode", handle_set_mode},
		{"NextMode", handle_next_mode},
		{"SetAutoMorph", handle_set_auto_morph},
		{"SetColors", handle_set_colors},
		{"SetPalette", handle_set_palette},
		{"SetLogo", handle_set_logo},
		{"ClearLogo", handle_clear_logo},
		{"SetShape", handle_set_shape},
		{"SetReactivity", handle_set_reactivity},
		{"TriggerBurst", handle_trigger_burst},
		{"Randomize", handle_randomize},
	}};

	size_t registeredCount = 0;
	for (const auto &entry : entries) {
		if (obs_websocket_vendor_register_request(g_vendor, entry.name, entry.handler, nullptr))
			++registeredCount;
		else
			obs_log(LOG_WARNING, "Failed to register vendor request '%s.%s'.", kVendorName, entry.name);
	}

	obs_log(LOG_INFO, "Registered obs-websocket vendor '%s' (API v%u) with %zu/%zu requests.", kVendorName, apiVer,
		registeredCount, entries.size());
}

void ws_vendor_shutdown()
{
	g_shuttingDown.store(true, std::memory_order_release);

	std::lock_guard<std::mutex> lock(g_wsMutex);
	if (!g_vendor)
		return;

	for (const char *reqName : kRequestNames) {
		obs_websocket_vendor_unregister_request(g_vendor, reqName);
	}
	g_vendor = nullptr;
	obs_log(LOG_INFO, "Unregistered obs-websocket vendor '%s' on scripting shutdown.", kVendorName);
}

void ws_vendor_emit_mode_changed(const std::string &sourceName, const std::string &modeId)
{
	if (g_shuttingDown.load(std::memory_order_acquire))
		return;
	obs_data_t *data = obs_data_create();
	obs_data_set_string(data, "sourceName", sourceName.c_str());
	obs_data_set_string(data, "mode", modeId.c_str());
	emit_vendor_event_and_release("ModeChanged", data);
}

void ws_vendor_emit_preset_changed(const std::string &sourceName, const std::string &presetName)
{
	if (g_shuttingDown.load(std::memory_order_acquire))
		return;
	obs_data_t *data = obs_data_create();
	obs_data_set_string(data, "sourceName", sourceName.c_str());
	obs_data_set_string(data, "preset", presetName.c_str());
	emit_vendor_event_and_release("PresetChanged", data);
}

void ws_vendor_emit_burst_triggered(const std::string &sourceName, const std::string &effectId,
				    const std::string &hexColor)
{
	if (g_shuttingDown.load(std::memory_order_acquire))
		return;
	obs_data_t *data = obs_data_create();
	obs_data_set_string(data, "sourceName", sourceName.c_str());
	obs_data_set_string(data, "effect", effectId.c_str());
	obs_data_set_string(data, "color", hexColor.c_str());
	emit_vendor_event_and_release("BurstTriggered", data);
}

void ws_vendor_emit_logo_changed(const std::string &sourceName, const std::string &logoPath)
{
	if (g_shuttingDown.load(std::memory_order_acquire))
		return;
	obs_data_t *data = obs_data_create();
	obs_data_set_string(data, "sourceName", sourceName.c_str());
	obs_data_set_string(data, "logoPath", logoPath.c_str());
	emit_vendor_event_and_release("LogoChanged", data);
}

} // namespace sonicmorph
