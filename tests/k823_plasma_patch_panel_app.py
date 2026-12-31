#!/usr/bin/env python3
# Gridline - K-823: the settings at the right of Plasma's Patch view. A link's form and each box's "All ... settings" list
# are opened and scrolled through; every field there shows its whole name, no text is cut and nothing lies on something
# else. The forms were drawn for wider pages: "Bypas", a value without its name, a switch on the field beside it.
#   python3 -I k823_plasma_patch_panel_app.py <gridline-app> <out dir> [<language>]
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

app, out = sys.argv[1], os.path.abspath(sys.argv[2])
LANG = sys.argv[3] if len(sys.argv) > 3 else "en"
# what is opened -> (the box's number in the Patch view, the sound that shows it)
BOXES = {"link": (-1, "Drawn Wobble"), "Layer 1": (0, "Drawn Wobble"), "Root": (3, "Drawn Wobble"), "Filter 1": (10, "Drawn Wobble"),
         "Amp": (20, "Drawn Wobble"), "Out": (21, "Drawn Wobble"), "Drive": (100, "Drawn Wobble"), "LFO 1": (205, "Drawn Wobble"),
         "Texture": (4, "big"), "Send A": (22, "big"), "Layer 2": (1, "big"), "Filter 2": (11, "big"), "Send B": (23, "big"),
         "Envelope 2": (202, "big"), "Macro 1": (242, "big"),
         "effect 2": (101, "big"), "effect 3": (102, "big"), "effect 4": (103, "big")}
# window size -> how much its editor is reduced, about which screen point (the report is in unreduced pixels)
SIZES = {"1440x900": (0.889, 161, 157), "1920x1200": (1, 0, 0)}
PANEL = 980.0  # form units: the panel's left edge
RECT = re.compile(r"^PLASMA_RECT (\S*)@p\|(\d+)\|(.*) form ([-\d.]+),([-\d.]+),([-\d.]+),([-\d.]+) editor-y \S+ ink ([-\d.]+),([-\d.]+),([-\d.]+) line", re.M)
OVER = re.compile(r"^PLASMA_OVERLAP [^:]*: (.*)$", re.M)
shutil.rmtree(out, ignore_errors=True)


def run(name, size, row, step):
    """One drawing of the panel: with `row` (screen px) that place is clicked, then the list is scrolled to its end."""
    box, sound = BOXES[name]
    d = os.path.join(out, re.sub(r"\W", "_", "%s_%s_%d" % (name, size, step)))
    os.makedirs(os.path.join(d, "home"))
    keys = ""
    if row:
        keys = "110 move %d %d\n114 down 0\n116 up 0\n" % row
    if step:
        keys += "118 move %d %d\n" % (row or (int(size.split("x")[0]) * 3 // 4, int(size.split("x")[1]) // 2))
        keys += "".join("%d wheel -4\n" % f for f in range(126, 246, 8))
    with open(os.path.join(d, "keys.txt"), "w") as f:
        f.write(keys)
    # (each "zoom" starts a new report, so every place of the scrolled list is reported)
    act = (["big"] if sound == "big" else []) + (["select %d" % box] if box >= 0 else []) + ["zoom %d" % z for z in range(60, 90)]
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG=LANG, GRIDLINE_CONFIG_HOME=d,
               HOME=os.path.join(d, "home"), GL_PLASMA_VIEW="patchlink" if box < 0 else "patch", GL_PLASMA_PATCH_DEV=";".join(act),
               GL_PLASMA_LAYOUT_CHECK="1", GL_PLASMA_LAYOUT_DUMP="1", GL_PLASMA_LAYOUT_TAG="p")
    env.pop("GRIDLINE_PLUGIN_WINDOW_SIZE", None)  # (the suite's fixed 100 %: the panel as users get it, fitted into the window)
    if sound != "big":
        env["GL_PLASMA_PRESET"] = sound
    r = subprocess.run([app, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "262" if step else "80", "--size", size,
                        "--plugin", "gl.plasma", "--dev-input", os.path.join(d, "keys.txt"), "--screenshot", os.path.join(d, "x.ppm")],
                       env=env, capture_output=True, text=True, errors="replace", timeout=300)
    if not os.environ.get("KEEP"):
        os.remove(os.path.join(d, "x.ppm"))
    with open(os.path.join(d, "log"), "w") as f:
        f.write(r.stderr)
    if r.returncode:
        sys.exit("the app ended with %d (%s)" % (r.returncode, name))
    return r.stderr


def check(job):
    name, size = job
    row = None
    if name != "link":
        at = [m for m in RECT.finditer(run(name, size, None, 0)) if re.fullmatch("All .* settings", m[3])]
        if not at:
            return ["no \"All %s settings\" row" % name], 0
        z, ox, oy = SIZES[size]
        row = (int(ox + (float(at[-1][8]) + 20 - ox) * z), int(oy + ((float(at[-1][9]) + float(at[-1][10])) / 2 - oy) * z))
    log = run(name, size, row, 1)
    wrong, seen, named = set(), set(), set()
    pages = {}
    for m in RECT.finditer(log):
        x, y, u, v = (float(m[i]) for i in (4, 5, 6, 7))
        if x > PANEL and y < 740:
            pages.setdefault(m[1], []).append((m[3], x, y, u, v, float(m[9]) > 0))  # (a text has its letters' height)
    for rows in pages.values():
        for label, x, y, u, v, is_text in rows:
            if is_text or not re.match("[A-Z]", label) or v - y < 17 or u - x < 1.6 * (v - y):  # (a dial is as high as wide)
                continue
            seen.add(label)
            if any(t and (text == label if LANG == "en" else re.search("[^\\W\\d]{2}", text) and a < x + (u - x) * 0.45) and a >= x - 90 and b >= y - 2 and c <= u + 1 and d <= v + 2 for text, a, b, c, d, t in rows):
                named.add(label)
    wrong |= {"no name on its field: " + label for label in seen - named}
    for what in OVER.findall(log):
        at = [float(x) for x in re.findall(r"\((\d+),\d+\)", what)]
        if not at or max(at) > PANEL:
            wrong.add(re.sub(r" ?\(\d+,\d+\)| by [\d.x]+ px", "", what))
    return sorted(wrong), len(seen)


def main():
    jobs = [(name, size) for name in BOXES for size in SIZES if size == "1440x900" or name in ("link", "Layer 1", "Envelope 2")]
    bad = 0
    with ThreadPoolExecutor(int(os.environ.get("JOBS", "3"))) as pool:
        for (name, size), (wrong, fields) in zip(jobs, pool.map(check, jobs)):
            if fields < (3 if name == "Send A" else 6):  # the list did not open
                wrong.append("only %d fields" % fields)
            print("%s %s, %s: %d fields" % ("not ok -" if wrong else "ok -", name, size, fields))
            for w in wrong:
                print("    " + w)
            bad += len(wrong)
    return 1 if bad else 0


sys.exit(main())
