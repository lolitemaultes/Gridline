#!/usr/bin/env python3
"""Gridline - extracts every translatable UI string into the template catalogue.

    python3 tools/i18n_extract.py            # writes assets/i18n/gridline.pot
    python3 tools/i18n_extract.py --check    # exit 1 when the template is out of date
    (it also drops catalogue entries for texts the interface no longer has; --check fails while any are left,
    and on a word of AMBIGUOUS shown without its sense: C_("context", "text"), K-545b)
    (also assets/i18n/help.pot: the help topics' title, summary, keywords and body paragraphs, help/**/*.gsfhelp)

Collected (src/app, src/packs/*/*_ui.cpp, src/collab, src/core/Keymap.cpp, src/core/ProjectFiles.cpp, src/core/PluginStandIn.cpp, src/core/LayoutPreset.cpp,
src/core/MenuStyle.cpp, src/core/SmoothScore.cpp, src/core/SuiteInstall.cpp, src/engine/Chop.cpp,
src/engine/ProjectLoad.cpp, src/plugin .cpp and .mm):
  * i18n::tr("...") and i18n::N_("...") literals (N_ marks text translated later);
  * the English text handed to the widgets that translate themselves:
    ui::Hint, ui::Tooltip, ui::Label, ui::BeginSection, ui::TextButton / PrimaryButton (label, hint),
    ui::DangerButton (label, hint), ui::IconButton / ui::ToggleIcon (hint), ui::EmptyState, formLabel / label,
    dialogTitle, openPrompt, roleColour, ui::BeginDockWindow / ui::windowTitle (window titles),
    ui::confirmTheme (what changed; confirmation titles are marked N_),
    browser sectionHeader / folderSection / emptyLine;
  * App::notify messages: a literal, or the leading literal of "text: " + ... (the
    runtime translates the leading part, i18n::trMessage);
  * a card's button labels (Toast::Action, translated when the card draws them): {"Label", [...] lambda} in a
    notifyAction(...) call, a std::vector<Toast::Action> initializer, or a push_back / emplace_back onto one.
A literal starting with "##" or with fewer than two letters is an id, not text.
Translators copy gridline.pot to <code>.po (e.g. de.po), fill in msgstr and add
"Language-Name: Deutsch\\n" to the header; Settings > General lists it.
"""
import glob
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
OUT = os.path.join(ROOT, "assets", "i18n", "gridline.pot")
HELP_OUT = os.path.join(ROOT, "assets", "i18n", "help.pot")  # K-482 H3: help topics, msgctxt = topic id

