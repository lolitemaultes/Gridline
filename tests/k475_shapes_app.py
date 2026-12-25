#!/usr/bin/env python3
"""Gridline: K-475 A2, states not by colour alone, in the app (hidden, isolated configs, 1440x900, a fixed 16 ms frame).

Each state mark must differ by shape, not only by colour. For Studio in Dark, Light and High contrast (dark and light), at
100% and 200%, the app's own frame (--screenshot) and its accessibility tree (--a11y-dump, for where each control is
and its state) are read:
  1. the channel rack's select lamp: a selected channel's lamp is filled; an unselected one is hollow (its middle
     shows the row behind it), so the two differ by fill, whatever the colours;
  2. a meter over 0 dB has the clip mark above it (a small filled triangle) and one that is not has nothing there
     (the song played with its mixer tracks turned up, so some strips clip and some do not; the tree names a meter
     "Level of <track>", its value "over 0 dB" while it clips); in Dark at 100% also with every other control style (each draws its own meter);
  3. a bypassed effect in the mixer's Slots view has a line through its name and an active one has none (the tree
     gives the row's effect and "bypassed"); where the name fades out at its end (namefit), the line fades with it:
     at the fade's end it is at most half as strong as where the fade starts (it never runs on solid past letters
     that have faded; the "mixer" dev dump gives each row's drawn span and whether it fades).

  python3 -I k475_shapes_app.py <gridline-app> <song.gridline.json> <out dir>
"""
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "not ok - ") + msg)
    if not cond:
        failures.append(msg)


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


def run(tag, mode, scale, song=None, extra=(), script="", frames=24, style=None, values=None, size="1440x900"):
    d = os.path.join(OUT, tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": dict({"theme.mode": mode}, **dict({"theme.controls": style} if style else {}, **(values or {})))}, f)
    shutil.copy(song or SONG, os.path.join(d, "song.gridline.json"))
    keys = os.path.join(d, "keys.txt")
    with open(keys, "w") as f:
        f.write(script + "%d toasts clear\n" % (frames - 1))
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
               GRIDLINE_REDUCED_MOTION="1", GRIDLINE_HIGH_CONTRAST="0", GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"),
               HOME=os.path.join(d, "cfg"))
    shot, tree = os.path.join(d, "frame.ppm"), os.path.join(d, "tree.tsv")
    r = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16",
                        "--size", size, "--layout", "studio", "--ui-scale", str(scale), "--frames", str(frames),
                        "--screenshot", shot, "--a11y-dump", tree, "--dev-input", keys] + list(extra),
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


def song_with(edit):
    """The test song with an edit (a dict -> None), written beside the runs."""
    with open(SONG, encoding="utf-8") as f:
        d = json.load(f)
    edit(d)
    path = os.path.join(OUT, "song_%d.gridline.json" % len(os.listdir(OUT)))
    with open(path, "w", encoding="utf-8") as f:
        json.dump(d, f)
    return path


def clips(tag, img, nodes, pane="Mixer/"):
    """2. the clip mark: a filled triangle above a meter over 0 dB (wider at its base than at its point, pointing at the
    meter), nothing above the others. Its pixels are told by the danger role (red over green and blue)."""
    meters = [n for n in nodes if n["role"] == "progress" and n["name"].startswith("Level of ") and n["id"].startswith(pane)]
    over = [n for n in meters if n["value"] == "over 0 dB"]
    calm = [n for n in meters if n["value"] == ""]
    ok(len(over) >= 1 and len(calm) >= 1, "%s: meters over 0 dB and not, to compare (%d, %d)" % (tag, len(over), len(calm)))

    def red_width(n, units_above):
        x0, y0, x1, _ = n["rect"]
        k = n["k"]
        y = y0 - units_above * k
        xs = range(int(x0 - 3 * k), int(x1 + 3 * k) + 1)
        return sum(1 for x in xs if (lambda p: p[0] - max(p[1], p[2]) >= 60)(pixel(img, x, y)))

    for n in over[:3]:
        base, point = red_width(n, 5.5), red_width(n, 2.5)  # the band is 2..6 units above the meter
        ok(base >= 4 and point >= 1 and base > point,
           "%s: a meter over 0 dB has the clip triangle above it (%d px wide at its base, %d at its point)" % (tag, base, point))
    for n in calm[:3]:
        marks = sum(red_width(n, u) for u in (2.5, 3.5, 4.5, 5.5))
        ok(marks == 0, "%s: a meter not over 0 dB has no mark above it (%d red pixels)" % (tag, marks))


