#!/usr/bin/env python3
# K-475: the Performance window's list of what costs most, by keyboard. It is sorted anew every half second. While the keyboard
# focus is on a row the order stays, the focus stays on that device, and Enter opens that device; one that is idle for a moment
# keeps its row. Without the focus on it the list goes on sorting. Studio's window and the Tracker's panel.
# ("perfpanel phase N": the devices' loads take turns, so each phase is another order.)
#   python3 k475_performance_list_app.py <gridline-app> <project> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
bad = 0


def ok(cond, what):
    global bad
    bad += not cond
    print("%s - %s" % ("ok" if cond else "not ok", what), flush=True)


def run(tag, layout, lines, frames):
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, "gridline"))
    with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": layout}}, f)
    shutil.copy(SONG, os.path.join(d, "song.gridline.json"))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("\n".join(["5 toasts clear", "6 a11y tree on", "6 perfpanel phase 0", "8 layout open Performance", *lines]).replace("@", d) + "\n")
    env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_SCREEN_READER="1",
               GRIDLINE_CONFIG_HOME=d, HOME=d)
    r = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16",
                        "--size", "1440x1000", "--frames", str(frames), "--dev-input", os.path.join(d, "in.txt")], env=env, capture_output=True, text=True, timeout=300)
    ok(r.returncode == 0, "%s: the app ran" % tag)
    return r.stdout


def rows(tag, name):  # the list's rows from the top: (id, name, has the focus)
    with open(os.path.join(OUT, tag, name), encoding="utf-8") as f:
        t = [(l.rstrip("\n").split("\t") + [""] * 8)[:8] for l in f][1:]
    out, there = [], False
    for r in t:
        if r[0] == "1":
            there = r[1] == "Performance"
        elif there and re.search(r"\((Channel|Master|Insert \d+|.* \u203a slot \d+)\)$", r[3]):
            out.append((float(r[7].split(",")[1]), r[1], r[3], "focused" in re.split(r"[ ,]", r[5])))
    return [x[1:] for x in sorted(out)]


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
for layout in ("studio", "tracker"):
    # half a second is 31 frames: each phase has 40
    run(layout + "_rest", layout, ["60 a11y tree dump @/0.tsv", "62 perfpanel phase 3", "104 a11y tree dump @/1.tsv"], 108)
    a, b = rows(layout + "_rest", "0.tsv"), rows(layout + "_rest", "1.tsv")
    ok(len(a) >= 5 and len(set(x[1] for x in a)) == len(a), "%s: the list has rows, each with a name of its own (%d)" % (layout, len(a)))
    ok([x[1] for x in a] != [x[1] for x in b], "%s: without the focus the list sorts itself anew" % layout)
    if len(a) < 5:
        continue
    pick = next((x for x in a[1:] if "\u203a" in x[1]), a[2])  # an effect's row
    lines = ["60 a11y tree focus %s" % pick[0], "62 a11y tree dump @/0.tsv"]
    for i in range(1, 7):
        lines += ["%d perfpanel phase %d" % (24 + 40 * i, i), "%d a11y tree dump @/%d.tsv" % (62 + 40 * i, i)]
    lines += ["306 key enter", "316 a11y tree dump @/enter.tsv", "318 a11y esc", "320 perfpanel phase 9", "362 a11y tree dump @/after.tsv"]
    tag = layout + "_focus"
    run(tag, layout, lines, 368)
    seen = [rows(tag, "%d.tsv" % i) for i in range(7)]
    ok(all([x[1] for x in s if x[2]] == [pick[1]] for s in seen), "%s: the focus stays on %s through six new orders (%s)" % (layout, pick[1], [[x[1] for x in s if x[2]] for s in seen]))
    ok(all([x[1] for x in s] == [x[1] for x in seen[0]] for s in seen), "%s: and every row stays where it is" % layout)
    track, slot = re.search(r"\((.*) \u203a slot (\d+)\)$", pick[1]).groups() if "\u203a" in pick[1] else ("", "0")
    with open(SONG, encoding="utf-8") as f:
        want = ["fxEditor[#mixer:%d/slot:%d]" % (m["id"], int(slot)) for m in json.load(f)["mixer"] if m.get("name") == track]
    with open(os.path.join(OUT, tag, "enter.tsv"), encoding="utf-8") as f:
        shown = sorted(set(re.findall(r"fxEditor\[[^\]]*\]", f.read())))
    ok(want and shown == want, "%s: Enter opens that device (%s, wanted %s)" % (layout, shown, want))
    after = rows(tag, "after.tsv")
    ok(after and [x[1] for x in after] != [x[1] for x in seen[0]], "%s: with the focus gone the list sorts itself again" % layout)
print("%d failed" % bad)
sys.exit(bad > 0)
