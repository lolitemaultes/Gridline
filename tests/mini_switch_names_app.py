#!/usr/bin/env python3
"""Gridline - K-598 (after the colours): the name of an On/Off switch in the Suite Mini belongs to its own pair.

The names stood at the left end of a wide cell: Trim's "Flip R" was 12 px after the first pair and 40 px before its own,
so one read "On Flip R". For every Suite Mini editor with a switch, in all six languages, from the editor's own layout
trace (design px): the name ends 7 to 12 px before its pair (8 before the chosen, bold word), every other control is at
least 20 px from the name and from the pair, no name is cut, nothing leaves the editor, and the row is centred.

    python3 mini_switch_names_app.py <gridline-app> <source dir> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

LANGS = ('en', 'de', 'es', 'fr', 'ja', 'pt_BR')
WIDTH, MARGIN = 440.0, 14.0


def trace(app, out, ty, lang):
    d = os.path.join(out, ty + '-' + lang)
    os.makedirs(os.path.join(d, 'cfg', 'gridline'))
    os.makedirs(os.path.join(d, 'home'))
    keys = os.path.join(d, 'keys.txt')
    with open(keys, 'w') as f:
        f.write('30 togglelog fit\n34 quit discard\n')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_LANG=lang, GRIDLINE_EDITOR_GEO='1',
               GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
    r = subprocess.run([app, '--hidden', '--no-ui-sounds', '--no-update-check', '--size', '1440x900', '--frames', '60',
                        '--plugin', ty, '--dev-input', keys], env=env, capture_output=True, text=True, timeout=300)
    text = r.stdout + r.stderr
    if r.returncode != 0 or 'togglelog fit:' not in text:
        return None
    last = text[:text.rfind('editorgeo canvas ')]  # the last whole frame
    last = last[last.rfind('editorgeo canvas '):]
    row = [(k, n, float(x0), float(x1)) for k, n, x0, x1 in
           re.findall(r'^editorgeo (option|swname|swpair) (.*?) (-?[\d.]+) -?[\d.]+ (-?[\d.]+) -?[\d.]+$', last, re.M)]
    return row, re.findall(r'  fit dusk::onOff "([^"]*)" cut', text)


def faults(row, cut):
    bad = [f'"{n}" is cut' for n in cut]
    for i, (kind, name, x0, x1) in enumerate(row):
        if kind != 'swname':
            continue
        if i + 1 >= len(row) or row[i + 1][0] != 'swpair':
            bad.append(f'"{name}" has no pair after it')
            continue
        gap = row[i + 1][2] - x1
        if not 7.0 <= gap <= 12.0:
            bad.append(f'"{name}" ends {gap:.0f} px before its own pair')
        if i > 0 and x0 - row[i - 1][3] < 19.9:
            bad.append(f'"{name}" starts {x0 - row[i - 1][3]:.0f} px after the control before it')
        if i + 2 < len(row) and row[i + 2][2] - row[i + 1][3] < 19.9:
            bad.append(f'the control after "{name}" is {row[i + 2][2] - row[i + 1][3]:.0f} px from its pair')
    left, right = row[0][2] - MARGIN, WIDTH - MARGIN - row[-1][3]
    if min(left, right) < -0.1:
        bad.append(f'the row leaves the editor ({left:.0f} and {right:.0f} px free)')
    if abs(left - right) > 1.5:
        bad.append(f'the row is not centred ({left:.0f} px free on the left, {right:.0f} on the right)')
    return bad


def main(argv):
    app, src, out = argv[1], argv[2], argv[3]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    with open(os.path.join(src, 'src', 'packs', 'mini', 'mini_info.cpp')) as f:
        types = sorted(set(re.findall(r'"(gl\.mini[a-z0-9_]+)"', f.read())))
    fails = checked = 0
    with ThreadPoolExecutor(2) as pool:
        english = list(pool.map(lambda t: (t, 'en', trace(app, out, t, 'en')), types))
        switches = [t for t, _, r in english if r and any(k == 'swname' for k, *_ in r[0])]
        jobs = [(t, l) for t in switches for l in LANGS[1:]]
        runs = [e for e in english if e[2] is None or e[0] in switches]
        runs += pool.map(lambda j: (j[0], j[1], trace(app, out, j[0], j[1])), jobs)
    for ty, lang, r in runs:
        if r is None or not any(k == 'swname' for k, *_ in r[0]):
            print(f'FAIL {ty} ({lang}): gridline-app failed, or its switches are not in the layout trace')
            fails += 1
            continue
        checked += 1
        bad = faults(*r)
        print(f'{"FAIL" if bad else "ok  "} {ty} ({lang})' + (': ' + '; '.join(bad) if bad else ''))
        fails += 1 if bad else 0
    print(f'{len(switches)} editors with switches, {checked} rows checked, {fails} failed')
    return 1 if fails or len(types) < 30 or len(switches) < 5 else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
