#!/usr/bin/env python3
"""Gridline: K-475, the points inside a graph from the keyboard, in the app.

Each kind of graph once, with real key events: the envelope and curve editor, a pad, the attack / decay / release picture,
the parametric, the drawn and the bank equalizer, and an LFO's shape. Arrows choose a point; Enter picks it up; arrows move
it; Enter keeps it (one undo step however many keys); Escape puts it back (no undo step); Insert adds, Delete removes; what
is read out (the graph's cell and the announcements) says so. Without the switch the same keys do nothing.

  python3 -I k475_graph_points_app.py <gridline-app> <song.gridline.json> <out dir>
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


class Run:
    """One run of the app: `keys` in order; after every key its point as read out, and the history's steps."""

    def __init__(self, tag, keys, plugin=None, setup=(), on=True, graphs=1):
        d = os.path.join(OUT, tag)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
        song = os.path.join(d, "song.gridline.json")
        shutil.copy(SONG, song)
        f, lines = 12, ["2 toasts clear", "3 a11y tree on"]
        for s in setup:
            lines.append("%d %s" % (f, s))
            f += 4
        f += 24
        for k in ["a11y next"] + ["a11y tabgraph"] * graphs + list(keys):
            lines.append("%d %s" % (f, k if k.split()[0] in ("a11y", "undo", "redo", "parts") else "key " + k))
            lines += ["%d a11y point" % (f + 4), "%d a11y ring" % (f + 4), "%d history" % (f + 4), "%d hint" % (f + 4)]
            f += 6
        lines += ["%d a11y tree say" % f, "%d a11y windows" % f]
        script = os.path.join(d, "keys.txt")
        with open(script, "w", encoding="utf-8") as h:
            h.write("\n".join(lines) + "\n")
        env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=d, HOME=d)
        cmd = [APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--frames", str(f + 6),
               "--screenshot", os.path.join(d, "x.ppm"), "--dev-input", script] + (["--plugin", plugin] if plugin else []) + (["--a11y-graph-points"] if on else [])
        r = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, check=False)
        out = r.stdout.decode("utf-8", "replace")
        with open(os.path.join(d, "out.log"), "w", encoding="utf-8") as h:
            h.write(out)
        skip = graphs  # (the pane, then the graphs before the one meant)
        rings = re.findall(r"^A11Y_RING (\S+) off (\S+)$", out, re.M)[skip:]
        self.rings, self.off = [float(g) for g, _ in rings], [float(o) for _, o in rings]
        self.at = re.findall(r"^A11Y_POINT (.*)$", out, re.M)[skip:]  # [0]: on the graph; [i]: after key i
        self.steps = [int(n) for n in re.findall(r"^history frame \d+: \d+ steps pos (\d+)", out, re.M)][skip:]
        self.out = out
        self.hints = re.findall(r"^hint frame \d+: (.*)$", out, re.M)[skip:]
        self.tips = re.findall(r"^A11Y_WINDOW ##Tooltip\S* active=1 .*$", out, re.M)
        self.said = re.findall(r"^A11Y_SAY \d+ \w+ (.*)$", out, re.M)
        if r.returncode or len(self.at) != len(keys) + 1:
            ok(False, "%s: the app ran every key (exit %d, %d of %d)" % (tag, r.returncode, len(self.at), len(keys) + 1))
            self.at += [""] * (len(keys) + 1 - len(self.at))
            self.steps += [0] * (len(keys) + 1 - len(self.steps))


def moves(r, tag, words, moved, keyed=1):
    """Keys 1.. are Enter, right, up, Enter (from key `keyed`): one undo step, and the value read out at each step."""
    k = keyed
    ok(re.match(words, r.at[k - 1]), "%s: the point is read out (%s)" % (tag, r.at[k - 1]))
    ok(r.steps[k] == r.steps[k - 1], "%s: picking it up is no undo step" % tag)
    ok(re.match(moved, r.at[k + 3]) and r.at[k + 3] != r.at[k - 1], "%s: moved (%s)" % (tag, r.at[k + 3]))
    ok(r.steps[k + 3] == r.steps[k - 1] + 1, "%s: the whole move is one undo step (%d)" % (tag, r.steps[k + 3] - r.steps[k - 1]))
    ok("Moving" in r.said and "Kept" in r.said, "%s: says Moving and Kept" % tag)


MOVE = ["enter", "right", "up", "enter"]
BRAID = ("layout open Device chain", "parts chain resize 1300 480", 'atitem "Braid"', "down 0", "up 0", "parts braid open ch")

