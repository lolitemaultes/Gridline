# Mixer: selecting, moving, resetting and scrolling

The mixer window has two views: **Mix** (the strips, described here) and **Stage**, where your tracks stand on a stage seen from where you sit. Switch with **Mix | Stage** at the left of the toolbar. See [stage-view.md](stage-view.md).

## The two knobs over a fader

The knob with the arrows is **Pan** (left and right), the one with the two circles is **Width** (0% is mono, 100% as
recorded, 200% twice as wide). A small mark at the top of the ring is the middle. Turned further, the ring lights from
the top to the value. Rest the pointer on a knob, or drag it, to read its name and value.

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

## Resetting a control on several tracks

When the track you act on is one of several selected tracks, a reset covers all of them, in one
undo step:

- double-click a fader or knob (with a selection, this resets even when the track you clicked is
  already at its default, as long as another selected track is not);
- right-click it and choose **Reset selected tracks to default**.

This works for volume, pan, width and the strip EQ's gain, frequency and bandwidth. A
reset on a track outside the selection changes only that track. Sends and an effect's mix knob
belong to one route or slot and are reset one at a time.

The right-click menu of a track, and the mixer's own menu, have **Reset selected tracks**:

- **Volume, pan and width** together, or each by itself, or **Strip EQ**;
- **Everything but name, effects and routing** also clears mute, solo, polarity, swap, disable,
  latency and threading.

## The master zone, the strips and the inspector

In the normal, wide mixer the master and the tracks docked to the left form the master zone. With
the tracks in two or more rows (the **1 2 3 4** buttons in the toolbar), the strips of the master
zone run the full height of every row, so their faders are longer and nothing is left empty under
them.

The strips share the room evenly: each size (**Compact**, **Normal**, **Wide**) has its own width
and stretches a little, so that whole strips fill the space. When there are only a few tracks, the
inspector on the right takes the rest of the window instead of leaving a gap between the last
strip and the inspector.
Drag the line between the strips and the inspector to give the inspector a width of your own: the
strips then scroll sideways when they do not fit. Double-click the line to go back to the
automatic width. The width is kept for the next start, separately for each strip size: with
**Compact** strips the inspector starts at 200 px and can be dragged down to 200 px (240 px with
Normal and Wide strips).

### Showing and hiding the inspector

The inspector button at the right end of the mixer's toolbar shows or hides the inspector. So do
**View > Inspector** in the mixer's menu and **Ctrl+I** (**Cmd+I** on a Mac) while the mixer has
the focus. Hidden, the strips take the whole width (in a thin docked mixer, the whole height). The
Tracker's Mix page has no inspector, so it has no button. The choice is yours alone: it is kept in your settings, never in the project,
and a collaborator's mixer does not change with it.

### Folding the inspector's sections

**Effects**, **Sends**, **Strip** and **Equalizer** each have a header with an arrow: click it to
fold or open the section. The equalizer starts open when the track's EQ is not flat
or the inspector is tall enough for it, and folded otherwise; once you fold or open it yourself, it stays the way you left it. Folded, its header
shows a summary: **Flat**, or the band with the biggest change (**+3.0 dB at 2.4k**, followed by
how many other bands are on).

## Hiding tracks, narrow strips and collapsed groups

Right-click a track's name (in the Tracker's mixer too) for:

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

In the Tracker, on the Mix page a hidden track has no row, a narrow one a short row (name, mute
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
- Shift+wheel goes sideways over a fader and an effect list too, and never moves the fader, also
  when every track fits and there is nothing to scroll. Over a pan, width or send knob it stays
  the knob's fine step;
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

## Surround

With surround on (5.1 or 7.1, see [the Stage view](stage-view.md#surround)), the strips change in
a few places. The cells stay the same size, so the rows stay lined up.

- **The position puck.** A placed track shows a small round puck in its pan knob's place: the dot
  is the track's direction and distance round you, with the front up. Drag it to move the track
  (one undo step) and double-click it to put the track back where its pan places it. Right-click
  it for **Front**, **Left**, **Right** and **Behind**, **Sub send** (how much also goes to the
  subwoofer), **Surround bus** and **Show on Stage**, which opens the Stage with that track
  selected.
- **Spread** takes the width knob's place: how wide the track is round the circle.
- **Channel meters.** The Master has one meter bar per speaker (L, R, C, LFE, Ls, Rs, and Lb, Rb
  in 7.1). Point at it for each channel's level.
- **Surround buses.** Choose **Surround bus** in a track's puck menu to make it a bus that keeps
  every speaker's channel: tracks sent to it are placed into it, and its effects work on all of
  its channels. It shows its layout (**5.1** or **7.1**) at the top right and has its own channel
  meter.
- **Listen on.** The chip at the Master's top right says how you hear the surround mix on this
  computer: **Speakers** (each channel to its own speaker when the audio device has enough
  outputs, otherwise a stereo fold-down), **Headphones** (the surround mix as two ears) or
  **Fold-down** (every speaker folded into left and right). Click it to change it; it is also in
  Settings > Audio > Surround (**Hear surround on**). It belongs to this computer, not to the
  project, and exports keep every channel whatever it is set to. On a narrow strip the chip shows a
  small speaker, headphones or fold-down picture instead of the word.
- **Head.** With **Headphones (3D)** chosen, Settings > Audio > Surround also has **Head**: **Calculated** (a round head
  worked out by formula) or **Measured** (the ears of a real dummy head, from the SADIE II Database of the University of
  York). How well front and behind come across differs from person to person: try both and keep the one that sounds right
  to you. Exports for headphones use the same head.

### Effects on a surround mix

The Master's and each surround bus's effects work on every speaker channel. Tracks that are not
placed (their stereo part) join the surround mix before the effects.

- **The Limiter and the Compressor** listen to every channel but the subwoofer and turn them all
  down together, so the image does not shift when one side gets loud.
- **Other built-in effects** run on each pair of channels with the same settings (left and right,
  centre and subwoofer, each pair of surround speakers), so every channel has the same delay.
- **Sends, side inputs and controllers** in a slot use the front left and right only.
- **Installed plugins** take two channels, so the surround mix passes them by. Their slot is
  dimmed and tagged **2.0**, and its tooltip says so. With surround off they work as before.

In the Tracker's **Mix** page, a placed track's pan cell reads its direction (C, L30, R110, 180) with
its distance as a thin line under it: drag it to turn the track, Shift+drag for the distance, and
the arrow keys turn it 5 degrees (Shift: the distance). The Master's meter has one lane per
channel.

