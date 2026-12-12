#!/usr/bin/env python3
"""Convert a binary PPM (P6) to PNG without external libraries."""
import sys, zlib, struct

def main(src, dst):
    data = open(src, "rb").read()
    if not data.startswith(b"P6"):
        sys.exit("not a P6 ppm")
    pos = 2
    vals = []
    while len(vals) < 2:
        while pos < len(data) and data[pos:pos+1].isspace():
            pos += 1
        if data[pos:pos+1] == b"#":
            while data[pos:pos+1] not in (b"\n", b""):
                pos += 1
            continue
        start = pos
        while pos < len(data) and not data[pos:pos+1].isspace():
            pos += 1
        vals.append(int(data[start:pos]))
    w, h = vals
    while pos < len(data) and data[pos:pos+1].isspace():
        pos += 1
    # maxval token
    start = pos
    while pos < len(data) and not data[pos:pos+1].isspace():
        pos += 1
    maxval = int(data[start:pos])
    pos += 1
    assert maxval == 255, maxval
    pix = data[pos:pos + w*h*3]
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        rows += pix[y*w*3:(y+1)*w*3]

    def chunk(tag, payload):
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", zlib.crc32(tag + payload) & 0xffffffff)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(rows), 9))
    png += chunk(b"IEND", b"")
    open(dst, "wb").write(png)
    print(f"{src} -> {dst} ({w}x{h})")

if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
