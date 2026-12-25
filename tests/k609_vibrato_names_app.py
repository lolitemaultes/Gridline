#!/usr/bin/env python3
"""Gridline - K-609: in the piano roll's Note window every vibrato field and switch has its name.

Under the "Vibrato" heading: the note's switch as wide as the Start and Length fields, its name in the column of the names
above; then three rows of two (Depth, Rate / Sync, Delay / Fade in, Fade out), each control with its name right of it,
whole, the controls and the names of each half under each other. The two switches are an [Off | On] pair. In the smallest
window (1024 x 720) all of it shows without a scroll bar. Read from the alignment audit (the drawn texts and the items' boxes) in one interface language.

    python3 k609_vibrato_names_app.py <gridline-app> <demo song> <language> <outdir>
"""
import os, re, shutil, subprocess, sys

app, demo, lang, out = sys.argv[1:5]
ROWS = (('Note vibrato',), ('Depth', 'Rate'), ('Sync', 'Delay'), ('Fade in', 'Fade out'))
shutil.rmtree(out, ignore_errors=True)
tr = {}
if lang != 'en':
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets', 'i18n', lang + '.po'), encoding='utf-8') as f:
        tr = dict(re.findall(r'(?<!"\n)^msgid "(.+)"\nmsgstr "(.+)"$', f.read(), re.M))  # (not a word's short form, under a msgctxt line)
marks = False  # a system without a Japanese font (the public CI) draws one "?" for each character: those are looked for
word = lambda s: (lambda w: '?' * len(w) if marks and not w.isascii() else w)(tr.get(s, s).replace(' ', ''))
checked = fails = 0


def expect(ok, what):
    global checked, fails
    checked += 1
    if not ok:
        fails += 1
        print('FAIL ' + what)


def rows(path):
    if not os.path.exists(path):
        return []
    with open(path, encoding='utf-8') as f:
        return [x.rstrip('\n').split('\t') for x in f][1:]


