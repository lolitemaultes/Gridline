#!/usr/bin/env python3
# Gridline - K-475: one press of Enter presses one thing, one Esc closes one thing. The Enter that chooses a menu row does not
# also press the main button of the dialog that row opens (an export started, a project was saved over, without the question
# being seen); the Enter that answers a question does not answer the one behind it; a held key does not go on to the next.
#   python3 k475_one_enter_app.py <gridline-app> <song.gridline.json> <out dir>
import os
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
fails = 0


def ok(cond, what):
    global fails
    print(("ok: " if cond else "FAIL: ") + what)
    fails += not cond


def tree(d, name):
    path = os.path.join(d, name + ".tsv")
    rows = [l.rstrip("\n").split("\t") for l in open(path, encoding="utf-8")] if os.path.exists(path) else []
    return [r + [""] * (8 - len(r)) for r in rows if len(r) > 3]


shutil.rmtree(OUT, ignore_errors=True)


def run(tag, args, steps, keep=None):
    """keep: a folder of an earlier run, gone on with"""
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, "gridline"), exist_ok=True)
    with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
    lines, at = ["6 a11y tree on"], 30
    for s in steps:
        if s[0] == "@":
            lines.append("%d a11y tree dump %s" % (at, os.path.join(d, s[1:] + ".tsv")))
            at += 3
        elif s[0] == "+":  # (time for a held key's repeats, or for a list to open)
            at += int(s[1:])
        else:
            lines.append("%d %s" % (at, s if " " in s else "key " + s))
            at += 12
    lines.append("%d quit discard" % at)
    script = os.path.join(d, "keys.txt")
    with open(script, "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_NO_NETWORK="1",
               GRIDLINE_CONFIG_HOME=d, HOME=d)
    r = subprocess.run([APP, *args, "--hidden", "--no-draw", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--dev-input", script,
                        "--frames", str(at + 40)], env=env, capture_output=True, text=True, timeout=280)
    ok(r.returncode == 0, "%s: the app ran (%s)" % (tag, r.returncode))
    return d


# (a notification goes by itself; the timeline is docked and stays)
wins = lambda rows: sorted(r[1] + "|" + r[3] for r in rows if r[0] == "1" and r[2] == "window" and r[1] not in ("##notifications", "Project history timeline"))
shows = lambda rows, name: any(name in w for w in wins(rows))
buttons = lambda rows, name: any(r[2] == "button" and r[3] == name for r in rows)


def to(*path):
    """the keys to a menu row, not yet pressed"""
    out, p = [], "menuBar"
    for k, part in enumerate(path):
        p += "/" + part
        out += ["a11y tree focus " + p] + (["enter"] if k < len(path) - 1 else [])
    return out


# 1. Every menu row that opens a dialog, with Enter, the keypad's Enter and Space (which never was a dialog's key): the same windows.
ROWS = [("file", r) for r in ("newFromLoopStarter", "open", "saveAs", "saveAsTemplate", "saveToANewProjectFolder", "versions", "locateMissingSamples",
                              "newCollaborativeProject", "openCollaborativeProject", "joinCollaborativeProject", "collaboration", "projectInfo")]
ROWS += [("file", "export", "renderToFile"), ("edit", "rename")]
ROWS += [("patterns", r) for r in ("rename", "renderPatternToFile", "renderAsAudioClip", "renderAndReplace")]
ROWS += [("view", "themeSettings"), ("options", "audioSettings"), ("options", "projectSettings"), ("options", "pluginManager"), ("options", "keyboardShortcuts"),
         ("tools", "loopStarter"), ("tools", "renderChannelToSampledInstrument"), ("help", "trackReceipt")]
KEYPAD = [("file", "saveAsTemplate"), ("file", "export", "renderToFile"), ("patterns", "renderPatternToFile"), ("tools", "loopStarter")]
seen = {}
for k in ("space", "enter", "kpenter"):
    rows, seen[k] = KEYPAD if k == "kpenter" else ROWS, {}
    for n in range(0, len(rows), 9):  # (nine rows a run)
        steps = []
        for r in rows[n:n + 9]:
            steps += to(*r) + [k, "+14", "@" + "-".join(r), "escape", "escape", "escape"]
        d = run("rows-%s-%d" % (k, n), [SONG], steps)
        seen[k].update((r, wins(tree(d, "-".join(r)))) for r in rows[n:n + 9])
base = set.intersection(*(set(w) for w in seen["space"].values()))
ok(all(set(w) - base for r, w in seen["space"].items() if r[-1] != "versions"), "every one of these rows opens a window (Versions: a docked one)")
for r in ROWS:
    want = [w for w in seen["space"][r] if w not in base]
    for k in ("enter", "kpenter") if r in KEYPAD else ("enter",):
        got = [w for w in seen[k][r] if w not in base]
        ok(got == want, "%s with %s: %s%s" % (" > ".join(r), k, want, "" if got == want else ", but " + str(got)))
d = run("rows-template", [SONG], to("file", "saveAsTemplate") + ["enter", "+20", "escape"])
ok(not [f for _, _, fs in os.walk(d) for f in fs if f.endswith(".gridline")], "Save as template with Enter, then Esc: no template is written")

