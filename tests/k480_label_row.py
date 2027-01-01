#!/usr/bin/env python3
"""K-480 Q6: the lit Fold to stereo label stands on the same baseline as the button beside it.

    python3 -I tests/k480_label_row.py <screenshot.ppm> <scale> <x0> <y0> <x1> <y1>

The rectangle is the Fold button's (logical pixels, "clipeditor foldbtn"); Convert to MIDI starts at x1 + the row's gap.
Each label's first letter (F, C) has no descender: the last row with ink in it is its baseline. Exits 1 when they
differ by more than half a logical pixel.
"""
import sys


def load(path):
    with open(path, "rb") as f:
        d = f.read()
    fields, at = [], 0
    while len(fields) < 4:
        while d[at:at + 1].isspace():
            at += 1
        end = at
        while not d[end:end + 1].isspace():
            end += 1
        fields.append(d[at:end])
        at = end
    assert fields[0] == b"P6" and fields[3] == b"255", fields
    return int(fields[1]), int(fields[2]), d[at + 1:]


def main():
    w, _, px = load(sys.argv[1])
    z = float(sys.argv[2])
    x0, y0, x1, y1 = (int(round(float(v) * z)) for v in sys.argv[3:7])

    def lum(x, y):
        i = 3 * (y * w + x)
        return (299 * px[i] + 587 * px[i + 1] + 114 * px[i + 2]) / 1000.0

    pad, top, bottom = int(7 * z), y0 + int(4 * z), y1 - int(3 * z)

    def baseline(left):
        """The first letter's last inked row in the button face starting at `left` (None: no letter found)."""
        # A face may shade from top to bottom: ink is measured against the same row beside the letters.
        def ink(x, y):
            return abs(lum(x, y) - lum(left + int(4 * z), y)) > 50

        cols = [x for x in range(left + pad, left + pad + int(60 * z)) if any(ink(x, y) for y in range(top, bottom))]
        if not cols:
            return None
        letter = range(cols[0], cols[0] + int(5 * z))
        return max(y for y in range(top, bottom) if any(ink(x, y) for x in letter))

    a, b = baseline(x0), baseline(x1 + int(12 * z))
    print(f"baselines: fold {a} beside {b} (device pixels, scale {z:g})")
    if a is None or b is None or abs(a - b) > 0.5 * z:
        print("FAIL: the lit label is not on its neighbour's baseline")
        return 1
    return 0


sys.exit(main())
