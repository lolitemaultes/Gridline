#!/usr/bin/env python3
"""K-691: words in four graphs with nothing running through them, in English and the language with the longest words.
Convolver: "tempo" beside its line at the far left, in the middle and at the far right; "Flat - click to add a point".
Kerf: the LFO page's "Off (every depth 0)" with each shape; the ruler's last time, whole or left out.
Sampler (Gridline's own plugin view): the letters L and R clear of the start line and its flag.
A word is found through the app's own list of texts, and the picture under it is read: only the word on one plain colour."""
import glob, json, math, os, shutil, struct, subprocess, sys, wave, zlib
app, song, out = sys.argv[1:4]
fails = 0
def expect(ok, what):
    global fails
    print("%s - %s" % ("ok" if ok else "FAILED", what), flush=True)
    fails += 0 if ok else 1
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)

def env(d, lang, **more):
    e = dict(os.environ, GRIDLINE_LANG=lang, GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"), GRIDLINE_HIDE_PLUGINS="all", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1")
    return dict(e, **more)

def ppm(path):
    with open(path, "rb") as f:
        assert f.readline().strip() == b"P6"
        w, h = map(int, f.readline().split())
        f.readline()
        return w, h, f.read()

HIDE = [x for w in ("playlist", "browser", "piano", "mixer", "rack") for x in ("--hide", w)]
def run(name, lang, project, args, keys=""):
    d = os.path.join(out, name + "-" + lang)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "k"), "w") as f: f.write(keys)
    a, shot = os.path.join(d, "a.tsv"), os.path.join(d, "last.ppm")
    p = subprocess.run([app, project, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "130", "--size", "1500x1100", "--ui-scale", "1",
                        "--dev-input", os.path.join(d, "k"), "--align-audit", a, "--screenshot", shot] + HIDE + args,
                       env=env(d, lang), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    if not os.path.exists(shot) or not os.path.exists(a + ".texts.tsv"):
        print(p.stdout.decode("utf-8", "replace")[-1500:])
        expect(False, "%s %s: the app wrote its picture and its texts" % (name, lang))
        sys.exit(1)
    with open(a + ".texts.tsv", encoding="utf-8") as f: rows = [l.rstrip("\n").split("\t") for l in f]
    pic = ppm(shot)
    os.remove(shot)
    return [(r[8].replace(" ", ""), float(r[1]), float(r[2]), float(r[3]), float(r[4]), r[6]) for r in rows if len(r) > 8 and r[1].replace(".", "").isdigit()], pic

def strays(pic, x, y, w, h):
    """Share of the pixels in the rectangle that are neither the commonest colour nor a mix of it with the word's colour."""
    W, H, px = pic
    pts = [tuple(px[3 * (j * W + i):3 * (j * W + i) + 3]) for j in range(round(y), round(y + h)) for i in range(round(x), round(x + w))]
    bg = max(set(pts), key=pts.count)
    ink = max(pts, key=lambda p: sum((a - b) ** 2 for a, b in zip(p, bg)))
    v = [a - b for a, b in zip(ink, bg)]
    vv = sum(c * c for c in v) or 1
    n = 0
    for p in pts:
        q = [a - b for a, b in zip(p, bg)]
        t = min(1.0, max(0.0, sum(a * b for a, b in zip(q, v)) / vv))
        n += math.sqrt(sum((a - t * b) ** 2 for a, b in zip(q, v))) > 12
    return n / max(1, len(pts)), pts.count(bg) / max(1, len(pts))

def catalogue(lang, msg):
    if lang == "en": return msg
    lines = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "i18n", lang + ".po"), encoding="utf-8").read().split("\n")
    i = lines.index('msgid "%s"' % msg)
    return lines[i + 1][8:-1] or msg

def clean(name, lang, texts, pic, word):
    hit = [t for t in texts if t[0] == word.replace(" ", "")]
    expect(len(hit) == 1, "%s %s: \"%s\" is there once (%d)" % (name, lang, word, len(hit)))
    if not hit: return None
    s, plain = strays(pic, *hit[0][1:5])
    expect(s <= 0.01 and plain >= 0.4, "%s %s: nothing runs through \"%s\" (%.0f %% other colours, %.0f %% plain)" % (name, lang, word, 100 * s, 100 * plain))
    return hit[0]

conv = ["--plugin", "gl.convolver", "--param", "5", "1"]
for lang in ("en", "pt_BR"):
    word = catalogue(lang, "tempo")
    for name, more in (("tempo middle", ["--param", "23", "1"]), ("tempo right", ["--param", "6", "5", "--param", "11", "0.88"]), ("tempo left", ["--param", "6", "0"])):
        texts, pic = run(name.replace(" ", "-"), lang, song, conv + more)
        clean(name, lang, texts, pic, word)
        if name == "tempo middle": clean("flat", lang, texts, pic, catalogue(lang, "Flat - click to add a point"))

