#!/usr/bin/env python3
# Gridline - K-570: two faults of a floating window that only its pixels show, in Dark and Light at 100, 125, 150 and 200 %,
# on the Channel settings (Misc page) over the Playlist, Browser and Mixer:
#   (a) nothing behind the window shows through under its title bar: every pixel row around the seam has one colour
#       over the whole width (fail-first at 125, 150 and 200 %: up to 4 colours on one or two rows, what lies behind);
#   (e) a joined bar's inner shadow keeps to the bar's rounded shape at all four corners: the corner pixels outside the
#       curve have the colour of the ground beside the bar, and no pixel inside is darker than the darker of the two edges
#       that meet there (fail-first at every scale: a spike at every rounded field's lower corners).
# And K-578, on the Mixer with a held button: a lit, a held and a sunken face (Threaded, the inspector button, Route selected
# channels here, a send's level) leave the ground outside their curves alone at all four corners (fail-first: square stubs
# at the lower ones), and the latency's milliseconds stand on the word Latency's line with a space before the unit.
#   python3 k570_window_pixels_app.py <gridline-app> <demo song> <out dir>
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, DEMO, OUT = (os.path.abspath(a) for a in sys.argv[1:4])
SCRIPT = """8 plugwin tab 1\n"""
HELD = """6 toasts clear\n14 atitem "Route selected channels here"\n16 down 0\n"""
ICON = (1416.0, 94.0)  # the Mixer's inspector button (no word of its own to find it by)


def ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    head, pos = [], 0
    while len(head) < 4:
        end = pos
        while data[end] not in b" \t\r\n":
            end += 1
        head.append(data[pos:end])
        pos = end + 1
    w, h = int(head[1]), int(head[2])
    return w, h, data[pos:]


def shot(case, mixer=None):
    dark, sc = case
    tag = "%s%s_%d" % (mixer[0] if mixer else "", "dark" if dark else "light", round(sc * 100))
    d = os.path.join(OUT, tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "script.txt"), "w") as f:
        f.write(mixer[1] if mixer else SCRIPT)
    env = dict(os.environ, HOME=os.path.join(d, "home"), GRIDLINE_CONFIG_HOME=d, GRIDLINE_HIDE_PLUGINS="all",
               GRIDLINE_NO_PLUGIN_SCAN="1", SDL_AUDIODRIVER="dummy")
    args = [APP, "--hidden", "--no-update-check", "--no-ui-sounds", "--plugin", "gl.synth", "--size", "%dx%d" % (round(1440 * sc), round(900 * sc)),
            "--ui-scale", str(sc), "--frames", "30", "--dev-input", os.path.join(d, "script.txt"),
            "--screenshot", os.path.join(d, "x.ppm"), "--align-audit", os.path.join(d, "a.tsv")]
    if not dark:
        args.append("--light")
    if mixer:
        args[args.index("--plugin"):args.index("--plugin") + 2] = [os.path.join(d, "song.gridline.json"), "--show", "mixer"]
        args[args.index("--size") + 1] = "%dx%d" % (round(1440 * sc), round(1040 * sc))
        shutil.copy(DEMO, os.path.join(d, "song.gridline.json"))
    # the first run lays the window out, the second draws it settled
    for _ in range(2):
        r = subprocess.run(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=300)
    return tag, sc, d, r


failures, passed = [], 0


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
        print("ok - " + msg)
    else:
        failures.append(msg)
        print("FAIL: " + msg)


def diff(a, b):
    return max(abs(int(x) - int(y)) for x, y in zip(a, b))


