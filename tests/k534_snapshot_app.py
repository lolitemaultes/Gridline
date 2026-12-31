#!/usr/bin/env python3
# Gridline - K-534: the Studio / Tracker snapshot tool works and repeats itself (tools/k534_snapshot.py).
# Two quick snapshots (Dark 1x, a few scenes of each layout, the core parts) must be identical, every
# part must be there, and the frames must be real pictures (not blank). The full snapshot, taken before
# the Clips / Smooth removal and after each of its steps, is compared the same way (by hand, in scratch).
#   python3 k534_snapshot_app.py <gridline-app> <k534 core dumper> <song> <out dir>
import json
import os
import shutil
import subprocess
import sys

APP, CORE, SONG, OUT = sys.argv[1:5]
TOOL = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools", "k534_snapshot.py")
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
env = dict(os.environ, GRIDLINE_K534_WORK=os.path.join(OUT, "work"))
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


for n in ("a", "b"):
    r = subprocess.run([sys.executable, TOOL, "snap", APP, CORE, SONG, os.path.join(OUT, n), "--quick", "--jobs", "2"], env=env, capture_output=True,
                       text=True, timeout=1200)
    print(r.stdout[-600:] + (r.stderr[-1500:] if r.returncode else ""))
    ok(r.returncode == 0, "snapshot %s taken (%d)" % (n, r.returncode))
with open(os.path.join(OUT, "a", "manifest.json")) as f:
    man = json.load(f)
ok(len(man) == 12, "every quick scene has its frame (%d)" % len(man))
for part in ("core/keys_studio.tsv", "core/keys_tracker.tsv", "core/settings.tsv", "core/mcp_tools.tsv", "core/projects.tsv", "text/studio_i18n.txt",
             "text/tracker_i18n.txt", "text/studio_main_menutree.txt", "text/tracker_main_menutree.txt", "text/studio_main_palette.txt",
             "text/studio_menu_file_menudump.txt"):
    p = os.path.join(OUT, "a", part)
    ok(os.path.exists(p) and os.path.getsize(p) > 0, "part written: " + part)
try:
    from PIL import Image
    im = Image.open(os.path.join(OUT, "a", "frames", "studio_main_dark_1x.png")).convert("RGB")
    ok(len(set(im.resize((64, 40)).getdata())) > 50, "the main frame is a real picture")
except ImportError:
    pass
r = subprocess.run([sys.executable, TOOL, "diff", os.path.join(OUT, "a"), os.path.join(OUT, "b")], capture_output=True, text=True)
print(r.stdout)
ok(r.returncode == 0 and "0 differences" in r.stdout, "two snapshots of the same build are identical")
print("%d failed" % len(failures))
sys.exit(1 if failures else 0)