# 2. A question before something is lost: the row that asks does not answer it.
song = os.path.join(OUT, "mine.gridline.json")
shutil.copy(SONG, song)
before = open(song, "rb").read()
CHANGE = to("patterns", "new") + ["enter", "+10"]
for k in ("space", "enter", "kpenter"):
    d = run("new-" + k, [song], CHANGE + to("file", "new") + [k, "+14", "@asked", "escape", "@after"])
    ok(buttons(tree(d, "asked"), "Don't save"), "New with unsaved changes, %s: it asks" % k)
    ok(open(song, "rb").read() == before, "New with unsaved changes, %s, then Esc: the project's file is as it was" % k)

# 3. The key held down goes on to nothing.
for k in ("enter", "kpenter"):
    d = run("held-" + k, [song], CHANGE + to("file", "new") + ["keyhold %s 1" % k, "+60", "@held", "keyhold %s 0" % k, "+5", "escape"])
    ok(buttons(tree(d, "held"), "Don't save"), "%s held on New: the question stays" % k)
    ok(open(song, "rb").read() == before, "%s held on New: the project's file is as it was" % k)
    d = run("held-export-" + k, [song], to("file", "export", "renderToFile") + ["keyhold %s 1" % k, "+60", "@held", "keyhold %s 0" % k, "+5", "escape"])
    ok(any(r[1].startswith("export/") and r[3] == "Render" for r in tree(d, "held")), "%s held on Render to file: the dialog waits" % k)

    there = os.path.join(OUT, "mine.gridline")
    shutil.copy(SONG, there)
    d = run("held-saveas-" + k, [song], to("file", "saveAs") + [k, "+20", "@open", "keyhold %s 1" % k, "+60", "@held", "keyhold %s 0" % k, "+5", "escape"])
    ok(shows(tree(d, "open"), "filedialog"), "Save as opens its dialog with %s" % k)
    ok(buttons(tree(d, "held"), "Replace"), "%s held on a name that is there already: it asks whether to replace it" % k)
    ok(open(there, "rb").read() == before, "%s held on a name that is there already: the file is as it was" % k)

# 4. What Enter did, it does: a dialog that is open takes the next press, also the one that ends a field.
for k in ("enter", "kpenter"):
    d = run("next-" + k, [song], CHANGE + to("file", "new") + [k, "+14", "@save", k, "+14", "@gone"])
    ok(any("focused" in r[5].split() and r[3] == "Save" for r in tree(d, "save")), "the focus is on Save")
    ok(open(song, "rb").read() != before, "the next %s on Save saves" % k)
    ok(not buttons(tree(d, "gone"), "Don't save"), "the next %s on Save closes the question" % k)
    shutil.copy(SONG, song)
    d = run("field-" + k, [SONG], to("file", "saveAsTemplate") + [k, "+14", "a11y tree focus j24savetpl/tname", "enter", "text Mine", k, "+14", "@gone"])
    made = [f for _, _, fs in os.walk(d) for f in fs if "Mine" in f]
    ok(len(made) == 1 and not shows(tree(d, "gone"), "Save as template"), "%s in the name's field ends the typing and saves the template (%s)" % (k, made))

    d = run("default-" + k, [song], CHANGE + ["escape", "escape", "mod ctrl 1", "n", "mod ctrl 0", "+10", "@asked", k, "+14", "@gone"])
    ok(buttons(tree(d, "asked"), "Don't save"), "Ctrl+N asks")
    ok(open(song, "rb").read() != before and not buttons(tree(d, "gone"), "Don't save"), "with no control focused, %s presses Save, the main button" % k)
    shutil.copy(SONG, song)

# 5. One Esc, one dialog: held down over a question in front of another dialog, it closes the question only.
d = run("held-escape", [song], CHANGE + to("file", "export", "renderToFile") + ["space", "+14", "mod ctrl 1", "n", "mod ctrl 0", "+10", "@asked", "keyhold escape 1", "+60", "@held", "keyhold escape 0"])
ok(buttons(tree(d, "asked"), "Don't save") and shows(tree(d, "asked"), "Export audio"), "the question stands in front of Export")
ok(not buttons(tree(d, "held"), "Don't save"), "Esc closes the question")
ok(shows(tree(d, "held"), "Export audio"), "Esc held down leaves Export open")

# 6. The command search: the Enter that takes a result does not press the dialog's button.
for word, name in (("render to file", "Export audio"), ("save as template", "Save as template")):
    d = run("search-" + name.split()[0].lower(), [SONG], to("view", "commandPalette") + ["enter", "+20", "text " + word, "+10", "enter", "+14", "@open", "escape"])
    ok(shows(tree(d, "open"), name), "command search, %s: %s opens (%s)" % (word, name, wins(tree(d, "open"))))

# 7. Dialogs ask keys::enterPressed(), which uses the press up; what reads the key itself is no dialog's button.
READS = {"Keys.cpp", "A11yKeys.cpp", "Dialogs.cpp", "SpeechUi.cpp", "Widgets.cpp", "PluginUI.cpp", "LfoUi.cpp", "ClipGridView.cpp", "TrackerPages.cpp", "CodeEdit.cpp"}
src = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "src")
found = {f for p, _, fs in os.walk(src) for f in fs if f.endswith((".cpp", ".inc", ".h")) and "IsKeyPressed(ImGuiKey_Enter" in open(os.path.join(p, f), encoding="utf-8").read()}
ok(found <= READS, "no other file reads Enter past keys::enterPressed() (%s)" % sorted(found - READS))

print("%d failures" % fails)
sys.exit(1 if fails else 0)
