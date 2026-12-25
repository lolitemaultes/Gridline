#!/usr/bin/env python3
# Gridline - K-646: "New folder" as a button in the Browser, in the real app (hidden, isolated config and HOME), by real clicks and keys:
#   - right of "Add folder...", before the refresh button, with the same gaps; all three and the indexing counter fit at the Browser's
#     smallest width in every language, in the Tracker look too;
#   - its hint names the place: the folder tab shown, else the folder clicked last or the selected file's folder;
#   - with no such place a menu asks: the user's folders, Gridline's own, "Add folder..." last;
#   - the folder is made and opened, its name field has the keys; Esc takes back the one just made while it is empty, and only that;
#   - in the Tracker look the tooltip stands above the row, over the outline of the window with the keys;
#   - an empty folder shows "This folder is empty" with the same button.
#   k646_browser_folder_app.py <gridline-app> <song.gridline.json> <assets/i18n> <out dir>
import glob
import json
import os
import re
import shutil
import subprocess
import sys

APP, DEMO, I18N, OUT = sys.argv[1:5]
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT + "/song")
shutil.copy(DEMO, OUT + "/song/song.gridline.json")  # (a copy: Gridline's own folders are made beside the song)
DEMO = OUT + "/song/song.gridline.json"
SOUND = os.path.join(os.path.dirname(I18N), "sounds", "classic", "open.wav")
failed = 0


def check(cond, name):
    global failed
    failed += 0 if cond else 1
    print(("ok - " if cond else "FAIL - ") + name, flush=True)


def fresh(tag):
    """The case's own library: Loops with a sound and an empty folder, Shots with a sound; Elsewhere is not in the browser."""
    lib = f"{OUT}/{tag}.lib"
    for d in ("Loops/Empty", "Shots", "Elsewhere"):
        os.makedirs(f"{lib}/{d}")
    for f in ("Loops/A loop.wav", "Shots/A shot.wav", "Elsewhere/Other.wav"):
        shutil.copy(SOUND, f"{lib}/{f}")
    return lib


def run(tag, lib, script, folders=("Loops", "Shots"), size=(1440, 900), scale=1, layout="studio", theme="dark", lang="en", tabs=()):
    """The script's lines at rising frames ("@N" waits N frames); the a11y rows of every "look" by its number, and the output."""
    cfg = f"{OUT}/cfg_{tag}"
    os.makedirs(cfg + "/gridline")
    with open(cfg + "/gridline/settings.json", "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": layout, "theme.mode": theme, "ui.darkTheme": theme == "dark", "ui.language": lang}}, f)
    with open(cfg + "/gridline/browser-folders.txt", "w") as f:
        f.write("".join(f"{lib}/{d}\n" for d in folders))
    at, text, looks = 10, "4 toasts clear\n5 layout open Browser\n6 a11y tree on\n7 browser tab 3\n", 0
    for line in script:
        if line.startswith("@"):
            at += int(line[1:])
            continue
        if line == "look":
            line, looks = f"a11y tree dump {OUT}/{tag}.{looks}.tree", looks + 1
        text += f"{at} {line}\n"
        at += 3
    with open(f"{OUT}/{tag}.txt", "w") as f:
        f.write(text)
    env = dict(os.environ, HOME=cfg, XDG_DATA_HOME=cfg + "/xdg", GRIDLINE_CONFIG_HOME=cfg, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_LANG=lang)
    p = subprocess.run([APP, DEMO, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", f"{size[0] * scale}x{size[1] * scale}", "--ui-scale", str(scale), "--frames", str(at + 4),
                        "--dev-input", f"{OUT}/{tag}.txt"], env=env, capture_output=True, text=True, timeout=600)
    with open(f"{OUT}/{tag}.out", "w") as f:
        f.write(p.stdout + "\n---- stderr ----\n" + p.stderr)
    if p.returncode:
        sys.exit(f"FAIL - {tag}: gridline-app ended with {p.returncode}\n{p.stderr[-2000:]}")
    trees = []
    for k in range(looks):
        with open(f"{OUT}/{tag}.{k}.tree") as f:
            trees.append([r.rstrip("\n").split("\t") for r in f])
    return trees, p.stdout


