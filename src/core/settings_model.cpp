/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#include "core/settings_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <sstream>

namespace sonicmorph {

namespace {

bool is_ascii_space(char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

char to_ascii_lower(char c)
{
	if (c >= 'A' && c <= 'Z') {
		return static_cast<char>(c - 'A' + 'a');
	}
	return c;
}

std::string_view trim_sv(std::string_view s)
{
	size_t start = 0;
	while (start < s.size() && is_ascii_space(s[start])) {
		++start;
	}
	size_t end = s.size();
	while (end > start && is_ascii_space(s[end - 1])) {
		--end;
	}
	return s.substr(start, end - start);
}

// Lowercase and strip spaces/underscores/hyphens for flexible case-insensitive enum matching.
std::string normalize_enum_token(std::string_view s)
{
	const std::string_view trimmed = trim_sv(s);
	std::string out;
	out.reserve(trimmed.size());
	for (char c : trimmed) {
		if (c == '_' || c == '-' || is_ascii_space(c)) {
			continue;
		}
		out.push_back(to_ascii_lower(c));
	}
	return out;
}

bool equals_ignore_case(std::string_view a, std::string_view b)
{
	if (a.size() != b.size()) {
		return false;
	}
	for (size_t i = 0; i < a.size(); ++i) {
		if (to_ascii_lower(a[i]) != to_ascii_lower(b[i])) {
			return false;
		}
	}
	return true;
}

int hex_nibble(char c)
{
	if (c >= '0' && c <= '9') {
		return static_cast<int>(c - '0');
	}
	if (c >= 'a' && c <= 'f') {
		return 10 + static_cast<int>(c - 'a');
	}
	if (c >= 'A' && c <= 'F') {
		return 10 + static_cast<int>(c - 'A');
	}
	return -1;
}

ColorRgba make_rgb_u8(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255u)
{
	return ColorRgba{
		static_cast<float>(r) / 255.0f,
		static_cast<float>(g) / 255.0f,
		static_cast<float>(b) / 255.0f,
		static_cast<float>(a) / 255.0f,
	};
}

ColorRgba clamp_color(const ColorRgba &c)
{
	return ColorRgba{
		std::clamp(c.r, 0.0f, 1.0f),
		std::clamp(c.g, 0.0f, 1.0f),
		std::clamp(c.b, 0.0f, 1.0f),
		std::clamp(c.a, 0.0f, 1.0f),
	};
}

ColorRgba hsv_to_rgba(float h, float s, float v, float a = 1.0f)
{
	h -= std::floor(h);
	if (h < 0.0f) {
		h += 1.0f;
	}
	s = std::clamp(s, 0.0f, 1.0f);
	v = std::clamp(v, 0.0f, 1.0f);

	const float h6 = h * 6.0f;
	const int sector = static_cast<int>(std::floor(h6)) % 6;
	const float f = h6 - std::floor(h6);
	const float p = v * (1.0f - s);
	const float q = v * (1.0f - s * f);
	const float t = v * (1.0f - s * (1.0f - f));

	switch (sector) {
	case 0:
		return ColorRgba{v, t, p, a};
	case 1:
		return ColorRgba{q, v, p, a};
	case 2:
		return ColorRgba{p, v, t, a};
	case 3:
		return ColorRgba{p, q, v, a};
	case 4:
		return ColorRgba{t, p, v, a};
	default:
		return ColorRgba{v, p, q, a};
	}
}

std::string format_float_json(float v)
{
	if (!std::isfinite(v)) {
		return "0";
	}
	std::ostringstream oss;
	oss.imbue(std::locale::classic());
	oss << std::setprecision(6) << v;
	return oss.str();
}

// Minimal dependency-free RFC 8259 JSON DOM & parser
struct JsonValue {
	enum class Type { Null, Bool, Number, String, Array, Object };

	Type type = Type::Null;
	bool boolVal = false;
	double numVal = 0.0;
	std::string strVal;
	std::vector<JsonValue> arrVal;
	std::map<std::string, JsonValue> objVal;

	const JsonValue *find(const std::string &key) const
	{
		if (type != Type::Object) {
			return nullptr;
		}
		const auto it = objVal.find(key);
		return (it != objVal.end()) ? &it->second : nullptr;
	}
};

void append_utf8(std::string &out, uint32_t cp)
{
	if (cp <= 0x7Fu) {
		out.push_back(static_cast<char>(cp));
	} else if (cp <= 0x7FFu) {
		out.push_back(static_cast<char>(0xC0u | ((cp >> 6) & 0x1Fu)));
		out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
	} else if (cp <= 0xFFFFu) {
		out.push_back(static_cast<char>(0xE0u | ((cp >> 12) & 0x0Fu)));
		out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
		out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
	} else if (cp <= 0x10FFFFu) {
		out.push_back(static_cast<char>(0xF0u | ((cp >> 18) & 0x07u)));
		out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
		out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
		out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
	}
}

class JsonParser {
public:
	explicit JsonParser(std::string_view src) : src_(src) {}

	std::optional<JsonValue> parse()
	{
		skip_ws();
		auto val = parse_value(0);
		if (!val.has_value()) {
			return std::nullopt;
		}
		skip_ws();
		if (pos_ != src_.size()) {
			return std::nullopt;
		}
		return val;
	}

private:
	static constexpr int kMaxDepth = 32;

	void skip_ws()
	{
		while (pos_ < src_.size() && is_ascii_space(src_[pos_])) {
			++pos_;
		}
	}

	bool consume(char expected)
	{
		if (pos_ < src_.size() && src_[pos_] == expected) {
			++pos_;
			return true;
		}
		return false;
	}

	std::optional<uint32_t> parse_hex4()
	{
		if (pos_ + 4 > src_.size()) {
			return std::nullopt;
		}
		uint32_t val = 0;
		for (int i = 0; i < 4; ++i) {
			const int nib = hex_nibble(src_[pos_++]);
			if (nib < 0) {
				return std::nullopt;
			}
			val = (val << 4) | static_cast<uint32_t>(nib);
		}
		return val;
	}

	std::optional<std::string> parse_string()
	{
		if (!consume('"')) {
			return std::nullopt;
		}
		std::string out;
		while (pos_ < src_.size()) {
			const char c = src_[pos_++];
			if (c == '"') {
				return out;
			}
			if (c == '\\') {
				if (pos_ >= src_.size()) {
					return std::nullopt;
				}
				const char esc = src_[pos_++];
				switch (esc) {
				case '"':
					out.push_back('"');
					break;
				case '\\':
					out.push_back('\\');
					break;
				case '/':
					out.push_back('/');
					break;
				case 'b':
					out.push_back('\b');
					break;
				case 'f':
					out.push_back('\f');
					break;
				case 'n':
					out.push_back('\n');
					break;
				case 'r':
					out.push_back('\r');
					break;
				case 't':
					out.push_back('\t');
					break;
				case 'u': {
					auto hi = parse_hex4();
					if (!hi.has_value()) {
						return std::nullopt;
					}
					uint32_t cp = *hi;
					if (cp >= 0xD800u && cp <= 0xDBFFu && pos_ + 2 <= src_.size() &&
					    src_[pos_] == '\\' && src_[pos_ + 1] == 'u') {
						pos_ += 2;
						auto lo = parse_hex4();
						if (!lo.has_value() || *lo < 0xDC00u || *lo > 0xDFFFu) {
							return std::nullopt;
						}
						cp = 0x10000u + (((cp - 0xD800u) << 10) | (*lo - 0xDC00u));
					}
					append_utf8(out, cp);
					break;
				}
				default:
					return std::nullopt;
				}
			} else if (static_cast<unsigned char>(c) < 0x20u) {
				return std::nullopt;
			} else {
				out.push_back(c);
			}
		}
		return std::nullopt;
	}

	std::optional<JsonValue> parse_number()
	{
		const size_t start = pos_;
		if (pos_ < src_.size() && src_[pos_] == '-') {
			++pos_;
		}
		if (pos_ >= src_.size()) {
			return std::nullopt;
		}
		if (src_[pos_] == '0') {
			++pos_;
		} else if (src_[pos_] >= '1' && src_[pos_] <= '9') {
			while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') {
				++pos_;
			}
		} else {
			return std::nullopt;
		}

		if (pos_ < src_.size() && src_[pos_] == '.') {
			++pos_;
			if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') {
				return std::nullopt;
			}
			while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') {
				++pos_;
			}
		}

