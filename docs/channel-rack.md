# Channel rack: cloning, hiding, audio clips, new patterns, polyrhythms and the mixer track

## The mixer track number

The box between a channel's volume knob and its name shows the mixer track it plays into (M is the
Master). Drag it up or down, or scroll the mouse wheel over it (no button held), to move the channel to
the next or previous mixer track; right-click it to pick one from the list. A turn of the wheel is one
undo step and reaches collaborators. When the rack scrolls (many channels, or a long pattern), the plain
wheel scrolls the rack: click the number first, or hold Ctrl (Cmd on macOS) while scrolling, as for the
pan and volume knobs.

Shift+wheel scrolls a long pattern's steps sideways, over the steps and the mixer track number too.
When Settings > Interface > **Wheel over controls** lets the wheel adjust the controls, Shift+wheel
over a pan or volume knob is the knob's fine step.

## Rack size and name width

**Rack size** in the rack's menu makes the rows **Normal** (26 px, as before), **Large** (32 px) or
**Extra large** (40 px). The headphones button, the knobs, the mixer track box, the name button and
the steps grow with the rows; the knobs never get smaller than the app's smallest knob, and the
automatic name column grows by the same amount, so names never get squeezed. A floating rack grows
once when you change the size, so every row and step fits (as far as the window allows). The
Tracker's Steps page uses the same size.

Drag the right edge of the name buttons to set how wide the name column is (64 to 320 px). The
steps take the rest and scroll sideways when they do not fit. Double-click the edge, or choose
**Rack size > Automatic name width**, to go back to the automatic width. Both settings are yours
alone: they are kept in your settings, never in the project.

## Clone with or without the notes

Right-click a channel's name for these:

- **Clone** makes a copy of the channel (its instrument, settings and routing) with its steps and
  notes in every pattern.
- **Clone without notes** makes the same copy with no steps and no notes, ready for a new part.
  Shortcut: Alt+Shift+C. The rack's options menu has **Clone selected without notes** for several
  channels at once.
- **Clone with this pattern's notes** copies only the current pattern's steps and notes.

In the Tracker, the instrument menu has **Clone without notes** too. Each clone is one undo step.

## A channel's sequence in a new pattern

When a channel has lit steps or notes in the current pattern, its menu offers:

- **Copy to a new pattern**: a new pattern, right after the current one, holding just that
  channel's steps and notes, with the same length, steps and meter. The current pattern keeps
  them. The new pattern becomes the current one.
- **Move to a new pattern**: the same, and the current pattern no longer has them.

In the Tracker, the instrument menu has **Copy its notes to a new pattern**. Each is one undo step.

## Deleting several channels

Select channels in the rack (Ctrl+click or Shift+click their names), then right-click one of them
and choose **Delete**, which shows how many it removes, or press Shift+Delete. One question
confirms it, and the channels go together with their notes, steps, automation, mixer routing and
track links, as one undo step that reaches collaborators. The same works for instruments in the
Tracker.

## Transpose

The **Misc** tab of a channel's settings has **Transpose** beside the fine tune: from -48 to +48
semitones, for built-in and installed instruments alike. It is saved with the project, can be
undone, automated and linked to controllers, and a change while notes play leaves none of them
hanging. The semitone knobs of the built-in instruments move in whole semitones; hold Shift or
Alt for fine steps.

## Hiding channels

