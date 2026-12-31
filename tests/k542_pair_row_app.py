#!/usr/bin/env python3
"""Gridline - K-542 (sweep, 12-21): named On/Off switches side by side in one row are drawn one way, all with the full
[Off | On] pair or all with the compact one, and a switch with room in its row is never a worded face (it reads as the
push button beside it). After the pair's words grew by 2 px (b15), Hit Repeater's "Bypass" fell back to a worded face
next to the "Clear loops" button, and Loudness drew a compact pair ("Instant recovery") beside a full one ("Low
latency"). Transient Split's "Stereo link" and "Look-ahead" were both compact and stay as a guard.

Reads the toggle draw-log ("  fit <who> <label> ok|cut [tight|word]") in English, at 1440x900 and 1920x1200.

    python3 k542_pair_row_app.py <gridline-app> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

# Switches that must stay pairs: their names fit whole beside one. The worded-face rule (made for names with no room, as
# Twin String's "Neg") had taken them too, so they looked like the push buttons beside them.
PAIRS = [('gl.alloy', ['Alt decay']), ('gl.dcosynth', ['Arp']), ('gl.delay', ['Tempo sync', 'Keep pitch']), ('gl.waveprogram', ['Drive A', 'Drive B', 'Ping-pong']),
         ('gl.gms', ['Retrigger'])]
ROWS = [('gl.hitloop', ['Bypass']), ('gl.emphasis', ['Instant recovery', 'Low latency']), ('gl.transplit', ['Stereo link', 'Look-ahead'])]


def run(job):
    app, out, ty, size = job
    d = os.path.join(out, f'{ty}_{size}')
    os.makedirs(os.path.join(d, 'cfg', 'gridline'))
    os.makedirs(os.path.join(d, 'home'))
    with open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w') as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    with open(os.path.join(d, 'keys.txt'), 'w') as f:
        f.write('30 togglelog fit\n34 quit discard\n')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_LANG='en',
               GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
    r = subprocess.run([app, '--hidden', '--no-ui-sounds', '--no-update-check', '--size', size, '--frames', '60', '--plugin', ty,
                        '--dev-input', os.path.join(d, 'keys.txt')], env=env, capture_output=True, text=True, timeout=180)
    return r.returncode, r.stdout + r.stderr


def main(argv):
    app, out = argv[1], argv[2]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    jobs = [(app, out, ty, size) for ty, _ in ROWS for size in ('1440x900', '1920x1200')] + [(app, out, ty, '1440x900') for ty, _ in PAIRS]
    want, row = dict(ROWS + PAIRS), dict(ROWS)
    fails = 0
    with ThreadPoolExecutor(3) as ex:
        for (_, _, ty, size), (rc, text) in zip(jobs, ex.map(run, jobs)):
            form = {n: (f, k or 'full') for n, f, k in re.findall(r'  fit dusk::onOff "([^"]*)" (ok|cut)(?: (tight|word))?', text)}
            missing = [n for n in want[ty] if n not in form]
            if rc != 0 or missing:
                print(f'FAIL {ty} {size}: gridline-app failed ({rc}) or no draw-log line for {missing}')
                fails += 1
                continue
            got = {n: form[n] for n in want[ty]}
            ok = all(f == 'ok' and k != 'word' for f, k in got.values()) and (ty not in row or len({k for _, k in got.values()}) == 1)
            print(f'{"ok  " if ok else "FAIL"} {ty} {size}: ' + ', '.join(f'{n}: {f} {k}' for n, (f, k) in got.items()))
            fails += 0 if ok else 1
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
