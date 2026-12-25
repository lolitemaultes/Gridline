#!/usr/bin/env python3
"""K-538 / plan step A10: what each curve editor stores for one recorded drag.

Before the curve editors share one implementation, this records what each stores today: one point is pressed, moved
through three places (the second past the graph's edge) and released with real mouse events, the project is saved, and
the values that changed are compared with tests/k538_curve_drags.tsv. The same run then undoes once: the project must be
back where it was, so one drag is one undo step.

    k538_curve_drags_app.py <gridline-app> <tests dir> <golden.tsv> <out dir> [--record] [case ...]

The Loupe tools keep their points in the dialog until Accept, so their points are read from the graph and there is
nothing to undo.
"""
import json
import os
import re
import shutil
import subprocess
import sys

PADS = "\n" * 16 + "E1.v 1 -1 -1 -1 0,1,0 0.5,0.6,0 1,0,0.2"
KW = {"--hide rack --hide mixer --hide browser": 0}
LFO = "2 lfo new\n4 lfo open\n6 lfo select 1\n7 lfo detail\n8 lfo editshape 1\n"
TRACKER = "10 tsam page instrument\n"
ADD = "20 sdlpt vx.curve 0.5 0.75\n24 sdldown 0\n25 sdlup 0\n27 sdldown 0\n28 sdlup 0\n"  # a double-click: a point between the two ends
# name: graph, point, the three places (across, up; 0..1 of the graph), app arguments, extra script, environment
CASES = {
    "Waveshaper": ("env.wsenv", 1, "1.0,0.60 1.0,1.40 1.0,0.25", ["--plugin", "gl.waveshaper"], "", {}, (-2, 2)),
    "Shuttle volume": ("env.gbenv_v", 1, "0.40,0.60 0.40,1.40 0.55,0.25", ["--plugin", "gl.timegate", "--param", "20", "2", "--param", "21", "6"], "", {}, (-2, -2)),
    "LFO shape": ("lfo.shape", 1, "0.30,0.60 0.30,1.40 0.70,0.25", ["SONG:test_song.gridline.json"], LFO, {}),
    "Halftone": ("dusk.hmcurve", 2, "0.60,0.30 0.60,1.40 0.40,0.55", ["--plugin", "gl.harmor"], "", {}),
    "Alloy": ("dusk.alcurve", 2, "0.60,0.30 0.60,1.40 0.40,0.55", ["--plugin", "gl.alloy"], "", {}),
    "Lattice": ("mfm.env", 2, "0.50,0.30 0.50,1.40 0.40,0.55", ["--plugin", "gl.matrixfm"], "", {}),
    "Plasma LFO": ("plasma.lfo", 1, "0.30,0.60 0.30,1.40 0.65,0.25", ["--plugin", "gl.plasma"], "", {"GL_PLASMA_VIEW": "lfo0"}),
    "Envelope Mod points": ("envc.points", 2, "0.50,0.30 0.50,1.40 0.40,0.55", ["--plugin", "gl.envctl"], "", {}),
    "Envelope Mod simple": ("envc.simple", 2, "0.50,0.30 0.50,1.40 0.40,0.55", ["--plugin", "gl.envctl", "--param", "113", "0"], "", {}),
    "Convolver": ("conv.env", 1, "0.50,0.30 0.50,1.40 0.40,0.55", ["--plugin", "gl.convolver", "--param", "23", "1"], "", {}),
    "Abacus": ("pads.env", 1, "0.30,0.80 0.30,1.40 0.45,0.20", ["--plugin", "gl.pads", "--plugin-data", PADS], "", {}),
    "Cipher": ("vx.curve", 1, "0.40,0.60 0.40,1.40 0.55,0.25", ["--plugin", "gl.vocoder"], ADD, {}),
    "Crest": ("crest.curve", 1, "0.40,0.60 0.40,1.40 0.55,0.25", ["--plugin", "gl.master"], "", {}),
    "Scratch Sampler": ("scratch.move", 1, "0.40,0.60 0.40,1.40 0.55,0.25", ["--plugin", "gl.scratch"], "", {}),
    "Playlist clip": ("pl.auto.62", 1, "0.375,0.60 0.375,1.50 0.625,0.30", ["AUTO", "--hide", "rack", "--hide", "mixer", "--hide", "browser"], "", {}),
    "Tracker": ("tsam.env.vol", 0, "0.0,0.60 0.0,1.40 0.0,0.30", ["--plugin", "gl.tracker"], TRACKER, {}),
    "Loupe Equalize": ("edison.eqgraph", 2, "0.55,0.70 0.55,1.40 0.62,0.30", ["--plugin", "gl.edison"], "", {"GRIDLINE_EDISON_DEMO": "1", "GRIDLINE_EDISON_TOOL": "2"}),
    "Loupe Envelope": ("edison.envgraph", 0, "0.0,0.85 0.0,1.40 0.0,0.60", ["--plugin", "gl.edison"], "", {"GRIDLINE_EDISON_DEMO": "1", "GRIDLINE_EDISON_TOOL": "11"}),
}


def flat(v, path, out):
    """Every value of a project as path -> value; plugin data (text) split into its numbers and words."""
    if isinstance(v, dict):
        for k, x in v.items():
            if path + "/" + k != "/info":  # (when and by which save the file was written)
                flat(x, path + "/" + k, out)
    elif isinstance(v, list):
        for i, x in enumerate(v):
            flat(x, path + "/" + str(i), out)
    elif isinstance(v, str) and path.endswith("/data"):
        for i, line in enumerate(v.split("\n")):
            for j, w in enumerate(re.split(r"[\s,;:|]+", line)):
                out["%s/%d.%d" % (path, i, j)] = w
    else:
        out[path] = v