def check(tag, sc, d, r):
    ok(r.returncode == 0, "%s: the app ran (%d)" % (tag, r.returncode))
    if r.returncode != 0:
        return
    w, h, px = ppm(os.path.join(d, "x.ppm"))
    at = lambda x, y: px[(y * w + x) * 3:(y * w + x) * 3 + 3]
    texts = []
    with open(os.path.join(d, "a.tsv.texts.tsv"), encoding="utf-8") as f:
        for line in f.read().splitlines()[1:]:
            c = line.split("\t")
            texts.append(c)
    own = {}
    for c in texts:
        if c[0].endswith("###channelsettings"):
            own.setdefault(c[8], [float(v) for v in c[1:5]])
    missing = [n for n in ("Tercet", "Plugin", "Misc", "Poly", "Mono") if n not in own]
    ok(not missing, "%s: the Channel settings are open on Misc%s" % (tag, " (missing %s)" % ", ".join(missing) if missing else ""))
    if missing:
        return
    # (a) from under the title's icon and word to the first row of fields, over the window's width inside its rounded corners
    tx, ty, tw, th = own["Tercet"]
    x0, x1 = int((tx - 18) * sc), int((own["Misc"][0] + 50) * sc)
    bad = []
    for y in range(int((ty + th + 2) * sc), int((ty + th + 9) * sc)):
        row = {at(x, y) for x in range(x0, x1)}
        if len(row) != 1:
            bad.append("y %d: %d colours" % (y, len(row)))
    ok(not bad, "%s: nothing behind the window shows under its title bar%s" % (tag, " (" + ", ".join(bad) + ")" if bad else ""))
    # (e) the two corners at the end of the bar that starts (or ends) with this word
    lum = lambda x, y: sum(at(x, y)) / 3.0
    beside = {}  # word -> the ground found beside its bar
    for word, side in (("Poly", -1), ("Mono", 1), ("Plugin", -1), ("Misc", 1)):
        x, y, tw, th = own[word]
        mx, my = int((x + tw / 2) * sc), int((y + th / 2) * sc)
        # the field's own fill beside the word, then outwards to the ground: a row of one other colour, 6 device px long;
        # the bar ends where everything from there on is the ground (its faint light edge below included)
        fill = at(int((x - 3) * sc) if side < 0 else int((x + tw + 3) * sc), my)
        line = [at(mx + side * i, my) for i in range(int(80 * sc))]
        i0 = int((tw / 2 + 3) * sc)
        g = next((line[i] for i in range(i0, len(line) - 6) if diff(line[i], fill) > 14 and all(diff(line[i], line[i + k]) <= 1 for k in range(1, 7))), None)
        # (Porta stands one gap right of Poly | Mono: a run from Mono outwards meets that button's face, not the ground. Both
        # words stand in one bar on one card, so its ground is the one read left of Poly.)
        g = beside.setdefault(word, beside.get("Poly") if word == "Mono" else g)
        # (from past the word, over the field's own edge: Light's white field is only 12 from the card, so it would pass for ground)
        def near(f, frm, n, m):
            edge = next((i for i in range(int(frm), int(n)) if diff(f(i), f(int(frm))) > 14), None)
            if g is None or edge is None:
                return None
            return next((i for i in range(edge, int(n)) if all(diff(f(i + k), g) <= 14 for k in range(m))), None)
        ex = near(lambda i: at(mx + side * i, my), i0, 80 * sc, 6)
        for down, where in ((1, "lower"), (-1, "upper")):
            name = "%s: the bar's %s %s corner (%s)" % (tag, where, "left" if side < 0 else "right", word)
            ey = near(lambda i: at(mx, my + down * i), (th / 2 + 1) * sc, 30 * sc, 3)  # (a divider runs 4 px under the tabs)
            if ex is None or ey is None:
                ok(False, "%s: the ground beside it was found" % name)
                continue
            # outside: the outermost device pixels in the corner of the box around the bar lie outside its curve
            cx, cy = mx + side * ex, my + down * ey
            worst = max(diff(at(cx - side * i, cy - down * j), g) for i, j in (((1, 1), (1, 2), (2, 1)) if sc >= 2 else ((1, 1),)))
            ok(worst <= 14, "%s: the ground outside its curve is plain (off by %d)" % (name, worst))
            # inside: nothing is darker than the darker of the two edges that meet there, each read past the corner
            n = int(9 * sc)
            level = min(min(lum(cx - side * int(11 * sc), cy - down * k) for k in range(1, n)), min(lum(cx - side * k, my) for k in range(1, n)))
            dark = min(lum(cx - side * a, cy - down * b) for a in range(1, n) for b in range(1, n))
            ok(dark >= level - 5, "%s: no dark dot inside it (%d, its edges %d)" % (name, dark, level))


