# Gridline - K-541: Furrow's window in the real app: "Kept bands bypass" can be reached and set in the wide and in the
# narrow form, by the names the window gives its controls. And a box that joins a name with a choice ("Keep lows 120 Hz
# [Off | On]") has one frame: its top and bottom lines run on the same pixels across the joint, at every scale. And on no page
# does one control lie over another.
#   python3 -I k541_furrow_app.py <gridline-app> <song.gridline.json> <out dir>
import json, math, os, re, shutil, subprocess, sys

APP, SONG, OUT = sys.argv[1], sys.argv[2], os.path.abspath(sys.argv[3])
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(os.path.join(OUT, "home"))
header = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../src/packs/furrow/furrow.h"), encoding="utf-8").read()
names = [n.split("=")[0].strip() for n in re.sub(r"//[^\n]*", "", header.split("enum Param {")[1].split("};")[0]).split(",")]
SCOPE = names.index("FwScope")
failures = 0


def check(ok, what):
    global failures
    print(("ok - " if ok else "FAIL - ") + what)
    failures += 0 if ok else 1


song = json.load(open(SONG, encoding="utf-8"))
slots = song["mixer"][0]["slots"]
while len(slots) < 7:
    slots.append({"enabled": True, "mix": 1, "plugin": {"type": "", "params": []}})
slots[6] = {"enabled": True, "mix": 1, "plugin": {"type": "gl.furrow", "params": []}}
start = os.path.join(OUT, "start.gridline.json")
json.dump(song, open(start, "w", encoding="utf-8"))

# Every hint of the window is in the list for the translators: a text of three words or more in its source that is neither
# there nor an undo step's name or a canvas' reason (hints given to its buttons and lists were missing).
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
literal = r'"((?:[^"\\]|\\.)*)"'
listed = {"".join(re.findall(literal, m)) for m in re.findall(r"msgid (.*?)\nmsgstr", open(os.path.join(root, "assets/i18n/gridline.pot"), encoding="utf-8").read(), re.S)}
missing = []
for part in ("furrow_ui.h", "furrow_ui.cpp", "furrow_fx_ui.cpp", "furrow_lfo_ui.cpp", "furrow_trigger_ui.cpp"):
    for line in open(os.path.join(root, "src/packs/furrow", part), encoding="utf-8"):
        if "gsf::Canvas c(" in line or "gesture(" in line or "keep(" in line or "UndoGroup" in line or "noteFit" in line:
            continue
        line = re.sub(r"(^|\s)//.*", "", line)
        line = re.sub(r"\b((?:store|set|finish|edited)\(.*), " + literal + r"\)", r"\1)", line)
        missing += [t for t in re.findall(literal, line) if re.match(r"[A-Z]", t) and t.count(" ") >= 2 and t not in listed]
check(not missing, "every hint can be translated (%s)" % missing)

