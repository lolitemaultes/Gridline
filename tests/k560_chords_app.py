#!/usr/bin/env python3
# Gridline - K-560: the Score of a song with a chord in its chord lane, in the app with a real pointer. The chord's name
# is drawn inside the music's clip; what lies outside the music still takes its clicks.
#
#   line    the scrollbar's thumb drags the music to its end, and a click on the ruler plays from there
#   page    the scrollbar's thumb drags the page to its end
#   each with and without the chord
#   python3 k560_chords_app.py <gridline-app> <test_song.gridline.json> <out dir>
import json, os, re, shutil, subprocess, sys

APP, DEMO, OUT = sys.argv[1:4]
BAR = 384
fails = 0


def check(ok, what, more=""):
    global fails
    print(("ok - " if ok else "FAIL: ") + what + ("" if ok else "\n   " + str(more)[:900]))
    fails += 0 if ok else 1


def run(tag, script, chord, page):
    out = os.path.join(OUT, tag)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "cfg", "home"))
    os.makedirs(os.path.join(out, "cfg", "gridline"))
    d = json.load(open(DEMO))
    s = d.get("song", d)
    s["patterns"][0]["notes"] = {"22": [dict(start=b * BAR + q * 96, length=96, pitch=72 + (b * 3 + q * 2) % 9, velocity=100) for b in range(15) for q in range(4)]}
    s["patterns"][0]["steps"] = {}
    s["playlist"] = [dict(id=900, length=0, pattern=19, start=0, track=0)]
    s["harmony"] = dict(v=1, keys=[], chords=[dict(id=950, start=0, length=BAR, symbol="G", root=7, quality="")] if chord else [])
    path = os.path.join(out, "song.gridline.json")
    json.dump(d, open(path, "w"))
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write("3 toasts clear\n4 typing off\n5 layout open Score\n6 parts score clef treble\n7 windowat Score 20 80\n" + script)
    json.dump({"format": "gridline-settings", "values": {"score.pageView": page}}, open(os.path.join(out, "cfg", "gridline", "settings.json"), "w"))
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"), HOME=os.path.join(out, "cfg", "home"), SDL_AUDIODRIVER="dummy", GRIDLINE_DEV_SCORE="1",
               GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_QUIET_WINDOWS="1")
    r = subprocess.run([APP, path, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--edit", "0", "2", "--hide", "rack", "--hide", "mixer",
                        "--dev-input", os.path.join(out, "in.txt")], env=env, capture_output=True, text=True, timeout=180)
    open(os.path.join(out, "run.log"), "w").write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    if r.returncode != 0:
        print("FAIL: %s: gridline-app ended with %d" % (tag, r.returncode))
        sys.exit(1)
    return r.stdout


VIEW = re.compile(r"score view music (\S+) y (\S+) (\S+) x1 (\S+) scroll (\S+) (\S+) of (\S+) (\S+) play (\S+) mode (\d) pos (\S+)")
HEADS = "%d parts score heads\n"
QUIT = "%d quit discard\n"


def views(o):  # 1 y0, 2 y1, 4 5 scrolled, 7 furthest down, 9 mode (0: pattern), 10 where it plays
    return [[float(v) for v in m] for m in VIEW.findall(o)]


def drag(x0, y0, x1, y1):
    return "12 move %d %d\n14 down 0\n16 move %d %d\n18 move %d %d\n20 up 0\n" % (x0, y0, (x0 + x1) / 2, (y0 + y1) / 2, x1, y1)


for chord in (False, True):
    song = "with a chord" if chord else "without chords"
    o = run("line_at_%d" % chord, HEADS % 12 + QUIT % 16, chord, False)
    check(bool(re.search(r"^score chord G ", o, re.M)) == chord, song + ": the chord's name is there or not", o[-300:])
    t0, t1, y, r0, r1 = [float(v) for v in re.search(r"score bar (\S+) (\S+) y (\S+) of (\S+) (\S+)", o).groups()]
    o1 = run("line_bar_%d" % chord, drag((t0 + t1) / 2, y, r1, y) + HEADS % 24 + QUIT % 28, chord, False)
    v, b = views(o1)[0], [float(x) for x in re.search(r"score bar (\S+) (\S+) y", o1).groups()]
    check(v[4] > 100 and abs(b[1] - r1) < 2, song + ", one line: the scrollbar's thumb goes to the music's end", (v, b, r1))

    place = {int(t): float(l) for t, l in re.findall(r"score place (\d+) x \S+ line (\S+)", o)}
    o1 = run("line_ruler_%d" % chord, "12 move %d %d\n14 down 0\n16 up 0\n" % (round(place[BAR]), round(views(o)[0][1] + 8)) + HEADS % 20 + QUIT % 24, chord, False)
    v = views(o1)[0]
    check(v[9] == 0 and abs(v[10] - BAR) <= 24, song + ", one line: a click on the ruler plays from there", v)

    o = run("page_at_%d" % chord, HEADS % 12 + QUIT % 16, chord, True)
    t0, t1, x = [float(v) for v in re.search(r"score bar (\S+) (\S+) x (\S+)", o).groups()]
    v = views(run("page_bar_%d" % chord, drag(x, (t0 + t1) / 2, x, views(o)[0][2]) + HEADS % 24 + QUIT % 28, chord, True))[0]
    check(v[7] > 0 and abs(v[5] - v[7]) < 1, song + ", page view: the scrollbar's thumb goes to the page's end", v)

print("%d failed" % fails)
sys.exit(1 if fails else 0)
