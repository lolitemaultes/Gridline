#!/usr/bin/env python3
# Gridline - K-612: the browser's preview panel and the one preview player, in the real app (hidden, isolated config and
# HOME, SDL's dummy audio driver), in the Studio and Tracker layouts:
#   1. the panel draws a playhead only while the file it shows is the one playing, whoever started it;
#   2. only the newest request plays: a file still loading from a server and an instrument's note still being made do not
#      cut into a sound started after them, and Stop cancels them.
#   k612_preview_source_app.py <gridline-app> <gridline_test_patchplayer> <song.gridline.json> <out dir>
import os
import re
import shutil
import struct
import subprocess
import sys

app, bank, demo, out = sys.argv[1:5]
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out + "/lib")
os.makedirs(out + "/gvfs")  # (a folder of this name counts as a server's: RemoteFs)
os.makedirs(out + "/hm")
shutil.copy(demo, out + "/fixture.gridline.json")


def wav(path, seconds, step, rate=44100):
    n = int(rate * seconds)
    data = b"".join(struct.pack("<h", ((i * step) % 2000 - 1000) * 8) for i in range(4410)) * (n // 4410)
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16) + b"data"
                + struct.pack("<I", len(data)) + data)


A, B, R, SF = out + "/lib/A.wav", out + "/lib/B.wav", out + "/gvfs/R.wav", out + "/lib/Bank.sf2"
wav(A, 60, 3)
wav(B, 600, 7, 8000)  # (long: a slow machine takes minutes for the frames read, and it must still sound then)
wav(R, 60, 11)
subprocess.run([bank, "--write", SF], check=True, stdout=subprocess.DEVNULL)

failed = 0


def check(ok, name):
    global failed
    failed += 0 if ok else 1
    print(("ok - " if ok else "FAIL - ") + name)


def run(tag, layout, script):
    cfg = f"{out}/cfg_{tag}"
    os.makedirs(cfg + "/gridline")
    with open(cfg + "/gridline/settings.json", "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layoutDev": true, "ui.layout": "%s"}}' % layout)
    with open(cfg + "/gridline/browser-folders.txt", "w") as f:
        f.write(out + "/lib\n")
    with open(f"{out}/{tag}.txt", "w") as f:
        f.write(script)
    last = max(int(line.split()[0]) for line in script.splitlines())
    env = dict(os.environ, HOME=out + "/hm", GRIDLINE_CONFIG_HOME=cfg, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1")
    p = subprocess.run([app, out + "/fixture.gridline.json", "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--frames",
                        str(last + 4), "--dev-input", f"{out}/{tag}.txt"], env=env, capture_output=True, text=True, timeout=300)
    with open(f"{out}/{tag}.out", "w") as f:
        f.write(p.stdout + "\n---- stderr ----\n" + p.stderr)
    if p.returncode:
        sys.exit(f"FAIL - {tag}: gridline-app ended with {p.returncode}\n{p.stderr[-2000:]}")
    got = {}
    for m in re.finditer(r"browserpreview frame (\d+): .* playing (\d) .* panel (\d) plays \[([^\]]*)\]", p.stdout):
        if int(m[1]) >= 20:  # (the lines "browser preview play" and "stop" print themselves come before the rest of their frame)
            got[int(m[1])] = (int(m[2]), int(m[3]), os.path.basename(m[4]))
    return got


for layout in ("studio", "tracker"):
    pre = f"6 layout open Browser\n8 browser tab 3\n10 browser select {A}\n"
    g = run("panel_" + layout, layout, pre + f"14 browser preview play\n24 browser preview\n26 previewfile {B}\n36 browser preview\n"
            f"38 previewfile {A}\n48 browser preview\n")
    check(g.get(24) == (1, 1, "A.wav"), f"{layout}: a file played from the browser has its playhead in the panel {g.get(24)}")
    check(g.get(36) == (1, 0, "B.wav"), f"{layout}: another file played from elsewhere draws none over it {g.get(36)}")
    check(g.get(48) == (1, 1, "A.wav"), f"{layout}: the shown file played from elsewhere has one {g.get(48)}")

pre = "8 browser tab 3\n"
late = {"a file loading from a server": f"14 previewfile {R}\n", "an instrument's note being made": f"12 browser select {SF}#patch=0:48\n14 browser preview play\n"}
for k, (name, ask) in enumerate(late.items()):
    want = "R.wav" if k == 0 else "Bank.sf2#patch=0:48"
    g = run(f"alone_{k}", "studio", pre + ask + "".join(f"{n} browser preview\n" for n in range(20, 200, 3)))
    check(any(v[0] == 1 and v[2] == want for v in g.values()), f"{name} is heard when it has arrived {sorted(set(v[2] for v in g.values()))}")
    g = run(f"late_{k}", "studio", pre + ask + f"14 previewfile {B}\n" + "".join(f"{n} browser preview\n" for n in range(20, 260, 3)))
    check(len(g) == 80 and all(v == (1, 0, "B.wav") for v in g.values()), f"{name} does not cut into the sound started after it {sorted(set(g.values()))}")
    for how, stop in (("the preview's Stop", "14 browser preview stop\n"), ("the transport's Stop", "14 stopvia key\n")):
        g = run(f"stop_{k}_{stop.split()[1]}", "studio", pre + ask + stop + "".join(f"{n} browser preview\n" for n in range(20, 260, 3)))
        check(len(g) == 80 and all(v[0] == 0 for v in g.values()), f"{name} is not heard after {how} {sorted(set(g.values()))}")

print(f"{failed} failed")
sys.exit(1 if failed else 0)
