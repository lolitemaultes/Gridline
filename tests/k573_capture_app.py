#!/usr/bin/env python3
# Gridline - K-573 in the real app: what Capture's button would take (its tooltip: how many notes, at about which
# tempo) is worked out while the tooltip or the options are shown, not in every frame a note is played in. With 4000
# notes played, "capture guesses" counts how often it was worked out (a count, not a time):
#   C-1 60 frames, a new note in each, the pointer elsewhere: never;
#   C-2 the pointer on the button, nothing new played: once, and the tooltip names the notes;
#   C-3 the tooltip shown, a new note in each of 60 frames: not while they come, once after a short pause, and
#       no frame of it waits for the answer (worked out beside the interface);
#   C-4 the options open: once more (their own choice of what to take).
#   python3 k573_capture_app.py <gridline-app> <song.gridline.json> <out dir>
import os
import re
import shutil
import subprocess
import sys

app, song, out = sys.argv[1:4]
fails = checks = 0


def check(ok, what):
    global fails, checks
    checks += 1
    print(("ok - " if ok else "not ok - ") + what)
    if not ok:
        fails += 1


shutil.rmtree(out, ignore_errors=True)
os.makedirs(os.path.join(out, "home"))
os.makedirs(os.path.join(out, "cfg", "gridline"))
with open(os.path.join(out, "cfg", "gridline", "settings.json"), "w") as f:  # (every note is kept: 4000 take 8 minutes)
    f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "capture.keepMinutes": 20}}\n')
shutil.copy(song, os.path.join(out, "song.gridline.json"))
lines = ["5 toasts clear", "8 move 700 600", "10 capture feed 4000", "20 capture guesses"]
lines += ["%d capture feed 1" % f for f in range(21, 81)] + ["85 capture guesses"]
lines += ["86 sdlat capture", "120 capture settle", "125 tooltip", "126 capture guesses"]
lines += ["%d capture feed 1" % f for f in range(127, 187)] + ["188 capture guesses", "220 capture guesses", "221 capture settle", "225 tooltip"]
lines += ["230 sdldown 1", "231 sdlup 1", "262 capture settle", "265 capture layout", "266 capture guesses"]
script = os.path.join(out, "in.txt")
with open(script, "w") as f:
    f.write("\n".join(lines) + "\n")
env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"),
           HOME=os.path.join(out, "home"))
p = subprocess.run([app, os.path.join(out, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900",
                    "--frames", "275", "--dev-input", script], env=env, capture_output=True, text=True, timeout=280)
with open(os.path.join(out, "run.log"), "w") as f:
    f.write(p.stdout + "\n" + p.stderr)
n = {int(k): int(v) for k, v in re.findall(r"capture guesses frame (\d+): (\d+)", p.stdout)}
tip = [t for t in p.stdout.splitlines() if "Capture what you just played (" in t]
check(p.returncode == 0 and sorted(n) == [20, 85, 126, 188, 220, 266], "the app ran its script (exit %d, %s; see run.log)" % (p.returncode, n))
if len(n) == 6:
    check(n[85] == 0, "C-1: 60 frames with a new note each, no tooltip shown: worked out %d times" % n[85])
    check(n[126] - n[85] == 1 and bool(tip) and "4060 notes" in tip[0], "C-2: the tooltip shown for 40 frames: worked out %d times (%s)" % (n[126] - n[85], tip[0] if tip else "no tooltip"))
    check(n[188] == n[126], "C-3: 60 frames with a new note each while it is shown: worked out %d times" % (n[188] - n[126]))
    check(n[220] - n[188] == 1 and "4120 notes" in tip[-1], "C-3: half a second after the last one: %d times (%s)" % (n[220] - n[188], tip[-1] if tip else "no tooltip"))
    check(n[266] - n[220] == 1 and "capture row " in p.stdout, "C-4: the options open for 30 frames: worked out %d times" % (n[266] - n[220]))
print("1..%d" % checks)
if fails:
    print("FAILED: %d/%d" % (fails, checks))
sys.exit(1 if fails else 0)
