#!/usr/bin/env python3
"""Gridline - K-539 (coordinator 12-23): Loupe's time ruler cuts no number. A time that does not fit whole between the
ruler's ends is left out; its neighbours stay where they are, the last whole one is still there. The overlap crawl drives
the editor (zoom, scroll, bars and seconds, every page), the ruler reports each new row of times it draws
(GRIDLINE_EDITOR_GEO, "louperuler <width> <time>@<x>+<w> ...", '#' in place of '@' for one left out).

    python3 k539_loupe_ruler_app.py <gridline-app> <song.gridline.json> <allow.tsv> <outdir>
"""
import os
import re
import subprocess
import sys


def main(argv):
    app, demo, allow, out = argv[1:5]
    env = dict(os.environ, GRIDLINE_EDITOR_GEO='1')
    script = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'k539_overlap_crawl_app.cmake')
    subprocess.run(['cmake', f'-DAPP={app}', f'-DDEMO={demo}', f'-DALLOW={allow}', f'-DOUT={out}', '-DONLY=gl.edison', '-P', script],
                   env=env, capture_output=True, text=True, timeout=1500)  # (its own findings are the crawl test's)
    fails = []
    rows = tight = 0
    with open(os.path.join(out, 'run.out'), errors='replace') as f:
        lines = [ln.split(None, 1)[1] for ln in f if ln.startswith('louperuler ')]
    for ln in lines:
        width = int(ln.split(None, 1)[0])
        times = [(m[1], m[2], int(m[3]), int(m[4])) for m in re.finditer(r' (\S+?)([@#])(-?\d+)\+(\d+)', ln)]
        if not times:
            continue
        rows += 1
        for text, mark, x, w in times:
            fits = x >= 0 and x + w <= width
            on = x + w > 0 and x < width  # (any part of it inside the ruler)
            tight += on and not fits
            if mark == '@' and on and not fits:
                fails.append(f'"{text}" is cut: {x} to {x + w} in a ruler of {width} px')
            if mark == '#' and x >= 0 and x + w <= width - 1:
                fails.append(f'"{text}" fits whole ({x} to {x + w} of {width} px) and is left out')
        if not any(m == '@' and x >= 0 and x + w <= width for _, m, x, w in times):
            fails.append(f'no whole time in the ruler: {ln.strip()}')
    tsv = os.path.join(out, 'overlap_crawl.tsv')
    with open(tsv, errors='replace') as f:
        cuts = [r for r in f if '\tclip' in r and re.search(r'"?\d+:\d*[.\d]*"?', r.split('\t')[-1])]
    fails += [f'the crawl sees a cut time: {c.strip()}' for c in cuts]
    if rows < 10 or tight < 6:
        fails.append(f'only {rows} rows of times seen, {tight} times at an end: the crawl did not move the view')
    for f in dict.fromkeys(fails):
        print('FAIL', f)
    print(f'{rows} rows of times, {tight} times that do not fit at an end, {len(set(fails))} faults')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
