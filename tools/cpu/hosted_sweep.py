#!/usr/bin/env python3
# Gridline - K-546: what hosted third-party plugins cost in the app (the editor path, the UI frame, the
# sandbox's per-frame calls), measured with the K-546 heavy CLAP test plugin (GridlineHeavy.clap, a build
# with tests) in the real app: hidden and quiet (tools/cpu/cpurun.py's scratch setup), an empty project,
# N heavy effects on mixer inserts, picked with the dev commands, then `--cpu-report` in the window
# states given. Each case is one run of the app:
#   editor   closed | open (the first instance's own interface open: a 60 fps timer, GRIDLINE_HEAVY_GUI_US
#            each tick while shown)
#   playing  0 | 1 (the song plays: nothing sounds, the effects run)
#   where    inside | sandbox (each instance in its own process)
#   n        instances
# Reported per case and window state: the process's CPU (% of one core; "own": Gridline's threads only),
# gl-main, frames per second, and what the plugin saw (heavyprobe: timer ticks, redraws, parameter reads).
#
#   python3 tools/cpu/hosted_sweep.py --app <gridline-app> --heavy <GridlineHeavy.clap> --out <folder>
#       [--seconds 5] [--settle 4] [--states visible,minimised,hidden] [--n 1,8] [--only <case,...>]
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cpurun  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
DEMO = os.path.normpath(os.path.join(HERE, "..", "..", "assets", "demo", "Gridline.gridline.json"))
FX = "clap:org.gridline.heavy.fx"


def child_cpu_sampler(pid, stop, acc):
    """Adds up the CPU of the app's child processes (sandboxed plugins) while the run lasts: their
    totals at the last sample before each ends (ns, /proc/<pid>/task/*/schedstat)."""
    seen = {}
    while not stop.is_set():
        try:
            for d in os.listdir("/proc"):
                if not d.isdigit():
                    continue
                try:
                    with open("/proc/%s/stat" % d) as f:
                        st = f.read()
                    ppid = int(st[st.rfind(")") + 2:].split()[1])
                    if ppid != pid:
                        continue
                    tot = 0
                    for t in os.listdir("/proc/%s/task" % d):
                        with open("/proc/%s/task/%s/schedstat" % (d, t)) as f:
                            tot += int(f.read().split()[0])
                    seen[d] = tot
                except (OSError, ValueError, IndexError):
                    pass
        except OSError:
            pass
        acc["children_ns"] = sum(seen.values())
        acc.setdefault("trace", []).append((time.time(), acc["children_ns"]))
        time.sleep(0.25)


