#!/usr/bin/env bash
# SonicMorph (obs-sonicmorph) — macOS Universal .pkg installer & portable .zip packaging script
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

CONFIG="RelWithDebInfo"

while [[ $# -gt 0 ]]; do
  case "$1" in
    -c|--config)
      CONFIG="$2"
      shift 2
      ;;
    --local)
      shift
      ;;
    *)
      echo "Unknown option: $1" >&2
      exit 2
      ;;
  esac
done

cd "$REPO_ROOT"

PRODUCT_NAME="$(python3 -c 'import json; print(json.load(open("buildspec.json"))["name"])')"
PRODUCT_VERSION="$(python3 -c 'import json; print(json.load(open("buildspec.json"))["version"])')"

INSTALL_PREFIX="${REPO_ROOT}/release/${CONFIG}"
PLUGIN_BUNDLE="${INSTALL_PREFIX}/${PRODUCT_NAME}.plugin"
RAW_PKG="${INSTALL_PREFIX}/${PRODUCT_NAME}.pkg"

if [[ ! -d "$PLUGIN_BUNDLE" ]]; then
  echo "Error: ${PLUGIN_BUNDLE} not found. Run build-macos.sh first." >&2
  exit 1
fi
if [[ ! -f "$RAW_PKG" ]]; then
  echo "Error: ${RAW_PKG} not found. Run build-macos.sh first." >&2
  exit 1
fi

PKG_DIR="${REPO_ROOT}/release/packages"
mkdir -p "$PKG_DIR"

OUT_BASE="${PRODUCT_NAME}-${PRODUCT_VERSION}-macos-universal"
OUT_PKG="${PKG_DIR}/${OUT_BASE}.pkg"
OUT_ZIP="${PKG_DIR}/${OUT_BASE}.zip"
OUT_SUMS="${PKG_DIR}/CHECKSUMS-macos.txt"

rm -f "$OUT_PKG" "$OUT_ZIP" "$OUT_SUMS"

if [[ -n "${CODESIGN_IDENT_INSTALLER:-}" && "${CODESIGN_IDENT_INSTALLER}" != "-" ]]; then
  echo "=== Signing macOS .pkg installer with Developer ID ==="
  productsign --sign "${CODESIGN_IDENT_INSTALLER}" "$RAW_PKG" "$OUT_PKG"
else
  cp "$RAW_PKG" "$OUT_PKG"
fi

echo "=== Creating portable macOS .zip preserving bundle metadata & signatures ==="
ditto -c -k --sequesterRsrc --keepParent "$PLUGIN_BUNDLE" "$OUT_ZIP"

echo "=== Verifying .pkg installer contents ==="
EXPAND_DIR="$(mktemp -d)"
pkgutil --expand "$OUT_PKG" "${EXPAND_DIR}/expanded"
ls -la "${EXPAND_DIR}/expanded"
if [[ -f "${EXPAND_DIR}/expanded/${PRODUCT_NAME}.pkg/Bom" ]]; then
  lsbom "${EXPAND_DIR}/expanded/${PRODUCT_NAME}.pkg/Bom"
fi
rm -rf "$EXPAND_DIR"

echo "=== Verifying .zip contents ==="
unzip -l "$OUT_ZIP"

(
  cd "$PKG_DIR"
  shasum -a 256 "${OUT_BASE}.pkg" "${OUT_BASE}.zip" > "$OUT_SUMS"
)

echo "=== macOS SHA-256 Checksums ==="
cat "$OUT_SUMS"
ls -lh "$OUT_PKG" "$OUT_ZIP"
