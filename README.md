# Keio Flying Squadron for Zeebo

A native port of the Sega CD game **Keio Flying Squadron (USA)** to the **Zeebo** (BREW 4,
Qualcomm MSM7201A / ARM11). There is no emulator on the console: the game's 68000 programs for
both Sega CD processors are statically recompiled to C and compiled for the Zeebo, and the
Mega Drive / Sega CD hardware they talk to is reimplemented in a small runtime.

**This repository contains no game code or data.** Everything game-derived is produced on the
player's machine from their own disc dump (see *Building*).

## Features

- The full game, built from the USA disc: opening movie, story scenes, all seven chapters
- English, Spanish and Portuguese
  - title menu captions and the options screen are redrawn in the game's own font
  - subtitles for the opening movie (narration and dialogue), every voiced cutscene and the
    chapter announcements, in all three languages
  - language picker on first start (when no save file exists); LANGUAGE row in OPTIONS
- **EXIT** on the title menu (below OPTIONS) and a proper **pause menu** in stages
  (Resume / Return to title / Exit game) instead of the original freeze frame
- Zeebo controls: 1/2/3 are the Mega Drive A/B/C and the options screen shows them as 1/2/3
  (default 1 fire, 2 change speed, 3 kamikaze); HOME is Start; d-pad or left stick
- Size: about 95 MB on the console (data sectors the game reads + Ogg Vorbis CD audio),
  versus 532 MB for the disc image

## Building

### With the installer (Windows, no setup)

Download the installer zip from the Releases page, put your `.cue` + `.bin` dump in its `disc`
folder (or drag the `.cue` onto `install.bat`) and run `install.bat`. It bundles Python, a
trimmed Arm GNU Toolchain and ffmpeg, plus the port's Zeebo code prebuilt
(`keio_platform.a`), so only the recompiled game code is compiled on your PC. The result is a
`keio_zeebo` folder with `mif\900889.mif` and `mod\900889\` to copy to the Zeebo storage root.

### From source

Requirements: Python 3.10+ (standard library only), `arm-none-eabi-gcc` (tested with 13.2),
`ffmpeg` with libvorbis, and the Zeebo / BREW 4 SDK headers and sources (`sdk/inc`, `inc`,
`hid/inc`, `sdk/src/AEEModGen.c`, `AEEAppGen.c`, `EGL_1x.c`, `GLES_1x.c`, `hid/src/AEEHIDButtons.c`),
which are not included here.

```
python3 build.py --cue "Keio Flying Squadron (USA).cue" --out keio_zeebo --sdk /path/to/zeebo_sdk
```

`build.py` checks the data track (SHA-1 of the USA release), extracts the boot and program
files, recompiles every program (`recomp/gen_all.py`), compiles everything for the ARM11,
links it into `keiocd.mod` (`tools/elf2mod.py`, own startup stub `tools/modstub.S`), writes
`keio.dat` (only the sectors the game reads) and the MIF, and encodes CD tracks 2–26 to Ogg.
Add `--keep-work` to keep the intermediate files; `--platform keio_platform.a` uses a prebuilt
port object instead of the SDK (that is how the installer works).

### Test harness (Linux/macOS)

`Makefile.host` builds `keiotest`, which runs the recompiled game headless and dumps frames
(PPM) and PCM audio — useful for checking changes without a Zeebo:

```
python3 build.py --cue disc.cue --out out --sdk ... --keep-work
make -f Makefile.host GEN=out_work/gen
./keiotest out_work/track1.iso 3000 100 "start@2600-2605"   # frames, dump every N, pad script
```

`KEIO_LANG=0/1/2` picks the language, `KEIO_DUMP=f1,f2` dumps RAM/VRAM at those frames.

## How it works

| Part | Files |
|---|---|
| 68000 decoder and static recompiler (one C function per program, jump-table recovery, cycle budgets, entry points found at run time in `data/entries.json`) | `recomp/` |
| Sega CD machine: main/sub CPU memory maps, gate array, Word RAM, interrupts, CD BIOS and Boot ROM functions reimplemented (no BIOS needed), CDC/CD-ROM streaming | `runtime/scd.c`, `runtime/hle.c` |
| VDP renderer, ASIC stamp scaler/rotator, RF5C164 PCM | `runtime/vdp.c`, `runtime/asic.c`, `runtime/pcm.c` |
| Port features in the game's own menus, pause menu, subtitles, first-start language picker | `runtime/port_ui.c`, hooks listed in `recomp/recomp68k.py` (`HOOKS`) |
| Zeebo platform: OpenGL ES output, IMedia PCM audio, HID input, Ogg (Tremor) CD audio, settings file | `zeebo/` |
| Fonts and subtitle tables (generated, committed) | `tools/make_port_gfx.py` → `runtime/port_gfx.h`, `subs/script.py` → `runtime/port_subs.h` |

The opening movie streams audio slightly slower than the CD delivers data; on the original
hardware the timing works out, but a recompiled sub CPU can drift and start skipping chunks.
The port holds the next CD sector while a complete chunk waits (`port_cdc_hold`), so the movie
follows its own pace with full audio and picture.

## Subtitles

`subs/script.py` holds every line with its timing (seconds into the CD track, or into the
movie) in English, Spanish and Portuguese. English lines were transcribed from the game's
voice tracks with Whisper (`subs/transcribe.py`) and checked by hand; the translations are new.
Corrections are welcome — edit the script and run `python3 subs/script.py runtime/port_subs.h`.

## Credits and licenses

- Port code (everything not listed below): MIT, see `LICENSE`
- Tremor (`third_party/tremor`) and libogg (`third_party/ogg`): BSD-style, Xiph.Org — see their `COPYING`
- The Zeebo/BREW SDK is not included; the installer's `keio_platform.a` contains its standard
  applet glue compiled in, as every BREW application does
- BlastEm was used as a reference while developing; none of its code is included
- *Keio Flying Squadron* is © Victor Entertainment / JVC. This is an unofficial fan project, not
  affiliated with them, Sega, Tectoy or Zeebo Inc.
