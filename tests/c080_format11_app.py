#!/usr/bin/env python3
# Gridline - 0.8.0: a song saved as format 11 (it uses something 0.7.9 would drop) says so, checked in the real app (hidden,
# isolated config folder and HOME, SDL's dummy audio driver).
#   * Saving it says once that Gridline 0.7.9 and older cannot open it, also when the file it goes to was an older song; the
#     second save of the same file is quiet. A song without anything new is saved without a word, in its old format.
#   * An autosave writes format 11 as well and says nothing.
#   * A project of a later Gridline is refused in words and its file stays as it was.
#   python3 c080_format11_app.py <gridline-app> <song> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
NOTICE = "Gridline 0.7.9 and older cannot open this project: it uses something new in 0.8.0"
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
old = os.path.join(OUT, "old.gridline")
new = os.path.join(OUT, "new.gridline")
later = os.path.join(OUT, "later.gridline")
with open(SONG, encoding="utf-8") as f:
    song = json.load(f)
with open(old, "w", encoding="utf-8") as f:
    json.dump(song, f)
song["mixer"][1]["slots"][0]["plugin"] = {"type": "gl.furrow", "params": []}
with open(new, "w", encoding="utf-8") as f:
    json.dump(song, f)
song["version"] = 99
with open(later, "w", encoding="utf-8") as f:
    json.dump(song, f)


def run(tag, song, lines, extra_env=None, autosave=False):
    d = os.path.join(OUT, tag)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio", "keys.profile": "studio",
                                                             "ui.menuStyle": "studio", "backup.autosave": autosave}}, f)
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("".join("%d %s\n" % (fr, cmd) for fr, cmd in lines))
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, "home"), GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"), GRIDLINE_DEV_DISK_FREE_GB="500")
    env.update(extra_env or {})
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1280x800", "--frames", "400", "--dev-input", script],
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=600, stdin=subprocess.DEVNULL)
    log = r.stdout.decode("utf-8", "replace")
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(log)
    ok(r.returncode == 0, "%s: the app ran (%d)" % (tag, r.returncode))
    return log


def version(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)["version"]


def notices(log):
    """How often each toast list shows the notice."""
    parts = re.split(r"(?=toasts frame)", log)[1:]
    return [p.count(NOTICE) for p in parts]


# --- saved by hand: said once, over an older song's file as well ------------------------------------------------------------
target = os.path.join(OUT, "target.gridline")
shutil.copyfile(old, target)
log = run("byhand", new, [(5, 'save "%s"' % target), (8, "toasts list"), (10, "toasts clear"), (12, 'save "%s"' % target), (15, "toasts list"), (20, "quit discard")])
ok(notices(log) == [1, 0], "saving a song with Furrow over an older song's file says it once (%s)" % notices(log))
ok(version(target) == 11, "and the file is format 11 (%d)" % version(target))

# --- a song without anything new: no word, the number it had ----------------------------------------------------------------
shutil.copyfile(old, target)
log = run("plain", old, [(5, 'save "%s"' % target), (8, "toasts list"), (20, "quit discard")])
ok(notices(log) == [0], "a song without anything new is saved without a word (%s)" % notices(log))
ok(version(target) == 8, "and in format 8 (%d)" % version(target))

# --- an autosave: format 11, no word ----------------------------------------------------------------------------------------
# (The explicit save sets the project's file; its notice is cleared before the autosave.)
auto = os.path.join(OUT, "auto.gridline")
log = run("autosave", new, [(5, 'save "%s"' % auto), (8, "toasts clear"), (10, "tempo 131"), (11, "waitfor sleep 8"), (14, "toasts list"), (20, "quit discard")],
          {"GRIDLINE_AUTOSAVE_TEST_SECONDS": "2"}, True)
with open(auto, encoding="utf-8") as f:
    saved = json.load(f)
ok(abs(saved["tempo"] - 131) < 1e-6 and saved["version"] == 11, "the autosave wrote format 11 (tempo %s, version %s)" % (saved["tempo"], saved["version"]))
ok(notices(log) == [0], "and said nothing (%s)" % notices(log))

# --- a later Gridline's project ---------------------------------------------------------------------------------------------
with open(later, "rb") as f:
    before = f.read()
log = run("later", later, [(20, "toasts list"), (22, "docstate"), (30, "quit discard")])
with open(later, "rb") as f:
    ok(f.read() == before, "a later Gridline's file stays as it was")

if failures:
    print("FAILED: %d" % len(failures))
sys.exit(1 if failures else 0)
