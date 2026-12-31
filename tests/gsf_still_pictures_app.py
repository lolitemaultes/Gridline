#!/usr/bin/env python3
"""Gridline - GSF A2: still pictures. Two runs of one build draw the same main window, pixel for pixel, so that
"nothing changed" can be proven at all. Until this test they differed: by 16 to 46 pixels in the load bars under the
Mixer strips' names (the load measured in that run) and by up to 7,800 where the opening notice faded by the real clock.

  Dark and Light, 1440x900 at 100 %, 1800x1125 at 125 % and 2880x1800 at 200 %; two runs each; the runs' pictures differ by 0 pixels.
  Nothing is masked. One planted pixel must be found by the same comparison (or it would prove nothing).
  The runs only get --fixed-dt, no developer switch in the environment: the frame clock alone makes a picture still.

  Only a run with --fixed-dt and --screenshot counts its clock in frames; without one of the two it is the real clock.

  python3 gsf_still_pictures_app.py <gridline-app> <song.gridline.json> <out dir>
"""
import concurrent.futures
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
VARIANTS = [(t, s) for s in (1, 1.25, 2) for t in ("dark", "light")]
FRAMES = 60  # past the first load readings (they are taken by the clock) and the opening notices
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)
    return cond


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    fields, pos = [], 0
    while len(fields) < 4:
        end = pos
        while data[end:end + 1] not in (b" ", b"\n"):
            end += 1
        if end > pos:
            fields.append(data[pos:end])
        pos = end + 1
    if fields[0] != b"P6" or fields[3] != b"255":
        raise ValueError(path + ": not an 8-bit PPM")
    w, h = int(fields[1]), int(fields[2])
    px = data[pos:]
    if len(px) != w * h * 3:
        raise ValueError(path + ": cut short")
    return w, h, px


def differ(a, b):
    """(pixels that differ, the box around them)"""
    if a[:2] != b[:2]:
        return max(a[0] * a[1], b[0] * b[1]), "other size"
    w, h = a[:2]
    n, box = 0, [w, h, -1, -1]
    for y in range(h):
        ra, rb = a[2][y * w * 3:(y + 1) * w * 3], b[2][y * w * 3:(y + 1) * w * 3]
        if ra == rb:
            continue
        for x in range(w):
            if ra[x * 3:x * 3 + 3] != rb[x * 3:x * 3 + 3]:
                n += 1
                box = [min(box[0], x), min(box[1], y), max(box[2], x), max(box[3], y)]
    return n, "x %d to %d, y %d to %d" % (box[0], box[2], box[1], box[3]) if n else ""


