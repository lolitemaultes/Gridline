#!/usr/bin/env python3
"""Q-17: the sanitizer configuration builds without warnings, like the Release one.

A second full build with -fsanitize=address,undefined costs as much disk as the first; the warnings come from the
compiler alone, so this compiles every one of Gridline's own translation units again with the build's own command
(its -Wall -Wextra -Wpedantic and defines) plus `-fsanitize=address,undefined -fno-omit-frame-pointer -Werror`,
writing nothing (-o /dev/null), and lists every warning. Third-party code (third_party/) keeps its own flags and is
not checked.

A diagnostic located in a system header (outside the source tree: GCC 13's libstdc++ false positives under the
sanitizers, a one-element copy's memmove, std::regex's state) does not fail it at once: the distinct ones are listed and
counted against tests/q17_sysheader_cap.tsv, whose count may only go down (above it fails, and below it fails too,
asking for the cap to be lowered). Any diagnostic in Gridline's own code fails it.

Usage: q17_sanitizer_warnings.py <build dir> <source dir> [-j N]
Runs only when asked for: GRIDLINE_SANITIZER_CHECK=1 ctest -L sanitizer (otherwise it skips, exit 77, so neither
the default run nor a -LE "gui|perf" one pays a second compile of everything). Also skips when the build has no
compile database (not a Ninja build and no compile_commands.json)."""
import argparse, concurrent.futures, json, os, re, shlex, subprocess, sys

SAN = ['-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-Werror']


def compdb(build):
    cc = os.path.join(build, 'compile_commands.json')
    if os.path.exists(cc):
        return json.load(open(cc))
    if os.path.exists(os.path.join(build, 'build.ninja')):
        r = subprocess.run(['ninja', '-C', build, '-t', 'compdb'], capture_output=True, text=True)
        if r.returncode == 0:
            return json.loads(r.stdout)
    return None


def own(path, src):
    p = os.path.realpath(path)
    s = os.path.realpath(src)
    return p.startswith(os.path.join(s, 'src') + os.sep) or p.startswith(os.path.join(s, 'tests') + os.sep)


def command(entry):
    args = entry['arguments'] if 'arguments' in entry else shlex.split(entry['command'])
    out, skip = [], 0
    for i, a in enumerate(args):
        if skip:
            skip -= 1
            continue
        if a in ('-MD', '-MMD'):
            continue
        if a in ('-MT', '-MF', '-o'):
            skip = 1
            continue
        out.append(a)
    if '-c' not in out:
        return None
    at = out.index('-c')
    return out[:at] + SAN + out[at:] + ['-o', os.devnull]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('build')
    ap.add_argument('source')
    ap.add_argument('-j', type=int, default=os.cpu_count() or 4)
    a = ap.parse_args()
    if os.environ.get('GRIDLINE_SANITIZER_CHECK') != '1':
        print('SKIP: runs only when asked for (GRIDLINE_SANITIZER_CHECK=1 ctest -L sanitizer)')
        return 77
    db = compdb(a.build)
    if db is None:
        print(f'SKIP: {a.build} has no compile database (configure with Ninja, or CMAKE_EXPORT_COMPILE_COMMANDS=ON)')
        return 77
    jobs = []
    seen = set()
    for e in db:
        f = e['file'] if os.path.isabs(e['file']) else os.path.join(e['directory'], e['file'])
        if not f.endswith(('.cpp', '.cc', '.c', '.mm')) or not own(f, a.source) or f in seen:
            continue
        cmd = command(e)
        if cmd:
            seen.add(f)
            jobs.append((e['directory'], cmd, f))

    def run(job):
        d, cmd, f = job
        r = subprocess.run(cmd, cwd=d, capture_output=True, text=True)
        return f, r.returncode, r.stderr

    own_w, sys_w, failed = set(), set(), 0
    src_root = os.path.realpath(a.source) + os.sep
    with concurrent.futures.ThreadPoolExecutor(max(1, a.j)) as ex:
        for f, rc, err in ex.map(run, jobs):
            matched = False
            for line in err.splitlines():
                m = re.match(r'(.+?):(\d+):(\d+): (?:error|warning): (.*)', line)
                if not (m and '-W' in line):
                    continue
                matched = True
                where = os.path.realpath(m.group(1))
                if where.startswith(src_root):
                    own_w.add(f'{os.path.relpath(where, a.source)}:{m.group(2)}: {m.group(4)}')
                else:
                    sys_w.add(f'{where}:{m.group(2)}: {m.group(4)}')
            if rc != 0 and not matched:  # (a real compile error, not a warning)
                failed += 1
                print(f'# {os.path.relpath(f, a.source)} failed to compile:\n{err[:2000]}')
    for w in sorted(own_w):
        print(w)
    cap_file = os.path.join(a.source, 'tests', 'q17_sysheader_cap.tsv')
    cap = 0
    if os.path.exists(cap_file):
        for line in open(cap_file, encoding='utf-8'):
            if line.startswith('count\t'):
                cap = int(line.split('\t')[1])
    for w in sorted(sys_w):
        print('# system header (capped):', w)
    print(f'{len(jobs)} translation units with the sanitizer flags: {len(own_w)} warning(s) in our code, '
          f'{len(sys_w)} distinct in system headers (cap {cap}), {failed} unit(s) failed')
    bad = bool(own_w) or failed > 0
    if len(sys_w) > cap:
        print(f'FAIL: {len(sys_w)} system-header diagnostics, above the cap of {cap} (the cap only goes down)')
        bad = True
    elif len(sys_w) < cap:
        print(f'FAIL: only {len(sys_w)} system-header diagnostics left: lower the cap in tests/q17_sysheader_cap.tsv to {len(sys_w)}')
        bad = True
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
