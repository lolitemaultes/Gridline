#!/usr/bin/env python3
# Gridline - K-560: the Sheet music window (File > Export), in the app with a real pointer and keys.
#
#   menu      File > Export > Sheet music opens it, with the song's title and author
#   part      one part: the selected channel's, another one from the list, written for another instrument; the song stays
#   page      what stands on it is chosen, and kept for the next time; the paper too
#   pages     the arrows and the wheel turn them
#   save      a PDF file, and the window closes; no notes or no font: a line says so, nothing to save
#   python3 k560_sheet_app.py <gridline-app> <test_song.gridline.json> <out dir>
import json, os, re, shutil, subprocess, sys

APP, DEMO, OUT = sys.argv[1:4]
ASSETS = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets")
fails = 0


def check(ok, what, more=""):
    global fails
    print(("ok - " if ok else "FAIL: ") + what + ("" if ok else "\n   " + str(more)[:1200]))
    fails += 0 if ok else 1


def song(bars=4, notes=True, title="Golden morning"):
    d = json.load(open(DEMO))
    s = d.get("song", d)
    s["info"].update(title=title, author="Your name")
    s["channels"] = [c for c in s["channels"] if c["id"] in (25, 26)]
    s["channels"][0]["name"], s["channels"][1]["name"] = "Clarinet", "Piano"
    lead = [dict(start=b * 384 + i * 96, length=96, pitch=67 + 2 * i, velocity=100, word="la") for b in range(bars) for i in range(4)]
    left = [dict(start=b * 384, length=384, pitch=48, velocity=100) for b in range(bars)]
    s["patterns"] = [dict(s["patterns"][0], notes={"25": lead, "26": left} if notes else {}, steps={}, bars=bars)]
    s["playlist"] = [dict(id=900, length=bars * 384, pattern=19, start=0, track=0)] if notes else []
    s["harmony"] = dict(v=1, keys=[dict(id=940, pos=0, root=7, scale=1)], chords=[dict(id=950, start=0, length=384, symbol="G", root=7, quality="")])
    return d


def run(tag, script, d, settings=None, env=None, keep=False):
    out = os.path.join(OUT, tag)
    if not keep:
        shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "cfg", "home"), exist_ok=True)
    os.makedirs(os.path.join(out, "cfg", "gridline"), exist_ok=True)
    path = os.path.join(out, "song.gridline.json")
    json.dump(d, open(path, "w"))
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write("3 toasts clear\n4 typing off\n" + script.replace("OUT", out))
    cfg = os.path.join(out, "cfg", "gridline", "settings.json")
    if not keep:
        json.dump({"format": "gridline-settings", "values": dict({"sheet.paper": "a4"}, **(settings or {}))}, open(cfg, "w"))
    e = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"), HOME=os.path.join(out, "cfg", "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_DEV_SCORE="1", GRIDLINE_NO_PLUGIN_SCAN="1",
             GRIDLINE_QUIET_WINDOWS="1", **(env or {}))
    r = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--dev-input", os.path.join(out, "in.txt")], env=e, capture_output=True, text=True, timeout=180)
    open(os.path.join(out, "run.log"), "w").write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    if r.returncode != 0:
        print("FAIL: %s: gridline-app ended with %d" % (tag, r.returncode))
        sys.exit(1)
    return r.stdout


def states(out):
    return [dict(open=m[0] == "1", one=m[1] == "1", channel=int(m[2]), written=int(m[3]), parts=int(m[4]), pages=int(m[5]), page=int(m[6]), heads=int(m[7]), words=int(m[8]), chords=int(m[9]), paper=m[10], title=m[11],
                 composer=m[12], name=m[13], file=m[14], made=int(m[15]), painted=int(m[16]), listed=int(m[17]))
            for m in re.findall(r'sheet open (\d) one (\d) channel (\d+) written (-?\d+) parts (\d+) pages (\d+) page (\d+) heads (\d+) words (\d+) chords (\d+) paper (\S+) title "(.*?)" composer "(.*?)" name "(.*?)" file "(.*?)" made (\d+) painted (\d+) listed (\d+)', out)]


ITEM = lambda f, n: '%d atitem "%s"\n%d down 0\n%d up 0\n' % (f, n, f + 2, f + 3)
AT = lambda f, x, y: "%d move %d %d\n%d down 0\n%d up 0\n" % (f, x, y, f + 2, f + 3)  # (the switches' parts, in the window as it opens)
WHOLE, ONE, LETTER = (443, 194), (528, 194), (528, 226)
STATE = "%d parts score sheet state\n"
OPEN = "8 parts score sheet open\n"
QUIT = "%d quit discard\n"

os.makedirs(OUT, exist_ok=True)
S = song()

