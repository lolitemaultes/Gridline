#!/usr/bin/env python3
"""Gridline - K-597: a project's recovery copy from 40 days ago still opens. A session crashes with unsaved work; its
report, copy and view are dated 40 days back and 31 newer reports are added. The next start offers it, "Recover" opens
it, and "Not now" on a start before that loses nothing.
  k597_old_copy_app.py <gridline-app> <test song> <out dir>   (run under xvfb)"""
import os
import re
import shutil
import subprocess
import sys
import time

APP, SONG, OUT = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]), os.path.abspath(sys.argv[3])
failures = 0


def check(name, ok, got=""):
    global failures
    failures += 0 if ok else 1
    print(f"{'ok' if ok else 'FAIL'} - {name}" + (f" ({got})" if got else ""))


shutil.rmtree(OUT, ignore_errors=True)
CFG = OUT + "/cfg"
os.makedirs(CFG + "/gridline")
os.makedirs(OUT + "/home")
with open(CFG + "/gridline/settings.json", "w") as f:
    f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
shutil.copy(SONG, OUT + "/song.gridline")
ENV = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG="en",
           GRIDLINE_CONFIG_HOME=CFG, HOME=OUT + "/home", GRIDLINE_CRASH_TEST_SENTINEL=OUT + "/sentinel")
os.makedirs(OUT + "/sentinel")


def run(args, env, limit):
    r = subprocess.run([APP, *args, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1280x800"], env=dict(ENV, **env),
                       capture_output=True, text=True, timeout=limit)
    return r.returncode, r.stdout + r.stderr


rc, _ = run([OUT + "/song.gridline", "--frames", "600"],
            dict(GRIDLINE_CRASH_TEST_DIRTY="1", GRIDLINE_CRASH_TEST_COPY_SECONDS="1", GRIDLINE_CRASH_TEST_NO_RESCUE="1", GRIDLINE_CRASH_TEST_FORCE="segv@400"), 180)
check("the session crashed with unsaved work", rc != 0, rc)
old = time.time() - 40 * 86400
copies = 0
for folder in ("recovery", "reports", "crash"):
    d = f"{CFG}/gridline/{folder}"
    for name in os.listdir(d) if os.path.isdir(d) else []:
        copies += name.endswith(".gridline")
        os.utime(f"{d}/{name}", (old, old))
check("it left one recovery copy", copies == 1, copies)


def reports_dir():
    for root, _, names in os.walk(CFG):
        if any(n.startswith("crash-") and n.endswith(".txt") for n in names):
            return root
    return ""


REPORTS = reports_dir()
check("and a report", bool(REPORTS), REPORTS[len(OUT):])
# The crash window is a process of its own and marks the report ".showing" while it is open: a start skips a report that
# another window still shows. So: wait until that window has drawn (it marks the report first) and closed.
showing, t0, LIMIT = ["(not drawn yet)"], time.time(), 120
while showing and time.time() - t0 < LIMIT:
    time.sleep(0.2)
    if os.path.exists(OUT + "/sentinel/dialog.ppm"):
        showing = [n for n in os.listdir(REPORTS) if n.endswith(".showing")]
check(f"the crash window closed within {LIMIT} s", not showing, ", ".join(showing))
if showing:
    print("k597_old_copy_app: stopped, the crash window still shows the report, so no start would offer its copy")
    sys.exit(1)
for n in os.listdir(REPORTS):
    os.utime(f"{REPORTS}/{n}", (old, old))
for i in range(31):  # newer ones, already answered, without a copy
    p = f"{REPORTS}/exception-26120{i % 10}-1200{i:02d}-{9000000 + i}.txt"
    with open(p, "w") as f:
        f.write("id: GL-00000001\nkind: exception\nsession: \n")
    with open(p + ".seen", "w") as f:
        f.write("seen\n")


def start(tag, pick):
    script = f"{OUT}/{tag}.txt"
    with open(script, "w") as f:
        f.write(f"60 crashpick {pick}\n")
    _, out = run(["--frames", "160", "--dev-input", script], {}, 120)
    with open(f"{OUT}/{tag}.log", "w") as f:
        f.write(out)
    return out


mark = next(f"{REPORTS}/{n}.showing" for n in os.listdir(REPORTS) if n.startswith("crash-") and n.endswith(".txt"))
with open(mark, "w") as f:
    f.write(f"{os.getpid()}\n")
out = start("shown", 1)
check("while another window shows the report, a start leaves it alone", "layout:" in out and "crash report sessions:" not in out)
os.remove(mark)
out = start("notnow", 1)
check("the next start offers the copy from 40 days ago", "crash report sessions: 1 with a copy" in out)
out = start("recover", 0)
check("the start after Not now offers it again", "crash report sessions: 1 with a copy" in out)
check("Recover opens it", "recovery banner:" in out, "; ".join(re.findall(r"recovery banner: (.*)", out))[:120])
print(f"k597_old_copy_app: {failures} failed")
sys.exit(1 if failures else 0)
