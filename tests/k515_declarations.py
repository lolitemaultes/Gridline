#!/usr/bin/env python3
"""K-515: a type is announced with the word it is defined with.

"struct App;" in one header and "class App { ... }" in another is valid C++, but Microsoft's compiler puts
struct or class into the link name: two files that see it differently may not link. Clang and MSVC warn about
it, GCC says nothing. This reads every source under src/ (no compiler) and compares each announcement
("struct X;", "class X;", "friend class X;") with the definition of the same X in the same namespace.

    k515_declarations.py <gridline folder>
    k515_declarations.py --self-test
"""
import os
import re
import sys
import tempfile

EXT = (".h", ".hpp", ".inc", ".cpp", ".cc", ".mm")
TOKEN = re.compile(r"[A-Za-z_]\w*|::|[{};:()\[\]<>=,&*]")
NOISE = re.compile(
    r'//[^\n]*|/\*.*?\*/|\b(?:u8|[uUL])?R"([^(\s\\]*)\(.*?\)\1"|"(?:\\.|[^"\\\n])*"|(?<![0-9A-Za-z_])\'(?:\\.|[^\'\\\n])+\'', re.S)


def _blank(m):
    return "\n" * m.group(0).count("\n") + " "


def scan(text, name):
    """[(kind, "struct" or "class", qualified name, line)] with kind "says" or "is"."""
    text = NOISE.sub(_blank, text)
    toks, branch, line = [], [], 0
    cont = False
    for raw in text.split("\n"):
        line += 1
        s = raw.strip()
        if cont or s.startswith("#"):  # directives are not code, but #else starts again from the #if
            if not cont:
                d = re.match(r"#\s*(\w+)", s)
                d = d.group(1) if d else ""
                if d in ("if", "ifdef", "ifndef", "elif", "else", "endif"):
                    toks.append(("#" + ("if" if d.startswith("if") else "else" if d.startswith("el") else d), line))
            cont = s.endswith("\\")
            continue
        toks += [(t, line) for t in TOKEN.findall(raw)]
    out, scopes, pending = [], [], None  # scopes: a namespace's or type's name, or None for any other brace
    i, n = 0, len(toks)
    word = lambda k: toks[k][0] if k < n else ""
    named = lambda s: [p for x in s if x for p in x.split("::")]
    while i < n:
        t, ln = toks[i]
        if t == "#if":
            branch.append(list(scopes))
        elif t == "#else" and branch:
            scopes = list(branch[-1])
        elif t == "#endif" and branch:
            branch.pop()
        elif t == "namespace" and word(i - 1) != "using":
            j, parts = i + 1, []
            while word(j) not in ("{", ";", "=", ""):
                if re.match(r"\w", word(j)) and word(j) != "inline":
                    parts.append(word(j))
                j += 1
            if word(j) == "{":
                scopes.append("::".join(parts) or "(%s)" % name)  # a nameless one belongs to its file
                i = j
        elif t in ("struct", "class") and (i == 0 or word(i - 1) != "enum"):
            j, depth = i + 1, 0
            while word(j) in ("[", "alignas", "__declspec", "__attribute__"):  # attributes before the name
                while word(j) not in ("[", "("):
                    j += 1
                while True:
                    depth += (word(j) in ("[", "(")) - (word(j) in ("]", ")"))
                    j += 1
                    if depth <= 0 or j >= n:
                        break
            parts = []
            while re.match(r"[A-Za-z_]", word(j)):
                parts.append(word(j))
                j += 1
                if word(j) != "::":
                    break
                j += 1
            if parts:
                if word(j) == "final":
                    j += 1
                if word(j) == ";":
                    if word(i - 1) == "friend":  # it names a type of the namespace around, where it says no more
                        spaces = [x for x, kind in zip(scopes, kinds(scopes, spaces_seen)) if kind]
                        out.append(("says", t, "::".join(named(spaces) + parts), ln))
                    elif None not in scopes:
                        out.append(("says", t, "::".join(named(scopes) + parts), ln))
                elif word(j) in ("{", ":") and word(j + 1) != ":":
                    if None not in scopes:
                        out.append(("is", t, "::".join(named(scopes) + parts), ln))
                    pending = "::".join(parts)
                    i = j - 1
        elif t == ";":
            pending = None
        elif t == "{":
            scopes.append(pending)
            pending = None
        elif t == "}" and scopes:
            scopes.pop()
        if t == "namespace" and scopes:
            spaces_seen.add(scopes[-1])
        i += 1
    return out


