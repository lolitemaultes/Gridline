#!/usr/bin/env python3
# Gridline - K-546 fix 3 in the real app: a plugin interface in use keeps its own rate while Gridline's
# window draws at its idle pace, and keeps running while Gridline's main window is minimised.
# The heavy CLAP test plugin's interface (a 60 Hz timer, 3 ms a tick) open in its own window, in use
# (GRIDLINE_DEV_EDITOR_ENGAGED=1: as with the pointer over it), the song stopped, hidden and quiet:
#   E-1  visible: Gridline draws at most 25 frames a second (before K-546: 38-46, the interface's rate),
#        while the interface's timer runs at least twice as often as Gridline draws (before: once per frame,
#        45.3 timer ticks against 45.6 frames a second; its absolute rate depends on how long the machine
#        takes to draw a frame, during which no tick can run: about 55 a second here; it must reach 30 whatever
#        the machine, half the interface's own 60 Hz).
#   E-2  Gridline minimised: the interface still gets its turns (5 a second or more; before: none, its timer
#        stopped with Gridline's frames).
#   E-3  the plugin's own window minimised (Gridline's main window on screen; GRIDLINE_DEV_PLUGWIN_MINIMISE=1, as
#        with the desktop's minimise button): nobody sees the interface, so its timer slows to 2-6 turns a second
#        (still alive; before: the full rate of an interface in use, about 55 a second here); a CLAP plugin is told
#        hide (gui->hide once).
#   E-4  minimised, then back on screen (GRIDLINE_DEV_PLUGWIN_MINIMISE=2, at its 48th frame): the plugin is told show
#        again (one hide, and one show more than the run that was never minimised: the restore's) and its timer is
#        back to the rate of an
#        interface in use after the show (at least 30 a second): no plugin left hidden or slowed after a restore.
#   E-5  the plugin's parameters as Gridline's list (--plugin-window-action generic; 64 parameters, nothing moving):
#        each row's text is asked of the plugin once a second, not every frame (at most 800 asks in the run;
#        before K-546: 3728, about 26 rows at every one of 15 frames a second).
# Timing-based: run on an idle machine (perf label).
#   python3 k546_editor_app.py <gridline-app> <GridlineHeavy.clap> <tools/cpu> <out dir>
import json
import os
import sys

app, heavy, tools, out = sys.argv[1:5]
sys.path.insert(0, tools)
import cpurun  # noqa: E402
import hosted_sweep  # noqa: E402

os.makedirs(out, exist_ok=True)
fails = []


def check(ok, what):
    print(("ok - " if ok else "not ok - ") + what, flush=True)
    if not ok:
        fails.append(what)


project = cpurun.make_empty(hosted_sweep.DEMO, os.path.join(out, "empty.gridline.json"))
os.environ["GRIDLINE_DEV_EDITOR_ENGAGED"] = "1"
os.environ["GRIDLINE_PLUGIN_WINDOWS"] = "own"
case = {"n": 1, "where": "inside", "playing": 0, "editor": "open"}
r = hosted_sweep.run_case(app, heavy, project, case, os.path.join(out, "run"), 5, 3, ["visible", "minimised"],
                          {"GRIDLINE_HEAVY_GUI_US": "3000", "GRIDLINE_HEAVY_PARAMS": "64"})
with open(os.path.join(out, "result.json"), "w") as f:
    json.dump(r, f, indent=1)
if "error" in r:
    print(r.get("log", ""))
    check(False, "the app ran and wrote its report (%s)" % r["error"])
    sys.exit(1)
vis, mini = r["states"].get("visible", {}), r["states"].get("minimised", {})
probe = r.get("probe", {})
hz = probe.get("timerHz", 0)
check(probe.get("timerTicks", 0) > 0, "the plugin's interface opened (%d timer ticks)" % probe.get("timerTicks", 0))
fps = vis.get("fps", 99)
check(fps <= 25 and hz >= 2.0 * fps and hz >= 30,
      "E-1: an interface in use: Gridline %.1f frames/s (limit 25), the interface's timer %.1f/s (at least twice that, "
      "and at least 30)" % (fps, hz))
check(mini.get("plugin_ticks", 0) >= 5,
      "E-2: Gridline minimised: the interface still gets %.1f turns/s (at least 5)" % mini.get("plugin_ticks", 0))

os.environ["GRIDLINE_DEV_PLUGWIN_MINIMISE"] = "1"
m = hosted_sweep.run_case(app, heavy, project, case, os.path.join(out, "run_minimised"), 5, 3, ["visible"],
                          {"GRIDLINE_HEAVY_GUI_US": "3000", "GRIDLINE_HEAVY_PARAMS": "64"})
del os.environ["GRIDLINE_DEV_PLUGWIN_MINIMISE"]
with open(os.path.join(out, "result_minimised.json"), "w") as f:
    json.dump(m, f, indent=1)
mp = m.get("probe", {})
mhz = mp.get("timerHz", 99)
check("error" not in m and mp.get("timerTicks", 0) > 0 and 2.0 <= mhz <= 6.0,
      "E-3: the plugin's window minimised: its interface's timer %.1f/s (2 to 6; %d ticks), Gridline %.1f frames/s, "
      "gl-main %.1f%%" % (mhz, mp.get("timerTicks", 0), m.get("states", {}).get("visible", {}).get("fps", -1),
                          m.get("states", {}).get("visible", {}).get("main", -1)))
check(mp.get("guiHides", 0) == 1, "E-3: the CLAP plugin was told hide once (%d)" % mp.get("guiHides", 0))

os.environ["GRIDLINE_DEV_PLUGWIN_MINIMISE"] = "2"
b = hosted_sweep.run_case(app, heavy, project, case, os.path.join(out, "run_restored"), 5, 3, ["visible"],
                          {"GRIDLINE_HEAVY_GUI_US": "3000", "GRIDLINE_HEAVY_PARAMS": "64"})
del os.environ["GRIDLINE_DEV_PLUGWIN_MINIMISE"]
with open(os.path.join(out, "result_restored.json"), "w") as f:
    json.dump(b, f, indent=1)
bp = b.get("probe", {})
opened = probe.get("guiShows", 0)  # (the shows of opening the interface, in the first run: never minimised)
check("error" not in b and bp.get("guiHides", 0) == 1 and opened > 0 and bp.get("guiShows", 0) == opened + 1
      and bp.get("afterShowHz", 0) >= 30,
      "E-4: minimised then restored: hide %d, show %d (1, and %d + 1), the timer %.1f/s after the restore (at least 30)"
      % (bp.get("guiHides", 0), bp.get("guiShows", 0), opened, bp.get("afterShowHz", 0)))
g = hosted_sweep.run_case(app, heavy, project, case, os.path.join(out, "run_generic"), 5, 3, ["visible"],
                          {"GRIDLINE_HEAVY_GUI_US": "3000", "GRIDLINE_HEAVY_PARAMS": "64"},
                          extra_args=["--plugin-window-action", "generic"])
with open(os.path.join(out, "result_generic.json"), "w") as f:
    json.dump(g, f, indent=1)
gp = g.get("probe", {})
check("error" not in g and 0 < gp.get("paramText", 0) <= 800,
      "E-5: the parameter list, nothing moving: %d text asks in the run (1 to 800), Gridline %.1f frames/s"
      % (gp.get("paramText", 0), g.get("states", {}).get("visible", {}).get("fps", -1)))
print("1..7")
sys.exit(1 if fails else 0)