def check_mixer(tag, sc, d, r):
    ok(r.returncode == 0, "%s: the app ran (%d)" % (tag, r.returncode))
    if r.returncode != 0:
        return
    w, h, px = ppm(os.path.join(d, "x.ppm"))
    at = lambda x, y: px[(y * w + x) * 3:(y * w + x) * 3 + 3]
    own, bar = {}, {}
    with open(os.path.join(d, "a.tsv.texts.tsv"), encoding="utf-8") as f:
        for line in f.read().splitlines()[1:]:
            c = line.split("\t")
            if float(c[2]) < 45 and c[8] in ("SONG", "174.000", "001:01:000"):  # the top bar's
                bar.setdefault(c[8], [float(v) for v in c[1:5]])
            if c[0].startswith("Mixer###"):
                own.setdefault(c[8], []).append([float(v) for v in c[1:5]])
    missing = [n for n in ("Trim", "Threaded", "Routeselectedchannelshere", "1.00", "Latency", "0.0ms") if n not in own]
    missing += [n for n in ("SONG", "174.000", "001:01:000") if n not in bar]
    ok(not missing, "%s: the inspector is shown%s" % (tag, " (missing %s)" % ", ".join(missing) if missing else ""))
    if missing:
        return
    mid = lambda t: (t[0] + t[2] / 2, t[1] + t[3] / 2)
    trim = own["Trim"][0]
    ground = at(int((trim[0] - 6) * sc), int(mid(trim)[1] * sc))
    faces = [("lit (Threaded)", mid(own["Threaded"][0]), ground), ("lit (the inspector button)", ICON, at(int((ICON[0] - 24) * sc), int(ICON[1] * sc))),
             ("held (Route selected channels here)", mid(own["Routeselectedchannelshere"][0]), ground), ("sunken (a send's level)", mid(own["1.00"][0]), ground)]
    faces += [("in the top bar (%s)" % n, mid(t), None) for n, t in bar.items()]  # (their ground: read beside each)
    with open(os.path.join(d, "a.tsv.items.tsv"), encoding="utf-8") as f:
        items = [[float(v) for v in line.split("\t")[1:5]] for line in f.read().splitlines()[1:]]
    for name, (x, y), g in faces:
        boxes = [b for b in items if b[0] < x < b[0] + b[2] and b[1] < y < b[1] + b[3]]
        ok(bool(boxes), "%s: %s: its box is known" % (tag, name))
        if not boxes:
            continue
        b = min(boxes, key=lambda b: b[2] * b[3])
        if "SONG" in name:  # (the lit cell is drawn 1 px wider than its click area at each side)
            b = [b[0] - 1, b[1], b[2] + 2, b[3]]
        x0, y0, x1, y1 = (int(round(v * sc)) for v in (b[0], b[1], b[0] + b[2], b[1] + b[3]))
        for where, cx, cy, dx, dy in (("upper left", x0, y0, 1, 1), ("upper right", x1 - 1, y0, -1, 1), ("lower left", x0, y1 - 1, 1, -1),
                                      ("lower right", x1 - 1, y1 - 1, -1, -1)):
            # (without a ground of its own: read in the same row, as the well around it has a shaded top)
            beside = lambda yy: g or at(cx - dx * int(2 * sc + 1), yy)
            off = max(diff(at(cx + dx * i, cy + dy * j), beside(cy + dy * j)) for i, j in (((0, 0), (0, 1), (1, 0)) if sc >= 2 else ((0, 0),)))
            ok(off <= 14, "%s: %s, %s corner: the ground outside its curve is plain (off by %d)" % (tag, name, where, off))
    # the readout's letters end on the row where the word's end (Latency's y hangs below: read under its first letter)
    def foot(t, x0, x1):
        rows = range(int((t[1] - 3) * sc), int((t[1] + t[3] + 5) * sc))
        inked = [y for y in rows if any(diff(at(x, y), ground) > 40 for x in range(int(x0 * sc), int(x1 * sc)))]
        return max(inked) if inked else None
    lat = own["Latency"][0]
    ms = own["0.0ms"][0]
    a, b = foot(lat, lat[0], lat[0] + 5), foot(ms, ms[0], ms[0] + ms[2])
    ok(a is not None and b is not None and abs(a - b) <= 1, "%s: the latency's readout stands on the word's line (rows %s and %s)" % (tag, b, a))


with ThreadPoolExecutor(2) as ex:
    for res in ex.map(shot, [(d, s) for s in (2, 1.5, 1.25, 1) for d in (True, False)]):
        check(*res)
    cases = [(d, s) for s in (2, 1) for d in (True, False)]
    for res in ex.map(lambda c: shot(c, ("mixer_", HELD)), cases):
        check_mixer(*res)
print("%d checks passed, %d failed" % (passed, len(failures)))
sys.exit(1 if failures else 0)
