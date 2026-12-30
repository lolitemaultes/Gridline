# Mixer: selecting, moving, resetting and scrolling

The mixer window has two views: **Mix** (the strips, described here) and **Stage**, where your tracks stand on a stage seen from where you sit. Switch with **Mix | Stage** at the left of the toolbar. See [stage-view.md](stage-view.md).

## Selecting tracks

| Do this | To |
| --- | --- |
| Click a track's name | Select that track only |
| Ctrl+click (Cmd+click on macOS) a name | Add it to the selection or take it out |
| Shift+click a name | Select every track from the focused one to this one |
| Ctrl+A (Cmd+A) with the mixer focused | Select every insert track |
| Ctrl+D (Cmd+D) with the mixer focused | Go back to just the focused track |
| Alt+L with the mixer focused | Select the channels routed to the focused track (in the channel rack) |
| Ctrl+Alt+L (Cmd+Alt+L) with the mixer focused | Select the tracks routed to the focused track |

Ctrl+A selects the insert tracks and leaves the master out, so a reset or a routing change on
everything never touches the master by accident. To include the master, Ctrl+click its name
afterwards. If the master was the focused track, the focus moves to the first insert. The
shortcuts act only while the mixer has the focus, so the playlist, piano roll and channel rack
keep their own, and all of them can be changed under Options > Keyboard shortcuts. **Edit > Select all**
and **Deselect** do the same while the mixer is the last editor you used.

## Moving tracks

Drag a track by its name plate to put it somewhere else in the mixer. If the track is one of
several selected tracks, they all go together and keep their order. While you drag, an orange
line shows where the tracks will land; let go to move them, or press Esc (or right-click) to
cancel. Dropping a track among the strips docked to the left or right docks it there too. The
master always stays first; every other track can move, the Stage's Room track included.

**Move left** and **Move right** in a track's right-click menu, or Alt+Left and Alt+Right with the
mixer focused, move the selected tracks one place.

Routing follows the tracks, not their numbers: channels, sends, sidechains, the Room, audio tracks
in the playlist, effects that send to another track (such as Mixer Send, band splitters and
transient splitters) or listen to one as their sidechain, automation of a send level, and MIDI,
OSC and internal controller links all keep pointing at the same tracks. The project sounds exactly
as it did. Tracks you never named show their new number (Insert 5 dragged to the front becomes
Insert 1). Each move is one undo step, is saved with the project, reaches collaborators, and an FL
Studio export writes the new order with the same routing.

## Routing a channel while you drag its number

Drag the mixer track number up or down on a channel's row in the channel rack to route it. While
you hold it, the mixer outlines the track it would go to in red, following the number as it
changes, so you can see where the channel lands before letting go; the outline goes away on
release. A narrow track's slim strip is outlined too.

## Resetting a control on several tracks

When the track you act on is one of several selected tracks, a reset covers all of them, in one
undo step:

- double-click a fader or knob (with a selection, this resets even when the track you clicked is
  already at its default, as long as another selected track is not);
- right-click it and choose **Reset selected tracks to default**.

This works for volume, pan, stereo separation and the strip EQ's gain, frequency and bandwidth. A
reset on a track outside the selection changes only that track. Sends and an effect's mix knob
belong to one route or slot and are reset one at a time.

The right-click menu of a track, and the mixer's own menu, have **Reset selected tracks**:

- **Volume, pan and stereo separation** together, or each by itself, or **Strip EQ**;
- **Everything but name, effects and routing** also clears mute, solo, polarity, swap, disable,
  latency and threading.

## The master zone, the strips and the inspector

In the normal, wide mixer the master and the tracks docked to the left form the master zone. The
master stays at the left edge of the mixer while the strips scroll sideways: the other tracks slide
under it, and its controls keep their clicks. With the tracks in two or more rows (the **1 2 3 4**
buttons in the toolbar), the strips of the master zone run the full height of every row, so their
faders are longer and nothing is left empty under them.

The strips keep to their own width. When there are only a few tracks, the inspector on the right
takes the rest of the window instead of leaving a gap between the last strip and the inspector.
Drag the line between the strips and the inspector to give the inspector a width of your own: the
strips then scroll sideways when they do not fit. Double-click the line to go back to the
automatic width. The width is kept for the next start.

## Hiding tracks, narrow strips and collapsed groups

Right-click a track's name (in the Clips, Smooth and Tracker mixers too) for:

- **Hide track** (or **Hide selected tracks**): the track's strip leaves the mixer. The track
  still plays and keeps all its routing and sends.
- **Narrow strip**: a slim strip with only the name, the meter, mute and solo. Double-click its
  number for the full strip again, or untick **Narrow strip**.
- **Group > Collapse group**: the whole group shows as one slim strip at its first track, with
  the group's name and size, the loudest track's meter, and mute and solo for every track in it.
  Click its arrow (or double-click it) to expand the group; right-click it for the group's menu,
  which also lists its tracks.

While any track is hidden or in a collapsed group, the toolbar shows how many (**3 hidden**). Click
it for the list: pick one to show it, or choose **Show all**.

These choices are saved with the project, each one is one undo step, and in a collaboration
session everyone sees the same mixer. The master always shows.

In each layout:

- **Clips**: the session mixer keeps a column for every track, so a hidden track's strip shows a
  quiet stand-in (click it to show the strip again). A hidden return has no column. The count
  sits at the right of Main's title.
- **Smooth**: hidden tracks have no strip, narrow tracks and collapsed groups are slim columns,
  and the count sits in the mixer's bar.
- **Tracker**: on the Mix page a hidden track has no row, a narrow one a short row (name, mute
  lamp and meter) and a collapsed group one row; the count is a button in the title bar.

A Mackie Control surface skips hidden tracks and the tracks of a collapsed group: its eight
faders go to the tracks the mixer shows, and banking moves through those only.

## Scrolling with the wheel

In the normal, wide mixer:

- over the track names and the empty parts of a strip, the wheel moves the mixer sideways, as a
  horizontal wheel, a sideways trackpad swipe or Shift+wheel does, at the same speed as the
  playlist;
- over a fader or knob, the wheel changes that control. A scroll already under way carries on
  when a fader slides under the pointer, so scrolling never changes a level by accident;
- when several rows of tracks do not fit the pane's height, the vertical wheel scrolls up and down
  and Shift+wheel goes sideways.

In the thin mixer, where the strips stack into rows, the wheel scrolls the rows as before.
Settings > Interface decides whether the wheel scrolls or adjusts over controls there.

## Adding and arranging effects

Click an empty effect slot (or a slot's arrow) to pick an effect. The picker starts with a search
field: type part of a name, a category or a format (VST3, CLAP and so on) and it lists the
matching effects, built-in and installed, best first; Enter loads the first one and Escape closes the picker. Small typing
mistakes still find the effect. Clear the field to browse the folders again. The instrument
pickers (adding or replacing an instrument) have the same field.

To change the order of the effects on a track, drag a slot onto another slot (hold Ctrl to copy
it instead), or turn the mouse wheel over a slot to move it up or down.

In Studio, the **Device chain** shows the selected channel's instrument and its mixer track's
effects as their own editors side by side; see [docs/device-chain.md](device-chain.md).

## Automated controls

Faders, knobs, sends and effect parameters that follow automation, macros, LFOs or controller
links move on screen while the song plays. Grab one and it starts from where it is drawn; while
you hold it, your value shows. When the song stops, the controls show their own values again.