def box(tree, path):
    for r in tree:
        if len(r) > 4 and r[1] == path:
            return [float(v) for v in r[-1].split(",")]
    return None


def row(tree, text):
    """A drawn row by its shown name."""
    for r in tree:
        if len(r) > 4 and r[1].startswith("browser/tree/") and text in r:
            return [float(v) for v in r[-1].split(",")]
    return None


def click(b):
    return [f"move {(b[0] + b[2]) / 2} {(b[1] + b[3]) / 2}", "down 0", "up 0"]


def right(b):
    return [f"move {(b[0] + b[2]) / 2} {(b[1] + b[3]) / 2}", "down 1", "up 1"]


def listing(d):
    return sorted(os.listdir(d))


BUTTON = "browser/newFolder"
places = lambda out: re.findall(r'^browserfooter frame \d+: right \S+ width \S+ place "(.*)"$', out, re.M)
renaming = lambda out: re.findall(r'^browserstate frame \d+: renaming "(.*?)"', out, re.M)

# The button, its place in the row and what it says before anything was clicked.
lib = fresh("rest")
(tree,), out = run("rest", lib, ["@20", "look", "browser footer"])
b, add, ref = box(tree, BUTTON), box(tree, "browser/addFolder"), box(tree, "browser/refresh")
check(b is not None, "the Browser has a New folder button")
if not b:
    print("1 failed")
    sys.exit(1)
check(add[2] < b[0] and b[2] < ref[0] and abs((b[0] - add[2]) - (ref[0] - b[2])) < 1.1, f"between Add folder and refresh, with even gaps ({add} {b} {ref})")
check(b[1] == ref[1] and b[3] == ref[3], "as high as they are")
said = next(r for r in tree if len(r) > 1 and r[1] == BUTTON)
check(any("choose where" in c for c in said) and places(out) == [""], f"nothing clicked yet: it says that it asks where ({said})")

# No place: the menu.
lib = fresh("menu")
(tree,), out = run("menu", lib, ["@20", *click(b), "@6", "look", "browser menus"])
items = [r for r in tree if len(r) > 4 and r[2] == "menuItem" and r[1].startswith(("##Popup", "browser/menu"))]
names = [r[3] for r in items]
check("newfolderpop" in out and names[:2] == ["Loops", "Shots"] and names[-1] == "Add folder..." and "Recorded" in names, f"a menu asks: my folders, Gridline's, Add folder last {names}")
check(bool(items) and max(float(r[-1].split(",")[3]) for r in items) <= b[1], "it opens above the button, which stays in view")
if names[:1] == ["Loops"]:
    lib = fresh("menupick")
    _, out = run("menupick", lib, ["@20", *click(b), "@6", *click([float(v) for v in items[0][-1].split(",")]), "@10", "browser state", "text Mine", "key enter", "@6", "browser state"])
    check(renaming(out) == [f"{lib}/Loops/New folder", ""] and listing(lib + "/Loops") == ["A loop.wav", "Empty", "Mine"], f"a folder picked there gets it, named in its field {renaming(out)} {listing(lib + '/Loops')}")
rec = next((r for r in items if r[3] == "Recorded"), None)
if rec:
    lib = fresh("menuown")
    _, out = run("menuown", lib, ["@20", *click(b), "@6", *click([float(v) for v in rec[-1].split(",")]), "@10", "browser state"])
    check(len(renaming(out)) == 1 and renaming(out)[0].endswith("/Recorded/New folder") and os.path.isdir(renaming(out)[0]), f"one of Gridline's own that was never used is made too {renaming(out)}")

