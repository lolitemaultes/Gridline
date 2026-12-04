#!/usr/bin/env python3
# Gridline - 0.7.9: the Tracker's .xm controls in their new places, clicked with the pointer in the real app
# (hidden, an isolated config folder and HOME, SDL's dummy audio driver), in Dark and Light, at 100 % and 200 %:
#   - the page tabs' row no longer holds the "Strict .xm" and "Export .xm" buttons;
#   - the header's Settings button, its Miscellaneous page and the "Strict .xm mode" check turn the song's
#     Strict .xm mode on (as the button did: Song::strictXm, one undo step), a second click off, a third on;
#   - File > Export > Tracker module (.xm)... opens the export dialog, whose Export .xm writes the module
#     next to the project (in this test's scratch folder).
#   python3 c080_tracker_xm_menus_app.py <gridline-app> <song.gridline.json> <out dir>
import glob
import json
import os
import re
import shutil
import subprocess
import sys

APP, DEMO, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
failures = []
passed = 0


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
        print("ok - " + msg)
    else:
        failures.append(msg)
        print("FAIL: " + msg)


def click_item(f, label):  # the pointer to the item so labelled (last frame), then a left click
    return '%d atitem "%s"\n%d down 0\n%d up 0\n' % (f, label, f + 2, f + 3)


def click_row(f, label):  # the pointer (an SDL motion) to a Tracker part noted by its English label, then a left click
    return "%d tracker editors menu at %s\n%d sdldown 0\n%d sdlup 0\n" % (f, label, f + 2, f + 3)


def run(tag, dark, scale):
    cfg = os.path.join(OUT, tag)
    shutil.rmtree(cfg, ignore_errors=True)
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    v = {"ui.layoutChosen": True, "ui.layout": "tracker", "keys.profile": "tracker", "ui.menuStyle": "tracker", "ui.darkTheme": dark}
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": v}, f)
    song = os.path.join(cfg, "song.gridline.json")
    shutil.copyfile(DEMO, song)
    shot = lambda name: os.path.join(cfg, name + ".ppm")
    s = "5 toasts clear\n"
    s += "20 tracker strictxm\n20 tracker pagestrip\n"
    s += '22 atitem "Strict .xm"\n23 atitem "Export .xm"\n24 shot "%s"\n' % shot("tabrow")
    s += click_item(30, "Settings")
    s += "40 tracker swapstate\n"
    s += click_row(42, "Settings page Miscellaneous")
    s += click_row(52, "Settings Strict .xm mode")
    s += "62 tracker strictxm\n64 shot \"%s\"\n" % shot("settings")
    s += click_row(70, "Settings Strict .xm mode")
    s += "80 tracker strictxm\n"
    s += click_row(84, "Settings Strict .xm mode")
    s += "94 tracker strictxm\n96 shot \"%s\"\n" % shot("tabrow_strict")
    s += "100 sdlat menufile\n102 sdldown 0\n103 sdlup 0\n"  # the File menu's title in the Tracker's menu row
    s += '110 atitem "Export"\n'
    s += '122 atitem "Tracker module (.xm)..."\n124 shot "%s"\n' % shot("menu")
    s += "126 down 0\n127 up 0\n"
    s += '140 atitem "Export .xm"\n142 shot "%s"\n143 down 0\n144 up 0\n' % shot("dialog")
    s += "160 quit discard\n"
    sp = os.path.join(cfg, "input.txt")
    with open(sp, "w") as f:
        f.write(s)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=cfg, HOME=os.path.join(cfg, "home"))
    size = "%dx%d" % (1440 * scale, 900 * scale)
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", size, "--ui-scale", str(scale),
                        "--dev-input", sp, "--frames", "170"], env=env, capture_output=True, text=True, timeout=600)
    with open(os.path.join(cfg, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: gridline-app ran (%d)" % (tag, r.returncode))
    out = r.stdout

    def strict(frame):
        m = re.search(r"tracker strictxm frame %d: (on|off)" % frame, out)
        return m.group(1) if m else None

    tabs = re.search(r"pagestrip[^\n]*frame 20[^\n]*", out)
    ok(strict(20) == "off", "%s: Strict .xm starts off (%s)" % (tag, strict(20)))
    ok('atitem frame 22: "Strict .xm" not shown' in out, "%s: no Strict .xm button on the page tabs' row" % tag)
    ok('atitem frame 23: "Export .xm" not shown' in out, "%s: no Export .xm button on the page tabs' row" % tag)
    ok(tabs is not None and '"Pattern"' in tabs.group(0), "%s: the page tabs are still there (%s)" % (tag, tabs.group(0)[:200] if tabs else None))
    m = re.search(r"swapstate frame 40: (\d+)", out) or re.search(r"frame 40[^\n]*swap (\d+)", out)
    ok(m is not None and m.group(1) == "3", "%s: the Settings button shows the Settings screen (%s)" % (tag, m.group(0) if m else None))
    ok("menu row \"Settings page Miscellaneous\" at" in out, "%s: the Settings screen lists its Miscellaneous page" % tag)
    ok("menu row \"Settings Strict .xm mode\" at" in out, "%s: the Miscellaneous page has the Strict .xm mode check" % tag)
    ok(strict(62) == "on", "%s: a click on Strict .xm mode turns it on (%s)" % (tag, strict(62)))
    ok(strict(80) == "off", "%s: a second click turns it off (%s)" % (tag, strict(80)))
    ok(strict(94) == "on", "%s: a third click turns it on again (%s)" % (tag, strict(94)))
    ok("sdlat frame 100: menufile at" in out, "%s: the menu row has File" % tag)
    for f, what in ((110, "Export"), (122, "Tracker module (.xm)..."), (140, "Export .xm")):
        ok('atitem frame %d: "%s" not shown' % (f, what) not in out, "%s: %s is shown and clicked" % (tag, what))
    xms = glob.glob(os.path.join(cfg, "*.xm"))
    ok(len(xms) == 1 and os.path.getsize(xms[0]) > 60, "%s: File > Export > Tracker module (.xm) wrote the module (%s)" % (tag, xms))
    if xms:
        with open(xms[0], "rb") as f:
            ok(f.read(17) == b"Extended Module: ", "%s: the file is a .xm module" % tag)


for dark in (True, False):
    for scale in (1, 2):
        run("%s_%d" % ("dark" if dark else "light", scale * 100), dark, scale)

print("%d passed, %d failed" % (passed, len(failures)))
sys.exit(1 if failures else 0)
