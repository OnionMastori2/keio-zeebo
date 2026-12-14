"""Split Keio Flying Squadron (Sega CD) program files into CPU blocks.

Each program file is a chain of blocks: [u32 size][4-byte tag][payload], size counting the 8-byte header.
  block 0 -> sub CPU, loaded at $00B000 (SP kernel copies it there and calls $00B008)
  block 1 -> main CPU, passed through Word RAM; the IP copies it to $FF1000 and calls $FF1008
Usage: python3 -I split_programs.py <disc files dir> <out dir>
"""
import json, os, struct, sys

SUB_BASE, MAIN_BASE = 0x00B000, 0xFF1000

def blocks(d):
    o, out = 0, []
    while o + 8 <= len(d):
        size = struct.unpack_from('>I', d, o)[0]
        tag = d[o + 4:o + 8].rstrip(b'\0')
        if not (tag.isalpha() and 8 < size <= len(d) - o):
            break
        out.append((tag.decode(), o, size))
        o += size
    return out, o

def main(src, dst):
    os.makedirs(dst, exist_ok=True)
    manifest = {}
    for name in sorted(os.listdir(src)):
        if not name.upper().endswith('.BIN'):
            continue
        d = open(os.path.join(src, name), 'rb').read()
        bl, end = blocks(d)
        if len(bl) != 2 or end != len(d):
            continue  # data file, not a program
        stem = os.path.splitext(name)[0]
        entry = []
        for i, (tag, off, size) in enumerate(bl):
            cpu, base = ('sub', SUB_BASE) if i == 0 else ('main', MAIN_BASE)
            fn = f'{stem}.{cpu}.bin'
            open(os.path.join(dst, fn), 'wb').write(d[off:off + size])
            entry.append({'cpu': cpu, 'tag': tag, 'file': fn, 'load': f'{base:#08x}',
                          'entry': f'{base + 8:#08x}', 'size': size})
        manifest[stem] = entry
    json.dump(manifest, open(os.path.join(dst, 'programs.json'), 'w'), indent=1)
    for k, v in manifest.items():
        print(f"{k:8s} " + '  '.join(f"{b['cpu']}@{b['load']} {b['size']:#x}" for b in v))

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
