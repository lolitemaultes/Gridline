#!/usr/bin/env python3
# Gridline - K-471 P9 (0.8.0): the K-142 idle checks on the big benchmark project L (plan T4: the idle
# budgets extended from the demo song to L). Makes L with `gridline bench --make-project L` (seeded, never
# committed), then runs tests/k142_idle_budget_app.py on it in every layout, visible and hidden.
#
# Judged (counts, any machine): frames at most the idle pace visible and none hidden, no instrument or
# effect running DSP on silence, no worker waking without work, hidden interface thread asleep.
# Reported, not judged (GRIDLINE_K142_CPU_SCALE=0) until the coordinator sets the L budget: the processor
# time of Gridline's own threads. On L the interface thread's idle frames cost more than on the demo
# (P4, the id index, is the item that targets this).
# L's 140 built-in reverbs and choruses need about 25 s after the open to reach exact silence (an effect
# rests only on exact silence, K-64), so the settle before measuring is 40 s, not the demo's 10 s.
#   k471_idle_L.py <gridline-app> <gridline> <tools/cpu> <k142_idle_budget_app.py> <out dir>
import os
import shutil
import subprocess
import sys

APP, CLI, TOOLS, K142, OUT = sys.argv[1:6]
if os.path.isdir(OUT):
    shutil.rmtree(OUT)
os.makedirs(OUT)
proj = os.path.join(OUT, "L.gridline.json")
r = subprocess.run([CLI, "bench", "--make-project", "L", proj], capture_output=True, text=True, timeout=600)
if r.returncode != 0 or not os.path.isfile(proj):
    print("not ok - gridline bench --make-project L failed:\n" + r.stdout + r.stderr)
    sys.exit(1)
env = dict(os.environ)
env.setdefault("GRIDLINE_K142_SETTLE", "40")
env.setdefault("GRIDLINE_K142_CPU_SCALE", "0")
rc = subprocess.run([sys.executable, "-I", K142, APP, TOOLS, proj, os.path.join(OUT, "idle")], env=env).returncode
sys.exit(rc)
