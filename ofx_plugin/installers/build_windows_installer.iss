; Inno Setup script for Simple Deflicker (DaVinci Resolve Free/Studio OFX Plugin)
; Builds a single-file Windows 64-bit installer: SimpleDeflicker-Windows-Setup.exe
; Streamlined flow: Welcome -> Install -> Done
; Installs to: C:\Program Files\Common Files\OFX\Plugins\Newb Editor Tools.ofx.bundle

#define MyAppName "Simple Deflicker"
#define MyAppPublisher "Newb Editor Tools"
#define MyAppVersion "2.0"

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
OutputBaseFilename=SimpleDeflicker-Windows-Setup
SetupIconFile=assets\SimpleDeflicker.ico
UninstallDisplayIcon={app}\SimpleDeflicker.ico
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName={#MyAppName} (DaVinci Resolve OFX Plugin)

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Messages]
WelcomeLabel1=Install {#MyAppName}
WelcomeLabel2=This will install {#MyAppName}, a free OpenFX plugin for DaVinci Resolve Free and Studio that removes LED and fairy-light flicker while keeping your footage sharp.%n%nClick Next to install.
FinishedLabel=Simple Deflicker has been installed.%n%nNext steps:%n1. Restart DaVinci Resolve if it is currently open.%n2. Go to Effects > Open FX > Newb Editor Tools > Simple Deflicker.%n3. Drag Simple Deflicker onto any flickering clip.

[InstallDelete]
; Clean out any previous installation cleanly before copying the updated bundle
Type: filesandordirs; Name: "{commoncf64}\OFX\Plugins\SimpleDeflicker.ofx.bundle"
Type: filesandordirs; Name: "{app}"

[Files]
Source: "{#BundleDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "assets\SimpleDeflicker.ico"; DestDir: "{app}"; Flags: ignoreversion