def strike_rows(img, rect):
    """The longest unbroken run of ink across the name's span, as a share of it, over the pixel rows of a slot row's
    middle: a line through the name is one run all across; letters always leave gaps."""
    x0, y0, x1, y1 = rect
    k = max(1.0, (y1 - y0) / 18.0)
    xa, xb = int(x0 + 17 * k), int(min(x1 - 2 * k, x0 + 40 * k))  # after the icon (15 units), the name's first letters
    best = 0.0
    for y in range(int(y0 + (y1 - y0) * 0.3), int(y0 + (y1 - y0) * 0.7) + 1):
        back = pixel(img, x1 - 1, y0 + 2)
        run = longest = 0
        for x in range(xa, xb):
            run = run + 1 if diff(pixel(img, x, y), back) >= 25 else 0
            longest = max(longest, run)
        best = max(best, longest / float(max(1, xb - xa)))
    return best


def strike_fades(tag, img, nodes, out):
    """3b. where a bypassed name fades out, its strike fades with it (the same ramp over the same span)."""
    spans, fade = {}, {}
    for m in re.finditer(r"^  row track (\d+) slot (\d+) x ([-\d.]+)\.\.([-\d.]+) y ([-\d.]+) name (.*)$", out, re.M):
        spans[(int(m.group(1)), int(m.group(2)))] = (float(m.group(3)), float(m.group(4)), float(m.group(5)), m.group(6))
    for m in re.finditer(r"^  rowfade track (\d+) slot (\d+) faded (\d) bypassed (\d)$", out, re.M):
        fade[(int(m.group(1)), int(m.group(2)))] = (m.group(3) == "1", m.group(4) == "1")
    rows = [key for key, (f, b) in fade.items() if f and b and key in spans]
    ok(len(rows) >= 1, "%s: a bypassed name that fades out at its end (the mixer dump lists %d)" % (tag, len(rows)))
    k = nodes[0]["k"] if nodes else 1.0
    for key in rows[:2]:
        a, b, y, name = spans[key]
        fw = min(20.0, (b - a) * 0.5)  # namefit::kFadeW, or half the name when it is short
        rowh = 18.0
        back = pixel(img, (a + 2) * k, (y + 2) * k)  # the row's well above the text
        # The strike's pixel row: the longest unbroken ink run before the fade, and of equal ones the strongest (at 150%
        # the line is one full row and a soft edge row, above or below it by where the strip's row falls).
        best_y, best = None, (-1, 0)
        for py in range(int((y + rowh * 0.3) * k), int((y + rowh * 0.75) * k) + 1):
            run_, longest, ink = 0, 0, 0
            for px in range(int(a * k), int((b - fw) * k)):
                d = diff(pixel(img, px, py), back)
                run_ = run_ + 1 if d >= 25 else 0
                longest, ink = max(longest, run_), ink + d
            if (longest, ink) > best:
                best, best_y = (longest, ink), py
        start = diff(pixel(img, (b - fw + 1.0) * k, best_y), back)
        end = diff(pixel(img, (b - 1.5) * k, best_y), back)
        ok(start >= 25 and end <= start * 0.5,
           "%s: the strike through %s fades with the name (%d at the fade's start, %d at its end)" % (tag, name, start, end))


