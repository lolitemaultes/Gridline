#!/usr/bin/env python3
"""Gridline 0.8.0: Waveshaper's live level and the words in its graph. The live dot and line lie under the pointer's readout, not over
its numbers (the overlap crawl met them there by chance); at a low level the line starts below "UNITY (y = x)"; the level's own words
keep one gap to the line at every level, and the curve does not run through them.

    python3 k539_waveshaper_live_app.py <gridline-app> <song> <outdir>
"""
import json, math, os, shutil, struct, subprocess, sys, wave
app, song, out = map(os.path.abspath, sys.argv[1:4])
fails = 0
def expect(ok, what):
    global fails
    print("%s - %s" % ("ok" if ok else "FAILED", what), flush=True)
    fails += 0 if ok else 1
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)

def ppm(path):
    with open(path, "rb") as f:
        assert f.readline().strip() == b"P6"
        w, h = map(int, f.readline().split())
        f.readline()
        return w, h, f.read()

def run(name, project, args, keys, frames=300):
    d = os.path.join(out, name)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "k"), "w") as f: f.write(keys)
    a, shot = os.path.join(d, "a.tsv"), os.path.join(d, "last.ppm")
    hide = [x for w in ("playlist", "browser", "piano", "mixer", "rack") for x in ("--hide", w)]
    p = subprocess.run([app, project, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", str(frames), "--size", "1500x1100", "--ui-scale", "1",
                        "--dev-input", os.path.join(d, "k"), "--align-audit", a, "--screenshot", shot] + hide + args,
                       env=dict(os.environ, GRIDLINE_LANG="en", GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"), GRIDLINE_HIDE_PLUGINS="all",
                                SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1"), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    if not os.path.exists(shot) or not os.path.exists(a + ".texts.tsv"):
        print(p.stdout.decode("utf-8", "replace")[-1500:])
        expect(False, "%s: the app wrote its picture and its texts" % name)
        sys.exit(1)
    with open(a + ".texts.tsv", encoding="utf-8") as f: rows = [l.rstrip("\n").split("\t") for l in f]
    pic = ppm(shot)
    os.remove(shot)
    return [(r[8].replace(" ", ""), float(r[1]), float(r[2]), float(r[3]), float(r[4]), r[6]) for r in rows if len(r) > 8 and r[1].replace(".", "").isdigit()], pic

def at(pic, x, y):
    i = 3 * (round(y) * pic[0] + round(x))
    return tuple(pic[2][i:i + 3])

doc = json.load(open(song))
# a tone that never changes, on the kick's channel. The song starts it again in every bar, and it is longer than a bar: one or two of
# them sound at a time, 6 dB apart. held: the channel plays one voice, so the level is the same in every picture
def steady(name, level, held=False):
    tone, song2 = os.path.join(out, name + ".wav"), os.path.join(out, name + ".gridline.json")
    with wave.open(tone, "wb") as f:
        f.setnchannels(2), f.setsampwidth(2), f.setframerate(44100)
        f.writeframes(b"".join(struct.pack("<hh", *(2 * [level if i // 50 % 2 else -level])) for i in range(44100 * 8)))
    doc["channels"][0]["plugin"] = {"type": "gl.sampler", "params": [], "data": tone}
    doc["channels"][0]["mono"] = held
    for p in doc["patterns"]:
        if "20" in p.get("steps", {}): p["steps"]["20"] = [120] + [0] * 15
    json.dump(doc, open(song2, "w"))
    return song2

def live_line(pic, x0, x1, y0, y1):  # the dashed line: the column that differs most from those 4 px beside it, all the way down
    def off(x): return sum(max(abs(a - b) for a, b in zip(at(pic, x, y), at(pic, x + side, y))) for y in range(round(y0), round(y1)) for side in (-4, 4))
    return max(range(round(x0), round(x1)), key=off)
wave_args = ["--fx", "0", "0", "--plugin", "gl.waveshaper", "--play"]
quiet = steady("quiet-tone", 5000)
def dot(texts, pic):  # where the live level stands: its line, on the straight curve; None: no level yet
    unity, live = [t for t in texts if t[0].startswith("UNITY")], [t for t in texts if t[0].startswith("IN") and t[0].endswith("dB")]
    ends = [t for t in texts if t[0] == "+1"]
    if len(unity) != 1 or len(live) != 1 or len(ends) != 2: return None
    x0, y0 = unity[0][1] - 5, unity[0][2] - 3
    x1, y1 = max(t[1] + t[3] / 2 for t in ends), max(t[2] for t in ends) - 3.5  # (the lower "+1" stands 3.5 px under the graph)
    px = live_line(pic, x0 + 7, x1 - 6, y0 + 23, y0 + 63)
    return px, y1 - (px - x0) / (x1 - x0) * (y1 - y0)
held = steady("held-tone", 10000, True)  # (as loud as two of the quiet tone)
at0 = dot(*run("wave", held, wave_args, "3 move 3 3\n"))
expect(at0 is not None, "its graph and the live level are there")
if at0:
    # (the sound runs in its own time: if it was only just starting in one of the pictures, again; up to three tries)
    for go in range(3):
        texts, pic = run("wave-readout%d" % go, held, wave_args, "3 move 3 3\n150 move %d %d\n" % (at0[0] - 70, at0[1] + 17))
        pill, now = [t for t in texts if t[0].startswith("in") and "out" in t[0]], dot(texts, pic)
        met = len(pill) == 1 and now and pill[0][1] < now[0] < pill[0][1] + pill[0][3] and pill[0][2] - 2 < now[1] < pill[0][2] + pill[0][4] + 2
        if met: break
        if now: at0 = now
    expect(met, "the readout lies where the live dot is (%s, %s)" % (now, pill and pill[0][1:5]))
    if met:
        x, y, w, h = pill[0][1:5]
        # its letters are grey: a pixel with much more blue than red is the dot's
        blue = sum(at(pic, i, j)[2] - at(pic, i, j)[0] > 60 for i in range(round(x), round(x + w)) for j in range(round(y), round(y + h)))
        expect(blue == 0, "the live dot lies under the readout, not over its numbers (%d of its pixels)" % blue)
# a low level: the live line stands where the words "UNITY (y = x)" are, and starts below them
for go in range(3):
    texts, pic = run("wave-low%d" % go, steady("low-tone", 4600, True), wave_args, "3 move 3 3\n")
    word, now = [t for t in texts if t[0].startswith("UNITY")], dot(texts, pic)
    px = now and now[0]
    met = word and now and word[0][1] < px < word[0][1] + word[0][3]
    if met: break
expect(met, "at a low level the live line stands under the words (%s, %s)" % (px, word and word[0][1:5]))
if met:
    x, y, w, h = word[0][1:5]
    blue = sum(at(pic, i, j)[2] - at(pic, i, j)[0] > 40 for i in range(round(px) - 2, round(px) + 3) for j in range(round(y), round(y + h)))
    expect(blue == 0, "the live line does not run through \"UNITY (y = x)\" (%d of its pixels)" % blue)
# the live level's words "IN ... dB": the same place at every level, for both signs of the curve and with every preset, in both themes;
# round them nothing but the empty row (no curve, live line, dot or point of the curve)
seen, places = [], set()
def words(name, project, args, what):
    for go in range(3):  # (a sound that was only just starting: again)
        texts, pic = run("%s-%d" % (name, go), project, wave_args + args, "3 move 3 3\n", 90 + 60 * go)
        now = [t for t in texts if t[0].startswith("IN") and t[0].endswith("dB")]
        if now: break
    mid, unity = [t for t in texts if t[0] in ("0", "0.5", "-1")], [t for t in texts if t[0].startswith("UNITY")]
    if len(now) != 1 or len(unity) != 1:
        expect(False, "%s: the live level's words are there" % what)
        return
    x, y, w, h = now[0][1:5]
    seen.append(float(now[0][0][2:-2]))
    places.add((x, y))
    row = sorted(t[1:4] for t in mid if abs(t[2] - y) < 2)  # the axis numbers on their row: left end and middle
    apart = len(row) == 2 and row[0][0] + row[0][2] + 8 <= x and x + w + 8 <= row[1][0]
    x0, y0, x1, y1 = round(x) - 3, round(y) - 1, round(x + w) + 3, round(y + h) + 1
    ring = [at(pic, i, j) for i in range(x0, x1) for j in (y0, y1)] + [at(pic, i, j) for j in range(y0, y1) for i in (x0, x1)]
    free = max(max(c) - min(c) for c in zip(*ring))
    expect(apart and free <= 12, "%s, %s: the words stand alone on the axis row (%s, ring %d)" % (what, now[0][0], row, free))
tones = {n: steady("tone%d" % n, n) for n in (6, 20, 60, 180, 550, 1700, 5000, 10000, 20000, 32000)}
for sign, args in (("|IN| to |OUT|", []), ("-1 to +1", ["--param", "20", "0"])):
    for theme in ([], ["--light"]):
        for n in tones: words("tone%d%s%s" % (n, "b" * bool(args), theme and "-light" or ""), tones[n], args + theme, sign + (theme and ", Light" or ", Dark"))
expect(min(seen) < -60 and max(seen) > -3, "the levels went from low to high (%.1f to %.1f dB)" % (min(seen), max(seen)))
for k, name in enumerate(("Linear", "Soft saturate", "Hard clip", "Fold", "Steps", "Gentle knee", "Cubic soft", "Drum clip", "Bass round", "Vocal air", "Bus tape", "Double fold",
                          "Ten steps", "Third harmonic", "Square drive", "Sine curve", "Quiet gap", "Rounded steps", "Exponential", "Soft asymmetry")):
    for args in ([], ["--param", "20", "0"]):
        words("preset%d%s" % (k, "b" * bool(args)), quiet, ["--preset", str(k)] + args + (["--light"] if k % 2 else []), name)
expect(len(places) == 1, "the words stood in one place all the time (%s)" % sorted(places))
print("%d failed" % fails)
sys.exit(1 if fails else 0)