# Kerf with a loop whose length leaves no room for the ruler's last time
loop = os.path.join(out, "loop.wav")
with wave.open(loop, "wb") as f:
    f.setnchannels(2), f.setsampwidth(2), f.setframerate(44100)
    f.writeframes(b"".join(struct.pack("<hh", *(2 * [int(26000 * math.exp(-6 * ((i / 44100.0) % 0.35)) * math.sin(i * 0.05))])) for i in range(int(44100 * 1.41))))
doc = json.load(open(song))
doc["channels"][0]["plugin"] = {"type": "gl.slicer", "params": [], "data": loop}
kerf = os.path.join(out, "kerf.gridline.json")
json.dump(doc, open(kerf, "w"))
texts, pic = run("kerf-ruler", "en", kerf, ["--chan", "0"])
zero = [t for t in texts if t[0] == "0.2"]
ruler = [t for t in texts if zero and t[2] == zero[0][2]]
expect(len(ruler) >= 12, "Kerf: the ruler's times are there (%d)" % len(ruler))
expect(not [t for t in ruler if t[5] == "1"], "Kerf: every time on the ruler is whole (cut: %s)" % [t[0] for t in ruler if t[5] == "1"])
scroll = [t for t in texts if t[0] == "LFO"]
def click(at, t): return "%d move %d %d\n%d down 0\n%d up 0\n%d move 3 3\n" % (at, t[1] + t[3] / 2, t[2] + t[4] / 2, at + 3, at + 5, at + 8)
if scroll:
    texts, pic = run("kerf-lfo", "en", kerf, ["--chan", "0"], click(50, scroll[0]))
    clean("Kerf LFO, as it opens", "en", texts, pic, "Off (every depth 0)")
    for shape in ("Tri", "Sawup", "Sawdn", "Square", "Random"):
        at = [q for q in texts if q[0] == shape]
        expect(len(at) == 1, "Kerf LFO: the shape %s is there" % shape)
        if at:
            more, pic = run("kerf-lfo-" + shape, "en", kerf, ["--chan", "0"], click(50, scroll[0]) + click(70, at[0]))
            clean("Kerf LFO " + shape, "en", more, pic, "Off (every depth 0)")
else: expect(False, "Kerf: the LFO page's tab is there")

# Sampler: in the app this view shows only in the editors' check and in the plugin version, so it is read from the check's picture
def png(path):
    b = open(path, "rb").read()
    at, idat = 8, b""
    while at < len(b):
        n, kind = struct.unpack(">I4s", b[at:at + 8])
        if kind == b"IHDR": w, h, depth, ctype = struct.unpack(">IIBB", b[at + 8:at + 18])
        if kind == b"IDAT": idat += b[at + 8:at + 8 + n]
        at += n + 12
    bpp = {2: 3, 6: 4}[ctype]
    raw, prev, rows = zlib.decompress(idat), bytearray(w * bpp), []
    for y in range(h):
        f, line = raw[y * (w * bpp + 1)], bytearray(raw[y * (w * bpp + 1) + 1:(y + 1) * (w * bpp + 1)])
        for i in range(len(line)) if f else ():
            a, up, c = line[i - bpp] if i >= bpp else 0, prev[i], prev[i - bpp] if i >= bpp else 0
            if f == 4: pa, pb, pc = abs(up - c), abs(a - c), abs(a + up - 2 * c)
            line[i] = (line[i] + (a if f == 1 else up if f == 2 else (a + up) // 2 if f == 3 else a if pa <= pb and pa <= pc else up if pb <= pc else c)) & 255
        rows.append([tuple(line[i:i + 3]) for i in range(0, len(line), bpp)])
        prev = line
    return rows
d = os.path.join(out, "sampler")
os.makedirs(os.path.join(d, "home"))
shutil.copy(song, os.path.join(d, "f.gridline.json"))
subprocess.run([app, os.path.join(d, "f.gridline.json"), "--hidden", "--no-ui-sounds", "--size", "2600x1700", "--frames", "600000", "--screenshot", os.path.join(d, "last.ppm"), "--layout-audit", d] + HIDE,
               env=env(d, "en", GRIDLINE_AUDIT_ONLY="gl.sampler", GRIDLINE_AUDIT_FULL="1", GRIDLINE_AUDIT_NOMARK="1", GRIDLINE_AUDIT_ONE_WIDTH="1"),
               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=300)
found = glob.glob(os.path.join(d, "full", "*.png"))
expect(len(found) == 1, "Sampler: the check wrote the editor's picture")
if found:
    rows = png(found[0])
    # the start line: the first column of the wave's field that is bright from top to bottom
    lum = lambda p: sum(p)
    best = max(range(20, 80), key=lambda x: sum(lum(rows[y][x]) for y in range(100, 170)))
    bright = lambda x, y: lum(rows[y][x]) - lum(rows[y][best + 14]) > 45
    def ink(y0, y1): return [x for x in range(best + 2, best + 14) if any(bright(x, y) for y in range(y0, y1))]
    for name, y0, y1 in (("L", 100, 108), ("R", 135, 143)):
        cols = ink(y0, y1)
        expect(cols and cols[0] >= best + 8, "Sampler: %s stands clear of the start line and its flag (line at %d, letter from %s)" % (name, best, cols[:1]))
print("%d failed" % fails)
sys.exit(1 if fails else 0)
