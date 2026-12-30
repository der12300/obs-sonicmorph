/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#include "obs/sonicmorph_source.hpp"

#include "core/dsp_engine.hpp"
#include "core/morph_director.hpp"
#include "core/settings_model.hpp"
#include "obs/audio_capture.hpp"
#include "obs/logo_loader.hpp"
#include "plugin-support.h"
#include "ws/ws_vendor.hpp"

#include <graphics/graphics.h>
#include <graphics/vec2.h>
#include <graphics/vec4.h>
#include <obs-missing-files.h>
#include <obs-module.h>
#include <util/platform.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <random>
#include <string>
#include <vector>

namespace sonicmorph {

namespace {

constexpr const char *kSourceId = "sonicmorph_source";

float srgb_channel_to_linear(float c)
{
	const float clamped = std::clamp(c, 0.0f, 1.0f);
	if (clamped <= 0.04045f)
		return clamped / 12.92f;
	return std::pow((clamped + 0.055f) / 1.055f, 2.4f);
}

struct vec4 make_linear_color_vec4(const ColorRgba &c)
{
	struct vec4 out;
	vec4_set(&out, srgb_channel_to_linear(c.r), srgb_channel_to_linear(c.g), srgb_channel_to_linear(c.b),
		 std::clamp(c.a, 0.0f, 1.0f));
	return out;
}

std::string safe_source_name(const obs_source_t *source)
{
	if (!source)
		return {};
	const char *n = obs_source_get_name(source);
	return n ? std::string(n) : std::string();
}

std::string safe_source_uuid(const obs_source_t *source)
{
	if (!source)
		return {};
	const char *u = obs_source_get_uuid(source);
	return u ? std::string(u) : std::string();
}

std::string trim_copy(const std::string &s)
{
	size_t start = 0;
	while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n'))
		++start;
	size_t end = s.size();
	while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n'))
		--end;
	return s.substr(start, end - start);
}

SonicConfig config_from_settings(obs_data_t *settings)
{
	SonicConfig cfg;
	if (!settings) {
		cfg.clamp();
		return cfg;
	}

	cfg.width = static_cast<uint32_t>(obs_data_get_int(settings, keys::kWidth));
	cfg.height = static_cast<uint32_t>(obs_data_get_int(settings, keys::kHeight));
	cfg.renderScale = static_cast<float>(obs_data_get_double(settings, keys::kRenderScale));
	cfg.hdr16f = obs_data_get_bool(settings, keys::kHdr16f);
	cfg.rtxLowLoadMode = obs_data_get_bool(settings, keys::kRtxLowLoad);

	const char *audioUuid = obs_data_get_string(settings, keys::kAudioSourceUuid);
	cfg.audioSourceUuid = audioUuid ? std::string(audioUuid) : std::string();
	cfg.mixTrack = static_cast<int>(obs_data_get_int(settings, keys::kMixTrack));
	cfg.followSourceVolume = obs_data_get_bool(settings, keys::kFollowVolume);
	cfg.sensitivity = static_cast<float>(obs_data_get_double(settings, keys::kSensitivity));
	cfg.bassBoost = static_cast<float>(obs_data_get_double(settings, keys::kBassBoost));
	cfg.smoothing = static_cast<float>(obs_data_get_double(settings, keys::kSmoothing));

	cfg.visualMode = static_cast<VisualMode>(static_cast<int>(obs_data_get_int(settings, keys::kVisualMode)));
	cfg.autoMorph = obs_data_get_bool(settings, keys::kAutoMorph);
	cfg.morphIntervalSec = static_cast<float>(obs_data_get_double(settings, keys::kMorphInterval));
	cfg.morphTransitionSec = static_cast<float>(obs_data_get_double(settings, keys::kMorphTransition));
	cfg.motionSpeed = static_cast<float>(obs_data_get_double(settings, keys::kMotionSpeed));
	cfg.feedbackStrength = static_cast<float>(obs_data_get_double(settings, keys::kFeedbackStrength));
	cfg.bgOpacity = static_cast<float>(obs_data_get_double(settings, keys::kBgOpacity));

	cfg.palettePreset =
		static_cast<PalettePreset>(static_cast<int>(obs_data_get_int(settings, keys::kPalettePreset)));
	const uint32_t c1 = static_cast<uint32_t>(obs_data_get_int(settings, keys::kPrimaryColor)) | 0xFF000000u;
	const uint32_t c2 = static_cast<uint32_t>(obs_data_get_int(settings, keys::kSecondaryColor)) | 0xFF000000u;
	const uint32_t c3 = static_cast<uint32_t>(obs_data_get_int(settings, keys::kAccentColor)) | 0xFF000000u;
	cfg.primaryColor = abgr_to_rgba(c1);
	cfg.secondaryColor = abgr_to_rgba(c2);
	cfg.accentColor = abgr_to_rgba(c3);
	cfg.autoHueDrift = obs_data_get_bool(settings, keys::kAutoHueDrift);

	const char *logoPath = obs_data_get_string(settings, keys::kLogoPath);
	cfg.logoPath = logoPath ? std::string(logoPath) : std::string();
	cfg.logoScale = static_cast<float>(obs_data_get_double(settings, keys::kLogoScale));
	cfg.logoOpacity = static_cast<float>(obs_data_get_double(settings, keys::kLogoOpacity));
	cfg.logoOffsetX = static_cast<float>(obs_data_get_double(settings, keys::kLogoOffsetX));
	cfg.logoOffsetY = static_cast<float>(obs_data_get_double(settings, keys::kLogoOffsetY));
	cfg.logoReactMode =
		static_cast<LogoReactMode>(static_cast<int>(obs_data_get_int(settings, keys::kLogoReactMode)));
	cfg.logoBlendMode =
		static_cast<LogoBlendMode>(static_cast<int>(obs_data_get_int(settings, keys::kLogoBlendMode)));
	cfg.logoGlowIntensity = static_cast<float>(obs_data_get_double(settings, keys::kLogoGlow));

	cfg.shapeMode = static_cast<ShapeMode>(static_cast<int>(obs_data_get_int(settings, keys::kShapeMode)));
	cfg.shapeType = static_cast<ShapeType>(static_cast<int>(obs_data_get_int(settings, keys::kShapeType)));
	cfg.shapeScale = static_cast<float>(obs_data_get_double(settings, keys::kShapeScale));
	cfg.shapeGlow = static_cast<float>(obs_data_get_double(settings, keys::kShapeGlow));

	const char *activePreset = obs_data_get_string(settings, keys::kActivePreset);
	cfg.activePreset = activePreset ? std::string(activePreset) : std::string();

	cfg.clamp();
	return cfg;
}

void config_to_settings(const SonicConfig &cfg, obs_data_t *settings)
{
	if (!settings)
		return;

	obs_data_set_int(settings, keys::kWidth, static_cast<long long>(cfg.width));
	obs_data_set_int(settings, keys::kHeight, static_cast<long long>(cfg.height));
	obs_data_set_double(settings, keys::kRenderScale, static_cast<double>(cfg.renderScale));
	obs_data_set_bool(settings, keys::kHdr16f, cfg.hdr16f);
	obs_data_set_bool(settings, keys::kRtxLowLoad, cfg.rtxLowLoadMode);

	obs_data_set_string(settings, keys::kAudioSourceUuid, cfg.audioSourceUuid.c_str());
	obs_data_set_int(settings, keys::kMixTrack, static_cast<long long>(cfg.mixTrack));
	obs_data_set_bool(settings, keys::kFollowVolume, cfg.followSourceVolume);
	obs_data_set_double(settings, keys::kSensitivity, static_cast<double>(cfg.sensitivity));
	obs_data_set_double(settings, keys::kBassBoost, static_cast<double>(cfg.bassBoost));
	obs_data_set_double(settings, keys::kSmoothing, static_cast<double>(cfg.smoothing));

	obs_data_set_int(settings, keys::kVisualMode, static_cast<long long>(static_cast<int>(cfg.visualMode)));
	obs_data_set_bool(settings, keys::kAutoMorph, cfg.autoMorph);
	obs_data_set_double(settings, keys::kMorphInterval, static_cast<double>(cfg.morphIntervalSec));
	obs_data_set_double(settings, keys::kMorphTransition, static_cast<double>(cfg.morphTransitionSec));
	obs_data_set_double(settings, keys::kMotionSpeed, static_cast<double>(cfg.motionSpeed));
	obs_data_set_double(settings, keys::kFeedbackStrength, static_cast<double>(cfg.feedbackStrength));
	obs_data_set_double(settings, keys::kBgOpacity, static_cast<double>(cfg.bgOpacity));

	obs_data_set_int(settings, keys::kPalettePreset, static_cast<long long>(static_cast<int>(cfg.palettePreset)));
	obs_data_set_int(settings, keys::kPrimaryColor, static_cast<long long>(rgba_to_abgr(cfg.primaryColor)));
	obs_data_set_int(settings, keys::kSecondaryColor, static_cast<long long>(rgba_to_abgr(cfg.secondaryColor)));
	obs_data_set_int(settings, keys::kAccentColor, static_cast<long long>(rgba_to_abgr(cfg.accentColor)));
	obs_data_set_bool(settings, keys::kAutoHueDrift, cfg.autoHueDrift);

	obs_data_set_string(settings, keys::kLogoPath, cfg.logoPath.c_str());
	obs_data_set_double(settings, keys::kLogoScale, static_cast<double>(cfg.logoScale));
	obs_data_set_double(settings, keys::kLogoOpacity, static_cast<double>(cfg.logoOpacity));
	obs_data_set_double(settings, keys::kLogoOffsetX, static_cast<double>(cfg.logoOffsetX));
	obs_data_set_double(settings, keys::kLogoOffsetY, static_cast<double>(cfg.logoOffsetY));
	obs_data_set_int(settings, keys::kLogoReactMode, static_cast<long long>(static_cast<int>(cfg.logoReactMode)));
	obs_data_set_int(settings, keys::kLogoBlendMode, static_cast<long long>(static_cast<int>(cfg.logoBlendMode)));
	obs_data_set_double(settings, keys::kLogoGlow, static_cast<double>(cfg.logoGlowIntensity));

	obs_data_set_int(settings, keys::kShapeMode, static_cast<long long>(static_cast<int>(cfg.shapeMode)));
	obs_data_set_int(settings, keys::kShapeType, static_cast<long long>(static_cast<int>(cfg.shapeType)));
	obs_data_set_double(settings, keys::kShapeScale, static_cast<double>(cfg.shapeScale));
	obs_data_set_double(settings, keys::kShapeGlow, static_cast<double>(cfg.shapeGlow));

	obs_data_set_string(settings, keys::kActivePreset, cfg.activePreset.c_str());
}

struct SonicMorphSource {
	obs_source_t *source = nullptr;

