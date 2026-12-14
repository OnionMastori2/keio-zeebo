#!/usr/bin/env python3
"""Convert an ARM ELF (linked at 0 with --emit-relocs, see brew.ld) into a BREW .mod.

The .mod is a 0x9C-byte self-relocating startup stub (tools/modstub.S, assembled bytes below)
followed by the image.  The stub adds the load address to every word listed in a relocation
table placed at the start of BSS, clears the table and jumps to AEEMod_Load.

Standard library only (no pyelftools), so the installer's embedded Python can run it.
Usage: python elf2mod.py <in.elf> <out.mod>
"""
import struct, sys

# tools/modstub.S assembled with arm-none-eabi-as -mcpu=arm1136jf-s (header words zero)
STUB = bytes.fromhex(
    "030000ea00000000000000000000000000000000f0012de920804fe29c7088e2"
    "084018e5084007e5044018e5044007e534401fe534501fe5074084e0075085e0"
    "050054e10400002a046094e4063097e7073083e0063087e7f8ffffea60401fe5"
    "60501fe560601fe5060055e10650a081074084e0075085e00060a0e3050054e1"
    "04608434fcffff3a80301fe5073083e0f001bde813ff2fe100000000")

SHT_SYMTAB, SHT_NOBITS, SHT_REL, SHT_RELA = 2, 8, 9, 4
SHF_ALLOC = 2
R_ARM_ABS32, R_ARM_TARGET1 = 2, 38
# PC-relative or marker relocations that need no fix-up once linked
PCREL = {1, 3, 10, 27, 28, 29, 30, 40, 42}


class Elf:
    def __init__(self, data):
        self.d = data
        assert data[:4] == b'\x7fELF' and data[4] == 1 and data[5] == 1, 'not a 32-bit little-endian ELF'
        shoff, = struct.unpack_from('<I', data, 0x20)
        shentsize, shnum, shstrndx = struct.unpack_from('<3H', data, 0x2e)
        self.secs = []
        for i in range(shnum):
            f = struct.unpack_from('<10I', data, shoff + i * shentsize)
            self.secs.append(dict(name=f[0], type=f[1], flags=f[2], addr=f[3], offset=f[4], size=f[5],
                                  link=f[6], info=f[7], entsize=f[9]))
        strtab = self.secs[shstrndx]
        for s in self.secs:
            s['name'] = self.cstr(strtab['offset'] + s['name'])

    def cstr(self, off):
        return self.d[off:self.d.index(b'\0', off)].decode()

    def data(self, s):
        return self.d[s['offset']:s['offset'] + s['size']]

    def symbol(self, name):
        for s in self.secs:
            if s['type'] != SHT_SYMTAB:
                continue
            strs = self.secs[s['link']]
            for k in range(s['size'] // 16):
                st_name, st_value = struct.unpack_from('<2I', self.d, s['offset'] + 16 * k)
                if self.cstr(strs['offset'] + st_name) == name:
                    return st_value
        raise KeyError(name)


def main(src, dst):
    elf = Elf(open(src, 'rb').read())
    secs = [s for s in elf.secs if s['flags'] & SHF_ALLOC]
    end = max(s['addr'] + s['size'] for s in secs)
    img = bytearray(end)
    load_end = 0
    for s in secs:
        if s['type'] != SHT_NOBITS:
            img[s['addr']:s['addr'] + s['size']] = elf.data(s)
            load_end = max(load_end, s['addr'] + s['size'])
    relocs, bad = set(), {}
    for rs in elf.secs:
        if rs['type'] not in (SHT_REL, SHT_RELA) or not (elf.secs[rs['info']]['flags'] & SHF_ALLOC):
            continue
        step = 8 if rs['type'] == SHT_REL else 12
        for k in range(rs['size'] // step):
            r_offset, r_info = struct.unpack_from('<2I', elf.d, rs['offset'] + step * k)
            t = r_info & 0xff
            if t in (R_ARM_ABS32, R_ARM_TARGET1):
                relocs.add(r_offset)        # with --emit-relocs r_offset is the final address
            elif t not in PCREL and t != 0:
                bad[t] = bad.get(t, 0) + 1
    if bad:
        print('warning: unhandled relocation types', bad)
    relocs = sorted(relocs)
    tab = (load_end + 3) & ~3              # relocation table at the start of BSS
    tab_end = tab + 4 * len(relocs)
    total = (max(end, tab_end) + 3) & ~3
    img += bytearray(total - len(img))
    for k, o in enumerate(relocs):
        struct.pack_into('<I', img, tab + 4 * k, o)
    stub = bytearray(STUB)
    struct.pack_into('<4I', stub, 4, tab, tab_end, total, elf.symbol('AEEMod_Load'))
    open(dst, 'wb').write(bytes(stub) + bytes(img))
    print(f'{dst}: image {load_end:#x} bytes, bss to {end:#x}, {len(relocs)} relocations, file {0x9c + total:#x}')


if __name__ == '__main__':
    main(*sys.argv[1:3])
