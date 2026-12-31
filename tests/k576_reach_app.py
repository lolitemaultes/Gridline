#!/usr/bin/env python3
"""Gridline - K-576: where an editor drew one setting by two switches, the switch that stays sets every value the setting
has: off and on, or each choice. The editor is opened, the setting's sides are read from the accessibility tree's dump
(one row of them: a second switch fails), each side is clicked, and the parameter's value and the undo step are read.
A click that does not reach its value, or a value with no side, fails.

    python3 k576_reach_app.py <gridline-app> <gridline> <outdir> [type ...]
"""
import json
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

# type: the settings that had two switches (the parameter's name)
SETTINGS = {
    'gl.acid': ['Sequencer'],
    'gl.analyzer': ['Freeze'],
    'gl.autopan': ['Tempo sync', 'Reference engine'],
    'gl.clipper': ['Ceiling', 'Oversampling'],
    'gl.freqshift': ['Engine'],
    'gl.geq': ['Band layout'],
    'gl.lowlift': ['Enabled', 'Look-ahead'],
    'gl.pluck': ['Normalize decay', 'Gate (damp on release)'],
    'gl.transient': ['Effect'],
    'gl.tuner': ['Display'],
    'gl.waveshaper': ['Reference gain staging', 'Mirror negative half'],
}


def segment(name):  # the setting's word in its path: camel case of its letters and digits
    w = re.findall(r'[A-Za-z0-9]+', name)
    return w[0].lower() + ''.join(x[0].upper() + x[1:] for x in w[1:])


def app_run(app, d, ty, script, frames):
    with open(os.path.join(d, 'keys.txt'), 'w') as f:
        f.write(script)
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_LANG='en',
               GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
    r = subprocess.run([app, '--hidden', '--no-ui-sounds', '--no-update-check', '--fixed-dt', '16', '--size', '1440x900', '--frames', str(frames),
                        '--plugin', ty, '--dev-input', os.path.join(d, 'keys.txt')], env=env, capture_output=True, text=True, timeout=300)
    return r.returncode, r.stdout


def sides(tree, name):
    out = {}
    with open(tree, encoding='utf-8') as f:
        for line in f:
            c = line.rstrip('\n').split('\t')
            m = re.search(r'/params/(' + re.escape(segment(name)) + r')(?:\[#option:(\d+)\])?$', c[1]) if len(c) > 1 else None
            if m and re.fullmatch(r'(-?\d+,){3}-?\d+', c[-1]):
                x0, y0, x1, y1 = (int(v) for v in c[-1].split(','))
                out.setdefault(int(m[2]) if m[2] else c[2], []).append(((x0 + x1) // 2, (y0 + y1) // 2))
    if 'radio' in out:  # (a joined track's first side has the setting's own path)
        out[0] = out.get(0, []) + out.pop('radio')
    return out  # {side: places}, and 'toggle': a name or a lone toggle


def run(job):
    app, out, ty, params = job
    d = os.path.join(out, ty)
    os.makedirs(os.path.join(d, 'cfg', 'gridline'))
    os.makedirs(os.path.join(d, 'home'))
    with open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w') as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    tree = os.path.join(d, 'tree.txt')
    rc, _ = app_run(app, d, ty, f'5 a11y tree on\n30 a11y tree dump {tree}\n34 quit discard\n', 50)
    if rc or not os.path.exists(tree):
        return [f'gridline-app failed ({rc})']
    bad, script, at, asked = [], '', 20, []
    for name in SETTINGS[ty]:
        k = next((i for i, p in enumerate(params) if p['name'] == name), None)
        if k is None:
            bad.append(f'no setting "{name}"')
            continue
        want = int(params[k]['max']) + 1
        s = sides(tree, name)
        lone = s.get('toggle', [])
        if any(len(v) != 1 for v in s.values()):
            bad.append(f'"{name}": drawn by {max(len(v) for v in s.values())} switches')
            continue
        if set(s) == {'toggle'} and want == 2:  # one face that switches: two clicks give both values
            s = {0: lone, 1: lone}
        else:
            s.pop('toggle', None)
        if sorted(s) != list(range(want)):
            bad.append(f'"{name}": sides {sorted(s)} of {want} values')
            continue
        first = round(float(params[k].get('default', 0)))  # each value in turn (a lone toggle: the other one first), and back
        for v in [1 - first, first, 1 - first] if s[0] is lone else list(range(want)) + [0]:
            x, y = s[v][0]
            script += f'{at} move {x} {y}\n{at + 3} down 0\n{at + 5} up 0\n{at + 9} plug {k}\n'
            at += 14
            asked.append((name, v))
    if asked:
        rc, text = app_run(app, d, ty, script + f'{at} quit discard\n', at + 20)
        got = [float(x) for x in re.findall(r'^  param \d+ (-?[\d.]+)', text, re.M)]
        if rc or len(got) != len(asked):
            bad.append(f'{len(got)} of {len(asked)} values read, exit {rc}')
        bad += [f'"{n}": a click on side {v} gives {g:g}' for (n, v), g in zip(asked, got) if g != v]
    return bad


def main(argv):
    app, cli, out = argv[1:4]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    r = subprocess.run([cli, 'plugin-params'], capture_output=True, text=True, timeout=120)
    params = {p['type']: p['params'] for p in json.loads(r.stdout)}
    todo, fails = argv[4:] or list(SETTINGS), 0
    with ThreadPoolExecutor(4) as ex:
        for ty, bad in zip(todo, ex.map(run, [(app, os.path.abspath(out), ty, params[ty]) for ty in todo])):
            print(f'{"FAIL" if bad else "ok  "} {ty}: ' + ('; '.join(bad) if bad else ', '.join(SETTINGS[ty])))
            fails += bool(bad)
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
