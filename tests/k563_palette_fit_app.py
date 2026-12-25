#!/usr/bin/env python3
# Gridline - K-563: the command palette at its narrowest (the smallest window, 960 x 600, at 200 %: 480 px wide),
# in the real app (hidden, isolated config and HOME, SDL's dummy audio driver):
#   1. in every language, in both layouts: each command's name is shown whole (LONG lists the ones that do not
#      fit, by their row, and may only shrink), and a place too long for its row is cut between its steps;
#   2. no two help rows read the same: the command's topic says its editor, a control of two engines says which
#      engine each topic is about (SAME lists the ones that still do, and may only shrink);
#   3. each of those rows opens its own topic;
#   4. a place shown in part is whole in the hint line on hover;
#   5. a renamed command is found by its old name, and the playlist's switches show their state.
#   python3 k563_palette_fit_app.py <gridline-app> <project.gridline.json> <out dir>
import collections
import os
import re
import shutil
import subprocess
import sys

APP, DEMO, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
LANGS = ["en", "de", "es", "fr", "ja", "pt_BR"]
LONG = set()
RENAMED = {  # command (or the row of a setting): the longer name it had
    "set:Integrations/Propose changes first": "Propose changes first (accept or discard each in the AI assistant panel)",
    "wave.warpMode": "Warp mode (audio clip editor, sampler, Kerf, pads, Loupe)",
    "playlist.loopMarkers": "Place loop: around the time selection, else a loop marker at the song position",
    "playlist.meterChange": "Add a meter change at the song position",
    "playlist.stretchResize": "Resizing audio clips stretches them (on / off)",
    "playlist.fades": "Show fade and volume handles on audio clips (on / off)",
    "playlist.zeroCross": "Audio clip edits land on zero crossings (on / off)",
    "playlist.sliceGrid": "Slice selected clips at the snap grid",
    "playlist.insertSpace": "Insert space at the time selection",
    "playlist.deleteSpace": "Delete the time selection's space",
    "playlist.uniqueCopy": "While Shift+dragging copies: make them unique (new patterns)",
    "piano.chordStamp": "Chord stamp: pick a chord to stamp",
    "rack.deleteStep": "Remove a step (over a step)",
    "rack.insertStep": "Insert a step (over a step)",
    "auto.cancel": "Close the tool / clear the selection",
    "notes.tick": "Tick or untick the task on the caret line (Notes page)",
    "notes.bold": "Bold (Notes page)",
    "notes.italic": "Italic (Notes page)",
    "notes.strike": "Strikethrough (Notes page)",
    "notes.highlight": "Highlight in the last colour (Notes page)",
    "notes.code": "Code (Notes page)",
    "notes.link": "Link (Notes page)",
    "notes.heading": "Heading (Notes page)",
    "notes.subheading": "Subheading (Notes page)",
    "notes.text": "Plain text line (Notes page)",
    "notes.numbered": "Numbered list (Notes page)",
    "notes.bullets": "Bullet list (Notes page)",
    "notes.checklist": "Checklist (Notes page)",
    "notes.insert": "Insert menu (Notes page)",
    "notes.time": "Time stamp at the song position (Notes page)",
    "notes.clear": "Clear formatting (Notes page)",
    "notes.mention": "Mention a track, pattern or marker (Notes page)",
    "playlist.cancelDrag": "Cancel the clip drag (copies, moves, resizes)",
    "piano.cancelDrag": "Cancel the note drag (copies, moves, resizes)",
}
SAME = {("Add channel", "Channel rack")}  # (name, place)
shutil.rmtree(OUT, ignore_errors=True)
failures = 0


def check(ok, what):
    global failures
    print(("ok - " if ok else "FAIL - ") + what)
    failures += 0 if ok else 1


def run(name, script, lang="en", layout="tracker", extra=()):
    d = os.path.join(OUT, name)
    for sub in ("cfg/gridline", "home"):
        os.makedirs(os.path.join(d, sub))
    open(os.path.join(d, "cfg/gridline/settings.json"), "w").write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    shutil.copyfile(DEMO, os.path.join(d, "song.gridline.json"))
    open(os.path.join(d, "input.txt"), "w").write(script)
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"), HOME=os.path.join(d, "home"), SDL_AUDIODRIVER="dummy",
               GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all")
    p = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--layout", layout,
                        "--lang", lang, "--dev-input", os.path.join(d, "input.txt"), *extra],
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300, text=True, errors="replace")
    open(os.path.join(d, "run.log"), "w").write(p.stdout)
    check(p.returncode == 0, "%s: the app ran (%d)" % (name, p.returncode))
    return p.stdout