	// Protected by stateMutex (shared with Dock / obs-websocket threads)
	mutable std::mutex stateMutex;
	SonicConfig config;
	SonicSourceTelemetry telemetry;
	std::vector<BurstRequest> pendingBursts;
	bool pendingMorphTrigger = false;
	std::optional<VisualMode> pendingMorphTarget;
	float pendingMorphDuration = 2.5f;
	bool configChangedSinceTick = false;

	std::atomic<bool> showing{true};
	std::atomic<bool> active{false};
	std::atomic<int> renderAliveTicks{60};
	std::atomic<uint32_t> cachedWidth{1920};
	std::atomic<uint32_t> cachedHeight{1080};

	// Audio capture & DSP / Morph state (ticked on OBS video thread)
	AudioCapture audioCapture;
	SonicDspEngine dsp;
	MorphDirector morph;
	AsyncLogoLoader logoLoader;

	AudioFeatures latestAudio{};
	MorphFrameState latestMorph{};
	std::array<float, AudioFeatures::kTexWidth * AudioFeatures::kTexHeight> gpuAudioUploadBuf{};
	bool audioTexDirty = true;

	// GPU resources (owned strictly by OBS graphics context)
	gs_effect_t *canvasEffect = nullptr;
	gs_eparam_t *pCanvasAudioTex = nullptr;
	gs_eparam_t *pCanvasResolution = nullptr;
	gs_eparam_t *pCanvasTimeParams = nullptr;
	gs_eparam_t *pCanvasAudioParams = nullptr;
	gs_eparam_t *pCanvasAudioExtra = nullptr;
	gs_eparam_t *pCanvasMorphParams = nullptr;
	gs_eparam_t *pCanvasColorPrimary = nullptr;
	gs_eparam_t *pCanvasColorSecondary = nullptr;
	gs_eparam_t *pCanvasColorAccent = nullptr;
	gs_eparam_t *pCanvasBurstParams = nullptr;
	gs_eparam_t *pCanvasBurstColor = nullptr;

	gs_effect_t *feedbackEffect = nullptr;
	gs_eparam_t *pFbCurrentTex = nullptr;
	gs_eparam_t *pFbPrevTex = nullptr;
	gs_eparam_t *pFbParams = nullptr;
	gs_eparam_t *pFbResolution = nullptr;

	gs_effect_t *overlayEffect = nullptr;
	gs_eparam_t *pOvBaseTex = nullptr;
	gs_eparam_t *pOvLogoTex = nullptr;
	gs_eparam_t *pOvAudioTex = nullptr;
	gs_eparam_t *pOvResolution = nullptr;
	gs_eparam_t *pOvLogoParams = nullptr;
	gs_eparam_t *pOvLogoTransform = nullptr;
	gs_eparam_t *pOvLogoModes = nullptr;
	gs_eparam_t *pOvShapeParams = nullptr;
	gs_eparam_t *pOvTimeAudio = nullptr;
	gs_eparam_t *pOvColorPrimary = nullptr;
	gs_eparam_t *pOvColorSecondary = nullptr;
	gs_eparam_t *pOvColorAccent = nullptr;

	gs_texture_t *audioTex = nullptr;
	gs_texture_t *fallbackTransparentTex = nullptr;
	gs_texrender_t *canvasTarget = nullptr;
	gs_texrender_t *fbTarget[2] = {nullptr, nullptr};
	int fbReadIdx = 0;
	bool fbInitialized = false;
	enum gs_color_format allocFormat = GS_RGBA;
	uint32_t allocInternalW = 0;
	uint32_t allocInternalH = 0;

	bool effectsAttempted = false;
};

gs_effect_t *load_module_effect(const char *relativePath)
{
	char *fullPath = obs_module_file(relativePath);
	if (!fullPath) {
		obs_log(LOG_ERROR, "Failed to locate effect file '%s'", relativePath);
		return nullptr;
	}

	char *errorString = nullptr;
	gs_effect_t *fx = gs_effect_create_from_file(fullPath, &errorString);
	if (!fx) {
		obs_log(LOG_ERROR, "Failed to compile effect '%s': %s", fullPath,
			errorString ? errorString : "(no error text)");
	}
	if (errorString)
		bfree(errorString);
	bfree(fullPath);
	return fx;
}

void init_gpu_resources(SonicMorphSource *ctx)
{
	if (!ctx || ctx->effectsAttempted)
		return;
	ctx->effectsAttempted = true;

	ctx->canvasEffect = load_module_effect("effects/sonicmorph_canvas.effect");
	if (ctx->canvasEffect) {
		ctx->pCanvasAudioTex = gs_effect_get_param_by_name(ctx->canvasEffect, "audio_tex");
		ctx->pCanvasResolution = gs_effect_get_param_by_name(ctx->canvasEffect, "resolution");
		ctx->pCanvasTimeParams = gs_effect_get_param_by_name(ctx->canvasEffect, "time_params");
		ctx->pCanvasAudioParams = gs_effect_get_param_by_name(ctx->canvasEffect, "audio_params");
		ctx->pCanvasAudioExtra = gs_effect_get_param_by_name(ctx->canvasEffect, "audio_extra");
		ctx->pCanvasMorphParams = gs_effect_get_param_by_name(ctx->canvasEffect, "morph_params");
		ctx->pCanvasColorPrimary = gs_effect_get_param_by_name(ctx->canvasEffect, "color_primary");
		ctx->pCanvasColorSecondary = gs_effect_get_param_by_name(ctx->canvasEffect, "color_secondary");
		ctx->pCanvasColorAccent = gs_effect_get_param_by_name(ctx->canvasEffect, "color_accent");
		ctx->pCanvasBurstParams = gs_effect_get_param_by_name(ctx->canvasEffect, "burst_params");
		ctx->pCanvasBurstColor = gs_effect_get_param_by_name(ctx->canvasEffect, "burst_color");
	}

	ctx->feedbackEffect = load_module_effect("effects/sonicmorph_feedback.effect");
	if (ctx->feedbackEffect) {
		ctx->pFbCurrentTex = gs_effect_get_param_by_name(ctx->feedbackEffect, "current_tex");
		ctx->pFbPrevTex = gs_effect_get_param_by_name(ctx->feedbackEffect, "prev_tex");
		ctx->pFbParams = gs_effect_get_param_by_name(ctx->feedbackEffect, "feedback_params");
		ctx->pFbResolution = gs_effect_get_param_by_name(ctx->feedbackEffect, "resolution");
	}

	ctx->overlayEffect = load_module_effect("effects/sonicmorph_overlay.effect");
	if (ctx->overlayEffect) {
		ctx->pOvBaseTex = gs_effect_get_param_by_name(ctx->overlayEffect, "base_tex");
		ctx->pOvLogoTex = gs_effect_get_param_by_name(ctx->overlayEffect, "logo_tex");
		ctx->pOvAudioTex = gs_effect_get_param_by_name(ctx->overlayEffect, "audio_tex");
		ctx->pOvResolution = gs_effect_get_param_by_name(ctx->overlayEffect, "resolution");
		ctx->pOvLogoParams = gs_effect_get_param_by_name(ctx->overlayEffect, "logo_params");
		ctx->pOvLogoTransform = gs_effect_get_param_by_name(ctx->overlayEffect, "logo_transform");
		ctx->pOvLogoModes = gs_effect_get_param_by_name(ctx->overlayEffect, "logo_modes");
		ctx->pOvShapeParams = gs_effect_get_param_by_name(ctx->overlayEffect, "shape_params");
		ctx->pOvTimeAudio = gs_effect_get_param_by_name(ctx->overlayEffect, "time_audio");
		ctx->pOvColorPrimary = gs_effect_get_param_by_name(ctx->overlayEffect, "color_primary");
		ctx->pOvColorSecondary = gs_effect_get_param_by_name(ctx->overlayEffect, "color_secondary");
		ctx->pOvColorAccent = gs_effect_get_param_by_name(ctx->overlayEffect, "color_accent");
	}

	ctx->audioTex = gs_texture_create(static_cast<uint32_t>(AudioFeatures::kTexWidth),
					  static_cast<uint32_t>(AudioFeatures::kTexHeight), GS_R32F, 1, nullptr,
					  GS_DYNAMIC);

	const uint8_t zeroPixel[4] = {0, 0, 0, 0};
	const uint8_t *zeroPtr = zeroPixel;
	ctx->fallbackTransparentTex = gs_texture_create(1, 1, GS_RGBA, 1, &zeroPtr, 0);

	obs_log(LOG_INFO, "GPU resources initialized (canvas=%s, feedback=%s, overlay=%s, audioTex=%s)",
		ctx->canvasEffect ? "ok" : "FAILED", ctx->feedbackEffect ? "ok" : "FAILED",
		ctx->overlayEffect ? "ok" : "FAILED", ctx->audioTex ? "ok" : "FAILED");
}

void ensure_render_targets(SonicMorphSource *ctx, uint32_t intW, uint32_t intH, enum gs_color_format fmt)
{
	const bool formatChanged = (ctx->canvasTarget == nullptr) || (ctx->allocFormat != fmt);
	if (formatChanged) {
		if (ctx->canvasTarget) {
			gs_texrender_destroy(ctx->canvasTarget);
			ctx->canvasTarget = nullptr;
		}
		for (int i = 0; i < 2; ++i) {
			if (ctx->fbTarget[i]) {
				gs_texrender_destroy(ctx->fbTarget[i]);
				ctx->fbTarget[i] = nullptr;
			}
		}

		ctx->canvasTarget = gs_texrender_create(fmt, GS_ZS_NONE);
		ctx->fbTarget[0] = gs_texrender_create(fmt, GS_ZS_NONE);
		ctx->fbTarget[1] = gs_texrender_create(fmt, GS_ZS_NONE);
		ctx->allocFormat = fmt;
		ctx->fbInitialized = false;
	}

	if (ctx->allocInternalW != intW || ctx->allocInternalH != intH) {
		ctx->allocInternalW = intW;
		ctx->allocInternalH = intH;
		ctx->fbInitialized = false;
	}
}

void destroy_gpu_resources(SonicMorphSource *ctx)
{
	if (!ctx)
		return;

	ctx->logoLoader.destroy_gpu();

	if (ctx->canvasTarget) {
		gs_texrender_destroy(ctx->canvasTarget);
		ctx->canvasTarget = nullptr;
	}
	for (int i = 0; i < 2; ++i) {
		if (ctx->fbTarget[i]) {
			gs_texrender_destroy(ctx->fbTarget[i]);
			ctx->fbTarget[i] = nullptr;
		}
	}
	if (ctx->audioTex) {
		gs_texture_destroy(ctx->audioTex);
		ctx->audioTex = nullptr;
	}
	if (ctx->fallbackTransparentTex) {
		gs_texture_destroy(ctx->fallbackTransparentTex);
		ctx->fallbackTransparentTex = nullptr;
	}
	if (ctx->canvasEffect) {
		gs_effect_destroy(ctx->canvasEffect);
		ctx->canvasEffect = nullptr;
	}
	if (ctx->feedbackEffect) {
		gs_effect_destroy(ctx->feedbackEffect);
		ctx->feedbackEffect = nullptr;
	}
	if (ctx->overlayEffect) {
		gs_effect_destroy(ctx->overlayEffect);
		ctx->overlayEffect = nullptr;
	}
}

/* ---------------- Thread-Safe Registry State ---------------- */

struct RegistryEntry {
	SonicMorphSource *ctx = nullptr;
	obs_weak_source_t *weakSource = nullptr;
};

struct RegistryState {
	mutable std::mutex regMutex;
	std::vector<RegistryEntry> entries;

