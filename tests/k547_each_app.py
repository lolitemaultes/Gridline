#!/usr/bin/env python3
# Gridline - K-547 (a) in the real app: Render to audio > Each as its own audio clip, for three selected rack
# rows of the test song (pattern mode): a background job renders each row on its own, then one song edit
# adds an audio clip for each (selected); one undo takes all of them back.
#   T-1 / T-2 (a2): inserts 1 and 2 (the mixer's Render selected tracks to audio clips), playlist tracks 1
#   and 2 (a playlist track's Render to an audio clip): one clip each, selected; one undo takes them back.
#   python3 k547_each_app.py <gridline-app> <test_song.gridline.json> <out dir>
import os
import re
import shutil
import subprocess
import sys

app, song, out = sys.argv[1:4]
fails = checks = 0


def check(ok, what):
    global fails, checks
    checks += 1
    print(("ok - " if ok else "not ok - ") + what)
    if not ok:
        fails += 1


shutil.rmtree(out, ignore_errors=True)
os.makedirs(os.path.join(out, "home"))
fixture = os.path.join(out, "song.gridline.json")
shutil.copy(song, fixture)
env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"),
           HOME=os.path.join(out, "home"))
lines = ["5 dump", "10 render each 0 1 2"] + ["%d render state" % f for f in range(20, 400, 20)] + ["400 dump", "401 undo", "405 dump"]
script = os.path.join(out, "each.txt")
with open(script, "w") as f:
    f.write("\n".join(lines) + "\n")
p = subprocess.run([app, fixture, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1280x800", "--frames", "410",
                    "--dev-input", script], env=env, capture_output=True, text=True, timeout=300)
with open(os.path.join(out, "each.log"), "w") as f:
    f.write(p.stdout + "\n" + p.stderr)
dumps = [(int(n), int(sel)) for n, sel in re.findall(r"dump frame \d+: (\d+) clips, (\d+) selected", p.stdout)]
done = re.findall(r"render state job \d sheet \d finished (\d+) last (each \d+ clips \d+)", p.stdout)
check(p.returncode == 0 and len(dumps) == 3, "the app ran its script (exit %d, %d dumps; see each.log)" % (p.returncode, len(dumps)))
if len(dumps) == 3:
    (c0, _), (c1, s1), (c2, _) = dumps
    check(bool(done) and done[-1][1] == "each 3 clips 3", "Each as its own audio clip, three rows: the job finished as %s" % (done[-1][1] if done else "nothing"))
    check(c1 - c0 == 3 and s1 == 3, "three audio clips added (%d -> %d clips), the three selected (%d)" % (c0, c1, s1))
    check(c2 == c0, "one undo takes all three back (%d clips)" % c2)


