#!/usr/bin/env python3
# Gridline - K-626: the grid of the Mixer's strips, measured in the real app (hidden, isolated config folder and HOME,
# SDL's dummy audio driver, offscreen frames only): every strip size, 100 / 125 / 150 / 200 %, Dark and Light, six
# languages, stereo and surround, with and without the effect list and the waveforms.
#   * the power switch stands on the pan knob's centre line, S on the width knob's, both the same box; the Master's
#     switch, which has no S beside it, between its two knobs, and they and its fader field in the strip's middle;
#   * the same visible distance between the plate, the switches, the knobs and what is under them (effect list or fader):
#     a knob's ring is open at the bottom, so what is drawn ends 3 px over its box (not the closed position disc's);
#   * the fader's well is as wide as the two knobs (or wider, for a channel meter);
#   * the send's arrow stands on the pan knob's centre line and its level knob in the width's column, at least 4 px over the
#     strip's lower edge, clear of the level text; SC and PRE on the arrow's centre line, with even gaps over and under;
#   * the slot mix knobs keep the same distance to the list's edge as the list's own text;
#   * the fader is no shorter than it was before K-626;
#   * on the screen (the frame's own pixels): the mark of a knob in the middle is one straight bar, the same left and right
#     edge in every row of the ring, on whole pixels; the power switch and S are drawn in the same outer box.
#   python3 k626_mixer_knobs_app.py <gridline-app> <song> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, SONG, OUT = sys.argv[1:4]
GAP = 5.0
# the fader's height before K-626 is stripH less this, per view ("" plain, "wave")
FADER_REST = {"": 36 + 10 + 13 + 22 + 8 + 2 + 44, "wave": 36 + 10 + 13 + 22 + 8 + 28 + 2 + 44}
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
for m in song["mixer"][:2]:  # the Master's and the first insert's two knobs stand in the middle
    m["pan"] = m["stereoSep"] = 0
surr = json.loads(json.dumps(song))
surr["surround"] = {"layout": "5.1"}
for i, m in enumerate(surr["mixer"][1:]):
    m["az"] = -150 + (i % 11) * 30
tags = json.loads(json.dumps(song))  # the first insert sends to the next two: a sidechain and a pre-fader send
for m, more in zip(tags["mixer"][2:4], ({"sidechain": True}, {"preFader": True})):
    tags["mixer"][1]["sends"].append(dict({"level": 1, "to": m["id"]}, **more))
SONGS = {}
for name, s in (("stereo", song), ("surround", surr), ("tags", tags)):
    SONGS[name] = os.path.join(OUT, name + ".gridline.json")
    with open(SONGS[name], "w") as f:
        json.dump(s, f)


def pixels(path, scale, light, strips):
    """What the frame shows of the first two strips: the middle marks' rows, and the switches' drawn boxes."""
    with open(path, "rb") as f:
        data = f.read()
    head = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    W, base = int(head.group(1)), head.end()
    at = lambda x, y: data[base + 3 * (y * W + x):base + 3 * (y * W + x) + 3]
    far = lambda p, q: max(abs(p[k] - q[k]) for k in range(3))
    lit = (0x4A, 0x55, 0x5B) if light else (0xCF, 0xD8, 0xDD)
    half = lambda v: int(v + 0.5)
    out = {}
    for i in (0, 1):
        g = strips.get(i, {})
        if "at" not in g:
            continue
        ox, oy = g["at"]
        for k in "ab":
            cx, top = (ox + (g[k][0] + g[k][2]) / 2) * scale, half((oy + g[k][1]) * scale)
            rows = []
            for y in range(top - 1, top + half(2.5 * scale) + 1):
                xs = [x for x in range(int(cx - 4 * scale), int(cx + 4 * scale) + 1) if far(at(x, y), lit) <= 24]
                rows.append((xs[0], xs[-1] + 1, len(xs)) if xs else None)
            soft = [far(at(x, y), lit) for y in range(top + 1, top + half(2.5 * scale) - 1) if rows[1] for x in (rows[1][0] - 1, rows[1][1])]
            out["mark %d %s" % (i, k)] = (cx, rows, min(soft or [255]))
        for k in ("lamp", "solo"):
            if k not in g:
                continue
            x0, y0, x1, y1 = (v * scale for v in (ox + g[k][0], oy + g[k][1], ox + g[k][2], oy + g[k][3]))
            mx, my, ground = int((x0 + x1) / 2), int((y0 + y1) / 2), at(int(x0) - 4, int((y0 + y1) / 2))
            hit = lambda x, y: far(at(x, y), ground) > 3  # (S's outermost pixel is pale in Light)
            r = range(-3, 6)
            out["box %d %s" % (i, k)] = (min((half(x0) + t for t in r if hit(half(x0) + t, my)), default=0) - half(x0), min((half(y0) + t for t in r if hit(mx - 3, half(y0) + t)), default=0) - half(y0),
                                         max((half(x1) + t for t in range(-6, 3) if hit(half(x1) + t, my)), default=0) - half(x1), max((half(y1) + t for t in range(-6, 3) if hit(mx - 3, half(y1) + t)), default=0) - half(y1))
    return out