	mutable std::mutex listenerMutex;
	std::function<void(const std::string &)> changeListener;

	mutable std::mutex presetMutex;
	bool userPresetsLoaded = false;
	std::vector<NamedPreset> userPresets;

	void ensure_presets_loaded_locked()
	{
		if (userPresetsLoaded)
			return;
		userPresetsLoaded = true;

		char *filePath = obs_module_config_path("presets.json");
		if (!filePath)
			return;

		if (os_file_exists(filePath)) {
			char *jsonText = os_quick_read_utf8_file(filePath);
			if (jsonText) {
				userPresets = deserialize_presets_json(jsonText);
				for (auto &p : userPresets) {
					p.builtin = false;
					p.config.clamp();
				}
				bfree(jsonText);
			}
		}
		bfree(filePath);
	}

	bool persist_user_presets_locked() const
	{
		char *dirPath = obs_module_config_path("");
		if (dirPath) {
			os_mkdirs(dirPath);
			bfree(dirPath);
		}

		char *filePath = obs_module_config_path("presets.json");
		if (!filePath)
			return false;

		const std::string json = serialize_presets_json(userPresets);
		const bool ok = os_quick_write_utf8_file_safe(filePath, json.c_str(), json.size(), false, ".tmp",
							       ".bak");
		bfree(filePath);
		return ok;
	}