# function name -> argument indexes holding English text (None = every literal argument)
HELPERS = {
    "Hint": [0], "Tooltip": [0], "Label": [0], "BeginSection": [0], "TextButton": [0, 3], "PrimaryButton": [0, 2], "DangerButton": [0, 3], "IconButton": [4],
    "ToggleIcon": [4], "EmptyState": [3, 4], "formLabel": [0], "rowLabel": [0], "label": [0], "dialogTitle": [1, 2],
    "openPrompt": [0], "regionWord": [0], "roleColour": [1, 2], "BeginDockWindow": [0], "windowTitle": [0],
    "sectionHeader": [0], "folderSection": [1, 4], "emptyLine": [0], "notify": [0],
    # K-545e: the hint bar (App::setHint): a literal hint, or one of two by a condition.
    "setHint": [0],
    # J-77: Keep / Revert confirmations (title, row caption; what changed).
    "confirmTheme": [2],
    # K-112b: layout parts (LayoutParts.cpp): strip slot hints, inspector card labels and hints.
    "stripSlot": [5], "cardRow": [1, 3], "cardStepper": [1, 7],
    # c080: Smooth's channel card (LayoutParts.cpp): its label rows (label, hint) and switches (hint).
    "cardPickRow": [3, 6], "cardSwitch": [9],
    # K-106: the Tracker band's widgets (TrackerFrame.cpp): bevel buttons, radio and check rows, steppers,
    # readouts and box titles (label, hint), and the settings screen's check rows.
    "bevelButton": [2, 6], "radioRow": [2, 6], "checkRow": [2, 6], "stepper": [2, 7], "readout": [1, 6], "boxTitle": [2],
    "checkSetting": [1, 6],
    # K-106: the Tracker's Collaboration page (CollabUiTracker.inc): buttons, check rows, labels, box titles.
    "tButton": [2, 6], "tButtonRight": [3, 4], "tCheck": [3, 5], "tLabel": [1], "tBox": [5],
    # K-325: the recording windows' controls in each layout's style (RecordLook.h).
    "rlLabel": [0], "rlButton": [1, 4], "rlChoice": [6], "rlToggle": [3], "rlSection": [0],
    # N59-10: i18n::plural(n, one, other): both forms of a counted sentence.
    "plural": [1, 2],
    # K-535: i18n::pluralf(n, one, other, args...): both forms of a counted sentence with more in it.
    "pluralf": [1, 2],
    # K-535: i18n::pluralForm(n, one, other): the chosen form left unformatted (a drag widget's format).
    "pluralForm": [1, 2],
    # TRK-1118: the Tracker instrument menu's rows (TrackerFrame.cpp insMenuItem: label first).
    "insMenuItem": [0],
    # K-347: Seltmann's Tracker screens (seltmann_tracker_ui.cpp): the band's cells (label, hint).
    "sButton": [1, 2], "sRadio": [1, 2], "sCheck": [1, 2], "sStepper": [1, 3], "sDrag": [1, 2], "sCaption": [0],
    # c080: the plugin header's switches (PluginUI.h): pui::choiceSwitch(a, t, param, caption, hint).
    "choiceSwitch": [3, 4],
}
# K-545j: one file's own drawing helpers that translate their labels and hints: file -> {name: argument indexes}.
FILE_HELPERS = {
    # (their own headings, drawn by ui::Label, and rows drawn by insMenuItem)
    "src/app/ChordEditorUi.cpp": {"wordButton": [1, 3]},
    "src/app/EditTools.cpp": {"section": [0]}, "src/app/TopBar.cpp": {"section": [0]}, "src/app/AutomationEditor.cpp": {"section": [0]},
    "src/app/ChannelSettings.cpp": {"heading": [0]}, "src/app/TrackerFrame.cpp": {"item": [0]},
    "src/app/ClipEditor.cpp": {"button": [4, 6], "knobP": [4], "knobF": [8], "ptoggle": [6, 7], "pseg": [8],
                              "knob": [1], "chan": [1], "toggle": [1, 2], "segc": [3]},
    "src/packs/synths/dcosynth_ui.cpp": {"fad": [4], "tog": [4], "face": [4], "combo": [4], "knob": [4], "togRow": [1], "seg": [4],
                                         "unusedWash": [5]},
    # (the round 21 helpers, b21_ui.h, and the file's own card layout)
    "src/packs/models/twinstring_ui.cpp": {"knob": [6, 10], "toggleCell": [7, 9], "comboCell": [7], "card": [5, 7], "next": [1, 3]},
    "src/packs/models/stepbass_ui.cpp": {"next": [1, 3]}, "src/packs/models/membrane_ui.cpp": {"next": [1, 3]},
    "src/packs/synths/matrixfm_ui.cpp": {"viewButton": [7, 8], "tr": [0]},
    "src/packs/terrace/terrace_columns.inc": {"title": [3], "cap": [4], "labelled": [3], "sw": [6, 9], "field": [7], "knob2": [6], "dragField": [6]},
}
# c080: the plugin header's switch rows built in a pack (a chain of row.choice(...).toggle(...) calls on a
# header row helper): the text arguments of each method, matched only when called on an object.
ROW_HELPERS = {"choice": [3, 4], "values": [1, 4], "toggle": [1, 2], "button": [0, 1]}
# The Dusk Grid editor kit (DuskGridUi.h), called as dusk::<name>: the text arguments it translates.
DUSK_HELPERS = {
    "knob": [7], "tintKnob": [7], "valueBar": [8], "comboField": [8], "togglePill": [8], "tintToggle": [8],
    "caption": [4], "cardTitle": [3], "readout": [5], "infoBar": [5],
}
# K-545k: the kit's second set (dusk::lg::, called as lg::<name> or with "using namespace"-free prefixes) and the synth kit
# (synths_dusk_ui.h, duskx::): the text arguments each one translates. A named array of literals counts too
# (static const char* kNames[] = {"One", "Two"}; lg::seg(..., kNames, 2)).
NS_HELPERS = {
    "lg": {"card": [6], "rowCaption": [4], "knob": [7], "seg": [8], "segment": [11], "toggle": [8], "button": [6, 8], "field": [9],
           "valueBar": [8], "combo": [8], "levelFader": [8], "momentaryButton": [8, 10], "routeField": [8, 12]},
    "duskx": {"segSwitchTone": [8], "pageTabs": [3, 12], "actionButton": [7, 10], "cardHead": [4], "toggleTone": [8], "sectionPower": [7]},
    "b16": {"block": [6]},
    # the round 21 and effect cards (k401fx_ui.h, b21_ui.h): caption and the note at its right
    "k401fx": {"heading": [4, 5], "section": [5, 7], "tag": [3], "knob": [6], "knobRow": [3], "cellToggle": [7], "segCell": [7], "veil": [5],
               "comboCell": [7], "lamp": [7]},
    "b21": {"card": [5, 7], "hintOver": [6], "knob": [6, 10], "toggleCell": [7, 9], "comboCell": [7]},
    "dusk": {"segSwitch": [8], "tintSeg": [8], "readoutSpan": [5], "onOff": [8]},
}
NS_CALL = re.compile(r"\b(" + "|".join(NS_HELPERS) + r")::(\w+)\s*\(")
# Helpers called on an object (a.notify(...)).
MEMBER_HELPERS = {"notify", "setHint"}
# notify translates a message by its longest leading part (trMessage); setHint only a whole text (K-545e).
LEAD_HELPERS = {"notify"}
CONV = re.compile(r"%[-+ #0]*(\d+|\*)?(\.(\d+|\*))?[hlLzjt]*[diouxXeEfgGcspn%]")
STR = r'"(?:[^"\\]|\\.)*"'
LITS = re.compile(r"^\s*((?:" + STR + r"\s*)+)$")
TERN = re.compile(r"^\s*[^\"?]+\?\s*(" + STR + r")\s*:\s*(" + STR + r")\s*$")
# "text: " + value / std::string("text ") + value: the leading literal.
LEAD = re.compile(r"^\s*(?:std::string\(\s*)?(" + STR + r")\s*\)?\s*\+")


