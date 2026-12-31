#!/bin/bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BUNDLE_SRC="$SCRIPT_DIR/SimpleDeflicker.ofx.bundle"
if [ ! -d "$BUNDLE_SRC" ] && [ -d "$SCRIPT_DIR/../build-universal/SimpleDeflicker.ofx.bundle" ]; then
  BUNDLE_SRC="$SCRIPT_DIR/../build-universal/SimpleDeflicker.ofx.bundle"
elif [ ! -d "$BUNDLE_SRC" ] && [ -d "$SCRIPT_DIR/../build/SimpleDeflicker.ofx.bundle" ]; then
  BUNDLE_SRC="$SCRIPT_DIR/../build/SimpleDeflicker.ofx.bundle"
fi

if [ ! -d "$BUNDLE_SRC" ]; then
  echo "Error: SimpleDeflicker.ofx.bundle not found next to this installer."
  exit 1
fi

DEST_DIR="/Library/OFX/Plugins"
echo "Installing Simple Deflicker for macOS..."
sudo mkdir -p "$DEST_DIR"
sudo rm -rf "$DEST_DIR/SimpleDeflicker.ofx.bundle"
sudo cp -R "$BUNDLE_SRC" "$DEST_DIR/"
sudo xattr -dr com.apple.quarantine "$DEST_DIR/SimpleDeflicker.ofx.bundle" 2>/dev/null || true

echo ""
echo "Installed to $DEST_DIR/SimpleDeflicker.ofx.bundle"
echo "Restart DaVinci Resolve and find it under: Effects -> Open FX -> Simple Deflicker"
read -n 1 -s -r -p "Press any key to close..."
echo ""