r = Run("curve", MOVE + ["undo", "enter", "right", "up", "escape", "insert", "delete", "delete"], "gl.octafilter")
moves(r, "curve editor", r"Point 1 of 2, beat 1\.00, 50 %$", r"Point 1 of 2, beat 1\.25, 51 %$")
ok(r.at[5] == r.at[0], "curve editor: undo takes the whole move back (%s)" % r.at[5])
ok(r.at[8] == "Point 1 of 2, beat 1.25, 51 %" and r.at[9] == r.at[0], "curve editor: Escape puts it back (%s)" % r.at[9])
ok(r.steps[9] == r.steps[5] and "Put back" in r.said, "curve editor: Escape leaves no undo step and says Put back")
ok(r.at[10].startswith("Point 2 of 3") and "Point added" in r.said, "curve editor: Insert adds a point after this one (%s)" % r.at[10])
ok(" of 2" in r.at[11] and "Point removed" in r.said, "curve editor: Delete removes it (%s)" % r.at[11])
ok(" of 2" in r.at[12], "curve editor: the last two points stay (%s)" % r.at[12])

r = Run("pad", MOVE + ["enter", "right", "escape", "insert"], "gl.acid")
moves(r, "pad", r"Cutoff 500 Hz, Resonance 70%$", r"Cutoff 525 Hz, Resonance 71%$")
ok(r.at[6] != r.at[4] and r.at[7] == r.at[4] and r.steps[7] == r.steps[4], "pad: Escape puts it back, no undo step (%s)" % r.at[7])
ok(r.steps[8] == r.steps[7] and "The number of points is fixed" in r.said, "pad: Insert adds nothing and says why")

r = Run("adsr", MOVE[:1] + ["escape", "right"] + MOVE + ["right", "enter", "right", "up", "enter"], "gl.synth", setup=BRAID)
ok(r.at[1].startswith("Attack 5 ms") and r.at[3].startswith("Decay"), "envelope: Escape puts the point back and leaves its card open (%s)" % r.at[3])
ok(r.at[0].startswith("Attack 5 ms, Moves left and right only"), "envelope: attack goes left and right only (%s)" % r.at[0])
moves(r, "envelope", r"Decay 300 ms, Sustain 70%$", r"Decay 3[1-3]\d ms, Sustain 71%$", 4)
ok(r.at[8].startswith("Release ") and r.at[12] != r.at[8], "envelope: release moves (%s, %s)" % (r.at[8], r.at[12]))

r = Run("eq", MOVE + ["delete", "insert", "undo"], "gl.eq")
moves(r, "equalizer", r"Band 1, 63\.2 Hz, \+0\.0 dB$", r"Band 1, 67\.8 Hz, \+0\.5 dB$")
ok(not r.tips, "equalizer: no read-out of a pointer that is not over it (%s)" % r.tips[:1])
ok(r.at[5].startswith("Band 2") and r.steps[5] == r.steps[4] + 1, "equalizer: Delete turns the band off, one undo step (%s)" % r.at[5])
ok(r.at[6].startswith("Band 1") and r.steps[6] == r.steps[5] + 1 and "Point added" in r.said, "equalizer: Insert turns the first free band on and goes to it (%s)" % r.at[6])

for tag, plugin, unit in (("drawn", "gl.drawneq", r"\+0\.5 dB"), ("bank", "gl.bankeq", r"1\.02")):
    r = Run(tag, ["right"] + MOVE + ["insert"], plugin)
    moves(r, tag + " equalizer", r"Point 2 of \d+, 2\d Hz, ", r"Point 2 of \d+, 2\d Hz, %s, Moves up and down only$" % unit, 2)
    ok("Enter: move it" in r.hints[0] and not any("Insert" in h for h in r.hints), "%s equalizer: the status line names no key that does nothing (%s)" % (tag, r.hints[0]))
    ok("This point cannot move left or right" in r.said and "The number of points is fixed" in r.said, "%s equalizer: says what it cannot do" % tag)

r = Run("lfo", MOVE + ["insert", "delete"], setup=("lfo new", "lfo editshape 1", "lfo open", "lfo popout", "lfo select 1"))
moves(r, "LFO shape", r"Point 1 of 2, 25 %, \+100 %$", r"Point 1 of 2, 26 %")
ok(len(r.rings) == len(r.at) and min(r.rings) > 0, "LFO shape: the ring stays clear of the outline, a point at the edge too (%s px)" % min(r.rings))
r2 = Run("corner", ["home", "enter"], "gl.octafilter")
ok(len(r2.rings) == 3 and min(r2.rings) > 0, "Octa Filter: the ring of the first point, at the left edge, stays clear of the outline (%s px)" % min(r2.rings))
ok(max(r.off + r2.off) == 0, "the point a ring shows is in its middle, at the edge too (%s px off)" % max(r.off + r2.off))
ok(" of 3" in r.at[5] and " of 2" in r.at[6], "LFO shape: Insert and Delete (%s, %s)" % (r.at[5], r.at[6]))

for tag, plugin in (("off_curve", "gl.octafilter"), ("off_eq", "gl.eq"), ("off_pad", "gl.acid")):
    r = Run(tag, MOVE + ["insert", "delete"], plugin, on=False)
    ok(not any(r.at) and len(set(r.steps)) == 1, "%s: without the switch the keys do nothing" % tag)

print("%d failed" % len(fails))
sys.exit(1 if fails else 0)
