#!/usr/bin/env python3
"""Gridline - the output displays of Twin VA, Hybrid Synth and Isoline: the wave of a loud note never runs through the word
"Output". The word's box in the window's picture is the same with a chord sounding as in silence, while the rest of the
display changes. English and German; 8 px of room before the wave.

    python3 k539_output_word_app.py <gridline-app> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor


def ppm(path):
    """Width and pixels (RGB) of a "shot"."""
    d = open(path, 'rb').read()
    m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', d)
    return int(m.group(1)), d[m.end():]


def run(job):
    app, out, plugin, lang = job
    d = os.path.join(out, plugin + '_' + lang)
    os.makedirs(os.path.join(d, 'cfg'))
    os.makedirs(os.path.join(d, 'home'))
    shots = [os.path.join(d, s + '.ppm') for s in ('silent', 'loud')]
    keys = os.path.join(d, 'keys.txt')
    with open(keys, 'w') as f:
        f.write(f'4 toasts clear\n6 move 2 2\n20 shot "{shots[0]}"\n' + ''.join(f'26 noteon {ch} {n}\n' for ch in range(12) for n in (36, 43, 48)) +
                f'70 shot "{shots[1]}"\n80 quit discard\n')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_LANG=lang, GRIDLINE_EDITOR_GEO='1', GRIDLINE_PLUGIN_WINDOW_SIZE='1',
               GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
    r = subprocess.run([app, '--hidden', '--no-ui-sounds', '--no-update-check', '--fixed-dt', '16', '--size', '1600x1100', '--plugin', plugin, '--dev-input', keys],
                       env=env, capture_output=True, text=True, timeout=200)
    word = re.findall(r'outputword (\d+) (\d+) (\d+) (\d+) wave (\d+)', r.stderr)
    if r.returncode or not word or not all(os.path.exists(s) for s in shots):
        return [f'no output display (exit {r.returncode})']
    x0, y0, x1, y1, wave = map(int, word[-1])
    (w, a), (_, b) = ppm(shots[0]), ppm(shots[1])

    def differ(l, r_):
        return sum(a[(y * w + x) * 3:(y * w + x + 1) * 3] != b[(y * w + x) * 3:(y * w + x + 1) * 3] for y in range(y0 - 4, y1 + 4) for x in range(l, r_))
    bad = []
    if differ(wave, wave + 150) == 0:
        bad.append('the note draws no wave: the check says nothing')
    if n := differ(x0, x1 + 4):
        bad.append(f'{n} pixels of the wave inside the word')
    if wave - x1 < 8:
        bad.append(f'the wave starts {wave - x1} px after the word, not 8')
    return bad


def main(argv):
    app, out = argv[1:3]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    jobs = [(app, out, p, lang) for p in ('gl.twinva', 'gl.gms', 'gl.wavetable') for lang in ('en', 'de')]
    fails = 0
    with ThreadPoolExecutor(2) as ex:
        for j, bad in zip(jobs, ex.map(run, jobs)):
            print(f'{"FAIL" if bad else "ok  "} {j[2]} {j[3]}' + ''.join('\n     ' + b for b in bad))
            fails += bool(bad)
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
