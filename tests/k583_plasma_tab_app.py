#!/usr/bin/env python3
"""K-583: a page tab in Plasma's header opens its page also while a block's own page (Filters) is open.

Before, the Effects tab clicked on the Filters page opened a second, older effects page ("Main chain first, then the two
sends", with a Back button) in place of the Effects page: the Filters page's flag stayed set. Opens Plasma on the Filters
page (hidden, own settings), clicks Effects where the header draws it, and reads the text list of --align-audit.

    k583_plasma_tab_app.py <gridline-app> <out dir>
"""
import os
import shutil
import subprocess
import sys


def shoot(app, d, keys):
    shutil.rmtree(d, ignore_errors=True)
    for sub in ("/cfg", "/home", "/none"):
        os.makedirs(d + sub)
    open(d + "/in.txt", "w").write(keys)
    e = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG="en", HOME=d + "/home",
             GRIDLINE_CONFIG_HOME=d + "/cfg", GRIDLINE_CACHE_DIR=d + "/cache", GL_PLASMA_SERUM_ROOTS=d + "/none", GL_PLASMA_VIEW="open:filter1")
    r = subprocess.run([app, "--plugin", "gl.plasma", "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1600x1100", "--frames", "70",
                        "--dev-input", d + "/in.txt", "--screenshot", d + "/s.ppm", "--align-audit", d + "/a.tsv"], env=e, capture_output=True, text=True, timeout=300, errors="replace")
    if r.returncode:
        raise SystemExit("the app failed (%d)" % r.returncode)
    os.remove(d + "/s.ppm")
    rows = [l.rstrip("\n").split("\t") for l in open(d + "/a.tsv.texts.tsv", encoding="utf-8", errors="replace")]
    return [([float(v) for v in l[1:5]], l[-1]) for l in rows if len(l) > 8 and l[1][:1].isdigit() and "Plasma" in l[0]]


def main():
    app, out = sys.argv[1:3]
    before = shoot(app, out + "/a", "")
    tab = min((b for b, t in before if t == "Effects"), key=lambda b: b[1])
    if not any(t == "Back" for _, t in before):
        raise SystemExit("FAIL: the Filters page did not open")
    x, y = tab[0] + tab[2] / 2, tab[1] + tab[3] / 2
    after = [t for _, t in shoot(app, out + "/b", "40 move %.0f %.0f\n43 down 0\n45 up 0\n" % (x, y))]
    bad = 0
    for ok, what in (("Keyfollowcentre" not in after, "the Filters page is left"), ("Mainchainfirst,thenthetwosends" not in after and "Back" not in after, "the Effects page opens, not the old one")):
        print(("ok    " if ok else "BAD   ") + what)
        bad += not ok
    return 1 if bad else 0


sys.exit(main())
