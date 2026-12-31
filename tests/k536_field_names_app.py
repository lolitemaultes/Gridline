#!/usr/bin/env python3
"""Gridline - K-536: the names of a row of value fields stay clear of their values in every language (Transient Split's
bottom row: "Mezcla", "Ganancia", "Mixage" and "Scinder" ran into their numbers).

The draw log ("togglelog fit") lists each value field with "ok" or "cut": name, value, both margins and 6 px between.

    python3 k536_field_names_app.py <gridline-app> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys

TYPES = {'gl.transplit': 5}  # editor, its number of value fields
LANGS = ['en', 'de', 'es', 'fr', 'ja', 'pt_BR']


def main(argv):
    app, out = argv[1], argv[2]
    shutil.rmtree(out, ignore_errors=True)
    fails = 0
    for ty, n in TYPES.items():
        for lang in LANGS:
            d = os.path.join(out, f'{ty}-{lang}')
            os.makedirs(os.path.join(d, 'cfg', 'gridline'))
            os.makedirs(os.path.join(d, 'home'))
            keys = os.path.join(d, 'keys.txt')
            with open(keys, 'w') as f:
                f.write('30 togglelog fit\n34 quit discard\n')
            env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_LANG=lang,
                       GRIDLINE_CONFIG_HOME=os.path.join(d, 'cfg'), HOME=os.path.join(d, 'home'))
            r = subprocess.run([app, '--hidden', '--no-ui-sounds', '--no-update-check', '--size', '1440x900', '--frames', '60',
                                '--plugin', ty, '--dev-input', keys], env=env, capture_output=True, text=True, timeout=300)
            fits = re.findall(r'  fit value field "([^"]*)" (ok|cut)', r.stdout + r.stderr)
            cut = [name for name, how in fits if how == 'cut']
            ok = r.returncode == 0 and len(fits) == n and not cut
            print(f'{"ok  " if ok else "FAIL"} {ty} {lang}: {", ".join(name for name, _ in fits)}' + (f'; cut: {", ".join(cut)}' if cut else ''))
            fails += 0 if ok else 1
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
