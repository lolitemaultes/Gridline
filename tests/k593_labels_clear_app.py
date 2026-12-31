#!/usr/bin/env python3
"""Gridline - K-593: six labels in the Audio clip window and the Playlist stand clear of what is beside them.

  a) Warp page, Sample warp: the note about the Warp menu has its own strip, no waveform behind it;
  b) the large waveform's level numbers stand clear of the clip's start line;
  c) Playlist, an instrument track's header: the channel's name whole or left out (never "Ki..."), the keyboard glyph
     4 px before the track's name;
  d) the Warp button has its own strip, no waveform behind it;
  f) Warp page, the clip's own warp: "own tempo" and the marker count have their strip over the waveform;
  e) "shared by 2 clips" reads at 4.5:1 on its pill; so does "Plays normalized" on the Sample page, with no waveform behind.
  g) to j) the Warp page's words and icon, its cards in a low window, the Note effects heading.
Boxes from the alignment audit, the waveform and the colours from the frame's pixels.

    python3 k593_labels_clear_app.py <gridline-app> <test_song.gridline.json> <outdir>
"""
import array, collections, json, math, os, random, re, shutil, subprocess, sys, wave

app, song, out = sys.argv[1:4]
app, out = os.path.abspath(app), os.path.abspath(out)
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # (the app finds its translations there)
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)
checked = fails = 0


def expect(ok, what):
    global checked, fails
    checked += 1
    if not ok:
        fails += 1
        print('FAIL ' + what)


# A loop that is loud from end to end, so a label over the waveform always has some of it behind.
rate, rng, data = 48000, random.Random(5), array.array('h')
for i in range(int(rate * 2.4)):
    t = i / rate
    v = int(32000 * (0.35 + 0.6 * math.exp(-(t % 0.3) * 14)) * (0.55 * math.sin(2 * math.pi * 110 * t) + 0.45 * rng.uniform(-1, 1)))
    data.extend((v, v))
with wave.open(os.path.join(out, 'Loop.wav'), 'wb') as w:
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(rate)
    w.writeframes(data.tobytes())
with open(song, encoding='utf-8') as f:
    s = json.load(f)
s['channels'].insert(0, {'id': 60, 'name': 'Loop', 'gain': 0.8, 'pan': 0, 'pitch': 0, 'muted': False, 'mixerTrack': 0, 'color': 5219296,
                         'plugin': {'type': 'gl.sampler', 'data': os.path.join(out, 'Loop.wav'), 'params': []}})
s['playlist'] += [{'id': 70 + n, 'kind': 'audio', 'source': 60, 'track': 7, 'start': 1536 * n, 'length': 480, 'pattern': 0, 'gain': 1.0} for n in range(2)]
s['nextId'] = max(100, int(s.get('nextId', 100)))
free = [i for i in range(len(s['tracks'])) if i not in {c['track'] for c in s['playlist']}][:3]
linked = [c for c in s['channels'] if c['id'] != 60][:3]
NAMES = (('Keys', 'Kick drum', True), ('Lead', 'Glockenspiel', False), ('Low', 'Sub', False))  # (track, its channel, locked)
for t, c, (track, channel, lock) in zip(free, linked, NAMES):
    s['tracks'][t].update(name=track, mode=2, channel=c['id'], locked=lock)
    c['name'] = channel
with open(os.path.join(out, 'song.gridline.json'), 'w', encoding='utf-8') as f:
    json.dump(s, f)
s['channels'][0]['plugin']['params'] = [60, 0, 0, 0.3, 1, 0.05, 0, 0, 0, 0, 0, 1, 0, 1, 0, 1]  # (the older Normalize switch on)
with open(os.path.join(out, 'normalized.gridline.json'), 'w', encoding='utf-8') as f:
    json.dump(s, f)


def rows(path):
    if not os.path.exists(path):
        return []
    with open(path, encoding='utf-8') as f:
        return [x.rstrip('\n').split('\t') for x in f][1:]


class Frame:
    def __init__(self, path):
        with open(path, 'rb') as f:
            b = f.read()
        m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', b)
        self.w, self.h, self.b, self.o = int(m[1]), int(m[2]), b, m.end()

    def at(self, x, y):
        i = self.o + (int(y) * self.w + int(x)) * 3
        return tuple(self.b[i:i + 3])


