#!/usr/bin/env python3
"""Gridline: K-631, the Device chain and Braid with twelve effects, long names, German, in a low and a tall window.

  1. Braid: the Front panel's column scrolls inside a low board; the window itself never does;
  2. Braid: an opened card shows all of its knobs in a low board;
  3. Braid: a knob with a long name stands in a row of two, so its name is whole;
  4. Device chain: every card has its view switch, presets and remove button, and none is narrower than the others' least;
  5. the hint of a folded card, and of a card whose name is cut, gives the whole name;
  6. every knob on a card and on the Front panel has its name above its value, and the two never touch each other or the knob;
  7. in the lowest card (88 px: names, no values) and in a somewhat higher one the knobs' names are whole, side by side;
  8. Braid: a card shows its whole name; the picture gives way to it;
  9. a plugin this computer does not have: its own name, "Not on this computer" in the hint, and no line over the card's edge;
  10. the end of the chain has one name everywhere (German: "Ausgang").

  python3 -I k631_twelve_app.py <gridline-app> <test_song.gridline.json> <out dir>
"""
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
FX = "eq multiband transient stereomatrix comp freqshift maximizer bbdchorus delay reverb scratcher hwinsert".split()
bad = 0


def ok(cond, what):
    global bad
    bad += not cond
    print("%s - %s" % ("ok" if cond else "not ok", what), flush=True)


def run(tag, size, lines, scale=1, draw=False, fx=FX, lang="de", edit=None):
    d = os.path.join(OUT, tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "gridline"))
    with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.scaleAuto": False, "ui.scale": scale}}, f)
    song = shutil.copy(SONG, os.path.join(d, "song.gridline.json"))
    if edit:
        with open(song) as f:
            doc = json.load(f)
        edit(doc)
        with open(song, "w") as f:
            json.dump(doc, f)
    script, at = ["5 toasts clear", "8 a11y tree on", "10 layout open Device chain"], 12
    for f in fx:
        script.append("%d parts chain add gl.%s" % (at, f))
        at += 1
    at += 4
    for l in lines:
        if l.startswith("dump "):
            at += 12
            script.append("%d inkaudit Device list-%s" % (at, l[5:]))
            l = "a11y tree dump " + os.path.join(d, l[5:] + ".tsv")
        elif l == "hint":
            at += 40
        script.append("%d %s" % (at, l))
        at += 2
    script.append("%d quit discard" % at)
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("\n".join(script) + "\n")
    env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_SCREEN_READER="1",
               GRIDLINE_LANG=lang, GRIDLINE_CONFIG_HOME=d, HOME=d)
    r = subprocess.run([APP, song, "--hidden", *([] if draw else ["--no-draw"]), "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", size, "--frames", str(at + 20),
                        "--dev-input", os.path.join(d, "in.txt")], env=env, capture_output=True, text=True, timeout=280)
    ok(r.returncode == 0, "%s: the app ran" % tag)
    open(os.path.join(d, "out.txt"), "w").write(r.stdout)
    return r.stdout


def dump(tag, name):
    """Path without its number, name, rectangle of each control of the Device chain."""
    out = []
    path = os.path.join(OUT, tag, name + ".tsv")
    for l in open(path, encoding="utf-8").read().splitlines() if os.path.exists(path) else []:
        f = (l.split("\t") + [""] * 8)[:8]
        if f[1].startswith("deviceChain/") and f[7]:
            out.append((re.sub(r"~\d+", "", f[1])[12:], f[3], [float(v) for v in f[7].split(",")]))
    return out


def one(rows, path, name=None):
    return next((r for p, n, r in rows if p == path and name in (None, n)), None)


def inks(out, name):
    """The words drawn in the Device chain with that dump: (text, rectangle)."""
    return [(t, [float(v) for v in (a + "," + b).split(",")]) for a, b, t in re.findall(r'^inkaudit list-%s: text (\S+) (\S+) "(.*)"$' % re.escape(name), out, re.M)]


