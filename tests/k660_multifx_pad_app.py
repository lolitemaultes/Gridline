#!/usr/bin/env python3
"""Gridline - K-660: the words of Multi FX's X / Y pad stay clear of its set point, path and moving dot.
The overlap crawl met this only when the dot happened to be on a word. Here the set point rests on the place of the axis name,
and of LOW-PASS: the dot in it is one whole disc in one colour, with no letter in it or beside it.
The words do not move while the dot does, a path from edge to edge runs beside them, no two words meet, and the set point
dragged along the border does not make them flip. Each word reads at 4.5:1 or more, in Dark and Light, on the plain pad, beside a
path and on the area. Where the area fills the pad the words stand on it with no box, and the dot passes above them.

    python3 k660_multifx_pad_app.py <gridline-app> <outdir>
"""
import json
import os
import re
import shutil
import subprocess
import sys

APP, OUT = sys.argv[1:3]
DEMO = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'fixtures', 'test_song.gridline.json')
CROP = (176, 122, 596, 372)  # the pad's card in the window, logical px
# (name, engine's effect of 12, X, Y)
CASES = (('axis name', 0, 0.055, 0.035), ('low-pass', 4, 0.445, 0.96))


# name, engine's effect, X, Y, depths, language; the older engine's random shape: (X, Y, depth) of its own parameters
MOVES = (('path from edge to edge', 0, .05, .5, .5, 1.0, 'en'), ('wide path', 0, .5, .5, .9, .7, 'en'), ('filter', 4, .45, .9, .6, .7, 'en'),
         ('filter, upright path', 4, .45, .5, .5, 1.0, 'en'), ('filter, German', 4, .45, .5, .54, .5, 'de'), ('filter, German, upright path', 4, .45, .5, .5, 1.0, 'de'),
         ('random area', None, .5, .5, .5, .5, 'en'), ('random area, full depth', None, .5, .5, 1.0, 1.0, 'en'))


def session(name, params, keys, lang='en', extra=(), size='1200x820'):
    d = os.path.join(OUT, re.sub(r'\W+', '_', name))
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, 'home'))
    song = json.load(open(DEMO))
    song['mixer'][1]['slots'][0]['plugin'] = {'type': 'gl.effector', 'params': params}
    path, kf = os.path.join(d, 'pad.gridline.json'), os.path.join(d, 'keys.txt')
    with open(path, 'w') as f:
        json.dump(song, f)
    with open(kf, 'w') as f:
        f.write('4 toasts clear\n6 move 2 2\n' + ''.join(k + '\n' for k in keys))
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_LANG=lang, GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, 'home'))
    r = subprocess.run([APP, path, '--hidden', '--no-ui-sounds', '--no-update-check', '--fixed-dt', '16', '--fx', '1', '0', '--size', size, *extra, '--dev-input', kf,
                        *(a for p in ('playlist', 'browser', 'piano', 'mixer', 'rack') for a in ('--hide', p))], env=env, capture_output=True, text=True, timeout=200)
    looks = []
    for part in re.split(r'(?m)^pts frame ', r.stdout)[1:]:
        rows = [tuple(map(float, m)) for m in re.findall(r'  pt \d+ x (-?[\d.]+) v (-?[\d.]+) k (-?[\d.]+)', part)]
        if rows:
            looks.append((rows[:-1], rows[-1][:2]))
    return looks


def raw(kind, x, y, mx, my):
    if kind is None:  # the older engine: random steps in the area round the point
        return [0, x, y, mx, my, 4, 2, 0, 0, 1, 0, 0, 0, 0, .5, .5, .5, .5, 0, .5, .5, 0, .5, .5]
    return [0, .5, .5, 0, 0, 0, 2, 0, 0, 1, 0, 1, kind / 11, 0, .5, x, y, .5, 0, mx, my, 0, .5, .5]


