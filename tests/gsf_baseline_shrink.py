#!/usr/bin/env python3
"""Gridline - GSF G5 (K-530): baselines and allowlists only shrink.

Compares each checked baseline / allowlist file with its version at the merge-base of the integration branch, and
fails on a loosening:
  - a count that rose (count files: the last column is a count per key);
  - a new key: a new type, file or pair (count files and row files alike);
  - a row whose key stayed but whose coordinates changed (row files: the numeric columns) is a MOVE: allowed only when
    a commit since the merge-base carries a "Baseline-Refresh:" trailer naming the file and the row's key;
  - a rise or a new key is allowed only with an "Approved-Loosening:" trailer naming the file and the key (a loosening
    the user approved; the trailer says so).
A key is named in a trailer as its columns joined by single spaces, e.g.
  Baseline-Refresh: tests/k544_edges_baseline.tsv gl.splitter 120,44 60x22; gl.pads 30,200 40x22
Lines that start with '#' and blank lines are ignored. Lowered counts and removed rows always pass.

  python3 gsf_baseline_shrink.py <repo root (the gridline dir)> [--base <rev>]   # skips (passes) with no git history
  python3 gsf_baseline_shrink.py --self-test
"""
import os
import re
import subprocess
import sys

INTEGRATION = "origin/claude/vigilant-heisenberg-84mpyx"
NUM = re.compile(r"^-?\d+(\.\d+)?$")

# file (relative to the gridline dir) -> kind. "count": key columns + a trailing count. "rows": every row is an entry;
# its key is its non-numeric columns, its coordinates its numeric ones. Files that do not exist are skipped.
FILES = {
    "tests/overlap_allowlist.tsv": "rows",
    "tests/alignment_allowlist.tsv": "rows",
    "tests/alignment_baseline.tsv": "count",
    "tests/k542_led_baseline.tsv": "count",
    # K-536 look lint: type, guideline rule, count
    "tests/k536_look_baseline.tsv": "count",
    # K-544 edges: type <TAB> box <TAB> box below, boxes "x,y wxh"; the key is the type and the first box
    "tests/k544_edges_baseline.tsv": "edges",
    # K-544 crowd: a header row "type crowd centre grid", then per type three counts, each only falling
    "tests/k544_crowd_baseline.tsv": "counts",
    # the layout audit's live-engine masks: type, box, reason; the key is the type and the box (a moved box is a move)
    "tests/audit_live_states.tsv": "edges",
}


def entries(text):
    out = []
    for line in (text or "").splitlines():
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        out.append(line.rstrip("\n").split("\t"))
    return out


BOX = re.compile(r"^(-?\d+(?:\.\d+)?),(-?\d+(?:\.\d+)?) (\d+(?:\.\d+)?)x(\d+(?:\.\d+)?)$")


def boxes_close(a, b, px=2.0):
    """Two edge rows (lists of box strings) whose boxes are each within `px` of the other's: the same pair, moved."""
    if len(a) != len(b):
        return False
    for x, y in zip(a, b):
        mx, my = BOX.match(x), BOX.match(y)
        if not mx or not my:
            if x != y:
                return False
            continue
        if any(abs(float(u) - float(v)) > px for u, v in zip(mx.groups(), my.groups())):
            return False
    return True


def parse(text, kind):
    """{key: value}: count files -> int count; counts files -> tuple of ints per column; edges -> list of the other
    boxes; row files -> list of tuples of numeric columns (a key may repeat)."""
    d = {}
    rows = entries(text)
    if kind == "counts" and rows and not any(NUM.match(c) for c in rows[0][1:]):
        rows = rows[1:]  # the header row
    for cols in rows:
        if kind == "counts":
            d[cols[0]] = tuple(int(float(c)) if NUM.match(c) else 0 for c in cols[1:])
            continue
        if kind == "edges":
            key = " ".join(cols[:2])
            d.setdefault(key, []).append(tuple(cols[2:]))
            continue
        if kind == "count":
            # the count is the last number; a note may stand after it (key <TAB> count <TAB> why), it is no part of the key
            at = next((i for i in range(len(cols) - 1, 0, -1) if NUM.match(cols[i])), len(cols) - 1)
            n = int(float(cols[at])) if NUM.match(cols[at]) else 0
            key = " ".join(c for c in cols[:at] if c != "")
            d[key] = d.get(key, 0) + n
        else:
            key = " ".join(c for c in cols if c != "" and not NUM.match(c))
            coords = tuple(c for c in cols if NUM.match(c))
            d.setdefault(key, []).append(coords)
    return d


