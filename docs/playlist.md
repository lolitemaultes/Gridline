# Playlist: arranging tracks

## Selecting track headers

| Do this | To |
| --- | --- |
| Click a track's header | Select that track |
| Ctrl+click (Cmd+click on macOS) a header | Add it to the selection or take it out |
| Shift+click a header | Select every track from the last one you clicked to this one |

The header's own controls (the mute switch, the arm, input and monitoring buttons of an audio
track, the channel of an instrument track, the "+" and the fold arrow of a group) keep doing what
they did; a double-click on the name still renames the track.

## Moving tracks

Drag a track header up or down to move the track. If it is one of several selected headers, they
all go together and keep their order. You can also drag the "..." handle at the bottom left of a
header (a click there still opens the track menu). While you drag, an orange line shows where the
tracks will land, and the playlist scrolls when you reach its top or bottom edge; let go to move
them, or press Esc (or right-click) to cancel.

**Move up** and **Move down** in the track menu, or Alt+Up and Alt+Down with the playlist focused,
move the selected tracks one place.

Everything that belongs to a track travels with it: its clips, name, colour, height, mute, lock,
icon, live settings and, for audio and instrument tracks, the mixer track or channel it is linked
to. Tracks you never named show their new number.

Groups stay together:

- dragging a group's top track moves the whole group;
- a track dropped between the members of a group joins that group;
- a member dragged out of its group leaves it;
- one step up or down passes a folded group as a whole.

Each move is one undo step, is saved with the project and reaches collaborators. Moving tracks
changes only the arrangement you are working on.

## Placing and moving several patterns

To place several patterns at once, select them in the list on the playlist's left (Ctrl+click, or
Cmd+click on macOS, adds one; Shift+click selects a range) and drag any of them onto the playlist. They
land one under another, in the order of the list, all starting where you drop them; while you drag, ghost
clips show the places. Locked tracks, tracks folded into a group, a group's title, automation lanes and
(for patterns) audio tracks are passed over. Audio clips and automation clips of the list go the same
way. One Undo takes them all back.

To move several clips that are already there, Ctrl+drag (Cmd+drag on macOS) a box over them, then drag any
one of them with the Draw tool: the others go along, in time and across tracks. The Select tool draws the
box without Ctrl, but it does not move clips.

A pattern dropped on a track gives it its name when the track has none of its own ("Track 5"), and
names the mixer track it plays into in the same way ("Insert 5"). Names you gave stay. The mixer track is
left alone when the pattern plays into the master or into several mixer tracks; the routing never
changes. When you rename the pattern later, the tracks it named follow, in every arrangement, unless you
renamed them since.

## Locking a track

**Lock** in the track menu keeps the track's clips as they are: which clips it has, their place,
length, audio and sound. An edit of them is not made, and a notice names the track. With clips of
other tracks selected too, those change and the locked ones stay. **Insert space**, **Delete space**
and **Duplicate** (time) are refused only when a clip on a locked track would move or be cut. In the
clip menu and the Audio clip window, everything that changes the clip is greyed out.

You can still open and rename a clip, show its take lanes, render it to a file, edit the notes of its
pattern, and move, copy or delete the track itself. Undo and redo work as always.

A recording is never lost: a take for a locked track goes to the nearest free track below it, or to a new
one at the end, and a notice names both. Loop layers recorded over a pad of a locked track go into one new
clip on such a track, which plays along. Deleting a pattern, or the channel of an audio clip, is refused
while a locked track uses it, in the arrangement shown or in another one; the notice names that arrangement.
Commands that choose a track for their new clip (recorded automation, a render, stems, an imported file,
**Send to playlist**) pass over locked tracks. In a shared project the lock holds for everyone; an edit someone made
before the lock reached them still arrives. A new tempo, another PPQ and a relinked sample reach locked clips too.

## Arrangements

