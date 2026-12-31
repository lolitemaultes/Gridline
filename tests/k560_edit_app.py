#!/usr/bin/env python3
# Gridline - K-560: writing and editing in the Score window as in the piano roll, in the app with a real pointer and real
# keys (what the first round of trying it out ran into).
#
#   chord     with the Write tool a click a second, a third or a fifth from a note adds the chord's note
#   on        there is always an empty bar after the last note, and a click in it writes there
#   wheel     the wheel goes along the music when next to nothing is above or below to see
#   keys      the piano roll's keys work on the selected notes: arrows, copy, paste, cut, duplicate, all, none, tools
#   menu      the Edit menu's commands take the Score's notes, not another window's
#   cancel    Esc during a drag puts the note back
#   tie, ledger   a tie tapers alike at both ends; a chord's short lines are not darker
#   edge      no sign is cut at the clefs or at the right: the music fades there
#   ghost     with the Write tool the note shows under the pointer before the click, not while playing or dragging
#   land      a click lands on the beat, with Alt on the finest grid
#   box       a drag over empty space selects with a box, Shift adds
#   erase     the eraser, and the right button with any tool, take every note they pass and no other
#   copy, free, group   Shift+drag copies the selected notes, Alt+drag is off the grid, as in the piano roll; a group goes together
#   menu rows   a step in the key, transposing, note properties and mute from the Score's menu
#   length, sign   the toolbar's lengths and signs change the selected notes in one undo step
#   bar, end, zoom, metre, bar lines   the scrollbar, the pattern's end in the ruler, View > Zoom in, the time signature, the end's ink
# It comes in parts, a test for each, so that none is slow; without part: it is all of them.
#   part:write    writing, the keys, a drag, the edges, ties and short lines
#   part:drag     the note under the pointer, the box, the eraser, lengths and signs, copies, groups
#   part:menu     the menu's commands, narrow windows, the scrollbar, the ruler, zoom, the signature and the bar lines
#   python3 k560_edit_app.py <gridline-app> <test_song.gridline.json> <out dir> [part:<name>]
import json, os, re, shutil, subprocess, sys

APP, DEMO, OUT = sys.argv[1:4]
PART = sys.argv[4].split(":")[1] if len(sys.argv) > 4 else ""
if PART not in ("", "write", "drag", "menu"):
    sys.exit("no such part: " + PART)
fails = 0
BAR = 384


def wanted(*parts):
    return not PART or PART in parts


def check(ok, what, more=""):
    global fails
    print(("ok - " if ok else "FAIL: ") + what + ("" if ok else "\n   " + str(more)))
    fails += 0 if ok else 1


def run(tag, script, notes, key=None, clips=(0,), settings=None, clef="treble", more=None, scale=1):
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
    r = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "%dx%d" % (1440 * scale, 900 * scale), "--ui-scale", str(scale), "--edit", "0", "2", "--hide", "rack",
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
N = [(0, 72), (96, 76), (192, 79), (288, 77)]


def songs(o):  # every "notes" answer: {(start, pitch): length}
    return [{(int(a), int(c)): int(b) for a, b, c in re.findall(r"note \d+ start (-?\d+) len (\d+) pitch (\d+)", m.group(1))}
            for m in re.finditer(r"^notes frame \d+: .*\n((?:  note .*\n)*)", o, re.M)]


def click(f, x, y, b=0):
    return "%d move %d %d\n%d down %d\n%d up %d\n" % (f, round(x), round(y), f + 2, b, f + 3, b)


def key(f, k, m=""):
    return "%d sdlkey %s down %s\n%d sdlkey %s up %s\n" % (f, k, m, f + 1, k, m)


END = "%d notes\n%d quit discard\n"
base = run("base", "12 %s\n16 quit discard\n" % DUMP, N)
H, px, sp = heads(base)[0]
V = views(base)[0]
x, y = H[(96, 76)]

LONG = [(i * 48, 60 + (i * 7) % 25) for i in range(64)]
ALL = key(10, "a", "ctrl")
item = lambda f, n: "%d atitem \"%s\"\n%d down 0\n%d up 0\n" % (f, n, f + 2, f + 3)


def pixels(path):
    d = open(path, "rb").read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", d)
    return int(m.group(1)), d[m.end():]


