@echo off
setlocal
title Keio Flying Squadron for Zeebo - installer
cd /d "%~dp0"

rem The .cue can be dragged onto this file, or placed (with its .bin files) in the "disc" folder.
set "CUE=%~1"
if "%CUE%"=="" for %%f in ("disc\*.cue") do set "CUE=%%~ff"
if "%CUE%"=="" (
  echo.
  echo  Put your Keio Flying Squadron ^(USA^) Sega CD dump ^(.cue + .bin files^) in the "disc" folder,
  echo  or drag the .cue file onto install.bat, then run it again.
  echo.
  pause
  exit /b 1
)

echo.
echo  Keio Flying Squadron for Zeebo
echo  Disc: %CUE%
echo  Output: %~dp0keio_zeebo
echo.
echo  This recompiles the game for the Zeebo and takes a few minutes.
echo.

if exist "keio_zeebo" rmdir /s /q "keio_zeebo"
"tools\python\python.exe" "src\build.py" --cue "%CUE%" --out "keio_zeebo" --toolchain "tools\armgcc\bin" --ffmpeg "tools\ffmpeg\ffmpeg.exe" --platform "prebuilt\keio_platform.a"
if errorlevel 1 (
  echo.
  echo  Something went wrong - see the messages above.
  pause
  exit /b 1
)
echo.
echo  Finished. Copy the "mif" and "mod" folders from "keio_zeebo" to the root of your Zeebo
echo  storage ^(or Zeebx's^). Keep any keio.cfg already in mod\900889 to keep your settings.
echo.
pause
