#!/usr/bin/env python3
"""Gridline: K-475, the accessibility tree lists controls where they show, in plugin editors drawn at another size too.

A plugin editor is laid out at its full size and its picture is scaled when its window is small (or a Device chain card
is tall): the tree listed the full size's places, so a screen reader's click went beside the control (none of Plasma's
switches at 70 %, half of its controls lay outside the window). Here the pointer clicks the listed middle of switches and
each must change; a Device chain knob's listed middle must be where the app itself finds that knob.

  python3 -I k475_zoomed_places_app.py <gridline-app> <test_song.gridline.json> <out dir>
"""
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
bad = 0


def ok(cond, what):
    global bad
    bad += not cond
    print("%s - %s" % ("ok" if cond else "not ok", what), flush=True)


def run(tag, lines, frames, size, extra=(), scale=1, theme="dark"):
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, "gridline"), exist_ok=True)
    with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio", "ui.scaleAuto": false, "ui.scale": %d, "theme.mode": "%s", "a11y.focusWidth": 2}}\n' % (scale, theme))
    song = shutil.copy(SONG, os.path.join(d, "song.gridline.json"))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("\n".join(["5 toasts clear", "6 a11y tree on", *lines]) + "\n")
    env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_SCREEN_READER="1",
               GRIDLINE_CONFIG_HOME=d, HOME=d)
    env.pop("GRIDLINE_PLUGIN_WINDOW_SIZE", None)  # (the suite's fixed 100 %)
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", size, "--frames", str(frames),
                        "--dev-input", os.path.join(d, "in.txt"), *extra], env=env, capture_output=True, text=True, timeout=300)
    ok(r.returncode == 0, "%s: the app ran" % tag)
    return r.stdout


def tree(tag, name, window):
    """The rows of one window; its own row first."""
    path, rows, inside = os.path.join(OUT, tag, name), [], False
    for l in open(path, encoding="utf-8").read().splitlines()[1:] if os.path.exists(path) else []:
        f = (l.split("\t") + [""] * 8)[:8]
        if f[0] == "1":
            inside = f[1] == window
        if inside and f[7]:
            rows.append(f)
    return rows


def rect(r):
    return [float(v) for v in r[7].split(",")]


def switches(tag, plugin, size, scale, small):
    p = os.path.join(OUT, tag)
    out = run(tag, ["40 a11y tree dump " + os.path.join(p, "all.tsv"), "40 edzoom channelsettings"], 44, size, ["--plugin", plugin], scale)
    m = re.search(r"edzoom channelsettings: type \S+ zoom ([\d.]+)", out)
    ok(m and (float(m[1]) < 0.9) == small, "%s: the editor is drawn %s (%s)" % (tag, "smaller" if small else "at its full size", m and m[1]))
    rows = tree(tag, "all.tsv", "channelsettings")
    if not rows:
        return ok(False, "%s: the editor is in the tree" % tag)
    wx0, wy0, wx1, wy1 = rect(rows[0])
    out_of = [r[1] for r in rows[1:] if rect(r)[2] > wx1 + 1 or rect(r)[3] > wy1 + 1]
    ok(len(rows) > 20 and not out_of, "%s: all %d controls are listed inside the window (%d are not: %s)" % (tag, len(rows) - 1, len(out_of), out_of[:2]))
    if plugin == "gl.plasma":
        todo = [r for r in rows if r[2] == "toggle" and "disabled" not in r[5]]
    else:  # Junction: the Off halves of its cables' switches
        todo = [r for r in rows if r[2] == "radio" and r[3] == "Off" and "selected" not in r[5]]
    todo = sorted(todo, key=lambda r: -rect(r)[0])[:6]
    lines, fr = ["36 a11y tree dump " + os.path.join(p, "0.tsv")], 40
    for i, r in enumerate(todo):
        x0, y0, x1, y1 = rect(r)
        lines += ["%d move %d %d" % (fr, (x0 + x1) / 2, (y0 + y1) / 2), "%d down 0" % (fr + 3), "%d up 0" % (fr + 5),
                  "%d a11y tree dump %s" % (fr + 14, os.path.join(p, "%d.tsv" % (i + 1)))]
        fr += 18
    run(tag, lines, fr + 4, size, ["--plugin", plugin], scale)
    state = lambda i, r: [(q[4], q[5].replace("focused", "")) for q in tree(tag, "%d.tsv" % i, "channelsettings") if q[1] == r[1]]
    miss = [r[1].split("/", 1)[1] for i, r in enumerate(todo) if state(i, r) == state(i + 1, r)]
    ok(len(todo) >= 3 and not miss, "%s: a click on the listed middle works each of %d switches (not: %s)" % (tag, len(todo), miss))


