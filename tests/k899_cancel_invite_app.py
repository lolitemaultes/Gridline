#!/usr/bin/env python3
# Gridline - K-899: "Cancel invite" on the Tracker's Collaboration page. The button dropped the invite while the page
# still had notes about it to write. One real, hidden app shares a project, makes an invite and presses the button; the page
# is drawn to its end and has no invite any more.
# MALLOC_PERTURB_ (glibc, without its per-thread cache) overwrites freed memory, so reading the dropped invite shows without a memory checker too;
# under one, its report ends the app with an error.
#   python3 -I k899_cancel_invite_app.py <gridline-app> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, OUT = sys.argv[1:3]
bad = 0


def ok(cond, msg):
    global bad
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    bad += not cond


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(os.path.join(OUT, "cfg", "gridline"))
os.makedirs(os.path.join(OUT, "cfg", "home"))
with open(os.path.join(OUT, "cfg", "gridline", "settings.json"), "w") as f:
    json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layoutDev": True}}, f)
with open(os.path.join(OUT, "in.txt"), "w") as f:
    f.write('5 collab profile Ann\n6 collab new "%s"\n10 collab invite "%s"\n11 waitfor collab-invite-ready 60\n12 waitfor never 1\n'
            '20 collab page invite\n25 toasts clear\n40 collab page\n42 collab press tinvitecancel\n50 collab page\n60 quit\n'
            % (os.path.join(OUT, "song", "Song"), os.path.join(OUT, "invite.txt")))
env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg"),
           HOME=os.path.join(OUT, "cfg", "home"), MALLOC_PERTURB_="165", GLIBC_TUNABLES="glibc.malloc.tcache_count=0")
try:
    r = subprocess.run([APP, "--hidden", "--no-ui-sounds", "--no-update-check", "--dev-input", os.path.join(OUT, "in.txt"), "--layout", "tracker", "--show", "collab",
                        "--size", "1200x860"], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240)
    code, log = r.returncode, r.stdout.decode("utf-8", "replace")
except subprocess.TimeoutExpired as e:
    code, log = "timeout", (e.stdout or b"").decode("utf-8", "replace")
with open(os.path.join(OUT, "log.txt"), "w") as f:
    f.write(log)
ok(re.search(r"collab page frame 40: shown 1 page invite .* invite ready ", log), "the page shows an invite with its code")
ok("collab page press tinvitecancel: done" in log, "Cancel invite was pressed")
ok(code == 0 and "imgui-error" not in log, "the page was drawn to its end, the app went on and quit in order (exit code %s)" % code)
ok(re.search(r"collab page frame 50: shown 1 page invite .* invite none .*tinvitecreate", log), "the invite is gone and the page offers a new one")
if bad:
    print(log[-3000:])
print("%d failed" % bad)
sys.exit(1 if bad else 0)