def source_files():
    files = glob.glob(os.path.join(ROOT, "src", "app", "*.cpp")) + glob.glob(os.path.join(ROOT, "src", "app", "*.h"))
    files += glob.glob(os.path.join(ROOT, "src", "app", "*.inc"))  # K-106: code included by a .cpp (CollabUiTracker.inc)
    files += glob.glob(os.path.join(ROOT, "src", "packs", "*", "*_ui.cpp"))
    files += glob.glob(os.path.join(ROOT, "src", "packs", "*", "*_ui.h"))  # editor parts kept in headers (the SFZ view)
    files += glob.glob(os.path.join(ROOT, "src", "packs", "*", "*.inc"))  # c080: editor parts included by a *_ui.cpp (junction_stage.inc, terrace_columns.inc)
    files += [os.path.join(ROOT, "src", "core", "TrackerKeys.cpp")]  # K-106 cp25: the Tracker help's key table (N_)
    files += [os.path.join(ROOT, "src", "packs", "edison", "edison_info.cpp")]  # K-544: Loupe's record choices (N_), shown by comboField
    files += [os.path.join(ROOT, "src", "core", "Keymap.cpp")]
    files += [os.path.join(ROOT, "src", "core", "ExternalDrop.cpp")]  # J-75: drop hints ("Drop to add 3 audio clips ...")
    files += [os.path.join(ROOT, "src", "core", "ProjectFiles.cpp")]  # J-78: open / save dialog file types (N_)
    files += [os.path.join(ROOT, "src", "core", "PluginStandIn.cpp")]  # J-132: stand-in notices ("Not installed: ...")
    files += [os.path.join(ROOT, "src", "core", n) for n in ("LayoutPreset.cpp", "MenuStyle.cpp", "SetupTour.cpp", "DrumStaff.cpp", "SmoothScore.cpp")]  # layout names, menu titles, setup/tour, drum names, key names (N_)
    files += [os.path.join(ROOT, "src", "core", "SuiteInstall.cpp")]  # K-484: the plugin picker's count and Settings' status lines
    files += [os.path.join(ROOT, "src", "core", "Harmony.cpp")]  # K-477 H2: a note's role in a chord ("3rd", "flat 5th"; N_)
    files += [os.path.join(ROOT, "src", "core", n) for n in ("MidiSync.cpp", "Mastering.cpp", "Params.cpp", "Remote.cpp")]  # sync sources, mastering presets (N_), a send's automation row
    files += [os.path.join(ROOT, "src", "core", "SongTools.cpp")]  # K-477 H6: next-chord suggestion lines (N_)
    files += [os.path.join(ROOT, "src", "core", "Locations.cpp")]  # K-358 R1: a range location's length ("%d bars")
    files += [os.path.join(ROOT, "src", "core", "A11yPoints.cpp")]  # K-475: why a key moves no point of a graph (N_)
    files += [os.path.join(ROOT, "src", "core", "Params.cpp")]  # K-685: the names of MIDI controllers and why one is not offered (N_)
    files += [os.path.join(ROOT, "src", "engine", "Chop.cpp")]  # PL-13: chop preset names and hints (N_)
    files += [os.path.join(ROOT, "src", "engine", "ProjectLoad.cpp")]  # J-167: the loading window's log lines (N_)
    files += [os.path.join(ROOT, "src", "engine", "ExportJob.cpp")]  # K-94: what an export waits for (N_)
    files += [os.path.join(ROOT, "src", "engine", "ClipTools.cpp")]  # an edited copy's channel name ("%s (edited)")
    files += glob.glob(os.path.join(ROOT, "src", "plugin", "*.cpp"))  # PH-09: the plugin build's own panel and messages
    files += glob.glob(os.path.join(ROOT, "src", "plugin", "*.mm"))  # J-64: Cocoa views, hosted plugins' windows, Audio Unit
    files += glob.glob(os.path.join(ROOT, "src", "collab", "*.cpp"))  # J-111: collaboration messages (codes, refusals, connection test)
    # K-545: names a menu shows (launch grids, pad and follow modes, curve shapes, chord notes, recording targets)
    files += [os.path.join(ROOT, "src", "core", n) for n in ("Arrangements.cpp", "Automation.cpp", "ChordTools.cpp", "MidiRecord.cpp")]
    files.append(os.path.join(ROOT, "src", "packs", "edison", "edison_ops_dsp.cpp"))  # Loupe's fade curves
    files.append(os.path.join(ROOT, "src", "core", "MenuParity.cpp"))  # the frame rates of the song position menu
    files.append(os.path.join(ROOT, "src", "core", "TrackIconSet.cpp"))  # J-211: track icon and category names
    files.append(os.path.join(ROOT, "src", "core", "ProjectInterop.cpp"))  # K-47: what a running export is doing (N_)
    files.append(os.path.join(ROOT, "src", "core", "DawProject.cpp"))  # K-561: the same for the DAWproject export (N_)
    files.append(os.path.join(ROOT, "src", "core", "StageRoomOps.cpp"))  # Stage rooms: default room and space track names
    files.append(os.path.join(ROOT, "src", "core", "flp", "FlpExport.cpp"))  # K-538: the FL export report's note on settings that follow the song (N_)
    files.append(os.path.join(ROOT, "src", "core", "HydrogenKit.cpp"))  # K-162: the drum kit import report (N_)
    files.append(os.path.join(ROOT, "src", "core", "Toolbar.cpp"))  # the control bar parts and sections (N_)
    files.append(os.path.join(ROOT, "src", "core", "ReceiptDetail.cpp"))  # K-321g: Track Receipt's "recognisable" reasons (N_)
    files.append(os.path.join(ROOT, "src", "core", "InstrumentGuide.cpp"))  # GitHub #73: the instrument guide lines (N_)
    files.append(os.path.join(ROOT, "src", "core", "PluginInfo.cpp"))  # K-545i: the pan value ("Centred", "%.0f%% left")
    files.append(os.path.join(ROOT, "src", "core", "KeyCaps.cpp"))  # GitHub #79: My keys say choices, "no key" (N_, tr)
    files += [os.path.join(ROOT, "src", "core", n) for n in ("StageMap.cpp", "StageArrange.cpp", "MixerOps.cpp")]  # the Stage: words, roles, presets (N_)
    # K-535: files that mark text but were never read (tests/k535_i18n_sources.py keeps this list whole)
    files += [os.path.join(ROOT, "src", "core", n) for n in (
        "CollabChat.cpp", "CommandPalette.cpp", "FileDialogModel.cpp", "KeyCaps.h", "Lfo.cpp", "RecordSetup.cpp",
        "StageRooms.h", "XmCompat.cpp")]  # chat lines, palette, file dialog, key names, LFO shapes, record setup, rooms, strict .xm
    files.append(os.path.join(ROOT, "src", "core", "TracerEcho.cpp"))  # K-545k: Tracer's echo note
    files += [os.path.join(ROOT, "src", "engine", n) for n in ("MarkerAreas.cpp", "SourceRender.cpp")]
    files += [os.path.join(ROOT, "src", "host", n) for n in ("PluginHealth.cpp", "PluginReport.cpp")]
    files += [os.path.join(ROOT, "src", "packs", "seltmann", "seltmann_editor_dsp.cpp"),
              os.path.join(ROOT, "src", "packs", "spacefx", "sfx_widgets.h"),
              os.path.join(ROOT, "src", "packs", "models", "models_dusk.h"),  # K-542: "Sustain" on the shared envelope graph
              os.path.join(ROOT, "src", "packs", "tracker", "tracker_session.cpp"),
              os.path.join(ROOT, "src", "packs", "plasma", "plasma_info.cpp")]  # K-545i: Plasma's choice names (ch lists, drawn translated)
    return sorted(files, key=lambda p: p.replace(os.sep, "/"))


