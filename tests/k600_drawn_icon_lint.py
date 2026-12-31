#!/usr/bin/env python3
"""Gridline - K-600: a picture on a button, tab, menu, list, badge or header is an SVG file, never drawn in code.

Finds, in the UI sources under src/app and src/packs:
  T  a filled triangle or a small filled polygon (AddTriangle*, AddConvexPolyFilled, AddConcavePolyFilled);
  X  a stroke running the same step to both sides of one centre (a plus, a minus, a cross);
  G  a function named for a picture (glyph, icon, chevron, caret, arrow, padlock, star, dice, sparkle, cross) that strokes
     or fills shapes itself;
  S  a text character used as a picture: a label that is nothing but an arrow, a cross, a star or an angle mark.
tests/k600_drawn_icons.tsv names what is there now: file, kind, the line's text, then
  icon   still drawn and to be replaced; the list only shrinks;
  stays  part of a graph or control, or a shape that follows a value; the last column says why.
A find not on the list fails, and a row whose line is gone fails until it is taken off.
  python3 k600_drawn_icon_lint.py <gridline dir> <list.tsv> [--list] | --self-test
"""
import collections
import os
import re
import sys

EXTS = (".cpp", ".h", ".inc", ".mm")
TRI = re.compile(r"Add(?:Triangle(?:Filled)?|ConvexPolyFilled|ConcavePolyFilled)\(")
# (both ends the same step from one centre, to opposite sides; grid lines, knob ticks and edges are not)
CROSS = re.compile(r"AddLine\(ImVec2\((\w+)\.x\s*([-+])\s*([^,]+?),\s*\1\.y[^,]*\),\s*ImVec2\(\1\.x\s*([-+])\s*([^,]+?),\s*\1\.y")
STEM = re.compile(r"AddLine\(ImVec2\((\w+)\.x,\s*\1\.y\s*-\s*([^,]+?)\),\s*ImVec2\(\1\.x,\s*\1\.y\s*\+\s*\2\)")
NAME = re.compile(r"^\s*(?:static |inline )*(?:void|bool|float|ImVec2)\s+(\w*(?:[gG]lyph|[iI]con|[cC]hevron|[cC]aret|[aA]rrow|[pP]adlock|[sS]tar[A-Z]?|[dD]ice|[sS]parkle|[cC]ross)\w*)\([^;]*\{\s*(?://.*)?$")
SHAPE = re.compile(r"(?:Add(?:Line|Polyline|Circle|CircleFilled|RectFilled|Rect|Triangle\w*|Convex\w*|Bezier\w*)|PathStroke|PathFill\w*)\(")
SVG = re.compile(r"\bdrawIcon\w*\(|icons::draw|\bicon[A-Z]\w*\(")
SYMBOL = re.compile(r'"(?:\\x[eE]2\\x86\\x[0-9a-fA-F]{2}|\\x[eE]2\\x80\\x[bB][9aA]|\\x[eE]2\\x98\\x8[56]|\\x[cC]3\\x97|\\x[eE]2\\x96\\x[0-9a-fA-F]{2}|[\u2190-\u21ff\u2039\u203a\u2605\u2606\u25a0-\u25ff\u00d7])\s*"')


def clean(line):
    return re.sub(r"\s+", " ", re.sub(r"\s//.*$", "", line)).strip()


def finds(text):
    lines = text.split("\n")
    out = []
    for i, l in enumerate(lines):
        if l.lstrip().startswith("//"):
            continue
        if TRI.search(l):
            out.append((i + 1, "T", clean(l)))
        elif STEM.search(l) or any(m.group(2) != m.group(4) and m.group(3).split(" ")[0] == m.group(5).split(" ")[0] for m in CROSS.finditer(l)):
            out.append((i + 1, "X", clean(l)))
        if SYMBOL.search(l) and not re.search(r"replace\(|find\(", l):
            out.append((i + 1, "S", clean(l)))
        if NAME.match(l):
            ind = len(l) - len(l.lstrip())
            body = []
            for k in lines[i + 1:i + 90]:
                if k.strip() and len(k) - len(k.lstrip()) <= ind and k.lstrip().startswith("}"):
                    break
                body.append(k)
            b = "\n".join(body)
            if SHAPE.search(b) and not SVG.search(b):
                out.append((i + 1, "G", clean(l)))
    return out


def scan(root):
    got = []
    for top in ("src/app", "src/packs"):
        for d, _, fs in os.walk(os.path.join(root, top)):
            for f in sorted(fs):
                if f.endswith(EXTS):
                    p = os.path.join(d, f)
                    rel = os.path.relpath(p, root).replace(os.sep, "/")
                    with open(p, encoding="utf-8", errors="replace") as h:
                        got += [(rel, k, t, n) for n, k, t in finds(h.read())]
    return sorted(got)


def self_test():
    bad = {"T": "  dl->AddTriangleFilled(a, b, c, col);", "X": "  dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x + r, c.y), col, 1.4f);",
           "S": '  if (ui::TextButton("\\xC3\\x97")) close();', "G": "void starGlyph(ImDrawList* dl, ImVec2 c) {\n  dl->AddPolyline(p, 5, col);\n}"}
    for k, s in bad.items():
        if [x[1] for x in finds(s)] != [k]:
            print("FAIL self-test: not found:", k, finds(s))
            return 1
    good = ["  ui::drawIcon(dl, ui::Icon::Plus, c, 12, col);", '  std::snprintf(b, n, "%s \\xE2\\x86\\x92 %s", x, y);',
            "void starGlyph(ImDrawList* dl, ImVec2 c) {\n  dl->AddCircleFilled(c, 8, bg);\n  ui::drawIcon(dl, ui::Icon::Star, c, 12, col);\n}",
            "  dl->AddLine(ImVec2(x, y0), ImVec2(x, y1), grid);"]
    for s in good:
        if finds(s):
            print("FAIL self-test: false find:", finds(s))
            return 1
    print("ok self-test")
    return 0


def main(av):
    if "--self-test" in av:
        return self_test()
    root, lst = av[1], av[2]
    got = scan(root)
    if "--list" in av:
        for r in got:
            print("\t".join(map(str, (r[0], r[1], r[2], r[3]))))
        return 0
    rows = [l.rstrip("\n").split("\t") for l in open(lst, encoding="utf-8") if l.strip() and not l.startswith("#")]
    want = collections.Counter((r[0], r[1], r[2]) for r in rows)
    have = collections.Counter((g[0], g[1], g[2]) for g in got)
    bad = 0
    for r in rows:
        if len(r) < 4 or r[3] not in ("icon", "stays") or (r[3] == "stays" and (len(r) < 5 or not r[4].strip())):
            print("FAIL a row needs 'icon', or 'stays' with a reason:", r)
            bad += 1
    left = want.copy()
    for g in got:
        if left[g[:3]] > 0:
            left[g[:3]] -= 1
        else:
            print(f"FAIL {g[0]}:{g[3]} [{g[1]}] drawn in code, use an SVG file (assets/icons/ui): {g[2][:140]}")
            bad += 1
    for k, n in (want - have).items():
        print(f"FAIL gone, take {n} row(s) off the list: {k[0]} [{k[1]}] {k[2][:140]}")
        bad += 1
    icons = sum(1 for r in rows if len(r) > 3 and r[3] == "icon")
    print(f"{len(got)} finds; {icons} pictures still drawn, {len(rows) - icons} shapes that stay; {bad} problem(s)")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
