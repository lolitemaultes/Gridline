#!/usr/bin/env python3
"""K-482 H3: the help checker (tools/help/check_help.py) and the .gsfhelp parser (tools/help/gsfhelp.py).

    python3 -I tests/k482_help_check.py <gridline source dir>

Each fixture is a small help tree with one defect; the checker must report exactly that rule
(HELP_PLAN §4.4). A good tree passes; an empty tree fails help.missing for every registered path.
"""
import hashlib
import json
import os
import subprocess
import sys
import tempfile

SRC = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), '..'))
CHECK = os.path.join(SRC, 'tools', 'help', 'check_help.py')
BUILD = os.path.join(SRC, 'tools', 'help', 'help_build.py')
sys.path.insert(0, os.path.join(SRC, 'tools', 'help'))

fails = 0


def expect(ok, name):
    global fails
    print(('-- ok - ' if ok else '-- not ok - ') + name)
    if not ok:
        fails += 1


REGISTRY = '\n'.join([
    'window\tmixer\t\tB4\tMixer',
    'command\tcmd:file.save\t\tfile.save\tSave',
    'param\tplugin[gl.synth]/params/osc1Shape\tplugin[gl.synth]/params/osc{n}Shape\tgl.synth#0\tOsc 1 shape',
    'param\tplugin[gl.synth]/params/osc1Level\tplugin[gl.synth]/params/osc{n}Level\tgl.synth#1\tOsc 1 level',
    'param\tplugin[gl.synth]/params/osc2Shape\tplugin[gl.synth]/params/osc{n}Shape\tgl.synth#2\tOsc 2 shape',
    'param\tplugin[gl.synth]/params/osc2Level\tplugin[gl.synth]/params/osc{n}Level\tgl.synth#3\tOsc 2 level',
    'setting\tsettings/audio/bufferSize\t\taudio.bufferSize\taudio.bufferSize',
]) + '\n'

LIVE = '\n'.join([
    'template\twindow\tkind\thinted\tscreens\thint',
    'mixer/strips/strip[#mixer:*]/pan\tmixer\titem\t1\tmixer\tPan: moves this track left or right',
    'mixer/strips/strip[#mixer:*]/volume\tmixer\titem\t1\tmixer\tVolume of this track',
    'mixer/strips\tmixer\tcontainer\t0\tmixer\t',
]) + '\n'

TAGS = 'mixer\ntrack\nstereo\nsynth\noscillator\nfile\naudio\n'
# help.title (H7): the words the good tree's titles use
TITLE_WORDS = '# words\nknob\nwith\na\ncentre\nmixer\npan\nvolume\nsave\nbuffer\nsize\noscillator\nshape\nlevel\n'

GOOD = {
    'types.gsfhelp': '''--- topic
id: type:knob.bipolar
kind: type
title: Knob with a centre
summary: Drag up or down to turn it; double-click returns it to the centre.
keywords: [knob, drag, reset]
tags: [mixer]
---
Hold **Shift** while dragging for fine steps.
''',
    'windows/mixer.gsfhelp': '''--- topic
id: mixer
kind: window
title: Mixer
summary: Every track's level, pan and effects, side by side.
keywords: [mixer, tracks]
tags: [mixer]
see: [docs/mixer.md#strips]
---
Each strip is one track.

--- topic
id: mixer/strips/strip[#mixer:*]/pan
kind: control
type: knob.bipolar
title: Pan
summary: Pan: moves this track left or right
keywords: [pan, balance, stereo]
tags: [mixer, track, stereo]
related: [mixer/strips/strip[#mixer:*]/volume, mixer]
commands: [file.save]
---
At the master strip it pans the whole mix. Save with {cmd:file.save}.

--- topic
id: mixer/strips/strip[#mixer:*]/volume
kind: control
title: Volume
summary: Volume of this track
keywords: [volume, level]
tags: [mixer, track]
---
''',
    'commands.gsfhelp': '''--- topic
id: cmd:file.save
kind: command
title: Save
summary: Writes the project to its file.
keywords: [save]
tags: [file]
---
''',
    'settings/audio.gsfhelp': '''--- topic
id: settings/audio/bufferSize
kind: setting
title: Buffer size
summary: How much audio is prepared ahead; larger is safer, smaller reacts sooner.
keywords: [buffer, latency]
tags: [audio]
---
''',
    'plugins/gl.synth.gsfhelp': '''--- topic
id: plugin[gl.synth]/params/osc{n}Shape
kind: pluginParam
param: 0
title: Oscillator {n} shape
summary: The waveform oscillator {n} plays.
keywords: [shape, waveform]
tags: [synth, oscillator]
---
Choices: {choices}.

--- topic
id: plugin[gl.synth]/params/osc{n}Level
kind: pluginParam
param: 1
title: Oscillator {n} level
summary: How loud oscillator {n} is in the mix.
keywords: [level]
tags: [synth, oscillator]
---
''',
}

