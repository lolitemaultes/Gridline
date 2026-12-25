#!/usr/bin/env python3
"""Gridline - K-554: the Browser preview's Speed and Start on.
  - Speed works on every preview: choosing it does not turn Sync on, and a tone (no tempo) at double speed ends sooner;
  - Start on says when it does nothing ("starts now: sync off", "no tempo", "stopped") and "waits" when it applies; choosing
    it does not turn Sync on either;
  - the details line under the waveform shows whole facts, never a cut word;
  - a row of the preview panel's options that does nothing now has its name and its value in the quiet text, at 4.5:1 or more, and its
    hint says why under the row's own name (Studio and Tracker, Dark and Light); so has "From the file" in the tag menu;
  - Sync, Start on, Speed and Carry pitch are remembered: a second run starts with them.

    python3 k554_preview_controls_app.py <gridline-app> <song.gridline.json> <outdir>
"""
import collections
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys


def wav(path, freq, secs):
    rate = 22050
    n = int(rate * secs)
    data = b''.join(struct.pack('<h', int(8000 * math.sin(2 * math.pi * freq * i / rate))) for i in range(n))
    with open(path, 'wb') as f:
        f.write(b'RIFF' + struct.pack('<I', 36 + len(data)) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, 1, rate, rate * 2, 2, 16))
        f.write(b'data' + struct.pack('<I', len(data)) + data)


def luminance(c):
    v = [x / 255 / 12.92 if x / 255 <= 0.03928 else ((x / 255 + 0.055) / 1.055) ** 2.4 for x in c]
    return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2]


def ground(ppm, box):
    """What is under a text: the colour most of its box has."""
    with open(ppm, 'rb') as f:
        data = f.read()
    m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', data)
    w, at = int(m[1]), m.end()
    count = collections.Counter()
    for y in range(box[1] + 3, box[3] - 3):
        row = data[at + 3 * (y * w + box[0] + 3):at + 3 * (y * w + box[2] - 3)]
        count.update(zip(row[::3], row[1::3], row[2::3]))
    return count.most_common(1)[0][0]


def grounds(ppm, box):
    """Every colour on the line just inside a box's top, over its text: what a see-through ground lets shine there too."""
    with open(ppm, 'rb') as f:
        data = f.read()
    m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', data)
    w, at = int(m[1]), m.end()
    row = data[at + 3 * ((box[1] + 1) * w + box[0] + 3):at + 3 * ((box[1] + 1) * w + box[2] - 3)]
    return set(zip(row[::3], row[1::3], row[2::3]))


def contrast(a, b):
    if len(a) == 4:  # (see-through: as it looks on b)
        a = [b[i] + (a[i] - b[i]) * a[3] / 255 for i in range(3)]
    x, y = sorted((luminance(a), luminance(b)))
    return (y + 0.05) / (x + 0.05)