def named(trailers, word, path, key):
    for t in trailers:
        if not t.startswith(word + ":"):
            continue
        body = t[len(word) + 1:]
        if path not in body:
            continue
        rest = body.split(path, 1)[1]
        for part in rest.split(";"):
            part = part.strip()
            if part == key or part.startswith(key + " ("):  # a note may follow in brackets: "(user 12-18)"
                return True
    return False


def compare(path, kind, base_text, cur_text, trailers):
    """Problems (strings) for one file."""
    probs = []
    b, c = parse(base_text, kind), parse(cur_text, kind)
    if kind == "edges":
        gone = [k for k in b if k not in c]
        for key, val in c.items():
            if key in b:
                if len(val) > len(b[key]) and not named(trailers, "Approved-Loosening", path, key):
                    probs.append(f"{path}: '{key}' has {len(val)} rows, was {len(b[key])} (needs an Approved-Loosening trailer)")
                elif sorted(val) != sorted(b[key][: len(val)]) and not set(val) <= set(b[key]) and not named(trailers, "Baseline-Refresh", path, key):
                    probs.append(f"{path}: '{key}' moved {sorted(b[key])} -> {sorted(val)} (needs a Baseline-Refresh trailer naming it)")
                continue
            # a key not in the base: the pair moved (same type, every box within 2 px of a removed row's) or a new pair
            typ, first = key.split(" ", 1)[0], key.split(" ", 1)[1] if " " in key else ""
            was = next((g for g in gone if g.split(" ", 1)[0] == typ and any(
                boxes_close([g.split(" ", 1)[1], *ob], [first, *nb]) for ob in b[g] for nb in val)), None)
            if was is not None:
                gone.remove(was)
                if not (named(trailers, "Baseline-Refresh", path, key) or named(trailers, "Baseline-Refresh", path, was)):
                    probs.append(f"{path}: '{was}' moved to '{key}' (needs a Baseline-Refresh trailer naming it)")
            elif not named(trailers, "Approved-Loosening", path, key):
                probs.append(f"{path}: new pair '{key}' (needs an Approved-Loosening trailer naming it)")
        return probs
    if kind == "counts":
        for key, val in c.items():
            if key not in b:
                if not named(trailers, "Approved-Loosening", path, key):
                    probs.append(f"{path}: new type '{key}' (needs an Approved-Loosening trailer naming it)")
                continue
            old = b[key]
            for i, n in enumerate(val):
                o = old[i] if i < len(old) else 0
                if n > o and not named(trailers, "Approved-Loosening", path, key):
                    probs.append(f"{path}: '{key}' count {i + 1} rose {o} -> {n} (needs an Approved-Loosening trailer naming it)")
        return probs
    for key, val in c.items():
        if key not in b:
            if not named(trailers, "Approved-Loosening", path, key):
                probs.append(f"{path}: new entry '{key}' (needs an Approved-Loosening trailer naming it)")
            continue
        if kind == "count":
            if val > b[key] and not named(trailers, "Approved-Loosening", path, key):
                probs.append(f"{path}: '{key}' rose {b[key]} -> {val} (needs an Approved-Loosening trailer naming it)")
        else:
            old, new = b[key], val
            if len(new) > len(old):
                if not named(trailers, "Approved-Loosening", path, key):
                    probs.append(f"{path}: '{key}' has {len(new)} rows, was {len(old)} (needs an Approved-Loosening trailer)")
                continue
            if sorted(new) != sorted(old[: len(new)]) and sorted(new) != sorted(old) and not set(new) <= set(old):
                if not named(trailers, "Baseline-Refresh", path, key):
                    probs.append(f"{path}: '{key}' moved {sorted(old)} -> {sorted(new)} (needs a Baseline-Refresh trailer naming it)")
    return probs


def git(root, *args):
    return subprocess.run(["git", *args], cwd=root, capture_output=True, text=True)


