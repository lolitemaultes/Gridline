#!/usr/bin/env python3
# Gridline - K-475: the small boxes that ask for a name, opened and used by keyboard alone: a folder tab of the Browser
# (its menu's "Rename tab..."), a record setup (save, rename), a layer preset, Export's file name as text. The app runs
# hidden (isolated config folder and HOME, SDL's dummy audio driver, real key events through --dev-input, the
# accessibility tree after each step). In each box:
#   * it opens with the keys in its field, and the field has a name for a screen reader; what is typed goes there;
#   * Tab and Shift+Tab reach every control of the box, each with a name, and stay in it;
#   * Esc closes the box alone, changes nothing and gives the focus back to the control it came from;
#   * Enter in the field keeps the name.
#   python3 k475_rename_boxes_app.py <gridline-app> <song> <out dir>
import glob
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


def shift(*keys):
    return ["mod shift 1"] + ["key " + k for k in keys] + ["mod shift 0"]


LIB = os.path.abspath(os.path.join(OUT, "samples"))
MENU = shift("f10")
# box, what brings its control up, that control, the keys that open the box from it, the field's name
BOXES = [("a Browser tab's name", ["browser addtab \"%s\"" % LIB], r"^browser/tabs/tab", "samples", MENU + ["key enter"], "Tab name"),
         ("a new record setup", ["recwindow 4"], r"^recordwindow/", "Save the current setup...", ["key enter"], "Name"),
         ("a record setup's new name", ["recwindow 4", "a11y tree focus recordwindow/saveTheCurrentSetup", "key enter", "text one", "key enter"],
          r"^recordwindow/", "Rename...", ["key enter"], "Name"),
         ("a layer preset", ["layered load 0"], r"/saveLayer$", "Save layer...", ["key enter"], "Preset name"),
         ("Export's name as text", ["a11y tree focus menuBar/file", "mod ctrl 1", "key r", "mod ctrl 0"], r"^export/more$", "More...",
          ["key enter", "key up", "key enter"], "File name")]

shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(LIB)
for k, (what, setup, path, label, keys, name) in enumerate(BOXES):
    start = run("%d_find" % k, [setup])[0]
    door = [r[1] for r in start if re.search(path, r[1]) and r[3] == label]
    ok(len(door) == 1, "%s: the control that opens it is in the tree (%s)" % (what, door))
    if len(door) != 1:
        continue
    opened = ["a11y tree focus " + door[0]] + keys
    t = run("%d_box" % k, [setup, opened, ["text zq"]] + [["key tab"]] * 4 + [shift("tab"), ["key escape"], opened, ["text zq", "key enter"], opened])
    field = focus(t[1])
    ok(field[2] == "textField", "%s: opens with the keys in its field (%s)" % (what, field[1:6]))
    if field[2] != "textField":
        continue
    ok(field[3] == name, "%s: the field is called \"%s\" (%s)" % (what, name, field[3]))
    ok(focus(t[2])[1] == field[1] and focus(t[2])[4] == "zq", "%s: what is typed goes there (%s)" % (what, focus(t[2])[1:6]))
    before = {r[1] for r in t[0]}
    box = [r for r in t[2] if r[1] not in before and r[2] in ("textField", "button")]
    way = [focus(x) for x in t[2:8]]
    ok(len(box) >= 2 and {r[1] for r in way} == {r[1] for r in box}, "%s: Tab reaches its %d controls and no other (%s)" % (what, len(box), [r[3] for r in way]))
    ok(way[5][1] == way[3][1] and all(r[3] for r in box), "%s: Shift+Tab goes back, each has a name (%s)" % (what, [r[3] for r in box]))
    ok(focus(t[8])[1] == door[0] and field[1] not in {r[1] for r in t[8]}, "%s: Esc closes it alone, the focus is back (%s)" % (what, focus(t[8])[1:4]))
    ok(focus(t[9])[4] == field[4], "%s: Esc changed nothing (\"%s\", first \"%s\")" % (what, focus(t[9])[4], field[4]))
    if "preset" in what:
        saved = glob.glob(os.path.join(OUT, "%d_box" % k, "cfg", "**", "zq.gllayer"), recursive=True)
        ok(len(saved) == 1, "%s: Enter saves it under that name (%s)" % (what, [os.path.basename(p) for p in saved]))
    elif "new record" in what:
        ok(any(r[3] == "Rename..." and r[1].startswith("recordwindow/") for r in t[10]) and not any(r[3] == "Rename..." and r[1].startswith("recordwindow/") for r in t[8]),
           "%s: Enter saves it" % what)
    else:
        ok(focus(t[11])[4] == "zq", "%s: Enter keeps it (\"%s\")" % (what, focus(t[11])[4]))
# the menu Shift+F10 opens hangs at its control, wherever the mouse is
def place(row):
    return [int(float(v)) for v in row[7].split(",")]


TAB = BOXES[0][1]
start = run("menu_find", [TAB])[0]
tab = [r for r in start if re.search(BOXES[0][2], r[1]) and r[3] == "samples"][0]
for mouse in ("1200 700", "60 300"):
    t = run("menu_" + mouse.split()[0], [TAB + ["sdlmove " + mouse], ["a11y tree focus " + tab[1]], MENU])
    had = {r[1] for r in t[1]}
    menu = [r for r in t[2] if r[0] == "1" and r[1] not in had]
    x0, y0, x1, y1 = place(tab)
    at = place(menu[0]) if menu else [0, 0, 0, 0]
    ok(len(menu) == 1 and x0 <= at[0] < x1 and y1 - 8 <= at[1] <= y1 + 8, "the menu hangs at its tab, the mouse at %s (tab %s, menu %s)" % (mouse, tab[7], at))
print("%d failures" % len(failures))
sys.exit(1 if failures else 0)
