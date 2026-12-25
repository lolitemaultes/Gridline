#!/usr/bin/env python3
# Gridline - K-612 / K-627: the preview's panel in the real app (hidden, isolated config and HOME, SDL's dummy audio driver), narrow in
# the Browser and wide in the file dialog, by real clicks and keys:
#   - the play button starts and stops; a click in the waveform with the song stopped goes to exactly that point at once;
#   - with the song playing and Sync on the click waits: a mark at the sound's own beat, the sound goes on, then it is there;
#   - another click moves the mark, a click on the mark takes it back, Esc takes back the jump first and stops the sound second;
#   - the waveform by the keys; Right on the sound's row plays and stops; the volume; "In the song" / "Original".
#   k627_preview_panel_app.py <gridline-app> <song.gridline.json> <out dir>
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
LIB = OUT + "/lib"
os.makedirs(LIB)
failed = 0


def check(cond, name):
    global failed
    failed += 0 if cond else 1
    print(("ok - " if cond else "FAIL - ") + name, flush=True)


def loop(path, bpm, beats, rate=22050):
    n = int(round(rate * 60 / bpm))
    data = b"".join(struct.pack("<h", int(20000 * max(0.0, 1 - i / 3000) ** 2 * math.sin(i * 0.05 * (1 + b % 3)))) for b in range(beats) for i in range(n))
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16) + b"data" + struct.pack("<I", len(data)) + data)


BEATS = 64  # (long: the sound must not come round while a slow machine looks at it)
SOUND = LIB + "/Loop 124 bpm.wav"
loop(SOUND, 124, BEATS)
with open(DEMO) as f:
    song = json.load(f)
song["channels"].insert(0, {"color": 5219296, "gain": 0.8, "id": 60, "mixerTrack": 0, "muted": False, "name": "Take", "pan": 0, "pitch": 0,
                            "plugin": {"type": "gl.sampler", "data": SOUND, "params": []}})
for k in range(3):
    song["playlist"].insert(0, {"id": 70 + k, "kind": "audio", "source": 60, "track": 7, "start": 3072 * k, "length": 1536, "pattern": 0, "gain": 1.0})
song["nextId"] = max(100, song["nextId"])
with open(OUT + "/song.gridline.json", "w") as f:
    json.dump(song, f)


