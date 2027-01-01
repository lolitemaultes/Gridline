#!/usr/bin/env python3
"""Gridline - K-645 and K-647, in the real app (hidden, own config and home).
K-645, the search field over the Playlist's clip sources:
  * typing keeps the rows whose name has the words, whatever the case and accents; Escape shows all again, so does the clear button;
  * the text stays when the tab changes, and a list without a match leads to the one that has it;
  * Enter picks the first match as the clip source; a selected row the search hides is no longer selected;
  * the field and the tabs stay where they are while the list scrolls.
K-647, the small buttons over the track headers: a lit one is the soft tint of its icon (it was a grey plate), its icon is
one shape without a line under it, and every icon's middle is its cell's middle.

    python3 k645_picker_search_app.py <gridline-app> <song.gridline.json> <outdir>
"""
import json
import os
import re
import shutil
import subprocess
import sys

app, demo, out = sys.argv[1:4]
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)
bad = 0


def check(ok, what, more=''):
    global bad
    bad += not ok
    print(('ok - ' if ok else 'FAIL: ') + what + ('' if ok else '\n' + str(more)))


song = json.load(open(demo, encoding='utf-8'))
want = ['Break Rolling', 'Intro Übergang', 'Bassline', 'Fill', 'Break Half']
base = song['patterns'][0]
used = max(p['id'] for p in song['patterns'])
song['patterns'] = song['patterns'][:1]
base['name'] = want[0]
free = max([used] + [o['id'] for k in song.values() if isinstance(k, list) for o in k if isinstance(o, dict) and isinstance(o.get('id'), int)]) + 1000
names = want[1:] + [f'Take {i}' for i in range(1, 41)]
for i, n in enumerate(names):
    p = {k: v for k, v in base.items() if k not in ('notes', 'automation', 'lanes')}
    p.update(id=free + i, name=n)
    song['patterns'].append(p)
known = {p['id']: p['name'] for p in song['patterns']}
song['playlist'] = [c for c in song.get('playlist', []) if c.get('pattern') in (None, base['id'], 0)]
path = os.path.join(out, 'song.gridline.json')
json.dump(song, open(path, 'w', encoding='utf-8'))

env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_PLUGIN_WINDOW_SIZE='1')


