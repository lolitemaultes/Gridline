#!/usr/bin/env python3
"""Gridline - K-900: a click in a list that is made anew by it. Real clicks in the real, hidden app:
  - the Track Receipt's Files page, a project with several files: a file's box, "Song...", "Group..." and "Use this" on a
    match, each on a row with others below it;
  - its results: the parts typed for one of several uses Gridline cannot measure;
  - the automation editor: Delete on the last point's menu.
Each is kept in the project, as one undo step, and the app goes on. MALLOC_PERTURB_ (glibc, without its per-thread cache)
overwrites freed memory, so a row read after its list was replaced shows without a memory checker too: the app ends, or the
page breaks off (an exception, and ImGui's "Missing EndChild"). The point's menu only shows under a checker.

    python3 -I k900_receipt_clicks_app.py <gridline-app> <track_receipt_fixture> <outdir>
"""
import copy
import json
import os
import re
import shutil
import subprocess
import sys

APP, FIXTURE, OUT = sys.argv[1:4]
bad = 0


def ok(cond, msg):
    global bad
    print(('ok   ' if cond else 'FAIL ') + msg, flush=True)
    bad += not cond


def run(tag, project, script, frames, mode=None, args=(), settings=None):
    cfg = os.path.join(OUT, 'cfg_' + tag)
    os.makedirs(os.path.join(cfg, 'gridline'))
    os.makedirs(os.path.join(cfg, 'home'))
    with open(os.path.join(cfg, 'gridline', 'settings.json'), 'w') as f:
        json.dump({'format': 'gridline-settings', 'values': dict({'ui.layoutChosen': True}, **(settings or {}))}, f)
    with open(os.path.join(cfg, 'in.txt'), 'w') as f:
        f.write('5 toasts clear\n6 a11y tree on\n' + script)
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', GRIDLINE_NO_PLUGIN_SCAN='1', GRIDLINE_NO_NETWORK='1', GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, 'home'), MALLOC_PERTURB_='165',
               GLIBC_TUNABLES='glibc.malloc.tcache_count=0')
    if mode:
        env['GRIDLINE_TRACK_RECEIPT_DEMO'] = mode
    r = subprocess.run([APP, *([project] if project else []), '--hidden', '--no-ui-sounds', '--no-update-check', '--size', '1440x1200', '--frames', str(frames),
                        '--lang', 'en', '--dev-input', os.path.join(cfg, 'in.txt'), *args], env=env, capture_output=True, text=True, errors='replace', timeout=400)
    with open(os.path.join(OUT, tag + '.log'), 'w') as f:
        f.write(r.stdout + r.stderr)
    return r.returncode, r.stdout + r.stderr


def nodes(path):
    """The receipt window's parts: (role, name, middle x, middle y), from top to bottom."""
    out = []
    for line in open(path, encoding='utf-8') if os.path.exists(path) else ():
        c = line.rstrip('\n').split('\t')
        if len(c) > 5 and c[1].startswith('trackReceipt/'):
            x0, y0, x1, y1 = (float(v) for v in c[-1].split(','))
            out.append((c[2], c[3], (x0 + x1) / 2, (y0 + y1) / 2))
    return out


def saved(path):
    if not os.path.exists(path):
        return None
    with open(path, encoding='utf-8') as f:
        return json.loads(json.dumps(json.load(f).get('trackReceipt') or {}))


def click(frame, x, y, button=0):
    return f'{frame} move {x} {y}\n{frame + 2} down {button}\n{frame + 3} up {button}\n'


def pick(frame, label):
    return f'{frame} atitem "{label}"\n{frame + 2} down 0\n{frame + 3} up 0\n'


def pressed(tag, project, script, last, what, change, frames=20, **kw):
    """Runs the clicks, saves, undoes one step and saves again: `change` holds for the first, not for the second."""
    done, back = (os.path.join(OUT, f'{tag}_{n}.json') for n in ('done', 'undone'))
    code, out = run(tag, project, script + f'{last + 6} save "{done}"\n{last + 8} undo\n{last + 12} save "{back}"\n', last + frames, **kw)
    ok(code == 0, f'{what}: the app goes on ({code})')
    ok('imgui-error' not in out, f'{what}: the page is drawn to its end')
    ok('not shown' not in out, f'{what}: everything pressed was there')
    a, b = saved(done), saved(back)
    ok(a is not None and change(a), f'{what}: kept in the project')
    ok(b is not None and not change(b), f'{what}: one undo step')


def several(src, dst, names, silent=False):
    """The fixture's project with its "Master" file, channel and clips once more under each of `names` (`silent`: with no sound in them)."""
    with open(src, encoding='utf-8') as f:
        j = json.load(f)
    ch = j['channels'][0]
    clips = [c for c in j['playlist'] if c.get('source') == ch['id']]
    text = json.dumps(ch)
    old = re.search(r'"(/[^"]*\.wav)"', text).group(1)
    for n in names:
        new = os.path.join(os.path.dirname(old), n)
        with open(old, 'rb') as f:
            wav = f.read()
        with open(new, 'wb') as f:
            f.write(wav[:44] + bytes(len(wav) - 44) if silent else wav)
        c = json.loads(text.replace(old, new))
        c['id'], c['name'] = j['nextId'], n
        j['nextId'] += 1
        j['channels'].append(c)
        for k in clips:
            k = copy.deepcopy(k)
            k['id'], k['source'] = j['nextId'], c['id']
            j['nextId'] += 1
            j['playlist'].append(k)
    with open(dst, 'w', encoding='utf-8') as f:
        json.dump(j, f)


