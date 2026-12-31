#!/usr/bin/env python3
"""Gridline - moves the app's hover hints into draft help topics (K-482 H4, HELP_PLAN §7 H4).

    python3 -I tools/help/migrate_hints.py --shown <audit dir>/shown_hints.tsv [--dry-run]

Reads help/live_paths.tsv (each element template and the hint its code gives, tools/help/help_audit.py --update)
and the audit's shown_hints.tsv (what the status line showed on every hovered element). A template becomes a draft
topic, with its hint as the summary, when:
  * the hint is a fixed text of the code (a msgid of assets/i18n/gridline.pot), not built at run time;
  * every hovered element of that template showed exactly that text (one template can cover items with
    different hints: those stay in code);
  * the summary rules pass (check_help.py help.summary).
The others are written to help/hint_baseline.tsv with the reason, so check_help.py knows which hints in code have no
topic yet. Topics go to help/windows/<window>.gsfhelp (appended; ids already there are kept as they are).
"""
import argparse
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_help  # noqa: E402
import gsfhelp  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(os.path.dirname(HERE))
WINDOW_TAG = {'browser': 'browser', 'mixer': 'mixer', 'playlist': 'playlist', 'pianoRoll': 'piano-roll',
              'channelRack': 'channels', 'channelSettings': 'channels', 'settings': 'settings', 'topBar': 'transport',
              'fxEditor': 'effects', 'statusBar': 'view', 'notifications': 'view'}


def summary_problem(s):
    if len(s) > check_help.SUMMARY_MAX:
        return f'longer than {check_help.SUMMARY_MAX} characters'
    if re.search(r'[.!?]\s+\S', s):
        return 'more than one sentence'
    if re.match(r'\s*click here', s, re.I):
        return "starts with 'Click here'"
    if re.search(check_help.KEY_NAME + r'\W*$', s) or re.search(r'\bF\d{1,2}\W*$', s):
        return 'ends with a key name'
    if '\n' in s or '\t' in s:
        return 'more than one line'
    return ''


def title_of(tpl):
    seg = re.sub(r'\[.*\]$', '', gsfhelp.segments(tpl)[-1])
    words = re.sub(r'([a-z0-9])([A-Z])', r'\1 \2', seg).replace('_', ' ').split()
    t = ' '.join(words).lower()
    return t[:1].upper() + t[1:] if t else 'Element'


def file_of(window):
    return re.sub(r'\[.*\]$', '', window) + '.gsfhelp'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--shown', required=True, help="the audit's shown_hints.tsv (before the migration)")
    ap.add_argument('--help-dir', default=os.path.join(SRC, 'help'))
    ap.add_argument('--pot', default=os.path.join(SRC, 'assets', 'i18n', 'gridline.pot'))
    ap.add_argument('--dry-run', action='store_true')
    a = ap.parse_args()
    fixed = {mid for _ctx, mid in gsfhelp.read_pot(a.pot)}
    live = {}
    for i, line in enumerate(open(os.path.join(a.help_dir, 'live_paths.tsv'), encoding='utf-8')):
        cols = line.rstrip('\n').split('\t')
        if i and len(cols) >= 6 and cols[2] == 'item' and cols[5]:
            live[cols[0]] = cols[5]
    shown = collections.defaultdict(set)
    for i, line in enumerate(open(a.shown, encoding='utf-8')):
        cols = line.rstrip('\n').split('\t')
        if i and len(cols) >= 3:
            shown[gsfhelp.template_of(cols[1])].add(cols[2])
    ts = gsfhelp.load_dir(a.help_dir)
    tags = {l.strip() for l in open(os.path.join(a.help_dir, 'tags.txt')) if l.strip() and not l.startswith('#')}
    new = collections.defaultdict(list)
    left = {}
    for tpl in sorted(live):
        hint = live[tpl]
        if gsfhelp.own_topic(ts, tpl) is not None:
            continue
        why = ''
        if hint not in fixed:
            why = 'built at run time (not a fixed text of the code)'
        elif shown.get(tpl) and shown[tpl] != {hint}:
            why = 'its elements show different texts'
        else:
            why = summary_problem(hint)
        if why:
            left[tpl] = why
            continue
        window = gsfhelp.area_of(tpl)
        tag = WINDOW_TAG.get(re.sub(r'\[.*\]$', '', window))
        kind = 'menuRow' if any(s.startswith('menu') for s in gsfhelp.segments(tpl)[1:-1]) else 'control'
        new[file_of(window)].append(
            '--- topic\n'
            f'id: {tpl}\n'
            f'kind: {kind}\n'
            f'title: {title_of(tpl)}\n'
            f'summary: {hint}\n'
            + (f'tags: [{tag}]\n' if tag in tags else '')
            + 'status: draft\n'
            '---\n')
    n = sum(len(v) for v in new.values())
    print(f'{n} hints -> draft topics in {len(new)} files; {len(left)} stay in code (help/hint_baseline.tsv)')
    for why, c in collections.Counter(left.values()).most_common():
        print(f'  {c:4d}  {why}')
    if a.dry_run:
        return 0
    for rel, topics in sorted(new.items()):
        p = os.path.join(a.help_dir, 'windows', rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        old = open(p, encoding='utf-8').read().rstrip('\n') + '\n\n' if os.path.exists(p) else ''
        with open(p, 'w', encoding='utf-8') as f:
            f.write(old + '\n'.join(topics))
    with open(os.path.join(a.help_dir, 'hint_baseline.tsv'), 'w', encoding='utf-8') as f:
        f.write('template\treason (a hint in code without a topic; the list may only shrink)\n')
        for tpl in sorted(left):
            f.write(f'{tpl}\t{left[tpl]}\n')
    return 0


if __name__ == '__main__':
    sys.exit(main())
