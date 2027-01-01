#!/usr/bin/env python3
"""Gridline 0.8.0: Plumb's "Pitch" graph. A voice that jumps by more than half an octave used to draw its line through the words
"detected" and "corrected" of the legend. The song here jumps between two notes all the time; the legend's line stays empty.

    python3 c081_plumb_legend_app.py <gridline-app> <song> <outdir>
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

voice, jumps = os.path.join(out, "voice.wav"), os.path.join(out, "voice.gridline.json")
with wave.open(voice, "wb") as f:
    f.setnchannels(2), f.setsampwidth(2), f.setframerate(44100)
    phase, data = 0.0, []
    for i in range(44100 * 8):
        phase += 2 * math.pi * (330 if (i / 44100.0) % 0.5 < 0.2 else 147) / 44100
        data.append(struct.pack("<hh", *(2 * [int(9000 * (math.sin(phase) + 0.4 * math.sin(2 * phase) + 0.2 * math.sin(3 * phase)))])))
    f.writeframes(b"".join(data))
with open(song, encoding="utf-8") as f: doc = json.load(f)
doc["channels"][0]["plugin"] = {"type": "gl.sampler", "params": [], "data": voice}
for c in doc["channels"][1:]: c["muted"] = True
for p in doc["patterns"]:
    if "20" in p.get("steps", {}): p["steps"]["20"] = [120] + [0] * 15
with open(jumps, "w", encoding="utf-8") as f: json.dump(doc, f)

def run(name, args, frames):
    d = os.path.join(out, name)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "k"), "w") as f: f.write("3 move 3 3\n")
    a, shot = os.path.join(d, "a.tsv"), os.path.join(d, "last.ppm")
    hide = [x for w in ("playlist", "browser", "piano", "mixer", "rack") for x in ("--hide", w)]
    p = subprocess.run([app, jumps, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", str(frames), "--size", "1500x1100", "--ui-scale", "1",
                        "--dev-input", os.path.join(d, "k"), "--align-audit", a, "--screenshot", shot, "--fx", "0", "0", "--plugin", "gl.pitcher", "--play"] + hide + args,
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
    os.remove(shot)
    return [(r[8].replace(" ", ""), float(r[1]), float(r[2]), float(r[3]), float(r[4])) for r in rows if len(r) > 8 and r[1].replace(".", "").isdigit()], (w, h, pix)

def coloured(pic, x0, x1, y0, y1):  # the two lines are blue and amber, the words, rows and grid nearly grey
    n = 0
    for y in range(round(y0), round(y1)):
        for x in range(round(x0), round(x1)):
            i = 3 * (y * pic[0] + x)
            n += max(pic[2][i:i + 3]) - min(pic[2][i:i + 3]) > 70
    return n

for name, args in (("dark", []), ("light", ["--light"])):
    # (the sound runs in its own time: up to five pictures, until one has jumps that leave the graph at its top)
    for go in range(5):
        texts, pic = run("%s%d" % (name, go), args, 300 + 45 * go)
        word, now = [t for t in texts if t[0] == "corrected"], [t for t in texts if t[0] == "now"]
        if len(word) != 1 or len(now) != 1: break
        x, y, w, h = word[0][1:]
        left, right, low = x - 80, now[0][1] + now[0][3], now[0][2]
        jumps_seen = coloured(pic, left, right, y + h + 8, y + h + 14)
        if jumps_seen: break
    expect(len(word) == 1 and len(now) == 1, "Plumb %s: the legend and the graph are there" % name)
    if len(word) != 1 or len(now) != 1: continue
    expect(jumps_seen, "Plumb %s: the voice jumps out of the graph's top (%d coloured pixels there)" % (name, jumps_seen))
    line = coloured(pic, x, right, y, y + h)  # from the word on: the legend's own two marks lie left of it
    expect(line == 0, "Plumb %s: nothing of it lies on the legend's line (%d coloured pixels)" % (name, line))
    rows = [t for t in texts if t[0][-1:].isdigit() and t[0][0] in "ABCDEFG" and t[1] + t[3] < x - 60 and y + 4 < t[2] < low]
    expect(len(rows) == 13, "Plumb %s: every note row keeps its name (%d of 13)" % (name, len(rows)))
sys.exit(1 if fails else 0)
