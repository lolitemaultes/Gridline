#!/usr/bin/env python3
"""Gridline: K-841, an arrow that moves the focus onto a knob moves the focus only, in the app.

From each control of a plugin editor in turn: Down goes down with real key events. If the focus comes to a knob, that Down
must not turn it, tapped or held past the repeat delay; the next press must. And a second key pressed before the first is up
is the knob's at once (Up while Down is still held).

  python3 -I k841_arriving_app.py <gridline-app> <song.gridline.json> <out dir>
"""
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
fails = []


def ok(cond, name):
    print(("ok - " if cond else "not ok - ") + name, flush=True)
    if not cond:
        fails.append(name)


def run(tag, plugin, lines, frames):
    d = os.path.join(OUT, tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    song, script = (os.path.join(d, n) for n in ("song.gridline.json", "keys.txt"))
    shutil.copy(SONG, song)
    with open(script, "w", encoding="utf-8") as f:
        f.write("\n".join(["2 toasts clear"] + lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=d, HOME=d)
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--plugin", plugin,
                        "--frames", str(frames), "--screenshot", os.path.join(d, "x.ppm"), "--dev-input", script],
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=400, check=False)
    out = r.stdout.decode("utf-8", "replace")
    with open(os.path.join(d, "out.log"), "w", encoding="utf-8") as f:
        f.write(out)
    return r.returncode, out


# plugin, frames the key is down, a second key while it is down, how many controls to start from
for plugin, hold, second, count in (("gl.fm", 1, False, 40), ("gl.eq", 1, False, 48), ("gl.analog", 30, False, 20), ("gl.analog", 12, True, 20)):
    name = "%s, %s" % (plugin[3:], "tapped" if hold == 1 else "Up while Down is held" if second else "held")
    lines, at, step = ["40 a11y log", "41 a11y top"], 46, hold + 18
    for i in range(count):
        f = at + step * i
        lines += ["%d a11y tabto %d" % (f, i), "%d a11y state" % (f + 2), "%d sdlkey down down" % (f + 4)]
        if second:
            lines += ["%d sdlkey up down" % (f + 9), "%d sdlkey up up" % (f + 11)]
        lines += ["%d sdlkey down up" % (f + 4 + hold), "%d a11y state" % (f + 8 + hold), "%d sdlkey down down" % (f + 10 + hold),
                  "%d sdlkey down up" % (f + 11 + hold), "%d a11y state" % (f + 15 + hold)]
    rc, out = run("%s_%d_%d" % (plugin[3:], hold, second), plugin, lines, at + step * count + 4)
    # Three states per control: at the start, after the press, after one more press; and the steps in between.
    states, first, after, tries = [], [], [], []
    for m in re.finditer(r"^A11Y_(STATE|STEP)\b.*?item=(\d+)(?: from=(\S+) to=(\S+))?", out, re.M):
        if m[1] == "STEP":
            (after if len(states) == 2 else first).append((m[2], float(m[3]), float(m[4])))
            continue
        states.append(m[2])
        if len(states) == 3:
            tries.append((states, first, after))
            states, first, after = [], [], []
    # The press brought the focus onto a knob: the focus moved, and one more press turns what it is on now.
    came = [t for t in tries if t[0][1] != t[0][0] and any(s[0] == t[0][1] for s in t[2])]
    ok(rc == 0 and len(tries) == count and len(came) >= 3, "%s: Down goes from other controls onto a knob, the next press turns it (%d of %d)" % (name, len(came), len(tries)))
    down = [s for t in came for s in t[1] if s[0] == t[0][1] and s[2] <= s[1]]
    ok(not down, "%s: the arrow that brings the focus turns nothing (%s)" % (name, down[:3]))
    if second:
        up = [t for t in came if any(s[0] == t[0][1] and s[2] > s[1] for s in t[1])]
        ok(len(up) == len(came), "%s: the other key turns the knob at once (%d of %d)" % (name, len(up), len(came)))

print("%d failed" % len(fails))
sys.exit(1 if fails else 0)
