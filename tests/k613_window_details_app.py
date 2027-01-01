#!/usr/bin/env python3
"""Gridline - details of the b18 windows, measured as drawn (every one failed first):
  Remote control settings: each footer button holds its whole word with room beside it, in every language (German's
      "Zurücksetzen" was cut at its button's edge); no curve crosses the words of the mapping graph, nor could one: with
      the straight curve and the inverted one no pixel in the box of VALUE or INPUT has the curve's colour (the straight one
      ran through INPUT, the inverted one through VALUE);
  Track Receipt, Studio and Tracker: "Heard in the mix" stands on the line of the button beside it, as "Licence based on";
  Track Receipt in the Tracker: a button's face is square inside its square frame (each corner had a grey stub), and the
      file filter ends with "Tick none" above it and the list below;
  Track scopes: the meters are evenly far apart (from 21 on the columns grew with the number), 26 of them in 500 px, and no
      number touches the next, in a song of 127 tracks too; no column is cut at the right edge at rest, in seven widths, nor at
      the left one when scrolled to the end;
  Plasma, the Arpeggiator and Phrases pages: the switch is named Playing on both, and its Off and On are as large as the
      words of the page's Beats switch (they were half as large).

    python3 k613_window_details_app.py <gridline-app> <gridline_track_receipt_fixture> <demo song> <layer song> <outdir>
"""
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, FIXTURE, DEMO, LAYER, OUT = (os.path.abspath(a) for a in sys.argv[1:6])
LANGS = ("en", "de", "es", "fr", "ja", "pt_BR")