for theme, k, small in (('dark', 1, False), ('light', 1, False), ('dark', 2, False), ('dark', 1, True)):
    W, H = (1024, 720) if small else (1440, 900)
    d = os.path.join(out, '%s_%dx_%d' % (theme, k, W))
    os.makedirs(os.path.join(d, 'home'))
    os.makedirs(os.path.join(d, 'gridline'))
    with open(os.path.join(d, 'gridline', 'settings.json'), 'w') as f:
        f.write('{"format":"gridline-settings","values":{"ui.layoutChosen":true,"ui.layout":"studio"}}')
    shutil.copy(demo, os.path.join(d, 'song.gridline.json'))
    with open(os.path.join(d, 'in.txt'), 'w') as f:  # draw tool on the piano roll's page, then a double-click on a note
        f.write('5 toasts clear\n6 layout close Channel rack\n14 move 289 382\n18 down 0\n19 up 0\n21 down 0\n22 up 0\n26 move 640 170\n' if small else
                '5 toasts clear\n6 move 988 192\n8 down 0\n9 up 0\n14 move 300 472\n18 down 0\n19 up 0\n21 down 0\n22 up 0\n26 move 700 250\n')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_CONFIG_HOME=d,
               HOME=os.path.join(d, 'home'), GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, 'sentinel'))
    cmd = [app, os.path.join(d, 'song.gridline.json'), '--show', 'piano', '--hidden', '--no-ui-sounds', '--no-update-check', '--size', '%dx%d' % (W * k, H * k),
           '--ui-scale', str(k), '--lang', lang, '--fixed-dt', '16', '--frames', '40', '--dev-input', os.path.join(d, 'in.txt'),
           '--screenshot', os.path.join(d, 'x.ppm'), '--align-audit', os.path.join(d, 'a.tsv')] + (['--light'] if theme == 'light' else [])
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=280)
    where = '%s %s %d %% %d: ' % (lang, theme, k * 100, W)
    texts = [(t[0], *(float(v) for v in t[1:5]), t[6], t[8]) for t in rows(os.path.join(d, 'a.tsv.texts.tsv'))]
    marks = lang == 'ja' and not any(0x3040 <= ord(c) < 0xA000 for t in texts for c in t[6])
    pop = next((t[0] for t in texts if t[0].startswith('##Popup') and t[6] == word('Pitch')), None)
    expect(pop is not None, where + 'the Note window is open (exit %d)' % r.returncode)
    if pop is None:
        continue
    texts = [t for t in texts if t[0] == pop]
    items = [(i[0], *(float(v) for v in i[1:5])) for i in rows(os.path.join(d, 'a.tsv.items.tsv')) if i[0] == pop]
    pitch = next(t for t in texts if t[6] == word('Pitch'))
    left = min(i[1] for i in items)
    top = max(t[2] for t in texts if t[6] == 'Vibrato' or t[6] == word('Vibrato'))  # the heading (the last text of that word)
    last, halves = top, ([], [])
    for row in ROWS:
        found = []
        for name in row:
            at = [t for t in texts if t[6] == word(name) and t[2] > last + 8 and (len(row) == 2 or abs(t[1] - pitch[1]) < 1.5)]
            if marks:  # (words of one length look the same: not a switch's own words, and the second name of a row is right of the first)
                at = [t for t in at if not any(i[1] < t[1] and t[1] + t[3] < i[1] + i[3] and i[2] < t[2] + t[4] / 2 < i[2] + i[4] for i in items)
                      and all(t[1] > x[1] for x in found)]
            t = min(at, key=lambda t: t[2], default=None)
            expect(t is not None and t[5] == '0', where + '"%s" has its name, whole, under the row before' % name)
            if t is None:
                continue
            found.append(t)
            mid = t[2] + t[4] / 2
            before = max([x[1] + x[3] for x in found[:-1]], default=0)
            its = [i for i in items if i[2] < mid < i[2] + i[4] and i[3] > 20 and before - 1 <= i[1] and i[1] + i[3] <= t[1] + 1]
            expect(bool(its), where + '"%s": its control stands left of it' % name)
            if not its:
                continue
            x0, x1 = min(i[1] for i in its), max(i[1] + i[3] for i in its)
            expect(2 <= t[1] - x1 <= 12, where + '"%s": the name is beside its control (%.1f px)' % (name, t[1] - x1))
            if len(row) == 1:
                expect(abs(x0 - left) < 1.5 and abs(x1 - left - 218) < 1.5, where + '"%s": as wide as the fields above' % name)
            else:
                halves[len(found) - 1].append((x0, x1, t[1]))
            if name in ('Note vibrato', 'Sync'):
                words = sorted(x[6] for x in texts if x[2] < mid < x[2] + x[4] and x0 <= x[1] < x1)
                expect(words == sorted((word('Off'), word('On'))), where + '"%s" is an Off / On pair, both words whole (%s)' % (name, words))
        if len(row) == 2 and len(found) == 2:
            expect(abs(found[0][2] - found[1][2]) < 1.5, where + '"%s" and "%s" share a row' % row)
            expect(found[1][1] > found[0][1] + found[0][3] + 60, where + '"%s" and "%s" stand apart' % row)
        last = max([last] + [t[2] for t in found])
    for side in halves:
        expect(len(side) == 3 and all(max(v) - min(v) < 1.5 for v in zip(*side)), where + 'three controls and names under each other (%s)' % side)
    if small:
        bottom = max(i[2] + i[4] for i in items)
        expect(bottom < 720 and min(t[2] for t in texts) >= 0 and last > 0, where + 'the whole window shows (to %.0f)' % bottom)
        expect(not any(i[4] > 300 and i[3] < 20 for i in items), where + 'no scroll bar')
print('%d checks, %d failed' % (checked, fails))
sys.exit(1 if fails or not checked else 0)
