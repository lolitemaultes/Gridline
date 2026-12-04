# Autox (`gl.autox`)

Autox tunes a voice as it sings. It follows the pitch of the voice, picks the note it should be on
(from the key and scale, the notes you switch on, or the MIDI notes you hold) and pulls the voice
onto it: fast for a hard, stepped sound, slowly for a polish nobody hears. It can also sing
harmonies with the voice. It works on one voice or one melodic instrument at a time (not on chords
or a whole mix). It is in the plugin picker under Pitch (search for "tune", "pitch" or "autox").

## The editor

The stage takes the left of the editor and the inspector the right. At the top right, beside the
name:

- **On**: off lets the voice through untouched, at the same delay (so it stays in time) and without
  a click.
- **Tuned voice** or **Correction**: what you hear. Correction plays only what Autox changes (the
  tuned voice minus the original), which makes it easy to hear where it works hard.
- **Graph** and **Needle**: two buttons that switch the stage between the Graph view and the Needle
  view (see [The Needle view](#the-needle-view)).

### The stage

- **Key** and **Scale** set the notes the voice is tuned to. The default scale is **Chromatic**:
  every note, so the voice goes to whichever note it is nearest. Pick a key and a scale and notes
  outside it are avoided. The scales: major, minor, harmonic minor, melodic minor, Dorian,
  Mixolydian, the two pentatonics, blues, Lydian, Phrygian, Locrian, whole tone, diminished,
  Hungarian minor, double harmonic and In (a Japanese five-note scale).
- **Heard**: the key of what was sung over the last two minutes, with how much of the singing fits
  it. **Apply** sets Key and Scale to it in one step. Click the field to start listening again (for
  a new song).
- The **note and cents bar** show the note the voice was tuned to and how far off it was sung, from
  -50 to +50 cents, with its ends named flat and sharp. While nothing is sung it says "no voice".
- The **keys** beside the pitch history are a piano that follows the voice up and down: white keys
  the full width, the shorter black keys over them, and the C keys named. Each note's state sits in a
  gutter beside its key. A dot marks a note the voice is tuned to. Click a key to change it: **tuned** (a dot), **off** (dimmed: the voice goes to
  the nearest note that is on), **passed through** (framed: Autox leaves the voice alone there).
  Every note counts in every octave. A key that matches the scale again goes back to following it.
- The **pitch history** shows the pitch that was sung (thin line) and the pitch that came out (bold
  line) over the last **2.5 s**, **5 s** or **10 s**. Click it to freeze it and look; click again to
  follow the voice.
- **Hold note** keeps the note the voice is tuned to, whatever it sings next.

### The Needle view

The Needle view shows the pitch as a tuner does. A dial shows how far each note is from the one it is
tuned to, from flat to sharp, with the in-tune zone shaded, the note in large type and a reading such
as "sung +23 ct, tuned to A3" ("no voice" while nobody sings). Under it, a piano of three octaves
around the voice range sets each note to tuned, off or passed through, just like the keys in the
Graph view, with the same undo; the note being sung is lit.

Only the pitch area changes, with a short fade: Key, Scale, Hold note and the cards on the right
stay where they are. Each Autox remembers its view in the project, and projects saved before open in
the Graph view.

### The inspector

Each card has its main controls as knobs; the three dots at its title open the rest.

**Correction**

- **Speed** is how fast the voice is pulled onto the note. At 1 ms the pitch jumps from note to
  note (the hard, stepped sound); around 20 to 50 ms the correction is quick but the glides between
  notes stay; at 100 ms and more only long notes get pulled in.
- **Humanize** slows the correction on notes held longer than a moment, so a long note keeps a
  little life while quick notes still land.
- **Flex** (0 to 100 cents): pitch this close to the note is left alone.
- More: **Dead zone** or **Smooth** (dead zone corrects only the part beyond Flex; smooth corrects a
  little inside Flex and more the further the voice is off), **Tracking** (higher counts breathy and
  rough singing as notes), **Reference A4** (415 to 466 Hz), **MIDI targets** (the notes held on a
  MIDI input are the notes to tune to; nothing held lets the voice through), **Keep octave**,
  **MIDI port**, and **Detune per note**: drag a note's cell up or down to tune that note sharp or
  flat by up to 50 cents, for blue notes or other tunings.

**Vibrato**

- **Natural**: the singer's own vibrato, flattened (left), kept (centre) or deepened (right).
- **Added** and **Rate**: a vibrato of Autox's own on tuned notes.
- More: **Shape** (sine, triangle, soft square), **Delay** (how long into a note it starts),
  **Onset** (how long it takes to reach its depth), **Variation** (rate and depth drift a little, as
  a singer's do), **Level** (it moves the loudness too) and **Formant** (Live HQ and Studio: it
  moves the formants too).

**Voice**

- **Throat** (Live HQ and Studio) moves the formants: down for a larger, darker throat, up for a smaller one,
  without changing the pitch. Live does not use it; its hint says so.
- **Transpose** shifts the tuned voice by semitones (an octave below at half mix doubles a voice).
- **Mix** blends the tuned voice with the original.
- More: **Fine** (cents), **Output** and **Keep formants** (Live HQ and Studio, on by default).

**Engine card**

- **Voice** is the range of the voice: Soprano, Alto / tenor (the default), Low male, Bass or
  Instrument. Autox looks for the pitch only in that range, which makes it surer of the note and
  sets the latency. Pick the lowest range that still covers the lowest note sung. Autox decides
  the octave of each note from the voice's harmonics, so a strong second harmonic (a closed vowel
  such as "oo" on a low note), a rough or creaky voice, or a falsetto note a little above the range
  is read at the note sung, not an octave away.
- **Live**, **Live HQ** or **Studio**:
  - **Live** has a few milliseconds of delay (about 1.3 ms for Soprano to 3.7 ms for Bass at
    48 kHz), little enough to sing through with headphones. It stays on while you record with
    low-latency monitoring. It moves the voice the way a tape running faster or slower would, so a
    big Transpose moves the voice's character with it. Breaths and s, sh and t sounds pass through
    as sung, so they keep their level and do not click.
  - **Live HQ** works like Studio on a short, fixed delay (about 9 ms for Alto / tenor, 5.5 ms for
    Soprano, up to 12 ms for the low ranges), so the voice keeps its character while you sing
    through it: Throat, Transpose, Keep formants and the harmonies work. It also stays on while you
    record with low-latency monitoring. On notes well below the middle of the range it is a little
    rougher than Studio.
  - **Studio** cuts the voice into single cycles and places them closer together or further apart,
    which moves the pitch and keeps the character, also an octave down. It adds a fixed latency
    (about 17 ms for Soprano to 60 ms for Bass at 48 kHz) that Gridline compensates. Low-latency
    monitoring leaves it out while recording.
  - The latency in use is shown under the switch. Autox never changes the engine by itself.
- **Harmony** (Live HQ and Studio) adds up to two voices:
  - **Scale**: each voice a third, fourth, fifth, sixth or octave above or below, in steps of the
    scale (in Chromatic, major intervals).
  - **MIDI**: up to two held MIDI notes, each a voice.
  - **Double**: a second take of the same line, slightly late and drifting, for width (two with
    Voice 2 set).
  - **Level**, **Spread** (pans the voices apart) and **Humanize** (small timing and pitch
    differences).

## Presets

Clean polish, Hard step, Pop tight, Gentle live, Machine voice, Third above, Wide double, Octave
below, Throaty low and Instrument lead. Projects and presets saved with earlier versions load and
sound as before.

## Tips

- Put Autox first on a vocal track, before compression and reverb: it needs a dry, single voice.
- For a recorded vocal use Studio; for singing through it use Live, or Live HQ when you shift the
  voice or add harmonies.
- If notes jump to a neighbour, check the key and scale first (or apply the heard key); then turn
  **Tracking** down a little or set **Voice** to the right range.
