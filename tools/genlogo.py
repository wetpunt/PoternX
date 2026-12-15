#!/usr/bin/env python3
"""Turn logo.png into a tiny 1-bit RLE header for the kernel boot splash.

Pure standard library (zlib/struct), so neither normal builds nor this
generator need Pillow.  Run as:

    python3 tools/genlogo.py logo.png PoternX_Kernel/include/logo_rle.h

The generated header is checked in; `make` never invokes this script.
"""
import struct
import sys
import zlib

W = 192


def read_png(path):
    data = open(path, 'rb').read()
    assert data[:8] == b'\x89PNG\r\n\x1a\n', 'not a PNG'
    pos, idat, w, h = 8, bytearray(), 0, 0
    while pos + 12 <= len(data):
        ln = struct.unpack('>I', data[pos:pos + 4])[0]
        typ = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + ln]
        if typ == b'IHDR':
            w, h, depth, color, _, _, interlace = struct.unpack(
                '>IIBBBBB', body)
            assert (depth, color, interlace) == (8, 6, 0), \
                'expected 8-bit RGBA, non-interlaced'
        elif typ == b'IDAT':
            idat += body
        elif typ == b'IEND':
            break
        pos += 12 + ln
    raw = zlib.decompress(bytes(idat))
    stride = w * 4
    prev = bytearray(stride)
    rows, off = [], 0
    for _ in range(h):
        ft = raw[off]
        row = bytearray(raw[off + 1:off + 1 + stride])
        off += 1 + stride
        for i in range(stride):
            a = row[i - 4] if i >= 4 else 0
            b = prev[i]
            c = prev[i - 4] if i >= 4 else 0
            if ft == 1:
                row[i] = (row[i] + a) & 255
            elif ft == 2:
                row[i] = (row[i] + b) & 255
            elif ft == 3:
                row[i] = (row[i] + ((a + b) >> 1)) & 255
            elif ft == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                row[i] = (row[i] + pr) & 255
            else:
                assert ft == 0, 'unsupported PNG filter'
        rows.append(row[3::4])          # alpha channel only
        prev = row
    return rows


def crop_alpha(rows):
    ys = [y for y, r in enumerate(rows) if any(r)]
    xs = [x for r in rows for x, a in enumerate(r) if a]
    x0, x1, y0, y1 = min(xs), max(xs) + 1, min(ys), max(ys) + 1
    return [rows[y][x0:x1] for y in range(y0, y1)]


def scale_alpha(rows, w, h):
    sw, sh = len(rows[0]), len(rows)
    out = []
    for y in range(h):
        ya, yb = y * sh // h, max(y * sh // h + 1, (y + 1) * sh // h)
        row = bytearray(w)
        for x in range(w):
            xa, xb = x * sw // w, max(x * sw // w + 1, (x + 1) * sw // w)
            total = n = 0
            for sy in range(ya, yb):
                for sx in range(xa, xb):
                    total += rows[sy][sx]
                    n += 1
            row[x] = total // n
        out.append(row)
    return out


def encode(rows):
    """Per row: u8 nruns, then (u8 gap, u8 len) pairs. gap is measured
    from the end of the previous run, so most bytes are small."""
    enc = bytearray()
    for row in rows:
        runs, x = [], 0
        while x < len(row):
            if row[x] >= 128:
                x0 = x
                while x < len(row) and row[x] >= 128:
                    x += 1
                runs.append((x0, x - x0))
            else:
                x += 1
        assert len(runs) < 256
        enc.append(len(runs))
        end = 0
        for x0, ln in runs:
            assert x0 - end < 256 and ln < 256
            enc.append(x0 - end)
            enc.append(ln)
            end = x0 + ln
    return enc


def main():
    src, dst = sys.argv[1], sys.argv[2]
    rows = crop_alpha(read_png(src))
    h = round(len(rows) * W / len(rows[0]))
    enc = encode(scale_alpha(rows, W, h))
    with open(dst, 'w') as f:
        f.write('/* generated from logo.png by tools/genlogo.py - do not edit */\n')
        f.write(f'#define LOGO_W {W}\n#define LOGO_H {h}\n')
        f.write('static const u8 s_logo_rle[] = {\n')
        for i in range(0, len(enc), 20):
            f.write('  ' + ','.join(str(b) for b in enc[i:i + 20]) + ',\n')
        f.write('};\n')
    print(f'logo {W}x{h}, {len(enc)} RLE bytes')


if __name__ == '__main__':
    main()