		if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
			++pos_;
			if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) {
				++pos_;
			}
			if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') {
				return std::nullopt;
			}
			while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') {
				++pos_;
			}
		}

		const auto parsed = parse_double_tolerant(src_.substr(start, pos_ - start));
		if (!parsed.has_value()) {
			return std::nullopt;
		}
		JsonValue val;
		val.type = JsonValue::Type::Number;
		val.numVal = *parsed;
		return val;
	}

	std::optional<JsonValue> parse_array(int depth)
	{
		if (!consume('[')) {
			return std::nullopt;
		}
		JsonValue val;
		val.type = JsonValue::Type::Array;
		skip_ws();
		if (consume(']')) {
			return val;
		}
		while (true) {
			skip_ws();
			auto elem = parse_value(depth + 1);
			if (!elem.has_value()) {
				return std::nullopt;
			}
			val.arrVal.push_back(std::move(*elem));
			skip_ws();
			if (consume(']')) {
				return val;
			}
			if (!consume(',')) {
				return std::nullopt;
			}
		}
	}

	std::optional<JsonValue> parse_object(int depth)
	{
		if (!consume('{')) {
			return std::nullopt;
		}
		JsonValue val;
		val.type = JsonValue::Type::Object;
		skip_ws();
		if (consume('}')) {
			return val;
		}
		while (true) {
			skip_ws();
			auto key = parse_string();
			if (!key.has_value()) {
				return std::nullopt;
			}
			skip_ws();
			if (!consume(':')) {
				return std::nullopt;
			}
			skip_ws();
			auto elem = parse_value(depth + 1);
			if (!elem.has_value()) {
				return std::nullopt;
			}
			val.objVal[std::move(*key)] = std::move(*elem);
			skip_ws();
			if (consume('}')) {
				return val;
			}
			if (!consume(',')) {
				return std::nullopt;
			}
		}
	}

	std::optional<JsonValue> parse_value(int depth)
	{
		if (depth > kMaxDepth) {
			return std::nullopt;
		}
		skip_ws();
		if (pos_ >= src_.size()) {
			return std::nullopt;
		}
		const char c = src_[pos_];
		if (c == '{') {
			return parse_object(depth);
		}
		if (c == '[') {
			return parse_array(depth);
		}
		if (c == '"') {
			auto s = parse_string();
			if (!s.has_value()) {
				return std::nullopt;
			}
			JsonValue val;
			val.type = JsonValue::Type::String;
			val.strVal = std::move(*s);
			return val;
		}
		if (c == '-' || (c >= '0' && c <= '9')) {
			return parse_number();
		}
		if (src_.substr(pos_, 4) == "true") {
			pos_ += 4;
			JsonValue val;
			val.type = JsonValue::Type::Bool;
			val.boolVal = true;
			return val;
		}
		if (src_.substr(pos_, 5) == "false") {
			pos_ += 5;
			JsonValue val;
			val.type = JsonValue::Type::Bool;
			val.boolVal = false;
			return val;
		}
		if (src_.substr(pos_, 4) == "null") {
			pos_ += 4;
			JsonValue val;
			val.type = JsonValue::Type::Null;
			return val;
		}
		return std::nullopt;
	}

	std::string_view src_;
	size_t pos_ = 0;
};

std::optional<double> json_to_double(const JsonValue *v)
{
	if (v == nullptr) {
		return std::nullopt;
	}
	if (v->type == JsonValue::Type::Number) {
		return v->numVal;
	}
	if (v->type == JsonValue::Type::String) {
		return parse_double_tolerant(v->strVal);
	}
	return std::nullopt;
}

std::optional<int> json_to_int(const JsonValue *v)
{
	if (v == nullptr) {
		return std::nullopt;
	}
	if (v->type == JsonValue::Type::Number) {
		if (!std::isfinite(v->numVal)) {
			return std::nullopt;
		}
		const double rounded = std::round(v->numVal);
		if (rounded < static_cast<double>(std::numeric_limits<int>::min()) ||
		    rounded > static_cast<double>(std::numeric_limits<int>::max())) {
			return std::nullopt;
		}
		return static_cast<int>(rounded);
	}
	if (v->type == JsonValue::Type::String) {
		return parse_int_tolerant(v->strVal);
	}
	return std::nullopt;
}

std::optional<bool> json_to_bool(const JsonValue *v)
{
	if (v == nullptr) {
		return std::nullopt;
	}
	if (v->type == JsonValue::Type::Bool) {
		return v->boolVal;
	}
	if (v->type == JsonValue::Type::Number) {
		return v->numVal != 0.0;
	}
	if (v->type == JsonValue::Type::String) {
		return parse_bool_tolerant(v->strVal);
	}
	return std::nullopt;
}

std::optional<ColorRgba> json_to_color(const JsonValue *v)
{
	if (v == nullptr) {
		return std::nullopt;
	}
	if (v->type == JsonValue::Type::String) {
		return parse_hex_color(v->strVal);
	}
	if (v->type == JsonValue::Type::Number && std::isfinite(v->numVal) && v->numVal >= 0.0) {
		return abgr_to_rgba(static_cast<uint32_t>(v->numVal));
	}
	return std::nullopt;
}

template<typename EnumT, typename FromIdFn>
std::optional<EnumT> json_to_enum(const JsonValue *v, FromIdFn fromId, int count)
{
	if (v == nullptr) {
		return std::nullopt;
	}
	if (v->type == JsonValue::Type::String) {
		return fromId(v->strVal);
	}
	if (v->type == JsonValue::Type::Number) {
		const auto idx = json_to_int(v);
		if (idx.has_value() && *idx >= 0 && *idx < count) {
			return static_cast<EnumT>(*idx);
		}
	}
	return std::nullopt;
}

} // namespace