Right-click a channel and choose **Hide from the rack** (or select several and use **Hide
selected** in the rack's options menu). A hidden channel keeps playing and keeps its steps and
notes; it is just not shown in the rack.

While channels are hidden, the rack's toolbar shows how many (for example **2 hidden**). Click it,
or open **Hidden channels** in the rack's options menu, to see them: click one to show it again,
or **Show all**. Hidden channels are saved with the song, are hidden for everyone in a shared
session, and hiding or showing is one undo step.

## Audio clips in the rack

Every audio clip in the playlist plays through a channel, and that channel is in the channel rack.
However the audio got there (dropped from the browser or from outside Gridline, recorded, rendered,
sent from Loupe, split into stems, chopped, or brought in with a project), its channel is listed.

- An audio clip channel is a row like any other sample channel's: its name button, mute, pan,
  volume and a row of steps. Click a step and it plays the channel's sample there, as on any
  sampler channel; the piano roll and the graph editor open from it as from any row. Its clips in
  the playlist play as before. This is the same in every layout that shows the rack.
- Rename it, route it to a mixer track, mute it or change its volume and pan as on any channel.
  **Delete** removes the channel and every clip that plays from it; one undo brings both back.
- The display filter at the left of the rack's toolbar has **Audio clips**, which shows only these
  channels.
- A new channel always comes into view: the rack scrolls to it, and if a display group is shown
  that would hide it, the rack shows all channels again.

**Select unused channels** does not pick audio clip channels: their clips play from them. A channel
from an older project needs nothing done to it: if a playlist audio clip plays from it, it is listed
as an audio clip channel, and it sounds exactly as before.

## Dropping audio on the rack

Drag audio onto the channel rack and it plays in a Sampler. It can come from the browser (any
folder or section: Packs, Recent, the project's Samples used, Recorded, Imported, Clipboard files
and the rest), from your file manager (one file or many), from the playlist's list of clip sources,
or straight from the playlist: move an audio clip with the pointer out of the playlist onto the rack.

- **Below the last row:** a new Sampler channel at the end of the rack. A line under the last row
  shows where it goes.
- **Between two rows:** the new channel goes there, with a line between the rows.
- **On a sample channel's row** (a Sampler or another instrument that plays a sample): its sample is
  replaced; its routing, volume, pan, steps and notes stay. Hold **Shift** to add a new channel
  below it instead.
  Between two instruments that play a sample, the sample stays too. Projects saved before 0.8.0 load
  unchanged.
- **On any other row** (a synth, a drum machine, a plugin): that channel stays as it is and
  the audio goes into a new Sampler channel right below it. The row shows **New channel below**.

Several files make one channel each, in the order they were dropped. The new channel is named after
the file or the clip, and joins the display group the rack shows. An audio clip from the playlist
brings its sound: the Sampler starts and ends where the clip does (its trimmed edges), plays
backwards if the clip does, and takes the clip's pitch, stretch and tempo sync and its channel's
sound settings. The clip itself stays where it was. In the Tracker the same drops work on the
Steps page. Every drop is one undo step and reaches collaborators with its audio.

## Colours of new channels and patterns

New channels and patterns take the next colour of the palette, so neighbours differ. To change
that, open **Settings > Project > New channels and patterns**:

- **New channels**: **Varied colours** (the default) or **One colour**, with the colour beside it.
- **New patterns**: **Varied colours**, **One colour**, or **The channel's colour** (a new pattern
  takes the colour of the selected channel).

Only new channels and patterns follow this; the ones you have keep their colours (right-click one
to change it). It is a setting of this computer, not of the song.

## Polyrhythms: a grid and a length for each row

Each row of a pattern can have its own grid and its own length, so a hat plays 12 to the bar over
a 16-step kick, a shaker plays 5 to the beat, or a bell loops every 9 steps and drifts against the
rest until they meet again.

Turn on **Show row grids and lengths** in the rack's options menu. Each row then shows a chip with
its steps per bar (orange when the row has a grid of its own) and an orange handle at the end of
its steps. A pattern whose rows already have a grid or a length shows them without the setting.

**The grid.** Click a row's chip. Choose a count in **Steps per bar**, **Per beat** or **Per
pattern**, or type any count from 1 to 64 in **Other**. **Note values** picks the grid by note length:
**1/4**, **1/8**, **1/16** or **1/32**, played **Straight**, as **Triplets** (three in the time of two) or as
**Quintuplets** (five in the time of four). In 4/4, 1/8 triplets are 12 steps a bar, 1/16 quintuplets 20 and
1/32 quintuplets 40; a note value that does not fit a whole number of times in the pattern's bar (1/4
triplets in 3/4) is greyed out. The steps play exactly where they fall in
the bar, also where that is between two ticks (5 or 7 to the bar), so a row of 5 stays in time
however long it plays. Under **The steps already set** choose what happens to steps already lit:

- **Keep them where they sound**: each step moves to the new step nearest to where it played (when
  two land on one, the louder stays).
- **Keep their order**: step 3 stays step 3.

**Back to the pattern grid** gives the row the pattern's steps again; **Every row like this** gives
every row of the pattern this row's grid. A row on its own grid is drawn stretched, so a bar is as
wide on every row.

