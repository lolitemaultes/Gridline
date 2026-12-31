#!/usr/bin/env python3
# Gridline - K-560 S7: entering notes into the Score without the mouse, in the app with real keys.
#
#   step      with step record on, played keys are written at the cursor, as long as the Score's chosen value; the right
#             arrow leaves a rest; the piano roll in front uses its own grid as before
#   cursor    the red cursor shows the place, follows a click on the bar numbers and stays in view
#   keys      with the keyboard focus on the page: arrows go by the value and by lines and spaces in the key, Enter
#             writes, Delete erases, and the screen reader's text says what is there
#   python3 k560_step_app.py <gridline-app> <test_song.gridline.json> <out dir>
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


def key(f, k, m=""):
    return "%d sdlkey %s down %s\n%d sdlkey %s up %s\n" % (f, k, m, f + 1, k, m)


def notes(o):  # every "notes" answer: [(start, length, pitch)]
    return [sorted(tuple(map(int, n)) for n in re.findall(r"note \d+ start (-?\d+) len (\d+) pitch (\d+)", m.group(1)))
            for m in re.finditer(r"^notes frame \d+: .*\n((?:  note .*\n)*)", o, re.M)]


def steps(o):
    return [tuple(float(v) for v in m) for m in re.findall(r"score step (\d+) to (\d+) x (\S+) (\S+) y (\S+) (\S+)", o)]


def item(f, label):
    return '%d atitem "%s"\n%d down 0\n%d up 0\n' % (f, label, f + 2, f + 3)


ON = "8 menu open scmenu\n" + item(12, "Step record") + "18 typing on\n"  # (the typing keyboard as a piano)
NO = {"ui.autoScrollPattern": False}

# --- step
for page in (False, True):
    t = "_page" if page else ""
    o = run("step" + t, ON + item(20, "Quarter note") + key(26, "q") + key(30, "w") + key(34, "right") + key(38, "e") + "42 notes\n" + HEADS % 44 + "48 sdlkey z down ctrl\n49 sdlkey z up ctrl\n52 notes\n" + QUIT % 56, [], page=page)
    got = notes(o)
    check(len(got) == 2 and [(a, l) for a, l, p in got[0]] == [(0, 96), (96, 96), (288, 96)] and len(got[1]) == 2, "step: quarters where they are played, a rest between, one undo each" + t, got)
    s = steps(o)
    check(s and s[-1][0] == 384 and s[-1][1] == 480, "cursor: after the last one, a quarter wide" + t, s)
    o = run("end" + t, ON + item(20, "Quarter note") + "".join(key(26 + 4 * i, "right") for i in range(3)) + HEADS % 44 + QUIT % 50, [(0, 96, 72), (384, 96, 72)], page=page)
    s, line = steps(o)[-1], [float(v) for v in re.findall(r"^score step .* line (\S+)", o, re.M)]
    check(s[0] == 288 and s[1] == 384 and line and abs(s[3] - line[-1]) < 0.2, "cursor: a bar's last quarter ends at its bar line" + t, (s, line))
o = run("step_eighth", ON + item(20, "Eighth note") + "26 sdlkey q down\n28 sdlkey e down\n30 sdlkey q up\n31 sdlkey e up\n" + "36 notes\n" + QUIT % 40, [])
got = notes(o)
check([(a, l) for a, l, p in got[0]] == [(0, 48), (0, 48)], "step: keys held together are a chord", got)
o = run("step_long", ON + item(20, "Whole note") + "".join(key(26 + 4 * i, "q") for i in range(9)) + HEADS % 66 + "70 notes\n" + QUIT % 74, [], page=False)
s, d = steps(o), dumps(o)
check(len(notes(o)[0]) == 9 and s[-1][0] == 9 * BAR and d[0].sx > 0 and 60 < s[-1][2] < d[0].x1 - 20, "cursor: it stays in view as the music grows", (s, d[0].sx, d[0].x1))
o = run("step_page", ON + item(20, "Whole note") + "".join(key(26 + 4 * i, "q") for i in range(20)) + HEADS % 112 + QUIT % 118, [], page=True)
s, d = steps(o), dumps(o)[0]
check(s[-1][0] == 20 * BAR and d.sy > 0 and s[-1][4] >= d.y0 and s[-1][5] <= d.y1, "cursor: and down the page", (s, d.sy, d.y0, d.y1))
D = dumps(run("places", HEADS % 20 + QUIT % 24, [(0, 384, 72)], page=False))[0]
o = run("ruler", ON + item(20, "Quarter note") + "26 move %d %d\n28 down 0\n30 up 0\n" % (round(D.place[192][1]) + 3, round(D.y0 + 8)) + HEADS % 34 + key(38, "q") + "42 notes\n" + QUIT % 46, [(0, 384, 72)], page=False)
check(steps(o)[0][0] == 192 and any(a == 192 and l == 96 for a, l, p in notes(o)[0]), "cursor: a click on the bar numbers puts it there", (steps(o), notes(o)))
o = run("off", HEADS % 20 + QUIT % 24, [], page=False)
check(not steps(o), "cursor: none without step record", steps(o))