def main(argv):
    app, demo, out = argv[1:4]
    shutil.rmtree(out, ignore_errors=True)
    lib = os.path.join(out, 'lib')
    os.makedirs(lib)
    tone, loop = os.path.join(lib, 'tone.wav'), os.path.join(lib, 'beat_120bpm_loop.wav')
    wav(tone, 220, 0.8)
    wav(loop, 110, 2.0)
    cfg = os.path.join(out, 'cfg')
    os.makedirs(os.path.join(cfg, 'gridline'))
    os.makedirs(os.path.join(cfg, 'home'))
    with open(os.path.join(cfg, 'gridline', 'settings.json'), 'w') as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layoutDev": true, "ui.autosave": false}}\n')
    song = os.path.join(out, 'song.gridline.json')
    shutil.copyfile(demo, song)

    def run(tag, script, frames):
        with open(os.path.join(out, tag + '.txt'), 'w') as f:
            f.write(script)
        env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_LANG='en', GRIDLINE_CONFIG_HOME=cfg,
                   HOME=os.path.join(cfg, 'home'))
        r = subprocess.run([app, song, '--hidden', '--no-ui-sounds', '--no-update-check', '--fixed-dt', '16', '--size', '1440x900', '--dev-input',
                            os.path.join(out, tag + '.txt'), '--frames', str(frames)], env=env, capture_output=True, text=True, timeout=300)
        with open(os.path.join(out, tag + '.log'), 'w') as f:
            f.write(r.stdout + r.stderr)
        rep = {}
        for m in re.finditer(r'browserpreview frame (\d+): sync (\d) pitch \S+ quant (\d) speed (\d) carry (\d) (?:.*? facts \[(.*?)\])?.*?(?: start (\w+))?$', r.stdout, re.M):
            rep[int(m[1])] = dict(sync=m[2], quant=m[3], speed=m[4], carry=m[5], facts=m[6], start=m[7])
        return r.returncode, rep

    fails = 0

    def ok(cond, msg):
        nonlocal fails
        print(('ok   ' if cond else 'FAIL ') + msg)
        fails += 0 if cond else 1

    def pick(at, popup, label):
        return f'{at} browser menuopen {popup}\n{at + 4} atitem "{label}"\n{at + 5} down 0\n{at + 6} up 0\n{at + 9} browser preview\n'

    script = f'5 toasts clear\n8 layout open Browser\n10 browser addtab {lib}\n30 browser select {tone}\n36 browser preview\n'
    script += pick(40, 'pvspeedpop', '\u00d72') + pick(56, 'pvquantpop', '1/4')
    script += '70 browser preview sync 1\n74 browser preview\n'  # Sync on, a file with no tempo
    script += f'78 browser select {loop}\n84 browser preview\n86 browser preview carry 0\n120 quit discard\n'
    rc, r = run('first', script, 140)
    ok(rc == 0, f'the app ran ({rc})')
    none = dict(sync=None, quant=None, speed=None, carry=None, facts=None, start=None)
    a, b, c, d, e = (r.get(f, none) for f in (36, 49, 65, 74, 84))
    ok(a['speed'] == '1' and a['quant'] == '3' and a['sync'] == '0', f'starts at normal speed, 1 bar, Sync off ({a})')
    ok(b['speed'] == '2' and b['sync'] == '0', f'choosing double speed leaves Sync off ({b})')
    ok(c['quant'] == '1' and c['sync'] == '0', f'choosing a start leaves Sync off ({c})')
    ok(c['start'] == 'sync_off', f'Start on says Sync is off ({c["start"]})')
    ok(d['start'] == 'no_tempo', f'Start on says the file has no tempo ({d["start"]})')
    ok(e['start'] == 'stopped', f'a loop with Sync on: waits once the song plays ({e["start"]})')
    for what, f in (('the tone', d['facts']), ('the loop', e['facts'])):
        ok(bool(f) and '\u2026' not in f and '...' not in f, f'the details line of {what} is whole facts, no cut word ({f})')
    rc, r = run('second', '20 browser preview\n24 quit discard\n', 40)
    s = r.get(20, none)
    ok(s['sync'] == '1' and s['quant'] == '1' and s['speed'] == '2' and s['carry'] == '0', f'the choices are remembered ({s})')
    # the rows' text, by state: dimmed or not, name and value alike
    with open(demo, encoding='utf-8') as f:
        data = json.load(f)
    data['channels'].insert(0, {'color': 5219296, 'gain': 0.8, 'id': 60, 'mixerTrack': 0, 'muted': False, 'name': 'Take', 'pan': 0, 'pitch': 0,
                                'plugin': {'type': 'gl.sampler', 'data': loop, 'params': []}})
    data['playlist'].insert(0, {'id': 70, 'kind': 'audio', 'source': 60, 'track': 7, 'start': 0, 'length': 1536, 'pattern': 0, 'gain': 1.0})
    song_midi = os.path.join(lib, 'melody.mid')
    with open(song_midi, 'wb') as f:
        f.write(b'MThd' + struct.pack('>IHHH', 6, 0, 1, 96) + b'MTrk' + struct.pack('>I', 12) + bytes((0, 0x90, 60, 100, 96, 0x80, 60, 0, 0, 0xff, 0x2f, 0)))
    data['nextId'] = max(100, data['nextId'])
    with open(song, 'w', encoding='utf-8') as f:
        json.dump(data, f)
    quiet = {}
    names = {'quant': 'Start on next', 'pitch': 'Pitch', 'speed': 'Speed'}
    for layout in ('studio', 'tracker'):
        for theme in ('dark', 'light'):
            with open(os.path.join(cfg, 'gridline', 'settings.json'), 'w') as f:
                json.dump({'format': 'gridline-settings', 'values': {'ui.layoutChosen': True, 'ui.layoutDev': True, 'ui.autosave': False, 'ui.layout': layout, 'theme.mode': theme, 'ui.darkTheme': theme == 'dark'}}, f)
            tag = f'{layout}_{theme}'
            shot = lambda k: os.path.join(out, f'{tag}_{k}.ppm')
            tree = lambda k: os.path.join(out, f'{tag}_{k}.tree')
            script = f'4 a11y tree on\n5 toasts clear\n8 layout open Browser\n10 browser addtab {lib}\n12 browser preview options 1\n14 browser preview sync 0\n30 browser select {loop}\n'
            states = (('off', '', ('quant',), 'Start on next: Sync is off, so the preview starts at once'),
                      ('tone', f'browser preview sync 1\n{{}} browser select {tone}', ('quant',), 'Start on next: this file has no tempo, so its preview starts at once'),
                      ('on', f'browser select {loop}', (), 'Start on next: while the song plays, the preview waits for this step of the song. The song is stopped, so it starts at once'),
                      ('song', 'preview play channel:60\n{} previewat browser song0\n{} down 0\n{} up 0', ('quant', 'pitch', 'speed'), None))
            at = 34
            for k, do, _, _ in states:
                if do: script += f'{at} ' + do.format(at + 4, at + 6, at + 7) + '\n'
                script += f'{at + 10} previewat browser quant 0\n'  # (the hint of the row under the pointer)
                at += 16
                script += f'{at} browser preview panel\n{at + 1} shot "{shot(k)}"\n{at + 2} a11y tree dump {tree(k)}\n'
                at += 5
            rc, _ = run(tag, script + f'{at} quit discard\n', at + 10)
            with open(os.path.join(out, tag + '.log')) as f:
                looks = f.read().split('previewpanel frame')[1:]
            ok(rc == 0 and len(looks) == len(states), f'{tag}: the app ran and showed the panel {len(looks)} times')
            for (k, _, dim, hint), look in zip(states, looks):
                rows = {m[1]: (tuple(bytes.fromhex(m[2])), [int(v) for v in m[3].split()]) for m in re.finditer(r'^previewrow \[(.*?)\] ink (\w{8}) box (.*)$', look, re.M)}
                if not all(n in rows for n in ('Sync', *names, *names.values())):
                    ok(False, f'{tag} {k}: the panel names its rows ({sorted(rows)})')
                    continue
                full, seen = rows['Sync'][0], []
                for part, name in names.items():
                    a, b = rows[name][0], rows[part][0]
                    if k == 'song' and part == 'quant': continue  # (its state depends on the song's clip)
                    ok((a != full) == (b != full) == (part in dim), f'{tag} {k}: "{name}" and its value are {"both quiet" if part in dim else "both full"} (name {a}, value {b}, full {full})')
                    seen += [contrast(rows[n][0][:3], ground(shot(k), rows[n][1])) for n in (name, part)]
                    if a[3] < 255 or b[3] < 255: ok(False, f'{tag} {k}: "{name}" is drawn see-through')
                ok(min(seen) >= 4.5, f'{tag} {k}: every name and value has 4.5:1 ({min(seen):.2f})')
                if hint:
                    with open(tree(k), encoding='utf-8') as f:
                        ok(hint in f.read(), f'{tag} {k}: the hint is "{hint}"')
                # (its other quiet texts: the facts, where the sound comes from, the way back, the tags and their field)
                for m in re.finditer(r'^previewrow \[(facts|from|back|tag|tag field)\] ink (\w{8}) box (.*)$', look, re.M):
                    ratio = contrast(tuple(bytes.fromhex(m[2])), ground(shot(k), [int(v) for v in m[3].split()]))
                    quiet.setdefault((tag, m[1]), []).append(ratio)
            # the messages in the waveform: a file that is gone, one that is no sound, a sound that waits for its start (a bar of 24 s)
            script = f'5 toasts clear\n8 layout open Browser\n10 browser addtab {lib}\n12 browser preview sync 1\n30 browser select {song_midi}\n44 browser preview panel\n45 shot "{shot("midi")}"\n'
            script += f'50 browser select {os.path.join(lib, 'gone.wav')}\n64 browser preview panel\n65 shot "{shot("gone")}"\n70 browser select {loop}\n76 tempo 10\n78 key space\n84 browser preview play\n90 browser preview panel\n91 shot "{shot("waits")}"\n'
            rc, _ = run(tag + '_messages', script + '94 quit discard\n', 110)
            with open(os.path.join(out, tag + '_messages.log')) as f:
                looks = f.read().split('previewpanel frame')[1:]
            for k, what, look in zip(('midi', 'gone', 'waits'), ('message midi', 'message File not found', 'waits'), looks):
                m = re.search(r'^previewrow \[' + what + r'\] ink (\w{8}) box (.*)$', look, re.M)
                if m:
                    ink, box = tuple(bytes.fromhex(m[1])), [int(v) for v in m[2].split()]
                    quiet[tag, f'message in the waveform: {k}'] = [contrast(ink, c) for c in {ground(shot(k), box)} | (grounds(shot(k), box) if k == 'waits' else set())]
            # the tags of a file, in the window that opens sounds: "From the file" beside a tag is quiet text, not a disabled row's
            script = f'10 filedialog sounds "{lib}"\n40 filedialog select "{os.path.basename(loop)}"\n60 previewat dialog menu 0\n63 down 0\n65 up 0\n72 atitem "Tags..."\n75 down 0\n77 up 0\n'
            rc, _ = run(tag + '_tags', script + f'90 filedialog panel\n91 shot "{shot("tags")}"\n94 quit discard\n', 110)
            with open(os.path.join(out, tag + '_tags.log')) as f:
                log = f.read()
            m = re.search(r'^previewrow \[tag from the file\] ink (\w{8}) box (.*)$', log, re.M)
            for n in re.finditer(r'^previewrow \[tag field\] ink (\w{8}) box (.*)$', log, re.M):
                quiet.setdefault((tag, 'tag field in the menu'), []).append(contrast(tuple(bytes.fromhex(n[1])), ground(shot('tags'), [int(v) for v in n[2].split()])))
            ratio = contrast(tuple(bytes.fromhex(m[1])), ground(shot('tags'), [int(v) for v in m[2].split()])) if m else 0
            ok(rc == 0 and ratio >= 4.5, f'{tag}: "From the file" in the tag menu has 4.5:1 ({ratio:.2f})')
    for (tag, what), ratios in quiet.items():
        ok(min(ratios) >= 4.5, f'{tag}: the text "{what}" has 4.5:1 ({min(ratios):.2f})')
    ok(all((f'{a}_{b}', what) in quiet for a in ('studio', 'tracker') for b in ('dark', 'light') for what in ('facts', 'from', 'back', 'tag', 'tag field', 'tag field in the menu', *(f'message in the waveform: {k}' for k in ('midi', 'gone', 'waits')))), 'every quiet text of the panel was measured')
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