def bypass(tag, img, nodes):
    """3. a line through a bypassed effect's name; none through an active one's."""
    rows = [n for n in nodes if n["id"].startswith("mixer/strips/") and n["id"].endswith("/effect") and n["name"] not in ("", "xs")]
    off = [n for n in rows if n["value"] == "bypassed"]
    on = [n for n in rows if n["value"] != "bypassed"]
    ok(len(off) >= 1 and len(on) >= 1, "%s: bypassed and active effects in the strips to compare (%d, %d)" % (tag, len(off), len(on)))
    for group, struck in ((off, True), (on, False)):
        for n in group[:3]:
            share = strike_rows(img, n["rect"])
            if struck:
                ok(share >= 0.9, "%s: the bypassed %s has a line through its name (%.2f of the span)" % (tag, n["name"], share))
            else:
                ok(share < 0.9, "%s: the active %s has none (%.2f of the span)" % (tag, n["name"], share))


def lamps(tag, img, nodes):
    """1. select lamps: filled when selected, hollow when not."""
    rows = [n for n in nodes if n["id"].startswith("channelRack/row[") and n["id"].endswith("/select")]
    ok(len(rows) >= 2 and all(n["role"] == "toggle" for n in rows),
       "%s: the rack's select lamps are toggles in the tree (%d)" % (tag, len(rows)))
    on = [n for n in rows if "pressed" in n["states"]]
    off = [n for n in rows if "pressed" not in n["states"]]
    ok(len(on) >= 1 and len(off) >= 1, "%s: a selected and an unselected channel to compare (%d, %d)" % (tag, len(on), len(off)))
    for group, filled in ((on, True), (off, False)):
        for n in group[:3]:
            x0, y0, x1, y1 = n["rect"]
            cx, cy = (x0 + x1) / 2.0, (y0 + y1) / 2.0
            mid = pixel(img, cx, cy)
            back = pixel(img, x0 + 1.5, cy)  # inside the item, beside the lamp: the row behind it
            d = diff(mid, back)
            if filled:
                ok(d >= 40, "%s: %s's lamp is filled (its middle %s against the row %s: %d)" % (tag, n["name"], mid, back, d))
            else:
                ok(d <= 12, "%s: %s's lamp is hollow (its middle %s against the row %s: %d)" % (tag, n["name"], mid, back, d))


def icon_rows(tag, img, nodes):
    """3c. a strip too narrow for effect names shows icons only: a bypassed one has a line across its icon (a neutral
    ink over the coloured tile, corner to corner), an active one has none."""
    rows = [n for n in nodes if n["id"].startswith("mixer/strips/strip[#mixer:3]/slots/") and n["id"].endswith("/effect") and n["name"] != "Add an effect"]
    off = [n for n in rows if n["value"] == "bypassed"]
    on = [n for n in rows if n["value"] == ""]
    ok(len(off) >= 1 and len(on) >= 1, "%s: icon rows bypassed and on, to compare (%d, %d)" % (tag, len(off), len(on)))
    for n in off + on:
        x0, y0, x1, y1 = n["rect"]
        k = n["k"]
        cx, cy = x0 + 9 * k, (y0 + y1) / 2.0  # the icon's middle: 3 units of well, then half of 12
        back = pixel(img, x1 - 2, cy)
        hit = 0
        for step in range(-3, 4):
            best = False
            for off_px in (-1, 0, 1):  # the line's pixel, whichever way it was rounded
                c = pixel(img, cx + step * k + off_px, cy - step * k)
                best = best or (max(c) - min(c) <= 40 and diff(c, back) >= 60)
            hit += best
        if n in off:
            ok(hit >= 6, "%s: bypassed %s has a line across its icon (%d of 7 points)" % (tag, n["name"], hit))
        else:
            ok(hit <= 4, "%s: active %s has none (%d of 7 points)" % (tag, n["name"], hit))


