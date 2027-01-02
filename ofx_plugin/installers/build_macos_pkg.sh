#!/bin/bash
set -euo pipefail

# Build a single-file, Universal (Apple Silicon + Intel) macOS .pkg installer
# for Newb Editor Tools OFX. Installs to /Library/OFX/Plugins/Newb Editor Tools.ofx.bundle.

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
OFX_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
ASSETS_DIR="$SCRIPT_DIR/assets"

BUNDLE_NAME="Newb Editor Tools.ofx.bundle"
BUNDLE_SRC="${1:-$OFX_DIR/build-universal/$BUNDLE_NAME}"
if [ ! -d "$BUNDLE_SRC" ] && [ -d "$OFX_DIR/build/$BUNDLE_NAME" ]; then
    BUNDLE_SRC="$OFX_DIR/build/$BUNDLE_NAME"
fi
OUT_DIR="${2:-$OFX_DIR/dist}"
OUT_PKG="$OUT_DIR/NewbEditorTools-macOS.pkg"
PKG_VERSION="2.1.0"

if [ ! -d "$BUNDLE_SRC" ]; then
    echo "Error: Bundle not found at $BUNDLE_SRC"
    exit 1
fi

WORK_DIR="$(mktemp -d /tmp/newbeditortools-pkg.XXXXXX)"
trap 'rm -rf "$WORK_DIR"' EXIT

STAGE_ROOT="$WORK_DIR/root"
STAGE_SCRIPTS="$WORK_DIR/scripts"
STAGE_RES="$WORK_DIR/resources"
mkdir -p "$STAGE_ROOT" "$STAGE_SCRIPTS" "$STAGE_RES" "$OUT_DIR"

# Copy bundle cleanly (no AppleDouble / Finder metadata)
COPYFILE_DISABLE=1 ditto --norsrc --noextattr "$BUNDLE_SRC" "$STAGE_ROOT/$BUNDLE_NAME"
find "$STAGE_ROOT" -name ".DS_Store" -delete

# Ensure clean permissions and valid ad-hoc signature
chmod -R u+rwX,go+rX,go-w "$STAGE_ROOT/$BUNDLE_NAME"
chmod 755 "$STAGE_ROOT/$BUNDLE_NAME/Contents/MacOS/Newb Editor Tools.ofx"
codesign --force --deep --sign - "$STAGE_ROOT/$BUNDLE_NAME"

# Analyze components and disable relocation for any detected bundle
pkgbuild --analyze --root "$STAGE_ROOT" "$WORK_DIR/component.plist"
if /usr/libexec/PlistBuddy -c "Print :0" "$WORK_DIR/component.plist" >/dev/null 2>&1; then
    /usr/libexec/PlistBuddy -c "Set :0:BundleIsRelocatable false" "$WORK_DIR/component.plist" 2>/dev/null \
        || /usr/libexec/PlistBuddy -c "Add :0:BundleIsRelocatable bool false" "$WORK_DIR/component.plist"
    /usr/libexec/PlistBuddy -c "Set :0:BundleIsVersionChecked false" "$WORK_DIR/component.plist" 2>/dev/null \
        || /usr/libexec/PlistBuddy -c "Add :0:BundleIsVersionChecked bool false" "$WORK_DIR/component.plist"
    /usr/libexec/PlistBuddy -c "Set :0:BundleOverwriteAction upgrade" "$WORK_DIR/component.plist" 2>/dev/null \
        || /usr/libexec/PlistBuddy -c "Add :0:BundleOverwriteAction string upgrade" "$WORK_DIR/component.plist"
fi

# Pre-install script cleanly removes any older plugin bundles before upgrading
cat > "$STAGE_SCRIPTS/preinstall" <<'EOF'
#!/bin/bash
set -euo pipefail
PLUGINS_DIR="/Library/OFX/Plugins"
mkdir -p "$PLUGINS_DIR"
rm -rf "$PLUGINS_DIR/SimpleDeflicker.ofx.bundle"
rm -rf "$PLUGINS_DIR/Simple Outline & Fill.ofx.bundle"
rm -rf "$PLUGINS_DIR/Newb Editor Tools.ofx.bundle"
exit 0
EOF
chmod 755 "$STAGE_SCRIPTS/preinstall"

