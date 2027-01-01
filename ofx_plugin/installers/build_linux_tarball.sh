#!/usr/bin/env bash
set -euo pipefail

# Packages the Linux x86-64 OFX bundle + install/uninstall scripts into
# a single clean archive: ofx_plugin/dist/SimpleDeflicker-Linux.tar.gz

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
OFX_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
REPO_ROOT="$(cd "$OFX_DIR/.." && pwd)"

BUNDLE_NAME="Newb Editor Tools.ofx.bundle"
BUNDLE_SRC="${1:-$OFX_DIR/build/$BUNDLE_NAME}"
OUT_DIR="${2:-$OFX_DIR/dist}"
OUT_TAR="$OUT_DIR/SimpleDeflicker-Linux.tar.gz"

if [ ! -d "$BUNDLE_SRC" ]; then
    echo "Error: Bundle not found at $BUNDLE_SRC"
    exit 1
fi

WORK_DIR="$(mktemp -d /tmp/simpledeflicker-linux.XXXXXX)"
trap 'rm -rf "$WORK_DIR"' EXIT

STAGE="$WORK_DIR/SimpleDeflicker-Linux"
mkdir -p "$STAGE" "$OUT_DIR"

cp -R "$BUNDLE_SRC" "$STAGE/$BUNDLE_NAME"
cp "$SCRIPT_DIR/install_linux.sh" "$STAGE/"
cp "$SCRIPT_DIR/uninstall_linux.sh" "$STAGE/"
chmod +x "$STAGE/install_linux.sh" "$STAGE/uninstall_linux.sh"
cp "$REPO_ROOT/README.md" "$STAGE/README.md"
if [ -f "$REPO_ROOT/LICENSE" ]; then
    cp "$REPO_ROOT/LICENSE" "$STAGE/LICENSE"
fi

tar -czf "$OUT_TAR" -C "$WORK_DIR" "SimpleDeflicker-Linux"
echo "Built Linux package: $OUT_TAR"
ls -lh "$OUT_TAR"
