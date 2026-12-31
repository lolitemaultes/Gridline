#!/usr/bin/env python3
# Gridline - K-612: every place that plays a preview knows its own sound. In the real app (hidden, isolated config and HOME,
# SDL's dummy audio driver): a play button is lit only while its own sound plays, pressing it plays its own sound though
# another preview runs, and nothing stops a preview it did not start.
#   k612_preview_owner_app.py <gridline-app> <song.gridline.json> <source dir> <out dir>
import json
import os
import pathlib
import re
import shutil
import struct
import subprocess
import sys

app, demo, src, out = sys.argv[1:5]
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out + "/lib")
os.makedirs(out + "/hm")


def wav(path, seconds, step, rate=44100):
    n = int(rate * seconds) // 441 * 441
    write(path, b"".join(struct.pack("<h", ((i * step) % 2000 - 1000) * 8) for i in range(441)) * (n // 441), rate)


def hits(path):  # two bars at 96 BPM: a decaying hit on every eighth note, three sounds by turns
    n = int(44100 * 60 / 96 / 2)
    one = [b"".join(struct.pack("<h", int(((i * k) % 400 - 200) * 100 * max(0.0, 1 - i / 6000) ** 2)) for i in range(n)) for k in (4, 9, 37)]
    write(path, b"".join(one[(0, 2, 1, 2, 0, 0, 1, 2)[k % 8]] for k in range(16)))


def write(path, data, rate=44100):
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16) + b"data"
                + struct.pack("<I", len(data)) + data)


A, B, SHORT = out + "/lib/A.wav", out + "/lib/B.wav", out + "/lib/Short.wav"
wav(A, 60, 3)
wav(B, 600, 7, 8000)  # (long: it must still sound after minutes on a slow machine)
wav(SHORT, 0.05, 11)
with open(demo) as f:  # the song, with a sampler channel playing A.wav in an audio clip (clip 70)
    song = json.load(f)
song["channels"].insert(0, {"color": 5219296, "gain": 0.8, "id": 60, "mixerTrack": 0, "muted": False, "name": "Take", "pan": 0, "pitch": 0,
                            "plugin": {"type": "gl.sampler", "data": A, "params": []}})
song["playlist"].insert(0, {"id": 70, "kind": "audio", "source": 60, "track": 7, "start": 0, "length": 1536, "pattern": 0, "gain": 1.0})
song["nextId"] = max(100, song["nextId"])
with open(out + "/fixture.gridline.json", "w") as f:
    json.dump(song, f)
failed = 0


def check(ok, name):
    global failed
    failed += 0 if ok else 1
    print(("ok - " if ok else "FAIL - ") + name)


