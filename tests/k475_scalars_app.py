#!/usr/bin/env python3
# Gridline - K-475: every ImGui drag or slider (a field whose value is drawn by ImGui: the mixer inspector's input trim,
# the settings' numbers, ...) carries its text as shown in the accessibility tree, so a screen reader hears it. The app
# runs hidden (isolated config folder and HOME, SDL's dummy audio driver, 1440x1600) in Studio, in the Tracker layout
# and on each Settings page; on each, `a11y tree scalars` lists every such field (named here, one line each) and how
# many have no value (fields scrolled out of view are not in the tree, so not here either). Checked:
#  * no field anywhere without its value;
#  * the mixer inspector's input trim is a slider whose value is its text as shown, "+0.0 dB";
#  * the sweep found fields (so a run that lists none fails).
#   python3 k475_scalars_app.py <gridline-app> <song> <out dir>
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = []
SETTINGS_PAGES = 15


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


def run(tag, layout, extra):
    d = os.path.join(OUT, tag)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "%s"}}\n' % layout)
    shutil.copy(SONG, os.path.join(d, "song.gridline.json"))
    dump = os.path.join(d, "tree.tsv")
    with open(os.path.join(d, "keys.txt"), "w") as f:
        f.write("4 a11y tree on\n14 a11y tree scalars\n16 a11y tree dump %s\n18 quit discard\n" % dump)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
               GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_CONFIG_HOME=cfg, HOME=cfg)
    r = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16",
                        "--size", "1440x1600", "--layout", layout, "--frames", "40", "--dev-input", os.path.join(d, "keys.txt")] + extra,
                       env=env, capture_output=True, text=True, timeout=300)
    fields = re.findall(r"A11Y_SCALAR id=(.*?) role=(\S+) name=(.*?) value=(.*)", r.stdout)
    m = re.search(r"A11Y_SCALARS n=(\d+) unvalued=(\d+)", r.stdout)
    rows = []
    if os.path.exists(dump):
        with open(dump, encoding="utf-8") as f:
            rows = [l.rstrip("\n").split("\t") for l in f if not l.startswith("#")]
    return r, fields, m, rows


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
views = [("studio", "studio", []), ("tracker", "tracker", [])] + [("settings%d" % p, "studio", ["--show", "settings:%d" % p])
                                                                     for p in range(SETTINGS_PAGES)]
total = 0
for tag, layout, extra in views:
    r, fields, m, rows = run(tag, layout, extra)
    ok(r.returncode == 0 and m is not None, "%s: the app ran and listed its drag and slider fields (%s)" % (tag, r.returncode))
    for fid, frole, fname, fvalue in fields:
        print("  %s: %s %s %r = %r" % (tag, fid, frole, fname, fvalue))
    empty = [f[0] for f in fields if not f[3].strip()]
    ok(m is not None and int(m.group(2)) == 0 and not empty, "%s: every drag or slider field has its value as shown %s" % (tag, empty or ""))
    total += len(fields)
    if tag == "studio":
        trim = [c for c in rows if len(c) > 4 and c[1] == "mixer/inspector/input/trim"]
        ok(len(trim) == 1 and trim[0][2] == "slider" and trim[0][4] == "+0.0 dB",
           "studio: the mixer inspector's input trim is a slider whose value is \"+0.0 dB\" (%s)" % (trim[0][2:5] if trim else "not found"))
ok(total >= 10, "the sweep found the app's drag and slider fields (%d)" % total)

if failures:
    print("FAILED: %d" % len(failures))
    sys.exit(1)
print("all passed")