def knobText(rows, words, what, view=None):
    """Under each knob in view: first its name, then its value. Returns the number of knobs, and what is wrong."""
    wrong, seen, knobs = [], 0, [r for p, n, r in rows if p == "k"]
    for k in knobs:
        cx = (k[0] + k[2]) / 2
        # (centred under the knob, within the 34 px its two lines take)
        under = sorted((r[1], r[3], t) for t, r in words if abs((r[0] + r[2]) / 2 - cx) < 5 and k[3] - 6 <= r[1] < k[3] + 34)
        if view and not view[0] + 70 < cx < view[1] - 70:  # (the row's edge may cut its words)
            continue
        if len(under) < 2:
            wrong.append("%s: a knob at %d,%d without its name or value %s" % (what, cx, k[1], under))
            continue
        seen += 1
        (t0, b0, name), (t1, b1, value) = under[:2]
        isValue = re.compile(r"^[-+?]?[\d.]+( ?\S+)?$|^[-+]?inf|^(On|Off)$")
        if isValue.match(name) or t0 < k[3] - 1 or t1 < b0:
            wrong.append("%s: %s / %s" % (what, name, value))
    return seen, wrong


# ---- Braid in a low window
front = ["parts braid front s1 0", "parts braid front s0 1", "parts braid front s6 2", "parts braid front s4 0"]
run("open", "960x600", ["parts braid on", "parts braid open s1", "dump open"])
low = run("low", "960x600", ["parts braid on", *front, "parts braid select s11", "dump top",
                             "move 800 330", *["wheel -3"] * 8, "dump end"])
rows = dump("open", "open")
fit, knobs = one(rows, "brd", "Fit"), [r for p, n, r in rows if p == "k"]
ok(fit and len(knobs) == 8, "the open card has eight knobs (%d)" % len(knobs))
# (the ring is listed; its name and value end 30 px below it; the board ends 4 px above the Fit button)
ok(fit and knobs and max(r[3] for r in knobs) + 30 <= fit[1] - 4, "an opened card shows all of its knobs in a low board")
top, end = dump("low", "top"), dump("low", "end")
fit = one(top, "brd", "Fit")
store0, store1 = one(top, "brdsnap"), one(end, "brdsnap")
con = [r for p, n, r in end if p == "brdcon"]
ok(fit and top and not (store0 and store0[3] <= fit[1] - 4), "the Front panel is taller than the low board")
ok(fit and con and max(r[3] for r in con) <= fit[1] - 4, "the wheel over the Front panel brings the cable list's last row into view")
ok(store1 and fit and store1[3] <= fit[1] - 4 and one(top, "brdMenu") == one(end, "brdMenu") and one(end, "brd", "Fit") == fit,
   "it scrolls to its Store button by itself: the bar above and the status line stay")
fk = [r for p, n, r in top if p == "k"]  # (no card is open)
ok(len(fk) == 4 and len({round(r[0]) for r in fk}) == 2, "with a long name the Front panel's knobs stand in rows of two (%s)" % sorted({round(r[0]) for r in fk}))

# ---- the row
row = run("row", "1100x760", ["parts chain resize 960 600", "parts chain view knobs", *[l for i in range(13) for l in ("parts chain scroll %d" % (i * 380), "dump s%d" % i)], "parts chain scroll 0", "parts chain stats"])
have = {}
for i in range(13):
    for p, n, r in dump("row", "s%d" % i):
        if p in ("plist", "remove") and ": " in n:
            have.setdefault(n.split(": ")[0], set()).add(p)
        if p == "title":
            have.setdefault(n, set())
ok(len(have) >= 13, "every device was seen (%d)" % len(have))
ok(not [n for n, h in have.items() if n != "Kick" and h != {"plist", "remove"}], "every effect card has its presets and remove button (without: %s)" %
   ", ".join(n for n, h in have.items() if n != "Kick" and h != {"plist", "remove"}))
wide = [float(m) for m in re.findall(r'^dev \d+ ".*?rect -?[\d.]+ ([\d.]+)', row, re.M)] or [float(m) for m in re.findall(r"dev \d+ .*? rect -?[\d.]+ ([\d.]+)", row)]
ok(len(wide) == 13 and min(wide) >= 372, "no card is narrower than 372 px (%s)" % (min(wide) if wide else "-"))

