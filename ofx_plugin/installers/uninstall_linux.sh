#!/usr/bin/env bash
set -euo pipefail

DEST="/usr/OFX/Plugins/Newb Editor Tools.ofx.bundle"
echo "Removing Simple Deflicker from $DEST..."
sudo rm -rf "$DEST" "/usr/OFX/Plugins/SimpleDeflicker.ofx.bundle"
echo "Uninstalled. Restart DaVinci Resolve to complete removal."
