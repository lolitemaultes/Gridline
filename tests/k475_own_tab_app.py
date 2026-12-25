#!/usr/bin/env python3
# K-475: while keyboard focus is on, Tab is the focus's alone. Views with a Tab of their own keep it for when the focus is off:
# the round Stage (next track), Scribe (next note), the Tracker's pattern (next track) and Instrument editor (the other
# envelope) and Studio's zone keys (back to the last zone). Each runs twice: with the focus on (the view stays as it was, the
# focus moves on) and without (the view's own Tab works as before). Real key events where the view reads those.
#   python3 k475_own_tab_app.py <gridline-app> <test_song.gridline.json> <voice.wav> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, WAV, OUT = sys.argv[1:5]
bad = 0


def ok(cond, what):
    global bad
    bad += not cond
    print("%s - %s" % ("ok" if cond else "not ok", what), flush=True)


def run(tag, values, lines, frames, change=None, extra=()):
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, "gridline"))
    with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": dict(values, **{"ui.layoutChosen": True})}, f)
    with open(SONG, encoding="utf-8") as f:
        song = json.load(f)
    if change:
        change(song)
    with open(os.path.join(d, "song.gridline.json"), "w") as f:
        json.dump(song, f)
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("\n".join(["5 toasts clear", "5 a11y tree on", *lines]).replace("@", d) + "\n")
    env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_SCREEN_READER="1",
               GRIDLINE_CONFIG_HOME=d, HOME=d)
    r = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x900", "--frames", str(frames),
                        "--fixed-dt", "16", "--dev-input", os.path.join(d, "in.txt"), *extra], env=env, capture_output=True, text=True, timeout=300)
    with open(os.path.join(d, "log"), "w") as f:
        f.write(r.stdout + r.stderr)
    ok(r.returncode == 0, "%s: the app ran" % tag)
    items = re.findall(r"A11Y_STATE on=(\d) .*item=(\d+)", r.stdout)
    return r.stdout, items


def rows(tag, name):
    with open(os.path.join(OUT, tag, name), encoding="utf-8") as f:
        return [(l.rstrip("\n").split("\t") + [""] * 8)[:8] for l in f][1:]


def moved(tag, items):  # the focus was on before and after, on another control
    ok(len(items) >= 2 and items[0][0] == items[-1][0] == "1" and items[0][1] != items[-1][1], "%s: the focus went on to another control (%s)" % (tag, items))


TAB = ["50 sdlkey tab down", "51 sdlkey tab up"]
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)


# the round Stage
def surround(song):
    song["surround"] = {"layout": "5.1"}
    for i, m in enumerate(song["mixer"][1:]):
        m["az"] = -150 + i % 11 * 30


for on in (False, True):
    tag = "stage_%s" % ("focus" if on else "alone")
    said, items = run(tag, {"ui.stage.welcomed": True}, ["6 focus Mixer", *(["30 a11y top"] if on else []), "46 a11y state", "47 stage", *TAB, "58 stage",
                                                         "58 a11y state"], 62, surround, ["--show", "mixer", "--show", "stage"])
    sel = re.findall(r"stage frame \d+.*? sel (\S*)", said)
    ok(len(sel) == 2 and (sel[0] == sel[1]) == on, "%s: Tab %s the selected track (%s)" % (tag, "leaves" if on else "changes", sel))
    if on:
        moved(tag, items)


# Scribe: the selected note, seen by what Delete takes away
def voice(song):
    notes = {"a.%d" % i: {"orig": 60 + i, "p": 62 + i, "t0": 4800 + 30000 * i, "t1": 28000 + 30000 * i} for i in range(3)}
    model = {"ana": {"hash": "", "hi": 1100, "key": "", "lo": 65, "mode": "melodic", "sens": 0.5, "ver": 0}, "g": {"key": 0, "mask": 2741}, "notes": notes,
             "src": {"ch": 1, "id": "", "n": 96000, "sr": 48000}, "v": 1}
    song["channels"].append({"color": 5219296, "id": 60, "mixerTrack": 0, "name": "Lead vocal",
                             "plugin": {"type": "gl.scribe", "data": os.path.join(OUT, "voice.wav"), "params": [], "model": model}})
    song["nextId"] = 100


