#!/usr/bin/env bash
set -euo pipefail

DEST="/usr/OFX/Plugins/SimpleDeflicker.ofx.bundle"
echo "Removing Simple Deflicker from $DEST..."
sudo rm -rf "$DEST"
echo "Uninstalled. Restart DaVinci Resolve to complete removal."