if wanted("write"):
    # --- a chord's notes (E5 is there: F5, G5 and B5; a click on the head itself adds nothing)
    for name, up, pitch in (("second", 1, 77), ("third", 2, 79), ("fifth", 4, 83), ("fourth down", -3, 71), ("same", 0, 76)):
        got = songs(run("chord_" + name.replace(" ", "_"), "10 parts score tool draw\n" + click(12, x, y - up * sp / 2) + END % (20, 24), N))
        check(got and sorted(got[0]) == sorted(set(N) | {(96, pitch)}), "chord: a click a %s away" % name, got)

    # --- writing on: two full bars, and the third is there to click in
    TWO = [(t * 96, 72) for t in range(8)]
    b = run("on0", "12 %s\n16 quit discard\n" % DUMP, TWO)
    _, p2, _ = heads(b)[0]
    check(p2.p[-1][0] >= 2 * BAR + BAR - 48, "on: an empty bar after two full ones", p2.p[-1])
    got = songs(run("on1", "10 parts score tool draw\n" + click(12, p2.of(2 * BAR), H[(0, 72)][1]) + END % (20, 24), TWO))
    check(got and (2 * BAR, 72) in got[0], "on: and a click in it writes at its start", got)

    # --- the wheel
    v = views(run("wheel", "12 move %d %d\n14 wheel -2\n18 %s\n22 quit discard\n" % (V.music + 200, (V.y0 + V.y1) / 2, DUMP), LONG, clef=None))[0]
    check(v.sx > 40, "wheel: it goes along the music", (v.sx, v.sy, v.lo, v.hi))

    # --- the keys
    SEL = click(12, x, y)
    REST = [n for n in N if n != (96, 76)]
    for name, ks, want in (("up: a semitone", [("up", "")], REST + [(96, 77)]), ("down", [("down", "")], REST + [(96, 75)]),
                           ("Shift+up: an octave", [("up", "shift")], REST + [(96, 88)]), ("Delete", [("delete", "")], REST),
                           ("Ctrl+A, up", [("a", "ctrl"), ("up", "")], [(t, p + 1) for t, p in N]), ("Ctrl+A, Ctrl+D, up: nothing", [("a", "ctrl"), ("d", "ctrl"), ("up", "")], N),
                           ("Ctrl+X", [("x", "ctrl")], REST), ("Ctrl+Z after up", [("up", ""), ("z", "ctrl")], N)):
        s, f = SEL, 18
        for k, m in ks:
            s += key(f, k, m)
            f += 4
        got = songs(run("key_" + re.sub(r"\W+", "_", name), s + END % (f + 2, f + 6), N))
        check(got and sorted(got[0]) == sorted(want), "keys: " + name, got)
    got = songs(run("key_move", SEL + key(18, "right") + "22 notes\n" + key(24, "left") + key(28, "left") + END % (32, 36), N))
    at = [sorted(set(g) - set(REST)) for g in got]
    check(len(at) == 2 and all(len(g) == 1 for g in at) and at[0][0][0] > 96 > at[1][0][0] and at[0][0][0] - 96 == 96 - at[1][0][0], "keys: right and left move it by the grid", at)
    got = songs(run("key_paste", SEL + key(18, "c", "ctrl") + key(22, "v", "ctrl") + END % (28, 32), N))
    check(got and len(got[0]) == 5 and [p for t, p in got[0] if (t, p) not in N] == [76], "keys: Ctrl+C and Ctrl+V: once more after it", got)
    got = songs(run("key_dup", SEL + key(18, "b", "ctrl") + END % (28, 32), N))
    check(got and len(got[0]) == 5, "keys: Ctrl+B duplicates it", got)
    out = run("key_tools", SEL + key(18, "p") + "22 parts score state\n" + key(24, "d") + "28 parts score state\n" + key(30, "e") + "34 parts score state\n38 quit discard\n", N)
    check(re.findall(r"score clef .* tool (\d)", out) == ["1", "2", "0"], "keys: P, D and E choose the tools", re.findall(r"score clef .*", out))

    # --- the Edit menu after the playlist was the last window worked in
    got = songs(run("menu", "8 focus Playlist\n" + SEL + click(18, 96, 24) + click(26, 131, 229) + END % (34, 38), N))
    check(got and sorted(got[0]) == sorted(REST), "menu: Edit > Delete takes the Score's note", got)

    # --- a drag, and Esc
    s = "12 move %d %d\n14 down 0\n16 move %d %d\n18 move %d %d\n20 notes\n" % (x, y, x, y - 8, x, y - 2 * sp)
    got = songs(run("cancel", s + key(22, "escape") + "26 notes\n28 up 0\n" + END % (32, 36), N))
    check(len(got) == 3 and sorted(got[0]) != sorted(N) and sorted(got[1]) == sorted(got[2]) == sorted(N), "cancel: Esc puts the note back, and the release leaves it there", got)

    # --- the edges: scrolled so that a head stands across the clefs' edge, the column just right of it has only the lines
    QUARTERS = [(i * 96, 76) for i in range(48)]
    b = run("edge0", "12 %s\n16 quit discard\n" % DUMP, QUARTERS)
    he, _, _ = heads(b)[0]
    ve = views(b)[0]


    def column(path, x, y0, y1):  # the brightest step between two neighbours in one column: how hard something stands out there
        d = open(path, "rb").read()
        m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", d)
        w = int(m.group(1))
        px = d[m.end():]
        return [sum(px[(yy * w + x) * 3:(yy * w + x) * 3 + 3]) for yy in range(y0, y1)]


    s = "10 move %d %d\n" % (ve.music + 200, ve.y0 + 10)
    f = 12
    for k in range(11):  # eleven places: the wheel's step is 40 px, a quarter 45.7
        s += "%d wheel -1\n%d shot \"%s\"\n" % (f, f + 3, os.path.join(OUT, "edge%d.ppm" % k))
        f += 6
    out = run("edge", s + "%d %s\n%d quit discard\n" % (f, DUMP, f + 4), QUARTERS)
    yh = round(he[(0, 76)][1])
    cut = []
    for k in range(11):
        p = os.path.join(OUT, "edge%d.ppm" % k)
        for side, cx in (("left", round(ve.music) + 0), ("right", round(ve.x1) - 2)):
            # a head (E5) stands in the space between the two top lines: that space is empty at the very edge
            c = column(p, cx, yh - 1, yh + 2)
            g = column(p, cx, round(ve.y0) + 40, round(ve.y0) + 43)
            if max(abs(a - b) for a, b in zip(c, g)) > 90:
                cut.append((k, side, c, g))
    check(not cut, "edge: no head is cut at the edges", cut)


    # --- a tie: both ends taper alike (G5 over the bar line, its tie in the free space above)
    def tied(s):
        s["patterns"][0]["notes"]["22"][0]["length"] = 192


    shot = os.path.join(OUT, "tie.ppm")
    out = run("tie", "8 playmode pattern\n10 seekbeat 0\n12 move 5 5\n14 %s\n16 shot \"%s\"\n20 quit discard\n" % (DUMP, shot), [(BAR - 96, 79)], more=tied)
    two = [(float(x), float(y)) for x, y in re.findall(r"score head start \d+ pitch 79 sel \d x (\S+) y (\S+)", out)]
    check(len(two) == 2, "tie: two heads", two)
    if len(two) == 2:
        (xa, ya), (xb, _) = two
        ink = []
        for cx in range(round(xa) + 3, round(xb) - 2):
            c = column(shot, cx, round(ya - 1.9 * sp), round(ya - 0.62 * sp))
            ink.append(sum(abs(v - c[0]) for v in c) if cx else 0)
        on = [k for k, v in enumerate(ink) if v > 60]
        a, b = sum(ink[on[0]:on[0] + 8]), sum(ink[on[-1] - 7:on[-1] + 1])  # (as many columns as even out where the ends fall between pixels)
        check(abs(a - b) < 0.3 * max(a, b), "tie: both ends taper alike", (a, b, ink))

    # --- the short lines off the staff: a chord's are as dark as one note's
    shot = os.path.join(OUT, "ledger.ppm")
    out = run("ledger", "8 playmode pattern\n10 seekbeat 3\n12 move 5 5\n14 %s\n16 shot \"%s\"\n20 quit discard\n" % (DUMP, shot), [(0, 57), (0, 60), (96, 57)])
    hl, _, _ = heads(out)[0]
    yl = hl[(0, 60)][1]  # C4 stands on the first of them
    chord, single = [column(shot, round(hl[(t, 57)][0] - 0.85 * sp), round(yl) - 3, round(yl) + 4) for t in (0, 96)]
    check(chord == single and max(chord) - min(chord) > 60, "ledger: a chord's short lines are as dark as one note's", (chord, single))

