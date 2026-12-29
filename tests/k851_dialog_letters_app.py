#!/usr/bin/env python3
# Gridline - K-851 (issue 118): letters in the list of the Open / Save dialog. The app runs hidden (config folder and HOME of its own,
# SDL's dummy audio driver, Open project on a folder made here, typed characters through --dev-input). After each step: the chosen row,
# that it is in sight, and what a screen reader was told.
#   python3 k851_dialog_letters_app.py <gridline-app> <song> <out dir>
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
CTRL = "super" if sys.platform == "darwin" else "ctrl"
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


EXT = ".gridline.json"
FOLDERS = ["Samples", "Set 2"]
SONGS = ["1 Kick", "2 Bass", "10 Hat", "11 Snare", "Mix"] + ["Night %02d" % i for i in range(1, 31)] + ["Sketch", "Song", "SSL bus", "Zebra", "Ärger", "Äther", "Жук", "Жаба"]
shutil.rmtree(OUT, ignore_errors=True)
SHELF = os.path.join(OUT, "shelf")
for f in FOLDERS:
    os.makedirs(os.path.join(SHELF, f))
for s in SONGS:
    shutil.copy(SONG, os.path.join(SHELF, s + EXT))


# One run of the app for all parts, one after another. A part: (name, steps, a line before them or None); each begins with Mix chosen
# and more than a second after the last letter. A step: (what is typed, frames before the next one). Returns per part and step
# (chosen name where its row is in sight, focused name, what was said).
def run(tag, parts):
    steps = [x for _, xs, _ in parts for x in xs]
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
    lines = ["5 toasts clear", "6 a11y tree on", "10 mod %s 1" % CTRL, "11 key o", "12 mod %s 0" % CTRL, '30 filedialog go "%s"' % SHELF]
    fr = 60
    i = -1
    for part, xs, before in parts:
        lines.append('%d filedialog select "Mix%s"' % (fr, EXT))
        if before:
            lines.append("%d %s" % (fr + 6, before))
        lines.append("%d a11y tree say" % (fr + 60))
        fr += 70  # (more than a second: a new word)
        for typed, wait in xs:
            i += 1
            lines += ["%d text %s" % (fr, typed), "%d a11y tree dump %s" % (fr + 4, os.path.join(d, "%d.tsv" % i)), "%d a11y tree say" % (fr + 5), "%d a11y tree count" % (fr + 6)]
            fr += wait
    lines.append("%d quit discard" % fr)
    with open(os.path.join(d, "keys.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
               GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_NO_NETWORK="1", GRIDLINE_DEV_STILL="1", GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"), HOME=os.path.join(d, "cfg"))
    r = subprocess.run([APP, SONG, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--layout", "studio",
                        "--frames", str(fr + 30), "--dev-input", os.path.join(d, "keys.txt"), "--no-draw"], env=env, capture_output=True, text=True, encoding="utf-8", timeout=240)
    with open(os.path.join(d, "log"), "w", encoding="utf-8") as f:
        f.write(r.stdout + r.stderr)
    ok(r.returncode == 0, "%s: the app ran (%s)" % (tag, r.returncode))
    said = re.split(r"^A11Y_TREE nodes=.*$", r.stdout, flags=re.M)
    out = []
    for i in range(len(steps)):
        p = os.path.join(d, "%d.tsv" % i)
        rows = [l.rstrip("\n").split("\t") for l in open(p, encoding="utf-8")] if os.path.exists(p) else []
        rows = [x + [""] * (8 - len(x)) for x in rows if len(x) > 3 and "filedialog" in x[1]]
        chosen = [x for x in rows if x[2] == "listItem" and "selected" in x[5] and (x[3].endswith(EXT) or x[3] in FOLDERS)]
        name = chosen[0][3].replace(EXT, "") if chosen else ""
        focus = next((x[3].replace(EXT, "") for x in rows if "focused" in x[5].split() and x[2] != "window"), "")
        told = [m.replace(EXT, "") for m in re.findall(r"^A11Y_SAY \d+ polite (.*)$", said[i], re.M)][-1:] if i < len(said) else []
        out.append((name, focus, told[0] if told else ""))
    at, by = 0, {}
    for part, xs, _ in parts:
        by[part] = out[at:at + len(xs)]
        at += len(xs)
    return by


def names(rows):
    return [r[0] for r in rows]


FAST, SLOW = 10, 80  # frames of 16 ms on the app's own clock (GRIDLINE_DEV_STILL): within the second, after it
S = ["Samples", "Set 2", "Sketch", "Song", "SSL bus"]
parts = [
    ("fast", [("s", FAST)] * 6, None),
    ("slow", [("s", SLOW)] * 6, None),
    ("words", [("s", FAST), ("k", SLOW), ("s", FAST), ("s", FAST), ("l", SLOW), ("s", FAST), ("q", SLOW), ("z", FAST), ("z", FAST)], None),
    ("numbers", [("1", FAST), ("1", SLOW), ("1", SLOW), ("1", SLOW), ("2", SLOW)], None),
    ("letters", [("ä", FAST), ("Ä", SLOW), ("ж", FAST), ("Ж", FAST), ("ж", SLOW), ("жу", SLOW)], None),
]
all_ = run("keys", parts)
got = all_["fast"]
ok(names(got) == S + S[:1], "s pressed again and again goes from entry to entry, and round (%s)" % names(got))
ok([r[2] for r in got] == S + S[:1], "a screen reader hears each one (%s)" % [r[2] for r in got])
got = all_["slow"]
ok(names(got) == S + S[:1], "after more than a second it goes on as well (%s)" % names(got))
got = all_["words"]
ok(names(got)[1] == "Sketch", "another letter within the second makes a word: sk (%s)" % names(got)[1])
ok(names(got)[4] == "SSL bus", "ssl goes to the entry that starts so (%s)" % names(got)[4])
ok(names(got)[6] == names(got)[5] == "Samples", "a word nothing starts with leaves the choice (%s)" % names(got)[5:7])
ok(names(got)[7:] == ["Zebra", "Zebra"], "the only entry with its letter stays chosen, and is in sight (%s)" % names(got)[7:])
got = all_["numbers"]
ok(names(got)[1] == "11 Snare", "11 typed is the number 11 where an entry starts with it (%s)" % names(got)[1])
ok(names(got)[2:] == ["1 Kick", "10 Hat", "2 Bass"], "1 pressed slowly goes from entry to entry (%s)" % names(got)[2:])
got = all_["letters"]
ok(names(got)[:2] == ["Ärger", "Äther"], "names that begin with an umlaut, in either case (%s)" % names(got)[:2])
ok(sorted(names(got)[2:4]) == ["Жаба", "Жук"] and names(got)[4] == names(got)[2], "Cyrillic names (%s)" % names(got)[2:5])
ok(names(got)[5] == "Жук", "a Cyrillic word (%s)" % names(got)[5])
with open(os.path.join(OUT, "keys", "0.tsv"), encoding="utf-8") as f:
    row = next((l.split("\t")[1] for l in f if "\tlistItem\tSet 2\t" in l), "")
got = run("focus", [("focus", [("s", FAST), ("s", FAST)], "a11y tree focus %s" % row)])["focus"]
ok(row and [r[0] for r in got] == [r[1] for r in got] == S[:2], "the keyboard focus on a row goes along (%s)" % [r[:2] for r in got])
ok(not [r for r in got if r[2] in S], "and the name is not said twice (%s)" % [r[2] for r in got])
print("%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)
