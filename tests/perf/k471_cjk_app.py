#!/usr/bin/env python3
# Gridline - K-471 P6 (0.8.0): the CJK fallback font is mapped, not read at start (the plan's risk R6:
# Chinese, Japanese and Korean names must still draw whole in an English session). In the real app
# (hidden, SDL's dummy audio driver, no plugin scan, HOME and the settings folder in the test folder):
#   mapped    an English start draws every character of a Japanese name (dev-input glyphcheck: none
#             missing) and reads none of the CJK font's bytes (--startup-report: cjk_font_bytes 0,
#             cjk_font_mapped > 0);
#   no font   with the fallback left out (GRIDLINE_NO_CJK_FALLBACK=1) the same check finds every
#             Japanese character missing: the check sees the failure it guards against.
# A system without a CJK font (nothing to map) skips with code 77.
#   k471_cjk_app.py <gridline-app> <out-folder>
import json
import os
import re
import shutil
import subprocess
import sys

app, out = sys.argv[1:3]
NAME = "\u30c9\u30e9\u30e0\u3068\u30d9\u30fc\u30b9"  # Japanese: "drums and bass" (7 characters)
failures = 0
checks = 0


def expect(ok, name):
    global failures, checks
    checks += 1
    print("%s %d - %s" % ("ok" if ok else "not ok", checks, name))
    sys.stdout.flush()
    if not ok:
        failures += 1


def run(tag, extra_env):
    folder = os.path.join(out, tag)
    os.makedirs(os.path.join(folder, "cfg", "gridline"))
    os.makedirs(os.path.join(folder, "home"))
    os.makedirs(os.path.join(folder, "sentinel"))
    with open(os.path.join(folder, "input.txt"), "w", encoding="utf-8") as f:
        f.write("20 glyphcheck %s\n21 glyphcheck Drums\n22 quit discard\n" % NAME)
    env = dict(os.environ, HOME=os.path.join(folder, "home"), GRIDLINE_CONFIG_HOME=os.path.join(folder, "cfg"),
               GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(folder, "sentinel"), SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1")
    env.update(extra_env)
    report = os.path.join(folder, "startup.json")
    p = subprocess.run([app, "--hidden", "--no-update-check", "--no-ui-sounds", "--startup-report", report,
                        "--dev-input", os.path.join(folder, "input.txt"), "--frames", "40"],
                       env=env, capture_output=True, text=True, timeout=600)
    found = [(int(m.group(1)), int(m.group(2))) for m in re.finditer(r"glyphcheck frame \d+: chars (\d+) missing (\d+)", p.stdout)]
    notes = {}
    try:
        with open(report, encoding="utf-8") as f:
            notes = json.load(f).get("notes", {})
    except (OSError, ValueError):
        pass
    return p.returncode, found, notes


if os.path.isdir(out):
    shutil.rmtree(out)
os.makedirs(out)
rc, found, notes = run("mapped", {})
expect(rc == 0 and len(found) == 2, "the app ran and checked both names (rc %d)" % rc)
if notes.get("cjk_font_mapped", 0) == 0 and notes.get("cjk_font_bytes", 0) == 0:
    print("# no CJK font on this system: skipped")
    sys.exit(77)
expect(len(found) == 2 and found[0] == (7, 0), "English session: every character of the Japanese name draws (%s)" % found[:1])
expect(len(found) == 2 and found[1] == (5, 0), "English session: the Latin name draws (%s)" % found[1:])
expect(notes.get("cjk_font_bytes") == 0 and notes.get("cjk_font_mapped", 0) > 0,
       "the CJK font is mapped, none of it read at start (read %s, mapped %s)" % (notes.get("cjk_font_bytes"), notes.get("cjk_font_mapped")))
rc, found, notes = run("nofont", {"GRIDLINE_NO_CJK_FALLBACK": "1"})
expect(rc == 0 and len(found) == 2 and found[0] == (7, 7),
       "without the fallback the check finds every Japanese character missing (%s)" % found[:1])
print("1..%d" % checks)
sys.exit(1 if failures else 0)
