@echo off
rem Launch Geo Grid (N64) in ares.
rem ares is the emulator libdragon targets; Project64's HLE core does not boot
rem libdragon homebrew reliably.
set ARES=%LOCALAPPDATA%\Microsoft\WinGet\Packages\ares-emulator.ares_Microsoft.Winget.Source_8wekyb3d8bbwe\ares-v148\ares.exe
if not exist "%ARES%" (
  echo ares not found. Install it with:  winget install ares-emulator.ares
  pause
  exit /b 1
)
start "" "%ARES%" --system "Nintendo 64" --no-file-prompt "%~dp0geogrid.z64"
