#!/usr/bin/env python3
# Gridline - K-499 item 8 (GitHub #93): the Browser's small pop-ups in the app's menu style, in the real app
# (hidden, isolated config folder and HOME, SDL's dummy audio driver), in Studio and the Tracker, Dark and Light,
# at interface scale 1 and 2:
#   - a folder's and a file's right-click menu, the preview's "Start on", "Speed" and pitch pop-ups each open
#     at least 160 logical px wide (160 px at 100 %, 320 device px at 200 %);
#   - each has the app's window padding (8 logical px both ways) and row spacing (6), not the panel's own;
#   - a pop-up's caption (the folder's or file's name, "Start on", "Speed") is a menu section heading.
#   python3 k499_browser_menus_app.py <gridline-app> <song.gridline.json> <out dir>
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys

APP, DEMO, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
failures = []
passed = 0
MIN_W, PAD, ROWS = 160.0, 8.0, 6.0


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
        print("ok " + msg)
    else:
        failures.append(msg)
        print("FAIL: " + msg)


def wav(path, freq, secs=1.0):
    rate = 22050
    n = int(rate * secs)
    data = b"".join(struct.pack("<h", int(8000 * math.sin(2 * math.pi * freq * i / rate))) for i in range(n))
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16))
        f.write(b"data" + struct.pack("<I", len(data)) + data)


shutil.rmtree(OUT, ignore_errors=True)
LIB = os.path.join(OUT, "lib")
os.makedirs(os.path.join(LIB, "drums"))
KICK = os.path.join(LIB, "kick.wav")
wav(KICK, 60)
wav(os.path.join(LIB, "drums", "snare.wav"), 240)


def run(tag, layout, scale, script, frames):
    cfg = os.path.join(OUT, "cfg_" + tag)
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": layout,
                                                             "keys.profile": layout, "ui.menuStyle": layout, "theme.mode": THEME[0],
                                                             "ui.darkTheme": THEME[0] == "dark"}}, f)
    song = os.path.join(cfg, "song.gridline.json")
    shutil.copyfile(DEMO, song)
    sp = os.path.join(OUT, tag + ".txt")
    with open(sp, "w") as f:
        f.write(script)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=cfg, HOME=os.path.join(cfg, "home"))
    size = "1440x900" if scale == 1 else "2880x1800"
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", size, "--ui-scale", str(scale),
                        "--dev-input", sp, "--frames", str(frames)], env=env, capture_output=True, text=True, timeout=600)
    with open(os.path.join(OUT, tag + ".log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: the app ran (%d)" % (tag, r.returncode))
    return r.stdout


MENUS = ["dctx", "fctx", "pvquantpop", "pvspeedpop", "pvpitchctx"]
CAPTIONED = {"dctx", "fctx", "pvquantpop", "pvspeedpop"}
THEME = ["dark"]
for layout in ("studio", "tracker"):
    for theme in ("dark", "light"):
        THEME[0] = theme
        for scale in (1, 2):
            tag = "%s_%s_%d" % (layout, theme, scale)
            script = "5 toasts clear\n8 layout open Browser\n10 browser addtab %s\n30 browser select %s\n32 browser preview sync 1\n" % (LIB, KICK)
            f = 40
            for m in MENUS:
                script += "%d move 300 300\n%d closepopups\n%d browser menuopen %s\n%d browser menus\n" % (f - 1, f, f + 2, m, f + 8)
                f += 12
            script += "%d quit discard\n" % (f + 4)
            out = run(tag, layout, scale, script, f + 10)
            f = 40
            for m in MENUS:
                block = re.search(r"browsermenus frame %d: count \d+ min [0-9]+\n((?:  menu [^\n]*\n)*)" % (f + 8), out)
                rows = block.group(1) if block else ""
                mm = re.search(r"  menu %s width ([0-9.]+) pad ([0-9.]+) ([0-9.]+) spacing ([0-9.]+) gap ([0-9.]+) heading \"([^\"]*)\"" % m, rows)
                ok(mm is not None, "%s: the %s pop-up opens" % (tag, m))
                if mm:
                    w, px, py, sp, gap, head = (float(mm.group(1)), float(mm.group(2)), float(mm.group(3)), float(mm.group(4)), float(mm.group(5)),
                                                mm.group(6))
                    ok(w >= MIN_W - 0.5, "%s: %s is at least %.0f px wide (%.1f)" % (tag, m, MIN_W, w))
                    ok(px >= PAD - 0.01 and py >= PAD - 0.01, "%s: %s has the menus' padding (%.1f %.1f)" % (tag, m, px, py))
                    ok(sp >= ROWS - 0.01, "%s: %s has the menus' row spacing (%.1f)" % (tag, m, sp))
                    ok(gap >= PAD - 0.01, "%s: %s keeps a shortcut clear of its label (gap %.1f)" % (tag, m, gap))
                    if m in CAPTIONED:
                        ok(head != "", "%s: %s's caption is %s (\"%s\")" % (tag, m, "a section heading", head))
                f += 12

print("%d passed, %d failed" % (passed, len(failures)))
sys.exit(1 if failures else 0)
