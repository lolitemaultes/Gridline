#!/usr/bin/env python3
# Gridline - K-471 P0 (0.8.0), benchmark B1: start time. The app is started hidden N times with
# --startup-report; each start-up step is stamped from the moment the process started (splash steps,
# SDL, window and OpenGL, fonts) up to the first interactive frame. Prints and writes a JSON with the
# medians and spread of every step and of the whole start.
#
#   startup.py <gridline-app> <out-folder> [--runs N] [--case warm|fresh]
#     warm:  the config folder exists from an earlier start (the usual start), no project given
#     fresh: a new config folder every time (the first start ever: it opens the demo song)
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # run with -I: the folder is not on the path
import perfcommon as pc  # noqa: E402


def phases(report):
    """Step durations: from each mark to the next (ms), plus the total to the first frame."""
    marks = report.get("marks", [])
    out = {}
    for a, b in zip(marks, marks[1:]):
        out[a["name"]] = b["t_ms"] - a["t_ms"]
    first = [m for m in marks if m["name"] == "first_frame"]
    if first:
        out["total_to_first_frame"] = first[0]["t_ms"]
        out["cpu_at_first_frame"] = first[0]["cpu_ms"]
        out["mem_mb_at_first_frame"] = first[0]["mem_mb"]
    if marks:
        out["before_main"] = marks[0]["t_ms"]
    return out


def run(app, out, runs, case):
    pc.fresh(out)
    cfg = os.path.join(out, "cfg_warm")
    if case == "warm":  # one start to make the config folder (not measured)
        pc.fresh(cfg)
        pc.run_app(app, cfg, ["--frames", "3"], timeout=300)
    results, loads = [], []
    for i in range(runs):
        folder = cfg if case == "warm" else pc.fresh(os.path.join(out, "cfg_fresh_%d" % i))
        rep = os.path.join(out, "startup_%d.json" % i)
        loads.append(pc.load_avg())
        rc, log = pc.run_app(app, folder, ["--frames", "3", "--startup-report", rep], timeout=300)
        if rc != 0 or not os.path.exists(rep):
            raise RuntimeError("start %d failed (%d):\n%s" % (i, rc, log[-3000:]))
        with open(rep) as f:
            results.append(json.load(f))
    names = []
    for r in results:
        for k in phases(r):
            if k not in names:
                names.append(k)
    summary = {k: pc.spread([phases(r).get(k) for r in results]) for k in names}
    return {"case": case, "runs": runs, "load_avg": loads, "steps": summary,
            "cjk_font_bytes": results[0].get("notes", {}).get("cjk_font_bytes") if results else None,
            "machine": pc.machine(), "reports": results}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("app")
    ap.add_argument("out")
    ap.add_argument("--runs", type=int, default=7 if pc.full_mode() else 3)
    ap.add_argument("--case", default="warm", choices=["warm", "fresh"])
    a = ap.parse_args()
    res = run(a.app, a.out, a.runs, a.case)
    pc.save_json(os.path.join(a.out, "startup.json"), res)
    for k, s in res["steps"].items():
        print("%-36s median %9.1f  min %9.1f  max %9.1f  range %5s%%" % (k, s.get("median", 0), s.get("min", 0), s.get("max", 0),
                                                                     s.get("range_pct", "-")))
    print("load average during the runs: %s" % ", ".join("%.1f" % x for x in res["load_avg"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
