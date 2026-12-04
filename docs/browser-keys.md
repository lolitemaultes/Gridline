# Browsing with the keyboard

Click anywhere in the browser to give it keyboard focus. These keys then work on its list:

| Key | What it does |
| --- | --- |
| Up, Down | Move through the list. A sample you land on previews at once and replaces the one playing. |
| Left | Fold an open folder, or go to the folder above. |
| Right | Unfold a folder, or go to the first thing inside an open one. |
| Enter | On a sample, load it into a new sampler channel, as a double-click does. On a folder, fold or unfold it. On a plugin or preset, the same as a double-click. |
| Page Up, Page Down | Move a page at a time. |
| Home, End | Go to the first or the last row. |
| W, S | Up and Down, while the typing keyboard is off. |

Previews follow the **Sync** button at the bottom of the browser. When you hold a key to run through a long
list, only the sample you stop on plays.

## Previews in time with the song

With **Sync** on, a loop whose tempo is known previews locked to the song's tempo and beat; one-shots
play as they are. The file info panel under the list shows the selected sound:

- **The waveform**: click or right-click to play from that point, drag to scrub.
- **The pitch knob** transposes the preview by up to 12 semitones either way (drag up or down,
  double-click for 0). Right-click it for **Carry pitch when dragging into project**, which puts the
  same transposition on the file when you drag it into the project; the **Drop** pill beside it
  shows and switches it too.
- **Start on** (1/8, 1/4, 1/2 or 1 bar) and **Speed** (half, normal or double) set when and how a
  synced loop preview starts.

Every folder and file in the browser has **Show in Finder** (macOS), **Show in Explorer** (Windows)
or **Show in Files** (Linux and the BSDs) on its right-click menu. Saved LFO shapes are listed under
**LFO presets** (see [lfo-board.md](lfo-board.md#lfo-presets)).

The search box works with the keys too: after a search, click a result and move through the results.
Moving through the list only selects files. Patterns, channels and mixer tracks in the Current project
section take the cursor without changing what is selected in the song; press Enter to select or open one.

## Collapse all folders

The button between the search field and the plugin button (two arrows closing onto a line)
folds every open folder in the browser at once: nested folders and every section (Current
project, Plugin database, presets, your own folders and the rest), on every tab. The search text
stays. If the selected item is folded away, its top folder takes the selection instead. The same
command is in the right-click menu of a folder, a section and the empty space under the list.
Folding this way is kept like any fold made by hand. It has no key of its own.

The keys only act while the browser has focus and you are not typing in a text field. While the typing
keyboard is on, W and S play notes as usual, and the arrow keys keep browsing.
