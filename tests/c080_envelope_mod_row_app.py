#!/usr/bin/env python3
"""Gridline 0.8.0: Envelope Mod, Engine "Simple": the last row of the LFO card ("Tempo sync", "Delay") lies inside its card. It ran over
the card's bottom edge.

    python3 c080_envelope_mod_row_app.py <gridline-app> <song> <outdir>
"""
import os, shutil, subprocess, sys
app, song, out = map(os.path.abspath, sys.argv[1:4])
fails = 0
def expect(ok, what):
    global fails
    print("%s - %s" % ("ok" if ok else "FAILED", what), flush=True)
    fails += 0 if ok else 1
shutil.rmtree(out, ignore_errors=True)

def run(name, keys, args):
    d = os.path.join(out, name)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "k"), "w") as f: f.write(keys)
    a, shot = os.path.join(d, "a.tsv"), os.path.join(d, "last.ppm")
    hide = [x for w in ("playlist", "browser", "piano", "mixer", "rack") for x in ("--hide", w)]
    p = subprocess.run([app, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "200", "--size", "1500x1100", "--ui-scale", "1", "--chan", "0", "--plugin", "gl.envctl",
                        "--dev-input", os.path.join(d, "k"), "--align-audit", a, "--screenshot", shot] + hide + args,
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

start, _ = run("start", "3 move 3 3\n", [])
simple = [t for t in start if t[0] == "Simple"]
expect(len(simple) == 1, "the Engine switch is there")
if simple:
    x, y = simple[0][1] + simple[0][3] / 2, simple[0][2] + simple[0][4] / 2
    for theme in ([], ["--light"]):
        name = theme and "Light" or "Dark"
        texts, pic = run(name, "20 move %d %d\n30 down 0\n34 up 0\n50 move 3 3\n" % (x, y), theme)
        word, field = [t for t in texts if t[0] == "Temposync"], [t for t in texts if t[0] == "Delay"]
        expect(len(word) == 1 and len(field) == 1, "%s: the Simple page is open" % name)
        if not word or not field: continue
        # down through the card beside the row (left of its word) and through the "Delay" field: where the card ends, and where the field ends
        mid = field[0][2] + field[0][4] / 2
        beside, through = word[0][1] - 6, field[0][1] + field[0][3] + 60
        card = next(j for j in range(1, 60) if far(at(pic, beside, mid + j), at(pic, beside, mid + j - 1)) > 6)
        low = max(j for j in range(1, card + 1) if far(at(pic, through, mid + j), at(pic, beside, mid + j)) > 6 or j == 1)
        expect(card - low >= 8, "%s: at least 8 px of the card lie under the row (%d)" % (name, card - low))
print("%d failed" % fails)
sys.exit(1 if fails else 0)
