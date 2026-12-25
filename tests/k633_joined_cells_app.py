#!/usr/bin/env python3
"""Gridline - K-633: cells and tabs that belong together look like one joined control.
  steps: Shuttle's 16 steps are dark wells (fields in Light) with the lit ones clearly tinted: the colour distance
         (CIE76) of a lit step to an unlit one is at least 20 in Dark and 14 in Light; in Dark an unlit step is also at least
         14 darker (L*) than a lit one, in Light it is at least 6 away from the panel round it (a raised grey step was lost
         in both); no step has a bar or an edge inside its face;
  slots: the chosen slot of Shuttle has no lit edge: its edge is the edge of every other slot;
  tabs:  the LFO window's tabs touch each other (one joined row).

    python3 k633_joined_cells_app.py <gridline-app> <song.gridline.json> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys

OFF_STEPS = (2, 5, 6, 8)
EVEN = 3.0          # most a face may differ from itself between its middle and its lower end
FAR = {'dark': 20.0, 'light': 14.0}
DARKER, CLEAR = 14.0, 6.0


def lab(c):
    r, g, b = ((v / 255 / 12.92) if v / 255 <= 0.04045 else ((v / 255 + 0.055) / 1.055) ** 2.4 for v in c)
    xyz = ((0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.9505, 0.2126 * r + 0.7152 * g + 0.0722 * b, (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.089)
    x, y, z = (v ** (1 / 3) if v > 0.008856 else 7.787 * v + 16 / 116 for v in xyz)
    return 116 * y - 16, 500 * (x - y), 200 * (y - z)


def dist(a, b):
    return sum((p - q) ** 2 for p, q in zip(lab(a), lab(b))) ** 0.5


def ppm(path):
    data = open(path, 'rb').read()
    m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', data)
    w, off = int(m.group(1)), m.end()
    return lambda x, y: tuple(data[off + 3 * (int(y) * w + int(x)):][:3])


def run(app, out, name, args, script, light):
    d = os.path.join(out, name)
    os.makedirs(os.path.join(d, 'cfg', 'gridline'))
    os.makedirs(os.path.join(d, 'home'))
    with open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w') as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    with open(os.path.join(d, 'keys.txt'), 'w') as f:
        f.write(script)
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_LANG='en',
               GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
    shot = os.path.join(d, 'x.ppm')
    r = subprocess.run([app, *args, '--hidden', '--no-ui-sounds', '--no-update-check', '--fixed-dt', '16', '--size', '1440x900', '--frames', '80',
                        '--screenshot', shot, '--dev-input', os.path.join(d, 'keys.txt')] + (['--light'] if light else []),
                       env=env, capture_output=True, text=True, timeout=240)
    text = r.stdout + r.stderr
    box = {(w, n): tuple(map(float, b)) for w, n, *b in re.findall(r'  box (\S+) "([^"]*)" (\S+) (\S+) (\S+) (\S+)', text)}
    px = ppm(shot) if r.returncode == 0 and os.path.exists(shot) else None
    if px:
        os.remove(shot)
    return box, px


def shuttle(app, out, theme):
    # steps 2, 5, 6 and 8 off, time slot 1 chosen (offsets from the window's middle)
    script, f = '5 toasts clear\n', 16
    spots = [(380 - 518 + 40.1 * (i - 1), 205) for i in OFF_STEPS] + [(-440, -200), (471, 165)]
    for x, y in spots:
        script += f'{f} atwindow Shuttle {x:.0f} {y}\n{f + 1} down 0\n{f + 2} up 0\n'
        f += 4
    script += f'{f} atwindow Shuttle 172 346\n76 togglelog x\n'
    box, px = run(app, out, 'shuttle_' + theme, ['--plugin', 'gl.timegate'], script, theme == 'light')
    bad, face, around = [], {}, {}
    if not px:
        return ['the app failed']
    for (who, n), (x0, y0, x1, y1) in box.items():
        if who == 'K3Gb::gateStep':
            mid = px((x0 + x1) / 2, (y0 + y1) / 2)
            face[n], around[n] = mid, px(x0 - 1.5, (y0 + y1) / 2)
            if n.endswith('on') and max(dist(mid, px((x0 + x1) / 2, y1 - k)) for k in (2, 3, 4)) > EVEN:
                bad.append(f'step {n}: a bar or an edge inside the face')
    if len(face) != 16 or sorted(int(n.split()[0]) for n in face if n.endswith('off')) != sorted(OFF_STEPS):
        return bad + [f'steps not as clicked: {sorted(face)}']
    near = min(dist(a, b) for n, a in face.items() for m, b in face.items() if n.endswith('on') and m.endswith('off'))
    print(f'     {theme}: lit and unlit steps are {near:.1f} apart')
    if near < FAR[theme]:
        bad.append(f'lit and unlit steps are only {near:.1f} apart (at least {FAR[theme]})')
    off, on = [c for n, c in face.items() if n.endswith('off')], [c for n, c in face.items() if n.endswith('on')]
    if theme == 'dark':
        d = min(lab(c)[0] for c in on) - max(lab(c)[0] for c in off)
        print(f'     dark: unlit steps are {d:.1f} darker')
        if d < DARKER:
            bad.append(f'unlit steps are only {d:.1f} darker than lit ones (at least {DARKER})')
    else:
        d = min(dist(face[n], around[n]) for n in face if n.endswith('off'))
        print(f'     light: unlit steps are {d:.1f} from the panel')
        if d < CLEAR:
            bad.append(f'unlit steps are only {d:.1f} from the panel round them (at least {CLEAR})')
    edge = {}
    for (who, n), (x0, y0, x1, y1) in box.items():
        if who == 'K3Gb::slot':
            edge[n] = px((x0 + x1) / 2, y0 + 0.5)
    if 'T1 on' not in edge or 'T2 off' not in edge:
        bad.append(f'time slot 1 is not the chosen one: {sorted(edge)}')
    elif dist(edge['T1 on'], edge['T2 off']) > 12:
        bad.append(f"the chosen slot has a lit edge ({dist(edge['T1 on'], edge['T2 off']):.1f} from the others')")
    return bad


def tabs(app, song, out):
    script = '2 lfo new\n2 lfo new\n2 lfo new\n4 lfo select 1\n5 lfo detail\n40 togglelog x\n'
    box, px = run(app, out, 'lfo', [song], script, False)
    row = sorted(b for (who, _), b in box.items() if who == 'lfo::tab')
    if not px or len(row) < 3:
        return [f'{len(row)} LFO tabs in the draw-log, 3 expected']
    return [f'a gap of {b[0] - a[2]:.1f} px between two tabs' for a, b in zip(row, row[1:]) if abs(b[0] - a[2]) > 1 or a[1] != b[1]]


def main(argv):
    app, song, out = argv[1:4]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    fails = 0
    for name, bad in (('Shuttle, Dark', shuttle(app, out, 'dark')), ('Shuttle, Light', shuttle(app, out, 'light')), ('LFO tabs', tabs(app, song, out))):
        print(f'{"FAIL" if bad else "ok  "} {name}' + (': ' + '; '.join(bad) if bad else ''))
        fails += bool(bad)
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
