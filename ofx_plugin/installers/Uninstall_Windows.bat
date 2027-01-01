@echo off
setlocal

net session >nul 2>&1
if %errorlevel% neq 0 (
    echo Requesting Administrator privileges...
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

set "OLD_BUNDLE=C:\Program Files\Common Files\OFX\Plugins\SimpleDeflicker.ofx.bundle"
set "DEST_BUNDLE=C:\Program Files\Common Files\OFX\Plugins\Newb Editor Tools.ofx.bundle"
echo Removing Simple Deflicker from %DEST_BUNDLE%...
if exist "%OLD_BUNDLE%" rmdir /s /q "%OLD_BUNDLE%"
if exist "%DEST_BUNDLE%" rmdir /s /q "%DEST_BUNDLE%"
echo Uninstalled. Restart DaVinci Resolve to complete removal.
pause
