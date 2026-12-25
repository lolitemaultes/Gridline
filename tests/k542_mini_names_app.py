#!/usr/bin/env python3
"""Gridline - K-542 (batch 6): every Suite Mini option switch shows its name beside its [Off | On] pair. A toggle with
no short label drew the pair unnamed (Latch's Flip read as a bare Off | On beside "Sidechain").

For each Suite Mini editor, the toggle draw-log ("togglelog fit") lists a fit line for every named On/Off control and
counts the pairs' faces (two per pair): the named pairs must be all the pairs, each name whole (Flip's one-column
cell squeezed its name to a few pixels: "Flip" cut).

    python3 k542_mini_names_app.py <gridline-app> <source dir> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys


def mini_types(src):
    with open(os.path.join(src, 'src', 'packs', 'mini', 'mini_info.cpp')) as f:
        return sorted(set(re.findall(r'"(gl\.mini[a-z0-9_]+)"', f.read())))


def main(argv):
    app, src, out = argv[1], argv[2], argv[3]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    types = mini_types(src)
    if len(types) < 30:
        print(f'FAIL: only {len(types)} Suite Mini types found')
        return 1
    fails = checked = 0
    for ty in types:
        d = os.path.join(out, ty)
        os.makedirs(os.path.join(d, 'cfg', 'gridline'))
        os.makedirs(os.path.join(d, 'home'))
        keys = os.path.join(d, 'keys.txt')
        with open(keys, 'w') as f:
            f.write('30 togglelog fit\n34 quit discard\n')
        env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1',
                   GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
        r = subprocess.run([app, '--hidden', '--no-ui-sounds', '--no-update-check', '--size', '1440x900', '--frames', '60',
                            '--plugin', ty, '--dev-input', keys], env=env, capture_output=True, text=True, timeout=300)
        text = r.stdout + r.stderr
        m = re.search(r'togglelog fit: [^\n]*', text)
        if r.returncode != 0 or not m:
            print(f'FAIL {ty}: gridline-app failed ({r.returncode}) or no togglelog line')
            fails += 1
            continue
        fm = re.search(r'\[dusk::onOff:(\d+)\]', m.group(0))
        faces = int(fm.group(1)) if fm else 0
        fits = re.findall(r'  fit dusk::onOff "([^"]*)" (ok|cut)', text)
        named = [n for n, _ in fits]
        cut = [n for n, f in fits if f == 'cut']
        if faces == 0:
            continue
        checked += 1
        ok = len(named) * 2 == faces and not cut
        print(f'{"ok  " if ok else "FAIL"} {ty}: {faces // 2} On/Off pairs, {len(named)} named ({", ".join(named)})'
              + (f'; cut: {", ".join(cut)}' if cut else ''))
        fails += 0 if ok else 1
    print(f'{checked} editors with On/Off pairs, {fails} failed')
    return 1 if fails or checked == 0 else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
