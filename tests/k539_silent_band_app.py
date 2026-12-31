#!/usr/bin/env python3
"""Gridline - K-539: Band Splitter's graph tells a band that does not sound (muted, or another one soloed) from one that
does, and the M and S on it stay buttons. Measured on the pictures, in Dark, Light and both High contrast:
  - the ground of a silent band differs clearly from its own ground while it sounds (5 or more in CIE Lab: a narrow band
    has no M or S of its own);
  - the graph's four corners are round: the pixel in each has the card's colour, sounding or silent (within 1.5);
  - every chip's plate, or its outline, stands off the ground under it (1.3:1 or more), on and off.

    python3 k539_silent_band_app.py <gridline-app> <outdir>
"""
import json
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, OUT = sys.argv[1:3]
DEMO = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'fixtures', 'test_song.gridline.json')
THEMES = ('dark', 'light', 'high-dark', 'high-light')
MUTE2, SOLO2 = 13, 14
CASES = {'sounding': {}, 'muted': {MUTE2: 1}, 'soloed': {SOLO2: 1}}
CHIP, STEP = 1.3, 5.0


def picture(path):
    data = open(path, 'rb').read()
    m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', data)
    w, h = int(m.group(1)), int(m.group(2))
    px = data[m.end():]
    return lambda x, y: tuple(px[3 * (int(y) * w + int(x)):3 * (int(y) * w + int(x)) + 3])


def lum(c):
    v = [x / 255 for x in c]
    v = [x / 12.92 if x <= 0.03928 else ((x + 0.055) / 1.055) ** 2.4 for x in v]
    return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2]


def ratio(a, b):
    a, b = sorted((lum(a), lum(b)))
    return (b + 0.05) / (a + 0.05)


def lab(c):
    v = [x / 255 for x in c]
    r, g, b = [x / 12.92 if x <= 0.04045 else ((x + 0.055) / 1.055) ** 2.4 for x in v]
    f = [t ** (1 / 3) if t > 0.008856 else 7.787 * t + 16 / 116 for t in ((0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047, 0.2126 * r + 0.7152 * g + 0.0722 * b,
                                                                           (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883)]
    return 116 * f[1] - 16, 500 * (f[0] - f[1]), 200 * (f[1] - f[2])


def step(a, b):
    return sum((x - y) ** 2 for x, y in zip(lab(a), lab(b))) ** 0.5


def shot(job):
    theme, case = job
    d = os.path.join(OUT, f'{theme}_{case}')
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, 'cfg', 'gridline'))
    with open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w') as f:
        json.dump({'format': 'gridline-settings', 'values': {'theme.mode': theme, 'ui.layoutChosen': True}}, f)
    os.makedirs(os.path.join(d, 'home'))
    with open(DEMO) as f:
        song = json.load(f)
    params = [1, 1, 300, 3000, 8000] + [0, 0, 1, 0, 0] * 4 + [1, 3, 3, 3, 0, 2, 50, 0, 0, 0, 0] + [0, 0, 0, -1] * 4 + [0]
    for k, v in CASES[case].items():
        params[k] = v
    song['mixer'][7]['slots'][0]['plugin'] = {'type': 'gl.splitter', 'params': params}
    with open(os.path.join(d, 's.gridline.json'), 'w') as f:
        json.dump(song, f)
    with open(os.path.join(d, 'keys.txt'), 'w') as f:
        f.write('4 toasts clear\n6 move 2 2\n60 quit discard\n')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_LANG='en', GRIDLINE_EDITOR_GEO='1',
               GRIDLINE_PLUGIN_WINDOW_SIZE='1', GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
    ppm = os.path.join(d, 'x.ppm')
    r = subprocess.run([APP, os.path.join(d, 's.gridline.json'), '--hidden', '--no-ui-sounds', '--no-update-check', '--fixed-dt', '16', '--size', '1900x1300', '--fx', '7', '0',
                        '--dev-input', os.path.join(d, 'keys.txt'), '--screenshot', ppm, '--frames', '50'], env=env, capture_output=True, text=True, timeout=200)
    chips = {}
    for i, k, *box in re.findall(r'bandchip (\w)##spchip (\d+) ([\d.]+) ([\d.]+) ([\d.]+) ([\d.]+)', r.stderr):
        chips[(int(k) - 5) // 5, i] = [float(v) for v in box]
    if len(chips) != 6 or not os.path.exists(ppm):
        return job, None
    at, res = picture(ppm), {}
    for key, (x0, y0, x1, y1) in chips.items():
        y = (y0 + y1) / 2
        res[key] = {'ground': at(x0 - 3, y), 'plate': at(x0 + 3, y), 'edge': at(round(x0), y)}
    plot = re.findall(r'bandplot ([\d.]+) ([\d.]+) ([\d.]+) ([\d.]+)', r.stderr)
    if not plot:
        return job, None
    x0, y0, x1, y1 = (round(float(v)) for v in plot[-1])
    corners = {n: step(at(x, y), at(x + dx, y + dy)) for n, x, y, dx, dy in (('top left', x0, y0, -3, 0), ('top right', x1 - 1, y0, 3, 0),
                                                                               ('bottom left', x0, y1 - 1, -3, 0), ('bottom right', x1 - 1, y1 - 1, 3, 0))}
    os.remove(ppm)
    CORNERS[job] = corners
    return job, res


bad = []
CORNERS = {}
with ThreadPoolExecutor(2) as ex:
    got = dict(ex.map(shot, [(t, c) for t in THEMES for c in CASES]))
for job, res in got.items():
    if res is None:
        bad.append(f'{job}: no picture, or not six chips on the graph')
        continue
    for (b, i), c in sorted(res.items()):
        r = max(ratio(c['plate'], c['ground']), ratio(c['edge'], c['ground']))
        print(f'{job[0]:10} {job[1]:8} band {b + 1} {i}: {r:.2f}')
        if r < CHIP:
            bad.append(f'{job[0]}, {job[1]}: {i} of band {b + 1} has no plate to see, {r:.2f}:1 on its ground')
for job, c in sorted(CORNERS.items()):
    print(f'{job[0]:10} {job[1]:8} corners: ' + ', '.join(f'{n} {v:.1f}' for n, v in c.items()))
    bad += [f'{job[0]}, {job[1]}: the {n} corner of the graph is not the card ({v:.1f})' for n, v in c.items() if v > 1.5]
looks = {t: got[t, 'sounding'] and got[t, 'sounding'][0, 'M']['ground'] for t in THEMES}
if len(set(looks.values())) != len(THEMES):
    bad.append(f'the themes were not all shown: {looks}')
for t in THEMES:
    on = got[t, 'sounding']
    for case, silent in (('muted', (1,)), ('soloed', (0, 2))):
        off = got[t, case]
        for b in range(3):
            if on and off:
                r = step(on[b, 'M']['ground'], off[b, 'M']['ground'])
                print(f'{t:10} {case:8} band {b + 1} ground: {r:.1f}')
                if b in silent and r < STEP:
                    bad.append(f'{t}, {case}: band {b + 1} does not sound and looks as if it did ({r:.1f})')
                if b not in silent and r > 1.0:
                    bad.append(f'{t}, {case}: band {b + 1} sounds and looks as if it did not ({r:.1f})')
for b in bad:
    print('FAIL', b)
print(f'{len(got)} pictures, {len(bad)} faults')
sys.exit(1 if bad else 0)