def ring(tag, plugin, size, scale, item, start=None, tabs=0):
    """The keyboard's ring round `item`: (its bounds in listed px, its stroke's width in screen px, the item's listed bounds, the
    window's). `start`, `tabs`: reached with so many Tabs from there. high-dark: the focus colour is used for nothing else, but the outline at the very edge of the window."""
    p = os.path.join(OUT, tag)
    shot = os.path.join(p, "shot.ppm")
    run(tag, ["20 a11y tree focus " + (start or item), *["%d key tab" % (26 + 4 * k) for k in range(tabs)],
              "%d a11y tree dump %s" % (44 + 4 * tabs, os.path.join(p, "ring.tsv")), "%d shot %s" % (44 + 4 * tabs, shot)], 48 + 4 * tabs, size, ["--plugin", plugin],
        scale, "high-dark")
    rows = tree(tag, "ring.tsv", "channelsettings")
    at = [rect(r) for r in rows if r[1] == item]
    with open(shot, "rb") as f:
        parts = f.read().split(b"\n", 3)
    w, h = (int(v) for v in parts[1].split())
    px, win = parts[3], [int(v * scale) for v in rect(rows[0])]
    m = 6 * scale
    col, hits = bytes((0x00, 0xE5, 0xFF)), []
    for y in range(max(0, win[1] + m), min(h, win[3] - m)):
        line = px[y * w * 3:(y + 1) * w * 3]
        x = line.find(col)
        while x >= 0:
            if x % 3 == 0 and win[0] + m <= x // 3 < win[2] - m:
                hits.append((x // 3, y))
            x = line.find(col, x + 1)
    if not hits or not at:
        return None, 0, at and at[0], rect(rows[0])
    x0, x1, y0, y1 = min(q[0] for q in hits), max(q[0] for q in hits), min(q[1] for q in hits), max(q[1] for q in hits)
    # the stroke's width: on the middle row, from the ring's left edge on, what is nearer to the focus colour than half way
    mid = (y0 + y1) // 2
    mix = lambda x: (px[(mid * w + x) * 3 + 2] - px[(mid * w + x0 - 4 * scale) * 3 + 2]) / (255.0 - px[(mid * w + x0 - 4 * scale) * 3 + 2])
    wide = round(sum(max(0.0, min(1.0, mix(x))) for x in range(x0 - 2, x0 + 2 * scale + 2)))
    return [x0 / scale, y0 / scale, (x1 + 1) / scale, (y1 + 1) / scale], wide, at[0], rect(rows[0])


def ringed(tag, plugin, size, scale, item, start=None, tabs=0):
    r, wide, at, win = ring(tag, plugin, size, scale, item, start, tabs)
    fits = r and at and abs((r[0] + r[2]) - (at[0] + at[2])) <= 3 and abs((r[1] + r[3]) - (at[1] + at[3])) <= 3 and r[2] - r[0] <= at[2] - at[0] + 10
    ok(fits, "%s: the ring stands round the control (ring %s, listed %s)" % (tag, r, at))
    ok(wide == 2 * scale, "%s: its stroke is %d px wide, as anywhere (%d)" % (tag, 2 * scale, wide))
    ok(r and win[0] <= r[0] and r[2] <= win[2] and win[1] <= r[1] and r[3] <= win[3], "%s: and inside the window" % tag)


shutil.rmtree(OUT, ignore_errors=True)
switches("plasma_full", "gl.plasma", "2400x1500", 1, False)
switches("plasma_small", "gl.plasma", "1180x760", 1, True)
switches("plasma_small_200", "gl.plasma", "2360x1520", 2, True)
switches("junction_small", "gl.patcher", "1180x760", 1, True)
for h, grown in ((400, False), (820, True)):
    tag = "chain_%d" % h
    said = run(tag, ["10 layout open Device chain", "12 parts chain resize 1300 %d" % h, "13 parts chain view whole", "14 parts chain inst gl.sweepkick", "16 parts chain add gl.squeeze",
                     "20 parts chain scroll 0", "44 a11y tree dump " + os.path.join(OUT, tag, "all.tsv"), "44 parts chain stats",
                     *["46 parts chain atknob %d %d" % (d, k) for d in (0, 1) for k in range(24)]], 50, "1440x1000")
    scale = re.search(r'dev 1 .* scale ([\d.]+)', said)
    ok(scale and (float(scale[1]) > 1) == grown and float(scale[1]) != 1, "%s: the second card is drawn %s (%s)" % (tag, "larger" if grown else "smaller", scale and scale[1]))
    at = [(float(x), float(y)) for x, y in re.findall(r"atknob frame \d+: device [01] param \d+ at ([\d.]+) ([\d.]+)", said)]
    wx0, wy0, wx1, wy1 = (tree(tag, "all.tsv", "Device chain") and rect(tree(tag, "all.tsv", "Device chain")[0])) or (0, 0, 0, 0)
    at = [q for q in at if wx0 < q[0] < min(wx1, 1440) - 20 and wy0 < q[1] < min(wy1, 1000) - 20]  # (the rest is scrolled away)
    sl = [rect(r) for r in tree(tag, "all.tsv", "Device chain") if r[2] in ("slider", "toggle", "comboBox", "button", "radio", "image")]
    lost = [p for p in at if not any(r[0] <= p[0] <= r[2] and r[1] <= p[1] <= r[3] for r in sl)]
    ok(len(at) >= 3 and not lost, "%s: %d knobs of the card are listed where they show (not: %s)" % (tag, len(at), lost))
CH = "channelSettings[#channel:57]/"
for tag, size, scale, item in (("ring_full", "2400x1500", 1, "params/subEnable"), ("ring_small", "1180x760", 1, "params/subEnable"),
                               ("ring_small_200", "2360x1520", 2, "params/subEnable"), ("ring_knob", "1180x760", 1, "params/subLevel")):
    ringed(tag, "gl.plasma", size, scale, CH + item)
# Pinch, whose value rings fill the knobs' listed rectangles: dark shows between the ring and the value ring (Steps: a whole
# one), and between the ring and the name below
for tag, h, scale in (("gap_small", 400, 1), ("gap_small_200", 400, 2), ("gap_large", 700, 1), ("gap_large_200", 700, 2)):
    p = os.path.join(OUT, tag)
    knob = "deviceChain/params/steps[#param:18]"
    run(tag, ["10 layout open Device chain", "12 parts chain resize 1300 %d" % h, "13 parts chain view whole", "14 parts chain inst gl.sweepkick", "16 parts chain add gl.squeeze",
              "20 parts chain scroll 0", "60 a11y tree focus " + knob, "80 a11y tree dump " + os.path.join(p, "ring.tsv"),
              "80 shot \"%s\"" % os.path.join(p, "shot.ppm")], 84, "%dx%d" % (1440 * scale, 1000 * scale), (), scale, "high-dark")
    at = [rect(r) for r in tree(tag, "ring.tsv", "Device chain") if r[1] == knob]
    if not at:
        ok(False, "%s: the knob is listed" % tag)
        continue
    with open(os.path.join(p, "shot.ppm"), "rb") as f:
        parts = f.read().split(b"\n", 3)
    w, px = int(parts[1].split()[0]), parts[3]
    x0, y0, x1, y1 = [v * scale for v in at[0]]
    cx, cy = int((x0 + x1) / 2), int((y0 + y1) / 2)
    bright = lambda x, y: max(px[(y * w + x) * 3:(y * w + x) * 3 + 3])
    ring_ = lambda x, y: px[(y * w + x) * 3] < 60 and px[(y * w + x) * 3 + 2] > 200
    for side, step in (("left", 1), ("right", -1)):
        xs = range(cx - step * int((x1 - x0) / 2 + 7 * scale), cx, step)
        on = [x for x in xs if ring_(x, cy)]
        inward = [bright(x, cy) for x in range(on[-1], on[-1] + step * 8 * scale, step)] if on else []
        dip = 0  # (where it is darkest before the value ring comes)
        while dip + 1 < len(inward) and inward[dip + 1] <= inward[dip]:
            dip += 1
        low = inward[dip] if 0 < dip <= 3 * scale else 255
        ok(low < 128, "%s: a gap between the ring and the value ring on the %s (%s)" % (tag, side, inward[:5 * scale]))
    under = [y for y in range(cy, int(y1) + 7 * scale) if ring_(cx, y)]
    name = [max(bright(x, y) for x in range(cx - 8 * scale, cx + 8 * scale)) for y in range(under[-1], under[-1] + 8 * scale)] if under else []
    ok(name and min(name) < 128, "%s: and one between the ring and the name below (%s)" % (tag, name))
# the smallest size: the window scrolls, what lies below its edge is not listed, and Tab scrolls to it
tag = "tiny"
p = os.path.join(OUT, tag)
said = run(tag, ["40 a11y tree dump " + os.path.join(p, "all.tsv"), "40 edzoom channelsettings"], 44, "900x560", ["--plugin", "gl.plasma"])
ok(re.search(r" scroll 1 .*scrollmax \S+,[1-9]", said), "tiny: the editor is taller than its window")
rows = tree(tag, "all.tsv", "channelsettings")
win = rect(rows[0])
out_of = [r[1] for r in rows[1:] if rect(r)[2] > win[2] + 1 or rect(r)[3] > win[3] + 1]
every = [r[1] for r in tree("plasma_small", "all.tsv", "channelsettings")[1:]]
below = [x for x in every if x not in {r[1] for r in rows}]
ok(len(below) > 5 and not out_of, "tiny: the %d controls below the edge are not listed, none stands outside the window (%s)" % (len(below), out_of[:2]))
last = [r[1] for r in rows if "/params/" in r[1]][-1]
lines, fr = ["20 a11y tree focus " + last], 30
for i in range(12):
    lines += ["%d key tab" % fr, "%d a11y tree dump %s" % (fr + 5, os.path.join(p, "%d.tsv" % i))]
    fr += 7
run(tag, lines, fr + 2, "900x560", ["--plugin", "gl.plasma"])
came = [[r for r in tree(tag, "%d.tsv" % i, "channelsettings")[1:] if "focused" in re.split("[ ,]", r[5])] for i in range(12)]
new = [r[0] for r in came if r and r[0][1] in below]
ok(len(new) >= 4 and all(came), "tiny: Tab comes to controls below the edge and each is listed then (%d of %d, %d steps without)" % (len(new), len(below), len([1 for r in came if not r])))
if new:
    ringed("ring_tiny", "gl.plasma", "900x560", 1, new[-1][1], last, [i for i, r in enumerate(came) if r and r[0][1] == new[-1][1]][0] + 1)
# a list opened from a small editor is drawn small too: its frame and its rows are listed where they show
tag = "list"
p = os.path.join(OUT, tag)
box = [r for r in tree("plasma_small", "all.tsv", "channelsettings") if r[1] == CH + "params/subOutput"]
x0, y0, x1, y1 = rect(box[0]) if box else (0, 0, 0, 0)
click = lambda f, a: ["%d move %d %d" % (f, (a[0] + a[2]) / 2, (a[1] + a[3]) / 2), "%d down 0" % (f + 3), "%d up 0" % (f + 5)]
opened = click(40, (x0, y0, x1, y1)) + ["60 a11y tree dump " + os.path.join(p, "open.tsv")]
run(tag, opened, 64, "1180x760", ["--plugin", "gl.plasma"])
allrows = [(l.split("\t") + [""] * 8)[:8] for l in open(os.path.join(p, "open.tsv"), encoding="utf-8").read().splitlines()[1:]]
pops = [r for r in allrows if r[0] == "1" and r[1].startswith("##Popup")]
items = tree(tag, "open.tsv", pops[-1][1])[1:] if pops else []
frame = rect(pops[-1]) if pops else (0, 0, 0, 0)
ok(items and frame[0] >= x0 - 8 and 0 <= frame[1] - y1 < 12, "list: its frame hangs from its button (%s, button %s)" % (frame, (x0, y0, x1, y1)))
ok(len(items) >= 5 and all(frame[0] <= rect(r)[0] and rect(r)[3] <= frame[3] + 1 for r in items), "list: its %d rows are inside it" % len(items))
if items:
    run(tag, opened + click(64, rect(items[1])) + ["84 a11y tree dump " + os.path.join(p, "chosen.tsv")], 88, "1180x760", ["--plugin", "gl.plasma"])
    now = [r[4] for r in tree(tag, "chosen.tsv", "channelsettings") if r[1] == CH + "params/subOutput"]
    ok(now and now[0] != box[0][4], "list: a click on the listed middle of its second row chooses it (%s, was %s)" % (now, box[0][4]))
# the plugin window taken out of the main window
tag = "detached"
p = os.path.join(OUT, tag)
run(tag, ["20 detach channelsettings 60 60 1000 700", "50 a11y tree dump " + os.path.join(p, "all.tsv")], 54, "1180x760", ["--plugin", "gl.plasma"])
rows = tree(tag, "all.tsv", "channelsettings")
win = rect(rows[0]) if rows else (0, 0, 0, 0)
# (a switch at the left, and the pointer moved twice: a hidden run has no word from the system on which window it is over)
sw = [r for r in rows if r[1] == CH + "params/aEnable"]
ok(len(rows) > 100 and sw and all(rect(r)[2] <= win[2] + 1 and rect(r)[3] <= win[3] + 1 for r in rows), "detached: all %d controls are listed inside its window" % len(rows))
if sw:
    run(tag, ["20 detach channelsettings 60 60 1000 700", "48 move %d %d" % (rect(sw[0])[0] + 2, rect(sw[0])[1] + 2), *click(52, rect(sw[0])), "70 a11y tree dump " + os.path.join(p, "after.tsv")], 74, "1180x760", ["--plugin", "gl.plasma"])
    now = [r[5] for r in tree(tag, "after.tsv", "channelsettings") if r[1] == sw[0][1]]
    ok(now and now[0] != sw[0][5], "detached: a click on the listed middle of a switch works it")
print("%d failed" % bad)
sys.exit(1 if bad else 0)