	// Finds a live source matching targetName (or first showing / first live source if empty).
	// Returns an incremented strong obs_source_t* reference that the caller MUST release.
	bool acquire_target_locked(const std::string &targetName, SonicMorphSource *&ctxOut,
				   obs_source_t *&strongRefOut, std::string &resolvedNameOut) const
	{
		ctxOut = nullptr;
		strongRefOut = nullptr;
		resolvedNameOut.clear();

		SonicMorphSource *fallbackCtx = nullptr;
		obs_source_t *fallbackRef = nullptr;
		std::string fallbackName;

		for (const auto &entry : entries) {
			if (!entry.ctx || !entry.weakSource)
				continue;

			obs_source_t *ref = obs_weak_source_get_source(entry.weakSource);
			if (!ref)
				continue;

			const std::string name = safe_source_name(ref);
			if (targetName.empty()) {
				if (entry.ctx->showing.load(std::memory_order_relaxed)) {
					if (fallbackRef)
						obs_source_release(fallbackRef);
					ctxOut = entry.ctx;
					strongRefOut = ref;
					resolvedNameOut = name;
					return true;
				}
				if (!fallbackRef) {
					fallbackCtx = entry.ctx;
					fallbackRef = ref;
					fallbackName = name;
				} else {
					obs_source_release(ref);
				}
			} else if (name == targetName) {
				if (fallbackRef)
					obs_source_release(fallbackRef);
				ctxOut = entry.ctx;
				strongRefOut = ref;
				resolvedNameOut = name;
				return true;
			} else {
				obs_source_release(ref);
			}
		}

		if (fallbackRef) {
			ctxOut = fallbackCtx;
			strongRefOut = fallbackRef;
			resolvedNameOut = fallbackName;
			return true;
		}

		return false;
	}
};

RegistryState &registry_state()
{
	static RegistryState state;
	return state;
}

/* ---------------- OBS Source Callbacks ---------------- */

static const char *sonicmorph_get_name(void *unused)
{
	UNUSED_PARAMETER(unused);
	return obs_module_text("SonicMorph.SourceName");
}

static uint32_t sonicmorph_get_width(void *data)
{
	const auto *ctx = static_cast<const SonicMorphSource *>(data);
	return ctx ? ctx->cachedWidth.load(std::memory_order_relaxed) : 1920u;
}

static uint32_t sonicmorph_get_height(void *data)
{
	const auto *ctx = static_cast<const SonicMorphSource *>(data);
	return ctx ? ctx->cachedHeight.load(std::memory_order_relaxed) : 1080u;
}

static void sonicmorph_defaults(obs_data_t *settings)
{
	SonicConfig def;
	def.clamp();

	obs_data_set_default_int(settings, keys::kWidth, static_cast<long long>(def.width));
	obs_data_set_default_int(settings, keys::kHeight, static_cast<long long>(def.height));
	obs_data_set_default_double(settings, keys::kRenderScale, static_cast<double>(def.renderScale));
	obs_data_set_default_bool(settings, keys::kHdr16f, def.hdr16f);
	obs_data_set_default_bool(settings, keys::kRtxLowLoad, def.rtxLowLoadMode);

	obs_data_set_default_string(settings, keys::kAudioSourceUuid, def.audioSourceUuid.c_str());
	obs_data_set_default_int(settings, keys::kMixTrack, static_cast<long long>(def.mixTrack));
	obs_data_set_default_bool(settings, keys::kFollowVolume, def.followSourceVolume);
	obs_data_set_default_double(settings, keys::kSensitivity, static_cast<double>(def.sensitivity));
	obs_data_set_default_double(settings, keys::kBassBoost, static_cast<double>(def.bassBoost));
	obs_data_set_default_double(settings, keys::kSmoothing, static_cast<double>(def.smoothing));

	obs_data_set_default_int(settings, keys::kVisualMode, static_cast<long long>(static_cast<int>(def.visualMode)));
	obs_data_set_default_bool(settings, keys::kAutoMorph, def.autoMorph);
	obs_data_set_default_double(settings, keys::kMorphInterval, static_cast<double>(def.morphIntervalSec));
	obs_data_set_default_double(settings, keys::kMorphTransition, static_cast<double>(def.morphTransitionSec));
	obs_data_set_default_double(settings, keys::kMotionSpeed, static_cast<double>(def.motionSpeed));
	obs_data_set_default_double(settings, keys::kFeedbackStrength, static_cast<double>(def.feedbackStrength));
	obs_data_set_default_double(settings, keys::kBgOpacity, static_cast<double>(def.bgOpacity));

	obs_data_set_default_int(settings, keys::kPalettePreset,
				 static_cast<long long>(static_cast<int>(def.palettePreset)));
	obs_data_set_default_int(settings, keys::kPrimaryColor, static_cast<long long>(rgba_to_abgr(def.primaryColor)));
	obs_data_set_default_int(settings, keys::kSecondaryColor,
				 static_cast<long long>(rgba_to_abgr(def.secondaryColor)));
	obs_data_set_default_int(settings, keys::kAccentColor, static_cast<long long>(rgba_to_abgr(def.accentColor)));
	obs_data_set_default_bool(settings, keys::kAutoHueDrift, def.autoHueDrift);

	obs_data_set_default_string(settings, keys::kLogoPath, def.logoPath.c_str());
	obs_data_set_default_double(settings, keys::kLogoScale, static_cast<double>(def.logoScale));
	obs_data_set_default_double(settings, keys::kLogoOpacity, static_cast<double>(def.logoOpacity));
	obs_data_set_default_double(settings, keys::kLogoOffsetX, static_cast<double>(def.logoOffsetX));
	obs_data_set_default_double(settings, keys::kLogoOffsetY, static_cast<double>(def.logoOffsetY));
	obs_data_set_default_int(settings, keys::kLogoReactMode,
				 static_cast<long long>(static_cast<int>(def.logoReactMode)));
	obs_data_set_default_int(settings, keys::kLogoBlendMode,
				 static_cast<long long>(static_cast<int>(def.logoBlendMode)));
	obs_data_set_default_double(settings, keys::kLogoGlow, static_cast<double>(def.logoGlowIntensity));

	obs_data_set_default_int(settings, keys::kShapeMode, static_cast<long long>(static_cast<int>(def.shapeMode)));
	obs_data_set_default_int(settings, keys::kShapeType, static_cast<long long>(static_cast<int>(def.shapeType)));
	obs_data_set_default_double(settings, keys::kShapeScale, static_cast<double>(def.shapeScale));
	obs_data_set_default_double(settings, keys::kShapeGlow, static_cast<double>(def.shapeGlow));

	obs_data_set_default_string(settings, keys::kActivePreset, def.activePreset.c_str());
}

static void sonicmorph_update(void *data, obs_data_t *settings)
{
	auto *ctx = static_cast<SonicMorphSource *>(data);
	if (!ctx || !settings)
		return;

	SonicConfig nextCfg = config_from_settings(settings);
	std::string oldLogoPath;
	{
		std::lock_guard<std::mutex> lock(ctx->stateMutex);
		oldLogoPath = ctx->config.logoPath;
		ctx->config = nextCfg;
		ctx->configChangedSinceTick = true;
	}

	ctx->cachedWidth.store(nextCfg.width, std::memory_order_relaxed);
	ctx->cachedHeight.store(nextCfg.height, std::memory_order_relaxed);

	ctx->audioCapture.configure(nextCfg.audioSourceUuid, nextCfg.mixTrack, nextCfg.followSourceVolume);
	ctx->logoLoader.request_load(nextCfg.logoPath);

	const std::string srcName = safe_source_name(ctx->source);
	if (oldLogoPath != nextCfg.logoPath) {
		ws_vendor_emit_logo_changed(srcName, nextCfg.logoPath);
	}
	SonicSourceRegistry::instance().notify_external_change(srcName);
}

static void *sonicmorph_create(obs_data_t *settings, obs_source_t *source)
{
	auto *ctx = new SonicMorphSource();
	ctx->source = source;
	ctx->showing.store(obs_source_showing(source), std::memory_order_relaxed);

	SonicConfig initialCfg = config_from_settings(settings);
	{
		std::lock_guard<std::mutex> lock(ctx->stateMutex);
		ctx->config = initialCfg;
	}
	ctx->cachedWidth.store(initialCfg.width, std::memory_order_relaxed);
	ctx->cachedHeight.store(initialCfg.height, std::memory_order_relaxed);

	ctx->dsp.set_sample_rate(ctx->audioCapture.sample_rate());
	ctx->morph.reset(initialCfg);
	ctx->latestMorph = ctx->morph.state();

	obs_enter_graphics();
	init_gpu_resources(ctx);
	obs_leave_graphics();

	ctx->audioCapture.configure(initialCfg.audioSourceUuid, initialCfg.mixTrack, initialCfg.followSourceVolume);
	ctx->logoLoader.request_load(initialCfg.logoPath, true);

	SonicSourceRegistry::instance().register_instance(ctx);
	SonicSourceRegistry::instance().notify_external_change(safe_source_name(source));
	return ctx;
}

static void sonicmorph_destroy(void *data)
{
	auto *ctx = static_cast<SonicMorphSource *>(data);
	if (!ctx)
		return;

	SonicSourceRegistry::instance().unregister_instance(ctx);
	SonicSourceRegistry::instance().notify_external_change("");

	ctx->audioCapture.detach();
	ctx->logoLoader.shutdown();

	obs_enter_graphics();
	destroy_gpu_resources(ctx);
	obs_leave_graphics();

	delete ctx;
}

static void sonicmorph_show(void *data)
{
	auto *ctx = static_cast<SonicMorphSource *>(data);
	if (ctx)
		ctx->showing.store(true, std::memory_order_relaxed);
}

static void sonicmorph_hide(void *data)
{
	auto *ctx = static_cast<SonicMorphSource *>(data);
	if (ctx)
		ctx->showing.store(false, std::memory_order_relaxed);
}

static void sonicmorph_activate(void *data)
{
	auto *ctx = static_cast<SonicMorphSource *>(data);
	if (ctx) {
		ctx->active.store(true, std::memory_order_relaxed);
		ctx->showing.store(true, std::memory_order_relaxed);
	}
}

static void sonicmorph_deactivate(void *data)
{
	auto *ctx = static_cast<SonicMorphSource *>(data);
	if (ctx)
		ctx->active.store(false, std::memory_order_relaxed);
}

static enum gs_color_space sonicmorph_get_color_space(void *data, size_t count,
						      const enum gs_color_space *preferred_spaces)
{
	auto *ctx = static_cast<SonicMorphSource *>(data);
	bool wantHdr = false;
	if (ctx) {
		std::lock_guard<std::mutex> lock(ctx->stateMutex);
		wantHdr = ctx->config.hdr16f;
	}

	if (wantHdr && preferred_spaces != nullptr) {
		for (size_t i = 0; i < count; ++i) {
			if (preferred_spaces[i] == GS_CS_709_EXTENDED || preferred_spaces[i] == GS_CS_709_SCRGB) {
				return GS_CS_709_EXTENDED;
			}
		}
	}

	return GS_CS_SRGB;
}

static void sonicmorph_video_tick(void *data, float seconds)
{
	auto *ctx = static_cast<SonicMorphSource *>(data);
	if (!ctx)
		return;

	const float dtSec = std::clamp(seconds, 0.0f, 0.1f);
	ctx->audioCapture.poll_reconnect(dtSec);

	float drainBuf[AudioCapture::kRingCapacity];
	const size_t drained = ctx->audioCapture.drain(drainBuf, AudioCapture::kRingCapacity);

	int aliveTicks = ctx->renderAliveTicks.load(std::memory_order_relaxed);
	if (aliveTicks > 0) {
		ctx->renderAliveTicks.store(aliveTicks - 1, std::memory_order_relaxed);
	}
	const bool isShowing = ctx->showing.load(std::memory_order_relaxed) ||
			       (ctx->source && obs_source_showing(ctx->source)) || (aliveTicks > 0);
	if (!isShowing) {
		std::lock_guard<std::mutex> lock(ctx->stateMutex);
		ctx->telemetry.isShowing = false;
		ctx->telemetry.hasLogoTexture = ctx->logoLoader.has_texture();
		return;
	}

	SonicConfig cfgCopy;
	std::vector<BurstRequest> burstsToRun;
	bool morphNow = false;
	std::optional<VisualMode> morphTarget;
	float morphDur = 2.5f;
	bool configChanged = false;

	{
		std::lock_guard<std::mutex> lock(ctx->stateMutex);
		cfgCopy = ctx->config;
		configChanged = ctx->configChangedSinceTick;
		ctx->configChangedSinceTick = false;

		if (!ctx->pendingBursts.empty()) {
			burstsToRun.swap(ctx->pendingBursts);
		}
		if (ctx->pendingMorphTrigger) {
			morphNow = true;
			morphTarget = ctx->pendingMorphTarget;
			morphDur = ctx->pendingMorphDuration;
			ctx->pendingMorphTrigger = false;
			ctx->pendingMorphTarget.reset();
		}
	}

	if (configChanged) {
		ctx->morph.sync_config(cfgCopy);
	}
	for (const auto &burst : burstsToRun) {
		ctx->morph.trigger_burst(burst);
	}
	if (morphNow) {
		ctx->morph.trigger_morph(morphTarget, morphDur);
	}

	const uint32_t capSr = ctx->audioCapture.sample_rate();
	if (capSr > 0 && capSr != ctx->dsp.sample_rate()) {
		ctx->dsp.set_sample_rate(capSr);
	}

	DspParams dspParams;
	dspParams.sensitivity = cfgCopy.sensitivity;
	dspParams.bassBoost = cfgCopy.bassBoost;
	dspParams.smoothing = cfgCopy.smoothing;

	ctx->dsp.process(drainBuf, drained, dtSec, dspParams);
	ctx->morph.tick(dtSec, cfgCopy, ctx->dsp.features());

	ctx->latestAudio = ctx->dsp.features();
	ctx->latestMorph = ctx->morph.state();
	ctx->gpuAudioUploadBuf = ctx->latestAudio.gpuTextureData;
	ctx->audioTexDirty = true;

	{
		std::lock_guard<std::mutex> lock(ctx->stateMutex);
		ctx->telemetry.subBass = ctx->latestAudio.subBass;
		ctx->telemetry.bass = ctx->latestAudio.bass;
		ctx->telemetry.mid = ctx->latestAudio.mid;
		ctx->telemetry.high = ctx->latestAudio.high;
		ctx->telemetry.rms = ctx->latestAudio.rms;
		ctx->telemetry.beatPulse = ctx->latestAudio.beatPulse;
		ctx->telemetry.activeModeA = ctx->latestMorph.modeA;
		ctx->telemetry.activeModeB = ctx->latestMorph.modeB;
		ctx->telemetry.modeBlend = ctx->latestMorph.modeBlend;
		ctx->telemetry.hasLogoTexture = ctx->logoLoader.has_texture();
		ctx->telemetry.isShowing = true;
	}

	if (ctx->latestMorph.modeChangedEvent) {
		const std::string srcName = safe_source_name(ctx->source);
		ws_vendor_emit_mode_changed(srcName, visual_mode_to_id(ctx->latestMorph.newActiveMode));
		SonicSourceRegistry::instance().notify_external_change(srcName);
	}
}

static void sonicmorph_video_render(void *data, gs_effect_t *effect)
{
	UNUSED_PARAMETER(effect);
	auto *ctx = static_cast<SonicMorphSource *>(data);
	if (!ctx)
		return;

	// Mark recently rendered so Properties dialog & Studio Mode previews stay ticking smoothly.
	ctx->renderAliveTicks.store(60, std::memory_order_relaxed);

	// Sync any asynchronously decoded logo texture on the graphics thread.
	ctx->logoLoader.sync_gpu();

	if (!ctx->canvasEffect || !ctx->overlayEffect || !ctx->audioTex || !ctx->fallbackTransparentTex)
		return;

	SonicConfig cfg;
	{
		std::lock_guard<std::mutex> lock(ctx->stateMutex);
		cfg = ctx->config;
	}

	const uint32_t outW = (std::max)(64u, cfg.width);
	const uint32_t outH = (std::max)(64u, cfg.height);
	const uint32_t intW = (std::max)(
		64u, static_cast<uint32_t>(std::lround(static_cast<double>(outW) * static_cast<double>(cfg.renderScale))));
	const uint32_t intH = (std::max)(
		64u, static_cast<uint32_t>(std::lround(static_cast<double>(outH) * static_cast<double>(cfg.renderScale))));

	const enum gs_color_format targetFmt = cfg.hdr16f ? GS_RGBA16F : GS_RGBA;
	const enum gs_color_space targetSpace = cfg.hdr16f ? GS_CS_709_EXTENDED : GS_CS_SRGB;

	ensure_render_targets(ctx, intW, intH, targetFmt);
	if (!ctx->canvasTarget)
		return;

	if (ctx->audioTexDirty) {
		gs_texture_set_image(ctx->audioTex, reinterpret_cast<const uint8_t *>(ctx->gpuAudioUploadBuf.data()),
				     static_cast<uint32_t>(AudioFeatures::kTexWidth * sizeof(float)), false);
		ctx->audioTexDirty = false;
	}

	const AudioFeatures &aud = ctx->latestAudio;
	const MorphFrameState &st = ctx->latestMorph;

	const struct vec4 colPrimary = make_linear_color_vec4(st.colorPrimary);
	const struct vec4 colSecondary = make_linear_color_vec4(st.colorSecondary);
	const struct vec4 colAccent = make_linear_color_vec4(st.colorAccent);
	const struct vec4 colBurst = make_linear_color_vec4(st.burstColor);

	const bool previousSrgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);

	struct vec4 clearCol;
	vec4_zero(&clearCol);

