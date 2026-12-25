#!/usr/bin/env python3
"""Gridline - the .gsfhelp help-topic format (K-482 H3): parser, path templates, resolution, catalogue.

A .gsfhelp file holds topics. Each topic opens with a front-matter block and is followed by its body:

    --- topic
    id: mixer/strips/strip[#mixer:*]/pan
    kind: control
    type: knob.bipolar
    title: Pan
    summary: Moves this track left or right in the stereo field.
    keywords: [pan, balance, stereo]
    tags: [mixer, track, stereo]
    related: [mixer/strips/strip[#mixer:*]/sep]
    ---
    Body: paragraphs, lists, **bold**, [[path]] links, {cmd:id} key tokens, {min} {max} {default} {n} {m} placeholders.

The C++ runtime reads the same format (src/core/GsfHelp.{h,cpp}); keep the two in step.
"""
import os
import re

KEYS = ('id', 'kind', 'type', 'title', 'summary', 'keywords', 'tags', 'related', 'see', 'commands', 'param', 'since', 'status', 'hint', 'actions', 'statusline', 'issue')
LIST_KEYS = ('keywords', 'tags', 'related', 'see', 'commands')
KINDS = ('window', 'part', 'control', 'menuRow', 'command', 'pluginParam', 'setting', 'type', 'block')
STATUSES = ('draft', 'reviewed')
OPEN = '--- topic'
CLOSE = '---'


class Topic:
    def __init__(self, file, line):
        self.file = file
        self.line = line
        self.fields = {}
        self.body = ''

    @property
    def id(self):
        return self.fields.get('id', '')

    def get(self, key, default=None):
        return self.fields.get(key, default)

    def strings(self):
        """The translatable strings, in catalogue order: title, summary, actions, statusline, keywords (one line), body paragraphs."""
        out = []
        for k in ('title', 'summary', 'actions', 'statusline'):
            if self.fields.get(k):
                out.append(self.fields[k])
        if self.fields.get('keywords'):
            out.append(', '.join(self.fields['keywords']))
        out.extend(paragraphs(self.body))
        return out


class TopicSet:
    def __init__(self):
        self.topics = {}       # id -> Topic (the first one)
        self.order = []        # ids in file order
        self.errors = []       # (rule, file, line, id, message)
        self._numbered = None

    def numbered(self):
        """Topics whose id holds {n} (and maybe {m}, a second number): (compiled pattern, topic)."""
        if self._numbered is None:
            self._numbered = []
            for tid in self.order:
                if '{n}' in tid:
                    rx = re.compile('^' + re.escape(tid).replace(re.escape('{n}'), r'(\d+)').replace(re.escape('{m}'), r'(\d+)') + '$')
                    self._numbered.append((rx, self.topics[tid]))
        return self._numbered


def split_list(text):
    """'[a, b[x, y]/c]' -> ['a', 'b[x, y]/c']: commas at bracket depth 0 only."""
    text = text.strip()
    if not (text.startswith('[') and text.endswith(']')):
        return None
    inner = text[1:-1]
    out, cur, depth = [], '', 0
    for ch in inner:
        if ch == '[':
            depth += 1
        elif ch == ']':
            depth -= 1
        if ch == ',' and depth == 0:
            out.append(cur.strip())
            cur = ''
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def strip_comment(value):
    m = re.search(r'\s+#\s', value)
    return value[:m.start()] if m else value


