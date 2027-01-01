#!/usr/bin/env python3
# Gridline - K-560: the words of a song under the notes of the Score window, in the app with real keys.
#
#   shown     a word stands under the middle of its note, clear of the staves and notes, hyphens and lines after it
#   typed     letters, space, "-", Backspace at the start, Esc; a line that comes in one go
#   undo      each word is one undo step
#   wide      a bar grows where words would touch; in the page view too
#   pasted    a line from the clipboard, taken back in one step, and more words than notes
#   pixels    the field's text is on the row of the other words, its text cursor right of the last letter, at 100 and 200 %
#   sound     only the words change: notes, places and lengths stay
#   python3 k560_words_app.py <gridline-app> <test_song.gridline.json> <out dir>
import json, os, re, shutil, subprocess, sys

APP, DEMO, OUT = sys.argv[1:4]
fails = 0


def check(ok, what, more=""):
    global fails
    print(("ok - " if ok else "FAIL: ") + what + ("" if ok else "\n   " + str(more)[:1200]))
    fails += 0 if ok else 1


def run(tag, script, notes, page=False, clef="treble", width=900, others=None, settings=None, clip="", scale=1):
    out = os.path.join(OUT, tag)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "cfg", "home"))
    os.makedirs(os.path.join(out, "cfg", "gridline"))
    d = json.load(open(DEMO))
    s = d.get("song", d)
    s["patterns"][0]["notes"] = dict({"22": notes}, **(others or {}))
    s["patterns"][0]["steps"] = {}
    s["playlist"] = [dict(id=900, length=0, pattern=19, start=0, track=0)]
    path = os.path.join(out, "song.gridline.json")
    json.dump(d, open(path, "w"))
    size = "9 move 918 398\n10 down 0\n11 move %d 420\n12 move %d 398\n14 up 0\n" % (width, 20 + width - 2) if width != 900 else ""
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write("3 toasts clear\n4 typing off\n5 layout open Score\n6 parts score clef %s\n7 windowat Score 20 80\n" % clef + size + script.replace("SAVE", 'save "%s"' % os.path.join(out, "saved.gridline.json")))
    json.dump({"format": "gridline-settings", "values": dict({"score.pageView": True} if page else {}, **(settings or {}))}, open(os.path.join(out, "cfg", "gridline", "settings.json"), "w"))
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"), HOME=os.path.join(out, "cfg", "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_DEV_SCORE="1", GRIDLINE_DEV_CLIPBOARD=clip,
               GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_QUIET_WINDOWS="1")
    r = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "%dx%d" % (1440 * scale, 900 * scale), "--ui-scale", str(scale), "--edit", "0", "2", "--hide", "rack", "--hide", "mixer",
                        "--dev-input", os.path.join(out, "in.txt")], env=env, capture_output=True, text=True, timeout=180)
    open(os.path.join(out, "run.log"), "w").write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    if r.returncode != 0:
        print("FAIL: %s: gridline-app ended with %d" % (tag, r.returncode))
        sys.exit(1)
    saved = os.path.join(out, "saved.gridline.json")
    song = json.load(open(saved)) if os.path.exists(saved) else {}
    ns = song.get("song", song).get("patterns", [{}])[0].get("notes", {}).get("22", [])
    return r.stdout, sorted(ns, key=lambda n: (n["start"], n["pitch"]))


def note(t, p, word=None, goes=False, length=96, **more):
    return dict(start=t, length=length, pitch=p, velocity=100, **(dict(word=word) if word else {}), **(dict(goesOn=True) if goes else {}), **more)


def words(ns):
    return " ".join(n.get("word", ".") + ("~" if n.get("goesOn") else "") for n in ns)


F = r"(-?[\d.]+)"


class Dump:
    def __init__(self, out):
        b = out
        self.words = {m[0]: tuple(float(v) for v in m[2:5]) + (m[5] == "1",) for m in re.findall(r"score word (\S+) part (.+?) x %s %s y %s muted (\d)" % (F, F, F), b)}
        self.heads = {(int(t), int(p)): (float(x), float(y)) for t, p, x, y in re.findall(r"score head start (-?\d+) pitch (\d+) sel \d x (\S+) y (\S+)", b)}
        self.sp = float(re.findall(r"score head .* sp (\S+)", b)[-1])
        self.held = {m[0]: [float(v) for v in m[1:]] for m in re.findall(r"score held (\S+) x %s %s y %s" % (F, F, F), b)}
        self.hyphens = [(m[0], float(m[1])) for m in re.findall(r"score hyphen (\S+) x %s in" % F, b)]
        self.field = re.findall(r'score field %s %s %s %s text %s %s active (\d) "(.*)"' % ((F,) * 6), b)

    def under(self, word, head):  # its middle under the note's head
        x0, x1 = self.words[word][:2]
        return abs((x0 + x1) / 2 - self.heads[head][0]) <= 1.0

    def apart(self):  # words of one line, left to right
        by = {}
        for x0, x1, y, _ in self.words.values():
            by.setdefault(y, []).append((x0, x1))
        return all(b[0] >= a[1] + 4.9 for row in by.values() for a, b in zip(sorted(row), sorted(row)[1:]))