def lum(c):
    v = [(x / 255) / 12.92 if x / 255 <= 0.03928 else ((x / 255 + 0.055) / 1.055) ** 2.4 for x in c]
    return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2]


def ratio(a, b):
    a, b = sorted((lum(a), lum(b)))
    return (b + 0.05) / (a + 0.05)


def run(tag, theme, k, script, frames=44, song='song.gridline.json', lang='en', size=(1440, 900), args=()):
    d = os.path.join(out, tag)
    os.makedirs(os.path.join(d, 'gridline'))
    with open(os.path.join(d, 'gridline', 'settings.json'), 'w') as f:
        f.write('{"format":"gridline-settings","values":{"ui.layoutChosen":true,"ui.layout":"studio"}}')
    shutil.copy(os.path.join(out, song), os.path.join(d, 'song.gridline.json'))
    with open(os.path.join(d, 'in.txt'), 'w') as f:
        f.write('5 toasts clear\n' + script)
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_CONFIG_HOME=d, HOME=d,
               GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, 'sentinel'))
    ppm, tsv = os.path.join(d, 'x.ppm'), os.path.join(d, 'a.tsv')
    r = subprocess.run([app, os.path.join(d, 'song.gridline.json'), '--hidden', '--no-ui-sounds', '--no-update-check', '--size', '%dx%d' % (size[0] * k, size[1] * k),
                        '--ui-scale', str(k), '--fixed-dt', '16', '--frames', str(frames), '--dev-input', os.path.join(d, 'in.txt'), '--screenshot', ppm,
                        '--align-audit', tsv, '--lang', lang, *args] + (['--light'] if theme == 'light' else []), env=env, capture_output=True, text=True, timeout=280, cwd=ROOT)
    frame = Frame(ppm) if os.path.exists(ppm) else None
    if frame:
        os.remove(ppm)
    # (the audit's boxes are in the interface's px: here in the frame's)
    scaled = lambda rs: [[c[0], *(float(v) * k for v in c[1:5]), *c[5:]] for c in rs]
    return frame, scaled(rows(tsv + '.texts.tsv')), scaled(rows(tsv + '.items.tsv')), r.stdout


def box(t):
    return tuple(t[1:5])



blue = lambda c: c[2] - c[0] > 36  # the waveform (the channel is blue; the well, its texts and the button are not)

