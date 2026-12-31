#!/usr/bin/env python3
# Gridline - K-475: the crash pop-up that nobody answers costs next to nothing. It drew without a pause wherever the
# graphics driver does not wait for the display (a software renderer, a window the desktop hides): 2.8 h of two cores.
#   * waiting: at most LIMIT % of one core, all its threads together;
#   * it still ends at once when it is asked to close.
# A window is shown (the tests' own display), scratch config and HOME, a written report (no crash needed).
#   python3 k475_crash_window_idle_app.py <gridline-app> <out dir>
import os
import shutil
import signal
import subprocess
import sys
import time

APP, OUT = sys.argv[1:3]
LIMIT = 25.0  # (a software renderer's few frames a second included; the endless loop took 100 to 200)
if not sys.platform.startswith("linux"):
    print("ok - skipped: /proc only")
    sys.exit(0)
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT + "/gridline/crash-reports")
report = OUT + "/gridline/crash-reports/crash-20261208-070000-1.txt"
with open(report, "w") as f:
    f.write("""GRIDLINE CRASH CODE 1
id: GL-5011AB0C
kind: crash
cause: SIGSEGV (11) code 1 address 0x8
thread: ui
time: 2026-12-08T07:00:00Z
uptime: 12 s
version: 0.8.0
build: test
arch: x86_64
os: test
gpu: test
unsaved work: no
stack:
  0 gridline-app +0x1000
recent actions:
  open project
END GRIDLINE CRASH CODE
""")
env = dict(os.environ, GRIDLINE_CONFIG_HOME=OUT, HOME=OUT, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_NO_NETWORK="1", GRIDLINE_NO_SCREEN_READER="1")
failures = 0


def ok(cond, what):
    global failures
    failures += not cond
    print(("ok - " if cond else "FAIL: ") + what)


def ticks(pid):
    with open("/proc/%d/stat" % pid) as f:
        v = f.read().rsplit(")", 1)[1].split()
    return int(v[11]) + int(v[12])


log = open(OUT + "/log", "w")
p = subprocess.Popen([APP, "--crash-dialog", report], env=env, stdout=log, stderr=log)
try:
    time.sleep(8)
    ok(p.poll() is None, "the pop-up is open")
    if p.poll() is None:
        a, t = ticks(p.pid), time.monotonic()
        time.sleep(6)
        used = 100.0 * (ticks(p.pid) - a) / os.sysconf("SC_CLK_TCK") / (time.monotonic() - t)
        ok(used <= LIMIT, "waiting it takes %.1f %% of one core (at most %.0f)" % (used, LIMIT))
        t = time.monotonic()
        p.send_signal(signal.SIGTERM)
        try:
            p.wait(5)
        except subprocess.TimeoutExpired:
            pass
        ok(p.poll() == 0, "asked to close it ends (%s, %.1f s)" % (p.poll(), time.monotonic() - t))
finally:
    if p.poll() is None:
        p.kill()
        p.wait()
print("%d failure(s)" % failures)
sys.exit(1 if failures else 0)
