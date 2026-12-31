#!/usr/bin/env python3
"""Gridline - K-576: an editor draws a setting's switch once. Every built-in plugin's editor is opened on the page it
starts with, and the toggle draw-log is read for a switch or choice of one parameter drawn in two places ("  twice
<name> <place> | <place>"). LEFT names the editors another track is converting: an editor on it that is clean fails too
(take it off), so the list only shrinks.

    python3 k576_one_switch_app.py <gridline-app> <gridline> <outdir> [type ...]
"""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

LEFT = {'gl.gate'}


def types(cli):
    r = subprocess.run([cli, 'plugin-params'], capture_output=True, text=True, timeout=120)
    return sorted(set(re.findall(r'"type"\s*:\s*"(gl\.[A-Za-z0-9_]+)"', r.stdout)))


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
                        '--dev-input', os.path.join(d, 'keys.txt')], env=env, capture_output=True, text=True, timeout=300)
    twice = re.findall(r'^  twice "([^"]*)"', r.stdout, re.M)
    if r.returncode != 0:
        return f'gridline-app failed ({r.returncode})'
    if 'togglelog x:' not in r.stdout:
        return 'no draw-log'
    if ty in LEFT:
        return '' if twice else 'draws every switch once now: take it off LEFT'
    return 'drawn twice: ' + ', '.join(twice) if twice else ''


def main(argv):
    app, cli, out = argv[1:4]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    every = types(cli)
    todo, fails = argv[4:] or every, 0
    if len(every) < 100 or not LEFT <= set(every):
        print(f'FAIL the plugin list ({len(every)} plugins)')
        fails += 1
    with ThreadPoolExecutor(4) as ex:
        for ty, bad in zip(todo, ex.map(run, [(app, out, ty) for ty in todo])):
            if bad or argv[4:]:
                print(f'{"FAIL" if bad else "ok  "} {ty}' + (': ' + bad if bad else ''))
            fails += 1 if bad else 0
    print(f'{len(todo)} editors, {fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