def decode(lit_seq):
    """C string literal(s) -> text (UTF-8)."""
    out = bytearray()
    for lit in re.findall(STR, lit_seq):
        body, i = lit[1:-1], 0
        while i < len(body):
            c = body[i]
            if c != "\\":
                out += c.encode("utf-8")
                i += 1
                continue
            n = body[i + 1]
            if n == "x":
                m = re.match(r"[0-9a-fA-F]+", body[i + 2:])
                out.append(int(m.group(0), 16) & 0xFF)
                i += 2 + len(m.group(0))
            elif n in "01234567":
                m = re.match(r"[0-7]{1,3}", body[i + 1:])
                out.append(int(m.group(0), 8) & 0xFF)
                i += 1 + len(m.group(0))
            else:
                out += {"n": b"\n", "t": b"\t", "r": b"\r", "\\": b"\\", '"': b'"', "'": b"'", "?": b"?"}.get(n, n.encode())
                i += 2
    return out.decode("utf-8", errors="replace")


def is_text(t):
    if t.startswith("##"):
        return False
    vis = CONV.sub("", t.split("##")[0])
    return len(re.findall(r"[A-Za-z]", vis)) >= 2


def split_args(s, i):
    args, depth, start, j = [], 0, i, i
    while j < len(s):
        c = s[j]
        if c == '"' or c == "'":
            q = c
            j += 1
            while j < len(s) and s[j] != q:
                j += 2 if s[j] == "\\" else 1
        elif c in "([{":
            depth += 1
        elif c in ")]}":
            if depth == 0:
                args.append(s[start:j])
                return args
            depth -= 1
        elif c == "," and depth == 0:
            args.append(s[start:j])
            start = j + 1
        j += 1
    return []


