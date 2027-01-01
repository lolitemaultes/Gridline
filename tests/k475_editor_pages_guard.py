#!/usr/bin/env python3
"""Gridline: K-475, does the walk over the editors' pages (k475_editor_pages_app.py) notice what it must?

It runs on a stand-in for the app that reports one editor and then does one thing wrong: nothing (passes), a file
written in Gridline's own folder of the home (a home of this test, not the real one), a program that opens addresses
called, a control covered, one unnamed control more and one less than the baseline, one press missed.

  python3 -I k475_editor_pages_guard.py <walk script> <out dir>
"""
import os
import shutil
import subprocess
import sys

WALK, OUT = sys.argv[1:3]
STANDIN = '''#!%s
import os, subprocess, sys
out = sys.argv[sys.argv.index("--a11y-editor-pages") + 1]
wrong = os.environ["GUARD_WRONG"]
row = ["gl.one", "10", "2", "9", "0", "0", "a; b", "", ""]
if wrong == "home":
    d = os.path.join(os.environ["GUARD_HOME"], ".config", "gridline")
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, "planted"), "w").close()
elif wrong == "same-size":
    with open(os.path.join(os.environ["GUARD_HOME"], ".local", "share", "gridline", "there"), "w") as f:
        f.write("two")
elif wrong == "open":
    subprocess.call(["xdg-open", "https://example.invalid/"])
elif wrong == "covered":
    row[8] = "a11yeditors/x: covered by Other"
elif wrong == "more":
    row[2] = "3"
elif wrong == "less":
    row[2] = "1"
elif wrong == "missed":
    row[4] = "1"
    row[7] = "c: gone"
elif wrong == "limit":
    row[5] = "7"
with open(out, "w") as f:
    f.write("\\t".join(row) + "\\n")
''' % sys.executable
SAYS = {"none": None, "home": "a file changed in the real home", "same-size": "a file changed in the real home", "open": "a press left the test: xdg-open https://example.invalid/",
        "covered": "covered by Other", "more": "the baseline allows 2", "less": "lower its row", "missed": "1 presses missed their control: c: gone", "limit": "7 controls were never pressed"}

shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
app, song, base = (os.path.join(OUT, n) for n in ("app", "song.json", "k475_unnamed_pages.tsv"))
for path, text in ((app, STANDIN), (song, "{}"), (base, "gl.one\t2\n"), (os.path.join(OUT, "k475_unnamed_editors.tsv"), "gl.one\t0\n")):
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)
os.chmod(app, 0o755)
bad = 0
for wrong, says in SAYS.items():
    home = os.path.join(OUT, "home-" + wrong)
    os.makedirs(os.path.join(home, ".local", "share", "gridline"))
    there = os.path.join(home, ".local", "share", "gridline", "there")
    with open(there, "w", encoding="utf-8") as f:
        f.write("one")
    os.utime(there, (1, 1))
    r = subprocess.run([sys.executable, "-I", WALK, app, song, base, os.path.join(OUT, "run-" + wrong)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       env=dict(os.environ, HOME=home, GUARD_HOME=home, GUARD_WRONG=wrong, GRIDLINE_TEST_JOBS="1"), timeout=60, check=False)
    said = r.stdout.decode("utf-8", "replace")
    good = r.returncode == 0 if says is None else r.returncode == 1 and says in said
    print("%s - %s" % ("ok" if good else "not ok", wrong + (": passes" if says is None else ": fails and says so")))
    if not good:
        bad += 1
        print(said)
sys.exit(1 if bad else 0)
