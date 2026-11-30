@echo off
rem =====================================================
rem  Twitch Chat Overlay - double-click to run.
rem  Opens the overlay in a Chrome window and remembers
rem  the window size and position: it reopens exactly as
rem  you closed it. (The work happens in tto-launch.ps1
rem  next to this file.)
rem =====================================================
start "" powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "%~dp0tto-launch.ps1"
