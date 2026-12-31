#!/usr/bin/env python3
"""Gridline - K-849: a window keeps the size the user gave it.

Every resizable dialog opened at its default size each time (Settings: 860 x 560). In the running app:
  - each window is dragged larger by its corner, closed and opened again: same size, in the middle;
  - after a restart, and in the other layouts where it floats, too;
  - on a smaller window, also at 150 % and 200 %, it fits; that does not change the kept size;
  - --settings-size still wins; View > Reset window layout brings the default back.

    python3 k849_settings_size_app.py <gridline-app> <outdir>
"""
import json
import os
import re
import shutil
import subprocess
import sys

BY = (70, 40)
fails = 0


def check(ok, what):
    global fails
    print(('ok   ' if ok else 'FAIL ') + what)
    fails += 0 if ok else 1


def run(app, cfg, name, lines, size='1440x900', extra=(), layout='studio', song=()):
    script = os.path.join(cfg, name + '.txt')
    with open(script, 'w') as f:
        f.write('5 toasts clear\n' + ''.join(line + '\n' for line in lines))
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_CONFIG_HOME=cfg, HOME=os.path.join(cfg, 'home'))
    cmd = [app, *song, '--hidden', '--no-ui-sounds', '--no-update-check', '--fixed-dt', '16', '--layout', layout, '--size', size, *extra, '--dev-input', script]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=180)
    if r.returncode != 0:
        print(r.stdout[-1500:], r.stderr[-1500:])
        check(False, f'{name}: the app ran ({r.returncode})')
    return {(int(m.group(1)), m.group(2)): (tuple(int(v) for v in m.group(4).split()), m.group(3) == '1')
            for m in re.finditer(r'frame (\d+) where (.+?) layout \S+ drawn 1 docked (\d) region \S+ rect (-?\d+ -?\d+ \d+ \d+)', r.stdout)}


def song(cfg):
    """The test song with an audio clip (70) of a sound shipped with Gridline."""
    here = os.path.dirname(os.path.abspath(__file__))
    path = os.path.join(cfg, 'song.gridline.json')
    with open(os.path.join(here, 'fixtures', 'test_song.gridline.json')) as f:
        s = json.load(f)
    s['channels'].insert(0, {'color': 5219296, 'gain': 0.8, 'id': 60, 'mixerTrack': 0, 'muted': False, 'name': 'Take', 'pan': 0, 'pitch': 0,
                             'plugin': {'type': 'gl.sampler', 'data': os.path.join(here, '..', 'assets', 'sounds', 'classic', 'startup.wav'), 'params': []}})
    s['playlist'].insert(0, {'id': 70, 'kind': 'audio', 'source': 60, 'track': 7, 'start': 0, 'length': 1536, 'pattern': 0, 'gain': 1.0})
    s['nextId'] = 100
    with open(path, 'w') as f:
        json.dump(s, f)
    return path


def centred(rect, size):
    w, h = size
    return abs(rect[0] + rect[2] / 2 - w / 2) <= 2 and 0 <= rect[1] and rect[1] + rect[3] <= h


