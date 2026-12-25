#!/usr/bin/env python3
# Gridline - K-475: the plugin search of a picker while a screen reader listens (hidden app, isolated config folder and HOME, SDL's
# dummy audio driver, Studio, 1440x900). The accessibility tree reads the menus again every two seconds, unseen; that reading
# emptied the text typed in the open picker and the match that had the focus was gone. Here a word is typed, Down goes to the match and the
# keys rest for five seconds: the word and the focus stay, and Enter adds the instrument. The menu bar's own list of instruments in the
# tree stays whole meanwhile (its categories, not the matches). Then the other places that hold a word, a chosen row or a scrolled list
# (the Mixer's effect picker, the Browser, the command palette, Project info, a fader's value, an open list, Settings): each is left
# alone for 3.2 s and reads the same after.
# In three parts, which run by themselves: search (the first), places/0 and places/1 (every second one of the others).
#   python3 k475_plugin_search_app.py <gridline-app> <out dir> search|places/0|places/1
import os
import shutil
import subprocess
import sys

APP, OUT, PART = sys.argv[1:4]
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


shutil.rmtree(OUT, ignore_errors=True)
cfg = os.path.join(OUT, "cfg")
os.makedirs(os.path.join(cfg, "gridline"))
with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
    f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_SCREEN_READER="1",
           GRIDLINE_NO_NETWORK="1", GRIDLINE_CONFIG_HOME=cfg, HOME=cfg)

if PART == "search":
    SEARCH, PICK = "channelRack/menu[addch]/search", "channelRack/pick[#type:gl.plasma]"
    TYPED, DOWN, REST = 50, 60, range(70, 381, 10)  # frames of 16 ms
    lines = ["6 a11y tree on", "20 a11y tree focus channelRack/add", "30 key enter", "%d text plasma" % TYPED, "%d key down" % DOWN]
    lines += ["%d a11y tree dump %s" % (n, os.path.join(OUT, "%d.tsv" % n)) for n in REST]
    lines += ["385 key enter", "400 a11y tree dump " + os.path.join(OUT, "400.tsv"), "405 quit discard"]
    with open(os.path.join(OUT, "keys.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    r = subprocess.run([APP, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--dev-input",
                        os.path.join(OUT, "keys.txt"), "--frames", "430"], env=env, capture_output=True, text=True, timeout=240)
    ok(r.returncode == 0, "the app ran (%s)" % r.returncode)

    def tree(n):
        p = os.path.join(OUT, "%d.tsv" % n)
        rows = [l.rstrip("\n").split("\t") for l in open(p, encoding="utf-8")] if os.path.exists(p) else []
        return [r + [""] * (8 - len(r)) for r in rows if len(r) > 3]

    trees = {n: tree(n) for n in REST}
    lost = [n for n, t in trees.items() if not any(r[1] == SEARCH and r[4] == "plasma" for r in t)]
    ok(not lost, "the word stays in the search field for five seconds (gone at frames %s)" % lost[:3])
    off = [n for n, t in trees.items() if not any(r[1] == PICK and r[3] == "Plasma" and "focused" in r[5] for r in t)]
    ok(not off, "the match keeps the focus (without it at frames %s)" % off[:3])
    KINDS = {"Synth", "Sampler", "Drums"}
    cut = [n for n, t in trees.items() if not KINDS <= {r[3] for r in t if r[1].startswith("menuBar/add/instrumentChannel/")}]
    ok(not cut, "Add > Instrument channel keeps its categories in the tree (not at frames %s)" % cut[:3])
    after = tree(400)
    ok(any(r[1].startswith("channelRack/row[") and r[1].endswith("/name") and r[3] == "Plasma" for r in after), "Enter adds the instrument")
    ok(any("focused" in r[5] and r[1] == "channelRack/add" for r in after), "and the focus goes back to the button it came from")