void SonicConfig::clamp()
{
	width = std::clamp(width, 64u, 7680u);
	height = std::clamp(height, 64u, 4320u);
	renderScale = std::clamp(renderScale, 0.50f, 1.0f);

	mixTrack = std::clamp(mixTrack, 0, 5);
	sensitivity = std::clamp(sensitivity, 0.1f, 5.0f);
	bassBoost = std::clamp(bassBoost, 0.25f, 3.0f);
	smoothing = std::clamp(smoothing, 0.0f, 0.98f);

	if (static_cast<int>(visualMode) < 0 ||
	    static_cast<int>(visualMode) >= static_cast<int>(VisualMode::Count)) {
		visualMode = VisualMode::AuroraPlasma;
	}
	morphIntervalSec = std::clamp(morphIntervalSec, 3.0f, 300.0f);
	morphTransitionSec = std::clamp(morphTransitionSec, 0.2f, 15.0f);
	motionSpeed = std::clamp(motionSpeed, 0.1f, 4.0f);
	feedbackStrength = std::clamp(feedbackStrength, 0.0f, 0.95f);
	bgOpacity = std::clamp(bgOpacity, 0.0f, 1.0f);

	if (static_cast<int>(palettePreset) < 0 ||
	    static_cast<int>(palettePreset) >= static_cast<int>(PalettePreset::Count)) {
		palettePreset = PalettePreset::CyberNeon;
	}
	primaryColor = clamp_color(primaryColor);
	secondaryColor = clamp_color(secondaryColor);
	accentColor = clamp_color(accentColor);

	logoScale = std::clamp(logoScale, 0.05f, 2.0f);
	logoOpacity = std::clamp(logoOpacity, 0.0f, 1.0f);
	logoOffsetX = std::clamp(logoOffsetX, -1.0f, 1.0f);
	logoOffsetY = std::clamp(logoOffsetY, -1.0f, 1.0f);
	if (static_cast<int>(logoReactMode) < 0 ||
	    static_cast<int>(logoReactMode) >= static_cast<int>(LogoReactMode::Count)) {
		logoReactMode = LogoReactMode::PulseAndGlow;
	}
	if (static_cast<int>(logoBlendMode) < 0 ||
	    static_cast<int>(logoBlendMode) >= static_cast<int>(LogoBlendMode::Count)) {
		logoBlendMode = LogoBlendMode::Normal;
	}
	logoGlowIntensity = std::clamp(logoGlowIntensity, 0.0f, 2.0f);

	if (static_cast<int>(shapeMode) < 0 ||
	    static_cast<int>(shapeMode) >= static_cast<int>(ShapeMode::Count)) {
		shapeMode = ShapeMode::AutoFallback;
	}
	if (static_cast<int>(shapeType) < 0 ||
	    static_cast<int>(shapeType) >= static_cast<int>(ShapeType::Count)) {
		shapeType = ShapeType::WaveformRing;
	}
	shapeScale = std::clamp(shapeScale, 0.05f, 2.0f);
	shapeGlow = std::clamp(shapeGlow, 0.0f, 2.0f);
}

ColorRgba abgr_to_rgba(uint32_t abgr)
{
	return ColorRgba{
		static_cast<float>(abgr & 0xFFu) / 255.0f,
		static_cast<float>((abgr >> 8) & 0xFFu) / 255.0f,
		static_cast<float>((abgr >> 16) & 0xFFu) / 255.0f,
		static_cast<float>((abgr >> 24) & 0xFFu) / 255.0f,
	};
}

uint32_t rgba_to_abgr(const ColorRgba &c)
{
	auto toByte = [](float v) -> uint32_t {
		const float clamped = std::clamp(v, 0.0f, 1.0f);
		return static_cast<uint32_t>(std::lround(clamped * 255.0f)) & 0xFFu;
	};
	return toByte(c.r) | (toByte(c.g) << 8) | (toByte(c.b) << 16) | (toByte(c.a) << 24);
}

std::optional<ColorRgba> parse_hex_color(std::string_view input)
{
	std::string_view s = trim_sv(input);
	if (!s.empty() && s.front() == '#') {
		s.remove_prefix(1);
	}
	if (s.size() != 3 && s.size() != 4 && s.size() != 6 && s.size() != 8) {
		return std::nullopt;
	}

	auto readByte = [&](size_t idx) -> int {
		const int hi = hex_nibble(s[idx]);
		const int lo = hex_nibble(s[idx + 1]);
		if (hi < 0 || lo < 0) {
			return -1;
		}
		return (hi << 4) | lo;
	};

	if (s.size() == 3 || s.size() == 4) {
		const int r = hex_nibble(s[0]);
		const int g = hex_nibble(s[1]);
		const int b = hex_nibble(s[2]);
		const int a = (s.size() == 4) ? hex_nibble(s[3]) : 15;
		if (r < 0 || g < 0 || b < 0 || a < 0) {
			return std::nullopt;
		}
		return make_rgb_u8(static_cast<uint8_t>(r * 17), static_cast<uint8_t>(g * 17),
				   static_cast<uint8_t>(b * 17), static_cast<uint8_t>(a * 17));
	}

	const int r = readByte(0);
	const int g = readByte(2);
	const int b = readByte(4);
	const int a = (s.size() == 8) ? readByte(6) : 255;
	if (r < 0 || g < 0 || b < 0 || a < 0) {
		return std::nullopt;
	}
	return make_rgb_u8(static_cast<uint8_t>(r), static_cast<uint8_t>(g),
			   static_cast<uint8_t>(b), static_cast<uint8_t>(a));
}

std::string format_hex_color(const ColorRgba &c, bool includeAlpha)
{
	static constexpr char kHex[] = "0123456789ABCDEF";
	auto toByte = [](float v) -> uint8_t {
		const float clamped = std::clamp(v, 0.0f, 1.0f);
		return static_cast<uint8_t>(std::lround(clamped * 255.0f));
	};

	const uint8_t r = toByte(c.r);
	const uint8_t g = toByte(c.g);
	const uint8_t b = toByte(c.b);
	const uint8_t a = toByte(c.a);

	std::string out;
	out.reserve(includeAlpha ? 9 : 7);
	out.push_back('#');
	out.push_back(kHex[(r >> 4) & 0x0Fu]);
	out.push_back(kHex[r & 0x0Fu]);
	out.push_back(kHex[(g >> 4) & 0x0Fu]);
	out.push_back(kHex[g & 0x0Fu]);
	out.push_back(kHex[(b >> 4) & 0x0Fu]);
	out.push_back(kHex[b & 0x0Fu]);
	if (includeAlpha) {
		out.push_back(kHex[(a >> 4) & 0x0Fu]);
		out.push_back(kHex[a & 0x0Fu]);
	}
	return out;
}

