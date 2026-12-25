#!/usr/bin/env python3
# Gridline - K-471 P0 (0.8.0), benchmark B6: two runs side by side. Every number both JSON files hold
# (for a {median, min, max} summary, its median) is printed with its change, and judged:
#   time (keys ending in _ms or _s):  worse when more than 10 % AND more than 0.5 ms higher (20 ms for
#                                      start-up and project open steps: keys under "startup" or "open")
#   bytes and MB (keys with bytes or _mb): worse when more than 10 % higher
#   counts (builds, misses, near_misses): worse when higher at all
# Higher is worse for all of these. Exit code: 1 when something got worse and --gate is given (or
# GRIDLINE_PERF_GATE=1 is set); otherwise 0 (report only: timing on a shared machine is noisy).
#
#   compare.py <base.json> <new.json> [--gate] [--only <substring>] [--all]
import argparse
import json
import os
import sys

COUNTS = ("builds", "misses", "near_misses", "engine_misses")


def flatten(node, prefix="", out=None):
    if out is None:
        out = {}
    if isinstance(node, dict):
        if "median" in node and isinstance(node["median"], (int, float)):
            out[prefix] = float(node["median"])
            return out
        for k, v in node.items():
            if k in ("reports", "histogram", "snapshots_raw", "machine"):
                continue
            flatten(v, prefix + "/" + str(k) if prefix else str(k), out)
    elif isinstance(node, list):
        for i, v in enumerate(node):
            key = None
            if isinstance(v, dict):  # rows keyed by what they are, not by position
                parts = [str(v[k]) for k in ("project", "layout", "theme", "scale", "scenario", "rate", "buffer", "threads_arg", "label", "name")
                         if k in v]
                key = ",".join(parts) if parts else None
            flatten(v, prefix + "/" + (key or str(i)), out)
    elif isinstance(node, bool):
        pass
    elif isinstance(node, (int, float)):
        out[prefix] = float(node)
    return out


def kind(key):
    leaf = key.rsplit("/", 1)[-1]
    if leaf in COUNTS or leaf.endswith("_builds"):
        return "count"
    if "bytes" in leaf or leaf.endswith("_mb") or leaf.startswith("mem_mb"):
        return "memory"
    if leaf.endswith("_ms") or leaf.endswith("_s") or leaf in ("p50", "p99", "p999", "max", "mean") or "_ms_" in leaf:
        return "time"
    if key.startswith("steps/") or "/steps/" in key:  # start-up steps are named by what they wait for: all times
        return "time"
    return None


def judge(key, base, new):
    k = kind(key)
    if k is None:
        return None
    d = new - base
    if k == "count":
        return d > 0
    if k == "memory":
        return base > 0 and d > 0.10 * base
    # start-up and project open (a start-up report's steps, an open report's per-project summary) are long steps
    slack = 20.0 if ("startup" in key or "open" in key or "steps/" in key or "/summary/" in key) else 0.5
    if key.rsplit("/", 1)[-1] in ("p50", "p99", "p999", "max", "mean"):
        slack = 0.02  # shares of the buffer period
    return base > 0 and d > 0.10 * base and d > slack


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("base")
    ap.add_argument("new")
    ap.add_argument("--gate", action="store_true")
    ap.add_argument("--only", default="")
    ap.add_argument("--all", action="store_true", help="print unchanged numbers too")
    a = ap.parse_args()
    with open(a.base) as f:
        base = flatten(json.load(f))
    with open(a.new) as f:
        new = flatten(json.load(f))
    worse, better, shown = [], [], 0
    for key in sorted(set(base) & set(new)):
        if a.only and a.only not in key:
            continue
        b, n = base[key], new[key]
        verdict = judge(key, b, n)
        if verdict is None and not a.all:
            continue
        pct = (100.0 * (n - b) / b) if b else 0.0
        mark = "WORSE" if verdict else ""
        if verdict:
            worse.append(key)
        elif kind(key) and n < b and judge(key, n, b):
            mark = "better"
            better.append(key)
        if mark or a.all:
            print("%-90s %12.3f -> %12.3f  %+7.1f%%  %s" % (key[-90:], b, n, pct, mark))
            shown += 1
    only_base = sorted(set(base) - set(new))
    only_new = sorted(set(new) - set(base))
    print("compared %d numbers: %d worse, %d better, %d only in the base, %d only in the new run" % (
        len(set(base) & set(new)), len(worse), len(better), len(only_base), len(only_new)))
    gate = a.gate or os.environ.get("GRIDLINE_PERF_GATE", "") not in ("", "0")
    return 1 if (gate and worse) else 0


if __name__ == "__main__":
    sys.exit(main())
