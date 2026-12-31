#!/usr/bin/env python3
# Gridline - K-547 in the real app: Render to audio and Render clip to audio make their file at the rate the sound
# device runs at (GRIDLINE_DEV_DEVICE_RATE stands in for a device that runs at another rate than the setting asks for).
#   python3 k547_rate_app.py <gridline-app> <test_song.gridline.json> <out dir>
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
env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CHROMEOS="off", HOME=os.path.join(out, "home"))

# D-2..D-6: the rate of a render is the one the sound device runs at, whatever the setting asks for (44.1 kHz
# here); before, it was the setting's. A rate chosen and remembered wins. The hint says which it is, and why.
for tag, dev, args, want, hint in (("D-2", "48000", "", 48000, "48 kHz is the rate your sound device runs at"),
                                   ("D-3", "192000", "", 192000, "192 kHz is the rate your sound device runs at"),
                                   ("D-4", "", "", 44100, "44.1 kHz is the rate your sound device runs at"),
                                   ("D-5", "48000", "3", 96000, "Your sound device runs at 48 kHz"),
                                   ("D-6", "48000", "clip", 48000, "48 kHz is the rate your sound device runs at")):
    sc = os.path.join(out, tag + ".txt")
    if args == "clip":  # the clip menu's Render clip to audio
        lines = ["10 render inplace 0", "200 render state"]
    else:
        lines = (["5 render remember rate " + args] if args else []) + ["8 render sheet rows 0", "10 render dest audioclip", "60 render state", "70 render go", "300 render state"]
    with open(sc, "w") as f:
        f.write("\n".join(lines) + "\n")
    proj = os.path.join(out, tag)
    os.makedirs(proj)
    shutil.copy(fixture, os.path.join(proj, "song.gridline.json"))
    e = dict(env, GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg-" + tag))
    if dev:
        e["GRIDLINE_DEV_DEVICE_RATE"] = dev
    r = subprocess.run([app, os.path.join(proj, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x1200", "--frames", "310",
                        "--dev-input", sc], env=e, capture_output=True, text=True, timeout=300)
    with open(os.path.join(out, tag + ".log"), "w") as f:
        f.write(r.stdout + "\n" + r.stderr)
    st = re.findall(r"render rate (\d+) hint (.*)", r.stdout)
    made = []
    for root, _, files in os.walk(out):
        for n in files:
            p2 = os.path.join(root, n)
            if n.endswith(".wav") and "endered" in p2 and os.path.getmtime(p2) >= os.path.getmtime(sc):
                with open(p2, "rb") as g:
                    h = g.read(4096)
                at = h.find(b"fmt ")
                made.append((struct.unpack("<H", h[at + 10:at + 12])[0], struct.unpack("<I", h[at + 12:at + 16])[0]))
    check(bool(made) and all(m == (2, want) for m in made) and bool(st) and int(st[0][0]) == want and st[0][1].startswith(hint),
          "%s: the device at %s Hz, the setting at 44100%s: the render is stereo at %d Hz (files: %s), the hint: %s" %
          (tag, dev or "44100", ", 96 kHz remembered" if args == "3" else ", a clip rendered from its menu" if args else "", want, made, st[0][1] if st else "-"))

print("1..%d" % checks)
sys.exit(1 if fails else 0)
