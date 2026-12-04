# The chord lane and the song key

The **chord lane** holds the song's chords: one strip under the ruler, the same in Studio's
playlist, Smooth and the Clips arrangement. Beside it the song has a **key track**. Together they say
what every part plays over: the piano roll can show and snap to the chord tones, the melody tool
writes over them, other views show them, and an ARA plugin is told about them.

The lane shows once the song has a chord. Before that, show it with **View > Panels > Chord lane >
Show the chord lane**; **Fold the chord lane** shrinks it to a thin strip (click its name in the
track header column to fold or unfold it, or double-click the folded strip).

## Typing chords

Double-click the lane, or press **K** while it has the focus, to type chords. The **Type chords** box
starts at the bar you clicked; type the chords one after the other (for example `Am7 D9 G | Cmaj7`)
and press Enter or **Place**. Each chord gets one bar (the dragged length when you retype a chord),
and `-` or `%` repeats the last chord. A word that is not a chord is named so you can fix it.
The lane's right-click menu has **Type chords here...** too, and on a chord **Type over this chord...**
and **Retype the chord**. The ruler's menu has **Add chords here...**.

## Editing chords

- Click a chord to select it; drag across the lane to select several.
- Drag a chord to move it, and drag its edge to resize it. Chords snap to beats (or to the playlist's
  snap when it is finer); hold **Alt** to move them freely.
- **Up** and **Down** transpose the selected chords a semitone, **Shift+Up** spells them with flats
  or sharps, **Delete** removes them. **Copy**, **Paste after it** and **Duplicate** are in the
  chord's menu, with **Select every chord**.
- A clicked chord plays on the selected channel. Turn this off with **Play chords when clicked** in
  the lane's menu.

At rest the chords are quiet pills; pointing at one shows its edge handles and its numeral in the key
(such as vi7).

## The chord inspector

Click a chord (or choose **Edit chord...**) for its inspector:

- **Root** and **Quality** (triads, sevenths, sixths, extended and altered chords, and more).
- **Bass**: the root, or another note for a slash chord.
- **Extensions**: add or clear the extra notes (**Clear every extension**, **Reset to the triad**).
- **Alternatives**: chords that share notes with this one; click one to put it in place
  (**Replace the chord**), or **Hear it** first.
- **Open in the chord tool** takes the chord to the chord tool.

Every change is one undo step.

## The song's key

The key track holds the song's key and its key changes. Choose **Set key here...** in the ruler's
menu, in **Time markers** or on the lane to open the key editor: pick the key and **Scale**, or
**Detect from the chords**, then **Set key**. **Remove this key change** takes one out.

A song that already has key markers can move them onto the key track with **Move key markers to the
key track** (in the **Time markers** menu). Once the song has a key track, keys are set there.

The key shows wherever Gridline names it (Clips' key box, the Smooth display, the piano roll), always
from the key track, and flat keys are written with flats.

## The chord tool

The chord tool (the **Chord progression** window) builds a progression chord by chord. Open it from
the lane (**Open the chord tool**, or **Open in the chord tool** on a chord) or from the piano roll's
**Tools** menu (**Chord progression editor...**).

- The **Pattern** / **Lane** switch at the top sets where the progression goes: the pattern's notes,
  or the song's chord lane from a bar (**From bar**).
- **Key chords** lists the chords of the key, and **Borrowed** the borrowed chords that go with it.
  Click one to add it; right-click for **Add at the end**, **Put in place of the selected chord** and
  **Listen**.
- **Suggest** adds a chord that fits after the last one (**Adventure** sets how far it strays).
- **Listen** sounds chords on the channel when you click them.
- **Send to lane** writes the progression into the chord lane where the pattern plays; **From lane**
  takes the song's chords from there.

## Reading chords from clips

Select pattern or audio clips and choose **Read chords from the selected clips** on the lane's menu.
Pattern clips give the chords their notes make; audio clips give the chords heard in them, a guess to
check. The chords fill the lane in one undo step.

## Melody...

**Melody...** in the piano roll's menu opens a small card that writes a melody over the chords, for
the current pattern and the selected channel. Set the **Range**, **Rhythm**, **Density**, **Length**,
**Contour**, **Phrase**, **Chord tones**, **Leaps** and **Repeat**; every change makes a new idea at once,
shown as outlined ghost notes in the piano roll. **New idea** makes another with the same settings.
**Keep** writes the idea into the pattern in one undo step, **Discard** (or closing the card) leaves
the pattern as it was.

## Chord tones in the piano roll

The piano roll's menu has:

- **Show chord tones**: the rows of the tones of the chord sounding over them are tinted.
- **Snap to chord tones**: drawn notes land on the nearest tone of the chord over them.

## Chords in other views

- **Clips**: each scene shows the chords over the bars it covers at the right of its name. A scene's
  menu has **Type chords for this scene...**.
- **Tracker**: a chord column beside the pattern shows the song's chords at the pattern's place in the
  song; its heading names the key. Double-click to type chords there, right-click for the chord menu.
- **Smooth**: the score editor writes the chord symbols over the staff, as a lead sheet does.

## Export, saving and sharing

**File > Export > Chord track as MIDI file...** writes the chords as a MIDI file. The chords and keys
are saved with the project. Every change is one undo step and, in a collaboration session, reaches the
others; their pointers over the lane outline the chord they are on.

## See also

- [Piano roll](piano-roll.md)
- [Playlist](playlist.md)
- [Editing audio clips in an ARA plugin](ara.md)
- [Note Script](plugins/note-script.md)
- [Collaboration](collaboration.md)