std::array<ColorRgba, 3> palette_colors(PalettePreset preset, float huePhase)
{
	switch (preset) {
	case PalettePreset::CyberNeon:
		return {make_rgb_u8(0x00, 0xF5, 0xFF), make_rgb_u8(0xFF, 0x00, 0xAA),
			make_rgb_u8(0xFF, 0xE6, 0x00)};
	case PalettePreset::SunsetVapor:
		return {make_rgb_u8(0xFF, 0x2E, 0x88), make_rgb_u8(0xFF, 0x8C, 0x00),
			make_rgb_u8(0x7A, 0x28, 0xFF)};
	case PalettePreset::EmeraldPulse:
		return {make_rgb_u8(0x00, 0xFF, 0xA3), make_rgb_u8(0x00, 0xB8, 0xFF),
			make_rgb_u8(0xC4, 0xFF, 0x00)};
	case PalettePreset::SolarFlare:
		return {make_rgb_u8(0xFF, 0x3B, 0x00), make_rgb_u8(0xFF, 0xB8, 0x00),
			make_rgb_u8(0xFF, 0xF2, 0xA6)};
	case PalettePreset::ArcticAurora:
		return {make_rgb_u8(0x38, 0xF9, 0xD7), make_rgb_u8(0x4F, 0xAC, 0xFE),
			make_rgb_u8(0xA1, 0x8C, 0xD1)};
	case PalettePreset::DeepViolet:
		return {make_rgb_u8(0x9D, 0x4E, 0xDD), make_rgb_u8(0xFF, 0x00, 0x7F),
			make_rgb_u8(0x00, 0xE5, 0xFF)};
	case PalettePreset::AutoRainbow:
		return {hsv_to_rgba(huePhase, 0.95f, 1.0f),
			hsv_to_rgba(huePhase + 0.3333333f, 0.95f, 1.0f),
			hsv_to_rgba(huePhase + 0.6666667f, 0.90f, 1.0f)};
	case PalettePreset::Custom:
	case PalettePreset::Count:
	default:
		return {make_rgb_u8(0x00, 0xF5, 0xFF), make_rgb_u8(0xFF, 0x00, 0xAA),
			make_rgb_u8(0xFF, 0xE6, 0x00)};
	}
}

void apply_palette_to_config(SonicConfig &cfg, PalettePreset preset)
{
	cfg.palettePreset = preset;
	if (preset != PalettePreset::Custom) {
		const auto cols = palette_colors(preset, 0.0f);
		cfg.primaryColor = cols[0];
		cfg.secondaryColor = cols[1];
		cfg.accentColor = cols[2];
	}
}

std::optional<double> parse_double_tolerant(std::string_view s)
{
	const std::string_view t = trim_sv(s);
	if (t.empty()) {
		return std::nullopt;
	}

	size_t i = 0;
	bool neg = false;
	if (t[i] == '-') {
		neg = true;
		++i;
	} else if (t[i] == '+') {
		++i;
	}
	if (i >= t.size()) {
		return std::nullopt;
	}

	double val = 0.0;
	bool hasDigits = false;
	while (i < t.size() && t[i] >= '0' && t[i] <= '9') {
		hasDigits = true;
		val = val * 10.0 + static_cast<double>(t[i] - '0');
		++i;
	}

	if (i < t.size() && t[i] == '.') {
		++i;
		double scale = 0.1;
		while (i < t.size() && t[i] >= '0' && t[i] <= '9') {
			hasDigits = true;
			val += static_cast<double>(t[i] - '0') * scale;
			scale *= 0.1;
			++i;
		}
	}

	if (!hasDigits) {
		return std::nullopt;
	}

	if (i < t.size() && (t[i] == 'e' || t[i] == 'E')) {
		++i;
		bool expNeg = false;
		if (i < t.size() && t[i] == '-') {
			expNeg = true;
			++i;
		} else if (i < t.size() && t[i] == '+') {
			++i;
		}
		bool hasExpDigits = false;
		int expVal = 0;
		while (i < t.size() && t[i] >= '0' && t[i] <= '9') {
			hasExpDigits = true;
			if (expVal < 1000) {
				expVal = expVal * 10 + static_cast<int>(t[i] - '0');
			}
			++i;
		}
		if (!hasExpDigits) {
			return std::nullopt;
		}
		val *= std::pow(10.0, expNeg ? -expVal : expVal);
	}

	if (i != t.size()) {
		return std::nullopt;
	}

	if (neg) {
		val = -val;
	}
	if (!std::isfinite(val)) {
		return std::nullopt;
	}
	return val;
}

std::optional<int> parse_int_tolerant(std::string_view s)
{
	const auto d = parse_double_tolerant(s);
	if (!d.has_value()) {
		return std::nullopt;
	}
	const double rounded = std::round(*d);
	if (std::fabs(*d - rounded) > 1e-6) {
		return std::nullopt;
	}
	if (rounded < static_cast<double>(std::numeric_limits<int>::min()) ||
	    rounded > static_cast<double>(std::numeric_limits<int>::max())) {
		return std::nullopt;
	}
	return static_cast<int>(rounded);
}

std::optional<bool> parse_bool_tolerant(std::string_view s)
{
	const std::string tok = normalize_enum_token(s);
	if (tok == "true" || tok == "1" || tok == "yes" || tok == "on" || tok == "y" ||
	    tok == "enable" || tok == "enabled") {
		return true;
	}
	if (tok == "false" || tok == "0" || tok == "no" || tok == "off" || tok == "n" ||
	    tok == "disable" || tok == "disabled") {
		return false;
	}
	return std::nullopt;
}

const char *visual_mode_to_id(VisualMode m)
{
	switch (m) {
	case VisualMode::AuroraPlasma:
		return "aurora_plasma";
	case VisualMode::NeonTunnel:
		return "neon_tunnel";
	case VisualMode::KaleidoscopeMandala:
		return "kaleidoscope_mandala";
	case VisualMode::SpectrumHalo:
		return "spectrum_halo";
	case VisualMode::LiquidFeedback:
		return "liquid_feedback";
	case VisualMode::Count:
	default:
		return "aurora_plasma";
	}
}

std::optional<VisualMode> visual_mode_from_id(std::string_view s)
{
	const std::string tok = normalize_enum_token(s);
	if (tok == "auroraplasma" || tok == "aurora" || tok == "plasma" || tok == "0") {
		return VisualMode::AuroraPlasma;
	}
	if (tok == "neontunnel" || tok == "tunnel" || tok == "neon" || tok == "1") {
		return VisualMode::NeonTunnel;
	}
	if (tok == "kaleidoscopemandala" || tok == "kaleidoscope" || tok == "mandala" || tok == "2") {
		return VisualMode::KaleidoscopeMandala;
	}
	if (tok == "spectrumhalo" || tok == "spectrum" || tok == "halo" || tok == "3") {
		return VisualMode::SpectrumHalo;
	}
	if (tok == "liquidfeedback" || tok == "liquid" || tok == "feedback" || tok == "4") {
		return VisualMode::LiquidFeedback;
	}
	return std::nullopt;
}

const char *palette_to_id(PalettePreset p)
{
	switch (p) {
	case PalettePreset::CyberNeon:
		return "cyber_neon";
	case PalettePreset::SunsetVapor:
		return "sunset_vapor";
	case PalettePreset::EmeraldPulse:
		return "emerald_pulse";
	case PalettePreset::SolarFlare:
		return "solar_flare";
	case PalettePreset::ArcticAurora:
		return "arctic_aurora";
	case PalettePreset::DeepViolet:
		return "deep_violet";
	case PalettePreset::AutoRainbow:
		return "auto_rainbow";
	case PalettePreset::Custom:
		return "custom";
	case PalettePreset::Count:
	default:
		return "cyber_neon";
	}
}

