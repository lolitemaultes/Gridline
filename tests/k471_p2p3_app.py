#!/usr/bin/env python3
# Gridline - K-471 P2/P3 (0.8.0) in the real app (hidden, SDL's dummy audio driver, no plugin scan, HOME and
# the settings folder in the test folder, crash sentinel there). Counts, never times:
#   background: edits, then the recovery copy, a version and two autosaves happen, with the collaboration
#               panel open; the interface thread serializes the song not once for any of them (the
#               autosave text and write run on a worker), the autosaves still write the project file (the
#               newest tempo), keep their versions, and leave the project saved.
#   timeline  : the history timeline window open over 100 undo steps builds its rows once per change of
#               the history, not once per frame.
#   k471_p2p3_app.py <gridline-app> <demo.json> <out-folder>
import glob
import os
import re
import shutil
import subprocess
import sys

app, demo, out = sys.argv[1:4]
failures = 0
checks = 0


def expect(ok, name):
    global failures, checks
    checks += 1
    print("%s %d - %s" % ("ok" if ok else "not ok", checks, name))
    sys.stdout.flush()
    if not ok:
        failures += 1


if os.path.isdir(out):
    shutil.rmtree(out)
os.makedirs(out)
cfg = os.path.join(out, "cfg")
os.makedirs(os.path.join(cfg, "gridline"))
os.makedirs(os.path.join(cfg, "home"))
os.makedirs(os.path.join(out, "sentinel"))
with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
    f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layoutDev": true, "ui.layout": "studio", '
            '"keys.profile": "studio", "ui.menuStyle": "studio", "backup.autosave": true}}\n')
env = dict(os.environ)
env.update({"SDL_AUDIODRIVER": "dummy", "GRIDLINE_NO_PLUGIN_SCAN": "1", "GRIDLINE_HIDE_PLUGINS": "all",
            "GRIDLINE_CRASH_TEST_SENTINEL": os.path.join(out, "sentinel"), "GRIDLINE_CONFIG_HOME": cfg,
            "HOME": os.path.join(cfg, "home"), "GRIDLINE_CRASH_TEST_COPY_SECONDS": "1", "GRIDLINE_AUTOSAVE_TEST_SECONDS": "2"})
# The versions' floor reads 500 GB free, whatever the disk has, as in the other versions tests (this test is not
# about free space). Set in the environment it is kept: GRIDLINE_DEV_DISK_FREE_GB=1 shows a full disk's output.
env.setdefault("GRIDLINE_DEV_DISK_FREE_GB", "500")
song = os.path.join(out, "song.gridline")
explicit = os.path.join(out, "explicit.gridline")
shutil.copyfile(demo, song)


def run(tag, lines, extra):
    script = os.path.join(out, tag + ".txt")
    with open(script, "w") as f:
        f.write("".join("%d %s\n" % (fr, cmd) for fr, cmd in lines))
    p = subprocess.run([app, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1280x800", "--frames", "400",
                        "--dev-input", script] + extra, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=600)
    log = p.stdout.decode("utf-8", "replace")
    with open(os.path.join(out, tag + ".log"), "w") as f:
        f.write(log)
    expect(p.returncode == 0, "%s: the app ran (%d)" % (tag, p.returncode))
    return log


def serials(log):
    return [(int(a), int(b), int(c)) for a, b, c in re.findall(r"serials frame (\d+): interface (\d+) timeline (\d+)", log)]


