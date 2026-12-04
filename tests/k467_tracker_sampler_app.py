#!/usr/bin/env python3
# Gridline - K-467: the Tracker Sampler's plugin window in Studio, Smooth and Clips (the user's pick, option B:
# the entry rail and two pages). In the real app (hidden, an isolated config folder and HOME, SDL's dummy audio
# driver, no plugin scan), with the real pointer:
#   A. (each of Studio, Smooth, Clips) a click on a rail row picks that entry; a click on a page tab switches page;
#      a loop point dragged on the waveform, a volume envelope point dragged and a key-map zone dragged are each
#      ONE undo step, and each is heard: a held key's voice wraps inside the new loop, the key given to another
#      entry plays that entry, the envelope dragged to silence makes the held key silent;
#   B. every one of the 126 INVENTORY rows is offered by the editor (the right-click entry menu too), except the
#      two that live in the Tracker layout only (116, the Files page; 118, Convert to Tracker Sampler);
#   C. the Tracker layout keeps its classic editor: the plugin window there never draws the rail and pages;
#   D. state: the edited instrument saved, reopened and saved again keeps the same bytes; an instrument with
#      empty (old) state opens and loads a sample; the edits survive an .xm export and import (gridline CLI).
#   python3 k467_tracker_sampler_app.py <gridline-app> <gridline cli> <test_song.gridline.json> <out dir>
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import wave

APP, CLI, DEMO, OUT = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
failures = []
passed = 0


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
        print("ok " + msg)
    else:
        failures.append(msg)
        print("FAIL: " + msg)


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
LIB = os.path.join(OUT, "lib")
os.makedirs(LIB)


def make_wav(path, seconds, freq, decay):
    rate = 22050
    n = int(rate * seconds)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        frames = bytearray()
        for i in range(n):
            v = 0.6 * math.sin(2 * math.pi * freq * i / rate) * math.exp(-decay * i / rate)
            frames += struct.pack("<h", int(max(-1.0, min(1.0, v)) * 32000))
        w.writeframes(bytes(frames))


BASS, KICK = os.path.join(LIB, "Bass.wav"), os.path.join(LIB, "Kick.wav")
make_wav(BASS, 1.0, 220.0, 0.0)  # steady: the loop and the envelope are heard against a constant sound
make_wav(KICK, 0.4, 70.0, 4.0)

DUMP = re.compile(r"tsam frame \d+ tag t(\d+): drawn (\d) page (\d) entry (\d+) used (\d) loop (\d+) (-?\d+) (-?\d+) .*? vol \[([^\]]*)\] .*? map (\w+) .*? taps([^p]*) pos (\d+) undo \"([^\"]*)\"")


def dumps(out):
    d = {}
    for m in DUMP.finditer(out):
        taps = [tuple(int(x) for x in t.split(":")) for t in m.group(11).split()]
        d[int(m.group(1))] = {"drawn": int(m.group(2)), "page": int(m.group(3)), "entry": int(m.group(4)), "used": int(m.group(5)),
                              "loop": (int(m.group(6)), int(m.group(7)), int(m.group(8))), "vol": m.group(9), "map": m.group(10), "taps": taps,
                              "pos": int(m.group(12)), "undo": m.group(13)}
    return d


def sound(out):
    return {int(m.group(1)): float(m.group(2)) for m in re.finditer(r"sound frame (\d+): peak ([0-9.]+)", out)}


