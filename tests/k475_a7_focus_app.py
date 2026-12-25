#!/usr/bin/env python3
# Gridline - K-475 A7b: one focus in the accessibility tree. While keyboard control focus is on, the focused control
# and pane are the keyboard model's (a11ykeys), never also a control ImGui's own navigation left behind in another
# pane (a screen reader shows one focus and follows it). The app runs hidden (isolated config folder and HOME, SDL's
# dummy audio driver, Studio, 1440x900):
#  * Ctrl+F6 three times and Tab to a knob: the Channel rack and its Swing knob are focused, nothing else;
#  * a screen reader's focus request for the Metronome (dev input `a11y tree focus topBar/metronome`, the same path
#    as the bridge's): the top bar and the Metronome, and nothing in the Channel rack (ImGui's own navigation either:
#    its keys would press what it holds);
#  * Ctrl+Shift+F6 twice from the Channel rack (the Browser, then the top bar): the top bar and one control in it (its
#    menu bar's first menu), not the Browser ImGui's navigation was last in.
#   python3 k475_a7_focus_app.py <gridline-app> <song> <out dir>
import os
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


def run(tag, steps):
    d = os.path.join(OUT, tag)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
    shutil.copy(SONG, os.path.join(d, "song.gridline.json"))
    lines, fr = [], 4
    for _ in range(3):  # Ctrl+F6 three times: the top bar, the Browser, the Channel rack
        lines += ["%d mod ctrl 1" % fr, "%d key f6" % (fr + 1), "%d mod ctrl 0" % (fr + 2)]
        fr += 6
    lines += ["%d a11y tabknob" % (fr + 4), "%d a11y tree on" % (fr + 6)]
    fr += 10
    for s in steps:
        if s == "back":  # Ctrl+Shift+F6
            lines += ["%d mod ctrl 1" % fr, "%d mod shift 1" % (fr + 1), "%d key f6" % (fr + 2), "%d mod shift 0" % (fr + 3), "%d mod ctrl 0" % (fr + 4)]
            fr += 8
        else:
            lines.append("%d %s" % (fr, s))
            fr += 4
    dump = os.path.join(d, "tree.tsv")
    lines += ["%d a11y state" % (fr + 6), "%d a11y tree dump %s" % (fr + 8, dump), "%d quit discard" % (fr + 10)]
    with open(os.path.join(d, "keys.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
               GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_CONFIG_HOME=cfg, HOME=cfg)
    r = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900",
                        "--layout", "studio", "--frames", str(fr + 20), "--dev-input", os.path.join(d, "keys.txt")],
                       env=env, capture_output=True, text=True, timeout=300)
    ok(r.returncode == 0 and os.path.exists(dump), "%s: the app ran and dumped its tree (%s)" % (tag, r.returncode))
    if not os.path.exists(dump):
        return [], r.stdout
    with open(dump, encoding="utf-8") as f:
        rows = [l.rstrip("\n").split("\t") for l in f if not l.startswith("#")]
    return [(c[1], c[2]) for c in rows if len(c) > 5 and "focused" in c[5].split()], r.stdout


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)

focused, out = run("knob", [])
ok(focused == [("Channel rack", "window"), ("channelRack/swing", "slider")], "Tab to a knob: the Channel rack and Swing, nothing else %s" % focused)

focused, out = run("reader", ["a11y tree focus topBar/metronome"])
ok("A11Y_TREE focus ok" in out, "the focus request found the Metronome")
ok(focused == [("##topbar", "window"), ("topBar/metronome", "toggle")], "a reader's focus request: the top bar and the Metronome, nothing else %s" % focused)
st = [l for l in out.splitlines() if l.startswith("A11Y_STATE")]
nav = st[-1].split("nav=")[-1] if st and "nav=" in st[-1] else "?"
item = st[-1].split("item=")[1].split()[0] if st and "item=" in st[-1] else "?"
ok(nav in ("0", item), "and ImGui's navigation holds nothing in another pane (%s)" % (st[-1] if st else "no state"))

focused, out = run("keys", ["back", "back"])
ctrls = [f for f in focused if f[1] != "window"]
ok([f for f in focused if f[1] == "window"] == [("##topbar", "window")] and len(ctrls) == 1,
   "Ctrl+Shift+F6 to the top bar: the top bar and one of its controls, nothing else %s" % focused)

if failures:
    print("FAILED: %d" % len(failures))
    sys.exit(1)
print("all passed")
