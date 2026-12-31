#!/usr/bin/env python3
"""Gridline: K-656, the Master chain window keeps its margin and cuts nothing off (hidden, isolated configs, 1440x900,
a fixed 16 ms frame; the frame and the accessibility tree are read, Dark and Light, 100% and 200%):
  1. at its usual size its cards keep the windows' margin from both edges, Macros and Loudness end at one height, the
     knobs with their value and name stand in the middle of their card, and the five effects are one straight row;
  2. narrower, Loudness stands below Macros and the effects take several rows, with their names whole;
  3. dragged as small as it goes, it stops with Preset, Remove and all five knobs whole, on one row;
  4. docked in the Browser's narrow place (which no smallest size holds back) no control is cut at a side either;
  5. it opens side by side with no scroll bar in every language, with texts made longer ("pseudo") and at 125%;
  6. K-658: the number displays (Short-term, Integrated) are round at all four corners, in High contrast too;
  7. dragged narrow and back to its usual size it looks as it did (the scroll bar does not stay).

  python3 -I k656_master_chain_app.py <gridline-app> <song.gridline.json> <out dir>
"""
import json
import os
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "not ok - ") + msg)
    if not cond:
        failures.append(msg)
    return cond


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    parts, pos = [], 0
    while len(parts) < 4:  # P6, width, height, maxval (comments are not written by the app)
        while data[pos:pos + 1].isspace():
            pos += 1
        end = pos
        while not data[end:end + 1].isspace():
            end += 1
        parts.append(data[pos:end])
        pos = end
    pos += 1
    w, h = int(parts[1]), int(parts[2])
    return w, h, data[pos:]


def pixel(img, x, y):
    w, h, px = img
    x, y = max(0, min(w - 1, int(x))), max(0, min(h - 1, int(y)))
    i = (y * w + x) * 3
    return px[i], px[i + 1], px[i + 2]


def diff(a, b):
    return max(abs(a[0] - b[0]), abs(a[1] - b[1]), abs(a[2] - b[2]))


def run(tag, mode, scale, script="", frames=44, lang="en", sharp=1):
    d = os.path.join(OUT, tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"theme.mode": mode, "ui.layoutChosen": True, "ui.stage.welcomed": True}}, f)
    shutil.copy(SONG, os.path.join(d, "song.gridline.json"))
    keys = os.path.join(d, "keys.txt")
    with open(keys, "w") as f:
        f.write("5 toasts clear\n" + script + "%d toasts clear\n" % (frames - 1))
    env = dict(os.environ, GRIDLINE_MASTER_DEMO="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
               GRIDLINE_REDUCED_MOTION="1", GRIDLINE_HIGH_CONTRAST="0", GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"),
               HOME=os.path.join(d, "cfg"))
    shot, tree = os.path.join(d, "frame.ppm"), os.path.join(d, "tree.tsv")
    r = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16",
                        "--size", "1440x900", "--layout", "studio", "--ui-scale", str(scale), "--scale", str(sharp), "--frames", str(frames),
                        "--screenshot", shot, "--a11y-dump", tree, "--dev-input", keys, "--show", "master", "--hide", "rack", "--lang", lang],
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180)
    if r.returncode != 0 or not os.path.exists(shot) or not os.path.exists(tree):
        ok(False, "%s: gridline-app ran and wrote its frame and tree (%d)\n%s" % (tag, r.returncode, r.stdout.decode(errors="replace")[-2000:]))
        return None, [], ""
    nodes = []
    with open(tree, encoding="utf-8") as f:
        for line in f:
            if line.startswith("#"):
                continue
            c = line.rstrip("\n").split("\t")
            if len(c) < 8:
                continue
            try:
                x0, y0, x1, y1 = (float(v) for v in c[-1].split(","))
            except ValueError:
                continue
            nodes.append({"id": c[1], "role": c[2], "name": c[3], "value": c[4], "states": c[5] if len(c) > 5 else "",
                          "rect": (x0, y0, x1, y1)})
    img = read_ppm(shot)
    app = [n for n in nodes if n["role"] == "app"]
    k = img[0] / max(1.0, app[0]["rect"][2] - app[0]["rect"][0]) if app else 1.0
    for n in nodes:  # the tree's rectangles are in the interface's units; the frame is in device pixels
        n["rect"] = tuple(v * k for v in n["rect"])
        n["k"] = k
    return img, nodes, r.stdout.decode(errors="replace")


KNOBS = ["Tilt", "Glue", "Width", "Drive", "Ceiling"]


def parts(nodes):
    win = next((n["rect"] for n in nodes if n["role"] == "window" and n["id"] == "Master chain"), None)
    own = {n["id"].split("/", 1)[1]: n for n in nodes if n["id"].startswith("masterChain/")}
    knobs = [next((n["rect"] for n in own.values() if n["name"] == k), None) for k in KNOBS]
    switches = [n["rect"] for i, n in own.items() if i.split("~")[0] == "en"]
    slots = [n["rect"] for i, n in own.items() if i.split("~")[0] == "slot"]
    return win, own, knobs, switches, slots


