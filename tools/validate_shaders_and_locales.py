#!/usr/bin/env python3
"""Static validator for SonicMorph (obs-sonicmorph) shaders, uniforms, locales, and manifests.

Checks:
  1. Every data/effects/*.effect file is strictly HLSL SM 4.0 compatible (no forbidden SM 5.0
     or non-D3D11 tokens), declares ViewProj, and declares technique Draw.
  2. Every gs_effect_get_param_by_name(..., "<name>") call in src/obs/sonicmorph_source.cpp
     (and any other source file under src/) matches a declared uniform in data/effects/*.effect.
  3. data/locale/en-US.ini is valid UTF-8 without BOM, has no duplicate keys or empty values,
     and defines every obs_module_text("...") key referenced anywhere in src/.
  4. buildspec.json and cmake/common/resources/manifest.json.in are valid JSON / JSON templates
     with consistent metadata fields.
"""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parent.parent

# Forbidden HLSL SM 5.0 / non-OBS-D3D11 tokens (checked on comment-stripped shader code).
FORBIDDEN_SHADER_PATTERNS: list[tuple[str, re.Pattern[str]]] = [
    ("texture_rect", re.compile(r"\btexture_rect\b")),
    ("RWTexture", re.compile(r"\bRWTexture\w*\b")),
    ("RWStructuredBuffer", re.compile(r"\bRWStructuredBuffer\b")),
    ("Interlocked*", re.compile(r"\bInterlocked\w*\b")),
    ("GatherRed", re.compile(r"\bGatherRed\b")),
    ("GatherGreen", re.compile(r"\bGatherGreen\b")),
    ("GatherBlue", re.compile(r"\bGatherBlue\b")),
    ("GatherAlpha", re.compile(r"\bGatherAlpha\b")),
    ("reversebits", re.compile(r"\breversebits\b")),
    ("countbits", re.compile(r"\bcountbits\b")),
    ("firstbithigh", re.compile(r"\bfirstbithigh\b")),
    ("firstbitlow", re.compile(r"\bfirstbitlow\b")),
    ("rcp(", re.compile(r"\brcp\s*\(")),
    ("fma(", re.compile(r"\bfma\s*\(")),
]

# Reserved HLSL keywords that must not be used as variable/parameter identifiers in D3D11 SM 4.0.
# (e.g. `float centroid = ...;` fails d3dcompiler_47.dll with E5000 unexpected KW_CENTROID.)
HLSL_RESERVED_IDENT_RE = re.compile(
    r"\b(?:float[1-4]?(?:x[1-4])?|int[1-4]?|uint[1-4]?|bool[1-4]?|half[1-4]?)\s+"
    r"(centroid|sample|linear|noperspective|nointerpolation|point|line|triangle|"
    r"precise|snorm|unorm|matrix|vector|lineadj|triangleadj|namespace|register|"
    r"packoffset|shared|groupshared|globallycoherent|row_major|column_major)\b"
)

# Known CMake placeholders configured into manifest.json.in
MANIFEST_PLACEHOLDERS = {
    "_display_name",
    "_name",
    "_bundleId",
    "_version",
    "_description",
    "_website",
}


def strip_c_comments(text: str) -> str:
    """Strip /* ... */ and // ... comments while preserving line count and string literals."""
    out: list[str] = []
    i = 0
    n = len(text)
    while i < n:
        ch = text[i]
        # Preserve double-quoted string literals
        if ch == '"':
            out.append(ch)
            i += 1
            while i < n:
                c2 = text[i]
                out.append(c2)
                if c2 == "\\" and i + 1 < n:
                    out.append(text[i + 1])
                    i += 2
                    continue
                i += 1
                if c2 == '"':
                    break
            continue
        # Line comment
        if ch == "/" and i + 1 < n and text[i + 1] == "/":
            i += 2
            while i < n and text[i] != "\n":
                i += 1
            continue
        # Block comment (preserve newlines for accurate line numbers)
        if ch == "/" and i + 1 < n and text[i + 1] == "*":
            i += 2
            while i + 1 < n and not (text[i] == "*" and text[i + 1] == "/"):
                if text[i] == "\n":
                    out.append("\n")
                i += 1
            i += 2
            continue
        out.append(ch)
        i += 1
    return "".join(out)


