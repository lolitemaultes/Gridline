#!/usr/bin/env python3
"""Gridline - no source moves a file's position with fseek or reads it with ftell (K-779).

Their position is a "long", which has 32 bits on Windows: past 2 GB it is negative and the call fails, unseen on Linux and macOS.
Use _fseeki64 there and fseeko elsewhere (seekTo in src/core/RecordSpill.cpp, src/core/Zip.cpp), or a stream.
Files for macOS alone (.mm) are left out: a long has 64 bits there.
Usage: k779_file_positions.py <source dir>"""
import os
import re
import sys

CALL = re.compile(r"(?<![\w.>])(?:std::)?(fseek|ftell)\s*\(")
found, files = [], 0
for folder, _, names in os.walk(os.path.join(sys.argv[1], "src")):
    for name in sorted(names):
        if not name.endswith((".cpp", ".h", ".c")):
            continue
        files += 1
        path = os.path.join(folder, name)
        with open(path, encoding="utf-8") as f:
            for n, line in enumerate(f, 1):
                if m := CALL.search(line.split("//")[0]):
                    found.append(f"{os.path.relpath(path, sys.argv[1])}:{n}: {m[1]}")
print("\n".join(found))
print(f"{files} files, {len(found)} calls with a 32-bit position on Windows")
sys.exit(1 if found or files < 500 else 0)
