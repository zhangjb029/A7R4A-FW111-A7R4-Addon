#!/usr/bin/env python3
"""Sony Packman ("Sony Packaging Tool" / PackmanExtractor.exe) archive extractor.

Used to pull `FirmwareData_ILCE7RM4V120.dat` out of the official Sony updater
`Update_ILCE7RM4V120.exe` (and the A7R3 v3.10 updater) before feeding it to
ma1co/fwtool.py.

Archive layout (little-endian), starting at the PE overlay:
  u64 a, u64 b            FILETIMEs
  u32 version?, u32 0, u32 2
  TOC entries, back-to-back:
     u32 name_len (UTF-16 chars), u32 size, wchar name[name_len]
     name starting with "!!!" : no timestamp follows (marker/volume entries)
     otherwise                : u64 FILETIME mtime
     (TOC ends after the entry named "Settings.ini")
  data: contents of all non-"!!!" entries in TOC order (no padding, no compression)

Usage:
  python3 extract_packman.py Update_ILCE7RM4V120.exe OUTDIR
"""
import os
import struct
import sys


def overlay_start(data: bytes) -> int:
    """Heuristic: end of the last PE section (the firmware data is appended there)."""
    if data[:2] != b'MZ':
        return 0
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    if data[pe:pe + 4] != b'PE\0\0':
        return 0
    nsec = struct.unpack_from('<H', data, pe + 6)[0]
    opt = struct.unpack_from('<H', data, pe + 20)[0]
    so = pe + 24 + opt
    end = 0
    for i in range(nsec):
        rsize, roff = struct.unpack_from('<II', data, so + i * 40 + 16)
        end = max(end, roff + rsize)
    return end


def parse(data: bytes):
    o = overlay_start(data)
    if data[o + 0x24:o + 0x2a] != b'!\x00!\x00!\x00':
        # fallback: scan for the first "!!!<GUID>" UTF-16 name
        probe = b'!\x00!\x00!\x00'
        i = data.find(probe)
        if i < 0:
            raise ValueError('Packman TOC not found')
        o = i - 0x24
    p = o + 0x1c
    entries = []
    while True:
        nl, sz = struct.unpack_from('<II', data, p); p += 8
        name = data[p:p + nl * 2].decode('utf-16le'); p += nl * 2
        if name.startswith('!!!'):
            entries.append((name, sz, None))
            continue
        mt, = struct.unpack_from('<Q', data, p); p += 8
        entries.append((name, sz, mt))
        if name == 'Settings.ini':
            break
    return p, entries


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    src, outdir = sys.argv[1], sys.argv[2]
    os.makedirs(outdir, exist_ok=True)
    with open(src, 'rb') as f:
        data = f.read()
    p, entries = parse(data)
    q = p
    for name, sz, mt in entries:
        if mt is None:
            continue
        with open(os.path.join(outdir, os.path.basename(name)), 'wb') as f:
            f.write(data[q:q + sz])
        print('%10d %s' % (sz, name))
        q += sz
    print('[+] extracted %d files to %s' % (sum(1 for e in entries if e[2] is not None), outdir))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())