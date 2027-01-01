#!/usr/bin/env python3
"""K-583: a value field's marks never touch text in Plasma's editor.

A field shows its value as two short strokes (top and bottom edge), its live value as a small arrow and its links as thin
bands. On every page, in Dark and Light, at 100, 125 and 200 percent and in all six languages, none of them may come
within 1 px of a text's letters (above and below them). Plasma's own layout check (GL_PLASMA_LAYOUT_CHECK) reports a
meeting as "PLASMA_OVERLAP ... meets a field's mark" and counts the marks it saw ("PLASMA_MARKS").

    k583_plasma_marks_app.py <gridline-app> <out dir>
"""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

VIEWS = ["synth", "layer1+full", "allsettings", "effects+fx", "open:fx+fx", "play", "phrases+notes", "arp", "lfo0", "env1", "links", "routing", "keys", "amp", "setup",
         "wt", "map", "open:filter1", "open:root", "library", "synth3"]
WITH = ["open:fx+fx", "arp", "routing", "keys", "setup", "open:filter1", "open:root"]  # pages with value fields
SIZES = {"1": "1600x1100", "1.25": "2000x1375", "2": "3200x2200"}


def one(app, out, lang, scale, look, links):
    tag = "%s_%s_%s" % (lang, scale, look)
    d = out + "/" + tag
    os.makedirs(d + "/home")
    e = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=d, HOME=d + "/home",
             GL_PLASMA_SERUM_ROOTS=out + "/no-library", GL_PLASMA_LAYOUT_CHECK="1", GL_PLASMA_LAYOUT_TAG=tag, GL_PLASMA_VIEWS=",".join(VIEWS))
    r = subprocess.run([app, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--lang", lang, "--ui-scale", scale, "--size", SIZES[scale], "--plugin", "gl.plasma",
                        "--frames", str(len(VIEWS) * 8 + 8)] + (["--light"] if look == "light" else []) + links, env=e, capture_output=True, text=True, timeout=400, errors="replace")
    open(d + "/err.txt", "w", encoding="utf-8").write(r.stderr)
    seen = {v: int(n) for v, n in re.findall(r"PLASMA_MARKS (\S+)@%s: (\d+) marks" % re.escape(tag), r.stderr)}
    bad = ["%s: the app failed (%d)" % (tag, r.returncode)] if r.returncode else []
    bad += ["%s: %s: no field was checked (%d marks)" % (tag, v, seen.get(v, 0)) for v in WITH if seen.get(v, 0) < 2]
    bad += [l for l in r.stderr.splitlines() if l.startswith("PLASMA_OVERLAP") and "mark" in l]
    return sum(seen.values()), bad


def main():
    app, out = sys.argv[1:3]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out + "/no-library")
    jobs = [(lang, scale, look) for lang in ("en", "de", "es", "fr", "ja", "pt_BR") for scale in SIZES for look in ("dark", "light")]
    if len(sys.argv) > 3:
        jobs = [j for j in jobs if re.match(sys.argv[3], "_".join(j))]
    # (Light with three links on one field: their bands and the live arrow)
    with ThreadPoolExecutor(int(os.environ.get("GRIDLINE_TEST_JOBS", "3"))) as ex:
        got = list(ex.map(lambda j: one(app, out, *j, LINKS if j[2] == "light" else []), jobs))
    bad = [b for _, x in got for b in x]
    print("\n".join(bad[:60]))
    print("%d runs, %d marks, %d findings" % (len(jobs), sum(n for n, _ in got), len(bad)))
    return 1 if bad or not jobs else 0


# Plasma's matrix slots 1 to 3 (source, destination, amount) all on layer A's Pan, a field of the routing page
LINKS = [x for s, k in enumerate((704, 716, 728)) for kv in ((k, s + 1), (k + 3, 73), (k + 1, 0.3)) for x in ("--param", str(kv[0]), str(kv[1]))]
sys.exit(main())
