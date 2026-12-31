#!/usr/bin/env python3
# Gridline - K-626: a Mixer knob something moves, in the real app (hidden, isolated config folder and HOME, SDL's dummy
# audio driver, offscreen frames only), 100 / 125 / 150 / 200 %, Dark and Light, pan and width, at rest and pointed at:
#   * at least one whole device pixel stays clear between the symbol and the modulation arc (and its dot; only the arc's soft
#     edge may come corner to corner with the symbol), and the symbol
#     keeps every pixel it has without modulation;
#   * a knob with three links that has no room for a stack shows one arc when it is pointed at: the strongest link's, or
#     the one made last; a knob with room round it (a strip's send level) keeps one arc per link.
#   python3 k626_mod_arc_app.py <gridline-app> <song> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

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
os.makedirs(OUT)
with open(SONG) as f:
    song = json.load(f)
inserts = [m["id"] for m in song["mixer"][1:4]]
for m, v in zip(song["mixer"][1:4], (-1, 0, 1)):
    m["pan"] = m["stereoSep"] = v
PROJECT = os.path.join(OUT, "p.gridline.json")
with open(PROJECT, "w") as f:
    json.dump(song, f)


def run(tag, script, scale=1, light=False):
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    os.makedirs(os.path.join(d, "cfg", "home"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio"}}, f)
    with open(os.path.join(d, "input.txt"), "w") as f:
        f.write("5 toasts clear\n" + script + "38 quit discard\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"),
               HOME=os.path.join(d, "cfg", "home"), GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    frame = os.path.join(d, "f.ppm")
    r = subprocess.run([APP, PROJECT, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--scale", str(scale),
                        "--show", "mixer", "--mixer-view", "normal,sel4-4", "--dev-input", os.path.join(d, "input.txt"), "--frames", "36", "--screenshot", frame]
                       + (["--light"] if light else []), env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    return r, frame


def ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    return int(m[1]), data[m.end():]


KNOB = re.compile(r'id "(pan|sep|sendlvl)"[^\n]* at ([0-9.]+) ([0-9.]+) size ([0-9.]+) [0-9.]+ pid (\d+) (\d+)')
r, _ = run("places", "20 knobs\n")
at = {(int(o), int(p)): (float(x), float(y)) for k, x, y, _, o, p in KNOB.findall(r.stdout)}

PANEL = [(o, p) for o in inserts for p in (1, 2)]
send = next(((int(o), int(p)) for k, _, _, _, o, p in KNOB.findall(r.stdout) if k == "sendlvl"), None)
ok(send and all(k in at for k in PANEL), "the knobs are reported (%s)" % sorted(at))
if failures:
    sys.exit(1)

NEW = "4 lfo new\n" * 3
LINKS = "".join("6 lfo link 1 %d %d %g\n" % (o, p, 1.0 if o != inserts[2] else -1.0) for o, p in PANEL)


def far(a, b, i):
    return max(abs(a[i] - b[i]), abs(a[i + 1] - b[i + 1]), abs(a[i + 2] - b[i + 2]))


def measure(tag, scale, light, which):
    """The clear pixels between symbol and arc on each knob of `which`."""
    hov = "20 move %g %g\n" % at[which[0]] if len(which) == 1 else ""
    (r0, f0), (r1, f1) = run(tag + "_plain", NEW + hov, scale, light), run(tag + "_mod", NEW + LINKS + hov, scale, light)
    if r0.returncode or r1.returncode:
        return [(tag, None, None)]
    (w, a), (_, b) = ppm(f0), ppm(f1)
    os.remove(f0), os.remove(f1)
    out = []
    for key in which:
        cx, cy = (v * scale for v in at[key])
        reach = int(6.6 * scale + 0.5)  # the symbol's 11 px box and where it may snap to
        n = int(9 * scale)
        cap = (int(cy + 4.6 * scale) * w + int(cx)) * 3  # the cap under the symbol
        ink, moved = [], []
        for y in range(int(cy) - n, int(cy) + n + 1):
            for x in range(int(cx) - n, int(cx) + n + 1):
                i = (y * w + x) * 3
                if abs(x + 0.5 - cx) <= reach and abs(y + 0.5 - cy) <= 3.6 * scale and (a[cap + 1] - a[i + 1] if light else a[i + 1] - a[cap + 1]) > 30:
                    ink.append((x, y))
                if far(a, b, i) > 12:
                    moved.append((x, y))
        # how much of each pixel the arc covers, from its full colour (the pixel that changed most)
        most = max(((far(a, b, (v * w + u) * 3), (v * w + u) * 3) for u, v in moved), default=(0, 0))[1]
        cover = {(u, v): far(a, b, (v * w + u) * 3) / max(1, max(abs(b[most + c] - a[(v * w + u) * 3 + c]) for c in range(3))) for u, v in moved}
        moved = [m for m in moved if cover[m] >= 0.1]
        gap = 99
        for x, y in ink:
            for u, v in moved:
                g = max(abs(x - u), abs(y - v)) - 1
                if g == 0 and x != u and y != v and cover[(u, v)] <= (0.6 if scale == 1 else 0.25):
                    g = 1  # corner to corner, the arc's soft edge may come next to the symbol (further out it is under 3:1 on the ring)
                gap = min(gap, g)
        out.append(("%s %s %d" % (tag, "pan" if key[1] == 1 else "width", inserts.index(key[0])), gap, len(ink), len(moved)))
    return out


jobs = []
for scale in (1, 1.25, 1.5, 2):
    for light in (False, True):
        tag = "%s_%d" % ("light" if light else "dark", scale * 100)
        jobs.append((tag, scale, light, PANEL))
        for key in PANEL[2:4]:  # pointed at
            jobs.append(("%s_hov%d" % (tag, key[1]), scale, light, [key]))
with ThreadPoolExecutor(3) as pool:
    for res in pool.map(lambda j: measure(*j), jobs):
        for m in res:
            ok(m[1] is not None and m[2] > 20 and m[3] > 20 and m[1] >= 1, "%s: one clear pixel between symbol and arc (%s clear, %s symbol and %s arc pixels)" % (m + (0,) * (4 - len(m))))


def arcs(tag, o, p, x, y, more=""):
    three = "".join("6 lfo link %d %d %d %g\n" % (k + 1, o, p, d) for k, d in enumerate((0.2, -0.6, 0.4)))
    r, _ = run(tag, NEW + three + "16 move %g %g\n" % (x, y) + more + "34 modring arcs\n34 modring links\n")
    ids = re.findall(r"^  arc (\d+) at", r.stdout, re.M)
    n = re.search(r"^modring arcs frame \d+: (\d+)", r.stdout, re.M)
    return ids, int(n[1]) if n else -1


o, p = inserts[1], 1
strongest, n = arcs("three", o, p, *at[(o, p)])
ok(n == 1, "pointed at, a Mixer knob with three links shows one arc (%d)" % n)
last, n = arcs("three_last", o, p, *at[(o, p)], more="22 lfo new\n24 lfo link 4 %d %d 0.1\n" % (o, p))
ok(n == 1 and last != strongest, "and after a fourth link is made, that one's (%d, %s, before %s)" % (n, last, strongest))
_, n = arcs("three_room", *send, *at[send])
ok(n == 3, "a knob with room round it keeps an arc per link (%d)" % n)
print("%d checks passed, %d failed" % (passed, len(failures)), flush=True)
sys.exit(1 if failures else 0)
