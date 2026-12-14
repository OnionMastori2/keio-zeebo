"""Build keio.dat: the disc sectors the game reads, indexed by LBA.

Format: "KEIODAT1", u32 count, count x {u32 lba, u32 sectors, u32 file offset}, then sector data.
Usage: python3 -I make_dat.py <track1.iso> <out.dat>
"""
import struct, sys

def iso_files(iso):
    pvd = iso[0x8000:0x8800]
    root = pvd[156:190]
    rl, rs = struct.unpack_from('<I', root, 2)[0], struct.unpack_from('<I', root, 10)[0]
    d = iso[rl * 2048: rl * 2048 + rs]
    i, out = 0, []
    while i < len(d):
        n = d[i]
        if n == 0:
            i = (i // 2048 + 1) * 2048
            continue
        e = d[i:i + n]
        name = e[33:33 + e[32]]
        if name not in (b'\0', b'\1') and not e[25] & 2:
            out.append((name.decode().split(';')[0], struct.unpack_from('<I', e, 2)[0], struct.unpack_from('<I', e, 10)[0]))
        i += n
    return (rl, (rs + 2047) // 2048), out

def main(src, dst):
    iso = open(src, 'rb').read()
    (rl, rn), files = iso_files(iso)
    ranges = [(0, 32)]                       # system area, PVD, root directory (the kernel reads these)
    if rl >= 32: ranges.append((rl, rn))
    for name, lba, size in files:
        if name.endswith('.TXT'):
            continue
        ranges.append((lba, (size + 2047) // 2048))
    ranges.sort()
    merged = []
    for a, n in ranges:
        if merged and a <= merged[-1][0] + merged[-1][1]:
            b = merged[-1]
            merged[-1] = (b[0], max(b[1], a + n - b[0]))
        else:
            merged.append((a, n))
    hdr = b'KEIODAT1' + struct.pack('<I', len(merged))
    off = len(hdr) + 12 * len(merged)
    dirb, data = b'', []
    for a, n in merged:
        dirb += struct.pack('<3I', a, n, off)
        data.append(iso[a * 2048:(a + n) * 2048])
        off += n * 2048
    with open(dst, 'wb') as f:
        f.write(hdr + dirb)
        for d in data:
            f.write(d)
    print(f'{dst}: {len(merged)} ranges, {off / 1e6:.1f} MB')

if __name__ == '__main__':
    main(*sys.argv[1:])
