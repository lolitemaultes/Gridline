#!/usr/bin/env python3
"""Gridline K-478: prove a folder was only read.

  readonly_snapshot.py snap <root> <out.tsv>     record every file under <root>
  readonly_snapshot.py compare <a.tsv> <b.tsv>   exit 0 when both snapshots are the same

A snapshot line is: relative path, size, mtime (ns), sha256 of the first 64 KB. Only metadata and the
first 64 KB of each file are read; nothing under <root> is ever written, and the output file must lie
outside <root>. Symbolic links are recorded as links (their target text), never followed.
Standard library only; run it with `python3 -I`.
"""
import hashlib
import os
import sys

HEAD = 64 * 1024


def _inside(path, root):
    path, root = os.path.realpath(path), os.path.realpath(root)
    return path == root or path.startswith(root.rstrip(os.sep) + os.sep)


def snap(root, out):
    if not os.path.isdir(root):
        sys.exit(f"not a folder: {root}")
    if _inside(out, root):
        sys.exit("the snapshot must be written outside the folder it records")
    rows = []
    for dirpath, dirnames, filenames in os.walk(root, followlinks=False):
        dirnames.sort()
        for name in sorted(filenames) + sorted(d for d in dirnames if os.path.islink(os.path.join(dirpath, d))):
            p = os.path.join(dirpath, name)
            rel = os.path.relpath(p, root)
            try:
                st = os.lstat(p)
                if os.path.islink(p):
                    digest = "link:" + os.readlink(p)
                else:
                    with open(p, "rb") as f:
                        digest = hashlib.sha256(f.read(HEAD)).hexdigest()
                rows.append((rel, st.st_size, st.st_mtime_ns, digest))
            except OSError as e:
                rows.append((rel, -1, -1, f"error:{e.errno}"))
    with open(out, "w", encoding="utf-8") as f:
        for r in rows:
            f.write("\t".join(str(x).replace("\t", " ").replace("\n", " ") for x in r) + "\n")
    print(f"{len(rows)} files recorded")


def _load(path):
    with open(path, encoding="utf-8") as f:
        return {line.split("\t", 1)[0]: line.rstrip("\n") for line in f if line.strip()}


def compare(a, b):
    x, y = _load(a), _load(b)
    gone = sorted(set(x) - set(y))
    new = sorted(set(y) - set(x))
    changed = sorted(k for k in set(x) & set(y) if x[k] != y[k])
    for k in gone:
        print(f"missing  {k}")
    for k in new:
        print(f"new      {k}")
    for k in changed:
        print(f"changed  {k}")
    if gone or new or changed:
        print(f"DIFFERENT: {len(gone)} missing, {len(new)} new, {len(changed)} changed")
        return 1
    print(f"SAME: {len(x)} files unchanged")
    return 0


def main(argv):
    if len(argv) == 4 and argv[1] == "snap":
        snap(argv[2], argv[3])
        return 0
    if len(argv) == 4 and argv[1] == "compare":
        return compare(argv[2], argv[3])
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
