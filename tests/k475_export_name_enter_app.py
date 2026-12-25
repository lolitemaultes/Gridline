#!/usr/bin/env python3
# Gridline - K-475: Export's box for the file name as text (More... > "Edit the whole name as text..."): Enter in it keeps
# the name and nothing else. It started the export as well. Hidden app (isolated config folder and HOME, SDL's dummy audio
# driver), once with the mouse and once by keyboard; Enter in the Export window itself still starts the export.
#   python3 k475_export_name_enter_app.py <gridline-app> <song> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


# Runs the steps one after another: the tree after each, rows [depth, id, role, name, value, states, hint, place].
def run(tag, steps):
    d = os.path.join(OUT, tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
    with open(SONG, encoding="utf-8") as f:
        song = json.load(f)
    song["markers"] = [{"pos": 0, "name": "Intro"}, {"pos": 3840, "name": "Verse"}]
    with open(os.path.join(d, "song.gridline.json"), "w", encoding="utf-8") as f:
        json.dump(song, f)
    fr, lines = 10, ["5 toasts clear", "6 a11y tree on"]
    for i, step in enumerate(steps):
        for line in step:
            lines.append("%d %s" % (fr, line))
            fr += 3
        fr += 14
        lines.append("%d a11y tree dump %s" % (fr, os.path.join(d, "%d.tsv" % i)))
        fr += 3
    lines.append("%d quit discard" % fr)
    with open(os.path.join(d, "keys.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
               GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_NO_NETWORK="1", GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"), HOME=os.path.join(d, "cfg"))
    r = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-draw", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16",
                        "--size", "1440x900", "--layout", "studio", "--frames", str(fr + 30), "--dev-input", os.path.join(d, "keys.txt")],
                       env=env, capture_output=True, text=True, timeout=240)
    ok(r.returncode == 0, "%s: the app ran (%s)" % (tag, r.returncode))
    trees = []
    for i in range(len(steps)):
        p = os.path.join(d, "%d.tsv" % i)
        rows = [l.rstrip("\n").split("\t") for l in open(p, encoding="utf-8")] if os.path.exists(p) else []
        trees.append([r + [""] * (8 - len(r)) for r in rows if len(r) > 3])
    return trees


def mid(tree, path, name):
    at = [r[7].split(",") for r in tree if re.search(path, r[1]) and r[3] == name]
    if len(at) != 1:
        ok(False, "%s is in the tree once (%d)" % (name, len(at)))
        return 0, 0
    x0, y0, x1, y1 = (int(float(v)) for v in at[0])
    return (x0 + x1) // 2, (y0 + y1) // 2


def click(p):
    return ["sdlmove %d %d" % p, "sdldown 0", "sdlup 0"]


def windows(tree):
    return {r[3] for r in tree if r[0] == "1"} & {"Export audio", "Rendering", "Render finished"}


def value(tree, path):
    at = [r for r in tree if re.search(path, r[1])]
    return at[-1][4] if at else None


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
OPEN = ["mod ctrl 1", "key r", "mod ctrl 0"]
BOX = "^##Popup"
start = run("find", [OPEN])[0]
more = mid(start, r"^export/more$", "More...")
menu = run("find_menu", [OPEN, click(more)])[1]
whole, piece = mid(menu, BOX, "Edit the whole name as text..."), mid(menu, BOX, "Text...")
done = mid(run("find_done", [OPEN, click(more), click(piece)])[-1], BOX, "Done")
kept = run("find_piece", [OPEN, click(more), click(piece), ["text one"], click(done)])[-1]
words = [r for r in kept if r[1].startswith("export/piece")]
ok(len(words) == 2, "a piece of text stands in the name (%s)" % [r[1] for r in words])
word = mid(words[-1:], "", words[-1][3]) if words else (0, 0)


def twice(name):
    p = mid(start, "^export/" + name + "$", [r[3] for r in start if r[1] == "export/" + name][0])
    return ["sdlmove %d %d" % p, "sdldown 0", "sdlup 0", "sdldown 0", "sdlup 0"]


def once(name):
    return click(mid(start, "^export/" + name + "$", [r[3] for r in start if r[1] == "export/" + name][0]))


# Field, the steps that begin typing in it (mouse, keyboard; the ring-out numbers
# and a piece of text there is open by mouse only), what is typed,
# where the value is read, what it reads then
MORE = ["a11y tree focus export/more", "key enter"]
PIECE = [click(more), click(piece), ["text one"], click(done)]
NAME = MORE + ["key up", "key enter"]  # (opened again to read it: the tree does not tell these)
FOLDER = ["a11y tree focus export/folder", "key enter"]
ALL = ["mod ctrl 1", "key a", "mod ctrl 0"]
FIELDS = [("the name as text", [click(more), click(whole)], [MORE + ["key up", "key enter"]], "take", NAME, "take"),
          ("a new piece of text", [click(more), click(piece)], [MORE + ["key up", "key up", "key enter"]], "take", NAME, "%Ptake"),
          ("a piece of text there is", PIECE + [click(word)], None, "take", NAME, "%Ptake"),
          ("the folder", [once("folder")], [["a11y tree focus export/folder", "key enter"]], "take", FOLDER, "take"),
          ("how often it plays", [once("loops")], [["a11y tree focus export/loops", "key enter"]], "3", r"^export/loops", "3"),
          ("the longest ring-out", [twice("ringCap") + ALL], None, "7", r"^export/ringCap", "7 s"),
          ("the fixed tail", [twice("fixedTail") + ALL], None, "7", r"^export/fixedTail", "7.0 s")]
for k, (what, mouse, keys, text, at, reads) in enumerate(FIELDS):
    for how, way in (("mouse", mouse), ("keyboard", keys)):
        if way is None:
            continue
        for enter in ("enter", "kpenter"):
            say = "%s, %s, %s" % (what, how, "Enter" if enter == "enter" else "the number pad's Enter")
            t = run("%d_%s_%s" % (k, how, enter), [OPEN] + way + [["text " + text], ["key " + enter], []] + ([at] if isinstance(at, list) else []))
            after = t[len(way) + 3]
            ok(windows(after) == {"Export audio"}, "%s: starts no export (%s)" % (say, sorted(windows(after))))
            got = value(t[-1], at) if isinstance(at, str) else ([r[4] for r in t[-1] if r[2] == "textField" and "focused" in r[5]] or [None])[0]
            ok(got == reads, "%s: and it is kept (%s)" % (say, got))
# Normalize's numbers and the marker areas' name, which show only then (mouse)
NORM = [OPEN, click(mid(start, r"^export/normalize$", "Normalize"))]
peak = run("find_peak", NORM)[-1]
LOUD = NORM + [click(mid(peak, r"^export/nkind", "Loudness"))]
loud = run("find_loud", LOUD)[-1]
AREAS = [["markerareas open"]]
areas = run("find_areas", AREAS)[-1]
AMORE = click(mid(areas, r"^export/more", "More..."))
awhole = mid(run("find_areas_menu", AREAS + [AMORE])[-1], BOX, "Edit the whole name as text...")


def number(tree, path):
    at = [r for r in tree if re.search(path, r[1])]
    ok(len(at) == 1, "%s is in the tree (%d)" % (path, len(at)))
    p = mid(at, "", at[0][3]) if at else (0, 0)
    return ["sdlmove %d %d" % p, "sdldown 0", "sdlup 0", "sdldown 0", "sdlup 0"] + ALL


for tag, way, text, at, reads in (("Normalize's peak", NORM + [number(peak, r"^export/ndb$")], "-3", r"^export/ndb$", "-3.0 dB"),
                                  ("Normalize's loudness", LOUD + [number(loud, r"^export/nlufs$")], "-9", r"^export/nlufs$", "-9.0 LUFS"),
                                  ("Normalize's ceiling", LOUD + [number(loud, r"^export/ndb$")], "-3", r"^export/ndb$", "max -3.0 dB"),
                                  ("the marker areas' name", AREAS + [AMORE, click(awhole)], "take", None, "take")):
    t = run("then_" + re.sub(r"\W", "", tag), way + [["text " + text], ["key enter"], []] + ([] if at else [NAME]))
    after = t[len(way) + 2]
    ok(windows(after) == {"Export audio"}, "%s, mouse, Enter: starts no export (%s)" % (tag, sorted(windows(after))))
    got = value(t[-1], at) if at else ([r[4] for r in t[-1] if r[2] == "textField" and r[1].startswith("##Popup")] or [None])[0]
    ok(got == reads, "%s, mouse, Enter: and it is kept (%s)" % (tag, got))
for enter, starts in (("enter", True), ("kpenter", False)):
    t = run("window_" + enter, [OPEN, ["key " + enter], []])
    ok("Export audio" in windows(t[0]) and ("Export audio" not in windows(t[2])) == starts,
       "%s in the Export window itself: as before (%s)" % (enter, sorted(windows(t[2]))))
print("%d failures" % len(failures))
sys.exit(1 if failures else 0)