def strip_comments(s):
    # Keeps line numbers: comments become spaces (string literals are left alone).
    out, i, n = [], 0, len(s)
    while i < n:
        c = s[i]
        if c == '"' or c == "'":
            q, j = c, i + 1
            while j < n and s[j] != q:
                j += 2 if s[j] == "\\" else 1
            out.append(s[i:j + 1])
            i = j + 1
        elif s.startswith("//", i):
            j = s.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif s.startswith("/*", i):
            j = s.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", s[i:j]))
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def texts_in_arg(arg, lead=False):
    m = LITS.match(arg)
    if m:
        return [decode(m.group(1))]
    m = TERN.match(arg)
    if m:
        return [decode(m.group(1)), decode(m.group(2))]
    if lead:
        m = LEAD.match(arg)
        if m:
            return [decode(m.group(1)).rstrip(" :")]
    return []


def branch_texts(arg):
    return [t for t in branch_literals(arg) if re.sub(r"\b(ms|dB|Hz|kHz|ct|st|s)\b|[^A-Za-z]", "", CONV.sub("", t))]


def branch_literals(arg):
    """K-545: every whole literal an argument can be: nested conditions, and the names in a knob row's {param, "Name"} list."""
    arg = CTX.sub("0", arg)
    if arg.lstrip().startswith("{"):
        return [decode(x) for x in re.findall(r",\s*(" + STR + r")\s*(?=[,}])", arg)] + [
            decode(x) for x in re.findall(r"[?:]\s*(" + STR + r")\s*(?=[:,}])", arg)]
    if "?" not in arg or arg.lstrip().startswith("["):
        return []
    return [decode(m) for m in re.findall(r"(?<=[?:(])\s*((?:" + STR + r"\s*)+)(?=[:)]|$)", arg)]


def array_texts(s, name, before):
    """K-545k: the literals of the array of labels `name` nearest above position `before` (comment-free source)."""
    best = None
    for m in re.finditer(r"const char\s*\*\s*(?:const\s+)?" + re.escape(name) + r"\s*\[[^\]]*\]\s*=?\s*\{", s):
        if best is None or m.start() < before:
            best = m
    return [decode(x) for x in re.findall(STR, CTX.sub("", bracket_region(s, best.end())))] if best else []


# K-545h: Plasma's label helpers (plasma_ui.h) and the argument holding the label (a brace list of labels for the
# segment rows); they translate at draw time (measure / put).
PLASMA_HELPERS = {"text": 3, "textL": 3, "textLR": 3, "textHeavyL": 3, "textC": 3, "textR": 3, "textHeavy": 3, "labelBeside": 4, "textWrap": 4, "sgSeg": 6, "segPick": 6,
                  "button": 6, "segments": 6, "btnLook": 6, "stageHead": 1, "card": 5,
                  "setupCard": 5, "setupRow": (4, 5), "wrapped": 4,
                  "capsText": 3, "libHead": 2, "caption": 4, "dataCheck": 5, "folderRow": 3, "ch": 1}
PLASMA_CALL = re.compile(r"\b(" + "|".join(PLASMA_HELPERS) + r")\s*\(")
CTX = re.compile(r"\bC_\(\s*(" + STR + r")\s*,\s*(" + STR + r")\s*\)")
# K-545b: English words with more than one sense in the interface. Every place that shows one gives its sense
# with C_("context", "text"), so each language can word each sense; --check fails on a bare one.
AMBIGUOUS = {"Tick", "Notes", "Join", "Back", "Time", "Step", "Root note", "Smooth", "Start", "Trim", "Invert", "Cut"}
ACTION_LABEL = re.compile(r"\{\s*(?:i18n::N_\(\s*)?(" + STR + r")\s*\)?\s*,\s*\[")


def bracket_region(s, i):
    """The text from s[i] (just after an opening bracket) to its closing bracket."""
    depth, j = 0, i
    while j < len(s):
        c = s[j]
        if c in "\"'":
            q, j = c, j + 1
            while j < len(s) and s[j] != q:
                j += 2 if s[j] == "\\" else 1
        elif c in "([{":
            depth += 1
        elif c in ")]}":
            if depth == 0:
                return s[i:j]
            depth -= 1
        j += 1
    return s[i:]


def action_labels(s):
    """K-472 V7 follow-up: the literal labels of a card's buttons (Toast::Action) in comment-free source text."""
    spans = [bracket_region(s, m.end()) for m in re.finditer(r"\bnotifyAction\s*\(", s)]
    spans += [bracket_region(s, m.end()) for m in re.finditer(r"std::vector<Toast::Action>\s+\w+\s*\{", s)]
    for n in set(re.findall(r"std::vector<Toast::Action>\s+(\w+)", s)):
        spans += [bracket_region(s, m.end()) for m in re.finditer(r"\b" + n + r"\s*\.\s*(?:push_back|emplace_back)\s*\(", s)]
    out = []
    for sp in spans:
        out += [decode(lit) for lit in ACTION_LABEL.findall(sp)]
    return out


# K-545k: a built-in plugin's parameter names and choice names, as the catalogue files declare them
# (p.params[X] = lin("Name", ...) / choice("Name", {"One", "Two"}, ...)). The editors' hints show them translated.
# Preset names and the presets' values stay as they are. A word of AMBIGUOUS is left to the editors' C_ senses.
PARAM_DECL = re.compile(r"\bparams?\s*\[[^\]]+\]\s*=\s*\w+\s*\(")