def run(tag, script, args=(), extra={}):
    cfg = f"{out}/cfg_{tag}"
    os.makedirs(cfg + "/gridline")
    with open(cfg + "/gridline/settings.json", "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}')
    with open(f"{out}/{tag}.txt", "w") as f:
        f.write(script)
    last = max(int(line.split()[0]) for line in script.splitlines())
    env = dict(os.environ, HOME=out + "/hm", GRIDLINE_CONFIG_HOME=cfg, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", **extra)
    p = subprocess.run([app, out + "/fixture.gridline.json", "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--frames",
                        str(last + 4), "--dev-input", f"{out}/{tag}.txt", *args], env=env, capture_output=True, text=True, timeout=300)
    with open(f"{out}/{tag}.out", "w") as f:
        f.write(p.stdout + "\n---- stderr ----\n" + p.stderr)
    if p.returncode:
        sys.exit(f"FAIL - {tag}: gridline-app ended with {p.returncode}\n{p.stderr[-2000:]}")
    lit = [int(m[1]) for m in re.finditer(r"^(?:clipeditor|filedialog|speech) preview frame \d+ lit (\d)", p.stdout, re.M)]
    plays = [os.path.basename(m[2]) if m[1] == "1" else None for m in re.finditer(r"^browserpreview .* playing (\d) .* plays \[([^\]]*)\]", p.stdout, re.M)]
    return lit, plays


# The clip editor's Play button (the Tracker's clip page draws the same state).
lit, plays = run("clip", f"6 clipeditor dbl 70\n20 clipeditor preview\n22 previewfile {B}\n30 clipeditor preview\n32 browser preview\n"
                 "34 clipeditor preview click\n40 clipeditor preview\n42 browser preview\n44 clipeditor preview click\n50 clipeditor preview\n52 browser preview\n")
check(len(lit) == 6 and len(plays) == 3, f"clip: all readings are there {lit} {plays}")
lit, plays = (lit + [-1] * 6)[:6], (plays + ["?"] * 3)[:3]
check(plays[0] == "B.wav" and lit[1] == 0, f"clip: its button is not lit while another preview plays {lit[1]}")
check(plays[1] == "" and lit[3] == 1, f"clip: pressed then, it plays the clip and is lit {plays[1]!r} {lit[3]}")
check(plays[2] is None and lit[5] == 0, f"clip: pressed again, it stops {plays[2]!r} {lit[5]}")

# The file dialog: a sound that ended by itself, then another one's preview.
pre = f"4 filedialog open\n10 filedialog go {out}/lib\n"
lit, plays = run("dialog", pre + "20 filedialog preview Short.wav click\n70 browser preview\n71 filedialog preview Short.wav\n"
                 "72 filedialog preview A.wav click\n78 filedialog preview A.wav\n80 browser preview\n"
                 f"82 previewfile {B}\n88 filedialog preview A.wav\n90 filedialog preview A.wav click\n96 browser preview\n")
check(len(lit) == 6 and len(plays) == 3, f"file dialog: all readings are there {lit} {plays}")
lit, plays = (lit + [-1] * 6)[:6], (plays + ["?"] * 3)[:3]
check(plays[0] is None and lit[1] == 0, f"file dialog: a sound that has ended is not shown as playing {lit[1]}")
check(plays[1] == "A.wav" and lit[3] == 1, f"file dialog: one that plays is {lit[3]}")
check(lit[4] == 0, f"file dialog: nor once another preview replaced it {lit[4]}")
check(plays[2] == "A.wav", f"file dialog: one click plays it again {plays[2]!r}")
lit, plays = run("dialog_close", pre + f"20 filedialog preview A.wav click\n30 previewfile {B}\n40 key escape\n50 browser preview\n")
check(plays == ["B.wav"], f"file dialog: closing it does not stop a preview started elsewhere {plays}")
lit, plays = run("dialog_own", pre + "20 filedialog preview A.wav click\n40 key escape\n50 browser preview\n")
check(plays == [None], f"file dialog: closing it stops its own {plays}")

# Speech: its button and its line follow its own sound, not the clock.
text = "one two three four five six seven eight nine ten eleven twelve thirteen fourteen"
lit, plays = run("speech", f"4 speech\n10 speech natural \"{text}\" preview\n20 speech lit\n21 previewfile {B}\n26 speech lit\n28 browser preview\n")
check(len(lit) == 2 and lit[0] == 1, f"speech: its button is lit while it speaks {lit}")
check(lit[1:] == [0] and plays == ["B.wav"], f"speech: not once another preview replaced it {lit} {plays}")

# Three editors with a Stop of their own: each plays its sound, the browser's preview takes over, then they stop or close.
def press(frame, item):
    return f"{frame} atitem \"{item}\"\n{frame + 2} down 0\n{frame + 4} up 0\n"


def stops(tag, name, at, start, end, args=(), extra={}):
    look = "browser preview\n"
    plays = run(tag, start + f"{at} {look}{at + 2} previewfile {B}\n{at + 8} {look}" + end(at + 10) + f"{at + 24} {look}", args, extra)[1]
    check(len(plays) == 3 and plays[0] == "", f"{name}: it plays its own sound {plays}")
    check(plays[1:] == ["B.wav", "B.wav"], f"{name}: its Stop leaves another preview playing {plays}")
    plays = run(tag + "_own", start + f"{at} {look}" + end(at + 1) + f"{at + 12} {look}", args, extra)[1]
    check(plays == ["", None], f"{name}: and stops its own {plays}")


# (Loupe's Tools menu > Scripts > Normalize to level over its whole four-second demo loop.)
stops("script", "Loupe's script window", 106, "20 move 523 146\n22 down 0\n24 up 0\n" "34 atitem \"Scripts\"\n" + press(62, "Normalize to level...") + press(100, "Play preview"),
      lambda f: press(f, "Stop"), ("--plugin", "gl.edison"), {"GRIDLINE_EDISON_DEMO": "1", "GRIDLINE_EDISON_STATE": "nosel"})
stops("s2m", "Sample to MIDI", 56, "10 s2m open 70\n30 s2m wait\n" + press(50, "Play source"), lambda f: f"{f} s2m close\n")
hits(out + "/lib/Break 96.wav")
selt = {"GRIDLINE_SELTMANN_TRACE": "1", "GRIDLINE_SELTMANN_DEMO": out + "/lib/Break 96.wav"}
run("cards", "20 waitfor seltmann-ready 120\n40 browser preview\n", ("--plugin", "gl.seltmann"), selt)
card = re.findall(r'^seltmann: card "[^"]*" (\d+) (\d+)', pathlib.Path(out, "cards.out").read_text(), re.M)
check(bool(card), "Seltmann: its layout cards are there")
if card:  # (a card held plays its layout; let go, it stops)
    stops("selt", "Seltmann", 130, f"20 waitfor seltmann-ready 120\n40 move {' '.join(card[0])}\n44 down 0\n", lambda f: f"{f} up 0\n",
          ("--plugin", "gl.seltmann"), selt)

# Nobody stops "whatever plays": App::stopPreview (the browser's own button and the like) is the one place that may.
bare = []
for p in sorted(pathlib.Path(src, "src").rglob("*.cpp")):
    for i, line in enumerate(p.read_text(encoding="utf-8").splitlines(), 1):
        if re.search(r"engine\.preview\(nullptr\)", line) and p.name != "App.cpp":
            bare.append(f"{p.relative_to(src)}:{i}")
check(not bare, "no editor stops a preview without asking whether it is its own " + " ".join(bare))

print(f"{failed} failed")
sys.exit(1 if failed else 0)