def run(tag, script, sync=1, quant=3, scale=1, layout="studio", theme="dark", extra=()):
    cfg = OUT + "/cfg_" + tag
    os.makedirs(cfg + "/gridline")
    with open(cfg + "/gridline/settings.json", "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": layout, "theme.mode": theme, "ui.darkTheme": theme == "dark"}}, f)
    script = f"5 toasts clear\n6 browser preview sync {sync}\n7 browser preview quant {quant}\n" + script
    with open(f"{OUT}/{tag}.txt", "w") as f:
        f.write(script)
    last = max(int(line.split()[0]) for line in script.splitlines())
    env = dict(os.environ, HOME=cfg, GRIDLINE_CONFIG_HOME=cfg, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1")
    p = subprocess.run([APP, OUT + "/song.gridline.json", "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", f"{1440 * scale}x{900 * scale}", "--ui-scale", str(scale), "--frames",
                        str(last + 4), "--dev-input", f"{OUT}/{tag}.txt", *extra], env=env, capture_output=True, text=True, timeout=600)
    with open(f"{OUT}/{tag}.out", "w") as f:
        f.write(p.stdout + "\n---- stderr ----\n" + p.stderr)
    if p.returncode:
        sys.exit(f"FAIL - {tag}: gridline-app ended with {p.returncode}\n{p.stderr[-2000:]}")
    for m in re.finditer(r"^previewat .* not shown", p.stdout, re.M):
        check(False, f"{tag}: {m[0]}")
    out = []
    for m in re.finditer(r"^previewpanel frame (\d+): (\w+) height (\d+) width (\d+) state (\w+) pos (\S+) queued (\d) at (\S+) fill (\S+) beats (\S+) wave (\S+) (\S+) (\S+) (\S+) lines (\d+) switch (\S+) (\S+) says \[(.*?)\] elsewhere \[(.*?)\] shows \[(.*)\]", p.stdout, re.M):
        out.append({"frame": int(m[1]), "kind": m[2], "state": m[5], "pos": float(m[6]), "queued": m[7] == "1", "at": float(m[8]), "beats": float(m[10]), "says": m[18], "elsewhere": m[19], "shows": m[20],
                    "wave": [float(m[k]) for k in range(11, 15)], "lines": int(m[15]), "switch": (float(m[16]), float(m[17]))})
    return out, p.stdout


class Script:
    """Lines at rising frames: click(part, dx), look(), wait(seconds), and so on."""

    def __init__(self, where):
        self.where, self.f, self.t, self.names = where, 60, "", []
        if where == "browser":
            self.t = f"10 layout open Browser\n12 browser addtab \"{LIB}\"\n40 browser select \"{SOUND}\"\n"
        else:
            self.t = f"10 filedialog sounds \"{LIB}\"\n40 filedialog select \"{os.path.basename(SOUND)}\"\n"

    def line(self, text, step=2):
        self.t += f"{self.f} {text}\n"
        self.f += step
        return self

    def click(self, part, dx=0):
        return self.line(f"previewat {self.where} {part} {dx}", 3).line("down 0").line("up 0", 3)

    def key(self, k):
        return self.line("key " + k, 4)

    def wait(self, seconds):
        return self.line(f"waitfor never {seconds}")

    def bar(self):  # just after the next bar has begun (never at once, in the bar it is in: a quiet machine was that quick)
        return self.line("forget bar").line("waitfor bar 12")

    # The song plays and the sound with it, from its next bar on. All of it goes by bars, never by seconds: a wait of 2.4 s took a busy
    # machine 20. At 44 BPM a bar gives the clicks 5.5 s.
    def in_time(self):
        return self.line("tempo 44").line("key space", 6).click("play").bar().wait(0.1)

    def look(self, name):
        self.names.append(name)
        return self.line("browser preview panel" if self.where == "browser" else "filedialog panel")


def picture(path):
    """A dev shot (PPM): the colour at a pixel, and a box's."""
    with open(path, "rb") as f:
        data = f.read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    w, at = int(m[1]), m.end()
    return lambda x, y: tuple(data[at + 3 * (int(y) * w + int(x)):at + 3 * (int(y) * w + int(x)) + 3])


def near(a, b, tol):
    return abs(a - b) <= tol


beat = 1.0 / BEATS
HALF = BEATS // 2  # (at 44 BPM a loop of 124 counts in half time)
for where, kind in (("browser", "narrow"), ("dialog", "wide")):
    def go(tag, s, **kw):
        got, text = run(f"{where}_{tag}", s.t, **kw)
        check(len(got) == len(s.names), f"{where} {tag}: all readings are there ({len(got)} of {len(s.names)})")
        blank = {"kind": "", "state": "", "pos": -9.0, "queued": False, "at": -9.0, "beats": 0.0, "says": "", "elsewhere": "", "shows": "", "wave": [], "lines": 0, "switch": (0, 0)}
        return {n: (got[i] if i < len(got) else blank) for i, n in enumerate(s.names)}, text

    far = 75 if where == "browser" else 160
    # The song stopped.
    s = Script(where).look("rest").click("play").wait(0.4).look("on").click("wave", 20).look("jump").click("play").look("off")
    r, text = go("free", s)
    check(r["rest"]["kind"] == kind and r["rest"]["state"] == "idle", f"{where}: the {kind} panel is there, silent {r['rest']}")
    check(near(r["rest"]["beats"], BEATS, 0.01), f"{where}: it knows the sound's {BEATS} beats ({r['rest']['beats']})")
    check(r["on"]["state"] == "playing" and 0 <= r["on"]["pos"] < 0.4, f"{where}: its button plays the sound from its start {r['on']}")
    check(r["jump"]["state"] == "playing" and not r["jump"]["queued"] and 0.5 < r["jump"]["pos"] < 0.75, f"{where}: a click goes there at once {r['jump']}")
    check(r["off"]["state"] == "idle", f"{where}: its button stops it {r['off']}")

    # The song playing, Sync on, on the next bar.
    play = lambda: Script(where).in_time()
    s = play().look("on").bar().click("wave", 20).look("queued").click("wave", -30).look("moved").line("waitfor preview-jumped 20").look("there")
    r, text = go("time", s)
    check(r["on"]["state"] == "playing", f"{where}: in time it plays {r['on']}")
    q = r["queued"]
    check(q["queued"] and near(q["at"] * HALF, round(q["at"] * HALF), 0.01) and q["at"] > 0.5, f"{where}: a click waits, at a beat of the sound {q}")
    check(q["state"] == "playing" and 0 <= q["pos"] < q["at"], f"{where}: ... and the sound goes on where it was {q}")
    m = r["moved"]
    check(m["queued"] and 0.2 < m["at"] < 0.5 and near(m["at"] * HALF, round(m["at"] * HALF), 0.01), f"{where}: another click moves the mark {m}")
    t = r["there"]
    check(not t["queued"] and t["state"] == "playing" and m["at"] - beat < t["pos"] < m["at"] + 6 * beat, f"{where}: on the bar it is there {t}")

    # The same in plain time, a bar of the loop to a bar of the song (124 BPM both): the place it will jump to, read from the frames
    # right after the click, not after a wait.
    s = Script(where).line("key space", 6).click("play").bar().wait(0.1).bar().line(f"previewat {where} wave 20", 3).line("down 0").line("up 0", 1)
    for k in range(6):
        s.line("browser preview panel" if where == "browser" else "filedialog panel", 1)
    got, text = run(f"{where}_plain", s.t)
    q = next((g for g in got if g["queued"]), None)
    check(len(got) == 6 and q is not None and near(q["beats"], BEATS, 0.01) and near(q["at"] * BEATS, round(q["at"] * BEATS), 0.01) and near(q["at"], 0.5 + 20 / (q["wave"][2] - q["wave"][0]), beat),
          f"{where}: at the loop's own tempo the click waits at the nearest of its {BEATS} beats {q or got}")

    s = play().bar().click("wave", far).look("queued").click("mark").look("taken").bar().wait(0.1).look("same")
    s.bar().click("wave", far).look("again").key("escape").look("esc1").key("escape").look("esc2")
    r, text = go("back", s)
    check(r["queued"]["queued"] and not r["taken"]["queued"], f"{where}: a click on the mark takes it back {r['taken']}")
    check(r["same"]["state"] == "playing" and r["queued"]["pos"] < r["same"]["pos"] < r["queued"]["at"] - 6 * beat, f"{where}: ... and nothing jumps {r['same']}")
    check(r["again"]["queued"] and not r["esc1"]["queued"] and r["esc1"]["state"] == "playing", f"{where}: Esc takes the jump back and the sound goes on {r['esc1']}")
    check(r["esc2"]["state"] == "idle", f"{where}: Esc again stops it {r['esc2']}")
    if where == "dialog":
        check(r["esc2"]["shows"].startswith("file:"), "dialog: ... and the dialog is still there")

    s = play().bar().click("wave", 20).look("queued").line("key space", 6).look("stopped")
    r, text = go("stop", s, quant=0)
    q = r["queued"]  # (a slow machine sees it only after the next eighth: then it is there already)
    there = not q["queued"] and q["state"] == "playing" and 0.5 < q["pos"] < 0.7
    check(there or q["queued"] and near(q["at"] * HALF * 2, round(q["at"] * HALF * 2), 0.02), f"{where}: at 1/8 the mark is at an eighth, or the sound there {q}")
    check(not r["stopped"]["queued"], f"{where}: stopping the song drops the queued jump {r['stopped']}")

# A sound of the song, started elsewhere: the Browser's panel shows it, as the song plays it or as the file is, and gives the way back.
s = Script("browser").line("preview play channel:60").wait(0.4).look("song").click("song1").wait(0.3).look("file").click("play").wait(0.1).look("ended").click("play").wait(0.4).look("again").click("play")
s.click("back").look("back").line("preview play channel:60").wait(0.3).click("close").look("closed")
got, text = run("elsewhere", s.t, sync=0)
r = dict(zip(s.names, got))
check(len(got) == 6, f"a sound of the song: all readings are there ({len(got)})")
if len(got) == 6:
    check(r["song"]["shows"] == "channel:60" and r["song"]["elsewhere"] == "playlist" and r["song"]["state"] == "playing", f"it is shown and plays {r['song']}")
    check(r["file"]["shows"] == "channel:60" and r["file"]["state"] == "playing" and near(r["file"]["beats"], BEATS, 0.01), f"\"Original\" plays the file {r['file']}")
    check(r["ended"]["shows"] == "channel:60" and r["ended"]["state"] == "idle", f"stopped, it stays there {r['ended']}")
    check(r["again"]["shows"] == "channel:60" and r["again"]["elsewhere"] == "playlist" and r["again"]["state"] == "playing", f"Play in the panel plays that sound again and stays with it {r['again']}")
    check(r["back"]["shows"].startswith("file:") and r["back"]["elsewhere"] == "", f"\"Back to selected\" shows the selected file {r['back']}")
    check(r["closed"]["shows"].startswith("file:"), f"... and so does the close mark {r['closed']}")

# The keys: a click on the sound's row plays it, another stops it, Right plays and stops it; the waveform's by Tab.
s = Script("browser").line("browser rows on", 4).line("browser rows")
text = run("rows_where", s.t)[1]
row = re.search(r'^  row "[^"]*" x (\S+) (\S+) y (\S+) (\S+) path ' + re.escape(SOUND), text, re.M)
check(bool(row), "the sound has its row in the list")
x, y = ((float(row[1]) + float(row[2])) / 2, (float(row[3]) + float(row[4])) / 2) if row else (0, 0)
s = Script("browser").line(f"move {x} {y}", 3).line("down 0").line("up 0", 40).wait(0.3).look("clicked")
s.line("down 0").line("up 0", 40).look("again").key("right").wait(0.3).look("right").key("right").look("right2")
got, text = run("rows", s.t, sync=0)
states = [g["state"] for g in got]
check(states == ["playing", "idle", "playing", "idle"], f"a row by click, click, Right, Right {states}")

# The waveform and the volume by the keys alone, as a screen reader's focus or Tab reaches them: Right / Left by a beat, Home / End, Enter
# goes there at once with the song stopped and waits for the bar in time; Enter on the mark's own place takes the jump back.
for where in ("browser", "dialog"):
    s = Script(where).line("a11y tree on", 6).line(f"a11y tree dump {OUT}/keys_{where}.tree", 4)
    run(f"{where}_tree", s.t)
    with open(f"{OUT}/keys_{where}.tree") as f:
        nodes = [line.rstrip("\n").split("\t") for line in f if line.count("\t") >= 4]
    ids = {k: next((n[1] for n in nodes if n[2] == "slider" and n[3].startswith(t)), "") for k, t in (("wave", "Waveform of "), ("volume", "Preview volume"))}
    check(all(ids.values()), f"{where}: the waveform and the volume are sliders with a name {ids}")
    wave = next((n[4] for n in nodes if n[1] == ids["wave"]), "")
    check(wave == "0:00.0 of 0:30.9, beat 1", f"{where}: the waveform says where it stands ({wave})")
    if where == "dialog":
        continue  # (keyboard focus walks panes, not dialogs)

    s = Script(where).line("a11y tree on", 6).line(f"a11y tree focus {ids['wave']}", 6)
    find = f"a11y tree find {ids['wave']}"
    for _ in range(3):
        s.key("right")
    s.key("left").line(find, 4).key("enter").wait(0.1).look("third").key("end").line(find, 4).key("home").line(find, 4).key("enter").wait(0.1).look("home").key("pageup").line(find, 4).key("enter").wait(0.1).look("page")
    got, text = run(f"{where}_keys", s.t, sync=0)
    ok = len(got) == 3
    said = re.findall(r"^A11Y_TREE node id=\S+ role=slider .*?value=(.*?) states=", text, re.M)
    check(ok and got[0]["state"] == "playing" and 2 * beat <= got[0]["pos"] < 0.5, f"{where}: Right, Right, Right, Left, Enter: from the third beat {got[:1]}")
    check(len(said) == 4 and said[0].endswith("beat 3") and said[1].endswith(f"beat {BEATS}") and said[2].endswith("beat 1"), f"{where}: the arrows go by a beat, End to the last one, Home to the first {said}")
    check(ok and 0 <= got[1]["pos"] < 0.5, f"{where}: Home, Enter: from the start {got[1:2]}")
    check(ok and 4 * beat <= got[2]["pos"] < 0.5, f"{where}: Page Up, Enter: from four beats on {got[2:3]}")

    s = Script(where).in_time().line("a11y tree on", 6).line(f"a11y tree focus {ids['wave']}", 6).key("end")
    s.bar().key("enter").look("queued").key("enter").look("taken")
    got, text = run(f"{where}_keys_time", s.t)
    ok = len(got) == 2
    check(ok and got[0]["queued"] and near(got[0]["at"], (HALF - 1) / HALF, 0.001), f"{where}: in time Enter waits for the bar {got[:1]}")
    check(ok and not got[1]["queued"] and got[1]["state"] == "playing", f"{where}: ... and Enter again takes it back {got[1:2]}")

    s = Script(where).line("a11y tree on", 6).line(f"a11y tree focus {ids['volume']}", 6).key("left").key("left").line(f"a11y tree dump {OUT}/volume_{where}.tree", 4)
    run(f"{where}_volume", s.t)
    with open(f"{OUT}/volume_{where}.tree") as f:
        now = next((line.split("\t")[4] for line in f if line.count("\t") >= 4 and line.split("\t")[1] == ids["volume"]), "")
    check(re.fullmatch(r"\d+%", now) is not None and int(now[:-1]) < 100, f"{where}: Left turns the preview's volume down ({now})")

# A screen reader sets both sliders, in the Browser and in the window that opens sounds (its request comes in as `a11y tree set`).
for where in ("browser", "dialog"):
    with open(f"{OUT}/keys_{where}.tree") as f:
        nodes = [line.rstrip("\n").split("\t") for line in f if line.count("\t") >= 4]
    ids = {k: next((n[1] for n in nodes if n[2] == "slider" and n[3].startswith(t)), "?") for k, t in (("wave", "Waveform of "), ("volume", "Preview volume"))}
    s = Script(where).line("a11y tree on", 6).line(f"a11y tree set {ids['wave']} 15.5", 1)
    for k in range(8):  # (the player's own place, from the first frame it plays on)
        s.line("browser preview panel" if where == "browser" else "filedialog panel", 1)
    s.line(f"a11y tree set {ids['volume']} 40", 6)
    s.line(f"a11y tree dump {OUT}/set_{where}.tree", 4)
    got, text = run(f"{where}_set", s.t, sync=0)
    first = next((g for g in got if g["state"] == "playing" and g["pos"] >= 0), None)
    check(len(got) == 8 and first is not None and 0.49 < first["pos"] < 0.53, f"{where}: the waveform set to 15.5 s plays from there {first or got}")
    with open(f"{OUT}/set_{where}.tree") as f:
        now = next((line.split("\t")[4] for line in f if line.count("\t") >= 4 and line.split("\t")[1] == ids["volume"]), "")
    check(now == "40%", f"{where}: the volume set to 40 is 40 % ({now})")

# The wide one stands still: the same waveform and height for a short name, a long one and nothing selected.
LONG = "Shaker_long-name_for_the_second_verse_and_the_bridge_that_never_seems_to_end_take_two_dry_and_a_little_longer_still 100 bpm.wav"
shutil.copy(SOUND, LIB + "/K.wav")
shutil.copy(SOUND, LIB + "/" + LONG)
t = f"10 filedialog sounds \"{LIB}\"\n40 filedialog panel\n42 filedialog select \"K.wav\"\n60 filedialog panel\n62 filedialog select \"{LONG}\"\n80 filedialog panel\n"
got, text = run("still", t)
waves = [g["wave"] for g in got]
check(len(got) == 3 and got[0]["state"] == "none" and waves[0] == waves[1] == waves[2] and waves[0][2] - waves[0][0] > 200, f"wide: nothing, a short name and a long one: the waveform's edges stay {waves}")
heights = re.findall(r"wide height (\d+)", text)
check(len(heights) == 3 and len(set(heights)) == 1, f"wide: ... and so does its height {heights}")
check(len(got) == 3 and got[2]["lines"] == 2, "wide: a name that does not end takes two lines")

# The narrow one's name goes up to the close mark before it breaks: this one fits on one line at the Browser's own width.
shutil.copy(SOUND, LIB + "/Dusty break 124 bpm.wav")
got, text = run("oneline", f"10 layout open Browser\n12 browser addtab \"{LIB}\"\n40 browser select \"{LIB}/Dusty break 124 bpm.wav\"\n60 browser preview panel\n")
check(len(got) == 1 and got[0]["lines"] == 1, f"narrow: a name that fits before the close mark stays on one line {got}")

# Colours: the waveform has one, played or not; the stop mark has one, on the button and in the row; the Tracker's switches are square.
for scale in (1, 2):
    s = Script("browser").line("browser rows on", 4).line("browser rows").click("wave", -60).wait(0.1).line("previewat browser play").line("move 700 400").wait(0.1).line(f"shot \"{OUT}/one_{scale}.ppm\"").look("one")
    got, text = run(f"one_{scale}", s.t, sync=0, scale=scale)
    at = picture(f"{OUT}/one_{scale}.ppm")
    g = got[0]
    x0, y0, x1, y1 = [v * scale for v in g["wave"]]
    blue = {c for y in range(int(y0) + 3 * scale, int(y1) - 3 * scale) for x in range(int(x0) + 3 * scale, int(x1) - 3 * scale) for c in [at(x, y)] if c[2] > c[0] + 40}
    check(0.05 < g["pos"] < 0.9 and len(blue) == 1, f"{scale}00 %: the waveform has one colour before and after the playhead {sorted(blue)[:4]}")
    p = re.search(r"^previewat frame \d+: play at (\S+) (\S+)", text, re.M)
    row = re.search(r'^  row "[^"]*" x (\S+) (\S+) y (\S+) (\S+) path ' + re.escape(SOUND), text, re.M)
    ink = at(float(p[1]) * scale, float(p[2]) * scale)
    ry = (float(row[3]) + float(row[4])) / 2 * scale
    marks = [x for x in range(int(float(row[1]) * scale), int(float(row[1]) * scale) + 60 * scale) if at(x, ry) == ink]
    check(max(ink) - min(ink) > 60 and len(marks) >= 5 * scale, f"{scale}00 %: the button's stop mark and the row's have one colour {ink} ({len(marks)} px in the row)")
    for theme in ("dark", "light"):
        s = Script("browser").line("previewat browser options").line("down 0").line("up 0", 6).line("move 700 400").wait(0.1).line(f"shot \"{OUT}/square_{scale}_{theme}.ppm\"").look("one")
        got, text = run(f"square_{scale}_{theme}", s.t, scale=scale, layout="tracker", theme=theme)
        at = picture(f"{OUT}/square_{scale}_{theme}.ppm")
        x, y = [round(v * scale) for v in got[0]["switch"]]
        check(x > 0 and at(x, y) == at(x + 12 * scale, y) != at(x - 2 * scale, y - 2 * scale), f"{scale}00 % {theme}, Tracker: the switch is square to its corner {at(x, y)} {at(x + 12 * scale, y)}")

# The line that marks a text to click ("Back to selected") is there in every look: 3 to 1 against the panel, as a control's edge.
def light(c):
    return sum(w * (v / 3294.6 if v <= 10 else ((v / 255 + 0.055) / 1.055) ** 2.4) for w, v in zip((0.2126, 0.7152, 0.0722), c))


for layout in ("studio", "tracker"):
    for theme in ("dark", "light"):
        s = Script("browser").line("preview play channel:60").wait(0.4).line("previewat browser back", 6).line("move 700 400").wait(0.1).line(f"shot \"{OUT}/link_{layout}_{theme}.ppm\"").look("link")
        got, text = run(f"link_{layout}_{theme}", s.t, sync=0, layout=layout, theme=theme)
        at, p = picture(f"{OUT}/link_{layout}_{theme}.ppm"), re.search(r"^previewat frame \d+: back at (\S+) (\S+)", text, re.M)
        x, y = float(p[1]), float(p[2])
        ground = at(x, y + 14)
        rows = [at(x, y + k) for k in range(5, 12) if len({at(x + d, y + k) for d in range(-20, 21)}) == 1 and at(x, y + k) != ground]
        ratio = max([(max(light(c), light(ground)) + 0.05) / (min(light(c), light(ground)) + 0.05) for c in rows] or [0])
        check(ratio >= 3, f"{layout}, {theme}: the line under a text to click stands out {ratio:.2f}")

# A real "Load" button's window: a .wave file is listed, previews and opens there.
WAVE = LIB + "/Old ending.wave"
shutil.copy(SOUND, WAVE)
grain = ("--plugin", "gl.grainscan")
run("wave_where", f"20 a11y tree on\n26 a11y tree dump {OUT}/load.tree\n", extra=grain)
load = [r.split("\t") for r in open(OUT + "/load.tree") if re.search(r"^[^\t]*\tchannelSettings\[#channel:\d+\]/load\tbutton\t", r)]
check(len(load) == 1, f"the instrument has its Load button ({len(load)})")
if load:
    x0, y0, x1, y1 = [float(v) for v in load[0][-1].split(",")]
    s = f"20 move {(x0 + x1) / 2} {(y0 + y1) / 2}\n23 down 0\n25 up 0\n34 filedialog go \"{LIB}\"\n44 filedialog select \"{os.path.basename(WAVE)}\"\n48 filedialog state\n50 previewat dialog play\n53 down 0\n55 up 0\n56 waitfor never 0.4\n" \
        f"57 filedialog panel\n60 filedialog accept\n66 a11y tree on\n72 a11y tree dump {OUT}/loaded.tree\n"
    got, text = run("wave", s, sync=0, extra=grain)
    check(os.path.basename(WAVE) in text, "a .wave file is in the window's list")
    check(len(got) == 1 and got[0]["shows"] == "file:" + WAVE and got[0]["state"] == "playing", f"it previews there {got}")
    done = ["undoLoadSample" in open(OUT + "/" + n).read() for n in ("load.tree", "loaded.tree")]
    check(done == [False, True], f"and it opens in the instrument (Undo load sample, before and after: {done})")

# Right opens and closes what it did: a folder unfolds by it, nothing plays.
os.makedirs(LIB + "/Sub")
shutil.copy(SOUND, LIB + "/Sub/In here.wav")
s = Script("browser").line("browser rows on", 4).line("browser rows")
text = run("folder_where", s.t)[1]
row = re.search(r'^  row "[^"]*" x (\S+) (\S+) y (\S+) (\S+) path ' + re.escape(LIB + "/Sub") + "$", text, re.M)
check(bool(row), "a folder in the list has its row")
if row:
    x, y = float(row[1]) + 60, (float(row[3]) + float(row[4])) / 2
    s = Script("browser").line(f"move {x} {y}", 3).line("down 0").line("up 0", 40).line("browser tree", 4).key("left").line("browser tree", 4).key("right").line("browser tree", 4).look("quiet")
    got, text = run("folder", s.t, sync=0)
    opened = [bool(re.search(r"folder 0 open 0 path " + re.escape(LIB + "/Sub/In here.wav") + "$", part, re.M)) for part in text.split("browsertree frame")[1:]]
    check(opened[-2:] == [False, True] and got[0]["state"] != "playing", f"Right on a closed folder opens it, as before, and plays nothing {opened}")

# A sound that has its start to come says what it waits for: the bar, or the part of it chosen under "Start on next".
for where in ("browser", "dialog"):
    for quant, words in ((3, "Waits for the bar"), (2, "Waits for the next 1/2")):
        # (the song runs on real time: on a busy machine the look can come after the start; then once more, clicked elsewhere in the bar)
        for wait in (0.2, 0.5, 0.8, 1.1):
            s = Script(where).line("tempo 44").key("space").wait(wait).click("play").look("waits").bar().wait(0.1).look("on").key("space")
            got, text = run(f"{where}_waits{quant}_{wait}", s.t, quant=quant)
            if len(got) != 2 or got[0]["state"] != "playing" or got[0]["says"]: break
        check(len(got) == 2 and got[0]["state"] == "waiting" and got[0]["says"] == words, f"{where}: before its start it says \"{words}\" {got[:1]}")
        check(len(got) == 2 and got[1]["state"] == "playing" and got[1]["says"] == "", f"{where}: ... and nothing once it plays {got[1:]}")

# Sync is there once: with the options open the Browser has one switch for it, in the panel, and no button under the list.
s = Script("browser").line("a11y tree on", 2).line("browser preview options 1", 8).line(f"a11y tree dump {OUT}/sync.tree", 4)
run("sync", s.t)
with open(f"{OUT}/sync.tree") as f:
    nodes = [line.rstrip("\n").split("\t") for line in f if line.count("\t") >= 4]
check(any(n[1] == "browser/addFolder" for n in nodes) and not any(n[1] == "browser/sync" for n in nodes), "the row under the Browser's list has no Sync button")
hints = [n for n in nodes if n[1].startswith("browser/") and any("Tempo sync: previews" in v for v in n)]
check(len(hints) == 1, f"Sync is once in the Browser, in the panel's options {hints}")

print(f"{failed} failed")
sys.exit(1 if failed else 0)
