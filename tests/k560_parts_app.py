#!/usr/bin/env python3
# Gridline - K-560 S9: a transposed part and several channels on one page of the Score, in the app with real clicks and keys.
#
#   written   a part for a clarinet stands a tone higher, in its own key; what is written, moved or erased still sounds as it did
#   all       every channel with notes under each other, clear of each other; a click on another one's staff edits that one
#   guard     the other channels' notes cannot be changed: not by a box, the eraser or a key
# It comes in parts, a test for each, so that none is slow; without part: it is all of them.
#   part:written  written for another instrument
#   part:names    how notes and keys are called
#   part:signs    given signs, chord names, all channels
#   python3 k560_parts_app.py <gridline-app> <test_song.gridline.json> <out dir> [part:<name>]
import json, os, re, shutil, subprocess, sys

APP, DEMO, OUT = sys.argv[1:4]
PART = sys.argv[4].split(":")[1] if len(sys.argv) > 4 else ""
if PART not in ("", "written", "names", "signs"):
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


def run(tag, script, notes, page=False, clef="treble", width=900, settings=None, kit=None, chan=2, others=None, score=None, song=None):
    out = os.path.join(OUT, tag)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "cfg", "home"))
    os.makedirs(os.path.join(out, "cfg", "gridline"))
    path = song or os.path.join(out, "song.gridline.json")
    if not song:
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


TUNE = [(0, 96, 60), (96, 96, 64), (192, 96, 66)]
top = lambda o: float(re.findall(r"score staff top (\S+)", o)[-1])
keyname = lambda o: re.findall(r"score view .* key (.*)", o)[-1]


# --- written for another instrument
def places(o):
    H, sp, _ = heads(o)
    return {k: round((v[1] - top(o)) / sp * 2) for k, v in H.items()}