def shot(name, args, script, lang="en", sc=1, settings=None, extra=None):
    d = os.path.join(OUT, name)
    shutil.rmtree(d, ignore_errors=True)
    for sub in ("home", "gridline"):
        os.makedirs(os.path.join(d, sub))
    args = list(args)
    if args[0] == "heard":
        subprocess.run([FIXTURE, os.path.join(d, "proj"), "heard"], check=True, stdout=subprocess.DEVNULL)
        args[0] = os.path.join(d, "proj", "heard.json")
    elif os.path.isfile(args[0]):
        shutil.copy(args[0], os.path.join(d, "song.gridline.json"))
        args[0] = os.path.join(d, "song.gridline.json")
    if settings:
        with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
            f.write(settings)
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write(script)
    cmd = [APP, *args, "--hidden", "--no-update-check", "--no-ui-sounds", "--size", "%dx%d" % (round(1440 * sc), round(900 * sc)), "--ui-scale",
           str(sc), "--frames", "60", "--fixed-dt", "16", "--dev-input", os.path.join(d, "in.txt"), "--screenshot", os.path.join(d, "x.ppm"),
           "--align-audit", os.path.join(d, "a.tsv"), "--lang", lang]
    env = dict(os.environ, HOME=os.path.join(d, "home"), GRIDLINE_CONFIG_HOME=d, GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_PLUGIN_SCAN="1",
               GRIDLINE_NO_NETWORK="1", SDL_AUDIODRIVER="dummy", GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"), **(extra or {}))
    env.pop("GRIDLINE_PLUGIN_WINDOW_SIZE", None)
    r = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    return name, sc, d, r.returncode


failures, passed = 0, 0


def ok(cond, msg):
    global failures, passed
    passed, failures = passed + (1 if cond else 0), failures + (0 if cond else 1)
    print(("ok - " if cond else "FAIL: ") + msg)


def rows(d, kind, window):
    with open(os.path.join(d, "a.tsv.%s.tsv" % kind), encoding="utf-8") as f:
        got = [line.split("\t") for line in f.read().splitlines()[1:]]
    return [(c[8] if len(c) > 8 else "", [float(v) for v in c[1:5]]) for c in got if window in c[0]]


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
    return int(head[1]), data[pos:]


def holder(items, box):
    x, y = box[0] + box[2] / 2, box[1] + box[3] / 2
    got = [b for b in items if b[0] <= x <= b[0] + b[2] and b[1] <= y <= b[1] + b[3]]
    return min(got, key=lambda b: b[2] * b[3]) if got else None


def footer(name, sc, d, rc):
    ok(rc == 0, "%s: the app ran (%d)" % (name, rc))
    if rc:
        return
    texts, items = rows(d, "texts", "Remote control settings"), [b for _, b in rows(d, "items", "Remote control settings")]
    low = max(b[1] for _, b in texts)
    foot = [(t, b) for t, b in texts if b[1] > low - 6]
    ok(len(foot) == 3, "%s: the footer has three buttons (%s)" % (name, " ".join(t for t, _ in foot)))
    for t, b in foot:
        h = holder(items, b)
        room = min(b[0] - h[0], h[0] + h[2] - b[0] - b[2]) if h else -1
        ok(room >= 4, "%s: the button holds the whole of %s with room beside it (%.1f px)" % (name, t, room))


def graph(name, sc, d, rc):
    ok(rc == 0, "%s: the app ran (%d)" % (name, rc))
    if rc:
        return
    w, px = ppm(os.path.join(d, "x.ppm"))
    words = dict((t, b) for t, b in rows(d, "texts", "Remote control settings") if t in ("VALUE", "INPUT"))
    # the curve is drawn in the accent: far more red than blue, in Dark and in Light
    warm = lambda x, y: px[(y * w + x) * 3] - px[(y * w + x) * 3 + 2] > 60
    for t in ("VALUE", "INPUT"):
        if t not in words:
            ok(False, "%s: %s is shown" % (name, t))
            continue
        x, y, tw, th = (v * sc for v in words[t])
        n = sum(1 for yy in range(int(y), int(y + th) + 1) for xx in range(int(x), int(x + tw) + 1) if warm(xx, yy))
        ok(n == 0, "%s: no curve over %s (%d px)" % (name, t, n))
    x, y, tw, th = (v * sc for v in words.get("VALUE", (0, 0, 0, 0)))
    n = sum(1 for yy in range(int(y), int(y + 132 * sc)) for xx in range(int(x), int(x + 120 * sc)) if warm(xx, yy))
    ok(n > 100, "%s: the curve is drawn (%d px)" % (name, n))


def receipt(name, sc, d, rc):
    ok(rc == 0, "%s: the app ran (%d)" % (name, rc))
    if rc:
        return
    texts = rows(d, "texts", "Track Receipt")
    for a, b in (("Heardinthemix", "Measurewhatisheard"), ("Licencebasedon", "whatisread")):
        p, q = next((v for t, v in texts if t == a), None), next((v for t, v in texts if t == b), None)
        ok(p is not None and q is not None and abs(p[1] + p[3] / 2 - q[1] - q[3] / 2) <= 0.26,
           "%s: %s is on the line of %s (%s)" % (name, a, b, "%.1f and %.1f" % (p[1], q[1]) if p and q else "not shown"))


    if "tracker" in name:
        w, px = ppm(os.path.join(d, "x.ppm"))
        q = next((v for t, v in texts if t == "Measurewhatisheard"), None)
        b = holder([v for _, v in rows(d, "items", "Track Receipt")], q) if q else None
        ok(b is not None, "%s: the button is shown" % name)
        if b:
            at = lambda x, y: px[(y * w + x) * 3:(y * w + x) * 3 + 3]
            x, y = round((b[0] + 1) * sc), round((b[1] + 1) * sc) + round(sc) - 1  # the face's first pixel inside its frame
            worst = max(abs(p - r) for p, r in zip(at(x + round(sc) - 1, y), at(x + round(12 * sc), y)))
            ok(worst <= 16, "%s: the face fills its frame's corner (%d levels off its edge)" % (name, worst))


def pick(name, sc, d, rc):
    ok(rc == 0, "%s: the app ran (%d)" % (name, rc))
    if rc:
        return
    texts, items = rows(d, "texts", "Track Receipt"), [v for _, v in rows(d, "items", "Track Receipt")]
    none, last = next((v for t, v in texts if t == "Ticknone"), None), next((v for t, v in texts if t.startswith("Missing(")), None)
    a, b = holder(items, none) if none else None, holder(items, last) if last else None
    # (the filter's last face stands 2 px or less inside its strip)
    off = a[0] + a[2] - b[0] - b[2] if a and b else 99
    ok(-0.01 <= off <= 2.01, "%s: the filter ends with Tick none (its last face %.1f px before it)" % (name, off))


def numbers(name, sc, d, rc):
    ok(rc == 0, "%s: the app ran (%d)" % (name, rc))
    if rc:
        return
    # between two meters the row of numbers has a free gap (the audit joins neighbouring numbers to one text, so by pixels)
    w, px = ppm(os.path.join(d, "x.ppm"))
    texts = rows(d, "texts", "scopes")
    title = next(v for t, v in texts if t == "Trackscopes")
    words = [(t, v) for t, v in texts if v[1] > title[1] + 100 and t.lstrip("M").isdigit()]
    ok(bool(words), "%s: the numbers are shown" % name)
    if not words:
        return
    y0, y1 = int(min(v[1] for _, v in words) * sc), int(max(v[1] + v[3] for _, v in words) * sc)
    left, right = int((title[0] - 6) * sc), int((title[0] + 497) * sc)
    at = lambda x, y: px[(y * w + x) * 3:(y * w + x) * 3 + 3]
    ground = at(left, y0)
    far = lambda x, y: max(abs(p - q) for p, q in zip(at(x, y), ground)) > 24
    ink = [any(far(x, y) for y in range(y0, y1)) for x in range(left, right)]
    meters, since = [], 99
    for x in range(left, right):
        if max(abs(p - q) for p, q in zip(at(x, int((title[1] + 80) * sc)), ground)) > 6:
            if since >= 4 * sc:
                meters.append(x)
            since = 0
        else:
            since += 1
    free = []
    for p, q in zip(meters, meters[1:]):
        m, run, best = (p + 12 * sc + q) / 2 - left, 0, 0
        for x in range(int(m - 5 * sc), int(m + 5 * sc) + 1):
            run = 0 if ink[x] else run + 1
            best = max(best, run)
        free.append(best / sc)
    ok(len(meters) > 20 and min(free, default=0) >= 2.9, "%s: %d numbers, none touches the next (%.1f px between them at least)" % (name, len(meters), min(free, default=0)))
    if "many" in name:
        # scrolled to the end: the first number stands whole in the view, which starts 8 px after the window's left border
        view = min((b[0] + 12 for _, b in rows(d, "items", "scopes") if b[2] == 8 and b[3] > 100), default=1e9)
        first = min(v[0] for _, v in words)
        ok(first >= view - 0.01, "%s: the first number begins in the view (%.1f of %.1f)" % (name, first, view))
        ok(any(len(t) % 3 == 0 and any(t[i:i + 3] == "120" for i in range(0, len(t), 3)) for t, _ in words), "%s: tracks from 100 on are shown" % name)
    else:
        n = sum(1 for x in meters if x + 12 * sc <= meters[0] + 500 * sc)
        ok(n >= 26, "%s: %d tracks in 500 px" % (name, n))


def whole(name, sc, d, rc):
    ok(rc == 0, "%s: the app ran (%d)" % (name, rc))
    if rc:
        return
    with open(os.path.join(d, "a.tsv.texts.tsv"), encoding="utf-8") as f:
        got = [line.split("\t") for line in f.read().splitlines()[1:]]
    line = [c for c in got if "scopes" in c[0] and c[8].lstrip("M").isdigit()]
    # the window's right border: a grab strip 8 px wide, its middle on the edge; the view ends 8 px before it
    edge = max((b[0] + 4 for _, b in rows(d, "items", "scopes") if b[2] == 8 and b[3] > 100), default=0)
    end = max((float(c[1]) + float(c[3]) for c in line), default=1e9)
    want = 520 + int(name.split("_")[1])
    left = min((b[0] + 4 for _, b in rows(d, "items", "scopes") if b[2] == 8 and b[3] > 100), default=0)
    ok(abs(edge - left - want) <= 3, "%s: the window is %.0f px wide" % (name, edge - left))
    ok(bool(line) and end <= edge - 8 + 0.01, "%s: the last number ends in the view (%.1f of %.1f)" % (name, end, edge - 8))


def scopes(name, sc, d, rc):
    ok(rc == 0, "%s: the app ran (%d)" % (name, rc))
    if rc:
        return
    # the meters along one row of pixels: what is not the window's ground, a new one after 4 px of ground
    w, px = ppm(os.path.join(d, "x.ppm"))
    title = next(v for t, v in rows(d, "texts", "scopes") if t == "Trackscopes")
    x0, y = int((title[0] - 6) * sc), int((title[1] + 80) * sc)
    row = [px[(y * w + x) * 3:(y * w + x) * 3 + 3] for x in range(x0, x0 + int(500 * sc))]
    ground, starts, since = row[0], [], 99
    for i, c in enumerate(row):
        if max(abs(p - q) for p, q in zip(c, ground)) > 6:
            if since >= 4 * sc:
                starts.append(i)
            since = 0
        else:
            since += 1
    gaps = [(q - p) / sc for p, q in zip(starts, starts[1:])]
    ok(len(gaps) > 20 and max(gaps) - min(gaps) <= 1.01 / sc,
       "%s: %d meters evenly far apart (%.2f to %.2f px)" % (name, len(gaps) + 1, min(gaps, default=0), max(gaps, default=0)))


def plasma(name, sc, d, rc):
    ok(rc == 0, "%s: the app ran (%d)" % (name, rc))
    if rc:
        return
    texts = rows(d, "texts", "channelsettings")
    beats = next((b for t, b in texts if t == "Beats"), None)
    head = [b for t, b in texts if t == "Playing" and any(u == "Off" and abs(o[1] + o[3] / 2 - b[1] - b[3] / 2) < 6 and 0 < o[0] - b[0] < 90 for u, o in texts)]
    ok(beats is not None and len(head) == 1, "%s: one switch named Playing" % name)
    if beats is None or len(head) != 1:
        return
    for word in ("Off", "On"):
        o = next((o for u, o in texts if u == word and abs(o[1] + o[3] / 2 - head[0][1] - head[0][3] / 2) < 6 and 0 < o[0] - head[0][0] < 130), None)
        # (on the Phrases page Beats is a tick box's word, a step larger: the words are then at least 10 px)
        ok(o is not None and o[3] >= min(beats[3], 11.0) - 0.5, "%s: %s is as large as Beats (%.1f, %.1f px)" % (name, word, o[3] if o else 0, beats[3]))


REMOTE = "10 linkctl open channel 0\n16 move 700 700\n18 wheel -9\n"
ARP = "10 move 835 136\n14 down 0\n15 up 0\n24 move 881 397\n28 down 0\n29 up 0\n40 move 20 880\n"
RESULTS = {"GRIDLINE_TRACK_RECEIPT_DEMO": "results"}
SET = '{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "%s"}}'
cases = [(footer, "remote_" + l, [LAYER], REMOTE + "50 move 20 880\n", l) for l in LANGS]
cases += [(graph, "curve_straight%s" % n, [LAYER, *a], REMOTE + "50 move 20 880\n", "en", s) for n, a, s in (("", [], 1), ("_light", ["--light"], 1), ("_2x", [], 2))]
cases += [(graph, "curve_inverted%s" % n, [LAYER, *a], REMOTE + "30 move 598 611\n34 down 0\n35 up 0\n50 move 20 880\n", "en", s)
          for n, a, s in (("", [], 1), ("_light", ["--light"], 1), ("_2x", [], 2))]
cases += [(receipt, "receipt_%s_%d" % (l, round(s * 100)), ["heard"], "", "en", s, SET % l, RESULTS) for l in ("studio", "tracker") for s in (1, 2)]
cases += [(scopes, "scopes_%d" % round(s * 100), [DEMO], "5 toasts clear\n10 layout open Track scopes\n12 parts Track scopes resize 900 260\n", "en", s)
          for s in (1, 1.25, 1.5, 2)]
cases += [(numbers, "numbers_%d" % round(s * 100), [DEMO], "5 toasts clear\n10 layout open Track scopes\n12 parts Track scopes resize 900 260\n", "en", s) for s in (1, 1.25, 2)]
cases += [(numbers, "numbers_many", [DEMO], "5 layout big 1\n8 toasts clear\n10 layout open Track scopes\n12 parts Track scopes resize 900 260\n20 move 488 363\n24 scroll -100 0\n", "en")]
cases += [(whole, "whole_%d_%d" % (dx, round(s * 100)), [DEMO],
           "5 toasts clear\n10 layout open Track scopes\n16 move 936 460\n20 down 0\n24 move %d 460\n28 up 0\n32 move 20 880\n" % (936 + dx), "en", s)
          for dx, s in ((0, 1), (0, 1.1), (0, 1.25), (0, 1.5), (0, 1.75), (0, 2), (-20, 1), (-50, 1.25), (-87, 1), (-87, 2), (-133, 1.5), (31, 1), (77, 2))]
cases += [(pick, "pick_%s_%d" % (l, round(s * 100)), ["heard"], "", "en", s, SET % l, {"GRIDLINE_TRACK_RECEIPT_DEMO": "picker"}) for l in ("studio", "tracker") for s in (1, 1.25, 2)]
cases += [(plasma, "arpeggiator", ["--plugin", "gl.plasma"], ARP, "en"), (plasma, "phrases", ["--plugin", "gl.plasma"], ARP.replace("move 881", "move 1251"), "en")]
with ThreadPoolExecutor(2) as ex:
    for case, res in zip(cases, ex.map(lambda c: shot(*c[1:]), cases)):
        case[0](*res)
print("%d checks passed, %d failed" % (passed, failures))
sys.exit(1 if failures else 0)
