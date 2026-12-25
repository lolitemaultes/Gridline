#!/usr/bin/env python3
"""K-535 triage (handoff/help/K535_ISSUES_TRIAGE.md), item 1: the controls that exist only so imported FL
projects keep their values say so ("Kept for FL projects"), carry no issue (nothing is left to fix), and the
help and the parameter audit no longer describe things the code does not do.

    python3 -I tests/k535_kept_for_fl.py <gridline source dir>
"""
import os
import sys

SRC = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), '..'))
sys.path.insert(0, os.path.join(SRC, 'tools', 'help'))
import gsfhelp  # noqa: E402

fails = 0


def expect(ok, name):
    global fails
    print(('-- ok - ' if ok else '-- not ok - ') + name)
    if not ok:
        fails += 1


KEPT = {  # plugin -> params kept for FL projects (46)
    'gl.harmor': [f'{p}F{f}Adaptive{k}' for p in 'ab' for f in '12' for k in ('Env', 'Reso')] + ['compLow', 'compMid', 'compHigh'] +
                 # USER 12-16: reverb shaping, image smoothing / sharpen and formant are not wired in 0.8.0
                 ['reverbLowCut', 'reverbHighCut', 'reverbPredelay', 'reverbDiffusion', 'reverbDamping', 'reverbColour', 'aImageSmoothing', 'aImageSharpen', 'aFormant', 'aFormantMix', 'bImageSmoothing', 'bImageSharpen', 'bFormant', 'bFormantMix'],
    'gl.alloy': ['velocityToVolume', 'quality', 'autoLoudness'],
    'gl.flex': ['ampHold', 'filterEnvHold', 'postFilterType', 'postFilterResonance', 'delayType', 'limiterType', 'limiterBandMix'],
    'gl.membranekit': ['ch{n}Reserved', 'reservedA', 'reservedB'],
    'gl.amprack': ['module{n}AutomationBlock'],
    'gl.turntable': ['timecode', 'phonoPreamp'],
    'gl.turntablefx': ['timecode', 'phonoPreamp'],
    'gl.sweepkick': ['seed'],
    'gl.grainscan': ['transientSource'],
    'gl.timegate': ['triggerSlotsFromNotes'],
}

ts = gsfhelp.load_dir(os.path.join(SRC, 'help'))
n = 0
for plugin, params in KEPT.items():
    for p in params:
        tid = f'plugin[{plugin}]/params/{p}'
        t = ts.topics.get(tid)
        n += 1
        ok = (t is not None and (t.fields.get('summary') or '').startswith('Kept for FL projects') and not t.fields.get('issue')
              and 'Not used' not in t.body)
        expect(ok, f'{tid}: "Kept for FL projects", no issue ({(t.fields.get("summary") if t else "no topic")!r}, issue {t.fields.get("issue") if t else "-"})')
expect(n == 46, f'46 controls kept for FL projects ({n})')

# the plugins' own topics no longer call these "Currently ... only kept" (they are settled, not pending)
for plugin in ('gl.amprack', 'gl.sweepkick'):
    t = ts.topics.get(f'plugin[{plugin}]')
    expect(t is not None and 'Currently' not in t.body and not t.fields.get('issue'), f'plugin[{plugin}]: no "Currently" line, no issue')
flex = ts.topics.get('plugin[gl.flex]')
expect(flex is not None and 'only kept for export' not in flex.body and 'kept for FL projects' in flex.body, 'plugin[gl.flex]: the kept controls are named as kept for FL projects')

# Lattice: the ring-mod cells outside operator-to-operator are never written by the import, so they keep nothing
# K-535 item 3: those cells are hidden params now (ParamDesc::hidden), so they have no topics at all
cells = [tid for tid, t in ts.topics.items() if tid.startswith('plugin[gl.matrixfm]/params/matrixRm') and t.fields.get('issue')]
expect(not cells, f'Lattice: the inert ring-mod cells are hidden and have no topics ({cells[:3]})')

# the parameter audit's reason for the Convolver's reported latency says what the code does
audit = open(os.path.join(SRC, 'src', 'engine', 'ParamAudit.cpp'), encoding='utf-8').read()
line = next((l for l in audit.splitlines() if '"gl.convolver", "Reported latency"' in l), '')
# K-535 item 4: the latency is reported to the engine and delays the dry path now
expect(line and 'not applied' not in line and 'delay compensation' in line, f'ParamAudit: Convolver latency described as reported and compensated ({line.strip()})')

print(f'{fails} failed' if fails else 'all passed')
sys.exit(1 if fails else 0)
