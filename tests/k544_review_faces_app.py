#!/usr/bin/env python3
"""Gridline - K-542 / K-544 (GSF design review of batch 5, 12-18):
1. Mixer send "Number targets by": the track's right cell is the node column (the dry and target boxes above it):
   its face starts exactly on the boxes' left edge (it started 1 px right of it with the even split).
2. Note sequencer, Steps "On" row: an on step is the tinted face alone, no glyph (a dash read as "off").
   At 200 %, the first on step's face has one colour across its middle row (a glyph would break it).

    python3 k544_review_faces_app.py <gridline-app> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys


def read_ppm(path):
    with open(path, 'rb') as f:
        data = f.read()
    m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+(\d+)\s', data)
    return int(m.group(1)), int(m.group(2)), data[m.end():]


def px(img, x, y):
    w, _, raw = img
    i = (y * w + x) * 3
    return raw[i], raw[i + 1], raw[i + 2]


def run(app, d, plugin, size, scale, extra=()):
    os.makedirs(os.path.join(d, 'cfg', 'gridline'))
    os.makedirs(os.path.join(d, 'home'))
    with open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w') as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    ppm = os.path.join(d, 'x.ppm')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_EDITOR_GEO='1',
               GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
    cmd = [app, '--hidden', '--no-ui-sounds', '--no-update-check', '--plugin', plugin, '--size', size, '--scale', str(scale),
           '--frames', '30', '--screenshot', ppm] + list(extra)
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=180)
    canvases, cur = [], None
    for line in r.stderr.splitlines():
        m = re.match(r'editorrect (\S+) (\S+) (\S+) (\S+)', line)
        if m:
            cur = {'rect': [float(v) for v in m.groups()], 'geo': {}}
            canvases.append(cur)
        m = re.match(r'editorgeo (\S+) (.+) (\S+) (\S+) (\S+) (\S+)$', line)
        if m and cur is not None:
            cur['geo'].setdefault((m.group(1), m.group(2)), [float(v) for v in m.groups()[2:]])
    return r.returncode, ppm, canvases


def main(argv):
    app, out = argv[1], argv[2]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    fails = 0
    # 1. Mixer send: the right cell's face on the node column's left edge (canvas units, from the editor's own trace)
    rc, _, cvs = run(app, os.path.join(out, 'send'), 'gl.send', '1440x900', 1)
    geo = cvs[-1]['geo'] if cvs else {}
    face, dry = geo.get(('face', 'Route of this track')), geo.get(('btn', 'dry'))
    if rc != 0 or not face or not dry:
        print(f'FAIL send: gridline-app failed ({rc}) or no face / node trace')
        fails += 1
    else:
        off = face[0] - dry[0]
        ok = abs(off) <= 0.25 and face[2] <= dry[2] + 0.25   # traces are x0 y0 x1 y1
        print(f'{"ok  " if ok else "FAIL"} send: the right cell\'s face starts at x{face[0]:.1f}, the node column at x{dry[0]:.1f} '
              f'({off:+.1f}), ends at x{face[2]:.1f} (column {dry[2]:.1f})')
        fails += 0 if ok else 1
    # 2. Note sequencer: the first on step's face is one colour across its middle row
    rc, ppm, cvs = run(app, os.path.join(out, 'seq'), 'gl.notesq', '1920x1600', 2)
    seq = next((c for c in reversed(cvs) if ('btn', 'on') in c['geo']), None)   # the last frame's layout
    canvas = seq['geo'].get(('canvas', 'canvas')) if seq else None
    if rc != 0 or not os.path.exists(ppm) or not seq or not canvas:
        print(f'FAIL seq: gridline-app failed ({rc}) or no step trace')
        return 1
    img = read_ppm(ppm)
    rect = seq['rect']
    win = img[0] / 1920.0   # screen px per window px
    k = (rect[2] - rect[0]) / (canvas[2] - canvas[0])
    bx, by, bx1, by1 = seq['geo'][('btn', 'on')]   # x0 y0 x1 y1 of the first step's switch
    y = int(round((rect[1] + (by + by1) * 0.5 * k) * win))
    xs = [int(round((rect[0] + (bx + (bx1 - bx) * f) * k) * win)) for f in (0.22, 0.35, 0.5, 0.65, 0.78)]
    cols = [px(img, x, y) for x in xs]
    spread = max(max(abs(a[i] - b[i]) for i in range(3)) for a in cols for b in cols)
    ok = spread <= 6
    print(f'{"ok  " if ok else "FAIL"} seq: the on step\'s face across its middle: {cols} (spread {spread}, limit 6)')
    fails += 0 if ok else 1
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
