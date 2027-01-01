#!/usr/bin/env python3
# Gridline - K-560 S8: the Score's page view, in the app with a real pointer: the music in rows down the page.
#
#   rows      the rows are full and next to each other, every note is in one, nothing stands outside the view
#   switch    the toolbar's button and the menu's row change the view, and it is kept
#   write, drag, box, erase   work in every row, and from one row into another
#   strip     a click on a row's bar numbers plays from there, as in the line view's ruler
#   scroll    the wheel and the scrollbar go down the page, no further than its end
#   turn      while it plays the page turns to the row that plays; not with Follow playback off
#   zoom      the row at the top stays there; the music is never wider than the window
#   python3 k560_page_app.py <gridline-app> <test_song.gridline.json> <out dir>
import json, os, re, shutil, subprocess, sys

APP, DEMO, OUT = sys.argv[1:4]
BAR = 384
fails = 0


def check(ok, what, more=""):
    global fails
    print(("ok - " if ok else "FAIL: ") + what + ("" if ok else "\n   " + str(more)[:900]))
    fails += 0 if ok else 1


def size(w):  # the window's corner dragged (it opens 900 x 320); from frame 20 on it has settled
    return "9 move 918 398\n10 down 0\n11 move %d 420\n12 move %d 398\n14 up 0\n" % (w, 20 + w - 2)


def run(tag, script, notes, page=True, clef="treble", width=900, settings=None):
    out = os.path.join(OUT, tag)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "cfg", "home"))
    os.makedirs(os.path.join(out, "cfg", "gridline"))
    d = json.load(open(DEMO))
    s = d.get("song", d)
    s["patterns"][0]["notes"] = {"22": [dict(start=t, length=l, pitch=p, velocity=100) for t, l, p in notes]}
    s["patterns"][0]["steps"] = {}
    s["playlist"] = [dict(id=900, length=0, pattern=19, start=0, track=0)]
    path = os.path.join(out, "song.gridline.json")
    json.dump(d, open(path, "w"))
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write("3 toasts clear\n4 typing off\n5 layout open Score\n6 parts score clef %s\n7 windowat Score 20 80\n" % clef + (size(width) if width != 900 else "") + script)
    cfg = os.path.join(out, "cfg", "gridline", "settings.json")
    json.dump({"format": "gridline-settings", "values": dict({"score.pageView": True} if page else {}, **(settings or {}))}, open(cfg, "w"))
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"), HOME=os.path.join(out, "cfg", "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_DEV_SCORE="1",
               GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_QUIET_WINDOWS="1")
    r = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--edit", "0", "2", "--hide", "rack", "--hide", "mixer",
                        "--dev-input", os.path.join(out, "in.txt")], env=env, capture_output=True, text=True, timeout=180)
    open(os.path.join(out, "run.log"), "w").write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    if r.returncode != 0:
        print("FAIL: %s: gridline-app ended with %d" % (tag, r.returncode))
        sys.exit(1)
    return r.stdout


class Dump:
    def __init__(self, block):
        F = lambda m: [float(v) for v in m]
        self.rows = [F(m) for m in re.findall(r"score row (\d+) bars (\d+) (\d+) x (\S+) (\S+) strip (\S+) top (\S+) end (\S+)", block)]  # 3 x0, 4 x1, 5 strip, 6 top, 7 end
        self.heads = {}
        for a, p, sel, x, y, sp, at in re.findall(r"score head start (-?\d+) pitch (\d+) sel (\d) x (\S+) y (\S+) sp (\S+) at (-?\d+)", block):
            self.heads.setdefault((int(a), int(p)), (float(x), float(y), int(sel)))
            self.sp = float(sp)
        self.place = {int(t): (float(x), float(l)) for t, x, l in re.findall(r"score place (\d+) x (\S+) line (\S+)", block)}
        v = re.search(r"score view music (\S+) y (\S+) (\S+) x1 (\S+) scroll (\S+) (\S+) of (\S+) (\S+) play (\S+) mode (\d) pos (\S+)", block)
        self.y0, self.y1, self.x1, self.sx, self.sy, self.lo, self.hi, self.play, self.mode, self.pos = F(v.groups()[1:])
        b = re.search(r"score bar (\S+) (\S+) x (\S+)", block)
        self.bar = F(b.groups()) if b else None

    def row(self, tick):
        return next(r for r in self.rows if r[1] * BAR <= tick < r[2] * BAR)


