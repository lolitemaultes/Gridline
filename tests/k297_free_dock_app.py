#!/usr/bin/env python3
# Gridline - the Clip sources, popped out of the Playlist, stays where the person put it:
#   - undocked by its own button it stays a window of its own (the choice is kept in the settings,
#     not only in this run), and it can be docked anywhere;
#   - docked in a region of a region-shell layout (Clips), it is still there across a rebuild of
#     the shell's dock tree (a region hidden, then shown again) and a restart (its region is kept
#     with the layout's panes);
#   - in Studio a workspace switch, which rebuilds the dock plan, keeps it docked too.
# Before, the picker came back in the Playlist: playlist.pickerFloating was not a registered
# setting, so the undock button's choice was silently never saved.
# python3 k297_free_dock_app.py <gridline-app> <song.gridline.json> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, DEMO, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
failures = []


def fail(msg):
    failures.append(msg)
    print("FAIL: " + msg)


def run(tag, layout, script, frames, fresh=True, extra_settings=""):
    cfg = os.path.join(OUT, "cfg")
    if fresh:
        shutil.rmtree(cfg, ignore_errors=True)
        os.makedirs(os.path.join(cfg, "gridline"))
        os.makedirs(os.path.join(cfg, "home"))
        with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
            f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "%s"%s}}\n'
                    % (layout, extra_settings))
    song = os.path.join(cfg, "song.gridline.json")
    shutil.copyfile(DEMO, song)
    sp = os.path.join(OUT, tag + ".txt")
    with open(sp, "w") as f:
        f.write(script)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, "home"), GRIDLINE_SAVE_LAYOUT="1")
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16",
                        "--size", "1440x900", "--dev-input", sp, "--frames", str(frames)],
                       env=env, capture_output=True, text=True, timeout=240)
    with open(os.path.join(OUT, tag + ".log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    if r.returncode != 0:
        fail("%s: gridline-app failed (%d)" % (tag, r.returncode))
    return r.stdout


def where(out, window):
    """The last 'where <window>' line: (drawn, docked, region)."""
    found = None
    for m in re.finditer(r'where %s layout \S+ drawn (\d) docked (\d) region (\S+)' % re.escape(window), out):
        found = (int(m.group(1)), int(m.group(2)), m.group(3))
    return found


def saved_settings():
    with open(os.path.join(OUT, "cfg", "gridline", "settings.json")) as f:
        return json.load(f)["values"]


os.makedirs(OUT, exist_ok=True)

# ---- Clips: a window outside the layout table keeps its region across a rebuild and a restart ----
first = run("live_first", "live",
            "10 layout dockinto Clip sources|live.main\n"
            "15 layout hide live.device\n"
            "20 layout where Device chain\n"
            "25 layout show live.device\n"
            "35 layout where Clip sources\n"
            "50 quit discard\n", 60, extra_settings=', "playlist.pickerFloating": true')
w = where(first, "Clip sources")
if w is None or w[1] != 1 or w[2] != "live.main":
    fail("after the rebuild the Clip sources are %s, not docked in live.main" % (w,))
else:
    print("kept docked in live.main across a dock tree rebuild")
d = where(first, "Device chain")
if d is None or d[0] != 0:
    fail("the region was not hidden (Device chain: %s), so no rebuild happened" % (d,))
panes = saved_settings().get("layout.live.panes", "")
if "dock:live.main:Clip sources" not in panes.split("\n"):
    fail("the panes kept do not name the Clip sources' region: %r" % panes)
else:
    print("the panes keep dock:live.main:Clip sources")
second = run("live_second", "live", "10 layout where Clip sources\n25 quit discard\n", 35, fresh=False)
w = where(second, "Clip sources")
if w is None or w[1] != 1 or w[2] != "live.main":
    fail("after a restart the Clip sources are %s, not docked in live.main" % (w,))
else:
    print("docked in live.main after a restart")

# ---- Studio: the picker's own button undocks it, and the choice is kept ----
probe = run("probe", "studio", "10 plgeom\n25 quit discard\n", 35)
m = re.search(r'tabs ([\d.]+) [\d.]+ [\d.]+ tabY ([\d.]+)', probe)
if not m:
    fail("no playlist geometry for the picker's tabs")
tx, ty = (m.group(1), m.group(2)) if m else ("0", "0")
studio = run("studio", "studio",
             ("10 move %s %s\n12 down 1\n13 up 1\n" % (tx, ty)) +
             "20 atitem \"Undock to separate window\"\n24 down 0\n25 up 0\n"
             "35 layout where Clip sources\n"
             "40 layout dockinto Clip sources|Browser\n"
             "50 workspace add Two\n55 workspace select 1\n65 workspace select 0\n"
             "75 layout where Clip sources\n"
             "90 quit discard\n", 100)
lines = re.findall(r'where Clip sources .* drawn (\d) docked (\d)', studio)
if len(lines) < 2 or lines[0][1] != "0":
    fail("the undock button did not undock the picker (%s)" % (lines,))
elif lines[-1][1] != "1":
    fail("after switching workspaces the Clip sources are not docked (%s)" % (lines,))
else:
    print("undocked by its button, kept docked across a workspace switch")
if saved_settings().get("playlist.pickerFloating") is not True:
    fail("the undocked picker is not kept in the settings")
else:
    print("the undocked picker is kept in the settings")
again = run("studio_again", "studio", "10 layout where Clip sources\n25 quit discard\n", 35, fresh=False)
w = where(again, "Clip sources")
if w is None or w[1] != 1:
    fail("after a restart the undocked picker is %s, not docked where it was" % (w,))
else:
    print("docked where it was after a restart")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all checks passed")
