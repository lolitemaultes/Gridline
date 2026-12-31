#!/usr/bin/env python3
# Gridline - K-626: a flat knob's disc stands out from the face it really stands on, in the real app (hidden, its own config
# folder and HOME, SDL's dummy audio driver), measured on the picture in Light, Dark and both high contrast themes: the top
# bar's volume and pitch, the Channel rack's rows (one selected) and Swing, the Mixer's strips (one selected) and its side
# panel (effect mix, the equalizer); at rest at least 1.175:1, and the same while the pointer is on a selected strip's pan.
#   python3 k626_knob_ground_app.py <gridline-app> <song> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = (os.path.abspath(p) for p in sys.argv[1:4])
LEAST = 1.175  # (the colours are chosen for 1.18; whole numbers of a colour round a little under it)
passed, failures = 0, 0


def ok(cond, msg):
    global passed, failures
    if cond:
        passed += 1
    else:
        failures += 1
        print("not ok - " + msg, flush=True)


def light(c):
    lin = [v / 255 / 12.92 if v / 255 <= 0.04045 else ((v / 255 + 0.055) / 1.055) ** 2.4 for v in c]
    return 0.2126 * lin[0] + 0.7152 * lin[1] + 0.0722 * lin[2]


def contrast(a, b):
    a, b = light(a) + 0.05, light(b) + 0.05
    return max(a, b) / min(a, b)


def shoot(tag, theme, view, script):
    d = os.path.join(OUT, tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "gridline"))
    with open(SONG, encoding="utf-8") as f:
        song = json.load(f)
    song["mixer"][1]["slots"][0]["plugin"] = {"type": "gl.reverb"}
    with open(os.path.join(d, "s.gridline.json"), "w", encoding="utf-8") as f:
        json.dump(song, f)
    folds = {"ui.mixer.fold." + k: v for k, v in (("effects", 0), ("eq", 0), ("sends", 1), ("strip", 1))}
    with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": dict(folds, **{"ui.layoutChosen": True, "ui.stage.welcomed": True, "theme.mode": theme})}, f)
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("5 toasts clear\n20 toasts clear\n" + script + "29 knobs\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
               GRIDLINE_CONFIG_HOME=d, HOME=d, GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    shot = os.path.join(d, "frame.ppm")
    r = subprocess.run([APP, os.path.join(d, "s.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900",
                        "--scale", "2", "--frames", "32", "--dev-input", os.path.join(d, "in.txt"), "--screenshot", shot, *view],
                       env=env, capture_output=True, text=True, timeout=240)
    if r.returncode or not os.path.exists(shot):
        ok(False, "%s: the app ran (%d)" % (tag, r.returncode))
        return [], None
    with open(shot, "rb") as f:
        _, size, _, px = f.read().split(b"\n", 3)
    os.remove(shot)
    w = int(size.split()[0])
    knobs = [(a, b, float(x), float(y), float(s) / 2) for a, b, x, y, s in
             re.findall(r'^  knob \d+ (?:knob|step) item \w+ win "([^"]*)" id "([^"]*)".*? at ([\d.]+) ([\d.]+) size ([\d.]+) ', r.stdout, re.M)]
    return knobs, lambda x, y: tuple(px[3 * (int(2 * y) * w + int(2 * x)) + i] for i in range(3))


def measure(tag, knobs, at, only=None):
    """Each knob's disc (beside its pointer and symbol) against the face just under it."""
    for win, name, x, y, r in knobs:
        if only and only != (win, name, x):
            continue
        cap, face = at(x - r * 0.35, y + r * 0.45), at(x, y + r + 0.5)
        ok(contrast(cap, face) >= LEAST, "%s: %s in %s at %.0f %.0f: %.2f:1 (disc #%02x%02x%02x, face #%02x%02x%02x)" % ((tag, name, win, x, y, contrast(cap, face)) + cap + face))


MIX, RACK = ["--show", "mixer", "--mixer-view", "compact,sel1-1"], ["--hide", "mixer"]
for theme in ("light", "dark", "high-light", "high-dark"):
    knobs, at = shoot(theme + "_mixer", theme, MIX, "")
    seen = {(k[0], k[1]) for k in knobs}
    for want in (("##topbar", "mvol"), ("##topbar", "mpitch"), ("Mixer", "pan"), ("Mixer", "sep")):
        ok(want in seen, "%s: %s in %s is shown" % (theme, want[1], want[0]))
    ok(any(k[0].startswith("Mixer") and k[1] == "mix" for k in knobs), theme + ": the side panel's effect mix is shown")
    ok(sum(k[1] in ("f", "q") for k in knobs) >= 2, theme + ": the equalizer's knobs are shown")
    measure(theme, [k for k in knobs if k[3] + k[4] < 840], at)
    pans = [k for k in knobs if k[0] == "Mixer" and k[1] == "pan"]
    if len(pans) > 1:  # the first is the Master's, the second the selected strip's
        _, _, x, y, r = pans[1]
        knobs, hot = shoot(theme + "_hot", theme, MIX, "26 move %.0f %.0f\n" % (x, y + r - 2))
        if hot:
            spot = (x - r * 0.35, y + r * 0.45)
            ok(hot(*spot) != at(*spot), theme + ": the disc answers the pointer")
            measure(theme + ", pointed at", knobs, hot, ("Mixer", "pan", x))
    knobs, at = shoot(theme + "_rack", theme, RACK, "")
    rack = [k for k in knobs if k[0].startswith("Channel rack")]
    ok(len(rack) >= 5 and any(k[1] == "swing" for k in rack), "%s: the rack's knobs are shown (%d)" % (theme, len(rack)))
    measure(theme, rack, at)
print("%d checks passed, %d failed" % (passed, failures))
sys.exit(1 if failures else 0)
