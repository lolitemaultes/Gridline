#!/usr/bin/env python3
"""Gridline - K-321: the Track Receipt's fields have their names for a screen reader.
The label stands beside its field; the field takes it as its name, not its grey example text ("auto", "YYYY-MM-DD"). Two
measured-by-hand fields say which use they are for, and the waveform of an original says what it shows. In English and
German, on the results page from top to bottom (with one writer added) and on the files page. With several songs in the list
every field of a song also says which song it is for, the label first ("Fee, Lead vocal").

    python3 k321_receipt_names_app.py <gridline-app> <track_receipt_fixture> <outdir>
"""
import collections
import os
import re
import shutil
import subprocess
import sys

STEP, STEPS = 6, 9  # frames for one place of the list, places


def main(argv):
    app, fixture, out = argv[1:4]
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    subprocess.run([fixture, os.path.join(out, 'proj'), 'entered', os.path.join(out, 'fixcfg')], check=True, capture_output=True, timeout=300)
    project = os.path.join(out, 'proj', 'entered.json')
    fails = 0

    def ok(cond, msg):
        nonlocal fails
        print(('ok   ' if cond else 'FAIL ') + msg)
        fails += 0 if cond else 1

    def run(tag, mode, lang, script, dumps, frames, project=project, most=None, ids=None):
        cfg = os.path.join(out, 'cfg_' + tag)
        os.makedirs(os.path.join(cfg, 'gridline'))
        os.makedirs(os.path.join(cfg, 'home'))
        with open(os.path.join(cfg, 'gridline', 'settings.json'), 'w') as f:
            f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
        with open(os.path.join(cfg, 'in.txt'), 'w') as f:
            f.write('5 toasts clear\n6 a11y tree on\n' + script)
        env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_CONFIG_HOME=cfg, HOME=os.path.join(cfg, 'home'),
                   GRIDLINE_TRACK_RECEIPT_DEMO=mode)
        r = subprocess.run([app, project, '--hidden', '--no-ui-sounds', '--no-update-check', '--fixed-dt', '16', '--size', '1440x1200', '--frames', str(frames),
                            '--lang', lang, '--dev-input', os.path.join(cfg, 'in.txt')], env=env, capture_output=True, text=True, timeout=300)
        with open(os.path.join(out, tag + '.log'), 'w') as f:
            f.write(r.stdout + r.stderr)
        ok(r.returncode == 0, f'{tag}: the app ran ({r.returncode})')
        nodes = {}  # stable id -> (role, name, value), of the receipt's window, over every dump
        for d in dumps:
            if not os.path.exists(d):
                ok(False, f'{tag}: no tree {os.path.basename(d)}')
                continue
            inside, here = False, collections.Counter()
            for line in open(d, encoding='utf-8'):
                c = line.rstrip('\n').split('\t')
                if line.startswith('#') or len(c) < 5: continue
                if c[0] == '1': inside = 'trackreceipt' in c[1].lower() or c[3] in ('Track Receipt', 'Track-Nachweis')
                if inside and c[0] != '1': nodes[c[1]] = (c[2], c[3], c[4])
                if inside and c[2] in ('textField', 'comboBox', 'image'): here[c[3]] += 1
                if ids is not None: ids.update(c[1:2] + [x for x in c[5:] if '/' in x])  # (ids and paths of the whole window)
            if most is not None: most |= here  # (each name's highest count in one picture: an id belongs to another song further down)
        return nodes

    # the same project with its drums from another song (the two uses entered by hand are that song's)
    drums = [n for n in os.listdir(os.path.join(out, 'proj')) if '-Drums-' in n][0]
    other = 'Other Artist-Second Song-Drums--120.00bpm-Am-[Clearance Required].wav'
    shutil.copy(os.path.join(out, 'proj', drums), os.path.join(out, 'proj', other))
    two = os.path.join(out, 'proj', 'two.json')
    with open(project, encoding='utf-8') as f:
        text = f.read()
    with open(two, 'w', encoding='utf-8') as f:
        f.write(text.replace(drums, other))

    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets', 'i18n', 'de.po'), encoding='utf-8') as f:
        rights = re.search(r'^msgid "Rights holders"\nmsgstr "(.+)"$', f.read(), re.M)[1]  # (the catalogue's word: no second copy here)
    words = {'en': dict(Artist='Artist', Title='Title', Category='Category', Used='Used inside', Original='Original', Rights='Rights holders'),
             'de': dict(Artist='Künstler', Title='Titel', Category='Category', Used='Used inside', Original='Original', Rights=rights)}
    for lang, w in words.items():
        script, dumps = '18 receipt scroll 9999\n21 atitem "Add writer"\n22 down 0\n23 up 0\n', []
        for k in range(STEPS):
            at, d = 26 + k * STEP, os.path.join(out, f'results_{lang}_{k}.tsv')
            script += f'{at} receipt scroll {k * 170}\n{at + STEP - 1} a11y tree dump {d}\n'
            dumps.append(d)
        nodes = run('results_' + lang, 'results', lang, script, dumps, 26 + STEPS * STEP + 6)
        kinds = ('textField', 'comboBox', 'image', 'button', 'checkbox', 'toggle', 'radio')
        nameless = [f'{i} {n[0]}' for i, n in nodes.items() if n[0] in kinds + ('unknown',) and not n[1]]
        ok(len(nodes) > 25, f'{lang}: the results page is in the tree ({len(nodes)} parts)')
        ok(not nameless, f'{lang}: every control has a name (without: {nameless})')
        got = collections.Counter(n[1] for n in nodes.values() if n[0] in ('textField', 'comboBox'))
        for name, count in ((w['Artist'], 1), (w['Title'], 2), (w['Category'], 1), ('Share %', 1), ('Fee', 1), (w['Rights'], 1), ('Performer', 1), ('Licensee', 1),
                            ('ISRC', 1), ('Release date', 1), ('Distributor', 1), ('PRO', 1), ('IPI', 1), ('Share of yours %', 1)):
            ok(got[name] == count, f'{lang}: {count} field(s) read "{name}" ({got[name]})')
        used = [n for n in got if n.startswith(w['Used'])]
        ok(len(used) == 2, f'{lang}: the two uses entered by hand say which sound they are for ({used})')
        examples = [n for n in got if re.search(r'auto|YYYY|0:01|Master and publishing', n)]
        ok(not examples, f'{lang}: no field is read by its example text ({examples})')
        waves = [n for n in nodes.values() if n[0] == 'image' and n[1].startswith(w['Original'])]
        ok(len(waves) == 1 and '0:01' in waves[0][2], f'{lang}: the original\'s waveform says what it is and which parts are used ({waves})')
        # two songs
        script, dumps = '', []
        for k in range(2 * STEPS):
            at, d = 26 + k * STEP, os.path.join(out, f'two_{lang}_{k}.tsv')
            script += f'{at} receipt scroll {k * 130}\n{at + STEP - 1} a11y tree dump {d}\n'
            dumps.append(d)
        got, ids = collections.Counter(), set()
        run('two_' + lang, 'results', lang, script, dumps, 26 + 2 * STEPS * STEP + 6, two, got, ids)
        told = [i for i in ids if re.search(r'made.?up|second.?song|other.?artist|test.?artist', i, re.I)]
        ok(len(ids) > 25 and not told, f'{lang}: two songs: no element path holds a song\'s name ({len(ids)} paths, with one: {told[:4]})')
        for song in ('Made Up Song', 'Second Song'):
            for name in (w['Artist'], w['Title'], w['Category'], 'Share %', 'Fee', w['Rights'], w['Original']):
                ok(got[f'{name}, {song}'] == 1, f'{lang}: two songs: one "{name}, {song}" ({got[f"{name}, {song}"]})')
        used = [n for n in got if n.startswith(w['Used'])]
        ok(len(used) == 2 and all(n.endswith(', Second Song') for n in used), f'{lang}: two songs: the uses entered by hand say their song ({used})')
        ok(got[w['Title']] == 1 and got['ISRC'] == 1, f'{lang}: two songs: the release\'s own fields keep their plain names ({got[w["Title"]]}, {got["ISRC"]})')
        d = os.path.join(out, f'files_{lang}.tsv')
        nodes = run('files_' + lang, 'picker', lang, f'34 a11y tree dump {d}\n', [d], 40)
        nameless = [f'{i} {n[0]}' for i, n in nodes.items() if n[0] in kinds + ('unknown',) and not n[1]]
        ok(len(nodes) > 5 and not nameless, f'{lang}: every control of the files page has a name ({len(nodes)} parts, without: {nameless})')
    print(f'{fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
