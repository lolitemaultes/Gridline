#!/usr/bin/env python3
# Gridline - K-538 (K-358's find): the input's unlit clip lamp is an off lamp, not a field. The mixer inspector's
# input meter ends in a clip lamp (AudioRecordUi mixerInputPanel); unlit, it was painted in the field colour, so in
# Light it was a white square at the end of the meter. It now takes the unlit-LED family (a dark lens tinted with the
# lamp's own colour, with a rim). The app's own frame (hidden, isolated config and HOME, SDL's dummy audio, Studio,
# the demo's mixer inspector) is read at the lamp's and the meter's GSF paths: unlit, the lamp's centre must be
# clearly darker than the meter's empty track (the field) in Light, and stand apart from the panel around it in Dark.
# 100% and 200%.
#   python3 k538_clip_lamp_app.py <gridline-app> <out dir>
import os
import re
import shutil
import subprocess
import sys

APP, OUT = sys.argv[1:3]
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    parts = data.split(b"\n", 3)
    w, h = (int(x) for x in parts[1].split())
    return w, h, parts[3]


def lum(px, w, x, y):
    i = (y * w + x) * 3
    return (px[i] * 299 + px[i + 1] * 587 + px[i + 2] * 114) // 1000


def check(theme, scale):
    out = os.path.join(OUT, f"{theme}_{scale}")
    shutil.rmtree(out, ignore_errors=True)
    cfg = os.path.join(out, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(out, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"theme.mode": "%s", "ui.layoutChosen": true}}\n' % theme)
    inp = os.path.join(out, "in.txt")
    with open(inp, "w") as f:
        f.write("3 move 5 5\n5 pathcoverage on\n24 paths mixer/inspector/input/\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
               GRIDLINE_QUIET_WINDOWS="1", HOME=os.path.join(out, "home"), GRIDLINE_CONFIG_HOME=cfg,
               GRIDLINE_CACHE_DIR=os.path.join(out, "cache"))
    size = "1440x900" if scale == 1 else "2880x1800"
    shot = os.path.join(out, "frame.ppm")
    cmd = [APP, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", size, "--ui-scale", str(scale),
           "--layout", "studio", "--frames", "26", "--dev-input", inp, "--screenshot", shot]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=300)
    text = r.stdout + r.stderr
    rects = {}
    for m in re.finditer(r"path mixer/inspector/input/(clip|level) at (-?\d+),(-?\d+) (\d+)x(\d+)", text):
        rects[m.group(1)] = tuple(int(m.group(i)) * scale for i in range(2, 6))
    if r.returncode != 0 or not os.path.exists(shot) or "clip" not in rects or "level" not in rects:
        ok(False, f"{theme} {scale}x: the app ran, wrote its frame and named the clip lamp and the meter ({sorted(rects)}, rc {r.returncode})")
        return
    w, h, px = read_ppm(shot)
    cx, cy, cw, ch = rects["clip"]
    lamp = lum(px, w, cx + cw // 2, cy + ch // 2)
    mx, my, mw, mh = rects["level"]
    track = lum(px, w, mx + mw - 4 * scale, my + mh // 2)  # the meter's empty right end: the field
    around = lum(px, w, cx + cw // 2, cy + ch + 3 * scale)  # the panel just below the lamp
    if theme == "light":
        ok(lamp + 15 <= track, f"light {scale}x: the unlit clip lamp is darker than the field it sat as ({lamp} vs field {track})")
    else:
        ok(abs(lamp - around) >= 6, f"dark {scale}x: the unlit clip lamp stands apart from the panel ({lamp} vs panel {around})")


for theme in ("dark", "light"):
    for scale in (1, 2):
        check(theme, scale)

print(f"({len(failures)} failed)")
sys.exit(1 if failures else 0)
