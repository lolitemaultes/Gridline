#!/usr/bin/env python3
# Gridline - K-560 S9: the drum staff and the alto and tenor clefs of the Score, in the app with real clicks and keys.
#
#   staff     each drum on its line or space with its head; hands' stems up, feet's down; no key signature
#   edit      a click writes the drum of a line or space, a drag goes from drum to drum, up and down too
#   kit       Abacus and its like: the pads stand where their names say, and their staff is the drum staff by itself
#   clefs     middle C on the alto staff's middle line and the tenor staff's second line from the top
#   python3 k560_drums_app.py <gridline-app> <test_song.gridline.json> <out dir>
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


def run(tag, script, notes, page=False, clef="treble", width=900, settings=None, kit=None, chan=2):
    out = os.path.join(OUT, tag)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "cfg", "home"))
    os.makedirs(os.path.join(out, "cfg", "gridline"))
    d = json.load(open(DEMO))
    s = d.get("song", d)
    s["patterns"][0]["notes"] = {str(20 + chan): [dict(start=t, length=l, pitch=p, velocity=100) for t, l, p in notes]}
    s["patterns"][0]["steps"] = {}
    s["playlist"] = [dict(id=900, length=0, pattern=19, start=0, track=0)]
    if kit:
        s["channels"][chan]["plugin"] = kit
    path = os.path.join(out, "song.gridline.json")
    json.dump(d, open(path, "w"))
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write("3 toasts clear\n4 typing off\n5 layout open Score\n7 windowat Score 20 80\n" + ("6 parts score clef %s\n" % clef if clef else "") + (size(width) if width != 900 else "") + script)
    cfg = os.path.join(out, "cfg", "gridline", "settings.json")
    json.dump({"format": "gridline-settings", "values": dict({"score.pageView": True} if page else {}, **(settings or {}))}, open(cfg, "w"))
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"), HOME=os.path.join(out, "cfg", "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_DEV_SCORE="1",
               GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_QUIET_WINDOWS="1")
    r = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--edit", "0", str(chan), "--hide", "rack", "--hide", "mixer",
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




def heads(o):  # the last dump: {(start, pitch): (x, y in staff spaces from the top line, shape)}, spaces' size, top line
    block = o[:o.rindex("score end")]
    block = block[block.rfind("score view", 0, block.rfind("score view")) + 1:]
    got = {(int(a), int(p)): (float(x), float(y), int(h)) for a, p, x, y, h in re.findall(r"score head start (-?\d+) pitch (\d+) sel \d x (\S+) y (\S+) sp \S+ at -?\d+ shape (\d) muted \d", block)}
    return got, float(re.search(r" sp (\S+) at", block).group(1)), dumps(o)[-1]


def click(f, x, y, b=0):
    return "%d move %d %d\n%d down %d\n%d up %d\n" % (f, round(x), round(y), f + 2, b, f + 3, b)


def shots(o):
    return re.findall(r"score view .* clef (\d) ", o)


BEAT = [(k * 48, 10, 42) for k in range(8)] + [(0, 10, 36), (192, 10, 36), (96, 10, 38), (288, 10, 38)]
o = run("staff", HEADS % 20 + QUIT % 28, BEAT, clef="drums")
H, sp, d = heads(o)
hat, kick, snare = H[(0, 42)], H[(0, 36)], H[(96, 38)]
check(abs((kick[1] - hat[1]) / sp - 4.0) < 0.1 and abs((snare[1] - hat[1]) / sp - 2.0) < 0.1, "staff: hat over the top line, snare in the third space, kick in the first", (hat, kick, snare, sp))
check((hat[2], kick[2], snare[2]) == (1, 0, 0), "staff: crosses for hats, round heads for drums", (hat, kick, snare))

x, y = H[(48, 42)][:2]
o = run("write", "14 parts score tool 1\n" + click(20, d.place[144][0], snare[1]) + "28 notes\n30 parts score heads\n" + QUIT % 34, BEAT[:8], clef="drums")
check((144, 38) in songs(o)[0], "edit: a click in the third space writes a snare", songs(o))
o = run("drag", drag(20, [(x, y), (x, snare[1])]) + "40 notes\n" + QUIT % 44, BEAT, clef="drums")
check((48, 38) in songs(o)[0] and (48, 42) not in songs(o)[0], "edit: a drag down to the snare's space makes a snare", songs(o))
o = run("keys", click(20, *H[(96, 38)][:2]) + key(28, "up") + "32 notes\n" + key(34, "down") + "38 notes\n" + QUIT % 44, BEAT, clef="drums")
got = songs(o)
check(len(got) == 2 and (96, 37) in got[0] and (96, 38) in got[1], "edit: up goes to the next drum, down back", got)
o = run("hint", "20 move %d %d\n26 hint\n" % (round(x), round(y)) + QUIT % 30, BEAT, clef="drums")
check("Closed hat" in o, "staff: the line at the bottom names the drum", re.findall(r".*hint.*", o))

o = run("kit", HEADS % 20 + QUIT % 28, [(0, 24, 60), (96, 24, 61), (192, 24, 63)], clef=None, chan=7)
K, sp2, _ = heads(o)
check(shots(o) and shots(o)[-1] == "5", "kit: Abacus opens on a drum staff", shots(o))
check(K[(192, 63)][2] == 1 and abs((K[(0, 60)][1] - K[(192, 63)][1]) / sp2 - 4.0) < 0.1 and abs((K[(96, 61)][1] - K[(192, 63)][1]) / sp2 - 2.0) < 0.1, "kit: its kick, snare and closed hat stand where drums stand", K)

for clef, line in (("alto", 2.0), ("tenor", 1.0)):
    o = run(clef, HEADS % 20 + QUIT % 24, [(0, 96, 60)], clef=clef)
    T = heads(o)[0]
    b = re.search(r"score staff top (\S+)", o)
    check(b and abs((T[(0, 60)][1] - float(b.group(1))) / heads(o)[1] - line) < 0.1, "clefs: middle C on the %s staff" % clef, (T, b and b.group(1)))

# --- the clef of a channel, from the menu: in the project, one undo step, and back to the notes' own
PICK = lambda f, r: '%d menu open scmenu\n%d atitem "Clef"\n%d down 0\n%d up 0\n%d atitem "%s"\n%d down 0\n%d up 0\n' % (f, f + 4, f + 6, f + 7, f + 11, r, f + 13, f + 14)
o = run("choose", PICK(8, "Alto") + HEADS % 28 + key(32, "z", "ctrl") + HEADS % 38 + key(42, "y", "ctrl") + HEADS % 48 + PICK(52, "Auto") + HEADS % 72 + QUIT % 78, [(0, 96, 72)], clef=None)
check(shots(o) == ["3", "0", "3", "0"], "clefs: chosen in the menu, undone, redone, and Auto again", shots(o))

print("all checks passed" if not fails else "%d checks failed" % fails)
sys.exit(1 if fails else 0)
