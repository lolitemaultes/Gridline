#!/usr/bin/env python3
# Gridline - K-598: the hue test itself (tools/colour_rule.py), on pages made here: it finds what it should and lets pass
# what the rule allows. Run from the source folder.
import os
import subprocess
import sys
import tempfile

SRC = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MACROS = ["5FD8FF", "FF5FA2", "A98BFF", "FFB03A", "F4EC6A", "FF7A4D", "6C95FF"]
bad = 0


def run(name, want, find, lines, todo=None, more=()):
    global bad
    with tempfile.TemporaryDirectory() as d:
        log = os.path.join(d, "log.tsv")
        open(log, "w").write("\n".join("\t".join(str(x) for x in l) for l in lines) + "\n")
        args = [sys.executable, os.path.join(SRC, "tools/colour_rule.py"), SRC, log]
        if todo:
            t = os.path.join(d, "todo.tsv")
            open(t, "w").write(todo)
            args += ["--todo", t]
        r = subprocess.run(args + list(more), capture_output=True, text=True)
    ok = r.returncode == want and find in r.stdout
    bad += not ok
    print(("ok - " if ok else "NOT OK - ") + name + ("" if ok else "\n" + r.stdout + r.stderr))


def page(t):
    return ["P", t, "first page", 800, 500, "dark"]


def arc(x, y, rgb):
    return ["S", "solid", x, y, 30, 30, 90, rgb, "1.00"]


def knob(x, y):
    return ["C", "knob", x, y, 30, 30, "knob"]


def box(x, y, what):
    return ["K", x, y, 30, 30, what]


# gl.eq is of the Tone family (pink), gl.comp of Dynamics (orange)
run("only the accent", 0, "1 follow", [page("gl.eq"), arc(10, 60, "FF53A9"), knob(10, 60)])
run("greys do not count", 0, "1 follow", [page("gl.eq"), arc(10, 60, "8090A0"), knob(10, 60)])
run("a second hue on a knob", 1, "1 other hues", [page("gl.eq"), arc(10, 60, "FF53A9"), arc(60, 60, "4ECCFF"), knob(10, 60), knob(60, 60)])
run("another family's colour alone", 1, "1 other hues", [page("gl.comp"), arc(10, 60, "4ECCFF"), knob(10, 60)])
run("the to-do list holds today's number", 0, "0 problems", [page("gl.eq"), arc(60, 60, "4ECCFF"), knob(60, 60)], "gl.eq\t1\t0\t0\n")
run("... and does not cover one more", 1, "2 other hues", [page("gl.eq"), arc(60, 60, "4ECCFF"), arc(90, 60, "B1E758"), knob(60, 60), knob(90, 60)], "gl.eq\t1\t0\t0\n")
run("... and says when a number can go down", 0, "lower the row: gl.eq", [page("gl.eq"), arc(10, 60, "FF53A9"), knob(10, 60)], "gl.eq\t1\t0\t0\n")
run("a coloured title, even in the accent", 1, "1 coloured titles", [page("gl.eq"), ["S", "glyph", 10, 10, 60, 12, 700, "FF53A9", "1.00"]])
run("a coloured card edge", 1, "1 coloured edges", [page("gl.eq"), ["S", "solid", 10, 10, 200, 2, 400, "FF53A9", "1.00"]])
run("a meter in its own colours", 0, "1 follow", [page("gl.eq"), box(10, 60, "meter"), arc(10, 60, "A8E44A")])
run("a power button that is not green", 1, "1 other hues", [page("gl.eq"), box(10, 60, "power"), arc(10, 60, "4ECCFF")])
run("a green shape outside the marked box", 1, "1 other hues", [page("gl.eq"), box(10, 60, "power"), arc(100, 60, "A8E44A")])
# "mute" (the approved rule leaves mute its red): only what shows a muted state, only in red
run("a muted badge in red", 0, "1 follow", [page("gl.eq"), box(10, 60, "mute"), arc(10, 60, "FF5B53")])
run("the same red in Light", 0, "1 follow", [page("gl.eq")[:-1] + ["light"], box(10, 60, "mute"), arc(10, 60, "E0443C")])
run("the same red without the mark", 1, "1 other hues", [page("gl.eq"), arc(10, 60, "FF5B53")])
run("a mute mark on another hue", 1, "marks 'mute' on blue", [page("gl.eq"), box(10, 60, "mute"), arc(10, 60, "4ECCFF")])
run("... also where the to-do list has room for it", 1, "marks 'mute' on blue", [page("gl.eq"), box(10, 60, "mute"), arc(10, 60, "4ECCFF")], "gl.eq\t1\t0\t0\n")
run("... and beside the red", 1, "marks 'mute' on blue", [page("gl.eq"), box(10, 60, "mute"), arc(10, 60, "FF5B53"), arc(10, 60, "4ECCFF")], "gl.eq\t1\t0\t0\n")
run("a mute mark on the plugin's own accent", 1, "marks 'mute' on orange", [page("gl.comp"), box(10, 60, "mute"), arc(10, 60, "FF9637")])
run("a mute mark where nothing is red (an unlit button)", 1, "marks 'mute' where nothing is red", [page("gl.eq"), box(10, 60, "mute"), arc(10, 60, "8090A0")])
run("the lit Mute button in Dark, a faint red", 0, "1 follow", [page("gl.eq"), box(10, 60, "mute"), arc(10, 60, "7B5A5B")])
run("the unlit one's face and word", 1, "marks 'mute' where nothing is red", [page("gl.eq"), box(10, 60, "mute"), arc(10, 60, "4F5A62"), arc(10, 60, "293034"), arc(10, 60, "D5DADE")])
run("red outside the muted badge", 1, "1 other hues", [page("gl.eq"), box(10, 60, "mute"), arc(10, 60, "FF5B53"), arc(100, 60, "FF5B53")])
run("a mark the list does not name", 1, "does not list for it", [page("gl.comp"), box(10, 60, "macro 1"), arc(10, 60, "5FD8FF")])
run("a run that stopped early", 1, "only 1 of about 46 editors", [page("gl.eq"), arc(10, 60, "FF53A9")], more=("--expect", "dark", "0/4"))
run("a run in the wrong theme", 1, "not light", [page("gl.eq"), arc(10, 60, "FF53A9")], more=("--expect", "light", "0/4"))
run("a plugin with no family", 1, "has no family", [page("gl.nosuch"), arc(10, 60, "FF53A9")])
run("an empty log", 1, "no page in the logs", [["T", 0, 0, 1, 1, "x"]])

chater = [page("gl.chater")] + [x for i, c in enumerate(MACROS) for x in (box(40 * i, 60, "macro %d" % (i + 1)), arc(40 * i, 60, c), knob(40 * i, 60))]
run("Chater's seven macros in their seven colours", 0, "1 follow", chater)
grey = [l if l[-2:] != ["F4EC6A", "1.00"] else l[:-2] + ["8090A0", "1.00"] for l in chater]
run("one of the seven has lost its colour", 1, "macro 5 does not show its colour", grey)
run("two macros have swapped colours", 1, "macro 1 does not show its colour", [l if l[-2:] != ["5FD8FF", "1.00"] else l[:-2] + ["F4EC6A", "1.00"] for l in chater])
run("a macro's colour outside the macros", 1, "1 other hues", chater + [arc(400, 300, "F4EC6A"), knob(400, 300)])
print("%d problems" % bad)
sys.exit(1 if bad else 0)
