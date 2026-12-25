#!/usr/bin/env python3
# Gridline - K-547: Tools > Freeze and hibernate acts on the channels selected in the rack, and the command palette
# finds its rows (it lists the menu bar's items; before, they were in right-click menus only).
#   MR-1  the palette lists each of the three rows once, enabled, under Tools > Freeze and hibernate;
#   MR-2  Freeze: with rows 0, 1 and 2 selected, exactly those freeze, and the row then reads Unfreeze;
#   MR-3  Hibernate: exactly those hibernate;
#   MR-4  Render: one more channel for each of them, none for the others;
#   MR-5  a song without channels (nothing selected): the three rows are greyed.
#   python3 k547_menurows_app.py <gridline-app> <song.gridline.json> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

app, fixture, out = sys.argv[1:4]
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)
fails = 0
ROWS = ("Freeze selected channels", "Hibernate selected channels", "Render selected channels to audio clips")
HOME = "Tools > Freeze and hibernate"


def check(ok, what):
    global fails
    print(("ok - " if ok else "not ok - ") + what, flush=True)
    fails += 0 if ok else 1


def run(tag, lines, frames, empty=False):
    d = os.path.join(out, tag)
    os.makedirs(d)
    song = os.path.join(d, "song.gridline.json")
    with open(fixture, encoding="utf-8") as f:
        s = json.load(f)
    if empty:
        s["channels"] = []
    with open(song, "w", encoding="utf-8") as f:
        json.dump(s, f)
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, GRIDLINE_CONFIG_HOME=d, HOME=d, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1")
    r = subprocess.run([app, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x900", "--frames", str(frames),
                        "--dev-input", os.path.join(d, "in.txt")], env=env, capture_output=True, text=True, errors="replace", timeout=200)
    with open(os.path.join(d, "out.log"), "w") as f:
        f.write(r.stdout + "\n" + r.stderr)
    # each palette dump: label -> [(id, enabled)] of this menu's rows
    dumps, cur = [], None
    for line in r.stdout.splitlines():
        if line.startswith("PALETTE BEGIN"):
            cur = {}
        elif line.startswith("PALETTE END") and cur is not None:
            dumps.append(cur)
            cur = None
        elif cur is not None and line.startswith("ROW\t"):
            c = line.split("\t")
            if len(c) > 7 and c[7] == HOME:
                cur.setdefault(c[6], []).append((c[2], c[4] == "1"))
    # the last "freeze state": the channels' rows
    units = re.findall(r"^  ([cm]) (.*?) frozen (\d) stale \d live \d hibernate (\d)", r.stdout.split("freeze state")[-1] if "freeze state" in r.stdout else r.stdout, re.M)
    chans = [(n, f == "1", h == "1") for k, n, f, h in units if k == "c"]
    return dumps, chans


pick = "8 freeze select 0 1 2"
dumps, chans = run("list", [pick, "12 palette dump", "20 freeze state"], 30)
rows = dumps[0] if dumps else {}
names = [n for n, _, _ in chans]
for r in ROWS:
    check(len(rows.get(r, [])) == 1 and rows[r][0][1], "MR-1 the palette lists '%s' once, enabled: %s" % (r, rows.get(r)))
if not all(rows.get(r) for r in ROWS) or len(names) < 5:
    print("1..%d" % (fails + 1))
    sys.exit(1)
ids = {r: rows[r][0][0] for r in ROWS}
want = names[:3]

dumps, chans = run("freeze", [pick, "12 palette run " + ids[ROWS[0]], "240 freeze wait", "290 palette open", "300 palette dump", "310 freeze state"], 320)
got = [n for n, f, _ in chans if f]
check(got == want and "Unfreeze selected channels" in dumps[-1] and ROWS[0] not in dumps[-1],
      "MR-2 Freeze freezes the three selected channels and no other: %s, then the row reads Unfreeze" % got)
dumps, chans = run("hibernate", [pick, "12 palette run " + ids[ROWS[1]], "60 freeze state"], 70)
got = [n for n, _, h in chans if h]
check(got == want, "MR-3 Hibernate: the three selected channels and no other: %s" % got)
dumps, chans = run("render", [pick, "12 palette run " + ids[ROWS[2]], "240 freeze state"], 250)
new = [n for n, _, _ in chans if n not in names]
check(len(new) == 3 and all(sum(n.startswith(w) for n in new) == 1 for w in want), "MR-4 Render: one clip channel for each selected channel: %s" % new)
dumps, chans = run("none", ["12 palette dump", "20 freeze state"], 30, empty=True)
rows = dumps[0] if dumps else {}
check(not chans and all(len(rows.get(r, [])) == 1 and not rows[r][0][1] for r in ROWS), "MR-5 no channels: the three rows are greyed: %s" % {r: rows.get(r) for r in ROWS})
sys.exit(1 if fails else 0)
