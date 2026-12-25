#!/usr/bin/env python3
"""Gridline - GSF A2: the text audit (--align-audit) reads the texts of the last frame back from what was drawn. When the font
texture is replaced within that frame (new letters can make it grow), the texts drawn before can't be read back: the audit
then takes one more frame, once, and says so.

  a  a run without a replaced texture: no further frame; its texts are the measure;
  b  replaced in the audited frame: one further frame, said once, and the same texts are found;
  c  planted: replaced in the further frame too. There is no second one: the texts are missing, and a test that looks for
     them fails.

  python3 gsf_audit_font_texture_app.py <gridline-app> <song.gridline.json> <out dir>
"""
import concurrent.futures
import os
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
FRAMES = 40
NOTE = "align audit: the font texture was replaced in frame"
WANTED = {"Kick", "Playlist", "Browser", "Master"}
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


def run(job):
    name, line = job
    d = os.path.join(OUT, name)
    os.makedirs(os.path.join(d, "home"))
    song, script, tsv = os.path.join(d, "song.gridline.json"), os.path.join(d, "script.txt"), os.path.join(d, "audit.tsv")
    shutil.copyfile(SONG, song)
    with open(script, "w") as f:
        f.write(line)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=os.path.join(d, "home"),
               HOME=os.path.join(d, "home"))
    p = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--layout", "studio", "--size", "1440x900",
                        "--frames", str(FRAMES), "--dev-input", script, "--align-audit", tsv, "--screenshot", os.path.join(d, "x.ppm")],
                       env=env, capture_output=True, text=True, timeout=240, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(p.stdout + "\n" + p.stderr)
    texts = []
    if os.path.exists(tsv + ".texts.tsv"):
        with open(tsv + ".texts.tsv", encoding="utf-8") as f:
            texts = [x.rstrip("\n").split("\t")[-1] for x in f][1:]
    return p.returncode, p.stdout.count(NOTE), texts


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
last = FRAMES - 1
JOBS = [("plain", "2 cursor 0\n"), ("replaced", "%d fontgrow\n" % last), ("planted", "%d fontgrow 2\n" % last)]
with concurrent.futures.ThreadPoolExecutor(3) as pool:
    plain, replaced, planted = pool.map(run, JOBS)
ok(plain[0] == replaced[0] == planted[0] == 0, "the app ran (%d, %d, %d)" % (plain[0], replaced[0], planted[0]))
ok(plain[1] == 0 and WANTED <= set(plain[2]), "a: no further frame, %d texts" % len(plain[2]))
ok(replaced[1] == 1, "b: one further frame, said once (%d)" % replaced[1])
ok(WANTED <= set(replaced[2]) and sorted(replaced[2]) == sorted(plain[2]), "b: the same texts are found (%d of %d)" % (len(replaced[2]), len(plain[2])))
ok(planted[1] == 1, "c: still only one further frame (%d)" % planted[1])
ok(not WANTED & set(planted[2]), "c: the texts are missing, so looking for them fails (%d texts)" % len(planted[2]))
print("%d failures" % len(failures))
sys.exit(1 if failures else 0)
