import sys
from collections import Counter

path = sys.argv[1]
data = open(path, 'rb').read()
pos = 0
tokens = []
while len(tokens) < 4:
    while pos < len(data) and data[pos] in b' \t\r\n':
        pos += 1
    if pos < len(data) and data[pos] == 35:
        while pos < len(data) and data[pos] != 10:
            pos += 1
        continue
    start = pos
    while pos < len(data) and data[pos] not in b' \t\r\n':
        pos += 1
    tokens.append(data[start:pos].decode('ascii'))
magic, w, h, maxv = tokens[0], int(tokens[1]), int(tokens[2]), int(tokens[3])
pos += 1
pix = data[pos:]
print('file', path, 'bytes', len(data), 'magic', magic, 'size', w, h, 'max', maxv)

step = max(1, (w // 160) | 0)
counter = Counter()
teal = accent = dark = light = 0
rows = []
for y in range(0, h, max(1, h // 45)):
    row = []
    for x in range(0, w, step):
        i = (y * w + x) * 3
        r, g, b = pix[i], pix[i + 1], pix[i + 2]
        counter[(r // 16 * 16, g // 16 * 16, b // 16 * 16)] += 1
        if g > r + 18 and b > r + 10 and g > 50:
            teal += 1
            row.append('T')
        elif r > 80 and b > 80 and g + 25 < min(r, b):
            accent += 1
            row.append('A')
        elif r < 45 and g < 55 and b < 65:
            dark += 1
            row.append('.')
        elif r > 180 and g > 180 and b > 180:
            light += 1
            row.append('#')
        else:
            row.append('o')
    rows.append(''.join(row))
total = sum(counter.values())
print('sampled', total, 'teal', teal, 'accent', accent, 'dark', dark, 'light', light)
print('top colors:')
for color, count in counter.most_common(12):
    print(color, count)
print('map:')
for row in rows:
    print(row)
