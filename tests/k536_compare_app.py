#!/usr/bin/env python3
# Gridline - K-536 / K-562: the header's A | B switch (one joined switch since 0.8.0) in the real app, by keyboard:
#   1. an installed plugin: B and back to A brings its state back as it was, not as the project last heard of it
#      (the in-tree CLAP test synth counts its notes in its state and never says so);
#   2. a Junction: the side in use is the marked one, each side keeps its own values;
#   3. the Parametric EQ in a Device chain card: its menu's Compare flips the same two states, so its window, opened
#      afterwards, marks B.
#   python3 k536_compare_app.py <gridline-app> <song.gridline.json> <clap bundle> <out dir>
import base64
import json
import os
import re
import shutil
import struct
import subprocess
import sys

app, song, clap, out = sys.argv[1:5]
fails = checks = 0


def check(ok, what):
    global fails, checks
    checks += 1
    print(("ok - " if ok else "not ok - ") + what)
    fails += not ok


def notes_in(path):  # the synth's state: gain, wave, mode (doubles), notes (int32); -1: not there
    best = -1
    for s in re.findall(r'"(?:\w+:)?((?:[A-Za-z0-9+/]{4})+(?:[A-Za-z0-9+/]{2}==|[A-Za-z0-9+/]{3}=)?)"', open(path).read()):
        raw = base64.b64decode(s)
        for at in range(0, len(raw) - 27):
            g, w, m, n = struct.unpack("<dddi", raw[at:at + 28])
            if g == 0.5 and w == 0 and m == 0 and 0 <= n < 1000:
                best = max(best, n)
    return best


def run(tag, steps, *args):
    d = os.path.join(out, tag)
    os.makedirs(os.path.join(d, "home"))
    shutil.copy(song, os.path.join(d, "song.gridline.json"))
    fr, lines = 4, []
    for s in steps:
        s, wait = s if isinstance(s, tuple) else (s, 8)
        lines.append("%d %s" % (fr, s.replace("@", d + "/")))
        fr += wait
    lines.append("%d quit discard" % (fr + 6))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_CONFIG_HOME=d,
               HOME=os.path.join(d, "home"))
    p = subprocess.run([app, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1600x1000",
                        "--dev-input", os.path.join(d, "in.txt"), *args], env=env, capture_output=True, text=True, timeout=300)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(p.stdout + "\n" + p.stderr)
    check(p.returncode == 0, "%s: the app ran its script (exit %d)" % (tag, p.returncode))
    return d, p.stdout


def marked(path):  # which of A and B the tree calls pressed
    got = []
    for l in open(path, encoding="utf-8"):
        c = l.rstrip("\n").split("\t")
        if len(c) > 6 and c[3] in ("A", "B") and c[6].startswith("Compare: state") and "pressed" in c[5].split():
            got.append(c[3])
    return got


def press(ident):
    return [("a11y tree focus " + ident, 8), ("key space", 10)]


shutil.rmtree(out, ignore_errors=True)

play = [x for _ in range(3) for x in (("noteon 0 60", 2), ("noteoff 0 60", 4))]
with open(song) as f:
    data = json.load(f)
first, INSERT = data["channels"][0]["id"], 1
CH = "channelSettings[#channel:%d]/" % first
OPEN = [("plugwin scan clap " + clap, 6), ("plugwin inst 0 clap:org.gridline.test.synth", 30), ("a11y tree on", 10)]
d, log = run("installed", OPEN + press(CH + "copyab") + play
             + press(CH + "b") + [("a11y tree dump @b.tsv", 4), ("savepreset other", 8)] + press(CH + "a") + [("a11y tree dump @a.tsv", 4), ("savepreset back", 8)], "--layout", "tracker")
n = {}
for root, _, files in os.walk(d):
    for name in files:
        if name in ("other.json", "back.json"):
            n[name[:-5]] = notes_in(os.path.join(root, name))