def scope_numbers(tag, img, nodes):
    """2d. Track scopes: every number under a meter has its ink's middle under the meter's middle (0.5 screen pixel), and
    the meters stand evenly spaced."""
    meters = sorted((n for n in nodes if n["role"] == "progress" and n["id"].startswith("Track scopes/")), key=lambda n: n["rect"][0])
    ok(len(meters) == 17, "%s: Track scopes shows the master and 16 tracks (%d)" % (tag, len(meters)))
    gaps = sorted(set(round(b["rect"][0] - a["rect"][0]) for a, b in zip(meters, meters[1:])))
    ok(len(gaps) == 1, "%s: Track scopes: the meters are evenly spaced (%s px apart)" % (tag, gaps))
    tops = sorted(set(round(n["rect"][1]) for n in meters))
    ok(len(tops) == 1, "%s: Track scopes: the meters stand on one line, tops at %s" % (tag, tops))
    for i, n in enumerate(meters):
        x0, _, x1, y1 = n["rect"]
        k = n["k"]
        mid = (x0 + x1) / 2.0
        xs, ys = range(int(mid - 9 * k), int(mid + 9 * k)), range(int(y1 + 2 * k), int(y1 + 20 * k))
        back = pixel(img, xs[0], ys[-1])
        ink = [max(diff(pixel(img, x, y), back) for y in ys) for x in xs]
        top = max(ink)
        on = [x for x, v in zip(xs, ink) if v >= 0.5 * top]
        off = (on[0] + on[-1] + 1) / 2.0 - mid if top >= 40 else 99
        ok(abs(off) <= 0.5, "%s: Track scopes: %s stands under its meter's middle (%+.1f px)" % (tag, i or "M", off))


def chain_row(tag, img, nodes):
    """3d. Master chain: the five effects' power signs (green, all on) stand on one line; each stood 1 px lower than the
    one before it."""
    win = [n for n in nodes if n["id"] == "Master chain"]
    ok(len(win) == 1, "%s: the Master chain window is open (%d)" % (tag, len(win)))
    if not win:
        return
    (x0, _, x1, y1), k = win[0]["rect"], win[0]["k"]
    step, tops = (x1 - x0 - 12 * k) / 5.0, []
    for i in range(5):
        left = int(x0 + 8 * k + i * step)
        green = [y for y in range(int(y1 - 60 * k), int(y1 - 10 * k))
                 if any(p[1] > p[0] + 40 and p[1] > p[2] + 40 for p in (pixel(img, x, y) for x in range(left, int(left + 26 * k))))]
        tops.append((green[0], green[-1]) if green else None)
    ok(None not in tops and len(set(tops)) == 1, "%s: Master chain: the effects stand on one line (%s)" % (tag, tops))


def meter_names(tag, nodes):
    """2c. every meter in the mixer, a narrow strip's too, is named by its track; one with no name by its number."""
    names = [n["name"] for n in nodes if n["role"] == "progress" and n["id"].startswith("Mixer/") and n["name"] != "Input level"]
    ok("Level of Kick" in names and "Level of Clap" in names, "%s: narrow strips' meters name their tracks (%s)" % (tag, names))
    ok(len(names) >= 10 and all(len(n.strip()) > len("Level of ") for n in names), "%s: a track with no name is called by its number (%s)" % (tag, names))


