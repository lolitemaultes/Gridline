#!/usr/bin/env python3
# Gridline - K-629: the mixer at every width in the real app (hidden, isolated config folder and HOME, SDL's dummy
# audio driver, offscreen frames only). The line between the arrangement and the mixer is pulled through real mouse
# events, out and back, the button held all the way. At every stop:
#   * the full strips of the inserts are equally wide; the strips of a row do not overlap;
#   * at scroll 0 no strip is cut by the inspector or the pane's edge, and little room is left beside the last one;
#   * the toolbar's last button (the inspector's) ends inside the mixer;
#   * on the way back every strip and pane stands where it stood on the way out.
# Then: strips scrolled to the middle keep the same first strip while the edge moves.
#   python3 k629_mixer_resize_app.py <gridline-app> <song> <out dir> [first case only: a name]
import json
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, SONG, OUT = sys.argv[1:4]
ONLY = sys.argv[4] if len(sys.argv) > 4 else ""
W, H, START = 1920, 1080, 1471  # START: where the dock line stands on a first start
SETTLE = 6
failures = []
passed = 0


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
        print("ok - " + msg, flush=True)
    else:
        failures.append(msg)
        print("FAIL: " + msg, flush=True)
    return cond


def big_song(path, inserts):
    song = json.load(open(SONG))
    mixer, nid = song["mixer"], song["nextId"]
    while len(mixer) < inserts + 1:
        t = json.loads(json.dumps(mixer[1 + len(mixer) % 8]))
        t["id"], t["name"] = nid, "Track %d" % len(mixer)
        nid += 1
        mixer.append(t)
    song["mixer"], song["nextId"] = mixer[:inserts + 1] if inserts < len(mixer) else mixer, nid
    json.dump(song, open(path, "w"))