def run(tag, script, *more):
    d = os.path.join(out, tag)
    os.makedirs(os.path.join(d, 'cfg', 'gridline'))
    os.makedirs(os.path.join(d, 'home'))
    json.dump({'format': 'gridline-settings', 'values': {'ui.layoutChosen': True, 'ui.layout': 'studio', 'playlist.pickerAudition': False}},
              open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w'))
    inp = os.path.join(d, 'in.txt')
    open(inp, 'w', encoding='utf-8').write('4 toasts clear\n5 closeplugins\n6 layout close Channel rack\n' + script + '\n400 quit discard\n')
    r = subprocess.run([app, path, '--hidden', '--no-ui-sounds', '--no-update-check', '--size', '1440x900', '--dev-input', inp, *more],
                       env=dict(env, GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home')), capture_output=True, text=True, timeout=240)
    open(os.path.join(d, 'log'), 'w').write(r.stdout + '\n----\n' + r.stderr)
    if r.returncode:
        sys.exit(f'FAIL ({tag}): exit {r.returncode}\n{r.stderr[-2000:]}')
    reports = []
    for part in re.split(r'(?m)^(?=plgeom frame )', r.stdout):
        m = re.search(r'  find (\S+) (\S+) clear (\S+) text "(.*?)" else (\S+) (\S+) / (\S+) (\S+) / (\S+) (\S+) sel (\d+)', part)
        if not m:
            continue
        tabs = re.search(r'tabs (\S+) (\S+) (\S+) tabY (\S+)', part)
        rows = [(int(a), float(x), float(y)) for a, x, y in re.findall(r'(?m)^  row (\d+) x ([0-9.]+) y ([0-9.]+)', part)]
        src = re.search(r' current (\d+) undo', part)
        reports.append(dict(find=(float(m[1]), float(m[2])), clear=float(m[3]), text=m[4], tab=[(float(tabs[1 + k]), float(tabs[4])) for k in range(3)], other=[(float(m[5 + 2 * k]), float(m[6 + 2 * k])) for k in range(3)],
                            sel=int(m[11]), rows=[known.get(a, a) for a, _, _ in rows], at={known.get(a, a): (x, y) for a, x, y in rows},
                            pattern=known.get(int(src[1])) if src else None,
                            corner=[(float(x), float(y), on == 'on') for x, y, on in re.findall(r'(?m)^  corner \d ([0-9.]+) ([0-9.]+) (on|off)', part)]))
    return reports


def click(f, xy):
    return f'{f} move {xy[0]:.0f} {xy[1]:.0f}\n{f + 2} down 0\n{f + 3} up 0\n'


g = run('geom', '20 plgeom')[0]
check(g['rows'][:5] == want, 'nothing typed: every pattern', g['rows'])
F = g['find']
a = run('type', click(12, F) + '20 text "ROLL brea"\n24 plgeom\n26 key escape\n30 plgeom\n' + click(34, F) + '40 text uberg\n44 plgeom')
check(a[0]['rows'] == ['Break Rolling'], 'words in any order and case keep one row', a[0])
check(len(a[1]['rows']) == len(g['rows']) and a[1]['text'] == '', 'Escape shows every row again', a[1])
check(a[2]['rows'] == ['Intro Übergang'], 'typed without its dots, the name is still found', a[2])

b = run('pick', click(12, g['at']['Bassline']) + '18 plgeom\n' + click(20, F) + '26 text break\n30 plgeom\n32 key enter\n36 plgeom')
check(b[0]['sel'] == 1 and b[0]['pattern'] == 'Bassline', 'a click selects a row', b[0])
check(b[1]['rows'] == ['Break Rolling', 'Break Half'] and b[1]['sel'] == 0, 'a row the search hides is not selected any more', b[1])
check(b[2]['pattern'] == 'Break Rolling' and b[2]['sel'] == 1, 'Enter takes the first match', b[2])

c0 = run('clearat', click(12, F) + '18 text fill\n24 plgeom')[0]
c = run('clear', click(12, F) + '18 text fill\n' + click(26, (c0['clear'], F[1])) + '34 plgeom\n36 text half\n40 plgeom')
check(c0['clear'] > F[0] and c[0]['text'] == '' and len(c[0]['rows']) == len(g['rows']), 'the clear button empties the field', c[0])
check(c[1]['rows'] == ['Break Half'], 'and typing goes on in it', c[1])

e0 = run('elseat', click(12, F) + '18 text break\n' + click(22, g['tab'][1]) + '28 plgeom')[0]
check(e0['text'] == 'break' and not e0['rows'] and e0['other'][0][0] > 0, 'the text stays on another tab, which leads to the patterns', e0)
if e0['other'][0][0] > 0:
    e = run('else', click(12, F) + '18 text break\n' + click(22, g['tab'][1]) + click(28, e0['other'][0]) + '36 plgeom')[0]
    check(e['rows'] == ['Break Rolling', 'Break Half'], 'the button shows them', e)

s = run('scroll', f'12 move {F[0]:.0f} {F[1] + 200:.0f}\n14 wheel -6\n30 plgeom')[0]
moved = s['at'].get('Break Rolling')  # (None: scrolled out of sight)
check(s['find'] == F and s['rows'] and (moved is None or moved[1] < g['at']['Break Rolling'][1] - 20), 'the field stays while the list scrolls', (s['find'], F, moved, s['rows'][:3]))


def ppm(p):
    data = open(p, 'rb').read()
    m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', data)
    w, h = int(m[1]), int(m[2])
    return w, h, data[m.end():]


for theme in ('dark', 'light'):
    shot = os.path.join(out, theme + '.ppm')
    r = run(theme, '10 move 900 850\n20 plgeom', '--frames', '40', '--screenshot', shot, '--scale', '2', *(['--light'] if theme == 'light' else []))[0]
    w, h, px = ppm(shot)
    k = w / 1440 if w > 1440 else 1.0

    def at(x, y):
        i = 3 * (y * w + x)
        return px[i], px[i + 1], px[i + 2]
    for n, (cx, cy, on) in enumerate(r['corner']):
        if not cx:
            continue
        check(cx == round(cx) and cy == round(cy), f'{theme}: button {n} stands on whole pixels', (cx, cy))
        x0, x1, y0, y1 = int((cx - 10) * k), int((cx + 10) * k), int((cy - 8) * k), int((cy + 8) * k)
        face = at(x0 + 4, int(cy * k))
        ink = [(x, y) for y in range(y0 + 2, y1 - 2) for x in range(x0 + 2, x1 - 2) if sum(abs(p - q) for p, q in zip(at(x, y), face)) > 90]
        if not ink:
            check(False, f'{theme}: button {n} has an icon', face)
            continue
        ys, xs = sorted({y for _, y in ink}), sorted({x for x, _ in ink})
        mx, my = (xs[0] + xs[-1] + 1) / 2, (ys[0] + ys[-1] + 1) / 2
        check(abs(mx - cx * k) <= 1 and abs(my - cy * k) <= 1, f'{theme}: button {n}: the icon is in the middle', (mx, my, cx * k, cy * k))
        check(ys[-1] - ys[0] + 1 == len(ys), f'{theme}: button {n}: no line under the icon', ys)
        if on:
            check(face[0] > face[2] + 8, f'{theme}: button {n}: lit is the icon\'s soft tint', face)
    os.remove(shot)
    check(any(on for *_, on in r['corner']), f'{theme}: a lit button was looked at', r['corner'])

print(f'{bad} failed')
sys.exit(bad != 0)
