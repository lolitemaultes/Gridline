#!/usr/bin/env python3
# Gridline - the channel rack's graph / keyboard editor stays as it was left:
#   - opened with Ctrl+K over the rack, it is kept in the settings and comes back open at the next
#     start (its lane too);
#   - closed again, it stays closed at the next start.
# python3 rack_graph_kept_app.py <gridline-app> <song.gridline.json> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, DEMO, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
failures = []


def fail(msg):
    failures.append(msg)
    print("FAIL: " + msg)


def run(tag, script, frames, fresh=True):
    cfg = os.path.join(OUT, "cfg")
    if fresh:
        shutil.rmtree(cfg, ignore_errors=True)
        os.makedirs(os.path.join(cfg, "gridline"))
        os.makedirs(os.path.join(cfg, "home"))
        with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
            f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
    song = os.path.join(cfg, "song.gridline.json")
    shutil.copyfile(DEMO, song)
    sp = os.path.join(OUT, tag + ".txt")
    with open(sp, "w") as f:
        f.write(script)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, "home"), GRIDLINE_SAVE_LAYOUT="1")
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16",
                        "--size", "1440x900", "--dev-input", sp, "--frames", str(frames)],
                       env=env, capture_output=True, text=True, timeout=240)
    with open(os.path.join(OUT, tag + ".log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    if r.returncode != 0:
        fail("%s: gridline-app failed (%d)" % (tag, r.returncode))
    return r.stdout


def graph_y(out):
    """The graph editor's top on the rack dump (negative: not shown)."""
    ys = [float(m) for m in re.findall(r' graphY ([-0-9.]+)', out)]
    return ys[-1] if ys else None


def saved():
    with open(os.path.join(OUT, "cfg", "gridline", "settings.json")) as f:
        return json.load(f)["values"]


os.makedirs(OUT, exist_ok=True)

probe = run("probe", "10 rack\n20 quit discard\n", 30)
m = re.search(r'rowgeom 0 .*? name ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+)', probe)
if not m:
    fail("no channel row geometry")
    click = ""
else:
    click = "10 move %g %g\n12 down 0\n13 up 0\n" % ((float(m.group(1)) + float(m.group(3))) / 2,
                                                     (float(m.group(2)) + float(m.group(4))) / 2)
# The rack takes the keyboard (a click on its first row), then Ctrl+K.
toggle = click + "20 sdlkey k down ctrl\n21 sdlkey k up ctrl\n"

opened = run("opened", toggle + "30 rack\n45 quit discard\n", 55)
gy = graph_y(opened)
if gy is None or gy < 0:
    fail("Ctrl+K did not open the graph editor (%s)" % gy)
if saved().get("rack.showGraph") is not True:
    fail("the open graph editor is not kept in the settings")
else:
    print("the graph editor opened and is kept in the settings")

back = run("back", "10 rack\n20 quit discard\n", 30, fresh=False)
gy = graph_y(back)
if gy is None or gy < 0:
    fail("the graph editor did not come back open at the next start (%s)" % gy)
else:
    print("the graph editor came back open after a restart (top %.0f)" % gy)

closed = run("closed", toggle + "30 rack\n45 quit discard\n", 55, fresh=False)
gy = graph_y(closed)
if gy is None or gy >= 0:
    fail("Ctrl+K did not close the graph editor (%s)" % gy)
if saved().get("rack.showGraph") is not False:
    fail("the closed graph editor is not kept in the settings")
else:
    print("the graph editor closed and is kept closed")

back2 = run("back2", "10 rack\n20 quit discard\n", 30, fresh=False)
gy = graph_y(back2)
if gy is not None and gy >= 0:
    fail("the closed graph editor came back open at the next start (%s)" % gy)
else:
    print("it stayed closed after a restart")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all checks passed")
