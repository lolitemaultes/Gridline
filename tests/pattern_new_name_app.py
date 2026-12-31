#!/usr/bin/env python3
"""Gridline: a new pattern never repeats a name. F4 and the + beside the pattern's name counted the patterns ("Pattern 3" for the third), so
after a pattern in the middle was deleted the new one got the name of one still there. The Patterns menu took the next free name all along.

  python3 pattern_new_name_app.py <gridline-app> <song> <out dir>     (hidden window: run it under xvfb)
"""
import json
import os
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
OUT = os.path.abspath(OUT)
shutil.rmtree(OUT, ignore_errors=True)
bad = 0


def ok(cond, text):
    global bad
    print(("ok - " if cond else "FAIL: ") + text)
    bad += not cond


def names(layout, tag, steps):
    """The patterns' names after `steps`, in a song that had Pattern 1, 2 and 3 and lost its second."""
    home = os.path.join(OUT, layout + "_" + tag)
    os.makedirs(home)
    with open(SONG, encoding="utf-8") as f:
        song = json.load(f)
    while len(song["patterns"]) > 2:
        gone = song["patterns"].pop()["id"]
        song["playlist"] = [c for c in song["playlist"] if c.get("pattern") != gone]
    song["patterns"][0]["name"], song["patterns"][1]["name"] = "Pattern 1", "Pattern 3"
    path, after = os.path.join(home, "song.gridline.json"), os.path.join(home, "after.json")
    with open(path, "w", encoding="utf-8") as f:
        json.dump(song, f)
    with open(os.path.join(home, "in.txt"), "w", encoding="utf-8") as f:
        f.write("6 pathcoverage on\n" + steps + "40 save \"%s\"\n46 quit discard\n" % after)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=home, HOME=home)
    r = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--layout", layout, "--size", "1440x900",
                        "--dev-input", os.path.join(home, "in.txt")], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    with open(os.path.join(home, "run.log"), "wb") as f:
        f.write(r.stdout)
    ok(r.returncode == 0, "%s, %s: the app ran" % (layout, tag))
    with open(after, encoding="utf-8") as f:
        return [p["name"] for p in json.load(f)["patterns"]]


RUNS = [("studio", "F4", "12 key f4\n24 key f4\n"), ("studio", "plus", "12 atpath topBar/newPattern\n13 down\n14 up\n24 down\n25 up\n")]
for layout, tag, steps in RUNS:
    got = names(layout, tag, steps)
    ok(len(got) == 4 and len(set(got)) == 4, "%s, %s: two new patterns with names of their own: %s" % (layout, tag, ", ".join(got)))
print("%d failures" % bad)
sys.exit(1 if bad else 0)
