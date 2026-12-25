#!/usr/bin/env python3
"""Gridline - K-576: a named [Off | On] switch in an editor's strip reads with its own pair: its word ends 8 px before the
pair and starts at least 20 px after the control before it, in all six languages; the switches of the Tuner's and the
Transient Shaper's cards are at the standard height (24 px). Read from the toggle draw-log ("  box onoff-name / onoff-pair /
track <x0> <y0> <x1> <y1>").

    python3 k576_strip_switch_app.py <gridline-app> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

# type -> (strip switches, card switches)
WANT = {'gl.analyzer': (1, 0), 'gl.lowlift': (2, 0), 'gl.autopan': (1, 0), 'gl.tuner': (0, 2), 'gl.transient': (0, 1)}
LANGS = ('en', 'de', 'fr', 'es', 'ja', 'pt_BR')
GAP, BEFORE, TALL = 8.0, 20.0, 24.0


def run(job):
    app, out, ty, lang = job
    d = os.path.join(out, f'{ty}-{lang}')
    os.makedirs(os.path.join(d, 'cfg', 'gridline'))
    os.makedirs(os.path.join(d, 'home'))
    with open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w') as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    with open(os.path.join(d, 'keys.txt'), 'w') as f:
        f.write('30 togglelog x\n34 quit discard\n')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_LANG=lang,
               GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
    r = subprocess.run([app, '--hidden', '--no-ui-sounds', '--no-update-check', '--size', '1440x900', '--frames', '50', '--plugin', ty,
                        '--dev-input', os.path.join(d, 'keys.txt')], env=env, capture_output=True, text=True, timeout=300)
    if r.returncode != 0:
        return [f'gridline-app failed ({r.returncode})']
    boxes = [(w, l, *map(float, (a, b, c, e))) for w, l, a, b, c, e in
             re.findall(r'^  box (onoff-name|onoff-pair|track) "([^"]*)" (\S+) (\S+) (\S+) (\S+)$', r.stdout, re.M)]
    names = [b for b in boxes if b[0] == 'onoff-name']
    solid = [b for b in boxes if b[0] != 'onoff-name']
    top = min((b[3] for b in solid), default=0) + 8  # the strip is the first row of controls
    bad, strip, card = [], 0, 0
    for _, label, x0, y0, x1, y1 in names:
        pair = next(b for b in solid if b[0] == 'onoff-pair' and b[1] == label and abs(b[3] - y0) < 1)
        if WANT[ty][0] and y0 <= top:
            strip += 1
            if abs(pair[2] - x1 - GAP) > 1:
                bad.append(f'"{label}" ends {pair[2] - x1:.1f} px before its pair, not {GAP:.0f}')
            left = [b[4] for b in solid if b[4] <= x0 + 1 and b[3] < y1 and b[5] > y0]
            if not left:
                bad.append(f'"{label}": no control before it found')
            elif x0 - max(left) < BEFORE - 0.5:
                bad.append(f'"{label}" starts {x0 - max(left):.1f} px after the control before it, under {BEFORE:.0f}')
        elif WANT[ty][1]:
            card += 1
            if abs(pair[5] - pair[3] - TALL) > 0.6:
                bad.append(f'"{label}": its pair is {pair[5] - pair[3]:.1f} px high, not {TALL:.0f}')
    if (strip, card) != WANT[ty]:
        bad.append(f'{strip} named switches in the strip and {card} in the cards, not {WANT[ty]}')
    return bad


def main(argv):
    app, out = argv[1:3]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    jobs = [(app, out, ty, la) for ty in WANT for la in LANGS]
    fails = 0
    with ThreadPoolExecutor(4) as ex:
        for (_, _, ty, la), bad in zip(jobs, ex.map(run, jobs)):
            print(f'{"FAIL" if bad else "ok  "} {ty} {la}' + (': ' + '; '.join(bad) if bad else ''))
            fails += 1 if bad else 0
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
