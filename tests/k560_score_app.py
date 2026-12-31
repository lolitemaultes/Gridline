#!/usr/bin/env python3
# Gridline - K-560 S0: the Score window's view and drag, in the app with a real pointer.
#
#   ruler     in song mode a click on the ruler plays the pattern itself from there, as the piano roll's ruler does
#   line      the play line is where the pattern plays in the song, and gone while it does not play; in pattern
#             mode it is at the position, stopped and playing
#   follow    while it plays the view goes along ("Follow playback in the pattern"); switched off it stays
#   drag      a head stays under the pointer: it moves by staff steps in the key
#   grand     dragged from the treble to the bass staff it is on the line under the pointer
#   high      notes far above and below the staff are reached by the wheel
#   zoom      zooming keeps the music in the middle of the view (buttons) or under the pointer (Ctrl+wheel)
#   clef      the clef chosen for one channel is not another's
#   chords    the symbols of a clip trimmed on its left side stand where they are heard (K-574)
#   open      the notes are in view when the window opens and when the channel or the clef changes
#   write     a new note has the chosen value: plain, dotted and triplet, at the place under the pointer
#   erase     the Erase tool takes the clicked note only, one undo step
#   tied      the second head of a tied note is that same note: selected, dragged and shown as one
#   reading   finest value, triplets, exact lengths and the clef change the page, never the notes
#   mode      a key in a mode is named by it
#   number    a triplet's number has two empty rows of pixels before its beam (or the staff), at every zoom
#   python3 k560_score_app.py <gridline-app> <test_song.gridline.json> <out dir>
import json, os, re, shutil, subprocess, sys

APP, DEMO, OUT = sys.argv[1:4]
fails = 0
BAR = 384


def check(ok, what, more=""):
    global fails
    print(("ok - " if ok else "FAIL: ") + what + ("" if ok else "\n   " + str(more)))
    fails += 0 if ok else 1


