#!/usr/bin/env python3
"""Gridline - GSF G6 (coordinator 12-21): nothing is drawn over a drop tooltip. gsf_g6_droptip_app holds an LFO over a
knob on the last frame and saves the screen; the tooltip's padding (the band between its 1 px border and its text) is
bare ground, so any line crossing the tip shows there: every pixel of the band must be one colour.

    python3 -I gsf_g6_droptip_px.py <screen.ppm> <x0> <y0> <x1> <y1>     # the tip's rectangle, screen px (UI scale 1)
"""
import sys


def main():
    path = sys.argv[1]
    x0, y0, x1, y1 = (int(round(float(v))) for v in sys.argv[2:6])
    with open(path, 'rb') as f:
        data = f.read()
    # P6 <w> <h> 255
    parts, at = [], 0
    while len(parts) < 4:
        end = at
        while data[end:end + 1] not in (b' ', b'\n', b'\t', b'\r'):
            end += 1
        parts.append(data[at:end])
        at = end + 1
    w, h = int(parts[1]), int(parts[2])
    if parts[0] != b'P6' or len(data) - at != w * h * 3:
        print('not a plain P6 picture')
        return 2
    if x0 < 0 or y0 < 0 or x1 > w or y1 > h or x1 - x0 < 40 or y1 - y0 < 16:
        print(f'the tip {x0},{y0} - {x1},{y1} is not whole on the {w}x{h} screen')
        return 1

    def px(x, y):
        i = at + (y * w + x) * 3
        return tuple(data[i:i + 3])

    # the band: 3 px in from the edge (past the border and its rounded corners' antialiasing), 2 px thick
    band = [(x, y) for x in range(x0 + 6, x1 - 6) for y in (y0 + 2, y0 + 3, y1 - 4, y1 - 3)]
    band += [(x, y) for y in range(y0 + 6, y1 - 6) for x in (x0 + 2, x0 + 3, x1 - 4, x1 - 3)]
    seen = {}
    for p in band:
        seen.setdefault(px(*p), []).append(p)
    ground = max(seen, key=lambda c: len(seen[c]))
    off = [(p, c) for c, ps in seen.items() for p in ps if max(abs(c[i] - ground[i]) for i in range(3)) > 3]
    if off:
        print(f'{len(off)} of {len(band)} pixels of the tip\'s bare padding are not its ground {ground}: ' +
              ', '.join(f'{p[0]},{p[1]} {c}' for p, c in sorted(off)[:4]))
        return 1
    print(f'{len(band)} padding pixels, one ground {ground}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
