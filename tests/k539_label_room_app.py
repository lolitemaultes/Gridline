#!/usr/bin/env python3
"""Gridline - K-539 (sweep, 12-22): text drawn into a graph or a strip has room of its own.
  Alloy, Halftone: the envelope's word "Sustain" is clear of the curve and of its point;
  Folio, Multisampler: the names on the key strip (C-1 to C9) are whole and on a plain base, no key line runs through them;
  Stereo Spread: the graph's "M" keeps a gap under the Enabled switch;
  Utility: the output level's title keeps a gap over the meters' field, the two meters stand in the field's middle.

Reads the toggle draw-log ("  box <who> <label> x0 y0 x1 y1", "  fit env::sustain ...") and, for the key names, the pixels.

    python3 k539_label_room_app.py <gridline-app> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

TYPES = ['gl.alloy', 'gl.harmor', 'gl.waveprogram', 'gl.multisampler', 'gl.spread', 'gl.utility']


def ppm(path):
    data = open(path, 'rb').read()
    m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', data)
    return int(m[1]), int(m[2]), data[m.end():]


def run(job):
    app, out, ty, scale, light = job
    d = os.path.join(out, f'{ty}_{scale}{"_light" if light else ""}')
    os.makedirs(os.path.join(d, 'cfg', 'gridline'))
    os.makedirs(os.path.join(d, 'home'))
    with open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w') as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    with open(os.path.join(d, 'keys.txt'), 'w') as f:
        f.write('30 togglelog box\n')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_LANG='en',
               GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
    size = '1500x1100' if ty == 'gl.multisampler' else '1440x900'  # (a lower window draws this editor smaller than the log says)
    r = subprocess.run([app, '--hidden', '--no-ui-sounds', '--no-update-check', '--size', size, '--scale', str(scale), '--frames', '40', '--plugin', ty]
                       + (['--light'] if light else []) + ['--dev-input', os.path.join(d, 'keys.txt'), '--screenshot', os.path.join(d, 'x.ppm')],
                       env=env, capture_output=True, text=True, timeout=180)
    text = r.stdout + r.stderr
    boxes = {(w, n): tuple(map(float, b)) for w, n, *b in re.findall(r'  box (\S+) "([^"]*)" (\S+) (\S+) (\S+) (\S+)', text)}
    bad, seen = [], 0
    if r.returncode != 0:
        bad.append(f'gridline-app failed ({r.returncode})')
    if ty in ('gl.alloy', 'gl.harmor'):
        fits = re.findall(r'  fit env::sustain "[^"]*" (ok|cut)', text)
        seen = len(fits)
        if 'cut' in fits:
            bad.append('"Sustain" touches the curve or its point')
    elif ty == 'gl.spread':
        m, s = boxes.get(('spread::graph', 'M')), boxes.get(('spread::switch', 'Enabled'))
        if m and s:
            seen = 1
            if m[1] - s[3] < 5:
                bad.append(f'the graph\'s M is {m[1] - s[3]:.1f} px under the Enabled switch')
    elif ty == 'gl.utility':
        t, w, m = (boxes.get(('utility::level', k)) for k in ('title', 'well', 'meters'))
        if t and w and m:
            seen = 1
            if w[1] - t[3] < 5:
                bad.append(f'the title is {w[1] - t[3]:.1f} px over the meters\' field')
            off = (m[0] + m[2] - w[0] - w[2]) / 2
            if abs(off) > 1:
                bad.append(f'the meters stand {off:+.1f} px from the field\'s middle')
    else:
        iw, ih, px = ppm(os.path.join(d, 'x.ppm'))
        keys = {n: b for (w, n), b in boxes.items() if w in ('folio::key', 'multisampler::key')}
        seen = len(keys)
        if seen != 11:
            bad.append(f'{seen} of the 11 names C-1 to C9')
        for n, box in keys.items():
            x0, y0, x1, y1 = (v * scale for v in box)  # (the log is in the window's units, the picture in its pixels)
            # the base's edge, a px inside it: one colour all along (a key line or a neighbour's face shows as another)
            xs, ys = range(round(x0) + 1, round(x1) - 1), (round(y0) + 1, round(y1) - 2)
            ring = [px[(y * iw + x) * 3:(y * iw + x) * 3 + 3] for y in ys for x in xs]
            spread = max(max(c[i] for c in ring) - min(c[i] for c in ring) for i in range(3))
            if spread > 10:
                bad.append(f'{n}: key lines through the name (colours {spread} apart)')
    if not seen:
        bad.append('nothing in the draw-log')
    return bad, seen


def main(argv):
    app, out = argv[1], argv[2]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    jobs = [(app, out, ty, s, light) for ty in TYPES for s in (1, 2) for light in ((False, True) if ty in ('gl.waveprogram', 'gl.multisampler') else (False,))]
    fails = 0
    with ThreadPoolExecutor(3) as ex:
        for (_, _, ty, s, light), (bad, seen) in zip(jobs, ex.map(run, jobs)):
            print(f'{"FAIL" if bad else "ok  "} {ty} {s * 100} %{" light" if light else ""}: ' + ('; '.join(bad) if bad else f'{seen} checked'))
            fails += 1 if bad else 0
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