# --- the window without and with the note under the pointer, for both parts below
if wanted("drag", "menu"):
    yg = y + 5 * sp / 2  # G4
    late = px.of(96 + 20)
    over = "12 move %d %d\n" % (round(late), round(yg))
    s0, s1 = os.path.join(OUT, "ghost0.ppm"), os.path.join(OUT, "ghost1.ppm")
    run("ghost_shot", "10 parts score tool draw\n12 move 5 5\n16 shot \"%s\"\n" % s0 + over.replace("12 ", "18 ") + "24 shot \"%s\"\n28 quit discard\n" % s1, N)

if wanted("drag"):
    # --- the note under the pointer (E5 at beat 2 is there; G4 is not) and where a click puts it
    def ghosts(o):
        return [(int(t), int(p), float(gx), float(gy)) for t, p, gx, gy in re.findall(r"score ghost at (\d+) pitch (\d+) x (\S+) y (\S+)", o)]


    g = ghosts(run("ghost", "10 parts score tool draw\n" + over + "16 %s\n20 quit discard\n" % DUMP, N))
    check(len(g) == 1 and g[0][:2] == (96, 67) and abs(g[0][2] - x) < 1.5 and abs(g[0][3] - yg) < 1.5, "ghost: it shows at the beat, on its line", (g, x, yg))
    o = run("ghost_not", over + "14 %s\n16 parts score tool draw\n" % DUMP + "18 move %d %d\n20 %s\n" % (round(x), round(y), DUMP) + over.replace("12 ", "22 ") +
            "23 mod alt 1\n25 %s\n26 mod alt 0\n27 playmode pattern\n28 key space\n34 %s\n40 quit discard\n" % (DUMP, DUMP), N)
    v = views(o)
    check(len(v) == 4 and [q[0] for q in ghosts(o)] == [120], "ghost: not with Select, on a note or while playing; with Alt on the finest grid", ghosts(o))


    def ink(path, cx, cy, r=2):
        w, d = pixels(path)
        return [sum(d[(yy * w + xx) * 3:(yy * w + xx) * 3 + 3]) for yy in range(round(cy) - r, round(cy) + r) for xx in range(round(cx) - r, round(cx) + r)]


    a, b = ink(s0, x, yg), ink(s1, x, yg)
    check(sum(abs(p - q) for p, q in zip(a, b)) / len(a) > 60, "ghost: and is drawn there", (a, b))
    for name, extra, at in (("beat", "", 96), ("Alt", "11 mod alt 1\n", 120)):
        got = songs(run("land_" + name, "10 parts score tool draw\n" + extra + click(12, late, yg) + END % (20, 24), N))
        check(got and sorted(got[0]) == sorted(N + [(at, 67)]), "land: a click a little late, %s" % name, got)
    HALF = "8 atitem \"Half note\"\n10 down 0\n11 up 0\n"
    got = songs(run("land_half", "6 parts score tool draw\n" + HALF + click(14, late, yg) + END % (20, 24), N))
    check(got and got[0].get((96, 67)) == 192, "land: a half note may start on beat 2", got)

    # --- the box: from left of beat 2 above the staff to right of beat 3 below it
    top, low = min(h[1] for h in H.values()) - 2 * sp, max(h[1] for h in H.values()) + 2 * sp
    sweep = "%d move %d %d\n%d down 0\n%d move %d %d\n%d move %d %d\n%d shot \"%s\"\n%d up 0\n"


    def boxed(f, a, b, shot):
        m = (a[0] + b[0]) / 2, (a[1] + b[1]) / 2
        return sweep % ((f, round(a[0]), round(a[1]), f + 2, f + 3) + tuple(map(round, m)) + (f + 4,) + tuple(map(round, b)) + (f + 6, os.path.join(OUT, shot), f + 8))


    def chosen(o):  # per dump: the selected notes
        return [sorted({(int(a), int(b)) for a, b, k in re.findall(r"score head start (-?\d+) pitch (\d+) sel (\d)", block) if k == "1"}) for block in re.split(r"^score view .*$", o, flags=re.M)[:-1]]


    x3 = H[(192, 79)][0]
    a, b = (x - 2 * sp, top), (x3 + 2 * sp, low)
    o = run("box", boxed(12, a, b, "box.ppm") + "24 %s\n28 quit discard\n" % DUMP, N)
    check(chosen(o) == [[(96, 76), (192, 79)]], "box: the notes in it are selected", chosen(o))
    s2 = os.path.join(OUT, "box.ppm")
    mid = (x + x3) / 2, top + 5
    check(sum(abs(p - q) for p, q in zip(ink(s0, *mid), ink(s2, *mid))) > 100, "box: and it is drawn", (ink(s0, *mid), ink(s2, *mid)))
    o = run("box_shift", click(10, *H[(0, 72)]) + "16 mod shift 1\n" + boxed(18, a, b, "box2.ppm") + "28 mod shift 0\n30 %s\n34 quit discard\n" % DUMP, N)
    check(chosen(o) == [[(0, 72), (96, 76), (192, 79)]], "box: Shift adds to what was selected", chosen(o))

    # --- the eraser: a sweep along beats 2 and 3, one move event between two frames; a click a third away takes nothing
    def swept(f, button, pts):
        s = "%d move %d %d\n%d down %d\n" % (f, round(pts[0][0]), round(pts[0][1]), f + 2, button)
        for k, q in enumerate(pts[1:]):
            s += "%d move %d %d\n" % (f + 4 + 2 * k, round(q[0]), round(q[1]))
        return s + "%d up %d\n" % (f + 6 + 2 * len(pts), button)


    way = [(x - 20, y), (x, y), (x3, H[(192, 79)][1]), (x3 + 20, H[(192, 79)][1])]
    left = sorted([(0, 72), (288, 77)])
    for name, tool, button in (("eraser", "erase", 0), ("right button", "select", 1), ("right button with Write", "draw", 1)):
        got = songs(run("erase_" + name.replace(" ", "_"), "10 parts score tool %s\n" % tool + swept(12, button, way) + "32 notes\n" + key(34, "z", "ctrl") + END % (40, 44), N))
        check(len(got) == 2 and sorted(got[0]) == left and sorted(got[1]) == sorted(N), "erase: %s: every note passed, back with one undo" % name, got)
    def pair(s):  # a dotted eighth and a sixteenth under one beam, the last note a rest away
        s["patterns"][0]["notes"] = {"22": [dict(start=0, length=72, pitch=71, velocity=100), dict(start=72, length=24, pitch=72, velocity=100), dict(start=192, length=96, pitch=72, velocity=100)]}


    o = run("stub0", "12 %s\n16 quit discard\n" % DUMP, N, more=pair)
    sh = heads(o)[0][0]
    q = sh[(72, 72)]
    shot = os.path.join(OUT, "stub.ppm")
    run("stub1", "10 parts score tool erase\n" + swept(12, 0, [(q[0], q[1] + 1), q]).rsplit("\n", 2)[0] + "\n24 move 5 5\n28 shot \"%s\"\n32 up 0\n36 quit discard\n" % shot, N, more=pair)
    w, d = pixels(shot)
    edge = [round(q[0] - 0.52 * sp) - 4, round(sh[(0, 71)][0] - 0.52 * sp) + 20]  # stems down: a place in the half beam, and one left of it
    cols = [[max(sum(d[(yy * w + xx) * 3:(yy * w + xx) * 3 + 3]) for yy in range(round(q[1] + a * sp), round(q[1] + b * sp))) for a, b in ((2.0, 2.4), (2.55, 4.6))] for xx in edge]
    check(cols[0][0] < 500 and cols[0][1] > 560 and cols[1][1] > 560, "erase: a sixteenth's half beam goes faint with it, the beam stays", cols)
    got = songs(run("erase_near", "10 parts score tool erase\n" + click(12, x, y - sp) + END % (20, 24), N))
    check(got and sorted(got[0]) == sorted(N), "erase: a click a third away takes nothing", got)
    got = songs(run("erase_esc", "10 parts score tool erase\n" + swept(12, 0, way).rsplit("\n", 2)[0] + "\n" + key(24, "escape") + "28 up 0\n" + END % (32, 36), N))
    check(got and sorted(got[0]) == sorted(N), "erase: Esc keeps them", got)

    # --- lengths and signs of the selected notes
    got = songs(run("length", click(12, x, y) + item(18, "Quarter note") + "26 notes\n" + item(28, "Write dotted notes") + "36 notes\n" + key(38, "z", "ctrl") + END % (44, 48), N))
    check(len(got) == 3 and got[0][(96, 76)] == 96 and got[1][(96, 76)] == 144 and got[2][(96, 76)] == 96 and all(g[(0, 72)] == 48 for g in got), "length: the buttons change the selected note only", got)
    got = songs(run("length_all", click(6, x, y) + ALL + item(18, "Half note") + "26 notes\n" + key(28, "z", "ctrl") + END % (34, 38), N))
    check(len(got) == 2 and set(got[0].values()) == {192} and set(got[1].values()) == {48}, "length: all of them, back with one undo", got)
    o = run("sign", click(12, x, y) + item(18, "Make the selected notes flat") + "26 notes\n" + item(28, "Make the selected notes natural") + "36 notes\n" + key(38, "z", "ctrl") + END % (44, 48), N)
    got = [sorted(set(g) - set(N) | ({(96, 76)} & set(g))) for g in songs(o)]
    check(got == [[(96, 75)], [(96, 76)], [(96, 75)]], "sign: flat, natural, and one undo", got)
    got = songs(run("sign_key", click(12, x, y) + item(18, "Make the selected notes natural") + END % (26, 30), [(0, 71), (96, 77)], key=(7, 1)))
    check(got and sorted(got[0]) == [(0, 71), (96, 77)], "sign: natural on a natural stays", got)

    # --- Shift+drag copies, Alt+drag is free of the grid (the piano roll's ways)
    def pull(f, to, up, mod="", at=(96, 76), back=False, end=True):  # drag the note at `at` to the tick `to`, `up` steps
        hx, hy = H[at]
        tx, ty = hx + px.of(to) - px.of(at[0]), hy - up * sp / 2
        pts = [(hx + (tx - hx) * k / 4, hy + (ty - hy) * k / 4) for k in range(5)] + ([(hx, hy)] * 2 if back else [])
        o = "%d move %d %d\n" % (f, round(hx), round(hy)) + ("%d mod %s 1\n" % (f + 1, mod) if mod else "") + "%d down 0\n" % (f + 2)
        o += "".join("%d move %d %d\n" % (f + 4 + 2 * k, round(a), round(b)) for k, (a, b) in enumerate(pts))
        return o + ("%d up 0\n" % (f + 22) + ("%d mod %s 0\n" % (f + 23, mod) if mod else "") if end else "")
    Z = key(42, "z", "ctrl")
    got = songs(run("copy_one", pull(10, 96, 2, "shift") + "38 notes\n" + Z + END % (48, 52), N))
    check(len(got) == 2 and sorted(got[0]) == sorted(N + [(96, 79)]) and sorted(got[1]) == sorted(N), "copy: Shift+drag up leaves the note and adds the copy, one undo", got)
    o = run("copy_time", pull(10, 240, 0, "shift") + "38 %s\n42 quit discard\n" % DUMP, N)
    check(chosen(o) == [[(240, 76)]] and sorted(heads(o)[0][0]) == sorted(N + [(240, 76)]), "copy: along the music, and the copy is what is selected", (chosen(o), sorted(heads(o)[0][0])))
    got = songs(run("copy_all", click(6, x, y) + key(11, "a", "ctrl") + "13 mod ctrl 0\n" + pull(16, 96, 7, "shift") + "42 notes\n" + key(43, "z", "ctrl") + END % (48, 52), N))
    check(len(got) == 2 and sorted(got[0]) == sorted(N + [(t, p + 12) for t, p in N]) and sorted(got[1]) == sorted(N), "copy: all the selected notes", got)
    got = songs(run("copy_click", "8 mod shift 1\n" + click(10, x, y) + "15 mod shift 0\n" + END % (20, 24), N))
    check(got and len(got[0]) == len(N), "copy: a Shift+click without a drag copies nothing", got)
    o = run("copy_back", pull(10, 96, 3, "shift", back=True) + "38 notes\n40 %s\n44 quit discard\n" % DUMP, N)
    check(re.findall(r"notes frame \d+: (\d+) notes", o) == [str(len(N))] and chosen(o) == [[(96, 76)]], "copy: dragged back to the note there is no hidden copy on it", (songs(o), chosen(o)))
    for how, cancel in (("Esc", key(26, "escape")), ("a right-click", "26 down 1\n27 up 1\n")):
        o = run("copy_cancel", pull(10, 192, 3, "shift", end=False) + cancel + "32 up 0\n33 mod shift 0\n36 notes\n38 %s\n42 quit discard\n" % DUMP, N)
        check(sorted(songs(o)[0]) == sorted(N) and re.findall(r"notes frame \d+: (\d+) notes", o) == ["4"] and chosen(o) == [[(96, 76)]], "copy: %s cancels it, the note is selected again" % how, (songs(o), chosen(o)))
    free = songs(run("free", pull(10, 131, 0, "alt") + END % (38, 42), N))
    snapped = songs(run("snapped", pull(10, 131, 0) + END % (38, 42), N))
    moved = lambda g: [t for t, p in g[0] if p == 76]
    check(moved(snapped) and moved(snapped)[0] % 24 == 0 and moved(free) and moved(free)[0] % 24 != 0 and abs(moved(free)[0] - 131) <= 3, "free: with Alt the note goes where it is dragged, else on the grid", (free, snapped))
    def grouped(s):
        for k in (0, 1):
            s["patterns"][0]["notes"]["22"][k]["group"] = 7
    got = songs(run("group", pull(10, 96, 7) + END % (38, 42), N, more=grouped))
    check(got and sorted(got[0]) == sorted([(0, 84), (96, 88)] + N[2:]), "group: the group's other note comes along", got)
    o = run("group_click", click(12, x, y) + "20 %s\n24 quit discard\n" % DUMP, N, more=grouped)
    check(chosen(o) == [[(0, 72), (96, 76)]], "group: a click selects the group", chosen(o))

    ROW = lambda f, r: '%d atitem "%s"\n%d down 0\n%d up 0\n' % (f, r, f + 2, f + 3)
    o = run("ungroup", click(8, x, y) + "14 menu open prmenu\n" + ROW(20, "Tools") + ROW(30, "Ungroup the selected notes") + click(40, x, y - 6 * sp) + pull(48, 96, 7) + "76 notes\n78 %s\n82 quit discard\n" % DUMP, N, more=grouped)
    check(sorted(songs(o)[0]) == sorted([(0, 72), (96, 88)] + N[2:]) and chosen(o) == [[(96, 88)]], "group: ungrouped again, a note goes alone", (songs(o), chosen(o)))

    # the hint names it with the piano roll's words, over a note and not beside it
    o = run("copy_hint", "10 move %d %d\n14 hint\n16 move %d %d\n20 hint\n24 quit discard\n" % (x, y, x + 24, y - 6 * sp), N)
    hints = [l for l in o.splitlines() if l.startswith("hint")]
    check(len(hints) == 2 and "Shift+drag: copy" in hints[0] and "Shift" not in hints[1], "copy: the hint line says so over a note", hints)

