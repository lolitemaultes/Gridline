#!/usr/bin/env python3
"""Gridline K-478 L6: a dry run of the user's read-only library check (tools/k478/user_check.sh) on a generated
folder: the script and `gridline-app --headless-index` write nothing outside their --out folder (the whole
sandbox around it, the packs, a folder a link points to and the runner's home are the same before and after),
the report and the index's files are there, --out inside the packs (or around them) is refused before anything
is written, and an app that changes a sample makes the script print FAIL and exit 1.

  k478_user_check.py <gridline-app> <scratch dir>
"""
import hashlib
import math
import os
import random
import shutil
import struct
import subprocess
import sys
import wave

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(os.path.dirname(HERE), 'tools', 'k478', 'user_check.sh')
failures = 0


def check(ok, what):
    global failures
    print(('ok - ' if ok else 'not ok - ') + what)
    if not ok:
        failures += 1


def write_wav(path, samples, rate=44100):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(b''.join(struct.pack('<h', int(max(-1.0, min(1.0, s)) * 32000)) for s in samples))


def kick(rate=44100, secs=0.4):
    out, ph = [], 0.0
    for i in range(int(rate * secs)):
        t = i / rate
        ph += 2 * math.pi * (50 + 110 * math.exp(-t * 30)) / rate
        out.append(math.sin(ph) * math.exp(-t * 8))
    return out


def hat(rate=44100, secs=0.12, seed=1):
    r = random.Random(seed)
    return [(r.random() * 2 - 1) * math.exp(-i / rate * 40) * 0.6 for i in range(int(rate * secs))]