**The length.** Drag a row's handle to the step where its loop should end (or right-click the chip,
or click the handle, for the length box). The steps after the handle show, dimmed, what the loop
plays there; clicking one of them sets the step it repeats. The length box has **Length** with -
and +, quick lengths (**1 beat**, **2 beats**, **3 beats**, **1 bar**, **From the notes**), and
what the row does **When the pattern starts again**:

- **Keep running**: the row runs on through a longer clip, so a loop of 7 steps over a 16-step
  pattern plays 7, 7, 7 ... across the bars. The rack shows when every row lines up again ("Every
  lane lines up again after 7 bars"). A new loop starts out this way.
- **Start again with the pattern**: the loop restarts at every pass of the pattern, as step loops
  did before.

A row keeps running through a pattern clip in the playlist that loops the whole pattern and through
a clip grid slot from its launch. A clip that loops only part of the pattern restarts it at its own
loop, and playing the pattern on its own (pattern mode) plays its first pass each time round.

**Don't loop** removes the length. **Burn into the pattern** writes the row out as plain content:
a row on its own grid becomes notes at the exact places, a row that starts again writes out its
repeats, and a row that keeps running makes the pattern as long as it takes for every row to line
up again (at most 64 bars). Exporting to MIDI or an FL Studio project writes the rows out the same
way, since those files have no such rows.

Every change to a grid or a length is one undo step and is shared in a collaboration session. The
Steps page in the Tracker shows the same rows. In the
piano roll a row on its own grid adds the **Row grid** snap, a bracket over each beat with the count,
and the other rows' steps as ghost notes. In the Tracker's pattern editor a row on its own grid shows
its steps on the nearest row, marked with ~, and a track loop is drawn as a line with the rows after
it dimmed; **Ctrl+Alt+L** sets the loop of the cursor's track at the cursor row (again on that row
removes it).

## Writing a sequencer's notes into the pattern

Two commands turn what a channel's sequencers play into ordinary notes in the current pattern, so
you can edit them in the piano roll:

- **Bake note effects into the pattern** plays the channel's notes and steps through its note
  effects (the arpeggiator, chords, the note sequencer, note scripts) and writes what comes out.
  Steps go in where they play, with their own key, fine pitch and shift. The note effects are then
  removed, so the pattern sounds the same.
- **Write the sequence to the piano roll** is for instruments with a sequencer of their own (Acid
  Bass, Step Bass, Plasma). It plays one pass of the pattern, writes every note the sequence plays
  (accents as full velocity, slides as overlapping notes), then switches the instrument's sequencer
  off. When Plasma's arpeggiator and clip player are both on, a small menu asks which one to write,
  so no note is written twice: **The arpeggiator's notes** writes what you hear and switches both
  off; **The clip player's notes** writes the clip and switches only the clip player off, so the
  arpeggiator goes on playing the written notes.

Both are in the channel's menu under **Steps**, in the plugin window's menu (in every layout),
and in the piano roll's **Tools** menu (where the first
is called **Bake note effects into the notes**). Each is one undo
step and reaches everyone in a collaboration session.

### An installed plugin's MIDI output

Arpeggiator, sequencer and chord plugins send notes on their MIDI output. Two commands in the
plugin window's menu (every layout) and the channel's
**Steps** menu turn those notes into a pattern:

- **Write its MIDI output to the piano roll** plays one pass of the current pattern without sound
  and writes every note the plugin sends into a new pattern.
- **Record this plugin's MIDI output into a pattern** starts the transport (if it is not playing)
  and records the notes the plugin sends while it plays, also when you change its settings as it
  goes. Stop the transport (or choose **Stop recording its MIDI output**) to keep them in a new
  pattern. In pattern mode every loop pass records over the same bars; a note is kept once.

The new pattern is named after the channel. Its notes are for the channel that plays what the
plugin sends: the first channel listening on the plugin's MIDI output port, or the plugin's own
channel when nothing listens. The plugin and the pattern you played stay as they are, so turn the
plugin's own sequencer off before you play the new pattern. Each command is one undo step and
reaches everyone in a collaboration session. Built-in instruments with a sequencer of their own
(Acid Bass, Step Bass, Plasma) can be recorded the same way.
