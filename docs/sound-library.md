# Your sound library

## Libraries already on this computer

The first time Gridline starts after this update, it checks whether a few well-known library
folders exist: the system's loop folders and your own loop folder on macOS, the shared sample
folders on Windows, and the system sample and drum kit folders on Linux. It only checks that these
folders are there; it does not list or read anything in them. If it finds any, it asks once
whether to add them to the browser. Say **Add** and they appear among the browser's folders; say
**Cancel** and Gridline does not ask again. You can add or remove browser folders at any time.

Gridline never looks into your personal folders (documents, music, downloads, desktop) unless you
add them to the browser yourself.

## What the browser indexes

The browser's search and tags come from an index of Gridline's own folders (your presets,
recordings, renders, sliced and edited audio) and the folders you add (browser folders and folder
tabs). Content that another program installed is shown in the browser's tree when you open it, but
it is indexed only once you add its folder yourself.

Indexing is gentle: it runs in the background at the lowest priority, at most about a dozen audio
files a second and a quarter of one processor core, and it waits while the song plays or records and
while you hold a mouse button (dragging, turning a knob). If Gridline quits in the middle, the next
start goes on from where it stopped.

## Tempo, key and sound kind from the audio

While the browser indexes your folders, it analyses every audio file whose name and loop
metadata say nothing about it, in the background (never while you work in the interface):

- **Tempo**: the beat of a loop, settled by its length when it lasts a whole number of bars.
  One-shots have none.
- **Key**: the key and scale of tonal material (chords, melodies, bass lines). Drums have none.
- **Sound kind**: kick, snare, hat, cymbal, perc, bass, vocal, drums (a beat), tonal or fx.

What the file name or the file's own loop data says always wins over what is heard. The results
are cached with the index, so a file is analysed once, and again only when it changes.

## What else the library hears

Beside tempo, key and kind, the index measures each audio file once more, in the same gentle
background pass:

- **Type**: a finer kind with a confidence: clap, tom, 808, pad, lead and riser join the kinds
  above. When the audio is unsure and the name or folder says what it is ("Claps", "808"), the
  name decides.
- **One-shot, loop or long file.**
- **Root note** of a pitched one-shot (an 808, a stab, a vocal chop).
- **Tone**: how dark or bright it sounds.
- **Loudness** (LUFS, as the mixer's loudness meter measures it) and peak.
- **Likeness**: a short fingerprint of its sound, so the browser can find files that sound alike.

The background pass rests while the song plays, while you drag something, while the sound engine is
busy, and for as long as a laptop runs on its battery. New files are listed and found by their
names all the same. **Settings > Files > Sample library** shows how far it is and has:

- **Analyse the sample folders**: off, sounds are only listed.
- **Rebuild library...**: lists and analyses everything again. Tags and stars stay.

**Analyse this folder** in the right-click menu of a folder you added (or one inside it) leaves
that folder and all below it out.

Files indexed by an older version keep everything they had and get these in the background.
Nothing is written into your sample folders: what the index learns stays in Gridline's own data
folder.

**Fits this song** compares a file with the song at the playhead: its notes against the song's
key (moved by up to six semitones when that makes it fit, the closer the better), against the chord
there, and a loop's tempo against the song's (within 4 % is free, and so are half and double time). The list follows
the playhead. Where the song has no key and no chords, only tempos are compared, and the filter says so.
Drums and other sounds without a key pass the key test.

**More like this** in a sound's right-click menu turns the list into the sounds of your library that are most like
it, the closest first. The filter row then shows which sound the list is about
(a click plays it again, the x or Esc goes back) and two more filters: **Any type** adds sounds of every type (off: only those of its own type), **Same
pack** keeps to the folder above the sound's own. The other filters and the search field still narrow the list.

## Filtering

The sound kinds show up as tags (in the tag chips of the browser's filter rows, and for `tag:`). In
Studio they appear on the browser's **Sounds** tab and while you search, and a lit chip clears its
filter again. The
search field takes these filters beside the ones in [loop-files.md](loop-files.md):

| Filter | Finds |
| --- | --- |
| `sound:kick` | files that sound like a kick (`sound:snare,hat` finds either) |
| `scale:minor` | files in any minor key (`scale:major` for major) |
| `beats:8` | files 8 beats long at their tempo (`beats:4-16` for a range) |
| `bpm:120-130` | tempo, heard or named |
| `key:Am` | key |
| `tone:dark` | dark sounds (`tone:warm` or `tone:mid`, `tone:bright`; `tone:dark..mid` spans both, `tone:0.2..0.5` is finer) |
| `shot:loop` | loops (`shot:oneshot`, `shot:long`; `shot:oneshot,loop` finds either) |
| `root:c2..c3` | pitched one-shots whose note lies in that range (C4 is middle C; `root:a` finds any A) |
| `loud:-14..-8` | loudness in LUFS (`loud:>-10` for loud files, `loud:<-20` for quiet ones) |
| `fits:song` | files that fit the song where the playhead is (key, chord and tempo; `fits:>0.8` is stricter), best first |
| `like:"<file>"` | files that sound like that one (its name or its path), nearest first |
