#!/usr/bin/env python3
"""Gridline: K-587, stepping between the two lists of curves in Halftone and Alloy (hidden app, isolated configs).

Both editors keep one "curve being edited" that runs through two lists: the articulators, then the shaping (Halftone)
or timbre EQ (Alloy) curves. The < and > buttons and the list step from one into the other. The frame that did so
worked out its list before the step and read it with the new number after: past the end, a crash in Halftone. Each step
between the lists, both ways, runs in an app of its own: it must end normally, and the field must show the curve picked
(its picture equals the one when that curve is picked from the other side, and differs from the curve before).

  python3 -I k587_next_curve_app.py <gridline-app> <out dir>
"""
import os
import re
import shutil
import subprocess
import sys

APP, OUT = sys.argv[1], sys.argv[2]
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "not ok - ") + msg, flush=True)
    if not cond:
        failures.append(msg)


def field(path, rect):
    """The curve field's pixels, inside its border."""
    with open(path, "rb") as f:
        data = f.read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    w, (x, y, fw, fh) = int(m.group(1)), rect
    return b"".join(data[m.end() + 3 * (row * w + x + 3):m.end() + 3 * (row * w + x + fw - 3)] for row in range(y + 3, y + fh - 3))


def run(plugin, name, start, action):
    """Picks `start` from the list, then does `action`: "<", ">" or a name to pick from the list. -> (rc, before, after)"""
    d = os.path.join(OUT, name)
    os.makedirs(os.path.join(d, "home"))
    lines, f = [], 24

    def add(*cmds):
        nonlocal f
        for c in cmds:
            lines.append("%d %s" % (f, c))
            f += 2

    def pick(label):
        add("atpath PLACE/curveTarget", "down 0", "up 0", "move 0 0", 'atitem "%s"' % label, "down 0", "up 0", "move 10 10")

    pick(start)
    add('shot "%s/before.ppm"' % d)
    if action in "<>":
        add("atpath PLACE/%s" % ("nextCurve" if action == ">" else "previousCurve"), "down 0", "up 0", "move 10 10")
    else:
        pick(action)
    f += 4
    add('shot "%s/after.ppm"' % d, "paths")
    add("quit discard")
    keys = os.path.join(d, "keys.txt")
    with open(keys, "w") as out:
        out.write("\n".join(lines).replace("PLACE", "channelSettings[#channel:473]") + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"))
    r = subprocess.run([APP, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x1600", "--plugin", plugin,
                        "--frames", str(f + 10), "--dev-input", keys], env=env, capture_output=True, text=True, timeout=300)
    with open(os.path.join(d, "app.log"), "w") as out:
        out.write(r.stdout + "\n" + r.stderr)
    if "not shown" in r.stdout:
        return "a row or button of the script was not shown", None, None
    m = re.search(r"/curveTarget at (\d+),(\d+) (\d+)x(\d+)", r.stdout)
    if r.returncode != 0 or not m:
        return r.returncode or "no curve field", None, None
    rect = tuple(int(v) for v in m.groups())
    return 0, field(os.path.join(d, "before.ppm"), rect), field(os.path.join(d, "after.ppm"), rect)


def check(plugin, shown, first, last, first2, last2):
    """first..last: the articulators; first2..last2: the second list."""
    seen = {}
    for i, (start, action, end) in enumerate([
            (last, ">", first2), (last, first2, first2),     # into the second list: by the button, by the list
            (first2, "<", last), (first2, last, last),       # and back
            (first, "<", last2), (last2, ">", first)]):      # around the ends
        how = {"<": "the previous button", ">": "the next button"}.get(action, "the list")
        what = "%s: %s to %s by %s" % (shown, start, end, how)
        rc, before, after = run(plugin, "%s-%d" % (shown.lower(), i), start, action)
        ok(rc == 0, what + (": the app goes on" if rc == 0 else ": the app ended with %s" % rc))
        if rc != 0:
            continue
        for label, pic in ((start, before), (end, after)):
            ok(seen.setdefault(label, pic) == pic, "%s: the field shows %s" % (what, label))
    ok(len(set(seen.values())) == 4, "%s: the field shows each of the four curves by its own name (%d)" % (shown, len(set(seen.values()))))


shutil.rmtree(OUT, ignore_errors=True)
check("gl.harmor", "Halftone", "Pan", "Predelay", "Local EQ", "Mask image")
check("gl.alloy", "Alloy", "Volume", "Timbre EQ shifting", "Forced harmonics", "Release EQ")
print("%d failures" % len(failures))
sys.exit(1 if failures else 0)