# K-545m: catalogue files whose parameters are named through short local helpers (P(DcCutoff, "Cutoff")) or lists: every
# literal between the two marks is a name, a choice or the two halves of a numbered name.
NAME_REGIONS = {"src/core/NoteTools.cpp": [("scales() {", "bool inScale(")], "src/core/ChordTools.cpp": [("rhythms() {", "Tick chordLength("), ("qualities() {", "\n}\n")],
                "src/core/MidiRecord.cpp": [("chordTypeName(ChordType c) {", "\n}\n")], "src/core/Params.cpp": [("case SongParam::Tempo:", "std::string paramDisplayName(")], "src/app/LayoutParts.cpp": [("kParts[] = {", "\n};\n")],  # K-545: the scale lists translate the names they show
                "src/packs/synths/dco_info.cpp": [("dcoSourceNames() {", "PluginInfo dcoSynthInfo"), ("pwSrc = {", "p.presets = {")],
                "src/packs/models/strings_info.cpp": [("q[TsLevel]", "const char* sn[2]"), ("q[TsSaturation]", "p.presets")],
                "src/packs/synths/matrixfm_info.cpp": [("q[MModel]", "for (int b = 0; b < 3"), ("q[FxPan]", "for (int d"), ("q[RvOn]", "artParams(q")],
                "src/packs/terrace/terrace.h": [("kLfoRateNames[", "enum LfoShape")]}
NUMBERED = re.compile(r"([A-Z][A-Za-z ]*) \d+ (\S.*)")


def param_texts():
    out = []
    files = sorted(glob.glob(os.path.join(ROOT, "src", "packs", "*", "*_info.cpp")) + [os.path.join(ROOT, "src", "core", "PluginInfo.cpp")]
                   + [os.path.join(ROOT, f) for f in NAME_REGIONS if not f.endswith("_info.cpp")],
                   key=lambda p: p.replace(os.sep, "/"))
    for path in files:
        rel = os.path.relpath(path, ROOT).replace(os.sep, "/")  # (the template names files the same way on Windows)
        s = strip_comments(open(path, encoding="utf-8", errors="replace").read())
        # K-545l: a setting's choices, written out or as a list of the file with a name ("kFilterTypes")
        lists = {m.group(1): m.group(2) for m in re.finditer(r"std::vector<std::string>\s+(k\w+)\s*=\s*\{([^{}]*)\}", s)}

        def choices(args):
            return [decode(x) for a in args for x in re.findall(STR, a if a.strip().startswith("{") else lists.get(a.strip(), ""))]

        for m in PARAM_DECL.finditer(s):
            args = split_args(s, m.end())
            texts = (texts_in_arg(args[0]) if args else []) + choices(args[1:])
            out += [(t, rel) for t in texts if is_text(t) and t not in AMBIGUOUS]
        # K-545l: numbered names ("Tap " + std::to_string(k + 1) + " ", then lin(t + "input pan", ...)): the part and
        # the setting are an entry each (i18n::trParam puts them together)
        parts = {}
        for m in re.finditer(r'\b(\w+)\s*=\s*"([A-Z][A-Za-z ]*) "\s*\+\s*std::to_string\(', s):
            parts.setdefault(m.group(1), []).append(m.group(2))
        for m in re.finditer(r"=\s*[\w:]+\(\s*(\w+)\s*\+\s*(" + STR + r")", s):
            setting = decode(m.group(2)).strip()
            if m.group(1) in parts and is_text(setting):
                out += [("numbered part\x04" + w, rel) for w in parts[m.group(1)]] + [("numbered setting\x04" + setting, rel)]
                out += [(t, rel) for t in choices(split_args(s, m.end() + 1)) if is_text(t) and t not in AMBIGUOUS]
        # K-545: a part spelled out in a list ({"String A ", "String B "}, std::string n = sn[s]; tog(n + "decay")): whole names
        for m in re.finditer(r"const char\*\s*(?:const\s+)?(\w+)\[\w*\]\s*=\s*\{((?:\s*\"[A-Z][A-Za-z ]* \"\s*,?)+)\}", s):
            var = re.search(r"std::string\s+(\w+)\s*=\s*" + m.group(1) + r"\[", s)
            for q in re.finditer(r"=\s*[\w:]+\(\s*" + var.group(1) + r"\s*\+\s*(\"[^\" ][^\"]*\")", s) if var else ():
                out += [(decode(x) + decode(q.group(1)), rel) for x in re.findall(STR, m.group(2))]
        for start, end in NAME_REGIONS.get(rel, []):
            i = s.index(start)
            region = s[i:s.index(end, i)]
            for m in re.finditer(r'"([A-Z][A-Za-z ]*) "\s*\+\s*std::to_string\([^"]*\)\s*\+\s*"( [^"]+)"', region):
                out += [("numbered part\x04" + m.group(1), rel), ("numbered setting\x04" + m.group(2).strip(), rel)]
            region = re.sub(r'"[^"]* "\s*\+\s*std::to_string\([^"]*\)\s*\+\s*"[^"]*"', "", region)
            for t in (decode(x) for x in re.findall(STR, region)):
                m = NUMBERED.fullmatch(t)  # i18n::trParam puts a numbered name together
                if m:
                    out += [("numbered part\x04" + m.group(1), rel), ("numbered setting\x04" + m.group(2), rel)]
                elif is_text(t) and t == t.strip() and not t.startswith("gl.") and t not in AMBIGUOUS \
                        and (t[0].isupper() or not rel.startswith("src/core/") and not rel.startswith("src\\core")):  # (core: a chord's symbol, a unit)
                    out.append((t, rel))
    return out