def extract_top_level_code(stripped_shader: str) -> str:
    """Return only brace-depth-0 statements from a comment-stripped .effect shader."""
    out: list[str] = []
    depth = 0
    for ch in stripped_shader:
        if ch == "{":
            depth += 1
            out.append(" ")
        elif ch == "}":
            depth = max(0, depth - 1)
            out.append(";")
        elif depth == 0:
            out.append(ch)
        elif ch == "\n":
            out.append("\n")
    return "".join(out)


def extract_shader_uniforms(stripped_shader: str) -> set[str]:
    """Extract declared uniform / top-level texture parameter names from an OBS .effect file."""
    top_level = extract_top_level_code(stripped_shader)
    uniforms: set[str] = set()

    # Match statements like:
    #   uniform float4x4 ViewProj;
    #   uniform texture2d audio_tex;
    #   uniform float2 resolution = {1920.0, 1080.0};
    #   texture2d image;
    stmt_re = re.compile(
        r"(?:^|[;\n])\s*(?:(uniform)\s+)?([A-Za-z_][A-Za-z0-9_]*)\s+([^;]+);"
    )
    skip_leading_keywords = {
        "struct",
        "technique",
        "sampler_state",
        "pass",
        "return",
        "typedef",
        "const",
        "static",
    }
    implicit_uniform_types = {
        "texture2d",
        "texture3d",
        "texture_cube",
        "texture1d",
    }

    for match in stmt_re.finditer(top_level):
        has_uniform_kw = match.group(1) is not None
        type_name = match.group(2)
        decl_rest = match.group(3).strip()

        if type_name in skip_leading_keywords:
            continue
        if not has_uniform_kw and type_name not in implicit_uniform_types:
            continue
        # Ignore function declarations (contain '(' before '=' if any)
        before_eq = decl_rest.split("=", 1)[0]
        if "(" in before_eq:
            continue

        # Handle comma-separated declarators if any
        for part in before_eq.split(","):
            part = part.strip()
            if not part:
                continue
            # Strip array suffix like foo[4] and optional semantics like : WORLD
            part = part.split(":", 1)[0].strip()
            name_match = re.match(r"^([A-Za-z_][A-Za-z0-9_]*)", part)
            if name_match:
                uniforms.add(name_match.group(1))

    return uniforms


def validate_shaders(errors: list[str]) -> dict[str, set[str]]:
    """Validate all data/effects/*.effect files and return map of filename -> uniform set."""
    effects_dir = REPO_ROOT / "data" / "effects"
    shader_uniforms: dict[str, set[str]] = {}

    if not effects_dir.is_dir():
        errors.append(f"Missing effects directory: {effects_dir}")
        return shader_uniforms

    effect_files = sorted(effects_dir.glob("*.effect"))
    if not effect_files:
        errors.append(f"No .effect files found in {effects_dir}")
        return shader_uniforms

    for path in effect_files:
        rel = path.relative_to(REPO_ROOT)
        try:
            raw = path.read_text(encoding="utf-8")
        except UnicodeDecodeError as exc:
            errors.append(f"{rel}: not valid UTF-8 ({exc})")
            continue

        stripped = strip_c_comments(raw)

        # 1. Forbidden SM 5.0 / incompatible tokens
        for label, pattern in FORBIDDEN_SHADER_PATTERNS:
            for m in pattern.finditer(stripped):
                line_no = stripped.count("\n", 0, m.start()) + 1
                errors.append(
                    f"{rel}:{line_no}: forbidden SM 5.0 / non-D3D11 token '{label}' ({m.group(0)!r})"
                )

        # 1b. Reserved HLSL keywords used as variable/parameter names
        for m in HLSL_RESERVED_IDENT_RE.finditer(stripped):
            line_no = stripped.count("\n", 0, m.start()) + 1
            errors.append(
                f"{rel}:{line_no}: reserved HLSL keyword '{m.group(1)}' used as identifier ({m.group(0)!r})"
            )

        # 2. Extract uniforms & require ViewProj
        uniforms = extract_shader_uniforms(stripped)
        shader_uniforms[path.name] = uniforms

        if "ViewProj" not in uniforms:
            errors.append(f"{rel}: missing required 'uniform float4x4 ViewProj;' declaration")

        # 3. Require technique Draw
        if not re.search(r"\btechnique\s+Draw\b", stripped):
            errors.append(f"{rel}: missing required 'technique Draw' block")

    print(
        f"[OK] Checked {len(effect_files)} shader file(s): "
        + ", ".join(f"{name} ({len(u)} uniforms)" for name, u in shader_uniforms.items())
    )
    return shader_uniforms