def run(root, base):
    if git(root, "rev-parse", "--git-dir").returncode != 0:
        print("gsf baseline shrink: no git history here, skipped")
        return 0
    if not base:
        mb = git(root, "merge-base", "HEAD", INTEGRATION)
        if mb.returncode != 0:
            print(f"gsf baseline shrink: no {INTEGRATION} here, skipped")
            return 0
        base = mb.stdout.strip()
    top = git(root, "rev-parse", "--show-toplevel").stdout.strip()
    prefix = os.path.relpath(root, top).replace(os.sep, "/")
    prefix = "" if prefix == "." else prefix + "/"
    log = git(root, "log", f"{base}..HEAD", "--format=%B").stdout
    trailers = [l.strip() for l in log.splitlines() if re.match(r"^\s*(Baseline-Refresh|Approved-Loosening):", l)]
    probs, checked = [], 0
    for rel, kind in FILES.items():
        p = os.path.join(root, rel)
        if not os.path.exists(p):
            continue
        checked += 1
        old = git(root, "show", f"{base}:{prefix}{rel}")
        base_text = old.stdout if old.returncode == 0 else ""
        with open(p, encoding="utf-8") as fh:
            probs += compare(rel, kind, base_text, fh.read(), trailers)
    print(f"gsf baseline shrink: {checked} files against {base[:9]}, {len(probs)} problems")
    for x in probs:
        print("  " + x)
    return 1 if probs else 0


