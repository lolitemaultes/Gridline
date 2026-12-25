#!/usr/bin/env python3
"""Gridline - K-575: Plasma's Play page shows each card's switch once, as Off | On (fail-first: the Arpeggiator card had a
second one, On | Off, at its right end; both set the same parameter).

    python3 k575_plasma_switch_app.py <gridline-app> <outdir>
"""
import os
import shutil
import subprocess
import sys

APP, OUT = (os.path.abspath(a) for a in sys.argv[1:3])
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(os.path.join(OUT, "home"))
with open(os.path.join(OUT, "in.txt"), "w") as f:
    f.write("10 move 835 136\n14 down 0\n15 up 0\n30 move 20 880\n")
env = dict(os.environ, HOME=os.path.join(OUT, "home"), GRIDLINE_CONFIG_HOME=OUT, GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_PLUGIN_SCAN="1",
           SDL_AUDIODRIVER="dummy", GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(OUT, "sentinel"))
env.pop("GRIDLINE_PLUGIN_WINDOW_SIZE", None)  # (the click is at the size a plugin window opens at)
r = subprocess.run([APP, "--plugin", "gl.plasma", "--hidden", "--no-update-check", "--no-ui-sounds", "--size", "1440x900", "--frames", "50", "--dev-input",
                    os.path.join(OUT, "in.txt"), "--screenshot", os.path.join(OUT, "x.ppm"), "--align-audit", os.path.join(OUT, "a.tsv")],
                   env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=280)
if r.returncode != 0:
    print("FAIL: the app ran (%d)" % r.returncode)
    sys.exit(1)
with open(os.path.join(OUT, "a.tsv.texts.tsv"), encoding="utf-8") as f:
    texts = [(c[8], float(c[1]), float(c[2]) + float(c[4]) / 2) for c in (line.split("\t") for line in f.read().splitlines()[1:])]
fails = 0
for card, sub in (("Arpeggiator", "playsheldnotesoneatatime"), ("Phrases", "onekeyplaysawholepattern")):
    head = next((t for t in texts if t[0] == sub), None)
    if not head:
        print("FAIL: the %s card is shown" % card)
        fails += 1
        continue
    name = max((t for t in texts if t[0] == card and abs(t[2] - head[2]) < 4 and t[1] < head[1]), key=lambda t: t[1])
    # the card's header row, from its left end to the next card's (or the page's end)
    row = sorted((t for t in texts if t[0] in ("On", "Off") and abs(t[2] - head[2]) < 8 and name[1] - 80 < t[1] < head[1] + 900), key=lambda t: t[1])
    # (the Phrases card starts right of the Arpeggiator's: leave its own pair out)
    if card == "Arpeggiator":
        nxt = next(t for t in texts if t[0] == "Phrases" and abs(t[2] - head[2]) < 4)
        row = [t for t in row if t[1] < nxt[1] - 80]
    words = [t[0] for t in row]
    good = words == ["Off", "On"] and row[1][1] < name[1]
    print(("ok - " if good else "FAIL: ") + "%s: one switch, Off then On, before the card's name (%s)" % (card, " ".join(words)))
    fails += 0 if good else 1
sys.exit(1 if fails else 0)
