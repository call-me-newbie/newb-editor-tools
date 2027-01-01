#!/bin/bash
set -euo pipefail

DEST="/Library/OFX/Plugins/Newb Editor Tools.ofx.bundle"
echo "Removing Newb Editor Tools from $DEST..."
sudo rm -rf "$DEST" "/Library/OFX/Plugins/SimpleDeflicker.ofx.bundle" "/Library/OFX/Plugins/Simple Outline & Fill.ofx.bundle"
echo "Uninstalled. Restart DaVinci Resolve to complete removal."
read -n 1 -s -r -p "Press any key to close..."
echo ""
