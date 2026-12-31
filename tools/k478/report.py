#!/usr/bin/env python3
"""Gridline K-478: the report of a read-only library check (tools/k478/user_check.sh).

  report.py <run folder> <report.md>

Reads what `gridline-app --headless-index` wrote (entries.tsv, run.json, listen.tsv) and writes a Markdown
report: counts, time, CPU and memory; type, one-shot / loop / long counts; agreement with folder and file
names where the name is unambiguous; the 30 largest disagreements (file names only); key and tempo
agreement; the "more like this" lists when there are any. It reads no audio and touches nothing else.
Standard library only; run it with `python3 -I`.
"""
import collections
import json
import os
import re
import sys

# Words in folder and file names that say what a sound is (lower case, digits at the end dropped).
CLASS_WORDS = {
    'kick': {'kick', 'kicks', 'kik', 'bassdrum', 'bd'},
    'snare': {'snare', 'snares', 'snr'},
    'clap': {'clap', 'claps'},
    'hat': {'hat', 'hats', 'hihat', 'hihats', 'hh', 'openhat', 'closedhat'},
    'cymbal': {'cymbal', 'cymbals', 'crash', 'crashes', 'ride', 'rides'},
    'tom': {'tom', 'toms'},
    'perc': {'perc', 'percs', 'percussion', 'shaker', 'shakers', 'conga', 'congas', 'bongo', 'bongos', 'rim', 'rimshot',
             'tambourine', 'tamb', 'cowbell', 'clave', 'claves'},
    '808': {'808', '808s'},
    'bass': {'bass', 'basses', 'bassline', 'basslines', 'reese'},
    'pad': {'pad', 'pads'},
    'lead': {'lead', 'leads'},
    'vocal': {'vocal', 'vocals', 'vox', 'voice', 'voices', 'acapella', 'chant', 'chants'},
    'riser': {'riser', 'risers', 'uplifter', 'uplifters'},
    'fx': {'fx', 'sfx', 'impact', 'impacts', 'downlifter', 'downlifters', 'whoosh'},
    'drums': {'drumloop', 'drumloops', 'break', 'breaks', 'breakbeat', 'breakbeats', 'toploop', 'toploops'},
    'tonal': {'chord', 'chords', 'keys', 'piano', 'melody', 'melodies', 'guitar', 'guitars', 'strings', 'synth', 'arp', 'arps'},
}
BIGRAMS = {('drum', 'loop'): 'drums', ('drum', 'loops'): 'drums', ('top', 'loop'): 'drums', ('top', 'loops'): 'drums',
           ('hi', 'hat'): 'hat', ('hi', 'hats'): 'hat', ('open', 'hat'): 'hat', ('closed', 'hat'): 'hat'}
WORD_CLASS = {w: c for c, ws in CLASS_WORDS.items() for w in ws}


def tokens(text):
    out = []
    for t in re.split(r'[^a-z0-9]+', text.lower()):
        if not t:
            continue
        if t != '808' and t != '808s':
            t = re.sub(r'\d+$', '', t)
        if t:
            out.append(t)
    return out


def classes_in(part):
    t = tokens(part)
    found = {WORD_CLASS[w] for w in t if w in WORD_CLASS}
    for a, b in zip(t, t[1:]):
        if (a, b) in BIGRAMS:
            found.add(BIGRAMS[(a, b)])
    return found


def expected_class(rel_path):
    """The class the name says: the file name first, then each folder outwards; the first part that names
    any class decides, and only when it names exactly one (else the name is ambiguous: None)."""
    parts = rel_path.replace('\\', '/').split('/')
    parts[-1] = os.path.splitext(parts[-1])[0]
    for part in reversed(parts):
        found = classes_in(part)
        if found:
            return next(iter(found)) if len(found) == 1 else None
    return None


MAJOR = [0, 2, 4, 5, 7, 9, 11]
MINOR = [0, 2, 3, 5, 7, 8, 10]


def scale_mask(pc, minor):
    m = 0
    for s in (MINOR if minor else MAJOR):
        m |= 1 << ((pc + s) % 12)
    return m


def fits(key_mask, pc_mask):
    return key_mask != 0 and (pc_mask & ~key_mask & 0xFFF) == 0


def read_tsv(path):
    if not os.path.exists(path):
        return []
    with open(path, encoding='utf-8') as f:
        head = f.readline().rstrip('\n').split('\t')
        return [dict(zip(head, line.rstrip('\n').split('\t'))) for line in f if line.strip()]