def dumps(o):
    ends = [m.end() for m in re.finditer(r"^score end .*\n(?:score bar .*\n)?", o, re.M)]
    return [Dump(o[a:b]) for a, b in zip([0] + ends, ends)]


def songs(o):
    return [sorted((int(a), int(c)) for a, c in re.findall(r"note \d+ start (-?\d+) len \d+ pitch (\d+)", m.group(1)))
            for m in re.finditer(r"^notes frame \d+: .*\n((?:  note .*\n)*)", o, re.M)]


def drag(f, pts, b=0, up=True):
    o = "%d move %d %d\n%d down %d\n" % (f, round(pts[0][0]), round(pts[0][1]), f + 2, b)
    k = 0
    for (ax, ay), (bx, by) in zip(pts, pts[1:]):
        for i in range(1, 5):
            k += 1
            o += "%d move %d %d\n" % (f + 3 + k, round(ax + (bx - ax) * i / 4), round(ay + (by - ay) * i / 4))
    return o + ("%d up %d\n" % (f + 6 + k, b) if up else "")


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
HEADS = "%d parts score heads\n"
QUIT = "%d quit discard\n"
N = [(b * BAR + q * 96, 96, 72 + (b * 3 + q * 2) % 9) for b in range(15) for q in range(4)]
P = [(t, p) for t, l, p in N]

# --- rows
o = run("rows", HEADS % 20 + QUIT % 24, N)
D = dumps(o)[0]
sp = D.sp
check(len(D.rows) >= 3 and D.rows[0][1] == 0 and D.rows[-1][2] == 16 and all(a[2] == b[1] for a, b in zip(D.rows, D.rows[1:])), "rows: every bar is in one row, in order", D.rows)
check(all(abs(r[4] - D.rows[0][4]) < 1.5 for r in D.rows[:-1]) and D.rows[-1][4] <= D.rows[0][4] + 1.5 and D.x1 - 40 < D.rows[0][4] < D.x1, "rows: full to the right margin", (D.rows, D.x1))
check(all(b[5] >= a[7] - 0.5 and a[6] + 4 * sp < a[7] and b[6] > b[5] + 22 for a, b in zip(D.rows, D.rows[1:])), "rows: one under the other, clear of each other", D.rows)
check(len(D.heads) == len(N) and all(D.row(t)[3] < x < D.row(t)[4] and D.row(t)[5] + 22 < y < D.row(t)[7] for (t, p), (x, y, _) in D.heads.items()), "rows: every note stands in its row", D.heads)
check(D.sx == 0 and D.lo == 0 and D.hi > 0 and D.bar, "rows: the page scrolls down, not sideways", (D.sx, D.hi, D.bar))
o = run("grand", HEADS % 20 + QUIT % 24, [(t, l, p - (24 if t % 192 else 0)) for t, l, p in N], clef="grand")
G = dumps(o)[0]
check(all(G.row(t)[5] + 22 < y < G.row(t)[7] for (t, p), (x, y, _) in G.heads.items()) and all(b[5] >= a[6] + 8 * G.sp for a, b in zip(G.rows, G.rows[1:])), "rows: both staves of a grand staff", G.rows)
high = [(t, l, 100 if t == 5 * BAR else p) for t, l, p in N]
E8 = dumps(run("high", HEADS % 20 + QUIT % 24, high))[0]
check(all(E8.row(t)[5] + 22 < y for (t, p), (x, y, _) in E8.heads.items()), "rows: a very high note has room in its own row", E8.rows)
e = dumps(run("empty", HEADS % 20 + QUIT % 24, []))[0]
check(len(e.rows) == 1 and e.rows[0][1:3] == [0, 2] and e.rows[0][4] < D.rows[0][4] - 40, "rows: a page without notes", e.rows)

