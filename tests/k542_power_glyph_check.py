#!/usr/bin/env python3
"""K-542 option A (user 12-17: "the icon is wonky"): the power switch's glyph, read from a screenshot.

    k542_power_glyph_check.py <shot.ppm> <scale> <name> <x0> <y0> <x1> <y1> [<name> <x0> <y0> <x1> <y1> ...]

Rectangles are the switches in logical px (the app's "rectof"). Inside each (its 1 px edge left out) the glyph's ink
is the pixels far from the face colour (the most common colour there). Checks, in device px:
  - every ink row is mirror-symmetric about the face's vertical centre line within 1 px (left and right extents);
  - the ink box is centred on the face within 0.5 logical px both ways;
  - K-647: so is its seen edge (the outermost row or column counts only as far as it is inked) within 0.35 logical px;
  - K-647 (user 12-22: "its wonky"): the edge is one crisp pixel line: right inside it at most 40 % of its contrast is left on all four sides.
Prints one line per switch with the numbers and exits 1 if any check fails. No third-party modules (reads P6 PPM).
"""
import sys
from collections import Counter


def read_ppm(path):
    with open(path, 'rb') as f:
        data = f.read()
    parts, pos = [], 0
    while len(parts) < 4:
        while data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b'#':
            while data[pos:pos + 1] not in (b'\n', b''):
                pos += 1
            continue
        start = pos
        while not data[pos:pos + 1].isspace():
            pos += 1
        parts.append(data[start:pos])
    pos += 1
    w, h = int(parts[1]), int(parts[2])
    return w, h, data[pos:pos + w * h * 3]


def main(argv):
    w, h, px = read_ppm(argv[1])
    sc = float(argv[2])
    rest = argv[3:]
    fails = 0
    for i in range(0, len(rest), 5):
        name = rest[i]
        x0, y0, x1, y1 = (float(v) for v in rest[i + 1:i + 5])
        X0, Y0, X1, Y1 = int(round(x0 * sc)) + 2, int(round(y0 * sc)) + 2, int(round(x1 * sc)) - 2, int(round(y1 * sc)) - 2
        def at(x, y):
            o = (y * w + x) * 3
            return px[o], px[o + 1], px[o + 2]
        face = Counter(at(x, y) for y in range(Y0, Y1) for x in range(X0, X1)).most_common(1)[0][0]
        ink = []
        for y in range(Y0, Y1):
            for x in range(X0, X1):
                r, g, b = at(x, y)
                if abs(r - face[0]) + abs(g - face[1]) + abs(b - face[2]) > 90:
                    ink.append((x, y))
        if not ink:
            print(f'FAIL {name}: no glyph ink')
            fails += 1
            continue
        cx = (int(round(x0 * sc)) + int(round(x1 * sc))) / 2.0  # the face's centre line (device px, pixel edges)
        cy = (int(round(y0 * sc)) + int(round(y1 * sc))) / 2.0
        rows = {}
        for x, y in ink:
            lo, hi = rows.get(y, (x, x))
            rows[y] = (min(lo, x), max(hi, x))
        worst = 0.0
        for y, (lo, hi) in rows.items():
            worst = max(worst, abs((cx - lo) - (hi + 1 - cx)))
        ix0 = min(x for x, _ in ink); ix1 = max(x for x, _ in ink) + 1
        iy0 = min(y for _, y in ink); iy1 = max(y for _, y in ink) + 1
        offx = ((ix0 + ix1) / 2.0 - cx) / sc
        offy = ((iy0 + iy1) / 2.0 - cy) / sc
        ok = worst <= 1.0 and abs(offx) <= 0.5 and abs(offy) <= 0.5
        print(f'{"ok" if ok else "FAIL"} {name}: row asymmetry {worst:.1f} device px (max 1), ink centre off {offx:+.2f},{offy:+.2f} logical px (max 0.5)')
        fails += 0 if ok else 1
        # the seen edges: a faint outermost row is only that part of a pixel
        full = max(sum(abs(p - q) for p, q in zip(at(x, y), face)) for x, y in ink)
        cov = lambda x, y: sum(abs(p - q) for p, q in zip(at(x, y), face)) / full
        colc = [max(cov(x, y) for y in range(Y0, Y1)) for x in range(X0, X1)]
        rowc = [max(cov(x, y) for x in range(X0, X1)) for y in range(Y0, Y1)]
        def seen(c, base):
            lo = next(i for i, v in enumerate(c) if v > 0.08)
            hi = next(i for i in range(len(c) - 1, -1, -1) if c[i] > 0.08)
            return (base + lo + 1 - min(1.0, c[lo]) + base + hi + min(1.0, c[hi])) / 2.0
        sx, sy = (seen(colc, X0) - cx) / sc, (seen(rowc, Y0) - cy) / sc
        ok = abs(sx) <= 0.35 and abs(sy) <= 0.35
        print(f'{"ok" if ok else "FAIL"} {name}: the icon as seen is off by {sx:+.2f},{sy:+.2f} logical px (max 0.35)')
        fails += 0 if ok else 1
        e = int(round(sc))  # the edge's width in device px
        ex0, ey0, ex1, ey1 = (int(round(v * sc)) for v in (x0, y0, x1, y1))
        inside = [at(ex0 + e, int(cy)), at(ex1 - 1 - e, int(cy)), at(int(cx) - 1, ey0 + e), at(int(cx) - 1, ey1 - 1 - e)]
        line = [at(ex0, int(cy)), at(ex1 - 1, int(cy)), at(int(cx) - 1, ey0), at(int(cx) - 1, ey1 - 1)]
        dist = lambda c: sum(abs(p - q) for p, q in zip(c, face))
        off = max(dist(i) / max(1, dist(l)) for i, l in zip(inside, line))
        ok = off <= 0.40  # (at 200 % the soft side of any 1 px line, S's too, leaves 35 %)
        print(f'{"ok" if ok else "FAIL"} {name}: {off * 100:.0f} % of the edge is smeared inwards (max 40)')
        fails += 0 if ok else 1
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
