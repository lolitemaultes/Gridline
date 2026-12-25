#!/usr/bin/env python3
"""Gridline - K-570 g: the Performance box of the Chord progression window with the sliders' numbers beside their tracks.

The numbers' columns made the sliders wider than the box had planned for: "Strum" and "Gate" ended under the second
column and "Velocity" ran out of the box. In English, German and French, at 100 and 200 %: each name is whole (nothing
starts before it ends), stands inside the box, and each handle travels as far as before the numbers moved out. A name
stands right behind its own slider's longest number (127), and the box ends as near to its words as it begins.

    python3 k570_chord_performance_app.py <gridline-app> <demo song> <outdir>
"""
import os
import shutil
import subprocess
import sys


def rows(path):
    with open(path, encoding='utf-8') as f:
        return [line.split('\t') for line in f.read().split('\n')[1:] if line]


def main(argv):
    app, demo, out = argv[1:4]
    shutil.rmtree(out, ignore_errors=True)
    checked = fails = 0

    def check(ok, what):
        nonlocal checked, fails
        checked += 1
        fails += 0 if ok else 1
        print(('ok   ' if ok else 'FAIL ') + what)

    for lang, scale in (('en', 1), ('en', 2), ('de', 1), ('fr', 1)):
        d = os.path.join(out, f'{lang}_{scale}')
        os.makedirs(os.path.join(d, 'home'))
        shutil.copy(demo, os.path.join(d, 'song.gridline.json'))
        with open(os.path.join(d, 'in.txt'), 'w') as f:
            f.write('5 toasts clear\n8 move 20 880\n')
        env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_CONFIG_HOME=d,
                   HOME=os.path.join(d, 'home'), GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, 'sentinel'))
        r = subprocess.run([app, os.path.join(d, 'song.gridline.json'), '--show', 'chords', '--hidden', '--no-ui-sounds', '--no-update-check', '--lang', lang,
                            '--size', f'{1440 * scale}x{900 * scale}', '--ui-scale', str(scale), '--frames', '40', '--dev-input', os.path.join(d, 'in.txt'),
                            '--screenshot', os.path.join(d, 'x.ppm'), '--align-audit', os.path.join(d, 'a.tsv')], env=env, capture_output=True, text=True, timeout=280)
        if os.path.exists(os.path.join(d, 'x.ppm')):
            os.remove(os.path.join(d, 'x.ppm'))
        with open(os.path.join(d, 'run.out'), 'w') as f:
            f.write(r.stdout + r.stderr)
        # the box: the sliders' own names, their boxes and tracks
        sl = {c[7].split('##')[1]: [float(v) for v in c[1:7]] + [c[7]] for c in rows(os.path.join(d, 'a.tsv.sliders.tsv')) if '##' in c[7]}
        texts = [(float(c[1]), float(c[2]), float(c[3]), float(c[4]), c[8]) for c in rows(os.path.join(d, 'a.tsv.texts.tsv')) if len(c) > 8 and '###Chord progression' in c[0]]
        items = [[float(v) for v in c[1:5]] for c in rows(os.path.join(d, 'a.tsv.items.tsv')) if '###Chord progression' in c[0]]
        where = f'{lang}, {scale}00 %: '
        for key, travel in (('st', 94), ('gt', 94), ('vl', 74), ('adv', 104)):
            check(key in sl and sl[key][5] >= travel - 0.5, where + f'slider {key} travels {sl[key][5] if key in sl else -1:.0f} px, {travel} before')
        if not all(k in sl for k in ('st', 'gt', 'vl')):
            continue
        # both boxes' titles stand on one line; the box ends 12 px and more before the second one's words
        titles = sorted(t[0] for t in texts if 34 < sl['st'][1] - t[1] < 60 and t[3] < 13)
        check(len(titles) == 2, where + f'two box titles above the sliders ({len(titles)})')
        if len(titles) != 2:
            continue
        nextBox = titles[1]
        ends = []
        for key in ('st', 'gt', 'vl'):
            x, y, w, h, _, _, label = sl[key]
            word = label.split('##')[0]
            t = [t for t in texts if t[4] == word.replace(' ', '') and abs(t[1] + t[3] * 0.5 - (y + h * 0.5)) < 6 and t[0] >= x + w - 1]
            check(len(t) == 1, where + f'"{word}" is drawn beside its slider')
            if not t:
                continue
            end = t[0][0] + t[0][2]
            if key == 'vl':
                n = [n for n in texts if n[4].isdigit() and abs(n[1] + n[3] * 0.5 - (y + h * 0.5)) < 6 and x < n[0] < t[0][0]]
                gap = t[0][0] - (n[0][0] + n[0][2] / len(n[0][4]) * 3) if len(n) == 1 else 999
                check(4 <= gap <= 16, where + f'"{word}" stands {gap:.0f} px behind the room for its longest number')
            # whatever else starts in this row right of the slider: a checkbox, the next slider
            right = [i[0] for i in items if abs(i[1] + i[3] * 0.5 - (y + h * 0.5)) < 6 and i[0] > x + w and i[2] > 8]
            check(not right or min(right) >= end + 6, where + f'"{word}" ends at {end:.0f}, the next control starts at {min(right) if right else -1:.0f}')
            ends += [i[0] + i[2] for i in texts if abs(i[1] + i[3] * 0.5 - (y + h * 0.5)) < 6 and x < i[0] < nextBox - 16]
            check(end <= nextBox - 24, where + f'"{word}" ends at {end:.0f}, inside its box (the next box\'s words start at {nextBox:.0f})')
        # the next box begins 8 px before its words, 18 px behind this one
        margin = nextBox - 26 - max(ends) if ends else -1
        check(7 <= margin <= 13, where + f'the box ends {margin:.0f} px behind its longest row (8 px stand before each row)')
    print(f'{checked} checks, {fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
