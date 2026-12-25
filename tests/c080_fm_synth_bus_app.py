#!/usr/bin/env python3
"""Gridline 0.8.0: FM Synth, algorithms 6 and 7 (three operators on the bus): the third box keeps clear of the words "OUT BUS". It touched
their first letter.

    python3 c080_fm_synth_bus_app.py <gridline-app> <song> <outdir>
"""
import os, shutil, subprocess, sys
app, song, out = map(os.path.abspath, sys.argv[1:4])
fails = 0
def expect(ok, what):
    global fails
    print("%s - %s" % ("ok" if ok else "FAILED", what), flush=True)
    fails += 0 if ok else 1
shutil.rmtree(out, ignore_errors=True)

def run(name, algo, args):
    d = os.path.join(out, name)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "k"), "w") as f: f.write("3 move 3 3\n")
    a, shot = os.path.join(d, "a.tsv"), os.path.join(d, "last.ppm")
    hide = [x for w in ("playlist", "browser", "piano", "mixer", "rack") for x in ("--hide", w)]
    p = subprocess.run([app, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "120", "--size", "1500x1100", "--ui-scale", "1", "--chan", "0",
                        "--plugin", "gl.fm", "--param", "32", algo, "--dev-input", os.path.join(d, "k"), "--align-audit", a, "--screenshot", shot] + hide + args,
                       env=dict(os.environ, GRIDLINE_LANG="en", GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"), GRIDLINE_HIDE_PLUGINS="all",
                                SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1"), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    if not os.path.exists(shot) or not os.path.exists(a + ".texts.tsv"):
        print(p.stdout.decode("utf-8", "replace")[-1500:])
        expect(False, "%s: the app wrote its picture and its texts" % name)
        sys.exit(1)
    with open(a + ".texts.tsv", encoding="utf-8") as f: rows = [l.rstrip("\n").split("\t") for l in f]
    with open(shot, "rb") as f:
        assert f.readline().strip() == b"P6"
        w, h = map(int, f.readline().split())
        f.readline()
        pic = (w, h, f.read())
    os.remove(shot)
    return [(r[8].replace(" ", ""), float(r[1]), float(r[2]), float(r[3]), float(r[4])) for r in rows if len(r) > 8 and r[1].replace(".", "").isdigit()], pic

def at(pic, x, y):
    i = 3 * (round(y) * pic[0] + round(x))
    return tuple(pic[2][i:i + 3])
def far(a, b): return max(abs(p - q) for p, q in zip(a, b))

for algo in ("5", "6"):
    for theme in ([], ["--light"]):
        name = "algorithm %d, %s" % (int(algo) + 1, theme and "Light" or "Dark")
        texts, pic = run("%s%d" % (algo, len(theme)), algo, theme)
        word = [t for t in texts if t[0] == "OUTBUS"]
        expect(len(word) == 1, "%s: the drawing shows its bus" % name)
        if not word: continue
        x, y, w, h = word[0][1:]
        # the 5 px before the word look like the empty ground behind it, on every row of the word
        differ = [(i, j) for j in range(2, int(h) - 2) for i in range(1, 6) if far(at(pic, x - i, y + j), at(pic, x + w + 5, y + j)) > 12]
        expect(not differ, "%s: 5 px of empty ground before the word (%d px of the box there)" % (name, len(differ)))
print("%d failed" % fails)
sys.exit(1 if fails else 0)