if wanted("menu"):
    # --- the menu's note commands: a step in the key, the piano roll's transposing, note properties, mute
    MENU = lambda f, *rows: "%d menu open scmenu\n" % f + "".join(item(f + 6 + 10 * i, r) for i, r in enumerate(rows))
    picked = lambda o: sorted(n for n in songs(o)[-1])
    for tag, rows, key_, start, want in (("step_up", ("Transpose", "Up a step in the key"), None, 76, 77), ("step_down", ("Transpose", "Down a step in the key"), None, 77, 76),
                                         ("step_key", ("Transpose", "Up a step in the key"), (7, 1), 76, 78), ("semi_up", ("Transpose", "Transpose up"), None, 76, 77),
                                         ("octave_down", ("Transpose", "Octave down"), None, 76, 64)):
        notes = [(0, 72), (96, start), (192, 79)]
        o = run("menu_" + tag, "8 %s\n12 quit discard\n" % DUMP, notes, key=key_)
        at = heads(o)[0][0][(96, start)]
        o = run("menu_" + tag, click(12, *at) + MENU(18, *rows) + "44 notes\n" + key(46, "z", "ctrl") + END % (52, 56), notes, key=key_)
        got = songs(o)
        check(len(got) == 2 and sorted(got[0]) == [(0, 72), (96, want), (192, 79)] and sorted(got[1]) == notes, "menu: %s, and one undo" % " > ".join(rows), got)
    o = run("menu_chord", click(6, x, y) + ALL + MENU(18, "Transpose", "Up a step in the key") + END % (44, 48), N)
    check(sorted(songs(o)[-1]) == [(0, 74), (96, 77), (192, 81), (288, 79)], "menu: all the notes go up a step, each in the key", songs(o))
    mutes = lambda o: [sorted((int(a), int(m)) for a, m in set(re.findall(r"score head start (\d+) .* muted (\d)$", b, re.M))) for b in re.split(r"^score view .*$", o, flags=re.M)[:-1]]
    o = run("menu_mute", click(12, x, y) + MENU(18, "Mute", "Mute") + "42 %s\n" % DUMP + MENU(44, "Mute", "Unmute") + "68 %s\n72 quit discard\n" % DUMP, N)
    check(mutes(o) == [[(0, 0), (96, 1), (192, 0), (288, 0)], [(0, 0), (96, 0), (192, 0), (288, 0)]], "menu: mute and unmute the selected note only", mutes(o))
    o = run("menu_props", click(12, x, y) + MENU(18, "Note properties...") + "40 atitem \"Accept\"\n44 quit discard\n", N)
    check("not shown" not in o, "menu: note properties opens its window", o[-300:])
    o = run("menu_none", MENU(18, "Transpose", "Up a step in the key") + END % (44, 48), N)
    check(sorted(songs(o)[-1]) == sorted(N), "menu: with no note selected nothing moves", songs(o))

    # --- a narrower window keeps the values, the dot and the signs in the toolbar (the clef and the finest value go into the menu)
    for w in (880, 640):
        size = "8 windowat Score 20 60\n10 move 918 378\n11 down 0\n12 move %d 500\n13 move %d 528\n15 up 0\n" % (w, 20 + w - 2)
        got = songs(run("narrow%d" % w, size + ALL.replace("10 ", "18 ").replace("11 ", "19 ") + item(22, "Quarter note") + "28 notes\n" + item(30, "Make the selected notes sharp") + END % (36, 40), N))
        check(len(got) == 2 and set(got[0].values()) == {96} and sorted(got[1]) != sorted(got[0]), "narrow: %d wide: the values and the signs are there" % w, got)

    # --- the scrollbar: it says how much is in view, and its thumb drags the music; double-click: all of it
    def bars(o):
        return [tuple(map(float, m)) for m in re.findall(r"score bar (\S+) (\S+) y (\S+) of (\S+) (\S+)", o)]


    b = bars(run("bar0", "12 %s\n16 quit discard\n" % DUMP, LONG))
    check(len(b) == 1 and b[0][1] - b[0][0] < 0.8 * (b[0][4] - b[0][3]) and abs(b[0][0] - b[0][3]) < 1, "bar: a thumb shorter than its rail", b)
    if b:
        t0, t1, by, r0, r1 = b[0]
        m = (t0 + t1) / 2
        o = run("bar1", "12 move %d %d\n14 down 0\n16 move %d %d\n18 move %d %d\n20 up 0\n24 %s\n28 quit discard\n" % (m, by, m + 40, by, r1, by, DUMP), LONG)
        v, b = views(o)[0], bars(o)
        check(v.sx > 100 and abs(b[0][1] - r1) < 2, "bar: dragged to the end, the music's end", (v.sx, b))
    else:
        check(False, "bar: dragged to the end, the music's end")

    o = run("bar_none", "12 %s\n16 quit discard\n" % DUMP, N)
    check(not bars(o) and abs(views(o)[0].y1 - V.y1) < 1, "bar: none while all of the music is in view, and the staff stays where it is", (bars(o), views(o)[0].y1, V.y1))
    for mode in ("dark", "light"):
        shot = os.path.join(OUT, "bar_%s.ppm" % mode)
        o = run("bar_" + mode, "12 %s\n14 shot \"%s\"\n18 quit discard\n" % (DUMP, shot), LONG, settings={"theme.mode": mode})
        t0, t1, by, r0, r1 = (bars(o) or [(0, 0, 0, 0, 0)])[0]
        w, d = pixels(shot)
        lum = [sum(d[(round(by) * w + round(q)) * 3:(round(by) * w + round(q)) * 3 + 3]) / 3 for q in ((t0 + t1) / 2, (t1 + r1) / 2)]
        check(abs(lum[0] - lum[1]) >= 24, "bar: the thumb shows on its rail, " + mode, lum)

    # --- the pattern's end
    ends = [float(e) for e in re.findall(r"score end (\S+)", base)]
    places = [p[2] for p in px.p if p[0] == BAR]
    check(len(ends) == 1 and places and 0 <= places[0] - ends[0] < 4 * sp, "end: the ruler marks the end of the pattern's one bar", (ends, places))

    # --- View > Zoom in with the Score in front
    sps = []
    for name, s in (("no", ""), ("yes", click(14, 225, 24) + "20 atitem \"Zoom in\"\n22 down 0\n23 up 0\n")):
        sps.append(heads(run("zoom_" + name, click(8, V.music + 100, V.y0 + 60) + s + "24 %s\n28 quit discard\n" % DUMP, N))[0][2])
    check(sps[1] > sps[0] * 1.2, "zoom: View > Zoom in zooms the Score", sps)

    # --- a ledger line and its note's sharp (C sharp under the treble staff): a free pixel between the two
    o = run("ledger0", "12 %s\n16 quit discard\n" % DUMP, [(0, 61)])
    c = heads(o)[0][0][(0, 61)]
    shot = os.path.join(OUT, "ledger.ppm")
    run("ledger1", "12 shot \"%s\"\n16 quit discard\n" % shot, [(0, 61)])
    w, d = pixels(shot)
    lit = lambda xx, yy: sum(d[(yy * w + xx) * 3:(yy * w + xx) * 3 + 3]) > 260
    line = int(c[1])  # the row the ledger line is drawn in
    left = round(c[0])
    while left > 0 and lit(left, line):
        left -= 1
    sharp = [xx for xx in range(round(c[0] - 2.2 * sp), round(c[0] - 0.75 * sp)) if any(lit(xx, yy) for yy in range(round(c[1] - 0.9 * sp), round(c[1] + 0.9 * sp)) if abs(yy - line) > 1)]
    check(sharp and left + 1 - max(sharp) >= 2, "ledger: its line starts clear of the note's sharp", (left + 1, sharp))

    # --- the time signature: two figures that fill the staff, the middle line free between them with a pixel of air
    hx = V.music - 1.96 * sp  # (0.66 and half a figure left of the music, before the view scrolls)
    w, d = pixels(s0)
    yt = H[(288, 77)][1]  # F5: the top line
    rows = []
    for yy in range(round(yt) - 1, round(yt + 4 * sp) + 2):
        row = [sum(d[(yy * w + xx) * 3:(yy * w + xx) * 3 + 3]) for xx in range(round(hx - 1.1 * sp), round(hx + 1.1 * sp))]
        rows.append(max(row))
    kinds = "".join("#" if v > 520 else "-" if v > 300 else "." for v in rows)  # figure, staff line, free
    check(kinds[:4].count("#") and "#" in kinds[-5:] and re.search(r"#{8}\.-\.#{8}", kinds), "metre: two figures that fill the staff, the middle line free between them", (kinds, rows))

    # --- the bar lines: the end's thick line has the ink of every other one (above the middle of a space, clear of the staff's lines)
    yb = round(yt + 2.5 * sp)
    line = [sum(d[(yb * w + xx) * 3:(yb * w + xx) * 3 + 3]) for xx in range(round(V.x1))]
    first = max(line[round(ends[0]) - 2:round(ends[0]) + 3]) if ends else 0
    after = [v for v in line[round(ends[0]) + 20:] if v > 400] if ends else []
    check(first > 400 and len(after) >= 4 and len(set(after + [first])) == 1, "bar lines: the thick one at the end has the same ink", (first, after))

    # --- 125 and 150 %: the staff's lines run from the clefs into the music without a gap
    for scale in (1.25, 1.5):
        shot = os.path.join(OUT, "seam%d.ppm" % (scale * 100))
        out = run("seam%d" % (scale * 100), "12 %s\n14 move 5 5\n18 shot \"%s\"\n22 quit discard\n" % (DUMP, shot), N, scale=scale)
        v, h = views(out)[0], heads(out)[0][0]
        w, d = pixels(shot)
        gaps = []
        for l in range(5):
            best = None
            for yy in range(round((h[(288, 77)][1] + l * sp) * scale) - 2, round((h[(288, 77)][1] + l * sp) * scale) + 3):
                r = [sum(d[(yy * w + xx) * 3:(yy * w + xx) * 3 + 3]) for xx in range(round((v.music - 0.8 * sp) * scale), round((v.music + 0.4 * sp) * scale))]
                best = max(best, r, key=sum) if best else r
            gaps.append(max(best) - min(best))
        check(max(gaps) < 20, "seam: no gap in the staff's lines at %d %%" % (scale * 100), gaps)

print("all checks passed" if not fails else "%d checks failed" % fails)
sys.exit(1 if fails else 0)