# ---- 1. the narrowest palette (a screenshot run may be that small) ----
seen = set()
for lang in LANGS:
    for layout in ("tracker", "studio"):
        name = "%s_%s" % (lang, layout)
        o = run(name, "5 toasts clear\n10 palette open\n20 palette fit\n", lang, layout,
                ("--size", "480x900", "--frames", "30", "--screenshot", os.path.join(OUT, name + ".ppm")))
        m = re.search(r"palettefit\tcommands (\d+) width (\d+)\n", o)
        check(m is not None and int(m.group(1)) > 300 and int(m.group(2)) == 448, "%s: every command measured (%s)" % (name, m and m.groups()))
        # A place too long for its row loses whole steps; a last step that does not fit alone is left out.
        bad, helps = [], collections.defaultdict(list)
        for rid, label, path, place, note in re.findall(r"palettefit\trow\t([^\t\n]*)\t([^\t\n]*)\t([^\t\n]*)\t([^\t\n]*)\t([^\n]*)", o):
            steps = path.split(" > ")
            whole = [" > ".join(steps[k:]) for k in range(len(steps))] + [" > ".join(steps[:k]) for k in range(1, len(steps))] + [""]
            if place not in whole:
                bad.append((rid, place))
            if rid.startswith("help:"):
                helps[(label, place, note)].append(rid)
        check(not bad, "%s: places are whole or left out (%d not: %s)" % (name, len(bad), bad[:4]))
        same = [v for k, v in helps.items() if len(v) > 1 and set(v) != {"help:channelRack/add", "help:channelRack/addChannel"}]
        check(len(helps) > 5000 and not same, "%s: no two help rows read the same here (%d do: %s)" % (name, len(same), same[:6]))
        cut = {r: t for r, t in re.findall(r"palettefit\tcut\t([^\t\n]+)\t([^\n]*)", o)}
        seen |= set(cut)
        new = {r: t for r, t in cut.items() if r not in LONG}
        check(not new, "%s: names of commands and settings are whole (%d not: %s)" % (name, len(new), new))

check(LONG <= seen, "the list of long names is up to date (%s)" % (LONG - seen))

# ---- 2. help rows ----
o = run("help", "5 toasts clear\n10 palette dump\n", extra=("--size", "1440x900", "--frames", "20", "--screenshot", os.path.join(OUT, "help.ppm")))
notes = dict(re.findall(r"^NOTE\t([^\t\n]+)\t([^\n]*)", o, re.M))
rows = collections.defaultdict(list)
for line in o.splitlines():
    f = line.split("\t")
    if f[0] == "ROW" and f[1] == "help":
        rows[(f[5], f[7], notes.get(f[2], ""))].append(f[2][5:])
same = {(k[0], k[1]): v for k, v in rows.items() if len(v) > 1}
check(sum(len(v) for v in rows.values()) > 5000, "the help topics are listed (%d)" % sum(len(v) for v in rows.values()))
new = {k: v for k, v in same.items() if k not in SAME}
check(not new, "no two help rows read the same (%d do: %s)" % (len(new), new))
check(not SAME - set(same), "the list of the ones that do is up to date (%s)" % (SAME - set(same)))
check(("Draw tool", "Playlist > Command", "") in rows and ("Draw tool", "Piano roll > Command", "") in rows, "a command's topic says its editor")
wet = {k[2]: v for k, v in rows.items() if k[0] == "Wet" and k[1] == "Swirl"}
check(set(wet) == {"Only the Legacy engine uses it.", "Only the Reference engine uses it."}, "Wet in Swirl: a row for each engine (%s)" % wet)

# ---- 3. each opens its own topic ----
ids = [i for v in wet.values() for i in v] + ["cmd:playlist.toolDraw", "cmd:piano.toolDraw"]
script, f = "5 toasts clear\n", 10
for i in ids:
    script += "%d palette run help:%s\n%d helpwindow describe\n%d helpwindow close\n" % (f, i, f + 6, f + 8)
    f += 12