# --- switch
line = dumps(run("line", HEADS % 20 + QUIT % 24, N, page=False))[0]
check(not line.rows and line.hi == 0, "switch: the line view is as ever", line.rows)
for tag, how in (("switch_button", '12 atitem "Page view: the music in rows down the page, not in one long line"\n14 down 0\n15 up 0\n'),
                 ("switch_menu", '12 menu open scmenu\n18 atitem "Page view"\n20 down 0\n21 up 0\n')):
    o = run(tag, how + HEADS % 30 + QUIT % 34, N, page=False)
    kept = json.load(open(os.path.join(OUT, tag, "cfg", "gridline", "settings.json")))["values"].get("score.pageView")
    check(len(dumps(o)[0].rows) == len(D.rows) and kept is True, "switch: %s" % tag, (dumps(o)[0].rows, kept))

# --- write, drag, box, erase. The second row and a note in it
r1 = D.rows[1]
t1 = int(r1[1]) * BAR + 96
k1 = next(k for k in D.heads if k[0] == t1)
x1, y1, _ = D.heads[k1]
hole = [n for n in N if n[0] != t1]
o = run("write", "10 parts score tool draw\n11 move %d %d\n13 down 0\n14 up 0\n18 notes\n" % (round(x1), round(y1)) + QUIT % 22, hole)
check(songs(o) and k1 in songs(o)[0], "write: a click in the second row writes there", [n for n in songs(o)[0] if n not in P])
o = run("drag_up", drag(12, [(x1, y1), (x1, y1 - 2 * sp)]) + "36 notes\n" + QUIT % 40, N)
got = [n for n in songs(o)[0] if n not in P]
check(len(got) == 1 and got[0][0] == t1 and got[0][1] > k1[1], "drag: up in its row changes the pitch only", got)
k0 = next(k for k in D.heads if k[0] == 96)
x0, y0, _ = D.heads[k0]
o = run("drag_row", drag(12, [(x0, y0), (x1, y0 + r1[6] - D.rows[0][6])]) + "36 notes\n38 sdlkey z down ctrl\n39 sdlkey z up ctrl\n44 notes\n" + QUIT % 48, N)
got = songs(o)
check(len(got) == 2 and (t1, k0[1]) in got[0] and got[0].count((96, k0[1])) == P.count((96, k0[1])) - 1 and got[1] == sorted(P), "drag: into the next row goes on in time at the same height, one undo", [n for n in got[0] if n not in P])
o = run("box", drag(12, [(r1[3] - 6, D.rows[0][6] - 2.4 * sp), (D.x1 - 4, r1[6] + 6 * sp)]) + HEADS % 40 + QUIT % 44, N)
sel = [k for k, v in dumps(o)[0].heads.items() if v[2]]
check(sorted(sel) == sorted(k for k in D.heads if k[0] < r1[2] * BAR), "box: over two rows takes the notes of both", sel)
o = run("erase", drag(12, [(x1, y1 - 1.5 * sp), (x1, y1 + 1.5 * sp)], b=1) + "36 notes\n" + QUIT % 40, N)
check(songs(o)[0] == sorted(n for n in P if n != k1), "erase: a sweep in the second row takes its note only", [n for n in P if n not in songs(o)[0]])

# --- strip
o = run("strip", "12 move %d %d\n14 down 0\n16 up 0\n" % (round(D.place[t1][1]), round(r1[5] + 10)) + HEADS % 20 + QUIT % 24, N)
s = dumps(o)[0]
check(s.mode == 0 and abs(s.pos - t1) <= 24 and abs(s.play - D.place[t1][1]) < 14, "strip: a click on a row's bar numbers plays from there", (s.mode, s.pos, t1, s.play))

# --- scroll
o = run("scroll", "10 move %d %d\n" % (round(x1), round(y1)) + "12 wheel -2\n" + HEADS % 16 + "".join("%d wheel -5\n" % f for f in range(18, 40)) + HEADS % 42 + "".join("%d wheel 5\n" % f for f in range(44, 66)) + HEADS % 68 + QUIT % 72, N)
s = dumps(o)
check(len(s) == 3 and 0 < s[0].sy < s[1].sy and abs(s[1].sy - s[1].hi) < 1 and s[1].rows[-1][7] <= s[1].y1 and s[2].sy == 0, "scroll: the wheel goes down to the page's end and back", [(d.sy, d.hi) for d in s])
bx, ba, bb = D.bar[2], D.bar[0], D.bar[1]
o = run("bar", drag(12, [(bx, (ba + bb) / 2), (bx, D.y1)]) + HEADS % 36 + QUIT % 40, N)
s = dumps(o)[0]
check(abs(s.sy - s.hi) < 1 and s.hi > 0, "scroll: the scrollbar's thumb", (s.sy, s.hi))

