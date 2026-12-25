#!/usr/bin/env python3
"""Studio's top-level menus keep one order for the shared names: File, Edit first; Help last.

(K-534: the Clips layout's reach checks and keep list went with the retired layout; Studio's menu bar order
check stays.)

Reads the menu tree golden (tests/k112/menutree_studio.txt), which k112_menus checks against the running app.
A row is "path<TAB>shortcut<TAB>command<TAB>state". Usage: k452_menu_reach.py <tests/k112 folder>
"""
import os
import sys


def load(path):
    rows = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if not line.strip():
                continue
            cols = line.split("\t") + ["", "", ""]
            rows.append((cols[0], cols[2]))
    return rows


def main():
    folder = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "k112")
    fails = []
    # Studio's top-level menus keep one order for the shared names: File, Edit first; Help last.
    for layout in ("studio",):
        rows = load(os.path.join(folder, "menutree_%s.txt" % layout))
        roots = []
        for p, _ in rows:
            r = p.split(" > ")[0]
            if " > " in p and r not in roots:
                roots.append(r)
        shared = [r for r in roots if r in ("File", "Edit", "View", "Help")]
        if shared[:2] != ["File", "Edit"] or shared[-1:] != ["Help"]:
            fails.append("%s: menu bar order %s" % (layout, roots))
    for f in fails:
        print("FAIL: " + f)
    print("menu reach: %d failures" % len(fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
