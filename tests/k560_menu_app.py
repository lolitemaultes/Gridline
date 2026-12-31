#!/usr/bin/env python3
# Gridline - K-560 S10: every entry of the Score's menu, chosen with the pointer in the app, does what it says; what is a
# setting is remembered.
# It comes in parts, a test for each, so that none is slow; without part: it is all of them.
#   part:notes    the tools, and the entries for the selected notes
#   part:clefs    Clef and Written for
#   part:view     Finest value, the switches, Step record and the windows
#   python3 k560_menu_app.py <gridline-app> <test_song.gridline.json> <out dir> [part:<name>]
import json, os, re, shutil, subprocess, sys

APP, DEMO, OUT = sys.argv[1:4]
PART = sys.argv[4].split(":")[1] if len(sys.argv) > 4 else ""
if PART not in ("", "notes", "clefs", "view"):
    sys.exit("no such part: " + PART)
BAR = 384
fails = 0


def wanted(*parts):
    return not PART or PART in parts


def check(ok, what, more=""):
    global fails
    print(("ok - " if ok else "FAIL: ") + what + ("" if ok else "\n   " + str(more)[:900]))
    fails += 0 if ok else 1


def size(w):  # the window's corner dragged (it opens 900 x 320); from frame 20 on it has settled
    return "9 move 918 398\n10 down 0\n11 move %d 420\n12 move %d 398\n14 up 0\n" % (w, 20 + w - 2)


def run(tag, script, notes, page=False, clef="treble", width=900, settings=None, kit=None, chan=2, others=None, score=None, hide=()):
    out = os.path.join(OUT, tag)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "cfg", "home"))
    os.makedirs(os.path.join(out, "cfg", "gridline"))
    d = json.load(open(DEMO))
    s = d.get("song", d)
    s["patterns"][0]["notes"] = {str(20 + chan): [dict(start=t, length=l, pitch=p, velocity=100) for t, l, p in notes]}
    for c, ns in (others or {}).items():
        s["patterns"][0]["notes"][str(20 + c)] = [dict(start=t, length=l, pitch=p, velocity=100) for t, l, p in ns]
    for c, how in (score or {}).items():
        s["channels"][c]["score"] = how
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
    r = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--edit", "0", str(chan), "--hide", "rack", "--hide", "mixer", *[x for h in hide for x in ("--hide", h)],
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


TUNE = [(0, 96, 60), (96, 96, 64), (192, 96, 67)]
top = lambda o: float(re.findall(r"score staff top (\S+)", o)[-1])
keyname = lambda o: re.findall(r"score view .* key (.*)", o)[-1]

def pick(f, *path):  # the menu's entry, through its submenus; done by frame f + 6 + 8 for each step
    o = "%d menu open scmenu\n" % f
    f += 6
    for p in path:
        o += '%d atitem "%s"\n%d down 0\n%d up 0\n' % (f, p, f + 2, f + 3)
        f += 8
    return o


STATE = "%d parts score state\n"
SEL = "20 selnotes 0\n"
n = [0]


def ask(path, settings=None, tune=TUNE, sel=False, kit=None, clef=None, score=None):
    n[0] += 1
    return run("m%02d" % n[0], (SEL if sel else "") + pick(24, *path) + STATE % 50 + "51 notes\n" + HEADS % 52 + "56 a11y windows\n" + QUIT % 58, tune, clef=clef, settings=settings, kit=kit, score=score)


def state(o):
    m = re.findall(r"score clef (\d+) quant (\d+) tool (\d+) rendered (\d+) sel (\d+)", o)[-1]
    return dict(zip(("clef", "quant", "tool", "rendered", "sel"), map(int, m)))


def value(key):
    return json.load(open(os.path.join(OUT, "m%02d" % n[0], "cfg", "gridline", "settings.json")))["values"].get(key)


base = ask(["Select notes"])

if wanted("notes"):
    for i, name in enumerate(("Select notes", "Write notes", "Erase notes")):
        o = ask([name])
        check(state(o)["tool"] == i, name, state(o))
    check(notes(base)[-1] == TUNE and state(base)["sel"] == 0, "nothing else changes", (notes(base), state(base)))

    # with a note selected, a value and the marks are its own
    for name, ticks in (("Whole note", 384), ("Half note", 192), ("Quarter note", 96), ("Eighth note", 48), ("Sixteenth note", 24), ("Dotted", 144), ("Triplet", 64)):
        o = ask(["New note's value", name], sel=True)
        got = [l for t, l, p in notes(o)[-1] if (t, p) == (0, 60)]
        check(got == [ticks], "New note's value, " + name, notes(o))
    for name, pitch in (("Sharp", 61), ("Flat", 59), ("Natural sign", 60)):
        o = ask(["Accidental", name], sel=True)
        check((0, 96, pitch) in notes(o)[-1], "Accidental, " + name, notes(o))
    for name, pitch in (("Up a step in the key", 62), ("Down a step in the key", 59), ("Transpose up", 61), ("Transpose down", 59), ("Octave up", 72), ("Octave down", 48)):
        o = ask(["Transpose", name], sel=True)
        check((0, 96, pitch) in notes(o)[-1] and len(notes(o)[-1]) == 3, "Transpose, " + name, notes(o))
    muted = lambda o: len(re.findall(r"score head .* muted 1", o))
    o = ask(["Mute", "Mute"], sel=True)
    check(muted(o) == 1, "Mute", muted(o))

    o = run("unmute", SEL + pick(24, "Mute", "Mute") + pick(50, "Mute", "Unmute") + HEADS % 76 + QUIT % 82, TUNE, clef=None)
    check(muted(o) == 0, "Unmute", muted(o))