def extract():
    found = {}  # msgid -> set of files
    order = []
    call = re.compile(r"\b(i18n::tr|tr|i18n::N_|N_|" + "|".join(set(HELPERS) | set(DUSK_HELPERS) | set(ROW_HELPERS)) + r")\s*\(")
    for path in source_files():
        rel = os.path.relpath(path, ROOT).replace(os.sep, "/")  # (the template names files the same way on Windows)
        s = strip_comments(open(path, encoding="utf-8", errors="replace").read())
        for m in call.finditer(s):
            name = m.group(1).split("::")[-1]
            pre = s[max(0, m.start() - 12):m.start()]
            if re.search(r"(void|bool|float|int|auto)\s+$", pre):
                continue  # a definition, not a call
            q = re.search(r"(\w+)::$", pre)
            dusk = bool(q and q.group(1) == "dusk")
            if name in ROW_HELPERS and name not in HELPERS:
                if not re.search(r"(\.|->)\s*$", pre):
                    continue  # (a free function of that name)
                args = split_args(s, m.end())
                for k in ROW_HELPERS[name]:
                    for t in texts_in_arg(args[k]) if k < len(args) else []:
                        if is_text(t):
                            if t not in found:
                                found[t] = set()
                                order.append(t)
                            found[t].add(rel)
                continue
            if dusk and name not in DUSK_HELPERS:
                continue
            if not dusk and name not in HELPERS and name not in ("tr", "N_"):
                continue  # a Dusk Grid helper name called outside the kit
            if (q and not dusk and q.group(1) not in ("ui", "i18n", "reclook") and not (q.group(1) == "pui" and name == "choiceSwitch")) or (re.search(r"(\.|->)$", pre) and name not in MEMBER_HELPERS):
                continue  # another namespace's / object's function (keys::label, x.label)
            args = split_args(s, m.end())
            if not args:
                continue
            idxs = [0] if name in ("tr", "N_") else DUSK_HELPERS[name] if dusk else HELPERS[name]
            for k in idxs:
                if k >= len(args):
                    continue
                for t in texts_in_arg(args[k], lead=name in LEAD_HELPERS):
                    if not is_text(t):
                        continue
                    t = t.split("##")[0] if "##" in t and not t.startswith("##") else t
                    if t not in found:
                        found[t] = set()
                        order.append(t)
                    found[t].add(rel)
        for m in NS_CALL.finditer(s):  # K-545k: the editor kits' own label arguments
            idxs = NS_HELPERS[m.group(1)].get(m.group(2))
            args = split_args(s, m.end()) if idxs else []
            for k in idxs or []:
                arg = args[k].strip() if k < len(args) else ""
                for t in texts_in_arg(arg) or branch_texts(arg) or (array_texts(s, arg, m.start()) if re.fullmatch(r"\w+", arg) else []):
                    if is_text(t):
                        if t not in found:
                            found[t] = set()
                            order.append(t)
                        found[t].add(rel)
        own = dict(FILE_HELPERS.get(rel, {}))
        for ns in ("k401fx", "b21"):  # K-545: the cards called by their bare name in a file that opens the kit's namespace
            if "using namespace " + ns in s:
                own.update({k: v for k, v in NS_HELPERS[ns].items() if k not in own})
        for m in re.finditer(r"(?<![\w:.>])(" + "|".join(own) + r")\s*\(", s) if own else []:
            if re.search(r"(void|bool|float|int|auto)\s+$", s[max(0, m.start() - 12):m.start()]):
                continue
            args = split_args(s, m.end())
            for k in own[m.group(1)]:
                arg = args[k].strip() if k < len(args) else ""
                arg = arg[:arg.index("[")] if re.fullmatch(r"\w+\[.*\]", arg) else arg  # (ls[i]: one of a list)
                for t in texts_in_arg(arg) or branch_texts(arg) or (array_texts(s, arg, m.start()) if re.fullmatch(r"\w+", arg) else []):
                    if is_text(t):
                        if t not in found:
                            found[t] = set()
                            order.append(t)
                        found[t].add(rel)
        if rel.startswith("src/packs/plasma/"):  # K-545h: Plasma draws its labels translated
            for m in PLASMA_CALL.finditer(s):
                pre = s[max(0, m.start() - 12):m.start()]
                if re.search(r"(void|bool|float|int|auto|::)\s*$", pre) or re.search(r"(\.|->)\s*$", pre):
                    continue  # a definition, another namespace's or an object's function
                args = split_args(s, m.end())
                ks = PLASMA_HELPERS[m.group(1)]
                for k in (ks if isinstance(ks, tuple) else (ks,)):
                    if k >= len(args):
                        continue
                    arg = args[k].strip()
                    arg = CTX.sub("", arg)  # (a C_ sense is read by the context pass)
                    texts = re.findall(STR, arg) if arg.startswith("{") else texts_in_arg(arg)
                    for t in texts:
                        t = decode(t) if t.startswith('"') else t
                        if is_text(t):
                            if t not in found:
                                found[t] = set()
                                order.append(t)
                            found[t].add(rel)
        for m in CTX.finditer(s):  # K-545b: C_("context", "text"): one sense of a word with two
            ctx, t = decode(m.group(1)), decode(m.group(2))
            key = ctx + "\x04" + t
            if key not in found:
                found[key] = set()
                order.append(key)
            found[key].add(rel)
        for t in action_labels(s):  # a card's buttons
            if is_text(t):
                if t not in found:
                    found[t] = set()
                    order.append(t)
                found[t].add(rel)
    for t, rel in param_texts():
        if t not in found:
            found[t] = set()
            order.append(t)
        found[t].add(rel)
    return found, order


