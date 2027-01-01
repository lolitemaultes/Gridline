#!/usr/bin/env python3
# Gridline, K-691: Seltmann's "Sound" panel, opened as a person opens it (a loop loaded, a click on "Sound"), in six languages:
# no word on another word, every switch whole and at least 8 px from its neighbours, everything inside the panel.
# (0.8.0: "Lock to song" and "Mono" were placed for a lamp and its name; as a name with an Off | On pair they ran into each other
# and into "Base". The panel only opens with a sound loaded, so the crawl over all editors never saw it.)
#   seltmann_sound_panel_app.py <gridline-app> <song.gridline.json> <out dir>
import json, math, os, re, shutil, struct, subprocess, sys, wave
APP, DEMO, OUT = sys.argv[1:4]
LANGS = ["en", "de", "es", "fr", "ja", "pt_BR"]
fails = 0
def ok(cond, what):
    global fails
    fails += not cond
    print(("ok - " if cond else "FAILED - ") + what)
def loop(path):  # four decaying hits in 1.5 s
    with wave.open(path, "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(44100)
        w.writeframes(b"".join(struct.pack("<h", int(30000 * math.exp(-4 * (i / 44100 % 0.375)) * math.sin(2 * math.pi * 110 * i / 44100))) for i in range(66150)))
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
loop(os.path.join(OUT, "loop.wav"))
song = json.load(open(DEMO))
song["channels"][0]["plugin"] = {"type": "gl.seltmann", "params": [], "data": os.path.join(OUT, "loop.wav")}
json.dump(song, open(os.path.join(OUT, "song.gridline.json"), "w"))
CH = "channelSettings[#channel:%d]/" % song["channels"][0]["id"]
def run(lang, name, script, frames, card=""):
    d = os.path.join(OUT, lang)
    os.makedirs(os.path.join(d, "home"), exist_ok=True)
    open(os.path.join(d, "keys"), "w").write(script)
    env = dict(os.environ, GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_LANG=lang, GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"),
               SDL_AUDIODRIVER="dummy", GL_AUDIT_COVERED="1", **({"GRIDLINE_SELTMANN_CARD": card} if card else {}))
    p = subprocess.run([APP, os.path.join(OUT, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", str(frames),
                        "--size", "1400x1080", "--ui-scale", "1", "--hide", "playlist", "--hide", "browser", "--hide", "piano", "--hide", "mixer", "--hide", "rack", "--chan", "0", "--dev-input", os.path.join(d, "keys"), "--align-audit", os.path.join(d, name),
                        "--screenshot", os.path.join(d, "last.ppm")],
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=300)
    if os.path.exists(os.path.join(d, "last.ppm")): os.remove(os.path.join(d, "last.ppm"))
    words = os.path.join(d, name + ".texts.tsv")
    return p.stdout, open(os.path.join(d, name)).read().splitlines() if os.path.exists(os.path.join(d, name)) else [], open(words).read() if os.path.exists(words) else ""
for lang in LANGS:
    out, audit, words = run(lang, "audit.tsv", "40 gsfrequest 400\n100 atpath %sscsound\n104 down 0\n106 up 0\n120 move 3 3\n150 paths %s\n" % (CH, CH), 170)
    rect = {m[1]: [int(v) for v in m.groups()[1:]] for m in re.finditer(r"path \S+?/params/(\S+) at (-?\d+),(-?\d+) (\d+)x(\d+)", out)}
    names = ["lockToSong", "monophonic", "reverseAll"]
    if not all(n in rect and n + "[#option:1]" in rect for n in names):
        ok(False, "%s: the Sound panel shows its three switches (%s)" % (lang, sorted(rect)))
        continue
    ok("seltcard" in words, "%s: the word check looked at the panel" % lang)
    bad = [l for l in audit if "seltcard" in l and re.search(r"\t(overlap|clip|covered)\t", l)]
    ok(not bad, "%s: no word of the panel lies on another, is cut or covered (%s)" % (lang, [l.split("\t")[-1] for l in bad]))
    box = {n: (rect[n][0], rect[n][1], rect[n + "[#option:1]"][0] + rect[n + "[#option:1]"][2], rect[n][1] + rect[n][3]) for n in names}
    rest = {n: (r[0], r[1], r[0] + r[2], r[1] + r[3]) for n, r in rect.items() if "[" not in n and n not in names}
    for n in names:
        a = box[n]
        near = [m for m, b in list(box.items()) + list(rest.items()) if m != n and a[1] < b[3] and b[1] < a[3] and a[0] < b[2] + 8 and b[0] < a[2] + 8]
        ok(not near, "%s: %s keeps 8 px to its neighbours (%s)" % (lang, n, near))
    # the other panels of the editor (a region, a step, the grid, the loops, the chop, the steps, the takes): the same word check
    for card, what in ((1, "Region"), (2, "Step"), (4, "Grid"), (5, "Loops"), (6, "Chop"), (7, "Steps"), (8, "Takes")):
        out, audit, words = run(lang, "card%d.tsv" % card, "", 130, str(card))
        ok("seltcard" in words, "%s, %s: the word check looked at the panel" % (lang, what))
        bad = [l for l in audit if "seltcard" in l and re.search(r"\t(overlap|clip|covered)\t", l)]
        ok(not bad, "%s, %s: no word of the panel lies on another, is cut or covered (%s)" % (lang, what, [l.split("\t")[-1] for l in bad]))
print("%d failed" % fails)
sys.exit(1 if fails else 0)