def self_test():
    fails = []

    def want(name, got_probs, n):
        if len(got_probs) != n:
            fails.append(f"{name}: {len(got_probs)} problems, wanted {n}: {got_probs}")

    cnt_base = "gl.synth\tbaseline\t22\ngl.sampler\tctl-row\t6\n"
    want("count unchanged", compare("a.tsv", "count", cnt_base, cnt_base, []), 0)
    want("count lowered", compare("a.tsv", "count", cnt_base, "gl.synth\tbaseline\t20\ngl.sampler\tctl-row\t6\n", []), 0)
    want("count rose", compare("a.tsv", "count", cnt_base, "gl.synth\tbaseline\t23\ngl.sampler\tctl-row\t6\n", []), 1)
    want("count rose, approved", compare("a.tsv", "count", cnt_base, "gl.synth\tbaseline\t23\ngl.sampler\tctl-row\t6\n",
                                         ["Approved-Loosening: a.tsv gl.synth baseline (user 12-18)"]), 0)
    want("new type", compare("a.tsv", "count", cnt_base, cnt_base + "gl.furrow\tbaseline\t1\n", []), 1)
    want("row removed", compare("a.tsv", "count", cnt_base, "gl.synth\tbaseline\t22\n", []), 0)

    noted = "gl.synth\tbaseline\t22\twhy it is there\n"
    want("noted count lowered, another note", compare("a.tsv", "count", noted, "gl.synth\tbaseline\t6\tK-619: less\n", []), 0)
    want("noted count rose", compare("a.tsv", "count", noted, "gl.synth\tbaseline\t23\twhy it is there\n", []), 1)

    rows_base = "gl.splitter\tgain|pan\t120\t44\ngl.pads\tmute|solo\t30\t200\n"
    want("rows unchanged", compare("e.tsv", "rows", rows_base, rows_base, []), 0)
    moved = "gl.splitter\tgain|pan\t121\t44\ngl.pads\tmute|solo\t30\t200\n"
    want("pair moved 1 px, no trailer", compare("e.tsv", "rows", rows_base, moved, []), 1)
    want("pair moved 1 px, refreshed", compare("e.tsv", "rows", rows_base, moved, ["Baseline-Refresh: e.tsv gl.splitter gain|pan"]), 0)
    want("refresh naming another row", compare("e.tsv", "rows", rows_base, moved, ["Baseline-Refresh: e.tsv gl.pads mute|solo"]), 1)
    want("refresh trailer for another file", compare("e.tsv", "rows", rows_base, moved, ["Baseline-Refresh: f.tsv gl.splitter gain|pan"]), 1)
    want("new pair", compare("e.tsv", "rows", rows_base, rows_base + "gl.furrow\tband|edge\t10\t10\n", []), 1)
    want("new pair, refresh is not enough", compare("e.tsv", "rows", rows_base, rows_base + "gl.furrow\tband|edge\t10\t10\n",
                                                    ["Baseline-Refresh: e.tsv gl.furrow band|edge"]), 1)
    want("new pair, approved", compare("e.tsv", "rows", rows_base, rows_base + "gl.furrow\tband|edge\t10\t10\n",
                                       ["Approved-Loosening: e.tsv gl.furrow band|edge (user 12-18)"]), 0)
    want("pair removed", compare("e.tsv", "rows", rows_base, "gl.pads\tmute|solo\t30\t200\n", []), 0)
    want("second row of a pair", compare("e.tsv", "rows", rows_base, rows_base + "gl.pads\tmute|solo\t60\t200\n", []), 1)
    want("allowlist reason row added", compare("al.tsv", "rows", "gl.x\toverlap\tby design\n",
                                               "gl.x\toverlap\tby design\ngl.y\tclip\tnew reason\n", []), 1)
    want("several refreshed in one trailer", compare("e.tsv", "rows", rows_base,
                                                     "gl.splitter\tgain|pan\t121\t44\ngl.pads\tmute|solo\t31\t200\n",
                                                     ["Baseline-Refresh: e.tsv gl.splitter gain|pan; gl.pads mute|solo"]), 0)
    edges_base = "gl.splitter\t120,44 60x22\t120,70 60x22\ngl.pads\t30,200 40x22\t30,230 40x22\n"
    want("edges unchanged", compare("k.tsv", "edges", edges_base, edges_base, []), 0)
    below_moved = "gl.splitter\t120,44 60x22\t120,71 60x22\ngl.pads\t30,200 40x22\t30,230 40x22\n"
    want("edges: the box below moved, no trailer", compare("k.tsv", "edges", edges_base, below_moved, []), 1)
    want("edges: the box below moved, refreshed", compare("k.tsv", "edges", edges_base, below_moved,
                                                         ["Baseline-Refresh: k.tsv gl.splitter 120,44 60x22"]), 0)
    first_moved = "gl.splitter\t121,44 60x22\t121,70 60x22\ngl.pads\t30,200 40x22\t30,230 40x22\n"
    want("edges: the pair moved 1 px, no trailer", compare("k.tsv", "edges", edges_base, first_moved, []), 1)
    want("edges: the pair moved 1 px, refreshed", compare("k.tsv", "edges", edges_base, first_moved,
                                                         ["Baseline-Refresh: k.tsv gl.splitter 121,44 60x22"]), 0)
    want("edges: a new pair", compare("k.tsv", "edges", edges_base, edges_base + "gl.furrow\t10,10 20x20\t10,40 20x20\n", []), 1)
    far = "gl.splitter\t300,44 60x22\t300,70 60x22\ngl.pads\t30,200 40x22\t30,230 40x22\n"
    want("edges: a pair 180 px away is not a move", compare("k.tsv", "edges", edges_base, far,
                                                           ["Baseline-Refresh: k.tsv gl.splitter 120,44 60x22"]), 1)
    want("edges: a pair removed", compare("k.tsv", "edges", edges_base, "gl.pads\t30,200 40x22\t30,230 40x22\n", []), 0)
    crowd_base = "type\tcrowd\tcentre\tgrid\ngl.synth\t3\t1\t0\ngl.pads\t0\t2\t1\n"
    want("crowd unchanged", compare("c.tsv", "counts", crowd_base, crowd_base, []), 0)
    want("crowd lowered", compare("c.tsv", "counts", crowd_base, "type\tcrowd\tcentre\tgrid\ngl.synth\t2\t1\t0\ngl.pads\t0\t2\t1\n", []), 0)
    want("crowd: one count rose", compare("c.tsv", "counts", crowd_base, "type\tcrowd\tcentre\tgrid\ngl.synth\t3\t1\t1\ngl.pads\t0\t2\t1\n", []), 1)
    want("crowd: a new type", compare("c.tsv", "counts", crowd_base, crowd_base + "gl.furrow\t0\t0\t1\n", []), 1)
    for f in fails:
        print("FAIL - " + f)
    print(f"gsf baseline shrink self-test: {32 - len(fails)} of 32 cases pass")
    return 1 if fails else 0


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--self-test":
        sys.exit(self_test())
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(2)
    base = sys.argv[sys.argv.index("--base") + 1] if "--base" in sys.argv else None
    sys.exit(run(sys.argv[1], base))
