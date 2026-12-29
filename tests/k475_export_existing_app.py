#!/usr/bin/env python3
# Gridline - K-475: Export and the files that are there already. The app runs hidden (isolated config folder and HOME, SDL's
# dummy audio driver, real key and mouse events through --dev-input, the accessibility tree after each step).
#   * nothing there: Render starts at once; one question for the whole export otherwise, before anything is rendered;
#   * the Enter that asked for the export does not answer it; the focus starts on Keep both; N answers nothing;
#   * Esc and Cancel go back to the Export window, nothing written; Enter keeps both files; Replace writes over the old ones;
#   * one of several, several with a list, a long name; a file that comes or goes while the question is open;
#   * the command line asks nothing and replaces, as ever.
#   python3 k475_export_existing_app.py <gridline-app> <song> <out dir> <gridline command line>
import os
import re
import shutil
import subprocess
import sys
import threading
import time

APP, SONG, OUT, CLI = sys.argv[1:5]
OUT = os.path.abspath(OUT)
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


def beside(tree, do, flag):
    while not os.path.exists(tree):
        time.sleep(0.02)
    time.sleep(0.05)
    do()
    open(flag, "w").close()


# Runs the steps one after another: the tree after each, rows [depth, id, role, name, value, states, hint, place].
def run(tag, steps, meanwhile=None):
    d = os.path.join(OUT, tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
    shutil.copy(SONG, os.path.join(d, "song.gridline.json"))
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
    if meanwhile:  # (step, what to do once its tree is written; the script waits for the flag)
        threading.Thread(target=beside, args=(os.path.join(d, "%d.tsv" % meanwhile[0]), meanwhile[1], os.path.join(d, "go")), daemon=True).start()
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


def focus(tree):
    at = [r for r in tree if "focused" in re.split(r"[ ,]", r[5]) and r[2] not in ("window", "pane", "app")]
    return at[-1] if at else [""] * 8


def click(row):
    x0, y0, x1, y1 = [int(float(v)) for v in row[7].split(",")]
    return ["sdlmove %d %d" % ((x0 + x1) // 2, (y0 + y1) // 2), "sdldown 0", "sdlup 0", "sdlmove 700 890"]


def folder(name, *files):
    d = os.path.abspath(os.path.join(OUT, "files_" + name))
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    for f in files:
        with open(os.path.join(d, f), "w") as h:
            h.write("mine")
    return d


# What is in the folder: name -> "mine" (as it was) or "new" (a sound file)
def there(d):
    out = {}
    for f in sorted(os.listdir(d)):
        if f.endswith((".wav", ".flac", ".mid")):
            with open(os.path.join(d, f), "rb") as h:
                b = h.read(4)
            out[f] = "mine" if b == b"mine" else "new" if b in (b"RIFF", b"fLaC", b"MThd") else repr(b)
    return out


def window(tree, name):
    return any(r[0] == "1" and r[3] == name for r in tree)


def question(tree):
    return [r for r in tree if r[1].startswith("##confirm")]


def button(tree, name):
    at = [r for r in question(tree) if r[3] == name]
    return at[0] if at else [""] * 7 + ["0,0,0,0"]


EXPORT = ["mod ctrl 1", "key r", "mod ctrl 0"]
ALL = ["mod ctrl 1", "key a", "mod ctrl 0"]
FINISH = ["waitfor render-finished 60"]


# The Export window with this folder (and `more` done in it), then the steps: the trees from the one before the first step on
def go(tag, d, steps, more=(), meanwhile=None):
    pre = [EXPORT, ["a11y tree focus export/folder", "key enter"], ALL + ["text " + d], ["key kpenter"]] + list(more)
    return run(tag, pre + steps, (meanwhile[0] + len(pre) - 1, meanwhile[1]) if meanwhile else None)[len(pre) - 1:]


STEMS = [["a11y tree focus export/splitmode[#option:1]", "key enter"]]  # Separate files: a file per mixer track
ENTER = ["a11y tree focus export/render", "key enter"]
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)

d = folder("none")
t = go("none", d, [ENTER, FINISH])
ok(not question(t[1]) and list(there(d).values()) == ["new"], "nothing there: no question, one file (%s)" % there(d))
NAME = list(there(d))[0] if there(d) else "song.wav"
STEM = NAME[:-4]
SECOND = STEM + " 2.wav"

d = folder("esc", NAME)
t = go("esc", d, [ENTER, [], ["key n"], ["key escape"], []])
ok(len(question(t[1])) >= 3 and [r[3] for r in question(t[1]) if r[2] == "button"] == ["Cancel", "Replace", "Keep both"], "one file: the question is open (%s)" % [r[2:4] for r in question(t[1])])
ok(question(t[2]) and window(t[2], "Export audio"), "one file: the Enter that asked for the export does not answer")
ok(focus(t[1])[3] == "Keep both", "one file: the keys start on Keep both (%s)" % focus(t[1])[1:4])
ok(bool(question(t[3])), "one file: N answers nothing")
ok(not question(t[5]) and window(t[5], "Export audio") and there(d) == {NAME: "mine"}, "one file: Esc goes back to the Export window, nothing written (%s)" % there(d))
ok(focus(t[5])[1] == "export/render", "one file: and the focus is back on Render (%s)" % focus(t[5])[1:4])

d = folder("keep", NAME)
t = go("keep", d, [ENTER, ["key enter"], FINISH])
ok(not window(t[2], "Export audio") and there(d) == {NAME: "mine", SECOND: "new"}, "one file: Enter keeps both (%s)" % there(d))

d = folder("replace", NAME)
t = go("replace", d, [ENTER, ["mod shift 1", "key tab", "mod shift 0"], ["key enter"], FINISH])
ok(focus(t[2])[3] == "Replace" and there(d) == {NAME: "new"}, "one file: Shift+Tab, Enter: Replace writes over it (%s, %s)" % (focus(t[2])[3], there(d)))

for name, after in (("Replace", {NAME: "new"}), ("Keep both", {NAME: "mine", SECOND: "new"}), ("Cancel", {NAME: "mine"})):
    d = folder("mouse", NAME)
    look = go("mouse_find", d, [[]])
    render = [r for r in look[1] if r[1] == "export/render"][0]
    look = go("mouse_ask", d, [click(render), []])
    ok(bool(question(look[2])), "with the mouse: Render asks")
    t = go("mouse", d, [click(render), click(button(look[2], name)), [] if name == "Cancel" else FINISH])
    ok(there(d) == after and window(t[3], "Export audio") == (name == "Cancel"), "with the mouse: %s (%s)" % (name, there(d)))

# several: a file per mixer track
d = folder("parts")
go("parts", d, [ENTER, FINISH], STEMS)
parts = list(there(d))
ok(len(parts) >= 5, "several: a file per mixer track (%s)" % parts)
for count in (1, 3, len(parts)):
    d = folder("some", *parts[:count])
    t = go("some_%d" % count, d, [ENTER, ["key enter"], FINISH], STEMS)
    want = {p: "mine" for p in parts[:count]}
    want.update({p[:-4] + " 2.wav" if p in parts[:count] else p: "new" for p in parts})
    ok(bool(question(t[1])) and not question(t[2]) and there(d) == want, "several, %d there: one question, only those get a number (%s)" % (count, there(d)))
d = folder("some_over", *parts[:3])
t = go("some_over", d, [ENTER, ["mod shift 1", "key tab", "mod shift 0"], ["key enter"], FINISH], STEMS)
ok(there(d) == {p: "new" for p in parts}, "several: Replace writes over them (%s)" % there(d))

# while the question is open

def between(tag, first, do, keys):
    d = folder(tag, *first)
    wait = ['waitfor "file:%s" 30' % os.path.join(OUT, tag, "go")]
    t = go(tag, d, [ENTER, wait] + keys + [FINISH], meanwhile=(1, lambda: do(d)))
    ok(bool(question(t[1])), "%s: asked" % tag)
    return there(d)


def add(name):
    return lambda d: open(os.path.join(d, name), "w").write("mine")


got = between("comes", [NAME], add(SECOND), [["key enter"]])
ok(got == {NAME: "mine", SECOND: "mine", STEM + " 3.wav": "new"}, "the next name is taken while the question is open: the one after (%s)" % got)
got = between("goes", [NAME], lambda d: os.remove(os.path.join(d, NAME)), [["key enter"]])
ok(got == {NAME: "new"}, "the old file goes while the question is open: its name is free (%s)" % got)

# every other question of this kind: Enter still says yes, also at once after the question came
def rack(tree):
    return [r[3] for r in tree if re.match(r"channelRack/row\[[^]]*\]/name$", r[1])]


first = run("rack", [[]])[0]
second = [r for r in first if re.match(r"channelRack/row\[[^]]*\]/select$", r[1])][1]
TWO = ["mod ctrl 1"] + click(second) + ["mod ctrl 0"]
DELETE = ["mod shift 1", "key delete", "mod shift 0"]
t = run("yes", [TWO, DELETE, ["key enter"], []])
ok([r[3] for r in question(t[1]) if r[2] == "button"] == ["Cancel", "Delete"] and rack(t[1]) == rack(first), "deleting two channels asks")
ok(not question(t[3]) and rack(t[3]) == rack(first)[2:], "deleting two channels: Enter deletes them (%s)" % rack(t[3]))
t = run("yes_at_once", [TWO, DELETE + ["key enter"], []])
ok(not question(t[2]) and rack(t[2]) == rack(first)[2:], "deleting two channels: Enter right after the question came, too (%s)" % rack(t[2]))

# the command line
d = folder("cli", NAME)
r = subprocess.run([CLI, "render", os.path.abspath(SONG), "-o", os.path.join(d, NAME)], stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=120)
ok(r.returncode == 0 and there(d) == {NAME: "new"}, "the command line replaces and asks nothing (%s, %s)" % (r.returncode, there(d)))
print("%d failures" % len(failures))
sys.exit(1 if failures else 0)
