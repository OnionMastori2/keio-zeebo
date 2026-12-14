#!/usr/bin/env python3
"""Read a Keio Flying Squadron (USA) Sega CD dump given as a .cue sheet.

Supports one .bin per track (Redump style) and a single .bin holding every track.
Data track: MODE1/2352 or MODE1/2048.  Audio tracks: raw 44.1 kHz 16-bit stereo, the INDEX 00
pregap is skipped (the game seeks to INDEX 01).
"""
import os, re, struct

# SHA-1 of the USA data track as a 2048-byte-sector ISO image
KNOWN_ISO_SHA1 = '80b01a7bbe240cd593879c35bb7f1e8ef237ae2c'


def msf(s):
    m, sec, f = (int(x) for x in s.split(':'))
    return (m * 60 + sec) * 75 + f


class Track:
    def __init__(self, number, mode, path):
        self.number, self.mode, self.path = number, mode, path
        self.index = {}             # index number -> frame offset within the file
        self.length = None          # frames, filled in after parsing

    @property
    def sector_size(self):
        return 2048 if self.mode == 'MODE1/2048' else 2352


def parse_cue(cue_path):
    base = os.path.dirname(os.path.abspath(cue_path))
    tracks, cur_file = [], None
    for line in open(cue_path, encoding='utf-8', errors='replace'):
        line = line.strip()
        m = re.match(r'FILE\s+"(.*)"\s+\S+', line) or re.match(r'FILE\s+(\S+)\s+\S+', line)
        if m:
            cur_file = os.path.join(base, m.group(1))
            continue
        m = re.match(r'TRACK\s+(\d+)\s+(\S+)', line)
        if m:
            tracks.append(Track(int(m.group(1)), m.group(2).upper(), cur_file))
            continue
        m = re.match(r'INDEX\s+(\d+)\s+(\d+:\d+:\d+)', line)
        if m and tracks:
            tracks[-1].index[int(m.group(1))] = msf(m.group(2))
    # track lengths: up to the next track in the same file, else to the end of the file
    for i, t in enumerate(tracks):
        if not os.path.exists(t.path):
            raise FileNotFoundError(f'track {t.number}: {t.path} not found')
        start = t.index.get(0, t.index[1])
        nxt = tracks[i + 1] if i + 1 < len(tracks) else None
        if nxt and nxt.path == t.path:
            t.length = nxt.index.get(0, nxt.index[1]) - start
        else:
            t.length = os.path.getsize(t.path) // t.sector_size - start
    return tracks


def write_iso(track, out_path):
    """Data track -> plain 2048-byte-sector ISO."""
    ss = track.sector_size
    start = track.index[1]
    with open(track.path, 'rb') as f, open(out_path, 'wb') as o:
        f.seek(start * ss)
        for _ in range(track.length - (start - track.index.get(0, start))):
            s = f.read(ss)
            if len(s) < ss:
                break
            o.write(s[16:16 + 2048] if ss == 2352 else s)


def audio_pcm(track):
    """Raw 16-bit stereo PCM of an audio track from INDEX 01 to its end."""
    start = track.index[1]
    first = track.index.get(0, start)
    n = track.length - (start - first)
    with open(track.path, 'rb') as f:
        f.seek(start * 2352)
        return f.read(n * 2352)


def iso_files(iso):
    """[(name, lba, size)] of the root directory (the game keeps everything there)."""
    pvd = iso[0x8000:0x8800]
    assert pvd[1:6] == b'CD001', 'no ISO 9660 volume on the data track'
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
            out.append((name.decode().split(';')[0], struct.unpack_from('<I', e, 2)[0],
                        struct.unpack_from('<I', e, 10)[0]))
        i += n
    return out


def extract_files(iso, out_dir):
    os.makedirs(out_dir, exist_ok=True)
    for name, lba, size in iso_files(iso):
        with open(os.path.join(out_dir, name), 'wb') as f:
            f.write(iso[lba * 2048:lba * 2048 + size])


def boot_programs(iso, out_dir):
    """Initial program (main CPU, loaded at $FF0000 from disc offset 0x200) and the system
    program (sub CPU kernel at $6000; header gives its offset, trailing padding removed)."""
    os.makedirs(out_dir, exist_ok=True)
    open(os.path.join(out_dir, 'IP.main.bin'), 'wb').write(iso[0x200:0x1000])
    sp_off, sp_size = struct.unpack_from('>2I', iso, 0x40)
    sp = iso[sp_off:sp_off + sp_size].rstrip(b'\0')
    sp = sp + b'\0' * (-len(sp) % 16)
    open(os.path.join(out_dir, 'SP.sub.bin'), 'wb').write(sp)