# --- keys: to the page with Ctrl+F6 and Tab, as a keyboard user goes
FOCUS = "10 a11y log\n11 a11y prev\n12 a11y next\n14 a11y tabgrid\n"  # (the Score is in front: one pane back and on to it again)
M = [(0, 48, 72), (96, 96, 76)]
o = run("keys", FOCUS + key(18, "right") + "22 a11y grid\n" + key(24, "up") + "28 a11y grid\n" + key(30, "return") + "34 notes\n" + key(36, "delete") + "40 notes\n" + HEADS % 42 + QUIT % 46, M, page=False)
said = re.findall(r"A11Y_GRIDNOW ([^\n]*)", o)
got = notes(o)
check(len(said) == 2 and "empty" in said[0] and "beat 1" in said[0] and "D5" in said[1], "keys: right by the value, up to the next line or space, and it is said", said)
check(len(got) == 2 and (48, 48, 74) in got[0] and len(got[0]) == 3 and got[1] == sorted(M), "keys: Enter writes there, Delete erases", got)

# --- channel: the box opens as every other list does: with Enter, with Space and by a screen reader's press
def tree(tag, i):
    try:
        return [l.split("\t") for l in open(os.path.join(OUT, tag, "tree%d.txt" % i), encoding="utf-8").read().splitlines()]
    except OSError:
        return []


o = run("channel", "10 a11y tree on\n16 a11y tree dump OUT/tree0.txt\n".replace("OUT", os.path.join(OUT, "channel")) + QUIT % 20, M, page=False)
box = [r[1] for r in tree("channel", 0) if len(r) > 3 and "scchan" in r[1]]
names = [c["name"] for c in (lambda d: d.get("song", d))(json.load(open(DEMO)))["channels"]]
check(len(box) == 1 and [r[2] for r in tree("channel", 0) if len(r) > 4 and r[1] == box[0] and r[4] in names] == ["comboBox"], "channel: a list, with the channel it shows", [r[1:4] for r in tree("channel", 0) if len(r) > 3 and "score/" in r[1]][:12])
for how, press in (("enter", key(22, "return")), ("space", key(22, "space")), ("reader", "22 a11y tree press %s\n" % (box or ["-"])[0]), ("twice", key(22, "space") + key(30, "escape"))):
    tag = "channel_" + how
    o = run(tag, "10 a11y tree on\n16 a11y tree focus %s\n" % (box or ["-"])[0] + press + "40 a11y tree dump %s\n" % os.path.join(OUT, tag, "tree1.txt") + QUIT % 44, M, page=False)
    shown = [r[1] for r in tree(tag, 1) if len(r) > 1 and "scchanpop" in r[1]]
    check(bool(shown) == (how != "twice"), {"enter": "channel: opens with Enter", "space": "channel: opens with Space", "reader": "channel: opens by a screen reader's press", "twice": "channel: Esc closes it"}[how], o[-300:] if how != "twice" else shown)
    if how == "enter":
        check([r[3] for r in tree(tag, 1) if len(r) > 3 and "[scchanpop]" in r[1]] == names, "channel: each row has its channel's name", [r[1:4] for r in tree(tag, 1) if len(r) > 1 and "scchanpop" in r[1]])

print("all checks passed" if not fails else "%d checks failed" % fails)
sys.exit(1 if fails else 0)
