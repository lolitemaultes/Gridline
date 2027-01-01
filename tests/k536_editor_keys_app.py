#!/usr/bin/env python3
# Gridline - K-536: plugin editors by keyboard, in the real app. An editor's own dials, value bars and faders took the
# keyboard focus but no key moved them (only ui::Knob did), and in a list opened with Enter the arrows went to the
# control behind it.
#   1. dials, a fader and a value bar of three plugins: Up / Down one step, Page Down more, Delete the default;
#      the presses of one key are one undo step;
#   2. a list: Enter opens it, Down and Enter pick, the controls behind it keep their values;
#   3. Esc closes the list and its control keeps the focus; a second Esc leaves.
#   python3 k536_editor_keys_app.py <gridline-app> <song.gridline.json> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

app, song, out = sys.argv[1:4]
fails = checks = 0


def check(ok, what):
    global fails, checks
    checks += 1
    print(("ok - " if ok else "not ok - ") + what)
    fails += not ok


def run(tag, plugin, steps):
    d = os.path.join(out, tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "home"))
    shutil.copy(song, os.path.join(d, "song.gridline.json"))
    fr, lines = 4, []
    for s, wait in steps:
        lines.append("%d %s" % (fr, s.replace("@", d + "/")))
        fr += wait
    lines.append("%d quit discard" % (fr + 4))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_SCREEN_READER="1",
               GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"))
    p = subprocess.run([app, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1600x1000",
                        "--plugin", plugin, "--dev-input", os.path.join(d, "in.txt")], env=env, capture_output=True, text=True, timeout=300)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(p.stdout + "\n" + p.stderr)
    check(p.returncode == 0, "%s: the app ran its script (exit %d)" % (tag, p.returncode))
    return d, p.stdout


def params(path, plugin):  # every parameter list of that plugin in the song
    got = []

    def walk(v):
        if isinstance(v, dict):
            if v.get("type") == plugin and isinstance(v.get("params"), list):
                got.append(v["params"])
            for x in v.values():
                walk(x)
        elif isinstance(v, list):
            for x in v:
                walk(x)

    walk(json.load(open(path)))
    return got


def nodes(path):
    return [l.rstrip("\n").split("\t") for l in open(path, encoding="utf-8") if not l.startswith("#")]


CASES = (("gl.eq", "Parametric EQ", "band2Gain", "fader"), ("gl.eq", "Parametric EQ", "band3Freq", "dial"), ("gl.fm", "FM Synth", None, "dial"),
         ("gl.delay", "Tracer", None, "dial"))
for plugin, name, want, kind in CASES:
    d, _ = run("find", plugin, [("a11y tree on", 12), ("a11y tree dump @t.tsv", 4)])
    all_ = [n for n in nodes(d + "/t.tsv") if "/params/" in n[1]]
    ids = [n[1] for n in all_ if n[2] == "slider" and (want is None or n[1].endswith("/" + want))]
    check(bool(ids), "%s: it has a %s to turn (%d)" % (name, kind, len(ids)))
    if not ids:
        continue
    one = ids[0]
    tag = "%s_%s" % (plugin, one.rsplit("/", 1)[-1])
    d, log = run(tag, plugin, [("a11y tree on", 12), ("save @0.json", 6), ("a11y tree focus " + one, 8), ("dump", 2), ("key up", 6), ("save @1.json", 6), ("dump", 2), ("key down", 6),
                               ("key down", 6), ("save @2.json", 6), ("key pagedown", 6), ("save @3.json", 6), ("key delete", 6), ("save @4.json", 6), ("a11y state", 2)])
    what = "%s, %s" % (name, one.rsplit("/", 1)[-1])
    v = [params("%s/%d.json" % (d, i), plugin) for i in range(5)]
    at = [(i, k) for i, a in enumerate(v[0]) for k in range(len(a)) if any(v[j][i][k] != a[k] for j in range(1, 5))]
    check(len(at) == 1, "%s: the keys move it and nothing else (%s)" % (what, at))
    undo = [int(m) for m in re.findall(r"dump frame \d+: .*undo (\d+)", log)]
    check(len(undo) == 2 and undo[1] == undo[0] + 1, "%s: one press is one undo step (%s)" % (what, undo))
    if len(at) == 1:
        i, k = at[0]
        x = [v[j][i][k] for j in range(5)]
        check(x[1] >= x[0] and x[2] < x[1] and x[3] <= x[2], "%s: Up raises it, Down lowers it, Page Down more (%s)" % (what, x))
    check(re.search(r"A11Y_STATE on=1 ", log) is not None, "%s: it keeps the focus" % what)

LIST = "/params/linearPhase"
d, _ = run("find", "gl.eq", [("a11y tree on", 12), ("a11y tree dump @t.tsv", 4)])
ids = [n[1] for n in nodes(d + "/t.tsv") if n[1].endswith(LIST)]
check(len(ids) == 1, "Parametric EQ: its Linear phase list (%s)" % ids)
if ids:
    d, log = run("list", "gl.eq", [("a11y tree on", 12), ("save @0.json", 6), ("a11y tree focus " + ids[0], 8), ("a11y state", 2), ("key enter", 8), ("key down", 6), ("key down", 6), ("key enter", 8),
                                   ("save @1.json", 6), ("a11y state", 2), ("key enter", 8), ("key escape", 8), ("a11y state", 2), ("key escape", 8), ("a11y state", 2)])
    a, b = params(d + "/0.json", "gl.eq"), params(d + "/1.json", "gl.eq")
    moved = [(k, x, y) for p, q in zip(a, b) for k, (x, y) in enumerate(zip(p, q)) if x != y]
    check(len(moved) == 1 and moved[0][2] > moved[0][1], "list: Enter, Down, Down, Enter picks in it and moves nothing behind it (%s)" % moved)
    st = re.findall(r"A11Y_STATE on=(\d) pane=.*? item=(\d+)", log)
    check(len(st) == 4 and st[1] == st[0], "list: after the pick its control has the focus (%s)" % st)
    check(len(st) == 4 and st[2] == st[0], "list: after Esc its control has the focus")
    check(len(st) == 4 and st[3][0] == "0", "list: a second Esc leaves")

print("1..%d" % checks)
sys.exit(1 if fails else 0)
