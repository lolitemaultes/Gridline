#!/usr/bin/env python3
"""Gridline - K-648: a one-pixel line is one crisp pixel.
ImDrawList::AddRect already moves its line half a pixel into the box it is given. A call that moves the corners by
half a pixel itself (AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), ...)) puts the line
between two pixels, so it is drawn twice at half strength: a blurred edge. Pass the box itself. Lines wider than one pixel
(2 px is crisp there, 1.5 px never is) are not this lint's.

    k648_double_inset_lint.py <gridline dir> <baseline.tsv>     lines per file may only fall
    k648_double_inset_lint.py --self-test
"""
import collections
import os
import re
import sys

CALL = re.compile(r'AddRect\(\s*ImVec2\(')
HALF = re.compile(r'[+-]\s*(?:0?\.5|[1-9]\d*\.5)f')


def args(s, at):
    """The top-level arguments of the call whose '(' is at `at`."""
    depth, start, out = 0, at + 1, []
    for i in range(at, len(s)):
        c = s[i]
        if c in '({[':
            depth += 1
        elif c in ')}]':
            depth -= 1
            if depth == 0:
                return out + [s[start:i].strip()]
        elif c == ',' and depth == 1:
            out.append(s[start:i].strip())
            start = i + 1
    return out


def find(text):
    """Line numbers of the AddRect calls that inset by half a pixel a second time."""
    text = re.sub(r'//[^\n]*', '', text)
    bad = []
    for m in CALL.finditer(text):
        a = args(text, m.start() + len('AddRect'))
        if len(a) < 3 or not (HALF.search(a[0]) and HALF.search(a[1])):
            continue
        wide = [float(w.rstrip('f')) for w in a[4:6] if re.fullmatch(r'\d+(\.\d*)?f?', w)]
        if wide and max(wide) > 1.25:
            continue  # wider than one pixel
        bad.append(text.count('\n', 0, m.start()) + 1)
    return bad


def self_test():
    cases = [('dl->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), c);', 1),
             ('dl->AddRect(ImVec2(a.x - 0.5f, a.y - 0.5f), ImVec2(b.x + 0.5f, b.y + 0.5f), c, 0, 0, 1.0f);', 1),
             ('dl->AddRect(ImVec2(x, a.y + 0.5f),\n    ImVec2(y, b.y - 0.5f), c);', 1),
             ('dl->AddRect(ImVec2(a.x + 0.5f, a.y + 3.5f), ImVec2(f(b.x, 2) - 0.5f, b.y - 0.5f), c);', 1),
             ('dl->AddRect(a, b, c, r, 0, 1.0f);', 0),
             ('dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1), c);', 0),
             ('dl->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), c, r, 0, 2.0f);', 0),
             ('dl->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), c, r, 0, 1.2f);', 1),
             ('// AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), c)', 0),
             ('dl->AddRect(ImVec2(a.x + w * 0.5f, a.y), ImVec2(b.x, b.y), c);', 0)]
    bad = [s for s, n in cases if len(find(s)) != n]
    for s in bad:
        print('FAIL self-test:', s)
    print(f'{len(cases) - len(bad)} of {len(cases)} self-tests passed')
    return 1 if bad else 0


def main(argv):
    if argv[1:] == ['--self-test']:
        return self_test()
    root, allowed = argv[1], collections.Counter()
    with open(argv[2], encoding='utf-8') as f:
        for row in f:
            if row.strip() and not row.startswith('#'):
                allowed[row.split('\t')[0]] = int(row.split('\t')[1])
    fails = total = 0
    for d, _, names in sorted(os.walk(os.path.join(root, 'src'))):
        for n in sorted(names):
            if not n.endswith(('.cpp', '.h', '.mm')):
                continue
            p = os.path.join(d, n)
            rel = os.path.relpath(p, root).replace(os.sep, '/')
            with open(p, encoding='utf-8') as f:
                lines = find(f.read())
            total += len(lines)
            if len(lines) != allowed[rel]:
                fails += 1
                print(f'FAIL {rel}: {len(lines)} blurred outline(s) at line {", ".join(map(str, lines)) or "-"}, the list says {allowed[rel]}'
                      + (' (lower the list)' if len(lines) < allowed[rel] else ': pass the box itself, AddRect insets by half a pixel'))
    print(f'k648 double-inset lint: {total} lines, {fails} files wrong')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
