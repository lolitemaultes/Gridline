# Browsing with the keyboard

Click anywhere in the browser to give it keyboard focus. These keys then work on its list:

| Key | What it does |
| --- | --- |
| Up, Down | Move through the list. A sample you land on previews at once and replaces the one playing. |
| Left | Fold an open folder, or go to the folder above. |
| Right | Unfold a folder, or go to the first thing inside an open one. On a sound, play it or stop it. |
| Enter | On a sample, load it into a new sampler channel, as a double-click does. On a folder, fold or unfold it. On a plugin or preset, the same as a double-click. |
| Page Up, Page Down | Move a page at a time. |
| Home, End | Go to the first or the last row. |
| W, S | Up and Down, while the typing keyboard is off. |

Previews follow **Sync**, in the panel under the list (**Options**). When you hold a key to run through a long
list, only the sample you stop on plays.

## Previews in time with the song

With **Sync** on, a loop whose tempo is known previews locked to the song's tempo and beat; one-shots
play as they are. The panel under the list shows the selected sound with its whole name. The same panel
stands, wider, in the window that opens sounds.

- **The play button** plays and stops the sound. In the list, the row of the sound that plays has a stop
  mark; a click on it stops the sound as well.
- **The waveform**: with the song stopped or Sync off, a click plays from that point at once, and a drag
  scrubs. While the song plays with Sync on, a click waits: a mark shows where the sound will go on, on
  the nearest beat of the sound, and fills until the jump comes on the next **Start on next** line. Shift
  takes the very point clicked. Another click moves the mark; a click on the mark, or Esc, takes the jump
  back. Esc again stops the sound.
- **With the keyboard**, Tab to the waveform: Left and Right move by a beat (with Shift by a tenth of
  one), Home and End go to its ends, and Enter jumps.
- **Options** holds **Sync**, **Start on next** (1/8, 1/4, 1/2 or 1 bar), **Pitch** and **Speed**. An
  orange dot says that something in it is not as usual; its hint says what. Pitch goes up to 12
  semitones either way (drag up or down, double-click for 0); right-click it for **Carry pitch when
  dragging into project**, which puts the same transposition on the file when you drag it into the
  project; the **Drop** pill shows and switches it too.
- **The volume** beside it counts for every preview, not for the song.
- **A sound of the song**, from the Playlist's list of sources or under Current project, plays **In the
  song**, with the cut, pitch, stretch and fades of its clip but without mixer effects, or as the
  **Original** file. The line under its name says where the song uses it; each click on that line shows the
  next place. **Back to selected** returns to the file selected in the browser.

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