# ---- names above values, at 100 and 85 %
for pct in (100, 85):
    seen, wrong, short = 0, [], []
    out = run("names%d" % pct, "1500x1100", ["parts chain resize 1400 1000", "parts braid on", "parts braid zoom %.2f" % (pct / 100), *front,
                                               *[l for i in range(12) for l in ("parts braid open s%d" % i, "dump c%d" % i)]], draw=True)
    for i in range(12):
        n, w = knobText(dump("names%d" % pct, "c%d" % i), inks(out, "c%d" % i), "card %d" % i)
        seen, wrong = seen + n, wrong + w
        short += ["card %d" % i] * (n < 5)  # (the Front panel's four, and at least one of the card's)
    ok(not short and not wrong, "Braid at %d %%: every knob's name stands above its value (%d knobs; %s)" % (pct, seen, wrong[:4] + short))
    seen, wrong = 0, []
    out = run("rownames%d" % pct, "1100x760", ["parts chain resize 960 600", "parts chain view knobs", *[l for i in range(13) for l in ("parts chain scroll %d" % (i * 380), "dump r%d" % i)]], pct / 100, True)
    left = next((r[0] - 10 for t, r in inks(out, "r0") if t in ("Devicechain", "Ger?tekette")), None)  # (the window's title)
    ok(left is not None, "Device chain at %d %%: the window's left edge is found by its title" % pct)
    left = left or 0
    view = (left, left + 960)
    for i in range(13):
        n, w = knobText(dump("rownames%d" % pct, "r%d" % i), inks(out, "r%d" % i), "row %d" % i, view)
        seen, wrong = seen + n, wrong + w
    ok(seen > 60 and not wrong, "Device chain at %d %%: every knob's name stands above its value (%d knobs; %s)" % (pct, seen, wrong[:4]))

# ---- the lowest cards: Chorus, Bucket Chorus and Tracer
for lang in ("en", "de"):
    for z in (1, 2):
        tag = "lowest-%s-%d" % (lang, z)
        out = run(tag, "%dx%d" % (2700 * z, 700 * z), ["parts chain view knobs", "parts chain resize 2660 160", "parts chain scroll 100000", "parts chain stats", "dump low",
                                                       "parts chain resize 2660 200", "parts chain scroll 100000", "dump more"], z, True, ["chorus", "bbdchorus", "delay"], lang)
        high = {n: float(h) for n, h in re.findall(r'^ *dev \d+ "(.*?)" .*? rect -?[\d.]+ [\d.]+ ([\d.]+)', out, re.M)}
        ok(high.get("Chorus") == 88 and high.get("Tracer") == 88, "%s: the lowest card is 88 px high (%s)" % (tag, high))
        for name, lines in (("low", 1), ("more", 2)):
            rows, words, wrong, seen, ends = dump(tag, name), inks(out, name), [], 0, {}
            # (the instrument, first in the row, may be cut by the window's left edge)
            for p, n, k in [x for x in rows if x[0] == "k" and x[2][0] > 240]:
                cx = (k[0] + k[2]) / 2
                under = sorted((r[1], t, r) for t, r in words if abs((r[0] + r[2]) / 2 - cx) < 5 and k[3] - 6 <= r[1] < k[3] + 34)
                # ("LFO 1 · Rate" is how a translation speaks "LFO 1 rate"; the card draws it without the dot)
                full = re.sub(r"[^!-~]", "?", n.replace(" · ", " ").replace(" ", ""))
                seen += 1
                if len(under) != lines or not under[0][1].lower().endswith(full.lower()):  # ("Slot mix" is Mix for a screen reader)
                    wrong.append("%s: %s" % (n, [u[1] for u in under]))
                elif under[0][2][0] < ends.get(k[1], 0) + 4:
                    wrong.append("%s touches its neighbour" % n)
                if under:
                    ends[k[1]] = under[0][2][2]
            ok(seen >= 24 and not wrong, "%s, %s card: every name is whole, %s (%d knobs; %s)" %
               (tag, name, "without its value" if lines == 1 else "above its value", seen, wrong[:4]))

