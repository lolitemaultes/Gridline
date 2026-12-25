#!/usr/bin/env python3
"""Gridline - K-544 (batch 4 review, coordinator 12-18): a value bar (lg::valueBar) at the bottom of its range
draws no accent bar at all; it drew a 1 px stub at its left end (a "tick" at the bottom-left of Morph EQ's
"Send --" field, read as a drawing leftover).

Runs gridline-app on Morph EQ (its Send field sits at the bottom of its range by default) with the editor geometry
trace on, finds the field from the trace, and compares the pixels where the stub was with the field's background a
little to the right (both under the value bar's accent line).

    python3 k544_valuebar_stub_app.py <gridline-app> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys


def read_ppm(path):
    with open(path, 'rb') as f:
        data = f.read()
    # P6 <w> <h> <max>\n<rgb...>
    m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+(\d+)\s', data)
    w, h = int(m.group(1)), int(m.group(2))
    return w, h, data[m.end():]


def px(img, x, y):
    w, _, raw = img
    i = (y * w + x) * 3
    return raw[i], raw[i + 1], raw[i + 2]


def main(argv):
    app, out = argv[1], argv[2]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, 'cfg', 'gridline'))
    os.makedirs(os.path.join(out, 'home'))
    with open(os.path.join(out, 'cfg', 'gridline', 'settings.json'), 'w') as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_EDITOR_GEO='1',
               GRIDLINE_CONFIG_HOME=os.path.join(out, 'cfg'), HOME=os.path.join(out, 'home'))
    fails = 0
    for theme in ('dark', 'light'):
        ppm = os.path.join(out, f'bankeq_{theme}.ppm')
        cmd = [app, '--hidden', '--no-ui-sounds', '--no-update-check', '--plugin', 'gl.bankeq', '--size', '1440x900',
               '--frames', '20', '--screenshot', ppm] + (['--light'] if theme == 'light' else [])
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=180)
        if r.returncode != 0 or not os.path.exists(ppm):
            print(f'FAIL {theme}: gridline-app failed ({r.returncode})')
            return 1
        rect = canvas = field = None
        for line in r.stderr.splitlines():
            m = re.match(r'editorrect (\S+) (\S+) (\S+) (\S+)', line)
            if m:
                rect = [float(v) for v in m.groups()]
            m = re.match(r'editorgeo canvas canvas (\S+) (\S+) (\S+) (\S+)', line)
            if m:
                canvas = [float(v) for v in m.groups()]
            m = re.match(r'editorgeo btn Send ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)$', line)
            if m:
                field = [float(v) for v in m.groups()]
        if not (rect and canvas and field):
            print(f'FAIL {theme}: no geometry trace for the Send field')
            return 1
        k = (rect[2] - rect[0]) / (canvas[2] - canvas[0])  # screen px per design px
        sx = lambda v: int(round(rect[0] + v * k))
        sy = lambda v: int(round(rect[1] + v * k))
        img = read_ppm(ppm)
        # the accent line's rows: 1..3 design px above the field's bottom edge
        y = sy(field[3]) - max(1, int(round(2 * k)))
        x_stub = sx(field[0]) + max(2, int(round(2 * k)))  # where the bar starts (inside the 2 px inset)
        x_bg = sx(field[0]) + int(round(24 * k))           # further right, under the label: background only
        a, b = px(img, x_stub, y), px(img, x_bg, y)
        # the stub is Morph EQ's teal accent; the field's rounded corner at the same spot is a neutral grey that differs
        # from the background in brightness only, so compare the tint (blue over red), not the brightness
        tint = lambda c: int(c[2]) - int(c[0])
        diff = tint(a) - tint(b)
        ok = diff <= 15
        print(f'{"PASS" if ok else "FAIL"} {theme}: no accent stub at the left end of a value bar at its minimum '
              f'(stub px {a} at {x_stub},{y} vs background {b} at {x_bg},{y}, tint above the background {diff})')
        fails += 0 if ok else 1
    # 2. Edison's Level (df::paramBar, a bipolar bar at 0 dB): no accent (orange) pixel on the field's foot row, where the
    #    stub sat at the zero point (it showed as an orange tick under "+0.0 dB")
    for theme in ('dark', 'light'):
        d = os.path.join(out, f'edison_{theme}')
        os.makedirs(d, exist_ok=True)
        ppm, rects = os.path.join(d, 'x.ppm'), os.path.join(d, 'rects.tsv')
        e2 = dict(env, GRIDLINE_EDISON_RECTS=rects)
        e2.pop('GRIDLINE_EDITOR_GEO', None)
        cmd = [app, '--hidden', '--no-ui-sounds', '--no-update-check', '--plugin', 'gl.edison', '--size', '1440x900', '--scale', '2',
               '--frames', '26', '--screenshot', ppm] + (['--light'] if theme == 'light' else [])  # 200 %: the 1 px stub is 3 px whole
        # (frame 26: the shot right after Edison writes its layout notes at frame 25, before the window settles elsewhere)
        r = subprocess.run(cmd, env=e2, capture_output=True, text=True, timeout=180)
        lv = None
        if os.path.exists(rects):
            for line in open(rects).read().splitlines()[1:]:
                g, nme, x0, y0, x1, y1 = line.split('\t')
                if g == 'insp.playback' and nme == 'level':
                    lv = [float(v) for v in (x0, y0, x1, y1)]
        if r.returncode != 0 or not os.path.exists(ppm) or not lv:
            print(f'FAIL edison {theme}: no screenshot or no Level field in the layout notes')
            fails += 1
            continue
        img = read_ppm(ppm)
        k = img[0] / 1440.0  # screen px per layout px (the notes are in window coordinates)
        # K-536 (user 2026-12-23): the value stands in the normal text colour, so nothing at all in the field is orange at 0 dB.
        # The value itself is looked for by its contrast with the field, so that the right place is checked. The notes can sit
        # a little above the drawn field, so the band searched for orange runs 40 px past the field's foot.
        x0, x1, y0 = int(lv[0] * k) + 6, int(lv[2] * k) - 6, int(lv[1] * k)
        orange = [(x, y) for y in range(y0, min(img[1], int((lv[3] + 40) * k))) for x in range(x0, x1)
                  if int(px(img, x, y)[0]) - int(px(img, x, y)[2]) > 40]
        lum = lambda c: 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]
        ground = lum(px(img, (x0 + x1) // 2, (int(lv[1] * k) + int(lv[3] * k)) // 2))
        value = sum(1 for y in range(y0, int(lv[3] * k)) for x in range((x0 + x1) // 2 + 2, x1) if abs(lum(px(img, x, y)) - ground) > 70)
        ok = value > 40 and not orange
        print(f'{"PASS" if ok else "FAIL"} edison {theme}: no accent stub in the Level field at 0 dB '
              f'({value} px of its value found, {len(orange)} orange)')
        fails += 0 if ok else 1
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