def po_escape(t):
    return t.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n").replace("\t", "\\t")


def render(found, order):
    lines = [
        "# Gridline interface strings (template). Generated by tools/i18n_extract.py: do not edit by hand.",
        "# Copy to <language code>.po in this folder, fill in msgstr and set Language-Name.",
        'msgid ""',
        'msgstr ""',
        '"Content-Type: text/plain; charset=UTF-8\\n"',
        '"Language-Name: \\n"',
        "",
    ]
    for t in sorted(order, key=lambda x: (sorted(found[x])[0], x)):
        lines.append("#: " + " ".join(sorted(found[t])))
        if "\x04" in t:
            ctx, t = t.split("\x04", 1)
            lines.append('msgctxt "' + po_escape(ctx) + '"')
        lines.append('msgid "' + po_escape(t) + '"')
        lines.append('msgstr ""')
        lines.append("")
    return "\n".join(lines)


def help_catalogue():
    """K-482 H3: the help topics' strings (help/**/*.gsfhelp), msgctxt = topic id (tools/help/gsfhelp.py)."""
    sys.path.insert(0, os.path.join(HERE, "help"))
    import gsfhelp
    ts = gsfhelp.load_dir(os.path.join(ROOT, "help"))
    return gsfhelp.render_pot(ts), sum(len(set(ts.topics[t].strings())) for t in ts.order)


def po_unescape(t):
    return decode('"' + t + '"')


def prune_catalogue(path, keys):
    """K-545b: the catalogue without entries for texts the interface no longer has (msgmerge's obsolete entries,
    dropped). Entries are blocks separated by blank lines; the header block and comments stay. Returns
    (new text, number of entries dropped)."""
    text = open(path, encoding="utf-8").read()
    blocks, kept, dropped = text.split("\n\n"), [], 0
    for b in blocks:
        ctx = re.search(r'^msgctxt "((?:[^"\\]|\\.)*)"', b, re.M)
        mid = re.search(r'^msgid "((?:[^"\\]|\\.)*)"', b, re.M)
        if mid and mid.group(1):
            key = (po_unescape(ctx.group(1)) + "\x04" if ctx else "") + po_unescape(mid.group(1))
            if key not in keys:
                dropped += 1
                continue
        kept.append(b)
    return "\n\n".join(kept), dropped


def catalogues():
    return sorted(glob.glob(os.path.join(ROOT, "assets", "i18n", "*.po")))


def main():
    found, order = extract()
    text = render(found, order)
    help_text, help_n = help_catalogue()
    bare = sorted(t for t in order if t in AMBIGUOUS)
    if bare:
        for t in bare:
            print('"%s" has more than one sense: give it C_("<sense>", "%s") in %s' % (t, t, ", ".join(sorted(found[t]))))
        return 1
    keys = set(order)
    if "--check" in sys.argv:
        for path in catalogues():
            if prune_catalogue(path, keys)[1]:
                print("%s has entries for texts the interface no longer has: run python3 tools/i18n_extract.py"
                      % os.path.relpath(path, ROOT))
                return 1
        old = open(OUT, encoding="utf-8").read() if os.path.exists(OUT) else ""
        if old != text:
            print("assets/i18n/gridline.pot is out of date: run python3 tools/i18n_extract.py")
            return 1
        old = open(HELP_OUT, encoding="utf-8").read() if os.path.exists(HELP_OUT) else ""
        if old != help_text:
            print("assets/i18n/help.pot is out of date: run python3 tools/i18n_extract.py")
            return 1
        print("gridline.pot is up to date (%d strings), help.pot (%d)" % (len(order), help_n))
        return 0
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8") as f:
        f.write(text)
    with open(HELP_OUT, "w", encoding="utf-8") as f:
        f.write(help_text)
    for path in catalogues():  # K-545b: drop entries for texts the interface no longer has
        pruned, n = prune_catalogue(path, keys)
        if n:
            with open(path, "w", encoding="utf-8") as f:
                f.write(pruned)
            print("%s: %d entries for texts no longer in the interface dropped" % (os.path.relpath(path, ROOT), n))
    print("%d strings -> %s, %d help strings -> %s" % (len(order), os.path.relpath(OUT, ROOT), help_n, os.path.relpath(HELP_OUT, ROOT)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
