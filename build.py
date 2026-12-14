#!/usr/bin/env python3
"""Keio Flying Squadron for Zeebo - build the console files from your own Sega CD disc.

  python build.py --cue "Keio Flying Squadron (USA).cue" --out keio_zeebo

Steps
  1. read the data track, check it is the USA disc, extract its files and boot programs
  2. statically recompile every 68000 program (main and sub CPU) into C   (recomp/)
  3. compile that C for the Zeebo's ARM11 and link it with the port        (zeebo/, runtime/)
  4. pack the sectors the game reads into keio.dat
  5. encode the CD audio tracks to Ogg Vorbis
  6. write the Zeebo layout:  <out>/mif/900889.mif  and  <out>/mod/900889/{keiocd.mod, keio.dat, cdNN.ogg}

The port's own code is either built from source (--sdk <Zeebo/BREW SDK dir>) or taken prebuilt
(--platform keio_platform.a, what the installer ships).  Only Python's standard library is used.
"""
import argparse, concurrent.futures as cf, glob, hashlib, os, shutil, subprocess, sys, time

ROOT = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
sys.path.insert(0, os.path.join(ROOT, 'recomp'))
import disc, elf2mod, make_dat, make_mif, split_programs   # noqa: E402

CLASS_DIR, MOD_NAME = '900889', 'keiocd'
ARCH = ['-mcpu=arm1136jf-s', '-marm', '-mfloat-abi=soft']
CFLAGS = ARCH + ['-O2', '-ffreestanding', '-fno-builtin', '-ffunction-sections', '-fdata-sections',
                 '-fno-common', '-fshort-wchar', '-DDYNAMIC_APP']

PORT_SRC = ['zeebo/keio_zeebo.c', 'zeebo/port_cfg.c', 'zeebo/port_stubs.c', 'zeebo/cdda_ogg.c',
            'recomp/m68k_rt.c'] + ['runtime/%s.c' % n for n in ('scd', 'hle', 'vdp', 'asic', 'pcm', 'port_ui')]
TREMOR_SRC = ['third_party/tremor/%s.c' % n for n in (
    'block', 'codebook', 'floor0', 'floor1', 'info', 'mapping0', 'mdct', 'registry', 'res012',
    'sharedbook', 'synthesis', 'vorbisfile', 'window')] + ['third_party/ogg/src/bitwise.c', 'third_party/ogg/src/framing.c']
SDK_SRC = ['sdk/src/AEEModGen.c', 'sdk/src/AEEAppGen.c', 'sdk/src/EGL_1x.c', 'sdk/src/GLES_1x.c', 'hid/src/AEEHIDButtons.c']


def step(msg):
    print(f'\n== {msg}', flush=True)


def run(cmd, **kw):
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, **kw)
    if r.returncode:
        print(' '.join(cmd))
        print(r.stdout)
        raise SystemExit(f'command failed: {cmd[0]}')
    return r.stdout


def compile_all(gcc, jobs, items):
    """items: [(source, object, extra flags)] compiled in parallel"""
    done = [0]

    def one(it):
        src, obj, extra = it
        os.makedirs(os.path.dirname(obj), exist_ok=True)
        if not (os.path.exists(obj) and os.path.getmtime(obj) >= os.path.getmtime(src)):
            run([gcc] + CFLAGS + extra + ['-c', '-o', obj, src])
        done[0] += 1
        print(f'\r   compiled {done[0]}/{len(items)}', end='', flush=True)

    with cf.ThreadPoolExecutor(jobs) as ex:
        list(ex.map(one, items))
    print()


def build_platform(gcc, ar, sdk, work, jobs):
    """Port + runtime + Tremor + SDK glue as one archive (linked whole, unused functions dropped)."""
    inc = ['-I' + os.path.join(sdk, d) for d in ('sdk/inc', 'inc', 'hid/inc')]
    inc += ['-I' + os.path.join(ROOT, d) for d in ('runtime', 'recomp', 'zeebo', 'third_party/tremor', 'third_party/ogg/include')]
    inc += ['-D_ARM_ASSEM_']
    items = []
    for s in PORT_SRC + TREMOR_SRC:
        items.append((os.path.join(ROOT, s), os.path.join(work, 'pobj', os.path.basename(s)[:-2] + '.o'), inc))
    for s in SDK_SRC:
        items.append((os.path.join(sdk, s), os.path.join(work, 'pobj', os.path.basename(s)[:-2] + '.o'), inc))
    compile_all(gcc, jobs, items)
    out = os.path.join(work, 'keio_platform.a')
    if os.path.exists(out):
        os.remove(out)
    run([ar, 'rcs', out] + [o for _, o, _ in items])
    return out


