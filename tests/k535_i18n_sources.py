#!/usr/bin/env python3
"""K-535 (A3, A4): every source file that marks interface text for translation is read by the extractor,
and the translation template (assets/i18n/gridline.pot) is up to date.

A file that calls tr("...") / N_("...") / i18n::plural("...") but is not in tools/i18n_extract.py's file list
has strings that never reach gridline.pot, so no catalogue can translate them (found 2026-12-11: 14 files,
among them the Tracker's sample session messages and the LFO shapes).

Usage: k535_i18n_sources.py <gridline source dir>
"""
import glob
import importlib.util
import os
import re
import subprocess
import sys

ROOT = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), ".."))
MARK = re.compile(r'\b(?:i18n::)?tr\(\s*"|\bi18n::plural\(\s*"|\bN_\(\s*"')
# The hook itself (declares N_ and tr) holds no interface text.
NOT_TEXT = {os.path.join("src", "core", "I18n.h")}

fails = 0


def expect(cond, name):
    global fails
    if not cond:
        fails += 1
    print(("PASS " if cond else "FAIL ") + name)


spec = importlib.util.spec_from_file_location("i18n_extract", os.path.join(ROOT, "tools", "i18n_extract.py"))
mod = importlib.util.module_from_spec(spec)
saved_argv = sys.argv
sys.argv = ["i18n_extract.py"]
spec.loader.exec_module(mod)
sys.argv = saved_argv
read = {os.path.realpath(f) for f in mod.source_files()}

marked = 0
for path in sorted(glob.glob(os.path.join(ROOT, "src", "**", "*"), recursive=True)):
    if not path.endswith((".cpp", ".h", ".inc", ".mm")):
        continue
    rel = os.path.relpath(path, ROOT)
    if rel in NOT_TEXT:
        continue
    with open(path, encoding="utf-8", errors="replace") as f:
        if not MARK.search(f.read()):
            continue
    marked += 1
    expect(os.path.realpath(path) in read, f"extractor reads {rel}")

expect(marked > 100, f"found the files that mark text ({marked})")

check = subprocess.run([sys.executable, "-I", os.path.join(ROOT, "tools", "i18n_extract.py"), "--check"], cwd=ROOT,
                       capture_output=True, text=True)
expect(check.returncode == 0, "gridline.pot is up to date: " + (check.stdout + check.stderr).strip().splitlines()[-1:][0]
       if (check.stdout + check.stderr).strip() else "gridline.pot is up to date")

# A5: the hidden-channel count is one counted sentence ("%d hidden"), not a number glued to a word.
with open(os.path.join(ROOT, "assets", "i18n", "gridline.pot"), encoding="utf-8") as f:
    pot = f.read()
expect('msgid "%d hidden"' in pot, 'gridline.pot has the counted sentence "%d hidden"')

# K-94: a window's title with an id of its own ("Title###id") goes through the catalogue where the window is begun (the
# Rendering window's two titles did not).
for path in sorted(glob.glob(os.path.join(ROOT, "src", "app", "*.cpp"))):
    with open(path, encoding="utf-8", errors="replace") as f:
        src = f.read()
    for m in re.finditer(r'ImGui::Begin(?:PopupModal)?\(([^;]*?###[^;]*?);', src):
        for t in re.finditer(r'"([A-Z](?:[^"\\]|\\.)*?)###[^"]*"', m.group(1)):
            before = m.group(1)[:t.start()].rstrip()
            expect(re.search(r'\b(?:tr|N_|C_|windowTitle)\($', before) is not None,
                   f'{os.path.relpath(path, ROOT)}: the window title "{t.group(1)}" can be translated')

# K-472 V7 follow-up: a card's buttons (Toast::Action labels) are English handed to the card, which translates them
# when it draws them; every such label written as a literal is in gridline.pot. Found here on their own (not by the
# extractor): {"Label", [...] lambda} inside a notifyAction(...) call, a std::vector<Toast::Action> initializer, or
# a push_back / emplace_back onto such a vector.
LIT = r'"(?:[^"\\]|\\.)*"'
LABEL = re.compile(r"\{\s*(?:i18n::N_\(\s*)?(" + LIT + r")\s*\)?\s*,\s*\[")
msgids = set(re.findall(r'^msgid "((?:[^"\\]|\\.)*)"$', pot, re.M))


def region(s, i):
    """The text from s[i] (just after an opening bracket) to its closing bracket."""
    depth, j = 0, i
    while j < len(s):
        c = s[j]
        if c in "\"'":
            q, j = c, j + 1
            while j < len(s) and s[j] != q:
                j += 2 if s[j] == "\\" else 1
        elif c in "([{":
            depth += 1
        elif c in ")]}":
            if depth == 0:
                return s[i:j]
            depth -= 1
        j += 1
    return s[i:]


labels = {}  # label -> file
for path in mod.source_files():
    if not os.path.exists(path):
        continue
    rel = os.path.relpath(path, ROOT)
    with open(path, encoding="utf-8", errors="replace") as f:
        s = mod.strip_comments(f.read())
    spans = [region(s, m.end()) for m in re.finditer(r"\bnotifyAction\s*\(", s)]
    names = set(re.findall(r"std::vector<Toast::Action>\s+(\w+)", s))
    spans += [region(s, m.end()) for m in re.finditer(r"std::vector<Toast::Action>\s+\w+\s*\{", s)]
    for n in names:
        spans += [region(s, m.end()) for m in re.finditer(r"\b" + n + r"\s*\.\s*(?:push_back|emplace_back)\s*\(", s)]
    for sp in spans:
        for lit in LABEL.findall(sp):
            text = mod.decode(lit)
            if mod.is_text(text):
                labels.setdefault(text, rel)
expect(len(labels) >= 8, f"found the cards' button labels ({len(labels)})")
for text, rel in sorted(labels.items()):
    expect(mod.po_escape(text) in msgids, f'a card button\'s label is in gridline.pot: "{text}" ({rel})')

print(f"{fails} failed")
sys.exit(1 if fails else 0)