std::optional<PalettePreset> palette_from_id(std::string_view s)
{
	const std::string tok = normalize_enum_token(s);
	if (tok == "cyberneon" || tok == "cyber" || tok == "neon" || tok == "0") {
		return PalettePreset::CyberNeon;
	}
	if (tok == "sunsetvapor" || tok == "sunset" || tok == "vapor" || tok == "1") {
		return PalettePreset::SunsetVapor;
	}
	if (tok == "emeraldpulse" || tok == "emerald" || tok == "2") {
		return PalettePreset::EmeraldPulse;
	}
	if (tok == "solarflare" || tok == "solar" || tok == "flare" || tok == "3") {
		return PalettePreset::SolarFlare;
	}
	if (tok == "arcticaurora" || tok == "arctic" || tok == "4") {
		return PalettePreset::ArcticAurora;
	}
	if (tok == "deepviolet" || tok == "violet" || tok == "5") {
		return PalettePreset::DeepViolet;
	}
	if (tok == "autorainbow" || tok == "rainbow" || tok == "6") {
		return PalettePreset::AutoRainbow;
	}
	if (tok == "custom" || tok == "7") {
		return PalettePreset::Custom;
	}
	return std::nullopt;
}

const char *logo_react_to_id(LogoReactMode m)
{
	switch (m) {
	case LogoReactMode::PulseAndGlow:
		return "pulse_and_glow";
	case LogoReactMode::PulseOnly:
		return "pulse_only";
	case LogoReactMode::FloatOrbit:
		return "float_orbit";
	case LogoReactMode::BeatBounce:
		return "beat_bounce";
	case LogoReactMode::BeatSpin:
		return "beat_spin";
	case LogoReactMode::Static:
		return "static";
	case LogoReactMode::Count:
	default:
		return "pulse_and_glow";
	}
}

std::optional<LogoReactMode> logo_react_from_id(std::string_view s)
{
	const std::string tok = normalize_enum_token(s);
	if (tok == "pulseandglow" || tok == "pulseglow" || tok == "0") {
		return LogoReactMode::PulseAndGlow;
	}
	if (tok == "pulseonly" || tok == "pulse" || tok == "1") {
		return LogoReactMode::PulseOnly;
	}
	if (tok == "floatorbit" || tok == "float" || tok == "orbit" || tok == "2") {
		return LogoReactMode::FloatOrbit;
	}
	if (tok == "beatbounce" || tok == "bounce" || tok == "3") {
		return LogoReactMode::BeatBounce;
	}
	if (tok == "beatspin" || tok == "spin" || tok == "4") {
		return LogoReactMode::BeatSpin;
	}
	if (tok == "static" || tok == "none" || tok == "off" || tok == "5") {
		return LogoReactMode::Static;
	}
	return std::nullopt;
}

const char *logo_blend_to_id(LogoBlendMode m)
{
	switch (m) {
	case LogoBlendMode::Normal:
		return "normal";
	case LogoBlendMode::Additive:
		return "additive";
	case LogoBlendMode::Screen:
		return "screen";
	case LogoBlendMode::Count:
	default:
		return "normal";
	}
}

std::optional<LogoBlendMode> logo_blend_from_id(std::string_view s)
{
	const std::string tok = normalize_enum_token(s);
	if (tok == "normal" || tok == "alpha" || tok == "0") {
		return LogoBlendMode::Normal;
	}
	if (tok == "additive" || tok == "add" || tok == "1") {
		return LogoBlendMode::Additive;
	}
	if (tok == "screen" || tok == "2") {
		return LogoBlendMode::Screen;
	}
	return std::nullopt;
}

const char *shape_mode_to_id(ShapeMode m)
{
	switch (m) {
	case ShapeMode::AutoFallback:
		return "auto_fallback";
	case ShapeMode::AlwaysBehindLogo:
		return "always_behind_logo";
	case ShapeMode::ShapesOnly:
		return "shapes_only";
	case ShapeMode::Off:
		return "off";
	case ShapeMode::Count:
	default:
		return "auto_fallback";
	}
}

std::optional<ShapeMode> shape_mode_from_id(std::string_view s)
{
	const std::string tok = normalize_enum_token(s);
	if (tok == "autofallback" || tok == "auto" || tok == "fallback" || tok == "0") {
		return ShapeMode::AutoFallback;
	}
	if (tok == "alwaysbehindlogo" || tok == "always" || tok == "behindlogo" || tok == "behind" ||
	    tok == "1") {
		return ShapeMode::AlwaysBehindLogo;
	}
	if (tok == "shapesonly" || tok == "shapes" || tok == "only" || tok == "2") {
		return ShapeMode::ShapesOnly;
	}
	if (tok == "off" || tok == "none" || tok == "disabled" || tok == "3") {
		return ShapeMode::Off;
	}
	return std::nullopt;
}

const char *shape_type_to_id(ShapeType t)
{
	switch (t) {
	case ShapeType::WaveformRing:
		return "waveform_ring";
	case ShapeType::Ring:
		return "ring";
	case ShapeType::Hexagon:
		return "hexagon";
	case ShapeType::Diamond:
		return "diamond";
	case ShapeType::Starburst:
		return "starburst";
	case ShapeType::TrianglePrism:
		return "triangle_prism";
	case ShapeType::DoubleOrbit:
		return "double_orbit";
	case ShapeType::Count:
	default:
		return "waveform_ring";
	}
}

std::optional<ShapeType> shape_type_from_id(std::string_view s)
{
	const std::string tok = normalize_enum_token(s);
	if (tok == "waveformring" || tok == "waveform" || tok == "wave" || tok == "0") {
		return ShapeType::WaveformRing;
	}
	if (tok == "ring" || tok == "circle" || tok == "1") {
		return ShapeType::Ring;
	}
	if (tok == "hexagon" || tok == "hex" || tok == "2") {
		return ShapeType::Hexagon;
	}
	if (tok == "diamond" || tok == "3") {
		return ShapeType::Diamond;
	}
	if (tok == "starburst" || tok == "star" || tok == "4") {
		return ShapeType::Starburst;
	}
	if (tok == "triangleprism" || tok == "triangle" || tok == "prism" || tok == "5") {
		return ShapeType::TrianglePrism;
	}
	if (tok == "doubleorbit" || tok == "orbit" || tok == "double" || tok == "6") {
		return ShapeType::DoubleOrbit;
	}
	return std::nullopt;
}

const char *burst_type_to_id(BurstType b)
{
	switch (b) {
	case BurstType::None:
		return "none";
	case BurstType::Shockwave:
		return "shockwave";
	case BurstType::Flash:
		return "flash";
	case BurstType::Warp:
		return "warp";
	case BurstType::Strobe:
		return "strobe";
	case BurstType::PaletteShift:
		return "palette_shift";
	case BurstType::LogoSpin:
		return "logo_spin";
	case BurstType::Count:
	default:
		return "none";
	}
}

std::optional<BurstType> burst_type_from_id(std::string_view s)
{
	const std::string tok = normalize_enum_token(s);
	if (tok == "none" || tok == "off" || tok == "0") {
		return BurstType::None;
	}
	if (tok == "shockwave" || tok == "shock" || tok == "wave" || tok == "1") {
		return BurstType::Shockwave;
	}
	if (tok == "flash" || tok == "2") {
		return BurstType::Flash;
	}
	if (tok == "warp" || tok == "3") {
		return BurstType::Warp;
	}
	if (tok == "strobe" || tok == "4") {
		return BurstType::Strobe;
	}
	if (tok == "paletteshift" || tok == "palette" || tok == "shift" || tok == "colorshift" ||
	    tok == "5") {
		return BurstType::PaletteShift;
	}
	if (tok == "logospin" || tok == "spin" || tok == "6") {
		return BurstType::LogoSpin;
	}
	return std::nullopt;
}