def run(job):
    tag, size, view, scale, light, lang, songName = job
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    os.makedirs(os.path.join(d, "cfg", "home"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": "studio"}}, f)
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("5 toasts clear\n8 knobs\n20 mixsurround\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"),
               HOME=os.path.join(d, "cfg", "home"), GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    args = [APP, SONGS[songName], "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "%dx%d" % (1440 * scale, 900 * scale),
            "--ui-scale", str(scale), "--lang", lang, "--show", "mixer", "--mixer-view", ",".join(x for x in (size, view, "sel1-1") if x),
            "--dev-input", script, "--frames", "24", "--screenshot", os.path.join(d, "frame.ppm")] + (["--light"] if light else [])
    r = subprocess.run(args, env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    strips = {}
    for ln in r.stdout.splitlines():
        m = re.match(r"^  strip (\d+) grid (.*)$", ln)
        if m:
            strips[int(m.group(1))] = {k: tuple(float(x) for x in v.split()) for k, v in re.findall(r"(\w+)=([-0-9. ]+)", m.group(2))}
    try:
        px = pixels(os.path.join(d, "frame.ppm"), scale, light, strips) if songName == "stereo" and lang == "en" else {}
    except OSError as e:
        px = {"no frame": str(e)}
    if os.path.exists(os.path.join(d, "frame.ppm")):
        os.remove(os.path.join(d, "frame.ppm"))
    return tag, r.returncode, strips, px


tagged = []  # runs that showed a send's tag


def checkPixels(tag, scale, px):
    marks = 0
    for k, v in sorted(px.items()):
        if not k.startswith("mark"):
            ok(k.startswith("box"), "%s: the frame was read (%s)" % (tag, v))
            continue
        cx, rows, soft = v
        marks += 1
        body = rows[1:-1]
        ok(rows[0] is None and rows[-1] is None and all(body), "%s %s: the mark ends on the ring's edges (%s)" % (tag, k, rows))
        if not all(body):
            continue
        ok(len(set(body)) == 1 and body[0][2] == body[0][1] - body[0][0], "%s %s: the same left and right edge in every row (%s)" % (tag, k, rows))
        ok(abs((body[0][0] + body[0][1]) / 2 - cx) <= 0.26, "%s %s: centred (%s, %g)" % (tag, k, body[0], cx))
        w, want = body[0][2], {1: (2, 3), 1.25: (3, 2, 4), 1.5: (3, 4, 2), 2: (4,)}[scale]
        ok(w in want, "%s %s: %d px wide" % (tag, k, w))
        ok(soft > 60, "%s %s: no soft column beside it (%d)" % (tag, k, soft))
    ok(marks == 4, "%s: four middle marks (%d)" % (tag, marks))
    p, s = px.get("box 1 lamp"), px.get("box 1 solo")
    slack = 1 if scale == 1.25 else 0  # (the two boxes' edges fall between pixels there, each at its own fraction)
    ok(p and s and all(abs(x - y) <= slack for x, y in zip(p, s)), "%s: the power switch and S are drawn in the same outer box (%s, %s)" % (tag, p, s))


def check(job, code, strips, px):
    tag, size, view, scale, light, lang, songName = job
    ok(code == 0, "%s: gridline-app ran (%d)" % (tag, code))
    ok(len(strips) >= 3, "%s: the strips are reported (%d)" % (tag, len(strips)))
    for i, g in sorted(strips.items()):
        who = "%s strip %d" % (tag, i)
        strip, lamp, a, b, under, well, fader = (g[k] for k in ("strip", "lamp", "a", "b", "under", "well", "fader"))
        centre = lambda r: (r[0] + r[2]) / 2
        if i == 0:
            mid = (a[0] + b[2]) / 2
            ok(abs(centre(lamp) - mid) <= 0.5, "%s: the Master's switch stands between its knobs (%g, %g)" % (who, centre(lamp), mid))
            for what, x in (("knobs", mid), ("fader field", centre(well)), ("level", centre(g["level"]))):
                if what != "level" or g["level"][2] < strip[2] - 6:
                    ok(abs(x - centre(strip)) <= 1, "%s: the Master's %s in the strip's middle (%g, %g)" % (who, what, x, centre(strip)))
        else:
            ok(abs(centre(lamp) - centre(a)) <= 0.5, "%s: the switch stands on the left knob's centre line (%g, %g)" % (who, centre(lamp), centre(a)))
        if "solo" in g:
            so = g["solo"]
            ok(abs((so[2] - so[0]) - (lamp[2] - lamp[0])) < 0.1 and abs(so[1] - lamp[1]) < 0.1 and abs(so[3] - lamp[3]) < 0.1, "%s: S has the switch's box" % who)
            ok(abs(centre(g["solo"]) - centre(b)) <= 0.5, "%s: S stands on the right knob's centre line (%g, %g)" % (who, centre(g["solo"]), centre(b)))
        ok(abs(a[1] - b[1]) < 0.1 and a[2] - a[0] >= 21.9 and b[2] - b[0] >= 21.9, "%s: two knobs of at least 22 px on one line" % who)
        gaps = (lamp[1] - g["plate"][0], a[1] - lamp[3], under[1] - (a[3] if songName == "surround" else a[3] - 3))
        ok(all(abs(x - GAP) <= 0.5 for x in gaps), "%s: the same %g px between plate, lamp row, knobs and what follows (%s)" % (who, GAP, " ".join("%g" % x for x in gaps)))
        ok(well[0] <= a[0] + 0.1 and well[2] >= b[2] - 0.1, "%s: the fader's well reaches over both knobs (%g..%g, knobs %g..%g)" % (who, well[0], well[2], a[0], b[2]))
        if songName != "surround" and i > 0:
            ok(abs(well[0] - a[0]) <= 0.5 and abs(well[2] - b[2]) <= 0.5, "%s: the well is as wide as the two knobs (%g..%g, knobs %g..%g)" % (who, well[0], well[2], a[0], b[2]))
        ok(a[0] - strip[0] >= 3.9 and strip[2] - b[2] >= 3.9, "%s: the knobs keep 4 px to the strip's edges" % who)
        if view in FADER_REST and strip[3] - strip[1] - FADER_REST[view] >= 40:
            ok(fader[3] - fader[1] >= strip[3] - strip[1] - FADER_REST[view] - 0.1, "%s: the fader is no shorter than before (%g px)" % (who, fader[3] - fader[1]))
        if "send" in g:
            sd, lv = g["send"], g["level"]
            ok(abs(sd[0] - b[0]) <= 0.5, "%s: the send level stands in the right knob's column (%g, %g)" % (who, sd[0], b[0]))
            ok(strip[3] - sd[3] >= 3.9, "%s: the send level keeps 4 px to the strip's lower edge (%g)" % (who, strip[3] - sd[3]))
            if "tag" in g:
                tagged.append(tag)
                tg, over, below = g["tag"], g["tag"][1] - lv[3], g.get("arrow", (0, 0))[1] - 2 - g["tag"][3]  # (the triangle's top is 2 px over its middle)
                ok(abs(centre(tg) - centre(lamp)) <= 0.75, "%s: SC / PRE stands on the switch's centre line (%g, %g)" % (who, centre(tg), centre(lamp)))
                ok(over >= 3.9 and abs(over - below) <= 1.5, "%s: SC / PRE has even gaps to the level and the arrow (%g, %g)" % (who, over, below))
            ok("arrow" in g and abs(g["arrow"][0] - centre(a)) <= 0.5, "%s: the send's arrow stands on the left knob's centre line (%g, %g)" % (who, g.get("arrow", (0,))[0], centre(a)))
            ok(sd[1] >= lv[3] - 0.1 or sd[0] >= lv[2], "%s: the send level is clear of the level text" % who)


JOBS = []
def job(size, view="", scale=1, light=False, lang="en", songName="stereo"):
    JOBS.append(("%s_%s_%g_%s_%s_%s" % (size, view or "plain", scale, "light" if light else "dark", lang, songName), size, view, scale, light, lang, songName))


for size in ("compact", "normal", "wide"):
    for scale in (1, 1.25, 1.5, 2):
        job(size, scale=scale)
        job(size, "ext", scale=scale, light=True)
    job(size, "wave")
    job(size, "ext,wave", light=True)
    job(size, songName="surround")
    job(size, songName="tags")
    job(size, "ext", scale=2, light=True, songName="tags")
    for lang in ("de", "fr", "es", "pt_BR", "ja"):
        job(size, "ext", lang=lang)
with ThreadPoolExecutor(min(3, os.cpu_count() or 1)) as pool:
    for j, (tag, code, strips, px) in zip(JOBS, pool.map(run, JOBS)):
        check(j, code, strips, px)
        if j[6] == "stereo" and j[5] == "en":
            checkPixels(tag, j[3], px)
ok(len(tagged) == 12, "SC and PRE were on the strips (%d)" % len(tagged))
print("%d checks passed, %d failed" % (passed, len(failures)), flush=True)
sys.exit(1 if failures else 0)