def card_end(img, x, y, limit):
    """The first row below y whose colour leaves the card's at column x (its lower edge)."""
    c = pixel(img, x, y)
    while y < limit and diff(pixel(img, x, y), c) < 6:
        y += 1
    return y


def displays(img, tx, ty, k):
    """The two number displays' outermost pixels (124 x 28, 8 apart, over the target's line), their lower edge found."""
    x, y = tx + 20 * k, int(ty) - 1
    card = pixel(img, x, y)
    while y > ty - 30 * k and diff(pixel(img, x, y), card) < 16:
        y -= 1
    if y <= ty - 30 * k:
        return []
    out = []
    for n in range(2):
        x0 = round(tx + n * 132 * k)
        out.append((x0, y - round(28 * k) + 1, x0 + round(124 * k) - 1, y))
    return out


def inside(tag, what, rect, win, k):
    ok(rect is not None and rect[0] >= win[0] + 8 * k - 1 and rect[2] <= win[2] - 8 * k + 1,
       "%s: %s stands whole inside the margins (%s in %s)" % (tag, what, rect, win))


def size(w, h):  # the lower right corner dragged from the usual 820 x 300 at 60,60
    return "10 move 878 358\n12 down 0\n14 move 700 358\n16 move %d %d\n20 up 0\n22 move 20 890\n" % (58 + w, 58 + h)


BACK = "10 move 878 358\n12 down 0\n14 move 700 358\n16 move 500 358\n20 move 700 358\n22 move 878 358\n24 up 0\n26 move 20 890\n"
DOCK = "10 move 400 72\n12 down 0\n14 move 430 100\n16 move 110 461\n18 move 110 461\n22 up 0\n24 move 20 890\n"

usual = {}
for mode in ("dark", "light"):
    for scale in (1, 2):
        tag = "usual_%s_%d" % (mode, scale)
        img, nodes, _ = run(tag, mode, scale)
        if img is None:
            continue
        win, own, knobs, switches, slots = parts(nodes)
        if not ok(win is not None and None not in knobs and len(switches) == 5 and len(slots) == 5 and "target" in own and "resetMeter" in own, "%s: the window and its controls are there" % tag):
            continue
        k = (own["mpreset"]["rect"][2] - own["mpreset"]["rect"][0]) / 170.0  # the interface's scale (the Preset list is 170 wide)
        usual[tag] = (knobs, switches, own["target"]["rect"])
        mid = own["target"]["rect"]
        y = mid[1]
        ok(diff(pixel(img, win[0] + 4 * k, y), pixel(img, win[0] + 24 * k, y)) >= 6, "%s: the left margin shows the window, not the card" % tag)
        ok(diff(pixel(img, win[2] - 4 * k, y), pixel(img, win[2] - 24 * k, y)) >= 6, "%s: the right margin shows the window, not the card" % tag)
        x_m, x_l = (knobs[0][2] + knobs[1][0]) / 2, own["resetMeter"]["rect"][2] + 30 * k
        limit = switches[0][1]
        e_m, e_l = card_end(img, x_m, knobs[0][3], limit), card_end(img, x_l, mid[3], limit)
        ok(e_m < limit and abs(e_m - e_l) <= 1, "%s: Macros and Loudness end at one height (%s, %s)" % (tag, e_m, e_l))
        # the block (knob 40, two lines of text) in the room under the card's head
        head = own["mpreset"]["rect"][3] + 33 * k  # the toolbar's end, the gap and the head
        above, below = knobs[0][1] - head, e_m - knobs[0][3] - 40 * k
        ok(abs(above - below) <= 3 * k, "%s: the knobs stand in the middle of their card (%.0f above, %.0f below)" % (tag, above, below))
        ok(max(s[1] for s in switches) - min(s[1] for s in switches) < 0.6, "%s: the five effects are one straight row (%s)" % (tag, [s[1] for s in switches]))

