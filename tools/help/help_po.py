#!/usr/bin/env python3
"""Gridline - K-482 H10: the help topics' translations, one catalogue per language.

assets/i18n/help/<code>.po holds the translated help texts of one language, keyed as help.pot keys them: msgctxt is
the topic id, msgid the English (a title, summary, actions, status-line format, keyword line or body paragraph).
The catalogue is sparse: only translated texts are written (help.pot has every text; the app falls back to the
interface catalogue, then to English, for the rest: core/I18n trHelp).

  help_po.py update <code> [--add pairs.json] [--fuzzy]
                                                merge with help.pot: keep translations whose text is still there,
                                                drop the stale ones (and say how many), add pairs [[id, english,
                                                translation], ...] (--fuzzy: marked for review), write in help.pot's
                                                order
  help_po.py check                              every catalogue: placeholders kept ({n} {m} {key} {actions}
                                                {summary} {cmd:..} [[links]] **bold**), no stale entries
  help_po.py stats [--wave F1]                  translated / total per language (a wave: its topics only), and how
                                                many are still fuzzy (shown, but waiting for a native speaker's review)

Exit status: check is 1 when a catalogue has a finding.
"""
import argparse
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import gsfhelp  # noqa: E402

POT = os.path.join(SRC, 'assets', 'i18n', 'help.pot')
DIR = os.path.join(SRC, 'assets', 'i18n', 'help')

# HELP_PLAN 6.4: the waves by topic id prefix
WAVES = {
    'F1': ('type:', 'topBar', 'statusBar', 'transport'),
}

_TOKENS = re.compile(r'\{(?:n|m|key|actions|summary|cmd:[^}]*)\}|\[\[[^\]]*\]\]')


def unquote(s):
    s = s.strip()
    if len(s) < 2 or s[0] != '"' or s[-1] != '"':
        raise ValueError(f'not a quoted string: {s!r}')
    return re.sub(r'\\(.)', lambda m: {'n': '\n', 't': '\t'}.get(m.group(1), m.group(1)), s[1:-1])


def read_po(path, with_flags=False):
    """[(msgctxt or None, msgid, msgstr)] in file order (single- and multi-line strings); the header is left out.
    with_flags: [(msgctxt, msgid, msgstr, fuzzy)]."""
    out = []
    if not os.path.exists(path):
        return out
    ctx, mid, mstr, cur, fuzzy, next_fuzzy = None, None, None, None, False, False

    def flush():
        if mid is not None and mid != '':
            out.append((ctx, mid, mstr or '', fuzzy) if with_flags else (ctx, mid, mstr or ''))
    for raw in open(path, encoding='utf-8'):
        line = raw.rstrip('\n').rstrip('\r')
        s = line.strip()
        if s.startswith('#,'):
            next_fuzzy = next_fuzzy or 'fuzzy' in [w.strip() for w in s[2:].split(',')]
            continue
        if not s or s.startswith('#'):
            continue
        if s.startswith('msgctxt '):
            flush()
            ctx, mid, mstr, cur, fuzzy, next_fuzzy = unquote(s[8:]), None, None, 'ctx', next_fuzzy, False
        elif s.startswith('msgid '):
            if cur != 'ctx':
                flush()
                ctx, fuzzy, next_fuzzy = None, next_fuzzy, False
            mid, mstr, cur = unquote(s[6:]), None, 'id'
        elif s.startswith('msgstr '):
            mstr, cur = unquote(s[7:]), 'str'
        elif s.startswith('"'):
            if cur == 'ctx':
                ctx += unquote(s)
            elif cur == 'id':
                mid += unquote(s)
            elif cur == 'str':
                mstr += unquote(s)
    flush()
    return out


def pot_entries():
    """help.pot's (msgctxt, msgid) in order."""
    return [(c, i) for c, i, _s in read_po(POT)]


def tokens(text):
    return sorted(_TOKENS.findall(text)), text.count('**')


