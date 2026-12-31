#!/usr/bin/env python3
"""Gridline - no source nests its blocks deeper than half of what the Windows compiler takes.

MSVC allows 128 nested blocks (C1061) and counts every else-if as one more, so a long else-if chain breaks the Windows build
although it looks flat. The limit here is 64: split a chain that comes near it (as runDevInput in src/app/main.cpp).
Usage: nesting_depth.py <source dir>"""
import os
import re
import sys

LIMIT = 64
sys.setrecursionlimit(100000)
WORDS = re.compile(r'R"(\w*)\((?:.|\n)*?\)\1"|//[^\n]*|/\*(?:.|\n)*?\*/|"(?:\\.|[^"\\\n])*"|(?<![0-9a-fA-F])\'(?:\\.|[^\'\\\n])+\'')


def deepest(text):
    """(depth, line) of the deepest block: braces, statements under if / for / while / do, and every else."""
    text = WORDS.sub(lambda m: ("" if m[0][0] == "/" else '""') + "\n" * m[0].count("\n"), text)
    t = [(m[0], m.start()) for m in re.finditer(r"\w+|[^\s\w]", text)]
    n, best = len(t), (0, 0)

    def note(d, i):
        nonlocal best
        if d > best[0]:
            best = (d, t[i][1])

    def paren(i, d):
        i += 1
        while i < n and t[i][0] not in ")]":
            i = block(i, d) if t[i][0] == "{" else paren(i, d) if t[i][0] in "([" else i + 1
        return i + 1

    def block(i, d):
        note(d + 1, i)
        i += 1
        while i < n and t[i][0] != "}":
            i = statement(i, d + 1)
        return i + 1

    def plain(i, d):  # up to its ";", with the blocks of lambdas and initialisers in it
        while i < n:
            c = t[i][0]
            if c == ";":
                return i + 1
            if c == "}":
                return i
            i = block(i, d) if c == "{" else paren(i, d) if c in "([" else i + 1
            if i < n and t[i - 1][0] == "}" and t[i][0] not in ";,)(.[?:=+-*/<>|&":
                return i
        return i

    def statement(i, d):
        c = t[i][0]
        if c == "{":
            return block(i, d)
        if c in ("if", "for", "while", "switch"):
            j = i + 2 if t[i + 1][0] == "constexpr" else i + 1
            if t[j][0] != "(":
                return plain(i, d)
            note(d + 1, i)
            j = paren(j, d)
            if j >= n:
                return j
            j = statement(j, d if t[j][0] == "{" else d + 1)
            if c == "if" and j < n and t[j][0] == "else":
                note(d + 1, j)
                j = statement(j + 1, d + 1)
            return j
        if c in ("do", "else", "try"):
            return statement(i + 1, d + 1)
        return plain(i, d)

    i = 0
    while i < n:
        i = i + 1 if t[i][0] == "}" else statement(i, 0)
    return best[0], text.count("\n", 0, best[1]) + 1


bad = n = 0


def ok(cond, what):
    global bad, n
    n += 1
    bad += not cond
    print("%s %d - %s" % ("ok" if cond else "not ok", n, what))


chain = "void f(int a) {\n  if (a == 0) g();\n" + "".join('  else if (a == %d) { g("}"); }  // {\n' % k for k in range(1, 100)) + "}\n"
flat = "void f(int a) {\n" + "".join("  if (a == %d) { g(); }\n" % k for k in range(100)) + "}\n"
ok(deepest(chain)[0] >= 100, "the check itself: a chain of 100 is seen (%d)" % deepest(chain)[0])
ok(deepest(flat)[0] == 2, "the check itself: 100 ifs in a row are flat (%d)" % deepest(flat)[0])
ok(deepest("void f() {\n  run([&] {\n    for (;;) {\n      while (x) if (y) z();\n    }\n  });\n}\n")[0] >= 5, "the check itself: lambdas and loops count")

found = []
for folder, _, files in os.walk(os.path.join(sys.argv[1], "src")):
    for f in files:
        if f.endswith((".cpp", ".h", ".mm")):
            path = os.path.join(folder, f)
            found.append((*deepest(open(path, encoding="utf-8", errors="replace").read()), os.path.relpath(path, sys.argv[1])))
found.sort(reverse=True)
ok(len(found) > 500, "%d sources read" % len(found))
print("# deepest: " + ", ".join("%s:%d %d" % (p, line, d) for d, line, p in found[:3]))
over = ["%s:%d: %d nested blocks" % (p, line, d) for d, line, p in found if d > LIMIT]
ok(not over, "no source nests deeper than %d blocks%s" % (LIMIT, "".join("\n  " + o for o in over)))
print("1..%d" % n)
print("FAILED: %d/%d" % (bad, n) if bad else "passed")
sys.exit(1 if bad else 0)