shutil.copy(WAV, os.path.join(OUT, "voice.wav"))
with open(SONG, encoding="utf-8") as f:
    last = len(json.load(f)["channels"])
for on in (False, True):
    tag = "scribe_%s" % ("focus" if on else "alone")
    said, items = run(tag, {}, ["36 a11y top", "40 scribe select 1", *([] if on else ["44 a11y esc"]), "49 a11y state", *TAB, "58 a11y state", "60 a11y esc",
                                "64 key delete", "72 save @/after.json"], 76, voice, ["--chan", str(last)])
    with open(os.path.join(OUT, tag, "after.json"), encoding="utf-8") as f:
        notes = [c for c in json.load(f)["channels"] if c["id"] == 60][0]["plugin"]["model"]["notes"]
    gone = [k for k, n in sorted(notes.items()) if n.get("on") == 0]
    ok(gone == ["a.0" if on else "a.1"], "%s: Tab %s the selected note (Delete took %s)" % (tag, "leaves" if on else "changes", gone))
    if on:
        moved(tag, items)

# the Tracker: its pattern and its Instrument editor
TRACKER = {"ui.layoutDev": True, "ui.layout": "tracker", "keys.profile": "tracker", "ui.menuStyle": "tracker"}
for on in (False, True):
    tag = "pattern_%s" % ("focus" if on else "alone")
    said, items = run(tag, TRACKER, ["10 tracker focus", "14 tracker cursor 1 0", *(["30 a11y top"] if on else []), "46 a11y state", "47 a11y tree dump @/a.tsv", *TAB,
                                     "58 a11y tree dump @/b.tsv", "58 a11y state"], 62)
    at = [[r[4] for r in rows(tag, n) if r[2] == "grid" and "racker" in r[1] + r[3] or r[2] == "grid" and "attern" in r[1] + r[3]] for n in ("a.tsv", "b.tsv")]
    ok(at[0] and at[1] and (at[0] == at[1]) == on, "%s: Tab %s the cursor's track (%s)" % (tag, "leaves" if on else "changes", at))
    if on:
        moved(tag, items)
E = "tracker editors "
for on in (False, True):
    tag = "envelope_%s" % ("focus" if on else "alone")
    shutil.copy(WAV, os.path.join(OUT, "smp.wav"))
    load = E + 'load "%s"' % os.path.join(OUT, "smp.wav")
    said, items = run(tag, TRACKER, ["6 " + E + "open frame 7", "8 replace gl.tracker", "10 " + load, "20 " + E + "open instrument 7 1", "22 " + load, "30 " + E + "focus",
                                     *(["36 a11y tree focus deviceChain/ienvg"] if on else []), "46 a11y state", *TAB, "58 a11y state", "60 a11y esc",
                                     "62 " + E + "focus", "66 sdlkey insert down", "67 sdlkey insert up", "72 " + E + "ins dump"], 76)
    pan = re.findall(r"pan \[f(\d) n\d", said)
    ok(len(pan) == 1 and (pan[0] == "0") == on, "%s: Tab %s the envelope that Insert works on (panning on: %s)" % (tag, "leaves" if on else "changes", pan))
    if on:
        moved(tag, items)

# Studio's zone keys (off unless chosen)
for on in (False, True):
    tag = "zones_%s" % ("focus" if on else "alone")
    said, items = run(tag, {"ui.layout": "studio", "studio.zoneKeys": True}, ["10 zones jump 1", "16 zones jump 2", *(["30 a11y next"] if on else []), "46 a11y state", *TAB,
                                                                             "58 a11y state"], 62)
    jumps = re.findall(r"^zones jump \d.*", said, re.M)
    ok(len(jumps) == (2 if on else 3), "%s: Tab %s back to the zone before (%s)" % (tag, "does not go" if on else "goes", jumps))
    if on:
        moved(tag, items)

print("%d failed" % bad)
sys.exit(bad > 0)
