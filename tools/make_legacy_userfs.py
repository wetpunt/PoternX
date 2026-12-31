#!/usr/bin/env python3
"""Stamp a legacy userfs v2 snapshot (128-sector slots at LBA 4096/4224,
header at 4352, 1 KiB files) into a freshly built image, so the regression
can prove the kernel migrates it to the v3 layout on boot."""
import struct
import sys

MAGIC = 0x31534650
HDR_MAGIC = 0x32534650
SLOT_SIZE = 4 + 4 + 64 + 1024 + 4
CORE_SIZE = 20 + 64 + 32 * SLOT_SIZE
FILE_CAP = 1024


def fnv32(data):
    h = 0x811C9DC5
    for b in data:
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


def slot(name, data, ftype=1):
    s = bytearray(SLOT_SIZE)
    struct.pack_into("<ii", s, 0, 1, ftype)
    raw = name.encode()
    s[8:8 + len(raw)] = raw
    s[72:72 + len(data)] = data
    struct.pack_into("<I", s, 72 + FILE_CAP, len(data))
    return s


def main():
    path = sys.argv[1]
    blob = bytearray(128 * 512)
    struct.pack_into("<IIIII", blob, 0, MAGIC, 2, 1, 2, 0)
    blob[20:21] = b"/"
    entries = [
        slot("/sysinfo.txt", b"PoternX user window: 32..34 MiB\n"),
        slot("/legacy.txt", b"legacy-ok\n"),
    ]
    for i, e in enumerate(entries):
        blob[84 + i * SLOT_SIZE:84 + (i + 1) * SLOT_SIZE] = e
    struct.pack_into("<I", blob, CORE_SIZE, 7)
    struct.pack_into("<I", blob, 16, fnv32(bytes(blob[:CORE_SIZE])))

    hdr = bytearray(512)
    struct.pack_into("<IIIII", hdr, 0, HDR_MAGIC, 1, 0, 7, 0)
    struct.pack_into("<I", hdr, 20, fnv32(bytes(hdr[:20])))

    with open(path, "r+b") as f:
        f.seek(4096 * 512)
        f.write(blob)
        # Clear the rest of the v3 layout (slot 0 tail, slot 1, header at
        # 4672) so a reused image cannot resurrect an old v3 snapshot and
        # the v3 scan deterministically falls through to the legacy load.
        f.seek(4224 * 512)
        f.write(bytes(128 * 512))
        f.seek(4352 * 512)
        f.write(hdr)
        f.seek(4353 * 512)
        f.write(bytes(320 * 512))
    print("legacy fixture stamped")


if __name__ == "__main__":
    main()
