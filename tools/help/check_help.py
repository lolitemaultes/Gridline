#!/usr/bin/env python3
"""Gridline - checks the help topics against the app (K-482 H3, HELP_PLAN §4.4).

    python3 -I tools/help/check_help.py --gridline build/gridline            # the repo's help/ tree
    python3 -I tools/help/check_help.py --gridline build/gridline --write-baseline
    python3 -I tools/help/check_help.py ... --list-missing                   # every path without its own topic

Registered paths come from `gridline help-registry` (windows, bars, plugins, params, commands, settings; or
--registry <tsv>) and from help/live_paths.tsv (element templates seen in the running app, written by
tools/help/help_audit.py --update). Exit 1 on any finding.

Rules: help.parse, help.duplicate, help.missing (no baseline file) / help.ratchet, help.fallback (a rise above
help/baseline.tsv), help.orphan, help.summary, help.hintDrift, help.param, help.cmd, help.link, help.vocab,
help.cleanroom, help.i18n, help.title, help.hintRuntime, help.hintBaselineDead, help.type, help.typeLive.
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gsfhelp  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(os.path.dirname(HERE))
KEY_NAME = r'(?:(?:Ctrl|Control|Shift|Alt|Option|Cmd|Command|Super|Meta)\s*\+\s*)+[A-Za-z0-9]+'
SUMMARY_MAX = 90


class Registry:
    def __init__(self):
        self.paths = {}          # path -> kind
        self.templates = {}      # param {n} template -> [(index, path)]
        self.params = {}         # param path -> (plugin type, index)
        self.commands = set()
        self.live = {}           # template -> (kind, hint)
        self.texts = {}          # template -> distinct hint texts its elements showed (help_audit; 2+ = built at run time)
        self.types = {}          # H7: template -> the control type the library widget tagged it with (help_audit)
        self.parts = set()       # every prefix of a live template (parts and windows)

    def registered(self, tid):
        return (tid in self.paths or tid in self.templates or tid in self.live or tid in self.parts
                or gsfhelp.template_of(tid) in self.live or gsfhelp.template_of(tid) in self.parts)


def load_registry(a):
    reg = Registry()
    if a.registry:
        text = open(a.registry, encoding='utf-8').read()
    else:
        text = subprocess.run([a.gridline, 'help-registry'], capture_output=True, text=True, check=True).stdout
    for line in text.splitlines():
        cols = line.split('\t')
        if len(cols) < 4:
            continue
        kind, path, tpl, source = cols[0], cols[1], cols[2], cols[3]
        reg.paths[path] = kind
        if kind == 'command':
            reg.commands.add(source)
        if kind == 'param':
            m = re.fullmatch(r'(.+)#(\d+)', source)
            if m:
                reg.params[path] = (m.group(1), int(m.group(2)))
                if tpl:
                    reg.templates.setdefault(tpl, []).append((int(m.group(2)), path))
    live = a.live_paths or os.path.join(a.help_dir, 'live_paths.tsv')
    if os.path.exists(live):
        for i, line in enumerate(open(live, encoding='utf-8')):
            cols = line.rstrip('\n').split('\t')
            if i == 0 or len(cols) < 3:
                continue
            reg.live[cols[0]] = (cols[2], cols[5] if len(cols) > 5 else '')
            reg.texts[cols[0]] = int(cols[6]) if len(cols) > 6 and cols[6].isdigit() else 0
            if len(cols) > 7 and cols[7]:
                reg.types[cols[0]] = cols[7]
            segs = gsfhelp.segments(cols[0])
            for n in range(1, len(segs)):
                reg.parts.add('/'.join(segs[:n]))
    return reg


def doc_anchors(docs_dir, rel):
    p = os.path.join(docs_dir, rel)
    if not os.path.exists(p):
        return None
    out = set()
    for line in open(p, encoding='utf-8'):
        m = re.match(r'#{1,6}\s+(.*)', line)
        if m:
            slug = re.sub(r'[^\w\- ]', '', m.group(1).strip().lower()).replace(' ', '-')
            out.add(slug)
    return out


def words(text):
    return re.findall(r"[a-z0-9]+(?:[-'][a-z0-9]+)*", text.lower())


def deny_hit(text, deny):
    w = words(text)
    for n in range(1, 13):  # phrases of up to 12 words (cleanroom_hashes.py)
        for i in range(len(w) - n + 1):
            if hashlib.sha256(' '.join(w[i:i + n]).encode()).hexdigest() in deny:
                return True
    return False


# help.issue: lines that describe something not working yet, and the tracked item they must name
ISSUE_LINE = re.compile(r'\b((?:Currently\b|Not used(?: yet)?:)[^.]*\.)')
ISSUE_ID = re.compile(r'^K-\d+/[a-z0-9][a-z0-9-]*$')


def check(a):
    findings = []

    def add(rule, t, msg, tid=None):
        findings.append({'rule': rule, 'file': t.file if t else '', 'line': t.line if t else 0,
                         'id': tid if tid is not None else (t.id if t else ''), 'message': msg})

    ts = gsfhelp.load_dir(a.help_dir) if os.path.isdir(a.help_dir) else gsfhelp.TopicSet()
    for rule, file, line, tid, msg in ts.errors:
        findings.append({'rule': rule, 'file': file, 'line': line, 'id': tid, 'message': msg})
    if any(f['rule'] == 'help.parse' for f in findings):
        return findings, {}, ts  # a tree that does not parse is not checked further
    issues = []  # help.issue: (the --issues list)
    reg = load_registry(a)
    words_file = os.path.join(a.help_dir, 'title_words.txt')
    title_words = None
    if os.path.exists(words_file):
        title_words = {ln.strip().lower() for ln in open(words_file, encoding='utf-8') if ln.strip() and not ln.startswith('#')}
    labels_file = os.path.join(a.help_dir, 'title_labels.tsv')
    title_labels = set()
    if os.path.exists(labels_file):
        title_labels = {ln.split('\t')[0] for i, ln in enumerate(open(labels_file, encoding='utf-8')) if i and ln.strip()}
    # help.type (H7): the control types the code knows (src/core/GsfTypes.h, between its markers)
    types_file = a.types or os.path.join(SRC, 'src', 'core', 'GsfTypes.h')
    known_types = None
    if os.path.exists(types_file):
        tx = open(types_file, encoding='utf-8').read()
        m = re.search(r'gsf-types-begin(.*?)gsf-types-end', tx, re.S)
        if m:
            known_types = set(re.findall(r'"([^"]+)"', m.group(1)))
    tags_file = os.path.join(a.help_dir, 'tags.txt')
    tags = {l.strip() for l in open(tags_file, encoding='utf-8') if l.strip() and not l.startswith('#')} if os.path.exists(tags_file) else set()
    deny_file = os.path.join(a.help_dir, 'cleanroom.sha256')
    deny = {l.strip() for l in open(deny_file) if re.fullmatch(r'[0-9a-f]{64}', l.strip())} if os.path.exists(deny_file) else set()
    pot = gsfhelp.read_pot(a.pot)
    # the code's fixed texts (gridline.pot): a topic marked "hint: runtime" must not have one of these as its hint
    code_pot = a.code_pot or os.path.join(os.path.dirname(a.pot), 'gridline.pot')
    fixed = {mid for _ctx, mid in gsfhelp.read_pot(code_pot)} if os.path.exists(code_pot) else set()
    anchors = {}

    def known(path):
        return reg.registered(path) or path in ts.topics or gsfhelp.template_of(path) in ts.topics

    for tid in ts.order:
        t = ts.topics[tid]
        kind = t.get('kind')
        # help.type (H7): a topic's type, and a type topic's own id, are in the code's table
        if known_types is not None:
            ty = t.get('type')
            if ty and ty not in known_types:  # (a type with no topic is help.link's finding)
                add('help.type', t, f"type '{ty}' is not a control type of src/core/GsfTypes.h")
            if tid.startswith('type:') and tid[5:] not in known_types:
                add('help.type', t, f"'{tid[5:]}' is not a control type of src/core/GsfTypes.h")
        # help.typeLive (H7 tagging): the topic's type is the one the library widget tagged its element with
        if t.get('type') and reg.types.get(tid) and reg.types[tid] != t.get('type'):
            add('help.typeLive', t, f"type '{t.get('type')}', but the app draws this element as '{reg.types[tid]}' (live_paths.tsv)")
        # help.title (H7): words a person reads, never a code id ("Addtrack", "Barsdn") or a bare letter ("A")
        title = t.get('title', '')
        if title_words is not None:
            bare = title.replace('{n}', '').replace('{m}', '').strip()
            if len(bare) <= 2 and tid not in title_labels:
                add('help.title', t, f"title '{title}' has two characters or fewer (help/title_labels.tsv lists the true labels)")
            unknown = sorted({w for w in re.findall(r"[A-Za-z][A-Za-z']*", bare) if w.lower() not in title_words})
            if unknown:
                add('help.title', t, f"title '{title}': {', '.join(unknown)} not in help/title_words.txt (a code id? write it as words)")
        # help.summary
        s = t.get('summary', '')
        if not s:
            add('help.summary', t, 'no summary')
        elif s.strip() == 'SUMMARY':  # H8: a param_skeleton.py placeholder never written
            add('help.summary', t, 'still the skeleton placeholder (write the summary from the code facts)')
        else:
            if len(s) > SUMMARY_MAX:
                add('help.summary', t, f'{len(s)} characters (at most {SUMMARY_MAX})')
            if re.search(r'[.!?]\s+\S', s):
                add('help.summary', t, 'more than one sentence')
            if re.match(r'\s*click here', s, re.I):
                add('help.summary', t, "starts with 'Click here'")
            if re.search(KEY_NAME + r'\W*$', s) or re.search(r'\bF\d{1,2}\W*$', s):
                add('help.summary', t, 'ends with a key name (keys come from {cmd:id})')
        # help.orphan / help.param
        if kind not in ('type', 'block'):
            if '{n}' in tid:
                if tid not in reg.templates:
                    add('help.orphan', t, 'no numbered parameters match this template')
            elif not reg.registered(tid):
                add('help.orphan', t, 'no registered path or template (renamed or removed?)')
        if kind == 'pluginParam':
            p = t.get('param')
            copies = reg.templates.get(tid) or ([(reg.params[tid][1], tid)] if tid in reg.params else [])
            if p is None:
                add('help.param', t, 'no param index')
            elif copies and p != min(c[0] for c in copies):
                add('help.param', t, f'param {p} is not this parameter (index {min(c[0] for c in copies)})')
        # help.cmd
        for c in t.get('commands', []):
            if c not in reg.commands:
                add('help.cmd', t, f"unknown command '{c}'")
        text = t.get('title', '') + '\n' + t.body
        for c in re.findall(r'\{cmd:([^}]+)\}', text):
            if c not in reg.commands:
                add('help.cmd', t, f"unknown command '{{cmd:{c}}}'")
        if re.search(KEY_NAME, re.sub(r'\{cmd:[^}]+\}', '', text)):
            add('help.cmd', t, 'names a key in text: use {cmd:id}')
        # help.issue: a "Currently ..." / "Not used:" line names the tracked item it points to, so it goes when that is fixed
        said = ISSUE_LINE.findall(t.get('summary', '') + '\n' + t.body.replace('\n', ' '))
        issue = t.get('issue', '')
        if said and not issue:
            add('help.issue', t, f"'{said[0][:60]}' names no tracked item: add issue: K-<n>/<slug>")
        elif issue and not ISSUE_ID.match(issue):
            add('help.issue', t, f"issue '{issue}' is not K-<n>/<slug> (lower case, digits, hyphens)")
        elif issue and not said:
            add('help.issue', t, f"issue {issue} but no 'Currently' or 'Not used:' line (fixed? remove the issue)")
        for line in said:
            issues.append({'issue': issue, 'area': gsfhelp.area_of(tid), 'topic': tid, 'line': line})
        # help.link
        for r in t.get('related', []):
            if not known(r):
                add('help.link', t, f"related '{r}' is no path or topic")
        for r in re.findall(r'\[\[([^\]]+(?:\][^\]]*)*?)\]\]', t.body):
            if not known(r):
                add('help.link', t, f"[[{r}]] is no path or topic")
        for see in t.get('see', []):
            m = re.fullmatch(r'docs/([^#]+)(?:#(.+))?', see)
            if not m:
                add('help.link', t, f"see '{see}' is not docs/<page>.md#anchor")
                continue
            if m.group(1) not in anchors:
                anchors[m.group(1)] = doc_anchors(a.docs, m.group(1))
            got = anchors[m.group(1)]
            if got is None or (m.group(2) and m.group(2) not in got):
                add('help.link', t, f"see '{see}' does not exist")
        if t.get('type') and ('type:' + t.get('type')) not in ts.topics:
            add('help.link', t, f"type '{t.get('type')}' has no type:{t.get('type')} topic")
        # help.vocab
        for tag in t.get('tags', []):
            if tag not in tags:
                add('help.vocab', t, f"tag '{tag}' is not in help/tags.txt")
        for k in t.get('keywords', []):
            if k != k.lower():
                add('help.vocab', t, f"keyword '{k}' is not lowercase")
        # help.cleanroom
        if deny and deny_hit('\n'.join([t.get('title', ''), s, ' '.join(t.get('keywords', [])), t.body]), deny):
            add('help.cleanroom', t, 'text on the clean-room deny list')
        # help.i18n
        missing_i18n = [x for x in t.strings() if (tid, x) not in pot]
        if missing_i18n:
            add('help.i18n', t, f"{len(missing_i18n)} string(s) not in the help catalogue: run python3 tools/i18n_extract.py")
        # help.hintDrift: the hint still in code differs from the topic's summary
        live = reg.live.get(tid)
        marker = str(t.get('hint', '') or '')
        if marker:
            # help.hintRuntime (H7): "hint: runtime (why)" keeps the element's own hover hint, built at run time; the
            # marker needs its reason and may not hide a fixed text of the code (that one would be real drift)
            mr = re.fullmatch(r'runtime\s*\(\s*(\S.*?)\s*\)', marker)
            why = mr.group(1) if mr else ''
            seen = live[1] if live else ''
            if not mr:
                add('help.hintRuntime', t, f"hint '{marker}': write it as 'runtime (why the hint is built at run time)'")
            elif why == 'no hint in code':
                # (the element shows no hint today: the topic keeps it that way; the audit must agree)
                if seen:
                    add('help.hintRuntime', t, f"marked 'no hint in code', but the element shows '{seen}'")
            elif why.startswith('state:'):
                # "state: Mute/Unmute": the hint is one of a few fixed texts by state; each must be a text of the code and
                # the audit must have seen one of them
                states = [x.strip() for x in why[6:].split('/') if x.strip()]
                bad = [x for x in states if x not in fixed]
                if len(states) < 2 or bad:
                    add('help.hintRuntime', t, f"marked '{why}': name two or more states, each a fixed text of the code" + (f" (not: {', '.join(bad)})" if bad else ''))
                elif seen and seen not in states:
                    add('help.hintRuntime', t, f"marked '{why}', but the element shows '{seen}'")
            elif live and live[1] and live[1] in fixed and reg.texts.get(tid, 0) < 2:
                # (its elements showing two or more texts is the proof the hint is built: a name that is also a
                # fixed text of the code, "Snare", is a coincidence of the song's data)
                add('help.hintRuntime', t, f"marked runtime, but its hint '{live[1]}' is a fixed text of the code "
                                           f"and its elements showed {reg.texts.get(tid, 0)} different text(s) (2 or more prove it built)")
        elif t.get('actions') or t.get('statusline'):
            # H7 wave 3: the status line is composed (summary, actions, the bound key); the code's hint must be that
            # line ({key} stands for whatever key the default keymap binds)
            acts, fmt = str(t.get('actions', '') or ''), str(t.get('statusline', '') or '') or '{summary} ({actions})'
            if '{actions}' in fmt and not acts:
                add('help.hintDrift', t, "its statusline uses {actions} but the topic has none")
            if acts and s and s.lower().rstrip('.') in acts.lower():
                add('help.hintDrift', t, "its actions repeat the summary")
            pat = re.escape(fmt).replace(re.escape('{summary}'), re.escape(s)).replace(re.escape('{actions}'), re.escape(acts))
            pat = pat.replace(re.escape('{key}'), r'[^()]+?')
            if '{key}' in fmt and not t.get('commands'):
                add('help.hintDrift', t, "its statusline shows {key} but the topic names no command")
            if live and live[1] and not re.fullmatch(pat, live[1]):
                add('help.hintDrift', t, f"code hint '{live[1]}' differs from the composed line '{fmt}'")
        elif live and live[1] and s and live[1] != s:
            add('help.hintDrift', t, f"code hint '{live[1]}' differs from the summary")
    # help.fallback (H8): parameters left to their plugin's topic on purpose: registered paths, each with a reason
    fb_file = os.path.join(a.help_dir, 'param_fallback.tsv')
    if os.path.exists(fb_file):
        for i, line in enumerate(open(fb_file, encoding='utf-8')):
            if not i or not line.strip() or line.startswith('#'):
                continue
            path, _, why = line.rstrip('\n').partition('\t')
            where = {'rule': 'help.fallback', 'file': 'param_fallback.tsv', 'line': i + 1, 'id': path}
            if path not in reg.params:
                findings.append(dict(where, message='not a registered parameter path'))
            elif not why.strip():
                findings.append(dict(where, message='no reason given'))
    # #52: a window's parameter control (fxEditor[...]/params/x, channelSettings[...]/params/x) has no topic of its
    # own: F1 and the status line show its plugin's parameter topic (pluginParamAlias). A live template does not say
    # which plugin it showed, so it is covered when a plugin of the registry has that parameter, with a topic.
    plugin_types = sorted({p[len('plugin['):p.index(']')] for p in reg.paths if p.startswith('plugin[')})

    def covered(p):
        if gsfhelp.own_topic(ts, p) is not None:
            return True
        if p.startswith('plugin[') or '/params/' not in p:
            return False
        for ty in plugin_types:
            alias = gsfhelp.plugin_param_alias(p, ty)
            key = alias.rfind('[')
            if alias.endswith(']') and key > alias.rfind('/'):  # an option of the parameter: the parameter's topic
                alias = alias[:key]
            if alias in reg.paths and gsfhelp.own_topic(ts, alias) is not None:
                return True
        return False

    # help.hintDrift (H4): a hint in code with no topic of its own must be on help/hint_baseline.tsv
    hb_file = os.path.join(a.help_dir, 'hint_baseline.tsv')
    hint_base = {}
    if os.path.exists(hb_file):
        for i, line in enumerate(open(hb_file, encoding='utf-8')):
            if i and line.strip():
                tpl, _, why = line.rstrip('\n').partition('\t')
                hint_base[tpl] = why
    # A hint is covered by a topic: its own, or for a window's parameter control its plugin's parameter topic (the
    # step help.missing takes, an option going to its parameter's); an option of any control ("<path>[#option:*]",
    # one button of its pair) by its control's own topic. Never by another entry of the baseline.
    def option_of(tpl):
        return tpl[:-len('[#option:*]')] if tpl.endswith('[#option:*]') else None

    def hint_covered(tpl):
        return covered(tpl) or bool(option_of(tpl) and gsfhelp.own_topic(ts, option_of(tpl)) is not None)
    no_topic = sorted(tpl for tpl, (k, hint) in reg.live.items() if k != 'container' and hint and not hint_covered(tpl))
    if a.write_baseline:
        with open(hb_file, 'w', encoding='utf-8') as f:
            f.write('template\treason (a hint in code without a topic; the list may only shrink)\n')
            for tpl in no_topic:
                f.write(f"{tpl}\t{hint_base.get(tpl) or 'no topic yet'}\n")
        hint_base = {t: '' for t in no_topic}
    # help.hintBaselineDead: an entry a topic now covers is no exemption any more; take it out (the list only shrinks)
    for tpl in sorted(hint_base):
        if hint_covered(tpl):
            findings.append({'rule': 'help.hintBaselineDead', 'file': 'hint_baseline.tsv', 'line': 0, 'id': tpl,
                             'message': 'a topic covers it now: take it out of help/hint_baseline.tsv'})
    for tpl in no_topic:
        hint = reg.live[tpl][1]
        if tpl not in hint_base:
            findings.append({'rule': 'help.hintDrift', 'file': 'live_paths.tsv', 'line': 0, 'id': tpl,
                             'message': f"the code's hint '{hint}' has no topic (write one, or list it in help/hint_baseline.tsv)"})
    # help.missing / help.ratchet
    targets = set(reg.paths) | {tpl for tpl, (k, _h) in reg.live.items() if k != 'container'}
    missing = sorted(p for p in targets if not covered(p))
    # H9 (HELP_PLAN 5.7): per area, how each path is covered: its own exact topic, a template (or numbered, or its
    # plugin's) topic, only its control type's topic, or nothing. The in-app Coverage view gives the same numbers
    # (core/HelpCoverage, `gridline help-coverage`).
    cover = {}
    for p in targets:
        row = cover.setdefault(gsfhelp.area_of(p), [0, 0, 0, 0, 0])
        row[0] += 1
        if p in ts.topics:
            row[1] += 1
        elif covered(p):
            row[2] += 1
        elif reg.types.get(p) and ('type:' + reg.types[p]) in ts.topics:
            row[3] += 1
        else:
            row[4] += 1
    counts = {}
    for p in missing:
        counts[gsfhelp.area_of(p)] = counts.get(gsfhelp.area_of(p), 0) + 1
    base_file = a.baseline or os.path.join(a.help_dir, 'baseline.tsv')
    if a.write_baseline:
        with open(base_file, 'w', encoding='utf-8') as f:
            f.write('area\tmissing\n')
            for area in sorted(counts):
                f.write(f'{area}\t{counts[area]}\n')
    elif not os.path.exists(base_file):
        for p in missing:
            findings.append({'rule': 'help.missing', 'file': '', 'line': 0, 'id': p, 'message': 'no topic of its own'})
    else:
        base = {}
        for i, line in enumerate(open(base_file, encoding='utf-8')):
            cols = line.rstrip('\n').split('\t')
            if i and len(cols) == 2 and cols[1].isdigit():
                base[cols[0]] = int(cols[1])
        for area in sorted(counts):
            if counts[area] > base.get(area, 0):
                findings.append({'rule': 'help.ratchet', 'file': 'baseline.tsv', 'line': 0, 'id': area,
                                 'message': f'{counts[area]} paths without a topic (baseline {base.get(area, 0)})'})
    return findings, {'missing': missing, 'counts': counts, 'coverage': cover, 'issues': issues}, ts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--help-dir', default=os.path.join(SRC, 'help'))
    ap.add_argument('--registry', help='a help-registry TSV (else run --gridline help-registry)')
    ap.add_argument('--gridline', default=os.path.join(SRC, 'build', 'gridline'))
    ap.add_argument('--live-paths')
    ap.add_argument('--docs', default=os.path.join(SRC, 'docs'))
    ap.add_argument('--pot', default=os.path.join(SRC, 'assets', 'i18n', 'help.pot'))
    ap.add_argument('--types', default=None, help="the control types table (default: src/core/GsfTypes.h)")
    ap.add_argument('--code-pot', default=None, help="the code's catalogue (default: gridline.pot beside --pot)")
    ap.add_argument('--baseline')
    ap.add_argument('--write-baseline', action='store_true')
    ap.add_argument('--list-missing', action='store_true')
    ap.add_argument('--json', action='store_true')
    ap.add_argument('--issues', action='store_true', help='the "Currently ..." / "Not used:" lines with their tracked item, by area (TSV)')
    ap.add_argument('--coverage', action='store_true', help='per area: paths, own, template, type only, missing (TSV)')
    a = ap.parse_args()
    findings, info, ts = check(a)
    if a.coverage:
        print('area\tpaths\town\ttemplate\ttype only\tmissing')
        for area, row in sorted(info.get('coverage', {}).items()):
            print(area + '\t' + '\t'.join(str(v) for v in row))
        return 1 if findings else 0
    if a.issues:  # the "Currently" / "Not used" lines by plugin or area, for the fixer track
        rows = sorted(info.get('issues', []), key=lambda r: (r['area'], r['issue'], r['topic']))
        if a.json:
            print(json.dumps({'issues': rows, 'findings': findings}, indent=1))
        else:
            print('area\tissue\ttopic\tline')
            for r in rows:
                print(f"{r['area']}\t{r['issue'] or '-'}\t{r['topic']}\t{r['line']}")
        return 1 if findings else 0
    if a.json:
        print(json.dumps({'findings': findings, 'topics': len(ts.order), 'missing': len(info.get('missing', []))}, indent=1))
    else:
        for f in findings:
            where = f"{f['file']}:{f['line']}" if f['file'] else '-'
            print(f"{f['rule']}\t{where}\t{f['id']}\t{f['message']}")
        if a.list_missing:
            for p in info.get('missing', []):
                print('missing\t' + p)
        print(f"{len(ts.order)} topics, {len(info.get('missing', []))} paths without a topic of their own, "
              f"{len(findings)} finding(s)" + (' (baseline written)' if a.write_baseline else ''))
    return 1 if findings else 0


if __name__ == '__main__':
    sys.exit(main())
