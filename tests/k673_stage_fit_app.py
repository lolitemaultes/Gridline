#!/usr/bin/env python3
# Gridline - K-673: the Stage's first-run card and the lines under its panel's knobs, in the real app (hidden, isolated
# config folder and HOME, SDL's dummy audio driver), every language and the pseudo one (longer than any), 100% and 200%:
#   1. in the Mixer docked at the side, as it opens and dragged as narrow as it goes, the card, its pictures, words and
#      buttons stand inside the stage, no part over another, no text cut, the listener clear of it where there is room; where the height is short the card leaves its pictures out,
#      and only one that is still too high scrolls to its last button
#   2. the names, values and lines of the panel's knobs (one track, the whole stage) are whole at the narrowest width that
#      shows them, the lines inside the panel and all starting at the same height
#   3. the toolbar's view switch and the Space button (its name, or only its icon) are whole at every width, the Space
#      menu opens whole on the screen, and the slim panel's words and buttons stand inside it, nothing selected or one track
#   4. the first picture's two arrows are one drawing and its mirror image, pixel by pixel, on the same rows (100, 125, 200%,
#      Dark and Light, the main view's card and the Tracker's), and each shaft meets the middle of its head
#   python3 k673_stage_fit_app.py <gridline-app> <song> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures, passed = [], 0


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
    else:
        failures.append(msg)
        print("FAIL: " + msg, flush=True)


shutil.rmtree(OUT, ignore_errors=True)