for theme, k in (('dark', 1), ('light', 1), ('dark', 2), ('light', 2)):
    where = '%s %d %%: ' % (theme, k * 100)
    # ---- the Audio clip window
    frame, texts, items, said = run('clip_%s_%dx' % (theme, k), theme, k, '6 clipeditor dbl 70\n10 clipeditor tab 1\n36 clipeditor geom\n')
    texts = [t for t in texts if t[0].startswith('Audio clip')]
    items = [i for i in items if i[0].startswith('Audio clip')]
    button = max((t for t in texts if t[8] == 'Warp'), key=lambda t: float(t[2]), default=None)  # (its tab is above)
    note = next((t for t in texts if t[8].startswith("thenotes'warp")), None)
    pill = next((t for t in texts if t[8] == 'sharedby2clips'), None)
    edges = re.search(r'clipeditor geom .* wave ([\d.-]+) ([\d.-]+) ([\d.-]+) ([\d.-]+) .* edges ([\d.-]+)', said)
    expect(frame and button and note and pill and edges, where + 'the Warp page is drawn with its button, note, pill and waveform')
    if frame and button and note and pill and edges:
        bx, by, bw, bh = box(button)
        nx, ny, nw, nh = box(note)
        wells = [box(i) for i in items if float(i[1]) <= nx and float(i[1]) + float(i[3]) >= bx + bw and float(i[2]) <= by and float(i[2]) + float(i[4]) >= ny + nh]
        expect(bool(wells), where + 'the well is found')
        x, y, w, h = min(wells, key=lambda b: b[2] * b[3])
        face = min((box(i) for i in items if float(i[1]) <= bx and float(i[2]) <= by and float(i[1]) + float(i[3]) >= bx + bw and float(i[2]) + float(i[4]) >= by + bh),
                   key=lambda b: b[2] * b[3])
        lines = [py for py in range(int(y), int(y + h)) if sum(blue(frame.at(px, py)) for px in range(int(x), int(x + w))) > 2]
        expect(lines and lines[-1] - lines[0] > 60 * k, where + 'the sample\'s waveform is drawn (%d rows)' % len(lines))
        if lines:
            expect(lines[-1] < ny, where + 'a) no waveform behind the note (waveform to %d, note from %d)' % (lines[-1], ny))
            expect(lines[0] >= face[1] + face[3], where + 'd) no waveform behind the Warp button (waveform from %d, button to %d)' % (lines[0], face[1] + face[3]))
        # f) the clip's display: from the card's left edge to its engine half
        own, count = (next((t for t in texts if t[8] == w), None) for w in ('owntempo', '0markers'))
        expect(own and count, where + 'f) "own tempo" and "0 markers" are drawn')
        if own and count:
            ox, oy, ow, oh = box(own)
            cx, cy, cw, ch = box(count)
            pale = lambda c: c[2] - c[0] > 14  # (this waveform is drawn at 45 %)
            behind = sum(pale(frame.at(a, b)) for bx in ((ox, oy, ow, oh), (cx, cy, cw, ch)) for a in range(int(bx[0]), int(bx[0] + bx[2])) for b in range(int(bx[1]), int(bx[1] + bx[3])))
            below = sum(pale(frame.at(a, b)) for a in range(int(ox), int(cx)) for b in range(int(oy + oh), int(oy + oh + 34 * k)))
            expect(behind == 0 and below > 200 * k, where + 'f) no waveform behind them (%d px behind, %d under)' % (behind, below))
        wx, wy, wx1, wy1, start = (float(v) * k for v in edges.groups())
        numbers = [box(t) for t in texts if re.fullmatch(r'-?\d+', t[8]) and wx <= float(t[1]) < wx + 80 * k and wy < float(t[2]) < wy1]
        expect(len(numbers) >= 4, where + 'the level numbers are drawn (%d)' % len(numbers))
        gap = min((max(n[0] - start, start - n[0] - n[2]) for n in numbers), default=-1)
        expect(gap >= 8 * k, where + 'b) the level numbers stand clear of the clip\'s start line (%.1f px)' % gap)
        expect(numbers and max(n[0] + n[2] for n in numbers) < start and max(n[0] for n in numbers) - min(n[0] for n in numbers) < k,
               where + 'b) they stand in one column left of the start line')
        px, py, pw, ph = (int(v) for v in box(pill))
        seen = collections.Counter(frame.at(a, b) for a in range(px, px + pw) for b in range(py, py + ph))
        face = seen.most_common(1)[0][0]
        best = max(ratio(c, face) for c in seen)
        if k == 2:  # (a letter's stem is a whole pixel there)
            expect(best >= 4.5, where + 'e) "shared by 2 clips" reads at 4.5:1 (%.2f)' % best)
    if k == 2:  # ---- the Sample page of a song with the older Normalize switch on
        frame, texts, items, said = run('norm_%s' % theme, theme, k, '6 clipeditor dbl 70\n10 clipeditor tab 2\n', song='normalized.gridline.json')
        text = next((t for t in texts if t[0].startswith('Audio clip') and t[8].startswith('Playsnormalized')), None)
        expect(frame and text, where + 'e) "Plays normalized" is drawn')
        if frame and text:
            px, py, pw, ph = (int(v) for v in box(text))
            seen = collections.Counter(frame.at(a, b) for a in range(px, px + pw) for b in range(py, py + ph))
            face = seen.most_common(1)[0][0]
            expect(max(ratio(c, face) for c in seen) >= 4.5, where + 'e) "Plays normalized" reads at 4.5:1 (%.2f)' % max(ratio(c, face) for c in seen))
            expect(not any(c[2] - c[0] > 14 for c in seen), where + 'e) no waveform behind it')
    # ---- the Playlist's headers
    frame, texts, items, said = run('list_%s_%dx' % (theme, k), theme, k, '6 layout close Channel rack\n')
    texts = [t for t in texts if t[0].startswith('Playlist')]
    for track, channel, lock in NAMES:
        name = next((t for t in texts if t[8] == track), None)
        expect(name is not None, where + 'c) the header of "%s" is drawn' % track)
        if name is None or not frame:
            continue
        x, y, w, h = box(name)
        under = [t[8] for t in texts if y + h < float(t[2]) < y + 40 * k and x - 20 * k < float(t[1]) < x + 90 * k and not re.fullmatch(r'Track\d+', t[8])
                 and t[8] not in [n[0] for n in NAMES]]
        expect(not under or under == [channel.replace(' ', '')], where + 'c) "%s": its channel\'s name is whole or left out (%s)' % (track, under))
        bg = frame.at(x - 1, y - 2 * k)
        cols = [a for a in range(int(x - 18 * k), int(x)) if any(ratio(frame.at(a, b), bg) > 1.6 for b in range(int(y), int(y + h)))]
        gap = x - 1 - cols[-1] if cols else -1
        expect(3 * k <= gap <= 7 * k, where + 'c) "%s": the keyboard glyph stands 4 px before the name (%.1f px)' % (track, gap))