DOCS = {'mixer.md': '# Mixer\n\n## Strips\n\nText.\n'}


def write_tree(root, files, baseline=True, extra=None):
    help_dir = os.path.join(root, 'help')
    for rel, text in files.items():
        p = os.path.join(help_dir, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, 'w', encoding='utf-8').write(text)
    os.makedirs(help_dir, exist_ok=True)
    open(os.path.join(help_dir, 'tags.txt'), 'w').write(TAGS)
    open(os.path.join(help_dir, 'title_words.txt'), 'w').write(TITLE_WORDS)
    open(os.path.join(help_dir, 'live_paths.tsv'), 'w').write(LIVE)
    deny = [hashlib.sha256(b'forbidden phrase').hexdigest(), hashlib.sha256(b'acme').hexdigest()]
    open(os.path.join(help_dir, 'cleanroom.sha256'), 'w').write('\n'.join(deny) + '\n')
    if baseline:
        open(os.path.join(help_dir, 'baseline.tsv'), 'w').write('area\tmissing\n')
    docs = os.path.join(root, 'docs')
    os.makedirs(docs, exist_ok=True)
    for rel, text in DOCS.items():
        open(os.path.join(docs, rel), 'w').write(text)
    open(os.path.join(root, 'registry.tsv'), 'w').write(REGISTRY)
    for rel, text in (extra or {}).items():
        p = os.path.join(root, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, 'w', encoding='utf-8').write(text)
    pot = os.path.join(root, 'help.pot')
    if 'help.pot' not in (extra or {}):
        import gsfhelp  # the pot the extractor would write for this tree
        open(pot, 'w', encoding='utf-8').write(gsfhelp.render_pot(gsfhelp.load_dir(help_dir)))
    return help_dir


TYPES_H = '// gsf-types-begin\n    "knob.unipolar", "knob.bipolar",\n// gsf-types-end\n'


def run(root, *more):
    if not os.path.exists(os.path.join(root, 'GsfTypes.h')):
        open(os.path.join(root, 'GsfTypes.h'), 'w').write(TYPES_H)
    args = [sys.executable, '-I', CHECK, '--types', os.path.join(root, 'GsfTypes.h'),
            '--help-dir', os.path.join(root, 'help'), '--registry', os.path.join(root, 'registry.tsv'),
            '--docs', os.path.join(root, 'docs'), '--pot', os.path.join(root, 'help.pot'), '--json'] + list(more)
    p = subprocess.run(args, capture_output=True, text=True)
    try:
        out = json.loads(p.stdout)
    except ValueError:
        out = {'findings': [], 'error': p.stdout + p.stderr}
    return p.returncode, out


def rules(out):
    return sorted({f['rule'] for f in out.get('findings', [])})


def case(name, files, want, baseline=True, extra=None, more=()):
    with tempfile.TemporaryDirectory() as root:
        write_tree(root, files, baseline, extra)
        code, out = run(root, *more)
        got = rules(out)
        want = sorted(want) if isinstance(want, list) else [want]
        expect(code != 0 and got == want, f'{name}: fails {want} only (got {got}, exit {code}) {out.get("error", "")[:300]}')
        return out


def patched(rel, old, new):
    files = dict(GOOD)
    assert old in files[rel], (rel, old)
    files[rel] = files[rel].replace(old, new, 1)
    return files


