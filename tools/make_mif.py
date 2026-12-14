#!/usr/bin/env python3
"""Write the BREW MIF for the Keio port (written from scratch; no template file needed).

Layout: 16-byte header, section table at 0x20 (u32 values), offset table, then blobs:
  0: applet name (UTF-16LE with BOM; the module file name is its lowercase form)
  1: applet settings block
  2: class block (class ID first)
Usage: python make_mif.py <out.mif> [name] [class id hex]
"""
import struct, sys


def make_mif(name='KEIOCD', cls=0x01092F89):
    blobs = [b'\xff\xfe' + name.encode('utf-16-le'),
             bytes.fromhex('02100000' + '00' * 20 + '4f050000' + '01000000' + '00' * 8),
             struct.pack('<5I', cls, 0, 0x14, 0, 0)]
    tbl_off, n = 0x38, len(blobs)
    blob_off = tbl_off + 4 * (n + 1)
    offs = [blob_off]
    for b in blobs:
        offs.append(offs[-1] + len(b))
    hdr = struct.pack('<4H', 0x11, 1, 1, 3) + struct.pack('<2I', 0x20, 0x18)
    hdr += struct.pack('<4I', tbl_off, n, blob_off, offs[-1] - blob_off)
    hdr += bytes.fromhex('010014000000000000500000000001000050020000000200')
    assert len(hdr) == tbl_off
    return hdr + struct.pack(f'<{n + 1}I', *offs) + b''.join(blobs)


if __name__ == '__main__':
    name = sys.argv[2] if len(sys.argv) > 2 else 'KEIOCD'
    cls = int(sys.argv[3], 16) if len(sys.argv) > 3 else 0x01092F89
    open(sys.argv[1], 'wb').write(make_mif(name, cls))
