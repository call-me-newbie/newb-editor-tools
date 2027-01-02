; Inno Setup script for Newb Editor Tools (DaVinci Resolve Free/Studio OFX Suite)
; Builds a single-file Windows 64-bit installer: NewbEditorTools-Windows.exe
; Streamlined flow: Welcome -> Install -> Done
; Installs to: C:\Program Files\Common Files\OFX\Plugins\Newb Editor Tools.ofx.bundle

#define MyAppName "Newb Editor Tools"
#define MyAppPublisher "Newb Editor Tools"
#define MyAppVersion "2.1"

#ifndef BundleDir
  #define BundleDir "..\build\Newb Editor Tools.ofx.bundle"
#endif
#ifndef OutputDir
  #define OutputDir "..\dist"
#endif

[Setup]
AppId={{7B6F1C8A-4D2E-4E9B-9A3C-6F8E2D1B5C4A}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} for DaVinci Resolve
AppPublisher={#MyAppPublisher}
DefaultDirName={commoncf64}\OFX\Plugins\Newb Editor Tools.ofx.bundle
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
OutputDir={#OutputDir}
OutputBaseFilename=NewbEditorTools-Windows
SetupIconFile=assets\NewbEditorTools.ico
UninstallDisplayIcon={app}\NewbEditorTools.ico
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName={#MyAppName} (DaVinci Resolve OFX Plugins)

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Messages]
WelcomeLabel1=Install {#MyAppName}
WelcomeLabel2=This will install {#MyAppName}, a free OpenFX plugin suite for DaVinci Resolve Free and Studio including Simple Deflicker, Simple Outline + Fill, Simple Showcase, and Simple CTA.%n%nClick Next to install.
FinishedLabel=Newb Editor Tools has been installed.%n%nNext steps:%n1. Restart DaVinci Resolve if it is currently open.%n2. Go to Effects > Open FX > Newb Editor Tools (or Toolbox > Generators > Newb Editor Tools for Simple CTA).%n3. Drag any filter onto a clip, or drag Simple CTA straight onto Track V2.

[InstallDelete]
; Clean out any previous installations cleanly before copying the updated bundle
Type: filesandordirs; Name: "{commoncf64}\OFX\Plugins\SimpleDeflicker.ofx.bundle"
Type: filesandordirs; Name: "{commoncf64}\OFX\Plugins\Simple Outline & Fill.ofx.bundle"
Type: filesandordirs; Name: "{app}"

[Files]
Source: "{#BundleDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "assets\NewbEditorTools.ico"; DestDir: "{app}"; Flags: ignoreversion