def run(tag, lang, scale, script, welcomed, extra=(), frames=100, size=(1440, 900), leave=True, layout="studio"):
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    os.makedirs(os.path.join(d, "cfg", "home"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": layout, "ui.stage.welcomed": welcomed}}, f)
    with open(os.path.join(d, "input.txt"), "w") as f:
        f.write("5 toasts clear\n" + script + ("%d quit discard\n" % (frames - 10) if leave else ""))
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"),
               HOME=os.path.join(d, "cfg", "home"), GRIDLINE_REDUCED_MOTION="1", GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    r = subprocess.run([APP, SONG, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "%dx%d" % size, "--ui-scale", str(scale),
                        "--lang", lang, "--hide", "rack", "--show", "stage", "--dev-input", os.path.join(d, "input.txt"), "--frames", str(frames), *extra],
                       env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: gridline-app ran (%d)" % (tag, r.returncode))
    out = []
    for part in re.split(r"^stage frame ", r.stdout, flags=re.M)[1:]:
        num = r"([-0-9.]+)"
        rep = {"panel": float(re.search(r" panel " + num, part)[1]), "card": [], "cell": [], "name": [], "slim": [], "bar": []}
        body = re.search(r"^  body %s %s %s %s$" % (num, num, num, num), part, re.M)
        rep["body"] = [float(x) for x in body.groups()] if body else None
        for kind, what, a, b, c, e, state in re.findall(r"^  (card|cell|name|slim|bar) (.*) %s %s %s %s (whole|cut)$" % (num, num, num, num), part, re.M):
            rep[kind].append((what, float(a), float(b), float(c), float(e), state))
        p = re.search(r"^  panel-rect %s %s %s %s$" % (num, num, num, num), part, re.M)
        p2 = re.search(r"^  listener %s %s %s %s " % (num, num, num, num), part, re.M)
        rep["listener"] = [float(x) for x in p2.groups()] if p2 else None
        rep["rect"] = [float(x) for x in p.groups()] if p else None
        out.append(rep)
    return out


def card(tag, r):
    box, parts = r["card"][0] if r["card"] else None, r["card"][1:]
    drawn = sum(p[0] == "picture" for p in parts)
    ok(box is not None and drawn in (0, 3) and len(parts) == drawn + 5, "%s: the card is reported with its 8 parts, or 5 without pictures (%d)" % (tag, len(parts)))
    if not box or not r["body"]:
        return
    if not drawn:  # only where the pictures do not fit: in a row they take 220 px or more, below each other 378 (longer words: up to 90 more); then the card is whole
        room = r["panel"] - r["body"][1] - 16
        ok(room < (220 if box[3] - box[1] >= 428 else 378) + 90, "%s: the pictures are left out only where the height is short (%.0f px)" % (tag, room))
        ok(box[5] == "whole", "%s: the card without pictures is whole (%s in %.0f px)" % (tag, box[1:5], room))
    x0, y0, x1, _ = r["body"]
    ok(box[1] >= x0 and box[3] <= x1 and box[2] >= y0 and box[4] <= r["panel"], "%s: the card stands inside the stage (%s in %s)" % (tag, box[1:5], r["body"]))
    ok(r["listener"] is not None, "%s: the listener is reported" % tag)
    if r["listener"] and r["listener"][1] - 8 - (box[4] - box[2]) >= y0 + 9:  # room above the listener
        ok(box[4] <= r["listener"][1] - 7, "%s: the card stands clear of the listener (%s over %s)" % (tag, box[1:5], r["listener"]))
    for p in parts:
        ok(p[1] >= box[1] and p[3] <= box[3], "%s: %s inside the card (%s in %s)" % (tag, p[0], p[1:5], box[1:5]))
        ok(p[5] == "whole", "%s: %s is whole" % (tag, p[0]))
        ok(box[5] == "cut" or (p[2] >= box[2] and p[4] <= box[4]), "%s: %s inside the card's height" % (tag, p[0]))
    pics, words, buttons = ([p for p in parts if p[0] == k] for k in ("picture", "words", "button"))
    if "pseudo" not in tag and pics and words[0][2] >= pics[0][4] and pics[0][1] == pics[1][1]:  # words under the pictures: the buttons have the pictures' edges
        for b in buttons:
            ok(abs(b[1] - pics[0][1]) < 0.6 and abs(b[3] - pics[0][3]) < 0.6, "%s: the button has the pictures' edges (%s, %s)" % (tag, b[1:5], pics[0][1:5]))
    for i, p in enumerate(parts):
        for q in parts[i + 1:]:
            ok(p[3] <= q[1] + 5 or q[3] <= p[1] + 5 or p[4] <= q[2] or q[4] <= p[2], "%s: %s and %s stand apart" % (tag, p, q))


def bar(tag, r, menu=False):
    names = [b[0] for b in r["bar"] if b[0] != "menu"]
    ok(not menu or [b[0] for b in r["bar"]][2:] == ["menu"], "%s: the Space menu is open" % tag)
    ok(len(names) == 2 and names[0] == "switch" and names[1] in ("space", "space-icon"), "%s: the toolbar has the switch and the Space button (%s)" % (tag, names))
    for b in r["bar"]:
        ok(b[5] == "whole", "%s: the %s is whole (%s)" % (tag, b[0], b[1:5]))
    if len(names) == 2:
        ok(r["bar"][1][1] >= r["bar"][0][3], "%s: the Space button stands beside the switch" % tag)


def slimpanel(tag, r):
    parts, p = r["slim"], r["rect"]
    ok(len(parts) >= (2 if "several" in tag else 3) and p is not None, "%s: the slim panel is reported (%d parts)" % (tag, len(parts)))
    if not parts or not p:
        return
    for q in parts:
        ok(q[5] == "whole", "%s: %s is whole (%s)" % (tag, q[0], q[1:5]))
        ok(q[1] >= p[0] + 8 and q[3] <= p[2] - 8 and q[2] >= p[1] + 6 and q[4] <= p[3] - 8, "%s: %s inside the panel with a margin (%s in %s)" % (tag, q[0], q[1:5], p))
    ok(("whole stage" in tag) == any(q[0] == "hint" for q in parts), "%s: the name has the hint" % tag)
    parts = [q for q in parts if q[0] != "hint"]
    for q, n in zip(parts, parts[1:]):
        ok(n[2] >= q[4], "%s: %s stands under %s" % (tag, n[0], q[0]))


def arrows(theme, scale, tracker=False):
    tag = "arrows%s_%s_%g" % ("_tracker" if tracker else "", theme, scale * 100)
    shot = os.path.join(OUT, tag + ".ppm")
    r = run(tag, "en", scale, ("20 move %d %d\n22 down 0\n24 up 0\n30 move 5 895\n" % STAGE_TAB if tracker else "") + "40 stage\n", False, ["--screenshot", shot] + (["--light"] if theme == "light" else []), 60, (int(1440 * scale), int(900 * scale)), False, "tracker" if tracker else "studio")
    pics = [c for c in r[0]["card"] if c[0] == "picture"] if r else []
    if not pics or not os.path.exists(shot):
        return ok(False, "%s: the card is shown" % tag)
    with open(shot, "rb") as f:
        data = f.read()
    os.remove(shot)
    head = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    W, base = int(head.group(1)), head.end()
    at = lambda x, y: data[base + 3 * (y * W + x):base + 3 * (y * W + x) + 3]
    px, py, wide, high = pics[0][1], pics[0][2], pics[0][3] - pics[0][1], pics[0][4] - pics[0][2]
    middle_y = high * 0.42 if tracker else 37

    def ink(a, b):  # the drawing between two places of the picture: its rows, cut to its own box, and its top
        xs, ys = range(round((px + a) * scale), round((px + b) * scale)), range(round((py + middle_y - 9) * scale), round((py + middle_y + 9) * scale))
        ground = at(xs[len(xs) // 2], ys[0])
        # (the Tracker's arrow tips stand near the drawn floor's slanted edge: what is as pale as that edge does not count)
        slack = 40 if tracker else 0
        look = lambda x, y: tuple(max(0, abs(p - q) - slack) for p, q in zip(at(x, y), ground))
        hit = [(x, y) for y in ys for x in xs if any(look(x, y))]
        if not hit:
            return [], 0, []
        x0, x1 = min(h[0] for h in hit), max(h[0] for h in hit)
        y0, y1 = min(h[1] for h in hit), max(h[1] for h in hit)
        return [[look(x, y) for x in range(x0, x1 + 1)] for y in range(y0, y1 + 1)], y0, [[at(x, y) for x in range(x0, x1 + 1)] for y in range(y0 - 1, y1 + 2)]

    (left, ly, rawL), (right, ry, rawR) = (ink(wide * 0.14 - 5, wide / 2 - 9), ink(wide / 2 + 9, wide * 0.86 + 5)) if tracker else (ink(20, 51), ink(69, 100))
    ok(len(left) >= 6 * scale and len(left[0]) >= 20 * scale, "%s: the arrows were found (%d rows)" % (tag, len(left)))
    # (the Tracker's pair is drawn at a size between whole pixels: the icon renderer rounds an edge pixel up to 3 of 255 apart;
    # and the drawn floor's edge runs behind its tips: as much again as that floor is lighter than the picture)
    corner, floor = at(round((px + 4) * scale), round((py + 4) * scale)), at(round((px + wide / 2) * scale), round((py + middle_y - 14) * scale))
    may = 3 + max(abs(a - b) for a, b in zip(corner, floor)) if tracker else 0
    ok(may <= 25, "%s: the floor is pale (%d)" % (tag, may))
    apart = max([255] if [len(w) for w in left] != [len(w) for w in right] else
                [abs(a - b) for w, q in zip(left, right) for p, n in zip(w, q[::-1]) for a, b in zip(p, n)], default=255)
    ok(apart <= may and ly == ry, "%s: the left arrow is the right one's mirror image, on the same rows (%d apart, %d may be)" % (tag, apart, may))
    for name, rows in (("left", rawL), ("right", [row[::-1] for row in rawR])):
        # the middle of the ink in a column, in rows from the top: the head's (its last quarter) and the shaft's
        ground = rows[0][-1]  # (a corner beside the head, over the shaft)
        weigh = lambda x: [sum(abs(p - q) for p, q in zip(row[x], ground)) for row in rows]
        middle = lambda x: sum(i * w for i, w in enumerate(weigh(x))) / max(1, sum(weigh(x)))
        head, shaft = middle(int(len(rows[0]) * 0.15)), middle(int(len(rows[0]) * 0.7))
        ok(abs(head - shaft) <= 0.2, "%s: the %s arrow's shaft meets the middle of its head (%.2f, %.2f)" % (tag, name, head, shaft))


# (the Tracker's Stage tab, where its page strip shows it: the same place in points at every scale)
run("tracker_tabs", "en", 1, "20 tracker pagestrip\n", True, frames=40, layout="tracker")
with open(os.path.join(OUT, "tracker_tabs", "run.log")) as f:
    box = list(map(int, re.search(r'^tracker pagestrip .*"Stage" (\d+) (\d+) (\d+) (\d+) \d', f.read(), re.M).groups()))
STAGE_TAB = ((box[0] + box[1]) // 2, (box[2] + box[3]) // 2)

for theme in ("dark", "light"):
    for scale in (1, 1.25, 2):
        arrows(theme, scale)
        arrows(theme, scale, True)

for lang in ("en", "de", "es", "fr", "pt_BR", "ja", "pseudo"):
    for scale in (1, 2):
        tag = "%s_%d" % (lang, scale * 100)
        first = run(tag, lang, scale, "40 stage\n", False, frames=60)
        if len(first) != 1 or not first[0]["body"]:
            ok(False, "%s: the stage is reported" % tag)
            continue
        card(tag, first[0])
        bar(tag, first[0])
        x0, y0, x1, _ = first[0]["body"]
        mid = (x0 + x1) / 2
        # The splitter left of the Mixer, dragged to the right edge; then to the last button.
        drag = "20 move %.0f 300\n22 down 0\n25 move %.0f 300\n28 move %.0f 300\n32 up 0\n" % (x0 - 3, mid, x1 + 20)
        slim = run(tag + "_slim", lang, scale, drag + "50 stage\n54 move %.0f %.0f\n" % ((mid + x1) / 2, y0 + 60) +
                   "".join("%d wheel -3\n" % f for f in range(56, 76, 2)) + "86 stage\n", False)
        if len(slim) == 2 and slim[0]["body"]:
            card(tag + " narrowest", slim[0])
            bar(tag + " narrowest", slim[0])
            ok([b[0] for b in slim[0]["bar"]][1:] == ["space-icon"], "%s narrowest: the Space button is its icon" % tag)
            ok(slim[0]["body"][2] - slim[0]["body"][0] <= x1 - x0, "%s: dragged narrower" % tag)
            box, last = slim[1]["card"][0], slim[1]["card"][-1]
            ok(last[2] >= box[2] and last[4] <= box[4], "%s narrowest: the last button can be reached (%s in %s)" % (tag, last[1:5], box[1:5]))
        else:
            ok(False, "%s: the narrow stage is reported" % tag)
        for what, view in (("whole stage", None), ("one track", "normal,sel1-1"), ("several", "normal,sel1-3")):
            n = run("%s_%s" % (tag, what.replace(" ", "")), lang, scale, drag + ("" if view else "40 mixsurround sel 0\n") + "50 stage\n54 stage open room\n64 stage\n", True, ("--mixer-view", view) if view else (), frames=80)
            ok(len(n) == 2, "%s: the narrow stage is reported (%s)" % (tag, what))
            if len(n) == 2:
                slimpanel("%s narrowest, %s" % (tag, what), n[0])
                bar("%s narrowest, %s" % (tag, what), n[1], True)
    # The panel's knobs, for one track and for the whole stage: from wide to the width where they fold away.
    for what, view in (("one track", ("--mixer-view", "normal,sel1-1")), ("whole stage", ())):
        tag, seen = "%s knobs, %s" % (lang, what), []
        for x in (330, 460, 500, 540, 580):
            r = run("%s_knobs_%s_%d" % (lang, what.replace(" ", ""), x), lang, 1, "20 move 1099 480\n22 down 0\n25 move 900 480\n28 move %d 480\n32 up 0\n%s60 stage\n" % (x, "" if view else "40 mixsurround sel 0\n"), True, view, frames=80)
            if r and r[0]["cell"]:
                seen.append((r[0]["body"][2] - r[0]["body"][0], r[0]))
        ok(bool(seen), "%s: the lines under the knobs are reported" % tag)
        for width, r in seen:
            ok(lang != "en" or r["cell"][0][0].startswith("Space size") == (what == "whole stage"), "%s at %.0f: the panel of the %s (%s)" % (tag, width, what, r["cell"][0][0]))
            ok(len(r["cell"]) == 4, "%s at %.0f: four lines (%d)" % (tag, width, len(r["cell"])))
            ok(len({c[2] for c in r["cell"]}) == 1, "%s at %.0f: the lines start at one height (%s)" % (tag, width, sorted({c[2] for c in r["cell"]})))
            for c in r["cell"]:
                ok(c[5] == "whole" and c[4] <= r["body"][3] - 10, "%s at %.0f: under %s the text is whole and inside the panel (%s)" % (tag, width, c[0], c))
            for c in r["name"]:
                ok(lang == "pseudo" or c[5] == "whole", "%s at %.0f: %s and its value are whole" % (tag, width, c[0]))
        if seen:
            print("%s: narrowest stage with knobs %.0f px" % (tag, min(s[0] for s in seen)))
print("%d checks passed, %d failed" % (passed, len(failures)), flush=True)
sys.exit(1 if failures else 0)