# (With a picture asked for, the app's window may be that narrow.)
for form, size, menu, item in (("wide", "1500x1000", "outputMenu", "menu[menu]/"), ("narrow", "660x1100", "scope", "menu/")):
    script, saved = os.path.join(OUT, form + ".txt"), os.path.join(OUT, form + ".gridline.json")
    at = "fxEditor[#mixer:%s/slot:7]/furrow/" % song["mixer"][0]["id"]
    with open(script, "w") as f:
        f.write("55 gsfrequest 8\n60 atpath %s%s\n62 down 0\n64 up 0\n75 gsfrequest 8\n80 atpath %sscope[#option:1]\n82 down 0\n84 up 0\n100 save \"%s\"\n\n" % (at, menu, at + item, saved))
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg-" + form), HOME=os.path.join(OUT, "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1",
               GRIDLINE_HIDE_PLUGINS="all")
    p = subprocess.run([APP, start, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--fx", "0", "6", "--size", size, "--frames", "160", "--dev-input", script,
                        "--screenshot", os.path.join(OUT, form + ".ppm")], env=env,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace")
    lost = [l for l in p.stdout.splitlines() if "not shown" in l]
    check(p.returncode == 0 and not lost and os.path.exists(saved), "%s: the app ran, and the controls are there %s" % (form, lost))
    if not os.path.exists(saved):
        print(p.stdout[-2000:])
        continue
    params = json.load(open(saved, encoding="utf-8"))["mixer"][0]["slots"][6]["plugin"]["params"]
    check(len(params) > SCOPE and params[SCOPE] == 1, "%s: Kept bands bypass is set to Notches and effects" % form)


def picture(path):
    data = open(path, "rb").read()
    head = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    return int(head[1]), int(head[2]), data[head.end():]


JOINED = ("keepLows[#option:0]", "keepHighs[#option:0]", "layers[#option:0]", "polarity[#option:0]", "softClip[#option:0]")
# (Windows tall enough that the editor is not shrunk to fit: the names say where a control is before that.)
for scale in ("1", "1.25", "1.5", "2"):
    for size in ("640x1100", "660x1100", "733x1100", "1100x860"):
        name = "frames-%s-%s" % (size, scale)
        script, shot = os.path.join(OUT, name + ".txt"), os.path.join(OUT, name + ".ppm")
        open(script, "w").write("5 gsfrequest 60\n20 move 3 3\n40 paths fxEditor\n")
        env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg-" + name), HOME=os.path.join(OUT, "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1",
                   GRIDLINE_HIDE_PLUGINS="all")
        p = subprocess.run([APP, start, "--hidden", "--no-ui-sounds", "--light", "--fixed-dt", "16", "--fx", "0", "6", "--size", size, "--scale", scale, "--frames", "45",
                            "--dev-input", script, "--screenshot", shot], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace")
        rects = {m[0]: tuple(map(int, m[1:])) for m in re.findall(r"/furrow/(\S+) at (-?\d+),(-?\d+) (\d+)x(\d+)", p.stdout)}
        found = [k for k in JOINED if k in rects]
        check(p.returncode == 0 and len(found) >= 4 and os.path.exists(shot), "%s: the app ran, and %d of the joined boxes are there" % (name, len(found)))
        if not os.path.exists(shot):
            continue
        w, h, px = picture(shot)
        k = float(scale)
        torn = []
        for key in found:
            x, y, bw, bh = rects[key]
            for edge, inward in ((y, 1), (y + bh, -1)):
                # From outside in: where the frame begins, and its pixels (4 px of the name's side to 10 of the choice's: no corner is in them).
                seen = []
                for c in range(round((x - 4) * k), round((x + 10) * k)):
                    at = lambda r: px[3 * (r * w + c):3 * (r * w + c) + 3]
                    rows = [round(edge * k) + inward * d for d in range(-round(3 * k), round(3 * k) + 3)]
                    first = next((n for n, r in enumerate(rows[:-3]) if max(abs(i - j) for i, j in zip(at(r), at(rows[0]))) > 6), -1)
                    seen.append((first,) + tuple(at(rows[first + d])[1] for d in range(math.ceil(k))))
                if len({v[0] for v in seen}) > 1 or max(max(v[n] for v in seen) - min(v[n] for v in seen) for n in range(1, len(seen[0]))) > 6:
                    torn.append((key, "top" if inward > 0 else "bottom", sorted(set(seen))[:3]))
        # A choice and a switch without a name before them keep their own frame: a line all along their top edge.
        bare = []
        for key in ("shows[#option:0]", "autoLevel[#option:0]"):
            x, y, bw, bh = rects.get(key, (0, 0, 0, 0))
            row = [max(abs(px[3 * (r * w + c) + i] - px[3 * ((round(y * k) - 4) * w + c) + i]) for i in range(3)) for c in [round((x + bw / 2) * k)] for r in range(round(y * k) - 2, round(y * k) + 3)]
            if not bw or max(row) < 12:
                bare.append((key, row))
        check(not bare, "%s: a choice and a switch outside a box have their own frame (%s)" % (name, bare))
        os.remove(shot)
        check(not torn, "%s: the frame runs through at the joint (%s)" % (name, torn))
# The ring sits on the line, also while an LFO moves Focus and Pinch: its middle is where the line goes on to from its left
# and its right (within 1 px).
def strong(px, w, x, y0, y1):  # the middle of the pixels in the plugin's colour in a column
    rows = [y for y in range(y0, y1) if px[3 * (y * w + x)] - px[3 * (y * w + x) + 1] > 110]
    return (rows[0] + rows[-1]) / 2 if rows else None


ring_at = None  # px from the top of the window, at 100 %
for name, pinch, spacing, focus in (("low", -0.5, 0, 900), ("set", 0.35, 0, 900), ("high", 1, 0, 300), ("spaced", 0.6, 0.6, 4000)):
    moved = json.load(open(start, encoding="utf-8"))
    plugin = moved["mixer"][0]["slots"][6]["plugin"]
    plugin["params"] = json.load(open(os.path.join(OUT, "wide.gridline.json"), encoding="utf-8"))["mixer"][0]["slots"][6]["plugin"]["params"]
    for key, value in (("FwPinch", pinch), ("FwSpacing", spacing), ("FwFocus", focus)):
        plugin["params"][names.index(key)] = value
    plugin["data"] = json.dumps({"keep": [], "lfo": [], "links": [{"amount": 0.4, "id": n + 1, "lfo": 0, "param": names.index(k), "up": True} for n, k in enumerate(("FwFocus", "FwPinch"))], "v": 1})
    path, script, shot = (os.path.join(OUT, "ring-" + name + e) for e in (".gridline.json", ".txt", ".ppm"))
    json.dump(moved, open(path, "w", encoding="utf-8"))
    open(script, "w").write("5 gsfrequest 200\n20 move 3 3\n100 paths fxEditor\n")
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg-ring-" + name), HOME=os.path.join(OUT, "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all")
    p = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--play", "--fixed-dt", "16", "--fx", "0", "6", "--size", "1100x860", "--scale", "2", "--frames", "105", "--dev-input", script,
                        "--screenshot", shot], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace")
    box = re.search(r"/furrow/spectrum at (-?\d+),(-?\d+) (\d+)x(\d+)", p.stdout)
    check(p.returncode == 0 and box and os.path.exists(shot), "ring %s: the app ran, and the picture is there" % name)
    if not box or not os.path.exists(shot):
        continue
    w, h, px = picture(shot)
    bx, by, bw, bh = (2 * int(v) for v in box.groups())
    mid, top, foot = bx + round(math.log(focus / 20) / math.log(1000) * bw), by + bh - 2 * 44, by + bh
    ring = strong(px, w, mid, top, foot + 8)
    if name == "set" and ring:
        ring_at = ring / 2
    beside = []  # (pairs of columns either side of the ring that no notch's white mark covers: how far out, how high)
    for d in range(17, 37):
        pair = [v for v in (strong(px, w, mid + s * d, top, foot) for s in (-1, 1)) if v is not None]
        if len(pair) == 2:
            beside.append((d * d, sum(pair) / 2))
    line = None  # the line's height under the ring: it is a round top there, y = line + bend * d^2
    if len(beside) >= 4:
        a, b = sum(q for q, _ in beside) / len(beside), sum(v for _, v in beside) / len(beside)
        line = b - a * sum((q - a) * (v - b) for q, v in beside) / sum((q - a) ** 2 for q, _ in beside)
    check(ring is not None and line is not None and abs(ring - line) <= 2, "ring %s: it sits on the line (ring %s, line %s from %d places, at 200 %%)" % (name, ring, line and round(line, 1), len(beside)))
    os.remove(shot)