# ---- nothing else that is being used changes while the menus are read: each place is left alone for 3.2 s
PLACES = [("the Mixer's effect picker", "", ["sdlat fxslotempty", "down 0", "up 0", "text comp",
                                             "a11y tree focus mixer/inspector/effects/slot[#slot:1]/menu[fxlist]/pick~2"], "comp"),
          ("the Mixer's effect picker, nothing typed", "mixer/", ["sdlat fxslotempty", "down 0", "up 0", "a11y tree focus mixer/inspector/effects/slot[#slot:1]/menu[fxlist]/empty"], None),
          ("the picker's own folders", "", ["a11y tree focus channelRack/add", "key enter", "key down", "key enter", "key down"], None),
          ("the Browser's search", "browser/", ["a11y tree focus browser/toolbar/search", "key enter", "text kick"], "kick"),
          ("the Browser scrolled, a row chosen", "browser/", ["a11y tree focus browser/tabs/tab[#tab:plugins]", "key enter", "move 120 300", "wheel -5", "key tab", "key tab"], None),
          ("the command palette", "", ["a11y tree focus menuBar/view", "key enter", "a11y tree press menuBar/view/commandPalette", "text export", "key down", "key down"], "export"),
          ("Project info's title", "projectInfo/", ["a11y tree focus menuBar/file", "key enter", "a11y tree press menuBar/file/projectInfo", "a11y tree focus projectInfo/title", "key enter", "text abc"], "abc"),
          ("a value typed for a fader", "", ["a11y tree focus channelRack/row[#channel:20]/volume", "key enter", "text 6"], None),
          ("a list opened, its third row", "", ["a11y tree focus channelRack/swingpreset", "key enter", "key down", "key down"], None),
          ("the Shortcuts page's search", "settings/", ["key f10", "a11y tree press settings/tab[#option:8]", "a11y tree focus settings/keysearch", "key enter", "text save"], "save")]
KEEP = ("announcements", "topBar/", "menuBar/", "##topbar", "mixer/strips/")  # (meters, the clock, each track's CPU; the menus themselves)


def place(n, name, prefix, steps, word):
    d = os.path.join(OUT, "place%d" % n)
    shutil.copytree(os.path.join(OUT, "fresh"), os.path.join(d, "cfg"))
    fr, lines = 15, ["5 toasts clear", "6 a11y tree on"]
    for step in steps:
        lines.append("%d %s" % (fr, step))
        fr += 12
    fr += 20
    lines += ["%d a11y tree dump %s" % (fr, os.path.join(d, "a.tsv")), "%d a11y tree dump %s" % (fr + 200, os.path.join(d, "b.tsv")), "%d quit discard" % (fr + 205)]
    with open(os.path.join(d, "keys.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    e = dict(env, GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"), HOME=os.path.join(d, "cfg"), GRIDLINE_REDUCED_MOTION="1")
    r = subprocess.run([APP, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--dev-input",
                        os.path.join(d, "keys.txt"), "--frames", str(fr + 230)], env=e, capture_output=True, text=True, timeout=240)
    trees = []
    for w in ("a.tsv", "b.tsv"):
        p = os.path.join(d, w)
        rows = [l.rstrip("\n").split("\t") for l in open(p, encoding="utf-8")] if os.path.exists(p) else []
        trees.append([x + [""] * (8 - len(x)) for x in rows if len(x) > 3 and not x[1].startswith(KEEP)])
    a, b = trees
    focus = [x[1] for x in a if "focused" in x[5] and x[2] not in ("window", "pane", "app")]
    ok(r.returncode == 0 and (any(x[4] == word for x in a) if word else focus and focus[-1].startswith(prefix)), "%s: in use (%s)" % (name, word or focus[-1:]))
    bare = [x[1] for x in a if x[2] not in ("window", "pane", "app") and "/menu[" in x[1] and not x[3].strip()]
    ok("picker" not in name or not bare, "%s: every row of it has a name (%s)" % (name, bare))
    ok(len(a) > 20 and a == b, "%s: the same after 3.2 s (%s)" % (name, [x[1:6] for x in b if x not in a][:3] + [x[1:6] for x in a if x not in b][:3]))


os.makedirs(os.path.join(OUT, "fresh", "gridline"))
with open(os.path.join(OUT, "fresh", "gridline", "settings.json"), "w") as f:
    f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
for n, p in enumerate(PLACES):
    if PART == "places/%d" % (n % 2):
        place(n, *p)
print("%d failures" % len(failures))
sys.exit(1 if failures else 0)