def run(job):
    (theme, scale), r = job
    d = os.path.join(OUT, "%s_%d_%d" % (theme, scale * 100, r))
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.theme": theme}}, f)
    song = os.path.join(d, "song.gridline.json")
    shutil.copyfile(SONG, song)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
               GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"), HOME=os.path.join(d, "home"))
    env.pop("GRIDLINE_DEV_STILL", None)
    shot = os.path.join(d, "frame.ppm")
    args = [APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--layout", "studio",
            "--size", "%dx%d" % (round(1440 * scale), round(900 * scale)), "--ui-scale", str(scale), "--frames", str(FRAMES), "--screenshot", shot]
    if theme == "light":
        args.append("--light")
    p = subprocess.run(args, env=env, capture_output=True, text=True, timeout=240, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(p.stdout + "\n" + p.stderr)
    return job, p.returncode, shot


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
shots = {}
with concurrent.futures.ThreadPoolExecutor(2) as pool:
    for (variant, r), rc, shot in pool.map(run, [(v, r) for v in VARIANTS for r in (1, 2)]):
        if ok(rc == 0 and os.path.exists(shot), "%s %d %%, run %d drew its picture (exit %d)" % (variant[0], variant[1] * 100, r, rc)):
            shots[variant, r] = read_ppm(shot)

for v in VARIANTS:
    if (v, 1) not in shots or (v, 2) not in shots:
        continue
    a, b = shots[v, 1], shots[v, 2]
    name = "%s %d %%" % (v[0], v[1] * 100)
    ok(a[:2] == (round(1440 * v[1]), round(900 * v[1])), "%s: the picture is %d x %d" % (name, a[0], a[1]))
    ok(len(set(a[2][i:i + 3] for i in range(0, len(a[2]), 3 * 97))) > 50, "%s: the picture shows the main window" % name)
    n, where = differ(a, b)
    ok(n == 0, "%s: two runs differ by %d pixels %s" % (name, n, where))
    at = (a[1] // 2 * a[0] + a[0] // 2) * 3  # one pixel, one step of one colour
    planted = (a[0], a[1], a[2][:at] + bytes([a[2][at] ^ 1]) + a[2][at + 1:])
    n, where = differ(a, planted)
    ok(n == 1, "%s: one planted pixel is found (%d, %s)" % (name, n, where))

# The clock: 20 frames of 10 s each are 200 s in a picture run, and only as long as they took in any other run.
def clock(name, args):
    d = os.path.join(OUT, "clock_" + name)
    os.makedirs(os.path.join(d, "home"))
    song, script = os.path.join(d, "song.gridline.json"), os.path.join(d, "script.txt")
    shutil.copyfile(SONG, song)
    with open(script, "w") as f:
        f.write("20 appclock\n40 appclock\n44 quit discard\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=os.path.join(d, "home"),
               HOME=os.path.join(d, "home"))
    env.pop("GRIDLINE_DEV_STILL", None)
    p = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x900", "--frames", "60", "--dev-input", script] +
                       [x.replace("@", d + os.sep) for x in args], env=env, capture_output=True, text=True, timeout=240, stdin=subprocess.DEVNULL)
    t = [float(x) for x in re.findall(r"^appclock frame \d+: ([\d.]+)$", p.stdout, re.M)]
    return t[1] - t[0] if len(t) == 2 else -1.0


CLOCKS = {"picture": ["--fixed-dt", "10000", "--screenshot", "@x.ppm"], "no_screenshot": ["--fixed-dt", "10000"], "no_fixed_dt": ["--screenshot", "@x.ppm"]}
with concurrent.futures.ThreadPoolExecutor(2) as pool:
    took = dict(zip(CLOCKS, pool.map(lambda n: clock(n, CLOCKS[n]), CLOCKS)))
ok(abs(took["picture"] - 200) < 0.01, "a picture run's clock counts frames (%.3f s for 20 frames of 10 s)" % took["picture"])
for n in ("no_screenshot", "no_fixed_dt"):
    ok(0 < took[n] < 100, "%s: the real clock (%.3f s)" % (n, took[n]))

# One value of the song taken from that clock, the seed of "humanize": two picture runs move the notes alike, runs without
# a picture do not (their seeds come from the real clock, in ms).
def humanized(name, args):
    d = os.path.join(OUT, "humanize_" + name)
    os.makedirs(os.path.join(d, "home"))
    song, script = os.path.join(d, "song.gridline.json"), os.path.join(d, "script.txt")
    shutil.copyfile(SONG, song)
    with open(script, "w") as f:
        f.write("20 palette run cmd:piano.humanize\n44 save \"%s\"\n46 quit discard\n" % os.path.join(d, "after.json"))
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=os.path.join(d, "home"),
               HOME=os.path.join(d, "home"))
    env.pop("GRIDLINE_DEV_STILL", None)
    subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--chan", "7", "--size", "1440x900", "--frames", "60",
                    "--dev-input", script] + [x.replace("@", d + os.sep) for x in args], env=env, capture_output=True, text=True, timeout=240, stdin=subprocess.DEVNULL)
    try:
        with open(os.path.join(d, "after.json")) as f:
            return json.dumps([p.get("notes") for p in json.load(f)["patterns"]], sort_keys=True)
    except (OSError, ValueError, KeyError) as e:
        return "no song: %r" % e


with open(SONG) as f:
    before = json.dumps([p.get("notes") for p in json.load(f)["patterns"]], sort_keys=True)
RUNS = {"picture1": ["--screenshot", "@x.ppm"], "picture2": ["--screenshot", "@x.ppm"], "plain1": [], "plain2": [], "plain3": []}
with concurrent.futures.ThreadPoolExecutor(2) as pool:
    notes = dict(zip(RUNS, pool.map(lambda n: humanized(n, RUNS[n]), RUNS)))
ok(all(v != before and not v.startswith("no song") for v in notes.values()), "humanize moved the notes in every run")
ok(notes["picture1"] == notes["picture2"], "two picture runs humanize alike")
ok(len({notes["plain1"], notes["plain2"], notes["plain3"]}) > 1, "without --screenshot humanize isn't tied to the frame count")

print("%d failures" % len(failures))
sys.exit(1 if failures else 0)