def tool(bindir, name):
    exe = name + ('.exe' if os.name == 'nt' else '')
    if bindir:
        p = os.path.join(bindir, exe)
        if os.path.exists(p):
            return p
    p = shutil.which(exe)
    if not p:
        raise SystemExit(f'{exe} not found (pass --toolchain)')
    return p


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--cue', required=True, help='.cue sheet of your Keio Flying Squadron (USA) dump')
    ap.add_argument('--out', default='keio_zeebo', help='output folder (Zeebo SD layout)')
    ap.add_argument('--work', default=None, help='scratch folder (default: <out>_work)')
    ap.add_argument('--toolchain', default=None, help='folder with arm-none-eabi-gcc')
    ap.add_argument('--ffmpeg', default=None, help='path to ffmpeg')
    ap.add_argument('--platform', default=None, help='prebuilt keio_platform.a')
    ap.add_argument('--sdk', default=None, help='Zeebo/BREW SDK folder (to build the port code from source)')
    ap.add_argument('--jobs', type=int, default=os.cpu_count() or 2)
    ap.add_argument('--force', action='store_true', help='build even if the disc does not match')
    ap.add_argument('--keep-work', action='store_true')
    a = ap.parse_args()
    t0 = time.time()
    work = a.work or a.out.rstrip('/\\') + '_work'
    os.makedirs(work, exist_ok=True)
    gcc = tool(a.toolchain, 'arm-none-eabi-gcc')

    step('Reading the disc')
    tracks = disc.parse_cue(a.cue)
    data = [t for t in tracks if t.mode.startswith('MODE1')]
    if not data:
        raise SystemExit('no MODE1 data track in the cue sheet')
    iso_path = os.path.join(work, 'track1.iso')
    disc.write_iso(data[0], iso_path)
    iso = open(iso_path, 'rb').read()
    sha = hashlib.sha1(iso).hexdigest()
    if sha != disc.KNOWN_ISO_SHA1:
        msg = f'data track SHA-1 {sha} does not match Keio Flying Squadron (USA)'
        if not a.force:
            raise SystemExit(msg + ' (use --force to try anyway)')
        print('warning:', msg)
    else:
        print('   Keio Flying Squadron (USA) data track verified')
    files = os.path.join(work, 'files')
    disc.extract_files(iso, files)
    progs = os.path.join(work, 'programs')
    disc.boot_programs(iso, progs)
    split_programs.main(files, progs)

    step('Recompiling the 68000 programs to C')
    gen = os.path.join(work, 'gen')
    run([sys.executable, '-I', os.path.join(ROOT, 'recomp', 'gen_all.py'), progs, gen,
         os.path.join(ROOT, 'data', 'entries.json')])
    print(f'   {len(glob.glob(os.path.join(gen, "*.c")))} source files')

    step('Compiling for the Zeebo (this is the long part)')
    if a.platform:
        platform = a.platform
    elif a.sdk:
        platform = build_platform(gcc, tool(a.toolchain, 'arm-none-eabi-ar'), a.sdk, work, a.jobs)
    else:
        raise SystemExit('need --platform keio_platform.a or --sdk <SDK folder>')
    inc = ['-I' + os.path.join(ROOT, 'runtime'), '-I' + os.path.join(ROOT, 'recomp')]
    srcs = sorted(glob.glob(os.path.join(gen, '*.c')), key=os.path.getsize, reverse=True)   # big ones first
    items = [(s, os.path.join(work, 'gobj', os.path.basename(s)[:-2] + '.o'), inc) for s in srcs]
    compile_all(gcc, a.jobs, items)
    elf = os.path.join(work, 'keio.elf')
    run([gcc] + ARCH + ['-nostdlib', '-Wl,--emit-relocs', '-Wl,--gc-sections',
                        '-Wl,-T,' + os.path.join(ROOT, 'tools', 'brew.ld'), '-o', elf,
                        '-Wl,--whole-archive', platform, '-Wl,--no-whole-archive']
        + [o for _, o, _ in items] + ['-lc', '-lgcc'])

    step('Writing the Zeebo files')
    mif_dir = os.path.join(a.out, 'mif')
    mod_dir = os.path.join(a.out, 'mod', CLASS_DIR)
    os.makedirs(mif_dir, exist_ok=True)
    os.makedirs(mod_dir, exist_ok=True)
    elf2mod.main(elf, os.path.join(mod_dir, MOD_NAME + '.mod'))
    open(os.path.join(mif_dir, CLASS_DIR + '.mif'), 'wb').write(make_mif.make_mif())
    make_dat.main(iso_path, os.path.join(mod_dir, 'keio.dat'))

    step('Encoding the CD audio')
    ffmpeg = a.ffmpeg or tool(None, 'ffmpeg')
    audio = [t for t in tracks if t.mode == 'AUDIO']
    if not audio:
        print('warning: no audio tracks in the cue sheet; the game will have no music')

    def enc(t):
        dst = os.path.join(mod_dir, 'cd%02d.ogg' % t.number)
        p = subprocess.run([ffmpeg, '-loglevel', 'error', '-y', '-f', 's16le', '-ar', '44100', '-ac', '2',
                            '-i', 'pipe:0', '-c:a', 'libvorbis', '-q:a', '2', dst],
                           input=disc.audio_pcm(t), stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if p.returncode:
            raise SystemExit(f'ffmpeg failed on track {t.number}: {p.stdout.decode(errors="replace")}')
        return t.number

    with cf.ThreadPoolExecutor(min(a.jobs, 4)) as ex:
        for n in ex.map(enc, audio):
            print(f'   track {n:02d}', flush=True)

    if not a.keep_work:
        shutil.rmtree(work, ignore_errors=True)
    size = sum(os.path.getsize(f) for f in glob.glob(os.path.join(a.out, '**', '*'), recursive=True) if os.path.isfile(f))
    step(f'Done in {time.time() - t0:.0f} s: {a.out} ({size / 1e6:.0f} MB)')
    print(f'   copy the "mif" and "mod" folders inside {a.out} to the Zeebo (or Zeebx) storage root')


if __name__ == '__main__':
    main()
