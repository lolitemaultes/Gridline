#!/usr/bin/env python3
"""Plasma, Effects: the "..." menu button of each effect chain shows all three dots (it was 8 px too narrow in every language).

  python3 -I plasma_fx_menu_dots_app.py <gridline-app> <out dir>"""
import os
import re
import shutil
import subprocess
import sys

app, out = sys.argv[1:3]
shutil.rmtree(out, ignore_errors=True)
failed = 0
for lang, scale in (("en", 1), ("en", 2), ("ja", 1)):
    base = os.path.join(out, f"{lang}_{scale}")
    os.makedirs(os.path.join(base, "gridline"))
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=base, HOME=base, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
               GL_PLASMA_SERUM_ROOTS=os.path.join(base, "none"), GL_PLASMA_VIEW="open:fx", GL_PLASMA_LAYOUT_CHECK="1", GL_PLASMA_LAYOUT_TAG=lang)
    r = subprocess.run([app, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--plugin", "gl.plasma", "--lang", lang, "--size", f"{1600 * scale}x{1100 * scale}",
                        "--ui-scale", str(scale), "--frames", "14", "--screenshot", base + "/a.ppm", "--align-audit", base + "/a.tsv"], env=env, capture_output=True, text=True, timeout=300)
    if os.path.exists(base + "/a.ppm"):
        os.remove(base + "/a.ppm")
    log = r.stdout + r.stderr
    drawn = 0
    if os.path.exists(base + "/a.tsv.texts.tsv"):
        with open(base + "/a.tsv.texts.tsv", errors="replace") as f:
            drawn = sum(line.rstrip("\n").endswith("\t...") for line in f)
    cut = [line for line in log.splitlines() if line.startswith("PLASMA_OVERLAP") and "'...'" in line]
    for name, good in ((f"the effect chains' menu buttons are drawn ({drawn})", r.returncode == 0 and drawn >= 1),
                       ("their three dots fit inside the button " + " ".join(cut[:1]), not cut)):
        failed += not good
        print(("ok - " if good else "FAIL - ") + f"{lang} {scale}00 %: {name}".rstrip(), flush=True)
print(f"{failed} failed")
sys.exit(1 if failed else 0)
