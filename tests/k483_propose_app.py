#!/usr/bin/env python3
"""Gridline - K-483: at the Propose level an assistant's commands change nothing the user has not accepted, in the real app.
  1. Save, Save new version, a keyboard command of the playlist, a menu row, a GSF command and a plugin row are refused with what to
     do instead: the project's file keeps its bytes and its time, no file is added, the song and its undo steps stay.
  2. Windows and settings pages still open; a change through a tool waits as a proposal without an undo step.
  3. With changes allowed all of the first list run.
  4. While the song plays, a proposal leaves it playing, with the pattern shown and the undo list as they were.
  5. A project opened from a zip: a kept version is not restored while changes are proposed; with changes allowed it is.
  python3 k483_propose_app.py <gridline-app> <song> <out dir>"""
import glob, json, os, re, shutil, subprocess, sys, zipfile

APP, SONG, OUT = sys.argv[1], sys.argv[2], os.path.abspath(sys.argv[3])
fails = 0
ROWS = ["cmd:playlist.marker", "menu:Options/Arrangements/New arrangement", "gsf:gsfDemo/reset", "plug:gl.synth", "cmd:file.save", "cmd:file.saveNewVersion"]


def ok(cond, what):
    global fails
    fails += not cond
    print(("ok - " if cond else "FAIL - ") + what, flush=True)


def run(tag, propose, calls, zipped=False, keep=False, first=()):
    out = os.path.join(OUT, tag)
    if not keep:
        shutil.rmtree(out, ignore_errors=True)
    for d in ("cfg/gridline", "home", "sentinel", "proj"):
        os.makedirs(os.path.join(out, d), exist_ok=True)
    with open(os.path.join(out, "cfg/gridline/settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio", "ui.menuStyle": "studio", "mcp.enabled": True,
                                                              "mcp.allowEdits": True, "mcp.propose": propose}}, f)
    song = os.path.join(out, "proj/song.zip" if zipped else "proj/song.gridline.json")
    if not zipped:
        shutil.copyfile(SONG, song)
    elif not keep:
        with zipfile.ZipFile(song, "w") as z:
            z.write(SONG, "Tune.gridline")
    os.utime(song, (1700000000, 1700000000))
    lines = ["4 typing off", "6 gsfdemo on", *first]
    at = 20
    for tool, args in calls:
        lines += [f"{at} mcp call {tool} " + json.dumps(args).replace('"', "'"), f"{at + 24} mcp call get_song {{}}", f"{at + 25} mcp call get_history {{}}"]
        at += 30
    lines.append(f"{at} quit discard")
    with open(os.path.join(out, "in.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_LANG="en", GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(out, "sentinel"),
               HOME=os.path.join(out, "home"), GRIDLINE_CONFIG_HOME=os.path.join(out, "cfg"), GRIDLINE_CACHE_DIR=os.path.join(out, "cache"))
    env.setdefault("GRIDLINE_DEV_DISK_FREE_GB", "500")  # the versions floor reads 500 GB free, whatever the disk has (set to 1: a full disk's output)
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900", "--dev-input", os.path.join(out, "in.txt")],
                       env=env, capture_output=True, text=True, timeout=400)
    with open(os.path.join(out, "log.txt"), "w") as f:
        f.write(r.stdout + r.stderr)
    ok(r.returncode == 0, f"{tag}: the app ran (rc {r.returncode})")
    replies = []
    for name, text in re.findall(r"^MCP RESULT (\w+) (.*)$", r.stdout, re.M):
        res = json.loads(text)
        res = res.get("result", {"isError": True, "content": [{"text": json.dumps(res.get("error"))}]})
        replies.append((name, res.get("isError", False), res["content"][0]["text"]))
    ok(len(replies) == 3 * len(calls), f"{tag}: every call was answered ({len(replies)})")
    return out, song, [replies[i:i + 3] for i in range(0, len(replies), 3)]