# ---- Braid: a card's name before its picture
for lang in ("en", "de"):
    zooms = (100, 85, 80, 70)
    out = run("cards-" + lang, "1500x1100", ["parts chain resize 1400 1000", "parts braid on", *[l for z in zooms for l in ("parts braid zoom %.2f" % (z / 100), "dump z%d" % z)]], 1, True, lang=lang)
    for z in zooms:
        words, wrong, seen = inks(out, "z%d" % z), [], 0
        for p, n, c in dump("cards-" + lang, "z%d" % z):
            if p == "brdcard":
                seen += 1
                mine = sorted((r[1], t, r) for t, r in words if c[0] < r[0] and r[2] < c[2] and c[1] <= r[1] < c[3])
                if "".join(t for y, t, r in mine) != re.sub(r"[^!-~]", "?", n.replace(" ", "")) or mine[-1][2][3] > c[3] - 2:
                    wrong.append("%s: %s" % (n, [t for y, t, r in mine]))
        ok(seen == 15 and not wrong, "Braid at %d %%, %s: every card has its whole name (%d cards; %s)" % (z, lang, seen, wrong[:4]))

# ---- plugins this computer does not have
MISSING = ("Grand Concert Hall Reverberator", "Echo Room")


def missing(doc):
    def plugin(name, kind):
        t = "clap:com.example." + name.replace(" ", "").lower()
        return {"type": t, "data": "", "params": [], "ident": {"type": t, "name": name, "vendor": "Example Audio", "kind": kind}}
    track = next(t for t in doc["mixer"] if t["name"] == "Kick")
    for i, name in enumerate(MISSING):
        track["slots"][i]["plugin"] = plugin(name, "effect")
    # without a name in the song: an id with a readable end, one with none, and a record an earlier version gave the track's name
    for i, (t, rec) in enumerate((("clap:com.example.tapeloop", None), ("vst3:0123456789ABCDEF0123456789ABCDEF", None),
                                  ("vst3:FEDCBA9876543210FEDCBA9876543210", "Kick"))):
        track["slots"][len(MISSING) + i]["plugin"] = dict({"type": t, "data": "", "params": []}, **({"ident": {"type": t, "name": rec}} if rec else {}))
    doc["channels"][0]["name"] = "Beat"
    doc["channels"][0]["plugin"] = plugin("Wide Analog Drum Machine", "instrument")


for lang in ("en", "de"):
    zooms = (100, 85, 80, 70)
    out = run("gone-" + lang, "1500x1100", ["parts chain resize 1400 1000", "parts chain scroll 0", "dump row", "parts braid on",
                                            *[l for z in zooms for l in ("parts braid zoom %.2f" % (z / 100), "dump z%d" % z)]], 1, True, ["eq"], lang, missing)
    names = {n for p, n, r in dump("gone-" + lang, "row")}
    ok(not [n for n in names if "clap:" in n] and "Echo Room" in " ".join(names), "%s: the row names a missing effect, not its id" % lang)
    for z in zooms:
        words, cards = inks(out, "z%d" % z), [(n, c) for p, n, c in dump("gone-" + lang, "z%d" % z) if p == "brdcard"]
        gone, wrong = [c for c in cards if c[0] in ("Wide Analog Drum Machine", "tapeloop", "Unknown plugin") + MISSING], []
        for n, c in gone:
            mine = sorted((r[1], t, r) for t, r in words if c[0] < r[0] and r[2] < c[2] and c[1] <= r[1] < c[3] + 30)
            title = re.sub(r"[^!-~]", "?", n.replace(" ", ""))
            text = "".join(t for y, t, r in mine)
            # (only the title may be shortened: what follows a shortened one, or stands below it, has no "...")
            below = [t for y, t, r in mine if r[0] < c[0] + 14]
            if not mine or mine[-1][2][3] > c[3] - 2 or not mine[0][1].startswith(n.split()[0]) or [t for t in below if "?" in t] or (below and below[0] != "Notonthiscomputer") or (z > 70 and not text.startswith(title)):
                wrong.append("%s: %s in %s" % (n, [(t, r[3]) for y, t, r in mine], c[3]))
        ok(len(gone) == 6 and not wrong, "a missing plugin's card at %d %%, %s: its own name, all lines inside the card (%d cards; %s)" % (z, lang, len(gone), wrong))
        ok([n for n, c in cards].count("Unknown plugin") == 2 and "tapeloop" in [n for n, c in cards] and not {"Kick", "Beat"} & {n for n, c in cards},
           "at %d %%, %s: no plugin goes by the track's name (%s)" % (z, lang, [n for n, c in cards]))
    ok("Unknown plugin" in " ".join(names) and "tapeloop" in " ".join(names) and "Kick" not in names, "%s: nor in the row" % lang)
    for name, c in [x for x in gone if x[0] in MISSING + ("Unknown plugin",)]:
        x, y = (c[0] + c[2]) / 2, c[1] + 8
        out = run("gonehint", "1500x1100", ["parts chain resize 1400 1000", "parts braid on", "parts braid zoom 0.7", "move %d %d" % (x, y), "move %d %d" % (x + 1, y + 1), "hint"], 1, False, ["eq"], lang, missing)
        said = "".join(re.findall(r"^hint frame .*", out, re.M))
        ok(re.search(re.escape(name) + ": \\S", said) and (name != "Unknown plugin" or "(vst3:" in said), "%s: the hint at 70 %% says that %s is missing (%s)" % (lang, name, said[-70:]))

