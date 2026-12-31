#!/usr/bin/env python3
# Gridline - K-869: Space or Enter presses the control that has the focus, also when the key that moved the focus came in the same
# picture (a slow computer), and a question that is just opening takes no press for a button that does not show the focus yet.
# "Save changes?" pressed Don't save where Cancel or Save was meant, the export question wrote over the old file, a delete question
# deleted. Every case with the press 0, 1, 2 and 3 pictures after the key before it; real SDL events through --dev-input.
#   python3 k869_press_app.py <gridline-app> <song.gridline.json> <out dir>
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, SONG, OUT = sys.argv[1], *(os.path.abspath(p) for p in sys.argv[2:4])
BEFORE = open(SONG, "rb").read()
failures = []
KEYS = {"t": "#43", "s": "#44", "e": "#40", "m": "#225", "l": "#80", "x": "#76"}


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


class Run:
    """steps: "=Tts" keys in one picture (T down, t up: Tab, Space, Enter, shift M, Left, delete X), "+n" that many pictures later,
    "@name" the tree, "press <id>" the focus there and Enter, "!" a command in the same picture as the next step, anything else a command"""

    def __init__(self, tag, steps, files=()):
        self.d = d = os.path.join(OUT, re.sub(r"\W+", "_", tag))
        os.makedirs(os.path.join(d, "cfg", "gridline"))
        os.makedirs(os.path.join(d, "files"))
        with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
            f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
        self.song = os.path.join(d, "song.gridline.json")
        shutil.copy(SONG, self.song)
        for name in files:
            with open(os.path.join(d, "files", name), "w") as f:
                f.write("mine")
        lines, at, shift = ["5 toasts clear", "6 a11y tree on"], 30, False
        for s in steps:
            if s[0] == "=":
                for c in s[1:]:
                    shift = c == "M" or (shift and c != "m")
                    lines.append("%d sdlkey %s %s%s" % (at, KEYS[c.lower()], "down" if c.isupper() else "up", " shift" if shift else ""))
            elif s[0] == "+":
                at += int(s[1:])
            elif s[0] == "!":  # (and no picture after it)
                lines.append("%d %s" % (at, s[1:]))
            elif s[0] == "@":
                lines.append("%d a11y tree dump %s" % (at, os.path.join(d, s[1:] + ".tsv")))
                at += 3
            elif s.startswith("press "):
                lines += ["%d a11y tree focus %s" % (at, s[6:]), "%d sdlkey #40 down" % (at + 12), "%d sdlkey #40 up" % (at + 14)]
                at += 26
            else:
                lines.append("%d %s" % (at, s.replace("FILES", os.path.join(d, "files"))))
                at += 3
        lines.append("%d quit discard" % at)
        with open(os.path.join(d, "keys.txt"), "w") as f:
            f.write("\n".join(lines) + "\n")
        env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
                   GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_NO_NETWORK="1", GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"), HOME=os.path.join(d, "cfg"))
        r = subprocess.run([APP, self.song, "--hidden", "--no-draw", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900",
                            "--layout", "studio", "--frames", str(at + 40), "--dev-input", os.path.join(d, "keys.txt")],
                           env=env, capture_output=True, text=True, timeout=240)
        self.code = r.returncode

    def tree(self, name):
        p = os.path.join(self.d, name + ".tsv")
        rows = [l.rstrip("\n").split("\t") for l in open(p, encoding="utf-8")] if os.path.exists(p) else []
        return [r + [""] * (8 - len(r)) for r in rows if len(r) > 3]

    def question(self, name="after"):
        return [r for r in self.tree(name) if r[1].startswith(("##unsaved/", "##confirm/")) and r[2] == "button"]

    def focus(self, name):
        return [r[3] for r in self.tree(name) if "focused" in re.split(r"[ ,]", r[5]) and r[2] not in ("window", "pane", "app")]

    def rack(self, name="after"):
        return [r[3] for r in self.tree(name) if re.match(r"channelRack/row\[[^]]*\]/name$", r[1])]

    def files(self):
        out = {}
        for f in os.listdir(os.path.join(self.d, "files")):
            with open(os.path.join(self.d, "files", f), "rb") as h:
                out[f] = "mine" if h.read() == b"mine" else "new"
        return out

    # What became of the changed song
    def song_is(self):
        if open(self.song, "rb").read() != BEFORE:
            return "saved"
        if not self.tree("after"):
            return "LOST (closed without saving)"
        if self.question():
            return "asked"
        return "open" if len(self.rack()) == len(self.rack("was")) else "LOST (another project is open)"


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
pool = ThreadPoolExecutor(max(1, min(4, os.cpu_count() or 1)))
GAPS = (0, 1, 2, 3)


