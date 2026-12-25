#!/usr/bin/env python3
# Gridline - K-533: a settings.json written by a newer Gridline (a higher "version"), checked in the real app
# (hidden, isolated config folder and HOME, SDL's dummy audio driver, no plugin scan, a fixed frame time).
# Gridline starts with the defaults, keeps the file as settings.json.newer-<timestamp> byte for byte, and says
# so once (the same calm warning card as a damaged file, K-532 f: where the file was kept, OK only). It used to
# overwrite the newer file with the defaults at quit, and said nothing.
#   python3 k533_newer_settings_app.py <gridline-app> <test song> <out dir>
import glob
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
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
d = os.path.join(OUT, "newer")
cfg = os.path.join(d, "cfg")
cfgdir = os.path.join(cfg, "gridline")
os.makedirs(cfgdir)
os.makedirs(os.path.join(cfg, "home"))
newer = ('{\n  "format": "gridline-settings",\n  "version": 99,\n  "values": {"ui.layoutChosen": true, "ui.scale": 1.25, '
         '"general.language": "de", "future.setting": [1, 2, 3]}\n}\n')
with open(os.path.join(cfgdir, "settings.json"), "w") as f:
    f.write(newer)
song = os.path.join(d, "song.gridline.json")
shutil.copyfile(SONG, song)
script = os.path.join(d, "input.txt")
with open(script, "w") as f:
    f.write("30 toastlist\n50 quit\n")
env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg,
           HOME=os.path.join(cfg, "home"))
r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900",
                    "--dev-input", script, "--frames", "80"], env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
with open(os.path.join(d, "run.log"), "w") as f:
    f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
out = r.stdout
ok(r.returncode == 0, "gridline-app ran (%d)" % r.returncode)

copies = glob.glob(os.path.join(cfgdir, "settings.json.newer-*"))
ok(len(copies) == 1, "the newer file is kept as settings.json.newer-<timestamp> (%s)" % [os.path.basename(c) for c in copies])
if copies:
    with open(copies[0]) as f:
        ok(f.read() == newer, "the kept copy is the newer file, byte for byte")
    ok(re.search(r"settings\.json\.newer-\d{8}-\d{6}$", copies[0]) is not None, "the copy's name ends in a timestamp")
m = re.search(r"toastlist frame 30: (\d+)\n((?:  toast .*\n)*)", out)
cards = m.group(2) if m else ""
card = next((l for l in cards.splitlines() if "newer-" in l), "")
ok("newer version" in card and "kept" in card, "a card says the file is from a newer version, was kept, and where (%s)" % cards.strip())
ok(len(re.findall(r"settings\.json\.newer-", cards)) == 1, "one card")
ok("{warning}" in card, "the card has the warning lamp")
ok("{no-close}" in card and "[OK]" in card, "OK is the card's one way to close, no x")
ok("damaged" not in cards and not glob.glob(os.path.join(cfgdir, "settings.json.damaged-*")), "it is not called damaged")
with open(os.path.join(cfgdir, "settings.json")) as f:
    txt = f.read()
try:
    good = json.loads(txt).get("version", 1) < 99
except ValueError:
    good = False
ok(good, "after the card, quitting saved this version's settings (the newer file stays in its copy)")

print("%d passed, %d failed" % (passed, len(failures)))
for f in failures:
    print("FAIL: " + f)
sys.exit(1 if failures else 0)
