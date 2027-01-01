#!/usr/bin/env python3
"""Gridline 0.8.0: the Sidechain Ducker's "Ducking over time" graph. The gain curve used to run through its own legend,
"gain (0 to -20 dB)", with the settings a new Ducker starts with. No curve lies on the legend or on the threshold's value.

    python3 c080_ducker_legend_app.py <gridline-app> <outdir>
"""
import os, shutil, subprocess, sys
app, out = map(os.path.abspath, sys.argv[1:3])
fails = 0
def expect(ok, what):
    global fails
    print("%s - %s" % ("ok" if ok else "FAILED", what), flush=True)
    fails += 0 if ok else 1
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)

def run(name, args):
    d = os.path.join(out, name)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "k"), "w") as f: f.write("3 move 3 3\n")
    a, shot = os.path.join(d, "a.tsv"), os.path.join(d, "x.ppm")
    hide = [x for w in ("playlist", "browser", "piano", "mixer", "rack") for x in ("--hide", w)]
    p = subprocess.run([app, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "60", "--size", "1200x900", "--ui-scale", "1",
                        "--dev-input", os.path.join(d, "k"), "--align-audit", a, "--screenshot", shot, "--fx", "0", "0", "--plugin", "gl.scduck"] + hide + args,
                       env=dict(os.environ, GRIDLINE_LANG="en", GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"), GRIDLINE_HIDE_PLUGINS="all",
                                SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1"), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
    if not os.path.exists(shot) or not os.path.exists(a + ".texts.tsv"):
        print(p.stdout.decode("utf-8", "replace")[-1500:])
        expect(False, "%s: the app wrote its picture and its texts" % name)
        sys.exit(1)
    with open(a + ".texts.tsv", encoding="utf-8") as f: rows = [l.rstrip("\n").split("\t") for l in f]
    with open(shot, "rb") as f:
        assert f.readline().strip() == b"P6"
        w, h = map(int, f.readline().split())
        f.readline()
        pix = f.read()
    os.remove(shot)
    return [(r[8], float(r[1]), float(r[2]), float(r[3]), float(r[4])) for r in rows if len(r) > 8 and r[1].replace(".", "").isdigit()], (w, h, pix)

def coloured(pic, x0, x1, y0, y1):  # the curves are green and orange, words and grid nearly grey
    n = 0
    for y in range(round(y0), round(y1)):
        for x in range(round(x0), round(x1)):
            i = 3 * (y * pic[0] + x)
            n += max(pic[2][i:i + 3]) - min(pic[2][i:i + 3]) > 70
    return n

SETS = (("start settings", []),
        ("lowest threshold", ["--param", "0", "-60"]),
        ("threshold -56 dB", ["--param", "0", "-56"]),
        ("highest threshold", ["--param", "0", "0"]),
        ("shortest release, ratio 20", ["--param", "3", "0.01", "--param", "1", "20"]),
        ("longest release", ["--param", "3", "1"]))
for look, light in (("dark", []), ("light", ["--light"])):
    for k, (name, args) in enumerate(SETS):
        texts, pic = run("%s%d" % (look, k), light + args)
        words = [t for t in texts if t[0] == "keylevel" or t[0].startswith(("gain(0to", "threshold-", "threshold0"))]
        expect(len(words) == 3, "%s, %s: the legend and the threshold's value are there (%d of 3)" % (look, name, len(words)))
        for t, x, y, w, h in words:
            n = coloured(pic, x, x + w, y, y + h)
            expect(n == 0, "%s, %s: nothing of the graph lies on \"%s\" (%d coloured pixels)" % (look, name, t, n))
sys.exit(1 if fails else 0)