# --- background duties -------------------------------------------------------------------------------
log = run("background", [
    (5, 'save "%s"' % song),       # a Gridline file in this format: the autosave writes back to it
    (8, "serials"),
    (10, "tempo 131"),
    (11, "waitfor sleep 5"),       # the recovery copy (1 s) and an autosave (2 s, checked every 5 s)
    (12, "versions keep"),
    (13, "versions wait"),
    (14, "tempo 137"),
    (14, "toasts list"),           # (only read when the versions check fails: the "Versions paused" notice)
    (15, "waitfor sleep 8"),       # a second autosave
    (16, "versions wait"),
    (17, "serials"),
    (17, "toasts list"),
    (18, "docstate"),
    (19, 'save "%s"' % explicit),  # the same state saved by hand: the autosave's file is the same bytes
    (20, "quit discard"),
], ["--show", "collab"])
s = serials(log)
expect(len(s) == 2, "background: the serialization count was read twice (%d)" % len(s))
if len(s) == 2:
    made = s[1][1] - s[0][1]
    print("# serializations on the interface thread during the background duties: %d" % made)
    expect(made == 0, "background: the interface thread serialized the song 0 times (made %d)" % made)
with open(song, encoding="utf-8") as f:
    text = f.read()
m = re.search(r'"tempo": ([0-9.]+)', text)
expect(m is not None and abs(float(m.group(1)) - 137.0) < 1e-6, "background: the autosave wrote the newest tempo (%s)" % (m.group(1) if m else None))
d = re.search(r"docstate modified (\d)", log)
expect(d is not None and d.group(1) == "0", "background: the project is marked saved after the autosave")
with open(song, "rb") as f1, open(explicit, "rb") as f2:
    same = f1.read() == f2.read()
expect(same, "background: the autosaved file is byte-identical to a save made by hand of the same state")
metas = glob.glob(os.path.join(cfg, "gridline", "versions", "*", "v", "*.meta.json"))
reasons = []
for mp in metas:
    with open(mp, encoding="utf-8") as f:
        r = re.search(r'"reason": "([a-z-]+)"', f.read())
        if r:
            reasons.append(r.group(1))
print("# version reasons: %s" % sorted(reasons))
expect(reasons.count("autosave") >= 2, "background: each autosave kept a version (%d)" % reasons.count("autosave"))
if reasons.count("autosave") < 2:
    # Gridline keeps no version while the disk is under its free-space floor (versions.freeFloorGB, 5 GB as
    # shipped): say whether that is why, so a full disk is not taken for a lost autosave.
    folder = os.path.join(cfg, "gridline", "versions")
    at = folder
    while not os.path.isdir(at):
        at = os.path.dirname(at)
    free = shutil.disk_usage(at).free / 1024.0 ** 3
    told = env.get("GRIDLINE_DEV_DISK_FREE_GB")
    if told:
        print("# versions folder %s: Gridline was told %s GB free (GRIDLINE_DEV_DISK_FREE_GB); the disk has %.2f GB" % (folder, told, free))
        free = float(told)
    else:
        print("# versions folder %s: %.2f GB free on its disk" % (folder, free))
    print("# free-space floor 5 GB: %s" % ("UNDER it, so no version is kept" if free < 5 else "above it, so the disk is not the reason"))
    cards = re.findall(r"^  toast \w+: (Versions paused.*)$", log, re.M)
    print("# \"Versions paused\" notice: %s" % ("shown: " + cards[0] if cards else "not shown"))
    sys.stdout.flush()

# --- history timeline ----------------------------------------------------------------------------------
lines = [(5 + i, "tempo %d" % (100 + i)) for i in range(100)]
lines += [(150, "serials"), (250, "serials"), (252, "tempo 150"), (260, "serials"), (300, "quit discard")]
log = run("timeline", lines, ["--show", "history-timeline"])
s = serials(log)
expect(len(s) == 3, "timeline: the build count was read three times (%d)" % len(s))
if len(s) == 3:
    idle = s[1][2] - s[0][2]
    edit = s[2][2] - s[1][2]
    print("# history timeline builds over 100 idle frames: %d, over one edit and 8 frames: %d" % (idle, edit))
    expect(idle == 0, "timeline: 100 frames with no change build the timeline 0 times (%d)" % idle)
    expect(1 <= edit <= 2, "timeline: one edit builds it again once (%d)" % edit)

print("1..%d" % checks)
if failures:
    print("FAILED: %d/%d" % (failures, checks))
sys.exit(1 if failures else 0)