A project can hold several arrangements of the same patterns and sounds. The arrangement switcher
in the header (in Studio and the Tracker alike) shows the arrangement you are on,
with a dot while it plays. Click it for the list, with each arrangement's length in bars, and pick
one to switch to it. The same list has **New arrangement**, **Duplicate arrangement**, **Rename
arrangement**, **Move arrangement up** and **Move arrangement down**, and **Delete arrangement**
(when there is more than one). The Export audio window can render the current arrangement, a
chosen one or every arrangement (see [docs/rendering.md](rendering.md#the-export-audio-window)).

## Playing to the end of the song

In Song mode, playback goes back to the start when it reaches the end of the song and plays on. To
stop there instead, tick **Stop at end of song** in the Stop button's right-click menu. Exports
always end at the end of the song.

## Clip menus

Right-click a clip to delete it; hold the right button and sweep over clips to delete each one it
touches. The clip's menu opens from the arrow at the start of its name, or with a right-click on
the name. Every kind of clip has its menu in the same order: the clip's name, how to open it, its
switches (mute, loop, reverse), its settings and tools in submenus (a pattern clip's split and
merge commands are under **Split and merge**), render, the Stage, and **Delete** last. An audio
clip's gain, pan, pitch and fades are in its **Gain, pan, pitch and fades** submenu, and an
automation clip says what it drives in the hint of **Edit automation...**.

## Gain and pan of audio clips

Each audio clip has its own gain (from -96 dB, which is silence, to +36 dB) and pan. Point at a
clip and drag the small handle that shows on it up or down to set the gain; a dashed line and a
dB readout show the level while you drag. Gain and pan are also in the clip menu's **Gain, pan,
pitch and fades** submenu and in the [Audio clip window](audio-clip-editor.md). A clip whose gain
or pan is changed shows it in its name strip. Both play in exports too.

## Cutting audio clips on transients

When you cut or slice an audio clip, the cut can land on the nearest transient (the start of a
hit) instead of the grid: tick **Snap to transients** in the snap menu. Hold Ctrl+Alt while you
cut to flip it for that cut.

## Audio clips, tempo and pitch

Switching a clip or its sampler to Stretch, or giving a sample its tempo, locks its clips to the
song's bars and beats, so they stay in place when the tempo changes. Setting the sample's tempo
back to 0 unlocks them.

The root note and fine tune of the channel that plays an audio clip (set in the Audio clip window,
the sampler or the channel rack) change the clip's pitch: it plays higher or lower exactly as the
channel's notes on C5 do, and keeps its length. This works in every time mode.

## Renaming a pattern

Right-click a pattern in the top bar's pattern picker or its list, in the Browser's current
project, in the playlist header or in the Tracker's pattern bank, and choose **Rename...**.

## ARA plugins

An installed plugin that supports ARA 2 can edit an audio clip directly: choose **Edit in ARA
plug-in** in the clip's menu. See [docs/ara.md](ara.md).

## Rendering clips

Right-click a clip, or open an audio clip's header drop-down, and choose **Render clip to audio**. The clip is rendered on its own (its track's effects and its automation included, nothing else in the song) over exactly its length, and replaces itself with an audio clip on the same track, at the same start and of the same length, muted if it was muted. The new audio plays on a sampler channel named after the clip with "(rendered)", and the render is sample for sample what the clip played, at the rate your sound device runs at. **Render clip to file...** saves the same render as a WAV file instead.

With several clips selected the rows are **Render each clip to audio** (each clip becomes its own audio clip, all in one undo step) and **Render each clip to a file...**, which asks for a folder and writes one WAV file per clip, named after the clips ("Name", "Name 2" and so on), never overwriting a file already there.

## Silence

An audio clip's menu has **Silence**: **Trim silence at the ends** moves the clip's start and end in to its first and last sound, and **Remove silence** cuts the clip into its parts with sound and takes out the silences between them. The first part keeps the clip's identity; each cut gets a short fade, and the clip's own fades stay at its ends. With **Close the gaps** on, the parts are packed one after the other from the clip's start and the later clips on the track move left by the time taken out. A looping clip is left alone (turn its loop off first).

**Silence settings** (in the same menu, and in Loupe) holds the detection, shared by the playlist, Loupe and the instruments:

- **Automatic threshold**: the threshold follows the audio's noise floor; turn it off to set a **Threshold** in dB.
- **Shortest gap**: quieter stretches shorter than this stay (pauses inside a phrase).
- **Margin**: kept before and after each sound.
- **Fades**: the length of the fade at each cut.
- **Keep breaths**: short quiet sounds between louder phrases stay; off, they count as silence.
- **Close the gaps**: as above, for Remove silence in the playlist.

Short clicks in a silence count as silence. Every change is one undo step and reaches collaborators.

## Audio tools

An audio clip's menu has **Audio tools**, in every layout (Studio's playlist and the Tracker's clip pages), with Loupe's tools for the clip:

- Repair: **Clean up...** (noise reduction), **Declick...**, **Declip...**, **Deverb...** and **Noise gate...**
- Sound: **Equalize...**, **Reverb...** and **Blur...**
- Level and direction: **Normalize...**, **Amplify...**, **Fade in...**, **Fade out...** and **Reverse**
- Time: **Drum loop stretch...**

Each opens the tool's window with the same settings and presets as in Loupe (see [Loupe's repair tools](plugins/loupe.md#repair-tools)), and its **Preview**: the result loops while you change the settings, **A** plays it, **B** the clip as it is and, for the repair tools, **C** only what the tool takes out. **Accept** runs the tool with its progress shown; **Stop** leaves the clip as it was. **Reverse** has nothing to set, so it opens no window: it turns the audio round at once (the selected clips with it, and only the clip editor's selection when there is one), and shows its progress with **Stop** only when it takes a moment. **Fade in** and **Fade out** keep their window for the fade's curve.

The tool works on what the clip plays: its own part of the sample (from its start to its end, after any slip), in the direction it plays. When the clip editor has a time selection on the clip, the window offers **Whole clip** or **Selection**, and Clean up can learn the noise from the selection.

Nothing is overwritten: the result is a new file in the project's **Edited audio** folder, and the clip plays it from then on. A clip that shares its sample with other clips gets a channel of its own, a copy named after the original with **(edited)** after it (Kick becomes Kick (edited); an edited clip processed again keeps that name), so the other clips keep the original; a clip alone on its channel keeps its channel and its settings. With several audio clips selected, the tool runs on each one with the same settings (each clip its own new file) and one progress bar. **Drum loop stretch** and **Reverb** change the length: the clip then plays the new audio whole and takes its new length (a loop at its new tempo, a reverb with its tail). Every run is one undo step, which brings the original audio back, and in a collaboration session it reaches the others as one edit with its new files.

Spectral editing needs Loupe's spectrogram: use **Send to Loupe** for that.