spaces_seen = set()  # the names that are namespaces (a friend is looked up there, not in the type it stands in)


def kinds(scopes, spaces):
    return [bool(x) and x in spaces for x in scopes]


def check(root):
    says, defs = [], {}
    count = 0
    for folder, dirs, files in os.walk(os.path.join(root, "src")):
        dirs.sort()
        for f in sorted(files):
            if not f.endswith(EXT):
                continue
            p = os.path.join(folder, f)
            rel = os.path.relpath(p, root).replace(os.sep, "/")
            with open(p, encoding="utf-8", errors="replace") as fh:
                found = scan(fh.read(), rel)
            count += 1
            for kind, word, name, line in found:
                if kind == "says":
                    says.append((name, word, "%s:%d" % (rel, line)))
                else:
                    defs.setdefault(name, []).append((word, "%s:%d" % (rel, line)))
    bad, matched = [], 0
    for name, word, where in says:
        d = defs.get(name)
        if not d:
            continue
        matched += 1
        if all(w != word for w, _ in d):
            bad.append('%s: "%s %s;", but %s says %s' % (where, word, name.split("::")[-1], d[0][1], d[0][0]))
    return bad, matched, count


def self_test():
    cases = [  # (files, what must be found)
        ({"a.h": "namespace gl {\nstruct App;\n}\n", "b.h": "namespace gl {\nclass App {\n int x;\n};\n}\n"}, ["a.h:2"]),
        ({"a.h": "namespace gl { class App; }\n", "b.h": "namespace gl { class App final : Base { }; }\n"}, []),
        ({"a.h": "namespace gl::x { struct S; }\n", "b.h": "namespace gl { namespace x { class S : B { }; } }\n"}, ["a.h:1"]),
        ({"a.h": "namespace a { struct S; }\n", "b.h": "namespace b { class S { }; }\n"}, []),  # another type of that name
        ({"a.cpp": "namespace { struct S; class S { }; }\n"}, ["a.cpp:1"]),
        ({"a.cpp": "namespace { struct S; }\n", "b.cpp": "namespace { class S { }; }\n"}, []),  # each file its own
        ({"a.h": "struct P { class In; };\nstruct P::In { int a; };\n"}, ["a.h:1"]),
        ({"a.h": "namespace gl {\nclass B { friend struct C; };\nclass C { };\n}\n"}, ["a.h:2"]),
        ({"a.h": "// struct App;\nconst char* s = \"struct App;\";\nclass App { };\n"}, []),
        ({"a.h": "template <class T> struct V;\ntemplate <class T> class V { };\nenum class E : int;\nstruct E2 { };\n"}, ["a.h:1"]),
        ({"a.h": "#if X\nnamespace a {\n#else\nnamespace a {\n#endif\nstruct S;\n}\nclass S { };\n"}, []),
        ({"a.h": "#if X\nvoid f() {\n#else\nvoid g() {\n#endif\n}\nstruct S;\nclass S { };\n"}, ["a.h:7"]),
        ({"a.h": "class alignas(16) S { };\nstruct S;\n"}, ["a.h:2"]),
    ]
    fails = 0
    for k, (files, want) in enumerate(cases):
        with tempfile.TemporaryDirectory() as tmp:
            os.makedirs(os.path.join(tmp, "src"))
            for f, t in files.items():
                with open(os.path.join(tmp, "src", f), "w") as fh:
                    fh.write(t)
            got = [b.split(": ")[0][4:] for b in check(tmp)[0]]
        if got != want:
            fails += 1
            print("FAIL case %d: found %r, expected %r" % (k + 1, got, want))
    print("k515 declarations self-test: %s" % ("ok, %d cases" % len(cases) if not fails else "%d failed" % fails))
    return 1 if fails else 0


def main():
    if sys.argv[1:] == ["--self-test"]:
        return self_test()
    bad, matched, count = check(sys.argv[1])
    for b in bad:
        print(b)
    if matched < 100:  # the reader has lost its way: nothing compared is no pass
        print("only %d announcements found their definition in %d files" % (matched, count))
        return 1
    print("k515 declarations: %d announcements compared in %d files, %d say another word than the definition" % (matched, count, len(bad)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