# A drag of the ring, taken 4 px beside its middle: before the mouse has moved far enough nothing changes, and when the drag
# begins neither Focus nor Pinch jumps. (Per step of 1 px: 2 % Pinch, and Focus by the axis' own step.)
script = os.path.join(OUT, "drag.txt")
at = "fxEditor[#mixer:%s/slot:7]/furrow/" % song["mixer"][0]["id"]
with open(os.path.join(OUT, "find.txt"), "w") as f:
    f.write("5 gsfrequest 60\n40 paths fxEditor\n")
env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg-drag"), HOME=os.path.join(OUT, "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all")
run = lambda song, script, frames: subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--fx", "0", "6", "--size", "1100x860", "--frames", str(frames), "--dev-input", script, "--screenshot",
                                                   os.path.join(OUT, "drag.ppm")], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace").stdout
box = re.search(r"/furrow/spectrum at (-?\d+),(-?\d+) (\d+)x(\d+)", run(start, os.path.join(OUT, "find.txt"), 45))
check(bool(box) and ring_at, "drag: the map is there, and where its ring is")
if box and ring_at:
    bx, by, bw, bh = map(int, box.groups())
    x, y, lines = bx + round(math.log(900 / 20) / math.log(1000) * bw) + 4, round(ring_at), []
    lines += ["50 move %d %d" % (x, y), "55 down 0"]
    lines += ["%d move %d %d" % (60 + 2 * n, x + n, y - n) for n in range(1, 21)] + ["%d save \"%s\"" % (61 + 2 * n, os.path.join(OUT, "drag-%02d.gridline.json" % n)) for n in range(0, 21)] + ["110 up 0"]
    open(script, "w").write("\n".join(sorted(lines, key=lambda l: int(l.split()[0]))) + "\n")
    run(start, script, 130)
    values = []
    for n in range(0, 21):
        got = json.load(open(os.path.join(OUT, "drag-%02d.gridline.json" % n), encoding="utf-8"))["mixer"][0]["slots"][6]["plugin"]["params"]
        values.append((got[names.index("FwFocus")], got[names.index("FwPinch")]) if got else (900, 0.35))
    focus = [abs(math.log(b[0] / a[0])) / (math.log(1000) / bw) for a, b in zip(values, values[1:])]
    pinch = [abs(b[1] - a[1]) for a, b in zip(values, values[1:])]
    check(values[0] == (900, values[0][1]) and abs(values[0][1] - 0.35) < 1e-6 and values[-1][0] > 900 and values[-1][1] > 0.4, "drag: it moves Focus and Pinch, and the press alone moves neither (%s to %s)" % (values[0], values[-1]))
    check(max(focus) < 1.6 and max(pinch) < 0.021, "drag: no jump, also not where it begins (Focus at most %.2f px, Pinch %.3f a step)" % (max(focus), max(pinch)))
