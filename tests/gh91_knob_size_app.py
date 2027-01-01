#!/usr/bin/env python3
# Gridline - GitHub #91: one minimum knob size for the app, checked in the real app (hidden, isolated config
# folder and HOME, SDL's dummy audio driver, offscreen frames only).
#   Every knob the interface draws (the app's dev report "knobs": mixer strips' pan and separation, the
#   extended strips' slot mix knobs, the send level knobs, the inspector's slot mix and EQ knobs, the
#   channel rack's pan and volume, the device chain's mix dials, ...) is at least 22 x 22 px (ui::kKnobMinRadius 11), and no two knobs of a window overlap:
#     * the mixer at each strip size (Compact, Normal, Wide) with the effect slots shown and a track
#       selected (sends and the inspector), and the channel rack; Studio's mixer also filling the window
#       (its strips at the size asked for; slot mix knobs on Wide strips only);
#     * in Studio and Tracker; Dark and Light; 100 % and 200 % interface scale.
#   python3 gh91_knob_size_app.py <gridline-app> <song> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
MIN = 22.0  # 2 * ui::kKnobMinRadius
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


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)

KNOB = re.compile(r'^  knob \d+ (\S+) item ([0-9a-f]+) win "([^"]*)" id "([^"]*)" name "([^"]*)" .* at ([-0-9.]+) ([-0-9.]+) size ([0-9.]+) ([0-9.]+) ')


def run(tag, layout, extra, theme="dark", scale=1, strips=1):
    d = os.path.join(OUT, tag)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": layout,
                                                             "keys.profile": layout, "ui.menuStyle": layout, "ui.mixerLayout": strips}}, f)
    song = os.path.join(d, "song.gridline.json")
    shutil.copyfile(SONG, song)
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("5 toasts clear\n40 knobs\n44 quit discard\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, "home"), GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    args = [APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "%dx%d" % (1600 * scale, 1000 * scale),
            "--ui-scale", str(scale), "--dev-input", script, "--frames", "60"] + (["--light"] if theme == "light" else []) + list(extra)
    r = subprocess.run(args, env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: gridline-app ran (%d)" % (tag, r.returncode))
    knobs = []
    inside = False
    for ln in r.stdout.splitlines():
        if ln.startswith("knobs frame"):
            inside, knobs = True, []
        elif ln.startswith("knobs end"):
            inside = False
        elif inside:
            m = KNOB.match(ln)
            if m and m.group(1) in ("knob", "step", "choice"):
                cx, cy, w, h = (float(m.group(i)) for i in range(6, 10))
                knobs.append({"win": m.group(3), "id": m.group(4), "name": m.group(5), "r": (cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2), "w": w, "h": h})
    return knobs


def check(tag, knobs, want):
    ok(len(knobs) >= want, "%s: the report lists the view's knobs (%d, at least %d)" % (tag, len(knobs), want))
    small = ["%s/%s %gx%g" % (k["win"].split("###")[0], k["id"], k["w"], k["h"]) for k in knobs if k["w"] < MIN - 0.5 or k["h"] < MIN - 0.5]
    ok(not small, "%s: every knob is at least 22 x 22 px%s" % (tag, (" (smaller: " + ", ".join(sorted(set(small))[:12]) + ")") if small else ""))
    over = []
    for i, a in enumerate(knobs):
        for b in knobs[i + 1:]:
            if a["win"] != b["win"]:
                continue
            ax0, ay0, ax1, ay1 = a["r"]
            bx0, by0, bx1, by1 = b["r"]
            ix, iy = min(ax1, bx1) - max(ax0, bx0), min(ay1, by1) - max(ay0, by0)
            if ix > 0.5 and iy > 0.5:
                over.append("%s/%s + %s" % (a["win"].split("###")[0], a["id"], b["id"]))
    ok(not over, "%s: no two knobs overlap%s" % (tag, (" (" + ", ".join(over[:8]) + ")") if over else ""))


LAYOUTS = ("studio", "tracker")
# (the Tracker's mixer and steps pages draw value bars, not knobs: its views list none, and any they list are checked)
WANT = {"studio": (4, 2), "tracker": (0, 0)}
for layout in LAYOUTS:
    for strips, view in enumerate(("compact", "normal", "wide")):
        tag = "%s_mixer_%s" % (layout, view)
        check(tag, run(tag, layout, ["--pane", "mixer", "--mixer-view", view + ",ext,sel1"], strips=strips), WANT[layout][0])
    tag = "%s_rack" % layout
    check(tag, run(tag, layout, ["--pane", "rack"]), WANT[layout][1])
# Studio's mixer filling the window: its strips take the strip size asked for (a narrow docked mixer fits
# Compact strips whatever the setting), so the Normal and Wide strips' knobs, the Wide strips' slot mix
# knobs among them, are measured too.
for strips, view in enumerate(("compact", "normal", "wide")):
    tag = "studio_fullmixer_%s" % view
    knobs = run(tag, "studio", ["--show", "mixer", "--mixer-view", view + ",ext,sel1"], strips=strips)
    check(tag, knobs, 4)
    xm = [k for k in knobs if k["id"] == "xm"]
    ok(bool(xm) == (view == "wide"), "%s: the strips' effect slots show their mix knobs only on Wide strips (%d)" % (tag, len(xm)))
for layout in LAYOUTS:  # Light, 200 %
    tag = "%s_mixer_light2x" % layout
    check(tag, run(tag, layout, ["--pane", "mixer", "--mixer-view", "normal,ext,sel1"], theme="light", scale=2), WANT[layout][0])
    tag = "%s_rack_light2x" % layout
    check(tag, run(tag, layout, ["--pane", "rack"], theme="light", scale=2), WANT[layout][1])

print("%d checks passed, %d failed" % (passed, len(failures)), flush=True)
if failures:
    print("FAILED:\n  " + "\n  ".join(failures), flush=True)
    sys.exit(1)
