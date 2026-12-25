#!/usr/bin/env python3
"""Gridline - K-544 (coordinator 12-18): every Settings section box has its bottom border. The styled section (an inset
well) drew its top and sides but no bottom line, so each box (On startup, Language, Updates, ...) looked cut off:
in Light the side lines just stopped, in Dark a faint strip.

In the Settings window (its first page), Dark and Light, at 100 % and 200 %: for every box that is wholly in view
(GRIDLINE_SECTION_GEO), its bottom border row stands off the box's fill at least as the left border does, within a
margin: bottom contrast >= 0.6 x the side's and >= 1.1. The fill is the most common colour of the row just above the
bottom border (items near the bottom, such as a segment button, cover only part of it), and the bottom border is read
in the columns where that row shows the fill.

    python3 k544_settings_sections_app.py <gridline-app> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys
from collections import Counter


def read_ppm(path):
    with open(path, 'rb') as f:
        data = f.read()
    m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+(\d+)\s', data)
    return int(m.group(1)), int(m.group(2)), data[m.end():]


def px(img, x, y):
    w, _, raw = img
    i = (y * w + x) * 3
    return raw[i], raw[i + 1], raw[i + 2]


def lum(c):
    def ch(v):
        v = v / 255.0
        return v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4
    return 0.2126 * ch(c[0]) + 0.7152 * ch(c[1]) + 0.0722 * ch(c[2])


def ratio(a, b):
    la, lb = sorted((lum(a), lum(b)), reverse=True)
    return (la + 0.05) / (lb + 0.05)


def main(argv):
    app, out = argv[1], argv[2]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    fails = checked = 0
    for theme in ('dark', 'light'):
        for scale in (1, 2):
            d = os.path.join(out, f'{theme}_{scale}')
            os.makedirs(os.path.join(d, 'cfg', 'gridline'))
            os.makedirs(os.path.join(d, 'home'))
            ppm = os.path.join(d, 'x.ppm')
            env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_SECTION_GEO='1',
                       GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
            cmd = [app, '--hidden', '--no-ui-sounds', '--no-update-check', '--size', '1440x900', '--scale', str(scale), '--frames', '30',
                   '--show', 'settings', '--screenshot', ppm] + (['--light'] if theme == 'light' else [])
            r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=180)
            boxes = {}
            for line in r.stderr.splitlines():
                m = re.match(r'sectiongeo (\S+) (\S+) (\S+) (\S+) clip (\S+) (.*)$', line)
                if m:
                    boxes[m.group(6)] = [float(v) for v in m.groups()[:5]]   # the last frame's rect per caption
            if r.returncode != 0 or not os.path.exists(ppm) or not boxes:
                print(f'FAIL {theme} {scale}x: gridline-app failed ({r.returncode}) or no section trace')
                fails += 1
                continue
            img = read_ppm(ppm)
            k = img[0] / 1440.0  # framebuffer px per window px
            for cap, (x0, y0, x1, y1, clip) in boxes.items():
                if y1 + 2 > clip or y1 - y0 < 40:
                    continue
                X = lambda v: int(round(v * k))
                # The fill is the most common colour of a 1-px row just above the bottom border, across the box: an
                # item near the bottom (a segment button, a field) covers only part of that row. The bottom border is
                # then read only in the columns where that row shows the fill, so no item stands in for either.
                fy = X(y1 - 6)
                cols = range(X(x0) + 4, X(x1) - 4)
                fill = Counter(px(img, x, fy) for x in cols).most_common(1)[0][0]
                free = [x for x in cols if px(img, x, fy) == fill]
                side = min((px(img, X(x0) + dx, X((y0 + y1) * 0.5)) for dx in range(0, 3)), key=lum)
                bottom = Counter(min((px(img, x, X(y1) - dy) for dy in range(1, 4)), key=lum) for x in free).most_common(1)[0][0]
                rs, rb = ratio(fill, side), ratio(fill, bottom)
                ok = rb >= 1.1 and rb >= 0.6 * rs
                checked += 1
                print(f'{"ok  " if ok else "FAIL"} {theme} {scale}x {cap}: bottom border {rb:.2f}:1 against the fill, left border {rs:.2f}:1')
                fails += 0 if ok else 1
    print(f'{checked} boxes checked, {fails} failed')
    return 1 if fails or checked == 0 else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