	// ------------------------------------------------------------------
	// Pass 1: Procedural sound-reactive canvas at internal renderScale
	// ------------------------------------------------------------------
	gs_texrender_reset(ctx->canvasTarget);
	if (gs_texrender_begin_with_color_space(ctx->canvasTarget, intW, intH, targetSpace)) {
		gs_clear(GS_CLEAR_COLOR, &clearCol, 0.0f, 0);
		gs_ortho(0.0f, static_cast<float>(intW), 0.0f, static_cast<float>(intH), -100.0f, 100.0f);
		gs_blend_state_push();
		gs_enable_blending(false);

		struct vec2 resVec;
		vec2_set(&resVec, static_cast<float>(intW), static_cast<float>(intH));
		struct vec4 timeVec;
		vec4_set(&timeVec, st.elapsedSec, st.wallTimeSec, st.evolutionPhase, st.cameraAngle);
		struct vec4 audioVec;
		vec4_set(&audioVec, aud.subBass, aud.bass, aud.mid, aud.high);
		struct vec4 extraVec;
		vec4_set(&extraVec, aud.rms, aud.beatPulse, aud.spectralCentroid, cfg.bgOpacity);
		struct vec4 morphVec;
		vec4_set(&morphVec, static_cast<float>(st.modeA), static_cast<float>(st.modeB), st.modeBlend,
			 st.symmetryDrift);
		struct vec4 burstVec;
		vec4_set(&burstVec, static_cast<float>(st.burstType), st.burstProgress, st.burstEnvelope,
			 cfg.rtxLowLoadMode ? 1.0f : 0.0f);

		gs_effect_set_texture(ctx->pCanvasAudioTex, ctx->audioTex);
		gs_effect_set_vec2(ctx->pCanvasResolution, &resVec);
		gs_effect_set_vec4(ctx->pCanvasTimeParams, &timeVec);
		gs_effect_set_vec4(ctx->pCanvasAudioParams, &audioVec);
		gs_effect_set_vec4(ctx->pCanvasAudioExtra, &extraVec);
		gs_effect_set_vec4(ctx->pCanvasMorphParams, &morphVec);
		gs_effect_set_vec4(ctx->pCanvasColorPrimary, &colPrimary);
		gs_effect_set_vec4(ctx->pCanvasColorSecondary, &colSecondary);
		gs_effect_set_vec4(ctx->pCanvasColorAccent, &colAccent);
		gs_effect_set_vec4(ctx->pCanvasBurstParams, &burstVec);
		gs_effect_set_vec4(ctx->pCanvasBurstColor, &colBurst);

		while (gs_effect_loop(ctx->canvasEffect, "Draw")) {
			gs_draw_sprite(nullptr, 0, intW, intH);
		}

		gs_blend_state_pop();
		gs_texrender_end(ctx->canvasTarget);
	}

	gs_texture_t *baseTex = gs_texrender_get_texture(ctx->canvasTarget);

	// ------------------------------------------------------------------
	// Pass 2 (optional): Ping-pong trail feedback (skipped in RTX Low-Load)
	// ------------------------------------------------------------------
	const bool runFeedback = (cfg.feedbackStrength > 0.001f) && !cfg.rtxLowLoadMode &&
				 (ctx->feedbackEffect != nullptr) && (ctx->fbTarget[0] != nullptr) &&
				 (ctx->fbTarget[1] != nullptr) && (baseTex != nullptr);

	if (runFeedback) {
		const int writeIdx = 1 - ctx->fbReadIdx;
		gs_texture_t *prevTex =
			ctx->fbInitialized ? gs_texrender_get_texture(ctx->fbTarget[ctx->fbReadIdx]) : baseTex;
		if (!prevTex)
			prevTex = baseTex;

		gs_texrender_reset(ctx->fbTarget[writeIdx]);
		if (gs_texrender_begin_with_color_space(ctx->fbTarget[writeIdx], intW, intH, targetSpace)) {
			gs_clear(GS_CLEAR_COLOR, &clearCol, 0.0f, 0);
			gs_ortho(0.0f, static_cast<float>(intW), 0.0f, static_cast<float>(intH), -100.0f, 100.0f);
			gs_blend_state_push();
			gs_enable_blending(false);

			struct vec2 resVec;
			vec2_set(&resVec, static_cast<float>(intW), static_cast<float>(intH));
			struct vec4 fbVec;
			vec4_set(&fbVec, cfg.feedbackStrength, aud.bass, aud.beatPulse, st.elapsedSec);

			if (cfg.hdr16f) {
				gs_effect_set_texture(ctx->pFbCurrentTex, baseTex);
				gs_effect_set_texture(ctx->pFbPrevTex, prevTex);
			} else {
				gs_effect_set_texture_srgb(ctx->pFbCurrentTex, baseTex);
				gs_effect_set_texture_srgb(ctx->pFbPrevTex, prevTex);
			}
			gs_effect_set_vec4(ctx->pFbParams, &fbVec);
			gs_effect_set_vec2(ctx->pFbResolution, &resVec);

			while (gs_effect_loop(ctx->feedbackEffect, "Draw")) {
				gs_draw_sprite(nullptr, 0, intW, intH);
			}

			gs_blend_state_pop();
			gs_texrender_end(ctx->fbTarget[writeIdx]);

			ctx->fbReadIdx = writeIdx;
			ctx->fbInitialized = true;
			gs_texture_t *fbOut = gs_texrender_get_texture(ctx->fbTarget[ctx->fbReadIdx]);
			if (fbOut)
				baseTex = fbOut;
		}
	} else {
		ctx->fbInitialized = false;
	}

	// ------------------------------------------------------------------
	// Pass 3: Native-resolution SDF shapes + PNG logo overlay to OBS canvas
	// ------------------------------------------------------------------
	if (baseTex) {
		gs_texture_t *logoTex = ctx->logoLoader.texture();
		const bool hasLogo = (logoTex != nullptr);

		bool showShape = false;
		switch (cfg.shapeMode) {
		case ShapeMode::AutoFallback:
			showShape = !hasLogo;
			break;
		case ShapeMode::AlwaysBehindLogo:
		case ShapeMode::ShapesOnly:
			showShape = true;
			break;
		case ShapeMode::Off:
		default:
			showShape = false;
			break;
		}

		const bool drawLogo = hasLogo && (cfg.shapeMode != ShapeMode::ShapesOnly) && (cfg.logoOpacity > 0.001f);

		struct vec2 outResVec;
		vec2_set(&outResVec, static_cast<float>(outW), static_cast<float>(outH));
		struct vec4 logoParamsVec;
		vec4_set(&logoParamsVec, drawLogo ? 1.0f : 0.0f, cfg.logoScale, cfg.logoOpacity, cfg.logoGlowIntensity);
		struct vec4 logoTransformVec;
		vec4_set(&logoTransformVec, cfg.logoOffsetX, cfg.logoOffsetY,
			 drawLogo ? ctx->logoLoader.aspect_ratio() : 1.0f, st.logoExtraSpinRad);
		struct vec4 logoModesVec;
		vec4_set(&logoModesVec, static_cast<float>(static_cast<int>(cfg.logoReactMode)),
			 static_cast<float>(static_cast<int>(cfg.logoBlendMode)), aud.bass, aud.beatPulse);
		struct vec4 shapeParamsVec;
		vec4_set(&shapeParamsVec, showShape ? 1.0f : 0.0f, static_cast<float>(static_cast<int>(cfg.shapeType)),
			 cfg.shapeScale, cfg.shapeGlow);
		struct vec4 timeAudioVec;
		vec4_set(&timeAudioVec, st.elapsedSec, aud.mid, aud.high, aud.rms);

		if (cfg.hdr16f) {
			gs_effect_set_texture(ctx->pOvBaseTex, baseTex);
		} else {
			gs_effect_set_texture_srgb(ctx->pOvBaseTex, baseTex);
		}
		gs_effect_set_texture_srgb(ctx->pOvLogoTex, drawLogo ? logoTex : ctx->fallbackTransparentTex);
		gs_effect_set_texture(ctx->pOvAudioTex, ctx->audioTex);
		gs_effect_set_vec2(ctx->pOvResolution, &outResVec);
		gs_effect_set_vec4(ctx->pOvLogoParams, &logoParamsVec);
		gs_effect_set_vec4(ctx->pOvLogoTransform, &logoTransformVec);
		gs_effect_set_vec4(ctx->pOvLogoModes, &logoModesVec);
		gs_effect_set_vec4(ctx->pOvShapeParams, &shapeParamsVec);
		gs_effect_set_vec4(ctx->pOvTimeAudio, &timeAudioVec);
		gs_effect_set_vec4(ctx->pOvColorPrimary, &colPrimary);
		gs_effect_set_vec4(ctx->pOvColorSecondary, &colSecondary);
		gs_effect_set_vec4(ctx->pOvColorAccent, &colAccent);

		gs_blend_state_push();
		gs_enable_blending(true);
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		while (gs_effect_loop(ctx->overlayEffect, "Draw")) {
			gs_draw_sprite(nullptr, 0, outW, outH);
		}
		gs_blend_state_pop();
	}

