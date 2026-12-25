#!/usr/bin/env python3
# Gridline - K-685 (GitHub #109, #110): the piano roll's lane menu, MIDI controllers, in the real app (hidden, isolated
# config and HOME, SDL's dummy audio driver):
#   1. Expression opens the channel's CC 11 as a lane;
#   2. Other: a number that isn't offered (64) does nothing, neither with Enter nor with Add; 20 with Enter opens CC 20,
#      and 21 with the keypad's Enter CC 21.
#   python3 k685_cc_menu_app.py <gridline-app> <project.gridline.json> <out dir>
import os
import re
import shutil
import subprocess
import sys

APP, DEMO, OUT = (os.path.abspath(x) for x in sys.argv[1:4])
shutil.rmtree(OUT, ignore_errors=True)
failures = 0


def check(ok, name):
    global failures
    print(("ok - " if ok else "FAIL - ") + name)
    failures += not ok


def target(tag, steps):
    """Opens the lane menu, runs `steps` ((frames to wait first, command)...); the lane's parameter after them."""
    home = os.path.join(OUT, tag)
    os.makedirs(os.path.join(home, "cfg/gridline"))
    with open(os.path.join(home, "cfg/gridline/settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    at, lines = 0, []
    for wait, cmd in [(30, "move 250 850"), (2, "down 0"), (2, "up 0"), (16, 'atitem "MIDI controllers"')] + steps + [(10, "alane")]:
        at += wait
        lines.append(f"{at} {cmd}")
    script = os.path.join(home, "in.txt")
    with open(script, "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(home, "cfg"), HOME=home, GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
               SDL_AUDIODRIVER="dummy")
    r = subprocess.run([APP, DEMO, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--frames", str(at + 5), "--show", "autolane",
                        "--dev-input", script], env=env, capture_output=True, text=True, timeout=200)
    with open(os.path.join(home, "log.txt"), "w") as f:
        f.write(r.stdout + r.stderr)
    m = re.search(r"alane frame \d+: target \d+ (\d+)", r.stdout)
    if r.returncode or not m or "not shown" in r.stdout:
        print(r.stdout[-1500:], r.stderr[-1500:])
        return -1
    return int(m.group(1))


CLICK = [(4, "down 0"), (2, "up 0")]
OTHER = [(40, 'atitem "Other"'), (40, 'atitem "Add" -58 0')] + CLICK

check(target("expression", [(40, 'atitem "Expression (CC 11)"')] + CLICK) == 8011, "Expression opens the channel's CC 11 as a lane")
check(target("pedal", OTHER + [(6, "text 64"), (6, "key enter"), (6, 'atitem "Add"')] + CLICK) == 1, "64 does nothing, with Enter or with Add: the lane is the one before")
check(target("other", OTHER + [(6, "text 20"), (6, "key enter")]) == 8020, "20 and Enter opens CC 20")
check(target("keypad", OTHER + [(6, "text 21"), (6, "key kpenter")]) == 8021, "21 and the keypad's Enter opens CC 21")
sys.exit(failures != 0)