std::vector<NamedPreset> builtin_presets()
{
	std::vector<NamedPreset> presets;
	presets.reserve(6);

	{
		NamedPreset p;
		p.name = "Cyber Pulse";
		p.builtin = true;
		p.config.visualMode = VisualMode::AuroraPlasma;
		p.config.autoMorph = true;
		p.config.morphIntervalSec = 24.0f;
		p.config.morphTransitionSec = 2.5f;
		p.config.motionSpeed = 1.0f;
		p.config.feedbackStrength = 0.35f;
		p.config.sensitivity = 1.25f;
		p.config.bassBoost = 1.35f;
		p.config.smoothing = 0.65f;
		p.config.autoHueDrift = true;
		p.config.logoReactMode = LogoReactMode::PulseAndGlow;
		p.config.shapeMode = ShapeMode::AutoFallback;
		p.config.shapeType = ShapeType::WaveformRing;
		apply_palette_to_config(p.config, PalettePreset::CyberNeon);
		p.config.activePreset = p.name;
		p.config.clamp();
		presets.push_back(std::move(p));
	}

	{
		NamedPreset p;
		p.name = "Chill Aurora";
		p.builtin = true;
		p.config.visualMode = VisualMode::AuroraPlasma;
		p.config.autoMorph = true;
		p.config.morphIntervalSec = 36.0f;
		p.config.morphTransitionSec = 4.0f;
		p.config.motionSpeed = 0.65f;
		p.config.feedbackStrength = 0.45f;
		p.config.sensitivity = 1.05f;
		p.config.bassBoost = 1.10f;
		p.config.smoothing = 0.80f;
		p.config.autoHueDrift = true;
		p.config.logoReactMode = LogoReactMode::FloatOrbit;
		p.config.shapeMode = ShapeMode::AutoFallback;
		p.config.shapeType = ShapeType::DoubleOrbit;
		p.config.shapeScale = 0.46f;
		p.config.shapeGlow = 0.75f;
		apply_palette_to_config(p.config, PalettePreset::ArcticAurora);
		p.config.activePreset = p.name;
		p.config.clamp();
		presets.push_back(std::move(p));
	}

	{
		NamedPreset p;
		p.name = "Hype Tunnel";
		p.builtin = true;
		p.config.visualMode = VisualMode::NeonTunnel;
		p.config.autoMorph = true;
		p.config.morphIntervalSec = 16.0f;
		p.config.morphTransitionSec = 1.8f;
		p.config.motionSpeed = 1.45f;
		p.config.feedbackStrength = 0.50f;
		p.config.sensitivity = 1.50f;
		p.config.bassBoost = 1.65f;
		p.config.smoothing = 0.50f;
		p.config.autoHueDrift = true;
		p.config.logoReactMode = LogoReactMode::BeatBounce;
		p.config.logoGlowIntensity = 1.0f;
		p.config.shapeMode = ShapeMode::AlwaysBehindLogo;
		p.config.shapeType = ShapeType::Starburst;
		p.config.shapeScale = 0.50f;
		p.config.shapeGlow = 1.05f;
		apply_palette_to_config(p.config, PalettePreset::SolarFlare);
		p.config.activePreset = p.name;
		p.config.clamp();
		presets.push_back(std::move(p));
	}

	{
		NamedPreset p;
		p.name = "Minimal Halo";
		p.builtin = true;
		p.config.visualMode = VisualMode::SpectrumHalo;
		p.config.autoMorph = false;
		p.config.morphIntervalSec = 30.0f;
		p.config.morphTransitionSec = 2.5f;
		p.config.motionSpeed = 0.80f;
		p.config.feedbackStrength = 0.15f;
		p.config.sensitivity = 1.20f;
		p.config.bassBoost = 1.25f;
		p.config.smoothing = 0.72f;
		p.config.autoHueDrift = false;
		p.config.logoReactMode = LogoReactMode::PulseOnly;
		p.config.logoGlowIntensity = 0.50f;
		p.config.shapeMode = ShapeMode::AutoFallback;
		p.config.shapeType = ShapeType::Ring;
		p.config.shapeScale = 0.40f;
		p.config.shapeGlow = 0.70f;
		apply_palette_to_config(p.config, PalettePreset::EmeraldPulse);
		p.config.activePreset = p.name;
		p.config.clamp();
		presets.push_back(std::move(p));
	}

	{
		NamedPreset p;
		p.name = "Liquid Dream";
		p.builtin = true;
		p.config.visualMode = VisualMode::LiquidFeedback;
		p.config.autoMorph = true;
		p.config.morphIntervalSec = 28.0f;
		p.config.morphTransitionSec = 3.5f;
		p.config.motionSpeed = 0.90f;
		p.config.feedbackStrength = 0.72f;
		p.config.sensitivity = 1.30f;
		p.config.bassBoost = 1.40f;
		p.config.smoothing = 0.75f;
		p.config.autoHueDrift = true;
		p.config.logoReactMode = LogoReactMode::FloatOrbit;
		p.config.shapeMode = ShapeMode::AutoFallback;
		p.config.shapeType = ShapeType::Hexagon;
		p.config.shapeScale = 0.44f;
		p.config.shapeGlow = 0.90f;
		apply_palette_to_config(p.config, PalettePreset::SunsetVapor);
		p.config.activePreset = p.name;
		p.config.clamp();
		presets.push_back(std::move(p));
	}

	{
		NamedPreset p;
		p.name = "Stream Branded";
		p.builtin = true;
		p.config.visualMode = VisualMode::KaleidoscopeMandala;
		p.config.autoMorph = true;
		p.config.morphIntervalSec = 32.0f;
		p.config.morphTransitionSec = 3.0f;
		p.config.motionSpeed = 0.85f;
		p.config.feedbackStrength = 0.25f;
		p.config.sensitivity = 1.20f;
		p.config.bassBoost = 1.30f;
		p.config.smoothing = 0.70f;
		p.config.autoHueDrift = false;
		p.config.logoScale = 0.48f;
		p.config.logoOpacity = 1.0f;
		p.config.logoReactMode = LogoReactMode::PulseAndGlow;
		p.config.logoBlendMode = LogoBlendMode::Normal;
		p.config.logoGlowIntensity = 0.95f;
		p.config.shapeMode = ShapeMode::AlwaysBehindLogo;
		p.config.shapeType = ShapeType::TrianglePrism;
		p.config.shapeScale = 0.55f;
		p.config.shapeGlow = 0.75f;
		apply_palette_to_config(p.config, PalettePreset::DeepViolet);
		p.config.activePreset = p.name;
		p.config.clamp();
		presets.push_back(std::move(p));
	}

	return presets;
}

