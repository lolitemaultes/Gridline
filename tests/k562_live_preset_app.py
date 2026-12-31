#!/usr/bin/env python3
# Gridline - K-562 in the real app: a preset saved from an installed plugin's header holds the plugin's state as it is,
# not as the project last heard of it. The in-tree CLAP test synth counts its notes in its state and never says so.
#   P-1 (in Gridline's process) and P-2 (in its own): played, then saved: the preset has the played notes;
#   and the plugin keeps them when an edit follows (the project's older state is not loaded over it).
#   python3 k562_live_preset_app.py <gridline-app> <song.gridline.json> <clap bundle> <out dir>
import base64
import json
import os
import re
import shutil
import struct
import subprocess
import sys

app, song, clap, out = sys.argv[1:5]
fails = checks = 0
TYPE = "clap:org.gridline.test.synth"


def check(ok, what):
    global fails, checks
    checks += 1
    print(("ok - " if ok else "not ok - ") + what)
    if not ok:
        fails += 1


def notes_in(path):  # the synth's state: gain, wave, mode (doubles), notes (int32); -1: not there
    try:
        text = open(path).read()
    except OSError:
        return -1
    best = -1
    for s in re.findall(r'"(?:\w+:)?((?:[A-Za-z0-9+/]{4})+(?:[A-Za-z0-9+/]{2}==|[A-Za-z0-9+/]{3}=)?)"', text):
        raw = base64.b64decode(s)
        for at in range(0, len(raw) - 27):
            g, w, m, n = struct.unpack("<dddi", raw[at:at + 28])
            if g == 0.5 and w == 0 and m == 0 and 0 <= n < 1000:
                best = max(best, n)
    return best


shutil.rmtree(out, ignore_errors=True)
for tag, sandboxed in (("P-1", False), ("P-2", True)):
    d = os.path.join(out, tag)
    os.makedirs(os.path.join(d, "home"))
    shutil.copy(song, os.path.join(d, "song.gridline.json"))
    play = "".join("%d noteon 0 60\n%d noteoff 0 60\n" % (f, f + 2) for f in (40, 46, 52))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("4 plugwin scan clap %s\n%s10 plugwin inst 0 %s\n30 savepreset before\n%s70 savepreset after\n74 renamechannel Other\n90 savepreset later\n100 quit discard\n"
                % (clap, "6 plugwin sandbox %s\n" % TYPE if sandboxed else "", TYPE, play))
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"))
    p = subprocess.run([app, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1280x800", "--dev-input", os.path.join(d, "in.txt")],
                       env=env, capture_output=True, text=True, timeout=200)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(p.stdout + "\n" + p.stderr)
    n = {}
    for root, _, files in os.walk(d):
        for name in files:
            if name in ("before.json", "after.json", "later.json"):
                n[name[:-5]] = notes_in(os.path.join(root, name))
    where = "in its own process" if sandboxed else "in Gridline's process"
    check(p.returncode == 0 and p.stdout.count("savepreset saved") == 3 and len(n) == 3, "%s: the app ran its script (exit %d, %s)" % (tag, p.returncode, n))
    check(("sandboxed 1" in p.stdout) == sandboxed, "%s: the plugin runs %s" % (tag, where))
    check(n.get("after", -1) == 3, "%s: %s: three notes played: the preset has them (%s)" % (tag, where, n.get("after")))
    check(n.get("later", -1) == 3, "%s: %s: still there after an edit (%s)" % (tag, where, n.get("later")))
print("1..%d" % checks)
sys.exit(1 if fails else 0)