for tag, script, rows in (("narrow_700", size(700, 560), 2), ("narrow_500", size(500, 560), 3), ("smallest", size(100, 560), 3)):
    for mode, scale in (("dark", 1), ("light", 2)):
        t = "%s_%s" % (tag, mode)
        img, nodes, _ = run(t, mode, scale, script)
        if img is None:
            continue
        win, own, knobs, switches, slots = parts(nodes)
        if not ok(win is not None and None not in knobs and len(slots) == 5 and "target" in own and "resetMeter" in own, "%s: the window and its controls are there" % t):
            continue
        k = (own["mpreset"]["rect"][2] - own["mpreset"]["rect"][0]) / 170.0  # the interface's scale (the Preset list is 170 wide)
        ok(own["target"]["rect"][1] > knobs[0][3], "%s: Loudness stands below Macros" % t)
        ok(len({round(s[1]) for s in slots}) == rows, "%s: the effects take %d rows (%s)" % (t, rows, [s[1] for s in slots]))
        ok(min(s[2] - s[0] for s in slots) >= 98 * k, "%s: every effect keeps the room of its name (%s)" % (t, [s[2] - s[0] for s in slots]))
        ok(max(r[1] for r in knobs) - min(r[1] for r in knobs) < 0.6, "%s: the five knobs are one row" % t)
        for i, n in own.items():
            inside(t, i, n["rect"], win, k)
        if tag == "smallest":
            ok(abs((win[2] - win[0]) / k - 466) <= 1, "%s: the window stops at 466 (%.0f)" % (t, (win[2] - win[0]) / k))

img, nodes, _ = run("docked", "dark", 1, DOCK)
if img is not None:
    _, own, knobs, switches, slots = parts(nodes)
    ok(None not in knobs and len(slots) >= 1, "docked: its controls are there")
    pane = (4.0, 0, 217.0, 0)  # the Browser's place (its width in a new Studio)
    ok(all(r and r[2] <= 230 for r in knobs), "docked: it stands in the Browser's narrow place (%s)" % knobs)
    for i, n in own.items():
        inside("docked", i, n["rect"], pane, 1)

img, nodes, _ = run("back", "dark", 1, BACK)
if img is not None and "usual_dark_1" in usual:
    _, own, knobs, switches, _ = parts(nodes)
    ok((knobs, switches, own["target"]["rect"]) == usual["usual_dark_1"], "back: narrow and back to its usual size, it looks as it did")

# (its languages by --lang: a settings file only takes a language whose catalogue is complete)
for lang in ("de", "es", "fr", "pt_BR", "ja", "pseudo"):
    for scale in (1, 1.25):
        t = "opens_%s_%s" % (lang, scale)
        img, nodes, _ = run(t, "dark", scale, lang=lang)
        if img is None:
            continue
        win, own, knobs, switches, slots = parts(nodes)
        if not ok(win is not None and len(switches) == 5 and "eye~5" in own and "k" in own and "target" in own, "%s: the window and its controls are there" % t):
            continue
        k = (own["mpreset"]["rect"][2] - own["mpreset"]["rect"][0]) / 170.0
        ok(own["remove"]["name"] != "Remove", "%s: it is shown in that language (%s)" % (t, own["remove"]["name"]))
        ok(abs(own["target"]["rect"][1] - own["k"]["rect"][3]) < 30 * k and own["target"]["rect"][0] > own["k~5"]["rect"][2], "%s: Loudness stands beside Macros" % t)
        ok(len({round(s[1]) for s in switches}) == 1, "%s: the effects are one row" % t)
        # with a scroll bar the last effect would end a bar's width further in (8 margin, 10 padding, the rounding of five widths)
        ok(win[2] - own["eye~5"]["rect"][2] <= 24 * k, "%s: no scroll bar (%.0f to the window's edge)" % (t, win[2] - own["eye~5"]["rect"][2]))


# K-658: a number display's shade follows its corners: the outermost pixel of each corner shows the card, not the display.
for mode in ("dark", "light", "high-dark", "high-light"):
    for sharp in (1, 2):  # (2: a screen with twice the pixels)
        for scale in (1, 2):
            if sharp * scale > 2:
                continue
            t = "display_%s_%d_%d" % (mode, sharp, scale)
            img, nodes, _ = run(t, mode, scale, sharp=sharp)
            if img is None:
                continue
            _, own, _, _, _ = parts(nodes)
            k = (own["mpreset"]["rect"][2] - own["mpreset"]["rect"][0]) / 170.0
            tx, ty = own["matchTarget"]["rect"][0], own["target"]["rect"][1]
            boxes = displays(img, tx, ty, k)
            if not ok(len(boxes) == 2, "%s: the two number displays are found (%s)" % (t, boxes)):
                continue
            for n, (x0, y0, x1, y1) in enumerate(boxes):
                for name, x, y, dx, dy in (("upper left", x0, y0, -1, -1), ("upper right", x1, y0, 1, -1), ("lower left", x0, y1, -1, 1), ("lower right", x1, y1, 1, 1)):
                    card, corner = pixel(img, x + dx * 3 * k, y + dy * 3 * k), pixel(img, x, y)
                    edge = pixel(img, x - dx * 12 * k, y)
                    ok(diff(card, corner) * 2 <= diff(card, edge), "%s: display %d, %s corner is round (card %s, corner %s, edge %s)" % (t, n + 1, name, card, corner, edge))

print("%d failures" % len(failures))
sys.exit(1 if failures else 0)
