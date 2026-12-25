# Scribe: editing the notes of a recording

Scribe finds the notes in a recording of a voice or a solo instrument (or, in Beta, of chords and
parts) and lets you change them one by one: their pitch, timing, length, level and colour. Open it
with **Note edits > Edit notes** on an audio clip (in every layout), or load the **Scribe**
instrument and give it audio.

The window has three slim rows at the top and the note canvas under them:

- **The source row:** **Load audio...**, **From URL**, the take (its name and length; its menu lists
  the recorded takes and what the take can become), **Record**, **Bypass** the edits, **Follow** the
  song, and the take's **Level**, **Start**, **Offset** and **End**.
- **The toolbar:** **Key**, **Scale** and **Detect**, the **Snap** and the **Grid**, **Correct...**,
  undo and redo, **View** and **Export MIDI**.
- **The analysis row:** **Analyse as Melody** or **Chords and parts**, the take's state, **Bounce**
  (for a clip), and **Edited | Original** to compare.

On the canvas each note is a box at its pitch, with the sung pitch line drawn through it and a faint
band showing how loud it is along its length. The waveform runs along the bottom. The **Inspector**
sits beside the canvas, so it never covers a note.

## Getting audio in

- **Load audio...** or **From URL**, or drop audio files on the window or the channel row. With
  several files the first loads here and each further one makes a new Scribe below it (one undo
  step). A Scribe that already has edits asks first: replace its audio, or make a new Scribe.
- Drag a placed audio clip from the playlist onto a Scribe: it comes in with its trims, fades, gain,
  place and notes, and the clip is muted (one undo step).
- **Record** arms the mixer track the Scribe plays on. When recording stops the newest take loads
  in; every pass stays on the playlist, muted, and the take menu swaps between them. The record
  filter's **Audio, then edit notes** opens Scribe on each new take by itself.

## Melody, or chords and parts

Scribe reads a take as a **melody** (one note at a time) unless you choose **Analyse as Chords and
parts** (Beta), for pads, piano, guitar and sung parts. If a melody reading sounds like chords, the
analysis row offers to read it again that way. Changing how a take is read asks first when edits
would be lost, and is one undo step.

## Tools

| Key | Tool | What it does |
| --- | --- | --- |
| 1 | Select and move pitch | Click to select, drag up or down to move the pitch. Shift: fine. Alt: free of the snap. **Double-click a note to put it right on the snap.** |
| 2 | Move in time | Drag notes left or right. They land on the time snap (Alt: free). |
| 3 | Stretch | Drag a note's start or end. Also on the time snap. |
| 4 | Split | Click where a note should be cut in two. Drag the line between two joined notes to move where one ends and the next begins; double-click that line to join them. |
| 5 | Join | Click a note to join it with the next one. |
| 6 | Drift | Drag down to steady the slow wander of the pitch, up to exaggerate it. Double-click: none, or back as sung. |
| 7 | Vibrato | Drag up for more vibrato, down for less. Double-click: none, or back as sung. |
| 8 | Level | Drag up or down for louder or quieter. Drag a note's top corner sideways to fade it in or out. |
| 9 | Formant | Moves the voice's colour without changing the pitch. |
| 0 | Consonants and breaths | Shows the consonants and breaths on the waveform. Drag one (or a note) down to soften it, up to bring it out. |

With the Select tool, a small diamond appears between two joined notes under the pointer: drag it
sideways to make the pitch glide from one note into the next more slowly or more quickly. A
double-click puts the glide back as sung.

**Split** is always one key away: press **S** with the pointer over a note, or choose **Split here**
in the note's right-click menu.

## Snap

**Snap** decides where a pitch lands: **Scale** (the key and scale shown at the left), **Semitone**,
**Chord** (the song's chord track) or **Off**. On **Semitone**, a dragged note keeps its own cents: a
note sung 7 cents sharp stays 7 cents sharp on the new semitone. While you drag, the note's name and
cents show beside it.

**Time snap** (Off, Beat, 1/8, 1/16, 1/8 triplet) is where Move in time and Stretch land.

## The Inspector

Select a note and the **Inspector** at the canvas's right shows it: its pitch, which note it is (or
how many are selected), what was sung, the previous and next note and **Play**. Its sections fold
and stay folded:

- **Pitch:** pitch, drift, vibrato, the transition into the note and the glide out.
- **Sound:** level and formant.
- **Fades** and **Consonants and breath**.

With several notes selected, a row that differs between them reads *mixed*; moving it sets them all.
Double-click a slider for its default, right-click it to type a value or set every selected note to
it. **Reset...** and **Delete note** (or **Restore note**) sit at its foot. With nothing selected it
shows a summary of the take. Drag its edge to make it wider or narrower, or fold it to a slim rail;
a double-click on a note or Enter opens it again.

## Correct...

**Correct...** opens the Inspector's **Correct** tab, which changes every note (or the selected
ones) at once, with the result playing and showing as you move its controls:

- **Pitch**: how far each note's centre moves onto the snap, how much of its slow wander is taken out
  (the vibrato stays), what it snaps to, and the tuning. Scribe measures the singer's own A4 and uses
  it; type or drag another one, or press **Use it** to go back. **Leave notes I changed by hand**
  keeps your own edits.
- **Timing**: a grid and how far each note's start moves toward it. Joined notes stay joined.
- **Level**: evens out how loud the notes are.
- **Humanize**: small random changes in pitch and timing, for a natural or doubled take.

**Apply** keeps it as one undo step. **Cancel** or Esc puts the notes back as they were.

## The note menu

The right-click menu on a note has **Reset** (pitch, timing, level, formant or everything),
**Centre on the snap**, **Split here** (S), **Join with the next note** (J), **Copy edits** and
**Paste edits** (Ctrl+C and Ctrl+V, Cmd on macOS: the shaping of one note onto others), and
**Select** (notes on the same pitch, everything after or before, notes more than 20 cents off).

## Keys

Arrows move the selected notes by a semitone (Shift: a cent, Alt: 5 cents). R resets them, Delete
silences them (**View > Show deleted notes** brings them back), J joins, S splits, Tab moves to the
next note, Ctrl+A (Cmd+A) selects every note.

## View

**View** shows or hides the deleted notes, the original pitch, the waveform and the consonants and
breaths, follows the song position while it plays (the playing note is outlined), fits the notes or
zooms to the selection.

## Using the take

The take menu's **Use the take** offers **Export audio...** (the edited take as a WAV file, exactly
what Scribe plays), **Render in place**, **Place on the playlist** (a clip that keeps the notes) and
**Notes to a pattern**. You can also drag the edited take out of the window as a file.

## Export

**Export MIDI...** saves the notes as a MIDI file, as notes only or with each note's sung line (as
edited) as pitch bend.

## Assistants and scripts

Scribe can also be driven by an assistant (MCP tools such as `scribe_notes`, `scribe_load_audio`,
`scribe_record` and `scribe_render`) and by Lua scripts (`project.scribe`).