def same(a, b):
    try:
        x, y = float(a), float(b)
    except (TypeError, ValueError):
        return str(a) == str(b)
    return abs(x - y) <= 1e-5 * max(1.0, abs(x), abs(y))


def text(v):
    return "%.7g" % v if isinstance(v, float) else str(v)


def shift(press, dx, dy):
    x, y = (float(v) for v in (press or "0 0").split())
    return "%g %g" % (x + dx, y + dy)


def run(app, tests, out, name, case):
    graph, idx, places, args, head, env = case[:6]
    press = "%d %d" % case[6] if len(case) > 6 else ""
    d = os.path.join(out, re.sub(r"\W+", "_", name))
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d + "/home")
    a = []
    for x in args:
        if x.startswith("SONG:"):
            x = os.path.join(tests, "fixtures", x[5:])
        if x == "AUTO":  # the fixture's volume clip moved onto a track in view
            s = open(os.path.join(tests, "fixtures/k446_automated.gridline.json"), encoding="utf-8").read()
            s = s.replace('"source": 57,\n   "start": 0,\n   "track": 31', '"source": 57,\n   "start": 1536,\n   "track": 12')
            x = d + "/auto.gridline.json"
            open(x, "w", encoding="utf-8").write(s)
        a.append(x)
    # A drag of a few pixels first: a curve that was never touched is written into the project as a whole by its first
    # edit, and only what the drag itself moved is wanted. It also shows that two drags stay two undo steps.
    s = "4 toasts clear\n" + head
    s += "50 sdlpt %s pt %d %s\n52 sdldown 0\n54 sdlpt %s pt %d %s\n56 sdlup 0\n" % (graph, idx, press, graph, idx, shift(press, 0, -6 if press.endswith(" -2") else 6))
    f = 80
    s += '%d save "%s/before.json"\n' % (f - 10, d)
    s += "%d pts %s\n%d sdlpt %s pt %d %s\n%d sdldown 0\n" % (f, graph, f + 2, graph, idx, press, f + 5)
    f += 8
    for p in places.split():
        s += "%d sdlpt %s %s\n" % (f, graph, p.replace(",", " "))
        f += 4
    s += '%d sdlup 0\n%d pts %s\n%d save "%s/after.json"\n%d undo\n%d save "%s/undone.json"\n' % (f, f + 4, graph, f + 6, d, f + 10, f + 14, d)
    open(d + "/in.txt", "w", encoding="utf-8").write(s)
    e = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=d, HOME=d + "/home", **env)
    r = subprocess.run([app, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", str(f + 18), "--dev-input", d + "/in.txt",
                        "--size", "1600x1000", "--ui-scale", "1", "--screenshot", d + "/x.ppm"] + a, env=e, capture_output=True, text=True, timeout=300, errors="replace")
    if os.path.exists(d + "/x.ppm") and not os.environ.get("KEEP"):
        os.remove(d + "/x.ppm")
    open(d + "/out.txt", "w", encoding="utf-8").write(r.stdout + "\n---\n" + r.stderr)
    if r.returncode:
        return None, ["the app failed (%d)" % r.returncode]
    if "not shown" in r.stdout:
        return None, ["%s is not on screen" % graph]
    if graph.startswith("edison."):
        blocks = re.findall(r"pts frame \d+: %s [^\n]*((?:\n  pt [^\n]*)+)" % re.escape(graph), r.stdout)
        if len(blocks) < 2 or blocks[0] == blocks[-1]:
            return None, ["the drag changed nothing"]
        return {"pt%d" % i: l.strip() for i, l in enumerate(blocks[-1].strip().split("\n"))}, []
    p = {}
    for k in ("before", "after", "undone"):
        p[k] = {}
        flat(json.load(open("%s/%s.json" % (d, k), encoding="utf-8")), "", p[k])
    keys = lambda x, y: sorted(k for k in set(p[x]) | set(p[y]) if p[x].get(k, "-") != p[y].get(k, "-"))
    diff = {k: p["after"].get(k, "-") for k in keys("before", "after")}
    bad = [] if diff else ["the drag changed nothing"]
    left = keys("before", "undone")
    if left:
        bad.append("one Undo leaves %d values changed (%s = %s, was %s)" % (len(left), left[0], p["undone"].get(left[0]), p["before"].get(left[0])))
    return diff, bad


def main():
    record = "--record" in sys.argv
    argv = [x for x in sys.argv[1:] if x != "--record"]
    app, tests, golden, out = argv[:4]
    want = {}
    if not record:
        for l in open(golden, encoding="utf-8"):
            if not l.startswith("#"):
                n, k, v = l.rstrip("\n").split("\t")
                want.setdefault(n, {})[k] = v
    rows, bad = [], []
    for name, case in CASES.items():
        if argv[4:] and name not in argv[4:]:
            continue
        got, errs = run(app, tests, out, name, case)
        got = got or {}
        rows += ["%s\t%s\t%s" % (name, k, text(v)) for k, v in got.items()]
        if not record:
            w = want.get(name, {})
            for k in sorted(set(w) | set(got)):
                if k not in w or k not in got or not same(w[k], text(got[k])):
                    errs.append("%s stores %s, recorded %s" % (k, text(got[k]) if k in got else "nothing", w.get(k, "nothing")))
        for x in errs:
            bad.append("%s: %s" % (name, x))
        print("%s %s: %d stored values" % ("ok -" if not errs else "FAIL", name, len(got)))
    if record:
        open(golden, "w", encoding="utf-8").write("# K-538 (plan step A10): what each curve editor stores for one recorded drag. editor, value's place, value\n" + "\n".join(rows) + "\n")
    print("\n".join(bad))
    return 1 if bad else 0


sys.exit(main())
