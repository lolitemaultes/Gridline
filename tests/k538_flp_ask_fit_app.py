#!/usr/bin/env python3
# Gridline - K-538 (K-539, the user's rule: no clipped or ellipsized text anywhere): the FL Studio export's options
# dialog (asked before an export, Gridline plugins without an FL Studio counterpart) shows the file name and the
# default's line whole. Both were fitted to the dialog with an ellipsis; they now wrap, a long file name breaking
# after its separators (space, _ - . /) and, only where one piece is wider than the dialog, inside it. A song with a
# Gridline-only plugin opens the dialog in the real app (--show flp-export-options; GRIDLINE_DEV_FLP_NAME gives the
# long name) and the alignment audit's text runs of the dialog are read: no run ends in an ellipsis, the whole name
# and the default's line are drawn, no overlapping or clipped text. Dark and Light, at 100% and 200%.
#   python3 k538_flp_ask_fit_app.py <gridline-app> <song> <out dir>
import os
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = []
WIN = "Export FL Studio project###flpexportask"
NAME = ("Festival remix extended edition - final mastered v12 (alt take) with the string section_"
        "Averyveryveryverylongwordwithoutanybreaks_2026-12-19.flp")


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


def check(theme, scale):
    out = os.path.join(OUT, f"{theme}_{scale}")
    shutil.rmtree(out, ignore_errors=True)
    cfg = os.path.join(out, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(out, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"theme.mode": "%s", "ui.layoutChosen": true}}\n' % theme)
    inp = os.path.join(out, "in.txt")
    with open(inp, "w") as f:
        f.write("2 move 5 5\n")
    env = dict(os.environ, GRIDLINE_DEV_FLP_NAME=NAME, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1",
               GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_QUIET_WINDOWS="1", HOME=os.path.join(out, "home"),
               GRIDLINE_CONFIG_HOME=cfg, GRIDLINE_CACHE_DIR=os.path.join(out, "cache"))
    size = "1440x900" if scale == 1 else "2880x1800"
    tsv, shot = os.path.join(out, "audit.tsv"), os.path.join(out, "ask.ppm")
    cmd = [APP, SONG, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", size, "--ui-scale", str(scale),
           "--show", "flp-export-options", "--dev-input", inp, "--frames", "30", "--align-audit", tsv, "--screenshot", shot]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=300)
    if r.returncode != 0 or not os.path.exists(tsv + ".texts.tsv"):
        ok(False, f"{theme} {scale}x: the app opened the dialog and audited it (rc {r.returncode})")
        return
    runs = []
    for line in open(tsv + ".texts.tsv", encoding="utf-8").read().splitlines()[1:]:
        cols = line.split("\t")
        if len(cols) >= 9 and cols[0] == WIN:
            runs.append(cols[8])
    ok(len(runs) > 3, f"{theme} {scale}x: the dialog is drawn ({len(runs)} text runs)")
    cut = [t for t in runs if "\u2026" in t]
    ok(not cut, f"{theme} {scale}x: nothing is cut with an ellipsis ({cut[:3]})")
    joined = "".join(runs)
    ok(NAME.replace(" ", "") in joined, f"{theme} {scale}x: the whole file name is drawn")
    ok("(Settings,Project)" in joined, f"{theme} {scale}x: the default's line is drawn to its end")
    bad = []
    for line in open(tsv, encoding="utf-8").read().splitlines()[1:]:
        cols = line.split("\t")
        if len(cols) >= 2 and cols[0] == WIN and cols[1] in ("overlap", "clip"):
            bad.append(line)
    ok(not bad, f"{theme} {scale}x: no overlapping or clipped text ({bad[:2]})")


for theme in ("dark", "light"):
    for scale in (1, 2):
        check(theme, scale)

print(f"({len(failures)} failed)")
sys.exit(1 if failures else 0)
