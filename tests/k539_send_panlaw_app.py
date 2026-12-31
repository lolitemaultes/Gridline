#!/usr/bin/env python3
"""Gridline - K-539 (sweep, 12-21): Mixer Send's pan graph: its "L" and "R" letters stand clear of the two gain curves.
They were drawn in the bottom corners, where the falling curves end, so each curve ran through a letter.

Takes a picture of the editor (Dark, 100% and 200%), finds the row where both curves run flat (the left curve's colour
in its left half, the right curve's in its right half) and, under each end of it, the letter in that side's colour: the
other side's curve must stay at least 2 design px away from the letter.

    python3 k539_send_panlaw_app.py <gridline-app> <outdir>
"""
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from k539_drawneq_labels_check import read_ppm  # noqa: E402


def orange(c):
    return c[0] > 120 and c[0] - c[2] > 60 and c[0] >= c[1]


def cyan(c):
    return c[2] > 110 and c[2] - c[0] > 50


def shoot(job):
    app, out, scale = job
    d = os.path.join(out, str(scale))
    os.makedirs(os.path.join(d, 'cfg', 'gridline'))
    os.makedirs(os.path.join(d, 'home'))
    with open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w') as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
    ppm = os.path.join(d, 'x.ppm')
    r = subprocess.run([app, '--hidden', '--no-ui-sounds', '--no-update-check', '--size', '1280x800', '--scale', str(scale), '--frames', '40',
                        '--plugin', 'gl.send', '--screenshot', ppm], env=env, capture_output=True, text=True, timeout=180)
    return r.returncode, r.stderr, ppm


def run_len(row, test):
    """(length, start) of the longest run of pixels passing `test`."""
    best, n = (0, 0), 0
    for x, c in enumerate(row):
        n = n + 1 if test(c) else 0
        if n > best[0]:
            best = (n, x - n + 1)
    return best


def check(ppm, scale):
    w, h, buf = read_ppm(ppm)
    top = None
    for y in range(h):
        line = buf[y * w * 3:(y + 1) * w * 3]
        row = [line[i:i + 3] for i in range(0, w * 3, 3)]
        a, b = run_len(row, orange), run_len(row, cyan)
        if a[0] > 70 * scale and b[0] > 70 * scale and 0 < b[1] - a[1] - a[0] < 40 * scale:
            top = (y, a[1], b[1] + b[0])
    if not top:
        return False, 'the flat part of the two curves was not found'
    y0, xl, xr = top
    px = lambda x, y: buf[(y * w + x) * 3:(y * w + x) * 3 + 3]  # noqa: E731
    say, good = [], True
    for name, span, own, other in (('L', range(xl, xl + 14 * scale), orange, cyan), ('R', range(xr - 14 * scale, xr), cyan, orange)):
        rows = range(y0 + 3 * scale, y0 + 74 * scale)
        ink = [(x, y) for y in rows for x in span if own(px(x, y))]
        if len(ink) < 6 * scale:
            return False, f'the letter {name} was not found ({len(ink)} px)'
        m = 2 * scale
        bx = (min(p[0] for p in ink) - m, min(p[1] for p in ink) - m, max(p[0] for p in ink) + m, max(p[1] for p in ink) + m)
        hit = sum(1 for y in range(bx[1], bx[3] + 1) for x in range(bx[0], bx[2] + 1) if other(px(x, y)))
        say.append(f'{name}: {len(ink)} px of ink, {hit} px of the other curve within 2 px')
        good = good and hit == 0
    return good, '; '.join(say)


def main(argv):
    app, out = argv[1], argv[2]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    fails = 0
    with ThreadPoolExecutor(2) as ex:
        for scale, (rc, err, ppm) in zip((1, 2), ex.map(shoot, [(app, out, 1), (app, out, 2)])):
            good, why = check(ppm, scale) if rc == 0 and os.path.exists(ppm) else (False, f'gridline-app failed ({rc}): {err[-400:]}')
            print(f'{"ok  " if good else "FAIL"} Mixer Send at {scale * 100}%: {why}')
            fails += 0 if good else 1
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
