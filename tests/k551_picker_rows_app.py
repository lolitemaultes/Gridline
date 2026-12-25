#!/usr/bin/env python3
"""Gridline - K-551: a plugin picker's list never cuts its rows. The Device chain's "+ Add effect" list started its rows
left of its clip, so every plugin icon lost its left half, and its fixed height sliced the last row. Every place that
draws the shared picker row (favui::pickerRow) is opened at 100, 125 and 200 % and read through the "pickrows" report:
the search field, the highlights and the icons begin on one edge, no icon outside its list's clip or less than 4 px from the popup's edge, no row cut by the list's bottom edge at rest,
the window inside the app's window, and a list as tall as whole rows allow (within one row or heading of the window's
height, or showing everything). K-631: the add lists of the Device chain and of Braid open right under their button and
reach down to the window's edge; with less than 340 px free there they stand beside it and have the window's height.

    python3 k551_picker_rows_app.py <gridline-app> <song.gridline.json> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

W, H = 1440, 900
CLICK = '{0} down 0\n{1} up 0\n'
CHAIN = '5 toasts clear\n10 layout open Device chain\n12 parts chain resize 1300 480\n'


def click(frame, label):
    return f'{frame} atitem "{label}"\n{frame + 1} down 0\n{frame + 2} up 0\n'


# the window dragged down by its title bar: less than 340 px are left under its buttons
LOW = CHAIN.replace('480', '320') + '13 move 700 217\n14 down 0\n15 move 700 400\n16 move 700 640\n18 up 0\n'
RACK = '5 toasts clear\n8 layout open Channel rack\n' + '16 move 986 224\n17 down 0\n18 up 0\n'


# name: (script up to the open picker, frame of the report, lists that must fill the window)
CASES = {
    # True: as tall as the window; 'under': right under the button, down to the window's lower edge
    'chain': (CHAIN + click(20, 'Add effect'), 34, 'under'),
    'chain_low': (LOW + click(24, 'Add effect'), 38, True),
    'chain_search': (CHAIN + click(20, '+ Add effect') + '30 text e\n', 40, False),
    'braid': (CHAIN + click(16, 'Braid') + click(26, 'Add effect'), 40, 'under'),
    'braid_low': (LOW + click(20, 'Braid') + click(30, 'Add effect'), 44, True),
    'mixer_slot': ('8 mixhide narrow 3\n20 sdlat fxslotempty\n22 sdldown 0\n23 sdlup 0\n', 36, False),
    'add_menu': (RACK + '26 atitem "Synth"\n', 40, False),
    'add_menu_search': (RACK + '26 text e\n', 36, False),
}


def run(job):
    app, song, out, name, scale = job
    script, at, _ = CASES[name]
    d = os.path.join(out, f'{name}_{int(scale * 100)}')
    os.makedirs(os.path.join(d, 'cfg', 'gridline'))
    os.makedirs(os.path.join(d, 'home'))
    with open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w') as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layoutDev": true}}\n')
    with open(os.path.join(d, 'keys.txt'), 'w') as f:
        f.write(script + f'{at} popuplabels\n{at} pickrows\n{at} plugsearch\n{at + 4} quit discard\n')
    shutil.copy(song, os.path.join(d, 'song.gridline.json'))
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_LANG='en',
               GRIDLINE_QUIET_WINDOWS='1', GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
    args = [app, os.path.join(d, 'song.gridline.json'), '--hidden', '--no-ui-sounds', '--no-update-check', '--fixed-dt', '16', '--size', f'{int(W * scale)}x{int(H * scale)}',
            '--ui-scale', str(scale), '--frames', '80', '--dev-input', os.path.join(d, 'keys.txt')]
    if os.environ.get('K551_SHOTS'):
        with open(os.path.join(d, 'keys.txt'), 'a') as f:
            f.write(f'{at + 1} shot "{d}/shot.ppm"\n')
    r = subprocess.run(args, env=env, capture_output=True, text=True, timeout=240)
    with open(os.path.join(d, 'log.txt'), 'w') as f:
        f.write(r.stdout + r.stderr)
    return r.returncode, r.stdout


ROW = re.compile(r'pickrows (.*?) (-?\d+) (-?\d+) (-?\d+) (-?\d+) clip (-?\d+) (-?\d+) (-?\d+) (-?\d+) scroll (-?\d+) of (-?\d+) rows (\d+) iconcut (\d+) sliced (\d+)(?: inset (-?\d+))?(?: icon (-?[\d.]+) highlight (-?[\d.]+))?')
FIELD = re.compile(r'plugsearch frame \d+ x0 (-?\d+) y0 -?\d+ x1 -?\d+ y1 (-?\d+)')
BUTTON = re.compile(r'pickrows frame .* button (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)')
EMPTY = re.compile(r'pickempty highlight (-?[\d.]+) top (-?[\d.]+) text (-?[\d.]+)')


def main(argv):
    app, song, out = argv[1:4]
    only = argv[4:] or list(CASES)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    jobs = [(app, song, out, n, s) for n in only for s in (1.0, 1.25, 2.0)]
    fails = 0
    with ThreadPoolExecutor(4) as ex:
        for (_, _, _, name, scale), (rc, text) in zip(jobs, ex.map(run, jobs)):
            lists = [(m[0],) + tuple(int(v or 0) for v in m[1:15]) + tuple(float(v or 0) for v in m[15:]) for m in ROW.findall(text)]
            bad = [] if rc == 0 else [f'gridline-app failed ({rc})']
            if not lists:
                bad.append('no picker row was drawn')
            tall = 0
            button = [float(v) for v in BUTTON.findall(text)[0]] if BUTTON.search(text) else [0] * 4
            field, empty = FIELD.findall(text), EMPTY.findall(text)
            if name == 'mixer_slot':  # its "(empty)" row: on the rows' edge, with their margin and the headings' gap
                if not empty or not field:
                    bad.append('no "(empty)" row')
                elif float(empty[0][0]) != lists[0][16] or float(empty[0][2]) - float(empty[0][0]) < 14 or float(empty[0][1]) - int(field[0][1]) < 6:
                    bad.append(f'"(empty)" begins at {empty[0][0]}, its word at {empty[0][2]}, {float(empty[0][1]) - int(field[0][1]):.0f} px under the field')
            for win, x0, y0, x1, y1, _, _, _, _, scroll, smax, _, icon, sliced, inset, ix, hx in lists:
                if icon:
                    bad.append(f'{icon} icons cut at the side')
                elif inset < 4:
                    bad.append(f'the icons are {inset} px from the list\'s edge')
                if sliced:
                    bad.append(f'{sliced} rows sliced')
                if x0 < 0 or y0 < 0 or x1 > W or y1 > H:
                    bad.append(f'the list ({x0} {y0} {x1} {y1}) runs over the window')
                tall = max(tall, y1 - y0)
                if ix != hx or field and '##menu' not in win.lower() and abs(hx - int(field[0][0])) > 0.5:
                    bad.append(f'the field begins at {field[0][0] if field else None}, the highlights at {hx}, the icons at {ix}')
                if CASES[name][2] == 'under' and (abs(y0 - button[3] - 4) > 1 or smax > 0 and y1 < H - 60):
                    bad.append(f'the list ({y0} to {y1}) is not right under the button (to {button[3]:.0f}) down to the edge ({H})')
                if CASES[name][2] and x0 < button[2] and x1 > button[0] and y0 < button[3] and y1 > button[1]:
                    bad.append('the list lies on its button')
                if CASES[name][2] is True and smax > 0 and y1 - y0 < H - 60:
                    bad.append(f'the list is {y1 - y0} px tall in a {H} px window')
            print(f'{"FAIL" if bad else "ok  "} {name} {int(scale * 100)} %: {len(lists)} lists, {tall} px' + (': ' + ', '.join(bad) if bad else ''))
            fails += bool(bad)
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
