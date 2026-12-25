#!/usr/bin/env python3
"""Gridline 0.8.0: Loudness' level history. While a loud sound played, the bars of the gain taken off ran through the legend's words.
The legend has a line of its own now: nothing of the graph is drawn on it.

    python3 c080_loudness_legend_app.py <gridline-app> <song> <outdir>
"""
import json, os, shutil, struct, subprocess, sys, wave
app, song, out = map(os.path.abspath, sys.argv[1:4])
fails = 0
def expect(ok, what):
    global fails
    print("%s - %s" % ("ok" if ok else "FAILED", what), flush=True)
    fails += 0 if ok else 1
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)

# a loud tone that never changes, on the kick's channel
tone, loud = os.path.join(out, "tone.wav"), os.path.join(out, "loud.gridline.json")
with wave.open(tone, "wb") as f:
    f.setnchannels(2), f.setsampwidth(2), f.setframerate(44100)
    f.writeframes(b"".join(struct.pack("<hh", *(2 * [30000 if i // 50 % 2 else -30000])) for i in range(44100 * 8)))
doc = json.load(open(song))
doc["channels"][0]["plugin"] = {"type": "gl.sampler", "params": [], "data": tone}
for p in doc["patterns"]:
    if "20" in p.get("steps", {}): p["steps"]["20"] = [120] + [0] * 15
json.dump(doc, open(loud, "w"))

def run(name, args, size, frames):
    d = os.path.join(out, name)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "k"), "w") as f: f.write("3 move 3 3\n")
    a, shot = os.path.join(d, "a.tsv"), os.path.join(d, "x.ppm")
    hide = [x for w in ("playlist", "browser", "piano", "mixer", "rack") for x in ("--hide", w)]
    p = subprocess.run([app, loud, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", str(frames), "--size", size, "--ui-scale", "1",
                        "--dev-input", os.path.join(d, "k"), "--align-audit", a, "--screenshot", shot, "--fx", "0", "0", "--plugin", "gl.emphasis", "--play"] + hide + args,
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
        pix = f.read()
    if not os.environ.get("KEEP_PICTURES"): os.remove(shot)
    return [(r[8], *map(float, r[1:5])) for r in rows if len(r) > 8 and r[1].replace(".", "").isdigit()], (w, h, pix)

def pink(pic, x0, x1, y0, y1):  # the bars of the gain taken off; the words and the grid are nearly grey, the output is green
    n = 0
    for y in range(round(y0), min(pic[1], round(y1))):
        for x in range(round(x0), min(pic[0], round(x1))):
            r, g, b = pic[2][3 * (y * pic[0] + x):3 * (y * pic[0] + x) + 3]
            n += r - g > 25 and b - g > 5
    return n

for name, size, args in (("dark", "1500x1100", []), ("light", "1500x1100", ["--light"]), ("legacy", "1500x1100", ["--param", "14", "0"]),
                         ("small window", "1000x640", [])):
    # (the sound runs in its own time: up to four pictures, until the bars are as far left as the legend)
    for go in range(4):
        texts, pic = run("%s%d" % (name.replace(" ", "-"), go), args, size, 420 + 250 * go)
        word = [[t for t in texts if t[0] == k][:1] for k in ("Output", "Gaintakenoff", "Ceiling")]
        if not all(word): break
        (_, ox, oy, ow, oh), (_, gx, gy, gw, gh), (_, cx, cy, cw, ch) = [w[0] for w in word]
        bars = pink(pic, ox, cx + cw, oy - 6, oy + 70) - pink(pic, ox + ow + 1, gx - 1, oy, oy + oh) - pink(pic, gx + gw + 1, cx - 1, gy, gy + gh)
        if bars > 300: break
    expect(all(word), "Loudness, %s: the legend's three names are there" % name)
    if not all(word): continue
    expect(bars > 300, "Loudness, %s: the bars of the gain taken off stand around or under the legend (%d pixels)" % (name, bars))
    for k, x, y, w, h in (word[0][0], word[1][0], word[2][0]):
        n = pink(pic, x, x + w, y - 1, y + h)
        expect(n == 0, "Loudness, %s: nothing runs through \"%s\" (%d coloured pixels)" % (name, k, n))
    n = pink(pic, cx + cw + 2, cx + cw + 200, cy - 1, cy + ch)
    expect(n == 0, "Loudness, %s: nothing of the graph is on the legend's line (%d coloured pixels)" % (name, n))
print("%d failed" % fails)
sys.exit(1 if fails else 0)