CLAR = {2: dict(clef="treble", written=2)}
FLAT = [(0, 96, 70)]
MENU = lambda f, *rows: "%d menu open scmenu\n" % f + "".join('%d atitem "%s"\n%d down 0\n%d up 0\n' % (f + 6 + 10 * i, r, f + 8 + 10 * i, f + 9 + 10 * i) for i, r in enumerate(rows))
hint = lambda o: re.findall(r"^hint frame \d+: (.*)", o, re.M)[-1]
_demo = json.load(open(DEMO))
_song = _demo.get("song", _demo)
_was = DEMO
if wanted("written"):
    plain = run("plain", HEADS % 20 + QUIT % 26, TUNE)
    o = run("clarinet", HEADS % 20 + QUIT % 26, TUNE, clef=None, score=CLAR)
    A, B = places(plain), places(o)
    check(A[(0, 60)] - B[(0, 60)] == 1 and A[(96, 64)] - B[(96, 64)] == 1, "written: a tone higher on the staff, the same notes", (A, B))
    check(keyname(plain) == "C maj" and keyname(o) == "D maj", "written: in its own key", (keyname(plain), keyname(o)))
    music = lambda o: float(re.findall(r"score view music (\S+)", o)[-1])
    check(abs(music(o) - music(plain) - 2 * 1.05 * heads(o)[1]) < 1.6, "written: with its signature, two sharps, in a song without a key", (music(plain), music(o)))
    H, sp, d = heads(o)
    x, y = H[(0, 60)][:2]
    o = run("clar_write", "14 parts score tool draw\n" + click(20, d.place[288][0], y) + "28 notes\n" + QUIT % 32, TUNE, clef=None, score=CLAR)
    check((288, 60) in songs(o)[0], "written: a click on the line of the written D writes the C that sounds", songs(o))
    o = run("clar_drag", drag(20, [(x, y), (x, y - sp * 0.5)]) + "40 notes\n" + QUIT % 44, TUNE, clef=None, score=CLAR)
    check((0, 62) in songs(o)[0], "written: dragged from the written D to E it goes from C to D", songs(o))
    o = run("clar_sign", click(20, x, y) + '28 menu open scmenu\n32 atitem "Accidental"\n34 down 0\n35 up 0\n39 atitem "Sharp"\n41 down 0\n42 up 0\n48 notes\n' + QUIT % 52, TUNE, clef=None, score=CLAR)
    check((0, 61) in songs(o)[0], "written: a sharp on the written D sounds a semitone higher than C", songs(o))
    o = run("clar_menu", '8 menu open scmenu\n12 atitem "Written for"\n14 down 0\n15 up 0\n19 atitem "As it sounds"\n21 down 0\n22 up 0\n' + HEADS % 28 + key(34, "z", "ctrl") + HEADS % 42 + "46 notes\n" + QUIT % 50, TUNE, clef=None, score=CLAR)
    keys = re.findall(r"score view .* key (.*)", o)
    check(keys == ["C maj", "D maj"] and songs(o)[0] == [(0, 60), (96, 64), (192, 66)], "written: chosen in the menu, one undo step, no note touched", (keys, songs(o)))
    # B7 in the song: a tone higher it is C#7, and its notes keep their letters' distance (B to C#, F# to G#)
    _song["harmony"] = dict(v=1, chords=[dict(id=950, start=0, length=384, symbol="B7", root=11, quality="7", flat=False)])
    _song["markers"] = [dict(name="", pos=0, keyRoot=2, keyScale=15)]
    DEMO, _was = os.path.join(OUT, "b7.json"), DEMO
    json.dump(_demo, open(DEMO, "w"))
    B7 = [(0, 96, 59), (96, 96, 66)]
    o1, o = run("b7", HEADS % 20 + QUIT % 26, B7), run("b7_clar", HEADS % 20 + QUIT % 26, B7, clef=None, score=CLAR)
    DEMO = _was
    chords = lambda o: re.findall(r"score chord (\S+)", o)[-1]
    check(chords(o1) == "B7" and chords(o) == "C♯7", "written: the chord B7 is C♯7, not Db7", (chords(o1), chords(o)))
    A, B = places(o1), places(o)
    check(A[(0, 59)] - B[(0, 59)] == 1 and A[(96, 66)] - B[(96, 66)] == 1, "written: its notes stand one step higher, C# and G#", (A, B))
    # A sharp, a flat and a natural on the written C sharp of B7: the same line all along, and the note that sounds is right.
    DEMO = os.path.join(OUT, "b7.json")
    x, y = heads(o)[0][(0, 59)][:2]
    o = run("b7_signs", click(20, x, y) + MENU(28, "Accidental", "Natural sign") + "50 notes\n" + HEADS % 52 + MENU(56, "Accidental", "Sharp") + "78 notes\n" + HEADS % 80 + QUIT % 84, B7, clef=None, score=CLAR)
    at = [re.findall(r"score head start 0 pitch (\d+) sel \d x \S+ y (\S+)", b)[0] for b in (o[:o.index("score end")], o[o.index("score end") + 9:])]
    check([n[0] for n in songs(o)] == [(0, 58), (0, 59)] and at == [("58", at[0][1]), ("59", at[0][1])] and abs(float(at[0][1]) - y) < 0.6, "signs: C sharp, C, C sharp again: on one line, and it sounds B flat, B", (songs(o), at, y))
    # The key's name here and in the chord lane: pointing at it says the other one, and only there.
    tip = lambda o: re.findall(r"tooltip frame \d+: ?(.*)", o)
    KEY = dict(clef=None, song=os.path.join(OUT, "b7_signs", "song.gridline.json"))
    low = 80 + 318 - 12  # the line at the bottom of the window
    check(tip(run("tip", "20 move 40 %d\n100 tooltip\n" % low + QUIT % 104, None, **KEY)) == ["Key in the chord lane: D Phrygian dominant"], "key: the tooltip gives the chord lane's name", "")
    check(tip(run("tip_beside", "20 move 700 %d\n100 tooltip\n" % low + QUIT % 104, None, **KEY)) == [""], "key: beside it there is none", "")
    check(tip(run("tip_own", "20 move 40 %d\n100 tooltip\n" % low + QUIT % 104, None, clef="treble", song=os.path.join(OUT, "b7", "song.gridline.json"))) == [""], "key: nor where both say the same", "")
    # Step record: the key played is the note that sounds; the page writes it a tone higher.
    o = run("clar_step", "8 menu open scmenu\n14 atitem \"Step record\"\n16 down 0\n17 up 0\n20 typing on\n" + key(26, "q") + "34 notes\n" + HEADS % 36 + QUIT % 42, [], clef=None, score=CLAR)
    got = songs(o)[0]
    check(len(got) == 1 and got[0][1] == 60, "step: the key for C enters the C that sounds", got)
    if got:
        check(places(o)[got[0]] == places(run("clar_c", HEADS % 20 + QUIT % 26, [(0, 96, 60)], clef=None, score=CLAR))[(0, 60)], "step: and it is written as D", places(o))
    # Saved and opened again: the same page.
    saved = os.path.join(OUT, "saved.gridline.json")
    page = run("b7_save", HEADS % 20 + '26 save "%s"\n' % saved + QUIT % 34, B7, clef=None, score=CLAR)
    again = run("b7_again", HEADS % 20 + QUIT % 26, None, clef=None, song=saved)
    check(places(again) == places(page) and chords(again) == "C♯7" and keyname(again) == keyname(page), "saved: opened again it is written the same", (places(again), places(page), chords(again), keyname(again)))
    DEMO = _was

    # Where the page writes a note is where it is taken: B flat in C major stands on B's line and is moved from there.
    for tag, score in (("own", None), ("clar", CLAR)):
        kw = dict(clef="treble" if score is None else None, score=score)
        H, sp, d = heads(run("flat_" + tag, HEADS % 20 + QUIT % 26, FLAT, **kw))
        x, y = H[(0, 70)][:2]
        beat = d.place[96][0] - d.place[0][0]
        o = run("flat_side_" + tag, drag(20, [(x, y), (x + beat, y)]) + "40 notes\n" + QUIT % 44, FLAT, **kw)
        check(songs(o)[0] == [(96, 70)], "place: dragged sideways a B flat stays B flat (%s)" % tag, songs(o))
        o = run("flat_up_" + tag, drag(20, [(x, y), (x, y - sp * 0.5)]) + "40 notes\n" + QUIT % 44, FLAT, **kw)
        check(songs(o)[0] == [(0, 72)], "place: dragged a step up it is C (%s)" % tag, songs(o))
        o = run("flat_key_" + tag, click(20, x, y) + MENU(28, "Transpose", "Up a step in the key") + "50 notes\n" + MENU(56, "Transpose", "Down a step in the key") + "78 notes\n" + QUIT % 84, FLAT, **kw)
        check(songs(o) == [[(0, 72)], [(0, 71)]], "place: up a step it is C, down again the key's own note (%s)" % tag, songs(o))

