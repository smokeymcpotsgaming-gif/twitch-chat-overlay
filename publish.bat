@echo off
rem =====================================================
rem  Twitch Chat Overlay - GitHub helper.
rem  The access token is NOT in this script: it is read
rem  at runtime from %USERPROFILE%\.tto-github-token or
rem  the GITHUB_TOKEN environment variable.
rem
rem  Usage: publish.bat <command> [args]   (see: publish.bat help)
rem =====================================================
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0publish.ps1" %*
if errorlevel 1 pause
