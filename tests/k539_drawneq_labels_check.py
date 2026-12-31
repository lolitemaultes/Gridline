#!/usr/bin/env python3
"""K-539: Draw EQ's scale labels stay on top of the curve.

Arguments: <flat.ppm> <raised.ppm> <graph x> <graph y> <graph w> <graph h> (logical px, 1:1 in the picture).
The flat picture's label glyphs (bright pixels in the strip at the graph's left edge) are the reference; in the
picture with the curve raised past +12 dB at the low end, none of those glyph pixels may lose green: the curve's
pink and its fill are low in green, so drawn over a label they darken its green channel.
"""
import sys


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
    assert parts[0] == b'P6', 'not a binary PPM'
    w, h = int(parts[1]), int(parts[2])
    return w, h, data[pos:pos + w * h * 3]


def main():
    w, h, flat = read_ppm(sys.argv[1])
    w2, h2, raised = read_ppm(sys.argv[2])
    if (w, h) != (w2, h2):
        print('pictures differ in size')
        return 2
    gx, gy, gw, gh = (int(v) for v in sys.argv[3:7])

    def px(buf, x, y):
        i = (y * w + x) * 3
        return buf[i], buf[i + 1], buf[i + 2]

    def lum(c):
        return 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]

    # The dB labels sit 6 px into the frequency axis (inset 7 px in the well); the strip stops short of the 30 Hz line.
    x0, x1 = gx + 6, gx + 38
    y0, y1 = gy + 4, gy + gh - 4
    glyph, changed = 0, 0
    worst = (0, None)
    for y in range(y0, y1):
        # A grid row runs across the plot; a label's row is bright only in the strip (the median of a stretch of the
        # row, so a vertical grid line crossing it does not count).
        row = sorted(lum(px(flat, x, y)) for x in range(gx + 80, gx + 160))
        if row[len(row) // 2] > 90:
            continue
        for x in range(x0, x1):
            c = px(flat, x, y)
            if lum(c) < 110 or max(c) - min(c) > 30:  # the labels are grey: not a point or the curve
                continue
            glyph += 1
            d = px(raised, x, y)
            # The curve's pink is low in green: drawn over a label it pulls the glyph's green down. A label drawn
            # over the curve keeps its green (an anti-aliased edge over the brighter pink can only rise).
            diff = c[1] - d[1]
            if diff > 12:
                changed += 1
            if diff > worst[0]:
                worst = (diff, (x, y, c, d))
    print(f'{glyph} label glyph pixels, {changed} changed (worst {worst})')
    if glyph < 40:
        print('too few label pixels found: the strip missed the labels')
        return 2
    return 1 if changed > 0 else 0


if __name__ == '__main__':
    sys.exit(main())