	gs_enable_framebuffer_srgb(previousSrgb);
}

/* ---------------- Missing Files Callback ---------------- */

static void sonicmorph_missing_file_cb(void *src, const char *new_path, void *data)
{
	UNUSED_PARAMETER(data);
	auto *ctx = static_cast<SonicMorphSource *>(src);
	if (!ctx || !ctx->source)
		return;

	obs_data_t *settings = obs_source_get_settings(ctx->source);
	if (settings) {
		obs_data_set_string(settings, keys::kLogoPath, new_path ? new_path : "");
		obs_source_update(ctx->source, settings);
		obs_data_release(settings);
	}
}

static obs_missing_files_t *sonicmorph_missing_files(void *data)
{
	auto *ctx = static_cast<SonicMorphSource *>(data);
	obs_missing_files_t *files = obs_missing_files_create();
	if (!ctx || !ctx->source)
		return files;

	std::string logoPath;
	{
		std::lock_guard<std::mutex> lock(ctx->stateMutex);
		logoPath = ctx->config.logoPath;
	}

	if (!logoPath.empty() && !os_file_exists(logoPath.c_str())) {
		obs_log(LOG_INFO, "%s: %s", obs_module_text("SonicMorph.MissingLogoDesc"), logoPath.c_str());
		obs_missing_file_t *mf = obs_missing_file_create(logoPath.c_str(), sonicmorph_missing_file_cb,
								 OBS_MISSING_FILE_SOURCE, ctx->source, nullptr);
		obs_missing_files_add_file(files, mf);
	}

	return files;
}

/* ---------------- Properties UI Helpers ---------------- */

static bool enum_audio_sources_cb(void *param, obs_source_t *src)
{
	auto *listProp = static_cast<obs_property_t *>(param);
	if (!listProp || !src)
		return true;

	if ((obs_source_get_output_flags(src) & OBS_SOURCE_AUDIO) == 0)
		return true;

	const char *name = obs_source_get_name(src);
	const char *uuid = obs_source_get_uuid(src);
	if (name && uuid && uuid[0] != '\0') {
		obs_property_list_add_string(listProp, name, uuid);
	}
	return true;
}

static bool on_palette_modified(obs_properties_t *props, obs_property_t *property, obs_data_t *settings)
{
	UNUSED_PARAMETER(props);
	UNUSED_PARAMETER(property);
	if (!settings)
		return false;

	const int presetInt = static_cast<int>(obs_data_get_int(settings, keys::kPalettePreset));
	const auto preset = static_cast<PalettePreset>(presetInt);
	if (preset == PalettePreset::Custom || preset == PalettePreset::AutoRainbow)
		return false;

	const auto cols = palette_colors(preset, 0.0f);
	obs_data_set_int(settings, keys::kPrimaryColor, static_cast<long long>(rgba_to_abgr(cols[0])));
	obs_data_set_int(settings, keys::kSecondaryColor, static_cast<long long>(rgba_to_abgr(cols[1])));
	obs_data_set_int(settings, keys::kAccentColor, static_cast<long long>(rgba_to_abgr(cols[2])));
	return true;
}

static bool on_btn_morph_now(obs_properties_t *props, obs_property_t *property, void *data)
{
	UNUSED_PARAMETER(props);
	UNUSED_PARAMETER(property);
	auto *ctx = static_cast<SonicMorphSource *>(data);
	if (!ctx || !ctx->source)
		return false;

	float transitionSec = 2.0f;
	{
		std::lock_guard<std::mutex> lock(ctx->stateMutex);
		transitionSec = ctx->config.morphTransitionSec;
	}
	SonicSourceRegistry::instance().force_next_mode(safe_source_name(ctx->source), std::nullopt, transitionSec);
	return false;
}

static bool on_btn_randomize(obs_properties_t *props, obs_property_t *property, void *data)
{
	UNUSED_PARAMETER(props);
	UNUSED_PARAMETER(property);
	auto *ctx = static_cast<SonicMorphSource *>(data);
	if (!ctx || !ctx->source)
		return false;

	SonicSourceRegistry::instance().randomize(safe_source_name(ctx->source));
	return true;
}

static bool on_btn_test_burst(obs_properties_t *props, obs_property_t *property, void *data)
{
	UNUSED_PARAMETER(props);
	UNUSED_PARAMETER(property);
	auto *ctx = static_cast<SonicMorphSource *>(data);
	if (!ctx || !ctx->source)
		return false;

	BurstRequest burst;
	burst.type = BurstType::Shockwave;
	burst.intensity = 1.0f;
	burst.durationSec = 0.85f;
	{
		std::lock_guard<std::mutex> lock(ctx->stateMutex);
		burst.color = ctx->config.accentColor;
		burst.useCustomColor = true;
	}
	SonicSourceRegistry::instance().trigger_burst(safe_source_name(ctx->source), burst);
	return false;
}

static obs_properties_t *sonicmorph_properties(void *data)
{
	UNUSED_PARAMETER(data);
	obs_properties_t *props = obs_properties_create();

	// 1) Canvas & RTX GPU Performance
	obs_properties_t *canvasGroup = obs_properties_create();
	obs_properties_add_int(canvasGroup, keys::kWidth, obs_module_text("SonicMorph.Width"), 64, 3840, 2);
	obs_properties_add_int(canvasGroup, keys::kHeight, obs_module_text("SonicMorph.Height"), 64, 2160, 2);

	obs_property_t *scaleProp = obs_properties_add_list(
		canvasGroup, keys::kRenderScale, obs_module_text("SonicMorph.RenderScale"), OBS_COMBO_TYPE_LIST,
		OBS_COMBO_FORMAT_FLOAT);
	obs_property_list_add_float(scaleProp, obs_module_text("SonicMorph.RenderScale.50"), 0.50);
	obs_property_list_add_float(scaleProp, obs_module_text("SonicMorph.RenderScale.75"), 0.75);
	obs_property_list_add_float(scaleProp, obs_module_text("SonicMorph.RenderScale.100"), 1.00);

	obs_properties_add_bool(canvasGroup, keys::kHdr16f, obs_module_text("SonicMorph.Hdr16f"));
	obs_properties_add_bool(canvasGroup, keys::kRtxLowLoad, obs_module_text("SonicMorph.RtxLowLoad"));
	obs_properties_add_group(props, "group_canvas", obs_module_text("SonicMorph.Group.Canvas"), OBS_GROUP_NORMAL,
				 canvasGroup);

	// 2) Audio Input & DSP Reactivity
	obs_properties_t *audioGroup = obs_properties_create();
	obs_property_t *audioSrcProp = obs_properties_add_list(
		audioGroup, keys::kAudioSourceUuid, obs_module_text("SonicMorph.AudioSource"), OBS_COMBO_TYPE_LIST,
		OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(audioSrcProp, obs_module_text("SonicMorph.AudioSource.MasterMix"), "");
	obs_enum_sources(enum_audio_sources_cb, audioSrcProp);

	obs_property_t *trackProp = obs_properties_add_list(
		audioGroup, keys::kMixTrack, obs_module_text("SonicMorph.MixTrack"), OBS_COMBO_TYPE_LIST,
		OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(trackProp, "1", 0);
	obs_property_list_add_int(trackProp, "2", 1);
	obs_property_list_add_int(trackProp, "3", 2);
	obs_property_list_add_int(trackProp, "4", 3);
	obs_property_list_add_int(trackProp, "5", 4);
	obs_property_list_add_int(trackProp, "6", 5);

	obs_properties_add_bool(audioGroup, keys::kFollowVolume, obs_module_text("SonicMorph.FollowVolume"));
	obs_properties_add_float_slider(audioGroup, keys::kSensitivity, obs_module_text("SonicMorph.Sensitivity"), 0.1,
					4.0, 0.05);
	obs_properties_add_float_slider(audioGroup, keys::kBassBoost, obs_module_text("SonicMorph.BassBoost"), 0.25,
					3.0, 0.05);
	obs_properties_add_float_slider(audioGroup, keys::kSmoothing, obs_module_text("SonicMorph.Smoothing"), 0.05,
					0.95, 0.02);
	obs_properties_add_group(props, "group_audio", obs_module_text("SonicMorph.Group.Audio"), OBS_GROUP_NORMAL,
				 audioGroup);

	// 3) Ever-Changing Visual Engine
	obs_properties_t *visualGroup = obs_properties_create();
	obs_property_t *modeProp = obs_properties_add_list(
		visualGroup, keys::kVisualMode, obs_module_text("SonicMorph.VisualMode"), OBS_COMBO_TYPE_LIST,
		OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(modeProp, obs_module_text("SonicMorph.Mode.AuroraPlasma"),
				  static_cast<long long>(VisualMode::AuroraPlasma));
	obs_property_list_add_int(modeProp, obs_module_text("SonicMorph.Mode.NeonTunnel"),
				  static_cast<long long>(VisualMode::NeonTunnel));
	obs_property_list_add_int(modeProp, obs_module_text("SonicMorph.Mode.KaleidoscopeMandala"),
				  static_cast<long long>(VisualMode::KaleidoscopeMandala));
	obs_property_list_add_int(modeProp, obs_module_text("SonicMorph.Mode.SpectrumHalo"),
				  static_cast<long long>(VisualMode::SpectrumHalo));
	obs_property_list_add_int(modeProp, obs_module_text("SonicMorph.Mode.LiquidFeedback"),
				  static_cast<long long>(VisualMode::LiquidFeedback));

	obs_properties_add_bool(visualGroup, keys::kAutoMorph, obs_module_text("SonicMorph.AutoMorph"));
	obs_properties_add_float_slider(visualGroup, keys::kMorphInterval, obs_module_text("SonicMorph.MorphInterval"),
					4.0, 120.0, 1.0);
	obs_properties_add_float_slider(visualGroup, keys::kMorphTransition,
					obs_module_text("SonicMorph.MorphTransition"), 0.3, 10.0, 0.1);
	obs_properties_add_float_slider(visualGroup, keys::kMotionSpeed, obs_module_text("SonicMorph.MotionSpeed"), 0.1,
					3.0, 0.05);
	obs_properties_add_float_slider(visualGroup, keys::kFeedbackStrength,
					obs_module_text("SonicMorph.FeedbackStrength"), 0.0, 0.88, 0.02);
	obs_properties_add_float_slider(visualGroup, keys::kBgOpacity, obs_module_text("SonicMorph.BgOpacity"), 0.0,
					1.0, 0.02);

	obs_properties_add_button2(visualGroup, "btn_morph_now", obs_module_text("SonicMorph.Btn.MorphNow"),
				   on_btn_morph_now, nullptr);
	obs_properties_add_button2(visualGroup, "btn_randomize", obs_module_text("SonicMorph.Btn.Randomize"),
				   on_btn_randomize, nullptr);
	obs_properties_add_button2(visualGroup, "btn_test_burst", obs_module_text("SonicMorph.Btn.TestBurst"),
				   on_btn_test_burst, nullptr);
	obs_properties_add_group(props, "group_visual", obs_module_text("SonicMorph.Group.Visual"), OBS_GROUP_NORMAL,
				 visualGroup);

	// 4) Colors & Palette
	obs_properties_t *colorsGroup = obs_properties_create();
	obs_property_t *palProp = obs_properties_add_list(
		colorsGroup, keys::kPalettePreset, obs_module_text("SonicMorph.PalettePreset"), OBS_COMBO_TYPE_LIST,
		OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(palProp, obs_module_text("SonicMorph.Palette.CyberNeon"),
				  static_cast<long long>(PalettePreset::CyberNeon));
	obs_property_list_add_int(palProp, obs_module_text("SonicMorph.Palette.SunsetVapor"),
				  static_cast<long long>(PalettePreset::SunsetVapor));
	obs_property_list_add_int(palProp, obs_module_text("SonicMorph.Palette.EmeraldPulse"),
				  static_cast<long long>(PalettePreset::EmeraldPulse));
	obs_property_list_add_int(palProp, obs_module_text("SonicMorph.Palette.SolarFlare"),
				  static_cast<long long>(PalettePreset::SolarFlare));
	obs_property_list_add_int(palProp, obs_module_text("SonicMorph.Palette.ArcticAurora"),
				  static_cast<long long>(PalettePreset::ArcticAurora));
	obs_property_list_add_int(palProp, obs_module_text("SonicMorph.Palette.DeepViolet"),
				  static_cast<long long>(PalettePreset::DeepViolet));
	obs_property_list_add_int(palProp, obs_module_text("SonicMorph.Palette.AutoRainbow"),
				  static_cast<long long>(PalettePreset::AutoRainbow));
	obs_property_list_add_int(palProp, obs_module_text("SonicMorph.Palette.Custom"),
				  static_cast<long long>(PalettePreset::Custom));
	obs_property_set_modified_callback(palProp, on_palette_modified);

	obs_properties_add_color(colorsGroup, keys::kPrimaryColor, obs_module_text("SonicMorph.PrimaryColor"));
	obs_properties_add_color(colorsGroup, keys::kSecondaryColor, obs_module_text("SonicMorph.SecondaryColor"));
	obs_properties_add_color(colorsGroup, keys::kAccentColor, obs_module_text("SonicMorph.AccentColor"));
	obs_properties_add_bool(colorsGroup, keys::kAutoHueDrift, obs_module_text("SonicMorph.AutoHueDrift"));
	obs_properties_add_group(props, "group_colors", obs_module_text("SonicMorph.Group.Colors"), OBS_GROUP_NORMAL,
				 colorsGroup);

	// 5) Foreground Logo PNG / Graphic Overlay
	obs_properties_t *logoGroup = obs_properties_create();
	obs_properties_add_path(logoGroup, keys::kLogoPath, obs_module_text("SonicMorph.LogoPath"), OBS_PATH_FILE,
				"Images (*.png *.webp *.jpg *.jpeg *.bmp *.tga *.gif);;All Files (*.*)", nullptr);
	obs_properties_add_float_slider(logoGroup, keys::kLogoScale, obs_module_text("SonicMorph.LogoScale"), 0.05, 1.5,
					0.01);
	obs_properties_add_float_slider(logoGroup, keys::kLogoOpacity, obs_module_text("SonicMorph.LogoOpacity"), 0.0,
					1.0, 0.02);
	obs_properties_add_float_slider(logoGroup, keys::kLogoOffsetX, obs_module_text("SonicMorph.LogoOffsetX"), -0.5,
					0.5, 0.01);
	obs_properties_add_float_slider(logoGroup, keys::kLogoOffsetY, obs_module_text("SonicMorph.LogoOffsetY"), -0.5,
					0.5, 0.01);

	obs_property_t *reactProp = obs_properties_add_list(
		logoGroup, keys::kLogoReactMode, obs_module_text("SonicMorph.LogoReactMode"), OBS_COMBO_TYPE_LIST,
		OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(reactProp, obs_module_text("SonicMorph.LogoReact.PulseAndGlow"),
				  static_cast<long long>(LogoReactMode::PulseAndGlow));
	obs_property_list_add_int(reactProp, obs_module_text("SonicMorph.LogoReact.PulseOnly"),
				  static_cast<long long>(LogoReactMode::PulseOnly));
	obs_property_list_add_int(reactProp, obs_module_text("SonicMorph.LogoReact.FloatOrbit"),
				  static_cast<long long>(LogoReactMode::FloatOrbit));
	obs_property_list_add_int(reactProp, obs_module_text("SonicMorph.LogoReact.BeatBounce"),
				  static_cast<long long>(LogoReactMode::BeatBounce));
	obs_property_list_add_int(reactProp, obs_module_text("SonicMorph.LogoReact.BeatSpin"),
				  static_cast<long long>(LogoReactMode::BeatSpin));
	obs_property_list_add_int(reactProp, obs_module_text("SonicMorph.LogoReact.Static"),
				  static_cast<long long>(LogoReactMode::Static));

	obs_property_t *blendProp = obs_properties_add_list(
		logoGroup, keys::kLogoBlendMode, obs_module_text("SonicMorph.LogoBlendMode"), OBS_COMBO_TYPE_LIST,
		OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(blendProp, obs_module_text("SonicMorph.LogoBlend.Normal"),
				  static_cast<long long>(LogoBlendMode::Normal));
	obs_property_list_add_int(blendProp, obs_module_text("SonicMorph.LogoBlend.Additive"),
				  static_cast<long long>(LogoBlendMode::Additive));
	obs_property_list_add_int(blendProp, obs_module_text("SonicMorph.LogoBlend.Screen"),
				  static_cast<long long>(LogoBlendMode::Screen));

	obs_properties_add_float_slider(logoGroup, keys::kLogoGlow, obs_module_text("SonicMorph.LogoGlow"), 0.0, 2.0,
					0.05);
	obs_properties_add_group(props, "group_logo", obs_module_text("SonicMorph.Group.Logo"), OBS_GROUP_NORMAL,
				 logoGroup);

	// 6) Procedural SDF Shapes
	obs_properties_t *shapeGroup = obs_properties_create();
	obs_property_t *shapeModeProp = obs_properties_add_list(
		shapeGroup, keys::kShapeMode, obs_module_text("SonicMorph.ShapeMode"), OBS_COMBO_TYPE_LIST,
		OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(shapeModeProp, obs_module_text("SonicMorph.ShapeMode.AutoFallback"),
				  static_cast<long long>(ShapeMode::AutoFallback));
	obs_property_list_add_int(shapeModeProp, obs_module_text("SonicMorph.ShapeMode.AlwaysBehindLogo"),
				  static_cast<long long>(ShapeMode::AlwaysBehindLogo));
	obs_property_list_add_int(shapeModeProp, obs_module_text("SonicMorph.ShapeMode.ShapesOnly"),
				  static_cast<long long>(ShapeMode::ShapesOnly));
	obs_property_list_add_int(shapeModeProp, obs_module_text("SonicMorph.ShapeMode.Off"),
				  static_cast<long long>(ShapeMode::Off));

	obs_property_t *shapeTypeProp = obs_properties_add_list(
		shapeGroup, keys::kShapeType, obs_module_text("SonicMorph.ShapeType"), OBS_COMBO_TYPE_LIST,
		OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(shapeTypeProp, obs_module_text("SonicMorph.Shape.WaveformRing"),
				  static_cast<long long>(ShapeType::WaveformRing));
	obs_property_list_add_int(shapeTypeProp, obs_module_text("SonicMorph.Shape.Ring"),
				  static_cast<long long>(ShapeType::Ring));
	obs_property_list_add_int(shapeTypeProp, obs_module_text("SonicMorph.Shape.Hexagon"),
				  static_cast<long long>(ShapeType::Hexagon));
	obs_property_list_add_int(shapeTypeProp, obs_module_text("SonicMorph.Shape.Diamond"),
				  static_cast<long long>(ShapeType::Diamond));
	obs_property_list_add_int(shapeTypeProp, obs_module_text("SonicMorph.Shape.Starburst"),
				  static_cast<long long>(ShapeType::Starburst));
	obs_property_list_add_int(shapeTypeProp, obs_module_text("SonicMorph.Shape.TrianglePrism"),
				  static_cast<long long>(ShapeType::TrianglePrism));
	obs_property_list_add_int(shapeTypeProp, obs_module_text("SonicMorph.Shape.DoubleOrbit"),
				  static_cast<long long>(ShapeType::DoubleOrbit));

	obs_properties_add_float_slider(shapeGroup, keys::kShapeScale, obs_module_text("SonicMorph.ShapeScale"), 0.1,
					1.5, 0.02);
	obs_properties_add_float_slider(shapeGroup, keys::kShapeGlow, obs_module_text("SonicMorph.ShapeGlow"), 0.0, 2.0,
					0.05);
	obs_properties_add_group(props, "group_shapes", obs_module_text("SonicMorph.Group.Shapes"), OBS_GROUP_NORMAL,
				 shapeGroup);

	return props;
}

} // namespace

/* ---------------- Public Registration & Registry API ---------------- */

void register_sonicmorph_source()
{
	struct obs_source_info info = {};
	info.id = kSourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB;
	info.icon_type = OBS_ICON_TYPE_CUSTOM;

	info.get_name = sonicmorph_get_name;
	info.create = sonicmorph_create;
	info.destroy = sonicmorph_destroy;
	info.update = sonicmorph_update;
	info.get_defaults = sonicmorph_defaults;
	info.get_properties = sonicmorph_properties;
	info.get_width = sonicmorph_get_width;
	info.get_height = sonicmorph_get_height;
	info.video_tick = sonicmorph_video_tick;
	info.video_render = sonicmorph_video_render;
	info.video_get_color_space = sonicmorph_get_color_space;
	info.show = sonicmorph_show;
	info.hide = sonicmorph_hide;
	info.activate = sonicmorph_activate;
	info.deactivate = sonicmorph_deactivate;
	info.missing_files = sonicmorph_missing_files;

	obs_register_source(&info);
}

SonicSourceRegistry &SonicSourceRegistry::instance()
{
	static SonicSourceRegistry reg;
	return reg;
}

void SonicSourceRegistry::register_instance(void *sourceData)
{
	auto *ctx = static_cast<SonicMorphSource *>(sourceData);
	if (!ctx || !ctx->source)
		return;

	RegistryEntry entry;
	entry.ctx = ctx;
	entry.weakSource = obs_source_get_weak_source(ctx->source);

	auto &st = registry_state();
	std::lock_guard<std::mutex> lock(st.regMutex);
	st.entries.push_back(entry);
}

void SonicSourceRegistry::unregister_instance(void *sourceData)
{
	auto *ctx = static_cast<SonicMorphSource *>(sourceData);
	if (!ctx)
		return;

	obs_weak_source_t *weakToRelease = nullptr;
	{
		auto &st = registry_state();
		std::lock_guard<std::mutex> lock(st.regMutex);
		for (auto it = st.entries.begin(); it != st.entries.end(); ++it) {
			if (it->ctx == ctx) {
				weakToRelease = it->weakSource;
				st.entries.erase(it);
				break;
			}
		}
	}

	if (weakToRelease) {
		obs_weak_source_release(weakToRelease);
	}
}

void SonicSourceRegistry::notify_external_change(const std::string &sourceName)
{
	std::function<void(const std::string &)> cb;
	{
		auto &st = registry_state();
		std::lock_guard<std::mutex> lock(st.listenerMutex);
		cb = st.changeListener;
	}
	if (cb) {
		cb(sourceName);
	}
}

void SonicSourceRegistry::set_change_listener(std::function<void(const std::string &)> listener)
{
	auto &st = registry_state();
	std::lock_guard<std::mutex> lock(st.listenerMutex);
	st.changeListener = std::move(listener);
}

std::vector<std::string> SonicSourceRegistry::list_source_names() const
{
	std::vector<std::string> names;
	auto &st = registry_state();
	std::lock_guard<std::mutex> lock(st.regMutex);

	names.reserve(st.entries.size());
	for (const auto &entry : st.entries) {
		if (!entry.weakSource)
			continue;
		obs_source_t *ref = obs_weak_source_get_source(entry.weakSource);
		if (!ref)
			continue;
		names.push_back(safe_source_name(ref));
		obs_source_release(ref);
	}
	return names;
}

std::optional<SonicSourceSnapshot> SonicSourceRegistry::get_snapshot(const std::string &sourceName) const
{
	SonicMorphSource *ctx = nullptr;
	obs_source_t *strongRef = nullptr;
	std::string resolvedName;

	{
		auto &st = registry_state();
		std::lock_guard<std::mutex> lock(st.regMutex);
		if (!st.acquire_target_locked(sourceName, ctx, strongRef, resolvedName))
			return std::nullopt;
	}

	SonicSourceSnapshot snap;
	snap.sourceName = resolvedName;
	snap.sourceUuid = safe_source_uuid(strongRef);
	{
		std::lock_guard<std::mutex> lock(ctx->stateMutex);
		snap.config = ctx->config;
		snap.telemetry = ctx->telemetry;
	}
	snap.telemetry.hasLogoTexture = ctx->logoLoader.has_texture();
	snap.telemetry.isShowing = ctx->showing.load(std::memory_order_relaxed);

	obs_source_release(strongRef);
	return snap;
}

bool SonicSourceRegistry::apply_config_update(const std::string &sourceName,
					      const std::function<void(SonicConfig &)> &mutator,
					      std::string *resolvedNameOut)
{
	if (!mutator)
		return false;

	SonicMorphSource *ctx = nullptr;
	obs_source_t *strongRef = nullptr;
	std::string resolvedName;

	{
		auto &st = registry_state();
		std::lock_guard<std::mutex> lock(st.regMutex);
		if (!st.acquire_target_locked(sourceName, ctx, strongRef, resolvedName))
			return false;
	}

	SonicConfig cfg;
	{
		std::lock_guard<std::mutex> lock(ctx->stateMutex);
		cfg = ctx->config;
	}

	mutator(cfg);
	cfg.clamp();

	obs_data_t *settings = obs_source_get_settings(strongRef);
	if (!settings) {
		settings = obs_data_create();
	}
	config_to_settings(cfg, settings);
	obs_source_update(strongRef, settings);
	obs_source_update_properties(strongRef);
	obs_data_release(settings);
	obs_source_release(strongRef);

	if (resolvedNameOut)
		*resolvedNameOut = resolvedName;
	return true;
}

bool SonicSourceRegistry::trigger_burst(const std::string &sourceName, const BurstRequest &burst,
					std::string *resolvedNameOut)
{
	SonicMorphSource *ctx = nullptr;
	obs_source_t *strongRef = nullptr;
	std::string resolvedName;

	{
		auto &st = registry_state();
		std::lock_guard<std::mutex> lock(st.regMutex);
		if (!st.acquire_target_locked(sourceName, ctx, strongRef, resolvedName))
			return false;
	}

	BurstRequest sanitized = burst;
	sanitized.intensity = std::clamp(sanitized.intensity, 0.05f, 2.5f);
	sanitized.durationSec = std::clamp(sanitized.durationSec, 0.1f, 5.0f);

	ColorRgba emitColor = sanitized.color;
	{
		std::lock_guard<std::mutex> lock(ctx->stateMutex);
		if (!sanitized.useCustomColor) {
			emitColor = ctx->config.accentColor;
		}
		if (ctx->pendingBursts.size() < 8) {
			ctx->pendingBursts.push_back(sanitized);
		}
	}

	obs_source_release(strongRef);

	ws_vendor_emit_burst_triggered(resolvedName, burst_type_to_id(sanitized.type), format_hex_color(emitColor));
	if (resolvedNameOut)
		*resolvedNameOut = resolvedName;
	return true;
}

bool SonicSourceRegistry::force_next_mode(const std::string &sourceName, std::optional<VisualMode> targetMode,
					  float transitionSec, std::string *resolvedNameOut)
{
	SonicMorphSource *ctx = nullptr;
	obs_source_t *strongRef = nullptr;
	std::string resolvedName;

	{
		auto &st = registry_state();
		std::lock_guard<std::mutex> lock(st.regMutex);
		if (!st.acquire_target_locked(sourceName, ctx, strongRef, resolvedName))
			return false;
	}

	{
		std::lock_guard<std::mutex> lock(ctx->stateMutex);
		ctx->pendingMorphTrigger = true;
		ctx->pendingMorphTarget = targetMode;
		ctx->pendingMorphDuration = std::clamp(transitionSec, 0.05f, 10.0f);
	}

	obs_source_release(strongRef);

	if (resolvedNameOut)
		*resolvedNameOut = resolvedName;
	return true;
}

bool SonicSourceRegistry::randomize(const std::string &sourceName, std::string *resolvedNameOut)
{
	thread_local std::mt19937 rng{std::random_device{}()};
	std::uniform_int_distribution<int> modeDist(0, static_cast<int>(VisualMode::Count) - 1);
	std::uniform_int_distribution<int> paletteDist(0, static_cast<int>(PalettePreset::AutoRainbow));
	std::uniform_int_distribution<int> shapeDist(0, static_cast<int>(ShapeType::Count) - 1);
	std::uniform_int_distribution<int> reactDist(0, static_cast<int>(LogoReactMode::BeatSpin));
	std::uniform_real_distribution<float> speedDist(0.75f, 1.55f);
	std::uniform_real_distribution<float> fbDist(0.15f, 0.55f);

	const auto newMode = static_cast<VisualMode>(modeDist(rng));
	const auto newPalette = static_cast<PalettePreset>(paletteDist(rng));
	const auto newShape = static_cast<ShapeType>(shapeDist(rng));
	const auto newReact = static_cast<LogoReactMode>(reactDist(rng));
	const float newSpeed = speedDist(rng);
	const float newFb = fbDist(rng);

	std::string resolved;
	const bool ok = apply_config_update(
		sourceName,
		[&](SonicConfig &cfg) {
			// Preserve canvas, GPU, audio routing, and custom logo path while randomizing aesthetics
			cfg.visualMode = newMode;
			apply_palette_to_config(cfg, newPalette);
			cfg.shapeType = newShape;
			cfg.logoReactMode = newReact;
			cfg.motionSpeed = newSpeed;
			cfg.feedbackStrength = newFb;
			cfg.activePreset = "Custom";
		},
		&resolved);

	if (ok) {
		BurstRequest burst;
		burst.type = BurstType::PaletteShift;
		burst.useCustomColor = false;
		burst.intensity = 0.9f;
		burst.durationSec = 0.75f;
		trigger_burst(resolved, burst);

		if (resolvedNameOut)
			*resolvedNameOut = resolved;
	}
	return ok;
}

std::vector<NamedPreset> SonicSourceRegistry::all_presets() const
{
	std::vector<NamedPreset> result = builtin_presets();
	auto &st = registry_state();
	std::lock_guard<std::mutex> lock(st.presetMutex);
	st.ensure_presets_loaded_locked();
	result.insert(result.end(), st.userPresets.begin(), st.userPresets.end());
	return result;
}

bool SonicSourceRegistry::save_user_preset(const std::string &name, const SonicConfig &cfg)
{
	const std::string trimmed = trim_copy(name);
	if (trimmed.empty())
		return false;

	NamedPreset np;
	np.name = trimmed;
	np.builtin = false;
	np.config = cfg;
	np.config.activePreset = trimmed;
	np.config.clamp();

	auto &st = registry_state();
	std::lock_guard<std::mutex> lock(st.presetMutex);
	st.ensure_presets_loaded_locked();

	bool updated = false;
	for (auto &existing : st.userPresets) {
		if (existing.name == trimmed) {
			existing = np;
			updated = true;
			break;
		}
	}
	if (!updated) {
		st.userPresets.push_back(np);
	}

	return st.persist_user_presets_locked();
}

bool SonicSourceRegistry::delete_user_preset(const std::string &name)
{
	const std::string trimmed = trim_copy(name);
	if (trimmed.empty())
		return false;

	auto &st = registry_state();
	std::lock_guard<std::mutex> lock(st.presetMutex);
	st.ensure_presets_loaded_locked();

	for (auto it = st.userPresets.begin(); it != st.userPresets.end(); ++it) {
		if (it->name == trimmed) {
			st.userPresets.erase(it);
			return st.persist_user_presets_locked();
		}
	}
	return false;
}

bool SonicSourceRegistry::apply_preset(const std::string &sourceName, const std::string &presetName,
				       std::string *resolvedNameOut)
{
	const auto presets = all_presets();
	const auto found = find_preset_by_name(presets, presetName);
	if (!found.has_value())
		return false;

	const NamedPreset &target = *found;
	std::string resolved;
	const bool ok = apply_config_update(
		sourceName,
		[&](SonicConfig &cfg) {
			// Preserve user's hardware/routing/branding choices while applying look & feel
			const uint32_t keepW = cfg.width;
			const uint32_t keepH = cfg.height;
			const float keepScale = cfg.renderScale;
			const bool keepHdr = cfg.hdr16f;
			const bool keepLowLoad = cfg.rtxLowLoadMode;
			const std::string keepAudioUuid = cfg.audioSourceUuid;
			const int keepMixTrack = cfg.mixTrack;
			const bool keepFollowVol = cfg.followSourceVolume;
			const std::string keepLogoPath = cfg.logoPath;

			cfg = target.config;
			cfg.width = keepW;
			cfg.height = keepH;
			cfg.renderScale = keepScale;
			cfg.hdr16f = keepHdr;
			cfg.rtxLowLoadMode = keepLowLoad;
			cfg.audioSourceUuid = keepAudioUuid;
			cfg.mixTrack = keepMixTrack;
			cfg.followSourceVolume = keepFollowVol;
			if (cfg.logoPath.empty()) {
				cfg.logoPath = keepLogoPath;
			}
			cfg.activePreset = target.name;
		},
		&resolved);

	if (ok) {
		ws_vendor_emit_preset_changed(resolved, target.name);
		if (resolvedNameOut)
			*resolvedNameOut = resolved;
	}
	return ok;
}

} // namespace sonicmorph
