@echo off
setlocal

:: Auto-elevate to Administrator for C:\Program Files\Common Files\OFX\Plugins
net session >nul 2>&1
if %errorlevel% neq 0 (
    echo Requesting Administrator privileges...
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

set "SCRIPT_DIR=%~dp0"
set "BUNDLE_NAME=Newb Editor Tools.ofx.bundle"
set "BUNDLE_SRC=%SCRIPT_DIR%%BUNDLE_NAME%"
if not exist "%BUNDLE_SRC%" (
    if exist "%SCRIPT_DIR%..\build\%BUNDLE_NAME%" (
        set "BUNDLE_SRC=%SCRIPT_DIR%..\build\%BUNDLE_NAME%"
    )
)

if not exist "%BUNDLE_SRC%" (
    echo Error: %BUNDLE_NAME% not found next to this installer.
    pause
    exit /b 1
)

set "DEST_DIR=C:\Program Files\Common Files\OFX\Plugins"
set "OLD_BUNDLE=%DEST_DIR%\SimpleDeflicker.ofx.bundle"
set "DEST_BUNDLE=%DEST_DIR%\%BUNDLE_NAME%"

echo Installing Simple Deflicker for Windows...
if not exist "%DEST_DIR%" mkdir "%DEST_DIR%"
if exist "%OLD_BUNDLE%" rmdir /s /q "%OLD_BUNDLE%"
if exist "%DEST_BUNDLE%" rmdir /s /q "%DEST_BUNDLE%"
xcopy /E /I /Y "%BUNDLE_SRC%" "%DEST_BUNDLE%" >nul

if %errorlevel% neq 0 (
    echo Installation failed!
    pause
    exit /b 1
)

echo.
echo Installed to %DEST_BUNDLE%
echo Restart DaVinci Resolve and find it under: Effects ^> Open FX ^> Newb Editor Tools ^> Simple Deflicker
echo.
pause
