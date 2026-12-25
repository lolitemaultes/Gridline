#!/usr/bin/env python3
"""Gridline - K-544 (coordinator 12-18): Edison's Playback card keeps its Off | On pairs on one grid. Every switch
(Follow song, Auto-scroll, Scrub) is as wide as the others, and the switches in one column end on the same right
edge: either a two-by-two grid (the names fit beside their pairs in half the card, as in English) or one control per
full row (German: the pairs all end on the card's right edge). Fail-first: German put Follow song and Auto-scroll on
full rows above a half-width Scrub, so Scrub's pair sat mid-card under pairs at the right edge.

GSF review (12-18): the card is sized to its rows. A rest of half a row or more below the last row stays at the column's
end; German's four full rows left an empty band of about 30 px under Level in a card stretched to the old height.

Reads the editor's own layout notes (GRIDLINE_EDISON_RECTS) at 1440x900 and 1920x1200, in English and German.

    python3 k544_edison_playback_app.py <gridline-app> <outdir>
"""
import os
import shutil
import subprocess
import sys


def main(argv):
    app, out = argv[1], argv[2]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    fails = 0
    for lang, size in (('en', '1440x900'), ('de', '1440x900'), ('en', '1920x1200'), ('de', '1920x1200')):
        d = os.path.join(out, f'{lang}_{size}')
        os.makedirs(os.path.join(d, 'cfg', 'gridline'))
        os.makedirs(os.path.join(d, 'home'))
        with open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w') as f:
            f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
        rects = os.path.join(d, 'rects.tsv')
        env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_LANG=lang, GRIDLINE_EDISON_RECTS=rects,
                   GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
        r = subprocess.run([app, '--hidden', '--no-ui-sounds', '--no-update-check', '--plugin', 'gl.edison', '--size', size,
                            '--frames', '30'], env=env, capture_output=True, text=True, timeout=180)
        if r.returncode != 0 or not os.path.exists(rects):
            print(f'FAIL {lang}: gridline-app failed ({r.returncode}) or wrote no layout notes')
            return 1
        cells, card = {}, None
        with open(rects) as f:
            for line in f.read().splitlines()[1:]:
                g, n, x0, y0, x1, y1 = line.split('\t')
                if g == 'insp.playback':
                    cells[n] = tuple(float(v) for v in (x0, y0, x1, y1))
                if g == 'insp.card' and n == 'playback':
                    card = tuple(float(v) for v in (x0, y0, x1, y1))
        if not card or not cells:
            print(f'FAIL {lang}: no Playback card or rows in the layout notes')
            fails += 1
            continue
        below = card[3] - max(c[3] for c in cells.values())   # the card's padding (10) is all that may sit under the last row,
        packed = below < 10 + 15                              # plus under half a row (30 px pitch) when it meets the stage end
        print(f'{"PASS" if packed else "FAIL"} {lang}: {below:.0f} px under the Playback card\'s last row (under 25)')
        fails += 0 if packed else 1
        sw = [n for n in ('follow', 'autoscroll', 'scrub') if n in cells]
        if 'follow' not in sw or 'scrub' not in sw:
            print(f'FAIL {lang}: the Playback card\'s switches are not in the layout notes ({sorted(cells)})')
            fails += 1
            continue
        widths = {n: cells[n][2] - cells[n][0] for n in sw}
        same_w = max(widths.values()) - min(widths.values()) <= 0.5
        cols = {}
        for n in sw:
            cols.setdefault(round(cells[n][0]), []).append(cells[n][2])
        same_edge = all(max(v) - min(v) <= 0.5 for v in cols.values())
        ok = same_w and same_edge
        desc = ', '.join(f'{n} {cells[n][0]:.0f}..{cells[n][2]:.0f}' for n in sw)
        print(f'{"PASS" if ok else "FAIL"} {lang}: the Playback switches share one width and one right edge per column ({desc})')
        fails += 0 if ok else 1
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