def infer_target_effect(expr: str, shader_uniforms: dict[str, set[str]]) -> str | None:
    """Best-effort map from C++ gs_effect_t expression to specific .effect filename."""
    lowered = expr.lower()
    for filename in shader_uniforms:
        stem = Path(filename).stem.lower()
        # e.g. sonicmorph_canvas -> "canvas"
        suffix = stem.split("_")[-1]
        if stem in lowered or (len(suffix) >= 4 and suffix in lowered):
            return filename
    return None


def validate_uniform_cross_references(
    shader_uniforms: dict[str, set[str]], errors: list[str]
) -> None:
    """Cross-check gs_effect_get_param_by_name() calls against declared .effect uniforms."""
    source_cpp = REPO_ROOT / "src" / "obs" / "sonicmorph_source.cpp"
    if not source_cpp.is_file():
        errors.append(f"Missing expected source file: {source_cpp.relative_to(REPO_ROOT)}")
        return

    all_uniforms: set[str] = set().union(*shader_uniforms.values()) if shader_uniforms else set()
    param_re = re.compile(
        r'gs_effect_get_param_by_name\s*\(\s*([^,]+?)\s*,\s*"([^"]+)"\s*\)',
        re.MULTILINE | re.DOTALL,
    )

    src_files = sorted(
        p for p in (REPO_ROOT / "src").rglob("*") if p.suffix in {".c", ".cc", ".cpp", ".h", ".hpp"}
    )
    total_refs = 0

    for path in src_files:
        rel = path.relative_to(REPO_ROOT)
        text = strip_c_comments(path.read_text(encoding="utf-8"))
        for match in param_re.finditer(text):
            total_refs += 1
            effect_expr = " ".join(match.group(1).split())
            param_name = match.group(2)
            line_no = text.count("\n", 0, match.start()) + 1

            if param_name not in all_uniforms:
                errors.append(
                    f"{rel}:{line_no}: gs_effect_get_param_by_name({effect_expr}, \"{param_name}\") "
                    f"references unknown uniform '{param_name}' (not declared in any data/effects/*.effect)"
                )
                continue

            specific_file = infer_target_effect(effect_expr, shader_uniforms)
            if specific_file and param_name not in shader_uniforms[specific_file]:
                errors.append(
                    f"{rel}:{line_no}: gs_effect_get_param_by_name({effect_expr}, \"{param_name}\") "
                    f"references uniform '{param_name}' which is NOT declared in data/effects/{specific_file}"
                )

    if total_refs == 0:
        errors.append(
            "No gs_effect_get_param_by_name(...) calls found in src/ — expected shader uniform bindings."
        )
    else:
        print(f"[OK] Verified {total_refs} gs_effect_get_param_by_name() uniform reference(s)")


