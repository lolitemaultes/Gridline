# The chord lane and the song key

The **chord lane** holds the song's chords: one strip under the ruler in Studio's playlist. Beside
it the song has a **key track**. Together they say what every part plays over: the piano roll can
show and snap to the chord tones, the melody tool writes over them, other views show them, and an
ARA plugin is told about them.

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

The key shows wherever Gridline names it (such as the piano roll), always from the key track, and
flat keys are written with flats.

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

- **Show chord tones**: the rows of the tones of the chord sounding over them are tinted, and dots on
  the keyboard mark the tones of the chord under the pointer (or the playhead), the root's a little larger.
- **Snap to chord tones**: drawn, moved and played notes land on the nearest tone of the chord over them.

The piano roll reads the chords where the pattern plays: the placement it was opened from, else the one
under the playhead, else its first. The chord stamp's **Chord of the lane** draws the song's chord at the
clicked time, its bass on the clicked key.

## Chords in other views

- **Tracker**: a chord column beside the pattern shows the song's chords at the pattern's place in the
  song; its heading names the key. Double-click to type chords there, right-click for the chord menu.

## Tools that follow

The chord lane is something tools can read; nothing changes on its own. A song without chords looks and
plays exactly as before.

**Fit to chords...** (the piano roll's Edit menu, which shows its key, and the Tracker's right-click
menu on a marked block) moves the selected notes, or all of them, onto the chords where the pattern
plays. Only pitches change, by at most 6 semitones; lengths, velocities and times stay. Three ways:

- **Keep passing notes** (the default): notes on a beat go to the nearest chord tone; notes between
  beats only need to be in the key.
- **Nearest chord tone**: every note goes to the nearest chord tone.
- **Follow the root**: the notes move with the chord's root from the first chord.

Where a pattern plays in more than one place over different chords, the card asks which place to read,
and can make a copy for that clip so the others keep the pattern. The fit is one undo step.

**Note effects** on a channel can take their notes from the lane while the song plays:

- **Arpeggiator**, **Notes from**: *Held keys* (as before); *Chord lane*: the chord's tones from your
  lowest held key up through the whole octaves your keys span; or *Chord lane in held range*: up to your
  highest held key (at least an octave). A new chord starts on the next step.
- **Chord Generator**: the last chord type, **Lane chord**, plays the lane's chord voiced from the key
  you hold, its bass at or below it.
- **Key Remap**, **Key from**: *Own key*, *Song key* or *Chord tones*.

**Plugins** with a key can take it from the song:

- **Autox**, **Key from**: *Own*, *Song key*, or *Song chords* (the chord's tones first, then the key).
  A change waits for a pause in the voice, or at most 50 ms, so held notes don't jump.
- **Plasma**, **Key from**: *Own* or *Song key*; the arpeggiator follows a key change from that exact
  moment.
- **Scribe**: **From the song's key** in the scale menu takes the song's key where each take starts.

A new Autox or Plasma in a song that has a key starts on *Song key*; projects and presets saved before
keep their own key. Plugins follow the lane in Song mode; in Pattern mode they use their own settings.
VST3 plugins that read chords are told the lane's chord while the song plays; **Send song chords** in a
plugin's options turns that off for that plugin.

**Next chord**: while a song with chords plays, the lane outlines the next chord in the last beat before
it, the piano roll's keyboard shows its tones as rings, and the Tracker frames its cell. **View > Chord
lane > Show next chord** turns these off. The **+** at the end of the lane (or **Suggest a next
chord...** in its menu) offers three chords that could come next, each with a word on what it does.

## Export, saving and sharing

**File > Export > Chord track as MIDI file...** writes the chords as a MIDI file. The chords and keys
are saved with the project. FL Studio has no chord lane: exporting to FL Studio keeps the settings that
follow it in the Gridline project only, and the export report counts them. Every change is one undo
step and, in a collaboration session, reaches the others (Fit to chords and the plugins' settings too;
View switches stay your own); their pointers over the lane outline the chord they are on.

## See also

- [Piano roll](piano-roll.md)
- [Playlist](playlist.md)
- [Editing audio clips in an ARA plugin](ara.md)
- [Note Script](plugins/note-script.md)
- [Collaboration](collaboration.md)
