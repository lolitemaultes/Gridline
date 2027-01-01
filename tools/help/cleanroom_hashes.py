#!/usr/bin/env python3
"""Gridline - writes the help clean-room deny list as hashes (K-482 H3, rule help.cleanroom).

    python3 -I tools/help/cleanroom_hashes.py phrases.txt [more.txt ...] >> help/cleanroom.sha256

Each input line is a phrase (a product, plugin or preset name, or a UI string of another product). It is
normalised as tools/help/check_help.py reads topic text (lowercase words; at most 12 words) and stored only as
its SHA-256, so the repo never holds the phrases themselves. Run it where the phrases live (the analysis
machine), never with the phrase files in the repo.
"""
import hashlib
import re
import sys

MAX_WORDS = 12


def words(text):
    return re.findall(r"[a-z0-9]+(?:[-'][a-z0-9]+)*", text.lower())


def main():
    seen = set()
    for path in sys.argv[1:]:
        for line in open(path, encoding='utf-8', errors='replace'):
            w = words(line)
            if not w or len(w) > MAX_WORDS:
                continue
            h = hashlib.sha256(' '.join(w).encode()).hexdigest()
            if h not in seen:
                seen.add(h)
                print(h)
    return 0


if __name__ == '__main__':
    sys.exit(main())