def drum_loop(bpm=120, bars=2, rate=44100):
    n = int(rate * 60.0 / bpm * 4 * bars)
    out = [0.0] * n
    k, h = kick(rate), hat(rate)
    step = int(rate * 60.0 / bpm / 2)
    for i in range(0, n, step):
        src = k if (i // step) % 4 == 0 else h
        for j, s in enumerate(src):
            if i + j < n:
                out[i + j] += s * 0.7
    return out


def chord(notes, secs=2.0, rate=44100):
    fs = [440.0 * 2 ** ((m - 69) / 12.0) for m in notes]
    return [sum(math.sin(2 * math.pi * f * i / rate) for f in fs) / len(fs) * 0.5 * min(1.0, i / 400.0) for i in range(int(rate * secs))]


def tree(root, skip=None):
    """Every file and link under root (skip: a folder left out): path -> (size, mtime ns, sha256 or link target)."""
    out = {}
    for dp, dns, fns in os.walk(root, followlinks=False):
        if skip and os.path.realpath(dp).startswith(os.path.realpath(skip)):
            dns[:] = []
            continue
        dns[:] = [d for d in dns if not (skip and os.path.realpath(os.path.join(dp, d)) == os.path.realpath(skip))]
        for n in fns + [d for d in dns if os.path.islink(os.path.join(dp, d))]:
            p = os.path.join(dp, n)
            st = os.lstat(p)
            if os.path.islink(p):
                out[os.path.relpath(p, root)] = (st.st_size, st.st_mtime_ns, 'link:' + os.readlink(p))
            else:
                with open(p, 'rb') as f:
                    out[os.path.relpath(p, root)] = (st.st_size, st.st_mtime_ns, hashlib.sha256(f.read()).hexdigest())
        out[os.path.relpath(dp, root) + '/'] = ('dir',)
    return out


def run(args, env):
    return subprocess.run(['bash', SCRIPT] + args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=900)


def make_packs(packs, outside):
    write_wav(os.path.join(packs, 'Pack A', 'Kicks', 'kick_01.wav'), kick())
    write_wav(os.path.join(packs, 'Pack A', 'Hats', 'hat_closed_01.wav'), hat())
    write_wav(os.path.join(packs, 'Pack A', 'Loops', 'drum_loop_120bpm.wav'), drum_loop())
    write_wav(os.path.join(packs, 'Pack B', 'Keys', 'chords_Am_120.wav'), chord([57, 60, 64]))
    write_wav(os.path.join(packs, 'Pack B', 'Bass', 'bass_C2.wav'), chord([36], secs=1.0))
    with open(os.path.join(packs, 'Pack A', 'readme.txt'), 'w') as f:
        f.write('a text file the index lists but never analyses\n')
    write_wav(os.path.join(outside, 'secret', 'not_in_the_packs.wav'), hat(seed=7))
    try:
        os.symlink(os.path.join(outside, 'secret'), os.path.join(packs, 'Pack B', 'linked folder'))  # never walked
        os.symlink(os.path.join('..', 'Kicks', 'kick_01.wav'), os.path.join(packs, 'Pack A', 'Hats', 'link_to_kick.wav'))
    except OSError:
        pass


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 2
    app, scratch = os.path.abspath(argv[1]), os.path.abspath(argv[2])
    shutil.rmtree(scratch, ignore_errors=True)
    sandbox = os.path.join(scratch, 'sandbox')
    packs, outside, home = os.path.join(sandbox, 'Music Creation'), os.path.join(sandbox, 'elsewhere'), os.path.join(sandbox, 'home')
    out = os.path.join(sandbox, 'check-out')
    os.makedirs(home)
    make_packs(packs, outside)
    env = {'PATH': os.environ.get('PATH', '/usr/bin:/bin'), 'HOME': home, 'LANG': 'C.UTF-8', 'TMPDIR': os.path.join(home, 'tmp')}
    os.makedirs(env['TMPDIR'])

    # 1. Refused before anything is written: --out inside the packs, or around them.
    before = tree(sandbox)
    r = run([packs, '--out', os.path.join(packs, 'Pack A', 'check'), '--app', app], env)
    check(r.returncode == 2 and 'must not contain' in r.stdout, '--out inside the packs is refused')
    r = run([os.path.join(packs, 'Pack A'), '--out', packs, '--app', app], env)
    check(r.returncode == 2, '--out around the packs is refused')
    check(tree(sandbox) == before, 'refused runs write nothing at all')

    # 2. The dry run.
    r = run([packs, '--out', out, '--listen', '2', '--app', app], env)
    print('\n'.join('# ' + l for l in r.stdout.splitlines()))
    check(r.returncode == 0 and 'SAME:' in r.stdout and 'FAIL' not in r.stdout, 'the check runs and finds the packs unchanged')
    after = tree(sandbox, skip=out)
    check(after == before, 'nothing outside --out changed (packs, linked folder, home, sandbox)')
    report = open(os.path.join(out, 'report.md'), encoding='utf-8').read() if os.path.exists(os.path.join(out, 'report.md')) else ''
    check('## Run' in report and 'Files indexed' in report and '## Agreement with names' in report and '## More like this' in report,
          'report.md has the run, the names and more like this')
    check('not_in_the_packs' not in report and 'not_in_the_packs' not in open(os.path.join(out, 'run', 'entries.tsv')).read(),
          'the linked folder outside the packs is never walked')
    rows = [l.split('\t') for l in open(os.path.join(out, 'run', 'entries.tsv'), encoding='utf-8').read().splitlines()[1:]]
    audio = [x for x in rows if len(x) > 1 and x[1] == 'audio']
    check(len(audio) >= 5 and all(x[0] and not x[0].startswith('/') for x in rows), 'entries.tsv lists the audio with paths relative to the packs')
    check(all(x[19] != '0' for x in audio), 'every audio file got the library facts')
    check(os.path.exists(os.path.join(out, 'run', 'config', 'browser-index.json')) and os.path.exists(os.path.join(out, 'run', 'listen.tsv')),
          "the index's cache and the listen list are inside --out")

    # 3. A second run reuses its own folder.
    r = run([packs, '--out', out, '--app', app], env)
    check(r.returncode == 0 and tree(sandbox, skip=out) == before, 'a second run into the same --out works and changes nothing')

    # 4. An app that changes a sample: the script says FAIL and exits 1.
    stub = os.path.join(scratch, 'bad-app.sh')
    with open(stub, 'w') as f:
        f.write('#!/bin/bash\n# args: --headless-index ROOT --out RUN ...\n'
                'printf x >> "$2/Pack A/Kicks/kick_01.wav"\n'
                'printf "path\\tkind\\n" > "$4/entries.tsv"\n'
                'printf "{\\"files\\": 0}" > "$4/run.json"\n')
    os.chmod(stub, 0o755)
    r = run([packs, '--out', os.path.join(sandbox, 'out2'), '--app', stub], env)
    check(r.returncode == 1 and 'FAIL: a sample file changed' in r.stdout and 'changed  Pack A/Kicks/kick_01.wav' in r.stdout,
          'a changed sample fails the check with its name')

    if failures == 0:
        shutil.rmtree(scratch, ignore_errors=True)
    print(f'{failures} failed' if failures else 'all passed')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
