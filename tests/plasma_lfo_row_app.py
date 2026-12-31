#!/usr/bin/env python3
"""Gridline - the row over the LFO graph of Plasma in the real app (hidden, isolated): the shapes come from the left, Edit, Grid
and Points | Steps from the right. In all six languages, at 100, 150 and 200 % and with the editor at half its size, the two
groups stand at least 7 px apart (editor px at 100 %), every shape's button at least 3 from the next, no shape's words leave
their button, and in English the shapes keep their designed margins.

    python3 plasma_lfo_row_app.py <gridline-app> <outdir> <song>
"""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, OUT, SONG = map(os.path.abspath, sys.argv[1:4])


def row(lang, scale, zoom):
    name = '%s, %d %%%s' % (lang, scale * 100, ', editor at %d %%' % (zoom * 100) if zoom != 1 else '')
    d = os.path.join(OUT, '%s_%g_%g' % (lang, scale, zoom))
    os.makedirs(os.path.join(d, 'home'))
    with open(os.path.join(d, 'keys'), 'w') as f:
        f.write('1 edzoomset gl.plasma %g\n60 move 700 880\n' % zoom)
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, 'home'), SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1',
               GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_LANG=lang, GL_PLASMA_VIEW='lfo0', GL_PLASMA_LAYOUT_CHECK='1', GL_PLASMA_LAYOUT_DUMP='1')
    p = subprocess.run([APP, SONG, '--hidden', '--no-ui-sounds', '--no-update-check', '--fixed-dt', '16', '--size', '1600x1100', '--scale', str(scale),
                        '--frames', '70', '--plugin', 'gl.plasma', '--dev-input', os.path.join(d, 'keys')],
                       env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=240)
    box = [(m[1], *map(float, m[2].split(','))) for m in re.finditer(r'^PLASMA_RECT [^|]*\|\d+\|(.*?) form ([-0-9.,]+) editor-y', p.stderr.decode('utf-8', 'replace').rsplit('PLASMA_LAYOUT ', 1)[-1], re.M)]
    more, edit = ([b for b in box if b[0] == n] for n in ('More shapes', 'Edit'))
    if not more or not edit:
        return name, ['the row is not there (%d places listed)' % len(box)]
    more, edit, bad = more[0], edit[0], []
    gap = edit[1] - more[3]
    if gap < 7:
        bad.append('"More shapes" and "Edit" are %.1f apart' % gap)
    shapes = sorted((b for b in box if b[0] == 'shape'), key=lambda b: b[1]) + [more]
    if len(shapes) != 8:
        bad.append('%d of the 7 shapes' % (len(shapes) - 1))
    near = min(b[1] - a[3] for a, b in zip(shapes, shapes[1:]))
    if near < 3 or (lang == 'en' and zoom == 1 and near < 4.5):
        bad.append('two shapes are %.1f apart' % near)
    for b in shapes[:-1]:  # (the words of a shape begin in its button)
        for t in box:
            if t[0] != 'shape' and b[1] < t[1] < b[3] and b[2] < (t[2] + t[4]) / 2 < b[4] and t[3] > b[3] - 3:
                bad.append('"%s" ends %.1f from its button\'s edge' % (t[0], b[3] - t[3]))
    return '%s: groups %.1f apart' % (name, gap), bad


def main():
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT)
    fails = 0
    with ThreadPoolExecutor(3) as pool:
        jobs = [pool.submit(row, l, s, z) for l in ('en', 'de', 'es', 'fr', 'ja', 'pt_BR') for s, z in ((1, 1), (1.5, 1), (2, 1), (1, 0.5))]
        for name, bad in (j.result() for j in jobs):
            fails += bool(bad)
            print('%s %s%s' % ('FAIL' if bad else 'ok  ', name, ': ' + '; '.join(bad) if bad else ''))
    print('%d failed' % fails)
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