# T-1 / T-2 (a2): mixer tracks and playlist tracks, one audio clip each
for tag, cmd in (("T-1", "render mixer 1 2"), ("T-2", "render tracks 0 1")):
    lines = ["5 dump", "10 " + cmd] + ["%d render state" % f for f in range(20, 600, 20)] + ["600 dump", "601 undo", "605 dump"]
    sc = os.path.join(out, tag + ".txt")
    with open(sc, "w") as f:
        f.write("\n".join(lines) + "\n")
    r = subprocess.run([app, fixture, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1280x800", "--frames", "610", "--dev-input", sc],
                       env=dict(env, GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg-" + tag)), capture_output=True, text=True, timeout=600)
    with open(os.path.join(out, tag + ".log"), "w") as f:
        f.write(r.stdout + "\n" + r.stderr)
    dm = [(int(n), int(sel)) for n, sel in re.findall(r"dump frame \d+: (\d+) clips, (\d+) selected", r.stdout)]
    dn = re.findall(r"render state job \d sheet \d finished (\d+) last (each \d+ clips \d+)", r.stdout)
    what = "inserts 1 and 2" if tag == "T-1" else "playlist tracks 1 and 2"
    if r.returncode != 0 or len(dm) != 3:
        check(False, "%s: the app ran its script (exit %d, %d dumps; see %s.log)" % (tag, r.returncode, len(dm), tag))
        continue
    (c0, _), (c1, s1), (c2, _) = dm
    check(bool(dn) and dn[-1][1] == "each 2 clips 2" and c1 - c0 == 2 and s1 == 2 and c2 == c0,
          "%s: %s rendered one each: %s, clips %d -> %d (%d selected), one undo -> %d" % (tag, what, dn[-1][1] if dn else "not finished", c0, c1, s1, c2))


# R-1 / R-2: the render sheet's Replace with the render (unloads the plugin): on, the Kick row renders as an
# audio clip, the row is muted and the Kick channel freezes (its instrument unloaded); off (as before K-547)
# it stays loaded. R-3: the choice is this project's (a new project starts with it off).
def sheet_run(tag, unload):
    lines = ["5 render unload %s" % ("on" if unload else "off"), "8 render sheet rows 0", "10 render dest audioclip", "12 render go"]
    lines += ["%d render state" % f for f in range(30, 300, 30)] + ["300 freeze wait", "310 freeze state", "320 render state"]
    if unload:
        lines += ["330 template -", "340 render state"]
    sc = os.path.join(out, tag + ".txt")
    with open(sc, "w") as f:
        f.write("\n".join(lines) + "\n")
    e = dict(env, GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg-" + tag))
    r = subprocess.run([app, fixture, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1280x800", "--frames", "350",
                        "--dev-input", sc], env=e, capture_output=True, text=True, timeout=300)
    with open(os.path.join(out, tag + ".log"), "w") as f:
        f.write(r.stdout + "\n" + r.stderr)
    return r.stdout


o1 = sheet_run("R-1", True)
kick = re.findall(r"  c Kick frozen (\d) stale \d live \d hibernate \d awake \d rendering \d loaded (\d)", o1)
st = re.findall(r"render state job \d sheet \d finished (\d+) last (\S+) [^\n]*unload (\d) unloaded (\d+)", o1)
check(bool(kick) and kick[-1] == ("1", "0") and bool(st) and st[-2][3] == "1",
      "R-1: Replace with the render (unloads the plugin) on: the Kick row rendered as an audio clip, the Kick channel frozen 1 loaded 0 (%s, %s)" %
      (kick[-1] if kick else "-", st[-2] if len(st) > 1 else "-"))
check(bool(st) and st[-1][2] == "0", "R-3: a new project starts with it off (unload %s)" % (st[-1][2] if st else "-"))
o2 = sheet_run("R-2", False)
kick2 = re.findall(r"  c Kick frozen (\d) stale \d live \d hibernate \d awake \d rendering \d loaded (\d)", o2)
check(bool(kick2) and kick2[-1] == ("0", "1"), "R-2: off (the default): the Kick channel stays loaded (frozen %s loaded %s)" % (kick2[-1] if kick2 else ("-", "-")))

# F-1: the sheet's Format dropdowns are wide enough for their widest value (the value, the frame padding on
# both sides and the arrow box), at 100% and 200%: before, "44.1 kHz" and "32 bit float" ran into the arrow.
FIT = re.compile(r"render sheet format rate ([\d.]+) need ([\d.]+) bits ([\d.]+) need ([\d.]+)")
PREV = re.compile(r"preview captions to (-?[\d.]+) wave from (-?[\d.]+)")
for scale in ("1", "2"):
    sc = os.path.join(out, "F-%s.txt" % scale)
    with open(sc, "w") as f:
        f.write("8 render sheet rows 0\n10 render dest audioclip\n60 render state\n")
    r = subprocess.run([app, fixture, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x1200", "--ui-scale", scale, "--frames", "70",
                        "--dev-input", sc], env=dict(env, GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg-F-" + scale)), capture_output=True, text=True, timeout=300)
    m = FIT.findall(r.stdout)
    if not m:
        check(False, "F-1 at %s00%%: the sheet reported its Format dropdowns" % scale)
        continue
    rw, rn, bw, bn = (float(x) for x in m[-1])
    check(rw >= rn and bw >= bn, "F-1 at %s00%%: Format dropdowns fit their widest value: rate %.0f px (needs %.0f), bits %.0f px (needs %.0f)" % (scale, rw, rn, bw, bn))
    pv = PREV.findall(r.stdout)
    cap, top = (float(pv[-1][0]), float(pv[-1][1])) if pv else (-1.0, -1.0)
    check(top >= 0 and cap <= top, "P-1 at %s00%%: the preview's captions (PREVIEW, the tail) end above the drawn wave: captions to y %.0f, wave from y %.0f" % (scale, cap, top))

# D-1: closing the render sheet lets go of its preview's audio (it stayed in memory until the next preview).
sc = os.path.join(out, "D-1.txt")
lines = ["8 render sheet rows 0", "10 render dest audioclip"] + ["%d render state" % f for f in range(20, 120, 10)] + ["120 render go"]
lines += ["%d render state" % f for f in range(130, 300, 10)]
with open(sc, "w") as f:
    f.write("\n".join(lines) + "\n")
proj = os.path.join(out, "D-1")
os.makedirs(proj)
shutil.copy(fixture, os.path.join(proj, "song.gridline.json"))
r = subprocess.run([app, os.path.join(proj, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x1200", "--frames", "310",
                    "--dev-input", sc], env=dict(env, GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg-D-1")), capture_output=True, text=True, timeout=300)
with open(os.path.join(out, "D-1.log"), "w") as f:
    f.write(r.stdout + "\n" + r.stderr)
held = [int(n) for n in re.findall(r"render preview frames (\d+)", r.stdout)]
check(bool(held) and max(held) > 0 and held[-1] == 0, "D-1: the preview held %d frames while the sheet was open, %d once it closed (0)" % (max(held or [0]), held[-1] if held else -1))

print("1..%d" % checks)
sys.exit(1 if fails else 0)
