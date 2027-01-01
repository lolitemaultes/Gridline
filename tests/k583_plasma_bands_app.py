#!/usr/bin/env python3
"""K-583: Plasma's Effects page can put an effect into one band of a splitter, and copy, paste or empty a lane.

Both were only on the older effects page, which no page tab opens any more. Drives the app (hidden, own settings) as a user
does and reads the text list of --align-audit: a click on Low / high in the side bar adds the splitter, "+ Low" opens the add
menu (no splitter in it), a row of it puts the effect into the Low band, and the lane's "..." has its three commands.
Every menu hangs from its button, 4 px away, its left edge in line (right edges where it would leave the window). The band
buttons are grey and say why while the splitter is off or every effect place is in use. An Impulse space names its file.

    k583_plasma_bands_app.py <gridline-app> <out dir>
"""
import os
import shutil
import subprocess
import sys

APP, OUT = sys.argv[1:3]
bad = 0


def ok(cond, what):
    global bad
    print(("ok    " if cond else "BAD   ") + what)
    bad += not cond


TYPE, STEP, DRIVE, SPACE, SPLIT = 1472, 30, 1, 12, 14  # an effect place's first parameter, parameters a place, effect types


def run(name, clicks, data=None, rest=None, size="1600x1100", fx=(), lang="en"):
    """Clicks, then the pointer rests on `rest`. Returns the texts; the controls are in run.nodes: name -> (box, state, hint)."""
    d = OUT + "/" + name
    shutil.rmtree(d, ignore_errors=True)
    for sub in ("/cfg", "/home", "/none"):
        os.makedirs(d + sub)
    f, keys = 30, ""
    for x, y in clicks:
        keys += "%d move %.0f %.0f\n%d down 0\n%d up 0\n" % (f, x, y, f + 3, f + 5)
        f += 16
    if rest:
        keys += "%d move %.0f %.0f\n" % (f, rest[0], rest[1])
        f += 40
        keys += "%d tooltip\n" % f  # (prints the last tooltip shown)
    open(d + "/in.txt", "w").write(keys)
    e = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG=lang, HOME=d + "/home",
             GRIDLINE_CONFIG_HOME=d + "/cfg", GRIDLINE_CACHE_DIR=d + "/cache", GL_PLASMA_SERUM_ROOTS=d + "/none", GL_PLASMA_VIEW="fx")
    r = subprocess.run([APP, "--plugin", "gl.plasma", "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", size, "--frames", str(f + 20),
                        "--dev-input", d + "/in.txt", "--screenshot", d + "/s.ppm", "--align-audit", d + "/a.tsv", "--a11y-dump", d + "/y.tsv"]
                       + [a for i, t in enumerate(fx) for a in ("--param", str(TYPE + i * STEP), str(t), "--param", str(TYPE + i * STEP + 1), "1")]
                       + (["--plugin-data", data] if data else []), env=e, capture_output=True, text=True, timeout=300, errors="replace")
    if r.returncode:
        raise SystemExit("the app failed (%d)" % r.returncode)
    os.remove(d + "/s.ppm")
    run.nodes, run.rows, run.tip = {}, [], next((l.split(": ", 1)[1] for l in r.stdout.splitlines() if l.startswith("tooltip frame ")), "")
    for l in open(d + "/y.tsv", encoding="utf-8", errors="replace"):
        q = l.rstrip("\n").split("\t")
        if len(q) > 7 and "channelSettings" in q[1] and "/menu[" in q[1] and q[2].startswith("menuItem"):
            run.rows.append([float(v) for v in q[7].split(",")])
        if len(q) > 7 and q[3]:
            node = ([float(v) for v in q[7].split(",")], q[5], q[6])
            if q[3] not in run.nodes or node[0][0] < run.nodes[q[3]][0][0]:  # (one name in every lane: the first lane's)
                run.nodes[q[3]] = node
    rows = [l.rstrip("\n").split("\t") for l in open(d + "/a.tsv.texts.tsv", encoding="utf-8", errors="replace")]
    return [([float(v) for v in l[1:5]], l[-1].replace(" ", ""), l[0]) for l in rows if len(l) > 8 and l[1][:1].isdigit()]