def main(argv):
    app, out = argv[1], argv[2]
    shutil.rmtree(out, ignore_errors=True)
    cfg = os.path.join(out, 'cfg')
    os.makedirs(os.path.join(cfg, 'gridline'))
    os.makedirs(os.path.join(cfg, 'home'))
    with open(os.path.join(cfg, 'gridline', 'settings.json'), 'w') as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.scale": 1}}\n')

    want = {}
    for name in ('Settings', 'Plugin manager', 'Keyboard shortcuts'):
        first = run(app, cfg, 'first', [f'10 layout open {name}', f'30 layout where {name}', '40 quit discard'])
        if (30, name) not in first:
            check(False, f'{name}: it opens')
            continue
        x, y, w, h = first[(30, name)][0]
        cx, cy = x + w - 3, y + h - 3
        r = run(app, cfg, 'drag', [f'10 layout open {name}', f'30 move {cx} {cy}', '33 sdldown 0', f'36 move {cx + 20} {cy + 10}',
                                   f'39 move {cx + BY[0]} {cy + BY[1]}', '42 sdlup 0', '45 move 5 5', f'50 layout where {name}',
                                   f'52 layout close {name}', f'60 layout open {name}', f'80 layout where {name}', '90 quit discard'])
        big = r.get((50, name), ((0, 0, 0, 0), False))[0]
        check(big[2] >= w + BY[0] - 6 and big[3] >= h + BY[1] - 6, f'{name}: dragged from {w}x{h} to {big[2]}x{big[3]}')
        again = r.get((80, name), ((0, 0, 0, 0), False))[0]
        check(again[2:] == big[2:], f'{name}: opened again at {again[2]}x{again[3]}')
        check(centred(again, (1440, 900)), f'{name}: in the middle {again}')
        want[name] = big[2:]
        late = run(app, cfg, 'restart', [f'10 layout open {name}', f'30 layout where {name}', '40 quit discard'])
        got = late.get((30, name), ((0, 0, 0, 0), False))[0]
        check(got[2:] == big[2:], f'{name}: after a restart {got[2]}x{got[3]}')

    show = ['10 layout open Settings', '30 layout where Settings', '40 quit discard']
    size = want.get('Settings')
    for layout in ('tracker', 'clips', 'smooth'):
        got = run(app, cfg, layout, show, layout=layout).get((30, 'Settings'))
        check(got is not None and (got[1] or got[0][2:] == size), f'{layout}: docked, or at the same size ({got})')
    # The Audio clip window places itself: the same rule.
    clip = 'Audio clip'
    r = run(app, cfg, 'clip', ['10 clipeditor open 70 0', f'30 layout where {clip}', '40 quit discard'], song=(song(cfg),), size='1440x860')
    x, y, w, h = r.get((30, clip), ((0, 0, 0, 0), False))[0]
    r = run(app, cfg, 'clipdrag', ['10 clipeditor open 70 0', f'30 move {x + w - 3} {y + h - 3}', '33 sdldown 0', f'36 move {x + w - 100} {y + h - 60}',
                                   f'39 move {x + w - 203} {y + h - 103}', '42 sdlup 0', '45 move 5 5', f'50 layout where {clip}', '52 clipeditor close',
                                   '60 clipeditor open 70 0', f'80 layout where {clip}', '90 quit discard'], song=(song(cfg),), size='1440x860')
    small, again = (r.get((f, clip), ((0, 0, 0, 0), False))[0] for f in (50, 80))
    check(w > 0 and abs(small[2] - (w - 200)) <= 6 and small[2:] == again[2:], f'{clip}: {w}x{h} made {small[2]}x{small[3]}, opened again {again[2]}x{again[3]}')
    # Popped out on a second screen it may be larger than the main window's room.
    r = run(app, cfg, 'clipbig', ['10 clipeditor open 70 0', '30 clipeditor winsize 1700 1300', f'40 layout where {clip}', '50 quit discard'],
            song=(song(cfg),), size='1440x860')
    huge = r.get((40, clip), ((0, 0, 0, 0), False))[0]
    check(huge[2:] == (1700, 1300), f'{clip}: made larger than the main window: {huge[2]}x{huge[3]}')

    for scale in ('1', '1.5', '2'):
        phys = (960, 640)  # the app's smallest
        extra = ('--ui-scale', scale) if scale != '1' else ()
        got = run(app, cfg, 'small' + scale, show, size=f'{int(phys[0] * float(scale))}x{int(phys[1] * float(scale))}', extra=extra).get((30, 'Settings'))
        ok = got is not None and got[0][0] >= 0 and got[0][1] >= 0 and got[0][0] + got[0][2] <= phys[0] and got[0][1] + got[0][3] <= phys[1]
        check(ok, f'a small window at {scale}: it fits ({got})')
    got = run(app, cfg, 'large', show).get((30, 'Settings'))
    check(got is not None and got[0][2:] == size, f'back on a large window: the kept size ({got})')
    got = run(app, cfg, 'forced', show, extra=('--settings-size', '720x420')).get((30, 'Settings'))
    check(got is not None and got[0][2:] == (720, 420), f'--settings-size wins ({got})')
    got = run(app, cfg, 'large2', show).get((30, 'Settings'))
    check(got is not None and got[0][2:] == size, f'and is not kept ({got})')
    run(app, cfg, 'reset', ['10 palette run cmd:view.resetLayout', '30 atitem Keep', '32 sdldown 0', '34 sdlup 0', '60 quit discard'])
    got = run(app, cfg, 'default', show).get((30, 'Settings'))
    check(got is not None and got[0][2:] == (860, 560), f'Reset window layout: the default size again ({got})')
    print('failures:', fails)
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
