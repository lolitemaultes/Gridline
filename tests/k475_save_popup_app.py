#!/usr/bin/env python3
# K-475: the "Save as a user preset" pop-up of a plugin's header hangs from its button, 4 px below it, and so clear of the A | B
# row beside it. It opened at the pointer, over the two buttons. The same place by click (near two corners), Enter and a screen
# reader's press, at 100 % and 200 %. In a narrow
# window at the screen's right edge it moves left and stays whole. Enter still saves, Esc still closes. (No room below: k544_menu_button_app checks the shared helper.)
#   python3 k475_save_popup_app.py <gridline-app> <song> <out dir>
import glob
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
GAP = 4.0
bad = 0


def ok(cond, what):
    global bad
    bad += not cond
    print("%s - %s" % ("ok" if cond else "not ok", what), flush=True)


def run(tag, scale, lines, open_=("--chan", "0"), song=SONG):
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, "gridline"))
    with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio", "ui.scaleAuto": False, "ui.scale": scale}}, f)
    shutil.copy(song, os.path.join(d, "song.gridline.json"))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("\n".join(["5 toasts clear", "6 a11y tree on", *lines, '58 a11y tree dump "%s"' % os.path.join(d, "t.tsv")]) + "\n")
    env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_SCREEN_READER="1",
               GRIDLINE_CONFIG_HOME=d, HOME=d)
    r = subprocess.run([APP, os.path.join(d, "song.gridline.json"), *open_, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size",
                        "%dx%d" % (1440 * scale, 900 * scale), "--frames", "62", "--dev-input", os.path.join(d, "in.txt")], env=env, capture_output=True, text=True, timeout=240)
    ok(r.returncode == 0, "%s: the app ran" % tag)
    with open(os.path.join(d, "t.tsv"), encoding="utf-8") as f:
        return [(l.rstrip("\n").split("\t") + [""] * 8)[:8] for l in f][1:]


def rect(r):
    return [float(v) for v in r[7].split(",")]


def named(rows, end):
    at = [r for r in rows if re.match(r"channelSettings\[[^/]*\]/%s$" % end, r[1])]
    return (at[0][1], rect(at[0])) if at else (None, None)


def popup(rows):
    at = [rect(r) for r in rows if r[0] == "1" and r[1].startswith("##Popup")]
    return at[0] if len(at) == 1 else None


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
for scale in (1, 2):
    rest = run("rest_%d" % scale, scale, [])
    save, at = named(rest, "save")
    button = save or ""
    ab = [r for r in rest if r[1].startswith("channelSettings[") and r[3] in ("A", "B", "Compare: state A", "Compare: state B") and r[2] in ("button", "toggle", "radio")]
    ok(at is not None and len(ab) == 2, "%d: the Save button and the A | B row are there (%s, %s)" % (scale, at, [r[1] for r in ab]))
    if not at or len(ab) != 2:
        continue
    foot = max(rect(r)[3] for r in ab)
    click = "34 move %d %d\n36 down 0\n38 up 0"
    ways = [("corner", click % (at[0] + 3, at[1] + 3)), ("far_corner", click % (at[2] - 3, at[3] - 3)),
            ("enter", "30 a11y tree focus %s\n34 key enter" % save), ("press", "34 a11y tree press %s" % save)]
    for how, lines in ways[1:2] if scale == 2 else ways:
        tag = "%s_%d" % (how, scale)
        p = popup(run(tag, scale, lines.split("\n")))
        ok(p is not None, "%s: the pop-up is open" % tag)
        if p:
            ok(abs(p[0] - at[0]) <= 1 and abs(p[1] - at[3] - GAP) <= 1, "%s: it hangs from the button (%+.1f px beside, %+.1f px below it)" % (tag, p[0] - at[0], p[1] - at[3]))
            ok(p[1] >= foot, "%s: it leaves the A | B row free (begins %.1f px under it)" % (tag, p[1] - foot))

# A narrow plugin window (Trim) at the screen's right edge: no room to the right of the button, so the pop-up moves left.
with open(SONG, encoding="utf-8") as f:
    song = json.load(f)
song["mixer"][1]["slots"][0] = {"enabled": True, "mix": 1, "plugin": {"type": "gl.minitrim", "params": []}}
narrow = os.path.join(OUT, "narrow.gridline.json")
with open(narrow, "w", encoding="utf-8") as f:
    json.dump(song, f)
fx = ("--fx", "1", "0")
for scale in (1, 2):
    win = [rect(r) for r in run("edge_find_%d" % scale, scale, [], fx, narrow) if r[0] == "1" and r[1] == "fxeditor"]
    ok(len(win) == 1, "edge_%d: Trim's window is open (%s)" % (scale, win))
    if len(win) != 1:
        continue
    x, y = (win[0][0] + win[0][2]) / 2, win[0][1] + 12  # its title
    drag = ["8 move %d %d" % (x, y), "10 down 0", "12 move %d %d" % (x + 200, y), "14 move %d %d" % (x + 1440 - win[0][2], y), "18 up 0"]
    rows = run("edge_rest_%d" % scale, scale, drag, fx, narrow)
    side = next(rect(r)[2] for r in rows if r[0] == "1" and r[1] == "fxeditor")
    save = next((rect(r) for r in rows if re.match(r"fxEditor\[[^\]]*\]/save$", r[1])), None)
    ok(save is not None and side >= 1430, "edge_%d: it stands at the right edge (%.0f of 1440), with its Save button (%s)" % (scale, side, save))
    if not save:
        continue
    row = [r for r in rows if r[1].startswith("fxEditor[") and rect(r)[1] < save[3] and rect(r)[3] > save[1]]
    p = popup(run("edge_%d" % scale, scale, drag + (click % (save[0] + 3, save[1] + 3)).split("\n"), fx, narrow))
    ok(p is not None, "edge_%d: the pop-up is open" % scale)
    if p:
        over = [r[1] for r in row if rect(r)[0] < p[2] and rect(r)[2] > p[0] and rect(r)[1] < p[3] and rect(r)[3] > p[1]]
        ok(save[0] + p[2] - p[0] > 1437, "edge_%d: (it would not fit to the right of the button)" % scale)
        ok(p[0] >= 3 and p[2] <= 1437, "edge_%d: it is whole, with its margin (%.0f to %.0f of 1440)" % (scale, p[0], p[2]))
        ok(p[1] >= save[3] and not over, "edge_%d: below the button, over nothing of the header's row (%s)" % (scale, over))

rows = run("saves", 1, ["30 a11y tree press %s" % button, "40 text X9", "44 key enter"])
names = [os.path.basename(p) for p in glob.glob(os.path.join(OUT, "saves", "**", "*X9*"), recursive=True)]
ok(popup(rows) is None and len(names) >= 1, "Enter saves the preset and closes the pop-up (%s)" % names)
rows = run("esc", 1, ["30 a11y tree press %s" % button, "44 key escape"])
ok(popup(rows) is None, "Esc closes the pop-up")
print("%d failed" % bad)
sys.exit(bad > 0)
