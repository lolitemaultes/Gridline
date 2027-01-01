#!/usr/bin/env python3
"""Gridline - a command chosen in the command search runs while a dialog is open and its text field has the keys.

It was lost without a word: the key handlers leave early there, and the choice went through them. The rename dialog is open here; every
command below has no menu row, so nothing else could run it.

  python3 palette_over_dialog_app.py <gridline-app> <song.gridline.json> <out dir>
"""
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
# (the first ones leave the text field its keys, file.versions takes them)
IDS = ["transport.toStart", "transport.rewindBar", "transport.forwardBar", "transport.prevMarker", "transport.nextMarker", "options.countIn", "typing.octave4",
       "view.workspaceNext", "view.workspacePrevious", "file.versions", "file.renderMarkerAreas", "view.hidePlugins", "view.paneNextTab", "view.panePrevTab"]
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(os.path.join(OUT, "home"))
song, script, home = (os.path.join(OUT, n) for n in ("song.gridline.json", "script.txt", "home"))
shutil.copyfile(SONG, song)
with open(script, "w") as f:
    f.write("\n".join(["20 palette run cmd:edit.rename", "30 keypoll clear"] + ["%d palette run cmd:%s" % (32 + 4 * i, c) for i, c in enumerate(IDS)] +
                      ["100 keypoll", "104 quit discard"]) + "\n")
env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_DEV_KEYPOLL="1", GRIDLINE_CONFIG_HOME=home, HOME=home)
p = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--layout", "studio", "--size", "1440x900", "--frames", "200", "--dev-input", script],
                   env=env, capture_output=True, text=True, timeout=240, stdin=subprocess.DEVNULL)
with open(os.path.join(OUT, "run.log"), "w") as f:
    f.write(p.stdout + "\n" + p.stderr)
m = re.search(r"^keypoll: on(.*)$", p.stdout, re.M)
reached = set(m.group(1).split()) if m else set()
lost = [c for c in IDS if c not in reached]
for c in IDS:
    print(("ok - " if c in reached else "FAIL: ") + c)
print("exit %d, %d of %d commands ran" % (p.returncode, len(IDS) - len(lost), len(IDS)))

# The Tracker's Ctrl+Shift+Down steps the instrument, but not out of a text field: not in the frame of a chosen command either.
home2 = os.path.join(OUT, "home2")
os.makedirs(home2)
press = lambda at: ["%d sdlkey Down down ctrl+shift" % at, "%d sdlkey Down up ctrl+shift" % at]
with open(script, "w") as f:
    f.write("\n".join(["10 gamepad state", "12 show info"] + press(22) + ["26 gamepad state", "28 move 700 340", "30 down 0", "32 up 0", "38 focusinfo"] + ["%d palette run cmd:%s" % (40 + 3 * i, c) for i, c in enumerate(IDS[:5])] + [k for at in range(39, 59) for k in press(at)] +
                      ["64 gamepad state", "66 quit discard"]) + "\n")
env.update(GRIDLINE_CONFIG_HOME=home2, HOME=home2)
q = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--layout", "tracker", "--size", "1440x900", "--frames", "200", "--dev-input", script],
                   env=env, capture_output=True, text=True, timeout=240, stdin=subprocess.DEVNULL)
channels = re.findall(r"channel (.*?) focus ", q.stdout)
kept = re.search(r"focusinfo .* text 1 ", q.stdout) and len(channels) == 3 and channels[0] != channels[1] == channels[2]
print(("ok - " if kept else "FAIL: ") + "a real key stays with the text field (instrument %s)" % channels)
sys.exit(1 if lost or not kept or p.returncode else 0)
