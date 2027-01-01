#!/usr/bin/env python3
# Gridline - K-707: a note command chosen in the command search runs once. With only the Score open the search brings the
# piano roll, and in that frame both windows answered: Transpose up went up two semitones, as two undo steps.
#
#   score     only the Score is open: every command that changes notes acts once, and one undo takes it back
#   typed     the same found by typing and chosen with Enter
#   tool      a tool the Score doesn't have still reaches the piano roll that opens, as before
#   both, roll   the piano roll open beside the Score, and alone: as before
#   python3 k707_command_once_app.py <gridline-app> <test_song.gridline.json> <out dir>
import json, os, re, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

APP, DEMO, OUT = sys.argv[1:4]
fails = 0
NOTES = [(96, 72), (192, 76)]


def check(ok, what, more=""):
    global fails
    print(("ok - " if ok else "FAIL: ") + what + ("" if ok else "\n   " + str(more)[:900]), flush=True)
    fails += 0 if ok else 1


def run(tag, script, score, roll):
    out = os.path.join(OUT, tag)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "cfg", "home"))
    d = json.load(open(DEMO))
    s = d.get("song", d)
    s["patterns"][0]["notes"] = {"22": [dict(start=t, length=48, pitch=p, velocity=100) for t, p in NOTES]}
    s["patterns"][0]["steps"] = {}
    s["playlist"] = [dict(id=900, length=0, pattern=19, start=0, track=0)]
    path = os.path.join(out, "song.gridline.json")
    json.dump(d, open(path, "w"))
    start = "3 toasts clear\n4 typing off\n"
    # (not --hide piano: that closes it again whenever the layout is built anew)
    start += "" if roll else '5 layout close "Piano roll"\n'
    start += "6 layout open Score\n12 focus Score\n" if score else '12 focus "Piano roll"\n'
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write(start + script)
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"), HOME=os.path.join(out, "cfg", "home"), SDL_AUDIODRIVER="dummy",
               GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_QUIET_WINDOWS="1")
    r = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--edit", "0", "2", "--hide", "rack", "--hide", "mixer",
                        "--dev-input", os.path.join(out, "in.txt")], env=env, capture_output=True, text=True, timeout=280)
    open(os.path.join(out, "run.log"), "w").write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    return r.stdout if r.returncode == 0 else "ended with %d" % r.returncode


def songs(o):
    return [sorted((int(a), int(c)) for a, c in re.findall(r"note \d+ start (-?\d+) len \d+ pitch (\d+)", m.group(1)))
            for m in re.finditer(r"^notes frame \d+: .*\n((?:  note .*\n)*)", o, re.M)]


up = lambda by: sorted((t, p + by) for t, p in NOTES)
aside = lambda by: sorted((t + by, p) for t, p in NOTES)
WANT = {"transposeUp": up(1), "transposeDown": up(-1), "octaveUp": up(12), "octaveDown": up(-12), "moveRight": aside(24), "moveLeft": aside(-24), "delete": [], "cut": []}
# The first notes, the command's, and those after one undo.
STEPS = "20 selnotes 0,1\n24 notes\n26 palette run cmd:piano.%s\n50 notes\n54 undo\n58 notes\n60 quit discard\n"
JOBS = [("score", c, True, False) for c in WANT] + [("both", c, True, True) for c in ("transposeUp", "moveRight")] + [("roll", c, False, True) for c in ("transposeUp", "moveRight")]
with ThreadPoolExecutor(2) as pool:
    outs = list(pool.map(lambda j: run("%s_%s" % j[:2], STEPS % j[1], j[2], j[3]), JOBS))
    typed = pool.submit(run, "typed", "20 selnotes 0,1\n22 palette open\n26 text move notes right\n38 sdlkey return down\n39 sdlkey return up\n62 notes\n66 quit discard\n", True, False)
    tool = pool.submit(run, "tool", "20 pianobar\n26 palette run cmd:piano.toolPaint\n50 pianobar\n60 quit discard\n", True, False).result()
for (where, cmd, _, _), o in zip(JOBS, outs):
    check(songs(o) == [sorted(NOTES), WANT[cmd], sorted(NOTES)], "%s: %s acts once, and one undo takes it back" % (where, cmd), songs(o) or o)
check(songs(typed.result()) == [aside(24)], "typed: Move notes right, chosen with Enter, acts once", songs(typed.result()))
check(re.findall(r"tool (\d+)", tool)[-1:] == ["1"], "tool: Paint reaches the piano roll that opens", [l for l in tool.splitlines() if "tool" in l])
print("%d failed" % fails)
sys.exit(1 if fails else 0)
