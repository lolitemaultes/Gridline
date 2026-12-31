# Note Script (`gl.notescript`)

Note Script is a note effect: it sits before a channel's instrument and rewrites the notes that pass
through it with a few lines of code. A script can move a note, change how hard it plays, drop it,
delay it, give it a length, add more notes (echoes, chords, ratchets), answer note releases and play on
the song grid by itself. Add it with **Add note effect** in the channel's **Note effects** section,
or from the Browser's **Note effects**.

A new Note Script passes every note through unchanged:

    pitch = pitch
    velocity = vel
    play = 1

## A first script

    # Echo
    knob a "Echoes" 0..4 = 2
    knob b "Decay" 0..1 = 0.6

    on note
      repeat round(a) as i
        add(pitch, vel * b ^ (i + 1), delay = (i + 1) * 1/8, length = 1/16)

Lines starting with `#` are comments; the first comment line is the script's title. Indentation (two
spaces, or a tab) puts lines inside a block, an `if` or a `repeat`.

## Blocks

- `on note` runs for every note that comes in. It is the default: lines outside any block belong to it.
- `on release` runs for every note-off (`length` then says how long the key was held).
- `on start` runs when the transport starts.
- `every 1/16` runs on the song grid while the song plays, at any length from 1/64 of a beat to 64
  beats. `every 1/16 free` also runs while the transport is stopped.

## Statements

- `name = formula` sets a value. The values a script can set:

  | Name | What it does |
  |---|---|
  | `pitch` | the note's pitch (a MIDI number) |
  | `velocity` or `vel` | how hard it plays, 0 to 1 |
  | `play` | 0 drops the note, 1 plays it |
  | `length` | in beats: the note ends on its own |
  | `delay` | beats to wait before the note starts (up to 4 bars) |
  | `pan` | -1 left to 1 right |
  | `release` | release velocity, 0 to 1 |
  | `modx`, `mody` | the note's modulation X and Y, 0 to 1 |
  | `fine` | fine pitch in semitones |
  | `color` | the note's colour group, 0 to 15 |
  | `target` | 0 this channel, 1 to 8 the routing targets |
  | `chance` | 0 to 1: how likely the note plays |

- `if cond` runs the indented lines under it when `cond` is not 0; `else` at the same indent runs
  the lines under it otherwise.
- `repeat 4 as i` runs the indented lines 4 times (up to 16), with `i` counting 0, 1, 2, 3.
- `add(pitch, vel, delay = 1/8, length = 1/16)` adds a note. Pitch and velocity come first; `delay`,
  `length`, `pan` and `target` are optional and named. Up to 16 notes can be added per event.
- `stop` ends the event.

## Names

- `let x = 0` names a value for this event only.
- `var x = 0` names a value that is kept between notes (it starts at its value once).
- `note.x = ...` keeps a value with each sounding note, so its `on release` can read it back (up to
  8 such names).

What a script can read: `beat` (the song position in beats), `bar` (0 is the first), `beatpos` (0 to 1
within the beat), `step16` (the sixteenth within the bar, 0 to 15), `tempo`, `playing` (1 while the
transport plays), `t` (seconds), `n` (notes seen since the start), `interval` (this pitch minus the
last one), `since` (beats since the last note), `id`, `last.pitch`, `last.vel` and `last.beat`, and
the knobs `a` to `h`.

Formulas use `+ - * / % ^`, comparisons (`< <= > >= == !=`), `&&`, `||`, `!` and `c ? x : y`,
and the usual maths functions (`min`, `max`, `round`, `floor`, `abs`, `clamp`, `sin`, `lerp` and more).

## Notes and lengths

- Note names are pitches: `C4` is 60, and `F#3`, `Bb2` work too.
- Fractions are note lengths in beats: `1/16` is a quarter of a beat, `1/8.` is a dotted eighth,
  `1/8t` an eighth triplet, and `2 bars` is two bars.

## Scales and chords

A `scale` line at the left edge sets the scale the scale functions use, for example `scale A minor`
or `scale D dorian` (major, minor, dorian, blues, minor pentatonic and the other scale names).