def run(tag, layout, script, frames, song=None, extra=None, size="1440x900"):
    cfg = os.path.join(OUT, "cfg_" + tag)
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    vals = {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": layout}
    if layout == "tracker":
        vals.update({"keys.profile": "tracker", "ui.menuStyle": "tracker"})
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": vals}, f)
    if song is None:
        song = os.path.join(OUT, tag + ".gridline.json")
        shutil.copyfile(DEMO, song)
    sp = os.path.join(OUT, tag + ".txt")
    script = re.sub(r"^(\d+) tsam dump$", r"\1 tsam dump t\1", script, flags=re.M)  # each dump tagged by its script frame
    with open(sp, "w") as f:
        f.write(script)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, "home"), GRIDLINE_PLUGIN_WINDOW_SIZE="1", GRIDLINE_EDITOR_GEO="1")
    args = [APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", size, "--dev-input", sp, "--frames", str(frames)]
    r = subprocess.run(args + (extra or []), env=env, capture_output=True, text=True, timeout=900)
    with open(os.path.join(OUT, tag + ".log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: the app ran (%d)" % (tag, r.returncode))
    GEO[tag] = r.stderr
    return r.stdout


GEO = {}


def geo_problems(err):
    """Every frame the editor traced (GRIDLINE_EDITOR_GEO): controls that overlap, or leave the canvas."""
    frames, cur = [], None
    for line in err.splitlines():
        if line.startswith("editorrect"):
            cur = []
            frames.append(cur)
        elif line.startswith("editorgeo") and cur is not None:
            p = line.split()
            cur.append((p[1], " ".join(p[2:-4]), *map(float, p[-4:])))
    bad = set()
    for fr in frames:
        canvas = [r for r in fr if r[0] == "canvas"]
        ctl = [r for r in fr if r[0] not in ("card", "canvas", "well")]
        for i, a in enumerate(ctl):
            if canvas and (a[2] < -0.5 or a[3] < -0.5 or a[4] > canvas[0][4] + 0.5 or a[5] > canvas[0][5] + 0.5):
                bad.add(("outside", a[1]))
            for b in ctl[i + 1:]:
                if min(a[4], b[4]) - max(a[2], b[2]) > 0.5 and min(a[5], b[5]) - max(a[3], b[3]) > 0.5:
                    bad.add(("overlap", a[1], b[1]))
    return len(frames), sorted(bad)


def click(f, target):  # the pointer to a dev point, then a left click
    return "%d sdlpt %s\n%d sdldown 0\n%d sdlup 0\n" % (f, target, f + 2, f + 3)


KEY48 = "tsam.keys %.4f 0.3" % (48.5 / 96)
KEY10 = "tsam.keys %.4f 0.3" % (10.5 / 96)


# ---- A: the rail, the pages, a loop point, a key-map zone, an envelope point; each one undo step and heard ----
def gestures(layout):
    s = "5 toasts clear\n"
    s += '20 tracker editors load "%s"\n' % BASS
    s += click(26, "tsam.rail pt 1")
    s += "32 tsam dump\n"
    s += '34 tracker editors load "%s"\n' % KICK
    s += click(38, "tsam.rail pt 0")
    s += "44 tsam dump\n"
    s += '46 atitem "Forward"\n48 sdldown 0\n49 sdlup 0\n'
    s += "54 tsam dump\n"
    # The loop's end flag dragged to a quarter of the sample.
    s += "56 sdlpt tsam.wave pt 3\n58 sdldown 0\n60 sdlpt tsam.wave 0.40 0.95\n62 sdlpt tsam.wave 0.25 0.95\n64 sdlup 0\n"
    s += "68 tsam dump\n"
    # The Instrument page by its tab.
    s += click(70, "tsam.pages pt 1")
    s += "78 tsam dump\n"
    # A held key (C4): its voice runs past the loop's end and wraps inside the loop (the previews are over by now).
    s += "130 sound\n132 sdlpt %s\n134 sdldown 0\n" % KEY48
    for f in range(150, 200, 5):
        s += "%d tsam dump\n" % f
    s += "200 sound\n202 sdlup 0\n206 tsam dump\n"
    # Entry 02 picked (its preview ends), then the keys 1..19 given to it by a drag; key 10 then plays it.
    s += click(210, "tsam.rail pt 1")
    s += "216 tsam dump\n"
    s += "280 sdlpt tsam.keys %.4f 0.3\n282 sdldown 0\n284 sdlpt tsam.keys %.4f 0.3\n286 sdlpt tsam.keys %.4f 0.3\n288 sdlup 0\n" % (
        1.5 / 96, 10.5 / 96, 19.5 / 96)
    s += "292 tsam dump\n"
    s += "294 sdlpt %s\n296 sdldown 0\n302 tsam dump\n304 sdlup 0\n" % KEY10
    # Entry 01 again; the volume envelope's first point (the sustain point) dragged down to silence.
    s += click(340, "tsam.rail pt 0")
    s += "400 tsam dump\n"
    s += "402 sdlpt tsam.env.vol pt 0\n404 sdldown 0\n406 sdlpt tsam.env.vol 0.0 0.5\n408 sdlpt tsam.env.vol 0.0 0.0\n410 sdlup 0\n"
    s += "414 tsam dump\n"
    s += "420 sound\n422 sdlpt %s\n424 sdldown 0\n440 tsam dump\n470 sound\n472 sdlup 0\n" % KEY48
    # The rail's right-click menu (its rows reach the inventory too).
    s += "480 tsam page sample\n486 sdlpt tsam.rail pt 5\n488 sdldown 1\n489 sdlup 1\n494 popuplabels entry\n496 tsam reach\n"
    s += "498 sdlkey escape\n"
    s += '502 save "%s"\n' % os.path.join(OUT, layout + "_saved.gridline.json")
    s += "506 quit discard\n"
    return s


STATES = {}
for layout in ("studio", "logic", "live"):
    # (Clips keeps its device band under the window: a taller screen shows the whole editor without scrolling)
    out = run("a_" + layout, layout, gestures(layout), 512, extra=["--plugin", "gl.tracker"], size="1600x1300" if layout == "live" else "1440x900")
    d = dumps(out)
    snd = sound(out)
    L = layout
    ok(d.get(32, {}).get("entry") == 1 and d.get(44, {}).get("entry") == 0, "%s: a click on a rail row picks that entry (%s, %s)" % (
        L, d.get(32, {}).get("entry"), d.get(44, {}).get("entry")))
    ok(all(d.get(f, {}).get("drawn") == 1 for f in (32, 44, 54, 68, 78)), "%s: the rail editor draws" % L)
    a, b = d.get(44), d.get(54)
    ok(a and b and b["loop"][0] == 1 and b["pos"] == a["pos"] + 1, "%s: Forward is one undo step (%s -> %s)" % (L, a and a["pos"], b and (b["loop"], b["pos"])))
    c = d.get(68)
    ok(b and c and c["loop"][0] == 1 and 4500 <= c["loop"][1] + c["loop"][2] <= 6500 and c["pos"] == b["pos"] + 1 and c["undo"] == "loop end",
       "%s: the loop end dragged on the waveform, one undo step (%s)" % (L, c and (c["loop"], c["pos"], c["undo"])))
    ok(d.get(78, {}).get("page") == 1 and d.get(68, {}).get("page") == 0, "%s: the Instrument tab switches the page" % L)
    held = [d[f] for f in range(150, 200, 5) if f in d]
    posns = [t[1] for h in held for t in h["taps"] if t[0] == 0]
    lend = c["loop"][1] + c["loop"][2] if c else 0
    wrapped = any(posns[i + 1] < posns[i] for i in range(len(posns) - 1))
    ok(len(posns) >= 6 and all(p <= lend + 64 for p in posns) and wrapped, "%s: the held key's voice wraps inside the new loop (end %d: %s)" % (L, lend, posns))
    ok(snd.get(200, 0) > 0.05, "%s: the held key is heard (peak %.4f)" % (L, snd.get(200, 0)))
    e1, e2 = d.get(216), d.get(292)
    want = "0" + "1" * 19
    ok(e1 and e2 and e1["entry"] == 1 and e2["map"][:20] == want and e2["map"][20:] == e1["map"][20:] and e2["pos"] == e1["pos"] + 1,
       "%s: a key-map zone dragged (keys 1-19 to entry 02), one undo step (%s)" % (L, e2 and (e2["map"][:24], e2["pos"] - (e1 or e2)["pos"])))
    k = d.get(302)
    ok(k and any(t[0] == 1 for t in k["taps"]), "%s: key 10 now plays entry 02 (%s)" % (L, k and k["taps"]))
    v1, v2 = d.get(400), d.get(414)
    ok(v1 and v2 and v2["vol"].startswith("0,0") and v2["pos"] == v1["pos"] + 1, "%s: the envelope point dragged, one undo step (%s -> %s)" % (
        L, v1 and v1["vol"], v2 and (v2["vol"], v2["pos"] - v1["pos"])))
    h = d.get(440)
    ok(h and any(t[0] == 0 for t in h["taps"]) and snd.get(470, 1) < 0.002,
       "%s: the held key is now silent (its voice plays, peak %.5f)" % (L, snd.get(470, 1)))
    m = re.search(r"popuplabels frame \d+ entry:(.*)", out)
    rows = m.group(1) if m else ""
    ok("Copy to entry" in rows and "Exchange with entry" in rows and "Copy from another instrument" in rows and "Clear the entry..." in rows,
       "%s: a right-click on a rail row opens the entry's menu (%s)" % (L, rows[:160]))
    m = re.search(r"tsam reach frame \d+:([ 0-9]*)", out)
    got = set(int(x) for x in m.group(1).split()) if m else set()
    missing = sorted(set(range(1, 127)) - got - {116, 118})
    ok(not missing, "%s: every INVENTORY row is offered (missing %s)" % (L, missing))
    n, bad = geo_problems(GEO.get("a_" + layout, ""))
    ok(n > 100 and not bad, "%s: on both pages no control overlaps another or leaves the editor (%d frames: %s)" % (L, n, bad[:8]))
    STATES[layout] = os.path.join(OUT, layout + "_saved.gridline.json")
    ok(os.path.isfile(STATES[layout]), "%s: the project saved" % L)


# ---- C: the Tracker layout keeps its classic editor ----
script = """5 toasts clear
6 tracker editors open frame 0
8 replace gl.tracker
20 tracker editors open sample 0
24 tracker editors load "{bass}"
30 tracker editors plugin 0
44 tsam dump
46 atitem "Every key: this one"
48 atitem "Add file..."
60 quit discard
""".format(bass=BASS)
out = run("c_tracker", "tracker", script, 64)
d = dumps(out)
ok(d.get(44, {}).get("drawn") == 0, "the Tracker layout's plugin window never draws the rail and pages (%s)" % d.get(44, {}).get("drawn"))
ok('atitem frame 46: "Every key: this one" not shown' in out, "no rail-editor control shows in the Tracker layout")
ok('"Add file..." not shown' not in out, "the classic editor's controls show in the Tracker layout")


# ---- D: state compatibility and .xm round trips ----
def tracker_channels(path):
    with open(path) as f:
        j = json.load(f)
    return [c for c in j.get("channels", []) if c.get("plugin", {}).get("type") == "gl.tracker"]


src = STATES.get("studio")
if src and os.path.isfile(src):
    before = tracker_channels(src)
    ok(len(before) == 1, "the saved project holds the Tracker Sampler")
    resaved = os.path.join(OUT, "resaved.gridline.json")
    out = run("d_reopen", "studio", '5 toasts clear\n20 tsam dump\n30 save "%s"\n34 quit discard\n' % resaved, 40, song=src,
              extra=["--chan", str([c.get("plugin", {}).get("type") for c in json.load(open(src))["channels"]].index("gl.tracker"))])
    after = tracker_channels(resaved) if os.path.isfile(resaved) else []
    ok(before and after and before[0]["plugin"]["data"] == after[0]["plugin"]["data"], "reopened and saved again: the instrument's state is the same bytes")
    d = dumps(out)
    ok(d.get(20, {}).get("drawn") == 1, "the reopened instrument's editor draws")
    # .xm export and import keep the loop, the volume envelope and the key map made with the pointer.
    xm, back = os.path.join(OUT, "round.xm"), os.path.join(OUT, "back.gridline")
    r1 = subprocess.run([CLI, "export-xm", src, "-o", xm], capture_output=True, text=True, timeout=300,
                        env=dict(os.environ, HOME=os.path.join(OUT, "cfg_a_studio", "home"), GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg_a_studio")))
    ok(r1.returncode == 0 and os.path.isfile(xm), "export-xm writes the module (%s)" % (r1.stdout + r1.stderr)[-300:])
    r2 = subprocess.run([CLI, "import-module", xm, "-o", back, "--samples", os.path.join(OUT, "back_samples")], capture_output=True, text=True, timeout=300,
                        env=dict(os.environ, HOME=os.path.join(OUT, "cfg_a_studio", "home"), GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg_a_studio")))
    ok(r2.returncode == 0 and os.path.isfile(back), "import-module reads it back (%s)" % (r2.stdout + r2.stderr)[-300:])
    if os.path.isfile(back):
        chans = tracker_channels(back)
        ok(len(chans) >= 1, "the module opens as a Tracker Sampler")
        out2 = run("d_xm", "studio", "5 toasts clear\n20 tsam dump\n24 quit discard\n", 30, song=back, extra=["--chan", "0"])
        d2 = dumps(out2).get(20)
        d1 = dumps(out).get(20)
        ok(d1 and d2 and d2["loop"] == d1["loop"], "the loop survives the .xm round trip (%s -> %s)" % (d1 and d1["loop"], d2 and d2["loop"]))
        ok(d1 and d2 and d2["vol"] == d1["vol"], "the volume envelope survives it (%s -> %s)" % (d1 and d1["vol"], d2 and d2["vol"]))
        ok(d1 and d2 and d2["map"] == d1["map"], "the key map survives it")

# An instrument with empty (old) state: the editor draws, a sample loads into the picked entry.
with open(DEMO) as f:
    demo = f.read()
chan = ('{"color": 5219296, "gain": 0.8, "id": 61, "mixerTrack": 0, "muted": false, "name": "Old", "pan": 0, "pitch": 0, '
        '"plugin": {"type": "gl.tracker", "data": "", "params": []}}, ')
demo = demo.replace('"channels": [', '"channels": [' + chan, 1)
demo = re.sub(r'"nextId": *[0-9]+', '"nextId": 100', demo)
old = os.path.join(OUT, "old.gridline.json")
with open(old, "w") as f:
    f.write(demo)
out = run("d_old", "studio", '5 toasts clear\n20 tsam dump\n' + click(24, "tsam.rail pt 3") + '30 tracker editors load "%s"\n36 tsam dump\n40 quit discard\n' % KICK,
          46, song=old, extra=["--chan", "0"])
d = dumps(out)
ok(d.get(20, {}).get("drawn") == 1 and d.get(20, {}).get("used") == 0, "an instrument with empty state opens in the editor (%s)" % d.get(20))
ok(d.get(36, {}).get("entry") == 3 and d.get(36, {}).get("used") == 1, "a sample loads into the empty entry picked in the rail (%s)" % d.get(36))

print("%d passed, %d failed" % (passed, len(failures)))
for f in failures:
    print("FAIL: " + f)
sys.exit(1 if failures else 0)