def parse_text(text, file='<text>', into=None):
    ts = into if into is not None else TopicSet()
    lines = text.split('\n')
    i = 0
    cur = None

    def err(line, tid, msg):
        ts.errors.append(('help.parse', file, line, tid, msg))

    def finish(t, body_lines):
        t.body = '\n'.join(body_lines).strip('\n')
        tid = t.id
        if not tid:
            err(t.line, '', 'a topic without an id')
            return
        for req in ('kind', 'title'):
            if not t.fields.get(req):
                err(t.line, tid, f'missing {req}')
        if t.fields.get('kind') and t.fields['kind'] not in KINDS:
            err(t.line, tid, f"unknown kind '{t.fields['kind']}' (one of {', '.join(KINDS)})")
        if t.fields.get('status') and t.fields['status'] not in STATUSES:
            err(t.line, tid, f"unknown status '{t.fields['status']}'")
        if 'param' in t.fields:
            if not re.fullmatch(r'\d+', str(t.fields['param'])):
                err(t.line, tid, 'param is not an index')
            else:
                t.fields['param'] = int(t.fields['param'])
        if tid in ts.topics:
            o = ts.topics[tid]
            ts.errors.append(('help.duplicate', file, t.line, tid, f'also at {o.file}:{o.line}'))
            return
        ts.topics[tid] = t
        ts.order.append(tid)

    while i < len(lines):
        line = lines[i]
        if line.rstrip() == OPEN:
            t = Topic(file, i + 1)
            i += 1
            closed = False
            while i < len(lines):
                fl = lines[i].rstrip()
                if fl == CLOSE:
                    closed = True
                    i += 1
                    break
                if fl.startswith(OPEN):
                    break
                if fl.strip() and not fl.lstrip().startswith('#'):
                    m = re.fullmatch(r'([a-zA-Z]+):\s*(.*)', fl)
                    if not m:
                        err(i + 1, t.id, f"not 'key: value': {fl.strip()}")
                    elif m.group(1) not in KEYS:
                        err(i + 1, t.id, f"unknown key '{m.group(1)}'")
                    else:
                        key, value = m.group(1), strip_comment(m.group(2)).strip()
                        if key in LIST_KEYS:
                            lst = split_list(value)
                            if lst is None:
                                err(i + 1, t.id, f'{key} is not a [list]')
                                lst = []
                            t.fields[key] = lst
                        else:
                            t.fields[key] = value
                i += 1
            if not closed:
                err(t.line, t.id, "front matter is not closed by '---'")
                continue
            body = []
            while i < len(lines) and lines[i].rstrip() != OPEN:
                body.append(lines[i])
                i += 1
            finish(t, body)
            continue
        if line.strip():
            err(i + 1, '', 'text outside a topic')
        i += 1
    ts._numbered = None
    return ts


def load_dir(help_dir):
    """Every .gsfhelp file under help_dir, in sorted path order (ids keep the first file)."""
    ts = TopicSet()
    files = []
    for root, _dirs, names in os.walk(help_dir):
        for n in names:
            if n.endswith('.gsfhelp'):
                files.append(os.path.join(root, n))
    for p in sorted(files, key=lambda f: f.replace(os.sep, '/')):
        rel = os.path.relpath(p, help_dir).replace(os.sep, '/')  # (the same names on Windows)
        parse_text(open(p, encoding='utf-8').read(), rel, ts)
    return ts


def paragraphs(body):
    return [p.strip() for p in re.split(r'\n\s*\n', body) if p.strip()]


# --- paths -------------------------------------------------------------------------------------------------

def segments(path):
    """Bracket-aware split on '/'."""
    out, cur, depth = [], '', 0
    for ch in path:
        if ch == '[':
            depth += 1
        elif ch == ']':
            depth -= 1
        if ch == '/' and depth == 0:
            out.append(cur)
            cur = ''
        else:
            cur += ch
    out.append(cur)
    return out


def template_of(path):
    """Element keys become '*': strip[#mixer:3] -> strip[#mixer:*], [#mixer:1/slot:2] -> [#mixer:*/slot:*]."""
    def key(m):
        inner = m.group(2)
        parts = [re.sub(r':.*$', ':*', p) if ':' in p else p for p in inner.split('/')]
        return '[' + m.group(1) + '/'.join(parts) + ']'
    return re.sub(r'\[([#~])([^\]]*)\]', key, path)


