#!/usr/bin/env python3
# Gridline - K-612: in the Tracker layout the controls keep the Tracker's own form in Light, as in Dark (hidden, isolated config and HOME):
# the joined choices of an instrument's Waveform page (Wave | Spectrum, Bars | Time) have the hard bevel edge all round, not the soft
# rounded face of the other layouts. In high contrast they keep their outline, light and dark.
#   k612_tracker_light_form_app.py <gridline-app> <song.gridline.json> <out dir>
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys

APP, DEMO, OUT = sys.argv[1:4]
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
failed = 0


def check(cond, name):
    global failed
    failed += 0 if cond else 1
    print(("ok - " if cond else "FAIL - ") + name, flush=True)


def run(tag, theme, high, script):
    cfg = f"{OUT}/cfg_{tag}"
    os.makedirs(cfg + "/gridline", exist_ok=True)
    with open(cfg + "/gridline/settings.json", "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": "tracker", "ui.menuStyle": "tracker", "keys.profile": "tracker", "theme.mode": ("high-" if high else "") + theme, "ui.darkTheme": theme == "dark"}}, f)
    with open(f"{OUT}/{tag}.txt", "w") as f:
        f.write(script)
    env = dict(os.environ, HOME=cfg, GRIDLINE_CONFIG_HOME=cfg, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_LANG="en")
    last = max(int(l.split()[0]) for l in script.splitlines())
    p = subprocess.run([APP, DEMO, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--ui-scale", "1", "--chan", "60", "--frames", str(last + 4), "--dev-input",
                        f"{OUT}/{tag}.txt"], env=env, capture_output=True, text=True, timeout=600)
    if p.returncode:
        sys.exit(f"FAIL - {tag}: gridline-app ended with {p.returncode}\n{p.stderr[-2000:]}")


def lum(c):
    v = [x / 255 for x in c]
    v = [x / 12.92 if x <= 0.04045 else ((x + 0.055) / 1.055) ** 2.4 for x in v]
    return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2]


def ratio(a, b):
    a, b = sorted((lum(a), lum(b)), reverse=True)
    return (a + 0.05) / (b + 0.05)


def picture(path):
    with open(path, "rb") as f:
        data = f.read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    w, at = int(m[1]), m.end()
    return lambda x, y: tuple(data[at + 3 * (y * w + x):at + 3 * (y * w + x) + 3])


with open(DEMO) as f:
    song = json.load(f)
with open(OUT + "/tone.wav", "wb") as f:
    data = b"".join(struct.pack("<h", int(12000 * math.sin(i * 0.06))) for i in range(44100))
    f.write(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, 44100, 88200, 2, 16) + b"data" + struct.pack("<I", len(data)) + data)
song["channels"].insert(0, {"color": 5219296, "gain": 0.8, "id": 60, "mixerTrack": 0, "muted": False, "name": "Tone", "pan": 0, "pitch": 0, "plugin": {"type": "gl.sampler", "data": OUT + "/tone.wav", "params": []}})
song["playlist"].insert(0, {"id": 70, "kind": "audio", "source": 60, "track": 7, "start": 0, "length": 1536, "pattern": 0, "gain": 1.0})  # (an audio clip: the Audio page shows it)
song["nextId"] = max(100, song["nextId"])
DEMO = OUT + "/song.gridline.json"
with open(DEMO, "w") as f:
    json.dump(song, f)

# The Audio page (its button by its name: the row of pages has grown before), its Advanced form, the Waveform tab.
run("pages", "dark", False, f"5 toasts clear\n8 a11y tree on\n14 a11y tree dump {OUT}/pages.tree\n")
with open(f"{OUT}/pages.tree") as f:
    page = [[int(float(v)) for v in r[-1].split(",")] for r in (l.rstrip("\n").split("\t") for l in f) if len(r) > 4 and r[1].startswith("orderList/page") and r[3] == "Audio"]
if len(page) != 1:
    sys.exit(f"FAIL - one button for the Audio page ({page})")
AUDIO = ((page[0][0] + page[0][2]) // 2, (page[0][1] + page[0][3]) // 2)
GO = "5 toasts clear\n8 a11y tree on\n" + "".join(f"{14 + 16 * k} move {x} {y}\n{17 + 16 * k} down 0\n{19 + 16 * k} up 0\n" for k, (x, y) in enumerate((AUDIO, (130, 561), (54, 588)))) + "62 move 700 896\n92 toasts clear\n"
for theme, high in (("dark", False), ("light", False), ("dark", True), ("light", True)):
    tag = theme + ("_high" if high else "")
    run(tag, theme, high, GO + f"96 shot \"{OUT}/{tag}.ppm\"\n98 a11y tree dump {OUT}/{tag}.tree\n")
    with open(f"{OUT}/{tag}.tree") as f:
        rows = [r.rstrip("\n").split("\t") for r in f]
    seg = {r[3]: [int(float(v)) for v in r[-1].split(",")] for r in rows if len(r) > 4 and r[1].startswith(("deviceChain/cewave[", "deviceChain/ceunits["))}
    check(sorted(seg) == ["Bars", "Spectrum", "Time", "Wave"], f"{tag}: the Waveform page is there ({sorted(seg)})")
    if len(seg) != 4:
        continue
    px = picture(f"{OUT}/{tag}.ppm")
    for name in ("Spectrum", "Time"):
        x0, y0, x1, y1 = seg[name]
        x = x1 - 12
        # the edge row right over the face, against the panel row over it
        top = max(ratio(px(x, y), px(x, y0 - 3)) for y in range(y0 - 2, y0 + 1))
        want = 3.0 if high else 2.0
        check(top >= want, f"{tag}: {name} has its edge ({top:.2f} : 1, at least {want})")

print(f"{failed} failed" if failed else "all ok")
sys.exit(1 if failed else 0)
