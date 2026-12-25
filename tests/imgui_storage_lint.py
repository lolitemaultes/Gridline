#!/usr/bin/env python3
"""Gridline 0.8.0: no pointer into ImGui's window storage.

ImGuiStorage::GetFloatRef, GetIntRef, GetBoolRef and GetVoidPtrRef hand out a pointer into the storage's block and add the
entry if it is missing. The next entry added, by anyone in the window, can move the block, and the pointer then points at freed
memory. Multi FX's X / Y pad held three of them and wrote through the first two after the third had moved the block. The values
are read with GetFloat / GetInt / GetBool and kept with SetFloat / SetInt / SetBool instead.

    python3 imgui_storage_lint.py <gridline dir> | --self-test
"""
import os, re, sys

PAT = re.compile(r"\bGet(?:Float|Int|Bool|VoidPtr)Ref\s*\(")


def found(text):
    """The numbers of the lines that ask for such a pointer (comments do not count)."""
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m[0].count("\n"), text, flags=re.S)
    return [n for n, line in enumerate(text.split("\n"), 1) if PAT.search(line.split("//")[0])]


def self_test():
    assert found("float *a = mem->GetFloatRef(id, 0);\nint* b = mem->GetIntRef (id + 1);\n") == [1, 2]
    assert found("/* GetBoolRef(\n */ x();\nbool* c = st->GetBoolRef(id);  // held") == [3]
    assert found("float a = mem->GetFloat(id);  // not GetFloatRef(id)\nmem->SetFloat(id, a);\n") == []
    print("ok - the self-test")
    return 0


def main():
    if sys.argv[1:] == ["--self-test"]: return self_test()
    root, files, bad = sys.argv[1], 0, []
    for folder, _, names in os.walk(os.path.join(root, "src")):
        for name in sorted(names):
            if not name.endswith((".cpp", ".h", ".inc", ".mm")): continue
            path = os.path.join(folder, name)
            with open(path, encoding="utf-8", errors="replace") as f: lines = found(f.read())
            files += 1
            bad += ["%s:%d" % (os.path.relpath(path, root), n) for n in lines]
    for b in bad: print("FAILED - %s: a pointer into ImGui's storage; read with GetFloat / GetInt, keep with SetFloat / SetInt" % b)
    if files < 500: print("FAILED - only %d source files were read" % files)
    if bad or files < 500: return 1
    print("ok - %d source files, no pointer into ImGui's storage" % files)
    return 0


sys.exit(main())