# ---- menu ----
FILE = AT(8, 63, 25) + ITEM(16, "Export") + ITEM(26, "Sheet music...")
st = states(run("menu", FILE + STATE % 36 + "38 parts score sheet state\n40 sdlkey Escape down\n41 sdlkey Escape up\n" + STATE % 46 + QUIT % 50, S))
check(st[0]["open"] and not st[0]["one"] and st[0]["title"] == "Golden morning" and st[0]["composer"] == "Your name", "menu: File > Export > Sheet music opens it, with the song's title and author", st)
check(st[0]["parts"] == 2 and st[0]["heads"] == 20 and st[0]["words"] == 16 and st[0]["chords"] == 1 and st[0]["pages"] == 1, "menu: both channels, every note once", st)
check(st[1]["made"] == st[0]["made"] and st[1]["painted"] == st[0]["painted"] and st[1]["listed"] == st[0]["listed"], "menu: nothing is worked out again while nothing changes", st[:2])
check(not st[2]["open"], "menu: Esc closes it", st)

# ---- part ----
o = run("part", OPEN + AT(14, *ONE) + STATE % 22 + '24 parts score sheet part 26\n' + STATE % 28 + AT(30, *WHOLE) + AT(36, *ONE) + STATE % 44 + "46 parts score sheet part 25\n48 parts score sheet written 2\n" + STATE % 52
        + '54 save "OUT/saved.gridline.json"\n' + QUIT % 60, S)
st = states(o)
check(st[0]["one"] and st[0]["channel"] in (25, 26) and st[0]["parts"] == 1 and st[0]["heads"] in (16, 4), "part: one channel's part", st)
check(st[1]["channel"] == 26 and st[1]["heads"] == 4 and st[1]["words"] == 0 and st[1]["file"] == "Golden morning - Piano", "part: another one's", st)
check(st[2]["channel"] == 26, "part: kept over the whole song and back", st)
check(st[3]["written"] == 2 and st[3]["name"] == "Clarinet in B\u266d" and st[3]["heads"] == 16, "part: for a clarinet, with its name", st)
kept = json.load(open(os.path.join(OUT, "part", "saved.gridline.json")))
now = lambda d: (d.get("song", d)["patterns"], [c.get("score") for c in d.get("song", d)["channels"]])
again = json.load(open(os.path.join(OUT, "part", "song.gridline.json")))
check(json.dumps(now(kept)).count('"pitch"') == json.dumps(now(again)).count('"pitch"') and now(kept)[1] == now(again)[1] and '"written"' not in json.dumps(kept), "part: the song itself stays as it is")

# ---- a screen reader ----
o = run("reader", OPEN + '9 a11y tree on\n12 parts score sheet part 25\n' + AT(18, 480, 226) + '30 a11y tree dump %s\n' % os.path.join(OUT, "tree.txt") + QUIT % 36, S)
rows = [l.split("\t") for l in open(os.path.join(OUT, "tree.txt"), encoding="utf-8").read().splitlines()] if os.path.exists(os.path.join(OUT, "tree.txt")) else []
check([r[3] for r in rows if len(r) > 3 and r[2] == "listItem"][-2:] == ["Clarinet", "Piano"] and not [r for r in rows if len(r) > 3 and "sheetmusic" in r[1].lower() and not r[3]], "reader: the channels in the list have their names", [r[1:5] for r in rows if len(r) > 1 and ("sheet" in r[1].lower() or "listItem" in r)][:20])

# ---- page ----
o = run("page", OPEN + ITEM(14, "Words") + ITEM(20, "Chord names") + AT(26, *LETTER) + STATE % 34 + QUIT % 40, S)
st = states(o)
check(st[0]["words"] == 0 and st[0]["chords"] == 0 and st[0]["paper"] == "612x792" and st[0]["heads"] == 20, "page: words and chords left out, on Letter paper", st)
st = states(run("page", OPEN + STATE % 14 + QUIT % 20, S, keep=True))
check(st[0]["words"] == 0 and st[0]["chords"] == 0 and st[0]["paper"] == "612x792", "page: chosen for the next time too", st)
o = run("japanese", OPEN + '12 parts score sheet title "\u671d\u306e\u5149"\n' + STATE % 20 + '22 parts score sheet save "OUT/a.pdf"\n' + QUIT % 28, S)
check(states(o)[0]["title"] == "\u671d\u306e\u5149" and "sheet saved 1" in o, "page: a title in other letters", states(o))

# ---- pages ----
L = song(120)
o = run("pages", OPEN + STATE % 14 + AT(15, 907, 704) + STATE % 22 + "23 move 860 430\n25 wheel -1\n" + STATE % 30 + "31 wheel 1\n33 wheel 1\n35 wheel 1\n" + STATE % 40 + QUIT % 44, L)
st = states(o)
check(st[0]["pages"] > 3 and st[0]["page"] == 1 and st[0]["heads"] == 600, "pages: a long song takes several, every note once", st)
check([x["page"] for x in st[1:]] == [2, 3, 1], "pages: the arrow and the wheel turn them, not past the first", st)