std::optional<NamedPreset> find_preset_by_name(const std::vector<NamedPreset> &presets,
					       std::string_view name)
{
	const std::string_view target = trim_sv(name);
	if (target.empty()) {
		return std::nullopt;
	}
	for (const auto &p : presets) {
		if (trim_sv(p.name) == target) {
			return p;
		}
	}
	for (const auto &p : presets) {
		if (equals_ignore_case(trim_sv(p.name), target)) {
			return p;
		}
	}
	return std::nullopt;
}

std::string json_escape(std::string_view s)
{
	static constexpr char kHex[] = "0123456789ABCDEF";
	std::string out;
	out.reserve(s.size() + 8);
	for (char ch : s) {
		const unsigned char uc = static_cast<unsigned char>(ch);
		switch (ch) {
		case '"':
			out += "\\\"";
			break;
		case '\\':
			out += "\\\\";
			break;
		case '\b':
			out += "\\b";
			break;
		case '\f':
			out += "\\f";
			break;
		case '\n':
			out += "\\n";
			break;
		case '\r':
			out += "\\r";
			break;
		case '\t':
			out += "\\t";
			break;
		default:
			if (uc < 0x20u) {
				out += "\\u00";
				out.push_back(kHex[(uc >> 4) & 0x0Fu]);
				out.push_back(kHex[uc & 0x0Fu]);
			} else {
				out.push_back(ch);
			}
			break;
		}
	}
	return out;
}

std::string serialize_presets_json(const std::vector<NamedPreset> &userPresets)
{
	std::string out;
	out.reserve(userPresets.size() * 768 + 64);
	out += "{\n  \"version\": 1,\n  \"presets\": [\n";

	for (size_t i = 0; i < userPresets.size(); ++i) {
		const NamedPreset &p = userPresets[i];
		const SonicConfig &c = p.config;

		out += "    {\n";
		out += "      \"name\": \"" + json_escape(p.name) + "\",\n";
		out += std::string("      \"builtin\": ") + (p.builtin ? "true" : "false") + ",\n";
		out += "      \"config\": {\n";
		out += "        \"" + std::string(keys::kWidth) + "\": " + std::to_string(c.width) +
		       ",\n";
		out += "        \"" + std::string(keys::kHeight) + "\": " + std::to_string(c.height) +
		       ",\n";
		out += "        \"" + std::string(keys::kRenderScale) + "\": " +
		       format_float_json(c.renderScale) + ",\n";
		out += "        \"" + std::string(keys::kHdr16f) + "\": " +
		       (c.hdr16f ? "true" : "false") + ",\n";
		out += "        \"" + std::string(keys::kRtxLowLoad) + "\": " +
		       (c.rtxLowLoadMode ? "true" : "false") + ",\n";

		out += "        \"" + std::string(keys::kAudioSourceUuid) + "\": \"" +
		       json_escape(c.audioSourceUuid) + "\",\n";
		out += "        \"" + std::string(keys::kMixTrack) + "\": " +
		       std::to_string(c.mixTrack) + ",\n";
		out += "        \"" + std::string(keys::kFollowVolume) + "\": " +
		       (c.followSourceVolume ? "true" : "false") + ",\n";
		out += "        \"" + std::string(keys::kSensitivity) + "\": " +
		       format_float_json(c.sensitivity) + ",\n";
		out += "        \"" + std::string(keys::kBassBoost) + "\": " +
		       format_float_json(c.bassBoost) + ",\n";
		out += "        \"" + std::string(keys::kSmoothing) + "\": " +
		       format_float_json(c.smoothing) + ",\n";

		out += "        \"" + std::string(keys::kVisualMode) + "\": \"" +
		       visual_mode_to_id(c.visualMode) + "\",\n";
		out += "        \"" + std::string(keys::kAutoMorph) + "\": " +
		       (c.autoMorph ? "true" : "false") + ",\n";
		out += "        \"" + std::string(keys::kMorphInterval) + "\": " +
		       format_float_json(c.morphIntervalSec) + ",\n";
		out += "        \"" + std::string(keys::kMorphTransition) + "\": " +
		       format_float_json(c.morphTransitionSec) + ",\n";
		out += "        \"" + std::string(keys::kMotionSpeed) + "\": " +
		       format_float_json(c.motionSpeed) + ",\n";
		out += "        \"" + std::string(keys::kFeedbackStrength) + "\": " +
		       format_float_json(c.feedbackStrength) + ",\n";
		out += "        \"" + std::string(keys::kBgOpacity) + "\": " +
		       format_float_json(c.bgOpacity) + ",\n";

		out += "        \"" + std::string(keys::kPalettePreset) + "\": \"" +
		       palette_to_id(c.palettePreset) + "\",\n";
		out += "        \"" + std::string(keys::kPrimaryColor) + "\": \"" +
		       format_hex_color(c.primaryColor, true) + "\",\n";
		out += "        \"" + std::string(keys::kSecondaryColor) + "\": \"" +
		       format_hex_color(c.secondaryColor, true) + "\",\n";
		out += "        \"" + std::string(keys::kAccentColor) + "\": \"" +
		       format_hex_color(c.accentColor, true) + "\",\n";
		out += "        \"" + std::string(keys::kAutoHueDrift) + "\": " +
		       (c.autoHueDrift ? "true" : "false") + ",\n";

		out += "        \"" + std::string(keys::kLogoPath) + "\": \"" +
		       json_escape(c.logoPath) + "\",\n";
		out += "        \"" + std::string(keys::kLogoScale) + "\": " +
		       format_float_json(c.logoScale) + ",\n";
		out += "        \"" + std::string(keys::kLogoOpacity) + "\": " +
		       format_float_json(c.logoOpacity) + ",\n";
		out += "        \"" + std::string(keys::kLogoOffsetX) + "\": " +
		       format_float_json(c.logoOffsetX) + ",\n";
		out += "        \"" + std::string(keys::kLogoOffsetY) + "\": " +
		       format_float_json(c.logoOffsetY) + ",\n";
		out += "        \"" + std::string(keys::kLogoReactMode) + "\": \"" +
		       logo_react_to_id(c.logoReactMode) + "\",\n";
		out += "        \"" + std::string(keys::kLogoBlendMode) + "\": \"" +
		       logo_blend_to_id(c.logoBlendMode) + "\",\n";
		out += "        \"" + std::string(keys::kLogoGlow) + "\": " +
		       format_float_json(c.logoGlowIntensity) + ",\n";

		out += "        \"" + std::string(keys::kShapeMode) + "\": \"" +
		       shape_mode_to_id(c.shapeMode) + "\",\n";
		out += "        \"" + std::string(keys::kShapeType) + "\": \"" +
		       shape_type_to_id(c.shapeType) + "\",\n";
		out += "        \"" + std::string(keys::kShapeScale) + "\": " +
		       format_float_json(c.shapeScale) + ",\n";
		out += "        \"" + std::string(keys::kShapeGlow) + "\": " +
		       format_float_json(c.shapeGlow) + ",\n";

		out += "        \"" + std::string(keys::kActivePreset) + "\": \"" +
		       json_escape(c.activePreset) + "\"\n";
		out += "      }\n";
		out += (i + 1 < userPresets.size()) ? "    },\n" : "    }\n";
	}

	out += "  ]\n}\n";
	return out;
}

