#!/usr/bin/env python3
"""Gridline: K-475, the knobs and sliders the plugin editors draw themselves take the keys, in the app.

With control focus on one, Up or Down turns it (one undo step), Delete sets its default (one undo step), and the tree a
screen reader reads has its name and value. In an open card of the Braid view the keys stay with the knob: Delete does not
reach the card, which would remove the device.

  python3 -I k475_editor_knobs_app.py <gridline-app> <song.gridline.json> <out dir>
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
    song, script, tree = (os.path.join(d, n) for n in ("song.gridline.json", "keys.txt", "tree.tsv"))
    shutil.copy(SONG, song)
    with open(script, "w", encoding="utf-8") as f:
        f.write("\n".join(["2 toasts clear"] + lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=d, HOME=d)
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--plugin", plugin,
                        "--frames", str(frames), "--screenshot", os.path.join(d, "x.ppm"), "--a11y-dump", tree, "--dev-input", script],
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, check=False)
    out = r.stdout.decode("utf-8", "replace")
    with open(os.path.join(d, "out.log"), "w", encoding="utf-8") as f:
        f.write(out)
    rows = [line.rstrip("\n").split("\t") for line in open(tree, encoding="utf-8")] if os.path.exists(tree) else []
    return r.returncode, out, [int(n) for n in re.findall(r"^history frame \d+: \d+ steps pos (\d+)", out, re.M)], rows


# An editor's own knobs: an instrument's first one; in an effect (its header has the Mix knob every effect has) the second.
for plugin, tabs in (("gl.synth", 1), ("gl.acid", 1), ("gl.analog", 1), ("gl.eq", 2), ("gl.gate", 2), ("gl.reverb", 2), ("gl.comp", 2)):
    rc, out, pos, _ = run(plugin[3:], plugin, ["40 a11y log", "41 a11y top"] + ["%d a11y tabknob" % (46 + 2 * k) for k in range(tabs)] +
                          ["54 history", "56 key up", "62 key up", "68 key down", "74 history", "76 key delete", "82 history"], 88)
    steps = re.findall(r"^A11Y_STEP item=(\d+) from=(\S+) to=(\S+)$", out, re.M)
    ok(rc == 0 and len(pos) == 3 and pos[1] > pos[0], "%s: Up and Down turn a knob (%s)" % (plugin[3:], steps))
    ok(steps and len({s[0] for s in steps}) == 1 and pos[2:] == [pos[1] + 1], "%s: Delete sets its default, one undo step (%s)" % (plugin[3:], pos))

BRAID = ["12 layout open Device chain", "16 parts chain resize 1300 480", '20 atitem "Braid"', "22 down 0", "24 up 0", "30 parts braid open s0"]
rc, out, pos, rows = run("card", "gl.synth", BRAID + ["50 a11y log", "51 parts braid state", "52 a11y top", "58 a11y tabknob", "62 history", "64 key down", "70 history",
                                                       "72 key delete", "78 history", "80 parts braid state"], 86)
state = [m.groups() for m in re.finditer(r"^braid: state .*devices=(\d+) .* sel=(\S*) ", out, re.M)]
ok(len(pos) == 3 and pos[1] == pos[0] + 1, "a card's knob: Down turns it, one undo step (%s)" % pos)
ok(len(state) == 2 and state[0] == state[1] and state[0][1] == "s0" and "Remove device" not in out, "a card's knob: Delete leaves the device where it is (%s)" % state)
knobs = [(r[3], r[4]) for r in rows if len(r) > 4 and r[2] == "slider" and r[1].startswith("deviceChain/")]
ok(("Threshold", "+0.0 dB") in knobs and any(k[0] == "Ratio" for k in knobs), "a card's knobs: named, with their values (%s)" % knobs)

# The other keys on the same knob: each one undo step, the device still there; Enter opens the value to type.
KEYS = ["pageup", "pagedown", "home", "end", "left", "right"]
lines = BRAID + ["51 parts braid state", "52 a11y top", "58 a11y tabknob", "62 history"]
for i, k in enumerate(KEYS):
    lines += ["%d key %s" % (64 + 8 * i, k), "%d history" % (70 + 8 * i)]
lines += ["114 key enter", "120 text -6", "124 key enter", "130 history", "132 parts braid state"]
rc, out, pos, rows = run("card_keys", "gl.synth", lines, 138)
state = [m.groups() for m in re.finditer(r"^braid: state .*devices=(\d+) .* sel=(\S*) ", out, re.M)]
ok(rc == 0 and pos == [pos[0] + i for i in range(len(KEYS) + 2)], "a card's knob: %s and a typed value are one undo step each (%s)" % (", ".join(KEYS), pos))
knobs = [(r[3], r[4]) for r in rows if len(r) > 4 and r[2] == "slider" and r[1].startswith("deviceChain/")]
ok(("Threshold", "-6.0 dB") in knobs, "a card's knob: Enter opens its value to type (%s)" % knobs[:2])
ok(len(state) == 2 and state[0] == state[1], "a card's knob: the device is still there (%s)" % state)

print("%d failed" % len(fails))
sys.exit(1 if fails else 0)
