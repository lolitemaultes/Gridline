#!/usr/bin/env python3
"""K-482 H2: the help audit from the running app (no code scraping).

For each screen, Gridline is started with a scripted dev input that turns hint coverage on, sweeps the pointer
over every visible element (idsweep), and prints every GSF path template it named with its hover hint
(`helpcoverage list`). The screens' lists are merged: a template counts as hinted when any screen showed a hint.

Writes, in --out (default: <build>/help_audit, never in the source tree):
  help_coverage.tsv   template, window, kind (item | container), hinted (0/1), screens, hint, texts (the distinct
                      status-line texts its hovered elements showed: 2 or more = a hint built at run time)
  shown_hints.tsv     screen, path, the status-line text it showed when hovered (diff it before/after a hint change)
  SUMMARY.md          per window: items, hinted, containers, gaps; per screen: hovered and with a hint

Usage: python3 -I tools/help/help_audit.py [--update] [--app build/gridline-app] [--song assets/demo/Gridline.gridline.json]
                                           [--out build/help_audit] [--screens studio,piano,mixer,...]
Needs a display (uses xvfb-run when DISPLAY is unset and xvfb-run exists)."""
import argparse, collections, json, os, re, shutil, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gsfhelp  # noqa: E402

def window_of(t):  # the first segment, keys kept whole ('fxEditor[#mixer:*/slot:*]')
    return re.split(r'/(?![^\[]*\])', t, maxsplit=1)[0]

SCREENS = {  # name -> extra app flags
    'studio': [], 'piano': ['--show', 'piano'], 'mixer': ['--show', 'mixer'], 'settings': ['--show', 'settings'],
    'channel': ['--chan', '1'], 'channel2': ['--chan', '2'], 'channel0': ['--chan', '0'], 'effect': ['--fx', '1', '0'],
    # the studio on a wide screen: what a bar draws only when there is room (the top bar's monitor, its panels kept
    # out of the overflow menu) is registered too
    'wide': ['--size', '1920x1080'],
    # and on a narrow one: what shows only when there is no room (the top bar's More controls)
    'narrow': ['--size', '1024x768'],
    # K-645: the Playlist's clip sources with a search that finds something only in another list
    'search': ['--show', 'playlist'],
    # the preview panel: with a sound selected in the browser, and in the window that opens sounds
    'preview': [], 'openSound': [],
}
# Of these two screens only the templates that have a topic are added: the panel's other controls have a hint each and no
# topic yet (K-612).
ADDS_ONLY = {'preview': ('browser/pvsync[#option:*]', 'browser/newFolder'), 'openSound': ('openSound/pvsync[#option:*]',)}
# What a screen does before it is swept (dev-input lines; {sound} is a sound in the screen's own home).
SETUP = {'preview': '3 layout open Browser\n3 browser addtab "{folder}"\n4 browser preview options 1\n4 browser select "{sound}"\n',
         'openSound': '3 filedialog sounds "{folder}"\n4 filedialog select "{name}"\n'}
SIZE = '1440x900'  # every screen's window size unless its flags give one
# Screens that only add evidence: what their elements showed counts toward each template's texts (a hint built from
# the channel's name shows two, help.hintRuntime), but their templates are not added (another instrument's parameters
# would change the coverage being measured).
# K-545e: channel0 (the demo's Kick) also draws an envelope view, so the channel window's envelopeView shows two
# instruments' texts (Snare's, Kick's): proof that its hint is the instrument's own.
EVIDENCE_ONLY = {'channel2', 'channel0'}
# A notice the app posts by itself comes and goes with the machine's load, and with it the card's two rows: the audit puts
# up its own, which stays, once the sweep is done.
SCRIPT = '3 move 700 895\n5 helpcoverage on\n8 idsweep * 3000 1\n10 waitfor idsweep-done 300\n11 notify plain "Help audit"\n12 helpcoverage all\n12 helpcoverage list\n'

# A window no flag opens: its screen has a script of its own (in an empty project), and only that window's elements are
# taken, as part of the screen it belongs to. K-477 H3: Fit to chords, from the second clip of a pattern that also plays
# under other chords (its "make a copy" choice shows only then).
OPENED = {'fit': ('piano', 'fitToChords', ['--hide', 'rack'], 120,
  '''4 typing off
6 harmonytype "C F"
7 harmonykey 0 1
8 mcp call set_notes {'pattern': 1, 'channel': 1, 'notes': [{'start': 0, 'length': 0.25, 'pitch': 62}]}
10 harmonyplace 9 1 1
11 harmonyplace 10 2 1
16 atclip p2
20 atclip p2
22 down 0
23 up 0
25 down 0
26 up 0
32 palette run cmd:piano.fitToChords
38 helpcoverage on
40 idsweep * 3000 1
42 waitfor idsweep-done 300
44 helpcoverage list
''')}
SCREENS.update({name: o[2] for name, o in OPENED.items()})

# Screens in a state of one small part of the window: only what no other screen has shown is added from them.
STATE_ONLY = {'search'}
SCRIPTS = {'search': '10 atpath playlist/picker/search\n12 down 0\n14 up 0\n18 text "cutoff"\n26 helpcoverage on\n30 idsweep * 3000 1\n'
                     '32 waitfor idsweep-done 300\n34 helpcoverage all\n34 helpcoverage list\n'}

