#!/usr/bin/env python3
# Gridline - K-475: a question that can lose work starts, by keyboard, on the button that keeps it. "Save changes?" starts on
# Save whichever way leads to it, so Enter and Enter again keeps the changes; a question that removes or replaces starts on Cancel,
# and Esc answers it once.
#   python3 k475_question_start_app.py <gridline-app> <song.gridline.json> <out dir>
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


def run(tag, args, steps, files={}, more={}):
    """files: put into the settings folder first, name to text; more: variables"""
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, "gridline"), exist_ok=True)
    with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
    for name, text in files.items():
        with open(os.path.join(d, name), "w") as f:
            f.write(text)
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
               GRIDLINE_CONFIG_HOME=d, HOME=d, **more)
    r = subprocess.run([APP, *args, "--hidden", "--no-draw", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--dev-input", script,
                        "--frames", str(at + 40)], env=env, capture_output=True, text=True, timeout=280)
    ok(r.returncode == 0, "%s: the app ran (%s)" % (tag, r.returncode))
    return d


shows = lambda rows, name: any(r[0] == "1" and name in r[1] for r in rows)
named = lambda rows, window, name: any(r[1].startswith(window + "/") and r[3] == name for r in rows)
focus = lambda rows: [r[3] for r in rows if "focused" in r[5].split() and r[2] not in ("window", "pane", "app")]


def to(*path):
    """the keys to a menu row, not yet pressed"""
    out, p = [], "menuBar"
    for k, part in enumerate(path):
        p += "/" + part
        out += ["a11y tree focus " + p] + (["enter"] if k < len(path) - 1 else [])
    return out


song, other = (os.path.join(OUT, n) for n in ("mine.gridline.json", "other.gridline.json"))
os.makedirs(OUT)
shutil.copy(SONG, song)
shutil.copy(SONG, other)
before = open(song, "rb").read()
CHANGE = to("patterns", "new") + ["enter", "+10"]
RECENT = "gridline/recent.txt"

# 1. Every way to the question about unsaved changes.
WAYS = {"New": to("file", "new"), "Quit": to("file", "quit"), "a recent project": None, "a template": None, "Open": to("file", "open")}
for way, keys in WAYS.items():
    tag = way.replace(" ", "")
    files = {}
    if way == "a recent project":
        keys, files = to("file", "openRecent") + ["enter", "+6", "down"], {RECENT: other + "\n"}
    elif way == "a template":
        keys = to("file", "newFromTemplate") + ["enter", "+6", "down"]
    d = run(tag, [song], CHANGE + keys + ["enter", "+16", "@asked", "tab", "@tab", "mod shift 1", "tab", "mod shift 0", "@back", "enter", "+20", "@saved"], files)
    t = tree(d, "asked")
    ok(named(t, "##unsaved", "Don't save"), "%s: it asks" % way)
    ok(focus(t) == ["Save"], "%s: the focus starts on Save (%s)" % (way, focus(t)))
    ok(focus(tree(d, "tab")) == ["Don't save"] and focus(tree(d, "back")) == ["Save"], "%s: Tab goes round the buttons" % way)
    ok(open(song, "rb").read() != before, "%s: Enter saves the changes" % way)
    shutil.copy(SONG, song)
d = run("cancel", [song], CHANGE + to("file", "new") + ["enter", "+16", "escape", "+10", "@after"])
ok(not named(tree(d, "after"), "##unsaved", "Save") and open(song, "rb").read() == before, "Esc still cancels: nothing saved")

