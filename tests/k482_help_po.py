#!/usr/bin/env python3
"""Gridline - K-482 H10: the help topics' translations.

- help.pot holds every topic text (title, summary, actions, status-line format, keyword line, body paragraph),
  keyed by topic id, and nothing else;
- every language's help catalogue (assets/i18n/help/<code>.po) keeps its placeholders and has no stale entries
  (tools/help/help_po.py check);
- the German pilot covers the whole F1 wave (type topics, top bar, transport, status bar: HELP_PLAN 6.4).
  usage: k482_help_po.py <gridline source dir>
"""
import os
import subprocess
import sys

src = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(src, 'tools', 'help'))
import gsfhelp  # noqa: E402
import help_po  # noqa: E402

fails = 0


def check(cond, msg):
    global fails
    print(('ok - ' if cond else 'not ok - ') + msg)
    if not cond:
        fails += 1


ts = gsfhelp.load_dir(os.path.join(src, 'help'))
want = set()
for tid in ts.order:
    for s in ts.topics[tid].strings():
        want.add((tid, s))
pot = set(help_po.pot_entries())
check(want == pot, f'help.pot holds every topic text and nothing else ({len(want)} texts; {len(want - pot)} missing, {len(pot - want)} extra)')

tool = os.path.join(src, 'tools', 'help', 'help_po.py')
r = subprocess.run([sys.executable, '-I', tool, 'check'], capture_output=True, text=True)
check(r.returncode == 0, 'the help catalogues keep their placeholders and have no stale entries: ' + r.stdout.strip().splitlines()[-1])

check('de' in help_po.catalogues(), 'a German help catalogue (the pilot)')
f1 = [(c, i) for c, i in sorted(pot) if c.startswith(help_po.WAVES['F1'])]
have = {(c, i) for c, i, s in help_po.read_po(os.path.join(help_po.DIR, 'de.po')) if s}
missing = [e for e in f1 if e not in have]
check(f1 and not missing, f'German covers the F1 wave ({len(f1) - len(missing)}/{len(f1)}; first missing: {missing[:1]})')

# the checker finds a lost placeholder and a dropped bold mark
check(help_po.problems('Metronome ({key})', 'Metronom') != [], 'a lost {key} is found')
check(help_po.problems('hold **Shift**', 'mit Umschalt') != [], 'a dropped bold mark is found')
check(help_po.problems('Band {n} gain', 'Band {n} Verstärkung') == [], 'kept placeholders pass')

print('1..' + str(7))
sys.exit(1 if fails else 0)