# Post-install script clears any quarantine attribute on the installed plugin
cat > "$STAGE_SCRIPTS/postinstall" <<'EOF'
#!/bin/bash
set -euo pipefail
TARGET="/Library/OFX/Plugins/Newb Editor Tools.ofx.bundle"
if [ -d "$TARGET" ]; then
    xattr -dr com.apple.quarantine "$TARGET" 2>/dev/null || true
fi
exit 0
EOF
chmod 755 "$STAGE_SCRIPTS/postinstall"

# Copy branded Light & Dark Mode sidebar graphics if present
BG_XML=""
if [ -f "$ASSETS_DIR/installer_bg_light.png" ]; then
    cp "$ASSETS_DIR/installer_bg_light.png" "$STAGE_RES/installer_bg_light.png"
    BG_XML="${BG_XML}
    <background file=\"installer_bg_light.png\" alignment=\"bottomleft\" scaling=\"none\" mime-type=\"image/png\"/>"
fi
if [ -f "$ASSETS_DIR/installer_bg_dark.png" ]; then
    cp "$ASSETS_DIR/installer_bg_dark.png" "$STAGE_RES/installer_bg_dark.png"
    BG_XML="${BG_XML}
    <background-darkAqua file=\"installer_bg_dark.png\" alignment=\"bottomleft\" scaling=\"none\" mime-type=\"image/png\"/>"
fi

