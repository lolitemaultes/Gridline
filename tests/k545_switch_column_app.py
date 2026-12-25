#!/usr/bin/env python3
# Gridline - K-545: switches under each other (the Tracer's Tempo sync over Keep pitch, the Utility's Invert over Mute,
# the Morph EQ's three) share one left edge, one split and one right edge in every interface language and scale. The
# edges of the name, Off and On are read from the accessibility tree (logical px), and they are the same from the first
# frames the editor draws on (nothing jumps into place). Two switches in one row (the Graticule's) have one pair width.
#   python3 -I k545_switch_column_app.py <gridline-app> <out dir>
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

app, out = sys.argv[1], os.path.abspath(sys.argv[2])
shutil.rmtree(out, ignore_errors=True)
PAIRS = {"gl.delay": ("tempoSync", "keepPitch"), "gl.utility": ("invertPolarity", "mute"),
         "gl.bankeq": ("sendOnly", "addMode", "oversample"), "gl.scope": ("pinkWeighting", "sharpenPeaks")}
WORDED = {"gl.utility"}  # no room for a pair beside the name (its neighbour shows "Both" whole): the name is the button
SIDE_BY_SIDE = {"gl.scope"}  # two in one row (the Graticule's): one pair width instead of one left edge (whole px: 1 apart)
SIZE = {"gl.scope": (1920, 1200)}  # its switches are at the foot of the editor
VIEW = {"gl.scope": ["--param", "0", "1"]}  # the Spectrum view has both


def run(job):
    plugin, lang, scale = job
    names = PAIRS[plugin]
    d = os.path.join(out, "%s_%s_%d" % (plugin, lang, scale * 100))
    os.makedirs(os.path.join(d, "home"))
    keys = os.path.join(d, "keys.txt")
    frames = (2, 3, 4, 5, 6, 7, 8, 30)
    trees = [os.path.join(d, "tree%d.txt" % n) for n in frames]
    with open(keys, "w") as f:
        f.write("1 a11y tree on\n" + "".join("%d a11y tree dump %s\n" % (n, p) for n, p in zip(frames, trees)))
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG=lang,
               GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"))
    r = subprocess.run([app, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "40", "--size",
                        "%dx%d" % tuple(n * scale for n in SIZE.get(plugin, (1200, 800))), "--ui-scale", str(scale), "--plugin", plugin, *VIEW.get(plugin, []), "--dev-input", keys],
                       env=env, capture_output=True, text=True, timeout=300)
    if r.returncode != 0 or not os.path.exists(trees[-1]):
        return "no tree (exit %d): %s" % (r.returncode, r.stderr[-300:]), None
    seen = [rows for rows in (read(p, names) for p in trees) if any(rows.values())]  # from the first frame that has a switch
    rows = seen[-1] if seen else {}
    if len(seen) < 3:
        return "the switches are in %d of the frames read, not in the first ones" % len(seen), None
    form = {"name"} if plugin in WORDED else {"name", "Off", "On"}
    if any(set(rows.get(n, {})) != form for n in names):
        return "not %s: %s" % ("one worded button each" if plugin in WORDED else "a name and both sides each", rows), None
    a = rows[names[0]]
    if plugin in SIDE_BY_SIDE:
        widths = [rows[n]["On"][1] - rows[n]["Off"][0] for n in names]
        if max(widths) - min(widths) > 1:
            return "pair widths %s: %s" % (widths, rows), a
    elif any(rows[n] != a for n in names):
        return str(rows), a
    first = seen[0]
    return "" if first == rows else "they move after the first frame: %s, then %s" % (first, rows), a


def read(path, names):
    rows = {}
    if not os.path.exists(path):
        return rows
    with open(path, encoding="utf-8") as f:
        for line in f:
            c = line.rstrip("\n").split("\t")
            m = re.search(r"/params/(%s)(\[#option:(\d)\])?$" % "|".join(names), c[1]) if len(c) > 1 else None
            if m and re.fullmatch(r"(-?\d+,){3}-?\d+", c[-1]):
                x0, _, x1, _ = (int(v) for v in c[-1].split(","))
                rows.setdefault(m[1], {})[{None: "name", "0": "Off", "1": "On"}[m[3]]] = (x0, x1)
    return rows


jobs = [(p, lang, s) for p in PAIRS if p in os.environ.get("K545_ONLY", p) for lang in ("en", "de", "es", "fr", "ja", "pt_BR") for s in (1, 1.25, 1.5, 2)]
fails = 0
with ThreadPoolExecutor(int(os.environ.get("K545_JOBS", "3"))) as ex:
    for (p, lang, s), (bad, row) in zip(jobs, ex.map(run, jobs)):
        print("%s - %s, %s at %d %%: the switches line up%s" % ("not ok" if bad else "ok", p, lang, s * 100, ": " + bad if bad else " %s" % row))
        fails += bool(bad)
print("%d failed of %d" % (fails, len(jobs)))
sys.exit(1 if fails else 0)