def validate_locales(errors: list[str]) -> None:
    """Validate data/locale/en-US.ini and every obs_module_text(...) usage in src/."""
    locale_path = REPO_ROOT / "data" / "locale" / "en-US.ini"
    rel_locale = locale_path.relative_to(REPO_ROOT)

    if not locale_path.is_file():
        errors.append(f"Missing locale file: {rel_locale}")
        return

    raw_bytes = locale_path.read_bytes()
    if raw_bytes.startswith(b"\xef\xbb\xbf"):
        errors.append(f"{rel_locale}: must be UTF-8 WITHOUT BOM (found UTF-8 BOM prefix)")

    try:
        content = raw_bytes.decode("utf-8")
    except UnicodeDecodeError as exc:
        errors.append(f"{rel_locale}: invalid UTF-8 encoding ({exc})")
        return

    locale_keys: dict[str, int] = {}
    for lineno, line in enumerate(content.splitlines(), start=1):
        stripped = line.strip()
        if not stripped or stripped.startswith("#") or stripped.startswith(";"):
            continue

        if "=" not in line:
            errors.append(f"{rel_locale}:{lineno}: malformed line without '=': {line!r}")
            continue

        key_raw, val_raw = line.split("=", 1)
        key = key_raw.strip()
        val = val_raw.strip()

        if not key:
            errors.append(f"{rel_locale}:{lineno}: empty locale key")
            continue

        if key in locale_keys:
            errors.append(
                f"{rel_locale}:{lineno}: duplicate locale key '{key}' "
                f"(first defined at line {locale_keys[key]})"
            )
            continue

        # Unquote OBS .ini value if quoted
        if len(val) >= 2 and val[0] == '"' and val[-1] == '"':
            unquoted = val[1:-1]
        else:
            unquoted = val

        if not unquoted.strip():
            errors.append(f"{rel_locale}:{lineno}: empty locale value for key '{key}'")
            continue

        locale_keys[key] = lineno

    if not locale_keys:
        errors.append(f"{rel_locale}: contains no locale entries")
        return

    # Scan all src/ files for obs_module_text("...")
    text_call_re = re.compile(r'\bobs_module_text\s*\(\s*"([^"]*)"\s*\)', re.MULTILINE)
    src_dir = REPO_ROOT / "src"
    src_files = sorted(
        p for p in src_dir.rglob("*") if p.suffix in {".c", ".cc", ".cpp", ".h", ".hpp"}
    )

    used_keys: set[str] = set()
    ref_count = 0
    for path in src_files:
        rel = path.relative_to(REPO_ROOT)
        stripped = strip_c_comments(path.read_text(encoding="utf-8"))
        for match in text_call_re.finditer(stripped):
            key = match.group(1)
            line_no = stripped.count("\n", 0, match.start()) + 1
            ref_count += 1
            used_keys.add(key)
            if key not in locale_keys:
                errors.append(
                    f"{rel}:{line_no}: obs_module_text(\"{key}\") not found in {rel_locale}"
                )

    print(
        f"[OK] Verified {len(locale_keys)} locale entries in {rel_locale} "
        f"against {ref_count} obs_module_text() call(s) ({len(used_keys)} unique keys)"
    )


