#!/usr/bin/env python3
"""Gridline - GSF: a path never holds a name the user gave. Paths go into crash reports, also the one of the element that is being drawn: an open menu is
enough. Every name in the song, and every file and folder in the user's own library, is a word that is found again; then the menus and windows that list
such names are opened, every submenu of them too, and no path of any run may hold the word.

  python3 gsf_path_privacy_app.py <gridline-app> <song.gridline.json> <out dir>
"""
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(os.path.join(OUT, "gridline"))
WORD = "Zqxprivate"
bad = 0


def check(ok, what):
    global bad
    bad += not ok
    print(("ok - " if ok else "FAIL: ") + what, flush=True)


count = [0]


def word():
    count[0] += 1
    return "%s %d" % (WORD, count[0])


def rename(x):
    if isinstance(x, dict):
        for k, v in x.items():
            if k == "name" and isinstance(v, str):
                x[k] = word()
            else:
                rename(v)
    elif isinstance(x, list):
        for v in x:
            rename(v)


with open(SONG) as f:
    song = json.load(f)
song["markers"] = [{"pos": 0, "name": "a"}, {"pos": 1920, "name": "b"}]
ids = [p["id"] for p in song["patterns"]]
song["patternGroups"] = [{"name": "a", "patterns": ids[:3]}, {"name": "b", "patterns": ids[3:5]}]
song["channelGroups"] = [word(), word()]
free = song["nextId"]
song["lfos"] = [{"id": free, "name": "a"}, {"id": free + 1, "name": "b"}]
song["nextId"] = free + 2
rename(song)
path = os.path.join(OUT, "song.gridline.json")
with open(path, "w") as f:
    json.dump(song, f)


def library(folder, ext, text):  # one file at the top and one in a folder, both named by the user
    for sub in ("", word()):
        d = os.path.join(OUT, "gridline", *folder.split("/"), sub)
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, word() + ext), "w") as f:
            f.write(text)


library("templates", ".gridline.json", json.dumps(song))
library("presets/chains", ".json", "{}")
library("presets/layers", ".json", "{}")
library("presets/lfos", ".json", "{}")
library("presets/grooves", ".json", json.dumps({"format": "gridline-groove", "version": 1, "name": "x", "grid": "1/16", "cycle": 2, "amount": 1, "timing": [0, 0.2]}))
library("scripts/pianoroll", ".lua", "-- name: %s\nfunction apply() end\n" % word())
library("scripts/controllers", ".lua", "-- name: %s\n" % word())
with open(os.path.join(OUT, "gridline", "settings.json"), "w") as f:
    json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.animations": False, "ui.motion": "off"}}, f)

env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=OUT, HOME=OUT)
paths, shown = set(), set()


def run(lines, frames, args=()):
    """{frame: the paths printed at it}; every path and every label of the run is kept."""
    probe = os.path.join(OUT, "in.txt")
    with open(probe, "w") as f:
        f.write("\n".join(["3 move 700 895", "5 pathcoverage on"] + lines + ["%d quit discard" % (frames - 2)]) + "\n")
    p = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--layout", "studio", *args,
                        "--frames", str(frames), "--dev-input", probe], env=env, capture_output=True, text=True, timeout=400, stdin=subprocess.DEVNULL)
    if p.returncode:
        check(False, "the app ran (exit %d)" % p.returncode)
    res = re.findall(r"(?m)^path (\S+) at ", p.stdout)
    paths.update(res)
    shown.update(re.findall(r"(?m)^pathcov unnamed \"[^\"]*\" \"([^\"]*)\"", p.stdout))
    return p.stdout


def template(p):
    return re.sub(r"([#~]\w+):[^\]/]*", r"\1:*", p)


def look(f):
    return ["%d pathcoverage all" % f, "%d paths" % f]


bases = {}


def menu(name, args, opener, button, need=()):
    """Opens a menu and hovers its rows one after the other, then the rows of each submenu that came up, then theirs: one run for each level. `need`:
    rows that must have been there."""
    key = tuple(args)
    if key not in bases:
        bases[key] = re.findall(r"(?m)^path (\S+) at ", run(look(24), 28, args))
    at = [p for p in bases[key] if re.fullmatch(opener, p)]
    if not at:
        return check(False, "%s: %s is there" % (name, opener))
    first = ["20 atpath %s" % at[0], "22 down %d" % button, "23 up %d" % button]
    known, rows, todo = {template(p) for p in bases[key]}, [], [[]]
    for depth in range(4):
        lines, f = list(first), 34
        for way in todo:
            for step in way:
                lines.append("%d atpath %s" % (f, step))
                f += 5
            lines += look(f)
            f += 1
        blocks = re.split(r"(?m)^pathcoverage frame \d+: items [^\n]*$", run(lines, f + 4, args))[1:]
        found = []
        for way, b in zip(todo, blocks):
            for p in re.findall(r"(?m)^path (\S+) at ", b):
                if template(p) not in known:
                    known.add(template(p))
                    found.append(way + [p])
        rows += [w[-1] for w in found]
        todo = found[:70]
        if not todo:
            break
    check(len(rows) >= 5, "%s: %d different rows" % (name, len(rows)))
    for n in need:
        check(any(re.search(n, r) for r in rows), "%s: %s was open" % (name, n))


menu("the Playlist's menu", ["--show", "playlist"], r"playlist/toolbar/menubtn", 0, [r"timeMarkers/(marker|mk)", r"timeMarkers/[^/]+/[^/]+$"])
menu("File", [], r"menuBar/file", 0, [r"template\["])
menu("Tools", ["--show", "piano"], r"menuBar/tools", 0)
menu("Patterns", [], r"menuBar/patterns", 0, [r"patternGroups/[^/]+/[^/]+$"])
menu("a pattern", [], r"topBar/pattern", 1)
menu("a channel", ["--show", "channelrack"], r"channelRack/row\[#channel:\d+\]/name", 1)
menu("a Mixer track", ["--show", "mixer"], r"mixer/strips/strip\[#mixer:\d+\]/plate", 1)
menu("an effect slot", ["--show", "mixer"], r"mixer/inspector/effects/slot\[#slot:\d+\]/effect", 1)
for w in ("view.lfoBoard", "view.settings", "view.history", "piano.quantize", "view.pluginPicker"):
    run(["20 palette run cmd:%s" % w] + look(60), 64)
for args in (["--chan", "1"], ["--fx", "1", "0"], ["--show", "browser"]):
    run(look(60), 64, args)
seen = sum(WORD in s for s in shown)
check(seen >= 10, "the user's own names were on the screen (%d rows without a path show one)" % seen)
leaks = sorted({template(p) for p in paths if WORD.lower() in p.lower()})
check(count[0] > 200 and not leaks, "no path of %d holds one of the %d names %s" % (len(paths), count[0], leaks[:12]))
print("%d failures" % bad)
sys.exit(1 if bad else 0)
