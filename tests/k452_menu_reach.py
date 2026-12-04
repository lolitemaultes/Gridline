#!/usr/bin/env python3
"""Every item of Studio's menu bar is reachable from Smooth's and Clips' bars too, by its name or its
command, or it is on the written keep list below with the reason the layout leaves it out.

Reads the menu tree goldens (tests/k112/menutree_*.txt), which k112_menus checks against the running app.
A row is "path<TAB>shortcut<TAB>command<TAB>state". Usage: k452_menu_reach.py <tests/k112 folder>
"""
import os
import sys

# (layout, path prefix in Studio's tree, why the layout has no such row)
KEEP = [
    # Clips works on clips and scenes: no patterns, playlist, channel rack or play modes (earlier picks).
    ("live", "Patterns > ", "Clips has no patterns: a MIDI clip is a clip (Edit and Create hold the clip rows)"),
    ("live", "Add > Pattern", "no patterns in Clips"),
    ("live", "Add > Clip of the current pattern", "no patterns in Clips"),
    ("live", "Add > Mixer track", "a Clips track is its own mixer strip"),
    ("live", "Add > 8 playlist tracks", "no playlist in Clips"),
    ("live", "File > Import > Audio file as playlist clip", "no playlist in Clips"),
    ("live", "File > Export > ", "Clips' File > Export names its own exports (tracks and scenes)"),
    ("live", "View > Playlist", "Clips' arrangement view replaces the playlist"),
    ("live", "View > Channel rack", "no channel rack in Clips"),
    ("live", "View > Piano roll", "Clips' note editor is in the clip pane"),
    ("live", "View > Plugin picker", "Clips' browser holds the plugins"),
    ("live", "View > Project picker", "Clips' browser holds the projects"),
    ("live", "View > Channel settings", "Clips' devices pane is the channel settings"),
    ("live", "View > Master chain", "the main track's devices in Clips"),
    ("live", "View > Pads", "Clips' clip grid is the pads"),
    ("live", "View > Groove editor", "Clips' groove pool in the browser"),
    ("live", "View > Panels > ", "Studio's dock panels; Clips' panes are fixed"),
    ("live", "View > Zoom to ticks", "Studio's playlist zoom"),
    ("live", "Options > Song mode", "Clips has no play modes to pick"),
    ("live", "Options > Live mode", "Clips has no play modes to pick"),
    ("live", "Options > Hibernate unused plugins", "Studio's channel term"),
    ("live", "Options > Woken plugins sleep again", "Studio's channel term"),
    ("live", "Options > Record notes", "Clips: Options > Recording and metronome"),
    ("live", "Options > Step record", "Clips: Options > Recording and metronome"),
    ("live", "Options > Recording options > ", "Clips: Options > Recording and metronome"),
    ("live", "Options > Typing keyboard options > ", "Clips: Options > Recording and metronome"),
    ("live", "Options > Multilink to controllers", "Studio's channel term"),
    ("live", "Options > Auto scrolling in pattern editors", "no pattern editors in Clips"),
    ("live", "Tools > Piano roll tools > ", "in Clips these are the note editor's own menu"),
    ("live", "Tools > Swing presets > Swing piano roll notes", "the note editor's own menu in Clips"),
    ("live", "Tools > Composing > Piano roll selection > ", "the note editor's own menu in Clips"),
    ("live", "Tools > Composing > Open the last piano roll script", "the note editor's own menu in Clips"),
    ("live", "Tools > Composing > Project scripts > ", "Studio's playlist and pattern scripts"),
    ("live", "Tools > Render channel to sampled instrument", "Clips: Render track's instrument"),
    ("live", "Tools > Audio logger > ", "Studio's playlist clip"),
    ("live", "Tools > Score logger > ", "Studio's channel term"),
    ("live", "Tools > Route channels to free mixer tracks", "a Clips track is its own strip"),
    ("live", "Tools > Unmute all channels", "Clips: Unsolo all tracks and the activators"),
    ("live", "Tools > Unsolo all mixer tracks", "Clips: Unsolo all tracks"),
    ("live", "Tools > Macros > ", "Studio's channel and playlist macros"),
    ("live", "Tools > Freeze and hibernate > ", "Clips freezes and flattens tracks from the track menu"),
    ("live", "Tools > Clean up > ", "Studio's mixer and pattern clean-up"),
    ("live", "Help > Track Receipt", "Studio's pattern and channel receipt"),
    # Smooth works on tracks and regions; Studio's pattern windows stay in View > More windows and views.
    ("logic", "File > Import > Audio file as playlist clip", "Smooth: File > Import > Audio file (onto a track)"),
    ("logic", "File > Export > All playlist tracks", "Smooth: Export > All tracks"),
    ("logic", "Add > Clip of the current pattern", "Smooth's regions replace pattern clips"),
    ("logic", "Add > 8 playlist tracks", "Smooth: Track > New tracks"),
    ("logic", "View > Project picker", "Smooth's Library holds the projects"),
    ("logic", "View > Groove editor", "Studio's pattern groove"),
    ("logic", "View > Stage", "Studio's stage view"),
    ("logic", "View > Zoom to ticks", "Studio's playlist zoom"),
    ("logic", "View > Workspaces > Arrange", "Smooth's own workspaces (Tracks, Mixer, ...)"),
    ("logic", "Options > Song mode", "Smooth always plays its tracks"),
    ("logic", "Options > Live mode", "Smooth always plays its tracks"),
    ("logic", "Options > Recording options > Audio, into the playlist", "Smooth: Record > audio onto the track"),
    ("logic", "Options > Typing keyboard options > Octave > ", "Smooth: the typing keyboard window's octave"),
]

