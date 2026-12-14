#!/usr/bin/env python3
"""Assemble the Windows installer zip (what goes on the GitHub Releases page).

Inputs (download them first):
  --python   python-3.12.x-embed-amd64.zip                     (python.org)
  --armgcc   arm-gnu-toolchain-13.2.rel1-mingw-w64-i686-arm-none-eabi.zip   (developer.arm.com)
  --ffmpeg   ffmpeg-release-essentials.zip                     (gyan.dev)
  --platform keio_platform.a   (build.py --sdk ... --keep-work leaves it in <out>_work/)

  python make_installer.py --python ... --armgcc ... --ffmpeg ... --platform ... --out Keio_Zeebo_Installer.zip

No game data goes into the zip; the player supplies the disc.
"""
import argparse, os, shutil, tempfile, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
GCC_VER = '13.2.1'
GCC_FILES = ['bin/arm-none-eabi-gcc.exe', 'bin/arm-none-eabi-ld.exe', 'bin/arm-none-eabi-as.exe', 'bin/arm-none-eabi-ar.exe',
             'arm-none-eabi/bin/as.exe', 'arm-none-eabi/bin/ld.exe',
             f'libexec/gcc/arm-none-eabi/{GCC_VER}/cc1.exe', f'libexec/gcc/arm-none-eabi/{GCC_VER}/collect2.exe',
             f'libexec/gcc/arm-none-eabi/{GCC_VER}/lto-wrapper.exe', f'libexec/gcc/arm-none-eabi/{GCC_VER}/liblto_plugin.dll',
             f'lib/gcc/arm-none-eabi/{GCC_VER}/libgcc.a', 'arm-none-eabi/lib/libc.a']
GCC_DIRS = [f'lib/gcc/arm-none-eabi/{GCC_VER}/include', f'lib/gcc/arm-none-eabi/{GCC_VER}/include-fixed']
SRC = ['build.py', 'recomp/m68k_decode.py', 'recomp/recomp68k.py', 'recomp/gen_all.py', 'recomp/m68k_rt.h',
       'runtime/scd.h', 'tools/disc.py', 'tools/elf2mod.py', 'tools/make_dat.py', 'tools/make_mif.py',
       'tools/split_programs.py', 'tools/brew.ld', 'data/entries.json', 'LICENSE']


def main():
    ap = argparse.ArgumentParser()
    for k in ('python', 'armgcc', 'ffmpeg', 'platform', 'out'):
        ap.add_argument('--' + k, required=True)
    a = ap.parse_args()
    tmp = tempfile.mkdtemp()
    top = os.path.join(tmp, 'Keio_Zeebo_Installer')
    tools = os.path.join(top, 'tools')
    os.makedirs(os.path.join(top, 'disc'))
    open(os.path.join(top, 'disc', 'PUT YOUR CUE AND BIN FILES HERE.txt'), 'w').write(
        'Copy your Keio Flying Squadron (USA) .cue file and all its .bin files into this folder.\n')
    for f in ('install.bat', 'README.txt'):
        shutil.copy(os.path.join(HERE, f), top)
    for f in SRC:
        d = os.path.join(top, 'src', f)
        os.makedirs(os.path.dirname(d), exist_ok=True)
        shutil.copy(os.path.join(ROOT, f), d)
    os.makedirs(os.path.join(top, 'prebuilt'))
    shutil.copy(a.platform, os.path.join(top, 'prebuilt', 'keio_platform.a'))

    with zipfile.ZipFile(a.python) as z:
        z.extractall(os.path.join(tools, 'python'))
    with zipfile.ZipFile(a.ffmpeg) as z:
        d = os.path.join(tools, 'ffmpeg')
        os.makedirs(d)
        for n in z.namelist():
            if n.endswith(('bin/ffmpeg.exe', '/LICENSE', '/README.txt')):
                open(os.path.join(d, os.path.basename(n)), 'wb').write(z.read(n))
    with zipfile.ZipFile(a.armgcc) as z:
        names = z.namelist()
        pre = names[0].split('/')[0] + '/'
        d = os.path.join(tools, 'armgcc')
        want = set(pre + f for f in GCC_FILES)
        for n in names:
            rel = n[len(pre):]
            if n in want or (any(rel.startswith(x + '/') for x in GCC_DIRS) and not n.endswith('/')):
                p = os.path.join(d, rel)
                os.makedirs(os.path.dirname(p), exist_ok=True)
                open(p, 'wb').write(z.read(n))
        lic = os.path.join(d, 'licenses')
        os.makedirs(lic)
        open(os.path.join(lic, 'GPL-3.0.html'), 'wb').write(z.read(pre + 'share/doc/gcc/Copying.html'))
        open(os.path.join(lic, 'README.txt'), 'w').write(
            'Trimmed copy of the Arm GNU Toolchain 13.2.Rel1 (mingw-w64-i686, arm-none-eabi): only the C compiler,\n'
            'assembler, linker, GCC headers, libgcc and newlib libc.  GCC and binutils: GNU GPL v3 (GPL-3.0.html);\n'
            'libgcc: GCC Runtime Library Exception; newlib: BSD-style licenses.  Full toolchain and sources:\n'
            'https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads (13.2.Rel1)\n')

    if os.path.exists(a.out):
        os.remove(a.out)
    with zipfile.ZipFile(a.out, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for base, _, files in os.walk(top):
            for f in files:
                p = os.path.join(base, f)
                z.write(p, os.path.relpath(p, tmp))
    shutil.rmtree(tmp)
    print(a.out, os.path.getsize(a.out) // 1000000, 'MB')


if __name__ == '__main__':
    main()
