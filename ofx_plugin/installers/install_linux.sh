#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BUNDLE_NAME="Newb Editor Tools.ofx.bundle"
BUNDLE_SRC="$SCRIPT_DIR/$BUNDLE_NAME"
if [ ! -d "$BUNDLE_SRC" ] && [ -d "$SCRIPT_DIR/../build/$BUNDLE_NAME" ]; then
  BUNDLE_SRC="$SCRIPT_DIR/../build/$BUNDLE_NAME"
fi

if [ ! -d "$BUNDLE_SRC" ]; then
  echo "Error: $BUNDLE_NAME not found next to this installer."
  exit 1
fi

DEST_DIR="/usr/OFX/Plugins"
echo "Installing Newb Editor Tools for Linux..."
sudo mkdir -p "$DEST_DIR"
sudo rm -rf "$DEST_DIR/SimpleDeflicker.ofx.bundle"
sudo rm -rf "$DEST_DIR/Simple Outline & Fill.ofx.bundle"
sudo rm -rf "$DEST_DIR/$BUNDLE_NAME"
sudo cp -R "$BUNDLE_SRC" "$DEST_DIR/"

echo ""
echo "Installed to $DEST_DIR/$BUNDLE_NAME"
echo "Restart DaVinci Resolve and find your plugins under:"
echo "  Filters:    Effects -> Open FX -> Newb Editor Tools"
echo "  Simple CTA: Effects -> Toolbox -> Generators -> Newb Editor Tools"
