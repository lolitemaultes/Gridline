#!/usr/bin/env python3
# Gridline - K-813: an unlit lamp is unlit. Settings > MIDI shows a lamp beside "Idle" / "Receiving": it was
# lit all the time, because a lamp that is off still took the brightness it was given (every control style but
# Classic). The app's own frame (hidden, isolated
# config and HOME, dummy audio, no MIDI device) is read beside "Open template folder", in every control style:
# no pixel of the lamp is as bright and as coloured as a lit one.
#   python3 unlit_led_app.py <gridline-app> <out dir>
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


def check(style, theme, scale):
    what = f"{style}, {theme} {scale}x"
    out = os.path.join(OUT, f"{style}_{theme}_{scale}")
    shutil.rmtree(out, ignore_errors=True)
    cfg = os.path.join(out, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(out, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"theme.mode": "%s", "theme.controls": "%s", "ui.layoutChosen": true}}\n' % (theme, style))
    inp = os.path.join(out, "in.txt")
    with open(inp, "w") as f:
        f.write("3 move 5 5\n5 pathcoverage on\n24 paths settings/openTemplateFolder\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
               GRIDLINE_QUIET_WINDOWS="1", HOME=os.path.join(out, "home"), GRIDLINE_CONFIG_HOME=cfg,
               GRIDLINE_CACHE_DIR=os.path.join(out, "cache"))
    shot = os.path.join(out, "frame.ppm")
    cmd = [APP, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", f"{1440 * scale}x{900 * scale}", "--ui-scale", str(scale),
           "--layout", "studio", "--frames", "28", "--show", "midi", "--dev-input", inp, "--screenshot", shot]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=300)
    m = re.search(r"path settings/openTemplateFolder at (-?\d+),(-?\d+) (\d+)x(\d+)", r.stdout + r.stderr)
    if r.returncode != 0 or not os.path.exists(shot) or not m:
        ok(False, f"{what}: the app ran, wrote its frame and named the button beside the lamp (rc {r.returncode})")
        return
    with open(shot, "rb") as f:
        parts = f.read().split(b"\n", 3)
    w = int(parts[1].split()[0])
    px = parts[3]
    x, y, bw, bh = (int(v) for v in m.groups())
    # The lamp: 12 px after the button, a circle of radius 4 in the middle of the row; the word follows at 16.
    box = [(cx, cy) for cy in range((y + bh // 2 - 7) * scale, (y + bh // 2 + 7) * scale)
           for cx in range((x + bw + 10) * scale, (x + bw + 24) * scale)]
    colours = [tuple(px[(cy * w + cx) * 3:(cy * w + cx) * 3 + 3]) for cx, cy in box]
    lit = sum(1 for c in colours if max(c) >= 130 and max(c) - min(c) >= 90)
    # (Lumen's lit lamp is nearly white in its middle.)
    middle = [c for (cx, cy), c in zip(box, colours)
              if (cx - (x + bw + 17) * scale) ** 2 + (cy - (y + bh // 2) * scale) ** 2 <= (1.6 * scale) ** 2]
    if theme != "light":
        lit += sum(1 for c in middle if max(c) >= 170)
    ok(lit == 0, f"{what}: beside Idle the lamp is unlit ({lit} pixels lit)")


for style in ("slate", "graphite", "hairline", "lumen", "classic"):
    for theme in ("dark", "light", "high-dark"):
        for scale in (1, 2):
            check(style, theme, scale)

print(f"({len(failures)} failed)")
sys.exit(1 if failures else 0)
