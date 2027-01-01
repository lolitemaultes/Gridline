#!/usr/bin/env python3
"""Gridline - K-482 H9 (HELP_PLAN 5.7): the in-app Coverage view's numbers (core/HelpCoverage, printed by
`gridline help-coverage <help dir>`) are check_help's (`tools/help/check_help.py --coverage`): per area, the paths,
those with their own topic, a shared one, only their type's, and none.
  usage: k482_help_coverage.py <gridline source dir> <gridline cli>
"""
import os
import subprocess
import sys

src, cli = sys.argv[1], sys.argv[2]
py = subprocess.run([sys.executable, '-I', os.path.join(src, 'tools', 'help', 'check_help.py'), '--gridline', cli, '--coverage'],
                    capture_output=True, text=True)
cc = subprocess.run([cli, 'help-coverage', os.path.join(src, 'help')], capture_output=True, text=True)
fails = 0


def check(cond, msg):
    global fails
    print(('ok - ' if cond else 'not ok - ') + msg)
    fails += 0 if cond else 1


check(cc.returncode == 0, f'gridline help-coverage runs (rc {cc.returncode}: {cc.stderr.strip()[:200]})')
rows_py = py.stdout.strip().splitlines()
rows_cc = cc.stdout.strip().splitlines()
check(len(rows_py) > 10, f'check_help --coverage lists the areas ({len(rows_py) - 1})')
diff = [(a, b) for a, b in zip(rows_py, rows_cc) if a != b]
check(rows_py == rows_cc, f'the same numbers in every area ({len(rows_py)} / {len(rows_cc)} lines; first difference: {diff[:1]})')
print('1..3')
sys.exit(1 if fails else 0)
