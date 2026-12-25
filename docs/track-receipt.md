# Track Receipt: songs and marker areas

**Help > Track Receipt...** lists the parts of original recordings a project uses, one entry per
original song, so you can license each sample. This page explains how files are grouped into
songs and how the receipt splits the arrangement at its markers.

## One song, many files

Files named like sample store downloads (`Artist-Title-Stem--120.00bpm-Am-[Clearance Required].wav`)
are grouped by their artist and title, as before.

Other files often carry the song inside other words, for example
`VOCALS_86BPM_GMinor_VBV3_bless_ya_life.wav`. Gridline reads the song from the name by leaving out
the words that describe the file rather than the song:

| Left out | Examples |
| --- | --- |
| Tempo | `86BPM`, `98.00bpm`, `bpm 98` |
| Key | `GMinor`, `Dmaj`, `C#min`, `G minor`, `C sharp minor`; short keys such as `Bm` or `F#` only next to a tempo or the word `key` |
| Stem or section | `vocals`, `vox`, `acapella`, `drums`, `bass`, `keys`, `master`, `instrumental`, `chorus`, `hook`, ... |
| Take or version | `take 2`, `v3`, `alt` |
| Part number | `part 2`, `pt1` (the part gets its own timeline, as `Part_2` does) |
| Store note | `clearance required`, `royalty free`, `copy` |
| Pack code | up to four letters and up to three digits: `VBV3`, `SP404` |

The words that are left, in their order, are the song. Files whose songs read the same are counted
as one song: the same part taken from two stems counts once. Everything else keeps them apart, so
only identical song names with different extra words are grouped:

- `VOCALS_86BPM_GMinor_VBV3_bless_ya_life.wav` and `DRUMS_86BPM_GMinor_VBV3_bless_ya_life.wav` are
  one song, **bless ya life**.
- `VOCALS_98BPM_DMajor_VBV3_mike_ransom_world_wide_master__98.00bpm_bm__clearance_required_.wav` is
  the song **mike ransom world wide**: a different song, listed on its own.
- `Bless Ya Life 2` and `Bless Ya Life`, `Some Song Remix` and `Some Song`, `01 Morning Light` and
  `02 Morning Light` stay apart: numbers and words such as remix are part of the song.

When fewer than two words are left (and no single word of five letters or more), the file has no
song name of its own and stays on its own, named by the whole file name. A name that says
`clearance required` in any spelling is ticked for you.

Point at a group's note on the files page to see the song name of each file and the words that were
left out.

### Fixing a group by hand

On the files page:

- **Group... > Count with** counts this song with another one (for two names of one song that
  Gridline could not match).
- **Group... > Undo merges into this song** separates the songs counted with it again.
- **Group... > Keep these files apart** makes each file of the group a song of its own.
- **Song...** on a file links that one file to a song, keeps it **On its own**, or sets it back to
  **Automatic**.

Each change is one undo step, is saved in the project and reaches everyone in a collaboration
session. Fields typed in projects from before this version (category, share, fee, rights holders)
stay with their song.

## By marker area

When the arrangement has markers, the results also show **By marker area**: each area runs from a
marker to the next one (the last to the song end), and a stretch before the first marker is an area
of its own. For each area the receipt lists every original song used there with:

- **Seconds used**: the seconds of the original used inside the area, counted as if the area were a
  song of its own (loops and repeats count once, the same part from several stems counts once), and
  the tier to choose for it.
- **Sounds for**: how long the song plays in the area.
- the files of that song used in the area, each with its own seconds.

A sample used in two areas counts in each, so three songs made in one project and separated by
markers each get their own figures. Reads that sound past the song end count in the last area.
When Gridline cannot tell exactly when a sample plays (inside an installed plugin, or parts you
typed by hand), it is counted in every area it may play in and marked so.

Without markers the receipt is one section for the whole song, as before. The areas are also in the
saved spreadsheet (an **Areas** sheet) and in the results PDF.

## Licence details from the song pages

While **Calculate** runs, Gridline reads the public song page of each sample named like a Tracklib
download (`<Artist>-<Title>-<Stem>--<bpm>bpm-<Key>-[Clearance Required].wav`), in the background:
the measurement never waits for it. The page address is made from the artist and title in the file
name, written as the store writes its addresses (lower case, accents taken off, other letters and
punctuation left out, spaces as hyphens: "Stormdance Pt. 1" is `stormdance-pt-1`). When that page
does not exist a few other spellings are tried, and the first page whose artist and title match the
file is used. Files with other names are not looked up.

From the page the receipt takes the **licence** category and the song's release year, genres, key,
label and region, and shows them:

