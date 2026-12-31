#!/usr/bin/env python3
# Gridline - K-685: two windows that show the MIDI controllers stand tidy, read from the drawn items at 100 and 200 %:
#   1. Import MIDI data: the track list shows whole rows, as far from its last row to the panel's edge as the panels'
#      other rows; MIDI channels 1 to 8 and 9 to 16 stand in the same eight columns;
#   2. the piano roll's lane menu: every row and heading starts its words at the same place;
#   3. its menu of further controllers: the number's row and the line under it start there too, the longest line whole.
#   python3 k685_menu_tidy_app.py <gridline-app> <project.gridline.json> <out dir>
import os
import shutil
import subprocess
import sys

APP, DEMO, OUT = (os.path.abspath(x) for x in sys.argv[1:4])
shutil.rmtree(OUT, ignore_errors=True)
failures = 0


def check(ok, name, seen=""):
    global failures
    print(("ok - " if ok else "FAIL - ") + name + ("" if ok else "  (%s)" % (seen,)), flush=True)
    failures += not ok


def run(tag, scale, show, script, frames=70):
    """The words on the last picture: window -> [(x, y, w, h, text)], in logical pixels."""
    home = os.path.join(OUT, "%s_%d" % (tag, scale))
    os.makedirs(os.path.join(home, "cfg/gridline"))
    with open(os.path.join(home, "cfg/gridline/settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    with open(os.path.join(home, "in.txt"), "w") as f:
        f.write("5 toasts clear\n" + script)
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=os.path.join(home, "cfg"), HOME=home, GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", SDL_AUDIODRIVER="dummy")
    subprocess.run([APP, DEMO, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--scale", str(scale), "--frames", str(frames), "--show", show,
                    "--dev-input", os.path.join(home, "in.txt"), "--align-audit", os.path.join(home, "a.tsv"), "--screenshot", os.path.join(home, "s.ppm")],
                   env=env, capture_output=True, timeout=240)
    os.remove(os.path.join(home, "s.ppm"))
    out = {}
    with open(os.path.join(home, "a.tsv.texts.tsv"), encoding="utf-8") as f:
        for t in (line.rstrip("\n").split("\t") for line in list(f)[1:]):
            out.setdefault(t[0], []).append(tuple(float(v) for v in t[1:5]) + (t[8],))
    return out


for scale in (1, 2):
    at = "%d %%: " % (100 * scale)
    words = run("import", scale, "midiimport", "")
    texts = next((v for k, v in words.items() if k.endswith("###midiimport")), [])
    y = {t[4]: t[1] for t in texts}
    x = {t[4]: t[0] for t in texts}
    tracks = [t[1] for t in texts if "notes,ch" in t[4]]
    check(len(tracks) > 3 and all(str(c) in x for c in range(1, 17)), at + "the import window is on the picture", len(texts))
    if not tracks or "16" not in x:
        continue
    below, usual = y["MIDICHANNELS"] - max(tracks), y["INSTRUMENTS"] - y["16"]
    check(abs(below - usual) < 0.6, at + "the track list ends after a whole row, with the room the other panels leave", "%.1f, others %.1f" % (below, usual))
    check(all(abs(x[str(c)] - x[str(c + 8)]) < 0.6 for c in range(1, 9)) and len({round(x[str(c + 1)] - x[str(c)]) for c in range(1, 8)}) == 1,
          at + "the MIDI channels stand in eight even columns", [(x[str(c)], x[str(c + 8)]) for c in range(1, 9)])
    words = run("menu", scale, "autolane", "20 move 250 850\n22 down 0\n24 up 0\n")
    rows = next((v for v in words.values() if any(t[4] == "Releasevelocity" for t in v)), [])
    rows = [t for t in rows if not t[4].startswith("Ctrl+") and t[4] != "Del"]
    check(len(rows) > 15 and len({round(t[0]) for t in rows}) == 1, at + "the lane menu's words start at one place", sorted({(t[0], t[4]) for t in rows}))
    words = run("other", scale, "autolane", '20 move 250 850\n22 down 0\n24 up 0\n40 atitem "MIDI controllers"\n80 atitem "Other"\n'
                '120 atitem "Add" -58 0\n124 down 0\n126 up 0\n132 text 64\n', 170)
    rows = next((v for v in words.values() if any(t[4] == "CCnumber" for t in v)), [])
    x = {t[4]: t[0] for t in rows}
    line = next((k for k in x if k.startswith("CC64isthe")), "")
    check(len(rows) > 13 and line and not line.endswith("..."), at + "the further controllers are on the picture, the reason whole", sorted(x))
    check(bool(line) and abs(x["CCnumber"] - x["Footpedal(CC4)"]) < 0.6 and abs(x[line] - x["Footpedal(CC4)"]) < 0.6,
          at + "the number's row and the line under it start where the names do", (x.get("Footpedal(CC4)"), x.get("CCnumber"), x.get(line)))
print("%d failed" % failures)
sys.exit(1 if failures else 0)