if wanted("names"):
    # Sharps and flats are their own signs in all the text the Score draws, and a note is called as the page writes it.
    said = lambda o: re.findall(r"^score status (.*)", o, re.M)[-1]
    for tag, root, scale, want in (("maj", 1, 1, "D♭ maj"), ("min", 10, 2, "B♭ min"), ("sharp", 6, 1, "F♯ maj"), ("blues", 10, 12, "B♭ Blues")):
        _song["harmony"], _song["markers"] = dict(v=1, chords=[]), [dict(name="", pos=0, keyRoot=root, keyScale=scale)]
        DEMO = os.path.join(OUT, "signs_%s.json" % tag)
        json.dump(_demo, open(DEMO, "w"))
        check(said(run("signs_" + tag, HEADS % 20 + QUIT % 26, FLAT)).split("  ")[0].lower() == want.lower(), "text: the key %s" % want, said(run("signs_" + tag, HEADS % 20 + QUIT % 26, FLAT)))
    DEMO = _was
    for tag, p, want in (("flat", 70, "B♭4"), ("sharp", 61, "C♯4"), ("plain", 71, "B4")):
        H = heads(run("name_" + tag, HEADS % 20 + QUIT % 26, [(0, 96, p)]))[0]
        x, y = H[(0, p)][:2]
        o = run("name_sel_" + tag, click(20, x, y) + HEADS % 30 + "34 hint\n" + QUIT % 40, [(0, 96, p)])
        check(": %s, " % want in said(o), "text: the selected note is %s" % want, said(o))
        check(hint(o).startswith(want + "  "), "text: and so says the hint over it", hint(o))
    # In a part for a transposing instrument it is called as it is written and as it sounds, also where only the octave differs.
    _song["markers"] = [dict(name="", pos=0, keyRoot=3, keyScale=1)]
    DEMO = os.path.join(OUT, "names_flat.json")
    json.dump(_demo, open(DEMO, "w"))
    for tag, by, demo, p, want in (("clar", 2, _was, 60, "D4 (sounds C4)"), ("clar_sharp", 2, _was, 61, "D♯4 (sounds C♯4)"), ("clar_flats", 2, DEMO, 68, "B♭4 (sounds A♭4)"),
                                   ("alto", 9, _was, 60, "A4 (sounds C4)"), ("alto_flat", 9, _was, 70, "G5 (sounds B♭4)"), ("bass", 12, _was, 60, "C5 (sounds C4)")):
        DEMO, part = demo, dict(clef=None, score={2: dict(clef="treble", written=by)})
        N = [(0, 96, p), (96, 96, p + 4)]
        x, y = heads(run("part_" + tag, HEADS % 20 + QUIT % 26, N, **part))[0][(0, p)][:2]
        o = run("part_sel_" + tag, click(20, x, y) + HEADS % 30 + "34 hint\n" + key(38, "a", "ctrl") + HEADS % 44 + QUIT % 50, N, **part)
        one, two = re.findall(r"^score status (.*)", o, re.M)
        check(": %s, " % want in one and hint(o).startswith(want + "  "), "text: %s" % want, (one, hint(o)))
        check("sounds " not in two.split("·")[0] and "Bar" not in two, "text: two selected notes name none (%s)" % tag, two)
    # The line for one selected note is all in one language: every part of it is translated, or none.
    LINE = ("Bar %d, beat %d: %s, %s, velocity %d", "%s (sounds %s)", "%s beats", "dotted %s", "triplet %s", "whole", "half", "quarter", "eighth", "sixteenth", "thirty-second", "%d note selected")
    said = {}
    for lang in ("de", "es", "fr", "ja", "pt_BR"):
        po = open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets", "i18n", lang + ".po"), encoding="utf-8").read()
        said[lang] = {t: m.group(1) for t in LINE for m in [re.search(r'(?<!plural)\nmsgid "%s"\n(?:msgid_plural .*\n)?msgstr(?:\[0\])? "(.+)"' % re.escape(t), po)] if m}
        check(len(said[lang]) in (0, len(LINE)), "text: the line for a note is all translated or not at all (%s)" % lang, [t for t in LINE if t not in said[lang]])
    # In a narrow window it is whole: the count beside it goes first.
    DEMO = os.path.join(OUT, "names_flat.json")
    for lang in ("", "de", "fr", "ja"):
        part = dict(clef=None, score={2: dict(clef="treble", written=2)}, width=300)
        N = [(0, 144, 68)]
        os.environ["GRIDLINE_LANG"] = lang
        x, y = heads(run("narrow_" + lang, HEADS % 20 + QUIT % 26, N, **part))[0][(0, 68)][:2]
        o = run("narrow_sel_" + lang, click(20, x, y) + HEADS % 30 + QUIT % 36, N, **part)
        del os.environ["GRIDLINE_LANG"]
        line, wide, room = re.findall(r"^score status (.*)\nscore line wide (\S+) of (\S+)", o, re.M)[-1]
        check(said.get(lang, {}).get("%s (sounds %s)", "%s (sounds %s)") % ("B♭4", "A♭4") in line and float(wide) <= float(room), "text: whole in a narrow window (%s)" % (lang or "en"), (line, wide, room))
    DEMO = _was

