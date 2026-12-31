GRIDLINE  @VERSION@
The free, open source music workstation
macOS 11 or later, Apple Silicon and Intel
========================================================================

Install
  Drag Gridline.app onto the Applications folder.

First start
  This build is not notarized by Apple (it is signed ad hoc). The first time you open it,
  macOS blocks it: open System Settings > Privacy & Security, scroll down and click Open Anyway.
  On macOS 14 and older, right-click (or Control-click) Gridline.app and choose Open instead.
  If macOS says the app is damaged, run this once in Terminal:
      xattr -dr com.apple.quarantine /Applications/Gridline.app

Plugins (optional)
  Gridline also works inside other hosts as a plugin. Copy the bundles from the Plugins folder:
      Gridline.vst3       -> ~/Library/Audio/Plug-Ins/VST3
      Gridline.clap       -> ~/Library/Audio/Plug-Ins/CLAP
      Gridline.component  -> ~/Library/Audio/Plug-Ins/Components   (Audio Unit)
  then remove the quarantine flag from them the same way (xattr -dr com.apple.quarantine <bundle>).

Gridline Suite
  Gridline's instruments and effects as plugins for other music programs (VST3, CLAP, Audio Unit).
  Gridline downloads only the ones you tick, one file each: the first time it starts it
  asks, and Settings > Files > Plugins for other programs (or: gridline suite install
  --plugins ...) does it at any time. The release also has the Gridline Suite installers.

Command line
  "gridline" is the command line tool (render projects, convert FL Studio projects, MCP server):
      ./gridline --help
  Copy it somewhere on your PATH, e.g. /usr/local/bin.

Opening files
  Gridline projects (.gridline, .gridlinez) open in Gridline by double click, in the Gridline
  that is running. The Finder sees a project saved by an earlier version (.gridline.json) as
  JSON: select it, File > Get Info, and pick Gridline under Open with, or save it again from
  Gridline. Tracker modules (.xm, .mod) list Gridline in Open With.

Settings live in ~/.config/gridline.
========================================================================
https://github.com/lolitemaultes/Gridline
