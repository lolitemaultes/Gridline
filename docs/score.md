# The Score

The Score shows the notes of the selected channel, in the pattern you are editing, as written music.
They are the piano roll's own notes: a note written, moved or deleted here changes there, with the
same selection and the same undo.

Open it with **View > Score**, under Piano roll. In the Tracker it is a page after **Roll**. The
command palette finds it as Score, and the piano roll's menu has **Open the Score**; the Score's menu
has **Open the piano roll**. It has no shortcut until you give it one, in the shortcut settings under
**Score**.

## Writing notes

Choose the Write tool and a length, from whole to sixteenth, dotted or as a triplet. The note shows in
grey under the pointer where a click will put it: on the line or space you point at, on the beat.
Hold **Alt** to place it finer. An empty bar always follows the last note, so there is room to go on.
With the Select tool, a double-click writes a note too.

## Selecting and changing notes

- **Select:** click a note, or drag over empty space for a box. **Shift** adds the box to what is
  selected, and **Ctrl**+click adds or removes one note.
- **Move:** drag a note up or down to the next line or space. It stays in the key. Drag it sideways to
  move it in time, on the grid; hold **Alt** to place it freely. You hear the note as it moves, and
  **Esc** or a right-click puts it back. The up and down arrows move the selected notes by a semitone.
  Grouped notes move together.
- **Copy:** hold **Shift** and drag. The notes stay and their copies go along, as in the piano roll.
- **The Score's menu** has more for the selected notes: **Transpose** (also by a step in the key),
  **Mute** and **Note properties**, for example for the velocity.
- **Length:** the length, dot and triplet buttons also change the selected notes.
- **Sharp, flat and natural:** these buttons change the selected notes on the line or space they
  stand on.
  A note you give a sign stays written that way: D made flat is D flat, not C sharp. It is for reading
  only and never changes the sound. It stays through copying, octave moves and saving; any other change
  of the note's pitch drops it. Gridline 0.7.9 and older drop it when they save the song.
  Notes taken over into Scribe get their letter from the key.
- **Erase:** drag over notes with the erase tool, or with the right button and any tool. Every note
  you pass goes when you let go, in one undo step. Delete removes the selected ones.

The piano roll's keys work here too: arrows, copy, paste, cut, duplicate, select all and the tool keys.

## Words

Click a note, choose **Words** in the Score's menu and type. Each note has its word, or part of one, under
it, for the person who sings or plays from the page. With no note selected it starts at the first.

- **Space** goes to the next note, and one without a word is left empty.
- **-** ends a syllable: a hyphen joins it to the next one.
- **-** with nothing typed holds the word before over this note, and a line under the notes shows it.
- **Backspace** at the start of the field goes back to the word before.
- **Esc**, Enter or a click elsewhere ends it.

A pasted line goes under the notes word by word; if it has more words than there are notes, a notice says how many were left out. Double-click a word to change it; an empty field takes it
away. The words go along the staff you start on, and all notes that start together have the same word. A bar grows
where a word is wider than its note, so words never touch. The words are for reading: they do not change the
sound. **Undo** takes back one word at a time.

A song with words is saved in the format of Gridline 0.8.0; Gridline 0.7.9 and older do not open it.

## Playing notes in, and the keyboard

- **Step record:** switch it on in the Score's menu, stop playback and play notes on a MIDI keyboard or
  the typing keyboard. Each note or chord is written at the red cursor, as long as the length you chose
  in the toolbar, and the cursor moves on. The right arrow leaves a rest and the left arrow goes back;
  with the typing keyboard on, **Backspace** removes the last step. Click a bar number to put the cursor
  there.
- **Without the mouse:** go to the Score with **Ctrl+F6** and to the notes with **Tab**. The arrows move a
  frame over the music: left and right by the chosen length, up and down to the next line or space.
  **Enter** writes a note there, **Delete** erases it, and a screen reader says what is in the frame.