# b) scrolled slowly, 2 px a step, the clip's start line passes through the numbers' column: the column steps to its right
# once and goes back with it, never to and fro; scrolled back, the same way.
for name, step in (('later', 2), ('earlier', -2)):
    frame, texts, items, said = run('scroll_' + name, 'dark', 1, '6 clipeditor dbl 70\n10 clipeditor tab 1\n' + ('13 clipeditor shift 60\n' if step < 0 else '')
                                    + ''.join('%d clipeditor shift %d\n%d clipeditor levels\n' % (16 + 2 * i, step, 17 + 2 * i) for i in range(35)), 100)
    seen = [tuple(float(v) for v in m) for m in re.findall(r'clipeditor levels frame \d+ at ([\d.-]+) width ([\d.-]+) edges ([\d.-]+) [\d.-]+ left ([\d.-]+)', said)]
    expect(len(seen) == 35 and (seen[0][2] - seen[-1][2]) * step > 0, 'b) %s: the view scrolls past the clip\'s start (%d)' % (name, len(seen)))
    if len(seen) == 35:
        expect(min(e for _, _, e, _ in seen) < seen[0][3] and max(e for _, _, e, _ in seen) > seen[0][3] + 24, 'b) %s: the start line crosses the column' % name)
        expect(all(e <= at - 5.5 or e >= at + w + 5.5 for at, w, e, _ in seen), 'b) %s: the line never runs through the numbers' % name)
        moves = [b[0] - a[0] for a, b in zip(seen, seen[1:])]
        jumps = [m for m in moves if abs(m) > 3]
        expect(len(jumps) == 1 and (jumps[0] > 0) == (step > 0), 'b) %s: one step as the line comes to the column (%s)' % (name, jumps))
        expect(all(m * step <= 0 for m in moves if abs(m) <= 3), 'b) %s: then only with the line' % name)
# c) the hint of an instrument track's icon and of its header: translated as one text, the channel's name in it as it is written.
with open(os.path.join(out, 'song.gridline.json'), encoding='utf-8') as f:
    s = json.load(f)
ODD = '100 %s %n %d'
at = next(i for i, t in enumerate(s['tracks']) if t.get('name') == 'Lead')
next(c for c in s['channels'] if c['id'] == s['tracks'][at]['channel'])['name'] = ODD
with open(os.path.join(out, 'odd.gridline.json'), 'w', encoding='utf-8') as f:
    json.dump(s, f)
