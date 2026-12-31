#!/usr/bin/env python3
"""Gridline - Plasma's Key zones page in the real app (hidden, isolated): in all six languages the two switches of a row stand
there with their whole names ("Fold into zone", "Keep feeding"), and every [Off | On] pair of the page has one size. At 100
and 200 % the switch's name, its pair and the name of the zone's bar stand on one baseline (measured in the picture).

    python3 plasma_zone_rows_app.py <gridline-app> <outdir> <song>
"""
import os
import re
import shutil
import subprocess
import sys
from collections import Counter
from concurrent.futures import ThreadPoolExecutor

APP, OUT, SONG = map(os.path.abspath, sys.argv[1:4])
I18N = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets', 'i18n')


def words(lang, *ids):
    if lang == 'en':
        return list(ids)
    with open(os.path.join(I18N, lang + '.po'), encoding='utf-8') as f:
        po = f.read()
    got = [re.search(r'^msgid "%s"\nmsgstr "(.+)"$' % re.escape(i), po, re.M) for i in ids]
    return [m.group(1) if m else '(no %s wording of "%s")' % (lang, i) for m, i in zip(got, ids)]


class Shot:
    def __init__(self, name, lang, view, scale):
        d = os.path.join(OUT, name)
        os.makedirs(os.path.join(d, 'home'))
        with open(os.path.join(d, 'keys.txt'), 'w') as f:
            f.write('3 move 2 2\n')
        env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_LANG=lang,
                   GL_PLASMA_VIEW=view, GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, 'home'))
        r = subprocess.run([APP, SONG, '--hidden', '--no-ui-sounds', '--no-update-check', '--fixed-dt', '16', '--size', '1600x1100', '--scale', str(scale), '--frames', '60', '--plugin', 'gl.plasma',
                            '--dev-input', os.path.join(d, 'keys.txt'), '--screenshot', os.path.join(d, 'x.ppm'), '--align-audit', os.path.join(d, 'a.tsv')],
                           env=env, capture_output=True, text=True, timeout=300)
        if r.returncode:
            raise SystemExit('FAIL %s: the app ended with %d: %s' % (name, r.returncode, r.stderr[-300:]))
        with open(os.path.join(d, 'a.tsv.texts.tsv'), encoding='utf-8') as f:
            rows = [x.rstrip('\n').split('\t') for x in f][1:]
        self.texts = [(r[8], *map(float, r[1:6]), r[6] != '0') for r in rows if 'Plasma' in r[0]]  # text without spaces, x, y, w, h, size, cut
        with open(os.path.join(d, 'x.ppm'), 'rb') as f:
            f.readline()
            self.w = int(f.readline().split()[0])
            f.readline()
            self.px = f.read()

    def baseline(self, t):
        """The lowest row of ink most columns of the text share (its letters without a tail)."""
        k = self.w / 1600  # (the audit counts in points)
        x0, x1, y0, y1 = (int(v * k) for v in (t[1], t[1] + t[3], t[2], t[2] + t[4]))
        g = [[self.px[(y * self.w + x) * 3 + 1] for y in range(y0, y1)] for x in range(x0, x1)]
        ground = Counter(v for c in g for v in c).most_common(1)[0][0]
        most = max(abs(v - ground) for c in g for v in c)
        low = [max((y for y, v in enumerate(c) if abs(v - ground) > most * 0.5), default=None) for c in g]
        return y0 + Counter(y for y in low if y is not None).most_common(1)[0][0]


def names(lang):
    s = Shot('names_' + lang, lang, 'zones', 1)
    bad = []
    # A system without a Japanese font (the public CI): the window draws one "?" for each character, and those are counted.
    marks = lang == 'ja' and not any(ord(c) >= 0x3040 for t in s.texts for c in t[0])
    drawn = lambda word: '?' * len(word.replace(' ', '')) if marks else word.replace(' ', '')
    for label, n in zip(words(lang, 'Fold into zone', 'Keep feeding'), (4, 3)):
        got = sum(1 for t in s.texts if t[0] == drawn(label) and not t[6] and 200 < t[2] < 750)  # (the page's rows, not its tabs)
        if got != n:
            bad.append('"%s" stands there whole %d times, not %d' % (label, got, n))
    off = drawn(words(lang, 'Off')[0])
    sizes = sorted({t[5] for t in s.texts if t[0] == off and t[1] < 700 and 200 < t[2] < 750})  # (the page's rows)
    if len(sizes) != 1:
        bad.append('the pairs have %d text sizes: %s' % (len(sizes), sizes))
    return 'names, ' + lang, bad


def baselines(lang, scale):
    s = Shot('lines_%s_%d' % (lang, scale), lang, 'zones', scale)
    off, vel, bad = words(lang, 'Off')[0], words(lang, 'Velocity')[0], []
    k = next((t for t in s.texts if t[0] == vel), None)
    fold, feed = words(lang, 'Fold into zone', 'Keep feeding')
    for name in (fold, feed):
        n = next((t for t in s.texts if t[0] == name.replace(' ', '')), None)
        if not n or not k:
            bad.append('"%s" is not there whole' % name)
            continue
        mid = n[2] + n[4] * 0.5
        row = sorted((t for t in s.texts if abs(t[2] + t[4] * 0.5 - mid) < 8 and n[1] <= t[1] <= k[1] + 2), key=lambda t: t[1])  # (name, Off, On, the bar's name)
        lines = [s.baseline(t) for t in row]
        row, lines = row[:2] + row[3:], lines[:2] + lines[3:]  # (On is left out: the round foot of an S is no baseline)
        if len(row) != 3 or row[1][0] != off or len(set(lines)) != 1:
            bad.append('not one baseline: ' + ', '.join('%s %d' % (t[0], y) for t, y in zip(row, lines)))
    return 'one baseline, %s, %d00 %%' % (lang, scale), bad


def main():
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT)
    fails = 0
    with ThreadPoolExecutor(3) as pool:
        jobs = [pool.submit(names, l) for l in ('en', 'de', 'es', 'fr', 'ja', 'pt_BR')]
        jobs += [pool.submit(baselines, l, z) for l in ('en', 'de', 'es', 'fr', 'pt_BR') for z in (1, 2)]
        for name, bad in (j.result() for j in jobs):
            fails += bool(bad)
            print('%s %s%s' % ('FAIL' if bad else 'ok  ', name, ': ' + '; '.join(bad) if bad else ''))
    print('%d failed' % fails)
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