# ---- MusicXML ----
XMLB = (528, 258)
o = run("xml", OPEN + '11 shot "OUT/pdf.ppm"\n' + AT(12, *XMLB) + '17 move 900 850\n18 shot "OUT/xml.ppm"\n18 parts score sheet save "OUT/song.musicxml"\n20 parts score sheet part 25\n21 parts score sheet written 2\n24 parts score sheet save "OUT/part.musicxml"\n' + QUIT % 30, S)
import xml.etree.ElementTree as ET
def tree(n):
    try: return ET.parse(os.path.join(OUT, "xml", n)).getroot()
    except (OSError, ET.ParseError) as e: print("#", e); return ET.Element("none")
w, p = tree("song.musicxml"), tree("part.musicxml")
check(w.tag == "score-partwise" and len(w.findall("part")) == 2 and len(w.findall(".//note/pitch")) >= 20 and w.findtext("work/work-title") == "Golden morning", "xml: chosen by its button, both channels and the title", o[-400:])
check(len(p.findall("part")) == 1 and p.findtext(".//part-name") == "Clarinet in B\u266d" and p.findtext(".//transpose/chromatic") == "-2", "xml: one part, for a clarinet")

def contrast(n, x0=398, y0=214, x1=574, y1=238):  # of the Paper switch
    try: b = open(os.path.join(OUT, "xml", n), "rb").read()
    except OSError as e: print("#", e); return 0
    w = int(b.split(b"\n", 3)[1].split()[0]); d = b[-3 * w * 900:]
    v = [d[3 * (y * w + x) + 1] for y in range(y0, y1) for x in range(x0, x1)]
    return max(v) - min(v)
full, grey = contrast("pdf.ppm"), contrast("xml.ppm")
check(full > 150 and 20 < grey < 0.75 * full, "xml: the paper is greyed out with its name", (full, grey))

# ---- edits ----  (the pages are made again when the edits pause, at once for what the window itself asks and for a file)
TEMPO = lambda f, n: "%d tempo %d\n" % (f, n)
o = run("edits", OPEN + STATE % 14 + "".join(TEMPO(16 + 4 * i, 90 + i) for i in range(8)) + STATE % 47 + STATE % 80 + TEMPO(82, 77) + '83 parts score sheet save "OUT/now.musicxml"\n' + STATE % 84 + TEMPO(86, 78)
        + '88 parts score sheet part 25\n' + STATE % 90 + STATE % 130 + QUIT % 134, S, settings={"sheet.format": "musicxml"})
st = states(o)
tempo = [x.text for x in ET.parse(os.path.join(OUT, "edits", "now.musicxml")).getroot().iter("per-minute")]
check(st[1]["made"] == st[0]["made"] and st[1]["listed"] == st[0]["listed"], "edits: while they go on the pages wait", st[:2])
check(st[2]["made"] == st[0]["made"] + 1 and st[2]["listed"] == st[0]["listed"] + 1, "edits: and are made once when they pause", st[:3])
check(tempo == ["77"] and st[3]["made"] == st[2]["made"] + 1, "edits: a file has the last one too", (tempo, st[2:4]))
check(st[4]["parts"] == 1 and st[4]["made"] == st[3]["made"] + 1 and st[5]["made"] == st[4]["made"], "edits: another choice in the window does not wait", st[3:])

# ---- save ----
o = run("kind", OPEN + ITEM(14, "Save...") + '22 parts score sheet format musicxml\n26 dialogok "OUT/kind.pdf"\n' + STATE % 34 + QUIT % 38, S)
kind = os.path.join(OUT, "kind", "kind.pdf")
check(os.path.exists(kind) and open(kind, "rb").read().startswith(b"%PDF-") and not states(o)[0]["open"], "save: what the dialog was opened for is what is written", sorted(os.listdir(os.path.join(OUT, "kind"))))
o = run("save", OPEN + '14 parts score sheet save "OUT/song.pdf"\n' + QUIT % 24, S)
pdf = os.path.join(OUT, "save", "song.pdf")
data = open(pdf, "rb").read() if os.path.exists(pdf) else b""
check(data.startswith(b"%PDF-") and b"%%EOF" in data[-16:] and b"Golden morning" in data, "save: a PDF file with the song's title", len(data))
o = run("nowhere", OPEN + '14 parts score sheet save "OUT/none/song.pdf"\n16 toasts list\n' + STATE % 18 + QUIT % 24, S)
check("sheet saved 0" in o and "could not be saved" in o and states(o)[0]["open"], "save: a folder that is not there is said, and the window stays", o[-600:])
o = run("empty", OPEN + STATE % 14 + QUIT % 20, song(notes=False))
check(states(o)[0]["pages"] == 0 and states(o)[0]["open"], "save: a song without notes has no pages", states(o))
bare = os.path.join(OUT, "assets")
shutil.rmtree(bare, ignore_errors=True)
shutil.copytree(ASSETS, bare, ignore=shutil.ignore_patterns("Bravura*"))
o = run("nofont", OPEN + STATE % 14 + QUIT % 20, S, env={"GRIDLINE_ASSETS": bare})
check(states(o)[0]["pages"] == 0 and states(o)[0]["parts"] == 2, "save: nor without the music font", states(o))
shutil.rmtree(bare, ignore_errors=True)

print("FAILED: %d" % fails if fails else "all ok")
sys.exit(1 if fails else 0)