# Installer UI text resources (Light & Dark Mode native macOS styling)
cat > "$STAGE_RES/welcome.html" <<'EOF'
<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<style>
  :root { color-scheme: light dark; }
  body {
    font-family: -apple-system, BlinkMacSystemFont, "SF Pro Text", sans-serif;
    font-size: 13px;
    line-height: 1.55;
    color: #1d1d1f;
    margin: 0;
    padding: 4px 2px;
  }
  h2 { margin: 0 0 10px 0; font-size: 17px; font-weight: 600; }
  p { margin: 0 0 10px 0; }
  ul { margin: 4px 0 12px 18px; padding: 0; }
  li { margin-bottom: 5px; }
  code {
    background: rgba(128, 128, 128, 0.14);
    padding: 2px 6px;
    border-radius: 4px;
    font-size: 11.5px;
    font-family: ui-monospace, SFMono-Regular, Menlo, monospace;
  }
  .note {
    margin-top: 12px;
    padding: 8px 10px;
    border-radius: 6px;
    background: rgba(128, 128, 128, 0.10);
    font-size: 12px;
  }
  @media (prefers-color-scheme: dark) {
    body { color: #f5f5f7; }
    code { background: rgba(255, 255, 255, 0.14); }
    .note { background: rgba(255, 255, 255, 0.08); }
  }
</style>
</head>
<body>
  <h2>Newb Editor Tools for DaVinci Resolve</h2>
  <p>Installs the free <b>Newb Editor Tools</b> OpenFX plugin suite for DaVinci Resolve:</p>
  <ul>
    <li><b>Simple Deflicker:</b> removes LED, fairy-light, and fluorescent flicker while keeping footage sharp</li>
    <li><b>Simple Outline + Fill:</b> animates any Text+, logo, or image by drawing its outlines first and then filling it with color</li>
    <li><b>Simple Showcase:</b> frames videos, articles, and websites in a floating rounded card over your video with templates, animations, motion blur, 3D tilt, and background dimming</li>
    <li><b>Simple CTA:</b> standalone Call To Action timeline generator with real social logos, authentic YouTube Like and Subscribe animations, Dark and Light themes, and custom templates</li>
    <li>Works in <b>DaVinci Resolve Free</b> and <b>DaVinci Resolve Studio</b> with native <b>Apple Metal</b> GPU acceleration (Apple Silicon &amp; Intel, macOS 12+)</li>
  </ul>
  <div class="note">
    <b>Install location:</b><br>
    <code>/Library/OFX/Plugins/Newb Editor Tools.ofx.bundle</code>
  </div>
</body>
</html>
EOF

cat > "$STAGE_RES/conclusion.html" <<'EOF'
<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<style>
  :root { color-scheme: light dark; }
  body {
    font-family: -apple-system, BlinkMacSystemFont, "SF Pro Text", sans-serif;
    font-size: 13px;
    line-height: 1.55;
    color: #1d1d1f;
    margin: 0;
    padding: 4px 2px;
  }
  h2 { margin: 0 0 10px 0; font-size: 17px; font-weight: 600; }
  p { margin: 0 0 10px 0; }
  ol { margin: 4px 0 14px 18px; padding: 0; }
  li { margin-bottom: 6px; }
  code {
    background: rgba(128, 128, 128, 0.14);
    padding: 2px 6px;
    border-radius: 4px;
    font-size: 11.5px;
    font-family: ui-monospace, SFMono-Regular, Menlo, monospace;
  }
  .uninstall {
    margin-top: 12px;
    padding: 8px 10px;
    border-radius: 6px;
    background: rgba(128, 128, 128, 0.10);
    font-size: 12px;
  }
  @media (prefers-color-scheme: dark) {
    body { color: #f5f5f7; }
    code { background: rgba(255, 255, 255, 0.14); }
    .uninstall { background: rgba(255, 255, 255, 0.08); }
  }
</style>
</head>
<body>
  <h2>You're All Set</h2>
  <ol>
    <li><b>Restart DaVinci Resolve</b> if it is currently open.</li>
    <li>Open <b>Effects &rarr; Open FX &rarr; Newb Editor Tools</b> (for filters) or <b>Effects &rarr; Toolbox &rarr; Generators &rarr; Newb Editor Tools</b> (for Simple CTA).</li>
    <li>Drag <b>Simple Deflicker</b>, <b>Simple Outline + Fill</b>, or <b>Simple Showcase</b> onto any clip, or drag <b>Simple CTA</b> straight onto Track V2 above your video.</li>
  </ol>
  <div class="uninstall">
    <b>To uninstall later, delete:</b><br>
    <code>/Library/OFX/Plugins/Newb Editor Tools.ofx.bundle</code>
  </div>
</body>
</html>
EOF

# 1. Build component package
COMPONENT_PKG="$WORK_DIR/NewbEditorTools-component.pkg"
pkgbuild \
    --root "$STAGE_ROOT" \
    --component-plist "$WORK_DIR/component.plist" \
    --scripts "$STAGE_SCRIPTS" \
    --identifier "org.newbeditortools.ofx.pkg" \
    --version "$PKG_VERSION" \
    --install-location "/Library/OFX/Plugins" \
    --ownership recommended \
    "$COMPONENT_PKG"

# 2. Wrap into streamlined native Universal distribution installer (Welcome -> Install -> Done)
cat > "$WORK_DIR/distribution.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>Newb Editor Tools</title>${BG_XML}
    <welcome file="welcome.html" mime-type="text/html"/>
    <conclusion file="conclusion.html" mime-type="text/html"/>
    <options customize="never" require-scripts="false" hostArchitectures="x86_64,arm64"/>
    <domains enable_localSystem="true" enable_currentUserHome="false" enable_anywhere="false"/>
    <volume-check>
        <allowed-os-versions>
            <os-version min="12.0"/>
        </allowed-os-versions>
    </volume-check>
    <choices-outline>
        <line choice="default">
            <line choice="org.newbeditortools.ofx.pkg"/>
        </line>
    </choices-outline>
    <choice id="default"/>
    <choice id="org.newbeditortools.ofx.pkg" visible="false">
        <pkg-ref id="org.newbeditortools.ofx.pkg"/>
    </choice>
    <pkg-ref id="org.newbeditortools.ofx.pkg" version="${PKG_VERSION}" onConclusion="none">NewbEditorTools-component.pkg</pkg-ref>
</installer-gui-script>
EOF

productbuild \
    --distribution "$WORK_DIR/distribution.xml" \
    --resources "$STAGE_RES" \
    --package-path "$WORK_DIR" \
    "$OUT_PKG"

echo ""
echo "Built macOS installer: $OUT_PKG"
ls -lh "$OUT_PKG"