def at(texts, name, least=None):
    hits = [b for b, t, _ in texts if t == name]
    if not hits:
        return None
    b = min(hits, key=lambda q: q[0]) if least is None else least(hits)
    return b[0] + b[2] / 2, b[1] + b[3] / 2


def ok_(cond, what):
    ok(bool(cond), what)
    return bool(cond)


def hangs(button, what, right=False):
    """The open menu's rows: clear of the button and close to it (its padding and a heading), one edge in line with the button's."""
    rows = run.rows
    if not rows or not button:
        return ok(False, what + ": menu and button found")
    left, top, end = min(b[0] for b in rows), min(b[1] for b in rows), max(b[2] for b in rows)
    gap = top - button[3]
    ok(6 <= gap <= 44, "%s hangs under its button (its rows are %.0f px away)" % (what, gap))
    side = button[2] - end if right else left - button[0]
    ok(2 <= side <= 10, "%s: %s edges in line (its rows are %.0f px in)" % (what, "right" if right else "left", side))


def main():
    first = run("start", [])
    tile = at(first, "Splitlow/", lambda h: min(h, key=lambda q: (round(q[1]), q[0])))  # (on two lines: "Split low/", "high")
    if tile is None:
        raise SystemExit("FAIL: no splitter in the side bar")
    split = run("split", [tile])
    low, high = at(split, "Low") or at(split, "+Low"), at(split, "High") or at(split, "+High")
    ok(low is not None and high is not None, "a splitter has a button for each band")
    if low:
        add = run.nodes.get("Add an effect to Low")
        ok(add is not None and add[1] != "disabled", "the button says what it does, and works")
        menu = run("menu", [tile, low])
        hangs(add and add[0], "a band's menu")
        rows = [(b, t) for b, t, w in menu if "Popup" in w]
        names = [t for _, t in rows]
        ok("Drive" in names and not any("Low/" in t for t in names), "the band's button opens the add menu, without splitters")
        drive = next(((b[0] + b[2] / 2, b[1] + b[3] / 2) for b, t in rows if t == "Drive"), None)
        if drive:
            texts = run("band", [tile, low, drive])
            ok(any(t.startswith("Low:Drive") for _, t, _ in texts), "the effect sits in the Low band")
            mid = {t: b[1] + b[3] / 2 for b, t, _ in texts if t in ("Low:Drive", "Tube")}
            joined = any(t == "Low:DriveTube" for _, t, _ in texts)  # (the list joins words that stand on one line)
            ok(joined or (len(mid) == 2 and abs(mid["Low:Drive"] - mid["Tube"]) <= 1), "a block's name and what it is stand on one line (%s)" % mid)
    count, dest = at(first, "0effects"), min((b for b, t, _ in first if t == "Plasmaout"), key=lambda q: q[0], default=None)
    ok(count is not None and dest is not None, "setup: the main lane's head and foot are found")
    if count and dest:  # the "..." ends the head: it stands over the right end of the foot's field
        seen = [t for _, t, w in run("lanemenu", [(dest[0] + dest[2] - 2, count[1])]) if "Popup" in w]
        ok("Keeponpresetload" in seen, "the main lane's menu keeps the effects on a preset load (its button has no room at this size)")
        ok(all(q in seen for q in ("Copythislane", "Pasteattheendofthislane", "Emptythislane")), "the lane's menu has copy, paste and empty (%s)" % seen)
        sends = sorted((b for b, t, _ in first if t == "Main" and abs(b[1] - dest[1]) < 12), key=lambda q: q[0])  # the sends' feet: "Goes to Main"
        ok(len(sends) == 2, "setup: both sends' feet are found")
        for b, want in zip(sends, ("SendAfeedsSendBinsteadofreturning", "SendBfeedsSendAinsteadofreturning")):
            run.texts = run("sendmenu", [(b[0] + b[2] - 2, count[1])])
            seen = [t for _, t, w in run.texts if "Popup" in w]
            ok(want in seen, "a send's menu can feed the other send (%s)" % want)
            box = run.nodes.get("Send A menu" if "SendAf" in want else "Send B menu")
            hangs(box and box[0], "a send lane's menu")
    if low:  # grey, with the reason, while the splitter is off ...
        offs = [b for b, t, _ in split if t in ("Off", "OffOn")]
        lit = min(offs, key=lambda b: abs(b[1] - low[1]), default=None)
        ok(lit is not None, "setup: the splitter's Off is found")
        if lit:
            switch = (lit[0] + 8, lit[1] + lit[3] / 2)
            texts = run("off", [tile, switch], rest=low)
            box = run.nodes.get("Add an effect to Low")
            ok(box is not None and box[1] == "disabled", "splitter off: the band's button is grey")
            ok(box and "splitter is off" in box[2] and run.tip == box[2], "splitter off: the tooltip says why")
            texts = run("offclick", [tile, switch, low])
            ok(not any("Popup" in w for _, _, w in texts), "splitter off: a click opens nothing")
        # ... or all 24 effect places are in use
        texts = run("full", [], rest=low, fx=[SPLIT] + [DRIVE] * 23)
        box = run.nodes.get("Add an effect to Low")
        ok(box is not None and box[1] == "disabled", "no place left: the band's button is grey")
        ok(box and "24 effect places" in box[2] and run.tip == box[2], "no place left: the tooltip says why")
    end = at(first, "Draganeffecthere")
    ok(end is not None, "setup: the end of the main lane is found")
    if end:
        texts = run("endmenu", [end])
        hangs((run.nodes.get("Add an effect at the end of this chain") or [None])[0], "the lane end's menu")
    # a menu with no room at the right, and one with none below
    # (a small window draws the editor smaller: clicks go by the drawn words, the boxes are all in the editor's own size)
    size = "1100x900"
    texts = run("narrow", [], size=size)
    count, feet = at(texts, "0effects"), [b for b, t, _ in texts if t == "Main" and b[1] > 600]
    if ok_(count and feet, "setup: Send B's head and foot are found in a narrow window"):
        b = max(feet, key=lambda q: q[0])
        box = (run.nodes.get("Send B menu") or [None])[0]
        run("narrowmenu", [(b[0] + b[2] - 2, count[1])], size=size, lang="de")  # (its rows are longer)
        hangs(box, "a menu at the window's right edge", right=True)
    size = "1600x760"
    last = at(run("low", [], size=size, fx=[SPLIT, DRIVE]), "Draganeffecthere")
    if ok_(last, "setup: the lane's last row is found in a low window"):
        run("lowmenu", [last], size=size, fx=[SPLIT, DRIVE])  # (both boxes from one list: a word's box is in other units when the editor is drawn smaller)
        box = (run.nodes.get("Add an effect at the end of this chain") or [None])[0]
        ok(box and run.rows and 4 <= box[1] - max(b[3] for b in run.rows) <= 24, "a menu near the window's foot opens above its button")
    # an Impulse space names what it plays
    texts = run("room", [], fx=[SPACE])
    ok(any("Built-inroom" in t for _, t, _ in texts), "an Impulse space without a file says what it uses")
    texts = run("file", [], fx=[SPACE], data='{"plasma":1,"fxExtra":{"0":{"ir":"/none/Old chapel.wav"}}}')
    ok(any("Oldchapel" in t for _, t, _ in texts), "an Impulse space names its file")
    long = "Old chapel in the north, far microphones, second take"
    texts = run("longfile", [], fx=[SPACE], data='{"plasma":1,"fxExtra":{"0":{"ir":"/none/%s.wav"}}}' % long)
    cut = [(b, t) for b, t, _ in texts if "..." in t and "take" in t]
    ok(len(cut) == 1 and "Old" in cut[0][1], "a long name is shortened in its middle (%s)" % [t for _, t in cut])
    b = cut[0][0] if cut else min((b for b, t, _ in texts if t.startswith("Impulsespace")), key=lambda q: q[1], default=[0, 0, 0, 0])
    run("longtip", [], fx=[SPACE], data='{"plasma":1,"fxExtra":{"0":{"ir":"/none/%s.wav"}}}' % long, rest=(b[0] + b[2] - 10, b[1] + b[3] / 2))
    ok(long in run.tip and any(long in n + q[2] for n, q in run.nodes.items()), "its tooltip has the whole name")
    names = [t for _, t, _ in first]
    ok("everysoundgoesthroughit" in names and names.count("fedbyeachpart'ssend") == 2, "every lane's head still says what feeds it")
    print("k583_plasma_bands_app: %s" % ("%d failed" % bad if bad else "all passed"))
    return 1 if bad else 0


sys.exit(main())