said = ''
for lang, words in (('en', ('Instrument track', 'select the channel', 'pattern clips only')), ('de', ('Instrumentspur', 'Kanal ausw', 'nur Pattern-Clips'))):
    frame, texts, items, said = run('hint_at_' + lang, 'dark', 1, '6 layout close Channel rack\n', song='odd.gridline.json', lang=lang)
    name = next((t for t in texts if t[8] == 'Lead'), None)
    if name is None:
        expect(False, 'c) %s: the header of "Lead" is drawn' % lang)
        continue
    x, y, w, h = box(name)
    frame, texts, items, said = run('hint_' + lang, 'dark', 1, '6 layout close Channel rack\n10 move %d %d\n16 hint\n20 move %d %d\n26 hint\n'
                                    % (x + 8, y + h / 2 + 26, x + w / 2, y + h / 2), song='odd.gridline.json', lang=lang)
    hints = re.findall(r'^hint frame \d+: (.*)$', said, re.M)
    expect(len(hints) == 2 and all(('%s \u00b7 %s   (' % (words[0], ODD)) in v for v in hints), 'c) %s: the hints name the channel as it is written (%s)' % (lang, hints))
    expect(len(hints) == 2 and words[1] in hints[0] and words[2] in hints[1], 'c) %s: the rest is in the interface\'s language' % lang)
# g) the Warp page's buttons: 6 px and more on both sides of their words, in every language. h) the Warp button's icon stands
# 5 px or more before its word.
LABELS = ('Follow tempo', 'Fit to tempo', 'Half', 'Twice', 'Original', 'Add at transients', 'Quantize to grid', 'Clear', 'Warp')
for lang in ('en', 'de', 'es', 'fr', 'ja', 'pt_BR'):
    word = {}
    if lang != 'en':
        with open(os.path.join(ROOT, 'assets', 'i18n', lang + '.po'), encoding='utf-8') as f:
            word = {m[0]: m[1] for m in re.findall(r'\n\nmsgid "([^"\n]+)"\nmsgstr "([^"\n]+)"', f.read())}
    frame, texts, items, said = run('words_' + lang, 'dark', 2, '6 clipeditor dbl 70\n10 clipeditor tab 1\n', lang=lang)
    texts, items = ([t for t in r if t[0].startswith(('Audio clip', 'Audio-', 'Clip')) or '###Audio clip' in t[0]] for r in (texts, items))
    # a system without a Japanese font (the public CI) draws one "?" for each character: words of one length look the same then,
    # so each is looked for in its own place: the first four in the row of "Rubber Band", the next four under it, Warp over it
    marks = lang == 'ja' and not any(0x3040 <= ord(c) < 0xA000 for t in texts for c in t[8])
    row = next((float(t[2]) for t in texts if t[8] == 'RubberBand'), None)
    for k, label in enumerate(LABELS):
        want = word.get(label, label).replace(' ', '')
        there = texts
        if marks and row is None:
            there = []  # (no row to count from: nothing is taken for found)
        elif marks:
            want = ''.join(c if c.isascii() else '?' for c in want)
            lo, hi = (row - 4, row + 4) if k < 4 else (row + 32, row + 96) if label != 'Warp' else (0, row - 32)
            there = [t for t in texts if lo <= float(t[2]) <= hi]
        t = max((t for t in there if t[8] == want), key=lambda t: float(t[2]) if label == 'Warp' else -float(t[1]), default=None)
        if t is None:
            expect(False, 'g) %s: "%s" (%s) is drawn' % (lang, label, want))
            continue
        x, y, w, h = box(t)
        faces = [b for b in map(box, items) if b[0] <= x + 1 and b[0] + b[2] >= x + w - 1 and b[1] <= y and b[1] + b[3] >= y + h and b[3] < 80]
        x0, _, w0, _ = min(faces, key=lambda b: b[2], default=(x, y, w, h))
        if label != 'Warp':
            expect(x - x0 >= 12 and x0 + w0 - x - w >= 12, 'g) %s: "%s" has 6 px on both sides (%.1f and %.1f)' % (lang, label, (x - x0) / 2, (x0 + w0 - x - w) / 2))
            continue
        bg = frame.at(x - 3, y - 4)
        ink = [a for a in range(int(x) - 30, int(x)) if any(ratio(frame.at(a, b), bg) > 1.6 for b in range(int(y), int(y + h)))]
        expect(ink and 10 <= x - 1 - ink[-1] <= 16, 'h) %s: the icon stands 5 to 8 px before "Warp" (%.1f)' % (lang, (x - 1 - ink[-1]) / 2 if ink else -1))
