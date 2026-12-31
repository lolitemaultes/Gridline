#!/usr/bin/env python3
"""K-94: three places in the scrolling dialogs, measured in a short window (they scroll) and in a tall one, at 100 and 200 %:
 - Import MIDI data: the track list's scroll bar stands 8 px inside its panel's outline;
 - Render to sampled instrument: the sentence beside "A key range" stands on the button's text line;
 - Convert to MIDI: the footer's first button starts at the panels' left edge.
   k094_dialog_rows_app.py <gridline-app> <test_song.gridline.json> <startup.wav> <out dir>"""
import json, os, shutil, subprocess, sys

APP, DEMO, WAV, OUT = sys.argv[1:5]
bad = 0


def check(good, name, seen=""):
    global bad
    bad += not good
    print(("ok - " if good else "FAIL: ") + name + ("" if good else "  (%s)" % (seen,)), flush=True)


def run(tag, scale, height, options, script):
    out = os.path.join(OUT, "%s_%d_%d" % (tag, scale, height))
    os.makedirs(os.path.join(out, "gridline"))
    open(os.path.join(out, "gridline", "settings.json"), "w").write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    open(os.path.join(out, "in.txt"), "w").write("5 toasts clear\n" + script)
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=out, HOME=out, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_NO_UPDATE_CHECK="1")
    subprocess.run([APP, os.path.join(OUT, "song.gridline.json"), "--ui-scale", str(scale), "--size", "%dx%d" % (1240 * scale, height * scale), "--hidden",
                    "--no-ui-sounds", "--no-update-check", "--frames", "60", "--dev-input", os.path.join(out, "in.txt"), "--align-audit",
                    os.path.join(out, "a.tsv"), "--screenshot", os.path.join(out, "s.ppm")] + options, env=env, capture_output=True, timeout=240)
    os.remove(os.path.join(out, "s.ppm"))
    rows = [l.split("\t") for l in open(os.path.join(out, "a.tsv.items.tsv"), encoding="utf-8").read().splitlines()]
    texts = [l.split("\t") for l in open(os.path.join(out, "a.tsv.texts.tsv"), encoding="utf-8").read().splitlines()[1:]]
    return ([[float(v) for v in r[1:6]] for r in rows if r[0].endswith("###" + tag)],
            [([float(v) for v in t[1:5]], t[8]) for t in texts if t[0].endswith("###" + tag)])


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
shutil.copy(WAV, os.path.join(OUT, "Take.wav"))
song = json.load(open(DEMO, encoding="utf-8"))
song["channels"].append({"color": 5219296, "gain": 0.8, "id": 60, "mixerTrack": 0, "muted": False, "name": "Take", "pan": 0, "pitch": 0,
                         "plugin": {"type": "gl.sampler", "data": os.path.join(OUT, "Take.wav"), "params": []}})
song["playlist"].append({"id": 70, "kind": "audio", "source": 60, "track": 7, "start": 0, "length": 1536, "pattern": 0, "gain": 1.0})
song["nextId"] = 100
json.dump(song, open(os.path.join(OUT, "song.gridline.json"), "w", encoding="utf-8"))

for scale in (1, 2):
    for height in (600, 1000):
        what = "%d %%, %s window: " % (100 * scale, "short" if height == 600 else "tall")
        boxes, texts = run("midiimport", scale, height, ["--show", "midiimport"], "")
        body = max((b for b in boxes if b[2] > 300 and b[3] > 150), key=lambda b: b[2] * b[3])
        bars = sorted(b for b in boxes if abs(b[2] - 10) < 0.6 and b[3] > 60)
        right = next((b[4] for b in boxes if bars and b[1] > bars[0][1] + bars[0][3] and b[2] < 100), 0) + 9  # the outline: 9 px after where a panel's content ends
        check(bars and abs(right - 8 - bars[0][0] - 10) < 1.1, what + "Import MIDI data: the list's scroll bar is 8 px inside the outline",
              "%s px" % (bars and right - bars[0][0] - 10))
        boxes, texts = run("j59render", scale, height, ["--show", "rendersampler"], "")
        line = {t.replace(" ", ""): b[1] + b[3] / 2 for b, t in texts}
        button, sentence = line.get("Akeyrange"), line.get("orselectnotesinthepianoroll")
        if button is None:  # (a button's words may be left out of the list: its row's label then)
            button = line.get("Sample")
        check(button is not None and sentence is not None and abs(button - sentence) < 0.6, what + "Render to sampled instrument: the sentence is on the button's text line",
              "%s, %s" % (button, sentence))
        boxes, texts = run("sampletomidi", scale, height, [], "8 s2m open 70\n14 s2m wait\n")
        body = max((b for b in boxes if b[2] > 300 and b[3] > 150), key=lambda b: b[2] * b[3])
        send = max((b for b in boxes if b[1] > body[1] + body[3] and b[2] == 156), key=lambda b: b[1])  # Send to Piano Roll
        foot = sorted(b for b in boxes if b[1] == send[1] and b[3] == 24 and b[2] in (114, 102, 84, 156))
        check(len(foot) == 4 and abs(foot[0][0] - body[0]) < 0.6, what + "Convert to MIDI: the footer starts at the panels' left edge", (body[0], foot[:1]))
        check(len(foot) == 4 and abs(foot[3][0] + foot[3][2] - body[0] - body[2]) < 1.1, what + "Convert to MIDI: and ends at the body's right edge", foot[-1:])
        # (its check boxes in a panel, 24 high and as wide as their words, under the first field's left edge)
        field = min(b[0] for b in boxes if 170 < b[2] < 180 and b[3] == 20) - 2
        ticks = [b[0] for b in boxes if b[3] == 24 and b[1] < body[1] + body[3] and field < b[0] < field + 20]
        check(not ticks, what + "Convert to MIDI: the check boxes start at the fields' left edge", (field, ticks))
print("%d failed" % bad)
sys.exit(1 if bad else 0)
