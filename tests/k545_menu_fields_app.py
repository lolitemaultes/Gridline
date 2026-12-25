#!/usr/bin/env python3
# Gridline - K-545: lists whose names are translated show them whole, in every language: the chord editor's lengths, snap
# and cycle, its worded buttons, and the channel rack's steps per bar. A longer word there must not cost the rack its swing
# preset list; its length display holds "64 bars". The chord editor's Undo / Redo stand at the end of the first row, or,
# where that has no room (longer words, a narrow window), at the right end of the second: every other control of that row
# stays where it is. Its bottom buttons end where the rows end, however long their words are. In a rack too narrow for the length display it goes whole: at the width where it goes nothing in the
# rack's header overlaps or is cut. Real app, hidden, silent, own config and HOME.
#   python3 -I tests/k545_menu_fields_app.py <gridline-app> <out dir>
import os
import re
import shutil
import subprocess
import sys

APP, OUT = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
WANTED = ["Chord progression | ##newlen", "Chord progression | ##fitlen", "Chord progression | ##snap",
          "Chord progression | ##cycle", *(f"Chord progression | ##{b}" for b in ("scale", "gen", "fromnotes", "notes", "suggest", "tolane", "fromlane", "use", "random", "read",
                                                   "writeout", "accept", "reset", "cancel")),
          "Channel rack | ##spb", "Channel rack | ##swingpreset", "Channel rack | ##bars"]
failed = 0
shutil.rmtree(OUT, ignore_errors=True)
# (English in a window 1130 px wide too: the room decides, not the language)
for lang, size in [(x, "1440x1100") for x in ("en", "de", "es", "fr", "ja", "pt_BR")] + [("en", "1130x1100")]:
    wide = size == "1440x1100"
    name = lang if wide else lang + " narrow"
    d = os.path.join(OUT, name.replace(" ", "_"))
    os.makedirs(os.path.join(d, "home"))
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("30 combofit clear\n40 combofit all\n41 chordtool\n")  # (not the lists of the first frames, before the layout settled)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG=lang,
               GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"))
    r = subprocess.run([APP, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "45", "--size", size,
                        "--show", "chords", "--dev-input", script], env=env, capture_output=True, text=True, timeout=120)
    rows = {}
    for line in r.stdout.splitlines():
        m = re.match(r"(.+ \| ##\w+) \| (\d+) (\d+) \| (.*) \| (ok|MISS)$", line)
        if m:
            rows[m[1]] = m
    for w in WANTED if wide else []:
        m = rows.get(w)
        ok = m is not None and m[5] == "ok"
        failed += not ok
        print(f"{'ok' if ok else 'FAIL'} - {name}: {w}: " + (f'"{m[4].strip()}" needs {m[3]} of {m[2]} px' if m else "not shown"))
    g = {m[1]: (float(m[2]), float(m[3]), float(m[4])) for m in re.finditer(r'group "([^"]+)" x ([\d.]+)\.\.([\d.]+) y ([\d.]+)', r.stdout)}
    right = re.search(r"chordtool frame 41: .* right ([\d.]+)", r.stdout)
    if not right or any(k not in g for k in ("target", "undo", "adventure", "generate")):
        failed += 1
        print(f"FAIL - {name}: the chord editor's rows are not reported")
        continue
    end, first = float(right[1]), g["undo"][2] == g["target"][2]
    ok = g["adventure"][0] == g["target"][0] and (first or abs(g["undo"][1] - end) < 1)
    failed += not ok
    print(f"{'ok' if ok else 'FAIL'} - {name}: Undo / Redo on row {'1' if first else '2'} end at {g['undo'][1]:.0f} of {end:.0f}, Adventure starts at {g['adventure'][0]:.0f} (the rows at {g['target'][0]:.0f})")
    foot = re.search(r"footer ends ([\d.]+)", r.stdout)
    ok = foot is not None and abs(float(foot[1]) - end) < 1
    failed += not ok
    print(f"{'ok' if ok else 'FAIL'} - {name}: the bottom buttons end at {foot[1] if foot else '?'} of {end:.0f}")
    if not wide and first:
        failed += 1
        print(f"FAIL - {name}: the window is not narrow enough to try the second row")


def rack(lang, width):
    """(the rects of the rack's header, the length display's (room, need) or None) at this width of the rack"""
    d = os.path.join(OUT, f"rack_{lang}_{width}")
    os.makedirs(os.path.join(d, "home"), exist_ok=True)
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("20 combofit clear\n26 combofit all\n27 rack\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_LANG=lang,
               GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"))
    r = subprocess.run([APP, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--frames", "30", "--size", "1440x900",
                        "--show", "rack", "--rack", f"w{width}", "--dev-input", script], env=env, capture_output=True, text=True, timeout=120)
    rects = {m[1]: tuple(float(m[k]) for k in (2, 3, 4, 5)) for m in re.finditer(r"  rect (\w+) ([\d.]+) ([\d.]+) ([\d.]+) ([\d.]+)", r.stdout)}
    m = re.search(r"Channel rack \| ##bars \| (\d+) (\d+) \|", r.stdout)
    return rects, (int(m[1]), int(m[2])) if m else None


for lang in ("pt_BR", "ja"):
    lo, hi = 200, 300  # gone at lo, shown at hi: the step to one pixel
    seen = {w: rack(lang, w) for w in (lo, hi)}
    if seen[lo][1] or not seen[hi][1]:
        failed += 1
        print(f"FAIL - {lang}: the length display is not gone at {lo} px and shown at {hi} px")
        continue
    while hi - lo > 1:
        mid = (lo + hi) // 2
        seen[mid] = rack(lang, mid)
        lo, hi = (lo, mid) if seen[mid][1] else (mid, hi)
    rects, bars = seen[hi]
    ok = "patternname" in rects and "lengthdown" in rects and "lengthup" in rects and "add" in rects
    ok = ok and bars[1] <= bars[0] and rects["patternname"][2] <= rects["lengthdown"][0] and rects["lengthup"][2] <= rects["add"][0]
    failed += not ok
    print(f"{'ok' if ok else 'FAIL'} - {lang}: rack {hi} px wide, the length shows whole ({bars[1]} of {bars[0]} px): " +
          ", ".join(f"{k} {v[0]:.0f}..{v[2]:.0f}" for k, v in sorted(rects.items(), key=lambda x: x[1][0])))
    rects, bars = seen[lo]
    ok = "patternname" in rects and "add" in rects and not any(k.startswith("length") for k in rects)
    ok = ok and rects["patternname"][2] <= rects["add"][0]
    failed += not ok
    print(f"{'ok' if ok else 'FAIL'} - {lang}: rack {lo} px wide, the length and its buttons are gone: " +
          ", ".join(f"{k} {v[0]:.0f}..{v[2]:.0f}" for k, v in sorted(rects.items(), key=lambda x: x[1][0])))
print(f"{failed} failed")
sys.exit(1 if failed else 0)