def problems(english, translated):
    out = []
    te, be = tokens(english)
    tt, bt = tokens(translated)
    if te != tt:
        out.append(f'placeholders differ: {te} -> {tt}')
    if bt % 2 or (be > 0) != (bt > 0):
        out.append(f'bold marks: {be} -> {bt}')
    return out


def write_po(path, code, entries):
    lines = [
        f'# Gridline help topics in {code}: written by tools/help/help_po.py (sparse: translated texts only).',
        '# msgctxt is the topic id, as in assets/i18n/help.pot. Missing texts fall back to the interface catalogue,',
        '# then to English. "#, fuzzy" marks a text still waiting for a native speaker\'s review (shown meanwhile).',
        'msgid ""',
        'msgstr ""',
        '"Content-Type: text/plain; charset=UTF-8\\n"',
        f'"Language: {code}\\n"',
        '',
    ]
    for ctx, mid, mstr, fuzzy in entries:
        if fuzzy:
            lines.append('#, fuzzy')
        lines.append('msgctxt "' + gsfhelp.po_escape(ctx) + '"')
        lines.append('msgid "' + gsfhelp.po_escape(mid) + '"')
        lines.append('msgstr "' + gsfhelp.po_escape(mstr) + '"')
        lines.append('')
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines))


def update(code, add=None, fuzzy=False):
    path = os.path.join(DIR, code + '.po')
    have = {(c, i): (s, f) for c, i, s, f in read_po(path, with_flags=True) if s}
    for c, i, s in add or []:
        have[(c, i)] = (s, fuzzy)
    pot = pot_entries()
    keep = [(c, i) + have[(c, i)] for c, i in pot if (c, i) in have]
    stale = len(have) - len(keep)
    write_po(path, code, keep)
    print(f'{code}: {len(keep)} translated ({sum(1 for e in keep if e[3])} fuzzy), {stale} stale dropped -> {os.path.relpath(path, SRC)}')
    return 0


def catalogues():
    if not os.path.isdir(DIR):
        return []
    return sorted(f[:-3] for f in os.listdir(DIR) if f.endswith('.po'))


def check():
    pot = set(pot_entries())
    bad = 0
    for code in catalogues():
        for c, i, s in read_po(os.path.join(DIR, code + '.po')):
            where = f'help/{code}.po [{c}] {i[:50]!r}'
            if (c, i) not in pot:
                print(f'{where}: stale (the English changed or the topic is gone: run update {code})')
                bad += 1
            for p in problems(i, s):
                print(f'{where}: {p}')
                bad += 1
    print(f'{len(catalogues())} help catalogue(s), {bad} finding(s)')
    return 1 if bad else 0


def stats(wave=None):
    pot = pot_entries()
    if wave:
        pre = WAVES[wave]
        pot = [(c, i) for c, i in pot if c.startswith(pre)]
    for code in catalogues():
        entries = read_po(os.path.join(DIR, code + '.po'), with_flags=True)
        have = {(c, i) for c, i, s, _f in entries if s}
        fz = {(c, i) for c, i, s, f in entries if s and f}
        n = sum(1 for e in pot if e in have)
        nf = sum(1 for e in pot if e in fz)
        print(f'{code}\t{n}/{len(pot)}\t{100.0 * n / max(1, len(pot)):.1f} %\t{nf} fuzzy' + (f'\t{wave}' if wave else ''))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    u = sub.add_parser('update')
    u.add_argument('code')
    u.add_argument('--add', help='a JSON list of [topic id, English, translation]')
    u.add_argument('--fuzzy', action='store_true', help='mark the added texts for review')
    sub.add_parser('check')
    s = sub.add_parser('stats')
    s.add_argument('--wave', choices=sorted(WAVES))
    a = ap.parse_args()
    if a.cmd == 'update':
        add = json.load(open(a.add, encoding='utf-8')) if a.add else None
        return update(a.code, add, a.fuzzy)
    if a.cmd == 'check':
        return check()
    return stats(a.wave)


if __name__ == '__main__':
    sys.exit(main())
