#!/usr/bin/env python3
"""K-570 (c): every table with shaded rows is a ui::BeginRowTable, whose outer columns are inset as the inner ones.

A shaded row reaches the table's edge; without the inset its first and last text stand flush on that edge.
"""
import pathlib
import re
import sys

src = pathlib.Path(sys.argv[1]) / "src"
own = {"src/app/Widgets.h", "src/app/Widgets.cpp"}
bad, used = [], 0
for p in sorted(src.rglob("*")):
    if p.suffix not in (".cpp", ".h"):
        continue
    rel = p.relative_to(src.parent).as_posix()
    text = p.read_text(encoding="utf-8")
    if rel in own:
        body = re.search(r"bool BeginRowTable\([^;{]*\{(.*?)\n\}", text, re.S)
        if body and "ImGuiTableFlags_RowBg" in body[1] and "ImGuiTableFlags_PadOuterX" in body[1]:
            used += 1000
        continue
    used += len(re.findall(r"\bBeginRowTable\(", text))
    for m in re.finditer(r"\bImGuiTableFlags_RowBg\b", text):
        bad.append(f"{rel}:{text.count(chr(10), 0, m.start()) + 1}")
ok = not bad and used > 1010
for b in bad:
    print(f"FAIL: {b}: a shaded table of its own; use ui::BeginRowTable")
if used <= 1010:
    print(f"FAIL: ui::BeginRowTable adds the shading and the inset, and the app's tables use it (found {used})")
print("k570_row_tables:", "all passed" if ok else f"{len(bad)} tables without the inset helper")
sys.exit(0 if ok else 1)
