#!/usr/bin/env python3
"""Gridline - GSF: a button that shows a name of the user's needs an id of its own. A button's path is made from its text when it has no "##id", and paths
go into crash reports: ui::TextButton(lfo.name.c_str()) put the LFO's name there. So a button whose text is put together at run time carries an id, or is
one of the texts below, each looked at: words and numbers of Gridline's own.

  python3 gsf_button_names.py <gridline folder> [--test]
"""
import glob
import os
import re
import sys

OWN = {  # file: the texts (as written) that never hold a name of the user's
    "app/AsioUi.cpp": ["t", "std::to_string(c)"],  # a sample rate, a channel count
    "app/ChannelRack.cpp": ["hl"],  # "3 hidden"
    "app/ChordEditorUi.cpp": ["ch::noteName(k)", "chordLabel(S.alts[k])", "label"],  # note and chord names
    "app/ChordStampUi.cpp": ["label"],  # a chord's kind
    "app/DisplayConfirmUi.cpp": ["revertL", "keepL"],  # with the seconds left
    "app/EditTools.cpp": ["l"],  # a note colour's number
    "app/ExportUi.cpp": ["l", '("Relink " + std::to_string(missing.found.found.size()))'],  # a part of a file name's pattern
    "app/HarmonyUi.cpp": ["lbl"],  # note and chord names
    "app/MeterUi.cpp": ["l"],  # 4/4
    "app/MixerView.cpp": ["d.choices[i]", "hidden"],  # a parameter's choices, "3 hidden"
    "app/PluginIcons.cpp": ["(name + id)", "(kTitlePad + name + id)"],  # `id` is the caller's "##id"
    "app/PluginUI.cpp": ["d->choices[i]", "label ? label : d->name"],  # a parameter's choices, its name
    "app/StemsUi.cpp": ["label"],  # "Download (80 MB)"
    "app/ToolbarUi.cpp": ["text"],  # "+ Space"
    "packs/modulation/modulation_notefx_ui.cpp": ["label"],  # a note effect's kind
    "packs/modulation/modulation_widgets_ui.cpp": ["names[i]", "label ? label : d->name"],  # a parameter's choices, its name
    "packs/spacefx/sfx_widgets.h": ["labels ? labels[i] : d->choices[i]"],
}
CALL = re.compile(r"\b(?:TextButton|PrimaryButton|DangerButton)\(")


def first_argument(text, at):
    depth, quote, i = 0, "", at
    while i < len(text):
        c = text[i]
        if quote:
            if c == "\\":
                i += 1
            elif c == quote:
                quote = ""
        elif c in "\"'":
            quote = c
        elif c in "([{":
            depth += 1
        elif c in ")]}":
            if depth == 0:
                break
            depth -= 1
        elif c == "," and depth == 0:
            break
        i += 1
    return " ".join(text[at:i].split())


def missing(name, text):
    """The buttons whose text is a std::string without an id, and not one of the texts above."""
    res = []
    for m in CALL.finditer(text):
        arg = first_argument(text, m.end())
        cut = re.match(r"(?:theme::)?fit(?:Text)?\(", arg)  # (a text cut to its room)
        if not (arg.endswith(".c_str()") or cut) or re.search(r"\btr\(", arg):
            continue
        words = arg[: -len(".c_str()")] if arg.endswith(".c_str()") else arg
        if '"##' in words or "##" in "".join(re.findall(r'"([^"]*)"', words)) or words in OWN.get(name, []):
            continue
        # the text is a variable: its own line may carry the id
        if re.fullmatch(r"\w+", words):
            made = [l for l in text[: m.start()].split("\n")[-30:] if re.search(r"\b%s\s*(=|\+=)" % words, l)]
            if made and '##' in made[-1]:
                continue
        res.append((text.count("\n", 0, m.start()) + 1, arg))
    return res


if "--test" in sys.argv:
    assert missing("app/X.cpp", "if (ui::TextButton(lfo.name.c_str(), on)) go();") == [(1, "lfo.name.c_str()")]
    assert missing("app/X.cpp", 'if (ui::TextButton((lfo.name + "##lfo").c_str(), on)) go();') == []
    assert missing("app/X.cpp", 'const std::string l = name + "##go";\nui::PrimaryButton(l.c_str());') == []
    assert missing("app/X.cpp", 'std::string l = name;\nui::DangerButton(l.c_str());') == [(2, "l.c_str()")]
    assert missing("app/X.cpp", 'ui::TextButton("Save", f(a, b));') == []
root = os.path.join(sys.argv[1], "src")
bad = 0
for p in sorted(sum((glob.glob(os.path.join(root, "**", e), recursive=True) for e in ("*.cpp", "*.h", "*.inc")), [])):
    name = os.path.relpath(p, root).replace(os.sep, "/")
    with open(p, encoding="utf-8") as f:
        for line, arg in missing(name, f.read()):
            print("FAIL: %s:%d: %s has no id: add \"##<id>\" (a name of the user's must not get into a path)" % (name, line, arg))
            bad += 1
print("%d buttons without an id" % bad)
sys.exit(1 if bad else 0)
