#!/usr/bin/env python3
"""K-482 H8: skeleton topics for a plugin's parameters, from the app's own registry.

    python3 -I tools/help/param_skeleton.py --gridline build/gridline gl.comp [gl.eq …] > draft.gsfhelp
    python3 -I tools/help/param_skeleton.py --registry reg.tsv --list               # plugins by topic count

One topic per parameter, or one per {n} template where the registry groups numbered parameters ("Band 1 gain",
"Band 2 gain" -> plugin[gl.eq]/params/band{n}Gain). Each skeleton carries the id, kind, the lowest param index
(help.param) and a title from the parameter's display name. The summary is left as SUMMARY: a person (or an agent
in a review wave) writes it from the code's facts; check_help fails a topic that still has it. Topics that already
exist in help/ are skipped, so the script can be rerun.
"""
import argparse
import collections
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gsfhelp  # noqa: E402

PLACEHOLDER = 'SUMMARY'


def registry_rows(a):
    if a.registry:
        text = open(a.registry, encoding='utf-8').read()
    else:
        text = subprocess.run([a.gridline, 'help-registry'], capture_output=True, text=True, check=True).stdout
    rows = []
    for line in text.splitlines():
        c = line.split('\t')
        if len(c) >= 5 and c[0] == 'param':
            m = re.fullmatch(r'(.+)#(\d+)', c[3])
            if m:
                rows.append((c[1], c[2], m.group(1), int(m.group(2)), c[4]))
    return rows


def title_of(name, numbered, second=False):
    """'Band 3 gain' -> 'Band {n} gain' for a template ('Pad 1 layer 2 on' -> 'Pad {n} layer {m} on' for a {m} one);
    a display name stays as it is otherwise."""
    if second:
        marks = iter(['{n}', '{m}'])
        name = re.sub(r'\d+', lambda _m: next(marks, _m.group(0)), name)
    elif numbered:
        name = re.sub(r'\b\d+\b', '{n}', name, count=1)
    return name[:1].upper() + name[1:]


def topics_for(rows, plugin):
    groups = collections.OrderedDict()  # topic id -> (lowest index, display name)
    for path, tpl, owner, index, name in rows:
        if owner != plugin:
            continue
        tid = tpl or path
        if tid not in groups or index < groups[tid][0]:
            groups[tid] = (index, name)
    return groups


def main():
    here = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    ap = argparse.ArgumentParser()
    ap.add_argument('--gridline', default=os.path.join(here, 'build', 'gridline'))
    ap.add_argument('--registry')
    ap.add_argument('--help-dir', default=os.path.join(here, 'help'))
    ap.add_argument('--list', action='store_true', help='plugins by topic count (missing / all / left to the plugin topic)')
    ap.add_argument('plugins', nargs='*')
    a = ap.parse_args()
    rows = registry_rows(a)
    have = set(gsfhelp.load_dir(a.help_dir).topics) if os.path.isdir(a.help_dir) else set()
    fallback = set()  # help/param_fallback.tsv: left to the plugin's topic on purpose (check_help: help.fallback)
    fb = os.path.join(a.help_dir, 'param_fallback.tsv')
    if os.path.exists(fb):
        fallback = {line.split('\t')[0] for i, line in enumerate(open(fb, encoding='utf-8')) if i and line.strip()}
    if a.list:
        owners = sorted({r[2] for r in rows})
        out = []
        for p in owners:
            g = topics_for(rows, p)
            out.append((sum(1 for t in g if t not in have and t not in fallback), len(g), p, sum(1 for t in g if t in fallback)))
        for missing, total, p, fall in sorted(out, key=lambda x: (-x[1], x[2])):
            print(f'{p}\t{missing}\t{total}' + (f'\t{fall} left to the plugin topic' if fall else ''))
        print(f'total\t{sum(o[0] for o in out)}\t{sum(o[1] for o in out)}\t{sum(o[3] for o in out)} left to plugin topics (help/param_fallback.tsv)')
        return 0
    for plugin in a.plugins:
        for tid, (index, name) in topics_for(rows, plugin).items():
            if tid in have or tid in fallback:
                continue
            print(f'--- topic\nid: {tid}\nkind: pluginParam\nparam: {index}\ntitle: {title_of(name, "{n}" in tid, "{m}" in tid)}\n'
                  f'summary: {PLACEHOLDER}\ntags: [plugins]\nstatus: draft\n---\n')
    return 0


if __name__ == '__main__':
    sys.exit(main())
