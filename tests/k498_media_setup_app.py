#!/usr/bin/env python3
# Gridline - K-498 (GitHub #95): the release packages no longer carry yt-dlp and ffmpeg. In the real app
# (hidden, isolated config folder and HOME, SDL's dummy audio driver, the offline stand-in for GitHub:
# GRIDLINE_URLIMPORT_FAKE_NET names the fake tool, nothing touches the network):
#   - with neither tool anywhere, the start-up check behind the splash sets both up in Gridline's tools
#     folder, in the background, through the usual checks ("yt-dlp set up (...). FFmpeg set up (...)");
#   - the next start, with both there and checked today, does nothing (no job);
#   - one tool missing again: only that one is set up (the other is checked), even though the day's check is done;
#   - nothing is downloaded when Check for updates is off, when Keep yt-dlp and FFmpeg up to date is
#     off, with --no-update-check, with GRIDLINE_NO_UPDATE_CHECK, with CI=1, or in a test run without
#     the offline stand-in (GRIDLINE_NO_PLUGIN_SCAN, a hidden scripted run).
# (That the job never holds up the splash is ToolsUpdater's own test, test_urlimport.)
#   python3 k498_media_setup_app.py <gridline-app> <fake media tool> <song.gridline.json> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, TOOL, SONG, OUT = sys.argv[1:5]
failures = []
passed = 0


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
        print("ok " + msg)
    else:
        failures.append(msg)
        print("FAIL: " + msg)
    sys.stdout.flush()


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
# A set-up from the offline stand-in takes a second or two; where nothing may start, 10 s show it did not.
SCRIPT = "4 waitfor urlimport-updated %d\n8 urlimport state\n10 quit discard\n"


def run(tag, values=None, env_extra=None, unset=(), args=(), fresh=True, cfg_tag=None, wait=60):
    cfg = os.path.join(OUT, "cfg_" + (cfg_tag or tag))
    if fresh:
        shutil.rmtree(cfg, ignore_errors=True)
        os.makedirs(os.path.join(cfg, "gridline"))
        vals = {"ui.layoutChosen": True}
        vals.update(values or {})
        with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
            json.dump({"format": "gridline-settings", "values": vals}, f)
    sp = os.path.join(OUT, tag + ".txt")
    with open(sp, "w") as f:
        f.write(SCRIPT % wait)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_CONFIG_HOME=cfg, HOME=cfg, GRIDLINE_URLIMPORT_FAKE_NET=TOOL,
               GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all")
    for k in ("CI", "GRIDLINE_NO_UPDATE_CHECK", "XDG_DATA_HOME", "XDG_CONFIG_HOME", "GRIDLINE_YTDLP", "GRIDLINE_FFMPEG") + tuple(unset):
        env.pop(k, None)
    env["PATH"] = "/nonexistent"  # no system yt-dlp or ffmpeg counts (the fake stand-in ignores the system anyway)
    env.update(env_extra or {})
    r = subprocess.run([APP, SONG, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "800x600", "--dev-input", sp, "--frames", "400"]
                       + list(args), env=env, capture_output=True, text=True, timeout=300)
    with open(os.path.join(OUT, tag + ".log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: the app ran (%d)" % (tag, r.returncode))
    return r.stdout, cfg


def tools_in(cfg):
    found = {}
    for dp, dn, fn in os.walk(cfg):
        if os.path.basename(dp) == "tools":
            for f in fn:
                found[f] = os.path.join(dp, f)
    return found


# ---- neither tool anywhere: both set up behind the splash ----
out, cfg = run("setup")
m = re.search(r"media tools: ([^\n]*)", out)
line = m.group(1) if m else ""
ok("yt-dlp set up (2099.01.01)." in line and "FFmpeg set up (" in line, "setup: both tools set up at start-up (%s)" % line)
t = tools_in(cfg)
ok("yt-dlp" in t and "ffmpeg" in t and "yt-dlp.version" in t and "ffmpeg.version" in t, "setup: both in Gridline's tools folder (%s)" % sorted(t))
st = re.search(r"urlimport state [^\n]*", out)
ok(st is not None and "yt-dlp installed ffmpeg installed" in st.group(0), "setup: Import from URL finds them (%s)" % (st.group(0) if st else None))

# ---- the next start: both there, checked today: no job ----
out2, _ = run("again", fresh=False, cfg_tag="setup", wait=10)
ok("media tools:" not in out2, "again: nothing to do, no job started")

# ---- one tool missing again: only that one is set up, though the day's check is done ----
if "ffmpeg" in tools_in(cfg):
    os.remove(tools_in(cfg)["ffmpeg"])
out3, _ = run("one", fresh=False, cfg_tag="setup")
m = re.search(r"media tools: ([^\n]*)", out3)
line = m.group(1) if m else ""
ok("FFmpeg set up (" in line and "yt-dlp set up" not in line, "one: only the missing ffmpeg is set up; yt-dlp, there, is only checked (%s)" % line)
ok("ffmpeg" in tools_in(cfg), "one: ffmpeg is back")

# ---- nothing downloads when it must not ----
CASES = [
    ("off_updates", {"values": {"update.auto": False}}, "Check for updates off"),
    ("off_tools", {"values": {"import.urlAutoUpdate": False}}, "Keep yt-dlp and FFmpeg up to date off"),
    ("no_check_flag", {"args": ["--no-update-check"]}, "--no-update-check"),
    ("no_check_env", {"env_extra": {"GRIDLINE_NO_UPDATE_CHECK": "1"}}, "GRIDLINE_NO_UPDATE_CHECK"),
    ("ci", {"env_extra": {"CI": "1"}}, "CI=1"),
    ("test_run", {"env_extra": {"GRIDLINE_URLIMPORT_FAKE_NET": ""}}, "a test run without the offline stand-in"),
]
for tag, kw, what in CASES:
    o, c = run(tag, wait=10, **kw)
    ok("media tools:" not in o and not tools_in(c), "%s: nothing set up or downloaded (%s)" % (tag, what))

print("%d passed, %d failed" % (passed, len(failures)))
sys.exit(1 if failures else 0)
