#!/usr/bin/env python3
"""Sweep, 0.8.0: nothing in a plugin window's title row lies over anything else, and nothing in it is cut.

The word "Engine" stood over the Save icon in Chorus, Flanger, Phaser and Freq Shifter. The overlap crawl could not see it (it
draws an editor without its window), and the header test only knew it where an editor reported it itself. Here every built-in
instrument, effect and note processor opens in its own window ("fitall"), at its own size, at the smallest setting and on the smallest screen, and the
finished frame is read back (HeaderAudit.h): words over words, buttons or edges, lines through words, cut or hidden words.
"""
import os
import subprocess
import sys

app, song, out = (os.path.abspath(p) for p in sys.argv[1:4])
langs = sys.argv[4].split(",") if len(sys.argv) > 4 else ["en"]
os.makedirs(out, exist_ok=True)
bad, said = {}, {}
# (tall windows, so that a note processor's panel, under the channel's own settings, is in view)
SIZES = (("own", "1", "", "1920x1690"), ("small", "1", "75", "1920x1690"), ("small screen", "2", "75", "1280x800"))
for lang in langs:
    for tag, scale, size, win in SIZES:
        home = os.path.join(out, ("%s_%s" % (lang, tag)).replace(" ", "_"))
        os.makedirs(home, exist_ok=True)
        script = os.path.join(home, "in.txt")
        with open(script, "w") as f:
            if size:
                f.write("1 setting ui.pluginWindowSize %s\n" % size)
            f.write("4 fitall 12\n")
        env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GL_HEADER_CHECK="1", GRIDLINE_LANG=lang,
                   GRIDLINE_CONFIG_HOME=home, HOME=home, GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(home, "sentinel"))
        env.pop("GRIDLINE_PLUGIN_WINDOW_SIZE", None)
        p = subprocess.run([app, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", win, "--ui-scale", scale, "--frames", "2600", "--hide", "playlist",
                            "--hide", "browser", "--hide", "piano", "--hide", "mixer", "--hide", "rack", "--dev-input", script],
                           env=env, capture_output=True, text=True, errors="replace", timeout=600)
        with open(os.path.join(home, "out.txt"), "w") as f:
            f.write(p.stdout + "\n" + p.stderr)
        said[lang, tag] = [l.split(":", 1)[1] for l in p.stderr.splitlines() if l.startswith("HDRCHECK ")]
        if lang != "en" and said[lang, tag] == said.get(("en", tag)):
            bad.setdefault("the run", []).append("%s %s: still in English" % (lang, tag))
        seen = [l.split() for l in p.stderr.splitlines() if l.startswith("HDRCHECK ")]
        empty = [l[1] for l in seen if int(l[2]) == 0 or int(l[4]) == 0]
        finds = [l[8:] for l in p.stderr.splitlines() if l.startswith("HDROVER ")]
        print("%s, %s size: %d windows, %d findings" % (lang, tag, len(seen), len(finds)))
        if p.returncode or len(seen) < 180:
            bad.setdefault("the run", []).append("%s %s: exit %d, %d windows checked" % (lang, tag, p.returncode, len(seen)))
        for t in empty:
            bad.setdefault(t + ": no header found", []).append("%s %s" % (lang, tag))
        for l in finds:
            bad.setdefault(l, []).append("%s %s" % (lang, tag))
for what, where in sorted(bad.items()):
    print("FAIL  %s  [%s]" % (what, ", ".join(where)))
sys.exit(1 if bad else 0)