# i) a low window shows each card's knobs alone. The Sample warp is a waveform: it takes the height that is left, with its
# own Warp button; with no room it is left out and its menu is in the Warp card's, beside what that card does not show.
STRIP = '6 clipeditor dbl 70\n10 clipeditor tab 1\n30 clipeditor strip\n30 warpwave w\n'
WARP_ROWS = ('Follow tempo', 'Fit to tempo', 'Half', 'Twice', 'Original', 'Add at transients', 'Quantize to grid', 'Clear', 'Stretch engine')
for size, whole, room in (((1440, 900), True, True), ((1120, 900), False, True), ((1120, 640), False, True), ((1120, 560), False, False)):
    where = 'i) %d x %d: ' % size
    frame, texts, items, said = run('cards_%d' % size[1] + '_%d' % size[0], 'dark', 1, STRIP, size=size)
    cards = {m[0]: tuple(int(v) for v in m[1:]) for m in re.findall(r'^clipeditor module (\S+) (-?\d+) (-?\d+) (\d+) (\d+) compact (\d)', said, re.M)}
    expect('warp' in cards and cards['warp'][4] == (0 if whole else 1), where + 'the cards are %s (%s)' % ('whole' if whole else 'compact', cards))
    expect(('smpwarp' in cards) == room, where + 'the Sample warp is %s (%s)' % ('there' if room else 'left out', cards))
    if 'smpwarp' in cards:
        x, y, w, h, _ = cards['smpwarp']
        b = re.search(r'^warpwave button ##warpbtn tag w rect (\d+) (\d+) (\d+) (\d+)', said, re.M)
        expect(h >= 100 and y + h <= size[1], where + 'it has height for its waveform and ends in the window (%d high)' % h)
        expect(b and x < int(b[1]) and int(b[3]) < x + w and y < int(b[2]) and int(b[4]) < y + h, where + 'its Warp button is in it (%s)' % (b and b[0]))
        # In the well's corner: as far from its right edge as from its top (the well's own colour around the button).
        if b:
            bx1, by0, my = int(b[3]), int(b[2]), (int(b[2]) + int(b[4])) // 2
            ground = frame.at(bx1 + 2, my)
            right = next((i for i in range(1, 80) if max(abs(p - q) for p, q in zip(frame.at(bx1 + 1 + i, my), ground)) > 4), 80) + 1
            above = next((i for i in range(1, 80) if max(abs(p - q) for p, q in zip(frame.at(int(b[1]) + 9, by0 - 1 - i), ground)) > 4), 80)
            expect(4 <= right <= 9 and abs(right - above) <= 1, where + 'its Warp button sits in the corner (%d px to the right, %d over it)' % (right, above))
        expect(all(y >= c[1] + c[3] or x >= c[0] + c[2] or c[0] >= x + w or c[1] >= y + h for k, c in cards.items() if k != 'smpwarp'), where + 'it is clear of the other cards')
    if whole or 'warp' not in cards:
        continue
    x, y, w, h, _ = cards['warp']
    frame, texts, items, said = run('menu_%d' % size[1], 'dark', 1, STRIP + '34 move %d %d\n36 down 0\n37 up 0\n' % (x + w - 20, y + 16), size=size)
    named = [t[8] for t in texts if t[0].startswith('##Popup')]
    expect(all(any(r == n.replace(' ', '') or r == n for r in named) for n in WARP_ROWS), where + 'the Warp card\'s menu holds what the card does not show (%s)' % named)
    expect(any(r.replace(' ', '') == 'Samplewarp' for r in named) == (not room), where + 'the sample\'s own warp is in the menu when its card is left out (%s)' % named)
# j) the channel window's Note effects heading is in the interface's language.
frame, texts, items, said = run('heading', 'dark', 1, '', lang='de', size=(1440, 1100), args=('--chan', '2:misc'))
expect(any(t[8] == 'NOTENEFFEKTE' for t in texts) and not any(t[8] == 'NOTEEFFECTS' for t in texts), 'j) the heading "Note effects" is translated')
print('%d checks, %d failed' % (checked, fails))
sys.exit(1 if fails or not checked else 0)