# Two keys, the second `gap` pictures after the first, both down together
def both(a, b, gap):
    return (["=" + a + b] if not gap else ["=" + a, "+%d" % gap, "=" + b]) + ["+2", "=" + a.lower() + b.lower(), "+9"]


TAB = ["=T", "+2", "=t", "+9"]
CLICKS = lambda gap: ["!sdldown 0", "!sdlup 0"] + (["+%d" % gap] if gap else []) + ["!sdldown 0", "!sdlup 0"]
CHANGE = ["press menuBar/patterns", "press menuBar/patterns/new", "@was"]
MENU = lambda row: ["press menuBar/file", "a11y tree focus menuBar/file/" + row, "+12"]
ASK = CHANGE + MENU("quit") + ["=E", "+2", "=e", "+16", "@asked"]
END = ["+24", "@after"]

# 1. "Save changes?": the buttons are Don't save, Cancel, Save, and it starts on Save.
CASES = [("Tab, Tab+Space", TAB, "T", "S", "open"), ("Tab, Tab+Enter", TAB, "T", "E", "open"), ("Shift+Tab+Space", ["=M", "+3"], "T", "S", "open"),
         ("Tab, Tab, Tab+Space", TAB + TAB, "T", "S", "saved"), ("Left+Enter", [], "L", "E", "open"), ("Left+Space", [], "L", "S", "open")]
jobs = []
for name, pre, a, b, want in CASES:
    for gap in GAPS:
        tag = "Save changes, %s, %d pictures between" % (name, gap)
        jobs.append((tag, want, pool.submit(Run, tag, ASK + pre + both(a, b, gap) + (["=m"] if "=M" in pre else []) + END)))
for tag, want, job in jobs:
    r = job.result()
    ok(r.code == 0 and r.focus("asked") == ["Save"] and r.song_is() == want, "%s: %s (%s)" % (tag, {"open": "Cancel", "saved": "Save"}[want], r.song_is()))

# 2. A second press while the question opens: never Don't save; the question is still there or the song is saved.
jobs = []
for row in ("quit", "new"):
    for key, name in (("E", "Enter"), ("S", "Space")):
        for gap in GAPS:
            tag = "%s by Enter, %s %d pictures later" % (row.capitalize(), name, gap)
            again = ["=Ee" + key + key.lower()] if not gap else ["=Ee", "+%d" % gap, "=" + key + key.lower()]
            jobs.append((tag, pool.submit(Run, tag, CHANGE + MENU(row) + again + END)))
for tag, job in jobs:
    r = job.result()
    ok(r.code == 0 and r.song_is() in ("asked", "saved"), "%s: nothing is lost (%s)" % (tag, r.song_is()))

# 3. The export question: Cancel, Replace, Keep both; it starts on Keep both.
EXPORT = ["mod ctrl 1", "key r", "mod ctrl 0", "+14", "press export/folder", "mod ctrl 1", "key a", "mod ctrl 0", "text FILES", "+14", "key kpenter", "+14"]
NAME = list(Run("export, nothing there", EXPORT + ["press export/render", "waitfor render-finished 60", "@after"]).files())
ok(len(NAME) == 1, "an export (%s)" % NAME)
jobs = []
for name, pre, a, b in (("Shift+Tab, Shift+Tab+Space", ["=M", "+3"] + TAB, "T", "S"), ("Left, Left+Enter", ["=L", "+2", "=l", "+9"], "L", "E"),
                        ("Left, Left+Space", ["=L", "+2", "=l", "+9"], "L", "S")):
    for gap in GAPS:
        tag = "Export over a file, %s, %d pictures between" % (name, gap)
        jobs.append((tag, pool.submit(Run, tag, EXPORT + ["press export/render", "@asked"] + pre + both(a, b, gap) + (["=m"] if "=M" in pre else []) +
                                      ["+20", "@after", "waitfor render-finished 3"], NAME)))