def main():
    if not os.path.exists(CHECK):
        expect(False, 'tools/help/check_help.py exists')
        return 1
    # the good tree passes
    with tempfile.TemporaryDirectory() as root:
        write_tree(root, GOOD)
        code, out = run(root)
        expect(code == 0 and not out.get('findings'), f'good tree passes (exit {code}, {rules(out)}) {out.get("error", "")[:300]}')
        # help_build: one JSON with every topic and the search postings
        hj = os.path.join(root, 'help.json')
        p = subprocess.run([sys.executable, '-I', BUILD, '--help-dir', os.path.join(root, 'help'), '--out', hj], capture_output=True, text=True)
        built = json.load(open(hj)) if p.returncode == 0 and os.path.exists(hj) else {}
        topics = built.get('topics', {})
        expect(len(topics) == 8 and topics.get('mixer/strips/strip[#mixer:*]/pan', {}).get('title') == 'Pan', f'help_build writes 8 topics ({len(topics)}) {p.stderr[:200]}')
        expect('mixer/strips/strip[#mixer:*]/pan' in built.get('index', {}).get('keywords', {}).get('stereo', []), 'help_build indexes keywords')
        expect('stereo' in built.get('index', {}).get('tags', {}) and built.get('format') == 1, 'help_build indexes tags, format 1')
    # an empty tree: every registered path (not containers) is missing
    with tempfile.TemporaryDirectory() as root:
        write_tree(root, {}, baseline=False)
        code, out = run(root)
        missing = sorted(f['id'] for f in out.get('findings', []) if f['rule'] == 'help.missing')
        want = sorted(['mixer', 'cmd:file.save', 'plugin[gl.synth]/params/osc1Shape', 'plugin[gl.synth]/params/osc1Level',
                       'plugin[gl.synth]/params/osc2Shape', 'plugin[gl.synth]/params/osc2Level', 'settings/audio/bufferSize',
                       'mixer/strips/strip[#mixer:*]/pan', 'mixer/strips/strip[#mixer:*]/volume'])
        expect(code != 0 and missing == want, f'empty tree: help.missing for every registered path ({len(missing)} of {len(want)})')
        # writing the baseline makes it pass, and a later rise fails help.ratchet
        p = subprocess.run([sys.executable, '-I', CHECK, '--help-dir', os.path.join(root, 'help'), '--registry', os.path.join(root, 'registry.tsv'),
                            '--docs', os.path.join(root, 'docs'), '--pot', os.path.join(root, 'help.pot'), '--write-baseline'], capture_output=True, text=True)
        code, out = run(root)
        expect(p.returncode == 0 and code == 0, f'empty tree with its baseline passes (exit {code}, {rules(out)})')
        base = open(os.path.join(root, 'help', 'baseline.tsv')).read()
        expect('mixer\t3\n' in base and 'plugin[gl.synth]\t4\n' in base, 'baseline counts missing per area')
        open(os.path.join(root, 'help', 'baseline.tsv'), 'w').write(base.replace('mixer\t3\n', 'mixer\t2\n'))
        code, out = run(root)
        expect(code != 0 and rules(out) == ['help.ratchet'], f'a rise above the baseline fails help.ratchet ({rules(out)})')
    W = 'windows/mixer.gsfhelp'
    case('bad_parse', patched(W, 'kind: window\n', 'kind window\n'), 'help.parse')
    case('bad_parse_unclosed', patched('commands.gsfhelp', 'tags: [file]\n---\n', 'tags: [file]\n'), 'help.parse')
    case('bad_duplicate', patched('commands.gsfhelp', 'id: cmd:file.save', 'id: mixer'), ['help.duplicate', 'help.ratchet'])
    case('bad_summary_long', patched('commands.gsfhelp', 'Writes the project to its file.', 'Writes the project to its file ' + 'and keeps it safe ' * 5), 'help.summary')
    case('bad_summary_two', patched('commands.gsfhelp', 'Writes the project to its file.', 'Writes the project. Then it is safe.'), 'help.summary')
    case('bad_summary_click', patched('commands.gsfhelp', 'Writes the project to its file.', 'Click here to write the project.'), 'help.summary')
    case('bad_summary_key', patched('commands.gsfhelp', 'Writes the project to its file.', 'Writes the project to its file: Ctrl+S'), 'help.summary')
    case('bad_summary_missing', patched('commands.gsfhelp', 'summary: Writes the project to its file.\n', ''), 'help.summary')
    case('bad_orphan', patched('commands.gsfhelp', 'id: cmd:file.save', 'id: mixer/strips/strip[#mixer:*]/gone'), ['help.orphan', 'help.ratchet'])
    case('bad_param_index', patched('plugins/gl.synth.gsfhelp', 'param: 1\n', 'param: 2\n'), 'help.param')
    case('bad_param_template', patched('plugins/gl.synth.gsfhelp', 'osc{n}Level\nkind', 'oscillator{n}Level\nkind'), ['help.orphan', 'help.ratchet'])
    case('bad_cmd_unknown', patched(W, 'commands: [file.save]', 'commands: [file.nope]'), 'help.cmd')
    case('bad_cmd_keytext', patched(W, 'Save with {cmd:file.save}.', 'Save with Ctrl+S.'), 'help.cmd')
    case('bad_cmd_token', patched(W, 'Save with {cmd:file.save}.', 'Save with {cmd:file.nope}.'), 'help.cmd')
    case('bad_link_related', patched(W, 'related: [mixer/strips/strip[#mixer:*]/volume, mixer]', 'related: [mixer/strips/strip[#mixer:*]/width]'), 'help.link')
    case('bad_link_see', patched(W, 'docs/mixer.md#strips', 'docs/mixer.md#nowhere'), 'help.link')
    case('bad_link_body', patched(W, 'At the master strip', 'At the [[mixer/nothing]] strip'), 'help.link')
    case('bad_vocab_tag', patched('commands.gsfhelp', 'tags: [file]', 'tags: [files]'), 'help.vocab')
    case('bad_vocab_keyword', patched('commands.gsfhelp', 'keywords: [save]', 'keywords: [Save]'), 'help.vocab')
    case('bad_cleanroom', patched('commands.gsfhelp', 'Writes the project to its file.', 'Writes the project like ACME does.'), 'help.cleanroom')
    case('bad_cleanroom_phrase', patched(W, 'Each strip is one track.', 'Each strip is a forbidden  phrase.'), 'help.cleanroom')
    case('bad_i18n', GOOD, 'help.i18n', extra={'help.pot': 'msgid ""\nmsgstr ""\n'})
    # K-538 (b15 On/Off pairs): an option of a control ("<path>[#option:*]", one button of its pair) is that control's
    # own: its hint drift goes by the control's topic or hint-baseline entry, not an entry of its own
    def live_opt(extra_rows):
        return LIVE + extra_rows
    with tempfile.TemporaryDirectory() as root:
        write_tree(root, GOOD, extra={'help/live_paths.tsv': live_opt('mixer/strips/strip[#mixer:*]/volume[#option:*]\tmixer\titem\t1\tmixer\tVolume of this track\n')})
        code, out = run(root)
        expect('help.hintDrift' not in rules(out), f'an option of a control with a topic is that topic\'s (no hint drift) ({rules(out)})')
    with tempfile.TemporaryDirectory() as root:
        rows = ('mixer/strips/strip[#mixer:*]/mute\tmixer\titem\t1\tmixer\tMute: on\n'
                'mixer/strips/strip[#mixer:*]/mute[#option:*]\tmixer\titem\t1\tmixer\tMute: on   (click Off or On)\n')
        write_tree(root, GOOD, extra={'help/live_paths.tsv': live_opt(rows),
                                      'help/hint_baseline.tsv': 'template\treason\nmixer/strips/strip[#mixer:*]/mute\tbuilt at run time\n'})
        code, out = run(root)
        expect('help.hintDrift' in rules(out), f'an option of a control that is only on the hint baseline still drifts: the exemption is not inherited ({rules(out)})')
    with tempfile.TemporaryDirectory() as root:
        write_tree(root, GOOD, extra={'help/live_paths.tsv': live_opt('mixer/strips/strip[#mixer:*]/mute[#option:*]\tmixer\titem\t1\tmixer\tMute: on   (click Off or On)\n')})
        code, out = run(root)
        expect('help.hintDrift' in rules(out), f'an option of a control with neither a topic nor a baseline entry still drifts ({rules(out)})')
    with tempfile.TemporaryDirectory() as root:  # a window's parameter control: its plugin's parameter topic covers it and its options
        rows = ('fxEditor[#mixer:*/slot:*]/params/osc1Shape\tfxEditor[#mixer:*/slot:*]\titem\t1\teffect\tOsc 1 shape: Saw\n'
                'fxEditor[#mixer:*/slot:*]/params/osc1Shape[#option:*]\tfxEditor[#mixer:*/slot:*]\titem\t1\teffect\tOsc 1 shape: Saw   (click a shape)\n')
        write_tree(root, GOOD, extra={'help/live_paths.tsv': live_opt(rows)})
        code, out = run(root)
        expect('help.hintDrift' not in rules(out), f'an fxEditor parameter and its option are covered by the plugin\'s parameter topic ({rules(out)})')
    with tempfile.TemporaryDirectory() as root:  # a baseline entry a topic covers is reported, so the list only shrinks
        write_tree(root, GOOD, extra={'help/hint_baseline.tsv': 'template\treason\nmixer/strips/strip[#mixer:*]/volume\tbuilt at run time\n'})
        code, out = run(root)
        dead = [f['id'] for f in out.get('findings', []) if f['rule'] == 'help.hintBaselineDead']
        expect(dead == ['mixer/strips/strip[#mixer:*]/volume'], f'a hint-baseline entry with a topic is reported dead ({dead}, {rules(out)})')
    case('bad_hint_drift', patched(W, 'summary: Volume of this track', 'summary: How loud this track is'), 'help.hintDrift')
    case('bad_hint_no_topic', GOOD, ['help.hintDrift', 'help.ratchet'], extra={'help/live_paths.tsv': LIVE + 'mixer/strips/strip[#mixer:*]/mute\tmixer\titem\t1\tmixer\tMute this track\n'})
    # help.title: a code id as a title, a bare letter; a true one-letter label is allowed when listed
    case('bad_title_code_id', patched(W, 'title: Volume', 'title: Addtrack'), 'help.title')
    case('bad_title_squashed_word', patched(W, 'title: Volume', 'title: Volume atrack'), 'help.title')
    case('bad_title_short', patched(W, 'title: Pan', 'title: A'), 'help.title')
    with tempfile.TemporaryDirectory() as root:
        files = patched(W, 'title: Pan', 'title: A')
        files['title_words.txt'] = TITLE_WORDS + 'a\n'
        files['title_labels.tsv'] = 'id\treason\nmixer/strips/strip[#mixer:*]/pan\tthe control shows exactly "A"\n'
        write_tree(root, files)
        open(os.path.join(root, 'help', 'title_words.txt'), 'w').write(TITLE_WORDS + 'a\n')
        code, out = run(root)
        expect(code == 0, f'a listed one-letter label passes help.title ({rules(out)})')
    # help.hintRuntime (H7): "hint: runtime (why)" keeps a run-time hover hint; it needs its reason and may not hide a
    # fixed text of the code (gridline.pot), and a marked topic is no hint drift
    case('bad_hint_runtime_no_reason', patched(W, 'title: Volume\n', 'title: Volume\nhint: runtime\n'), 'help.hintRuntime')
    marked = patched(W, 'summary: Volume of this track\n', 'summary: How loud this track is.\nhint: runtime (the level is shown with it)\n')
    case('bad_hint_runtime_fixed_text', marked, 'help.hintRuntime',
         extra={'gridline.pot': 'msgid ""\nmsgstr ""\n\nmsgid "Volume of this track"\nmsgstr ""\n'})
    # the audit's evidence: two elements showing the same fixed text fail; two different texts prove a built hint
    POT = {'gridline.pot': 'msgid ""\nmsgstr ""\n\nmsgid "Volume of this track"\nmsgstr ""\n'}
    def live_texts(n):
        return LIVE.replace('mixer\tVolume of this track\n', f'mixer\tVolume of this track\t{n}\n')
    case('bad_hint_runtime_one_text', marked, 'help.hintRuntime', extra=dict(POT, **{'help/live_paths.tsv': live_texts(1)}))
    with tempfile.TemporaryDirectory() as root:
        write_tree(root, marked, extra=dict(POT, **{'help/live_paths.tsv': live_texts(2)}))
        code, out = run(root)
        expect(code == 0, f'a marked topic whose elements showed two different texts passes, even when one is a fixed text ({rules(out)})')
    with tempfile.TemporaryDirectory() as root:
        write_tree(root, marked, extra={'gridline.pot': 'msgid ""\nmsgstr ""\n'})
        code, out = run(root)
        expect(code == 0, f'a marked topic with a reason and a run-time hint passes (no hint drift) ({rules(out)})')
    # H7 wave 3: a composed status line (summary, actions, the bound key) must equal the code's hint
    comp = patched(W, 'summary: Volume of this track\n', 'summary: How loud this track is.\nactions: drag up or down\nstatusline: Volume of this track ({actions})\n')
    live_c = LIVE.replace('mixer\tVolume of this track\n', 'mixer\tVolume of this track (drag up or down)\n')
    with tempfile.TemporaryDirectory() as root:
        write_tree(root, comp, extra={'help/live_paths.tsv': live_c})
        code, out = run(root)
        expect(code == 0, f'a composed status line equal to the code hint passes ({rules(out)})')
    case('bad_hint_composed_differs', comp, 'help.hintDrift', extra={'help/live_paths.tsv': live_c.replace('(drag up or down)', '(drag)')})
    case('bad_hint_actions_repeat', patched(W, 'summary: Volume of this track\n', 'summary: Drag it.\nactions: drag it up\n'), 'help.hintDrift')
    # help.type: a type the code's table does not know fails, and so does a type topic for an unknown type (a used type
    # with no topic is help.link: bad_type_no_topic)
    case('bad_type_unknown', patched(W, 'type: knob.bipolar', 'type: knob.wobbly'), ['help.link', 'help.type'])
    case('bad_type_no_topic', patched(W, 'type: knob.bipolar', 'type: knob.unipolar'), 'help.link')
    case('bad_type_topic_unknown', patched('types.gsfhelp', 'id: type:knob.bipolar', 'id: type:knob.wobbly'), ['help.link', 'help.type'])
    # the marker's reasons are held to the evidence: "no hint in code" only where the audit saw none; "state: A/B" only
    # with fixed texts of the code, one of them seen
    POT2 = {'gridline.pot': 'msgid ""\nmsgstr ""\n\nmsgid "Volume of this track"\nmsgstr ""\n\nmsgid "Quiet"\nmsgstr ""\n'}
    nohint = patched(W, 'summary: Volume of this track\n', 'summary: How loud this track is.\nhint: runtime (no hint in code)\n')
    case('bad_hint_runtime_nohint_but_hint', nohint, 'help.hintRuntime', extra=POT2)
    with tempfile.TemporaryDirectory() as root:
        write_tree(root, nohint, extra=dict(POT2, **{'help/live_paths.tsv': LIVE.replace('mixer\tVolume of this track\n', 'mixer\t\n')}))
        code, out = run(root)
        expect(code == 0, f"'no hint in code' passes where the audit saw no hint ({rules(out)})")
    states = patched(W, 'summary: Volume of this track\n', 'summary: How loud this track is.\nhint: runtime (state: Volume of this track/Quiet)\n')
    with tempfile.TemporaryDirectory() as root:
        write_tree(root, states, extra=POT2)
        code, out = run(root)
        expect(code == 0, f"'state: A/B' passes with fixed texts, one of them seen ({rules(out)})")
    case('bad_hint_runtime_state_unknown', patched(W, 'summary: Volume of this track\n', 'summary: How loud this track is.\nhint: runtime (state: Volume of this track/Loud)\n'),
         'help.hintRuntime', extra=POT2)
    case('bad_hint_runtime_state_unseen', patched(W, 'summary: Volume of this track\n', 'summary: How loud this track is.\nhint: runtime (state: Quiet/Volume of this track)\n'),
         'help.hintRuntime', extra=dict(POT2, **{'help/live_paths.tsv': LIVE.replace('mixer\tVolume of this track\n', 'mixer\tSomething else\n')}))
    # help.typeLive (H7 tagging): a topic's type must be the type the library widget tagged its element with in the
    # running app (live_paths.tsv's 8th column); an untagged element (a window's own drawing) is not checked
    def live_typed(pan_type):
        return LIVE.replace('Pan: moves this track left or right\n', f'Pan: moves this track left or right\t1\t{pan_type}\n')
    with tempfile.TemporaryDirectory() as root:
        write_tree(root, GOOD, extra={'help/live_paths.tsv': live_typed('knob.bipolar')})
        code, out = run(root)
        expect(code == 0, f'help.typeLive: the topic\'s type is the tagged one ({rules(out)})')
    case('bad_type_live', GOOD, 'help.typeLive', extra={'help/live_paths.tsv': live_typed('knob.unipolar')})
    # H8: a skeleton from tools/help/param_skeleton.py whose summary was never written fails
    case('bad_summary_placeholder', patched('plugins/gl.synth.gsfhelp', 'summary: How loud oscillator {n} is in the mix.', 'summary: SUMMARY'), 'help.summary')
    # H8: help/param_fallback.tsv lists parameters that fall back to their plugin's topic on purpose (with a reason)
    FB = 'path\treason\n'
    case('bad_fallback_unknown', GOOD, 'help.fallback', extra={'help/param_fallback.tsv': FB + 'plugin[gl.synth]/params/osc9Gone\tcovered by the plugin topic\n'})
    case('bad_fallback_reason', GOOD, 'help.fallback', extra={'help/param_fallback.tsv': FB + 'plugin[gl.synth]/params/osc1Level\t\n'})
    with tempfile.TemporaryDirectory() as root:
        write_tree(root, GOOD, extra={'help/param_fallback.tsv': FB + 'plugin[gl.synth]/params/osc1Level\tcovered by the plugin topic\n'})
        code, out = run(root)
        expect(code == 0, f'help.fallback: a registered path with a reason passes ({rules(out)})')
    case('bad_kind', patched('commands.gsfhelp', 'kind: command', 'kind: gadget'), 'help.parse')
    case('bad_type', patched(W, 'type: knob.bipolar', 'type: knob.round'), ['help.link', 'help.type'])  # (H7: not in the table either)
    # parser round trip (Python)
    import gsfhelp
    with tempfile.TemporaryDirectory() as root:
        write_tree(root, GOOD)
        ts = gsfhelp.load_dir(os.path.join(root, 'help'))
        pan = ts.topics.get('mixer/strips/strip[#mixer:*]/pan')
        expect(pan is not None and pan.fields['keywords'] == ['pan', 'balance', 'stereo'] and pan.body.startswith('At the master'),
               'parser: lists and body')
        expect(gsfhelp.resolve(ts, 'mixer/strips/strip[#mixer:4]/pan')[0].id == 'mixer/strips/strip[#mixer:*]/pan', 'resolve: a keyed path finds its template')
        chain = [t.id for t in gsfhelp.resolve(ts, 'mixer/strips/strip[#mixer:4]/pan')]
        expect(chain == ['mixer/strips/strip[#mixer:*]/pan', 'type:knob.bipolar'], f'resolve: the type topic follows ({chain})')
        chain = [t.id for t in gsfhelp.resolve(ts, 'mixer/strips/strip[#mixer:4]/mute')]
        expect(chain == ['mixer'], f'resolve: an element without a topic falls back to its window ({chain})')
        chain = [t.id for t in gsfhelp.resolve(ts, 'mixer/strips/strip[#mixer:4]/mute', live_type='knob.bipolar')]
        expect(chain == ['type:knob.bipolar', 'mixer'], f'resolve: an element without a topic gets its tagged type, then its window ({chain})')
        chain = [t.id for t in gsfhelp.resolve(ts, 'mixer/strips/strip[#mixer:4]/pan', live_type='knob.unipolar')]
        expect(chain == ['mixer/strips/strip[#mixer:*]/pan', 'type:knob.bipolar'], f'resolve: the topic\'s own type wins over the tag ({chain})')
        chain = [t.id for t in gsfhelp.resolve(ts, 'plugin[gl.synth]/params/osc12Level')]
        expect(chain == ['plugin[gl.synth]/params/osc{n}Level'], f'resolve: a numbered param finds its {{n}} template ({chain})')
    # {m}: a second number in a parameter template ("Pad 1 layer 2 on" -> pad{n}Layer{m}On)
    pads_reg = REGISTRY + ''.join(f'param\tplugin[gl.pads]/params/pad{p}Layer{l}On\tplugin[gl.pads]/params/pad{{n}}Layer{{m}}On\tgl.pads#{i}\tPad {p} layer {l} on\n'
                                  for i, (p, l) in enumerate([(1, 1), (1, 2), (2, 1)]))
    pads_topic = '''--- topic
id: plugin[gl.pads]/params/pad{n}Layer{m}On
kind: pluginParam
param: 0
title: Pad {n} layer {m} on
summary: Turns one layer of a pad on or off.
keywords: [layer]
tags: [synth]
---
'''
    pads_extra = {'registry.tsv': pads_reg, 'help/title_words.txt': TITLE_WORDS + 'pad\nlayer\non\n'}
    with tempfile.TemporaryDirectory() as root:
        write_tree(root, dict(GOOD, **{'plugins/gl.pads.gsfhelp': pads_topic}), extra=pads_extra)
        code, out = run(root)
        expect(code == 0, f'{{n}}{{m}}: a two-number template topic passes the checker ({rules(out)}) {out.get("error", "")[:300]}')
        ts = gsfhelp.load_dir(os.path.join(root, 'help'))
        chain = [t.id for t in gsfhelp.resolve(ts, 'plugin[gl.pads]/params/pad12Layer3On')]
        expect(chain == ['plugin[gl.pads]/params/pad{n}Layer{m}On'], f'resolve: two numbers find the {{n}}{{m}} template ({chain})')
        chain = [t.id for t in gsfhelp.resolve(ts, 'plugin[gl.pads]/params/pad12LayerXOn')]
        expect(chain == [], f'resolve: {{m}} matches digits only ({chain})')
    case('bad_param_template_m', dict(GOOD, **{'plugins/gl.pads.gsfhelp': pads_topic.replace('Layer{m}On', 'Layer{m}Off')}),
         ['help.orphan', 'help.ratchet'], extra=pads_extra)
    # help.issue: a "Currently ..." or "Not used:" line names the tracked item it points to (issue: K-<n>/<slug>),
    # so it can be removed when that item is fixed; --issues lists them by plugin or area.
    cur = patched(W, 'Each strip is one track.', 'Each strip is one track. Currently the strip colour is not saved.')
    case('bad_issue_missing', cur, 'help.issue')
    case('bad_issue_not_used', patched(W, 'Each strip is one track.', 'Not used: kept from an old layout.'), 'help.issue')
    case('bad_issue_form', patched(W, 'see: [docs/mixer.md#strips]\n---\nEach strip is one track.', 'see: [docs/mixer.md#strips]\nissue: K535 strip colour\n---\nEach strip is one track.'), 'help.issue')
    case('bad_issue_unused', patched(W, 'see: [docs/mixer.md#strips]\n', 'see: [docs/mixer.md#strips]\nissue: K-535/strip-colour\n'), 'help.issue')
    named = patched(W, 'see: [docs/mixer.md#strips]\n---\nEach strip is one track.',
                    'see: [docs/mixer.md#strips]\nissue: K-535/strip-colour\n---\nEach strip is one track. Currently the strip colour is not saved.')
    with tempfile.TemporaryDirectory() as root:
        write_tree(root, named)
        code, out = run(root)
        expect(code == 0, f'help.issue: a named line passes ({rules(out)}) {out.get("error", "")[:300]}')
        code, out = run(root, '--issues')
        rows = out.get('issues', [])
        expect(code == 0 and rows == [{'issue': 'K-535/strip-colour', 'area': 'mixer', 'topic': 'mixer',
                                       'line': 'Currently the strip colour is not saved.'}], f'--issues lists the line by area ({rows})')
        ts = gsfhelp.load_dir(os.path.join(root, 'help'))
        expect(ts.topics['mixer'].fields.get('issue') == 'K-535/strip-colour', 'the parser keeps issue:')
    expect(not any('K-535' in s for s in gsfhelp.load_dir(os.path.join(SRC, 'help')).topics['mixer'].strings()) if os.path.isdir(os.path.join(SRC, 'help', 'windows')) else True,
           'issue: is not a translatable string')
    print(f'{fails} failed' if fails else 'all passed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