def run(tag, script, notes, key=None, clips=(0,), settings=None, clef="treble", more=None):
    out = os.path.join(OUT, tag)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "cfg", "home"))
    os.makedirs(os.path.join(out, "cfg", "gridline"))
    d = json.load(open(DEMO))
    s = d.get("song", d)
    s["patterns"][0]["notes"] = {"22": [dict(start=t, length=48, pitch=p, velocity=100) for t, p in notes]}
    s["patterns"][0]["steps"] = {}
    s["playlist"] = [dict(id=900 + i, length=0, pattern=19, start=b * BAR, track=0) for i, b in enumerate(clips)]
    if key:
        s["markers"] = [dict(name="", pos=0, keyRoot=key[0], keyScale=key[1])]
    if more:
        more(s)
    path = os.path.join(out, "song.gridline.json")
    json.dump(d, open(path, "w"))
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write("3 toasts clear\n4 typing off\n5 layout open Score\n" + ("6 parts score clef %s\n" % clef if clef else "") + script)
    json.dump({"format": "gridline-settings", "values": settings or {}}, open(os.path.join(out, "cfg", "gridline", "settings.json"), "w"))
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"), HOME=os.path.join(out, "cfg", "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_DEV_SCORE="1",
               GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_QUIET_WINDOWS="1")
    r = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--edit", "0", "2", "--hide", "rack",
                        "--dev-input", os.path.join(out, "in.txt")], env=env, capture_output=True, text=True, timeout=180)
    with open(os.path.join(out, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    if r.returncode != 0:
        print("FAIL: %s: gridline-app ended with %d" % (tag, r.returncode))
        sys.exit(1)
    return r.stdout


class View:
    def __init__(self, m):
        f = [float(x) for x in m[:10]]
        self.music, self.y0, self.y1, self.x1, self.sx, self.sy, self.lo, self.hi, self.play = f[:9]
        self.mode, self.pos, self.clef, self.key = int(m[9]), float(m[10]), int(m[11]), m[12].strip()


def views(out):
    return [View(m) for m in re.findall(r"score view music (\S+) y (\S+) (\S+) x1 (\S+) scroll (\S+) (\S+) of (\S+) (\S+) play (\S+) mode (\d) pos (\S+) clef (\d) key (.*)", out)]


class Places:  # one dump: where ticks and the play line at them stand (the music is not spaced evenly)
    def __init__(self, block):
        self.p = [(int(t), float(x), float(l)) for t, x, l in re.findall(r"score place (\d+) x (\S+) line (\S+)", block)]

    def of(self, tick, k=1):
        for a, b in zip(self.p, self.p[1:]):
            if a[0] <= tick <= b[0]:
                return a[k] + (b[k] - a[k]) * (tick - a[0]) / (b[0] - a[0])
        return self.p[-1][k]

    def line(self, tick):
        return self.of(tick, 2)

    def at(self, x):
        for a, b in zip(self.p, self.p[1:]):
            if a[1] <= x <= b[1]:
                return a[0] + (b[0] - a[0]) * (x - a[1]) / (b[1] - a[1])
        return -1 if x < self.p[0][1] else self.p[-1][0]


def heads(out):  # per dump: {(start, pitch): (x, y)} (a tied note's first head), the places, the staff space
    res = []
    for block in re.split(r"^score view .*$", out, flags=re.M)[:-1]:
        hs = re.findall(r"score head start (-?\d+) pitch (\d+) sel \d x (\S+) y (\S+) sp (\S+) at (-?\d+)", block)
        at = {}
        for a, b, x, y, _, _ in hs:
            at.setdefault((int(a), int(b)), (float(x), float(y)))
        res.append((at, Places(block), float(hs[0][4]) if hs else 0))
    return res


os.makedirs(OUT, exist_ok=True)
DUMP = "parts score heads"
ONE = [(0, 72), (96, 76), (192, 79)]

# --- where things are
out = run("where", "12 %s\n14 quit discard\n" % DUMP, ONE)
H, px, sp = heads(out)[0]
V = views(out)[0]
check(sorted(H) == ONE, "where: a head for every note", H)

# --- the ruler
x = round(px.line(192))
out = run("ruler", "10 playmode song\n12 seekbeat 9\n14 move %d %d\n16 down 0\n18 up 0\n22 %s\n24 quit discard\n" % (x, V.y0 + 10, DUMP), ONE, clips=(1, 3))
v = views(out)[0]
check(v.mode == 0 and abs(v.pos - 192) < 1, "ruler: a click at beat 3 plays the pattern from its beat 3", (v.mode, v.pos))
check(abs(v.play - x) < 1.5, "ruler: the play line is where the click was", (v.play, x))

# --- the play line in the song: the pattern at bars 2 and 4
out = run("line", "10 playmode song\n12 seekbeat 1\n14 %s\n16 seekbeat 5\n18 %s\n20 seekbeat 9\n22 %s\n24 seekbeat 14\n26 %s\n28 quit discard\n" % (DUMP, DUMP, DUMP, DUMP), ONE, clips=(1, 3))
p = [v.play for v in views(out)]
check(p[0] < 0 and p[2] < 0, "line: no play line in bars 1 and 3, where the pattern does not play", p)
check(abs(p[1] - px.line(96)) < 1.5 and abs(p[3] - px.line(192)) < 1.5, "line: in bars 2 and 4 it is at the pattern's own beat", (p, px.line(96), px.line(192)))

# --- and in pattern mode: at the pattern's start as the window opens, where it is stopped, and moving as it plays
out = run("linepat", "8 playmode pattern\n10 %s\n12 seekbeat 1 seek\n16 %s\n18 tempo 60\n20 startsong\n40 %s\n60 %s\n64 quit discard\n" % (DUMP, DUMP, DUMP, DUMP), ONE, clips=(1,))
v = views(out)
p = [w.play for w in v]
check([w.mode for w in v] == [0] * 4 and abs(p[0] - px.line(0)) < 1.5 and abs(p[1] - px.line(96)) < 1.5,
      "line: in pattern mode, stopped, it is at the start, then at beat 2", ([w.mode for w in v], p, px.line(0), px.line(96)))
check(len({w.pos for w in v[1:]}) == 3 and all(x >= 0 for x in p) and all(abs(w.play - px.line(w.pos)) < 2.5 for w in v[2:]), "line: and it goes with the music as it plays (round the loop)", (p, [w.pos for w in v]))

# --- following: eight bars, played from bar 7
LONG = [(b * BAR, 72) for b in range(8)]
script = "10 playmode pattern\n12 seekbeat 25 seek\n14 %s\n15 tempo 40\n16 startsong\n22 %s\n26 quit discard\n" % (DUMP, DUMP)
v = views(run("follow", script, LONG))
check(v[0].sx == 0 and v[1].sx > 0 and v[1].play > 0, "follow: the view goes to bar 7 as it plays", [(w.sx, w.play) for w in v])
v = views(run("nofollow", script, LONG, settings={"ui.autoScrollPattern": False}))
check(v[1].sx == 0, "follow: switched off, the view stays", [(w.sx, w.play) for w in v])


def drag(n, steps, shift=False, ticks=0):
    h = H0[n]
    s = "%s20 move %d %d\n22 down 0\n" % ("18 mod shift 1\n" if shift else "", round(h[0]), round(h[1]))
    for k in (1, 2, 3, 4):
        s += "%d move %d %d\n" % (22 + 2 * k, round(h[0] + (px.of(n[0] + ticks) - px.of(n[0])) * k / 4), round(h[1] - steps * sp / 2 * k / 4))
    return s + "34 %s\n36 up 0\n%s40 %s\n42 quit discard\n" % (DUMP, "37 mod shift 0\n" if shift else "", DUMP)


# --- dragging in D major: E5 (76) up two steps is G5 (79), up one step F#5 (78)
H0 = H
D = (2, 1)
h0 = heads(run("dkey", "12 %s\n14 quit discard\n" % DUMP, ONE, key=D))[0][0]
shiftx = h0[(96, 76)][0] - H[(96, 76)][0]
H0 = h0
out = run("drag1", drag((96, 76), 1), ONE, key=D)
check((96, 78) in heads(out)[-1][0], "drag: one step up from E in D major is F sharp", sorted(heads(out)[-1][0]))
for steps in (6, -5):
    got = heads(run("dragfar", drag((96, 76), steps), ONE, key=D))[0][0]
    n = [k for k in got if k[0] == 96]
    y = got[n[0]][1] if n else 0
    check(n and abs(y - (h0[(96, 76)][1] - steps * sp / 2)) < 1.5, "drag: %d steps away the head is under the pointer" % steps, (n, y))
got = heads(run("dragshift", drag((96, 76), 1, shift=True), ONE, key=D))[-1][0]
check((96, 78) in got and (96, 76) in got, "drag: with Shift a copy goes, by steps in the key too, and the note stays", sorted(got))

# --- a very high note dragged down onto the staff: the bracket goes on the way, the note stays under the pointer
VERY = [(0, 72), (96, 108)]
hv, pv, _ = heads(run("very0", "12 %s\n14 quit discard\n" % DUMP, VERY))[0]
H0, keep = hv, px
px = pv
out = run("very", drag((96, 108), -14), VERY)
check([(96, 84) in h for h, _, _ in heads(out)] == [True, True], "drag: two octaves down from under a bracket", [sorted(h) for h, _, _ in heads(out)])
px = keep

# --- from the treble staff to the bass staff
hg, _, spg = heads(run("grand0", "12 %s\n14 quit discard\n" % DUMP, [(0, 45), (96, 76)], clef="grand"))[0]
H0, keep = hg, sp
sp = spg
y3 = hg[(0, 45)][1] - 4 * spg / 2  # E3 (52): four steps above A2
got = heads(run("grand", drag((96, 76), (hg[(96, 76)][1] - y3) * 2 / spg), [(0, 45), (96, 76)], clef="grand"))[-1][0]
check((96, 52) in got, "grand: dragged onto the bass staff it is the note of the line under the pointer", sorted(got))
sp = keep

# --- far above and below
FAR = [(0, 72), (96, 120), (192, 20)]
mid = "%d %d" % (V.music + 300, (V.y0 + V.y1) / 2)
out = run("high", "".join("%d parts score zoom in\n" % f for f in range(2, 10)) + "12 move %s\n14 %s\n16 wheel 40\n20 %s\n22 wheel -80\n26 %s\n28 quit discard\n" % (mid, DUMP, DUMP, DUMP), FAR)  # (zoomed in: at the usual size all of it fits)
hh, vv = [h for h, _, _ in heads(out)], views(out)
inside = lambda i, n: vv[i].y0 + 22 < hh[i][n][1] < vv[i].y1
check(inside(0, (0, 72)) and not inside(0, (96, 120)) and not inside(0, (192, 20)), "high: at first the staff is in view, the far notes are not", hh[0])
check(inside(1, (96, 120)), "high: the wheel goes up to the highest note", (hh[1], vv[1].sy))
check(inside(2, (192, 20)), "high: and down to the lowest", (hh[2], vv[2].sy))

# --- zoom: the tick in the middle of the music stays there
z = "10 move %s\n12 wheel -20\n16 %s\n18 " % ("%d %d" % (V.music + 300, V.y0 + 10), DUMP)
out = run("zoom", z + "move 5 5\n20 parts score zoom in\n24 %s\n26 quit discard\n" % DUMP, LONG)
(_, l0, p0), (_, l1, p1) = heads(out)[:2]
a, b = views(out)[:2]
m = (V.music + V.x1) / 2
t0, t1 = l0.at(m), l1.at(m)
check(p1 > p0 * 1.1 and a.sx > 0 and abs(t0 - t1) < 4, "zoom: the button keeps the middle of the view", (p0, p1, t0, t1))
out = run("zoomwheel", z + "mod ctrl 1\n20 wheel 1\n22 mod ctrl 0\n24 %s\n26 quit discard\n" % DUMP, LONG)
(_, l0, p0), (_, l1, p1) = heads(out)[:2]
a, b = views(out)[:2]
t0, t1 = l0.at(V.music + 300), l1.at(V.music + 300)
check(p1 > p0 * 1.05 and abs(t0 - t1) < 4, "zoom: Ctrl+wheel keeps the music under the pointer", (p0, p1, t0, t1))

# --- the clef per channel (Bass for the hat; the perc channel chooses by its own notes, before and after)
sel = "mcp call select {'channels': [%d]}"
out = run("clef", "10 parts score clef bass\n12 %s\n16 %s\n18 %s\n22 %s\n24 %s\n28 %s\n30 quit discard\n" % (sel % 8, DUMP, sel % 3, DUMP, sel % 8, DUMP), ONE, clef=None)
v = views(out)
check([w.clef for w in v] == [5, 1, 5], "clef: Bass chosen for one channel is not the next one's (a kit: the drum staff), and is kept for the first", [w.clef for w in v])

# --- modes
v = views(run("mode", "12 %s\n14 quit discard\n" % DUMP, ONE, key=(2, 5)))
check(v[0].key == "D Dorian", "mode: D Dorian is called D Dorian", v[0].key)

# --- chords over a clip that plays its pattern from bar 2, at the song's bar 2: G there is over the pattern's bar 2
def trimmed(s):
    s["patterns"][0]["bars"] = 2
    s["playlist"][0].update(offset=BAR, length=BAR)
    s["harmony"] = dict(v=1, chords=[dict(id=950, start=0, length=BAR, symbol="C", root=0, quality=""), dict(id=951, start=BAR, length=BAR, symbol="G", root=7, quality="")])


out = run("chords", "12 %s\n14 quit discard\n" % DUMP, [(0, 72), (BAR, 79)], clips=(1,), more=trimmed)
c = dict(re.findall(r"score chord (\S+) x (\S+)", out))
want = heads(out)[0][0][(BAR, 79)][0] - 0.64 * heads(out)[0][2]  # its left edge
check("G" in c and abs(float(c["G"]) - want) < 1.5, "chords: over a trimmed clip a symbol is over the note it sounds with", (c, want))

# --- opening: all the notes when they fit, else the first bar's
def seen(o, i, notes):
    h, v = heads(o)[i][0], views(o)[i]
    return all(n in h and v.music + v.sx - 8 <= h[n][0] < v.x1 and v.y0 + 22 < h[n][1] < v.y1 for n in notes)


HIGH, LATE = [(0, 108), (96, 112), (192, 110)], [(8 * BAR, 72), (8 * BAR + 192, 79), (9 * BAR, 76)]
show = "20 %s\n22 quit discard\n" % DUMP
for clef in ("treble", None):
    out = run("openhigh", show, HIGH, clef=clef)
    check(seen(out, 0, HIGH), "open: notes far above the staff are in view", (heads(out)[0][0], vars(views(out)[0])))
out = run("openlate", show, LATE)
check(seen(out, 0, LATE), "open: notes that begin in bar 9 are in view", (heads(out)[0][0], vars(views(out)[0])))
WIDE = [(8 * BAR, 108), (8 * BAR + 96, 112), (20 * BAR, 24)]
out = run("openwide", show, WIDE)
check(seen(out, 0, WIDE[:2]), "open: when they do not all fit, the first bar's are", (heads(out)[0][0], vars(views(out)[0])))
mid = "%d %d" % (V.music + 300, (V.y0 + V.y1) / 2)
out = run("openback", "18 %s\n20 move %s\n22 wheel -80\n26 %s\n28 %s\n32 %s\n36 %s\n38 quit discard\n" % (DUMP, mid, DUMP, sel % 8, sel % 3, DUMP), HIGH + [(4 * BAR, 20)])
check((views(out)[1].sx, views(out)[1].sy) != (views(out)[0].sx, views(out)[0].sy) and seen(out, 2, HIGH), "open: scrolled away, another channel and back: in view again", [(w.sx, w.sy) for w in views(out)])

# --- writing: the chosen value, at the place under the pointer (the space of A4, the line of B4)
def lens(o):  # every "notes" answer: {(start, pitch): length}
    return [{(int(a), int(c)): int(b) for a, b, c in re.findall(r"note \d+ start (-?\d+) len (\d+) pitch (\d+)", m.group(1))}
            for m in re.finditer(r"^notes frame \d+: .*\n((?:  note .*\n)*)", o, re.M)]


click = lambda f, x, y: "%d move %d %d\n%d down 0\n%d up 0\n" % (f, round(x), round(y), f + 2, f + 3)
press = lambda f, name: "%d atitem \"%s\"\n%d down 0\n%d up 0\n" % (f, name, f + 2, f + 3)
WIDEWIN = "7 windowat Score 20 60\n8 move 918 378\n9 down 0\n10 move 1100 500\n11 move 1118 528\n12 up 0\n"
BASE = [(0, 72), (BAR, 72)]
base = run("write0", WIDEWIN + "16 %s\n18 quit discard\n" % DUMP, BASE)
hw, pw, sw = heads(base)[0]
b4 = hw[(0, 72)][1] + sw / 2
for tag, names, tick, length in (("half", ("Half note",), 192, 192), ("quarter", ("Quarter note",), 96, 96), ("sixteenth", ("Sixteenth note",), 72, 24),
                                 ("dotted", ("Quarter note", "Write dotted notes"), 96, 144), ("triplet", ("Eighth note", "Write triplets"), 128, 32)):
    s = WIDEWIN + press(14, "Write notes: a click on the staff")
    for k, n in enumerate(names):
        s += press(20 + 6 * k, n)
    got = lens(run("write", s + click(40, pw.of(tick), b4) + "46 notes\n48 undo\n51 notes\n53 quit discard\n", BASE))
    check(got and got[0].get((tick, 71)) == length and len(got[0]) == 3, "write: a %s note" % tag, got)
    check(got and sorted(got[-1]) == BASE, "write: undo takes it out again", got)

# --- erasing
out = run("erase", "10 parts score tool erase\n" + click(12, *H[(96, 76)]) + "18 notes\n20 undo\n23 notes\n25 quit discard\n", ONE)
check([sorted(x) for x in lens(out)] == [[n for n in ONE if n != (96, 76)], ONE], "erase: the clicked note goes, undo brings it back", lens(out))


# --- a note tied over the bar line: two heads, one note
def longer(s):
    s["patterns"][0]["notes"]["22"][1]["length"] = 192


TIED, LEN0 = [(0, 72), (BAR - 96, 76)], lens(run("len0", "12 notes\n14 quit discard\n", ONE))[0][(0, 72)]
out = run("tied", "12 %s\n14 quit discard\n" % DUMP, TIED, more=longer)
two = [(float(x), float(y)) for a, x, y in re.findall(r"score head start (\d+) pitch 76 sel \d x (\S+) y (\S+)", out)]
check(len(two) == 2 and two[1][0] > two[0][0] and two[0][1] == two[1][1], "tied: a note over the bar line has two heads", two)
if len(two) == 2:
    x, y = two[1]
    out = run("tieddrag", "10 move %d %d\n12 down 0\n14 move %d %d\n16 move %d %d\n18 up 0\n20 %s\n22 notes\n24 quit discard\n" %
              (x, y, x, y - sp / 4, x, round(y - sp), DUMP), TIED, more=longer)
    check(lens(out) == [{(0, 72): LEN0, (BAR - 96, 79): 192}], "tied: the second head dragged up moves the whole note", lens(out))
    check(len(re.findall(r"pitch 79 sel 1", out)) == 2, "tied: and both heads show as selected")

# --- the reading: the page only
MIX = [(0, 72), (32, 74), (64, 76), (100, 79), (200, 71)]
out = run("reading", WIDEWIN + "14 notes\n16 %s\n" % DUMP + "".join("%d %s\n%d %s\n" % (18 + 4 * k, c, 20 + 4 * k, DUMP) for k, c in enumerate(
    ("parts score quant 4", "parts score quant 32", "parts score triplets off", "parts score exact on", "parts score clef bass", "parts score clef grand"))) + "50 notes\n52 quit discard\n", MIX)
got = lens(out)
check(len(got) == 2 and got[0] == got[1] and sorted(got[0]) == MIX, "reading: the notes stay as they are", got)
pages = [sorted(h.items()) for h, _, _ in heads(out)]
check(len(pages) == 7 and all(a != b for a, b in zip(pages, pages[1:])), "reading: each choice changes the page", [a != b for a, b in zip(pages, pages[1:])])

# --- finest value Auto: thirty-seconds are written where the music is drawn on them, not for a loose recording
for tag, ns, want in (("thirty-seconds", [(0, 72), (12, 74), (24, 76), (36, 77), (96, 79)], 5), ("sixteenths", [(0, 72), (24, 74), (48, 76)], 3)):
    o = run("auto", "12 %s\n13 parts score state\n14 quit discard\n" % DUMP, ns)
    at = {}  # each note's first head
    for m in re.findall(r"score head start (\d+) .* at (\d+)", o):
        at.setdefault(int(m[0]), int(m[1]))
    check(at == {n[0]: n[0] for n in ns}, "auto: %s each stand at their own place" % tag, at)
o = run("autoloose", "12 %s\n14 quit discard\n" % DUMP, [(1, 72), (12, 74), (49, 76), (95, 77)])
at = [int(m) for m in re.findall(r"score head start \d+ .* at (\d+)", o)]
check(all(t % 24 == 0 for t in at), "auto: loosely played notes are written in sixteenths", at)

# --- the number of a triplet, on the drawn pixels
TRIPLETS = [(b * BAR + k * 96 + i * 32, 32, p) for b, k, ps in (
    (0, 0, (76, 79, 83)), (0, 1, (83, 79, 76)), (0, 2, (60, 64, 67)), (0, 3, (67, 64, 60)), (1, 0, (72, 72, 72)), (1, 1, (64, 64, 64)), (1, 2, (84, 88, 91)),
    (1, 3, (65, 62, 69))) for i, p in enumerate(ps)] + [(2 * BAR + a, l, p) for a, l, p in ((0, 32, 76), (32, 32, 74), (64, 32, 71), (0, 96, 67), (96, 32, 71), (128, 32, 74), (160, 32, 76), (96, 96, 67))]


def triplets(s):
    s["patterns"][0]["notes"] = {"22": [dict(start=a, length=l, pitch=p, velocity=100) for a, l, p in TRIPLETS]}


def gaps(shot, block):  # per number: the empty rows between it and the next ink towards its notes
    f = open(shot, "rb").read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", f)
    w, px = int(m[1]), f[m.end():]
    lum = lambda x, y: sum(px[3 * (y * w + x):3 * (y * w + x) + 3])
    res = []
    for up, x, half, y in re.findall(r"score tuplet 3 up (\d) x (\S+) half (\S+) y (\S+)", block):
        x, half, y, d = float(x), float(half), int(float(y)), 1 if up == "1" else -1
        cols = range(int(x - half - 1), int(x + half + 2))
        around = [lum(c, r) for c in cols for r in range(y - 25, y + 26)]
        paper = max(set(around), key=around.count)
        used = lambda r: any(abs(lum(c, r) - paper) > 60 for c in cols)  # (of about 600 between paper and ink)
        r = y
        while used(r) and abs(r - y) < 40:
            r += d
        n = 0  # (also when nothing clear is found: it runs into the next ink)
        while n < 40 and not used(r):
            r, n = r + d, n + 1
        res.append(n if n < 40 else 0)
    return res


for mode in ("light", "dark"):
    script = ""
    for k in range(7):  # the first size, then a press of the zoom button each
        script += "%d %s\n%d shot \"%s\"\n%d parts score zoom out\n" % (12 + 4 * k, DUMP, 12 + 4 * k, os.path.join(OUT, "zoom%d.ppm" % k), 14 + 4 * k)
    o = run("number", script + "42 quit discard\n", ONE, settings={"theme.mode": mode}, more=triplets)
    blocks = o.split("score view ")[:7]
    sizes = [re.findall(r"score tuplet .* sp (\S+)", b)[:1] for b in blocks]
    got = [gaps(os.path.join(OUT, "zoom%d.ppm" % k), b) for k, b in enumerate(blocks)]
    check(sizes[-1] == ["5.00"] and all(len(g) == 10 for g in got) and min(min(g) for g in got) >= 2, "number: two empty rows before the beam at every zoom, %s" % mode, list(zip(sizes, got)))

print("all checks passed" if not fails else "%d checks failed" % fails)
sys.exit(1 if fails else 0)
