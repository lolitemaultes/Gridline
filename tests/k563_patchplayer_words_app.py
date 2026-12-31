#!/usr/bin/env python3
# Gridline - K-563: an empty list in the Patch Player says why it is empty, read from the drawn words: no file was
# chosen, the file is missing, or no patch was used yet (Recent). It said "The file is not open (missing or still
# loading)" on a new channel, and "No patch matches" in an empty Recent list.
#   python3 k563_patchplayer_words_app.py <gridline-app> <project.gridline.json> <out dir>
import json
import os
import shutil
import subprocess
import sys

APP, DEMO, OUT = (os.path.abspath(x) for x in sys.argv[1:4])
shutil.rmtree(OUT, ignore_errors=True)
failures = 0


def check(ok, name, seen=""):
    global failures
    print(("ok - " if ok else "FAIL - ") + name + ("" if ok else "  (%s)" % (seen,)), flush=True)
    failures += not ok


where = {}  # a text of the last picture -> the middle of its first letters


def words(tag, data, script=""):
    """Every text on the last picture, without its blanks (as the audit writes them)."""
    home = os.path.join(OUT, tag)
    os.makedirs(os.path.join(home, "cfg/gridline"))
    with open(os.path.join(home, "cfg/gridline/settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    with open(DEMO, encoding="utf-8") as f:
        song = json.load(f)
    song["channels"][0]["plugin"] = {"type": "gl.patchplayer", "params": [], "data": data}
    with open(os.path.join(home, "song.gridline.json"), "w", encoding="utf-8") as f:
        json.dump(song, f)
    with open(os.path.join(home, "in.txt"), "w") as f:
        f.write("5 toasts clear\n6 closeplugins\n10 plugwin chan 0\n12 plugwin at 100 60\n" + script)
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(home, "cfg"), HOME=home, GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", SDL_AUDIODRIVER="dummy")
    subprocess.run([APP, os.path.join(home, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--frames", "90",
                    "--dev-input", os.path.join(home, "in.txt"), "--align-audit", os.path.join(home, "a.tsv"), "--screenshot", os.path.join(home, "s.ppm")],
                   env=env, capture_output=True, timeout=240)
    os.remove(os.path.join(home, "s.ppm"))
    with open(os.path.join(home, "a.tsv.texts.tsv"), encoding="utf-8") as f:
        rows = [line.rstrip("\n").split("\t") for line in list(f)[1:]]
    where.update({t[8].replace(" ", ""): (float(t[1]) + 4, float(t[2]) + float(t[4]) / 2) for t in rows})
    return [t[8].replace(" ", "") for t in rows]


OLD = "Thefileisnotopen(missingorstillloading)"
w = words("empty", "")
check("Banks" in w, "the Patch Player is on the picture", len(w))
check("NoSF2filechosenyet" in w and OLD not in w, "without a file it says that none was chosen", [t for t in w if "file" in t.lower()])
w = words("missing", os.path.join(OUT, "gone.sf2") + "\npatch 0 0 Piano")
check(w.count("Thefileismissing") >= 2 and OLD not in w, "a missing file is called missing, in the list too", [t for t in w if "file" in t.lower()])
row = next((v for k, v in where.items() if k.endswith("Recent")), (0, 0))
w = words("recent", "", "40 move %d %d\n44 down 0\n46 up 0\n" % row)
check("Nopatchesusedyet" in w and "Nopatchmatches" not in w, "an empty Recent list says so", [t for t in w if "atch" in t])
print("%d failed" % failures)
sys.exit(1 if failures else 0)
