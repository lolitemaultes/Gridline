#!/usr/bin/env python3
"""Gridline - K-628: every button has the same flat face with one hairline, and neighbours keep 8 px.

Measured in the running app, Dark, Light and high contrast: the Mixer panel's buttons (a face of one colour from top to
bottom, seen on the panel, equal columns, 8 px apart) and the choices of Settings > Audio (one joined switch each).
Usage: k628_flat_buttons_app.py <gridline-app> <project> <out dir>"""
import json
import os
import re
import shutil
import subprocess
import sys

app, song, out = sys.argv[1:4]
shutil.rmtree(out, ignore_errors=True)
bad = n = 0
STRIP = ("polarity", "swapLR", "mono", "disable", "threaded")
F1 = ("42 gsfrequest 3\n44 atpath settings/systemAudio\n47 key f1\n53 helpcard\n54 key escape\n"
      "58 gsfrequest 3\n60 atpath settings/jackPipeWire\n63 key f1\n69 helpcard\n70 key escape\n")
ROWS = {"rate": 4, "bufferSize": 6, "outputChannels": 4, "threads": 6, "listenOn": 3}


def ok(cond, what):
    global bad, n
    n += 1
    bad += not cond
    print("%s %d - %s" % ("ok" if cond else "not ok", n, what))


class Picture:
    def __init__(self, path):
        head, size, _, self.px = open(path, "rb").read().split(b"\n", 3)
        self.w, self.h = map(int, size.split())

    def at(self, x, y):
        i = (int(y) * self.w + int(x)) * 3
        return self.px[i], self.px[i + 1], self.px[i + 2]


def contrast(a, b):
    def lum(c):
        v = [x / 255 / 12.92 if x / 255 <= 0.04045 else ((x / 255 + 0.055) / 1.055) ** 2.4 for x in c]
        return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2]
    a, b = sorted((lum(a), lum(b)))
    return (b + 0.05) / (a + 0.05)


def geometry(said):
    """The middle of the first picker tab and of each ruler button that is on."""
    m = re.search(r"plgeom frame \d+: valid 1 .* tabs ([\d.]+) .* tabY ([\d.]+)", said)
    if not m:
        return {}
    spot = {"tab": (int(float(m[1])), int(float(m[2])))}
    for k, x, y in re.findall(r"corner (\d+) ([\d.]+) ([\d.]+) on", said):
        if float(x) > 0:
            spot["ruler%s" % k] = (int(float(x)), int(float(y)))
    return spot if len(spot) > 1 else {}


def run(tag, theme, extra, sends, script=""):
    d = os.path.abspath(os.path.join(out, tag))
    os.makedirs(d + "/gridline")
    os.makedirs(d + "/home")
    shutil.copy(song, d + "/song.gridline.json")
    json.dump({"format": "gridline-settings",
               "values": {"ui.layoutChosen": True, "ui.layout": "studio", "theme.mode": theme, "ui.darkTheme": theme.endswith("dark"),
                          "ui.mixer.fold.effects": 1, "ui.mixer.fold.input": 1, "ui.mixer.fold.sends": 0 if sends else 1}},
              open(d + "/gridline/settings.json", "w", encoding="utf-8"))
    open(d + "/in.txt", "w", encoding="utf-8").write("5 toasts clear\n6 a11y tree on\n8 layout open Mixer\n40 a11y tree dump %s/tree.txt\n" % d + script)
    env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=d, HOME=d + "/home")
    r = subprocess.run([app, d + "/song.gridline.json", *extra, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x1600", "--frames", "80",
                        "--dev-input", d + "/in.txt", "--screenshot", d + "/x.ppm"], env=env, capture_output=True, text=True, timeout=240)
    ok(r.returncode == 0 and os.path.exists(d + "/tree.txt"), tag + ": the app ran")
    boxes = {}
    for line in open(d + "/tree.txt", encoding="utf-8").read().splitlines():
        f = line.split("\t")
        if len(f) > 5 and f[-1].count(",") == 3:
            boxes[f[1]] = [int(float(v)) for v in f[-1].split(",")]
    return Picture(d + "/x.ppm"), boxes, r.stdout