calls = [("list_patterns", {})] + [("run_command", {"id": i}) for i in ROWS]
calls += [("run_command", {"id": "win:Mixer"}), ("set_song", {"tempo": 99})]
out, song, got = run("propose", True, calls)
start = (got[0][1][2], got[0][2][2]) if got else None
for (tool, args), g in zip(calls[1:], got[1:]):
    what = args.get("id", tool)
    if what in ROWS:
        ok(g[0][1] and "Allow changes" in g[0][2], f"propose: {what} is refused and says what to do ({g[0][2][:160]})")
    else:
        ok(not g[0][1], f"propose: {what} answers ({g[0][2][:160]})")
    ok((g[1][2], g[2][2]) == start, f"propose: after {what} the song and its undo steps are as they were")
if len(got) == len(calls):
    ok('"proposed"' in got[-1][0][2], "propose: a new tempo waits as a proposal")
ok(open(song, "rb").read() == open(SONG, "rb").read() and int(os.stat(song).st_mtime) == 1700000000, "propose: the project's file has its bytes and its time")
ok(os.listdir(os.path.join(out, "proj")) == ["song.gridline.json"], f"propose: no file was added ({sorted(os.listdir(os.path.join(out, 'proj')))})")

out, song, got = run("allow", False, [("list_patterns", {})] + [("run_command", {"id": i}) for i in ROWS])
last = got[0][1:] if got else None
for what, g in zip(ROWS, got[1:]):
    ok(not g[0][1], f"allowed: {what} runs ({g[0][2][:160]})")
    if not what.startswith("cmd:file."):
        ok([x[2] for x in g[1:]] != [x[2] for x in last], f"allowed: {what} changed the song")
    last = g[1:]
ok(open(song, "rb").read() != open(SONG, "rb").read(), "allowed: Save wrote the project's file")
ok(len(os.listdir(os.path.join(out, "proj"))) > 1, f"allowed: Save new version made a file ({sorted(os.listdir(os.path.join(out, 'proj')))})")

# While it plays.
def heard(g):
    p = json.loads(g[1][2])
    return {k: v for k, v in p.get("transport", p).items() if k != "position"}, g[2][2]


tools = [("list_patterns", {}), ("set_song", {"tempo": 99}), ("add_pattern", {"name": "New"}), ("add_channel", {"plugin": "gl.kick"}), ("remove_channel", {"channel": 1})]
out, song, got = run("playing", True, tools, first=["8 playmode song", "10 key space"])
if got:
    ok('"playing":true' in got[0][1][2].replace(" ", ""), "playing: the song plays")
    ok(got[0][1][2] != got[-1][1][2], "playing: it goes on")
    for (tool, _), g in zip(tools[1:], got[1:]):
        ok('"proposed"' in g[0][2] and heard(g) == heard(got[0]), f"playing: {tool} waits, the song plays on, pattern and steps as before")

# A zipped project and its versions.
tempo = lambda g: json.loads(g[1][2]).get("tempo")
out, song, got = run("zip", False, [("set_song", {"tempo": 133}), ("keep_version", {"note": "K"}), ("list_versions", {})], zipped=True)
ids = re.findall(r'"id": ?"([^"]+)"', got[-1][0][2]) if got else []
# (with little free space Gridline keeps none and says so: its answer to keep_version, "Versions paused: the disk has less than ...")
why = "" if ids or not got else f"; keep_version answered: {got[1][0][2][:200]}"
ok(len(ids) > 0, f"zip: a version is kept {ids}{why}")
if ids:
    for level in (True, False):
        out, song, got = run("zip", level, [("set_song" if not level else "list_patterns", {"tempo": 90} if not level else {}), ("restore_version", {"id": ids[0]}), ("list_patterns", {})], zipped=True, keep=True)
        if level:
            ok(got[1][0][1] and "Allow changes" in got[1][0][2], f"zip, propose: restoring is refused and says what to do ({got[1][0][2][:160]})")
            ok(tempo(got[0]) == tempo(got[1]) == tempo(got[2]) and got[0][2][2] == got[2][2][2], f"zip, propose: the song and its steps stay ({tempo(got[0])}, {tempo(got[2])})")
        else:
            ok(not got[1][0][1] and tempo(got[2]) == 133, f"zip, allowed: the version is back ({tempo(got[0])}, {tempo(got[2])}; {got[1][0][2][:160]})")
print(f"{fails} failed")
sys.exit(1 if fails else 0)
