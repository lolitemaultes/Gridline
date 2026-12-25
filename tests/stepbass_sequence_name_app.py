# Step Bass: editing the steps leaves the sequence's name alone. Each edit put one more "| " before it, in the editor and in
# the saved project ("Sequence 1 · unnamed" became "Sequence 1 · | | | |"). A project with each of these names is opened, a
# Gate step is clicked five times, and the saved project still holds the name. A name can only come from an import (the
# app has no field for it).
#   python3 -I stepbass_sequence_name_app.py <gridline-app> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

app, out = sys.argv[1:3]
shutil.rmtree(out, ignore_errors=True)
# what the file holds after the bar, its number of steps, and the name after the edits
CASES = [("Groove", 32, "Groove"), ("", 32, ""), ("  Groove", 32, "  Groove"), ("A | B", 32, "A | B"), ("|x|", 32, "|x|"), ("Groove", 16, "Groove"),
         ("", 16, ""), ("| | | Groove", 32, "Groove"), ("| | | ", 32, "")]


def run(name, args, script):
    """The editor's texts, (x, y, w, h, text), after these commands."""
    d = os.path.join(out, name)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write(script)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG="en",
               GRIDLINE_AUDIT_NOMARK="1", GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"))
    subprocess.run([app] + args + ["--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "60", "--size", "1920x1200",
                                   "--dev-input", os.path.join(d, "in.txt"), "--align-audit", os.path.join(d, "a.tsv"), "--screenshot",
                                   os.path.join(d, "a.ppm")], env=env, capture_output=True, timeout=200)
    os.remove(os.path.join(d, "a.ppm"))
    with open(os.path.join(d, "a.tsv.texts.tsv"), encoding="utf-8") as f:
        rows = [line.rstrip("\n").split("\t") for line in f]
    return [tuple(map(float, r[1:5])) + (r[8],) for r in rows if r[0].strip().startswith("Step Bass")]


def bass(song):
    return next(c["plugin"] for c in song["channels"] if c["plugin"].get("type") == "gl.stepbass")


def edited(job):
    """One case: the saved sequence line after five clicks on its first Gate step, and what the editor shows."""
    n, (held, steps, _) = job
    song = json.loads(json.dumps(fresh))
    bass(song)["data"] = "stepbass 1\nseq 0 16 125" + " 60:1:0:0" * steps + " | " + held + "\n"
    path = os.path.join(out, "song%d.gridline.json" % n)
    with open(path, "w") as f:
        json.dump(song, f)
    clicks = "".join("%d move %.0f %.0f\n%d down 0\n%d up 0\n" % (14 + 6 * i, x, y, 16 + 6 * i, 17 + 6 * i) for i in range(5))
    shown = run("case%d" % n, [path, "--chan", channel], clicks + '50 save "%s"\n' % (path + ".after.gridline.json"))
    with open(path + ".after.gridline.json") as f:
        data = bass(json.load(f))["data"]
    return next(line for line in data.split("\n") if line.startswith("seq 0 ")), next((t[4] for t in shown if t[4].startswith("Sequence1")), "")


first = os.path.join(out, "fresh.gridline.json")
texts = run("fresh", ["--plugin", "gl.stepbass"], '20 save "%s"\n' % first)
with open(first) as f:
    fresh = json.load(f)
channel = str(next(i for i, c in enumerate(fresh["channels"]) if c["plugin"].get("type") == "gl.stepbass"))
gate = next(t for t in texts if t[4] == "Gate")
pitch = next(t for t in texts if t[4] == "Pitch")
key = min((t for t in texts if abs(t[1] - pitch[1]) < 6 and t[0] > pitch[0] + pitch[2]), key=lambda t: t[0])  # the first step's note
x, y = key[0] + key[2] / 2, gate[1] + gate[3] / 2
bad = 0
with ThreadPoolExecutor(3) as pool:
    for (held, steps, want), (line, shown) in zip(CASES, pool.map(edited, enumerate(CASES))):
        cells, _, name = line.partition(" | ")
        # (five clicks turn the step off: the clicks did arrive; a line with two spaces in a row is drawn in two texts)
        ok = name == want and cells.split()[4] == "60:0:0:0" and (want.startswith(" ") and "|" not in shown or shown == "Sequence1·%s·16steps" % (re.sub(r"\s", "", want) or "unnamed"))
        bad += not ok
        print("%s: %d steps, %r: saved as %r, shown as %r" % ("ok" if ok else "FAIL", steps, held, name, shown))
print("%d of %d names left alone" % (len(CASES) - bad, len(CASES)))
sys.exit(bad > 0)