def main():
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(OUT)
    for kind in ('entered', 'listen'):
        subprocess.run([FIXTURE, os.path.join(OUT, kind), kind, os.path.join(OUT, 'fixcfg')], check=True, capture_output=True, timeout=300)
    project = os.path.join(OUT, 'entered', 'several.json')
    several(os.path.join(OUT, 'entered', 'entered.json'), project, ['aa first.wav', 'bb second.wav', 'cc third.wav'])

    # ---- the Files page
    tree = os.path.join(OUT, 'files.tsv')
    code, _ = run('files', project, f'34 a11y tree dump {tree}\n', 40, 'picker')
    page = nodes(tree)
    boxes = [n for n in page if n[0] == 'checkbox']
    songs = [n for n in page if n[1] == 'Song...']
    groups = [n for n in page if n[1] == 'Group...']
    ok(code == 0 and len(boxes) == 5 and len(songs) == 5 and len(groups) == 4, f'five files in four songs ({len(boxes)}, {len(songs)}, {len(groups)})')
    if bad:
        return
    # (the licensed song, its two files first, then the others by name)
    first = [i for i, n in enumerate(boxes) if n[1] == 'aa first.wav'][0]

    def fields(rec, name):
        return next((v for k, v in rec.get('files', {}).items() if os.path.basename(k) == name), {})

    pressed('tick', project, click(34, *boxes[first][2:]), 40, "a file's box", lambda r: fields(r, 'aa first.wav').get('ticked') == 1, mode='picker')
    pressed('song', project, click(34, *songs[first][2:]) + pick(42, 'On its own'), 48, 'Song... > On its own', lambda r: bool(fields(r, 'aa first.wav').get('song')), mode='picker')
    pressed('group', project, click(34, *groups[0][2:]) + pick(42, 'Keep these files apart'), 48, 'Group... > Keep these files apart',
            lambda r: sum(1 for v in r.get('files', {}).values() if v.get('song')) >= 1, mode='picker')

    # ---- a match (Calculate hears the licensed stem in "loop 7.wav"; "zz last.wav" is listed below it)
    listen = os.path.join(OUT, 'listen', 'several.json')
    several(os.path.join(OUT, 'listen', 'listen.json'), listen, ['zz last.wav'], True)
    pressed('match', listen, '8 receipt index\n60 receipt calculate\n61 waitfor receipt-done 120\n' + pick(70, 'Back') + pick(80, 'Use this'), 86, 'Use this',
            lambda r: '"used"' in json.dumps(r.get('matches', {})).replace('\\', ''), mode='picker',
            settings={'receipt.listenForLicensed': True, 'receipt.licensedFolder': os.path.join(OUT, 'listen', 'licensed')})

    # ---- the results: the parts used inside "Lead", with "Pad" below it
    entered = os.path.join(OUT, 'entered', 'entered.json')
    dumps = [os.path.join(OUT, f'results_{k}.tsv') for k in range(9)]
    code, _ = run('results', entered, ''.join(f'{26 + 6 * k} receipt scroll {170 * k}\n{31 + 6 * k} a11y tree dump {d}\n' for k, d in enumerate(dumps)), 90, 'results')
    at = None
    for k, d in enumerate(dumps):
        page = nodes(d)
        used = [n for n in page if n[0] == 'textField' and n[1].startswith('Used inside')]
        foot = [n for n in page if n[1] == 'View results']
        if at is None and len(used) == 2 and foot and all(360 < n[3] < foot[0][3] - 90 for n in used):
            at = (170 * k, used[0])
    ok(code == 0 and at is not None, 'the two uses entered by hand are in the list')
    if at:
        def lead(r):
            return ['0:08-0:09' in v for f in r.get('files', {}).values() for v in f.get('uses', {}).values()].count(True) == 1
        x, y = at[1][2:]
        pressed('used', entered, f'26 receipt scroll {at[0]}\n' + click(34, x, y) + '40 key end\n42 text ", 0:08-0:09"\n44 key enter\n', 46, 'parts typed for one use', lead, mode='results')

    # ---- the automation editor's last point
    code, out = run('points', None, '30 autoedit\n30 aepoints\n', 34, args=('--show', 'autoedit'))
    v = re.search(r'autoedit frame \d+: open 1 .*view sx (\S+) pxPerTick (\S+) .*grid (\S+) (\S+)', out)
    p = re.search(r'aepoints frame \d+: .*gridy (\S+) (\S+) .* points (\d+) sel \d+ pts (.*)', out)
    ok(code == 0 and v and p, 'the automation editor shows its points')
    if v and p:
        pos, value = p.group(4).split()[-1].split(':')[:2]
        x = float(v.group(3)) + float(pos) * float(v.group(2)) - float(v.group(1))
        y0, y1 = float(p.group(1)), float(p.group(2))
        y = y1 - float(value) * (y1 - y0)
        code, out = run('delete', None, click(30, x, y, 1) + pick(38, 'Delete') + '46 aepoints\n48 undo\n50 aepoints\n', 54, args=('--show', 'autoedit'))
        n = [int(i) for i in re.findall(r'aepoints frame \d+: .* points (\d+) ', out)]
        ok(code == 0 and 'not shown' not in out and 'imgui-error' not in out, f"Delete on the last point's menu: the app goes on ({code})")
        ok(n == [int(p.group(3)) - 1, int(p.group(3))], f"Delete on the last point's menu: one point less, one undo step ({p.group(3)} -> {n})")


main()
print(f'{bad} failed')
sys.exit(1 if bad else 0)