def validate_buildspec_and_manifest(errors: list[str]) -> None:
    """Validate buildspec.json and cmake/common/resources/manifest.json.in."""
    buildspec_path = REPO_ROOT / "buildspec.json"
    manifest_in_path = REPO_ROOT / "cmake" / "common" / "resources" / "manifest.json.in"

    buildspec: dict | None = None
    if not buildspec_path.is_file():
        errors.append("Missing buildspec.json")
    else:
        try:
            buildspec = json.loads(buildspec_path.read_text(encoding="utf-8"))
        except json.JSONDecodeError as exc:
            errors.append(f"buildspec.json: invalid JSON ({exc})")

    if isinstance(buildspec, dict):
        for field in ("name", "displayName", "version", "author", "website", "email"):
            val = buildspec.get(field)
            if not isinstance(val, str) or not val.strip():
                errors.append(f"buildspec.json: missing or empty string field '{field}'")

        bundle_id = buildspec.get("platformConfig", {}).get("macos", {}).get("bundleId")
        if not isinstance(bundle_id, str) or not bundle_id.strip():
            errors.append("buildspec.json: missing platformConfig.macos.bundleId")

        deps = buildspec.get("dependencies", {})
        for dep_name in ("obs-studio", "prebuilt", "qt6"):
            dep = deps.get(dep_name)
            if not isinstance(dep, dict):
                errors.append(f"buildspec.json: missing dependency '{dep_name}'")
                continue
            for sub in ("version", "baseUrl", "label"):
                if not isinstance(dep.get(sub), str) or not dep[sub].strip():
                    errors.append(f"buildspec.json: dependency '{dep_name}' missing '{sub}'")
            win_hash = dep.get("hashes", {}).get("windows-x64")
            if not isinstance(win_hash, str) or not re.fullmatch(r"[0-9a-fA-F]{64}", win_hash):
                errors.append(
                    f"buildspec.json: dependency '{dep_name}' has invalid windows-x64 SHA-256 hash"
                )

    if not manifest_in_path.is_file():
        errors.append("Missing cmake/common/resources/manifest.json.in")
        return

    manifest_tmpl = manifest_in_path.read_text(encoding="utf-8")
    placeholders = set(re.findall(r"@([A-Za-z0-9_]+)@", manifest_tmpl))
    unknown = placeholders - MANIFEST_PLACEHOLDERS
    if unknown:
        errors.append(
            f"cmake/common/resources/manifest.json.in: unrecognized CMake placeholder(s): {sorted(unknown)}"
        )

    if isinstance(buildspec, dict):
        substitutions = {
            "_display_name": str(buildspec.get("displayName", "")),
            "_name": str(buildspec.get("name", "")),
            "_bundleId": str(buildspec.get("platformConfig", {}).get("macos", {}).get("bundleId", "")),
            "_version": str(buildspec.get("version", "")),
            "_description": "Ever-changing GPU sound-reactive visual screen for OBS Studio 33+.",
            "_website": str(buildspec.get("website", "")),
        }
        rendered = manifest_tmpl
        for key, value in substitutions.items():
            rendered = rendered.replace(f"@{key}@", value)

        try:
            manifest_obj = json.loads(rendered)
        except json.JSONDecodeError as exc:
            errors.append(f"cmake/common/resources/manifest.json.in: rendered template is invalid JSON ({exc})")
            return

        expected_fields = {
            "display_name": substitutions["_display_name"],
            "name": substitutions["_name"],
            "id": substitutions["_bundleId"],
            "version": substitutions["_version"],
        }
        for key, expected_val in expected_fields.items():
            if manifest_obj.get(key) != expected_val:
                errors.append(
                    f"manifest.json.in: field '{key}' rendered to {manifest_obj.get(key)!r}, "
                    f"expected {expected_val!r} from buildspec.json"
                )

        if not isinstance(manifest_obj.get("description"), str) or not manifest_obj["description"].strip():
            errors.append("manifest.json.in: missing or empty 'description' field")

        urls = manifest_obj.get("urls")
        if not isinstance(urls, dict):
            errors.append("manifest.json.in: missing 'urls' object")
        else:
            for url_key in ("repository", "website", "support"):
                val = urls.get(url_key)
                if not isinstance(val, str) or not val.startswith("http"):
                    errors.append(f"manifest.json.in: invalid urls.{url_key}: {val!r}")

    print("[OK] Verified buildspec.json and cmake/common/resources/manifest.json.in")


def main() -> int:
    errors: list[str] = []

    shader_uniforms = validate_shaders(errors)
    validate_uniform_cross_references(shader_uniforms, errors)
    validate_locales(errors)
    validate_buildspec_and_manifest(errors)

    if errors:
        print(f"\n[FAIL] Validation failed with {len(errors)} error(s):", file=sys.stderr)
        for err in errors:
            print(f"  - {err}", file=sys.stderr)
        return 1

    print("\n[PASS] All shader, uniform, locale, buildspec, and manifest checks passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