| Function | Gives |
|---|---|
| `snap(p)` | the nearest note of the scale |
| `snapup(p)`, `snapdown(p)` | the scale note at or above, at or below `p` |
| `inscale(p)` | 1 when `p` is in the scale |
| `degree(p)` | the scale degree of `p` (0 is the root) |
| `fromdegree(d, oct)` | the note of degree `d` in octave `oct` (4 when left out) |
| `transpose(p, steps)` | `p` moved by scale steps |
| `diatonic(p, i, k)` | the `i`-th note of a `k`-note chord on `p`, in the scale |
| `chord(name, i)`, `chordsize(name)` | the `i`-th interval of a chord and how many notes it has (`major`, `minor`, `dom7`, `maj7`, `min7`, `sus2`, `sus4`, `dim`, `aug`, `maj6`, `min6`, `add9`, `min9`, `maj9`, `power`, `octaves`, `fifths`, `fourths`) |
| `pc(p)`, `oct(p)` | the pitch class (C is 0) and the octave (C4 is 4) |
| `nearest(p, a, b, ...)` | the value closest to `p` |

## Rhythm, randomness and held keys

| Function | Gives |
|---|---|
| `every(div)` | 1 when the note is on the grid of `div` beats |
| `phase(div)` | 0 to 1 within a cycle of `div` beats |
| `swing(amount)` | a delay that swings the off-beat eighths |
| `euclid(k, n, step)` | 1 when `step` is one of `k` hits spread over `n` steps |
| `count(k)` | 0, 1, ... k-1, then again (each call keeps its own count) |
| `toggle()` | 0, 1, 0, 1 ... |
| `hold(x)` | `x`, kept until the next note |
| `rand()` | 0 to 1 at random (`rand(seed)` gives a fixed value per seed) |
| `randint(lo, hi)` | a whole number from `lo` to `hi` |
| `gauss(mean, sd)` | a bell-curve random value |
| `choose(x, y, ...)` | one of the values at random |
| `chance(p)` | 1 with probability `p` |
| `walk(step)` | a random walk |
| `shuffle(i, n)` | the `i`-th of 0 to n-1 in a shuffled order |
| `held()`, `heldnote(i)` | how many keys are down, and the `i`-th one (lowest first) |
| `lowest()`, `highest()` | the lowest and highest key down |

Random choices start over with the processor: playback or a render that starts from the same place
makes the same choices, so a render matches what you heard. A `seed 7` line gives the script a
randomness of its own that repeats the same way every time.

## Knobs

The processor has eight knobs, `a` to `h`, shown in the editor's **Knobs** card. A knob line at the
left edge names a knob and gives it a range and a default:

    knob a "Echoes" 0..4 = 2

Without a range a knob goes from 0 to 1. The script reads the knob's value in its own range. Knobs can
be automated like any other.

## The editor

The **Script** card is a code editor:

- Line numbers, syntax colours, and the caret's line and column at the bottom.
- Every error is marked on its line with a message and a hint (often "did you mean ...?"); the status
  line counts the errors and names the first.
- Completion and signatures for every name and function as you type.
- **Tab** completes the word, or expands a template for it: `on`, `release`, `every`, `repeat`,
  `if`, `add`, `knob` and `scale` each give a ready block or line. **Ctrl+/** comments lines out.
- **Examples** inserts one of ten example scripts: Humanize, Strum, Echo, Scale lock, Chance drums,
  Ratchet, Euclid gate, Chord from key, Random walk and Accent by beat. It replaces the text; Undo
  brings yours back.
- **Apply live**: a valid script starts running 300 ms after you stop typing. **Ctrl+Enter** applies at
  once. While the text has an error the last valid script keeps playing. Right-click **Apply live**
  for **Apply now** and **Go back to the running script**.

The **Preview** card shows notes going in and coming out: **Played notes** shows the notes just played
through the script, **Test phrase** runs a four-note phrase through it with no sound.

The editor also opens in its own window: use the window button at the top of Note Script's editor in the **Note effects**
list (**Open in its own window**).

## Limits

Everything runs on the audio thread within fixed limits, so a script can never hold up the sound:

- up to 16 added notes per event and 16 passes of a `repeat`;
- up to 128 notes sounding at once and 512 waiting (delayed notes and note ends);
- up to 64 `var` names, 8 `note.` names and 96 names in all;
- a fixed number of steps per note.

When a limit is reached the editor says so: **Too many notes at once: some were left out**, or **A note
took too many steps: it was stopped there**.

## Older scripts

Scripts written for the first Note Script (lines for `pitch`, `velocity` and `play` only) keep playing
exactly as they did. The example scripts carry the comment line `# needs Note Script 2`, so an older
Gridline that cannot run them shows that line with its error.

## See also

- [Channel rack](../channel-rack.md)
- [Plugin windows](../plugin-window.md)
- [The chord lane and the song key](../chord-lane.md)
