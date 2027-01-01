#!/usr/bin/env python3
"""Gridline - K-542 (sweep, 12-22): one look per card and per choice.
  pairs:   the Off/On pairs of one card have one width (all fitted, or all compact);
  engine:  the engine switch of the editors that draw their own is the joined control of the header's switches;
  choices: Chorus's voice count and Phaser's ranges and shape are joined controls too, not separate boxes.

Reads the toggle draw-log ("  pair <name> card x0 y0 x1 y1 tight|full", "[<who>:<faces>[ old]]").

    python3 k542_one_look_app.py <gridline-app> <outdir>
"""
import collections
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

PAIRS = ['gl.analyzer', 'gl.dcosynth', 'gl.edison', 'gl.emphasis', 'gl.octafilter', 'gl.slicer', 'gl.waveprogram']
ENGINE = ['gl.autopan', 'gl.chorus', 'gl.flanger', 'gl.freqshift', 'gl.lowlift', 'gl.phaser', 'gl.stereomatrix']
SWITCHES = {}  # (more than one switch)
SEGMENTS = {'gl.chorus': 6, 'gl.phaser': 6}  # segments drawn by dusk::segSwitch


def run(job):
    app, out, ty = job
    d = os.path.join(out, ty)
    os.makedirs(os.path.join(d, 'cfg', 'gridline'))
    os.makedirs(os.path.join(d, 'home'))
    with open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w') as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    with open(os.path.join(d, 'keys.txt'), 'w') as f:
        f.write('30 togglelog x\n34 quit discard\n')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_LANG='en',
               GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
    r = subprocess.run([app, '--hidden', '--no-ui-sounds', '--no-update-check', '--size', '1440x900', '--frames', '50', '--plugin', ty,
                        '--dev-input', os.path.join(d, 'keys.txt')], env=env, capture_output=True, text=True, timeout=180)
    text, bad = r.stdout + r.stderr, []
    if r.returncode != 0:
        bad.append(f'gridline-app failed ({r.returncode})')
    if 'togglelog x:' not in text:
        bad.append('no draw-log')
    if ty in PAIRS:
        cards = collections.defaultdict(list)
        for name, card, fit in re.findall(r'  pair "([^"]*)" card (\S+ \S+ \S+ \S+) (tight|full)', text):
            cards[card].append((name, fit))
        if not any(len(v) > 1 for v in cards.values()):
            bad.append('no card with two pairs in the draw-log')
        for v in cards.values():
            if len({fit for _, fit in v}) > 1:
                bad.append('one card, two pair widths: ' + ', '.join(f'{n} {fit}' for n, fit in v))
    faces = {who: (int(n), bool(old)) for who, n, old in re.findall(r'\[(\S+?):(\d+)( old)?\]', text)}
    if ty in ENGINE and faces.get('modEngineSwitch') != (2 * SWITCHES.get(ty, 1), False):
        bad.append('the engine switch is not one joined control')
    if ty in SEGMENTS and faces.get('dusk::segSwitch', (0, False))[0] < SEGMENTS[ty]:
        bad.append('a choice is drawn as separate boxes')
    return bad


def main(argv):
    app, out = argv[1], argv[2]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    types, fails = sorted(PAIRS + ENGINE), 0
    with ThreadPoolExecutor(3) as ex:
        for ty, bad in zip(types, ex.map(run, [(app, out, ty) for ty in types])):
            print(f'{"FAIL" if bad else "ok  "} {ty}' + (': ' + '; '.join(bad) if bad else ''))
            fails += 1 if bad else 0
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