def main():
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT)

    def turned_up(d):
        for m in d["mixer"]:
            m["volume"] = 4.0

    def effects(d):
        slots = d["mixer"][1]["slots"]
        slots[0] = {"plugin": {"type": "gl.eq", "params": []}, "enabled": False, "mix": 1}
        slots[1] = {"plugin": {"type": "gl.comp", "params": []}, "enabled": True, "mix": 1}

    loud, fx = song_with(turned_up), song_with(effects)
    for mode in ("dark", "light", "high-dark", "high-light"):
        for scale in (1, 2):
            tag = "%s_%dx" % (mode, scale)
            img, nodes, _ = run(tag, mode, scale)
            if img is None:
                continue
            lamps(tag, img, nodes)
            # 2. the clip mark (the song played with every mixer track at +12 dB: some strips clip, quiet ones do not)
            img, nodes, _ = run(tag + "_clip", mode, scale, song=loud, extra=("--play",), frames=120)
            if img is not None:
                clips(tag, img, nodes)
            # 3. a bypassed effect (Kick: Parametric EQ bypassed, Compressor on) in the Slots view
            img, nodes, out = run(tag + "_bypass", mode, scale, song=fx, script="5 atpath mixer/toolbar/slots\n6 down 0\n7 up 0\n20 mixer\n")
            if img is not None:
                bypass(tag, img, nodes)
                strike_fades(tag, img, nodes, out)
    # 2c / 3c. narrow strips and the Track scopes pane; effect rows with room for icons only
    def icons(d):
        for i, (t, on) in enumerate((("gl.eq", False), ("gl.comp", True), ("gl.reverb", False))):
            d["mixer"][1]["slots"][i] = {"plugin": {"type": t, "params": []}, "enabled": on, "mix": 1}

    def chained(d):  # the built-in mastering chain in the master's first slots
        for i, t in enumerate(("gl.eq", "gl.comp", "gl.stereo", "gl.limiter", "gl.meter")):
            d["mixer"][0]["slots"][i] = {"plugin": {"type": t, "params": []}, "enabled": True, "mix": 1}

    small, chain = song_with(icons), song_with(chained)
    for mode in ("dark", "light"):
        for scale in (1, 2):
            tag, size = "%s_%dx" % (mode, scale), "%dx%d" % (1440 * scale, 900 * scale)
            # a taller window: the Mixer's rows fill it whole, and the tracks with no name are on the second row
            tall = "%dx%d" % (1440 * scale, 1300 * scale)
            img, nodes, _ = run(tag + "_scopes", mode, scale, song=loud, extra=("--play",), frames=120, size=tall,
                                script="8 layout open Track scopes\n8 mixhide narrow 1 2\n", values={"ui.layoutChosen": True, "ui.layoutDev": True})
            if img is not None:
                clips(tag + ", Track scopes", img, nodes, "Track scopes/")
                scope_numbers(tag, img, nodes)
                meter_names(tag, nodes)
            # the usual window: one row, Kick and Clap narrow, and no meter of a strip that is not whole
            img, nodes, _ = run(tag + "_usual", mode, scale, song=loud, size=size, script="8 mixhide narrow 1 2\n",
                                values={"ui.layoutChosen": True, "ui.layoutDev": True})
            if img is not None:
                names = [n["name"] for n in nodes if n["role"] == "progress" and n["id"].startswith("Mixer/") and n["name"] != "Input level"]
                ok(sorted(names) == sorted("Level of " + t for t in ("Master", "Kick", "Clap", "Hat", "Open hat")),
                   "%s: at 1440x900 five whole strips have their meters (%s)" % (tag, names))
            img, nodes, _ = run(tag + "_icons", mode, scale, song=small, size=size, values={"ui.mixerLayout": 0},
                                script="5 atpath mixer/toolbar/slots\n6 down 0\n7 up 0\n")
            if img is not None:
                icon_rows(tag, img, nodes)
            img, nodes, _ = run(tag + "_chain", mode, scale, song=chain, size=size, script="8 layout open Master chain\n",
                                values={"ui.layoutChosen": True, "ui.layoutDev": True})
            if img is not None:
                chain_row(tag, img, nodes)
    # 2b. the other control styles (the runs above use the default one): each draws its own meter, so each is looked at
    for style in ("classic", "graphite", "hairline", "lumen"):
        img, nodes, _ = run("dark_1x_clip_" + style, "dark", 1, song=loud, extra=("--play",), frames=120, style=style)
        if img is not None:
            clips("dark_1x, " + style, img, nodes)
    if failures:
        print("FAILED: %d" % len(failures))
        sys.exit(1)
    print("all ok")


if __name__ == "__main__":
    main()
