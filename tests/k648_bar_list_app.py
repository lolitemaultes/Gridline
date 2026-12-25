#!/usr/bin/env python3
"""Gridline - the control bar's list (right-click an empty bit of the bar): every part's name is whole, clear of what
stands right of it, and its switch ends 8 px before the row's end. In all six languages and in the test language with texts a
third longer (a translation not written yet), with every part on "always" too (its word stands before the switch). Studio's
list; the Tracker's has no parts.

    python3 k648_bar_list_app.py <gridline-app> <song> <outdir>
"""
import json
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

LANGS = ('en', 'de', 'es', 'fr', 'ja', 'pt_BR', 'pseudo')
PARTS = ('menus', 'transport', 'capture', 'tempo', 'position', 'pattern', 'master', 'monitor', 'windows')
END_GAP = 8  # px


def run(job):
    app, song, out, lang = job
    layout = 'studio'
    d = os.path.join(out, lang)
    os.makedirs(os.path.join(d, 'cfg', 'gridline'))
    os.makedirs(os.path.join(d, 'home'))
    shutil.copy(song, os.path.join(d, 'song.gridline.json'))
    with open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w') as f:
        json.dump({'format': 'gridline-settings', 'values': {'ui.layoutChosen': True, 'ui.layout': layout, 'keys.profile': layout, 'ui.menuStyle': layout}}, f)
    script = '5 toasts clear\n6 closeplugins\n8 move 720 20\n10 toolbar list\n20 toolbar rows\n'
    script += ''.join(f'22 toolbar always {p}\n' for p in PARTS) + '30 toolbar rows\n34 quit discard\n'
    with open(os.path.join(d, 'keys.txt'), 'w') as f:
        f.write(script)
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_LANG=lang,
               GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
    r = subprocess.run([app, os.path.join(d, 'song.gridline.json'), '--hidden', '--no-ui-sounds', '--no-update-check', '--fixed-dt', '16', '--size',
                        '1440x900', '--dev-input', os.path.join(d, 'keys.txt')], env=env, capture_output=True, text=True, timeout=240)
    dumps = r.stdout.split('BARLIST open ')[1:]
    if r.returncode or len(dumps) != 2 or any(x[0] != '1' for x in dumps):
        return [f'the list did not open (exit {r.returncode})']
    bad = []
    for state, text in zip(('', ' (always)'), dumps):
        rows = re.findall(r'BARLIST fit (\S+) name (\S+) room (\S+) switch (\S+) row (\S+)', text)
        if len(rows) < len(PARTS):
            bad.append(f'only {len(rows)} rows reported{state}')
        for part, name, room, sw, end in rows:
            name, room, sw, end = float(name), float(room), float(sw), float(end)
            if name > room + 0.5:
                bad.append(f'{part}{state}: the name is {name - room:.0f} px too long for its place')
            if abs(end - sw - END_GAP) > 0.5:
                bad.append(f'{part}{state}: {end - sw:.0f} px from the switch to the row\'s end, not {END_GAP}')
    return bad


def main(argv):
    app, song, out = argv[1:4]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    jobs = [(app, song, out, lang) for lang in LANGS]
    fails = 0
    with ThreadPoolExecutor(2) as ex:
        for j, bad in zip(jobs, ex.map(run, jobs)):
            print(f'{"FAIL" if bad else "ok  "} {j[3]}' + ''.join('\n     ' + b for b in bad))
            fails += bool(bad)
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