def area_of(path):
    """The area a path is counted in: its window (first segment); 'cmd:file.save' -> 'cmd'."""
    first = segments(path)[0]
    if '[' not in first and ':' in first:
        return first.split(':', 1)[0]
    return first


def resolve(ts, path, command=None, live_type=None):
    """The topics F1 shows for an element, most specific first (HELP_PLAN §3.3):
    exact, template, numbered template, command; then its type topic (the topic's own type, else the type the
    library widget tagged the element with: live_type). Without a topic of its own: the tagged type's topic, then
    the nearest part or window topic."""
    hit = ts.topics.get(path) or ts.topics.get(template_of(path))
    if hit is None:
        for rx, t in ts.numbered():
            if rx.match(path) or rx.match(template_of(path)):
                hit = t
                break
    if hit is None and command:
        hit = ts.topics.get('cmd:' + command)
    if hit is not None:
        chain = [hit]
        ty = hit.get('type') or live_type
        if ty and ('type:' + ty) in ts.topics:
            chain.append(ts.topics['type:' + ty])
        return chain
    chain = [ts.topics['type:' + live_type]] if live_type and ('type:' + live_type) in ts.topics else []
    segs = segments(path)
    for n in range(len(segs) - 1, 0, -1):
        pre = '/'.join(segs[:n])
        t = ts.topics.get(pre) or ts.topics.get(template_of(pre))
        if t is not None:
            return chain + [t]
    return chain


def own_topic(ts, path):
    """The element's own topic (exact, template or numbered template), or None: what help.missing asks for."""
    t = ts.topics.get(path) or ts.topics.get(template_of(path))
    if t is not None:
        return t
    for rx, nt in ts.numbered():
        if rx.match(path):
            return nt
    return None


def plugin_param_alias(path, plugin_type):
    """#52, core/GsfHelp pluginParamAlias: a window's parameter control ("fxEditor[#mixer:3/slot:1]/params/band2Gain")
    shares its plugin's topic: the "/params/..." tail under plugin[<type>]. '' without a type, a "/params/" segment,
    or for a path that already is a plugin's."""
    if not plugin_type or path.startswith('plugin[') or '/params/' not in path:
        return ''
    return f'plugin[{plugin_type}]' + path[path.index('/params/'):]


# --- translation catalogue ---------------------------------------------------------------------------------

def po_escape(t):
    return t.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n').replace('\t', '\\t')


def render_pot(ts):
    lines = [
        '# Gridline help topics (template). Generated by tools/i18n_extract.py from help/**/*.gsfhelp: do not edit by hand.',
        '# msgctxt is the topic id, so the same English can be translated differently in two places.',
        'msgid ""',
        'msgstr ""',
        '"Content-Type: text/plain; charset=UTF-8\\n"',
        '',
    ]
    for tid in sorted(ts.order, key=lambda x: (ts.topics[x].file, x)):
        t = ts.topics[tid]
        seen = set()
        for s in t.strings():
            if s in seen:
                continue
            seen.add(s)
            lines.append(f'#: help/{t.file}:{t.line}')
            lines.append('msgctxt "' + po_escape(tid) + '"')
            lines.append('msgid "' + po_escape(s) + '"')
            lines.append('msgstr ""')
            lines.append('')
    return '\n'.join(lines)


def read_pot(path):
    """{(msgctxt, msgid)} of a .pot/.po file (single-line strings, as render_pot writes them)."""
    out = set()
    if not os.path.exists(path):
        return out

    def unq(s):
        s = s.strip()[1:-1]
        return re.sub(r'\\(.)', lambda m: {'n': '\n', 't': '\t'}.get(m.group(1), m.group(1)), s)
    ctx = None
    for line in open(path, encoding='utf-8'):
        if line.startswith('msgctxt '):
            ctx = unq(line[8:])
        elif line.startswith('msgid '):
            out.add((ctx, unq(line[6:])))
            ctx = None
    return out
