#!/usr/bin/env python3
# Gridline - K-626: the Stage panel's Space cell in the real app (hidden, isolated config folder and HOME, SDL's dummy
# audio driver): "Add" stands in the middle of its column, and after a click on it the knob that takes its place does too;
# English, German and Japanese, a wide and a narrow window.
#   python3 k626_stage_space_app.py <gridline-app> <song> <out dir>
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


def run(tag, lang, size, clicks):
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    os.makedirs(os.path.join(d, "cfg", "home"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio", "ui.stage.welcomed": True}}, f)
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("5 toasts clear\n12 stage\n" + "".join("16 move %d %d\n18 down 0\n19 up 0\n" % c for c in clicks) + "30 stage\n34 quit discard\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"),
               HOME=os.path.join(d, "cfg", "home"), GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    r = subprocess.run([APP, SONG, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", size, "--lang", lang, "--show", "mixer",
                        "--show", "stage", "--mixer-view", "normal,sel1-1", "--dev-input", script, "--frames", "50"], env=env, capture_output=True, text=True,
                       timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: gridline-app ran (%d)" % (tag, r.returncode))
    panel = [float(x) for x in re.findall(r"^stage frame .* panel ([-0-9.]+)", r.stdout, re.M)]
    cells = [(k, float(c), float(a), float(b)) for k, c, a, b in re.findall(r"^  panel space (\w+) cx ([-0-9.]+) x ([-0-9.]+) ([-0-9.]+)", r.stdout, re.M)]
    ok(len(cells) == 2 and len(panel) == 2, "%s: the cell is reported (%s)" % (tag, cells))
    return panel, cells


def middle(tag, cell, kind):
    ok(cell[0] == kind and abs((cell[2] + cell[3]) / 2 - cell[1]) <= 0.75, "%s: %s stands in the middle of its column (%s)" % (tag, kind, cell))


for lang, size in (("en", "1440x900"), ("de", "1440x900"), ("ja", "1440x900"), ("en", "1150x700")):
    tag = lang + "_" + size
    panel, cells = run(tag, lang, size, [])
    if len(cells) != 2:
        continue
    middle(tag, cells[0], "add")
    _, after = run(tag + "_added", lang, size, [((cells[0][2] + cells[0][3]) / 2, panel[0] + 57)])
    if len(after) == 2:
        middle(tag + ", after adding", after[1], "knob")
print("%d checks passed, %d failed" % (passed, len(failures)), flush=True)
sys.exit(1 if failures else 0)
