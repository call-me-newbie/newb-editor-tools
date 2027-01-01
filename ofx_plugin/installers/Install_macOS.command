#!/bin/bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BUNDLE_NAME="Newb Editor Tools.ofx.bundle"
BUNDLE_SRC="$SCRIPT_DIR/$BUNDLE_NAME"
if [ ! -d "$BUNDLE_SRC" ] && [ -d "$SCRIPT_DIR/../build-universal/$BUNDLE_NAME" ]; then
  BUNDLE_SRC="$SCRIPT_DIR/../build-universal/$BUNDLE_NAME"
elif [ ! -d "$BUNDLE_SRC" ] && [ -d "$SCRIPT_DIR/../build/$BUNDLE_NAME" ]; then
  BUNDLE_SRC="$SCRIPT_DIR/../build/$BUNDLE_NAME"
fi

if [ ! -d "$BUNDLE_SRC" ]; then
  echo "Error: $BUNDLE_NAME not found next to this installer."
  exit 1
fi

DEST_DIR="/Library/OFX/Plugins"
echo "Installing Newb Editor Tools for macOS..."
sudo mkdir -p "$DEST_DIR"
sudo rm -rf "$DEST_DIR/SimpleDeflicker.ofx.bundle"
sudo rm -rf "$DEST_DIR/Simple Outline & Fill.ofx.bundle"
sudo rm -rf "$DEST_DIR/$BUNDLE_NAME"
sudo cp -R "$BUNDLE_SRC" "$DEST_DIR/"
sudo xattr -dr com.apple.quarantine "$DEST_DIR/$BUNDLE_NAME" 2>/dev/null || true

echo ""
echo "Installed to $DEST_DIR/$BUNDLE_NAME"
echo "Restart DaVinci Resolve and find your plugins under: Effects -> Open FX -> Newb Editor Tools"
read -n 1 -s -r -p "Press any key to close..."
echo ""
