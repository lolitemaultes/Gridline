#!/usr/bin/env python3
"""K-321 c: every audio file writer in src/ says how the file keeps its Track Receipt trail.

Each call of writeWavFile / writeAudioFile / writeWav (and TakeBuffer::writeWav) in src/ must
carry, on its own line or within the 3 lines above it, one of:

  // origin: prov      the render's reads are recorded (prov::Recorder) and written as a v2 origin
  // origin: map       an exact edit map is written (the file is an edit of a known source)
  // origin: record    a recording: its live trail is written (stage n)
  // origin: caller    a helper: its callers write the origin (they are classified in turn)
  // origin: pending K-321<stage>   a writer a later K-321 stage wires (listed; stage o forbids it)
  // exempt: <why>     not derived from the project's samples (format conversion, dev tools...)

so that a writer added later cannot silently skip the trail. Definitions are not calls.
Usage: k321_writers.py <gridline source dir>
"""
import os
import re
import sys

CALL = re.compile(r"\b(writeWavFile|writeAudioFile|writeWav)\s*\(")
MARK = re.compile(r"//.*\b(origin:\s*(prov|map|record|caller|pending K-321[a-o])\b|exempt:\s*\S)")
PENDING = re.compile(r"//.*\borigin:\s*pending (K-321[a-o])")
# A definition: a return type in front of the (qualified) name at the start of the line.
DEFN = re.compile(r"^\s*(bool|std::string|static bool)\s+([\w:]+::)?(writeWavFile|writeAudioFile|writeWav)\s*\(")


def scan(root):
    bad, pending, seen = [], [], 0
    src = os.path.join(root, "src")
    for dirpath, _, files in os.walk(src):
        for f in sorted(files):
            if not f.endswith((".cpp", ".mm")):
                continue
            path = os.path.join(dirpath, f)
            with open(path, encoding="utf-8") as fh:
                lines = fh.read().split("\n")
            for i, line in enumerate(lines):
                code = line.split("//", 1)[0]
                if not CALL.search(code) or DEFN.search(code):
                    continue
                seen += 1
                window = lines[max(0, i - 3): i + 1]
                where = "%s:%d: %s" % (os.path.relpath(path, root), i + 1, line.strip())
                if not any(MARK.search(w) for w in window):
                    bad.append(where)
                elif any(PENDING.search(w) for w in window):
                    pending.append(where)
    return seen, bad, pending


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..")
    seen, bad, pending = scan(root)
    if seen < 20:
        print("k321_writers: only %d writer calls found: the scan is broken" % seen)
        return 1
    if bad:
        print("k321_writers: %d of %d audio file writers do not say how they keep the trail:" % (len(bad), seen))
        for b in bad:
            print("  " + b)
        print("Mark each with // origin: prov|map|record|caller|pending K-321<stage> or // exempt: <why> (see the header).")
        return 1
    print("k321_writers: all %d audio file writers are classified (%d pending a later stage)" % (seen, len(pending)))
    for p in pending:
        print("  pending: " + p)
    return 0


if __name__ == "__main__":
    sys.exit(main())
