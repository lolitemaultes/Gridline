# Live sequencer (Clip Sources)

The transport's **LIVE** mode turns the **Clip sources** window into a launch grid for pattern
layers. Pattern and Song modes are unchanged: leaving Live brings the source list back.

## The grid

Unlike Ableton's Session view, the axes are turned:

- **Rows**: parent patterns, in the pattern list's order.
- **Columns**: child channel layers. A cell exists where a pattern has steps, notes or
  automation for that channel; the channel's header holds its controls, which apply to the whole
  channel.
- A **parent** cell (at the start of a row) launches the complete group of its layers.
- A **child** cell launches only that layer, with its automation.

A channel column plays one layer at a time. A source is identified by **its pattern and its channel**, not by
its instrument: two patterns using the same sampler are different sources.

## Launching and queueing

| State | Look |
| --- | --- |
| Inactive | empty well |
| Stopped | dim pattern colour |
| Queued | red outline and a clock mark |
| Playing | bright cell, moving playhead |
| Stopping | amber outline until the boundary |
| Fill | bright cell with **F**; the loop it returns to is kept |

- Clicking an idle cell launches it.
- Clicking another cell in a playing channel column queues it; the current loop finishes first.
- Clicking the queued cell again cancels the launch. There is one pending launch per channel; a
  new one replaces it.
- Clicking a playing cell stops it at its loop end (Shift+click starts it again at once).
- **Stop all** stops every layer at its boundary; **S** in a channel header stops just that channel.

## Playback styles

Each channel header has a style:

- **Loop** (default): plays continuously. A new clip waits for the end of the playing loop.
- **Fill**: plays the launched clip once, then returns to the loop it replaced. The old loop's
  position keeps running silently, so it comes back in phase.

## MIDI transformations

Each channel header has non-destructive transformations in its **FX** popup. They change only what Live
plays, never the pattern or its Playlist clips:

- **Transpose** by semitones (or whole octaves), −48…+48.
- **Reverse note order** inside the loop.
- **Subdivision** 1x, 2x, 4x, 8x: the loop's first half, quarter or eighth repeats (a Beat
  Repeat-style stutter); notes are cut at the repeat window.

The channel's launch quantisation is there too. **Loop end** waits for the playing loop; the other
grids (beat, bar, 2/4/8 bars, triplets) wait for their next line, and never cut a loop short.

## How it stays in time

Every layer starts at an absolute transport tick on the launch grid. A layer then loops with its
own length (a channel's step loop, or the pattern's length) by taking the transport position
modulo that length. Different loop lengths therefore keep their own playheads while staying
locked to the same transport: no drifting clocks.

## Parent launches

Launching a parent compares its layers with what is already playing:

- the exact same pattern and channel keeps playing, with its playhead untouched;
- a different pattern's layer in that channel is queued for replacement;
- a layer that is not playing starts;
- layers owned by an older parent that the new parent does not hold are stopped at their boundary.

Independent layers that exactly match are adopted by the parent instead of restarted.

## Transport and the song

Live mode does not play the Playlist arrangement. **Song** and **Pattern** keep their own
playback, and switching modes stops the live layers. In the Clips layout the clip grid's own Live
behavior (the live area, Pads, follow actions) is unchanged; the layer grid is the Studio
Playlist's Live surface.

## Saving

Styles, transformations and launch quantisation are saved with the project (`liveLayers`) and are
one undo step each; they reach collaborators like any other edit. What is playing, queued and the
playheads are performance state and are never saved.
