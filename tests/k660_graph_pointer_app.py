#!/usr/bin/env python3
"""Gridline - K-660: graphs whose scales stand in a strip beside the curve: picture, scale and mouse still agree.
The pointer on a labelled frequency or level reads that value (Spectrogram, Graticule: both engines); a drag in Granular's
sample puts its position line under the pointer and the value to the same place, and so do START and END of the Sampler,
from both at 100 %; a click in the Limiter's display freezes it.

    python3 k660_graph_pointer_app.py <gridline-app> <outdir>
"""
import json
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, OUT = sys.argv[1:3]
DEMO = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'fixtures', 'test_song.gridline.json')


def run(name, plugin, args, keys):
    d = os.path.join(OUT, name)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, 'cfg'))
    os.makedirs(os.path.join(d, 'home'))
    kf = os.path.join(d, 'keys.txt')
    with open(kf, 'w') as f:
        f.write('4 toasts clear\n6 move 2 2\n' + ''.join(k + '\n' for k in keys))
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_LANG='en', GRIDLINE_EDITOR_GEO='1',
               GRIDLINE_PLUGIN_WINDOW_SIZE='1', GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
    r = subprocess.run([APP, '--hidden', '--no-ui-sounds', '--no-update-check', '--fixed-dt', '16', '--size', '1900x1300', *(['--plugin', plugin] if plugin else []), *args, '--dev-input', kf],
                       env=env, capture_output=True, text=True, timeout=200)
    ticks = {}
    for what, v, x, y in re.findall(r'plottick (\w+) (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)', r.stderr):
        ticks.setdefault(what, {})[float(v)] = (float(x), float(y))
    return r.stdout, ticks, r.stderr


def readout(name, plugin, args):
    """Every labelled frequency and level of the graph, against the readout with the pointer on it."""
    _, ticks, _ = run(name + '_scale', plugin, args, ['30 quit discard'])
    want = [(what, v, p) for what in ('hz', 'db') for v, p in sorted(ticks.get(what, {}).items())]
    if len(want) < 3:
        return [f'only {len(want)} labelled values']
    keys, n = [], 20
    for _, _, (x, y) in want:
        keys += [f'{n} move {x} {y}', f'{n + 4} hint x']
        n += 6
    out, _, _ = run(name, plugin, args, keys + [f'{n + 4} quit discard'])
    hints = re.findall(r'hint frame \d+: (.*)', out)
    bad = []
    if len(hints) != len(want):
        return [f'{len(hints)} readouts for {len(want)} values']
    for (what, v, _), h in zip(want, hints):
        m = re.search(r'(-?[\d.]+) (Hz|dB)' if what == 'hz' else r'\xb7 (-?[\d.]+) (dB)', h)
        got = float(m.group(1)) if m else None
        # one pixel of the pointer's place either way
        if got is None or abs(got - v) > (max(3.0, abs(v) * 0.04) if what == 'hz' and 'linear' not in name else 90.0 if what == 'hz' else 1.0):
            bad.append(f'{what} {v:g}: the readout there says "{h}"')
    return bad


def granular(name, *_):
    _, ticks, _ = run(name + '_scale', 'gl.granular', [], ['30 quit discard'])
    x0, x1 = ticks['span'][1.0]
    y = next(iter(ticks['pos'].values()))[1]
    bad = []
    for k, f in enumerate((0.25, 0.8)):
        at = x0 + f * (x1 - x0)
        _, t, err = run(f'{name}_{k}', 'gl.granular', [], [f'20 move {x0 + 0.5 * (x1 - x0)} {y}', f'24 down 0', f'28 move {at} {y}', f'32 move {at} {y}',
                                                           f'36 up 0', '44 quit discard'])
        v, x, _y = re.findall(r'plottick pos (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)', err)[-1]
        if abs(float(x) - at) > 1.5 or abs(float(v) - f) > 0.004:
            bad.append(f'dragged to {f}: the value is {v}, the line {float(x) - at:+.1f} px off the pointer')
    return bad


def sampler(name, *_):
    """The Sampler's panel in the Device chain, START and END both at 100 %: a drag brings START back to 40 %, then END to
    70 %; line, value and pointer agree."""
    def chain(sub, start, end, keys):
        song = json.load(open(DEMO))
        song['channels'][0]['plugin'] = {'type': 'gl.sampler', 'data': '', 'params': [60, 0, 0.0005, 10, 1, 0.02, start, 0, 0, 1, 0.8, end]}
        path = os.path.join(OUT, sub + '.gridline.json')
        with open(path, 'w') as f:
            json.dump(song, f)
        out, ticks, err = run(sub, None, [path], ['8 layout open Device chain', '10 parts chain natural on', '12 parts chain resize 1500 1000', '40 parts chain stats'] + keys)
        if ' scale 1.000 ' not in out:
            raise RuntimeError('the panel is not shown at 100 %: ' + ''.join(re.findall(r'dev 0 .*', out)))
        return ticks, err

    ticks, _ = chain(name + '_scale', 1, 1, ['50 quit discard'])
    x0, x1 = ticks['span'][1.0]
    y = next(iter(ticks['start'].values()))[1]
    bad = []
    for what, start, to in (('start', 1, 0.4), ('end', 0.4, 0.7)):
        at = x0 + to * (x1 - x0)
        _, err = chain(f'{name}_{what}', start, 1, [f'50 move {x1 - 2} {y}', '54 down 0', f'58 move {at} {y}', f'62 move {at} {y}', '66 up 0', '74 quit discard'])
        v, x, _y = re.findall(rf'plottick {what} (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)', err)[-1]
        if abs(float(x) - at) > 1.5 or abs(float(v) - to) > 0.004:
            bad.append(f'{what} dragged to {to}: the value is {v}, the line {float(x) - at:+.1f} px off the pointer')
    return bad


def limiter(name, *_):
    _, ticks, _ = run(name + '_scale', 'gl.limiter', [], ['30 quit discard'])
    x, y = ticks['frozen'][0.0]
    _, _, err = run(name, 'gl.limiter', [], [f'20 move {x} {y}', f'24 down 0', f'26 up 0', '34 quit discard'])
    return [] if err.rfind('plottick frozen 1.0') > err.rfind('plottick frozen 0.0') else ['a click in the display does not freeze it']


JOBS = [('spectrogram_bars', readout, 'gl.spectro', []), ('spectrogram_picture', readout, 'gl.spectro', ['--param', '0', '2']),
        ('spectrogram_linear', readout, 'gl.spectro', ['--param', '2', '0']),
        ('graticule_reference', readout, 'gl.scope', ['--param', '0', '1', '--param', '32', '1']),
        ('graticule_legacy', readout, 'gl.scope', ['--param', '0', '1', '--param', '32', '0']),
        ('granular', granular), ('sampler', sampler), ('limiter', limiter)]


def main():
    fails = 0
    with ThreadPoolExecutor(2) as ex:
        for j, bad in zip(JOBS, ex.map(lambda j: j[1](j[0], *j[2:]), JOBS)):
            print(f'{"FAIL" if bad else "ok  "} {j[0]}' + ''.join('\n     ' + b for b in bad))
            fails += bool(bad)
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
