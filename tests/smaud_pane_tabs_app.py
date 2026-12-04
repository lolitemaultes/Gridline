#!/usr/bin/env python3
# Gridline - Smooth audit: the lower pane's tab strip follows the view it shows, in the real app (hidden,
# isolated config folder and HOME, SDL's dummy audio driver), Dark and Light. The checks read the strip
# as it is drawn ("layout drawntabs": the segments the frame put on screen), not a query of its state.
#   The chord progression and automation editors have no open flag: drawn in Smooth's lower pane they had
#   no tab, and the strip kept the Piano roll tab lit while the editor showed. Now:
#   1. opened from the piano roll, the editor comes to the front, has its tab and that tab is lit;
#   2. a click on the Piano roll tab brings the piano roll to the front (the editor stays open behind it,
#      its tab still in the strip);
#   3. a click on the editor's tab brings it back;
#   4. opened on its own at start-up (--show), the editor's tab is drawn and lit;
#   for both editors.
#   python3 smaud_pane_tabs_app.py <gridline-app> <song> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = []
passed = 0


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


def run(tag, theme, lines, frames, extra=()):
    d = os.path.join(OUT, tag)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": "logic",
                                                             "keys.profile": "logic", "ui.menuStyle": "logic"}}, f)
    song = os.path.join(d, "song.gridline.json")
    shutil.copyfile(SONG, song)
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=cfg, HOME=os.path.join(cfg, "home"))
    args = [APP, song, "--hidden", "--layout-dev", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900",
            "--dev-input", script, "--frames", str(frames), "--screenshot", os.path.join(d, "end.ppm")] + list(extra)
    args += ["--light"] if theme == "light" else []
    r = subprocess.run(args, env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: gridline-app ran (%d)" % (tag, r.returncode))
    return r.stdout


def drawn(out, frame):
    """The lower pane's strip as drawn on the first frame after "<frame> layout drawntabs": (segments, active, overflowed)."""
    at = out.find("frame %d drawntabs next" % frame)
    if at < 0:
        return (None, None, None)
    m = re.compile(r"drawntabs logic\.lower \[([^;\]]*);active=([^;\]]*);more=(\d+)\]").search(out, at)
    return (m.group(1).split("|"), m.group(2), int(m.group(3))) if m else (None, None, None)


def click(tab, f):
    return ['%d layout tabtarget %s' % (f, tab), "%d sdlat ptabsrc" % (f + 4), "%d sdldown" % (f + 6), "%d sdlup" % (f + 8)]


for theme in ("dark", "light"):
    for view, label, opener, show in (("Chord progression", "chords", ["40 layout open Chord progression"], "chords"),
                                      ("###autoedit", "automation", ["40 layout open ###autoedit"], "autoedit")):
        lines = ["5 toasts clear", "10 layout open Piano roll", "30 layout drawntabs"] + opener + ["70 layout drawntabs"]
        lines += click("Piano roll", 80) + ["110 layout drawntabs"]
        lines += click(view, 120) + ["150 layout drawntabs"]
        out = run("%s_%s" % (label, theme), theme, lines, 170)
        seg, act, more = drawn(out, 30)
        ok(act == "Piano roll", "%s %s: before, the drawn Piano roll tab is lit (%s)" % (theme, label, act))
        seg, act, more = drawn(out, 70)
        ok(seg is not None and view in seg, "%s %s: opened from the piano roll, the editor's tab is drawn (%s)" % (theme, label, seg))
        ok(act == view, "%s %s: and it is the lit one: the editor came to the front (%s)" % (theme, label, act))
        ok(more == 0, "%s %s: every tab fits the strip (%s more)" % (theme, label, more))
        seg, act, more = drawn(out, 110)
        ok(act == "Piano roll", "%s %s: a click on Piano roll brings the piano roll to the front (%s)" % (theme, label, act))
        ok(seg is not None and view in seg, "%s %s: the editor stays open behind it, its tab still drawn (%s)" % (theme, label, seg))
        seg, act, more = drawn(out, 150)
        ok(act == view, "%s %s: a click on the editor's tab brings it back (%s)" % (theme, label, act))
        # opened on its own at start-up (the way the --show switch and a double-click on a clip open it)
        out = run("%s_show_%s" % (label, theme), theme, ["5 toasts clear", "40 layout drawntabs", "52 shot \"%s\"" %
                                                         os.path.join(OUT, "%s_show_%s.ppm" % (label, theme))], 60, ["--show", show])
        seg, act, more = drawn(out, 40)
        ok(seg is not None and view in seg, "%s %s shown at start-up: its tab is drawn (%s)" % (theme, label, seg))
        ok(act == view, "%s %s shown at start-up: and lit (%s)" % (theme, label, act))

print("%d passed, %d failed" % (passed, len(failures)))
sys.exit(1 if failures else 0)
