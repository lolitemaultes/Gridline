#!/usr/bin/env python3
# Gridline - K-476 M9: the contrast of each board source colour's ring on the knob it moves (plan 3.5 / 3.11: 3:1 against
# what is behind it, WCAG's ratio for graphics), measured on rendered frames.
#   k476_ring_contrast.py <dir> <min ratio>
# <dir>/<theme>_base.ppm: the knobs without links; <theme>_hov<k>.ppm: knob k's links stacked (the pointer on it);
# <dir>/knobs.txt: "k cx cy r" per knob (logical px; the frames are 1x). For each knob, the pixels of its ring band
# (r-3 .. r+6 from its centre) that differ clearly from the frame without links are measured against that frame's pixel
# there; the 90th percentile of those ratios is the ring's contrast (its anti-aliased edges below that are left out).
import sys


def ppm(path):
    with open(path, 'rb') as f:
        data = f.read()
    fields, i = [], 0
    while len(fields) < 4:
        while data[i:i + 1].isspace():
            i += 1
        j = i
        while not data[j:j + 1].isspace():
            j += 1
        fields.append(data[i:j])
        i = j
    i += 1
    return int(fields[1]), int(fields[2]), data[i:]


def lum(c):
    def ch(v):
        v /= 255.0
        return v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4
    return 0.2126 * ch(c[0]) + 0.7152 * ch(c[1]) + 0.0722 * ch(c[2])


def ratio(a, b):
    la, lb = lum(a), lum(b)
    return (max(la, lb) + 0.05) / (min(la, lb) + 0.05)


def main():
    d, need = sys.argv[1], float(sys.argv[2])
    knobs = [tuple(float(x) for x in line.split()) for line in open(d + '/knobs.txt') if line.strip()]
    bad = 0
    for theme in ('dark', 'light'):
        w, _, base = ppm(f'{d}/{theme}_base.ppm')
        row = []
        for k, cx, cy, r in knobs:
            _, _, hov = ppm(f'{d}/{theme}_hov{int(k)}.ppm')
            cs = []
            for y in range(int(cy - r - 8), int(cy + r + 8)):
                for x in range(int(cx - r - 8), int(cx + r + 8)):
                    dd = ((x - cx) ** 2 + (y - cy) ** 2) ** 0.5
                    if dd < r - 3 or dd > r + 6:
                        continue
                    o = (y * w + x) * 3
                    a, b = hov[o:o + 3], base[o:o + 3]
                    if sum(abs(a[j] - b[j]) for j in range(3)) > 60:
                        cs.append(ratio(a, b))
            cs.sort()
            p = cs[int(len(cs) * 0.9)] if cs else 0.0
            row.append(f'{int(k)}:{p:.2f}')
            if p < need:
                bad += 1
        print(f'{theme}: ' + ' '.join(row))
    print(f'below {need}: {bad}')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
