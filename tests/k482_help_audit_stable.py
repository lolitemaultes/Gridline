#!/usr/bin/env python3
"""K-482 / K-538: the help audit is repeatable. Two runs in a row on the same build give the same help_coverage.tsv
(what --update copies to help/live_paths.tsv): no hint may carry the run's own temporary folder name, so --update
is quiet when nothing changed. The two runs start together: the second waits for the first's lock on the audit's
fixed folder instead of emptying it under it. The studio screen holds the browser, whose folder rows name a path under the run's
config folder.

Usage: k482_help_audit_stable.py <source dir> <gridline-app> <scratch dir>"""
import difflib, os, shutil, subprocess, sys, time


def main():
    src, app, scratch = sys.argv[1], sys.argv[2], sys.argv[3]
    shutil.rmtree(scratch, ignore_errors=True)
    # Both runs start together: they share the audit's fixed folder, so the second must wait for the first's lock
    # (never emptying the folder under it) and both must finish with the same rows.
    procs = []
    for k in (1, 2):
        out = os.path.join(scratch, f'run{k}')
        procs.append((out, subprocess.Popen([sys.executable, '-I', os.path.join(src, 'tools', 'help', 'help_audit.py'), '--app', app,
                                             '--screens', 'studio', '--out', out], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)))
        time.sleep(1.0)  # (the first takes the lock)
    outs, logs = [], []
    for k, (out, p) in enumerate(procs, 1):
        so, se = p.communicate(timeout=3600)
        logs.append(so + se)
        if p.returncode != 0:
            print(f'not ok 1 - audit run {k} failed (rc {p.returncode})\n{so}\n{se}')
            return 1
        outs.append(open(os.path.join(out, 'help_coverage.tsv'), encoding='utf-8').read().splitlines())
    waited = 'waiting for' in logs[1] and 'waiting for' not in logs[0]
    print(f'{"ok" if waited else "not ok"} 1 - the second audit started together waits for the first one\'s lock')
    fails = 0 if waited else 1
    same = outs[0] == outs[1]
    print(f'{"ok" if same else "not ok"} 2 - two audit runs started together give the same help_coverage.tsv ({len(outs[0])} rows)')
    if not same:
        fails += 1
        for line in list(difflib.unified_diff(outs[0], outs[1], 'run1', 'run2', lineterm='', n=0))[:20]:
            print('#', line)
    leaked = [l.split('\t', 1)[0] for l in outs[0] if 'help_audit_' in l]
    ok = not leaked
    print(f'{"ok" if ok else "not ok"} 3 - no hint names a random temporary folder ({", ".join(leaked[:5])})')
    fails += 0 if ok else 1
    # The notification card is drawn in every run, whatever notices the app had of its own.
    card = [any(l.startswith('notifications/card[') for l in o) for o in outs]
    print(f'{"ok" if all(card) else "not ok"} 4 - both runs show a notification card ({card[0]}, {card[1]})')
    fails += 0 if all(card) else 1
    print('1..4')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