- on the song's card in the results (**Licence: C**, from the song page, with **Open song page**),
- beside the song's name on the files page,
- in the spreadsheet (the last columns of the **Licences** sheet) and in the PDF, with the page
  address.

The licence fills the song's **Category** only when you have not chosen one, and the card says it
came from the song page; the share then follows from it. A category, share or fee you typed is
never replaced. A song without a page, or with a page Gridline cannot read, gets a short note in
its card and nothing else.

How it asks: one page at a time, at least a second apart, with a short time limit and one more try
after a failure. When the site asks to wait, Gridline waits a little or stops for this time. Only
song pages are asked for, with the plain User-Agent `Gridline/<version>`: no cookies, no sign-in,
nothing about you or the project. What a page said is kept in your cache folder
(`tracklib-songs.json`) for 30 days (a song without a page for 7), so calculating again does not
ask again. Without a connection nothing is looked up and the receipt is calculated as usual.

In a shared project the details are saved with the receipt and reach everyone; only the person who
calculates reads the pages. Turn it off under **Settings > General > Track Receipt > Look up
Tracklib licence details online**. Setting `GRIDLINE_NO_NETWORK=1` in the environment also stops it.

## Renders keep their trail

When Gridline makes a new audio file from your project (render in place, consolidate, bounce,
stretch, chop, export with split mixer tracks or stems, freeze, render to audio or to a sampled
instrument, stem splitting, and the Scribe and Seltmann renders), it notes beside the file exactly
which seconds of which samples went into it, in a small `.origin` file. The project keeps the same
note too. The receipt follows it: a rendered loop counts the seconds of the original it was made
from, as the project did before the render, also after the original sample has left the project.

Only what can be heard is named. A muted channel, a track turned down to zero, a track left out by a
solo, or a route that never reaches the master is not part of the render, so it is not part of its
trail. A render of synths only gets no note at all.

Editing keeps the trail too. In Loupe, a cut, delete, paste, insert or silence, a crop, a trim, a
reverse, a stretch, a resample and a warp all carry along which seconds of which files the audio
holds. A paste brings the trail of what was copied. Level changes such as a fade, a gain or an EQ
keep it as it is. Saving, exporting (WAV or FLAC, the whole file or a selection) and dragging a
selection out each put the trail beside the new file. Undo and redo bring back each version's own
trail. The Tracker's sample editor, a clip's audio edits and silence removal do the same. A file
that Loupe saved opens again from its own trail, so a second round of edits still names the
original. When an edit can't say where its sound came from, such as a script's result, the trail
keeps only which parts of the files are in it. Audio of unknown origin pasted in or mixed in does
the same.

Recordings keep the trail of what the song played into them. When a mixer track records its own
output, or a bus that the song's samples play through, the take names the seconds of those
samples it holds, in the right place in the take. A recording from a microphone or another input
names nothing, because it plays no file. A comp made from take lanes, and the layers merged on a
pad, name the parts of their takes. A saved audio log leaves no trail. A log of the master output
isn't traced back to the song's files: it counts as a file of its own.

## Reading a song's timeline

Each original is drawn as a bar with its waveform, and the parts your song uses on it:

- **solid**: read by Gridline while it played the project through;
- **hatched**: entered by you;
- **striped, in the warning colour**: not measured, so the whole file counts.

The legend under the bars says the same in words. Point at a part to see its time and every place
that uses it; click it to go there: an audio clip is selected and shown in the Playlist, a channel
is selected in the Channel rack with the pattern it plays (the pattern the Tracker shows).

On the files page, **All**, **Licensed**, **Derived**, **Not measured** and **Missing** narrow the
list (each with how many files it holds). A file Gridline made from others shows its way back to
the original under its name, such as `Bounce 3.wav (render) ← Vox edit.wav (edit) ← VOX.wav`.

## Samples Gridline cannot measure

A sample played inside an installed plugin (a third-party sampler, or a stand-in Gridline opened
for a plugin that is not installed) can't be measured: Gridline doesn't see which parts of the file
the plugin plays. Each such use counts as the whole file until you say otherwise. The song's card
lists them under **Not measured**, one row per use, with a hint from the channel's notes: how many
notes it plays, how long they last in the song, and at most how many seconds of the file that can be
at the file's own speed. A stand-in says which plugin it stands in for.

Type in a use's **Used** field what it plays:

- **parts** of the file, such as `0:01-0:03, 0:10-0:12`: they go on the song's timeline, marked
  "entered by you", in place of the whole file;
- or only a **length**, such as `4.5`, `4.5 s` or `0:04.5`: it can't be placed on the timeline, so
  it is shown on its own **Entered length** line and added to the song's total and its tier. A
  length longer than the file counts as the whole file.

