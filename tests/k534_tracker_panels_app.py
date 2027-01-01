#!/usr/bin/env python3
# Gridline - K-534 sweep: the Tracker's Settings > Layouts > Panels has no Pane column any more (the Tracker has one
# pane with tabs, so the combo only ever offered "Side") and no footnote about dragging tabs between panes (tabs do
# not move between panes), and no Back home column (every window there is always in its home pane, so the button
# could never be used). Checked in the real app (hidden, isolated config folder and HOME, SDL's dummy audio):
#   1. The Tracker: the Panels section and its table still draw (its header, its columns, a window's row and its
#      Open at start value); no Pane combo is drawn and neither the Pane header, the footnote nor Back home is asked for.
#   2. Studio: its Panels text is as it was.
#   python3 k534_tracker_panels_app.py <gridline-app> <song> <out dir>
import json
import os
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = []
passed = 0
FOOTNOTE = "The main area keeps its own view; dragging a tab between panes does the same."


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
        print("ok - " + msg, flush=True)
    else:
        failures.append(msg)
        print("FAIL: " + msg, flush=True)
    return cond


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)


def run(tag, layout, lines):
    d = os.path.join(OUT, tag)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": layout}}, f)
    song = os.path.join(d, "song.gridline.json")
    shutil.copyfile(SONG, song)
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("\n".join(lines) + "\n")
    trace = os.path.join(d, "i18n.txt")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, "home"), GRIDLINE_DEV_I18N_TRACE=trace, GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    args = [APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--show", "settings:13",
            "--dev-input", script, "--frames", "40"]
    r = subprocess.run(args, env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: gridline-app ran (%d)" % (tag, r.returncode))
    asked = set()
    if os.path.exists(trace):
        with open(trace, encoding="utf-8") as f:
            asked = set(x for x in f.read().splitlines() if x)
    return r.stdout, asked


# ---- 1. The Tracker (its Settings window opens from its own Settings page).
out, asked = run("tracker", "tracker", ["20 tracker page Settings", "26 move 700 700", "28 wheel -3", "34 paths"])
ok("PANELS" in asked, "tracker: the Panels section draws")
ok("Window" in asked and "Open at start" in asked, "tracker: its table keeps the Window and Open at start columns")
ok("Notes (project / track notes)" in asked and "Browser" in asked, "tracker: the windows of the side pane have their rows")
ok("Inspector (clip / track cards + two channel strips)" in asked and "Inspector (region / cell / track cards + two channel strips)" not in asked,
   "tracker: the Inspector's row names clips, not regions or cells")
ok("no" in asked, "tracker: a row shows whether its window opens at start")
ok("path settings/pane " not in out, "tracker: no Pane combo is drawn")
ok("Pane" not in asked, "tracker: no Pane column")
ok(FOOTNOTE not in asked, "tracker: no footnote about dragging tabs between panes")
ok("Back home" not in asked and "Back to the pane it was designed for" not in asked, "tracker: no Back home column")

# ---- 2. Studio: its own Panels text, as before.
out, asked = run("studio", "studio", ["34 paths"])
ok("PANELS" in asked, "studio: the Panels section draws")
ok("Studio's windows dock freely: drag a window's tab to another pane, or out to float. Each workspace keeps where they are." in asked,
   "studio: its Panels text is as it was")
ok("path settings/pane " not in out and FOOTNOTE not in asked and "Back home" not in asked, "studio: no Pane combo, no footnote, no Back home (as before)")

print("%d passed, %d failed" % (passed, len(failures)))
sys.exit(1 if failures else 0)
