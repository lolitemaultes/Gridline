#!/usr/bin/env python3
# Gridline - K-552 in the real app: a text field of Gridline's that opens while a plugin's interface inside the
# window has the keyboard takes the keyboard from it. The in-tree CLAP test effect's interface (it draws nothing) is
# inside the main window; GRIDLINE_DEV_KEY_OWNER lets "plugwin dockkey 2" say its text field has the keyboard, as
# macOS does after a click on one.
#   F-1 the interface has the keyboard, no field of Gridline's open: what is typed is not Gridline's;
#   F-2 the command palette opens: what is typed goes into its search field.
#   python3 k552_field_app.py <gridline-app> <song.gridline.json> <clap bundle> <out dir>
import os
import re
import shutil
import subprocess
import sys

app, song, clap, out = sys.argv[1:5]
fails = checks = 0


def check(ok, what):
    global fails, checks
    checks += 1
    print(("ok - " if ok else "not ok - ") + what)
    if not ok:
        fails += 1


shutil.rmtree(out, ignore_errors=True)
os.makedirs(os.path.join(out, "home"))
shutil.copy(song, os.path.join(out, "song.gridline.json"))
script = os.path.join(out, "in.txt")
with open(script, "w") as f:
    f.write("10 junction scan clap %s\n14 plugwin pick 1 0 clap:org.gridline.test.gain\n40 plugwin info\n42 transport\n44 plugwin dockkey 2\n"
            "46 sdlkey #44 down\n47 sdlkey #44 up\n52 transport\n54 palette open\n60 sdltext gri\n66 palette state\n70 quit discard\n" % clap)
env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=out, HOME=os.path.join(out, "home"),
           GRIDLINE_TEST_GAIN_GUI="1", GRIDLINE_TEST_PLAIN_GUI="1", GRIDLINE_DEV_PLUGIN_WINDOWS="1", GRIDLINE_DEV_KEY_OWNER="1")
p = subprocess.run([app, os.path.join(out, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1280x800",
                    "--dev-input", script, "--plugin", "gl.patcher"], env=env, capture_output=True, text=True, timeout=200)
with open(os.path.join(out, "run.log"), "w") as f:
    f.write(p.stdout + "\n" + p.stderr)
if p.returncode == 0 and "dockkey 2 done" not in p.stdout:
    print("SKIP: no plugin interface inside the window on this system")
    sys.exit(77)
play = re.findall(r"transport frame (\d+): [^\n]*playing (\d)", p.stdout)
query = re.search(r"palette frame 66: open (\d)[^\n]*? query \[([^\]]*)\]", p.stdout)
check(p.returncode == 0 and len(play) == 2 and query is not None, "the app ran its script (exit %d; see run.log)" % p.returncode)
check(len(play) == 2 and play[1][1] == "0", "F-1: Space typed into the interface's text field does not start playback")
check(query is not None and query.group(1) == "1" and query.group(2) == "gri", "F-2: the palette opened: typed text goes into it (%s)" % (query.group(0)[:70] if query else "no state"))
print("1..%d" % checks)
sys.exit(1 if fails else 0)