for tag, job in jobs:
    r = job.result()
    writes = any(t[1] == "renderprog" for t in r.tree("after"))
    ok(r.code == 0 and r.focus("asked") == ["Keep both"] and not r.question() and not writes and r.files() == {n: "mine" for n in NAME},
       "%s: Cancel, the old file stays (%s%s)" % (tag, r.files(), ", an export runs" if writes else ""))

# 4. Deleting two channels: Cancel, Delete; no focus until the first Tab, which goes to Cancel.
row = [r for r in Run("rack", ["@after"]).tree("after") if re.match(r"channelRack/row\[[^]]*\]/select$", r[1])][1]
x0, y0, x1, y1 = [int(float(v)) for v in row[7].split(",")]
TWO = ["mod ctrl 1", "sdlmove %d %d" % ((x0 + x1) // 2, (y0 + y1) // 2), "sdldown 0", "sdlup 0", "mod ctrl 0", "sdlmove 700 890", "@was", "mod shift 1", "key delete",
       "mod shift 0", "+16", "@asked"]
jobs = []
for name, pre, b, left in (("Tab, Tab, Tab+Space", TAB + TAB, "S", 0), ("Tab, Tab+Space", TAB, "S", 2), ("Tab+Enter", [], "E", 0), ("Tab, Tab+Enter", TAB, "E", 2)):
    for gap in GAPS:
        tag = "Delete two channels, %s, %d pictures between" % (name, gap)
        jobs.append((tag, left, pool.submit(Run, tag, TWO + pre + both("T", b, gap) + END)))
for tag, left, job in jobs:
    r = job.result()
    gone = len(r.rack("was")) - len(r.rack())
    ok(r.code == 0 and len(r.question("asked")) == 2 and not r.question() and gone == left, "%s: %s (%d gone)" % (tag, "Delete" if left else "Cancel", gone))

# 5. In a window: Tab goes on to a switch. The press reaches it once, also when it is held.
SETTINGS = ["press menuBar/options", "press menuBar/options/generalSettings", "@first"]
SETTINGS += ["press " + [r[1] for r in Run("settings", SETTINGS).tree("first") if r[1].startswith("settings/tab") and r[3] == "Accessibility"][0], "@page"]
switches = [r[1] for r in Run("page", SETTINGS).tree("page") if r[1].startswith("settings/") and r[2] == "checkbox" and "disabled" not in r[5]]
r = Run("before it", SETTINGS + ["a11y tree focus " + switches[0], "+12", "=M", "+3"] + TAB + ["=m", "+3", "@after"])
pair = [t[1] for t in r.tree("after") if t[1].startswith("settings/") and "focused" in re.split(r"[ ,]", t[5])][-1:] + switches[:1]
on = lambda r, name: [any(t[1] == i and "checked" in t[5].split() for t in r.tree(name)) for i in pair]
for key, name in (("S", "Space"), ("E", "Enter")):
    for gap in GAPS:
        r = Run("switch %s %d" % (name, gap), SETTINGS + ["a11y tree focus " + pair[0], "+12", "@was"] + both("T", key, gap)[:-3] + ["+12", "=t" + key.lower(), "+12", "@after"])
        was, got = on(r, "was"), on(r, "after")
        ok(r.code == 0 and len(set(pair)) == 2 and got == [was[0], not was[1]], "Settings, Tab+%s, held, %d pictures between: the switch after %s, once (%s, then %s)" % (name, gap, pair[0], was, got))

# 6. The mouse: the second click of a double click on the row that asks answers nothing.
at = Run("where", ["press menuBar/file", "@file"])
jobs = []
for name in ("quit", "new"):
    x0, y0, x1, y1 = [int(float(v)) for v in [r for r in at.tree("file") if r[1] == "menuBar/file/" + name][0][7].split(",")]
    for gap in GAPS:
        tag = "Double click on %s, %d pictures between" % (name, gap)
        jobs.append((tag, pool.submit(Run, tag, CHANGE + ["press menuBar/file", "sdlmove %d %d" % ((x0 + x1) // 2, (y0 + y1) // 2), "+6"] + CLICKS(gap) + END)))
for tag, job in jobs:
    r = job.result()
    ok(r.code == 0 and r.song_is() == "asked", "%s: the question stays (%s)" % (tag, r.song_is()))

print("%d failures" % len(failures))
sys.exit(1 if failures else 0)
