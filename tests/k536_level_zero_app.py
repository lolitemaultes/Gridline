#!/usr/bin/env python3
"""Gridline - K-536: a value field that goes both ways shows no level at zero.

Some settings are stored as 0..1 and shown as -100..+100 % (Hex Synth's modulation amounts, DCO Synth's matrix and
Pitch, Pocket FX's Out, Twin String's Fine): their fields looked half full at "+0%". The draw log ("togglelog fit") lists each field that goes both ways and
stands at zero as "level at zero" with "ok" (no level) or "cut" (a level is drawn).

    python3 k536_level_zero_app.py <gridline-app> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys

TYPES = {'gl.hexsynth': 8, 'gl.dcosynth': 8, 'gl.pocketrack': 1, 'gl.twinstring': 1, 'gl.sawswarm': 4, 'gl.wavetable': 1}  # editor, its fewest such fields as it opens


def main(argv):
    app, out = argv[1], argv[2]
    shutil.rmtree(out, ignore_errors=True)
    fails = 0
    for ty, n in TYPES.items():
        d = os.path.join(out, ty)
        os.makedirs(os.path.join(d, 'home'))
        keys = os.path.join(d, 'keys.txt')
        with open(keys, 'w') as f:
            f.write('30 togglelog fit\n34 quit discard\n')
        env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_LANG='en',
                   GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, 'home'))
        r = subprocess.run([app, '--hidden', '--no-ui-sounds', '--no-update-check', '--size', '1600x1100', '--frames', '60',
                            '--plugin', ty, '--dev-input', keys], env=env, capture_output=True, text=True, timeout=300)
        seen = re.findall(r'  fit level at zero "([^"]*)" (ok|cut)$', r.stdout + r.stderr, re.M)
        bad = [name for name, how in seen if how == 'cut']
        ok = r.returncode == 0 and len(seen) >= n and not bad
        print(f'{"ok  " if ok else "FAIL"} {ty}: {len(seen)} fields at zero' + (f'; a level is drawn: {", ".join(bad)}' if bad else ''))
        fails += 0 if ok else 1
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
