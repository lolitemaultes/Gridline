#!/usr/bin/env python3
"""K-848 (GitHub #115): Shift + wheel over a control of a pane that scrolls sideways.

The wide Mixer: over a fader or an effect list it scrolls the strips, as it does over a name, and changes nothing; over a
pan knob it stays the fine step. Without room to scroll it does nothing over a fader. The plain wheel and Ctrl + wheel
are as before. The channel rack with "Wheel over controls" set to "Adjust the control": the same rule, never both.

Usage: k848_shift_wheel_app.py <gridline-app> <test_song.gridline.json> <out dir>
"""
import copy
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = (os.path.abspath(a) for a in sys.argv[1:4])
fails = count = 0


def expect(cond, msg):
    global fails, count
    count += 1
    print(('ok - ' if cond else 'not ok - ') + msg, flush=True)
    fails += 0 if cond else 1


def songs():
    """(many tracks: the strips have room to scroll; few: none), each with a long effect list on the first insert."""
    song = json.load(open(SONG))
    comp = {'type': 'gl.comp', 'params': [-14, 2.5, 0.005, 0.12, 6, 0]}
    slots = [{'enabled': True, 'mix': round(0.1 * i, 1), 'plugin': comp} if 0 < i < 9 else {'enabled': True, 'mix': 1} for i in range(10)]
    song['mixer'][1]['slots'] = slots
    ident = song['nextId'] + 100
    while len(song['mixer']) < 26:
        track = copy.deepcopy(song['mixer'][9])
        track.update(id=ident, name='T%d' % len(song['mixer']))
        song['mixer'].append(track)
        ident += 1
    song['nextId'] = ident + 1
    paths = []
    for name, tracks in (('many', 26), ('few', 9)):
        part = copy.deepcopy(song)
        part['mixer'] = part['mixer'][:tracks]
        paths.append(os.path.join(OUT, name + '.gridline.json'))
        json.dump(part, open(paths[-1], 'w'))
    return paths


