#!/usr/bin/env python3
"""Gridline - K-570 g: beside its number a slider still reaches every value it reached before with the mouse.

The number stands in a column right of the track, so a slider of the old total width has a shorter track: at a 103 px
track one pixel skipped pitches in Note properties (128 values on 87 px of travel). Each slider below is opened in the
app and measured as drawn (<audit>.sliders.tsv): its handle travels at least a pixel for every value it has, and at least
as far as before the number moved out of the track. The last three have more values than pixels and always had: they
only must not get worse.

    python3 k570_slider_reach_app.py <gridline-app> <demo song> <layer song> <outdir>
"""
import os
import shutil
import subprocess
import sys


def main(argv):
    app, demo, layer, out = argv[1:5]
    scroll = '20 move 700 600\n' + ''.join(f'{22 + 2 * i} wheel -3\n' for i in range(5))
    # name, arguments, input, {slider: (values - 1, travel before)}
    cases = [
        ('Note properties', [demo, '--show', 'piano'],
         '6 move 988 192\n8 down 0\n9 up 0\n14 move 300 472\n18 down 0\n19 up 0\n21 down 0\n22 up 0\n26 move 700 250\n',
         {'Pitch': (127, 144), 'Velocity': (127, 144), 'Pan': (128, 144), 'Release velocity': (127, 144)}),
        ('Autosave', ['--show', 'settings:3'], scroll, {'##asmin': (59, 124)}),
        ('Layer editor', [layer], '5 layered load 0\n', {'##min': (100, 120), '##max': (100, 120)}),
        ('Typing keyboard', ['--menu', 'typing'], '', {'Velocity': (126, 144)}),
        ('Braid card', [demo],
         '5 toasts clear\n10 layout open Device chain\n12 parts chain resize 1300 480\n16 atitem "Braid"\n17 down 0\n18 up 0\n'
         '24 parts braid add gl.eq\n34 atitem "Parametric EQ"\n38 down 1\n39 up 1\n', {'Mix': (100, 144)}),
        ('Terrace source list', ['--plugin', 'gl.terrace'], '10 move 1163 676\n16 down 0\n17 up 0\n', {'First pattern note': (120, 144)}),
        ('Plasma filter settings', ['--plugin', 'gl.plasma'], '10 move 526 594\n16 down 0\n17 up 0\n',
         {'Filter 1 Mix': (100, 134), 'Filter 1 Stereo': (100, 134)}),
        ('Plasma link', ['--plugin', 'gl.plasma'],
         '10 move 206 380\n12 down 1\n13 up 1\n20 atitem "Link from"\n28 atitem "LFOs"\n36 atitem "LFO 1"\n38 down 0\n39 up 0\n'
         '44 move 206 380\n46 down 1\n47 up 1\n', {'##amt': (0, 104)}),
        ('Fixed velocity', ['--show', 'settings:1'],
         '10 move 632 611\n14 down 0\n15 up 0\n24 atitem "Fixed"\n28 down 0\n29 up 0\n40 move 20 880\n', {'##fixvel': (0, 74)}),
        ('Encoder step', [layer],
         '10 linkctl open channel 0\n16 move 700 700\n18 wheel -4\n26 move 700 755\n28 down 0\n29 up 0\n36 atitem "Relative: offset 64"\n'
         '40 down 0\n41 up 0\n48 move 20 880\n', {'##sens': (0, 94)}),
    ]
    shutil.rmtree(out, ignore_errors=True)
    checked = fails = 0
    for n, (name, args, script, want) in enumerate(cases):
        d = os.path.join(out, str(n))
        os.makedirs(os.path.join(d, 'home'))
        args = list(args)
        if os.path.isfile(args[0]):  # a copy: the app may write beside a project
            shutil.copy(args[0], os.path.join(d, 'song.gridline.json'))
            args[0] = os.path.join(d, 'song.gridline.json')
        with open(os.path.join(d, 'in.txt'), 'w') as f:
            f.write(script)
        env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_CHROMEOS='off', GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_CONFIG_HOME=d,
                   HOME=os.path.join(d, 'home'), GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, 'sentinel'))
        env.pop('GRIDLINE_PLUGIN_WINDOW_SIZE', None)  # (the clicks are at the size a plugin window opens at)
        cmd = [app, *args, '--hidden', '--no-ui-sounds', '--no-update-check', '--size', '1440x900', '--frames', '60',
               '--dev-input', os.path.join(d, 'in.txt'), '--screenshot', os.path.join(d, 'x.ppm'), '--align-audit', os.path.join(d, 'a.tsv')]
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=280)
        with open(os.path.join(d, 'run.out'), 'w') as f:
            f.write(r.stdout + r.stderr)
        if os.path.exists(os.path.join(d, 'x.ppm')):
            os.remove(os.path.join(d, 'x.ppm'))
        seen = {}
        if os.path.exists(os.path.join(d, 'a.tsv.sliders.tsv')):
            with open(os.path.join(d, 'a.tsv.sliders.tsv')) as f:
                for line in f.read().splitlines()[1:]:
                    c = line.split('\t')
                    seen[c[7]] = float(c[6])
        for label, (steps, before) in want.items():
            checked += 1
            if label not in seen:
                print(f'FAIL {name}: "{label}" is not drawn (exit {r.returncode})')
                fails += 1
                continue
            ok = seen[label] >= max(steps, before) - 0.5
            print(f'{"ok  " if ok else "FAIL"} {name}: "{label}" travels {seen[label]:.0f} px'
                  + (f' for {steps} steps' if steps else '') + f', {before} before')
            fails += 0 if ok else 1
    print(f'{checked} sliders checked, {fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
