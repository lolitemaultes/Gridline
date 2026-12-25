"""Gridline: K-556, the command pad's lit tile: its label reads at AA (4.5:1) on the accent. Args: <the pad's picture>."""
import re
import sys

data = open(sys.argv[1], "rb").read()
m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
w, h, px = int(m.group(1)), int(m.group(2)), data[m.end():]


def lum(c):
    f = [v / 255 / 12.92 if v <= 10.31 else ((v / 255 + 0.055) / 1.055) ** 2.4 for v in c]
    return 0.2126 * f[0] + 0.7152 * f[1] + 0.0722 * f[2]


def at(x, y):
    i = 3 * (y * w + x)
    return tuple(px[i:i + 3])


# the tile: the largest run of one orange (red over green over blue, far apart), at least 100 px wide
best = (0, None, 0, 0)
for y in range(h // 2, h):
    x = 0
    while x < w:
        c, x0 = at(x, y), x
        while x < w and at(x, y) == c:
            x += 1
        if c[0] > 200 and c[0] - c[2] > 120 and x - x0 > best[0]:
            best = (x - x0, c, x0, y)
n, face, x0, y0 = best
if n < 100:
    sys.exit("the lit tile was not found")
ink = max((abs(lum(at(x, y)) - lum(face)), at(x, y)) for y in range(y0 + 8, y0 + 48) for x in range(x0 + 10, x0 + n - 10))[1]
a, b = sorted((lum(ink), lum(face)))
ratio = (b + 0.05) / (a + 0.05)
print("the lit tile's label %s on %s: %.2f:1" % (ink, face, ratio))
sys.exit(0 if ratio >= 4.5 else 1)