def run_screen(app, song, name, flags, work):
    home = os.path.join(work, name)
    for d in ('home', 'cfg/gridline', 'cache'):
        os.makedirs(os.path.join(home, d), exist_ok=True)
    json.dump({'format': 'gridline-settings', 'values': {'ui.layoutChosen': True}}, open(os.path.join(home, 'cfg/gridline/settings.json'), 'w'))
    inp = os.path.join(home, 'in.txt')
    setup = SETUP.get(name, '')
    if setup:
        sound = os.path.join(home, 'home', 'Sounds', 'Export.wav')
        os.makedirs(os.path.dirname(sound))
        shutil.copy(os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), 'assets', 'sounds', 'classic', 'error.wav'), sound)
        setup = setup.format(folder=os.path.dirname(sound), sound=sound, name=os.path.basename(sound))
    # (a screen with a setup is swept once the setup's frames are drawn)
    open(inp, 'w').write(setup + ((OPENED[name][4] if name in OPENED else SCRIPTS.get(name, SCRIPT)) if not setup else re.sub(r'^(\d+) ', lambda m: f'{int(m.group(1)) + 40} ', SCRIPT, flags=re.M)))
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_HIDE_PLUGINS='all', GRIDLINE_QUIET_WINDOWS='1',
               HOME=os.path.join(home, 'home'), GRIDLINE_CONFIG_HOME=os.path.join(home, 'cfg'), GRIDLINE_CACHE_DIR=os.path.join(home, 'cache'))
    size = [] if '--size' in flags else ['--size', SIZE]
    cmd = [app, *([] if name in OPENED else [song]), '--hidden', '--no-ui-sounds', '--fixed-dt', '16', *size, '--layout', 'studio', *flags,
           '--frames', str(OPENED[name][3]) if name in OPENED else '80' if setup else '40', '--dev-input', inp]
    if not os.environ.get('DISPLAY') and shutil.which('xvfb-run'):
        cmd = ['xvfb-run', '-a', *cmd]
    out = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=1800).stdout
    tpls, hov, shown, types = {}, None, {}, {}
    for line in out.splitlines():
        if line.startswith('helpcov shown '):  # H4: what the status line showed on each hovered path
            path, _, text = line[len('helpcov shown '):].partition('\t')
            shown[path] = text
        if line.startswith('helpcov type '):  # H7: the control type a library widget tagged the template with
            tpl, _, ty = line[len('helpcov type '):].partition('\t')
            types[tpl] = ty
        if line.startswith('helpcov tpl '):
            tpl, cont, hint = line[len('helpcov tpl '):].split('\t', 2)
            tpls[tpl] = (cont == '1', '' if hint == '-' else hint)
        m = re.match(r'helpcoverage frame \d+: templates \d+ hinted \d+ hovered (\d+) with a hint (\d+)', line)
        if m: hov = (int(m.group(1)), int(m.group(2)))
    return tpls, hov, shown, types

