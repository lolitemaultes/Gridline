#!/usr/bin/env python3
"""Gridline - K-542 (coordinator 12-18, batch 5 review): Envelope mod's chosen output (Outputs A-H) is the whole cell on
the shared chosen face. A face round the letter only (a 30 x 22 patch in a 160 px cell) read as a stray tag.

In a 200 % frame, compares the chosen cell (A) with an unchosen one (B) at the same spot near their far (right) end, in
Dark and Light: the chosen face must show there.

    python3 k542_envctl_chosen_app.py <gridline-app> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys

MIN_DELTA = 8   # largest channel difference: the chosen face is a tint (a hue shift in Light, a lift in Dark)


def read_ppm(path):
    with open(path, 'rb') as f:
        data = f.read()
    m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+(\d+)\s', data)
    return int(m.group(1)), int(m.group(2)), data[m.end():]


def px(img, x, y):
    w, _, raw = img
    i = (y * w + x) * 3
    return raw[i], raw[i + 1], raw[i + 2]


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
        cmd = [app, '--hidden', '--no-ui-sounds', '--no-update-check', '--plugin', 'gl.envctl', '--size', '1920x1200', '--scale', '2',
               '--frames', '30', '--screenshot', ppm] + (['--light'] if theme == 'light' else [])
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=180)
        rect, geo = None, {}
        for line in r.stderr.splitlines():
            m = re.match(r'editorrect (\S+) (\S+) (\S+) (\S+)', line)
            if m:
                rect, geo = [float(v) for v in m.groups()], {}
            m = re.match(r'editorgeo (\S+) (.+) (\S+) (\S+) (\S+) (\S+)$', line)
            if m:
                geo[(m.group(1), m.group(2))] = [float(v) for v in m.groups()[2:]]
        canvas, a, b = geo.get(('canvas', 'canvas')), geo.get(('cell', 'output A')), geo.get(('cell', 'output B'))
        if r.returncode != 0 or not os.path.exists(ppm) or not rect or not canvas or not a or not b:
            print(f'FAIL {theme}: gridline-app failed ({r.returncode}) or no geometry trace')
            return 1
        img = read_ppm(ppm)
        win = img[0] / 1920.0
        k = (rect[2] - rect[0]) / (canvas[2] - canvas[0])
        sx = lambda v: int(round((rect[0] + v * k) * win))
        sy = lambda v: int(round((rect[1] + v * k) * win))
        # near the far end, 4 px inside the top edge (clear of the trace, which runs through the middle)
        fa = lambda c: px(img, sx(c[0] + (c[2] - c[0]) * 0.8), sy(c[1] + 4))
        dd = max(abs(p - q) for p, q in zip(fa(a), fa(b)))
        ok = dd >= MIN_DELTA
        print(f'{"ok  " if ok else "FAIL"} {theme}: chosen A vs B at 80 % across: {fa(a)} vs {fa(b)}, difference {dd} (min {MIN_DELTA})')
        fails += 0 if ok else 1
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
