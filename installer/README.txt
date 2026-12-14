KEIO FLYING SQUADRON for ZEEBO - installer
==========================================

A native Zeebo port of the Sega CD game Keio Flying Squadron (USA). The game is recompiled
from your own disc; no emulator runs on the Zeebo. This package contains NO game data: you
need your own dump of the Keio Flying Squadron (USA) Sega CD disc.

Adds to the original:
  * English, Spanish and Portuguese (menus, options, and subtitles for every voiced cutscene
    and the opening movie)
  * EXIT on the title menu (below OPTIONS) and a pause menu (Resume / Return to title / Exit)
  * Zeebo controls: 1 = fire, 2 = change speed, 3 = kamikaze attack (the options screen shows
    and changes these), HOME = Start / pause, d-pad or left stick to move
  * Language picker on first start

HOW TO INSTALL (Windows)
  1. Copy your disc dump - the .cue file and all its .bin files - into the "disc" folder.
     (Or drag the .cue file onto install.bat.)  One .bin per track or a single .bin both work.
  2. Run install.bat. It checks the disc, recompiles the game and encodes the music.
     This takes a few minutes; nothing is downloaded.
  3. Copy the "mif" and "mod" folders from the new "keio_zeebo" folder to the root of the
     Zeebo's storage (or the folder Zeebx uses).
     Files: mif\900889.mif and mod\900889\ (keiocd.mod, keio.dat, cd02.ogg ... cd26.ogg).

The disc must be Keio Flying Squadron (USA). Other versions are refused because the port
depends on the exact program code of that release.

WHAT IS INSIDE
  src\        the port's build scripts and headers (full source: see the GitHub repository)
  prebuilt\   keio_platform.a - the port's Zeebo code (video, sound, input, menus, CD
              emulation, Ogg player) compiled for the Zeebo
  tools\python\   Python 3.12 (embeddable, python.org) - runs the build scripts
  tools\armgcc\   trimmed Arm GNU Toolchain 13.2.Rel1 - compiles the recompiled game code
  tools\ffmpeg\   ffmpeg (gyan.dev essentials build) - encodes the CD audio to Ogg Vorbis
  Licenses of the bundled tools are in their folders.

Keio Flying Squadron is (c) Victor Entertainment / JVC. This is an unofficial fan project
and is not affiliated with them, Sega, Tectoy or Zeebo Inc.
