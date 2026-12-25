#!/usr/bin/env python3
"""K-539: the Limiter display, frozen, with its level markers on (the app's default).

Reads the "shot" picture (binary PPM) and the display's rectangle (logical px == picture px at 1x) and checks that
the FROZEN tag (white text) and the CEILING marker label (green text) do not share any space: before the fix the
tag was drawn over the label when the ceiling sits at 0 dB. The marker's dashed line (one long green row) is not
part of the label. Exit 0 when apart, 1 when they overlap or a part is missing.

  k539_limiter_frozen_check.py <shot.ppm> <x> <y> <w> <h>
"""
import sys


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    parts, pos = [], 0
    while len(parts) < 4:  # magic, width, height, maxval (comments skipped)
        while data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b"#":
            while data[pos:pos + 1] not in (b"\n", b""):
                pos += 1
            continue
        start = pos
        while not data[pos:pos + 1].isspace():
            pos += 1
        parts.append(data[start:pos])
    pos += 1
    if parts[0] != b"P6":
        raise SystemExit("not a binary PPM")
    w, h = int(parts[1]), int(parts[2])
    return w, h, data[pos:pos + w * h * 3]


def main():
    path, x0, y0, dw, dh = sys.argv[1], *map(int, sys.argv[2:6])
    w, h, px = read_ppm(path)
    top = min(dh, 60)  # the tag and the ceiling label sit in the display's top strip
    white, green = [], []
    for y in range(y0, min(h, y0 + top)):
        row_green = []
        for x in range(x0, min(w, x0 + dw // 3)):
            i = (y * w + x) * 3
            r, g, b = px[i], px[i + 1], px[i + 2]
            if r > 200 and g > 200 and b > 200:
                white.append((x, y))
            elif g > 140 and r < 170 and b < 110 and g - r > 40:
                row_green.append((x, y))
        if len(row_green) < 40:  # a long run is the dashed marker line, not the label
            green.extend(row_green)
    if not white or not green:
        print(f"missing: {len(white)} white (FROZEN) and {len(green)} green (CEILING) pixels")
        return 1

    def box(pts):
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        return min(xs), min(ys), max(xs), max(ys)

    wb, gb = box(white), box(green)
    apart = wb[2] < gb[0] or gb[2] < wb[0] or wb[3] < gb[1] or gb[3] < wb[1]
    print(f"FROZEN box {wb}, CEILING label box {gb}: {'apart' if apart else 'OVERLAP'}")
    return 0 if apart else 1


if __name__ == "__main__":
    sys.exit(main())