if wanted("signs"):
    # K-657: a note given a sign stays written with it. D made flat is D flat in C major too (on the D's line), an octave up and after a save;
    # moved a semitone it is an ordinary note. For a clarinet it is E flat. Two notes at once are one step for Undo.
    for tag, score in (("own", None), ("clar", CLAR)):
        kw = dict(clef="treble" if score is None else None, score=score)
        TWO = [(0, 96, 62), (96, 96, 69)]
        before = run("sign_" + tag, HEADS % 20 + QUIT % 26, TWO, **kw)
        x, y = heads(before)[0][(0, 62)][:2]
        was, saved = places(before), os.path.join(OUT, "sign_%s.gridline.json" % tag)
        o = run("sign_flat_" + tag, click(20, x, y) + key(26, "a", "ctrl") + MENU(30, "Accidental", "Flat") + HEADS % 54 + '56 save "%s"\n' % saved + key(60, "up", "shift") + "64 notes\n" + HEADS % 66 +
                key(70, "up") + "74 notes\n" + HEADS % 76 + "".join(key(80 + 4 * k, "z", "ctrl") for k in range(3)) + "96 notes\n" + QUIT % 100, TWO, **kw)
        ends = [m.end() for m in re.finditer(r"^score end .*\n(?:score bar .*\n)?", o, re.M)]
        flat, octave, moved = (places(o[a:b]) for a, b in zip([0] + ends, ends))
        check(flat == {(0, 61): was[(0, 62)], (96, 68): was[(96, 69)]}, "sign: D and A made flat stay on their lines (%s)" % tag, (was, flat))
        check(octave == {(0, 73): was[(0, 62)] - 7, (96, 80): was[(96, 69)] - 7}, "sign: an octave up too (%s)" % tag, (was, octave))
        check(moved == {(0, 74): was[(0, 62)] - 7, (96, 81): was[(96, 69)] - 7}, "sign: a semitone on they are D and A (%s)" % tag, (was, moved))
        check(songs(o)[-1] == [(0, 62), (96, 69)], "sign: three steps back is the start (%s)" % tag, songs(o))
        check(open(saved).read().count("writtenAs") == 2, "sign: both are in the project (%s)" % tag, "")
        x, y = heads(o[:ends[0]])[0][(0, 61)][:2]
        o = run("sign_again_" + tag, "20 move %d %d\n23 hint\n" % (round(x), round(y)) + HEADS % 24 + QUIT % 30, None, clef=kw["clef"], song=saved)
        check(places(o) == flat, "sign: opened again they are written the same (%s)" % tag, flat)
        # One journey: opened, copied, pasted, an octave up, saved; then back to before the paste.
        end = os.path.join(OUT, "sign_end_%s.gridline.json" % tag)
        j = run("sign_way_" + tag, key(20, "a", "ctrl") + key(24, "c", "ctrl") + key(28, "v", "ctrl") + key(34, "up", "shift") + '40 notes\n42 save "%s"\n' % end + key(48, "z", "ctrl") + key(52, "z", "ctrl") +
                "58 notes\n" + HEADS % 60 + QUIT % 66, None, clef=kw["clef"], song=saved)
        s_ = json.load(open(end))
        kept_ = sorted((n["pitch"], n.get("writtenAs")) for n in s_.get("song", s_)["patterns"][0]["notes"]["22"])
        check(kept_ == [(61, "Db"), (68, "Ab"), (73, "Db"), (80, "Ab")], "sign: copied, pasted and an octave up all have theirs (%s)" % tag, (kept_, songs(j)))
        check(places(j) == flat, "sign: and undone the page is as it was (%s)" % tag, (songs(j), flat))
        check(hint(o).startswith("D♭4  " if score is None else "E♭4 (sounds D♭4)  "), "sign: the hint over the first one calls it D flat (%s)" % tag, hint(o))
    # Chord names are never cut: where two would touch, the bar grows. A chord on every beat, one between two notes, one before a bar line.
    _song["harmony"], _song["markers"] = dict(v=1, chords=[]), [dict(name="", pos=0, keyRoot=3, keyScale=1)]
    _song["harmony"]["chords"] = [dict(id=950 + k, start=k * 96 + (48 if k == 6 else 0), length=96, symbol=n, root=r, quality=q, flat=n[1:2] == "b")
                                  for k, (n, r, q) in enumerate([("C#m7b5", 1, "m7b5"), ("F#7(b9)", 6, "7(b9)"), ("Bbmaj7", 10, "maj7"), ("Ebm7", 3, "m7")] * 4)]
    DEMO = os.path.join(OUT, "dense.json")
    json.dump(_demo, open(DEMO, "w"))
    BEATS = [(k * 96, 96, 60 + k % 7) for k in range(16)]
    for tag, page, zoom, width in (("line", False, "", 900), ("small", False, "zoom out\n", 900), ("page", True, "", 900), ("page_narrow", True, "", 600)):
        o = run("dense_" + tag, "".join("%d parts score %s" % (16 + k, zoom) for k in range(5) if zoom) + HEADS % 24 + QUIT % 30, BEATS, page=page, width=width)
        got = [(n, float(w), float(room)) for n, w, room in re.findall(r"score chord (\S+) x \S+ wide (\S+) of (\S+)", o)]
        check(len(got) >= (4 if tag == "page_narrow" else 6) and all(w <= room for _, w, room in got), "chords: no name is cut (%s)" % tag, got)
    # Where the names have room nothing moves: with short names every note, moment and row is exactly as far
    # right as without chords (a page has a line for them, so its rows stand lower).
    _long, ROOM = _song["harmony"]["chords"], {}
    for k, page in ((k, page) for k in ("short", "none") for page in (False, True)):
        _song["harmony"]["chords"] = [dict(id=950 + i, start=i * 96, length=96, symbol="C", root=0, quality="", flat=False) for i in range(16)] if k == "short" else []
        json.dump(_demo, open(DEMO, "w"))
        o = run("room_%s_%d" % (k, page), HEADS % 20 + QUIT % 26, BEATS, page=page)
        at = re.findall(r"^(score (?:head|place|row) .*?x \S+(?: \d\S*)?)", o, re.M)
        if k == "short":
            ROOM[page] = at
        else:
            check(len(at) > 16 and at == ROOM[page], "chords: short names move nothing (%s)" % ("page" if page else "line"), [(p, q) for p, q in zip(ROOM[page], at) if p != q][:3])
    _song["harmony"]["chords"] = _long
    DEMO = _was
    o = run("clar_drums", HEADS % 20 + QUIT % 26, [(0, 48, 42)], clef=None, score={2: dict(clef="drums", written=2)})
    check((0, 42) in heads(o)[0], "written: a drum staff is never transposed", heads(o)[0])

    # --- several channels
    LOW = [(0, 192, 36), (192, 192, 43)]
    HIGH = [(0, 48, 84), (48, 48, 86), (384, 96, 79)]
    ALL = {"score.allChannels": True}
    OTH = {5: LOW, 4: HIGH}


    def parts(o):
        return [(n, int(own), float(y), float(st)) for n, own, y, st in re.findall(r"score part (.*) own (\d) y (\S+) staff (\S+)", o)]
    lefts = lambda o: [(float(x), float(e)) for x, e in re.findall(r"score part .* x (\S+) line (\S+)", o)]


    PICK = '8 menu open scmenu\n14 atitem "All channels"\n16 down 0\n17 up 0\n'
    kept = lambda tag: json.load(open(os.path.join(OUT, tag, "cfg", "gridline", "settings.json")))["values"].get("score.allChannels")
    o = run("menu_on", PICK + HEADS % 24 + QUIT % 30, TUNE, clef=None, others=OTH)
    check(len(parts(o)) == 3 and kept("menu_on") is True, "all: chosen in the menu, and remembered", (parts(o), kept("menu_on")))
    o = run("menu_off", PICK + HEADS % 24 + QUIT % 30, TUNE, clef=None, others=OTH, settings=ALL)
    check(not parts(o) and not kept("menu_off"), "all: the menu takes it away again", (parts(o), kept("menu_off")))
    o1 = run("one", HEADS % 20 + QUIT % 26, TUNE, clef=None, others=OTH)
    check(not parts(o1) and "score other" not in o1, "all: off, only the channel itself", parts(o1))
    for page in (False, True):
        tag = "page" if page else "line"
        o = run("all_" + tag, HEADS % 24 + QUIT % 30, TUNE, clef=None, others=OTH, settings=ALL, page=page, width=1300)
        P = parts(o)[:3]
        check([p[0] for p in P] == ["Hat", "Snare", "Bass"] and [p[1] for p in P] == [1, 0, 0], "all, %s: the channels with notes, in the rack's order" % tag, P)
        oth = [tuple(map(float, m)) for m in re.findall(r"score other x (\S+) y (\S+) sp (\S+) at (-?\d+)", o)]
        check(len(oth) >= 5, "all, %s: their notes are on the page" % tag, oth)
        check(lefts(o) and all(x - e >= 4 for x, e in lefts(o)), "all, %s: the names clear of the line at the staves' left end" % tag, lefts(o))
        H, sp, d = heads(o)
        first = [z for z in oth if z[3] == 0]
        check(all(abs(z[0] - H[(0, 60)][0]) < 0.6 for z in first), "all, %s: what sounds together stands under each other" % tag, (first, H))
        room = [b[3] - (a[3] + 4 * sp) for a, b in zip(P, P[1:])]
        check(min(room) > 4.0 * sp and all(b[2] > a[3] + 4 * sp for a, b in zip(P, P[1:])), "all, %s: room between the staves, and each name in it" % tag, (P, room))
    # In the low window as it opens all notes come into view, and the first name and the chords over them may not. Once the
    # window has room for them they are there, also opened again; a view the wheel has moved stays, and a lower window is as at first.
    _song["harmony"]["chords"] = [dict(id=950, start=0, length=384, symbol="C", root=0, quality="", flat=False)]
    DEMO = os.path.join(OUT, "opens.json")
    json.dump(_demo, open(DEMO, "w"))
    GRAND, high, back = [(0, 384, 67), (0, 384, 43)], "12 move 918 398\n13 down 0\n14 move 1000 450\n15 move 1318 540\n17 up 0\n", "50 move 1318 540\n51 down 0\n52 move 1000 450\n53 move 918 398\n55 up 0\n"
    AGAIN = "28 layout close Score\n34 layout open Score\n"
    for chords_, page in ((True, False), (False, False), (True, True), (False, True)):
        what = "%s, %s" % ("page" if page else "line", "chords" if chords_ else "no chords")
        kw = dict(clef="grand", others=OTH, settings=ALL, page=page)
        if not chords_:
            DEMO = _was
        o = run("opens_%d%d" % (chords_, page), HEADS % 10 + high + HEADS % 24 + AGAIN + HEADS % 46 + back + HEADS % 64 + QUIT % 70, GRAND, **kw)
        low_, tall_, again_, low2 = [dumps(o)[k] for k in range(4)]
        names = [parts(b)[0][2] for b in re.split(r"^score end .*$", o, flags=re.M)[:4]]
        check(tall_.sy == again_.sy == 0 and names[1] >= tall_.y0 and names[2] >= again_.y0, "opens: made higher, and opened again, the first name is in view (%s)" % what, ([(d.sy, d.y0) for d in (low_, tall_, again_, low2)], names))
        check(low2.sy == low_.sy and (page or all(low_.y0 < h[1] < low_.y1 for h in low_.heads.values())), "opens: low it is as before (%s)" % what, (low_.sy, low2.sy, low_.heads, low_.y0, low_.y1))
        DEMO = os.path.join(OUT, "opens.json")
    o = run("opens_moved", "10 move 500 250\n11 wheel -1\n" + HEADS % 13 + high.replace("12 move", "14 move", 1).replace("13 down", "15 down").replace("14 move 1000", "16 move 1000").replace("15 move 1318", "17 move 1318").replace("17 up", "19 up") + HEADS % 26 + QUIT % 32, GRAND, clef="grand", others=OTH, settings=ALL)
    moved = dumps(o)[0].sy
    check(dumps(o)[-1].sy == min(moved, dumps(o)[-1].hi) > 0, "opens: a view the wheel has moved stays there", (dumps(o)[-1].sy, dumps(o)[-1].hi))
    DEMO = _was
    size560 = "10 move 918 398\n11 down 0\n12 move 1318 500\n13 move 1318 700\n15 up 0\n"
    tall = lambda script, **k: run(k.pop("tag"), size560 + script, TUNE, clef=None, others=OTH, settings=ALL, **k)
    o = tall(HEADS % 24 + QUIT % 30, tag="tall")
    oth = [tuple(map(float, m)) for m in re.findall(r"score other x (\S+) y (\S+) sp (\S+) at (-?\d+)", o)]
    H, sp, d = heads(o)
    P = parts(o)
    low = max((z for z in oth if z[3] == 0), key=lambda z: z[1])
    check(d.y0 < low[1] < d.y1, "all: a taller window shows them all", (d.y0, low, d.y1))
    o = tall(click(24, low[0], low[1]) + HEADS % 32 + key(36, "up") + "42 notes\n" + QUIT % 46, tag="switch")
    P2 = parts(o)
    check([p[1] for p in P2] == [0, 0, 1], "all: a click on another staff makes that channel the edited one", P2)
    check(abs(P2[2][3] - P[2][3]) < 1.0, "all: and the page stays where it is", (P, P2))
    sel = re.findall(r"score head start (-?\d+) pitch (\d+) sel 1", o)
    check(sel == [("0", "36")], "all: the note under the pointer is selected", sel)
    allnotes = o[o.rindex("notes frame"):]
    check((0, 37) in songs(o)[-1] and (0, 60) not in songs(o)[-1], "all: the up key moves it", songs(o))
    o = tall(drag(24, [(d.place[0][0] - 1.2 * sp, P[0][3] - 2 * sp), (d.place[192][0] + 3 * sp, low[1] + 2 * sp)]) + HEADS % 44 + key(48, "delete") + "54 notes\n" + HEADS % 56 + QUIT % 62, tag="box")
    left = re.findall(r"score other ", o[o.rindex("score view", 0, o.rindex("score view")):])
    check(songs(o)[-1] == [] and len(left) == len(oth), "guard: a box over all staves takes this channel's notes only", (songs(o), len(left), len(oth)))
    o = tall("22 parts score tool erase\n" + drag(26, [(H[(192, 66)][0] + 8 * sp, H[(192, 66)][1]), (H[(192, 66)][0], H[(192, 66)][1]), (low[0], low[1])]) + "50 notes\n" + HEADS % 52 + QUIT % 58, tag="erase")
    left = re.findall(r"score other ", o)
    check(len(songs(o)[-1]) < 3 and len(left) == len(oth), "guard: nor does the eraser take another channel's", (songs(o), len(left), len(oth)))

print("all checks passed" if not fails else "%d checks failed" % fails)
sys.exit(1 if fails else 0)
