#!/usr/bin/env python3
# Gridline - K-321o: a CMake test script must not read a match's group (CMAKE_MATCH_<n>) where it is empty.
# CMake evaluates an if() in passes: parentheses first, then the comparisons from left to right, and it expands
# "${...}" before any of them; a failed MATCHES empties every group. So a check like
#   if(row MATCHES "^(name)\t(rule)\t" AND (CMAKE_MATCH_1 MATCHES "a" OR CMAKE_MATCH_1 MATCHES "b"))
# is never true, and a test built on it can never fail (the Track Receipt page tests did this until 0.8.0).
# In one if(), elseif() or while() condition this check reports a group read after a MATCHES in the same condition:
#   parentheses  inside parentheses the MATCHES is not in: read before that match runs;
#   expanded     as "${CMAKE_MATCH_n}" or ${CMAKE_MATCH_n}: replaced before the match runs;
#   failed match past a match that may have failed (a MATCHES x OR <group>, NOT a MATCHES x AND <group>): empty then.
# The cure for all: match in one if(), set(name "${CMAKE_MATCH_1}") inside it, and use the name.
#   python3 cmake_match_groups.py <source dir>        the scripts in tests/, cmake/, tools/ and CMakeLists.txt
# It first runs its rules on the samples below, and with cmake on the PATH proves each one with cmake itself.
import os
import re
import shutil
import subprocess
import sys
import tempfile

TOKEN = re.compile(r'''\s+ | \#\[(?P<cq>=*)\[.*?\](?P=cq)\] | \#[^\n]* | (?P<bracket>\[(?P<q>=*)\[.*?\](?P=q)\])
                       | "(?P<quoted>(?:\\.|[^"\\])*)" | (?P<paren>[()]) | (?P<word>(?:\\.|[^\s()"\#\\])+)''', re.S | re.X)
GROUP = re.compile(r"CMAKE_MATCH_\d")
EXPANDED = re.compile(r"\$\{CMAKE_MATCH_\d+\}")


def tokens(text):
    """(kind, value, offset) of a CMake file: "quoted", "bracket", "paren", "word"."""
    out, at = [], 0
    while at < len(text):
        m = TOKEN.match(text, at)
        if not m:
            raise ValueError("unreadable at line %d" % (text.count("\n", 0, at) + 1))
        if m.lastgroup or m.group("quoted") is not None:
            for kind in ("quoted", "bracket", "paren", "word"):
                if m.group(kind) is not None:
                    out.append((kind, m.group(kind), at))
        at = m.end()
    return out


def conditions(toks):
    """The tokens inside the parentheses of each if, elseif and while."""
    i = 0
    while i + 1 < len(toks):
        kind, value, at = toks[i]
        if kind == "word" and value.lower() in ("if", "elseif", "while") and toks[i + 1][:2] == ("paren", "("):
            depth, j = 1, i + 2
            while j < len(toks) and depth:
                depth += {"(": 1, ")": -1}.get(toks[j][1], 0) if toks[j][0] == "paren" else 0
                j += 1
            yield at, toks[i + 2:j - 1]
            i = j
        else:
            i += 1


def check(cond):
    """The form of the first empty group read in a condition, or None."""
    path, serial = [], 0  # the parentheses open here, each with its own number
    matches = []          # (index, path, negated)
    links = []            # (index, AND or OR)
    for i, (kind, value, _) in enumerate(cond):
        if kind == "paren":
            if value == "(":
                serial += 1
                path.append(serial)
            else:
                path.pop()
            continue
        if kind == "word" and value in ("AND", "OR"):
            links.append((i, value))
        elif kind == "word" and value == "MATCHES":
            matches.append((i, tuple(path), i >= 2 and cond[i - 2][:2] == ("word", "NOT")))
        if kind == "bracket" or not GROUP.search(value):
            continue
        before = [m for m in matches if m[0] + 1 < i]  # (+ 1: a match's own expression reads the groups of an earlier one)
        if not before:
            continue
        if EXPANDED.search(value):
            return "expanded"
        if kind != "word" or not re.fullmatch(r"CMAKE_MATCH_\d+", value):
            continue
        at, where, negated = before[-1]
        here = tuple(path)
        if here[:len(where)] == where and here != where:
            return "parentheses"
        if any(link != ("OR" if negated else "AND") for k, link in links if at < k < i):
            return "failed match"
    return None