## Moving about

The music is one long line. The page button beside the zoom buttons, or **Page view** in the Score's
menu, shows it in rows down the page instead, as many bars in a row as fit. Everything works the same
there: click a row's bar numbers to play from there, drag a note into another row to move it in time,
and use the wheel to go down the page. While it plays, the page turns to the row that plays.

Click the ruler to play the pattern from there; the small triangle in it marks the pattern's end. Drag
the scrollbar under the music, or drag one of its ends to zoom. **Ctrl**+wheel and **View > Zoom in**
zoom as well. **Follow playback** in the Score's menu keeps the playing bar in view.

## How the page is read

The clef is **Treble**, **Bass**, **Grand** (both), **Alto**, **Tenor** or **Drums**. On **Auto**
Gridline chooses it from the notes. A clef you choose belongs to the channel and is saved in the
project. The key signature comes from the song's key at that place, or from the piano roll's scale,
and the song's chords stand over the staff.

On the drum staff each drum has a line or space of its own: crosses are cymbals and hats, a cross in a
ring is the open hat, and the feet's stems point down. The line at the bottom of Gridline names the drum
under the pointer. The keys are the General MIDI drums; Abacus and Drum Model put their pads where the
pads' names say, and open on the drum staff by themselves. The up and down arrows go from drum to drum.

A clarinet, a horn or a saxophone reads its part higher than it sounds, a guitar an octave higher. **Written
for** in the menu writes the channel's notes and its key that way. Only the writing changes: the notes and
the sound stay as they are, and what you write or move sounds as it should. For a selected note the line at the
bottom says both: "D4 (sounds C4)". The choice is saved with the channel.

**All channels** in the menu shows every channel with notes in the pattern, one under the other, with its name
over its staff. The channel you edit stands out and has its name in bold; click a note or an empty place on
another channel's staff to edit that one. The other channels' notes cannot be changed by accident: the
selection box and the eraser pass over them.

A bar with notes on four or more short lines above or below the staff is written an octave nearer, with **8va**
or **8vb** and a dashed line over the whole bar (**15ma**, **15mb**: two octaves). The line goes on until a bar no
longer needs it.

Played notes seldom fall exactly on the beat, so the page writes them at the nearest value. **Finest
value** in the menu decides how fine that is: **Auto** chooses for you, **Read triplets** lets triplets
be written, and **Exact lengths** also writes the short gaps between notes, as rests. These change the
page only, never the notes: they play as before.

A narrow window keeps the notes' lengths in the toolbar and leaves the clef and the finest value to
the menu. The narrower it gets, the more gives way: the zoom first (it stays in the **View** menu), then the page view
and the lengths. While step recording is on, the lengths stay and the tools give way to them.

## Sheet music

**File > Export > Sheet music** puts the arrangement on paper: every channel with notes, or **One part** for one
player. The page beside the choices is what the file will look like. While the arrangement is empty it shows
the pattern you are working on.

- **Written for** writes a part for an instrument that reads higher or lower than it sounds. Its key and the
  chords go with it, and its name stands on the page: "Clarinet in B♭". The song does not change.
- **Format** is PDF, for printing and reading, or MusicXML, which notation programs open and can change.
- **Paper** is A4 or Letter. A MusicXML file has no pages of its own: the program that opens it lays them out.
- **Title** and **Composer** come from **File > Project info** and can be changed for this page.
- **Tempo**, **Chord names**, **Words** and **Bar numbers** can be left out. In a whole song the chord names stand
  over the first part and are written for its instrument, as its notes are.

The arrows under the page, or the wheel over it, turn the pages. **Save** writes the file; the
text of a PDF can be searched and copied. Clips are written as they play: repeats are written out,
and muted clips, muted notes and empty bars at the end are not. Only the tempo at the start is written.

## See also

- [Piano roll](piano-roll.md)
- [Chord lane](chord-lane.md)
