#!/usr/bin/env python3
"""Gridline: K-475, the plugin editors' other pages, in the app (hidden, isolated configs, a fixed 16 ms frame).

--a11y-editor-pages opens each built-in editor alone and presses every button, option, tab and list row its accessibility
tree shows, then what those presses show, and counts each distinct control with no name once (src/app/A11yEditors.h).
Each editor's count must equal its row in the baseline (it can only shrink: more fails, fewer fails until the row is
lowered; an editor with no row fails, so a new one starts with its count; a row whose editor is gone fails). Every
control must be reached and pressed (one scrolled out of its list is scrolled into view first), so the walk cannot quietly
stop reaching pages. An editor that
crashes the app fails the test, and so does a press that would open an address or a folder or fetch something.

  python3 -I k475_editor_pages_app.py <gridline-app> <song.gridline.json> <baseline.tsv> <out dir> [type,type]
Several copies of the app run at once, one share of the editors each (GRIDLINE_TEST_JOBS, default the processor count, at
most 4). The counts of the run: <out dir>/counts.tsv, in the baseline's form.
"""
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, SONG, BASE, OUT = sys.argv[1:5]
ONLY = sys.argv[5].split(",") if len(sys.argv) > 5 else None


def rows(path):
    with open(path, encoding="utf-8") as f:
        return [line.rstrip("\n").split("\t") for line in f if line.strip() and not line.startswith("#")]


def real_places():
    """What is in Gridline's own folders in the real home (path, size, time), to see that no press wrote there. Those folders
    alone: the rest of the home is the user's and is not looked at. Left out: ~/.cache/gridline and the shared temporary
    folder, which other tests running at the same time write (this one's own are inside its folder)."""
    home, seen = os.path.expanduser("~"), {}
    for place in (".config/gridline", ".local/share/gridline", ".local/state/gridline"):
        for root, _, files in os.walk(os.path.join(home, place)):
            for name in files:
                path = os.path.join(root, name)
                try:
                    st = os.stat(path)
                except OSError:
                    continue
                seen[path] = (st.st_size, st.st_mtime_ns)
    return seen


def walk(job):
    k, types = job
    d = os.path.join(OUT, "part%d" % k)
    os.makedirs(os.path.join(d, "gridline"))
    shutil.copy(SONG, os.path.join(d, "song.gridline.json"))
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
               GRIDLINE_HIGH_CONTRAST="0", GRIDLINE_CONFIG_HOME=d, HOME=d, GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"),
               GRIDLINE_A11Y_EDITORS_ONLY=",".join(types))
    # nothing a press does may leave this folder: whatever would open an address or a folder, or fetch one, is a stand-in
    # that notes the call, and a call fails the test
    tools = os.path.join(d, "bin")
    os.makedirs(tools)
    for tool in ("xdg-open", "open", "gio", "gdbus", "dbus-send", "kde-open", "kde-open5", "kioclient", "kioclient5", "curl", "wget"):
        with open(os.path.join(tools, tool), "w", encoding="utf-8") as f:
            f.write('#!/bin/sh\nprintf "%s %s\\n" "${0##*/}" "$*" >> "' + os.path.join(d, "left") + '"\nexit 1\n')
        os.chmod(os.path.join(tools, tool), 0o755)
    os.makedirs(os.path.join(d, "tmp"))
    env["PATH"] = tools + os.pathsep + env.get("PATH", "")
    env.update({k: os.path.join(d, v) for k, v in (("TMPDIR", "tmp"), ("XDG_CONFIG_HOME", ".config"), ("XDG_DATA_HOME", ".local/share"), ("XDG_CACHE_HOME", ".cache"), ("XDG_STATE_HOME", ".state"))})
    out = os.path.join(d, "pages.tsv")
    with open(os.path.join(d, "log"), "wb") as log:
        try:
            rc = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--no-update-check", "--no-draw", "--fixed-dt", "16",
                                 "--size", "1440x2000", "--frames", "100000000", "--a11y-editor-pages", out], env=env, stdout=log, stderr=log, timeout=3300).returncode
        except subprocess.TimeoutExpired:
            rc = "timeout"
    return rc, types, rows(out) if os.path.exists(out) else []


def main():
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT)
    base = {r[0]: int(r[1]) for r in rows(BASE)}
    types = ONLY or sorted(base)
    jobs = max(1, min(4, int(os.environ.get("GRIDLINE_TEST_JOBS", os.cpu_count() or 1)), len(types)))
    shares = [types[k::jobs] for k in range(jobs)]
    fails, seen = [], {}
    places = real_places()
    # every editor has a row in the opening pages' list (k475_editors_app sees to that), so the two must name the same ones
    known = {r[0] for r in rows(os.path.join(os.path.dirname(BASE), "k475_unnamed_editors.tsv"))}
    if not ONLY:
        fails += ["%s: no row in %s: add it with its count" % (t, os.path.basename(BASE)) for t in sorted(known - set(base))]
        fails += ["%s: no such editor any more: remove its row" % t for t in sorted(set(base) - known)]
    with ThreadPoolExecutor(jobs) as ex:
        for rc, asked, got in ex.map(walk, enumerate(shares)):
            for r in got:
                seen[r[0]] = r
            if rc != 0:
                missing = [t for t in asked if t not in {r[0] for r in got}]
                fails.append("the app ended with %s; not finished: %s" % (rc, ", ".join(missing[:3]) or "none"))
    with open(os.path.join(OUT, "counts.tsv"), "w", encoding="utf-8") as f:
        for t in sorted(seen):
            f.write("%s\t%s\n" % (t, seen[t][2]))
    now = real_places()
    wrote = sorted(p for p in set(places) | set(now) if places.get(p) != now.get(p))
    if wrote:
        fails.append("a file changed in the real home (or another Gridline ran meanwhile): " + ", ".join(wrote[:5]))
    for k in range(jobs):
        left = os.path.join(OUT, "part%d" % k, "left")
        if os.path.exists(left):
            with open(left, encoding="utf-8", errors="replace") as f:
                fails.append("a press left the test: " + "; ".join(sorted(set(f.read().splitlines()))[:5]))
    for t in types:
        if t not in seen:
            if not any("not finished" in x for x in fails):
                fails.append("%s: in the baseline, but no such editor any more: remove its row" % t)
            continue
        _, controls, unnamed, _, missed = seen[t][:5]
        want = base[t]
        if int(unnamed) > want:
            fails.append("%s: %s unnamed controls of %s, the baseline allows %d: %s" % (t, unnamed, controls, want, seen[t][6][:600]))
        elif int(unnamed) < want:
            fails.append("%s: %s unnamed controls, under the baseline's %d: lower its row" % (t, unnamed, want))
        if int(seen[t][5]):
            fails.append("%s: %s controls were never pressed: the walk ends before the editor does (kMaxPresses in app/A11yEditors.cpp)" % (t, seen[t][5]))
        if len(seen[t]) > 8 and seen[t][8]:
            fails.append("%s: a control is covered or outside the window: %s" % (t, seen[t][8][:600]))
        if int(missed):
            fails.append("%s: %s presses missed their control: %s" % (t, missed, seen[t][7]))
    print("editors %d, controls %d, unnamed %d, pressed %d, missed %d" % (len(seen), *(sum(int(r[c]) for r in seen.values()) for c in (1, 2, 3, 4))))
    for x in fails:
        print("not ok - " + x)
    if fails:
        sys.exit(1)
    print("ok - every editor's unnamed controls on all its pages equal its row")


if __name__ == "__main__":
    main()