def still():
    fails = 0
    for name, kind, x, y, mx, my, lang in MOVES:
        looks = session(name, raw(kind, x, y, mx, my), [f'{n} pts ef.words' for n in range(20, 221, 4)] + ['226 quit discard'], lang)
        words = {tuple(w) for w, _ in looks}
        dots = {d for _, d in looks}
        bad = []
        if len(looks) < 50 or len(dots) < 5:
            bad.append(f'{len(looks)} looks, the dot in {len(dots)} places')
        if len(words) != 1:
            bad.append(f'the words stand in {len(words)} places while the dot moves')
        for w in words:
            for i, a in enumerate(w):
                for b in w[i + 1:]:
                    if a[1] == b[1] and a[0] < b[0] + b[2] + 4 and b[0] < a[0] + a[2] + 4:
                        bad.append(f'two words meet: {a} {b}')
                # (8.6 px: the dot's glow; the letters are 11 px high)
                hit = [d for d in dots if a[0] - 4 < d[0] < a[0] + a[2] + 4 and a[1] - 4 < d[1] < a[1] + 15]
                if hit and 'full depth' not in name:  # (there the dot goes everywhere: the word has its ground)
                    bad.append(f'the dot runs over the word at {a[0]:.0f}, {a[1]:.0f}')
        fails += bool(bad)
        print(f'{"FAIL" if bad else "ok  "} {name}: ' + ('; '.join(sorted(set(bad))) if bad else f'{len(looks)} looks, the dot in {len(dots)} places, the words in one'))
    return fails


def ppm(path):
    with open(path, 'rb') as f:
        head = f.read().split(b'\n', 3)
    os.remove(path)
    w, h = map(int, head[1].split())
    px = head[3]
    return w, h, lambda i, j: tuple(px[(j * w + i) * 3:(j * w + i) * 3 + 3])


def live(at, w, h):
    return [(i, j) for j in range(h) for i in range(w) if at(i, j)[0] > 200 and max(abs(p - q) for p, q in zip(at(i, j), LIVE)) < 4]


def ratio(a, b):
    def lum(c):
        v = [x / 255 for x in c]
        v = [x / 12.92 if x <= 0.03928 else ((x + 0.055) / 1.055) ** 2.4 for x in v]
        return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2]
    a, b = sorted((lum(a), lum(b)))
    return (b + 0.05) / (a + 0.05)


STATES = (('plain pad', raw(0, .5, .5, .5, .5)), ('path', raw(0, .3, .5, .9, .7)), ('area over the pad', raw(None, .5, .5, 1.0, 1.0)))


