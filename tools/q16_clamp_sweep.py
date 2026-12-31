#!/usr/bin/env python3
"""Gridline - Q-16: rewrite std::clamp calls with computed bounds to gl::clampSafe.

The classifier is the guard's own (tests/q16_clamp_scan.h): this script runs the built guard binary
with --emit to get the offsets of the risky calls, so the sweep and the guard can never disagree.
Only the name changes ("std::clamp" -> "gl::clampSafe"; an explicit <T> stays), plus one
#include of core/ClampSafe.h per file (for an .inc file or a header fragment without includes, in
the files that include it). Calls whose
bounds are both constant are left alone. Re-running on a swept tree changes nothing.

  tools/q16_clamp_sweep.py [--scanner BIN] [--check] [--allowlist TSV] PATH...

PATH is a file or folder under the source root (for example src/app). --check writes nothing and
exits 1 when a risky call is left under PATH. --allowlist lowers the guard's allowlist to the counts
left after the sweep (it never raises a count or adds a file).
"""
import argparse
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HEADER = "src/core/ClampSafe.h"
OLD, NEW = "std::clamp", "gl::clampSafe"
COND_OPEN = re.compile(r"^\s*#\s*if")
COND_CLOSE = re.compile(r"^\s*#\s*endif")
INCLUDE = re.compile(r'^\s*#\s*include\s*([<"])')


def emit(scanner, paths):
    out = subprocess.run([scanner, "--emit", ROOT] + paths, capture_output=True, text=True)
    if out.returncode != 0:
        sys.stderr.write(out.stderr)
        sys.exit("q16_clamp_sweep: the scanner reported parse errors; fix them first")
    calls = {}
    for line in out.stdout.splitlines():
        rel, pos, _ = line.split("\t")
        calls.setdefault(rel, []).append(int(pos))
    return calls


def include_line(rel):
    target = os.path.relpath(os.path.join(ROOT, HEADER), os.path.dirname(os.path.join(ROOT, rel)))
    return '#include "%s"\n' % target.replace(os.sep, "/")


def include_at(rel):
    """Line index after which the ClampSafe.h include goes (the last quoted include of the file's top
    include block, at the outermost #if depth that has includes: .mm files wrap everything in
    #if defined(__APPLE__)), or None when the file already includes it."""
    with open(os.path.join(ROOT, rel), encoding="utf-8") as f:
        lines = f.readlines()
    if any("core/ClampSafe.h" in l or l.strip() == '#include "ClampSafe.h"' for l in lines):
        return None, lines
    depth, found = 0, []
    for i, l in enumerate(lines):
        s = l.strip()
        if COND_OPEN.match(l):
            depth += 1
        elif COND_CLOSE.match(l):
            depth -= 1
        m = INCLUDE.match(l)
        if m:
            found.append((depth, m.group(1) == '"', i))
        # The top block ends at the first line of code.
        if found and s and not s.startswith("#") and not s.startswith("//") and not s.startswith("/*") and not s.startswith("*"):
            break
    if not found:
        raise SystemExit("q16_clamp_sweep: no #include in %s; add the include by hand" % rel)
    top = min(d for d, _, _ in found)
    quoted = [i for d, q, i in found if d == top and q]
    return (quoted or [i for d, _, i in found if d == top])[-1], lines


def add_include(rel):
    if rel == HEADER:
        return False
    at, lines = include_at(rel)
    if at is None:
        return False
    lines.insert(at + 1, include_line(rel))
    with open(os.path.join(ROOT, rel), "w", encoding="utf-8") as f:
        f.writelines(lines)
    return True


def is_fragment(rel):
    """An .inc file, or a header with no #include of its own (included inside a namespace, e.g.
    multisampler_ui.h): its include goes into the files that include it."""
    if rel.endswith(".inc"):
        return True
    with open(os.path.join(ROOT, rel), encoding="utf-8") as f:
        return not any(INCLUDE.match(l) for l in f)


def includers(inc_rel):
    """Files under src/ that #include the given .inc file."""
    name = os.path.basename(inc_rel)
    found = []
    for d, _, files in os.walk(os.path.join(ROOT, "src")):
        for fn in files:
            p = os.path.join(d, fn)
            with open(p, encoding="utf-8", errors="replace") as f:
                text = f.read()
            if re.search(r'#\s*include\s*"[^"]*\b%s"' % re.escape(name), text):
                rel = os.path.relpath(p, ROOT).replace(os.sep, "/")
                if os.path.normpath(os.path.join(os.path.dirname(p), re.search(r'#\s*include\s*"([^"]*\b%s)"' % re.escape(name), text).group(1))) == os.path.normpath(os.path.join(ROOT, inc_rel)):
                    found.append(rel)
    return found


def rewrite(rel, offsets):
    path = os.path.join(ROOT, rel)
    with open(path, encoding="utf-8", newline="") as f:
        text = f.read()
    # The scanner's offsets are byte offsets; work on bytes so non-ASCII text before a call is safe.
    data = text.encode("utf-8")
    for pos in sorted(offsets, reverse=True):
        if data[pos:pos + len(OLD)] != OLD.encode():
            sys.exit("q16_clamp_sweep: %s offset %d is not std::clamp (stale scan?)" % (rel, pos))
        data = data[:pos] + NEW.encode() + data[pos + len(OLD):]
    with open(path, "wb") as f:
        f.write(data)


def lower_allowlist(tsv, scanner):
    out = subprocess.run([scanner, "--counts", ROOT], capture_output=True, text=True, check=True)
    now = {}
    for line in out.stdout.splitlines():
        if line and not line.startswith("#"):
            rel, n, _ = line.split("\t", 2)
            now[rel] = int(n)
    with open(tsv, encoding="utf-8") as f:
        lines = f.readlines()
    kept = []
    for line in lines:
        if not line.strip() or line.startswith("#"):
            kept.append(line)
            continue
        rel, n, why = line.rstrip("\n").split("\t", 2)
        left = min(int(n), now.get(rel, 0))
        if left > 0:
            kept.append("%s\t%d\t%s\n" % (rel, left, why))
    with open(tsv, "w", encoding="utf-8") as f:
        f.writelines(kept)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--scanner", default=os.path.join(ROOT, "build", "gridline_tests_q16_clamp_audit"))
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--allowlist")
    ap.add_argument("paths", nargs="+")
    a = ap.parse_args()
    paths = [os.path.relpath(os.path.abspath(p), ROOT).replace(os.sep, "/") if os.path.isabs(p) else p for p in a.paths]
    calls = emit(a.scanner, paths)
    if a.check:
        for rel in sorted(calls):
            print("%s: %d std::clamp with computed bounds" % (rel, len(calls[rel])))
        return 1 if calls else 0
    n_calls = sum(len(v) for v in calls.values())
    # Plan every include first, so a file that needs a hand edit stops the sweep before anything is written.
    inc_targets = set()
    for rel in calls:
        if is_fragment(rel):
            users = includers(rel)
            if not users:
                sys.exit("q16_clamp_sweep: nothing includes %s" % rel)
            inc_targets.update(users)
        elif rel != HEADER:
            inc_targets.add(rel)
    for rel in inc_targets:
        include_at(rel)
    for rel, offsets in sorted(calls.items()):
        rewrite(rel, offsets)
    for rel in sorted(inc_targets):
        add_include(rel)
    touched = set(calls) | inc_targets
    if a.allowlist:
        lower_allowlist(a.allowlist, a.scanner)
    print("q16_clamp_sweep: %d calls in %d files rewritten (%d files touched)" % (n_calls, len(calls), len(touched)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
