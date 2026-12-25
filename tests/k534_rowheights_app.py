#!/usr/bin/env python3
# Gridline - K-534 sweep A: Clips' view sets and clip grid row heights are Clips' own, so Studio and the Tracker
# leave them alone. Checked in the real app (hidden, isolated config folder and HOME, SDL's dummy audio driver):
#   1. Opening a project with no row-height lines of its own: the old Clips bookkeeping read the whole project file
#      to find it again under another name (its fingerprint, then the old name's rows moved over). Now nothing reads
#      it for that: the row heights stay under the old name, and every Clips key comes back byte for byte.
#   2. Saving it under a new name: the same keys again, untouched (no fingerprint line, no view-set entry).
#   3. Studio and the Tracker alike.
#   python3 k534_rowheights_app.py <gridline-app> <song> <out dir>
import json
import os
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


def fingerprint(path):  # the fingerprint the Clips bookkeeping wrote (FNV-1a over the bytes, 64 bits, then the size)
    h = 1469598103934665603
    with open(path, "rb") as f:
        data = f.read()
    for b in data:
        h = ((h ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return "%016x-%d" % (h, len(data))


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)

OLD = "/elsewhere/an old name.gridline.json"  # where the project was last saved by a Gridline with Clips


def run(tag, layout, lines):
    d = os.path.join(OUT, tag)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    song = os.path.join(d, "song.gridline.json")
    shutil.copyfile(SONG, song)
    own = {
        "clips.rowHeights": "%s\t1\t1500\t100\n%s\t2\t750\t100" % (OLD, OLD),
        "clips.rowHeightFiles": "%s\t%s" % (OLD, fingerprint(song)),
        "clips.arrangementSets": "/sets/a.gridline",
        "clips.clipViewSets": "/sets/b.gridline",
        "clips.deviceViewSets": "/sets/c.gridline",
    }
    values = {"ui.layoutChosen": True, "ui.layout": layout}
    values.update(own)
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": values}, f)
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("\n".join(line.replace("@DIR@", d) for line in lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, "home"), GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    args = [APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--dev-input", script,
            "--frames", "40"]
    r = subprocess.run(args, env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: gridline-app ran (%d)" % (tag, r.returncode))
    ok("layout active=%s" % layout in r.stdout, "%s: %s is on screen" % (tag, layout))
    with open(os.path.join(cfg, "gridline", "settings.json")) as f:
        after = json.load(f).get("values", {})
    for k, v in own.items():
        ok(after.get(k) == v, "%s: %s kept as it was" % (tag, k))
    return r.stdout


for lay in ("studio", "tracker"):
    run("open_" + lay, lay, ["8 launcher", "30 quit discard"])
    out = run("saveas_" + lay, lay, ["8 launcher", "12 save \"@DIR@/a new name.gridline.json\"", "30 quit discard"])
    ok("saved" in out and os.path.exists(os.path.join(OUT, "saveas_" + lay, "a new name.gridline.json")), "saveas_%s: saved under the new name" % lay)

print("%d passed, %d failed" % (passed, len(failures)))
sys.exit(1 if failures else 0)