if wanted("clefs"):
    o = ask(["Clef", "Auto"], score={2: dict(clef="bass")})
    check(state(o)["clef"] == state(base)["clef"], "Clef, Auto", (state(o), state(base)))
    for name, mode in (("Treble", 0), ("Bass", 1), ("Grand", 2), ("Alto", 3), ("Tenor", 4), ("Drums", 5)):
        o = ask(["Clef", name])
        check(state(o)["clef"] == mode, "Clef, " + name, state(o))
    HIGH = [(t, l, p + 12) for t, l, p in TUNE]


    def step(o, pitch):  # how many lines and spaces under the staff's top line the first note stands; the part's key
        H, sp, _ = heads(o)
        return round((H[(0, pitch)][1] - top(o)) / sp * 2), keyname(o)


    for name, was, tune, up, key_ in (("As it sounds", 2, TUNE, 0, "C maj"), ("In B\u266d: clarinet, trumpet", 0, TUNE, 1, "D maj"), ("In F: horn", 0, TUNE, 4, "G maj"),
                                      ("In E\u266d: alto saxophone", 0, TUNE, 5, "A maj"), ("In low B\u266d: tenor saxophone, bass clarinet", 0, TUNE, 8, "D maj"),
                                      ("In low E\u266d: baritone saxophone", 0, TUNE, 12, "A maj"), ("An octave higher: guitar, bass", 0, TUNE, 7, "C maj"),
                                      ("An octave lower: piccolo, xylophone", 0, HIGH, -7, "C maj")):
        plain = step(ask(["Select notes"], tune=tune, clef="treble"), tune[0][2])[0]
        o = ask(["Written for", name], tune=tune, clef=None, score={2: dict(clef="treble", written=was)})
        at, k = step(o, tune[0][2])
        check(plain - at == up and k == key_ and notes(o)[-1] == tune, "Written for, " + name, (plain, at, k, notes(o)))

if wanted("view"):
    o = ask(["Finest value", "1/4"])
    check(state(o)["quant"] == 0, "Finest value, 1/4", state(o))
    o = ask(["Finest value", "1/8"])
    check(state(o)["quant"] == 1, "Finest value, 1/8", state(o))
    FINE = [(0, 12, 60), (12, 12, 62), (24, 24, 64)]  # on Auto thirty-seconds
    at_ = lambda o: sorted(int(t) for t in re.findall(r"score head start \d+ .* at (-?\d+)", o))
    o, o2 = ask(["Select notes"], tune=FINE), ask(["Finest value", "1/16"], tune=FINE)
    check(12 in at_(o) and 12 not in at_(o2) and len(at_(o2)) >= 3, "Finest value, 1/16", (at_(o), at_(o2)))
    o = run("finest_auto", pick(24, "Finest value", "1/16") + pick(50, "Finest value", "Auto") + HEADS % 76 + QUIT % 82, FINE, clef=None)
    check(12 in at_(o), "Finest value, Auto", at_(o))
    o = ask(["Finest value", "1/32"])
    check(state(o)["quant"] == 3, "Finest value, 1/32", state(o))
    THIRDS = [(0, 32, 60), (32, 32, 62), (64, 32, 64)]
    trip = lambda o: len(re.findall(r"score tuplet 3", o))
    check(trip(ask(["Select notes"], tune=THIRDS)) == 1 and trip(ask(["Finest value", "Read triplets"], tune=THIRDS)) == 0, "Finest value, Read triplets", trip(o))
    GAP = [(0, 180, 60), (192, 12, 65), (204, 12, 67)]  # let go a thirty-second before the next note
    heads_of = lambda o: len(re.findall(r"score head start 0 pitch 60", o))
    o, o2 = ask(["Select notes"], tune=GAP), ask(["Finest value", "Exact lengths"], tune=GAP)
    check(heads_of(o) == 1 and heads_of(o2) > 1, "Finest value, Exact lengths: a short gap is written", (heads_of(o), heads_of(o2)))
    for name, key_, was in (("All channels", "score.allChannels", False), ("Page view", "score.pageView", False), ("Follow playback", "ui.autoScrollPattern", True)):
        ask([name])
        check((value(key_) if value(key_) is not None else was) is (not was), name + ": changed and remembered", value(key_))
        ask([name], settings={key_: not was})
        check((value(key_) if value(key_) is not None else was) is was, name + ": and back", value(key_))
    o = ask(["Select all"])
    check(state(o)["sel"] == 3, "Select all", state(o))
    o = ask(["Delete"], sel=True)
    check(notes(o)[-1] == TUNE[1:], "Delete", notes(o))
    check("score step" not in o and "score step" in ask(["Step record"]), "Step record: its cursor shows")

    wins = lambda o: set(re.findall(r"A11Y_WINDOW (.*) active=1 hidden=0 child=0", o))
    more = wins(ask(["Note properties..."], sel=True)) - wins(base)
    check(len(more) == 1, "Note properties opens its window", more)
    roll = lambda o: len(re.findall(r"A11Y_WINDOW Piano roll###Piano roll active=1", o))
    shut = run("roll_shut", "56 a11y windows\n" + QUIT % 58, TUNE, hide=("piano",))
    o = run("roll_open", pick(24, "Open the piano roll") + "56 a11y windows\n" + QUIT % 58, TUNE, hide=("piano",))
    check(roll(shut) == 0 and roll(o) == 1, "Open the piano roll", (roll(shut), roll(o)))

print("all checks passed" if not fails else "%d checks failed" % fails)
sys.exit(1 if fails else 0)
