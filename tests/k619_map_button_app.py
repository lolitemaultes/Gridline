#!/usr/bin/env python3
"""Gridline K-619: while a macro waits for a control its button reads "Move a control". In a narrow window the next macro's Map button
covered those words. The words show where they fit into the macro's tile; elsewhere the lit button stays "Map".

    python3 k619_map_button_app.py <gridline-app> <outdir>
"""
import os, shutil, subprocess, sys
app, out = map(os.path.abspath, sys.argv[1:3])
fails = 0
def expect(ok, what):
    global fails
    print("%s - %s" % ("ok" if ok else "FAILED", what), flush=True)
    fails += 0 if ok else 1
shutil.rmtree(out, ignore_errors=True)
PAD = 8  # a text button's space at each side of its word

def run(name, macro, args, keys):
    d = os.path.join(out, "%s%d" % (name.replace(" ", ""), macro))
    os.makedirs(os.path.join(d, "gridline"))
    with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}')
    with open(os.path.join(d, "k"), "w") as f: f.write(keys)
    a, shot = os.path.join(d, "a"), os.path.join(d, "last.ppm")
    p = subprocess.run([app] + args(d) + ["--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "40", "--size", "1700x1150", "--lang", "en",
                        "--dev-input", os.path.join(d, "k"), "--align-audit", a, "--screenshot", shot],
                       env=dict(os.environ, GRIDLINE_CONFIG_HOME=d, HOME=d, GRIDLINE_HIDE_PLUGINS="all", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1"),
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
    if not os.path.exists(shot) or not os.path.exists(a + ".texts.tsv"):
        print(p.stdout.decode("utf-8", "replace")[-1500:])
        expect(False, "%s: the app wrote its picture and its texts" % name)
        return None, None
    with open(a + ".texts.tsv", encoding="utf-8") as f: rows = [l.rstrip("\n").split("\t") for l in f]
    with open(shot, "rb") as f:
        assert f.readline().strip() == b"P6"
        w = int(f.readline().split()[0])
        f.readline()
        pic = (w, f.read())
    os.remove(shot)
    return sorted((float(r[1]), float(r[2]), float(r[3]), r[-1]) for r in rows if len(r) > 8 and r[-1] in ("Map", "Moveacontrol")), pic

def instrument(type):
    return (lambda d: [os.path.join(d, "s.gridline.json")]), "10 plugwin inst 0 %s\n12 plugwin tab 1\n20 macros learn c 0 {k}\n" % type
def effect(type):  # (a macro in use opens the track's macro strip under the effect)
    return (lambda d: ["--plugin", type]), "0 macros link m 1 0 1\n20 macros learn m 1 {k}\n"

for name, (args, keys), words in (("Pluck Model", instrument("gl.plucker"), False), ("Finger Bass", instrument("gl.fingerbass"), False),
                                  ("Kick", instrument("gl.kick"), None), ("Analog Synth", instrument("gl.analog"), True), ("Mixer Send", effect("gl.send"), False)):
    for k in (0, 4):
        row, pic = run(name, k, args, keys.replace("{k}", str(k)))
        if row is None: continue
        what = "%s, macro %d waits" % (name, k + 1)
        expect(len(row) == 8, "%s: eight buttons (%d)" % (what, len(row)))
        if len(row) != 8: continue
        others = [r for i, r in enumerate(row) if i != k]
        tile = (row[7][0] - row[5][0]) / 2 if k < 5 else 0  # one macro's place
        lit = row[k]
        expect(lit[2] + 2 * PAD <= tile, "%s: its button (%.0f px) stays inside its tile (%.0f px)" % (what, lit[2] + 2 * PAD, tile))
        free = min(row[i + 1][0] - PAD - (row[i][0] + row[i][2] + PAD) for i in range(7))
        expect(free > 0, "%s: no button covers another (%.0f px between the closest two)" % (what, free))
        if words is not None:
            expect((lit[3] == "Moveacontrol") == words, "%s: the button reads \"%s\"" % (what, "Move a control" if words else "Map"))
        def face(r):  # the button's ground, 4 px left of its word
            i = 3 * (round(r[1] + 6) * pic[0] + round(r[0] - 4))
            return tuple(pic[1][i:i + 3])
        expect(max(abs(a - b) for a, b in zip(face(lit), face(others[-1]))) > 20, "%s: its button is lit" % what)
print("%d failed" % fails)
sys.exit(1 if fails else 0)
