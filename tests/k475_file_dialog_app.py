#!/usr/bin/env python3
# Gridline - K-475: a dialog's first keys, opened by keyboard. The app runs hidden (isolated config folder and HOME, SDL's
# dummy audio driver, real key events through --dev-input, the accessibility tree after each step):
#   * the dialog that saves a file starts in the file's name: what is typed goes there; Tab leaves it, Esc closes the dialog;
#   * a Tab pressed while a dialog opens is not lost.
#   python3 k475_file_dialog_app.py <gridline-app> <song> <out dir>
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


# Runs the steps one after another; the tree after each: rows [depth, id, role, name, value, states, hint, place]; and the settings left.
def run(tag, steps, args=(), song=SONG):
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    settings = os.path.join(d, "cfg", "gridline", "settings.json")
    with open(settings, "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
    shutil.copy(song, os.path.join(d, "song.gridline.json"))
    fr, lines = 10, ["5 toasts clear", "6 a11y tree on"]
    for i, step in enumerate(steps):
        for line in ([step] if isinstance(step, str) else step):
            lines.append("%d %s" % (fr, line))
            fr += 3
        fr += 12
        lines.append("%d a11y tree dump %s" % (fr, os.path.join(d, "%d.tsv" % i)))
        fr += 3
    lines.append("%d quit discard" % fr)
    with open(os.path.join(d, "keys.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
               GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_NO_NETWORK="1", GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"), HOME=os.path.join(d, "cfg"))
    r = subprocess.run([APP, os.path.join(d, "song.gridline.json"), *args, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size",
                        "1440x900", "--layout", "studio", "--frames", str(fr + 30), "--dev-input", os.path.join(d, "keys.txt")],
                       env=env, capture_output=True, text=True, timeout=240)
    ok(r.returncode == 0, "%s: the app ran (%s)" % (tag, r.returncode))
    run.said = r.stdout
    trees = []
    for i in range(len(steps)):
        p = os.path.join(d, "%d.tsv" % i)
        rows = [l.rstrip("\n").split("\t") for l in open(p, encoding="utf-8")] if os.path.exists(p) else []
        trees.append([r + [""] * (8 - len(r)) for r in rows if len(r) > 3])
    with open(settings) as f:
        return trees, json.load(f).get("values", {})


def fromFile(*items):
    lines = ["a11y tree focus menuBar/file", "key enter"]
    for i in range(len(items)):
        lines.append("a11y tree press menuBar/file/" + "/".join(items[:i + 1]))
    return lines


def focused(tree):
    return next((r for r in tree if "focused" in r[5] and r[2] not in ("window", "pane", "app")), [""] * 8)


shutil.rmtree(OUT, ignore_errors=True)
SAVE = fromFile("export", "songAsMidiFile")
t, _ = run("save", [SAVE, "text zebra", "key escape"])
at = [focused(x) for x in t]
ok(at[0][3] == "File name" and at[1][3:5] == ["File name", "zebra"], "opened by keyboard it starts in the name, and typing replaces that (%s)" % [r[1:5] for r in at[:2]])
ok(not [r for r in t[2] if r[1].startswith("##filedialog")] and at[2][1] == "menuBar/file", "Esc closes it, the menu has the focus again (%s)" % at[2][1])
t, _ = run("leave", [SAVE + ["text zebra"], "key tab"])
at = [focused(x) for x in t]
ok(at[0][1] and at[1][1].startswith("##filedialog/") and at[1][1] != at[0][1], "Tab goes on from the name to the next control (%s)" % [r[1] for r in at])
OPEN = fromFile("newFromLoopStarter")
later, _ = run("later", [OPEN, "key tab"])
early, _ = run("early", [OPEN + ["key tab"]])
want, got = focused(later[1])[1], focused(early[0])[1]
ok(want and want != focused(later[0])[1] and got == want, "a Tab pressed while a dialog opens is not lost (%s, pressed later %s)" % (got, want))
print("%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)