def lock_work(work, timeout):
    """The audit's fixed folder is one per machine: hold an exclusive lock on <work>.lock for the whole run, so a second
    audit (another ctest job, another session) waits instead of emptying the folder under the first. Returns the open
    lock file (closing it, or the process ending, releases the lock)."""
    path = work + '.lock'
    f = open(path, 'a+')
    try:
        import fcntl
    except ImportError:  # (no flock: Windows; the audit is a Linux / macOS tool)
        return f
    start, told = time.monotonic(), False
    while True:
        try:
            fcntl.flock(f.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
            break
        except OSError:
            if not told:
                f.seek(0)
                holder = f.read().strip() or '?'
                print(f'help_audit: another audit (pid {holder}) holds {path}; waiting for it to finish', file=sys.stderr, flush=True)
                told = True
            if time.monotonic() - start > timeout:
                sys.exit(f'help_audit: {path} still held after {timeout} s (pid {holder}); not touching {work}')
            time.sleep(1.0)
    f.seek(0), f.truncate(), f.write(str(os.getpid())), f.flush()
    return f


def main():
    here = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    ap = argparse.ArgumentParser()
    ap.add_argument('--app', default=os.path.join(here, 'build', 'gridline-app'))
    ap.add_argument('--song', default=os.path.join(here, 'assets', 'demo', 'Gridline.gridline.json'))
    ap.add_argument('--out', default=os.path.join(here, 'build', 'help_audit'))
    ap.add_argument('--screens', default=','.join(SCREENS))
    ap.add_argument('--lock-timeout', type=int, default=3600, help='seconds to wait for another audit to finish (default 3600)')
    ap.add_argument('--update', action='store_true', help='also copy help_coverage.tsv to help/live_paths.tsv (check_help.py reads it)')
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    merged = {}  # tpl -> [container, hint, screens]
    per_screen = {}
    shown_all = {}  # screen -> {path: status-line text}
    type_of = {}  # H7: tpl -> control type
    # The screens run in one fixed folder, emptied before and after: a hint that names a path under it (the browser's
    # folder rows) reads the same on every run, so --update changes live_paths.tsv only when the app changed.
    # (/tmp where there is one, Linux and macOS: TMPDIR differs per machine and session and would change the hint)
    work = os.path.join('/tmp' if os.path.isdir('/tmp') else tempfile.gettempdir(), 'gridline-help-audit')
    lock = lock_work(work, a.lock_timeout)  # (held until the folder is emptied again below)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    try:
        for name in a.screens.split(','):
            tpls, hov, shown, types = run_screen(a.app, a.song, name, SCREENS[name], work)
            shown_all[name] = shown
            per_screen[name] = (len(tpls), hov)
            if name in EVIDENCE_ONLY:
                print(f'{name}: {len(shown)} hovered (evidence only)', flush=True)
                continue
            part = OPENED.get(name)
            if part:  # (its own window's elements only, listed under the screen it belongs to)
                said = {gsfhelp.template_of(p) for p, v in shown.items() if v}  # (its controls: a plain text line shows no hint)
                tpls = {t: v for t, v in tpls.items() if window_of(t) == part[1] and t in said}
                types = {t: v for t, v in types.items() if t in tpls}
                shown = shown_all[name] = {p: v for p, v in shown.items() if window_of(p) == part[1]}
                per_screen[name] = (len(tpls), hov)
            if name in STATE_ONLY:
                tpls = {t: v for t, v in tpls.items() if t not in merged}
            if name in ADDS_ONLY:
                tpls = {t: v for t, v in tpls.items() if t in ADDS_ONLY[name]}
                types = {t: v for t, v in types.items() if t in ADDS_ONLY[name]}
            for t, ty in types.items():
                type_of.setdefault(t, ty)
            for t, (cont, hint) in tpls.items():
                m = merged.setdefault(t, [cont, '', []])
                m[0] = m[0] or cont
                if hint and not m[1]: m[1] = hint
                if (part[0] if part else name) not in m[2]: m[2].append(part[0] if part else name)
            print(f'{name}: {len(tpls)} templates, hovered/with a hint {hov}', flush=True)
    finally:
        shutil.rmtree(work, ignore_errors=True)
        lock.close()
    texts = collections.defaultdict(set)  # template -> the texts its hovered elements showed
    for scr in shown_all:
        for path, text in shown_all[scr].items():
            if text and gsfhelp.template_of(path) in merged:
                texts[gsfhelp.template_of(path)].add(text)
    with open(os.path.join(a.out, 'help_coverage.tsv'), 'w') as f:
        f.write('template\twindow\tkind\thinted\tscreens\thint\ttexts\ttype\n')
        for t in sorted(merged):
            cont, hint, scr = merged[t]
            f.write(f'{t}\t{window_of(t)}\t{"container" if cont else "item"}\t{1 if hint else 0}\t{",".join(scr)}\t{hint}\t{len(texts.get(t, ()))}\t{type_of.get(t, "")}\n')
    with open(os.path.join(a.out, 'shown_hints.tsv'), 'w') as f:  # H4: the before/after diff of every hovered hint
        f.write('screen\tpath\tshown\n')
        for scr in shown_all:
            for path in sorted(shown_all[scr]):
                f.write(f'{scr}\t{path}\t{shown_all[scr][path]}\n')
    win = collections.defaultdict(lambda: [0, 0, 0, []])
    for t, (cont, hint, _) in merged.items():
        w = win[window_of(t)]
        if cont: w[2] += 1; continue
        w[0] += 1
        if hint: w[1] += 1
        else: w[3].append(t)
    items = sum(v[0] for v in win.values()); hinted = sum(v[1] for v in win.values())
    with open(os.path.join(a.out, 'SUMMARY.md'), 'w') as f:
        f.write(f'# Help audit (from the running app)\n\n{items} element templates, {hinted} with a hover hint '
                f'({100 * hinted / max(items, 1):.1f} %); containers are counted apart.\n\n| Window | Items | Hinted | Containers | Gaps |\n|---|---:|---:|---:|---|\n')
        for w in sorted(win, key=lambda k: -(win[k][0] - win[k][1])):
            i, h, c, gaps = win[w]
            f.write(f'| {w} | {i} | {h} | {c} | {", ".join(f"`{g}`" for g in sorted(gaps)[:8])}{" …" if len(gaps) > 8 else ""} |\n')
        f.write('\n| Screen | Templates | Hovered | With a hint |\n|---|---:|---:|---:|\n')
        for s, (n, hov) in per_screen.items():
            f.write(f'| {s} | {n} | {hov[0] if hov else "-"} | {hov[1] if hov else "-"} |\n')
    print(f'{items} templates, {hinted} hinted -> {a.out}')
    if a.update:  # K-482 H3: the element templates the checker counts (help.missing, help.orphan, help.hintDrift)
        shutil.copyfile(os.path.join(a.out, 'help_coverage.tsv'), os.path.join(here, 'help', 'live_paths.tsv'))
        print('-> help/live_paths.tsv')
    return 0

if __name__ == '__main__':
    sys.exit(main())
