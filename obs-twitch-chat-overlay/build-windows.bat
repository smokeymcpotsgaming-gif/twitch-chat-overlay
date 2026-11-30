@echo off
setlocal enabledelayedexpansion
rem ==========================================================================
rem  twitch-chat-overlay - one-shot build + install for OBS (Windows, 64-bit)
rem
rem  Requirements (see README.md for details):
rem    * Visual Studio 2022 with "Desktop development with C++"
rem    * CMake 3.22+
rem    * An obs-studio build tree that exports libobs (built at least once)
rem
rem  Configure via environment variables (or edit the defaults below):
rem    OBS_BUILD_DIR    - obs-studio build directory (exports libobs)
rem    OBS_INSTALL_DIR  - OBS installation to copy the plugin into
rem ==========================================================================

if not defined OBS_BUILD_DIR   set "OBS_BUILD_DIR=C:\dev\obs-studio\build64"
if not defined OBS_INSTALL_DIR set "OBS_INSTALL_DIR=C:\Program Files\obs-studio"

where cmake >nul 2>nul
if errorlevel 1 (
  echo [ERROR] CMake not found in PATH. Install CMake 3.22+ first.
  exit /b 1
)

if not exist "%OBS_BUILD_DIR%" (
  echo [ERROR] OBS_BUILD_DIR not found: "%OBS_BUILD_DIR%"
  echo         Build obs-studio first ^(see README.md^) or set OBS_BUILD_DIR.
  exit /b 1
)

echo === Configuring...
cmake -S "%~dp0." -B "%~dp0build" -A x64 -DCMAKE_PREFIX_PATH="%OBS_BUILD_DIR%"
if errorlevel 1 exit /b 1

echo === Building...
cmake --build "%~dp0build" --config Release
if errorlevel 1 exit /b 1

if not exist "%OBS_INSTALL_DIR%\obs-plugins\64bit" (
  echo [WARN] OBS_INSTALL_DIR does not look like an OBS install: "%OBS_INSTALL_DIR%"
  echo        Skipping copy. The built plugin is at "%~dp0build\Release\twitch-chat-overlay.dll"
  exit /b 0
)

echo === Installing into "%OBS_INSTALL_DIR%"...
copy /Y "%~dp0build\Release\twitch-chat-overlay.dll" "%OBS_INSTALL_DIR%\obs-plugins\64bit\" >nul
if errorlevel 1 (
  echo [WARN] Copy failed - run this script as Administrator, or copy manually.
  exit /b 1
)
xcopy /E /I /Y "%~dp0data" "%OBS_INSTALL_DIR%\data\obs-plugins\twitch-chat-overlay\" >nul

echo === Done. Restart OBS, then add a "Twitch Chat Overlay" source.