def scan(text):
    return [(text.count("\n", 0, at) + 1, form) for at, cond in conditions(tokens(text)) for form in [check(cond)] if form]


# (the condition, the form expected, its value in cmake after string(REGEX MATCH "^(a)" _ "ab") with r = "ab")
SAMPLES = [
    ('r MATCHES "^(a)" AND CMAKE_MATCH_1 STREQUAL "a"', None, True),
    ('NOT r MATCHES "^(a)" OR CMAKE_MATCH_1 STREQUAL "x"', None, False),
    ('(r MATCHES "^(a)" AND CMAKE_MATCH_1 STREQUAL "a") OR r STREQUAL "q"', None, True),
    ('(r MATCHES "^(a)") AND CMAKE_MATCH_1 STREQUAL "a"', None, True),
    ('CMAKE_MATCH_1 STREQUAL "a" AND r MATCHES "b"', None, True),
    ('r MATCHES "${CMAKE_MATCH_1}b"', None, True),
    ('r MATCHES "a(b)" AND (CMAKE_MATCH_1 MATCHES "b" OR CMAKE_MATCH_1 MATCHES "c")', "parentheses", False),
    ('r MATCHES "a(b)" AND "${CMAKE_MATCH_1}" STREQUAL "b"', "expanded", False),
    ('r MATCHES "(z)" OR CMAKE_MATCH_1 STREQUAL "a"', "failed match", False),
    ('CMAKE_MATCH_1 MATCHES "x" OR CMAKE_MATCH_1 MATCHES "a"', "failed match", False),
    ('NOT r MATCHES "z" AND CMAKE_MATCH_1 STREQUAL "a"', "failed match", False),
]


def main():
    failures = []
    for cond, form, _ in SAMPLES:
        got = scan("#[[ if( ]] # if(\nif(%s)\nendif()\n" % cond)
        if got != ([(2, form)] if form else []):
            failures.append("sample if(%s): expected %s, found %s" % (cond, form, got))
    cmake = shutil.which("cmake")
    if cmake:
        with tempfile.TemporaryDirectory() as d:
            script = os.path.join(d, "samples.cmake")
            with open(script, "w", encoding="utf-8") as f:
                f.write('cmake_minimum_required(VERSION 3.18)\nset(r "ab")\n')
                for cond, _, _ in SAMPLES:
                    f.write('string(REGEX MATCH "^(a)" _ "ab")\nif(%s)\n  message(YES)\nelse()\n  message(NO)\nendif()\n' % cond)
            run = subprocess.run([cmake, "-P", script], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            want = ["YES" if yes else "NO" for _, _, yes in SAMPLES]
            if run.stdout.split() != want:
                failures.append("cmake reads the samples otherwise: %s, not %s" % (run.stdout.split(), want))
    root = sys.argv[1]
    files = [os.path.join(root, "CMakeLists.txt")]
    for top in ("tests", "cmake", "tools"):
        for folder, _, names in os.walk(os.path.join(root, top)):
            files += [os.path.join(folder, n) for n in names if n.endswith(".cmake") or n == "CMakeLists.txt"]
    seen = 0
    for path in sorted(files):
        with open(path, encoding="utf-8") as f:
            text = f.read()
        name = os.path.relpath(path, root)
        try:
            seen += sum(1 for _ in conditions(tokens(text)))
            failures += ["%s:%d: reads an empty group (%s)" % (name, line, form) for line, form in scan(text)]
        except ValueError as e:
            failures.append("%s: %s" % (name, e))
    if seen < 1000:
        failures.append("only %d conditions found: the scan is broken" % seen)
    print("cmake_match_groups: %d files, %d conditions, %s, %d failure(s)" %
          (len(files), seen, "proven with cmake" if cmake else "cmake not found: samples not proven", len(failures)))
    for f in failures:
        print("  " + f)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