def run(tag, widths, inserts, view="", settings=None, scroll=False, extra=(), script_lines=None):
    d = os.path.join(OUT, tag)
    shutil.rmtree(d, ignore_errors=True)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    values = {"ui.layoutChosen": True, "ui.layout": "studio", "ui.smoothScroll": False}
    values.update(settings or {})
    json.dump({"format": "gridline-settings", "values": values}, open(os.path.join(cfg, "gridline", "settings.json"), "w"))
    song = os.path.join(d, "song.gridline.json")
    big_song(song, inserts)
    f, lines, stops = 10, ["5 toasts clear"], {}
    x = START

    # One pull with the button held all the way: every stop is read while the edge is still being pulled.
    lines.extend(["%d sdlmove %d 540" % (f, START), "%d sdldown 0" % (f + 2)])
    f += 4

    def pull(to):
        nonlocal f, x
        lines.extend(["%d sdlmove %d 540" % (f, (x + to) // 2), "%d sdlmove %d 540" % (f + 1, to)])
        f += 2 + SETTLE
        x = to
    if scroll:  # the strips scrolled to the middle first, then the pull
        pull(W - widths[0])
        lines.extend(["%d sdlup 0" % f, "%d sdlmove %d 145" % (f + 2, x + 300)] + ["%d wheel -4" % (f + 4 + 2 * k) for k in range(4)])
        lines.extend(["%d sdlmove %d 540" % (f + 30, x), "%d sdldown 0" % (f + 32)])
        f += 34
    for way in (0, 1):
        for w in (widths if way == 0 else widths[::-1]):
            pull(W - w)
            lines.append("%d mixer" % f)
            stops[f] = (way, w)
            f += 1
    lines.append("%d sdlup 0" % f)
    lines.append("%d quit discard" % (f + 2))
    if script_lines:
        lines = script_lines
    script = os.path.join(d, "input.txt")
    open(script, "w").write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg, HOME=os.path.join(cfg, "home"),
               GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    args = [APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "%dx%d" % (W, H), "--dev-input", script, "--frames", str(f + 40)]
    r = subprocess.run(args + (["--mixer-view", view] if view else []) + list(extra), env=env, capture_output=True, text=True, timeout=600, stdin=subprocess.DEVNULL)
    open(os.path.join(d, "run.log"), "w").write(r.stdout + "\n--\n" + r.stderr)
    ok(r.returncode == 0, tag + ": the app ends by itself (%d)" % r.returncode)
    if script_lines:
        return r.stdout, json.load(open(os.path.join(cfg, "gridline", "settings.json")))["values"]
    out, cur, order = {}, None, iter(sorted(stops))
    for line in r.stdout.splitlines():
        if "stripdrag active" in line:
            key = stops.get(next(order, None))
            cur = out.setdefault(key, {"strips": {}, "at": {}}) if key else None
        m = re.match(r"\s*srect (\d+) (-?\d+) (-?\d+) (-?\d+) (-?\d+)", line)
        if m and cur is not None:
            v = list(map(int, m.groups()))
            cur["strips"][v[0]] = v[1:]
        m = re.match(r"\s*mrect (\w+) (-?\d+) (-?\d+) (-?\d+) (-?\d+)", line)
        if m and cur is not None:
            cur["at"][m.group(1)] = tuple(map(int, m.groups()[1:]))
        m = re.match(r"\s*mtool(.*)", line)
        if m and cur is not None:
            cur["bar"] = set(m.group(1).split()) - {"dot"}
    ok(len(out) == 2 * len(widths), tag + ": every stop was read (%d of %d)" % (len(out), 2 * len(widths)))
    return out


def check(tag, widths, out, size_max):
    bad = {k: [] for k in ("equal", "overlap", "cut", "room", "toolbar", "back", "margin")}
    for (way, w), s in sorted(out.items()):
        ins = {i: r for i, r in s["strips"].items() if i > 0}
        sizes = {r[2] - r[0] for r in ins.values()}
        if len(sizes) != 1:
            bad["equal"].append((w, sorted(sizes)))
        rows = {}
        for r in s["strips"].values():
            rows.setdefault(r[1], []).append(r)
        for row in rows.values():
            row.sort()
            if any(b[0] < a[2] for a, b in zip(row, row[1:])):
                bad["overlap"].append(w)
        if not s["strips"] or "mixstrips" not in s["at"]:
            bad["equal"].append((w, "nothing read"))
            continue
        pane = s["at"]["mixstrips"][2]
        end = max(r[2] for r in s["strips"].values() if r[0] < pane)  # (a strip that starts under the edge is out of sight)
        if end > pane + 1:
            bad["cut"].append((w, end - pane))
        panel = s["at"].get("mixinspector")  # beside the strips: 8 px free before it, as at the strips' left
        if panel and panel[0] >= pane and max(r[2] for r in s["strips"].values() if r[2] <= pane + 1) > panel[0] - 8:
            bad["margin"].append((w, panel[0] - end))
        if sizes and max(sizes) < size_max and pane - end > 16:  # (16: the pane's margin and the scrollbar beside stacked rows)
            bad["room"].append((w, pane - end))
        if "mixinsp" not in s["at"] or s["at"]["mixinsp"][2] > W:
            bad["toolbar"].append((w, s["at"].get("mixinsp")))
        if way == 1 and (0, w) in out and out[(0, w)] != s:
            bad["back"].append(w)
    way0 = [(w, out[(0, w)].get("bar", set())) for w in sorted(widths) if (0, w) in out]
    gone = [(w1, w2, sorted(b1 - b2)) for (w1, b1), (w2, b2) in zip(way0, way0[1:]) if b1 - b2]
    ok(way0 and way0[-1][1] and not gone, "%s: a toolbar group once visible stays when the mixer gets wider %s" % (tag, gone[:6] or ""))
    n = len(widths)
    ok(not bad["equal"], "%s: the inserts are equally wide at %d widths %s" % (tag, n, bad["equal"][:6] or ""))
    ok(not bad["overlap"], "%s: no strips overlap %s" % (tag, bad["overlap"][:6] or ""))
    ok(not bad["cut"], "%s: no strip is cut at the right %s" % (tag, bad["cut"][:6] or ""))
    ok(not bad["margin"], "%s: 8 px between the last strip and the inspector %s" % (tag, bad["margin"][:6] or ""))
    ok(not bad["room"], "%s: no empty stripe at the right %s" % (tag, bad["room"][:6] or ""))
    ok(not bad["toolbar"], "%s: the toolbar ends inside the mixer %s" % (tag, bad["toolbar"][:6] or ""))
    ok(not bad["back"], "%s: pulled back, everything stands where it stood %s" % (tag, bad["back"][:6] or ""))


WIDTHS = [250, 340, 449, 519, 521, 580, 640, 670, 760, 870, 990, 1120, 1320, 1500]
CASES = [
    ("normal", WIDTHS, 60, "", {}, 84),
    ("compact", WIDTHS, 60, "", {"ui.mixerLayout": 0}, 64),
    ("wide", WIDTHS, 60, "", {"ui.mixerLayout": 2}, 124),
    ("rows", WIDTHS, 60, "rows2,ext,wave", {}, 84),
    ("german", WIDTHS, 60, "", {}, 84),
]
os.makedirs(OUT, exist_ok=True)
CASES = [c for c in CASES if not ONLY or c[0] == ONLY]
with ThreadPoolExecutor(2) as pool:  # two apps at a time
    outs = list(pool.map(lambda c: run(*c[:5], extra=("--lang", "de") if c[0] == "german" else ()), CASES))
for (tag, widths, _, _, _, most), out in zip(CASES, outs):
    if out:
        check(tag, widths, out, most)

if not ONLY or ONLY == "scrolled":
    widths = [1000, 900, 780, 1240, 1100]
    out = run("scrolled", widths, 60, scroll=True)
    firsts = []
    for (way, w), s in out.items():
        pane0 = s["at"].get("mixstrips", (0,))[0]
        seen = sorted((r[0], i) for i, r in s["strips"].items() if r[0] >= pane0)
        firsts.append(seen[0][1] if seen else -1)
    ok(firsts and firsts[0] > 3 and len(set(firsts)) == 1, "scrolled: the same first strip stays in view at every width %s" % firsts)

if not ONLY or ONLY == "line":  # stacked (the first start's narrow mixer): the inspector's upper edge drags, a double-click resets it
    text, saved = run("line", [], 20, script_lines=[
        "5 toasts clear", "20 sdlat mixsplit", "22 sdldown 0", "24 sdlmove 1692 640", "26 sdlmove 1692 560", "28 sdlup 0", "34 sdlat mixsplit", "50 quit discard"])
    ys = [int(y) for y in re.findall(r"sdlat frame \d+: mixsplit at \d+,(\d+)", text)]
    ok(len(ys) == 2 and ys[0] - ys[1] > 80, "line: under the strips the inspector's edge follows the drag %s" % ys)
    ok(saved.get("ui.mixerInspectorH", 0) > 300, "line: its height is kept (%s)" % saved.get("ui.mixerInspectorH"))
    text, saved = run("line2", [], 20, settings={"ui.mixerInspectorH": 500}, script_lines=[
        "5 toasts clear", "20 sdlat mixsplit", "22 sdldown 0", "23 sdlup 0", "24 sdldown 0", "25 sdlup 0", "34 sdlat mixsplit", "50 quit discard"])
    ys2 = [int(y) for y in re.findall(r"sdlat frame \d+: mixsplit at \d+,(\d+)", text)]
    ok(len(ys2) == 2 and ys2[1] == ys[0] and saved.get("ui.mixerInspectorH", 0) == 0, "line: a double-click goes back to the automatic height %s" % ys2)

if not ONLY or ONLY == "steps":  # sideways, wheel steps go from strip to strip; a free scroll comes to rest on one
    text, _ = run("steps", [], 60, script_lines=[
        "5 toasts clear", "10 sdlmove 1471 540", "12 sdldown 0", "13 sdlmove 1200 540", "14 sdlmove 920 540", "20 sdlup 0", "24 sdlmove 1200 145",
        "30 wheel -1", "60 mixer", "62 wheel -1", "64 wheel -1", "66 wheel -1", "100 mixer", "102 wheel 1", "130 mixer",
        "132 scroll -0.37 0", "134 mixer", "180 mixer", "190 quit discard"])
    seen = [(int(a), [int(x) for x in b.split()]) for a, b in re.findall(r"mscroll (-?\d+) stops([ 0-9]*)", text)]
    ok(len(seen) == 5, "steps: every place was read (%d)" % len(seen))
    if len(seen) == 5:
        idx = [min(range(len(st)), key=lambda k: abs(st[k] - at)) for at, st in seen]
        near = [abs(seen[k][1][idx[k]] - seen[k][0]) <= 1 for k in range(5)]
        ok(near[0] and near[1] and near[2] and idx[1] > idx[0] > 0 and idx[2] == idx[1] - 1, "steps: the wheel stops on whole strips %s" % [s[0] for s in seen])
        ok(not near[3] and near[4], "steps: a free scroll moves freely and comes to rest on a whole strip %s" % [s[0] for s in seen[3:]])

if not ONLY or ONLY == "menu":  # every toolbar group is in the toolbar or, with its state, in the mixer's menu
    groups = {"slots": ["slots"], "wave": ["wave"], "size": ["size0", "size1", "size2"], "meter": ["meter0", "meter1", "meter2"], "rows": ["rows"],
              "hold": ["hold"], "routing": ["routing"]}
    for width in (250, 449, 580, 670, 870, 1120):
        x = W - width
        text, _ = run("menu%d" % width, [], 20, view="arm1,wave,both", script_lines=[
            "5 toasts clear", "10 sdlmove 1471 800", "12 sdldown 0", "13 sdlmove %d 800" % ((1471 + x) // 2), "14 sdlmove %d 800" % x, "20 sdlup 0",
            "26 sdlat mixmenu", "28 sdldown 0", "29 sdlup 0", "36 sdlat mixmenu.view", "70 mixer", "74 quit discard"])
        shown = re.findall(r"mtool(.*)", text)
        menu = dict(re.findall(r"rect menu\.(\w+)=([01])", text))
        shown = shown[-1].split() if shown else []
        lost = [g for g in groups if g not in shown and any(m not in menu for m in groups[g])]
        ok(menu and not lost, "menu: at %d px every group is in the toolbar or the menu (toolbar: %s) %s" % (width, " ".join(shown), lost or ""))
        ok(menu.get("wave") == "1" and menu.get("meter2") == "1" and menu.get("meter0") == "0" and menu.get("size1") == "1" and menu.get("hold") == "1",
           "menu: at %d px the menu shows each state" % width)
        ok(("armed" in shown) != ("dot" in shown), "menu: at %d px an armed track is in the toolbar's text or marked on the menu's button" % width)

if not ONLY or ONLY == "odd":  # odd saved sizes of the inspector are automatic
    texts = [run("odd%d" % k, [], 20, settings={} if v is None else {"ui.mixerInspectorH": v}, script_lines=["20 mixer", "24 quit discard"])[0]
             for k, v in enumerate((None, -40, "tall", 0))]
    rects = [re.findall(r"mrect mixinspector (.*)", t) for t in texts]
    ok(rects[0] and all(r == rects[0] for r in rects), "odd: a missing, negative or worded height is the automatic one %s" % rects)

if not ONLY or ONLY == "bar":  # the toolbar every 10 px, with an armed track, in English and the longest languages
    ws = list(range(250, 1501, 10))
    with ThreadPoolExecutor(3) as pool:
        for lang, out in zip(("en", "de", "fr"), pool.map(lambda c: run("bar_" + c, ws, 40, view="arm1", extra=("--lang", c)), ("en", "de", "fr"))):
            check("bar " + lang, ws, out, 84)
            full = out[(0, 1500)].get("bar", set())  # (all of them: wider still, nothing can change)
            ok(full == {"size", "rows", "slots", "wave", "meter", "hold", "routing", "armed"}, "bar %s: at 1500 px every group shows %s" % (lang, sorted(full)))

print("%d ok, %d failed" % (passed, len(failures)))
sys.exit(1 if failures else 0)
