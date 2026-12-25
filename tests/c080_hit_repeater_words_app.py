#!/usr/bin/env python3
"""Gridline 0.8.0: Hit Repeater's level display. While a loud sound played, the output's line ran through "-24 dB" and "-48 dB" and
along the words "Input" and "Output". The words have a line and a column of their own now; the levels stay out of both.

    python3 c080_hit_repeater_words_app.py <gridline-app> <song> <outdir>
"""
import os, shutil, subprocess, sys
app, song, out = map(os.path.abspath, sys.argv[1:4])
fails = 0
def expect(ok, what):
    global fails
    print("%s - %s" % ("ok" if ok else "FAILED", what), flush=True)
    fails += 0 if ok else 1
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)

def run(name, args, frames):
    d = os.path.join(out, name)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "k"), "w") as f: f.write("3 move 3 3\n")
    a, shot = os.path.join(d, "a.tsv"), os.path.join(d, "x.ppm")
    hide = [x for w in ("playlist", "browser", "piano", "mixer", "rack") for x in ("--hide", w)]
    p = subprocess.run([app, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", str(frames), "--size", "1200x900", "--ui-scale", "1",
                        "--dev-input", os.path.join(d, "k"), "--align-audit", a, "--screenshot", shot, "--fx", "0", "0", "--plugin", "gl.hitloop", "--play"] + hide + args,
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

def coloured(pic, x0, x1, y0, y1):  # the output is blue, the dB numbers, the input and the grid nearly grey
    n = 0
    for y in range(round(y0), round(y1)):
        for x in range(round(x0), round(x1)):
            i = 3 * (y * pic[0] + x)
            n += max(pic[2][i:i + 3]) - min(pic[2][i:i + 3]) > 70
    return n

for name, args in (("dark", []), ("light", ["--light"])):
    # (the sound runs in its own time: up to five pictures, until one shows a loud level)
    for go in range(5):
        texts, pic = run("%s%d" % (name, go), args, 70 + 20 * go)
        word = {k: [t for t in texts if t[0] == k] for k in ("Input", "Output", "-24dB", "-48dB")}
        if any(len(v) != 1 for v in word.values()): break
        (_, ix, iy, iw, ih), (_, ox, oy, ow, oh), (_, ax, ay, aw, ah), (_, bx, by, bw, bh) = [word[k][0] for k in word]
        loud = coloured(pic, ax - 250, ax - 14, ay - 4, ay)  # the output just over -24 dB, left of the numbers
        if loud: break
    found = all(len(v) == 1 for v in word.values())
    expect(found, "Hit Repeater %s: the two names and the two dB numbers are there" % name)
    if not found: continue
    expect(loud, "Hit Repeater %s: a loud sound is on the display (%d coloured pixels)" % (name, loud))
    n = coloured(pic, ox + ow + 3, ax + aw, oy - 4, oy + oh + 1)
    expect(n == 0, "Hit Repeater %s: the levels stay under the line of the names (%d coloured pixels)" % (name, n))
    n = coloured(pic, ix, ix + iw, iy - 4, iy + ih)
    expect(n == 0, "Hit Repeater %s: nothing lies on \"Input\" (%d coloured pixels)" % (name, n))
    n = coloured(pic, ax - 2, ax + aw, ay - 6, by + bh + 4)
    expect(n == 0, "Hit Repeater %s: the levels stay out of the numbers' column (%d coloured pixels)" % (name, n))
sys.exit(1 if fails else 0)
