#!/usr/bin/env python3
"""Gridline - Studio opened from another layout has its panes where a start in Studio has them. From the Tracker its sidebar came out 1 px
narrower (212 for 213 px at 1440x900): the panes built for the new layout were scaled once more by the difference of the two margins.

  python3 studio_after_tracker_app.py <gridline-app> <song.gridline.json> <out dir>
"""
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
shutil.rmtree(OUT, ignore_errors=True)
bad = 0


def check(ok, what):
    global bad
    bad += not ok
    print(("ok - " if ok else "FAIL: ") + what)


def panes(name, layout, size, more=()):
    """The dock tree at the end of a run: every pane's place, size and windows."""
    d = os.path.join(OUT, name)
    os.makedirs(os.path.join(d, "gridline"))
    song = os.path.join(d, "song.gridline.json")
    shutil.copyfile(SONG, song)
    with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": layout}}, f)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=d, HOME=d)
    report = os.path.join(d, "report.txt")
    p = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", size, *more, "--screenshot", os.path.join(d, "end.ppm"),
                        "--style-report", report, "--frames", "90"], env=env, capture_output=True, text=True, timeout=240, stdin=subprocess.DEVNULL)
    text = open(report).read() if os.path.exists(report) else ""
    check(p.returncode == 0 and text, "%s: the app ran (exit %d)" % (name, p.returncode))
    layout_now = re.search(r"^layout (\w+)", text, re.M)
    return layout_now and layout_now[1], re.findall(r"^dock .*", text, re.M)


for size in ("1440x900", "1920x1080"):
    start = panes("start_" + size, "studio", size)
    other = panes("tracker_" + size, "tracker", size)
    switched = panes("switched_" + size, "tracker", size, ["--switch-layout", "studio@40"])
    check(start[0] == "studio" and len(start[1]) >= 3 and other[0] == "tracker" and other[1] != start[1], "%s: Studio and the Tracker are different ones" % size)
    check(switched == start, "%s: from the Tracker, Studio's panes are where a start has them %s" % (size, [x for x in switched[1] if x not in start[1]][:2]))
print("%d failures" % bad)
sys.exit(1 if bad else 0)
