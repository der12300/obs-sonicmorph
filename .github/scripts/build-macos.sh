#!/usr/bin/env bash
# SonicMorph (obs-sonicmorph) — Native macOS Universal (arm64 + x86_64) build & test script
# Works both in GitHub Actions CI (macos-26 + Xcode 26.5) and locally on macOS.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

CONFIG="RelWithDebInfo"
PRESET="macos-ci"
LOCAL_MODE=0

while [[ $# -gt 0 ]]; do
  case "$1" in
    -c|--config)
      CONFIG="$2"
      shift 2
      ;;
    -p|--preset)
      PRESET="$2"
      shift 2
      ;;
    --local)
      LOCAL_MODE=1
      PRESET="macos"
      shift
      ;;
    *)
      echo "Unknown option: $1" >&2
      exit 2
      ;;
  esac
done

if [[ "$(uname -s)" != "Darwin" ]]; then
  echo "Error: build-macos.sh must be run on macOS." >&2
  exit 1
fi

cd "$REPO_ROOT"

PRODUCT_NAME="$(python3 -c 'import json; print(json.load(open("buildspec.json"))["name"])')"
PRODUCT_VERSION="$(python3 -c 'import json; print(json.load(open("buildspec.json"))["version"])')"

export NSUnbufferedIO=YES
export CODESIGN_IDENT="${CODESIGN_IDENT:--}"
export CODESIGN_TEAM="${CODESIGN_TEAM:-}"

echo "=== Building ${PRODUCT_NAME} v${PRODUCT_VERSION} for macOS Universal (${CONFIG}, preset=${PRESET}) ==="
xcodebuild -version
echo "macOS SDK: $(xcrun --sdk macosx --show-sdk-platform-version)"

if [[ "$LOCAL_MODE" -eq 1 ]]; then
  cmake --preset "$PRESET" -DSKIP_OBS_DEBUG_BUILD=ON
else
  cmake --preset "$PRESET"
fi

echo "=== Compiling Universal (arm64 + x86_64) plugin and core unit tests ==="
cmake --build build_macos \
  --config "$CONFIG" \
  --target "$PRODUCT_NAME" sonicmorph_tests \
  --parallel \
  -- ONLY_ACTIVE_ARCH=NO

echo "=== Running C++17 core unit tests (CTest) ==="
ctest --test-dir build_macos -C "$CONFIG" --output-on-failure

INSTALL_PREFIX="${REPO_ROOT}/release/${CONFIG}"
rm -rf "$INSTALL_PREFIX"
mkdir -p "$INSTALL_PREFIX"

echo "=== Installing .plugin bundle & generating macOS .pkg installer ==="
cmake --install build_macos --config "$CONFIG" --prefix "$INSTALL_PREFIX"

PLUGIN_BUNDLE="${INSTALL_PREFIX}/${PRODUCT_NAME}.plugin"
PLUGIN_BIN="${PLUGIN_BUNDLE}/Contents/MacOS/${PRODUCT_NAME}"

if [[ ! -f "$PLUGIN_BIN" ]]; then
  echo "Error: Built Mach-O binary not found at ${PLUGIN_BIN}" >&2
  exit 1
fi

echo "=== Verifying Universal Mach-O architectures ==="
ARCH_INFO="$(lipo -info "$PLUGIN_BIN")"
echo "$ARCH_INFO"
if [[ "$ARCH_INFO" != *"arm64"* || "$ARCH_INFO" != *"x86_64"* ]]; then
  echo "Error: Expected Universal binary containing both arm64 and x86_64!" >&2
  exit 1
fi

echo "=== Verifying dynamic library linkage & RPATH ==="
otool -L "$PLUGIN_BIN"
otool -l "$PLUGIN_BIN" | grep -A2 LC_RPATH || true

echo "=== Verifying OBS 33+ macOS bundle resources ==="
for req in \
  "${PLUGIN_BUNDLE}/Contents/Info.plist" \
  "${PLUGIN_BUNDLE}/Contents/Resources/manifest.json" \
  "${PLUGIN_BUNDLE}/Contents/Resources/locale/en-US.ini" \
  "${PLUGIN_BUNDLE}/Contents/Resources/effects/sonicmorph_canvas.effect" \
  "${PLUGIN_BUNDLE}/Contents/Resources/effects/sonicmorph_feedback.effect" \
  "${PLUGIN_BUNDLE}/Contents/Resources/effects/sonicmorph_overlay.effect"; do
  if [[ ! -f "$req" ]]; then
    echo "Error: Missing required bundle resource: $req" >&2
    exit 1
  fi
done
echo "All required bundle resources verified."

echo "=== Verifying code signature (ad-hoc or Developer ID) ==="
if ! codesign --verify --deep --strict --verbose=2 "$PLUGIN_BUNDLE"; then
  echo "Re-applying ad-hoc signature to bundle..."
  codesign --force --deep --sign "$CODESIGN_IDENT" "$PLUGIN_BUNDLE"
  codesign --verify --deep --strict --verbose=2 "$PLUGIN_BUNDLE"
fi

echo "=== macOS build & verification complete: ${PLUGIN_BUNDLE} ==="