# No control lies partly over another, on any page and in the shape editor (a lock was half under a list).
for size, lang in (("640x1100", "en"), ("733x1100", "en"), ("900x1000", "en"), ("1000x1000", "en"), ("1250x1000", "en"), ("640x1100", "pseudo"), ("900x1000", "pseudo"), ("1000x1000", "pseudo")):
    name = "apart-%s-%s" % (size, lang)
    script, lines = os.path.join(OUT, name + ".txt"), []
    for n, go in enumerate(("page[#option:0]", "page[#option:1]", "page[#option:2]", "lfos/edit")):
        t = 60 + 40 * n
        lines += ["%d gsfrequest 5" % (t - 5), "%d atpath %s%s" % (t, at, go), "%d down 0" % (t + 2), "%d up 0" % (t + 4), "%d move 3 3" % (t + 10), "%d gsfrequest 5" % (t + 25), "%d paths fxEditor" % (t + 30)]
    open(script, "w").write("\n".join(lines) + "\n")
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg-" + name), HOME=os.path.join(OUT, "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1",
               GRIDLINE_HIDE_PLUGINS="all")
    p = subprocess.run([APP, start, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--fx", "0", "6", "--size", size, "--lang", lang, "--frames", "220", "--dev-input", script,
                        "--screenshot", os.path.join(OUT, name + ".ppm")], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace")
    pages = re.split(r"paths frame \d+:", p.stdout)[:-1]
    check(p.returncode == 0 and len(pages) == 4 and "not shown" not in p.stdout and "/shape" in pages[3], "%s: the app ran, and each page came" % name)
    over = []
    for page, text in zip(("Notches", "Effects", "Trigger", "Shape editor"), pages):
        r = [(m[0], int(m[1]), int(m[2]), int(m[1]) + int(m[3]), int(m[2]) + int(m[4])) for m in re.findall(r"/furrow/(\S+) at (-?\d+),(-?\d+) (\d+)x(\d+)", text)]
        for i, a in enumerate(r):
            for b in r[i + 1:]:
                wide, high = min(a[3], b[3]) - max(a[1], b[1]), min(a[4], b[4]) - max(a[2], b[2])
                inside = any(o[1] <= n[1] + 1 and o[2] <= n[2] + 1 and o[3] >= n[3] - 1 and o[4] >= n[4] - 1 for o, n in ((a, b), (b, a)))
                part = b[0].startswith(a[0] + "/") or a[0].startswith(b[0] + "/")  # (a picture's own handles)
                if wide > 1 and high > 1 and not inside and not part:
                    over.append((page, a[0], b[0], wide, high))
    check(not over, "%s: no control lies partly over another (%s)" % (name, over[:6]))
# No text wider than its box: on every page, at 600 px and at the usual width, in six languages, no text is cut, runs over
# other text or over the edge of a box, or stands nearer than 3 px to one (the app's text audit). In English no name is left out.
# The LFOs run at their longest names ("4 bars T"), and one moves Offset over all of its range.
os.environ["GL_AUDIT_COVERED"] = "1"
longest = json.load(open(os.path.join(OUT, "wide.gridline.json"), encoding="utf-8"))
params, first = longest["mixer"][0]["slots"][6]["plugin"]["params"], names.index("FwLfo0")
for n in range(4):  # LfClock, LfNote, LfFeel, LfPlay of LFO n + 1; ten values each
    for field, value in ((1, 1), (3, 1), (4, 1 + n % 2), (9, n // 2)):
        params[first + 10 * n + field] = value
longest["mixer"][0]["slots"][6]["plugin"]["data"] = json.dumps({"keep": [], "lfo": [], "v": 1, "links": [{"amount": 0.9, "id": 1, "lfo": 0, "param": names.index("FwOffset"), "up": False}]})
json.dump(longest, open(os.path.join(OUT, "longest.gridline.json"), "w", encoding="utf-8"))
for lang in ("en", "de", "es", "fr", "ja", "pt_BR"):
    for size in ("640x1100", "1000x1000"):
        for page, go in (("Notches", "page[#option:0]"), ("Effects", "page[#option:1]"), ("Trigger", "page[#option:2]"), ("Shape editor", "lfos/edit")):
            name = "text-%s-%s-%s" % (lang, size, page.split()[0])
            script, audit = os.path.join(OUT, name + ".txt"), os.path.join(OUT, name + ".tsv")
            open(script, "w").write("40 gsfrequest 20\n50 atpath %s%s\n52 down 0\n54 up 0\n60 move 3 3\n90 togglelog text\n" % (at, go))
            env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg-text"), HOME=os.path.join(OUT, "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all")
            p = subprocess.run([APP, os.path.join(OUT, "longest.gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--fx", "0", "6", "--size", size, "--lang", lang, "--frames", "95", "--dev-input", script, "--align-audit", audit,
                                "--screenshot", os.path.join(OUT, "text.ppm")], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace")
            rows = [l.split("\t") for l in open(audit, encoding="utf-8")] if os.path.exists(audit) else None
            check(p.returncode == 0 and rows is not None and "not shown" not in p.stdout, "%s: the app ran, and the audit is there" % name)
            bad = [" ".join(r[1:]).strip() for r in rows or [] if len(r) > 1 and r[0].strip().startswith("Furrow") and r[1] in ("overlap", "clip", "covered", "crowded")]
            check(not bad, "%s: every text fits its box (%s)" % (name, bad[:5]))
            gone = re.findall(r'fit furrow "([^"]*)" cut', p.stdout)
            if lang == "en":
                check(" fit furrow " in p.stdout or page == "Trigger", "%s: the window says which names it shows" % name)
                check(not gone, "%s: no name is left out (%s)" % (name, gone))
            elif gone:
                print("# %s: names left out, still in the hint: %s" % (name, gone))
# Every control has a name a screen reader can say, on every page (not its code id: "lfo1", "way").
for page, go in (("Notches", "page[#option:0]"), ("Effects", "page[#option:1]"), ("Trigger", "page[#option:2]"), ("Shape editor", "lfos/edit")):
    script, tree = os.path.join(OUT, "names.txt"), os.path.join(OUT, "names-%s.tsv" % page.split()[0])
    open(script, "w").write("5 a11y tree on\n40 gsfrequest 20\n50 atpath %s%s\n52 down 0\n54 up 0\n60 move 3 3\n80 a11y tree dump \"%s\"\n" % (at, go, tree))
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg-names"), HOME=os.path.join(OUT, "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all")
    subprocess.run([APP, start, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--fx", "0", "6", "--size", "640x1100", "--frames", "90", "--dev-input", script, "--screenshot", os.path.join(OUT, "text.ppm")],
                   env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240)
    rows = [l.rstrip("\n").split("\t") for l in open(tree, encoding="utf-8") if not l.startswith("#")] if os.path.exists(tree) else []
    controls, bad = [r for r in rows if len(r) > 3 and "/furrow/" in r[1] and r[2] in ("button", "toggle", "radio", "tab", "slider", "comboBox", "combobox", "checkbox", "image", "unknown")], []
    for r in controls:
        if not r[3].strip() or re.fullmatch(r"#*[a-z][A-Za-z0-9]*", r[3].strip()):
            bad.append(r[1].split("/furrow/")[-1])
    check(len(controls) >= 15 and not bad, "%s: every one of its %d controls has a name (%s)" % (page, len(controls), bad))
# A value the row has no room for is still said: in the hint and to a screen reader (narrow, in Japanese).
script = os.path.join(OUT, "said.txt")
open(script, "w").write("5 a11y tree on\n40 gsfrequest 20\n50 paths %sspectrum\n60 atpath %skeepLowsBox\n70 hint\n72 a11y tree find 120 Hz\n74 togglelog said\n" % (at, at))
env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(OUT, "cfg-said"), HOME=os.path.join(OUT, "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all")
p = subprocess.run([APP, start, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--fx", "0", "6", "--size", "640x1100", "--lang", "ja", "--frames", "80", "--dev-input", script, "--screenshot", os.path.join(OUT, "text.ppm")],
                   env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace")
said = [l for l in p.stdout.splitlines() if "120 Hz" in l]
check(any(l.startswith("hint") for l in said), "the hint says a hidden value (%s)" % [l for l in p.stdout.splitlines() if l.startswith("hint")])
check(any(not l.startswith("hint") for l in said), "a screen reader is told it (%s)" % [l for l in p.stdout.splitlines() if "a11y" in l.lower()][:4])
# What a link moves Offset between: which sound comes later first and once ("Wet 0.00 - 0.14 ms"; it read "0.00 - Wet +0.14 ms").
linked = json.load(open(os.path.join(OUT, "wide.gridline.json"), encoding="utf-8"))
plugin = linked["mixer"][0]["slots"][6]["plugin"]
for key, value in (("FwOffset", 0), ("FwFbOn", 1)):
    plugin["params"][names.index(key)] = value
plugin["data"] = json.dumps({"keep": [], "lfo": [], "links": [{"amount": 0.2, "id": 1, "lfo": 0, "param": names.index("FwOffset"), "up": True}], "v": 1})
path, script = os.path.join(OUT, "offset.gridline.json"), os.path.join(OUT, "offset.txt")
json.dump(linked, open(path, "w", encoding="utf-8"))
open(script, "w").write("5 a11y tree on\n40 gsfrequest 20\n50 atpath %slfos/edit\n52 down 0\n54 up 0\n60 move 3 3\n80 a11y tree dump \"%s\"\n" % (at, os.path.join(OUT, "offset.tsv")))
p = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--fx", "0", "6", "--size", "1000x1000", "--frames", "90", "--dev-input", script, "--screenshot", os.path.join(OUT, "text.ppm")],
                   env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace")
ranges = [l for l in open(os.path.join(OUT, "offset.tsv"), encoding="utf-8") if "link[#link:1]" in l] if os.path.exists(os.path.join(OUT, "offset.tsv")) else []
check(any(re.search(r"\+20%, Wet 0\.00 \u2013 \d+\.\d\d ms", l) for l in ranges), "a range of Offset names the later sound first (%s)" % ranges[:3])
# "Soft clip" in the narrow window is one button: with Feedback on it carries the lit tint while it is on, and none while it is off.
env["GRIDLINE_CONFIG_HOME"] = os.path.join(OUT, "cfg-clip")
for theme in ("dark", "light"):
    tint = []
    for on in (0, 1):
        plugin["params"][names.index("FwFbClip")] = on
        json.dump(linked, open(path, "w", encoding="utf-8"))
        open(script, "w").write("5 gsfrequest 60\n20 move 3 3\n40 paths fxEditor\n")
        shot = os.path.join(OUT, "clip%d-%s.ppm" % (on, theme))
        p = subprocess.run([APP, path, "--hidden", "--no-ui-sounds"] + ["--light"] * (theme == "light") + ["--fixed-dt", "16", "--fx", "0", "6", "--size", "640x1100", "--scale", "2", "--frames", "45", "--dev-input", script, "--screenshot", shot],
                           env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240, text=True, errors="replace")
        box = re.search(r"/furrow/softClip at (-?\d+),(-?\d+) (\d+)x(\d+)", p.stdout)
        if not box or not os.path.exists(shot):
            print(p.stdout[-600:])
            break
        w, h, px = picture(shot)
        x, y, bw, bh = (2 * int(v) for v in box.groups())
        c = 3 * ((y + bh // 2) * w + x + 8)
        tint.append(px[c] - px[c + 2])  # (red over blue: the lit colour is orange)
    check(len(tint) == 2 and tint[1] > tint[0] + 15, "%s: Soft clip as one button is tinted while it is on (red over blue off, on: %s)" % (theme, tint))
print("%d failed" % failures)
sys.exit(1 if failures else 0)
