#!/usr/bin/env python3
"""Gridline - K-561: File > Revert to last version chosen again and again.
  1. Each Revert with nothing changed since goes one version further back, never back and forth; at the oldest it says so
     and changes nothing. Undo goes through the steps; a change starts over at the newest version. What was open before
     the first Revert is kept as a version once.
  2. An unsaved project never becomes some other unsaved song: old backups were all named "Untitled".
  python3 k561_revert_app.py <gridline-app> <out dir>"""
import json, os, re, shutil, subprocess, sys

APP, OUT = sys.argv[1], os.path.abspath(sys.argv[2])
REVERT = "palette run menu:File/Revert to last version"
fails = 0


def ok(cond, what):
    global fails
    fails += not cond
    print(("ok - " if cond else "FAIL - ") + what, flush=True)


def run(tag, script, prepare=None, again=False):
    out = os.path.join(OUT, tag)
    if not again:
        shutil.rmtree(out, ignore_errors=True)
    for d in ("cfg/gridline", "home", "sentinel"):
        os.makedirs(os.path.join(out, d), exist_ok=True)
    with open(os.path.join(out, "cfg/gridline/settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio", "ui.menuStyle": "studio"}}, f)
    song = os.path.join(out, "song.gridline")
    if prepare:
        prepare(out)
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write(script.replace("SONG", song))
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG="en", GRIDLINE_DEV_DISK_FREE_GB="500",
               GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(out, "sentinel"), HOME=os.path.join(out, "home"), GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"),
               GRIDLINE_CACHE_DIR=os.path.join(out, "cache"))
    r = subprocess.run([APP, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1280x800", "--frames", "400", "--dev-input", os.path.join(out, "in.txt"), *([song] if again else [])],
                       env=env, capture_output=True, text=True, timeout=300)
    text = r.stdout + r.stderr
    with open(os.path.join(out, "log.txt"), "w") as f:
        f.write(text)
    ok(r.returncode == 0, f"{tag}: the app ran (rc {r.returncode})")
    return [float(t) for t in re.findall(r"tempo frame \d+: ([0-9.]+)", text)], text


steps = "5 tempo 120\n8 save \"SONG\"\n20 tempo 133\n23 save \"SONG\"\n35 tempo 150\n"
steps += "".join(f"{40 + 15 * k} {REVERT}\n{50 + 15 * k} tempo\n{51 + 15 * k} toasts list\n{52 + 15 * k} toasts clear\n" for k in range(4))  # 133, 120, then the oldest: 120, 120
steps += "105 undo\n108 tempo\n111 undo\n114 tempo\n"  # back through 133 to 150
steps += f"120 {REVERT}\n130 tempo\n"  # a changed project again: the newest first
steps += f"135 tempo 99\n140 {REVERT}\n150 tempo\n155 mcp call list_versions {{}}\n170 quit discard\n"
t, text = run("steps", steps)
ok(len(t) == 8, f"steps: the tempo was reported 8 times ({t})")
if len(t) == 8:
    ok(t[0] == 133, f"steps: the first Revert brings the newest version back ({t[0]})")
    ok(t[1] == 120, f"steps: the second goes one version further back ({t[1]})")
    ok(t[2] == 120 and t[3] == 120, f"steps: at the oldest version it stays ({t[2]}, {t[3]})")
    ok(t[4:6] == [133, 150], f"steps: Undo goes through the steps ({t[4:6]})")
    ok(t[6] == 133, f"steps: after Undo, Revert starts at the newest version again ({t[6]})")
    ok(t[7] == 133, f"steps: after a change too ({t[7]})")
kept = text.count('\\"reason\\":\\"pre-restore\\"')
ok(kept == 3, f"steps: what was open is kept once per changed project, not once per Revert ({kept})")


# The message after each Revert names the version by day and time; at the oldest it says there is none before.
said = [re.findall(r"  toast (\w+): (.*)", part.split("\ntempo")[0]) for part in re.split(r"toasts frame \d+: \d+", text)[1:]]
ok(len(said) == 4, f"steps: the messages were listed 4 times ({len(said)})")
for n, cards in enumerate(said):
    if n < 2:
        ok(any(k == "info" and re.match(r"Restored the version of \d{4}-\d\d-\d\d \d\d:\d\d ", t) for k, t in cards), f"steps: Revert {n + 1} says which version it opened, day and time ({cards})")
    else:
        ok(any(t == "No earlier version of this project" for _, t in cards), f"steps: at the oldest, Revert {n + 1} says there is no earlier version ({cards})")

# What was open before the first Revert is still there after two Reverts, a save, and opening the project again: in the
# versions list, and restored from it.
script = "5 tempo 120\n8 save \"SONG\"\n20 tempo 133\n23 save \"SONG\"\n35 tempo 150\n"
run("kept", script + f"40 {REVERT}\n55 {REVERT}\n70 tempo\n75 save \"SONG\"\n95 quit discard\n")
_, text = run("kept", "20 mcp call list_versions {}\n30 quit discard\n", None, True)
at = re.search(r'\{[^{}]*\\"id\\":\\"([^"\\]+)\\"[^{}]*\\"reason\\":\\"pre-restore\\"', text)
ok(bool(at), "kept: opened again, the versions list has the state before the first Revert")
if at:
    t, _ = run("kept", f"20 mcp call restore_version {{'id':'{at.group(1)}'}}\n40 tempo\n50 quit discard\n", None, True)
    ok(t[-1:] == [150], f"kept: and restoring it brings that state back ({t})")


def oldBackup(out):
    d = os.path.join(out, "cfg/gridline/Backup")
    os.makedirs(d)
    shutil.copy(os.path.join(OUT, "steps", "song.gridline"), os.path.join(d, "Untitled (backup 2026-01-02 03-04-05).gridline"))


t, text = run("unsaved", f"5 tempo 90\n10 {REVERT}\n25 tempo\n30 quit discard\n", oldBackup)
ok(t[-1:] == [90], f"unsaved: another unsaved song's old backup never takes this one's place ({t})")
print(f"{fails} failed")
sys.exit(1 if fails else 0)
