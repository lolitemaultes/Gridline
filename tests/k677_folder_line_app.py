#!/usr/bin/env python3
# K-677: the folder line of the dialog that chooses a folder. A path too long for the line loses whole folders in the
# middle, never a part of a name, and pointing at it shows all of it. The Tracker's classic dialog keeps its own cut.
#   python3 k677_folder_line_app.py <gridline-app> <song.gridline.json> <outdir>
import json
import os
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
bad = 0
NAMES = ["Recordings from the rehearsal room", "Night drive, long version for the album", "Second evening with the whole band",
         "Rendered instruments", "Kick"]


def ok(cond, msg):
    global bad
    bad += not cond
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)


def line(layout, theme, hover=None):  # the folder line's run: x, y, text; with `hover`, the picture while pointing there
    d = os.path.join(OUT, f"{layout}_{theme}{'_hover' if hover else ''}")
    shutil.rmtree(d, ignore_errors=True)
    folder = os.path.join(d, "home", *NAMES)
    os.makedirs(folder)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": layout, "theme.mode": theme}}, f)
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write(f'2 loadhold off\n3 toasts clear\n5 filedialog folder "{folder}"\n')
        if hover:
            f.write(f"40 move {hover[0]:.0f} {hover[1]:.0f}\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", HOME=os.path.join(d, "home"),
               GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"), XDG_CACHE_HOME=os.path.join(d, "cache"))
    tsv = os.path.join(d, "audit.tsv")
    r = subprocess.run([APP, SONG, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1280x800", "--dev-input",
                        os.path.join(d, "in.txt"), "--frames", "140", "--align-audit", tsv, "--screenshot", os.path.join(d, "shot.ppm")],
                       env=env, capture_output=True, text=True, timeout=240)
    if r.returncode or not os.path.exists(tsv + ".texts.tsv"):
        sys.exit(f"FAIL ({layout} {theme}): exit {r.returncode}\n{r.stderr[-1500:]}")
    if hover:
        with open(os.path.join(d, "shot.ppm"), "rb") as f:
            return f.read().split(b"\n", 3)[3]
    runs = [c.split("\t") for c in open(tsv + ".texts.tsv", encoding="utf-8").read().splitlines()[1:]]
    # the last long run that ends with the folder's own name
    hit = [c for c in runs if len(c) > 8 and c[8].endswith("/Kick") and "\u2026" in c[8]]
    return (float(hit[-1][1]) + 30, float(hit[-1][2]) + 6, hit[-1][8], folder.replace(" ", "")) if hit else None


for theme in ("dark", "light"):
    r = line("studio", theme)
    ok(r, f"studio {theme}: a long folder is shortened")
    if r:
        names = set(r[3].split("/")) | {"\u2026"}
        odd = [n for n in r[2].split("/") if n not in names]
        ok(not odd, f"studio {theme}: only whole names go ({r[2]})")
        if theme == "dark":
            # the hint (the audit leaves hints out): a box higher than two lines beside the pointer, not there without it
            rest, there = (line("studio", theme, p) for p in ((r[0], 300), r[:2]))
            rows = [y for y in range(int(r[1]) + 10, int(r[1]) + 70) if rest[(y * 1280 + int(r[0]) + 40) * 3:(y * 1280 + int(r[0]) + 400) * 3] !=
                    there[(y * 1280 + int(r[0]) + 40) * 3:(y * 1280 + int(r[0]) + 400) * 3]]
            ok(len(rows) >= 30, f"studio: pointing at the line shows the whole path ({len(rows)} rows)")
r = line("tracker", "dark")
ok(r and any(n not in set(r[3].split("/")) | {"\u2026"} for n in r[2].split("/")), f"tracker: the classic dialog keeps its cut ({r and r[2]})")
print(f"{bad} failed")
sys.exit(1 if bad else 0)
