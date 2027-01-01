#!/bin/bash
set -euo pipefail

DEST="/Library/OFX/Plugins/Newb Editor Tools.ofx.bundle"
echo "Removing Simple Deflicker from $DEST..."
sudo rm -rf "$DEST" "/Library/OFX/Plugins/SimpleDeflicker.ofx.bundle"
echo "Uninstalled. Restart DaVinci Resolve to complete removal."
read -n 1 -s -r -p "Press any key to close..."
echo ""