# 2. Questions with no button that keeps anything but Cancel: they start there, and the next Enter changes nothing.
def module(path):
    """a .mod with two instruments, a sample each"""
    b = bytearray(1084)
    b[950], b[951], b[1080:1084] = 1, 127, b"M.K."
    for sh in (20, 50):
        b[sh:sh + 5], b[sh + 22], b[sh + 23], b[sh + 25] = b"pluck", 1, 144, 64
    with open(path, "wb") as f:
        f.write(b + bytes(1024) + bytes((100 if (i // 16) % 2 else 156) for i in range(1600)))


mod = os.path.join(OUT, "two.mod")
module(mod)
go = lambda path: ["a11y tree focus " + path, "enter", "+12"]
INS, FLEX = "channelSettings[#channel:19]", "channelSettings[#channel:57]"
ENTRY = lambda rows, n: [r[4] for r in rows if r[1] == "%s/samples/sample[#sample:%d]" % (INS, n)]
for what, args, keys, window, still in (
        ("Remove an entry's sample", [mod, "--layout", "studio", "--chan", "0"], ["+40"] + go(INS + "/remove"), "##tsaskremove", lambda t: ENTRY(t, 1) == ["pluck"]),
        ("Replace an entry with the range", [mod, "--layout", "studio", "--chan", "0"],
         ["+40"] + go(INS + "/duplicate") + go(INS + "/tools/selectAll") + go(INS + "/tools/toEntry") + ["down", "enter", "+12"], "##tsaskreplace", None),
        ("Convert to a Gridline instrument", [SONG, "--plugin", "gl.flex"], ["+20"] + go(FLEX + "/convertToGridlineInstrument"), "##flexconvert",
         lambda t: any(r[1] == FLEX + "/convertToGridlineInstrument" for r in t)),
        ("Assistants on other machines", [SONG], to("options", "generalSettings") + ["enter", "+12"] + go("settings/tab[#option:10]") + go("settings/mcplisten") +
         ["down", "down", "down", "enter", "+12"], "##mcplistenconfirm", lambda t: [r[4] for r in t if r[1] == "settings/mcplisten"] == ["This computer only"])):
    d = run(what.split()[0], args, keys + ["@asked", "enter", "+16", "@after"])
    t = tree(d, "asked")
    ok(shows(t, window), "%s: it asks" % what)
    ok(focus(t) == ["Cancel"], "%s: the focus starts on Cancel (%s)" % (what, focus(t)))
    ok(not shows(tree(d, "after"), window), "%s: Enter closes the question" % what)
    if still:
        ok(still(tree(d, "after")), "%s: and nothing is changed" % what)
    # K-767: one Esc is Cancel too, and the plugin's window behind it stays. (Closed by the editor behind its back, the Tracker's opened again.)
    d = run(what.split()[0] + "Esc", args, keys + ["@asked", "escape", "+16", "@after"])
    t, u = tree(d, "asked"), tree(d, "after")
    behind = "settings/" if window == "##mcplistenconfirm" else "channelSettings["
    ok(shows(t, window) and not shows(u, window), "%s: Esc closes the question" % what)
    ok(any(r[1].startswith(behind) for r in t) and any(r[1].startswith(behind) for r in u), "%s: what it asked over stays open" % what)
    if still:
        ok(still(u), "%s: Esc changes nothing" % what)

# 3. A tool's box in Loupe took Esc by that way only: it still closes. A list open in it closes alone, the box with the next Esc.
LOUPE = dict(args=[song, "--plugin", "gl.edison"], more={"GRIDLINE_EDISON_DEMO": "1", "GRIDLINE_EDISON_TOOL": "1"})
d = run("tool", steps=["+40", "@asked", "escape", "+16", "@after"], **LOUPE)
t, u = tree(d, "asked"), tree(d, "after")
ok(shows(t, "edtool") and not shows(u, "edtool"), "Loupe's tool box: Esc closes it")
ok(shows(u, "fxeditor"), "Loupe's tool box: Loupe stays open")
row = [r[7].split(",") for r in t if r[1].startswith("edtool/") and r[3].startswith("Stretch:")]
if row:
    x, y = (sum(int(float(v)) for v in row[0][k::2]) // 2 for k in (0, 1))
    d = run("toolList", steps=["+40", "move %d %d" % (x, y), "down 0", "up 0", "+10", "@list", "escape", "+16", "@box", "escape", "+16", "@after"], **LOUPE)
    listed = lambda name: [r[1] for r in tree(d, name) if r[0] == "1" and r[1] not in [q[1] for q in t]]
    ok(listed("list") and shows(tree(d, "box"), "edtool") and not listed("box"), "a list in it: the first Esc closes the list alone (%s)" % listed("list"))
    ok(not shows(tree(d, "after"), "edtool"), "a list in it: the second Esc closes the box")
else:
    ok(False, "the box shows its lists")

print("%d failures" % fails)
sys.exit(1 if fails else 0)
