/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sonicmorph {

enum class VisualMode : int {
	AuroraPlasma = 0,
	NeonTunnel = 1,
	KaleidoscopeMandala = 2,
	SpectrumHalo = 3,
	LiquidFeedback = 4,
	Count = 5
};

enum class PalettePreset : int {
	CyberNeon = 0,
	SunsetVapor = 1,
	EmeraldPulse = 2,
	SolarFlare = 3,
	ArcticAurora = 4,
	DeepViolet = 5,
	AutoRainbow = 6,
	Custom = 7,
	Count = 8
};

enum class LogoReactMode : int {
	PulseAndGlow = 0,
	PulseOnly = 1,
	FloatOrbit = 2,
	BeatBounce = 3,
	BeatSpin = 4,
	Static = 5,
	Count = 6
};

enum class LogoBlendMode : int {
	Normal = 0,
	Additive = 1,
	Screen = 2,
	Count = 3
};

enum class ShapeMode : int {
	AutoFallback = 0,
	AlwaysBehindLogo = 1,
	ShapesOnly = 2,
	Off = 3,
	Count = 4
};

enum class ShapeType : int {
	WaveformRing = 0,
	Ring = 1,
	Hexagon = 2,
	Diamond = 3,
	Starburst = 4,
	TrianglePrism = 5,
	DoubleOrbit = 6,
	Count = 7
};

enum class BurstType : int {
	None = 0,
	Shockwave = 1,
	Flash = 2,
	Warp = 3,
	Strobe = 4,
	PaletteShift = 5,
	LogoSpin = 6,
	Count = 7
};

struct ColorRgba {
	float r = 0.0f;
	float g = 0.0f;
	float b = 0.0f;
	float a = 1.0f;
};

struct BurstRequest {
	BurstType type = BurstType::Shockwave;
	ColorRgba color{0.0f, 0.96f, 1.0f, 1.0f};
	bool useCustomColor = false;
	float intensity = 1.0f;
	float durationSec = 0.85f;
};

struct SonicConfig {
	// Canvas & GPU performance (RTX 30/40 NVENC-safe defaults)
	uint32_t width = 1920;
	uint32_t height = 1080;
	float renderScale = 0.75f; // 0.50, 0.75, or 1.00
	bool hdr16f = false;
	bool rtxLowLoadMode = false;

	// Audio input & DSP
	std::string audioSourceUuid; // empty = OBS Master Mix
	int mixTrack = 0;            // 0..5 (Track 1..6)
	bool followSourceVolume = true;
	float sensitivity = 1.25f;
	float bassBoost = 1.35f;
	float smoothing = 0.65f;

	// Ever-changing visual engine
	VisualMode visualMode = VisualMode::AuroraPlasma;
	bool autoMorph = true;
	float morphIntervalSec = 24.0f;
	float morphTransitionSec = 2.5f;
	float motionSpeed = 1.0f;
	float feedbackStrength = 0.35f;
	float bgOpacity = 1.0f;

	// Colors & palette
	PalettePreset palettePreset = PalettePreset::CyberNeon;
	ColorRgba primaryColor{0.0f, 0.9608f, 1.0f, 1.0f};   // #00F5FF
	ColorRgba secondaryColor{1.0f, 0.0f, 0.6667f, 1.0f}; // #FF00AA
	ColorRgba accentColor{1.0f, 0.9020f, 0.0f, 1.0f};    // #FFE600
	bool autoHueDrift = true;

	// Foreground Logo PNG / Graphic Overlay
	std::string logoPath;
	float logoScale = 0.38f;
	float logoOpacity = 1.0f;
	float logoOffsetX = 0.0f;
	float logoOffsetY = 0.0f;
	LogoReactMode logoReactMode = LogoReactMode::PulseAndGlow;
	LogoBlendMode logoBlendMode = LogoBlendMode::Normal;
	float logoGlowIntensity = 0.75f;

	// Procedural SDF fallback / layered shapes
	ShapeMode shapeMode = ShapeMode::AutoFallback;
	ShapeType shapeType = ShapeType::WaveformRing;
	float shapeScale = 0.42f;
	float shapeGlow = 0.85f;

	// Metadata
	std::string activePreset = "Cyber Pulse";

	void clamp();
};

struct NamedPreset {
	std::string name;
	bool builtin = false;
	SonicConfig config;
};

namespace keys {
constexpr const char *kWidth = "width";
constexpr const char *kHeight = "height";
constexpr const char *kRenderScale = "render_scale";
constexpr const char *kHdr16f = "hdr_16f";
constexpr const char *kRtxLowLoad = "rtx_low_load";

constexpr const char *kAudioSourceUuid = "audio_source_uuid";
constexpr const char *kMixTrack = "mix_track";
constexpr const char *kFollowVolume = "follow_volume";
constexpr const char *kSensitivity = "sensitivity";
constexpr const char *kBassBoost = "bass_boost";
constexpr const char *kSmoothing = "smoothing";

constexpr const char *kVisualMode = "visual_mode";
constexpr const char *kAutoMorph = "auto_morph";
constexpr const char *kMorphInterval = "morph_interval";
constexpr const char *kMorphTransition = "morph_transition";
constexpr const char *kMotionSpeed = "motion_speed";
constexpr const char *kFeedbackStrength = "feedback_strength";
constexpr const char *kBgOpacity = "bg_opacity";

constexpr const char *kPalettePreset = "palette_preset";
constexpr const char *kPrimaryColor = "primary_color";
constexpr const char *kSecondaryColor = "secondary_color";
constexpr const char *kAccentColor = "accent_color";
constexpr const char *kAutoHueDrift = "auto_hue_drift";

constexpr const char *kLogoPath = "logo_path";
constexpr const char *kLogoScale = "logo_scale";
constexpr const char *kLogoOpacity = "logo_opacity";
constexpr const char *kLogoOffsetX = "logo_offset_x";
constexpr const char *kLogoOffsetY = "logo_offset_y";
constexpr const char *kLogoReactMode = "logo_react_mode";
constexpr const char *kLogoBlendMode = "logo_blend_mode";
constexpr const char *kLogoGlow = "logo_glow";

constexpr const char *kShapeMode = "shape_mode";
constexpr const char *kShapeType = "shape_type";
constexpr const char *kShapeScale = "shape_scale";
constexpr const char *kShapeGlow = "shape_glow";

constexpr const char *kActivePreset = "active_preset";
} // namespace keys

// Color conversion utilities (OBS uses packed 0xAABBGGRR uint32_t)
ColorRgba abgr_to_rgba(uint32_t abgr);
uint32_t rgba_to_abgr(const ColorRgba &c);
std::optional<ColorRgba> parse_hex_color(std::string_view input);
std::string format_hex_color(const ColorRgba &c, bool includeAlpha = false);

// Palette colors (returns {primary, secondary, accent})
std::array<ColorRgba, 3> palette_colors(PalettePreset preset, float huePhase = 0.0f);
void apply_palette_to_config(SonicConfig &cfg, PalettePreset preset);

// Tolerant parsing helpers (handles Streamer.bot "%var%" stringified numbers/bools)
std::optional<double> parse_double_tolerant(std::string_view s);
std::optional<int> parse_int_tolerant(std::string_view s);
std::optional<bool> parse_bool_tolerant(std::string_view s);

// Enum string ID conversions (case-insensitive on parse)
const char *visual_mode_to_id(VisualMode m);
std::optional<VisualMode> visual_mode_from_id(std::string_view s);

const char *palette_to_id(PalettePreset p);
std::optional<PalettePreset> palette_from_id(std::string_view s);

const char *logo_react_to_id(LogoReactMode m);
std::optional<LogoReactMode> logo_react_from_id(std::string_view s);

const char *logo_blend_to_id(LogoBlendMode m);
std::optional<LogoBlendMode> logo_blend_from_id(std::string_view s);

const char *shape_mode_to_id(ShapeMode m);
std::optional<ShapeMode> shape_mode_from_id(std::string_view s);

const char *shape_type_to_id(ShapeType t);
std::optional<ShapeType> shape_type_from_id(std::string_view s);

const char *burst_type_to_id(BurstType b);
std::optional<BurstType> burst_type_from_id(std::string_view s);

// Built-in presets & user preset JSON serialization (minimal dependency-free JSON)
std::vector<NamedPreset> builtin_presets();
std::optional<NamedPreset> find_preset_by_name(const std::vector<NamedPreset> &presets, std::string_view name);
std::string serialize_presets_json(const std::vector<NamedPreset> &userPresets);
std::vector<NamedPreset> deserialize_presets_json(std::string_view jsonText);
std::string json_escape(std::string_view s);

} // namespace sonicmorph