os.makedirs(OUT, exist_ok=True)
T = [0, 96, 192, 288, 384, 480, 576, 672]
P = [67, 69, 71, 72, 74, 72, 71, 69]
PLAIN = [note(t, p) for t, p in zip(T, P)]
LOOK = "24 parts score heads\n28 quit\n"

# ---- shown ----
o, _ = run("bare", LOOK, PLAIN)
bare = Dump(o)
check(not bare.words and "score field" not in o, "shown: no words, nothing there", bare.words)
W = [note(0, 67, "In"), note(96, 69, "the"), note(192, 71, "ri", True), note(288, 72, "ver"), note(384, 74, "gold"), note(480, 72, "-"), note(576, 71, "-"), note(672, 69, "me", muted=True)]
o, _ = run("shown", LOOK, W)
d = Dump(o)
check(set(d.words) == {"In", "the", "ri", "ver", "gold", "me"}, "shown: every word, and no sign for a held note", d.words)
check(all(d.under(w, h) for w, h in (("In", (0, 67)), ("the", (96, 69)), ("ri", (192, 71)), ("ver", (288, 72)), ("gold", (384, 74)))), "shown: each under the middle of its note", (d.words, d.heads))
check(len({v[2] for v in d.words.values()}) == 1 and d.words["In"][2] > max(y for _, y in d.heads.values()) + 2 * d.sp, "shown: on one line under the staff", d.words)
check(len(d.hyphens) == 1 and d.words["ri"][1] < d.hyphens[0][1] < d.words["ver"][0], "shown: a hyphen between the syllables", d.hyphens)
check("gold" in d.held and d.held["gold"][0] > d.words["gold"][1] and abs(d.held["gold"][1] - d.heads[(576, 71)][0]) < d.sp, "shown: a line to the last note it is held over", d.held)
check(d.words["me"][3] and not d.words["In"][3], "shown: a muted note's word is pale")
long = [note(0, 67, "won", True, 336), note(336, 69, "der", True, 48), note(384, 71, "ful", True, 96), note(480, 72, "ly", False, 96), note(576, 74, "be", True, 192), note(768, 72, "yond", False, 384)]
for t in range(0, 14):  # (syllables of many widths on both sides of a bar line)
    long[1]["word"], long[2]["word"] = "der" + "i" * (t // 2), "ful" + "l" * (t % 5)
    o, _ = run("over", LOOK, long)
    lines = [(m[0], float(m[1]), float(m[2])) for m in re.findall(r"score hyphen (\S+) x %s in .* line %s" % (F, F), o)]
    if not (len(lines) == 4 and all(l < 0 or abs(x - l) >= 5.5 for _, x, l in lines)):
        break
check(len(lines) == 4 and all(l < 0 or abs(x - l) >= 5.5 for _, x, l in lines), "shown: a hyphen near a bar line stands beside it, not on it", (t, lines))
low = [note(0, 48, "deep"), note(96, 72, "high")]
o, _ = run("low", LOOK, low)
d = Dump(o)
check(d.words["deep"][2] - 6 >= d.heads[(0, 48)][1] + 0.5 * d.sp + d.sp / 3, "shown: under a low note too, a third of a space from it", (d.words, d.heads, d.sp))
o, _ = run("grand", LOOK, [note(0, 72, "up"), note(0, 48), note(96, 74, "there"), note(96, 50)], clef="grand")
d = Dump(o)
check(d.heads[(0, 72)][1] < d.words["up"][2] < d.heads[(0, 48)][1], "shown: between the staves of a grand staff", (d.words, d.heads))
o, _ = run("tight", LOOK, [note(0, 57, "low"), note(0, 64)], clef="grand")
d = Dump(o)
check(all(abs(d.words["low"][2] - y) >= 6 + d.sp / 3 for _, y in d.heads.values()), "shown: clear of the notes between two staves", (d.words, d.heads))

# ---- typed ----
START = '16 menu open scmenu\n20 atitem "Words"\n22 down 0\n23 up 0\n'
o, ns = run("typed", START + '30 text I\n31 text n\n34 parts score heads\n38 text " "\n42 text "the ri"\n46 text -\n50 text ver\n54 parts score heads\n58 text " gold"\n62 text " "\n66 text -\n70 text -\n74 text me\n78 parts score state\n80 sdlkey escape down\n81 sdlkey escape up\n90 SAVE\n94 parts score heads\n98 quit\n', PLAIN)
check(words(ns) == "In the ri~ ver gold - - me", "typed: letters, spaces and hyphens go from note to note", words(ns))
check([(n["start"], n["pitch"], n["length"], n["velocity"]) for n in ns] == [(t, p, 96, 100) for t, p in zip(T, P)], "sound: the notes stay as they are", ns)
f = Dump(o).field
check(len(f) == 2 and f[0][6] == "1" and f[0][7] == "In" and f[1][7] == "ver", "typed: the field holds the word being typed, and is gone after Esc", f)
x0, y0, x1, y1, t0, t1 = [float(v) for v in f[1][:6]]
check(abs((t0 - x0) - (x1 - t1 - 1)) <= 1.01, "typed: as much room right of the text cursor as left of the text", f[1])
sel = re.findall(r"score clef .* sel (\d+)", o)
check(sel == ["1"], "typed: the note is the selected one", sel)

o, ns = run("line", START + '30 text "Be with me to-mor-row"\n40 SAVE\n44 quit\n', PLAIN)
check(words(ns) == "Be with me to~ mor~ row . .", "typed: a whole line at once", words(ns))
o, ns = run("over", START + '30 text "a b c d e f g h i j"\n36 hint\n40 SAVE\n44 parts score heads\n48 quit\n', PLAIN)
check(words(ns) == "a b c d e f g h" and "score field" not in o, "typed: after the last note it ends", words(ns))
o, ns = run("hold", START + '30 text "go - on"\n40 SAVE\n44 quit\n', PLAIN)
check(words(ns)[:7] == "go - on", "typed: the space after a held note is its own", words(ns))
BACK = "%d sdlkey backspace down\n%d sdlkey backspace up\n"
o, ns = run("back", START + "30 text \"on th\"\n" + "".join(BACK % (34 + 4 * k, 35 + 4 * k) for k in range(3)) + "50 text e\n54 parts score heads\n58 SAVE\n62 quit\n", PLAIN)
check(words(ns)[:5] == "one .", "typed: Backspace at the start goes back to the word before", words(ns))
o, ns = run("keep", START + '30 text " "\n34 text " "\n38 text " "\n42 text sea\n46 SAVE\n50 quit\n', W)
check(words(ns) == "In the ri~ sea gold - - me", "typed: passing by leaves words and hyphens, typing replaces one", words(ns))
o, ns = run("chosen", START + "30 text x\n34 SAVE\n38 quit\n", PLAIN)
check(words(ns).startswith("x ."), "typed: with no note selected it starts at the first", words(ns))
chord = [note(0, 60), note(0, 64), note(0, 67), note(96, 65)]
o, ns = run("chord", START + '30 text "all one"\n40 SAVE\n44 quit\n', chord)
check(words(ns) == "all all all one", "typed: a chord's notes all have its word", words(ns))
two = [note(0, 72), note(0, 48, length=48), note(48, 50, length=48), note(96, 74)]
o, ns = run("staves", START + '30 text "one two"\n40 SAVE\n44 quit\n', two, clef="grand")
check({(n["start"], n["pitch"]): n.get("word", ".") for n in ns} == {(0, 72): "one", (0, 48): "one", (48, 50): ".", (96, 74): "two"}, "typed: the way goes along the staff it is on", ns)

# (after the last note nothing typed can reach the shortcuts)
o, ns = run("last", START + '30 text "a b c d e f g h"\n36 text " "\n40 text x\n44 parts score heads\n48 SAVE\n52 quit\n', PLAIN)
f = Dump(o).field
check(words(ns) == "a b c d e f g hx" and len(f) == 1 and f[0][6] == "1", "typed: a space after the last note leaves the field open", (words(ns), f))

# ---- pasted ----
PASTE = "30 sdlkey v down ctrl\n31 sdlkey v up ctrl\n"
UNDO1 = "38 sdlkey z down ctrl\n39 sdlkey z up ctrl\n"
CLIP = "Be with me\nto-mor-row"
o, ns = run("paste", START + PASTE + "44 SAVE\n48 quit\n", PLAIN, clip=CLIP)
check(words(ns) == "Be with me to~ mor~ row . .", "pasted: a line from the clipboard goes from note to note", words(ns))
o, ns = run("paste_undo", START + PASTE + UNDO1 + "44 SAVE\n48 quit\n", PLAIN, clip=CLIP)
check(words(ns) == ". . . . . . . .", "pasted: one undo takes all of it back", words(ns))
o, ns = run("paste_all", START + PASTE + "44 SAVE\n48 quit\n", PLAIN, clip="a b c d e f g h\n")
check(words(ns) == "a b c d e f g h" and "left for" not in o, "pasted: as many words as notes, no notice", words(ns))
o, ns = run("paste_more", START + PASTE + "36 toasts list\n44 SAVE\n48 quit\n", PLAIN, clip="a b c d e f g h i to-day k")
check(words(ns) == "a b c d e f g h" and "No note left for 3 words" in o, "pasted: more words than notes: a notice says how many were left out", (words(ns), re.findall(r".*left for.*", o)))


# ---- pixels ----
def ppm(path):
    b = open(path, "rb").read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", b)
    return int(m[1]), b[m.end():]


for scale in (1, 2):
    shot = os.path.join(OUT, "pixels_%d.ppm" % scale)
    o, _ = run("pixels_%d" % scale, START + '30 text w\n31 text i\n32 text t\n36 parts score heads\n37 shot "%s"\n44 quit discard\n' % shot, [note(0, 67), note(96, 69, "wit"), note(192, 71)], scale=scale)
    d = Dump(o)
    w, px = ppm(shot)
    os.remove(shot)

    def ink(x0, x1, y0, y1):  # the letters' columns and rows, and the text cursor's columns
        at = lambda x, y: tuple(px[3 * (y * w + x):3 * (y * w + x) + 3])
        X, Y = range(int(x0 * scale), int(x1 * scale)), range(int(y0 * scale), int(y1 * scale))
        ground = sum(at(X[0], Y[0]))
        dark = {(x, y): abs(sum(at(x, y)) - ground) for x in X for y in Y if max(at(x, y)) - min(at(x, y)) < 40}
        text = [k for k, v in dark.items() if v > 0.3 * max(dark.values())]
        cursor = [x for x in X for y in Y if max(at(x, y)) - min(at(x, y)) > 90]
        return [x for x, _ in text], [y for _, y in text], cursor

    fx0, fy0, fx1, fy1, t0, t1 = [float(v) for v in d.field[0][:6]]
    fx, fy, cursor = ink(t0 - 1, fx1 - 4, (fy0 + fy1) / 2 - 6, (fy0 + fy1) / 2 + 6)
    wx0, wx1, wy, _ = d.words["wit"]
    wcols, wrows, _ = ink(wx0 - 2, wx1 + 2, wy - 7, wy + 7)
    check(fy and wrows and (min(fy), max(fy)) == (min(wrows), max(wrows)), "pixels: the field's letters are on the row of the other words at %d %%" % (100 * scale), (fy and (min(fy), max(fy)), wrows and (min(wrows), max(wrows))))
    check(cursor and fx and wcols and min(cursor) > min(fx) + max(wcols) - min(wcols), "pixels: the text cursor is right of the last letter at %d %%" % (100 * scale), (sorted(set(cursor)), sorted(set(fx)), sorted(set(wcols))))

# ---- undo ----
UNDO = "%d sdlkey z down ctrl\n%d sdlkey z up ctrl\n"
o, ns = run("undo", START + '30 text o\n31 text n\n32 text e\n34 text " "\n36 text t\n37 text w\n38 text o\n' + UNDO % (44, 45) + "50 parts score heads\n54 SAVE\n58 quit\n", PLAIN)
check(words(ns).startswith("one . ") and Dump(o).field[0][7] == "", "undo: takes back the word being typed, whole", (words(ns), Dump(o).field))
o, ns = run("undo2", START + '30 text o\n31 text n\n32 text e\n34 text " "\n36 text t\n37 text w\n38 text o\n' + UNDO % (44, 45) + UNDO % (48, 49) + "54 SAVE\n58 quit\n", PLAIN)
check(words(ns).startswith(". . "), "undo: then the one before", words(ns))

# ---- wide ----
LONG = [note(t, p, w) for t, p, w in zip(T, P, ("everything", "considered", "nevertheless", "notwithstanding", "a", "b", "extraordinary", "circumstances"))]
for page in (False, True):
    o, _ = run("long_%d" % page, LOOK, LONG, page=page, width=600)
    d = Dump(o)
    check(len(d.words) == 8 and d.apart(), "wide: long words never touch" + (" in rows" if page else ""), d.words)
o, _ = run("wide", LOOK, W, width=1300)
a, b = Dump(o), bare
gaps = lambda v: [v.heads[(T[k + 1], P[k + 1])][0] - v.heads[(T[k], P[k])][0] for k in range(7)]
check(all(abs(x - y) < 3.1 for x, y in zip(gaps(a), gaps(b))), "wide: short words move next to nothing", (gaps(a), gaps(b)))

print("%d failed" % fails if fails else "all passed")
sys.exit(1 if fails else 0)
