#!/usr/bin/env python3
"""Gridline - K-536: no value bar along the bottom edge of a field, no lit rim round a value that is only shown.

The user, 2026-12-22: no underlines. A value field shows its level with dusk::barField (one soft rounded shape inside the field, nothing else), a value
that is only shown sits on ui::face::plate, dusk::plainReadout or ui::face::tag (in a graph). This finds, in src/app and
src/packs:
  B  a thin filled bar on an item's bottom edge whose length follows a value (norm, frac, fill, the zero point z / vx);
  R  a fill in a colour's tint or the field's ground followed by a rim in that same accent, with centred or placed text
     right after it and no state, hover or press test: a read-only badge with a lit rim.
  L  a level drawn by hand: only dusk::barField calls ui::face::level, so every field has one look and one text colour.
Neutral rims (line, lineStrong) are no lit rims. There is no list of allowed lines: one found fails. Plugin editors only: src/packs and the editor files of src/app.
  python3 k536_bar_lint.py <gridline dir> | --self-test
"""
import os
import re
import sys

EXTS = (".cpp", ".h", ".inc", ".mm")
NUM = r"(?:\w+\.)?(?:d\()?(\d+\.?\d*)f?\)?"
FOOT = re.compile(r"AddRectFilled\(\s*ImVec2\(.*?(\w*(?:1|b))\.y - " + NUM + r"\)\s*,\s*ImVec2\(.*?\1\.y - " + NUM + r"\)")
BY = re.compile(r"AddRectFilled\(\s*ImVec2\([^;]*\bby0\)\s*,\s*ImVec2\([^;]*\bby1\)")
THIN = re.compile(r"\bby0 = (?:\w*1\.y|by1) - (?:" + NUM + r"|barH)")
VALUE = re.compile(r"\b(?:norm|frac|fillFrac|fill01|fillN|f0|f1|cl|vx|lvls)\b|\bbw \* \w+")
RIM = re.compile(r"AddRect\((.+?), (?:theme::)?withAlpha\((\w[\w.]*),")
NEUTRAL = re.compile(r"(?:^|\.)(?:line\w*|\w*[bB]order|text\w*|ink)$")
EDITOR = re.compile(r"src/packs/|src/app/(?:PluginEditors|Dusk|SamplerDuskUi|EqGraph)")
STATE = re.compile(r"\b(on|sel|hov|act|active|lit|solo(?:ed)?|playing|editing|classic|isPlay)\b")


def scan_text(text):
    lines = text.split("\n")
    for i, line in enumerate(lines):
        if "AddRectFilled" in line:
            two = line + " " + (lines[i + 1].strip() if i + 1 < len(lines) else "") + " " + (lines[i + 2].strip() if i + 2 < len(lines) else "")
            stmt = two.split(";")[0]
            m = FOOT.search(stmt)
            near = "\n".join(lines[max(0, i - 14): i + 1])
            if (m and float(m[2]) <= 4.5 or BY.search(stmt) and THIN.search(near)) and VALUE.search(stmt):
                yield i + 1, "B", line.strip()
        if "face::level(" in line and "inline void level(" not in line and "if (level) ui::face::level(" not in line:
            yield i + 1, "L", line.strip()
        m = RIM.search(line)
        if m and i and not NEUTRAL.search(m[2]) and "AddRectFilled(" + m[1].split(", theme")[0] in lines[i - 1] and not STATE.search(line + lines[i - 1]):
            after = " ".join(lines[i + 1: i + 9])
            if ("AddText(" in after or "centreText(" in after) and not STATE.search(" ".join(lines[max(0, i - 3): i])):
                yield i + 1, "R", line.strip()


def self_test():
    bad_bar = "  cv.dl->AddRectFilled(ImVec2(bx0, p1.y - cv.d(3.0f)), ImVec2(bx0 + bw * norm, p1.y - cv.d(1.0f)), col, 1.0f);"
    bad_by = "  const float by0 = p1.y - cv.d(2.8f), by1 = p1.y - cv.d(0.9f);\n  dl->AddRectFilled(ImVec2(std::min(z, vx), by0), ImVec2(std::max(z, vx) + 1.0f, by1), col, 1.0f);"
    bad_rim = "  dl->AddRectFilled(b0, b1, theme::withAlpha(C.fieldBg, 0.92f), r);\n  dl->AddRect(b0, b1, theme::withAlpha(C.hot, 0.56f), r, 0, 1.0f);\n  dl->AddText(p, C.hot, pb);"
    bad_level = "  ui::face::level(cv.dl, p0, p1, r, 0.0f, norm, look, 1.0f);"
    good = "  const theme::BarLook look = dusk::barField(cv, p0, p1, r, *desc, norm, col, hov, act);\n  dl->AddRectFilled(ImVec2(x, p1.y - 40), ImVec2(x + w * norm, p1.y - 2), col);"
    got = [[r for _, r, _ in scan_text(t)] for t in (bad_bar, bad_by, bad_rim, bad_level, good)]
    ok = got == [["B"], ["B"], ["R"], ["L"], []]
    print("k536 bar lint self-test:", "ok" if ok else f"FAILED {got}")
    return 0 if ok else 1


def main(argv):
    if "--self-test" in argv:
        return self_test()
    n = {"B": 0, "R": 0, "L": 0}
    for sub in ("src/app", "src/packs"):
        for d, _, files in os.walk(os.path.join(argv[1], sub)):
            for f in sorted(files):
                p = os.path.join(d, f)
                if f.endswith(EXTS) and EDITOR.search(os.path.relpath(p, argv[1])):
                    with open(p, encoding="utf-8", errors="replace") as h:
                        for line, rule, text in scan_text(h.read()):
                            n[rule] += 1
                            print(f"{os.path.relpath(p, argv[1])}:{line}\t{rule}\t{text[:150]}")
    print(f"k536 bar lint: {n['B']} value bars along a bottom edge, {n['R']} read-only values with a lit rim")
    return 1 if n["B"] or n["R"] else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