std::vector<NamedPreset> deserialize_presets_json(std::string_view jsonText)
{
	std::vector<NamedPreset> result;
	JsonParser parser(jsonText);
	const auto root = parser.parse();
	if (!root.has_value()) {
		return result;
	}

	const JsonValue *arr = nullptr;
	if (root->type == JsonValue::Type::Array) {
		arr = &(*root);
	} else if (root->type == JsonValue::Type::Object) {
		const JsonValue *presetsNode = root->find("presets");
		if (presetsNode != nullptr && presetsNode->type == JsonValue::Type::Array) {
			arr = presetsNode;
		}
	}
	if (arr == nullptr) {
		return result;
	}

	result.reserve(arr->arrVal.size());
	for (const JsonValue &item : arr->arrVal) {
		if (item.type != JsonValue::Type::Object) {
			continue;
		}
		const JsonValue *nameNode = item.find("name");
		if (nameNode == nullptr || nameNode->type != JsonValue::Type::String ||
		    trim_sv(nameNode->strVal).empty()) {
			continue;
		}

		NamedPreset preset;
		preset.name = nameNode->strVal;
		if (const auto b = json_to_bool(item.find("builtin")); b.has_value()) {
			preset.builtin = *b;
		}

		const JsonValue *cfgObj = item.find("config");
		if (cfgObj != nullptr && cfgObj->type == JsonValue::Type::Object) {
			SonicConfig &c = preset.config;

			if (const auto v = json_to_int(cfgObj->find(keys::kWidth));
			    v.has_value() && *v > 0) {
				c.width = static_cast<uint32_t>(*v);
			}
			if (const auto v = json_to_int(cfgObj->find(keys::kHeight));
			    v.has_value() && *v > 0) {
				c.height = static_cast<uint32_t>(*v);
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kRenderScale));
			    v.has_value()) {
				c.renderScale = static_cast<float>(*v);
			}
			if (const auto v = json_to_bool(cfgObj->find(keys::kHdr16f)); v.has_value()) {
				c.hdr16f = *v;
			}
			if (const auto v = json_to_bool(cfgObj->find(keys::kRtxLowLoad));
			    v.has_value()) {
				c.rtxLowLoadMode = *v;
			}

			if (const JsonValue *s = cfgObj->find(keys::kAudioSourceUuid);
			    s != nullptr && s->type == JsonValue::Type::String) {
				c.audioSourceUuid = s->strVal;
			}
			if (const auto v = json_to_int(cfgObj->find(keys::kMixTrack)); v.has_value()) {
				c.mixTrack = *v;
			}
			if (const auto v = json_to_bool(cfgObj->find(keys::kFollowVolume));
			    v.has_value()) {
				c.followSourceVolume = *v;
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kSensitivity));
			    v.has_value()) {
				c.sensitivity = static_cast<float>(*v);
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kBassBoost));
			    v.has_value()) {
				c.bassBoost = static_cast<float>(*v);
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kSmoothing));
			    v.has_value()) {
				c.smoothing = static_cast<float>(*v);
			}

			if (const auto v = json_to_enum<VisualMode>(
				    cfgObj->find(keys::kVisualMode), visual_mode_from_id,
				    static_cast<int>(VisualMode::Count));
			    v.has_value()) {
				c.visualMode = *v;
			}
			if (const auto v = json_to_bool(cfgObj->find(keys::kAutoMorph));
			    v.has_value()) {
				c.autoMorph = *v;
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kMorphInterval));
			    v.has_value()) {
				c.morphIntervalSec = static_cast<float>(*v);
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kMorphTransition));
			    v.has_value()) {
				c.morphTransitionSec = static_cast<float>(*v);
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kMotionSpeed));
			    v.has_value()) {
				c.motionSpeed = static_cast<float>(*v);
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kFeedbackStrength));
			    v.has_value()) {
				c.feedbackStrength = static_cast<float>(*v);
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kBgOpacity));
			    v.has_value()) {
				c.bgOpacity = static_cast<float>(*v);
			}

			if (const auto v = json_to_enum<PalettePreset>(
				    cfgObj->find(keys::kPalettePreset), palette_from_id,
				    static_cast<int>(PalettePreset::Count));
			    v.has_value()) {
				apply_palette_to_config(c, *v);
			}
			if (const auto col = json_to_color(cfgObj->find(keys::kPrimaryColor));
			    col.has_value()) {
				c.primaryColor = *col;
			}
			if (const auto col = json_to_color(cfgObj->find(keys::kSecondaryColor));
			    col.has_value()) {
				c.secondaryColor = *col;
			}
			if (const auto col = json_to_color(cfgObj->find(keys::kAccentColor));
			    col.has_value()) {
				c.accentColor = *col;
			}
			if (const auto v = json_to_bool(cfgObj->find(keys::kAutoHueDrift));
			    v.has_value()) {
				c.autoHueDrift = *v;
			}

			if (const JsonValue *s = cfgObj->find(keys::kLogoPath);
			    s != nullptr && s->type == JsonValue::Type::String) {
				c.logoPath = s->strVal;
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kLogoScale));
			    v.has_value()) {
				c.logoScale = static_cast<float>(*v);
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kLogoOpacity));
			    v.has_value()) {
				c.logoOpacity = static_cast<float>(*v);
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kLogoOffsetX));
			    v.has_value()) {
				c.logoOffsetX = static_cast<float>(*v);
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kLogoOffsetY));
			    v.has_value()) {
				c.logoOffsetY = static_cast<float>(*v);
			}
			if (const auto v = json_to_enum<LogoReactMode>(
				    cfgObj->find(keys::kLogoReactMode), logo_react_from_id,
				    static_cast<int>(LogoReactMode::Count));
			    v.has_value()) {
				c.logoReactMode = *v;
			}
			if (const auto v = json_to_enum<LogoBlendMode>(
				    cfgObj->find(keys::kLogoBlendMode), logo_blend_from_id,
				    static_cast<int>(LogoBlendMode::Count));
			    v.has_value()) {
				c.logoBlendMode = *v;
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kLogoGlow));
			    v.has_value()) {
				c.logoGlowIntensity = static_cast<float>(*v);
			}

			if (const auto v = json_to_enum<ShapeMode>(
				    cfgObj->find(keys::kShapeMode), shape_mode_from_id,
				    static_cast<int>(ShapeMode::Count));
			    v.has_value()) {
				c.shapeMode = *v;
			}
			if (const auto v = json_to_enum<ShapeType>(
				    cfgObj->find(keys::kShapeType), shape_type_from_id,
				    static_cast<int>(ShapeType::Count));
			    v.has_value()) {
				c.shapeType = *v;
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kShapeScale));
			    v.has_value()) {
				c.shapeScale = static_cast<float>(*v);
			}
			if (const auto v = json_to_double(cfgObj->find(keys::kShapeGlow));
			    v.has_value()) {
				c.shapeGlow = static_cast<float>(*v);
			}

			if (const JsonValue *s = cfgObj->find(keys::kActivePreset);
			    s != nullptr && s->type == JsonValue::Type::String && !s->strVal.empty()) {
				c.activePreset = s->strVal;
			} else {
				c.activePreset = preset.name;
			}
		} else {
			preset.config.activePreset = preset.name;
		}

		preset.config.clamp();
		result.push_back(std::move(preset));
	}

	return result;
}

} // namespace sonicmorph
