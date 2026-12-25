#!/usr/bin/env python3
# Gridline - K-547 in the real app: freezing or hibernating channels of an installed plugin that holds
# 64 MB each (the heavy CLAP test plugin, GRIDLINE_HEAVY_ALLOC_MB) destroys the instances and gives the
# memory back. The app runs hidden on the test song with its first four channels set to the heavy
# instrument (pattern mode, stopped), driven by a --dev-input script; "freeze state" prints the live
# hosted instances, the resident memory (Linux), whether it plays and the song position.
#   A-1 Options > Keep hibernating plugins asleep until Play on: hibernating them while stopped: hosted
#       4 -> 0, RSS back by >= 90% of 256 MB; Play wakes them (how far into the song they are loaded)
#   A-2 the switch off (the default): as before K-547, the four stay loaded while stopped (they are in
#       the current pattern)
#   A-3 Freeze: hosted 4 -> 0, RSS back (with the renders loaded in their place); unfrozen: 4 again
#   A-4 (c-ii) with GRIDLINE_HEAVY_MONO_OUT=1 (a one-channel main output) rendering two rows each as its own
#       clip notes that 2 instruments play in mono; with the stereo output it notes none
#   python3 k547_unload_app.py <gridline-app> <GridlineHeavy.clap> <test_song.gridline.json> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

app, heavy, song, out = sys.argv[1:5]
HEAVY = "clap:org.gridline.heavy.synth"
MB, N = 64, 4
fails = 0
checks = 0


def check(ok, what):
    global fails, checks
    checks += 1
    print(("ok - " if ok else "not ok - ") + what)
    if not ok:
        fails += 1


shutil.rmtree(out, ignore_errors=True)
os.makedirs(os.path.join(out, "home"))
with open(song, encoding="utf-8") as f:
    d = json.load(f)
for c in d["channels"][:N]:
    c["plugin"] = {"type": HEAVY}
fixture = os.path.join(out, "song.gridline.json")
with open(fixture, "w", encoding="utf-8") as f:
    json.dump(d, f)

env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"),
           HOME=os.path.join(out, "home"), GRIDLINE_HEAVY_ALLOC_MB=str(MB))
STATE = re.compile(r"FREEZE STATE builds \d+ hosted (-?\d+) rss (-?[\d.]+) playing (\d) pos (-?[\d.]+)")


def run(tag, lines, frames, extra=None):
    script = os.path.join(out, tag + ".txt")
    with open(script, "w") as f:
        f.write("\n".join(["2 plugwin scan clap " + heavy] + lines) + "\n")
    e = dict(env, GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg-" + tag), **(extra or {}))  # (each run its own settings: a switch set in one stays there)
    p = subprocess.run([app, fixture, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1280x800",
                        "--frames", str(frames), "--dev-input", script], env=e, capture_output=True, text=True, timeout=300)
    with open(os.path.join(out, tag + ".log"), "w") as f:
        f.write(p.stdout + "\n" + p.stderr)
    st = [(int(h), float(r), int(pl), float(ps)) for h, r, pl, ps in STATE.findall(p.stdout)]
    run.stdout = p.stdout
    if p.returncode != 0 or not st:
        check(False, "%s: the app ran its script (exit %d, %d state dumps; see %s.log)" % (tag, p.returncode, len(st), tag))
        return None
    return st


def hib(first):
    return ["%d freeze hibernate c %d" % (first + k, k) for k in range(N)]


# A-1: the switch on; hibernate while stopped; then Play (a state every frame for a while)
lines = ["5 setting freeze.sleepUntilPlay on", "40 freeze state"] + hib(41) + ["90 freeze state", "91 key space"]
lines += ["%d freeze state" % f for f in range(92, 152)]
st = run("A-1", lines, 160)
if st and len(st) >= 3:
    (h0, r0, _, _), (h1, r1, _, _) = st[0], st[1]
    check(h0 == N and h1 == 0, "A-1: Keep hibernating plugins asleep until Play on: hibernating %d channels while stopped: hosted instances %d -> %d" % (N, h0, h1))
    if r0 >= 0:
        check(r0 - r1 >= 0.9 * N * MB, "A-1: memory: %.0f MB -> %.0f MB (%.0f MB returned; at least 90%% of %d MB)" % (r0, r1, r0 - r1, N * MB))
    woke = next(((i, s) for i, s in enumerate(st[2:]) if s[0] == N), None)
    if woke:
        i, s = woke
        check(s[2] == 1, "A-1: Play wakes them: all %d loaded %d frames after Play, %.3f s into the song (the engine holds their notes until then)" % (N, i + 1, s[3]))
    else:
        check(False, "A-1: Play wakes them (hosted counts after Play: %s)" % [s[0] for s in st[2:12]])

# A-2: the switch off (default): as before, in the current pattern they stay loaded while stopped
st = run("A-2", ["40 freeze state"] + hib(41) + ["90 freeze state"], 100)
if st and len(st) >= 2:
    check(st[0][0] == N and st[1][0] == N, "A-2: the switch off (default): hibernating while stopped keeps the %d in the current pattern loaded, as before (%d -> %d)" %
          (N, st[0][0], st[1][0]))

# A-3: freeze
lines = ["40 freeze state"] + ["%d freeze freeze c %d" % (41 + k, k) for k in range(N)] + ["46 freeze wait", "90 freeze state"]
lines += ["%d freeze unfreeze c %d" % (91 + k, k) for k in range(N)] + ["150 freeze state"]
st = run("A-3", lines, 160)
if st and len(st) >= 3:
    (h0, r0, _, _), (h1, r1, _, _), (h2, _, _, _) = st[0], st[1], st[2]
    check(h0 == N and h1 == 0 and h2 == N, "A-3: freezing %d channels of a %d MB plugin in the app: hosted instances %d -> %d, then %d once unfrozen" % (N, MB, h0, h1, h2))
    if r0 >= 0:
        # a freeze's renders are loaded in their place (32-bit float WAV: their size in memory)
        frozen = os.path.join(out, "Frozen")
        renders = sum(os.path.getsize(os.path.join(frozen, f)) for f in os.listdir(frozen)) / 1048576.0 if os.path.isdir(frozen) else 0.0
        check(r0 - r1 + renders >= 0.9 * N * MB, "A-3: memory: %.0f MB -> %.0f MB (%.0f MB returned, %.0f MB of renders loaded in their place; at least 90%% of %d MB)" %
              (r0, r1, r0 - r1, renders, N * MB))

# A-4 (c-ii): the render note names instruments whose plugin set up a one-channel output
MONO = re.compile(r"render state job \d sheet \d finished (\d+) last (each \d+ clips \d+) [^\n]*mono (\d+)")
for mono in (True, False):
    tag = "A-4-%s" % ("mono" if mono else "stereo")
    lines = ["40 freeze state", "50 render each 0 1"] + ["%d render state" % f for f in range(60, 400, 20)]
    st = run(tag, lines, 400, {"GRIDLINE_HEAVY_MONO_OUT": "1"} if mono else {"GRIDLINE_HEAVY_MONO_OUT": "0"})
    done = MONO.findall(run.stdout) if st else []
    n = int(done[-1][2]) if done else -1
    if mono:
        check(n == 2, "A-4: two rows of an instrument with a one-channel output rendered each as its own clip: the note names %d instruments in mono (want 2; %s)" %
              (n, done[-1][1] if done else "no render finished"))
    else:
        check(n == 0, "A-4: the same with its stereo output: the note names %d (want 0)" % n)

print("1..%d" % checks)
sys.exit(1 if fails else 0)