check(n.get("other") == 0, "installed: three notes played, then B: the state from before them (%s)" % n)
check(marked(d + "/b.tsv") == ["B"] and marked(d + "/a.tsv") == ["A"], "installed: the side in use is the marked one")
check(n.get("back") == 3, "installed: B and back to A: its state is as it was (%s)" % n)


def junction_values(path):
    return next(c for c in json.load(open(path))["channels"] if c["id"] == JID)["plugin"]


d, log = run("junction", [("a11y tree on", 12), ("a11y tree dump @0.tsv", 4)], "--plugin", "gl.patcher")
ids = [l.split("\t")[1] for l in open(d + "/0.tsv", encoding="utf-8") if re.search(r"\tchannelSettings\[#channel:\d+\]/b\t", l)]
check(len(ids) == 1, "junction: it has one A | B switch (%s)" % ids)
if ids:
    J, JID = ids[0][:-1], int(re.search(r":(\d+)", ids[0]).group(1))
    box = next(l.split("\t")[7].split(",") for l in open(d + "/0.tsv", encoding="utf-8") if "\t" + J + "params/output\t" in l)
    mid = ((int(box[0]) + int(box[2])) // 2, (int(box[1]) + int(box[3])) // 2)
    shutil.rmtree(d)
    d, log = run("junction", [("a11y tree on", 12), "save @s0.json"] + [("move %d %d" % mid, 4), ("wheel -1", 6), ("wheel -1", 10)] + ["save @s1.json"] + press(J + "b")
                 + ["save @s2.json", ("a11y tree dump @b.tsv", 4)] + press(J + "a") + ["save @s3.json", ("a11y tree dump @a.tsv", 4)], "--plugin", "gl.patcher")
    v = [junction_values("%s/s%d.json" % (d, i)) for i in range(4)]
    check(v[0] != v[1], "junction: its Output knob was turned")
    check(v[2] == v[0] and v[3] == v[1], "junction: B has the state before, A the turned one")
    check(marked(d + "/b.tsv") == ["B"] and marked(d + "/a.tsv") == ["A"], "junction: the side in use is the marked one")

CHAIN = ["layout open Device chain", "parts chain add gl.eq", ("a11y tree on", 14)]
d, log = run("chain", CHAIN + [("a11y tree dump @0.tsv", 4)])
ident = {}  # name -> id of each control of the Device chain
for l in open(d + "/0.tsv", encoding="utf-8"):
    c = l.rstrip("\n").split("\t")
    if len(c) > 3 and c[1].startswith("deviceChain/"):
        ident.setdefault(c[3], c[1])
        ident.setdefault(c[6], c[1])
MENU, GAIN = ident.get("Parametric EQ: Device menu"), ident.get("Band 2 gain")
check(MENU and GAIN, "chain: the equalizer's card has its menu and its second band's gain (%s, %s)" % (MENU, GAIN))
shutil.rmtree(d)
COMPARE = press(MENU or "none") + [("a11y tree focus deviceChain/menu[devmenu]/compare", 8), ("key right", 12)]  # (opens on Switch to B)
d, log = run("chain", CHAIN + COMPARE + [("key down", 6), ("key space", 12), ("a11y tree focus " + (GAIN or "none"), 8), "save @s0.json", ("key pageup", 10), "save @s1.json"]
             + COMPARE + [("key space", 12), "save @s2.json", ("fxopen %d 0" % INSERT, 14), ("a11y tree dump @b.tsv", 4)])
check("focus not found" not in log, "chain: every control of the script was there")
v = []
for i in range(3):
    mix = json.load(open("%s/s%d.json" % (d, i)))["mixer"]
    v.append(next((s["plugin"]["params"] for t in mix for s in t["slots"] if s.get("plugin", {}).get("type") == "gl.eq"), None))
check(None not in v and v[0] != v[1], "chain: the equalizer's second band was turned")
check(v[2] == v[0], "chain: Compare, Switch to B brings the state before")
check(marked(d + "/b.tsv") == ["B"], "chain: its window marks B (%s)" % marked(d + "/b.tsv"))

print("1..%d" % checks)
sys.exit(1 if fails else 0)