# inside a Junction: the name it was given there, else the end of its id
def inside(doc):
    node = lambda i, t, **more: dict({"id": 16 + i, "type": t, "params": [], "x": 200 * i, "y": 0}, **more)
    nodes = [node(0, "clap:com.example.tapeloop", name="My tape"), node(1, "clap:com.example.widener"), node(2, "vst3:0123456789ABCDEF0123456789ABCDEF")]
    track = next(t for t in doc["mixer"] if t["name"] == "Kick")
    track["slots"][0]["plugin"] = {"type": "gl.patcherfx", "params": [], "data": json.dumps({"v": 3, "next": 30, "io": [0, 0, 900, 0], "nodes": nodes, "links": []}, separators=(",", ":"))}


run("junction", "1500x1100", ["parts chain resize 1400 1000", "parts braid on", "parts braid zoom 1", "dump j"], 1, True, ["eq"], "en", inside)
names = [n for p, n, r in dump("junction", "j") if p == "brdcard"]
ok(not {"My tape", "widener", "Unknown plugin"} - set(names), "missing plugins inside a Junction: the name they were given, else the end of their id (%s)" % names)

# ---- one name for the end of the chain
out = run("end", "1500x1100", ["parts chain resize 1400 1000", "parts braid on", "parts braid front s1 0", "parts braid select s11", "dump last", "parts braid select out", "dump out"], draw=True)
said = [t for t, r in inks(out, "last") + inks(out, "out") if re.search(r"\bOut\b|Ausgang", t)]
ok(len(said) >= 4 and all("Ausgang" in t for t in said), "the card, the cable list and the status line name the end alike (%s)" % said)
ok([t for t, r in inks(out, "out")].count("Ausgang") == 2 and not [t for t, r in inks(out, "out") if t.startswith("Ausgang:")],
   "the status line offers nothing to open or remove for the end of the chain")
names = [n for p, n, r in dump("end", "last") if p == "brdcard"]
ok("Ausgang" in names and "Out" not in names, "a screen reader reads the same name (%s)" % names[-2:])

# ---- hints
fold = run("fold", "960x600", ["parts chain view knobs", "parts chain collapse 2", "parts chain scroll 300", "dump fold", "atitem \"Double-click to unfold\"", "hint"])
led = one(dump("fold", "fold"), "led", "Multiband Compressor: Turn this effect on or off")
ok(led is not None, "the folded card is in view")
if led:
    x, y = (led[0] + led[2]) / 2, led[3] + 60
    fold = run("hint", "960x600", ["parts chain view knobs", "parts chain collapse 2", "parts chain scroll 300", "move %d %d" % (x, y), "move %d %d" % (x + 1, y + 1), "hint"])
    ok("Multiband Compressor" in "".join(re.findall(r"^hint frame .*", fold, re.M)), "a folded card's hint names it")
# (at 50 % "Compressor" alone is wider than the card)
half = ["parts braid on", "parts braid zoom 0.5", "parts braid select s11"]
run("half", "960x600", [*half, "dump half"])
card = one(dump("half", "half"), "brdcard", "Multiband Compressor")
if card:
    x, y = (card[0] + card[2]) / 2, card[1] + 8
    out = run("card", "960x600", [*half, "move %d %d" % (x, y), "move %d %d" % (x + 1, y + 1), "hint"])
    ok("Multiband Compressor" in "".join(re.findall(r"^hint frame .*", out, re.M)), "Braid: the hint of a card with a cut name gives it whole")
else:
    ok(False, "Braid: the card is on the board")

print("%d failed" % bad)
sys.exit(1 if bad else 0)
