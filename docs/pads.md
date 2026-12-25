# Pads: playing a song live

**Pads** is the performance view: a clip grid for playing a song live, with a rail beside it that shows
what plays next and holds the crossfader, eight performance macros and the loop layers of the
selected clip. The grid has its own launch keys, follow actions, selection, slot edits and drag and
drop, and while it shows, launched clips play over the song.

## Where it is

- **Studio**: **View > Pads**. It opens as a tab beside the Playlist and the Piano roll. Drag the tab
  out to float it, or back into that area, like any other window; a layout you saved keeps the place
  you gave it. The rail is on the right.
- **Tracker**: the **Pads** page, in the Tracker's own look, with a performer box for what plays next,
  the crossfader, the macros and the layers.

Where the window is too narrow for the grid and the rail together, the rail folds away and a **Grid /
Performance** switch shows one or the other.

## No clip grid yet

A song with no clip grid shows **No clip grid yet** and **Make a clip grid from this song**: the song's
parts are copied into the grid as scenes (or, with nothing to copy, an empty grid of four scenes is
made), in one undo step.

The grid stays in the Pads. The song itself does not change: the Playlist shows the same clips in the
same places, bar 1 is still the song's first bar, the loop, markers, chords and Project End stay with
the music, and playing, rendering or exporting the song leaves the grid out. This is the same in every
layout and for everyone in a collaboration session.

To take a grid away again, use **Remove the clip grid**: in the Pads' **More** menu (the **...** button
at the right end of the toolbar), on a scene's right-click menu (the Tracker's Pads page), or in the
Playlist's options menu under **Live area**. It deletes the grid's
clips and gives the song back exactly as it was before the grid, in one undo step.

Everything that reads song positions counts from the song's start, after the grid: the position
display, the event list, MIDI and DAWproject exports, MIDI files imported into the song, scripts and
AI assistants connected through MCP.

In Studio, the Playlist's own live area (**Tools > Prepare the live area**, or a live area from an
imported project) still shows at the start of the Playlist. **Live area > Show it in the playlist**
turns that on or off for the song.

### A song changed by Gridline 0.7.9

In 0.7.9, making a grid outside Clips showed the grid's clips at the start of the Playlist and moved the
song after them. Opened in a newer Gridline, such a song looks and plays as it should in the
Tracker. In Studio, untick **Live area > Show it in the playlist**, or use **Remove the clip
grid** to get the song back as it was before the grid.

## The grid

The toolbar over the grid has the launch quantisation (where a launched clip starts, for every track;
a clip can have its own), **Follow** (follow actions on or off for every clip and scene), **Back to
arrangement** (stops the launched clips and gives every track back to the song), **Record set** (what
you launch is written into the song as you play it, when you stop), **Stop all** and **Controller
ring**. Controls that do not fit fold into a **More** menu at the right end, so nothing wraps.

- The grid sizes its columns to fill the window with whole columns. With more tracks than fit, it
  scrolls one column at a time, and a **+N** mark at the edge says how many tracks are out of view
  (click it to scroll one column).
- **Main** always sits at the right edge of the grid. Track columns fill from the left; drop files and
  instruments in the space between them and Main to make new tracks.
- A track with several mixer tracks (a drum pattern, for example) shows a combined meter and a count.

## The rail

- **Next**: what is playing, what waits to start, and how long until it does (in bars, with a bar
  that fills).
- **Crossfader**: fades the tracks on side **A** against the tracks on side **B**. Each track's side is
  set in the row under its stop button (click: A, B, or no side). Tracks on side A fade out as the
  crossfader moves to B, and the other way round. The curve is **Smooth**, **Sharp cut** or
  **Linear**. Right-click the crossfader to automate it or link it to a controller.
- **Macros**: the song's eight performance macros. Right-click any knob in Gridline and choose **Link to
  macro** to have a macro drive it. **Edit** names the macros and shows (or removes) what each one
  drives.
- **Loop layers**: the layers of the selected clip (see below).

## Loop layers

A clip in the grid can record layers over itself, one per pass, while it plays: **Record loop layers**
in the pad's right-click menu, or **Rec** in the rail. For a MIDI clip, the notes you play on its
track become the layer; for an audio clip, the armed input of its mixer track is recorded, one full
pass at a time.

- Up to 16 layers per clip. Click a layer to mute or unmute it; right-click it to solo it, set its
  level or remove it. **Undo layer** removes the newest, **Clear** removes every layer.
- **Merge layers** turns the audible layers into one recording (into the clip's pattern for MIDI, into
  one new recording for audio), freeing room for more.

## The controller ring

The controller ring is the part of the grid a controller's pads reach, **8 x 8** or **4 x 4**. It shows
while the pointer is over the grid. A pad outside the ring says so; move the ring to link it.

## Undo and collaboration

Every edit in the Pads (a track's side, the crossfader's curve, a macro name, a layer, a merge) is one
undo step. The crossfader, its curve and the performance macros are saved with the project and, in a
collaboration session, are shared like any fader.

## See also

- [Stage view](stage-view.md)
- [Playlist](playlist.md)
- [MIDI devices and controllers](midi-devices.md)
- [Workspaces](workspaces.md)
- [Collaboration](collaboration.md)
