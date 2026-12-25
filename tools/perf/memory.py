#!/usr/bin/env python3
# Gridline - K-471 P0 (0.8.0), benchmark B5: memory. One hidden run with --mem-report: after the start,
# after opening the project, after 100 model edits (tempo changes), then N cycles of closing it (an empty project
# opened over it) and opening it again. Reports each snapshot (memory in use, heap, decoded samples, undo
# history) and the growth from the first close to the last (a leak shows up there).
#
#   memory.py <gridline-app> <out-folder> --project PATH --demo <demo.json> [--cycles N]
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # run with -I: the folder is not on the path
import perfcommon as pc  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("app")
    ap.add_argument("out")
    ap.add_argument("--project", required=True)
    ap.add_argument("--demo", required=True, help="the demo song (an empty project is made from it)")
    ap.add_argument("--cycles", type=int, default=20 if pc.full_mode() else 3)
    a = ap.parse_args()
    folder = pc.fresh(a.out)
    empty = os.path.join(folder, "empty.gridline.json")
    pc.cpurun.make_empty(a.demo, empty)
    lines = [(10, "mem start"), (11, 'open "%s"' % a.project), (14, "mem open")]
    # 100 whole-song edits, one a frame, each its own undo step (the tempo, as the tempo display sets it;
    # a seeded stress run would quit the app at its end)
    for k in range(100):
        lines.append((15 + k, "tempo %.2f" % (121.0 + 0.37 * (k % 40))))
    lines.append((117, "mem edits"))
    f = 119
    for c in range(a.cycles):
        lines += [(f, 'open "%s"' % empty), (f + 3, "mem close_%d" % c), (f + 4, 'open "%s"' % a.project), (f + 7, "mem open_%d" % c)]
        f += 9
    lines.append((f + 2, "quit discard"))
    script = pc.write_dev_input(os.path.join(folder, "memory.txt"), lines)
    rep = os.path.join(folder, "mem.json")
    load = pc.load_avg()
    rc, log = pc.run_app(a.app, folder, ["--size", "1440x900", "--mem-report", rep, "--dev-input", script, "--frames", str(f + 10)],
                         timeout=3600)
    if not os.path.exists(rep):
        raise RuntimeError("no memory report (rc %d):\n%s" % (rc, log[-3000:]))
    with open(rep) as fh:
        data = json.load(fh)
    snaps = {s["label"]: s for s in data["snapshots"]}
    closes = [snaps.get("close_%d" % c) for c in range(a.cycles)]
    closes = [s for s in closes if s]
    res = {"machine": pc.machine(), "project": os.path.basename(a.project), "cycles": a.cycles, "load_avg": load, "rc": rc,
           "snapshots": data["snapshots"], "opens": data.get("opens", [])}
    if len(closes) >= 2:
        # The old project is freed off the interface thread, so a close snapshot (3 frames after the empty
        # project opened) may still hold it; a leak is what the largest heap at a close gains from the
        # first third of the cycles to the last.
        third = max(1, len(closes) // 3)
        res["growth_first_to_last_close_mb"] = round(max(s["mem_mb"] for s in closes[-third:]) - max(s["mem_mb"] for s in closes[:third]), 1)
        res["heap_growth_first_to_last_close_mb"] = round(max(s["heap_mb"] for s in closes[-third:]) - max(s["heap_mb"] for s in closes[:third]), 1)
        res["closes_still_holding_mb"] = sum(1 for s in closes if s["heap_mb"] > 0.5 * max(c["heap_mb"] for c in closes) and
                                             s["heap_mb"] > 2 * min(c["heap_mb"] for c in closes))
    for s in data["snapshots"]:
        print("%-14s mem %7.1f MB  heap %7.1f  samples %6.1f  undo %6.2f MB in %d steps" % (s["label"], s["mem_mb"], s["heap_mb"], s["samples_mb"],
                                                                                          s["undo_mb"], s["undo_steps"]))
    if "growth_first_to_last_close_mb" in res:
        print("growth from the first close to the last (largest of each third): %.1f MB (heap %.1f MB) over %d cycles; %d closes still held the old project" % (
            res["growth_first_to_last_close_mb"], res["heap_growth_first_to_last_close_mb"], len(closes), res["closes_still_holding_mb"]))
    pc.save_json(os.path.join(folder, "memory.json"), res)
    return 0


if __name__ == "__main__":
    sys.exit(main())
