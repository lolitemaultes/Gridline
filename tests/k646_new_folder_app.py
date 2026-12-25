#!/usr/bin/env python3
"""Gridline - K-646: the Open and Save windows make folders. In the real app (hidden, own config and home):
  * the New folder button opens a small window with a name ready to type over; Enter makes the folder and shows it;
  * a name that is taken, or that no folder can have, says so, makes nothing and keeps the small window open;
  * Escape closes the small window only, the next one the Open window;
  * the Save window works the same way.

    python3 k646_new_folder_app.py <gridline-app> <song.gridline.json> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys

app, demo, out = sys.argv[1:4]
shutil.rmtree(out, ignore_errors=True)
bad = 0


def check(ok, what, more=''):
    global bad
    bad += not ok
    print(('ok - ' if ok else 'FAIL: ') + what + ('' if ok else '\n' + str(more)))


def run(tag, script, start=None):
    d = os.path.join(out, tag)
    home = os.path.join(d, 'home')
    os.makedirs(os.path.join(d, 'cfg'))
    os.makedirs(os.path.join(home, 'Songs', 'Taken'))
    inp = os.path.join(d, 'in.txt')
    songs = os.path.join(home, 'Songs')
    open(inp, 'w', encoding='utf-8').write(script.replace('$S', songs) + '\n300 quit discard\n')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'),
               HOME=home, USERPROFILE=home, XDG_CACHE_HOME=os.path.join(d, 'cache'))
    r = subprocess.run([app, *([demo] if start else []), '--hidden', '--no-ui-sounds', '--no-update-check', '--size', '1280x800', '--dev-input', inp],
                       env=env, capture_output=True, text=True, timeout=240)
    open(os.path.join(d, 'log'), 'w').write(r.stdout + '\n----\n' + r.stderr)
    if r.returncode:
        sys.exit(f'FAIL ({tag}): exit {r.returncode}\n{r.stderr[-2000:]}')
    reps = []
    for part in re.findall(r'(?s)filedialog frame .*?filedialog end', r.stdout):
        m = re.search(r'  newfolder (\S+) (\S+) shown (\d) error "(.*?)"', part)
        reps.append(dict(shown=' shown 1' in part.split('\n')[0], dir=re.search(r'  dir (.*)', part)[1], at=(m[1], m[2]) if m else None,
                         pop=bool(m) and m[3] == '1', error=m[4] if m else None))
    return songs, reps


OPEN = '2 loadhold off\n3 filedialog open "$S"\n8 waitfor "filedialog:$S" 60\n'
songs, r = run('where', OPEN + '12 filedialog state')
check(r and r[0]['at'] and float(r[0]['at'][0]) > 0, 'the Open window has a New folder button', r)
if bad:
    print(f'{bad} failed')
    sys.exit(1)
x, y = r[0]['at']
PRESS = OPEN + f'12 move {x} {y}\n14 down 0\n15 up 0\n'

songs, r = run('make', PRESS + '20 filedialog state\n22 text Night takes\n26 key enter\n36 filedialog state')
check(r[0]['pop'] and r[0]['shown'], 'the button opens the small window', r[0])
check(os.path.isdir(os.path.join(songs, 'Night takes')), 'Enter makes the folder with the typed name', os.listdir(songs))
check(r[1]['dir'] == os.path.join(songs, 'Night takes') and not r[1]['pop'] and r[1]['shown'], 'and the window shows it', r[1])

songs, r = run('plain', PRESS + '22 key enter\n34 filedialog state')
check(os.path.isdir(os.path.join(songs, 'New folder')), 'the name offered can be taken as it is', os.listdir(songs))

songs, r = run('taken', PRESS + '20 text Taken\n24 key enter\n30 filedialog state\n32 text a/b\n36 key enter\n42 filedialog state')
check(r[0]['pop'] and r[0]['error'] and r[0]['dir'] == songs, 'a taken name says so', r[0])
check(r[1]['pop'] and r[1]['error'], 'a name with a slash says so', r[1])
check(sorted(os.listdir(songs)) == ['Taken'] and not os.listdir(os.path.join(songs, 'Taken')), 'and nothing was made', os.listdir(songs))

songs, r = run('escape', PRESS + '20 key escape\n26 filedialog state\n28 key escape\n34 filedialog state')
check(r[0]['shown'] and not r[0]['pop'], 'Escape closes only the small window', r[0])
check(not r[1]['shown'], 'the next one closes the Open window', r[1])
check(sorted(os.listdir(songs)) == ['Taken'], 'and nothing was made', os.listdir(songs))

songs, r = run('save', PRESS.replace('filedialog open', 'filedialog saveas') + '22 text Album\n26 key enter\n36 filedialog state', start=True)
check(r[0]['dir'] == os.path.join(songs, 'Album') and r[0]['shown'], 'saving can go into a new folder', r[0])

print(f'{bad} failed')
sys.exit(bad != 0)