Leave the field empty to count the whole file again. An entry that is neither parts nor a length is
kept as typed, and the card warns that the whole file is still counted. With marker areas, an
entered length counts in every area where the use may play, and those areas are marked rough.
Parts typed for the whole file before this version keep counting exactly as they did.

## Used from the original, and Plays in your song

Each song shows two figures, never one number with two meanings:

- **Used from the original** is what the licence counts: the seconds of the original recording your
  song takes, each second counted once however often it plays. It is the song's figure at the top
  of its card and in the spreadsheet, PDF and CSV, as before.
- **Plays in your song** is how long the song's samples sound in your song, every play counted,
  and how much of that time two or more of its files sound at once. Uses Gridline cannot measure
  are left out of it, and it says so.

A 2 s loop played 32 times is 2.0 s used from the original and 64.0 s played in your song.

## How it is played

Under the timelines, **How it is played** lists each measured use with its pitch, speed, the share
played backwards, chops and the average length read between them, and the effects on its way to
the master (the enabled effects of its mixer track and every track it sends to, by kind: EQ,
filter, dynamics, distortion, modulation, delay, reverb, pitch, other; an installed plugin by its
name).

**Recognisable** is a rule of thumb, from 100 down, with its reasons shown:

| What | Off |
|---|---|
| pitch moved 7 semitones or more | 25 |
| pitch moved 3 semitones or more | 15 |
| played slower than 0.8 or faster than 1.25 times | 15 |
| more than half played backwards | 20 |
| reads shorter than 0.25 s on average | 20 |
| reads shorter than 1 s on average | 10 |
| each distortion, filter or pitch effect on the way | 10 (30 at most) |

70 and up is high, 40 to 69 medium, under 40 low. It never changes what the licence needs: a sample
you can no longer recognise still needs its licence.

## In a shared project

A shared project stores each file under a name made from its content. The project remembers the
name each file had when it was added, so the receipt reads and groups the files the same way on
every computer. When you collect a project into a folder or a zip, your ticks, songs and typed
ranges stay with each file by its content, so they still apply to a collaborator's copy.

## Heard in the mix

