#!/usr/bin/env python3
"""Gridline: K-475, a hidden run opens nothing on the computer it runs on.

Tests press buttons in hidden runs (the walk over the editors presses all of them). A button that opens a web page or a
folder must then only say the address: "Open reports folder" in Settings is pressed, with stand-ins for the programs
that open things first on PATH; the address is printed and no stand-in is called.

  python3 -I k475_hidden_opens_app.py <gridline-app> <song.gridline.json> <out dir>
"""
import os
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
fails = []


def ok(cond, name):
    print(("ok - " if cond else "not ok - ") + name)
    if not cond:
        fails.append(name)


shutil.rmtree(OUT, ignore_errors=True)
tools = os.path.join(OUT, "bin")
os.makedirs(tools)
shutil.copy(SONG, os.path.join(OUT, "song.gridline.json"))
called = os.path.join(OUT, "called")
for tool in ("xdg-open", "open", "gio", "gdbus", "dbus-send", "kde-open", "kde-open5", "kioclient", "kioclient5"):
    with open(os.path.join(tools, tool), "w", encoding="utf-8") as f:
        f.write('#!/bin/sh\nprintf "%s %s\\n" "${0##*/}" "$*" >> "' + called + '"\n')
    os.chmod(os.path.join(tools, tool), 0o755)
env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=OUT, HOME=OUT, PATH=tools + os.pathsep + os.environ.get("PATH", ""))


def run(tag, frames, script):
    tree, keys = os.path.join(OUT, tag + ".tsv"), os.path.join(OUT, tag + ".txt")
    with open(keys, "w", encoding="utf-8") as f:
        f.write(script)
    r = subprocess.run([APP, os.path.join(OUT, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x1600",
                        "--settings-size", "1200x1500", "--frames", str(frames), "--show", "settings:7", "--screenshot", os.path.join(OUT, tag + ".ppm"),
                        "--a11y-dump", tree, "--dev-input", keys], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120, check=False)
    with open(tree, encoding="utf-8") as f:
        return r.returncode, r.stdout.decode("utf-8", "replace"), [line.rstrip("\n").split("\t") for line in f if not line.startswith("#")]


rc, out, rows = run("look", 24, "2 toasts clear\n")
button = [r for r in rows if r[1] == "settings/openReportsFolder"]
ok(rc == 0 and len(button) == 1, "Settings shows the button")
if button:
    x0, y0, x1, y1 = (float(v) for v in button[0][7].split(","))
    at = "%d %d" % ((x0 + x1) / 2, (y0 + y1) / 2)
    rc, out, _ = run("press", 40, "2 toasts clear\n20 move %s\n22 down 0\n24 up 0\n" % at)
    ok(rc == 0 and "open url: file://" in out, "pressed in a hidden run, it says the folder's address")
    said = open(called, encoding="utf-8").read().strip() if os.path.exists(called) else ""
    ok(not said, "and opens nothing (%s)" % (said or "no call"))
sys.exit(1 if fails else 0)
