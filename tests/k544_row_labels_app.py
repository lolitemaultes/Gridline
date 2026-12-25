#!/usr/bin/env python3
"""Gridline - K-544 (coordinator 12-18, batch 5 review): a row's name to its left sits on the row's centre line.
Control Deck's "Type" and "Name" sat 1.5 px above their rows (text drawn at a fixed offset, not centred on the row).

For each row, finds the name's first capital (no descender) and a capital of a text the row centres itself (the first
type cell's word, the name field's value) in a 200 % frame, and compares their cap-height centres, in Dark and Light.

    python3 k544_row_labels_app.py <gridline-app> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys

TOL = 1.0   # screen px at 200 %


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


def first_glyph_box(img, x0, y0, x1, y1):
    """The ink box of the leftmost glyph in [x0, x1) x [y0, y1): ink is anything 1.6x off the box's corner colour."""
    bg = lum(px(img, x0, y0))
    def ink(x, y):
        l = lum(px(img, x, y))
        a, b = max(l, bg) + 0.05, min(l, bg) + 0.05
        return a / b > 1.6
    cols = [x for x in range(x0, x1) if any(ink(x, y) for y in range(y0, y1))]
    if not cols:
        return None
    gx0 = gx1 = cols[0]
    while gx1 + 1 in cols:
        gx1 += 1
    rows = [y for y in range(y0, y1) if any(ink(x, y) for x in range(gx0, gx1 + 1))]
    return gx0, rows[0], gx1, rows[-1]


def main(argv):
    app, out = argv[1], argv[2]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    fails = 0
    for theme in ('dark', 'light'):
        d = os.path.join(out, theme)
        os.makedirs(os.path.join(d, 'cfg', 'gridline'))
        os.makedirs(os.path.join(d, 'home'))
        with open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w') as f:
            f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
        ppm = os.path.join(d, 'x.ppm')
        env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_EDITOR_GEO='1',
                   GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
        cmd = [app, '--hidden', '--no-ui-sounds', '--no-update-check', '--plugin', 'gl.surface', '--size', '1920x1200', '--scale', '2',
               '--frames', '30', '--screenshot', ppm] + (['--light'] if theme == 'light' else [])
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=180)
        rect = canvas = None
        geo = {}
        for line in r.stderr.splitlines():
            m = re.match(r'editorrect (\S+) (\S+) (\S+) (\S+)', line)
            if m:
                rect = [float(v) for v in m.groups()]
                geo = {}
            m = re.match(r'editorgeo (\S+) (.+) (\S+) (\S+) (\S+) (\S+)$', line)
            if m:
                geo[(m.group(1), m.group(2))] = [float(v) for v in m.groups()[2:]]
        canvas = geo.get(('canvas', 'canvas'))
        knob, field = geo.get(('btn', 'Knob')), geo.get(('field', 'name'))
        if r.returncode != 0 or not os.path.exists(ppm) or not rect or not canvas or not knob or not field:
            print(f'FAIL {theme}: gridline-app failed ({r.returncode}) or no geometry trace')
            return 1
        img = read_ppm(ppm)
        win = img[0] / 1920.0
        k = (rect[2] - rect[0]) / (canvas[2] - canvas[0])
        sx = lambda v: int(round((rect[0] + v * k) * win))
        sy = lambda v: int(round((rect[1] + v * k) * win))
        for name, row, ref_x0 in (('Type', knob, knob[0] + 6), ('Name', field, field[0] + 4)):
            label = first_glyph_box(img, sx(18), sy(row[1]) + 1, sx(row[0]) - 2, sy(row[3]) - 1)
            ref = first_glyph_box(img, sx(ref_x0), sy(row[1]) + 3, sx(row[2]) - 4, sy(row[3]) - 3)
            if not label or not ref:
                print(f'FAIL {theme} {name}: no ink found (label {label}, reference {ref})')
                fails += 1
                continue
            lc, rc = (label[1] + label[3]) / 2.0, (ref[1] + ref[3]) / 2.0
            ok = abs(lc - rc) <= TOL
            print(f'{"ok  " if ok else "FAIL"} {theme} {name}: name cap centre y{lc:.1f}, the row\'s own text y{rc:.1f} '
                  f'(off {lc - rc:+.1f} px at 200 %, limit {TOL})')
            fails += 0 if ok else 1
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