# The place: the header clicked, the file selected, the folder clicked, whichever came last.
lib = fresh("where")
(t0,), _ = run("where", lib, ["@20", "look"])
loops, shots = row(t0, "Loops"), row(t0, "Shots")
check(bool(loops and shots), "both folders have a header")
lib = fresh("place")
(t1,), out = run("place", lib, ["@20", *click(loops), "@8", "browser footer", "look", f'browser select "{lib}/Shots/A shot.wav"', "@4", "browser footer", f'browser select "{lib}/Elsewhere/Other.wav"', "@4", "browser footer"])
check(places(out) == [f"{lib}/Loops", f"{lib}/Shots", ""], f"the folder clicked, then the selected file's; none where it may not be made {places(out)}")
said = next(r for r in t1 if len(r) > 1 and r[1] == BUTTON)
check(any(c == "New folder in Loops" for c in said), f"the hint names it ({said})")
empty = row(t1, "Empty")
check(bool(empty), "the folder in it has its row")
b2 = box(t1, BUTTON)
if empty and b2:
    lib = fresh("sub")
    (t2, t3), out = run("sub", lib, ["@20", *click(loops), "@8", *click(empty), "@8", "browser footer", "look", *click(b2), "@10", "browser state", "browser tree", "look", "text Deep", "key enter", "@10", "browser state"])
    check(places(out) == [f"{lib}/Loops/Empty"], f"a folder clicked in the tree is the place {places(out)}")
    here = [r for r in t2 if len(r) > 1 and r[1].endswith("/newFolderHere") or len(r) > 1 and r[1] == "browser/newFolderHere"]
    check(len(here) == 1 and "New folder in Empty" in here[0], f"an empty folder has the button beside its line {here}")
    file = row(t2, "A loop.wav")
    if here and file:
        h, e = [float(v) for v in here[0][-1].split(",")], row(t2, "Empty")
        check(h[1] >= e[3] and h[3] <= file[1] and abs((file[1] - e[3]) - (e[3] - e[1])) < 1.1, f"its line is a row like the others, between the folder and what follows ({e} {h} {file})")
    check(renaming(out)[:1] == [f"{lib}/Loops/Empty/New folder"] and listing(lib + "/Loops/Empty") == ["Deep"], f"made there, opened, its name typed at once {renaming(out)} {listing(lib + '/Loops/Empty')}")
    if here:
        lib = fresh("here")
        run("here", lib, ["@20", *click(loops), "@8", *click(empty), "@8", *click([float(v) for v in here[0][-1].split(",")]), "@10", "text In here", "key enter", "@6"])
        check(listing(lib + "/Loops/Empty") == ["In here"], f"that button makes one in it {listing(lib + '/Loops/Empty')}")

# Collapsed again, searched, or another tab in front: the tree comes to where the field is.
if b2:
    for tag, before in (("collapsed", ["browser collapse"]), ("searching", ["browser search shot"]), ("plugins", ["browser tab 2"]), ("project", ["browser tab 1"])):
        lib = fresh(tag)
        _, out = run(tag, lib, ["@20", f'browser select "{lib}/Loops/A loop.wav"', *before, "@8", "browser footer", *click(b2), "@12", "text Seen", "key enter", "@6"])
        check(places(out) == [f"{lib}/Loops"] and "Seen" in listing(lib + "/Loops"), f"{tag}: the name field is shown and typed into {listing(lib + '/Loops')}")

    # A folder tab in front is the place, whatever was clicked before.
    lib = fresh("tab")
    _, out = run("tab", lib, ["@20", f'browser select "{lib}/Shots/A shot.wav"', f'browser addtab "{lib}/Elsewhere"', "@8", "browser footer", *click(b2), "@12", "text In the tab", "key enter", "@6"])
    check(places(out) == [f"{lib}/Elsewhere"] and "In the tab" in listing(lib + "/Elsewhere"), f"a folder tab shown is the place {places(out)}")

    # Esc: the one just made goes, one with something in it or named before stays.
    lib = fresh("esc")
    _, out = run("esc", lib, ["@20", f'browser select "{lib}/Loops/A loop.wav"', "@4", *click(b2), "@10", "browser state", "key escape", "@10", "browser state"])
    check(renaming(out) == [f"{lib}/Loops/New folder", ""] and listing(lib + "/Loops") == ["A loop.wav", "Empty"], f"Esc takes the folder just made back {renaming(out)} {listing(lib + '/Loops')}")
    lib = fresh("escold")
    os.makedirs(lib + "/Loops/New folder")
    _, out = run("escold", lib, ["@20", f'browser rename "{lib}/Loops/New folder"', "@10", "browser state", "key escape", "@10", "browser state"])
    check("New folder" in listing(lib + "/Loops"), "Esc in an older empty folder's name field leaves it")
    lib = fresh("escnamed")
    _, out = run("escnamed", lib, ["@20", f'browser select "{lib}/Loops/A loop.wav"', "@4", *click(b2), "@10", "key enter", "@6", f'browser rename "{lib}/Loops/New folder"', "@10", "key escape", "@10", "browser state"])
    check("New folder" in listing(lib + "/Loops"), "and one kept with Enter")

