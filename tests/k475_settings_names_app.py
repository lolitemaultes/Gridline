#!/usr/bin/env python3
# Gridline - K-475: every page of Settings for a screen reader (hidden app, isolated config folder and HOME, SDL's dummy audio driver,
# Studio, 1440x900). Each page is opened and scrolled from its top to its end; every control on the way has a name in the accessibility
# tree (the MIDI page's lists and sliders, the layout cards and their two switches, a version limit and the shortcuts' filter had none).
#   python3 k475_settings_names_app.py <gridline-app> <out dir>
import os
import re
import shutil
import subprocess
import sys

APP, OUT = sys.argv[1:3]
PAGES, STEPS = 15, 9
CONTROLS = {"button", "toggle", "checkbox", "radio", "comboBox", "slider", "textField", "tab", "unknown"}
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


shutil.rmtree(OUT, ignore_errors=True)
cfg = os.path.join(OUT, "cfg")
os.makedirs(os.path.join(cfg, "gridline"))
with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
    f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
fr, lines = 25, ["5 toasts clear", "6 a11y tree on", "15 key f10"]
for page in range(PAGES):
    lines.append("%d a11y tree press settings/tab[#option:%d]" % (fr, page))
    fr += 10
    for step in range(STEPS):
        lines.append("%d a11y tree dump %s" % (fr, os.path.join(OUT, "%d_%d.tsv" % (page, step))))
        lines.append("%d move 900 500" % (fr + 1))
        lines.append("%d wheel -4" % (fr + 2))
        fr += 22  # (the scroll glides)
lines.append("%d quit discard" % fr)
with open(os.path.join(OUT, "keys.txt"), "w") as f:
    f.write("\n".join(lines) + "\n")
env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_SCREEN_READER="1",
           GRIDLINE_NO_NETWORK="1", GRIDLINE_REDUCED_MOTION="1", GRIDLINE_CONFIG_HOME=cfg, HOME=cfg)
r = subprocess.run([APP, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--dev-input",
                    os.path.join(OUT, "keys.txt"), "--frames", str(fr + 30)], env=env, capture_output=True, text=True, timeout=500)
ok(r.returncode == 0, "the app ran (%s)" % r.returncode)

names, tabs = {}, 0
for page in range(PAGES):
    title, seen, nameless = "?", set(), {}
    for step in range(STEPS):
        p = os.path.join(OUT, "%d_%d.tsv" % (page, step))
        rows = [l.rstrip("\n").split("\t") for l in open(p, encoding="utf-8")] if os.path.exists(p) else []
        rows = [x + [""] * (8 - len(x)) for x in rows if len(x) > 3]
        title = next((d[3] for d in rows if d[1] == "settings/tab[#option:%d]" % page and "selected" in d[5]), title)
        for d in rows:
            if d[1].startswith("settings/") and d[2] in CONTROLS:
                seen.add(d[1])
                names.setdefault((title, d[3]), d)
                tabs = max(tabs, 1 + int(d[1][21:-1]) if d[1].startswith("settings/tab[#option:") else 0)
                if not d[3].strip():
                    nameless[d[1]] = d[2]
    ok(title != "?" and len(seen) > PAGES, "%s: opened (%d controls)" % (title, len(seen)))
    ok(not nameless, "%s: every control has a name (without: %s)" % (title, sorted(nameless)))
# (one tree: a row that reads like another one cannot be told from it)
for step in range(STEPS):
    p = os.path.join(OUT, "%d_%d.tsv" % (13, step))
    rows = [l.rstrip("\n").split("\t") for l in open(p, encoding="utf-8")] if os.path.exists(p) else []
    bar = [d[2] + " " + d[3] for d in rows if len(d) > 3 and re.match(r"settings/(on|up|down|alwaysShown|earlierInTheBar|laterInTheBar)(~\d+)?$", d[1])]
    ok(step > 0 or len(bar) > 20, "Layouts: the control bar's rows are in the tree (%d)" % len(bar))
    ok(len(set(bar)) == len(bar), "Layouts, step %d: each control of the bar's rows is read once, under a name of its own (%s)" % (step, sorted({b for b in bar if bar.count(b) > 1})))
ok(tabs == PAGES, "every page was looked at (%d of %d)" % (PAGES, tabs))
for page, name, value in (("MIDI", "Note-on velocity", "Linear"), ("MIDI", "Omni preview channel", "Off"), ("MIDI", "Soft velocity", None), ("MIDI", "Sync to", "Internal"),
                          ("Shortcuts", "Filter", "All windows"), ("Interface", "Studio", None), ("Interface", "Tracker", None)):
    d = names.get((page, name))
    ok(d is not None and (d[4] == value if value else d[4] != ""), "%s: %s is named as beside it, with its value (%s)" % (page, name, d and d[4]))
ok("selected" in names.get(("Interface", "Studio"), [""] * 8)[5], "the layout in use is told apart")
print("%d failures" % len(failures))
sys.exit(1 if failures else 0)
