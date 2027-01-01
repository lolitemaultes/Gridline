#!/usr/bin/env python3
# Gridline - K-475: a control keeps its id in the accessibility tree while its tooltip shows and while a popup it opened is up
# (the window that opens then used to give the control its own name, "tooltip00", so a screen reader lost the control it stood
# on). The app runs hidden (isolated config folder and HOME, Studio). For each control: focus asked for as a screen reader
# asks, a dump at once, a dump once the tooltip has shown. The same node, still the one with the focus, with the same name and
# description; the tooltip is no node of its own. Then Enter on the header's Save button: its popup opens, the button keeps its id.
#   python3 k475_tooltip_id_app.py <gridline-app> <song> <out dir>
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


def run(tag, lines, frames, dumps):
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
    with open(os.path.join(d, "keys.txt"), "w") as f:
        f.write("\n".join(l.replace("@", d + os.sep) for l in lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
               GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"), HOME=os.path.join(d, "cfg"))
    r = subprocess.run([APP, SONG, "--chan", "0", "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--layout", "studio",
                        "--frames", str(frames), "--dev-input", os.path.join(d, "keys.txt")], env=env, capture_output=True, text=True, timeout=240)
    ok(r.returncode == 0, "%s: the app ran (%s)" % (tag, r.returncode))
    trees = []
    for n in range(dumps):
        path = os.path.join(d, "%d.tsv" % n)
        rows = []
        if os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                rows = [(l.rstrip("\n").split("\t") + [""] * 8)[:8] for l in f if not l.startswith("#")]
        trees.append({x[1]: x for x in rows})
    return trees, r.stdout


def focused(tree):
    return [x[1] for x in tree.values() if "focused" in x[5].split() + x[5].split(",") and x[2] not in ("window", "pane")]


shutil.rmtree(OUT, ignore_errors=True)
trees, _ = run("list", ["6 a11y tree on", "14 a11y tree dump @0.tsv"], 20, 1)
head = [i for i, x in trees[0].items() if re.match(r"channelSettings\[[^/]*\]/(prev|preset|next|save|presets|power|fold)$", i)]
ids = head + ["topBar/metronome"]
ok(len(head) >= 3 and "topBar/metronome" in trees[0], "controls to try (%s)" % ", ".join(ids))

lines, fr = ["6 a11y tree on"], 14
for k, i in enumerate(ids):
    lines += ["%d a11y tree focus %s" % (fr, i), "%d a11y tree dump @%d.tsv" % (fr + 8, 2 * k), "%d a11y tree dump @%d.tsv" % (fr + 90, 2 * k + 1), "%d tooltip" % (fr + 91)]
    fr += 96
trees, out = run("tooltips", lines, fr + 5, 2 * len(ids))
tips = re.findall(r"^tooltip frame \d+: ?(.*)$", out, re.M)
ok(len(tips) == len(ids) and len(set(filter(None, tips))) >= 3, "tooltips showed for the focused controls (%s)" % tips)
for k, i in enumerate(ids):
    a, b = trees[2 * k], trees[2 * k + 1]
    ok(i in a and focused(a) == [i], "%s: has the focus (%s)" % (i, focused(a)))
    ok(i in b and focused(b) == [i] and a.get(i, [])[2:7] == b[i][2:7],
       "%s: the same node with its tooltip up: focus, role, name, value, description (%s, %s)" % (i, focused(b), b.get(i, ["", "", "", "", "", "", ""])[2:7]))
    ok(not [x for x in b if "ooltip" in x], "%s: the tooltip is no control (%s)" % (i, [x for x in b if "ooltip" in x]))

save = next((i for i in head if i.endswith("/save")), "")
trees, _ = run("popup", ["6 a11y tree on", "14 a11y tree focus " + save, "22 a11y tree dump @0.tsv", "23 key enter", "40 a11y tree dump @1.tsv"], 46, 2)
new = [x for x in trees[1] if x not in trees[0]]
ok(any("menu[savepreset]" in x for x in new), "Enter opens the popup (%s)" % new)
ok(save in trees[1] and trees[1][save][3] == trees[0].get(save, [""] * 8)[3], "the button that opened it keeps its id (%s)" % [x for x in trees[1] if x.startswith(save.rsplit("/", 1)[0])][:9])

print("%d failed" % len(failures))
sys.exit(1 if failures else 0)
