import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image

FONT = Path(r'C:\Users\Admin\AppData\Local\Temp\opencode\notofont.h')
FONT_W, FONT_H, ROW_BYTES = 10, 16, 2

text = FONT.read_text()
glyphs = []
for line in text.splitlines():
    if re.match(r'\s*/\*\s*\d+\s*\*/', line):
        values = [int(v, 16) for v in re.findall(r'0x([0-9A-Fa-f]{2})', line)]
        if len(values) == FONT_H * ROW_BYTES:
            glyphs.append(values)
assert len(glyphs) == 95, len(glyphs)


def glyph_bit(g, y, x):
    return (g[y * ROW_BYTES + (x >> 3)] >> (7 - (x & 7))) & 1


def offsets(s):
    out = []
    for i, ch in enumerate(s):
        code = ord(ch)
        if code < 32 or code >= 127:
            code = ord('?')
        g = glyphs[code - 32]
        for y in range(FONT_H):
            for x in range(FONT_W):
                if glyph_bit(g, y, x):
                    out.append((i * FONT_W + x, y))
    return out

COLORS = []
for rgb in [
    (0x19, 0x1C, 0x1B), (0x18, 0x1B, 0x1A), (0x17, 0x19, 0x18),
    (0x3F, 0x49, 0x47), (0x3E, 0x48, 0x46), (0x70, 0x7A, 0x77),
    (0xEC, 0xF1, 0xEE), (0xB7, 0xC2, 0xBE), (0xFF, 0xFF, 0xFF),
    (0x00, 0x59, 0x4F), (0x2D, 0x5A, 0x4D), (0xAE, 0xEC, 0xE0),
    (0xE8, 0xF3, 0xEE), (0xE6, 0xF3, 0xF0),
]:
    for c in (rgb, rgb[::-1]):
        if c not in COLORS:
            COLORS.append(c)


def find(path, target, colors=COLORS):
    a = np.asarray(Image.open(path).convert('RGB'))
    h, w, _ = a.shape
    offs = offsets(target)
    tw = len(target) * FONT_W
    rw, rh = w - tw + 1, h - FONT_H + 1
    if rw <= 0 or rh <= 0:
        return []
    hits = []
    for color in colors:
        m = np.all(a == np.asarray(color, dtype=np.uint8), axis=2).astype(np.int16)
        score = np.zeros((rh, rw), dtype=np.int16)
        for dx, dy in offs:
            score += m[dy:dy + rh, dx:dx + rw]
        idx = int(np.argmax(score))
        best = int(score.flat[idx])
        if best >= max(4, len(offs) // 2):
            y, x = divmod(idx, rw)
            hits.append((best, len(offs), x, y, color))
    hits.sort(reverse=True)
    return hits


if __name__ == '__main__':
    path = sys.argv[1]
    for target in sys.argv[2:]:
        hits = find(path, target)
        print('target', repr(target))
        if not hits:
            print('  NOT FOUND')
        for hit in hits[:6]:
            print('  score=%d/%d at (%d,%d) color=%s' % hit)