What is read is every second of the original your song plays. Some of it may not be heard: a stem
under a wall of other sound, a part turned down to almost nothing. **Measure what is heard** (on a
song's card) finds out by difference:

1. the mix is played as an export plays it (every effect, send, automation and the master);
2. it is played again, to check that it repeats itself exactly (the null check);
3. for each song, it is played with that song's samples replaced by silence of the same length.

In 10 ms steps, where the mix and the mix without the song differ by -60 dB or more, the song is
heard. Those steps map back to the seconds of the file read in them, so what is heard is always part
of what is read: a reverb tail after a read adds nothing. Heard works per song: a stem played under a
louder stem of the same song is heard with it.

A song whose samples play in parts is played only around those parts: from a second before each part
to its end, with and without the song. After each part the mix plays on for up to 4 seconds; if the
song can still be heard then (an echo or a long reverb), that part and the next are played as one
stretch, so the tail carries into the next part as it does in the whole song. Where a tail could be
hidden and come back (automation, a gate or an installed plugin on the way to the master), the parts
are always played as one stretch. Parts more than 30 seconds apart are always played separately. The
result is the same as playing the whole song, in a part of the time. A song whose samples play
throughout is played whole.

**Licence based on: what is heard** counts only those seconds; the tier and the share follow, and
the card keeps what is read beside it. The floor can be -50, -60 (default) or -70 dB. With a song
based on what is heard, Calculate runs in two steps, each with its own progress and time left.

Heard never counts less than it knows:

- samples played inside a plugin Gridline cannot look into, and sounds other than audio clips and the
  sampler, keep counting what is read;
- when a song's samples could not be silenced, its card says so and Heard counts what is read;
- when the mix does not repeat itself exactly (an effect with random movement), the floor is raised to
  6 dB over the difference, and the card says so;
- a project of patterns (no arrangement) counts what is read.

## Listening for licensed samples

A sample can reach a project under a plain name: a loop cut from a licensed stem and saved as
`loop 7.wav`, a bounce of it, a copy from a collaborator. Gridline can listen for those. It is off
until you turn on **Settings > General > Track Receipt > Listen for licensed samples** and choose your
folder of licensed samples (this computer's setting, never kept in a project).

Gridline fingerprints that folder once, in the background (**Rebuild index** does it again: files
that have not changed are kept, files gone from the folder leave the index). The fingerprints are
kept in `fingerprints/` in Gridline's settings folder. While Calculate runs, Gridline listens to the
project's audio files of no known song (no Tracklib name, no origin of their own) and compares them
with the folder: also when pitched, played faster or slower, quieter, or under other sounds. A part
must match for at least 1.5 s, and 80 % sure or more.

A file that sounds like part of a licensed sample shows on the **Files** page:

> Sounds like Artist-Song-Master--120.00bpm-Am-[Clearance Required].wav, 0:06.0-0:09.9, +2.0 semitones, 98 % sure

Nothing is counted until you choose. **Use this** counts that part of the licensed sample for the
file: it joins the song, and its card shows the seconds used. **Not this** turns it down: it is not
offered again (another licensed file still can be). A match used can be taken back with **Not this**.
The project keeps the licensed file's name and SHA-256, never where it is. Everything stays on this
computer: nothing is sent anywhere.

## Versions: what changed since

On the results page, **Versions... > Keep this version** keeps the receipt's figures in the project:
each song's seconds used, plays, tier, share, category, fee and the parts of its original, and each
file by name and SHA-256 (never where it is on your computer). A project keeps the last 20 versions
(256 KB in all); when you keep one more, the oldest goes and Gridline says so. Keeping a version is
one undo step.

**Compare with** a kept version, or with a Track Receipt saved as JSON (from this project, another
copy of it, or a collaborator), to see what changed since:

- songs added, or no longer used;
- seconds used, and a tier crossed, in words: "now over 15 s: tier 60", "now 2 s or less: tier 2",
  "now over 60 s: not licensable";
- share, category, fee and what the licence is based on;
- the parts of an original newly used or no longer used (per file when a song has several);
- files added or removed, renamed (the same content under a new name) or counted as another song.

In a shared project, two people keeping a version at the same time both keep theirs; each shows
once, in date order.

## Save as

**Save as...** writes, beside the project (or where you choose, while it is unsaved):

| Choice | File | |
|---|---|---|
| Spreadsheet for your licence | `<project>_trackreceipt.xml` | the sheets Tracklib asks for |
| Results as a PDF | `<project>_trackreceipt.pdf` | the same as **View results**, without opening it |
| Table (CSV) | `<project>_trackreceipt.csv` | see below |
| Track Receipt version (JSON) | `<project>_trackreceipt.json` | a version, to compare with later |

The JSON (`"receiptSnapshot": 1`) is the same for the same figures on every computer: times are in
whole milliseconds and keys in a fixed order.

### Include how each sample is used

At the foot of the **Save as...** menu (off by default; `gridline track-receipt --detail` on the
command line). Off, the spreadsheet, the PDF and the CSV hold the licence figures only, byte for byte
as before. Ticked, they also say for each song:

| Column (spreadsheet and CSV) | |
|---|---|
| Plays in song (s) | how long it sounds in the song, every play counted (empty: not measured) |
| Heard (s) | what is heard in the mix, after **Measure what is heard** |
| Licence based on | what is read, or what is heard |
| Source | how its uses are known: Measured, Not measured, Entered |
| Pitch, Speed | as played ("-2.0 to +3.0 st", "x0.90 to x1.10"; empty: its own) |
| Reversed %, Chops, Effects | how it is played |
| Recognisable | 0 to 100, a rule of thumb (it does not change what the licence needs) |

The columns come after the old ones (from column 20 in the spreadsheet's Licences sheet, after
**Measured** in the CSV), so nothing that reads the old columns moves, and the Splits formulas still
find the shares. A **Not measured** sheet (a section at the end of the CSV, a table in the PDF) lists
each use inside a plugin Gridline cannot measure, with the notes its channel plays, at most how much
of the file that is, the stand-in it opened as, and what is entered for it. With a comparison open
(**Versions... > Compare with**), a **Changes** sheet (a page in the PDF) shows what changed since
that version, before and after. The PDF says the same in words on each song's card.

## CSV

`gridline track-receipt <project> [--detail]` writes the spreadsheet, the PDF and a CSV
(`<project>_trackreceipt.csv`, UTF-8, opens in Excel and LibreOffice): a title row, the format, one
row per song and part of its original with the seconds used and the tier, then one row per use of
each file, as the spreadsheet's Usage sheet. New columns are only ever added at the end, and the
format number says which ones there are.

## Assistants

An assistant connected to Gridline (see [the assistant guide](mcp.md)) can use Track Receipt too, and
none of it changes the project: `track_receipt` measures as **Calculate** does (and what is heard, with
`heard`) and returns the receipt as a version, with the ids of the versions kept in the project;
`track_receipt_compare` says what changed between two versions; `track_receipt_export` writes the
spreadsheet, the PDF, the CSV or the JSON into the export folder (`detail` as **Include how each sample
is used**, `compare_with` a kept version for the Changes sheet). The category, fee and shares you type
stay in the song's `trackReceipt` field.