# --- turn
last = D.rows[-1]
for follow in (True, False):
    o = run("turn_%d" % follow, "10 playmode pattern\n12 seekbeat %d seek\n15 tempo 40\n16 startsong\n" % (last[1] * 4 + 2) + HEADS % 24 + QUIT % 28, N, settings={"ui.autoScrollPattern": follow})
    s = dumps(o)[0]
    r = s.rows[-1]
    inview = r[5] >= s.y0 - 1 and r[7] <= s.y1 + 1
    check(s.pos > last[1] * BAR and inview == follow, "turn: %s" % ("the row that plays comes into view" if follow else "not with Follow playback off"), (s.pos, s.sy, r, s.y0, s.y1))

# --- zoom
o = run("zoom", "".join("%d wheel -1\n" % f for f in range(12, 15)).join(["10 move %d %d\n" % (round(x1), round(y1)), ""]) + HEADS % 18 + "20 parts score zoom out\n" + HEADS % 26 + QUIT % 30, N)
s = dumps(o)
top = lambda d: next(r for r in d.rows if r[7] > d.y0 + 1)
check(len(s) == 2 and s[1].sp < s[0].sp and top(s[1])[1] <= top(s[0])[1] < top(s[1])[2], "zoom: the row at the top is still there", [(d.sp, d.sy, top(d)) for d in s])
fine = [(t * 24, 24, 72 + t % 5) for t in range(16 * 6)]
for w in (420, 600):
    s = dumps(run("narrow_%d" % w, "".join("%d parts score zoom in\n" % f for f in range(20, 26)) + HEADS % 30 + QUIT % 34, fine, width=w))[0]
    check(all(r[4] <= s.x1 for r in s.rows) and all(x < s.x1 - 4 for x, _, _ in s.heads.values()), "zoom: %d px wide, the widest bar still fits" % w, (s.sp, s.rows, s.x1))

top = set()
# --- the toolbar ends inside the window at every width, and is where the others look for it
for w in (900, 896, 890, 700, 680, 660, 640, 630, 600, 560, 550, 520, 460, 430, 410, 400, 390, 360, 340, 330, 320, 300, 280, 260):
    o = run("bar_%d" % w, HEADS % 24 + QUIT % 28, N[:4], width=w)
    t = re.findall(r"score toolbar (\S+) of (\S+)", o)
    check(t and float(t[0][0]) <= float(t[0][1]) + 0.5, "toolbar: it fits at %d px" % w, t)
    top.add(re.findall(r"score view music \S+ y (\S+)", o)[0])
# In another language too, and while step recording the note values are the last to go: the tools give way to them.
STEP = '16 menu open scmenu\n20 atitem "Step record"\n22 down 0\n23 up 0\n'
for w in (460, 300, 280, 260, 240):
    os.environ["GRIDLINE_LANG"] = "de"
    o = run("bar_de_%d" % w, HEADS % 24 + QUIT % 28, N[:4], width=w)
    del os.environ["GRIDLINE_LANG"]
    t = re.findall(r"score toolbar (\S+) of (\S+)", o)
    check(t and float(t[0][0]) <= float(t[0][1]) + 0.5, "toolbar: it fits at %d px in German" % w, t)
    o = run("bar_step_%d" % w, STEP + HEADS % 28 + QUIT % 32, N[:4], width=w)
    t = re.findall(r"score toolbar (\S+) of (\S+) tools (\d) values (\d)", o)
    check(t and float(t[0][0]) <= float(t[0][1]) + 0.5 and t[0][2:] == ("1" if w >= 300 else "0", "1"), "toolbar: the note values stay while step recording (%d px)" % w, t)
    top.add(re.findall(r"score view music \S+ y (\S+)", o)[0])
check(len(top) == 1, "toolbar: the page starts at the same height at every width", top)

print("all checks passed" if not fails else "%d checks failed" % fails)
sys.exit(1 if fails else 0)
