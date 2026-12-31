#!/usr/bin/env python3
"""Gridline - K-640: the clip's cards on the Tracker's Sample page (Advanced), Dark and Light, 100 % and 200 %.

"Auto crossfade" stands on the title's line (it was 3 px higher), and the clip's wave ends before the gain's number (it
ran through it). Usage: k640_tracker_clip_app.py <gridline-app> <test_song.gridline.json> <startup.wav> <out dir>"""
import json
import os
import re
import shutil
import subprocess
import sys

app, song, wav, out = sys.argv[1:5]
shutil.rmtree(out, ignore_errors=True)
bad = n = 0


def ok(cond, what):
    global bad, n
    n += 1
    bad += not cond
    print("%s %d - %s" % ("ok" if cond else "not ok", n, what))


def ppm(path):
    data = open(path, "rb").read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    w, h = int(m.group(1)), int(m.group(2))
    return w, h, data[m.end():]


for theme in ("dark", "light"):
    for scale in (1, 2):
        tag = "%s_%d" % (theme, scale)
        d = os.path.join(out, tag)
        os.makedirs(d + "/gridline")
        os.makedirs(d + "/home")
        shutil.copy(wav, d + "/Take.wav")
        s = open(song, encoding="utf-8").read()
        channel = {"color": 5219296, "gain": 0.8, "id": 60, "mixerTrack": 0, "muted": False, "name": "Take", "pan": 0, "pitch": 0,
                   "plugin": {"type": "gl.sampler", "data": d + "/Take.wav", "params": []}, "solo": False, "steps": []}
        clip = {"id": 70, "kind": "audio", "source": 60, "track": 7, "start": 0, "length": 1536, "pattern": 0, "gain": 1.0}
        s = s.replace('"channels": [', '"channels": [' + json.dumps(channel) + ", ").replace('"playlist": [', '"playlist": [' + json.dumps(clip) + ", ")
        s = re.sub(r'"nextId": *[0-9]+', '"nextId": 100', s)
        open(d + "/song.gridline.json", "w", encoding="utf-8").write(s)
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "tracker", "ui.clipWindowView": "advanced",
                                                             "theme.mode": theme, "ui.darkTheme": theme == "dark"}},
                  open(d + "/gridline/settings.json", "w", encoding="utf-8"))
        # The sample page opens on its simple editor: "Advanced" stands beside it, at one place at this size.
        open(d + "/in.txt", "w", encoding="utf-8").write("6 clipeditor dbl 70\n20 move 130 561\n22 down 0\n24 up 0\n34 clipeditor tab 0\n")
        env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
                   GRIDLINE_CONFIG_HOME=d, HOME=d + "/home")
        r = subprocess.run([app, d + "/song.gridline.json", "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "%dx%d" % (1440 * scale, 900 * scale),
                            "--ui-scale", str(scale), "--frames", "60", "--dev-input", d + "/in.txt", "--screenshot", d + "/x.ppm",
                            "--align-audit", d + "/a.tsv"], env=env, capture_output=True, text=True, timeout=240)
        ok(r.returncode == 0, tag + ": the app ran")
        if r.returncode:
            continue
        texts = {}
        for line in open(d + "/a.tsv.texts.tsv", encoding="utf-8").read().splitlines()[1:]:
            f = line.split("\t")
            texts.setdefault(f[-1].replace(" ", ""), [float(v) for v in f[1:5]])
        title, switch, gain, clipcard = (texts.get(k) for k in ("FADES", "Autocrossfade", "+0.0dB", "CLIP"))
        ok(all((title, switch, gain, clipcard)), tag + ": the cards' texts are there")
        if not all((title, switch, gain, clipcard)):
            continue
        off = (switch[1] + switch[3] / 2) - (title[1] + title[3] / 2)
        ok(abs(off) <= 1.0, "%s: Auto crossfade on the title's line (%.1f px off)" % (tag, off))
        w, h, px = ppm(d + "/x.ppm")
        at = lambda x, y: px[(y * w + x) * 3:(y * w + x) * 3 + 3]
        # Above the number, inside the display: one plain ground, no wave.
        x0, x1 = int((gain[0] - 2) * scale), int((gain[0] + gain[2]) * scale)
        y0, y1 = int((gain[1] - 34) * scale), int((gain[1] - 2) * scale)
        ground = at(x0, y0)
        drawn = sum(max(abs(a - b) for a, b in zip(at(x, y), ground)) > 12 for y in range(y0, y1) for x in range(x0, x1))
        ok(drawn == 0, "%s: no wave above and behind the gain's number (%d pixels)" % (tag, drawn))
print("1..%d" % n)
sys.exit(1 if bad else 0)