def reads():
    """At 200 %: a word's ink (the colour furthest from its ground) against its ground; on the area no box round it."""
    fails, off = 0, None
    for theme in ('dark', 'light'):
        for name, params in STATES:
            shot = os.path.join(OUT, 'reads.ppm')
            looks = session(f'reads {theme} {name}', params, ['40 pts ef.words', f'41 shot "{shot}"', '60 quit discard'],
                            extra=('--ui-scale', '2', *(('--light',) if theme == 'light' else ())), size='2200x1560')
            w, h, at = ppm(shot)
            words, dot = looks[-1]
            if off is None:  # (the plain pad, Dark: the dot rests in the set point; it gives the pad's place in the window)
                hot = live(at, w, h)
                off = (sum(i for i, _ in hot) / len(hot) + .5 - 2 * dot[0], sum(j for _, j in hot) / len(hot) + .5 - 2 * dot[1])
            for x, y, ww in words:
                x0, y0, x1, y1 = (round(v) for v in (off[0] + 2 * x, off[1] + 2 * y, off[0] + 2 * (x + ww), off[1] + 2 * (y + 11)))
                box = [at(i, j) for j in range(y0, y1) for i in range(x0, x1) if max(abs(p - q) for p, q in zip(at(i, j), LIVE)) > 60]
                ground = max(set(box), key=box.count)
                best = max(ratio(c, ground) for c in set(box))
                bad = [] if best >= 4.5 else ['too faint']
                if name.startswith('area'):
                    out = at(x0 - 5, (y0 + y1) // 2)
                    if max(abs(p - q) for p, q in zip(out, ground)) > 2:
                        bad.append(f'a box round it: {ground} on {out}')
                fails += bool(bad)
                print(f'{"FAIL" if bad else "ok  "} {theme}, {name}, word at {x:.0f}, {y:.0f}: {best:.2f}:1' + ''.join('; ' + b for b in bad))
    return fails


def above():
    """The area over the whole pad: the dot is a whole disc while it passes a word."""
    looks = session('above', STATES[2][1], [f'{n} pts ef.words' for n in range(20, 221)] + ['226 quit discard'])
    over = [20 + i for i, (words, d) in enumerate(looks) if any(x + 4 < d[0] < x + ww - 4 and y + 2 < d[1] < y + 10 for x, y, ww in words)]
    if not over:
        print('FAIL the dot never passes a word in 200 frames')
        return 1
    n = over[len(over) // 2]
    shot = os.path.join(OUT, 'above.ppm')
    session('above', STATES[2][1], [f'{n} shot "{shot}"', f'{n + 9} quit discard'])
    w, h, at = ppm(shot)
    disc = len(live(at, w, h))
    ok = disc >= 25
    print(f'{"ok  " if ok else "FAIL"} the dot over a word (frame {n}): {disc} px of it in its own colour')
    return not ok


def border():
    """The set point dragged up over the axis name's border and back, 1 px at a time."""
    keys, n = ['20 sdlpt ef.pad 0.06 0.03', '24 sdldown 0'], 28
    path = list(range(0, 61)) + list(range(60, -1, -1))
    for d in path:
        keys += [f'{n} sdlpt ef.pad 0.06 0.03 0 {-d}', f'{n + 2} pts ef.words']
        n += 3
    looks = session('border', raw(0, .06, .03, .5, .5), keys + [f'{n} sdlup 0', f'{n + 6} quit discard'])
    side = [w[0][1] for w, _ in looks]
    flips = [i for i in range(1, len(side)) if side[i] != side[i - 1]]
    gap = abs(path[flips[0]] - path[flips[1]]) if len(flips) == 2 and len(side) == len(path) else 0
    ok = gap >= 4
    print(f'{"ok  " if ok else "FAIL"} set point dragged along the border: the word changes edge {len(flips)} times, {gap} px between there and back')
    return not ok


def picture(name, kind, x, y, scale=1):
    d = os.path.join(OUT, f'{name}_{scale}'.replace(' ', '_'))
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, 'home'))
    song = json.load(open(DEMO))
    # EfModel 1: the reference engine; both depths at 0.5 = none, so the dot rests in the set point
    song['mixer'][1]['slots'][0]['plugin'] = {'type': 'gl.effector', 'params': [0, .5, .5, 0, 0, 0, 2, 0, 0, 1, 0, 1, kind / 11, 0, .5, x, y, .5, 0, .5, .5, 0, .5, .5]}
    path, ppm = os.path.join(d, 'pad.gridline.json'), os.path.join(d, 'pad.ppm')
    with open(path, 'w') as f:
        json.dump(song, f)
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_LANG='en', GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, 'home'))
    subprocess.run([APP, path, '--hidden', '--no-ui-sounds', '--no-update-check', '--fx', '1', '0', '--size', '1200x820', '--ui-scale', str(scale), '--frames', '40', '--screenshot', ppm,
                    *(a for p in ('playlist', 'browser', 'piano', 'mixer', 'rack') for a in ('--hide', p))], env=env, capture_output=True, timeout=200)
    with open(ppm, 'rb') as f:
        raw = f.read()
    os.remove(ppm)
    head = raw.split(b'\n', 3)
    w, h = map(int, head[1].split())
    return w, h, head[3]


def main():
    fails = 0
    for name, kind, x, y in CASES:
        w, h, px = picture(name, kind, x, y)
        at = lambda i, j: tuple(px[(j * w + i) * 3:(j * w + i) * 3 + 3])
        x0, y0, x1, y1 = CROP
        hot = [(i, j) for j in range(y0, y1) for i in range(x0, x1) if max(abs(p - q) for p, q in zip(at(i, j), LIVE)) < 4]
        if not hot:
            print(f'FAIL {name}: no dot in the pad')
            fails += 1
            continue
        i0, i1, j0, j1 = min(i for i, _ in hot), max(i for i, _ in hot), min(j for _, j in hot), max(j for _, j in hot)
        box = (i1 - i0 + 1, j1 - j0 + 1)
        full = len(hot) / (box[0] * box[1])
        # (LOW-PASS is grey: none of its letters round the point)
        grey = sum(1 for j in range(j0 - 5, j1 + 6) for i in range(i0 - 14, i1 + 15) if min(at(i, j)) > 120 and max(at(i, j)) - min(at(i, j)) < 30)
        ok = not grey and 5 <= box[0] <= 9 and 5 <= box[1] <= 9 and full >= 0.7
        fails += not ok
        print(f'{"ok  " if ok else "FAIL"} {name}: the dot is {box[0]}x{box[1]} px, {full:.0%} of it in its own colour' + ('' if ok else f': a letter stands in it or beside it ({grey} grey px)'))
    fails += still() + border() + reads() + above()
    print(f'{fails} failed')
    return 1 if fails else 0


LIVE = (255, 83, 169)  # the moving dot, in Dark
if __name__ == '__main__':
    sys.exit(main())