for theme in ("dark", "light", "high-dark"):
    p, b, said = run(theme + "_mixer", theme, [], False, "70 plgeom\n")
    for k in ("topBar/window[#window:playlist]", "playlist/toolbar/snapicon"):  # an icon that is on is seen on its lit face
        q = b.get(k)
        inner = [p.at(x, y) for x in range(q[0] + 5, q[2] - 5) for y in range(q[1] + 5, q[3] - 5)] if q else [(0, 0, 0)]
        face = max(set(inner), key=inner.count)
        ink = sorted((contrast(c, face) for c in inner), reverse=True)[len(inner) // 40]
        if theme == "light" and k.endswith("snapicon"):
            continue  # (its green is a colour role, 2.65:1 in Light before and after K-628: listed as its own item)
        ok(ink >= 3.0, "%s: %s: its lit icon is seen on its face (%.2f:1)" % (theme, k.split("/")[-1], ink))
    # the Playlist's picker tabs and the buttons above its track headers: the lit face of every other joined switch
    spot = geometry(said)
    q = b.get("mixer/toolbar/view[#option:mix]")
    ok(spot and q, "%s: the Playlist's picker tab and ruler buttons are there" % theme)
    if spot and q:
        want = p.at(q[0] + 4, q[1] + 4)
        got = {k: p.at(x - (11 if k == "tab" else 5), y - (4 if theme == "high-dark" else 6)) for k, (x, y) in spot.items()}
        apart = max(abs(u - v) for c in got.values() for u, v in zip(c, want))
        ok(apart <= 2, "%s: they have the one lit face (%s, wanted %s)" % (theme, got, want))
        if theme == "high-dark":
            rim, ring = p.at(q[0] + 1, (q[1] + q[3]) // 2), {k: p.at(x - 9, y) for k, (x, y) in spot.items() if k != "tab"}
            ok(max(abs(u - v) for c in ring.values() for u, v in zip(c, rim)) <= 6, "%s: ... and its ring (%s, wanted %s)" % (theme, ring, rim))
    s = [b.get("mixer/inspector/strip/" + k) for k in STRIP]
    ok(all(s), "%s: the strip's five buttons are there" % theme)
    if all(s):
        w = [q[2] - q[0] for q in s]
        ok(max(w) - min(w) <= 1, "%s: they are equally wide (%s)" % (theme, w))
        gaps = [c[0] - a[2] for a, c in zip(s, s[1:]) if a[1] == c[1]]
        ok(gaps and all(7 <= g <= 9 for g in gaps), "%s: neighbours stand 8 px apart (%s)" % (theme, gaps))
        for k, q in zip(STRIP, s):
            col = [p.at(q[0] + 5, y) for y in range(q[1] + 3, q[3] - 3)]
            step = max(abs(u - v) for x in col for u, v in zip(x, col[0]))
            ok(step <= 1, "%s: %s has one flat face, no gradient (%d steps)" % (theme, k, step))
        q = s[0]
        face, panel = p.at(q[0] + 5, q[1] + 6), p.at(q[0] - 3, (q[1] + q[3]) // 2)
        edge = p.at(q[0], (q[1] + q[3]) // 2)
        if theme == "dark":
            ok(contrast(face, panel) >= 1.35, "%s: the face is seen on the panel (%.2f:1)" % (theme, contrast(face, panel)))
        else:
            ok(contrast(edge, panel) >= 3.0, "%s: the hairline is seen on the panel (%.2f:1)" % (theme, contrast(edge, panel)))
    if theme == "high-dark":
        continue
    p, b, said = run(theme + "_settings", theme, ["--show", "settings:0"], True, F1)
    q = [b.get("mixer/inspector/sends/row[#mixer:3]/" + k) for k in ("level", "pre", "sidechainOnly")]  # (the Mixer behind the dialog)
    gaps = [c[0] - a[2] for a, c in zip(q, q[1:])] if all(q) else []
    ok(gaps and all(7 <= g <= 9 for g in gaps), "%s: a send's level, Pre and SC stand 8 px apart (%s)" % (theme, gaps))
    # the two halves of Driver type: one joined switch, and F1 opens each half's own help topic
    q = [b.get("settings/systemAudio"), b.get("settings/jackPipeWire")]
    ok(all(q), "%s: Driver type: both halves keep their names" % theme)
    if all(q):
        ok(abs(q[1][0] - q[0][2]) <= 1, "%s: Driver type is one joined switch (gap %d)" % (theme, q[1][0] - q[0][2]))
        cards = [l.split(": ", 1)[1] for l in said.splitlines() if l.startswith("helpcard frame")]
        want = ["settings/systemAudio | System audio | settings/systemAudio", "settings/jackPipeWire | JACK or PipeWire | settings/jackPipeWire"]
        ok(len(cards) == 2 and all(c.startswith("open" + " " + w) for c, w in zip(cards, want)), "%s: F1 opens each half's own topic (%s)" % (theme, cards))
    for row, count in ROWS.items():
        q = [b.get("settings/%s[#option:%d]" % (row, i)) for i in range(count)]
        ok(all(q), "%s: %s: its %d options keep their addresses" % (theme, row, count))
        if all(q):
            gaps = [c[0] - a[2] for a, c in zip(q, q[1:])]
            ok(max(map(abs, gaps)) <= 1, "%s: %s is one joined switch (gaps %s)" % (theme, row, gaps))

# Tools > Chord progression: whatever stands beside each other keeps 8 px, and nothing is cut at the window's right edge
_, b, _ = run("dark_chords", "dark", ["--show", "chords"], False)
q = sorted((v[1], v[0], v[2], k.split("/", 1)[1]) for k, v in b.items() if k.startswith("chordProgression/") and "#option" not in k)
right = b.get("Chord progression", [0, 0, 0, 0])[2]
near = ["%s | %s: %d" % (x[3], y[3], y[1] - x[2]) for x, y in zip(q, q[1:]) if x[0] == y[0] and y[1] - x[2] < 7]
ok(len(q) > 25 and not near, "Chord progression: neighbours stand 8 px apart (%d controls; nearer: %s)" % (len(q), near))
ok(right and all(x[2] <= right - 8 for x in q), "Chord progression: every control ends inside the window")

# a number field's - and +: both signs drawn whole (8 px or more) in the middle of their buttons
for theme in ("dark", "light"):
    p, b, _ = run(theme + "_steppers", theme, ["--show", "settings:2"], False)
    q = b.get("settings/deftempo")
    ok(bool(q), "%s: the default tempo's field is there" % theme)
    for i, sign in enumerate(("-", "+")) if q else ():
        x0, y0, side = q[2] + 8 + i * 32, q[1], q[3] - q[1]
        face = p.at(x0 + 4, y0 + 4)
        ink = [(x, y) for x in range(x0 + 3, x0 + side - 3) for y in range(y0 + 3, y0 + side - 3) if contrast(p.at(x, y), face) >= 2.0]
        xs, ys = [v[0] for v in ink] or [0], [v[1] for v in ink] or [0]
        off = abs(min(xs) + max(xs) + 1 - 2 * x0 - side) / 2, abs(min(ys) + max(ys) + 1 - 2 * y0 - side) / 2
        ok(max(xs) - min(xs) >= 7 and max(off) <= 1, "%s: the %s sign is whole and centred (%d px wide, %s off)" % (theme, sign, max(xs) - min(xs) + 1, off))

# One colour for "on", one outline for "off" and one ring in high contrast: in windows, tool bars and plugins alike
FX = "fxEditor[#mixer:6/slot:10]/params/"
for theme in ("dark", "light", "high-dark"):
    p, b, _ = run(theme + "_plugin", theme, ["--plugin", "gl.utility"], False)
    on = [b.get(k) for k in ("mixer/inspector/strip/threaded", "mixer/toolbar/view[#option:mix]", FX + "muteWhich")]
    off = [b.get(k) for k in ("mixer/inspector/strip/mono", "mixer/toolbar/slots", FX + "invertPolarity", FX + "mute")]
    ok(all(on + off), "%s: buttons of the Mixer and of a plugin are there" % theme)
    if not all(on + off):
        continue
    word = []
    for q in on:  # the word's colour: its strongest pixel, clear of the outline
        inner = [p.at(x, y) for x in range(q[0] + 5, q[2] - 5) for y in range(q[1] + 5, q[3] - 5)]
        face = max(set(inner), key=inner.count)
        word.append(max(inner, key=lambda c: contrast(c, face)))
    apart = max(abs(u - v) for c in word for u, v in zip(c, word[1]))
    ok(apart <= 10, "%s: a single button that is on has the joined switch's colour (%s)" % (theme, word))
    edges = [p.at(q[0], (q[1] + q[3]) // 2) for q in off]
    apart = max(abs(u - v) for c in edges for u, v in zip(c, edges[0]))
    ok(apart <= 10, "%s: a button that is off has one outline, in plugins too (%s)" % (theme, edges))
    if theme == "high-dark":
        on = [b.get(k) for k in ("mixer/inspector/strip/threaded", "topBar/window[#window:mixer]", "mixer/toolbar/inspector")]
        rings = [p.at(q[0] + 1, (q[1] + q[3]) // 2) for q in on]
        ok(max(abs(u - v) for c in rings for u, v in zip(c, rings[0])) <= 6, "%s: whatever is on has the same ring (%s)" % (theme, rings))

# Export: the chosen card reads on its face, the other cards have an edge that is seen (high contrast: 3:1)
for theme in ("dark", "light", "high-dark", "high-light"):
    p, b, _ = run(theme + "_export", theme, ["--show", "export"], False)
    q = [b.get("export/scope[#option:%d]" % i) or b.get("export/scope%d" % i) for i in range(2)]
    ok(all(q), "%s: Export: the first two cards are there" % theme)
    if all(q):
        on, off = q
        face = p.at(on[0] + 60, on[3] - 4)
        word = max((p.at(x, y) for x in range(on[0] + 42, on[0] + 110) for y in range(on[1] + 7, on[1] + 21)), key=lambda c: contrast(c, face))
        ok(contrast(word, face) >= 4.5, "%s: Export: the chosen card's name reads on it (%.2f:1)" % (theme, contrast(word, face)))
        if theme.startswith("high"):
            edge, panel = p.at(off[0] + 100, off[1]), p.at(off[0] - 4, off[1] + 20)
            ok(contrast(edge, panel) >= 3.0, "%s: Export: another card's edge is seen (%.2f:1)" % (theme, contrast(edge, panel)))

# Buttons that views draw themselves: the Stage's panel, the Pads view, the control bar's Chat. The face, outline and
# word of every other button that is off; the Stage's Effects button opens a list, so it is never lit
for theme in ("dark", "light", "high-dark"):
    seen = {}
    for tag, extra, keys in (("stage", ["--show", "stage"], ("mixer/pmute", "mixer/psolo", "mixer/stagecard")),
                             ("pads", ["--pane", "pads"], ("livePads/follow", "livePads/recset", "mixer/toolbar/slots")),
                             ("chat", ["--show", "collab-demo-panel"], ("topBar/chatbadge",))):
        p, b, _ = run(theme + "_" + tag, theme, extra, False)
        for k in keys:
            q = b.get(k)
            ok(bool(q), "%s: %s is there" % (theme, k))
            if q:
                seen[k] = p.at(q[0] + 4, q[1] + 4), p.at(q[0], (q[1] + q[3]) // 2)
    face, edge = seen.pop("mixer/toolbar/slots", ((0, 0, 0), (0, 0, 0)))
    for k, (f, e) in seen.items():
        apart = max(abs(u - v) for u, v in zip(f + e, face + edge))
        ok(apart <= 6, "%s: %s has the one button face and outline (%s %s, wanted %s %s)" % (theme, k, f, e, face, edge))

# The LFO board's own joined rows (Hz | Tempo): the chosen cell has the face of the window's joined switches (Sources | Links)
# and no outline of its own; in high contrast it has their ring
for theme in ("dark", "light", "high-dark"):
    tag = theme + "_lfo"
    au = os.path.abspath(os.path.join(out, tag)) + "/audit"
    p, _, _ = run(tag, theme, ["--align-audit", au], False, "2 lfo new\n4 lfo open\n12 lfo popout\n")
    at = {}
    for line in open(au + ".texts.tsv", encoding="utf-8").read().splitlines():
        c = line.split("\t")
        if c[-1] in ("Tempo", "Sources") and "Browser" not in c[0] and "dockhost" not in c[0]:
            at[c[-1]] = int(float(c[1])), int(float(c[2]) + float(c[4]) / 2)
    ok(len(at) == 2, "%s: the LFO board's rows are there (%s)" % (theme, at))
    if len(at) == 2:
        (x, y), (sx, sy) = at["Tempo"], at["Sources"]
        face, want = p.at(x - 3, y), p.at(sx - 3, sy)
        ok(max(abs(u - v) for u, v in zip(face, want)) <= 6, "%s: Tempo, chosen, has the joined switch's face (%s, wanted %s)" % (theme, face, want))
        line = max(contrast(p.at(k, y), face) for k in range(x - 7, x - 1))
        ok(line >= 3.0 if theme == "high-dark" else line < 2.0, "%s: Tempo's outline is the joined switch's (%.2f:1)" % (theme, line))


def late(tag, script):  # the script, with the element tree written once more when it is done
    return script + "72 a11y tree dump %s/tree.txt\n" % os.path.abspath(os.path.join(out, tag))


def click(path, frame=44):
    return "%d atpath %s\n%d down 0\n%d up 0\n%d move 700 1590\n" % (frame, path, frame + 3, frame + 5, frame + 8)


def same(a, b, t=6):
    return max(abs(u - v) for u, v in zip(a, b)) <= t


def word(p, q, x0=5):  # the strongest contrast of a button's word with its face
    face = p.at(q[0] + 4, q[1] + 4)
    return max(contrast(p.at(x, y), face) for x in range(q[0] + x0, q[2] - 5) for y in range(q[1] + 5, q[3] - 5))


# Buttons that only show after a click: the Pads view's A and B cells, the LFO board's Flip, Invert and Clear, the Stage's
# room button while its menu is open. And the Plugin manager's formats and views, and a main action that is greyed
for theme in ("dark", "light", "high-dark"):
    tag = theme + "_refs"
    p, b, _ = run(tag, theme, [], False)
    off, on = b.get("mixer/toolbar/slots"), b.get("mixer/toolbar/view[#option:mix]")
    ok(bool(off and on), "%s: the Mixer's Slots and Mix are there" % theme)
    if not (off and on):
        continue
    rest = p.at(off[0] + 4, off[1] + 4), p.at(off[0], (off[1] + off[3]) // 2)
    lit = p.at(on[0] + 6, on[1] + 6)

    tag = theme + "_grid"
    p, b, said = run(tag, theme, ["--pane", "pads"], False, late(tag, "20 layout close Channel rack\n" + click("livePads/makegrid") + "70 pads\n"))
    side = {m[1]: [int(v) for v in m[2].split()] for m in re.finditer(r"at pads\.side\.0\.([AB]) (-?\d+ -?\d+ -?\d+ -?\d+)", said)}
    ok(len(side) == 2, "%s: the first track's A and B are there" % theme)
    for k, q in side.items():
        got = p.at(q[0] + 4, q[1] + 4), p.at(q[0], (q[1] + q[3]) // 2)
        ok(same(got[0] + got[1], rest[0] + rest[1]), "%s: %s has the one button face and outline (%s, wanted %s)" % (theme, k, got, rest))

    tag = theme + "_points"
    p, b, _ = run(tag, theme, [], False, late(tag, "2 lfo new\n4 lfo open\n12 lfo popout\n" + click("lfoBoard/editshape")))
    for k in ("flip", "invert", "clear"):
        q = b.get("lfoBoard/" + k)
        ok(bool(q), "%s: LFO: %s is there" % (theme, k))
        if q:
            got = p.at(q[0] + 4, q[1] + 4), p.at(q[0], (q[1] + q[3]) // 2)
            ok(same(got[0] + got[1], rest[0] + rest[1]), "%s: LFO: %s has the one button face and outline (%s, wanted %s)" % (theme, k, got, rest))

    tag = theme + "_room"
    p, b, _ = run(tag, theme, ["--show", "stage"], False, late(tag, click("mixer/roombtn")))
    q = b.get("mixer/roombtn")
    ok(bool(q), "%s: the Stage's room button is there" % theme)
    if q:
        got = p.at(q[0] + 5, q[1] + 5)
        ok(same(got, lit), "%s: the Stage's room button, its menu open, has the one lit face (%s, wanted %s)" % (theme, got, lit))

    p, b, _ = run(theme + "_plugins", theme, ["--show", "plugins"], False)
    chip, tab = b.get("pluginManager/chip"), b.get("pluginManager/tab")
    ok(bool(chip and tab), "%s: the Plugin manager's formats and views are there" % theme)
    if chip and tab:
        for k, q in (("VST3", chip), ("All", tab)):
            got = p.at(q[0] + 5, q[1] + 5)
            ok(same(got, lit), "%s: Plugin manager: %s, on, has the one lit face (%s, wanted %s)" % (theme, k, got, lit))
            ok(word(p, q) >= 4.5, "%s: Plugin manager: %s reads on it (%.2f:1)" % (theme, k, word(p, q)))
        if theme != "high-dark":
            edge = p.at(chip[0], (chip[1] + chip[3]) // 2)
            ok(same(edge, rest[1]), "%s: Plugin manager: VST3 has no lit border (%s, wanted %s)" % (theme, edge, rest[1]))

    p, b, _ = run(theme + "_join", theme, ["--show", "collab-join"], False)
    join = b.get("joinCollaborativeProject/join")
    p2, b2, _ = run(theme + "_missing", theme, ["--show", "missing"], False)
    relink = b2.get("missing/relink0")
    ok(bool(join and relink), "%s: Join and Relink are there, greyed" % theme)
    if join and relink:
        for k, pic, q in (("Join", p, join), ("Relink", p2, relink)):
            face = pic.at(q[0] + 4, q[1] + 4)
            ok(max(face) - min(face) <= 24, "%s: a greyed main action has nothing of the accent: %s (%s)" % (theme, k, face))
            ok(word(pic, q) >= 2.0, "%s: a greyed main action's word can be made out: %s (%.2f:1)" % (theme, k, word(pic, q)))

print("1..%d" % n)
print("FAILED: %d/%d" % (bad, n) if bad else "passed")
sys.exit(1 if bad else 0)