o = run("open", script + "%d quit discard\n" % f, extra=("--size", "1440x900"))
opened = re.findall(r"^helpwindow frame \d+: open .* topic (\S+)", o, re.M)
check([t.rstrip(",") for t in opened] == ids, "each row opens its own topic (%s)" % opened)

# ---- 4. a place shown in part is whole in the hint line on hover ----
script = "5 toasts clear\n10 palette open\n14 text wet swirl\n24 palette fit\n"
f = 30
for y in range(180, 580, 16):  # down the list, two stops a row
    script += "%d move 240 %d\n%d hint\n" % (f, y, f + 3)
    f += 5
o = run("hover", script, "de", extra=("--size", "480x900", "--frames", str(f + 4), "--screenshot", os.path.join(OUT, "hover.ppm")))
m = re.search(r"palettefit\trow\tset:Interface/Show hints for the control under the mouse\t[^\t]*\t([^\t]*)\t([^\t]*)\t", o)
check(m is not None and m.group(1) == "Einstellungen > Oberfl\u00e4che" and m.group(2) == "Oberfl\u00e4che", "a setting's row shows the end of its place (%s)" % (m and m.groups(),))
hints = re.findall(r"^hint[^\n]*", o, re.M)
check(any(h.endswith("Einstellungen > Oberfl\u00e4che") or "Einstellungen > Oberfl\u00e4che:" in h for h in hints), "hovering it shows the whole place in the hint line (%s)" % sorted(set(hints))[:4])

# ---- 5. renamed commands are found by the names they had; on / off commands show their state ----
script, f = "5 toasts clear\n10 palette dump\n14 palette run cmd:playlist.stretchResize\n50 palette open\n54 palette dump\n56 palette close\n", 60
for c, was in RENAMED.items():
    script += '%d palette open\n%d text "%s"\n%d palette state\n%d palette close\n' % (f, f + 3, was, f + 8, f + 10)
    f += 14
o = run("renamed", script + "%d quit discard\n" % f, layout="studio", extra=("--size", "1440x900"))
tops = re.findall(r"^palette frame \d+: open 1 .*? top (.*?) recent ", o, re.M)
check(len(tops) == len(RENAMED), "every old name was typed (%d)" % len(tops))
for (c, was), top in zip(RENAMED.items(), tops):
    row = c if c.startswith("set:") else "cmd:" + c
    check(top.split(" ;; ")[0] == row, "\"%s\" finds %s first (%s)" % (was, c, top[:80]))
    if row != c:
        check("help:cmd:" + c in top.split(" ;; "), "\"%s\" finds its help topic too (%s)" % (was, top[:120]))
ticks = [set(re.findall(r"^CHECKED\tcmd:(playlist\S+)", part, re.M)) for part in o.split("PALETTE BEGIN")[1:]]
check(len(ticks) == 2 and ticks[0] == {"playlist.fades"} and ticks[1] == {"playlist.fades", "playlist.stretchResize"},
      "the playlist's switches show their state (%s)" % ticks)

# ---- 6. the lit letters of a found name read on every row face, Dark and Light (4.5 to 1) ----
for theme in ("dark", "light"):
    script = "5 toasts clear\n10 palette open\n14 text \"versions\"\n"
    script += "".join("%d pos 700 %d\n%d palette drawn\n" % (20 + 4 * i, y, 22 + 4 * i) for i, y in enumerate(range(200, 640, 32)))
    o = run("ink_" + theme, script + "90 key down\n95 palette drawn\n100 quit discard\n", layout="studio", extra=("--size", "1440x900") + (("--light",) if theme == "light" else ()))
    ink = collections.defaultdict(list)
    for state, on, hit, name in re.findall(r"^paletteink\t(\w+)\t[^\t]*\t(\d)\t([\d.]+)\t[\d.]+\t([\d.]+)", o, re.M):
        if on == "1":
            ink[state].append((float(hit), float(name)))
    check("selected" in ink and "rest" in ink, "%s: rows selected and not were drawn (%s)" % (theme, sorted(ink)))
    for state, v in sorted(ink.items()):
        check(min(h for h, _ in v) >= 4.5, "%s: the lit letters read on a row that is %s (%.2f)" % (theme, state, min(h for h, _ in v)))
        check(min(n for _, n in v) >= 4.5, "%s: the name reads on a row that is %s (%.2f)" % (theme, state, min(n for _, n in v)))

print("%d failed" % failures)
sys.exit(1 if failures else 0)