def pct(n, d):
    return f'{100.0 * n / d:.1f} %' if d else 'n/a'


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 2
    run, out = argv[1], argv[2]
    rows = read_tsv(os.path.join(run, 'entries.tsv'))
    with open(os.path.join(run, 'run.json'), encoding='utf-8') as f:
        info = json.load(f)
    audio = [r for r in rows if r.get('kind') == 'audio']
    analysed = [r for r in audio if int(r.get('facts', '0') or 0) > 0]
    L = []
    w = L.append
    w('# Gridline library check (K-478)\n')
    w('Read only: the packs were recorded before and after the run and compared (see the end of the script\'s output).')
    w('This report holds numbers and file names only, no audio.\n')
    w('## Run\n')
    w('| | |\n|---|---|')
    w(f"| Files indexed | {info.get('files')} ({info.get('audio')} audio) |")
    w(f"| Analysed for the library's facts | {info.get('analysed')} (waiting: {info.get('waiting')}) |")
    w(f"| File limit reached | {'yes' if info.get('cap_reached') else 'no'} |")
    w(f"| Time | {info.get('wall_seconds', 0):.1f} s wall, {info.get('cpu_seconds', 0):.1f} s CPU |")
    pk = info.get('peak_memory_kb', -1)
    w(f"| Peak memory | {pk / 1024:.0f} MB |" if pk and pk > 0 else '| Peak memory | n/a |')
    w(f"| Index on disk | {info.get('cache_bytes', 0) / 1e6:.2f} MB cache, {info.get('likeness_bytes', 0) / 1e6:.2f} MB likeness |")
    if analysed:
        w(f"| Per analysed file | {1000.0 * info.get('wall_seconds', 0) / len(analysed):.0f} ms wall |")
    w('')

    w('## What it heard\n')
    types = collections.Counter(r.get('type') or r.get('sound') or '(none)' for r in analysed)
    unsure = sum(1 for r in analysed if float(r.get('type_conf') or 0) < 0.5)
    shots = collections.Counter(r.get('shot') or '(none)' for r in analysed)
    w('| Type | Files |\n|---|---|')
    for t, n in types.most_common():
        w(f'| {t} | {n} |')
    w(f'\nUnsure (confidence under 0.5): {unsure} of {len(analysed)} ({pct(unsure, len(analysed))}).\n')
    w('| One-shot / loop / long | Files |\n|---|---|')
    for t, n in shots.most_common():
        w(f'| {t} | {n} |')
    w('')

    w('## Agreement with names\n')
    w('Only files whose name (or nearest naming folder) names exactly one kind count.\n')
    per = collections.defaultdict(lambda: [0, 0])
    confusion = collections.defaultdict(collections.Counter)
    misses = []
    for r in analysed:
        exp = expected_class(r['path'])
        if exp is None:
            continue
        got = r.get('type') or r.get('sound') or ''
        per[exp][1] += 1
        if got == exp:
            per[exp][0] += 1
        else:
            confusion[exp][got or '(none)'] += 1
            misses.append((float(r.get('type_conf') or 0), r['path'], exp, got))
    tot_ok = sum(v[0] for v in per.values())
    tot = sum(v[1] for v in per.values())
    w(f'Overall: {tot_ok} of {tot} ({pct(tot_ok, tot)}).\n')
    w('| Name says | Files | Agree | Most often heard instead |\n|---|---|---|---|')
    for c in sorted(per, key=lambda k: -per[k][1]):
        ok, n = per[c]
        top = ', '.join(f'{k} {v}' for k, v in confusion[c].most_common(2))
        w(f'| {c} | {n} | {pct(ok, n)} | {top} |')
    w('\n### The 30 surest disagreements\n')
    w('| File | Name says | Heard | Confidence |\n|---|---|---|---|')
    for conf, path, exp, got in sorted(misses, key=lambda m: (-m[0], m[1]))[:30]:
        w(f'| {path} | {exp} | {got} | {conf:.2f} |')
    w('')

    w('## Key and tempo\n')
    named_key = [r for r in analysed if int(r.get('key', '-1')) >= 0 and r.get('key_heard') == '0' and int(r.get('pc_mask', '0') or 0)]
    as_is = sum(1 for r in named_key if fits(scale_mask(int(r['key']), r['minor'] == '1'), int(r['pc_mask'])))
    w(f'- Files whose name or loop data states a key, with notes heard: {len(named_key)}. Heard notes fit the stated key '
      f'(or its relative): {as_is} ({pct(as_is, len(named_key))}).')
    heard_key = sum(1 for r in analysed if r.get('key_heard') == '1')
    w(f'- Files whose key came from the audio alone: {heard_key}.')
    named_bpm = [r for r in analysed if float(r.get('bpm') or 0) > 0 and r.get('bpm_heard') == '0']
    def whole_bars(r):
        beats = float(r['seconds']) * float(r['bpm']) / 60.0
        return beats >= 3.9 and abs(beats - 4 * round(beats / 4)) < 0.15
    bars = sum(1 for r in named_bpm if whole_bars(r))
    loops = sum(1 for r in named_bpm if r.get('shot') == 'loop')
    w(f'- Files whose name or loop data states a tempo: {len(named_bpm)}. Whole bars at that tempo: {bars} ({pct(bars, len(named_bpm))}); '
      f'heard as loops: {loops} ({pct(loops, len(named_bpm))}).')
    heard_bpm = sum(1 for r in analysed if r.get('bpm_heard') == '1')
    w(f'- Files whose tempo came from the audio alone: {heard_bpm}.\n')

    listen = read_tsv(os.path.join(run, 'listen.tsv'))
    if listen:
        w('## More like this\n')
        src = collections.OrderedDict()
        for r in listen:
            src.setdefault(r['source'], []).append(r)
        same_type = sum(1 for r in listen if r['neighbour_type'] == r['source_type'])
        same_pack = sum(1 for r in listen if r['same_pack'] == '1')
        w(f'{len(src)} random files, five nearest each. Same type: {pct(same_type, len(listen))}; same pack: {pct(same_pack, len(listen))}. '
          'The paths are in run/listen.tsv to listen to locally.\n')
        for s, ns in src.items():
            w(f'- **{s}** ({ns[0]["source_type"]}): ' + '; '.join(f'{n["neighbour"]} ({n["neighbour_type"]})' for n in ns))
        w('')
    with open(out, 'w', encoding='utf-8') as f:
        f.write('\n'.join(L) + '\n')
    print(f'report: {out} ({len(rows)} files, {tot} with an unambiguous name)')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
