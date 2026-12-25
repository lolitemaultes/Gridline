#!/usr/bin/env python3
# Gridline - K-547 in the real app: the render sheet's rate while it is open and the sound device changes ("audiodevice
# <rate|none>" stands in for that, GRIDLINE_DEV_DEVICE_RATE for the device at launch).
#   R-1 nothing picked: the rate follows the device, and the hint names it;
#   R-2 picked (or remembered): the pick stays, the hint names the device's rate;
#   R-3 no device at launch: the rate from Settings, and a hint that speaks of no device's rate;
#   R-4 the device lost later: the same, and back again when it returns;
#   R-5 a render that runs while the device changes keeps its rate.
#   python3 k547_rate_device_app.py <gridline-app> <test_song.gridline.json> <out dir>
import json
import os
import re
import shutil
import struct
import subprocess
import sys

app, fixture, out = sys.argv[1:4]
fails = checks = 0


def check(ok, what):
    global fails, checks
    checks += 1
    print(("ok - " if ok else "not ok - ") + what)
    if not ok:
        fails += 1


shutil.rmtree(out, ignore_errors=True)
os.makedirs(os.path.join(out, "home"))


def run(tag, device, lines, frames, setting=44100, tempo=0):  # tempo: a slow song renders long
    d = os.path.join(out, tag)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "audio.sampleRate": %d}}\n' % setting)
    song = json.load(open(fixture))
    song["tempo"] = tempo or song["tempo"]
    with open(os.path.join(d, "song.gridline.json"), "w") as f:
        json.dump(song, f)
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", HOME=os.path.join(out, "home"),
               GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"), GRIDLINE_DEV_DEVICE_RATE=device)
    r = subprocess.run([app, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x1200", "--frames",
                        str(frames), "--dev-input", os.path.join(d, "in.txt")], env=env, capture_output=True, text=True, timeout=250)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n" + r.stderr)
    return r.stdout, [(int(a), b) for a, b in re.findall(r"render rate (\d+) hint (.*)", r.stdout)], d


def says(st, want):
    return len(st) == len(want) and all(a == r and b.startswith(h) for (a, b), (r, h) in zip(st, want))


OPEN = ["8 render sheet rows 0", "10 render dest audioclip"]
runs_at = "%s is the rate your sound device runs at"
picked = "Your sound device runs at %s. This render is made at the rate chosen here"
none = "No sound device is open, so the render is made at the rate chosen in Settings, %s"

_, st, _ = run("R-1", "44100", OPEN + ["20 render state", "21 audiodevice 48000", "30 render state", "31 audiodevice 192000", "40 render state", "41 audiodevice 96000",
                                       "50 render state"], 55)
check(says(st, [(44100, runs_at % "44.1 kHz"), (48000, runs_at % "48 kHz"), (192000, runs_at % "192 kHz"), (96000, runs_at % "96 kHz")]),
      "R-1: nothing picked: the rate follows the device: %s" % st)

_, st, _ = run("R-2", "44100", OPEN + ["15 render rate 1", "20 render state", "21 audiodevice 96000", "30 render state", "31 audiodevice 48000", "40 render state"], 45)
check(says(st, [(48000, picked % "44.1 kHz"), (48000, picked % "96 kHz"), (48000, runs_at % "48 kHz")]), "R-2: 48 kHz picked: it stays, whatever the device does: %s" % st)
_, st, _ = run("R-2b", "44100", ["5 render remember rate 3"] + OPEN + ["20 render state", "21 audiodevice 48000", "30 render state"], 35)
check(says(st, [(96000, picked % "44.1 kHz"), (96000, picked % "48 kHz")]), "R-2: 96 kHz remembered: the same: %s" % st)

_, st, _ = run("R-3", "none", OPEN + ["20 render state", "21 render rate 3", "30 render state", "31 render rate 1", "40 render state"], 45, setting=48000)
check(says(st, [(48000, none % "48 kHz"), (96000, "No sound device is open. This render is made at the rate chosen here"), (48000, none % "48 kHz")]),
      "R-3: no device at launch, 48 kHz in Settings: %s" % st)

_, st, _ = run("R-4", "96000", OPEN + ["20 render state", "21 audiodevice none", "30 render state", "31 audiodevice 48000", "40 render state"], 45)
check(says(st, [(96000, runs_at % "96 kHz"), (44100, none % "44.1 kHz"), (48000, runs_at % "48 kHz")]), "R-4: the device lost, and another found: %s" % st)

text, st, d = run("R-5", "48000", OPEN + ["20 render go", "21 render state", "21 audiodevice 96000", "300 render state"], 305, tempo=10)
jobs = re.findall(r"render state job (\d) sheet \d finished (\d+)", text)
made = []
for root, _, files in os.walk(d):
    for n in files:
        if n.endswith(".wav") and "endered" in os.path.join(root, n):
            with open(os.path.join(root, n), "rb") as g:
                h = g.read(4096)
            at = h.find(b"fmt ")
            made.append(struct.unpack("<I", h[at + 12:at + 16])[0])
check(jobs == [("1", "0"), ("0", "1")] and made == [48000], "R-5: the device changed while the render ran (%s): the file is at %s Hz" % (jobs, made))

print("1..%d" % checks)
sys.exit(1 if fails else 0)
