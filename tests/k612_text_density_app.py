"""Gridline - K-612: text drawn straight into a window is sharp at 200 %, whatever font the last control pushed.

k612_text_density_app.py <gridline-app> <song> <out dir>

The Tracker's title was made at 100 % and stretched: half of its pixels were blurred edges. Read from a picture of the real app, in
Dark and Light, and from the density each font is made at.
"""
import json
import os
import re
import shutil
import subprocess
import sys

APP, DEMO, OUT = sys.argv[1:4]
shutil.rmtree(OUT, ignore_errors=True)
failed = 0


def check(cond, name):
    global failed
    failed += 0 if cond else 1
    print(("ok - " if cond else "FAIL - ") + name, flush=True)


for theme in ("dark", "light"):
    cfg = f"{OUT}/{theme}"
    os.makedirs(cfg + "/gridline")
    with open(cfg + "/gridline/settings.json", "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": "tracker", "keys.profile": "tracker",
                                                              "theme.mode": theme, "ui.darkTheme": theme == "dark"}}, f)
    shot = f"{OUT}/{theme}.ppm"
    with open(cfg + "/in.txt", "w") as f:
        f.write(f"5 toasts clear\n30 fontdensity\n32 shot \"{shot}\"\n")
    env = dict(os.environ, HOME=cfg, GRIDLINE_CONFIG_HOME=cfg, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1")
    p = subprocess.run([APP, DEMO, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "2880x1800", "--ui-scale", "2",
                        "--frames", "36", "--dev-input", cfg + "/in.txt"], env=env, capture_output=True, text=True, timeout=600)
    if p.returncode or not os.path.exists(shot):
        sys.exit(f"FAIL - gridline-app ended with {p.returncode}\n{p.stderr[-2000:]}")
    m = re.search(r"^fontdensity frame \d+: (\S+) fonts (.*)", p.stdout, re.M)
    check(bool(m) and float(m[1]) == 2 and all(float(d) == 2 for d in m[2].split()), f"{theme}: every font is made at the window's pixel density ({m[0] if m else 'no reading'})")
    with open(shot, "rb") as f:
        data = f.read()
    h = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    w, at = int(h[1]), h.end()
    # The title's letters, inside its band (both in the window's own pixels).
    red = [data[at + 3 * (y * w + x)] for y in range(64, 124) for x in range(600, 1290)]
    ink, band = min(red), max(set(red), key=red.count)
    full = sum(1 for v in red if v - ink <= 12)
    edge = sum(1 for v in red if v - ink > 12 and abs(v - band) > 12)
    check(full > 5000 and edge < 0.4 * full, f"{theme}: the Tracker's title has sharp edges ({edge} edge pixels, {full} full)")

print(f"{failed} failed")
sys.exit(1 if failed else 0)