def run(tag, song, script, view, settings=None):
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, 'cfg', 'gridline'))
    values = {'ui.layoutChosen': True, 'ui.layout': 'studio'}
    values.update(settings or {})
    json.dump({'format': 'gridline-settings', 'values': values}, open(os.path.join(d, 'cfg', 'gridline', 'settings.json'), 'w'))
    saved = os.path.join(d, 'out.gridline.json')
    with open(os.path.join(d, 'script.txt'), 'w') as f:
        f.write(script + '50 save "%s"\n' % saved)
    env = dict(os.environ, GRIDLINE_LANG='en', GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1')
    r = subprocess.run([APP, song, '--hidden', '--no-ui-sounds', '--no-update-check', '--fixed-dt', '16', '--frames', '56',
                        '--dev-input', os.path.join(d, 'script.txt'), '--screenshot', os.path.join(d, 'x.ppm')] + view,
                       env=env, capture_output=True, text=True, timeout=120)
    if r.returncode or not os.path.exists(saved):
        print(r.stdout[-1500:], r.stderr[-1500:])
        sys.exit('not ok - %s: the app ended with %d' % (tag, r.returncode))
    return r.stdout, json.load(open(saved))


def turn(at, mod):
    """Two notches down over `at`, with a modifier held or none (Alt: one, a second would take the effect back)."""
    return '14 move %d %d\n' % at + ('15 mod %s 1\n' % mod if mod else '') + '17 wheel -1\n' + ('' if mod == 'alt' else '21 wheel -1\n') + ('25 mod %s 0\n' % mod if mod else '')


def mixer(tag, song, at, mod='', before='', settings=None):
    out, after = run(tag, song, before + turn(at, mod) + '44 mixer\n', ['--show', 'mixer', '--size', '1280x800'], settings)
    t = after['mixer'][1]
    return float(re.search(r'mscroll (\S+)', out)[1]), round(t['volume'], 3), round(t['pan'], 3), [round(s['mix'], 1) for s in t['slots']]


def rack(tag, at, mod='', bars='steps64,w420'):
    out, _ = run(tag, SONG, turn(at, mod) + '44 rack\n', ['--rack', bars, '--size', '1440x900'], {'ui.mixerWheel': 0})
    m = re.search(r'rack frame [^\n]* scroll (\S+)[^\n]*\n[^\n]*\n  channel 0 volume (\S+) pan (\S+) velsum (\S+)[^\n]* mixer (\S+)', out)
    return tuple(float(x) for x in m.groups())  # scroll, volume, pan, velocities, mixer track


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
many, few = songs()

# ---- the wide Mixer: the first insert's strip ----
NAME, FADER, PAN, LIST = (148, 150), (157, 440), (136, 194), (157, 240)
slots = '8 move 533 94\n9 down 0\n10 up 0\n'  # the Slots view
over, volume, pan, chain = mixer('name', many, NAME, 'shift')
expect(over > 0, 'Shift+wheel over a name scrolls the strips sideways (%g)' % over)
x, v, _, _ = mixer('fader', many, FADER)
expect(x == 0 and v < volume, 'the plain wheel over a fader moves it (%g), the strips stay (%g)' % (v, x))
x, v, _, _ = mixer('fader_ctrl', many, FADER, 'ctrl')
expect(x == 0 and v < volume, 'Ctrl+wheel over a fader moves it (%g), the strips stay (%g)' % (v, x))
x, v, _, _ = mixer('fader_shift', many, FADER, 'shift')
expect(x == over, 'Shift+wheel over a fader scrolls as over a name (%g, %g)' % (x, over))
expect(v == volume, 'Shift+wheel over a fader leaves its value (%g)' % v)
x, v, _, _ = mixer('fader_shift_scroll', many, FADER, 'shift', settings={'ui.mixerWheel': 1})
expect(x == over and v == volume, '... the same with "Scroll the pane" (%g, %g)' % (x, v))
x, v, _, _ = mixer('fader_few', few, (183, 440))
expect(x == 0 and v < volume, 'few tracks: the plain wheel over a fader moves it (%g)' % v)
x, v, _, _ = mixer('fader_shift_few', few, (183, 440), 'shift')
expect(x == 0 and v == volume, 'without room to scroll, Shift+wheel over a fader does nothing (%g, %g)' % (x, v))
x, _, plain, _ = mixer('pan', many, PAN)
expect(x == 0 and plain < 0, 'the plain wheel over the pan knob turns it (%g)' % plain)
x, _, fine, _ = mixer('pan_shift', many, PAN, 'shift')
expect(x == 0 and plain < fine < 0, 'Shift+wheel over the pan knob stays the fine step (%g), the strips stay (%g)' % (fine, x))
x, _, _, c = mixer('list', many, LIST, before=slots)
expect(x == 0 and c == chain, 'the plain wheel over an effect list scrolls the list, not the strips (%g)' % x)
x, _, _, c = mixer('list_shift', many, LIST, 'shift', slots)
expect(x == over and c == chain, 'Shift+wheel over an effect list scrolls the strips (%g), no effect moves' % x)
x, _, _, c = mixer('list_alt', many, LIST, 'alt', slots)
expect(x == 0 and c != chain, 'Alt+wheel over an effect list still moves the effect (%g)' % x)

# ---- the channel rack, "Wheel over controls": "Adjust the control" ----
RPAN, RVOL, ROUTE, STEP = (347, 281), (371, 281), (396, 281), (505, 281)
_, v0, p0, s0, m0 = rack('r_none', (580, 230))
for name, at, field, old in (('pan knob', RPAN, 2, p0), ('volume knob', RVOL, 1, v0), ('mixer number', ROUTE, 4, m0), ('step', STEP, 3, s0)):
    tag = 'r_' + name.split()[-1] + str(field)
    r = rack(tag, at)
    expect(r[0] == 0 and r[field] != old, 'rack, plain wheel over the %s: changes it (%g), the steps stay (%g)' % (name, r[field], r[0]))
    r = rack(tag + '_shift', at, 'shift')
    if 'knob' in name:
        expect(r[0] == 0 and r[field] != old, 'rack, Shift+wheel over the %s: the fine step (%g), the steps stay (%g)' % (name, r[field], r[0]))
    else:
        expect(r[0] > 0 and r[field] == old, 'rack, Shift+wheel over the %s: scrolls the steps (%g), leaves it (%g)' % (name, r[0], r[field]))

print('1..%d' % count)
sys.exit(1 if fails else 0)