# The tooltip in the Tracker look: above the row, whole on the screen, and the outline of the window with the keys runs under it.
def pixels(path):
    with open(path, "rb") as f:
        data = f.read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    w, at = int(m[1]), m.end()
    return lambda x, y: tuple(data[at + 3 * (y * w + x):at + 3 * (y * w + x) + 3])


LONG = "Loops from the long weekend in the north"
for theme in ("dark", "light"):
    tag = "tip_" + theme
    lib = fresh(tag)
    os.rename(lib + "/Loops", f"{lib}/{LONG}")
    kw = dict(layout="tracker", theme=theme, folders=(LONG, "Shots"))
    (t0,), _ = run(tag + "_where", lib, ["@20", "look"], **kw)
    r, t, a = row(t0, LONG), box(t0, "browser/tib"), box(t0, "browser/ttb")
    _, out = run(tag, lib, ["@20", *click(r), "@8", f"move {(t[0] + t[2]) / 2} {(t[1] + t[3]) / 2}", "@60", "browser footer", f"shot \"{OUT}/{tag}.ppm\""], **kw)
    m = re.search(r"^browsertip frame \d+: (.*)$", out, re.M)
    w = re.search(r"^browserfooter frame \d+: right \S+ width (\S+)", out, re.M)
    check(bool(m and w), f"tracker {theme}: the button's tooltip shows")
    if m and w:
        x0, y0, x1, y1 = [float(v) for v in m[1].split(",")]
        check(y1 <= t[1] and x0 >= 0 and x1 <= 1440, f"tracker {theme}: it stands above the row, whole on the screen ({x0} {y0} {x1} {y1}, the row from {t[1]})")
        edge = a[0] + float(w[1])  # about the Browser's right edge
        px = pixels(f"{OUT}/{tag}.ppm")
        inside = [(x, y) for y in range(int(y0) + 3, int(y1) - 3) for x in range(int(x0) + 3, int(x1) - 3)]
        orange = [p for p in inside if px(*p)[0] - px(*p)[2] > 40]
        check(x0 + 3 < edge - 8 and edge + 4 < x1 and not orange, f"tracker {theme}: the Browser's outline does not run across it (edge {edge}, {len(orange)} of its pixels)")

# The row at the Browser's smallest width with the counter, and as it usually is: every language, Studio and Tracker.
langs = ["en", "pseudo"] + sorted(os.path.basename(p)[:-3] for p in glob.glob(I18N + "/*.po"))
for layout in ("studio", "tracker"):
    for lang in langs:
        for size in ((1100, 760), (1440, 900)):
            tag = f"fit_{layout}_{lang}_{size[0]}"
            lib = fresh(tag)
            (tree,), out = run(tag, lib, ["@20", "browser footer 12345", "@4", "browser footer", "look", f"shot \"{OUT}/{tag}.png\""], size=size, layout=layout, lang=lang)
            m = re.findall(r"^browserfooter frame \d+: right (\S+) width (\S+)", out, re.M)
            # (the Tracker look names its bevel buttons by their kind only)
            got = [box(tree, p) for p in (("browser/addFolder", BUTTON, "browser/refresh") if layout == "studio" else ("browser/ttb", "browser/tib", "browser/tib~2"))]
            ok = bool(m) and all(got) and float(m[-1][0]) <= float(m[-1][1]) and got[0][2] < got[1][0] and got[1][2] < got[2][0]
            check(ok, f"{layout} {lang} at {size[0]}: the row fits with the counter (ends at {m[-1][0]} of {m[-1][1]})" if m else f"{tag}: the row was drawn")

print(f"{failed} failed" if failed else "all ok")
sys.exit(1 if failed else 0)