def run_case(app, heavy, project, case, folder, seconds, settle, states, env_extra, visible=False, extra_args=()):
    if os.path.isdir(folder):
        shutil.rmtree(folder)
    env = cpurun.scratch_env(folder)
    env.update(env_extra)
    env["GRIDLINE_HEAVY_REPORT"] = "1"
    if case["where"] == "sandbox":
        p = os.path.join(folder, "cfg", "gridline", "plugin-manager.json")
        with open(p) as f:
            prefs = json.load(f)
        prefs["sandbox"] = [FX]
        with open(p, "w") as f:
            json.dump(prefs, f)
    lines = ["4 plugwin scan clap %s" % heavy]
    fr = 8
    for k in range(case["n"]):
        lines.append("%d plugwin pick %d 0 %s" % (fr, 1 + k, FX))
        fr += 2
    lines.append("%d closeplugins" % fr)
    fr += 4
    if case["editor"] == "open":
        lines.append("%d plugwin fx 1 0" % fr)
        fr += 4
    if case["playing"]:
        lines.append("%d playmode song" % fr)
        lines.append("%d startsong" % (fr + 2))
        fr += 4
    lines.append("%d #" % (fr + 2))
    script = os.path.join(folder, "input.txt")
    with open(script, "w") as f:
        f.write("\n".join(lines) + "\n")
    out = os.path.join(folder, "report.json")
    cmd = [app, project] + ([] if visible else ["--hidden"]) + ["--no-ui-sounds", "--no-update-check", "--size", "1440x900", "--layout", "studio",
           "--dev-input", script, "--cpu-report", str(seconds), "--cpu-settle", str(settle), "--cpu-states", ",".join(states),
           "--cpu-report-out", out] + list(extra_args)
    proc = subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    stop, acc = threading.Event(), {}
    th = threading.Thread(target=child_cpu_sampler, args=(proc.pid, stop, acc))
    th.start()
    try:
        log, _ = proc.communicate(timeout=180 + 3 * len(states) * (seconds + settle))
        rc = proc.returncode
    except subprocess.TimeoutExpired:
        proc.kill()
        log, rc = proc.communicate()[0], -9
    stop.set()
    th.join()
    log = log.decode("utf-8", "replace")
    with open(os.path.join(folder, "run.log"), "w") as f:
        f.write(log)
    if rc != 0 or not os.path.exists(out):
        return {"error": "exit %d" % rc, "log": log[-2000:]}
    with open(out) as f:
        rep = json.load(f)
    runs = rep["runs"] if "runs" in rep else [rep]
    res = {"states": {}}
    for run in runs:
        st = run.get("state", run.get("window_state", "?"))
        thr = run.get("threads_by_name", [])
        res["states"][st] = {
            "cpu": run.get("process", {}).get("cpu_percent_of_one_core", 0),
            # Gridline's own threads (gl-*): the process total also has the system's (a software GL
            # renderer's threads under xvfb), which say little about plugin hosting.
            "own": (run.get("cpu_split") or {}).get("own_percent", run.get("process", {}).get("cpu_percent_of_one_core", 0)),
            "main": sum(t.get("cpu_percent", 0) for t in thr if t.get("name") == "gl-main"),
            "audio": sum(t.get("cpu_percent", 0) for t in thr if t.get("name") in ("gl-audio", "gl-worker")),
            "fps": run.get("frames_per_s", 0),
            "plugin_ticks": (run.get("main_loop") or {}).get("plugin_ticks_per_s", 0),
            "top": [(t.get("name"), round(t.get("cpu_percent", 0), 2)) for t in thr[:5]],
        }
    m = re.search(r"heavyprobe (.*)", log)
    if m:
        v = m.group(1).split()
        res["probe"] = {v[i]: float(v[i + 1]) for i in range(0, len(v) - 1, 2)}
    # Plugin processes: their CPU over the whole run (all states), as % of one core.
    tr = acc.get("trace", [])
    if len(tr) > 2 and tr[-1][1] > 0:
        res["children_pct_whole_run"] = 100.0 * tr[-1][1] / 1e9 / (tr[-1][0] - tr[0][0])
    return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--app", required=True)
    ap.add_argument("--heavy", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--seconds", type=float, default=5)
    ap.add_argument("--settle", type=float, default=4)
    ap.add_argument("--states", default="visible,minimised,hidden")
    ap.add_argument("--n", default="1,8")
    ap.add_argument("--only", default="")
    ap.add_argument("--gui-us", default="3000")
    ap.add_argument("--visible", action="store_true", help="a visible main window (no --hidden; needs a display, e.g. xvfb)")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    project = cpurun.make_empty(DEMO, os.path.join(a.out, "empty.gridline.json"))
    cases = []
    for n in [int(x) for x in a.n.split(",")]:
        for where in ("inside", "sandbox"):
            for playing in (0, 1):
                for editor in ("closed", "open"):
                    cases.append({"n": n, "where": where, "playing": playing, "editor": editor})
    name = lambda c: "n%d-%s-%s-%s" % (c["n"], c["where"], "play" if c["playing"] else "stop", c["editor"])
    only = set(x for x in a.only.split(",") if x)
    res_path = os.path.join(a.out, "hosted-app.json")
    results = {}
    if os.path.exists(res_path):
        with open(res_path) as f:
            results = json.load(f)
    env_extra = {"GRIDLINE_HEAVY_GUI_US": a.gui_us, "GRIDLINE_HEAVY_PARAMS": "256"}
    for c in cases:
        k = name(c)
        if only and k not in only:
            continue
        if k in results and "error" not in results[k]:
            continue
        r = run_case(a.app, a.heavy, project, c, os.path.join(a.out, "scratch", k), a.seconds, a.settle, a.states.split(","), env_extra, a.visible)
        results[k] = r
        print(k, json.dumps({s: {kk: (round(vv, 2) if isinstance(vv, float) else vv) for kk, vv in d.items() if kk != "top"}
                             for s, d in r.get("states", {}).items()}), r.get("probe", ""), r.get("error", ""),
              "children %.2f%%" % r.get("children_pct_whole_run", 0), flush=True)
        with open(res_path, "w") as f:
            json.dump(results, f, indent=1, sort_keys=True)


if __name__ == "__main__":
    main()
