#!/usr/bin/env python3
"""Gridline - compiles help/**/*.gsfhelp into assets/help/help.json (K-482 H3, HELP_PLAN §4.2).

    python3 -I tools/help/help_build.py            # writes assets/help/help.json
    python3 -I tools/help/help_build.py --check    # exit 1 when help.json is out of date

help.json = {"format": 1, "topics": {id: topic}, "index": {"keywords": {word: [ids]}, "tags": {tag: [ids]},
"trigrams": {tri: [ids]}}}: the runtime looks topics up by id and searches the postings.
"""
import argparse
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gsfhelp  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(os.path.dirname(HERE))


def build(ts):
    topics, kw, tags, tri = {}, {}, {}, {}
    for tid in sorted(ts.order):
        t = ts.topics[tid]
        rec = {k: t.fields[k] for k in gsfhelp.KEYS if k in t.fields and k != 'id'}
        if t.body:
            rec['body'] = t.body
        topics[tid] = rec
        for k in t.get('keywords', []):
            kw.setdefault(k, []).append(tid)
        for g in t.get('tags', []):
            tags.setdefault(g, []).append(tid)
        title = re.sub(r'\s+', ' ', t.get('title', '').lower())
        for i in range(len(title) - 2):
            g3 = title[i:i + 3]
            lst = tri.setdefault(g3, [])
            if not lst or lst[-1] != tid:
                lst.append(tid)
    return {'format': 1, 'topics': topics, 'index': {'keywords': kw, 'tags': tags, 'trigrams': tri}}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--help-dir', default=os.path.join(SRC, 'help'))
    ap.add_argument('--out', default=os.path.join(SRC, 'assets', 'help', 'help.json'))
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args()
    ts = gsfhelp.load_dir(a.help_dir) if os.path.isdir(a.help_dir) else gsfhelp.TopicSet()
    if ts.errors:
        for rule, file, line, tid, msg in ts.errors:
            print(f'{rule}\t{file}:{line}\t{tid}\t{msg}', file=sys.stderr)
        return 1
    text = json.dumps(build(ts), sort_keys=True, separators=(',', ':'), ensure_ascii=False) + '\n'
    if a.check:
        old = open(a.out, encoding='utf-8').read() if os.path.exists(a.out) else ''
        if old != text:
            print('assets/help/help.json is out of date: run python3 -I tools/help/help_build.py')
            return 1
        print(f'help.json is up to date ({len(ts.order)} topics)')
        return 0
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    with open(a.out, 'w', encoding='utf-8') as f:
        f.write(text)
    print(f'{len(ts.order)} topics -> {a.out}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