# Rows every layout must reach (the plan's floor: every window toggle the layout has, Settings, the tools).
MUST = {
    "live": ["File > Save", "Edit > Undo", "Edit > Redo", "View > Mixer", "View > Browser", "Options > General settings...",
             "Help > Keyboard shortcuts"],
    "logic": ["File > Save", "Edit > Undo", "Edit > Redo", "View > Mixer", "Options > General settings...", "Help > Keyboard shortcuts"],
}


def load(path):
    rows = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if not line.strip():
                continue
            cols = line.split("\t") + ["", "", ""]
            rows.append((cols[0], cols[2]))
    return rows


def main():
    folder = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "k112")
    studio = load(os.path.join(folder, "menutree_studio.txt"))
    fails = []
    for layout in ("live", "logic"):
        rows = load(os.path.join(folder, "menutree_%s.txt" % layout))
        names = {p.split(" > ")[-1] for p, _ in rows}
        cmds = {c for _, c in rows if c}
        used = set()
        for path, cmd in studio:
            if path.split(" > ")[-1] in names or (cmd and cmd in cmds):
                continue
            keep = [k for k in KEEP if k[0] == layout and path.startswith(k[1])]
            if keep:
                used.add(keep[0][1])
                continue
            fails.append("%s: Studio's '%s' is neither reachable nor on the keep list" % (layout, path))
        for k in KEEP:
            if k[0] == layout and k[1] not in used:
                fails.append("%s: keep list row '%s' no longer needed (the layout reaches it now)" % (layout, k[1]))
        for want in MUST[layout]:
            leaf = want.split(" > ")[-1]
            if leaf not in names:
                fails.append("%s: lacks '%s'" % (layout, want))
    # Every layout's top-level menus keep one order for the shared names: File, Edit first; Help last.
    for layout in ("studio", "live", "logic"):
        rows = load(os.path.join(folder, "menutree_%s.txt" % layout))
        roots = []
        for p, _ in rows:
            r = p.split(" > ")[0]
            if " > " in p and r not in roots:
                roots.append(r)
        shared = [r for r in roots if r in ("File", "Edit", "View", "Help")]
        if shared[:2] != ["File", "Edit"] or shared[-1:] != ["Help"]:
            fails.append("%s: menu bar order %s" % (layout, roots))
    for f in fails:
        print("FAIL: " + f)
    print("menu reach: %d failures" % len(fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
