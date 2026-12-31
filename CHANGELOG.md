# Changelog

All notable changes to Gridline. Versions follow `project(VERSION)` and `GRIDLINE_VERSION_PRE` in
`CMakeLists.txt`; the release workflow publishes `docs/releases/<version>.md` as the release notes, or this file's section of the tagged version when there is none.

## 0.8.0

### Added

- **The Score: your notes as written music.** View > Score shows the selected channel's notes on staves, with clef, key and time signature, beams, rests, ties, dots and triplets. They are the piano roll's own notes: write, drag, box-select, erase, sharpen or flatten them in either window, with one selection and one undo. Played timing is written at the nearest value without changing how it sounds. Drums get a staff of their own, step record writes what you play, and the arrows and Enter write without the mouse. Page view shows the music in rows, All channels shows every channel of the pattern under each other, and Written for writes a clarinet's, a horn's or a guitar's part as its player reads it. In the Tracker it is a page after Roll. See [docs/score.md](docs/score.md).
- **A note you make flat is written flat.** In the Score, a D made flat came out as C sharp. A note you give a sharp, flat or natural now stays written that way, through copying, octave moves and saving, and without changing the sound. Gridline 0.7.9 and older drop it when they save the song.
- **Words under the notes.** Choose Words in the Score's menu and type a song's words, one for each note: a space goes to the next note, a hyphen to the next syllable or holds a word over a note. A whole line can be pasted. Bars grow so that words never touch, and the sound stays as it is.
- **Sheet music.** File > Export > Sheet music writes the song, or one player's part, on A4 or Letter pages as a PDF file: title, composer, tempo, chords, words and bar numbers as you choose. A part can be written for a clarinet, a horn or a saxophone, and the window shows each page as it will be printed. Or save it as MusicXML to go on in a notation program.
- **The Score's buttons stay inside a narrow window.** Below a width of about 410 the last ones were cut off. Now the zoom, the page view and the note values give way one after the other; the menus have them.
- **The Score names a note as it is written.** The line under the page and the hint said A#4 for a note the page writes as B♭; now both say B♭4. In a part for a transposing instrument they say what is written and what you hear: D4 (sounds C4). Keys, notes and chords are shown with real sharp and flat signs.
- **A new Speech window with a clearer voice.** The voices stand in a list at the left with **New** or **Classic** over it: New says words more clearly, reads numbers as words and has knobs for **Age** and **Roughness**, and **Ring in tune** keeps a robot in tune with the pitch it sings. New channels start with New and Narrator; Classic is one click away, and speech channels in your songs keep their sound. The text wraps in a larger field, the last preview shows each word under its place, and the window fits small screens and 200 %. See [docs/speech.md](docs/speech.md).
- **The sample library in Settings.** **Settings > Files > Sample library** shows how many of your sounds Gridline has analysed and what it waits for, switches the analysis off, and rebuilds the library (your tags and stars stay). **Analyse this folder** in a folder's right-click menu leaves single folders out.
- **More like this in the browser.** Right-click a sound and choose **More like this**: the list shows the sounds of your library that are most like it, the closest first. **Any type** and **Same pack** widen or narrow it, the other filters and the search field still work, and the x or Esc brings the browser back.
- **MIDI controllers for a channel's instrument.** Many sample libraries take their dynamics from modulation (CC 1) and expression (CC 11). In the piano roll's lane menu, **MIDI controllers** opens a lane for one of them, or for another controller by its number, and what you draw goes straight to the channel's instrument. MIDI import can bring CC 1 and CC 11 in this way (an option in its window, off at first), and MIDI export writes these lanes. Thanks to PopcornPanda (GitHub #109, #110).
- **Search in the Playlist's side bar.** A search field stands over the patterns, audio clips and automation. Type part of a name (in any order, capital letters and accents make no difference; audio clips are also found by their file's name). Enter takes the first match, Esc shows everything again, and when the list has no match, a button leads to the one that has.
- **New folder in the Open and Save windows.** The button beside the filter makes a folder where you are and opens it.
- **A note can carry a word.** The word or syllable stays with its note when you copy, cut, join, split, undo or share it. A song with words is saved in the new format that Gridline 0.7.9 and older do not open.
- **New folder in the Browser.** A button beside **Add folder...** makes a folder in the folder tab shown or the folder you clicked last, opens it and lets you type its name; its tooltip says where. An empty folder says so and has the same button.
- **Jump around in a previewed loop, in time.** While the song plays and Sync is on, a click in the preview's waveform no longer cuts in at once: the loop plays on and jumps to the clicked beat exactly on the next line of **Start on next** (1/8, 1/4, 1/2 or 1 bar), and stays in time after it. With Sync off, or the song stopped, it jumps straight away to exactly where you clicked. Jumping and changing to another sound no longer click.
- **Stop no longer clicks.** The Stop key, and stopping or pausing the song, let a preview fade out within 5 ms instead of cutting it off.
- **A new preview panel.** It has its own play and stop button, shows a sound's whole name and a finer waveform with the beats, and has a volume of its own that counts for every preview. Sync, Start on next, Pitch and Speed are together under Options. The row of the sound that plays has a stop mark in the list, and Right plays and stops the selected sound. A sound of the song can be heard as the song plays it or as the original file, and the panel shows where the song uses it. The window that opens sounds has the same panel, wider. See [docs/browser-keys.md](docs/browser-keys.md#previews-in-time-with-the-song).
- **Previewed loops keep time.** With Sync on, a loop repeats after the number of beats its file states, or, if it states none, after the nearest whole number of beats, so a file a little too long or too short no longer drifts away from the song. Where that cuts the file short, the cut is crossfaded; where the file is shorter, it fades out and the rest of the beat is silent. A click in the waveform of a sound that is not playing starts it on the next line of **Start on next** instead of at once. Clips in the song and previews without Sync play as before.
- **More for recording.** Markers can be numbered **locations** you jump back to, and a range location brings its punch range back. A mixer group can **arm together**. **Record setups** keep which tracks are armed and their inputs under a name. A take group can hold several **comp versions** to switch between, each switch one undo step. See [docs/recording.md](docs/recording.md).
- **Channel plugins in the Device chain.** With **Settings > Interface > Show channel plugins in the Device chain** on (it is off at first), clicking a channel in the Channel rack, or adding an instrument, shows its plugin in Studio's Device chain instead of in a window. The chain comes to the front and the open channel window closes; a plugin that cannot open inside Gridline still gets its window, and so does every channel while the chain is closed, hidden or in Braid. Thanks to 990x.
- **Built-in plugins scroll in a low Device chain.** When Studio's Device chain is too low for a built-in plugin even at its smallest size, the plugin's card now scrolls up and down (the slim bar at its right edge, or the mouse wheel over free space) instead of cutting off its lower controls. Thanks to 990x.
- **Envelope and Misc in the Device chain.** The instrument's card in Studio's Device chain has the same **Plugin**, **Envelope** and **Misc** switch as the channel window (Envelope for the instruments that have it), so tuning, timing, voices, cut groups, macros and note processors no longer need the window. A page shows at its normal size and scrolls; the card widens for it and goes back when you return to **Plugin**. On a narrow card the switch becomes one button with a menu. Thanks to 990x.
- **Screen reader support (Linux).** Gridline tells a screen reader such as Orca what its controls are: their names, values, whether they are on or chosen, and which window they belong to. A screen reader can press buttons, set and step values and move the focus. Studio's channel rack reads each step with its channel and number, the mixer names each strip's meter by its track, and the controls on the page each built-in instrument and effect editor opens with have names; some on its other pages may not yet. Points drawn inside graphs cannot be reached this way yet. The downloads for Windows, macOS and the BSDs do not have the screen reader part yet.
- **Export asks before it writes over a file.** When a file of that name is in the folder already, one question comes before the export starts: **Keep both** gives the new files a number ("Song 2.wav"), **Replace** writes over the old ones, **Cancel** goes back to the Export window. Assistants (MCP `render_audio`) are refused unless they say `replace`; the command line replaces as before.
- **Every dialog by keyboard.** Tab reaches each control of a dialog (Open project, Save as, Export audio, Settings, the unsaved-changes question and the rest) and shows a ring on it; the focus stays inside a dialog that must be answered first and goes back to where it was when the dialog closes. A question that could lose something starts on the button that keeps it: "Save changes?" on Save, others on Cancel. Esc in an open list closes the list, not the dialog. The line at the bottom of the window says which keys work on the control, and stays readable while a dialog is open.
- **The browser knows your samples better.** Beside tempo, key and kind, the index now hears each audio file's finer type (clap, tom, 808, pad, lead and riser join kick, snare, hat and the rest, with a "?" when it is unsure; a clear name like "Claps" decides then), whether it is a one-shot, a loop or a long file, the note of a pitched one-shot, how dark or bright it sounds, its loudness, and a fingerprint of its sound. The search box takes `tone:dark` (warm, bright, or `dark..mid`), `shot:loop`, `root:c2..c3`, `loud:-14..-8`, `like:"<file>"` (files that sound like that one, nearest first) and `fits:song`: files that fit the song at the playhead, by key (moved up to six semitones when that makes it fit), chord and tempo (half and double time count), best first. Files indexed before are analysed for this in the background, gently, as before; nothing is written into your sample folders. Assistants get the same through MCP `browse` (with the new filters and fields), `similar_samples` and `library_status`. See [docs/sound-library.md](docs/sound-library.md).
- **Capture what I just played.** Gridline keeps what you play on a MIDI keyboard (or its own keys) for 10 minutes even when nothing records, and turns it into notes in one undo step: where you heard it while a pattern or the song played (in Song mode a take per channel, side by side), or from bar 1 at the tempo you played when the transport stood still (an empty project takes that tempo; otherwise **Use N BPM for the song** offers it). In Studio it is the Capture button after the transport (**Ctrl+Alt+R**; its dot says you played something new); right-click it for the options: the last phrase, the last 4, 8 or 16 bars or everything kept, one input of several, the loop passes (last, merged or a take each), quantised starts, the punch range, the beat bar 1 starts on, and the notes of a recording you undid. It also keeps the sustain pedal, MPE and MIDI 2.0 per-note expression and the moves of linked controls. It is in Recording options, the Record window, the command palette and controller actions too; the Tracker has no key for it (give it one in Settings > Keys, or pin it to the header). What you play stays on this computer: never saved in the project, never sent to collaborators; **Forget what I played** empties it, and **Listen to what I play** switches it off. It replaces Recover what I just played, and the score logger's switch is now Listen to what I play. Assistants can capture and read counts (MCP `capture_played`, `capture_state`, `capture_use_tempo`, `capture_forget`), and only you switch listening on. See [docs/recording.md](docs/recording.md#capture-what-i-just-played).
- **MIDI 2.0 per-note expression records.** Recording from a MIDI 2.0 keyboard now keeps each note's own pitch bend, pressure and timbre in the note's lanes (they used to play but not record).
- **Hide or narrow the mixer's inspector.** The inspector button at the right end of the mixer's toolbar (also **View > Inspector** in the mixer's menu, and **Ctrl+I** / **Cmd+I** in the mixer) hides the inspector so the strips take the whole width; it stays as you left it. With **Compact** strips the inspector starts at 200 px and can be dragged down to 200 px, and each strip size keeps its own dragged width. (GitHub #93)
- **Fold the inspector's sections.** Effects, Sends, Strip and Equalizer fold from their headers. The equalizer starts folded while the track's EQ is flat and the inspector is too low to show it whole, and then stays as you leave it; folded, it shows **Flat** or its biggest band (**+3.0 dB at 2.4k**). (GitHub #93)
- **Channel rack size and name width.** **Rack size** in the rack's menu makes the rows Normal (as before), Large or Extra large: the knobs, buttons, names and steps grow with them, and a floating rack grows once to fit (the Tracker's Steps page follows the size too). Drag the name buttons' right edge to set the name column's width (64 to 320 px); a double-click goes back to automatic. (GitHub #93)

- **More parts for the control bar.** Right-click an empty bit of the control bar, in any layout, and the list has **Add to the bar**: **Space** (16 px of room, add as many as you like), **Flexible space** (the parts after it go to the far end of their side) and **Chord** (the chord of the keys you hold, else the chord lane's chord at the song position, else the chord of the notes playing; "-" when there is none). Drag them where you want them; the cross on their row removes them. Studio's output meter can show the level in dB too: click **dB** on its row. In the Tracker the added parts stand on the menu row, beside its own meter. The bar is saved with your settings, per layout. (GitHub #93)
- **Corners.** Settings > Appearance > **Corners**: Square, Default or Round (twice as round) for the buttons, fields, panels, menus and windows in Studio. The Tracker keeps its own classic look, and plugin editors keep theirs. (GitHub #93)
- **Patch Player: built-in reverb and chorus.** The Sound page has a Reverb card (Amount, Room, Tone) and a Chorus card (Amount, Rate, Depth); the lamp before each name switches it on and off. Each sound in a SoundFont sends as much to them as the file sets for it, and Amount scales that. Choose **To mixer** on a card to keep sending that effect to a mixer track instead (Sends to mixer sets both). New Patch Players start with both effects built in; projects saved before keep their mixer sends and sound exactly as before.
- **Drag files into a plugin's own window (Linux, Windows).** Drag a sound, a MIDI file, a preset of another plugin or a picture from Gridline's browser, a selection from Loupe, a take from Scribe or an audio clip from the playlist into an installed plugin's interface, docked or in its own window, or into another program. They get a copy: your file stays where it is. A clip that plays only a part of its file goes over as a WAV of that part, kept in the project's Rendered folder (for a project you have not saved yet, in Gridline's own Rendered folder), because the plugin may read it again later. Come back over Gridline and the drag goes on as usual; Escape ends it. On Linux it works under X11, and under Wayland when Gridline runs through Xwayland; not yet when Gridline runs as a native Wayland program. On Windows it is new and not tested on a real computer yet: please report what does not work. Thanks to 990x.
- **Stretch a group of notes.** Select two notes or more in the piano roll and a small double arrow appears just past the selection's right end. Drag it to make the whole selection slower or faster: starts and lengths stretch together around the first note (hold Alt to keep the last note's end in place instead), on the snap grid (hold Shift to move freely), with the factor ("x1.50") shown while you drag; one undo takes it back. The piano roll's tools menu has **Stretch selection...** to type a factor (1.5, 150% or 3/2 all work), the **Note lengths** tool has a **Stretch** mode, and the Tracker's Edit menu has **Stretch selection...** for the block, rows rounded. It works in every layout and in shared projects. (GitHub #93)
- **Scribe: edit the notes inside a recording.** Choose **Note edits > Edit notes** on an audio clip of a voice or a solo instrument (in every layout), or load the new **Scribe** instrument and give it audio (load a file, paste a URL, drop files, drag a clip onto it, or record straight into it). Scribe finds the notes and shows them on a pitch grid with their sung pitch lines: move a note's pitch or timing, stretch, split and join notes, shape each note's drift, vibrato, glides, level, formant, fades and consonants, and snap to the scale, semitones, the song's chords or nothing. The **Inspector** beside the canvas shows the selected notes (rows that differ read *mixed*), and its **Correct** tab tunes, tightens and evens out the notes with a live preview, kept as one undo step. **Chords and parts** (Beta) reads pads, piano, guitar and sung parts. The edited take plays in the song and in exports; export it as audio or MIDI (with the sung line as pitch bend), render it in place, place it on the playlist or turn its notes into a pattern. Assistants and scripts can read and edit the notes too (MCP `scribe_notes` and friends, Lua `project.scribe`).
- **Record from your audio input, set up for you.** Press Record and Play (in either order) with nothing ready to record audio, and a small question asks whether to set up a track: **Set up and record** arms the next free mixer track with your input (In 1 - In 2, or In 1 on a one-channel device; you can pick another track or input), names it "Audio 1", opens the computer's default input if none is chosen yet, and records, all as one undo step. **Record without audio** records notes and automation and is not asked again for this project; **Cancel** (or Escape) leaves everything as it was. Pressed before Play, the transport waits for the answer and then starts as Play does (count-in and pre-roll included); pressed while playing, playback goes on and recording waits. Record-safe tracks are never offered. It never asks for assistants (MCP), scripts, OSC, collaborators, Pads loop layers or a quick punch already rolling, and only the person who pressed Record sees it. With no audio input at all, one calm notice says where to choose one. **Don't ask again** turns it off; Settings > Audio > Input & recording and the Record window's Inputs page turn it back on. In the Tracker the question is the Tracker's own classic dialog (bevel frame and buttons, arrow choices).
- **Versions: never lose work.** While a project changes, Gridline keeps a version of it every 2 minutes (choose 1, 2, 5, 10 or 15 minutes, or only on saves and big changes), and also before big changes such as restoring a checkpoint, on every save, before a restore, after a crash recovery and before an older project file is saved in the new format (that one is kept for 90 days). Versions are written in the background, checked after writing and never replace a good one with a damaged one, and the newest few are always kept: older ones thin out to one per 10 minutes, hour and day. They use at most 500 MB per project (or 20 times its size) and 5 GB in all, are never written when the disk has under 5 GB free, are left out of system backups, and live in Gridline's settings folder, or next to the project if you choose. A copied project starts versions of its own. **Settings > Versions and recovery** (it replaces Backup) lists them with **Restore** (one undo step; the project as it is now is kept first), **Open as new project**, **Keep** and **Delete**, and shows the disk use with **Delete all**; older backups stay listed there to open. **File > Revert to last version** takes the newest version that differs from what is open. In a shared project only its admin can restore a version for everyone. Assistants connected to Gridline can list and restore versions. Autosave no longer writes over the project file for new installs; if you switched it on, it stays on.
- **The crash recovery copy is taken sooner.** The copy that comes back after a crash is written 2 seconds after an edit (at least every 5 seconds while you keep editing) instead of every 30 seconds, in the background, and it is kept on this computer when the settings folder is on a network drive.
- **Note values in a lane's grid.** The grid popup of a channel rack lane has a Note values row: pick Straight, Triplets or Quintuplets, then 1/4, 1/8, 1/16 or 1/32, and the lane gets the steps a bar that note value needs (1/8 triplets in 4/4 is 12 steps a bar). A note value that does not fit a whole number of times in the pattern's bar is greyed out and says why.
- **All settings in a Braid card's menu.** Right-click a device card in Braid and choose All settings to open the device's full controls at once.
- **Select past the Playlist's edges.** Drag a selection (Ctrl+drag, or with the Select tool) to an edge of the Playlist, or out of the window, and the view scrolls that way, faster the further out you go, taking in the clips that come into view. It works left, right, up and down.
- **Rename a workspace from the menu.** View > Workspaces > Rename workspace... names the active workspace, also while a layout has only one (its tab's double-click and right-click menu still work).
- **Send a Kerf loop to Seltmann.** Kerf's Tools menu has Send to Seltmann: it makes a Seltmann channel right after Kerf (or fills a Seltmann channel you pick) with the same loop, one region per Kerf region starting and ending where Kerf's do, Kerf's tempo as the beat grid (its detected beats, or where its warp markers play the beats), and each region's pitch, level and reverse. The sequence plays every region once, in order, as long as the region, ready to rearrange. Kerf itself stays as it is, and one undo takes it back.
- **Shuttle follows Kerf.** Shuttle has a Follow Kerf switch under its step gate: pick a Kerf channel and Shuttle's gate opens on every one of Kerf's region starts, over a pattern as long as Kerf's loop in bars (volume slot 36; Gate Open sets how much of each region stays open). When Kerf's regions, its loop or the tempo change, Shuttle follows; switch it off and the last pattern stays. Kerf's Tools menu has Send to Shuttle, which puts a following Shuttle on Kerf's mixer track (or sets up a Shuttle you pick) in one undo step. Older projects play exactly as before.
- **A plugin that closed Gridline cannot do it again.** Crash and freeze reports, and the crash window itself, now say which installed plugin Gridline was calling and what it was doing (processing audio, loading its settings, opening its window...). On macOS and Linux the next start moves that plugin to its own process, where a crash only silences it, and says so with **Keep it inside Gridline** to undo it. Gridline asks first for a freeze, a file several plugins share, an ARA plugin, on Windows and the BSDs (where a plugin in its own process cannot show its own window yet), and for a plugin you kept inside before; you can also choose **Don't load it for now**, which keeps its settings in every project. Plugin Manager shows why a plugin runs in its own process, with the way back, and how often it closed Gridline in the last 90 days. A report older than two weeks only goes into that history. These choices stay on this computer and are never shared with collaborators. See [docs/plugin-safety.md](docs/plugin-safety.md).
- **The plugin report.** **View > Performance** has a **Plugins** tab: every plugin of the project with where it runs (inside Gridline, its own process or the 32-bit bridge), its CPU (average and peak), the delay it adds and its crash history, sortable, with **Copy as text** and **Save as JSON...**. `gridline plugin-report <project>` prints it from the command line, and assistants get it with the MCP tool `plugin_report`.
- **Safe mode.** Hold Shift while Gridline starts, choose **Help > Restart in safe mode...** or **Restart in safe mode** in the crash window, and Gridline starts with third-party plugins off (their settings stay in the project, byte for byte), no plugin scan, no project opened by itself, and no controller scripts, MCP or OSC. A strip says so, with **Restart normally**. When Gridline closed twice right after starting, the next start offers it.
- **Track Receipt: renders keep their trail.** Every way Gridline turns sound into a new audio file (render in place, consolidate, bounce, stretch, chop, export with split mixer tracks and stems, freeze, render to audio or to a sampled instrument, stem splitting, Scribe and Seltmann renders) now notes exactly which seconds of which samples went into it. Track Receipt counts a bounced or rendered file the same as the project it came from, also when the original sample has left the project. What could not be heard is not named: a muted channel, a track at zero, one left out by a solo, or a route that never reaches the master. In a shared project each file is also read by the name it was added by, so songs group the same on every computer, and a collected or zipped project keeps your Track Receipt entries by the file's content. Accented names count the same whether the file comes from a Mac, Windows or Linux, and a project packed on Windows finds its originals on the others. The project names the originals, never the folders they are in.
- **Track Receipt: edits keep the trail.** An edit in Loupe (cut, paste, insert, silence, crop, trim, reverse, stretch, resample, warp, fades and other level changes) keeps track of which seconds of which files the audio holds. So do the Tracker's sample editor, a clip's audio edits and silence removal. Saving, exporting or dragging out a selection writes that trail beside the new file, and Track Receipt counts the edited file as the seconds of the original it holds. Undo and redo bring each version's trail back. A file saved by Loupe opens again from its own trail.
- **Track Receipt: recordings keep the trail.** A take recorded from a mixer track's own output (resampling what the song plays) notes which seconds of which samples it holds, so Track Receipt counts it like the song it came from. A comp flattened from take lanes and a pad's merged layers do the same. Recordings from an input name nothing.
- **Track Receipt: samples it cannot measure.** A sample played inside an installed plugin (or a stand-in for one) is listed under **Not measured** on its song, one row per use, with the notes its channel plays and at most how much of the file that can be. Type the parts it plays (`0:01-0:03, 0:10-0:12`) or only a length (`4.5`) for each use: parts go on the timeline marked as entered by you, a length adds on an **Entered length** line. Empty counts the whole file, as before. See [docs/track-receipt.md](docs/track-receipt.md#samples-gridline-cannot-measure).
- **Track Receipt: used from the original, and plays in your song.** Each song shows what the licence counts (the seconds of the original your song takes, each counted once) beside how long it sounds in your song (every play, and how much of it with two of its files at once): a 2 s loop played 32 times is 2 s used and 64 s played. **How it is played** lists each use's pitch, speed, backwards share, chops and the effects on its way to the master, with a **Recognisable** rule of thumb (100 minus a fixed table, reasons shown) that never changes what the licence needs. The exports stay as they were. See [docs/track-receipt.md](docs/track-receipt.md#used-from-the-original-and-plays-in-your-song).
- **Track Receipt: timelines you can read and follow.** Each original is drawn with its waveform; the parts used are solid when measured, hatched when entered by you and striped when not measured, with a legend in words. Point at a part to see where it is used, and click it to go there (the clip in the Playlist, or the channel and its pattern). The files page filters All, Licensed, Derived, Not measured and Missing files, and a derived file shows its way back to its original.
- **Track Receipt: heard in the mix.** **Measure what is heard** plays the mix, then the mix without each song's samples: where that makes a difference (-60 dB by default, in 10 ms steps), the song is heard. What is heard is drawn as a line under the timeline's parts and is always part of what is read. **Licence based on: what is heard** counts only those seconds (tier and share follow). With such a song, Calculate runs in two steps, each with its own progress. A song whose samples play in parts is only played around those parts, so it takes a part of the time. Samples inside plugins Gridline cannot look into keep counting what is read. See [docs/track-receipt.md](docs/track-receipt.md#heard-in-the-mix).
- **Track Receipt: versions, and what changed since.** **Versions... > Keep this version** keeps the receipt's figures in the project (the last 20). Compare with a kept version, or a Track Receipt saved as JSON, to see songs added or no longer used, seconds, a tier crossed in words ("now over 15 s: tier 60"), share, category and fee changes, the parts of an original newly used or no longer used, and files added, removed or renamed (known by their content). **Save as...** chooses the spreadsheet, a PDF, CSV or JSON. See [docs/track-receipt.md](docs/track-receipt.md#versions-what-changed-since).
- **Track Receipt: listening for licensed samples.** Turn on **Settings > General > Track Receipt > Listen for licensed samples** and choose your folder of licensed samples: while Calculate runs, Gridline listens to the project's audio files of no known song (a loop saved under a plain name, a bounce, a collaborator's copy) and compares them with the folder, also pitched, played faster or slower, quieter or under other sounds. A match shows on the Files page ("Sounds like X, 0:06.0-0:09.9, +2.0 semitones, 98 % sure"); **Use this** counts that part of the licensed sample, **Not this** turns it down for good. Off by default, nothing is counted until you choose, and everything stays on this computer: the project keeps the licensed file's name and SHA-256, never its path.
- **Track Receipt: exports that say how each sample is used.** Tick **Include how each sample is used** at the foot of the **Save as...** menu (or run `gridline track-receipt --detail`): the spreadsheet and the CSV add columns after the old ones for plays, what is heard, what the licence is based on, how each use is known (measured, not measured, entered), pitch, speed, reversed, chops, effects and how recognisable it is, plus a **Not measured** sheet with the uses inside plugins Gridline cannot measure. With a comparison open, a **Changes** sheet shows what changed since that version. The PDF says the same in words. Off by default: unticked, every export is exactly as before. See [docs/track-receipt.md](docs/track-receipt.md#include-how-each-sample-is-used).
- **Track Receipt for assistants.** An assistant connected to Gridline can measure the receipt (`track_receipt`, with what is heard on request), compare two versions (`track_receipt_compare`) and save the spreadsheet, PDF, CSV or JSON into the export folder (`track_receipt_export`, with or without how each sample is used). None of them changes the project. See [docs/track-receipt.md](docs/track-receipt.md#assistants).
- **Track Receipt as CSV.** `gridline track-receipt` also writes `<project>_trackreceipt.csv` (one row per song and part of its original, then one per use of each file; opens in Excel and LibreOffice). The spreadsheet says its format (**Format 2**) at the end of its title row; nothing else in it moves.
- **Render several channels to audio at once.** Select rows in the channel rack and choose **Render to audio > Each as its own audio clip**: each channel is rendered on its own and placed as its own audio clip where the pattern plays, all in one undo step (before, the selection rendered into one mixed clip). The notice afterwards reminds you that the instruments stay loaded, and that **Freeze** or **Hibernate** frees their memory.
- **Render whole tracks to audio clips.** A mixer track's menu has **Render selected tracks to audio clips** (each selected track, the master left out, over the song, as a stem, placed at the song start where the track sends its sound), and a playlist track's menu has **Render to an audio clip** (each selected track's clips as one audio clip below it). Each batch is one undo step; with **Replace with the render** on, the tracks are muted and their instruments freeze.
- **Replace with the render (unloads the plugin).** A checkbox in the render sheet, for audio clip and replace renders (and **Each as its own audio clip**): the source is muted and its instruments freeze, so their plugins unload and free their memory; **Unfreeze** brings them back. Remembered for each project.
- **Keep hibernating plugins asleep until Play.** A new switch in **Options** (off by default): while the song is stopped, hibernating plugins stay unloaded, even those in the current pattern or near the song position, so hibernating them frees their memory; they load when you press Play (their first notes can start a little late). The Hibernate hint and the freeze help say when hibernating frees memory and point to Freeze, which always does.
- **Freeze, hibernate and render from the Tools menu.** **Tools > Freeze and hibernate** has **Freeze selected channels**, **Hibernate selected channels** and **Render selected channels to audio clips** for the channels selected in the channel rack, and the command palette finds them. The rack's own menu uses the same names.
- **AI assistants can stretch notes and render surround.** Over MCP, the note tool has the piano roll's **Stretch selection**: starts and lengths times a factor. Rendering a 5.1 or 7.1 project can write every speaker's channel or a headphone mix, not only the fold-down.
- **Furrow, a new effect.** It cuts thin moving notches into a sound: from a slow phaser to a comb that answers the drums. Up to 32 notches gather round **Focus** as closely as **Pinch** says, glide or shift, and can come in up to four layers. A running picture of the sound shows them; drag the ring under it. **Keep lows** and **Keep highs** leave the bass or the treble as it is, a filter, a drive, three-band dynamics and an EQ follow in any order, and four LFOs with shapes you draw move any knob you drag them onto. Hits, notes or the song can start the movement again. **Random** makes a new sound and leaves the sections you lock alone. Six presets. It is also in the Gridline Suite.
- **AI assistants can keep a version.** Over MCP, `keep_version` keeps the project as it is now, unsaved work included, with a note, until you let it go: a safe point before a large change.
- **AI assistants can render in place.** `render_in_place` turns clips into audio clips in their place, or playlist and mixer tracks into audio clips of their own, as the menus do: in the background, one undo step, and a clip you moved meanwhile is left alone.
- **AI assistants never close your project.** While a command of an assistant runs, Gridline neither quits nor opens, starts or replaces a project, whatever the command is called.
- **Modulation: every link in one list.** The LFO board is now the **Modulation board** (Alt+F9), with a **Sources | Links** switch. **Links** lists every control that something moves (LFOs, envelopes, chaos, random, macros, controller plugins, MIDI links), grouped by channel or mixer track, with a button for each link that shows its source and how far it moves the control. Click a link to choose it and press Delete to remove it. Point at a row and its control lights up wherever it is on screen; if it is hidden, the row offers **Show the knob**.
- **Drag any source onto any control.** Besides an LFO's handle, a macro's name and the outputs of controller plugins can now be dragged onto a knob, fader, switch or list. Every control that can take the source shows a ring while you drag, and a control moved by several sources shows an arc for each when you point at it.
- **Envelopes move knobs.** A new source on the Modulation board: an envelope with attack, decay, sustain and release that a channel's notes start, or the notes of every channel. **Modulate > Envelope > New envelope** on a knob makes one that follows the knob's own channel.
- **Pick on screen, also with the keyboard.** **Pick on screen** on the Modulation board rings every control the source can move; click one, or use Tab, Shift+Tab and Enter (Esc cancels). Controls that are scrolled away come into view, and a screen reader hears each one and how the pick ended.
- **Modulation on installed plugins.** Drop a source on an installed plugin's window, then move the control you want in the plugin, and it is linked. CLAP plugins whose controls take modulation keep showing your own setting while the movement goes on top.
- **Assistants can modulate.** Over MCP, `modulate` links an LFO, envelope, random or chaos source (an existing one or a new one) or a macro to a parameter, and `unmodulate` takes links off (MIDI controller links stay), each as one undo step. `get_parameters` says what moves each parameter.
- **Links merge cleanly in shared projects.** Two people can edit a shared project's modulation links at the same time without an edit landing on the wrong link.

### Changed

- **AI assistants no longer turn the wrong Mix knob.** When an assistant asks for a name that both the mixer slot and the effect in it have (Mix, for example), or that several of a plugin's knobs share, the request now stops and names the exact choices; until now the slot's, or the first of them, was changed without a word.
- **Renders by AI assistants use your plugins as they sound now.** Settings changed in the window of an installed plugin since the last save are read before the render, so it contains them.
- **Clearer Mixer knobs.** The knobs over a fader show what they are: arrows for **Pan**, two circles for **Width** (it was called stereo separation). The ring shows the value, and resting the pointer on a knob, or dragging it, shows its name and value. Everything on a strip stands in two columns with equal distances. The Stage view's knobs and the top bar's main volume and pitch have the same look. In the high contrast themes the lit part of the ring stands out from the rest, and keyboard focus fills the knob.
- **The same clear knobs in four more places.** The Channel rack, the Channel panel of the channel settings, the Audio clip window and the Master chain window have the Mixer's flat knobs, in the same sizes and places as before. The Channel rack's pan knob shows the arrows, and its text says **Pan** while you turn it. On the Audio clip window's dark panels the unlit ring now shows, also at **Cuts** and **Cut by**.
- **A clearer Device chain.** With too little room, a card shows the plugin's main knobs and its picture instead of a plugin too small to read. **Knobs** and **Plugin** in a card's header choose for one card, the chain's **...** menu for all. In a narrow window the cards are one below the other. The whole header drags the card, the knob of an effect's slot is called **Slot mix**, and names stand above values as in the plugin windows. **Fold all**, **Plugins at 100 %** and **Add a Junction** are in the chain's **...** menu.
- **One list to add an effect.** **Add effect** opens the same list in the Device chain and in Braid, right under its button and as tall as the window allows. **Junction (branches)** is its first line, and typing "branches" finds it.
- **A clearer Braid.** A long chain continues on the next line instead of shrinking. The **...** menu has **Arrange the cards** (it was Tidy), the preset commands and all cable switches; the delay is on the bottom line.
- **Change the order of effects in Braid.** Drag an effect onto another one, or press Alt and an arrow key. Braid says where it goes, it is one undo step, and automation, links and Front panel knobs stay with their effect.
- **Number displays closed all round.** The dark-edged fields that show numbers, such as the loudness in the Master chain and the tempo and position in the top bar, have an edge on all four sides; the lower one was missing.
- **The Stage's texts fit.** The help card, the words under the Stage's knobs and the toolbar are whole in every language, also in a narrow Mixer; where there is no room for words, **Mix**, **Stage** and the space show their icons, with the names in the tooltips. The arrows in the help pictures are even. In a low window, such as a small plugin window, the help card leaves its pictures out and is whole instead of scrolling; its two buttons take the card's width, and it no longer lies over the listener where there is room above.
- **Plugin editors by keyboard.** With the keyboard on a dial, value bar or fader of one of Gridline's own plugins, Up and Down now turn it (Page Up and Page Down in bigger steps, Delete back to its default, Enter to type a value). In a list opened with Enter the arrows choose an entry, and Esc closes the list and keeps your place.
- **Gridline no longer analyses new sounds on battery.** On a laptop that is not plugged in, sample folders are only listed; their kinds, tempos and keys follow once it is. It also waits while the sound engine is busy.
- **Flat buttons everywhere.** Buttons in the windows, the Mixer and the plugin headers have one flat face with a thin outline: no shadow, no gradient. A button that is on shows a soft tint, the same as the chosen part of a joined switch. In both High contrast themes a button that is on also has a thick ring, and joined switches have an outline. The Mixer's Sends and Strip buttons have even gaps, and the minus and plus buttons beside number fields show clear, centred signs. The Tracker keeps its own square buttons, and its joined switches have square corners too. In a low joined switch the chosen part has the same distance to the edge on all sides.
- **Proposing writes no files.** While AI assistants only propose changes, a render or an export over MCP still wrote its file, over one of the same name too. Now it is refused, like saving, until you choose **Allow changes**. Menu and keyboard commands, which could save the song or change it at once, wait for **Allow changes** too. A proposal that waits also leaves what you can redo alone, and in a shared project the others get nothing of it before you accept it.
- **AI assistants never reach another computer by a path.** A path like `\\server\share` in an assistant's request is refused before Gridline looks at it, unless your project or library is on that server.
- **An older Gridline says that it cannot open a song instead of dropping parts of it.** A song that uses what only 0.8.0 knows and that changes its sound or is your own work (Furrow, effects past the tenth slot, surround, note-triggered envelopes, a clip grid that stays in the Pads, comp versions, the new Scribe takes, words on notes, MIDI controller lanes, a note effect that is switched off, a new control of an older instrument, or a DCO Synth you add now, which 0.7.9 would play too softly) is saved in a new format. Gridline 0.7.9 and older refuse it with "project was saved by a newer Gridline" and leave the file as it is; before, they opened it without a word and lost that part on the next save. Gridline tells you once when it saves such a song. Every other song is saved exactly as before and still opens in 0.7.9. If you use both versions: after a crash, open 0.8.0 first, because 0.7.9 deletes a recovery copy that it cannot open.
- **Clean arpeggiator icons.** The seven pattern buttons of the Arpeggiator (Up, Down, Up-down, Down-up, Random, As played, Chord) show proper icon files instead of small drawings made in code.
- **Calmer value fields.** The value fields of the plugin editors (Tracer's Mix row, for example) show their level as one soft, rounded fill inside the field: no coloured line under the value, quiet names, and values in the normal text colour in every field. A field that has no effect at the moment is paler.
- **Acid Bass and Hi-hat follow the shared button style.** Acid Bass's step buttons and Hi-hat's two switches show "on" with a soft tint: no bright border, no line under the word.
- **Translations are on their way.** German, Spanish, French, Japanese and Brazilian Portuguese are being translated. Settings > General lists them under Coming; each can be chosen once most of Gridline is translated.
- **Cut groups on the sampler's Main view.** The Channel box has **Cuts** and **Cut by** beside the channel's volume, pan and pitch; until now they were only on the Advanced view's Channel tab.
- **Gridline Suite and Suite Mini: every plugin its own file, and only the ones you want.** Each plugin is now a file of its own per format (`Plasma.vst3`, `Plasma.clap`) in a folder per suite and, on macOS, an Audio Unit straight in the Components folder (`Gridline Plasma.component`), so a music program lists only the plugins you take, and one file copied to another computer works by itself. Gridline no longer carries the suites in its downloads: **Settings > Files > Plugins for other programs** (and a question at the first start) opens a picker where you tick formats and plugins, with a running count and download size, and Gridline downloads only those from its release, checks every file, keeps them at its version and removes the ones you untick (`gridline suite status | install | update | remove` in a terminal). The installers install exactly the plugins and formats you tick, and the all-plugins zips come per format. An older one-file suite in your plug-in folders is set aside (renamed to end in `.gridline-old`, never deleted) so plugins do not show twice; copies installed for all users are left alone. The `.deb` and `.rpm` packages of 0.7.9 carried both suites, so updating those packages removes them: pick your plugins in Gridline again. See [docs/gridline-suite.md](docs/gridline-suite.md).
- **Track Receipt spreadsheet: the first sheet is now called "Licences"** (was "Licenses"), and the noun is spelt "licence" throughout Track Receipt, its spreadsheet and its PDF. The spreadsheet's own formulas follow the new name. If you keep a formula of your own that points at the old sheet name (`Licenses!...`), change it to `Licences!...`.
- **Clips and Smooth are being rebuilt.** This version has two window layouts, Studio and Tracker. Clips and Smooth, the two beta layouts of 0.7.9, come back in a later version. If you last used one of them, Gridline opens in Studio and says so once (`--layout clips` and `--layout smooth` open Studio too, with the same note on the terminal). Projects keep every clip slot, scene, track, region and setting saved for Clips or Smooth, and saving in this version keeps them; your settings file keeps their window arrangements, workspaces and shortcut changes. See [docs/clips-and-smooth.md](docs/clips-and-smooth.md).
- **Tidier plugin pages.** Biquad Filter, Quick Lowpass and Mute have one control per setting: the knob (or Mute's button) is the control, and its value beside it is shown, not a second slider. The Limiter's trace and curve buttons say Gain, Level and Curve in full; Keyboard Mod's Out and Vel readouts sit in frames on the header; Suite Mini plugins centre each row of knobs; MIDI Out shows "No output" calmly instead of in red; Sample Keys explains what an empty sound set means; Overdrive names its stored oversampling when the Reference engine is on; and labels use a real arrow (→).
- **Light theme: readouts keep their colour, empty meters look recessed.** In Light, the coloured figures on plugin graphs (orange, green, blue) now stay coloured, in a deeper shade that reads on the graph, instead of turning grey. Empty level meters show as a recessed grey slot rather than a white block.
- **Smaller downloads.** The Linux packages no longer carry the debug information of the plugins and of the `gridline` command (it moves to the symbols zip, so crash reports still resolve): the AppImage goes from about 460 MB to under 200 MB, the `.tar.gz` and `.deb` from about 800 MB to about 345 MB. yt-dlp and FFmpeg for Import from URL are no longer inside the packages (about 50 MB less on macOS, Windows and Linux): when they are missing, Gridline sets them up while it starts, behind the start screen and in the background, with the same checks as their updates, as long as Check for updates and Keep yt-dlp and FFmpeg up to date are on. Offline it tries again at the next start, and Import from URL still offers to set them up. (GitHub #95)
- **One engine switch in every plugin that has two engines.** Phaser, Flanger, Freq Shifter, Sub Focus, Chorus, Auto Pan and Stereo Matrix show the engine choice the same way: an **Engine** caption, then Legacy and Reference in that order, at the same size and colour. Each plugin keeps its own names for the two engines, and the sound is unchanged.
- **Tidier headers in Autox, Gate, Freq Shifter and Waveshaper.** Status codes such as "0.0 ms LA" are gone from the row beside the plugin's name; the settings behind them keep their named controls below, and the name and preset have more room. Autox's buttons follow the shared button style.
- **Stereo Width: one switch per setting.** Two unnamed switches in its header repeated Delay Pos and Invert, which stand below with their names, and a third one below repeated the engine choice. The header keeps the engine choice, now with its caption.
- **Easier-to-read captions in plugin pages.** Section captions (Pitch, Time, Echo and so on) and the names over knobs on the channel's Misc page and in plugin editors are one step brighter, so they no longer look switched off.
- **Patch Player's Sound page.** Its main knobs are larger (40 px), the reverb and chorus have cards of their own, and what the patch itself asks for (modulators, LFOs, filter and so on) is behind the **i** next to Zones. The page still fits a 1440 x 900 window at full size.
- **The Browser's small menus are easier to read.** The right-click menus of folders and files and the preview's Start on, Speed and pitch menus open at least 160 px wide with the same padding as the other menus, and their title (the file's name, "Start on", "Speed") is a heading like the other menus' sections. (GitHub #93)
- **"Gridline ended unexpectedly" says what it was doing.** When the system ends Gridline for want of memory, or it is closed from outside, no crash report can be written. Gridline now keeps a note of long work under way (rendering an export, writing its file) and of the memory it used, so the notice at the next start says so, for example "Gridline was writing the file of a 15 s export (My Song.wav) when it stopped. It most likely ran out of memory. It was using 6.1 GB of the computer's 7.6 GB of memory." On Linux it also checks the kernel log where it can be read without special rights. (GitHub #96)
- **A crash report shows when it happened.** The crash code stays the same for the same problem, so reports of one problem can be grouped, and it is now shown with the date and time of that incident (for example `GL-0FEC20EE · 12-08 07:00`), so separate incidents are told apart.
- **Buttons show what they do.** Toggle buttons light up when on; action buttons (such as Add in Braid) never look switched on, and unlit buttons keep readable text instead of looking disabled. Text on buttons meets the AA contrast level in Dark and Light.
- **On and off switches look the same everywhere.** In plugins, a switch is its name beside an Off | On pair, and switches in one row have the same size. Where there is no room for the pair, the name itself is the switch and lights up when on. Names that were cut off are whole again.
- **Kerf stays readable with any theme.** Kerf's waveform, regions and text keep a readable contrast whatever lit colour or custom theme is chosen.
- **The Note Script editor is tidied.** Its controls and text lines line up on the grid, with even spacing.
- **Plasma plays patches more faithfully.** The sub oscillator's fine tune, modulation sent to an oscillator's Hz offset, the stepped octave and semitone knobs, the initial phase while a note plays, phase glide, the effects' first moments on imported patches and the Utility effect's low cut now behave as the patch expects.
- **Some instruments sound a little different in old songs.** Faults were corrected that old songs may have had in them. String Model: a bow or breath stayed on the string after the note, so it rang on. Pocket Synth: with glide, a released key sometimes never ended its note, and the chorus swept on one side only. Alloy: Release did nothing, so every tail was cut short; tails now last as long as the knob says. Pluck: a hum stayed after the pluck, most on high notes. DCO Synth: a pulse with a fixed width now plays that width. Membrane Pad's Retrigger plays 2x and 3x as set, and a Hardware Insert without its device no longer cuts off the start of the song. Interval no longer plays late: its delay is now reported and made up for. Halftone: about 20 controls that did nothing now work, so an old song that had moved one can sound clearly different. Convolver's **Reported latency** works too. Analog Synth: Ring from a switched-off oscillator no longer turns the sound down, so such a sound is louder now. DCO Synth: the delay's High pass and Band pass now filter the echoes; before, both did nothing. Tercet: with **Osc 2 to osc 1** on Sync, oscillator 2 is now heard together with oscillator 1. A very loud Twin String with its Engine set to Reference is held at full scale. Enhance with its Program set to Reference program gets the same correction as Crest (see Fixed). Retro Phaser with its Phaser model on Legacy: the sweep now starts at the **Start phase** you set; before, it started at twice that. Pocket FX: the Shaper's Auto level and the Widener's Balance no longer depend on the sound device's buffer size. Several synths and drums lose a constant offset that was too low to hear. Check the level where an old song uses one of them.
- **The FreeBSD download runs on every supported FreeBSD release.** It is built on the oldest supported release (14.4) and checked on 15 before each release.
- **Gridline's plugin opens in every program on the BSDs.** It did not name a system library it uses. A music program that checks a plugin completely while loading it refused it with the message *Undefined symbol "backtrace"*.
- **The Device chain fills its panel.** In Studio, the devices in the Device chain take the panel's height (built-in editors grow up to a quarter larger, so the next devices stay in view) instead of leaving an empty band below them. **Plugins at 100 %** in the chain's menu brings back the earlier look; the choice is kept for each layout.
- **Larger small knobs.** Every knob in the interface is now at least 22 pixels across: the mixer strips' pan and Width knobs (in Compact, Normal and Wide), the effect slots' mix knobs on Wide strips, in the mixer's side panel and in the Device chain, the send level knobs, the strip EQ's frequency and bandwidth knobs, and the channel rack's pan and volume knobs. Wide strips' effect slot rows are a little taller to make room. Normal strips' effect lists now show the effect names in full and leave the mix knob to the side panel and the Device chain.
- **The channel window's Misc and Envelope pages are tidied, for every plugin.** Their controls sit in cards in a practical order (Misc: pitch, voices, time, echo, cut groups, routing, MIDI and expression; Envelope: the envelope, LFO, filter and tracking), lined up on one grid with even spacing. Toggles in one row share one width, the envelope filter's type is a list, and a page taller than its window scrolls.
- **The mouse wheel changes a channel's mixer track.** Scroll over the mixer track number in the channel rack to move the channel to the next or previous mixer track, without holding a button. A turn of the wheel is one undo step and reaches collaborators. In a channel rack that scrolls, click the number first or hold Ctrl (Cmd on macOS), as for the knobs beside it.
- **Track Receipt: no origin note for a render that plays no sample.** A render of synths only no longer gets a `.origin` note beside it naming every file in the project, and an old one there is removed when the file is rendered again.
- **Note effects have a clearer place.** The channel window's Misc page shows a channel's note effects (arpeggiator, chords, step sequencer and more) as a row in playing order, on a card as wide as the others: icon, name, an on/off switch and a menu each, drag or Alt+arrows to change the order, and the settings directly under the row. The list to add from says in a line what each one does. A note effect can be dropped from the Browser on a channel, its window or its instrument in the Device chain.
- **Switch a note effect off.** Each note effect has an on/off switch that keeps its settings; no note hangs when it is used while playing. A song with a switched-off note effect is saved in the new format that Gridline 0.7.9 and older do not open.
- **Surround: mix in 5.1 or 7.1.** Off by default, per project: turn it on with **Surround: Off | 5.1 | 7.1** on the Stage's toolbar, or in the mixer menu under **Stage > Surround**. The Stage then becomes a circle with you in the middle: drag a track round you for its direction, towards or away from you for its distance, and set its **Spread** for how wide it is. In the mixer a placed track has a small position puck in its pan knob's place, tracks can be sent to surround buses, **Sub send** sends part of a track to the subwoofer, and the Master and each bus have a meter per speaker. Built-in effects on the Master and on surround buses work on every speaker; installed plugins take two channels, so the surround mix passes them by. Each change is one undo step, and turning surround off gives the stereo mix back exactly as it was.
- **Hear and export surround.** **Listen on** on the Master (**Hear surround on** in Settings > Audio > Surround) plays the surround mix on this computer's speakers, on headphones in 3D, or folded down to stereo. For headphones, **Head** in the same place chooses a calculated head or a measured one (a real dummy head from the SADIE II Database, University of York): try both and keep the one that sounds right to you. Without enough outputs, **Speakers** plays the fold-down. In the Export window, a **Surround** row on such projects writes 5.1 or 7.1 WAV and FLAC files with every speaker's channel, or a stereo file for headphones or of the fold-down; MP3, Ogg, AAC and Opus files get the fold-down.
- **Hear all of a surround file in stereo.** A 5.1 or 7.1 file plays its front left and right, as before. Click **Fold to stereo** on the sample's line in the Sample editor or the Sampler to mix every speaker except the subwoofer into left and right. The choice is saved with the project for that file, previews follow it, and it is one undo step. An `.flp` export does not carry it; its report lists the folded files.
- **Third-party plugins use less CPU.** Gridline's audio helper threads now sleep while they wait for work instead of spinning, so a project with plugins no longer keeps every core busy (on a 4-thread test, 374% → 39% while playing a light project). A plugin running in its own process answers sooner and no longer slows down on the near-silent sound at the end of a note. Hosted effects whose input and output have been silent for their reported tail plus 4 seconds now rest while the song plays, as Gridline's own effects already did. Any note, sustain pedal, parameter change, jump of the song position or change of time signature wakes them. A plugin that has once been heard making sound out of silence is never rested again, and **Keep processing in silence** in the plugin window keeps one running all the time. A plugin interface you are using no longer makes all of Gridline redraw at full speed (about 45 → 17 frames a second with one open): the plugin's own timers still run at their rate, and they keep running while Gridline's main window is minimised.
  - Side effect: when you change a control in a plugin's own interface while Gridline is idle, Gridline's own displays of that value (the channel's knobs, automation recording, the plugin's name in the hint bar) can follow up to about 100 ms later than before. The sound changes at once, as before.
- **Plugins in their own process cost less.** Moving or automating a plugin's controls sends the frame's values to its process in one message instead of one waited call per value (8 automated controls: 9 calls a frame → 1), and a plugin in its own process can now rest while the song plays, as plugins inside Gridline do. A plugin with no window open is asked for news 10 times a second while the song plays instead of every frame. A Gridline whose plugin helper is from another version now says so ("the sandbox helper is from another version of Gridline") instead of reporting that the plugin stopped responding.
  - Side effect: with no plugin window open and the song playing, what a plugin in its own process changes by itself (a value its own processing moves, a new latency) reaches Gridline up to about 100 ms later than before. Anything that follows something Gridline asked it is still read on the next frame, and a plugin with its window open is read every frame as before.
- **Plugins with many parameters cost less while nothing moves.** A block in which no parameter changed no longer looks at every parameter of every installed plugin, and a VST3 plugin that receives many changes in one block finds each one at once (2048 changes in a block: 1.1 ms → 12 µs of work).
- **Large songs open faster.** Gridline now gets the effects of a song ready on several processor cores at once, and the window says how far it is, for example "Getting the effects ready (128 of 320)". When the song appears, the interface stands still for a shorter moment. Our largest test song (200 channels) opened in about 3.3 seconds instead of 5.4, and its longest pause went from about 0.39 to 0.28 seconds; small songs open as before. Measured on Linux with four cores, not yet on macOS or Windows.
- **Knobs and faders are lighter to move in a large song.** Moving most knobs and faders no longer makes Gridline prepare the whole song again at every step; it changes the value in place, and the sound is the same. This includes the faders and pans of linked mixer tracks and the knobs of Abacus. A few still prepare the song again because they change more than a value, such as Mute, send levels, the length of Reverb and the knobs of some other plugins.
- **A big project goes quiet sooner after you open it.** With the transport stopped, Gridline's own effects in a chain (EQ, compressor, delay, chorus, reverb, limiter) now rest together once what reaches them is below -120 dBFS, instead of one after another: a project with 120 such chains stops using the processor after about 4 s instead of 17 s. A delay now waits only as long as its own longest echo (it waited 12.5 s whatever its time), and rests only once its repeats are below -120 dBFS, so a long feedback tail is never cut.
- **A minimised plugin window costs little.** The window of a plugin running inside Gridline (not one in its own process), once minimised, no longer gets its interface's turns with every frame: it gets a few a second, Gridline does not draw its bar, and a CLAP plugin is told its interface is hidden (its timers slow down too). With a heavy test interface (a 60 Hz timer, 3 ms a turn) minimised, its timer went from about 44 to 4 turns a second and Gridline's main thread from 29 % to 14 % of a core.
- **A plugin's parameter list asks for fewer texts.** Gridline's list of a plugin's parameters asked the plugin for the text of every visible row on every frame (about 400 a second with 26 rows; each one a round trip for a plugin in its own process). It now asks when a value changes, when the plugin reports a change, or once a second: 3728 → 184 asks over the same run.
- **A slider's number stands beside it.** The value is right of the track instead of on it, so the handle no longer covers it.
- **Plasma: the arpeggiator has one switch.** The Play page showed two switches for it. The one on the card stays, and the Arpeggiator page's switch is called **Playing**, as on the Phrases page.
- **Long patterns in the piano roll.** The piano roll draws only the notes in view in its lower lane and for ghost notes, so long patterns move more smoothly.
- **Revert to last version goes further back.** Choose **File > Revert to last version** again with nothing changed since, and it goes one version further back each time (it used to restore the same one again). The message names the version by day and time, says so at the oldest one, and Undo takes back each step.
- **Plasma: the filters' Stereo is called Stereo.** The parameter named Filter 1 Pan and Filter 2 Pan in automation and links is now **Filter 1 Stereo** and **Filter 2 Stereo**, reads -100 % to +100 %, and its hint names how many semitones the left and right cutoffs move apart. Filter 1 Filter Balance is now Filter 1 Balance (the same for Filter 2). The sound, projects, presets and automation are unchanged.
- **Plasma: a filter bar that did nothing is gone.** The Filter 1 / 2 bar under each filter, and in the two filter rows of the routing table, never changed the sound: a filter's sound goes whole into the other filter. The other rows keep theirs, and automation or links on the old bar stay in the project.
- **Plasma's value fields are easier to read.** The two short strokes that mark a field's value stay at its top and bottom edge, clear of the words, whatever the value, and the name starts a little further in.
- **Names for a note's vibrato.** In the piano roll's Note window every vibrato setting has its name beside it (Depth, Rate, Sync, Delay, Fade in, Fade out), and its two switches show Off and On.
- **Clearer labels in the Sample editor and the Playlist.** On the Warp page the Warp button and the hint no longer cover the waveform, the level numbers stand clear of the clip's start, and "shared by 2 clips" is easier to read in Light. An instrument track's header shows its channel's whole name or only the icon (the name is in the hint).
- **Shift + wheel goes sideways over the Mixer's faders and effect lists.** It scrolls the strips and never moves the fader under the pointer. Over a pan, width or send knob it stays the fine step. Thanks to 7jrxt42BxFZo4iAnN4CX (GitHub #115).
- **The same letter again goes to the next name.** In the Open and Save windows, press a letter repeatedly to step through the names that start with it. Thanks to 7jrxt42BxFZo4iAnN4CX (GitHub #118).
- **Building without the tests.** `-DGRIDLINE_BUILD_TESTS=OFF` leaves out the test programs, for packages. Thanks to ycollet (GitHub #120).

### Fixed

- **Crest no longer closes Gridline at extreme settings.** With the High band's gain turned fully up and a very loud signal, the program could crash.
- **Arrangements with the same name lost a file on export.** Exporting every arrangement wrote two of the same name (also "Mix" and "mix") into one file, so only the last was left. The second one now gets a number.
- **The same sound on a Mac with Apple Silicon.** Gridline now calculates sounds and exported files there with the same roundings as on Linux and Windows. Before, the last bits of a render could differ, and one line in the Track Receipt's PDF stood a hundredth of a point higher.
- **A file's name no longer makes a project or the Browser's list unreadable.** Ticking or typing something in Track Receipt for a file such as `12" kick.wav` (Linux, macOS), or for one whose name or folder begins with a small u on Windows, left a project that did not open again. Such projects open now, also those saved by earlier versions, with everything in them. On Windows, Track Receipt also forgot, when the project was opened again, what you had ticked or typed for files taken from the file window or the Browser's folders (not from its search results); from now on it keeps it. In the Browser, a file with a quote mark in its name cost every star and tag at the next start; a list left like that is read again.
- **An update keeps the files you store in Gridline's own folder.** On Linux, when Gridline runs from the unpacked `.tar.gz` folder, an update replaces that whole folder; projects or samples kept inside it would have been deleted with the old version. They now come over to the new one, and so do your settings when they lie beside the program (a `GridlineData` folder), on a FAT or exFAT stick too. Updating from 0.7.9 is safe too, because 0.8.0 does this part.
- **Opening a damaged DAWproject file or `.vitalbank` file no longer closes Gridline.** A message says that the file could not be opened, and your song stays as it was.
- **Sessions over the internet are safer behind routers with UPnP.** Reading such a router's description could close Gridline. With routers that use PCP, Gridline asked for an open port for 17 years instead of two hours.
- **Updates install by themselves on Windows.** Gridline 0.7.9 downloaded an update but could not start its installer. Install 0.8.0 by hand once: download the Windows installer from the release page and run it over the version you have. Your projects and settings stay as they are. The installer is now called `-installer.exe`, so 0.7.9 shows you the new version and opens the release page.
- **Commands from the command search act once in the Score.** With only the Score open, a command such as Transpose up or Move right, chosen in the command search, was run by the Score and by the piano roll that opened, so the notes moved twice as far and took two undo steps. It is one step now.
- **Envelope Mod's last LFO row fits its card.** With Engine on Simple, "Tempo sync" and "Delay" ran over the bottom edge of the LFO card. The graph above is a little less tall now, so both fit with the usual margin.
- **Retro Phaser's Stages switch sits inside its card.** With Model on Legacy it stuck out over the left edge, and with Manual position on, its "12" was greyed out.
- **Alloy's delay mode shows its whole name.** "Inverted ping-pong" was cut short; the field is wider now.
- **A waiting macro's button no longer hides behind the next one.** In narrow plugin windows "Move a control" was cut off by the next Map button. Where the words don't fit, the button now stays "Map" and lights up.
- **Plumb's Pitch graph keeps its legend clear.** When the voice jumped by about seven notes, the live line ran through the words "detected" and "corrected". The graph now starts below them.
- **The Sidechain Ducker's graph keeps its words clear.** The gain curve ran through the legend "gain (0 to -20 dB)". The legend and the threshold's value share one line now, and the graph starts below it.
- **Multisampler's key names are whole.** On the keys under the zones, the "1" of "C-1" was half painted over by the next key.
- **Waveshaper's level reading keeps still.** "IN … dB" moved with the sound, and at low levels the curve ran through it. It has one place under the graph now, beside the axis numbers.
- **Hit Repeater's display keeps its words clear.** While a loud sound played, the levels ran through "-24 dB", "-48 dB" and along "Input" and "Output". The words have a line and a column of their own now.
- **FM Synth's algorithm picture keeps its words free.** In algorithms 6 and 7 the third operator's box touched "OUT BUS".
- **Plasma's effects menu button shows all three dots.** The "..." button over each effect chain was too narrow and showed only two.
- **Gridline's plugins no longer stay silent after loading.** On Linux and Windows, a VST3 whose sounds finished loading while its window was closed played nothing until you opened it. Rendering right after opening a project could also start with silence, in VST3 and CLAP.
- **Mixer: whole frequencies beside the equalizer.** In the narrowest inspector the three numbers under the curve were cut off ("+9.0  1...").
- **Closed plugin windows free their memory.** In Gridline's plugins inside another program, every window you opened and closed kept its icons and logos, about 1.2 MB each time, until the program was closed. Furrow also kept its spectrum picture, 0.8 MB more. Furrow's spectrum could also stay empty after its window was closed and opened again.
- **A notice of two lines has room for both.** A notice with a line break in it was as high as one line, so its second line ran out of the card, for example when you compare a recovered project with its saved file.
- **Comparing a recovered project with its file shows every difference.** The notice stopped after four lines, so with more than three differences the rest was missing without a sign.
- **Recording notes over a loop keeps every round.** When the computer was busy for longer than half the loop, a round could go missing, and a note held through it was lost with it. Rounds are now counted from the audio that was played.
- **Pluck no longer hums on after the attack.** A low hum stayed under the note after the attack, high notes most; the note now dies away as it should.
- **DCO Synth plays a fixed pulse width as set.** With a pulse width's source on Manual the width moved with the envelope. It now stays where you put it. Songs that use Manual can sound a little different.
- **A choice in some menus can no longer crash Gridline.** Removing a loop layer in the Pads, picking the channel that Voltage In, Tideline or Terrace works with, duplicating an LFO from its menu, and **Clone channel** in the menu of a channel's plugin window could go on reading a list that the choice had just replaced.
- **One menu per control in plugin windows.** In the Parametric EQ, Bitcrusher and seven other built-in plugins, a right-click on some buttons and knobs opened the menus of two or three controls in one, and **Type a value...** could change the wrong one. Each control now has its own menu, and the equalizer's Type and Order buttons each open their own list.
- **A track inserted inside a group no longer pushes the group's last track out.** This also applies to **Insert one above** in the track menu.
- **Automation rows and macro targets act on their own channel.** When two channels had automation for the same control, such as volume, the menu of the second row in the Channel rack also showed the first channel's entries, so **Clear in this pattern**, **Remove lane from rack** and **Move to the playlist** could take the wrong channel's automation. With a macro on the same control of two channels, dragging one range changed both, and the second one could not be removed.
- **A new pattern never gets a name that is already taken.** After a pattern in the middle was deleted, F4 and the + beside the pattern's name made a second "Pattern 3"; so did a pad of an FLkey and an assistant. The Patterns menu had it right.
- **Quick quantize in the Piano roll's menu does what Ctrl+Q does.** With points selected in the automation lane it moves those to the grid, and with notes of several channels selected all of them; the menu only knew the notes of the channel in front.
- Mute has one name in the undo list, "toggle clip mute", from the menu and from the M key.
- **Three rows of the Tracker's View menu do what they say.** Mix goes to the strips also when the Stage is open, Audio editor shows its page and goes back to the pattern like its key, and Channel settings no longer shows a key that opens something else.
- **Analyzer opens at rest.** Its peak marks jumped to full level when it was added and fell back, with no sound playing.
- **No crash after taking an installed plugin out of a Junction.** Gridline could close by itself a moment after an installed plugin was deleted from a Junction, or after its adding was undone.
- **Installed plugins in a Junction.** Several installed plugins with large saved states in one Junction no longer slow down the whole window. The window of a plugin closes when the plugin is taken out of the Junction.
- **Undo in a Junction of a collaborative project.** Undoing something you did in a Junction now works after someone else has changed another part of it, or has the window of an installed plugin in it open; before, the undo step was used up and nothing came back. Their changes stay, and redo brings back only what your undo took. A value of an installed plugin that you undo also stays undone when the project is opened again. You can undo and redo the adding, deleting or replacing of installed plugins as often as you like. If two people change the same Junction before their computers have synced, only the later change stays, as before.
- **Replacing a Junction or an installed plugin by a sample player.** The new instrument starts empty. Before, it got the old instrument's saved data in place of a sample, and the project file kept it. Between two sample players the sample is still handed over.
- **The Device chain and Braid by keyboard.** Tab goes through every device, card by card, and brings a card that is out of view into the window. In Braid, Space, B, M, Delete and Alt + arrows act on the card that has the keyboard focus. A screen reader now says which device a button belongs to.
- **Scripts keep the whole note.** A piano roll or project script no longer takes the vibrato, program change, group, tracker cells and exact recorded timing off the notes it reads, and can read and set them ([scripting](docs/scripting.md)). A script that moves a note puts it exactly on the new tick.
- **Long chains in low windows.** Braid's Front panel scrolls by itself when the window is low, so **Store** and the list of cables stay in reach, and its knobs show their whole names. A card you open in Braid shows all of its knobs. In the Device chain every card with main knobs has its view switch, presets and close button, however few knobs it has. A card in Braid shows its device's whole name on as many lines as it needs, and leaves its picture out when there is no room for both. Where a name is still shortened, the hint gives it whole. A plugin this computer does not have shows its own name in both, and its hint in Braid says that it is missing. It never goes by its mixer track's name any more: if the project does not hold the plugin's name, it says Unknown plugin.
- **A broken or malicious song file can no longer end Gridline this way.** A file with tens of thousands of brackets inside each other used up its memory for such things and Gridline closed; a message like that in a shared song did the same to everyone who got it. Such a file or message is now refused like any other damaged one. This also affects 0.7.9: until you have 0.8.0, share songs only with people you trust.
- **Track Receipt by keyboard and screen reader.** A screen reader now reads each field of the receipt by its name ("Fee", and with several songs also which song), not by its grey example text; the waveform says what it shows. The list also fades out at its top edge while there is more above, and a field you reach with Tab is no longer left under a faded edge.
- **The Tracker keeps its square controls in Light.** Buttons, switches and fields were rounded and soft there; they now have the same hard edges as in Dark.
- **Tooltips stay readable over the window with the keys.** The orange frame of that window no longer runs across a tooltip.
- **A menu in the Tracker no longer mutes the channel behind it.** A click on a menu item, a list or a window that lay over the scopes also muted or soloed the channel under it. Now only what is on top takes the click, and a click beside an open menu only closes the menu. The same goes for the Tempo fields, the header of a channel window and the smoothing switch in a graph.
- **Long names and big songs in the Tracker's band.** In a Sampler's sample list a long file name ends in "..." instead of being cut at the edge, and the status line shows all of it. From 100 channels on, the scopes are wide enough for their three-digit numbers; a page of them then shows 108 channels instead of 140.
- **Studio opened from the Tracker keeps its sidebar's width.** It came out one pixel narrower than after a start.
- **Limiter: Limit and Comp have a proper place.** The switch stands under its knobs, in line with them and with the Curve fields; it was squeezed in above them. The section has a title like the others, and the Knee knob has the size of its neighbours.
- Master chain: the five effects stand on one line; each one stood a pixel lower than the one before it.
- **Long MIDI files make projects that open again.** A MIDI file of more than 1024 bars imported and saved, but the project could not be opened afterwards. It now goes on in further patterns, and projects saved that way before open again with all their notes. Thanks to PopcornPanda (GitHub #107).
- **MIDI export plays what the song plays.** It wrote only the first pass of a looping pattern clip, and it wrote muted notes. It now writes every repeat, leaves muted notes out, and follows a clip's own transpose, velocity, delay and quantise. Thanks to PopcornPanda (GitHub #107).
- **DAWproject import keeps every audio file.** Two files of the same name, in one project or from an earlier import, overwrote each other. Each now keeps its own, and a file that is already there with the same sound is used again. Thanks to PopcornPanda (GitHub #107).
- **On Windows, one plugin that is late holds up the song less.** When a plugin in its own process did not finish a block in time, Gridline waited for it a millisecond or two longer than planned, which could make everything drop out at small buffer sizes. The wait is exact now, so normally only that plugin is silent for the block.
- **Quitting with plugins loaded no longer ends in an error on Linux.** Gridline could abort while closing with PipeWire's JACK, or when a bridged Windows plugin's own process had already ended. Thanks to PopcornPanda (GitHub #108).
- **Right size on native Wayland with the SDL compatibility library.** The interface came out small on a scaled display (Fedora, Arch and others). It now follows the display's scale. Thanks to PopcornPanda (GitHub #105).
- **The small buttons over the Playlist's track headers.** The one for fade and volume handles had a line under its icon that looked like an underline. It is gone, a lit button has the soft tint of the toolbar's, and every icon stands in the middle of its button.
- **Crisp on/off buttons in the Mixer.** The on/off button of a mixer track and of each effect had a blurred green outline and an icon half a pixel off. It has the soft green tint without an outline now, and its icon stands exactly in the middle. The Device chain and the Master panel use the same button.
- **A command from the command palette runs while a dialog is open.** With a dialog's text field active (Rename, for example), some commands chosen in the command palette did nothing, without a word.
- **Notes that wait for a hibernating channel.** Press Play and a hibernating channel wakes; notes that start before its instrument has loaded wait for it. In a song from a module file such a note could read memory that was no longer its own if the song changed meanwhile, and crash Gridline; and in any song a waiting note could start by itself after **Stop**.
- **The top bar by keyboard.** With the keyboard focus on the top bar, Enter and Space did nothing there: Play, the File menu and all else in it can now be pressed.
- **No empty stops with Tab.** With keyboard focus on, Tab also stopped on whole toolbars and panels, where no key did anything. It now goes from control to control. Tab and the arrows also reach what is scrolled out of a panel (patterns in the Playlist's picker, Mixer tracks) and scroll it into view; Ctrl+F6 goes on to the next pane from any of them. In the Master chain the preset list, the target and the five effects are read by their names.
- **Tab in Plasma, the Stage, Scribe and the Tracker.** With keyboard focus on, Tab moved the focus and also did what the view uses it for: Plasma went to its other view (and Tab began again at the window's title bar, so none of its controls could be reached), the round Stage and the Tracker's pattern to the next track, Scribe to the next note, the Tracker's Instrument editor to the other envelope, and Studio's zone keys to the last zone. Tab now only moves the focus. Without keyboard focus these views use Tab as before.
- **Keyboard focus in smaller plugin editors.** When a plugin's editor is drawn smaller to fit its window or a card of the Device chain, the focus ring stood beside the control, and screen readers were told the wrong places. Both now follow what you see, Tab scrolls to what is below the edge, a gap stays between the ring and a knob's value ring, and small rings are round at 200 %.
- **The Performance list stands still under the keyboard.** The list of what costs most is sorted anew every half second. With the keyboard focus on a row, the focus was lost or went to another device, and Enter could open the wrong one. The focus now stays on its device, and the order stands still while a row has the focus. A screen reader also hears where each effect sits.
- **Tab leaves a field of several lines.** In Project info and Save as template, Tab stayed on the comments or the description for good, so what comes after it (Save among it) could only be reached backwards. It now goes on.
- **A dialog that saves a file takes the name at once.** Opened by keyboard it had the focus on Back, and a typed name went nowhere. It now starts in the file's name.
- **A crash report left open sleeps.** The window that says Gridline stopped unexpectedly drew without a pause where the graphics driver does not wait for the display, and kept a processor core or two busy until it was answered. It now draws only when something happens. It can also be used without a mouse: Tab, Space and Enter for its buttons, Esc to close it.
- **The setup wizard and the guided tour by keyboard.** Tab did nothing in either. The wizard now takes the focus on the layout in use, keeps it until it closes and gives it back. The tour takes it on Next and keeps it from step to step; Ctrl+F6 goes to the window a step talks about and back. A screen reader hears each window's title, the step and what the card says. The question about an empty song before the tour works the same way.
- **Saving a preset leaves A and B in view.** The pop-up of the Save button in a plugin's header opened at the pointer and covered the A | B buttons. It now hangs from its button, just below the row.
- **Pop-ups keep the keyboard.** With a pop-up or a list open from the keyboard, Tab went on to the controls behind it, closing it with Esc could end the keyboard focus, and a screen reader stayed on the button. Now the focus is on the field or row you are in, Tab stays inside, and Esc gives the focus back to the control that opened it.
- **Switched-off controls stay as they are.** With the keyboard focus on a switched-off field, knob, slider, list or box, the arrow keys, Home, End, Enter, Space and typed numbers could still change it (a port number in Settings, for example), and so could a screen reader. Nothing changes them now while they are off.
- **Braid cards no longer cover each other.** A card dropped where another one stands used to lie on top of it, and the card below could not be seen or reached. An effect now takes that effect's place in the sound; where that is not possible, the card goes back. A song saved with cards on top of each other shows them all, one below the other.
- **The preset list's search field shows its hint whole.** In a plugin window with a narrow preset button, "Search presets" was cut off at the right. The list is now at least as wide as the hint needs, with the same margin on both sides.
- **Linux: a tooltip or menu over an installed plugin hides only what it covers.** While something of Gridline's lay over a plugin's interface inside Gridline, the whole interface disappeared until it was gone. Now only the covered part is cut out, and clicks there reach Gridline. (On a screen without X11's shape extension it hides as before.)
- **Pattern automation goes with an effect to another track.** Moving an effect to another mixer track, or putting one in above others, left the pattern automation of the moved effects on their old slots: it was lost, or turned another effect. It now goes along, as automation clips and MIDI links already did, and so do Front panel knobs. A copied effect starts without automation, links and knobs; the original keeps its own. Songs saved with such a mix-up open as they were saved. In a shared session, a move made on an older Gridline still leaves the automation behind.
- **The rack's automation lanes stay with their effect.** A lane that the channel rack keeps for an effect on a mixer track pointed at whatever effect came to that slot when the effect was moved. It now follows the effect, on its track and to another one.
- **A Front panel knob goes when its effect goes.** Removing or replacing an effect, or clearing, pasting or loading a whole chain, could leave its Front panel knob turning another effect of the same kind on that track. The knob is removed with its effect now; undo brings both back.
- **An effect chain dropped from the browser clears the Smart Controls of the effects it replaces**, as loading one from the menu already did.
- **A Front panel knob stays with its effect.** Moving an effect along its track, with another effect of the same kind on it, could leave its Front panel knob turning the other one. The knob and the card's place in Braid now go with the effect.
- **A crash copy waits until you answer.** The start's clean-up deleted recovery copies older than 30 days even when Gridline had never offered them, so starting it again a month after a crash left nothing to recover. A copy (with its recording and its report) now stays until you open or discard it, and goes 30 days after that.
- **"Restart" in the crash window keeps the report.** The Gridline that started again could still find the report marked as "on screen" and leave it out, so the recovery copy was only offered one start later. The mark now goes before the restart.
- **After a crash, back into the shared project.** The first button of the crash window, **Force restart** and the page for a failing interface now open the shared project again, with its session. They used to open a separate recovery copy. Changes the others don't have yet are kept and sent later. If the project's folder is gone, your last local copy opens and a card says so. A recovery copy no longer shows its internal file name.
- **Notification cards show their last word.** A card exactly as wide as its text could lose the end of the line.
- **Plasma: names stand level with their fields.** On the Links, Setup, Patch and Library pages many names sat 1 to 3 pixels lower than the field, switch or button they belong to. They now share one line.
- **Plasma: small repairs on Links, Setup, Patch and Library.** A macro without a name of its own no longer says "Macro 1 Macro 1", a factory sound says "Factory" once, the twelve Compatibility fields have one width, the words over an empty preview are clear of its grid, the "Moved by" card has room under its last line, the names and grey words in the Patch blocks stand on one line at every zoom, and the three dots on two buttons are the app's icon, with a name for screen readers.
- **Recovering a project after a crash can no longer lose it.** Gridline deleted the recovery copy as soon as it began to open it. If Gridline crashed again while the project loaded, or you pressed Cancel, the unsaved work was gone. The copy now stays until the recovered project is saved, and the next start offers it again if it did not open. The view (song position, selection, windows) comes back every time.
- **The piano roll's selected notes are the ones that render.** On a channel with both rack steps and piano roll notes, "Render selected notes" rendered other notes than the ones selected, and "Replace in place" or muting the source then removed or muted those (undo brought them back). Selected rack steps now render too. The same mix-up is gone from undo and redo, and from note references in chat and links. The selection also stays on its notes when a rack step, a collaborator or an assistant adds or removes a note before them.
- **Notes selected in several channels stay selected.** When a collaborator or an assistant changed a channel you edit beside the main one, the selection there could move to other notes, and Delete removed those. Undo and redo now also bring back the selection in every edited channel.
- **Freq Shifter no longer runs away with much feedback.** On its Legacy engine, a feedback from about 70 % made the sound louder and louder until Gridline cut it off. It now stays at a level. Songs whose sound did not run away keep it; only a feedback louder than +12 dB is held back.
- **Slide no longer runs away with much feedback.** At some shifts, a feedback from about 80 % made the sound louder and louder until Gridline cut it off. It now stays at a level. Songs whose sound did not run away keep it; only a feedback louder than +12 dB is held back.
- **Tracer and Plasma's frequency shifter no longer run away with much feedback.** With Distortion set to Off, Tracer grew louder and louder at a feedback above 100%, and at some settings with diffusion and rate reduction from about 90%. The frequency shifter among Plasma's effects did the same at a high feedback with Delay Balance far to one side. Both now stay at a level. Songs whose sound did not run away keep it; only a feedback louder than +12 dB is held back.
- **A frequency shifter that shifts only one way.** Slide and the frequency shifter among Plasma's effects let a second, mirrored tone through: hard to hear in the lows, as loud as the wanted one at 6 kHz. One you add now is clean from 100 Hz to 10 kHz. Songs, projects and presets you saved before play exactly as they did; the 10 factory presets of Slide and Plasma's Frequency Shift FX are clean too when you load them.
- **Old presets in a new Crest, Slide or Plasma.** A preset file saved before one of these plugins got a newer sound law sounded different when loaded into a freshly added instance. It now sounds as it was saved.
- **Surround Ogg files play correctly.** 5.1 Ogg files used to play as noise, and 5.1 and 7.1 Ogg files put the centre speaker on the right side instead of the front right. Both now play their front left and right. Projects that use such files sound different.
- **More surround files play their front left and right.** 3.0, 5.0 and 6.1 Ogg files, and uncompressed CAF and AIFF files with one of three channel orders (layout tags 123 and 124 for 5.1, 127 for 7.1), used to play the centre speaker in place of a front one (tag 127: the centre and the wide left). They now play the front left and right. Projects that use such files sound different; every other file sounds as before.
- **On a Mac, 5.1 sounds from M4A, AAC and Apple Lossless files play their own front left and right.** The centre speaker used to play on the left and the front left on the right. Songs that already use such a file sound different on a Mac now, because the right speakers play. Mono and stereo files are unchanged.
- **Sharp text in the Tracker at 200%.** The title and some bold names and numbers were made at 100% and stretched; they are now made at the window's own size.
- **Track Receipt shares file names, never folders.** Ticks, parts, songs and fees entered for a file were kept with its full path, so others in a collab session could read the names of folders on your computer (in a zipped or collected project, only for a file counted on its own). They now go with the file itself, and stay with it when a project becomes collaborative (they were lost before).
- **Collab sessions share names, not folders.** A sample or cabinet folder that could not be copied into a session (it was missing), and project checkpoints, kept the full path of your computer in the shared project. The others now see the file's name; your own computer still knows where it was, and shares the file when it is back the next time you open the project. A checkpoint made in a session now finds its audio on every member's computer and in a saved copy.
- **Shared FL Studio imports keep their FL-only settings with whoever imported them.** What an FL Studio import keeps for an exact export (it names sample and plugin folders) went to everyone in the session. It now stays on the importing computer, whose FL export is as exact as before; the others' export is written from the song's own values, and the export window says so. What a session started before this version already sent stays with the people in it, and someone invited to such a session later gets it too: start a new session to avoid that.
- **Restoring a checkpoint keeps the FL-only settings of an imported project.** They were dropped, so an FL Studio export afterwards was no longer an exact copy.
- **Steam Deck Game mode: scrolling and typing.** The right stick now scrolls what is under the pointer, and Steam's on-screen keyboard opens when you choose a text field and closes when you leave it. Before, nothing scrolled and you had to open the keyboard by hand. Thanks to Renfeld for the report.
- **Clearer marks in the mixer and Track scopes.** Where a mixer strip is too narrow to show effect names, a bypassed effect's icon now has a line across it. In Track scopes the red triangle over a meter that passes 0 dB shows in full (the top edge cut it off), and each track number stands under the middle of its meter.
- **Halftone no longer crashes when you step through its curves.** Going from the last shaping curve round to the first articulator could close Gridline, and other steps between the two lists read the wrong memory for one frame. Alloy's curve card had the same mistake.
- **AI assistants can change notes that have vibrato.** An assistant was given a note's vibrato, its program change and the exact timing of a recorded note, but could not write such a note back: Gridline refused it. It takes every property it gives now.
- **Envelope graphs keep one line width.** Where a stage takes no time (no hold, for example), the envelope's line swelled to twice its width, on the channel's **Envelope** page and in several plugins' envelope graphs. It is as thin there as everywhere else now.
- **Gridline as a plugin: a hosted plugin's window no longer ends your DAW.** This affected Gridline 0.6.0 to 0.7.9 loaded as a plugin in another program: closing the window of a plugin it hosts, closing Gridline's own window while one was open, or removing the hosted plugin (or loading another project) with its window open could end the whole program. Found and tested on Linux; macOS and Windows could have been affected too and got the same fix, not yet tested there. The Gridline program itself was not affected.
- **Braid's menu button shows its menu sign again.** It showed a question mark, because the interface's fonts have no such character; it is an icon now.
- **Shortened device and knob names no longer end in a question mark.** A long name with accents, or in Japanese, was cut in the middle of a letter in the Device chain, Braid and Clips; it now loses whole letters only.
- **3.0, 4.0 and 5.0 CAF and AIFF files, and 5.1 and 7.1 ones that list their speakers, play their front left and right.** Uncompressed files with the layout tags 114, 116, 119 or 120, and 5.1 and 7.1 files that give their order as a list of channel descriptions, used to play the centre speaker in place of a front one. Projects that use such files sound different.
- **WASAPI Exclusive plays surround projects on more than two outputs (Windows).** With surround on and 4, 6 or 8 output channels set in **Settings > Audio**, Exclusive mode opens that many; a device that refuses them plays stereo, and the status line says so. Stereo projects open two as before. Not yet tried on Windows hardware with a surround device.
- **Automation of a track's place round the stage takes the short way in patterns and live clips too.** Surround is new in 0.8.0, so no project made with a released version changes.
- **Fold to stereo stays with its song.** Two open songs that use the same 5.1 or 7.1 file, one folding it and one not, each play and export it their own way, also while the other is changed.
- **Menus and lists by keyboard.** With control focus on (Ctrl+F6), a menu, list or drop-down opened with Enter now takes the arrow keys, Tab and Enter itself, Esc closes only the menu, and the focus returns to the button it came from. Pages with a scroll bar are walked in reading order again, and power switches tell a screen reader whether they are on.
- **Menus open below their button.** The menu button of the Playlist, Mixer, Channel rack, Piano roll and the other editors opened its menu at the pointer, over the toolbar. It now hangs from the button, and opens above it when there is no room below. With too little room on both sides it takes the larger one and scrolls, so it no longer covers its button in a low window.
- **The Device chain's list of effects shows whole icons and rows.** The list behind **+ Add effect** cut its icons at the left edge and its last row through the text, and covered its button. Icons and rows are whole now, and the list opens beside the button.
- **Icons in the plugin lists stand level with their names.** In the lists for choosing or adding a plugin they stood a pixel too high; the favourite star too.
- **A note effect's own window stays with its effect.** With several of the same kind, removing an earlier one made the window show another one.
- **No hanging note when a Colour Router is removed while a key is held.** The note it had sent to another channel went on.
- **No hanging note when the first note effect is added while a key is held.** The key's note went on after the key was let go.
- **Sharp peaks in graphs keep their shape.** Where a graph's line turned back sharply it got thin and a spike stood over the tip, in 26 of the built-in plugins (**Clap**, **Flanger**, **Multisampler** and **Clipper**, for example). The line now keeps its width and ends flat at the tip.
- **No more stops in builds with standard-library checks on.** A window, panel or popup too small for its content could hand a placement calculation crossed limits (the upper one below the lower), which builds with the C++ library's checks on (Fedora's and Arch's package flags with `_GLIBCXX_ASSERTIONS`, libc++ hardening on FreeBSD) turned into a stop, and other builds into content jumping between two edges. Such content now stays at its start edge. Packagers: building with these checks on is fine; the Fedora and FreeBSD CI jobs now build that way. Sound is unchanged. Pocket Synth's chorus did so too when the sound device changed to a lower rate; it now starts its line again.
- **Plasma's expression timbre is the same at every Quality.** With a key's timbre (MPE or per-note expression) set to Brightness, raising Quality made the brightening weaker and slower, because its smoothing and shelf were worked out at the base rate and then run at the oversampled one. They now follow the rate the voice really runs at, so a Draft and a High patch brighten alike.
- **Plasma: chosen buttons, tabs, tiles and rows look the same everywhere.** Each is one soft tint with lit text, without a coloured outline.
- **Hex Synth: both LFOs in one colour.** LFO 2 now has the purple of LFO 1 and of the card they share.
- **Plasma's Effects tab opens the Effects page from the Filters page too.** With the Filters page open, it led to an older effects page.
- **Plasma's Effects page has every tool again.** Some worked only on an older page that no tab opens. A splitter now has a button for each band that puts an effect into it, a lane's **...** menu copies, pastes or empties the lane and holds its switch (which has no room at the bottom of a small window), and an Impulse space shows the name of its loaded file. The menus open under their button and no longer cover it. The small output meter of each single effect is gone.
- **Plasma: even margins.** Card heads have room above their switches and buttons, tick boxes and button names sit on one line, the Arpeggiator page's switch says what it switches, and Key and touch uses the page's whole width.
- **Plasma: "Serial" in a filter's menu tells the truth.** With the two filters in series, the menu row showed them as not in series, and choosing it changed another setting. It now shows and changes where Filter 1 really goes.
- **Alloy's predelay no longer clicks when it moves.** Turning or automating Alloy's reverb predelay jumped between delay taps and clicked. It now glides from one tap to the next over 20 ms; a predelay that stays put sounds exactly as before.
- **Drawing a stepped envelope draws every step.** In Step mode, a fast drag across an envelope or curve graph (volume and time slots, filter envelopes, shaper curves) skipped the cells the pointer jumped over. Every cell between the last one and the pointer is now set, on the line between them.
- **Audio clips exported to FL keep their pitch with a moved root key.** An audio clip whose Sampler channel has a root key other than C5, or a fine tune, played at the wrong pitch after File > Export > FL Studio project. The root key and fine tune now go into the clip's pitch.
- **Readable octave labels on plugin keyboards.** The C2, C3, … labels on the audition keyboards of Lattice, Warm Trio, Twin VA, FM Duo and the others were almost invisible on the dark keys; they now read clearly. In Light, the old Turntable FX tonearm stands out from the record again.
- **Light theme: knob tracks show again.** In Light the ring a knob turns along was almost white on white cards, so a knob at 0 % looked the same as one in the middle. The ring now stands out from the card.
- **Sampler and Loupe fit small screens.** At 1280 x 720 the Sampler's Audio clip window and Loupe ran under the status bar and cut off their bottom controls. They now fit above it like the other plugin windows.
- **The FL Studio export report shows every word.** Long file names, plugin names and notes wrap onto more lines instead of ending in dots, and the report now also counts Scribe channels and clips that take their key from the song.
- **Notes: a change from the toolbar is saved at once.** Bold, a list or a highlight picked in the Notes toolbar showed on screen but was only saved after the next key press.
- **Stop always shows the set position.** With "Stop returns to the set position" on, the playhead now always moves back to the set position when you press Stop. Before, now and then it stayed where playback had stopped, though the next Play still started from the set position.
- **A damaged settings file is no longer lost.** If settings.json cannot be read, Gridline starts with default settings, keeps the old file next to it as settings.json.damaged-<date and time>, and says so once. Before, the file was quietly replaced by the defaults when you quit.
- **Settings from a newer Gridline are no longer lost.** If settings.json was written by a newer version, this version starts with default settings, keeps the file next to it as settings.json.newer-<date and time>, and says so once. Before, the newer file was quietly replaced by the defaults when you quit.
- **Sampler, Granular and EQ hints are easier to read in Light.** In the Light theme, the empty sample hint in Sampler and Granular and the EQ's octave labels are easier to read.
- **Plugin interfaces that misbehave no longer take Gridline down (GitHub #46).** A VST3 interface that asks for a new size from inside its own resize no longer makes Gridline call it back endlessly (a crash); the new size waits for the next frame. A VST3 plugin that keeps its window frame and asks it for a size after its window closed no longer reaches the closed window. Sizes no window can have (0, negative, or hundreds of thousands of pixels) are refused or limited, and a plugin window never grows past the display it is on (an interface that asked for a slightly bigger size every frame made a window so large that Gridline slowed to a crawl). Edits from an interface with no real value (NaN, infinity) are ignored and out-of-range ones are clamped, so the song and the audio never take them. A CLAP interface that says it closed itself now closes its window, and it opens again afterwards.
- **Plasma's Phrases page text fits.** In the left column the macro switch label no longer runs into the note grid's snap field (it now reads Macro lanes) and Transpose is no longer cut by its value field; the piano keys' octave labels are no longer cut by the next key, and with Fold on a black key's note name sits on the black key (or, when many keys make the rows short, beside it on the white part), readable in Dark and Light. The page is also evenly aligned: the left column's settings sit on one row spacing with equally tall fields, the x3 / x1.5 buttons and By velocity line up with the fields above them, the trigger buttons' words keep clear of their edges, Record's word is centred with its dot, and the snap value shares the ruler numbers' baseline. In the Effects list, Frequency shift stays inside its tile.
- **Braid moves a device across the dashed line.** Dragging a card from the channel side to the mixer track side (or back) now moves the device there, with its settings and Front panel knobs, as one undo step. Before, the card was only drawn on the other side while its sound still ran where it was. Where a device can't move (an instrument, a track other channels share, an automated device), the drag says why and the card stays where it was.
- **The Playlist zooms out to the whole song.** Ctrl+scroll, the zoom slider, the zoom keys and Zoom to fit stopped at about 100 bars across the view, so a longer song could never be seen whole. The zoom now goes out until the whole song fits, with some room after its end; short songs zoom as before.
- **No more "graphics driver reset" crash from a plugin's interface.** A plugin interface with its own OpenGL drawing could leave its drawing context active in Gridline's place; on macOS Gridline took that for a lost display, rebuilt it, and after four times within a minute ended with a graphics crash report. Gridline now notices that another context is active and makes its own active again. A report written after real repeated losses says so.
- **Typing in a plugin's own text fields inside Gridline works on Windows.** When an installed plugin's interface is shown inside a Gridline window, a click in one of its text fields (a preset name, a value box) now keeps the keyboard there, so the typing reaches the plugin instead of Gridline's shortcuts.
- **A plugin inside a Junction opens its own interface.** Open interface on an installed plugin inside a Junction (from its module's menu, a double click, the panel button or a Braid card) did nothing while plugin interfaces open inside Gridline. It now opens the plugin's own interface in a window of its own, without the button that puts a window inside Gridline (there is no place for it there). Thanks to PopcornPanda (GitHub #106).
- **User presets of installed plugins are saved and listed on every system.** On Windows, saving a user preset from an installed plugin's header did not work, so the preset list showed only Default. Presets of Audio Units and LV2 plugins were saved but did not show under the plugin in the browser. Each plugin's presets now go in a folder whose name works on every system, and presets saved before are still listed.
- **The mouse behaves after using an installed plugin.** A click on Gridline whose release went to a plugin's own interface no longer leaves the button held (which dragged whatever was clicked as the mouse moved). Clicks made while a plugin takes long to open or close its interface are ignored instead of landing afterwards on whatever is under them (closing a plugin could add a pattern); the log names the plugin and how long it took. On Windows, a plugin that changes the display scaling mode of Gridline's interface no longer leaves the pointer out of line with what it points at.
- **Installed plugins show their own interface in the Device chain.** An installed plugin whose interface was taller than the Device chain panel (or taller than 520 pixels) showed only a small "panel too short" card. Its own interface now always shows inside its card: a tall one sits at the top and the card scrolls (a slim scrollbar, or the wheel over the card's edge), and a resizable one takes the panel's height.
- **A closed Playlist stays closed.** In Studio, the Playlist no longer opens again when you switch to another workspace and back. A workspace with every window closed still opens the Playlist.
- **Clicks work again on X11 with the SDL compatibility library.** On some Linux systems (an X11 or XWayland session where SDL 2 is provided by the SDL 3 compatibility library), Gridline's window ignored every mouse click. Trackpad pinch support no longer replaces the window's input events, and it is set up only when trackpad gestures are turned on in Settings.
- **The crash report from the last session can always be closed.** When the window was smaller than the report (a small screen, or a window manager that resizes the window), its buttons could end up outside the window and nothing could be clicked. The report now always fits inside the window, Escape closes it, and Enter closes it when Close is its only button.
- **Downloaded plugins open on more Linux systems.** Built on some systems, a plugin of the Gridline Suite asked for a graphics library that many desktops do not have (libOpenGL) and could not be opened there. The program and every plugin now use the one every desktop has (libGL).
- **Installing without the plugin suites.** `cmake --install` after building only the programs failed on the missing plugin suites and left empty plugin folders. It now installs the programs and leaves no empty folders, whether the suites were built or not: the install carries no plugins for other programs at all. To use Gridline's plugins in another music program (on Linux and FreeBSD too), tick them in Gridline under Settings > Files > Plugins for other programs; Gridline downloads each one as its own file into your plug-in folders.
- **Braid can remove the devices it routed.** A device Braid connected for you (such as a bus send) can be removed from the Braid view again, instead of asking you to go to the Row view.
- **The Device chain's add buttons in an empty slot work.** The large Add effect and Junction buttons in an empty insert slot ignored clicks; they now add as the small buttons do.
- **Making a clip grid no longer changes the song.** In 0.7.9, **Make a clip grid from this song** in the Pads (Studio and the Tracker) put the grid's clips at the start of the Playlist and moved the song after them. The grid now stays in the Pads in every layout: the Playlist shows the same clips in the same places, bar 1 is the song's first bar, the loop, markers, chords and Project End stay with the music, and playing and exporting the song (MIDI too) leave the grid out. Undo takes it back in one step, and collaborators get the same. A song changed by 0.7.9 looks right again in the Tracker; in Studio, **Live area > Show it in the playlist** hides the grid, and the new **Remove the clip grid** (in the Pads' **More** menu, on a scene's menu in the Tracker, and under **Live area** in the Playlist) gives the song back exactly as it was before the grid. Everything else that reads song positions now counts from the song's start too: the position displays and event list, DAWproject and chord track exports, MIDI files imported into the song, project scripts and MCP. See [docs/pads.md](docs/pads.md#no-clip-grid-yet).
- **No more lost plugin automation in busy blocks.** When more parameter changes arrived in one block than an installed plugin's list could take (over 2048, for example an instrument with thousands of parameters all moving at once), the rest were dropped and the plugin kept old values for good. They now reach the plugin with the next block, in order. A change a plugin takes in no block at all is counted, and **View > Performance > Plugins** shows it ("Refused 1 parameter change: it was lost").
- **A plugin helper from another version of Gridline closes cleanly.** It no longer leaves memory behind when it refuses to start.
- **The render sheet's preview no longer draws its captions over the wave.** "PREVIEW" and the tail's length have a line of their own above the waveform.
- **The render sheet's Format dropdowns show their values whole.** "44.1 kHz" and "32 bit float" ran into the dropdown arrow; both dropdowns are now as wide as their widest value.
- **A stereo render no longer says "mono".** A stereo file whose two sides are identical (for example the render of an instrument that plays in the middle) is kept in memory as one copy, and the clip editor, the sampler and the Tracker called it "mono". They now say **stereo**, and the clip editor's header adds **(both sides identical)**. The file itself was always stereo.
- **Instruments that play in mono are named.** An installed plugin whose output is one channel (a mono AU or VST3 part, for example) now says **Mono output: both sides play the same** in **View > Performance > Plugins** (and `"outputChannels": 1` in the report's JSON), and a render of it says which instruments play in mono. Before, its stereo render with identical sides gave no hint why.
- **DCO Synth and Kerf show their switch names whole.** DCO Synth's LFO 2 Free | Key switch showed "Fr…" and the arpeggiator's Classic switch "Clas…": the switch now spans the LFO 2 card, with the shape menu under Sync and Retrig, and the arpeggiator's Sync and Classic are two switch buttons. Kerf's Playback switches are as wide as their names need.
- **Rendering mixer tracks needs less memory.** A render through the mixer loaded a second copy of every installed instrument in the song, even those it cannot hear. It now leaves out the ones it cannot hear when they add no delay and nothing else needs them; the sound is the same.
- **Closing the render sheet frees its preview.** The preview's audio stayed in memory until the next preview.
- **Renders to audio have the sample rate your sound device runs at.** **Render to audio** and **Render clip to audio** used the rate chosen in Settings, also when the device ran at another one (192 kHz, for example, or shared audio on Windows), so the file was made at a rate the song was not playing at. Files made from now on can therefore have another rate than before; clips keep their length and place. A rate you chose and had remembered still wins, and the Format dropdown's hint says which rate is used and why. Files made with **Export** keep the rate chosen there.
- **Playing for a while no longer slows the interface.** With each note you played, Gridline worked out again how many notes **Capture** would take and at about which tempo, for a tooltip nobody was looking at. It now does so only while the tooltip or Capture's options are shown.
- **Switching to a sound device with a lower rate no longer crashes.** With a Reverb in the project, a change to a sound device that runs at a lower rate (a headset whose microphone turns on, another output) could damage memory and close Gridline. Every built-in instrument and effect is now tested through such changes.
- **Band Delay and Pocket FX play at low device rates.** With a sound device at 22 kHz or below, five Band Delay presets and Pocket FX's Wide stereo put out invalid sound. They play now; at 44.1 kHz and above nothing changes.
- **Cut groups now also stop installed plugins.** A channel with an installed plugin that is cut by another (**Cut by** in the channel's settings) now falls silent within 4 ms, as Gridline's drums and samplers do (its synths play their release); before, its notes were only let go and rang on. The next note plays as usual, and reverbs and delays after the plugin ring on. This changes how some songs sound: those where a cut group cuts a channel with an installed plugin. That plugin's notes no longer ring on after the cut. All other songs sound the same. Thanks to 990x.
- **Gridline's CLAP instruments obey a choke.** When a CLAP host chokes notes of Gridline or a Gridline Suite plugin, one key or all of them, they are silent within 4 ms, also one-shot sounds and long releases; before, a choke for one key only let its note go and one for all keys did nothing. A note-off for all keys lets them all go. Thanks to 990x.
- **A render follows your sound device until you pick a rate.** If the sound device changed while the Render sheet was open, the sheet kept the old rate. It now follows the device as long as you have not picked a rate yourself, and a rate you picked stays. With no sound device open, the sheet takes the rate from Settings and says so.
- **Capture's button no longer slows the picture while you play.** With its tooltip or options open, Gridline worked out what a capture would take again for every note, about half a second each time after thousands of notes. It now waits for a short pause in your playing and does it in the background. What a capture takes is unchanged.
- **User presets of installed plugins hold what you hear.** Saving a user preset from an installed plugin's header, and the A/B compare, used the last state the plugin had reported; a change it does not report (a sample loaded or a page switched in its own window) was missing. Gridline now asks the plugin for its state first. Saving a preset to a file could also set the plugin back to an older state with your next edit; it no longer does.
- **Tabs look like the lit buttons.** The shown tab has the same soft tint and no orange bar. High contrast keeps the bar.
- **Scrollbars can be seen in Light.** The one above and beside the Playlist, the Piano roll and the Automation editor had almost its track's colour. The marks of notes and clips on it are darker.
- **Section boxes end cleanly.** Their lower line was blurred and stood out at the corner.
- **Tracker: the current row of a list can be seen in Light.** In the Browser, the pattern list, the Song page and the other lists it had almost the list's own colour.
- **Locked playlist tracks keep their clips.** Delete, Cut, Mute, Loop, Reverse, stretching, chopping, the audio tools, Insert space, Delete space and more changed the clips of a locked track. They now leave them as they are and say which track is locked; with other clips selected too, those still change. In the clip menu and the Audio clip window everything that would change the clip is greyed out. The clip's name, its take lanes, its files and the notes of its pattern stay within reach. Recording onto a locked track no longer cuts its clips: the take goes to the nearest free track below, or to a new one, and Gridline says so. Loop layers recorded over a locked pad go into one new clip that plays along. A pattern, channel or automation clip cannot be deleted while a locked track of any arrangement uses it. Recorded automation was lost when the free track Gridline picked for it was locked; it now goes to the next free track that is not locked. Rendered clips, stems, imported files and clips sent from Loupe or a drum pattern do the same. "Replace the pattern's clips" leaves the clips of a locked track and names it, and no command says it is done after a locked track refused it. An assistant (MCP) gets an error and has to unlock the track first.
- **A track muted while it records after its effects records silence.** Muting it, or soloing another track, wrote the last bit of sound again and again into the recording.
- **A short recording that no longer fits on the disk is reported.** When the disk filled up with the last few kilobytes of a file, Gridline called it saved.
- **Chords in a clip that is cut off on its left side.** The piano roll's chord tones, chord snap and note names, the melody card and the chord tools read the chords too late by the part that was cut off.
- **Fit to chords keeps your notes selected.** When a moved note landed beside another one, the selection jumped to the wrong note.
- **One marker per location number.** A project with the same number on two markers keeps it on the first, and the FL Studio export report says how many locations could only be written as plain markers.
- **Joining someone no longer fails because of a port in use.** A join, or an invite, picks a UDP port at random. When another program was using that port, Gridline tried the same one again and again and never connected; the same happened with a **UDP port** set in Settings > Collaboration that was in use. It takes another port now.
- **A file path that arrives in a shared session is no longer opened or shared.** This affected Gridline 0.7.9: a path in a shared project that led out of its folder was treated as a file of yours. It now shows as a missing file by its name, and only sounds, sample banks and maps and pictures join a shared project. If a project from an earlier version shows a file as missing after this update, find it once with **File > Locate missing samples...** and everyone has it again.
- **AI assistants can no longer give a plugin a file outside the allowed folders.** With **Allow assistants to change the project and write files** on, an assistant connected over MCP could set a plugin's own data to any file on the computer, and an export with its sounds then copied that file into the project's folder. Files must now lie in the project's folder, the export folder or a folder of the browser's library, as with sounds an assistant loads; files the project already uses still work. Settings that hold a folder or file can only be changed by you.
- **The Stage's level keys work from the command palette and with any key.** "Level of the selected tracks up" and "down" only ran while Alt was held, so their palette rows and keys chosen without Alt did nothing. In the Tracker, the palette's Stage rows now also work from the Mix page: they open the Stage.
- **Plasma's Play and Seq knobs reset and move as every other knob.** Ctrl+click (Cmd+click) puts them back on their default, as their hint says, and a slow drag now moves Rate, Octaves, Start step and Repeats, which only a fast one did.
- **The command palette greys what the layout can't do.** 42 Studio commands (the playlist's tools and zooms, the mixer's stem renders) did nothing when picked in the Tracker, and 13 Tracker ones did nothing in Studio. They are now grey and say which layout they work in. Every grey row also keeps the name of its window before the reason, as several editors have commands of the same name.
- **The command palette tells help topics of the same name apart, and shows whole names.** Help rows say which editor a command belongs to, and which engine a control of a two-engine plugin is for. In a narrow window a row shows its whole name and shortens the place, step by step. Only whole matched parts of a name light up.
- **Shorter command names.** 15 names that did not fit a narrow window are short now ("Chord stamp", "Insert space", "Warp mode"), and the Notes page's commands no longer repeat where they belong. The old words still find them. The Playlist's on / off commands show a tick while they are on.
- **"Fits this song" in the browser filters.** It compares sounds with the open song's key, chords and tempo at the playhead for as long as it is on (before, it let every sound through), and says "tempo only" where the song has no key or chords.
- **An audio clip dropped on the channel rack keeps its volume, pan, fades and mixer track.** The new Sampler takes the clip's own gain and pan together with those of the channel it played through, its fades, and plays through the same mixer track; before, only the clip's part of the file, reverse, pitch and stretch came along. Channels made by earlier drops stay as they are.
- **A Note Script knob resets to the script's own default.** Ctrl+click, double-click and the knob's menu put it back on the value its knob line names, not on the middle of its range.
- **AI assistants can no longer write an installed plugin's own data.** Only that plugin can read the block, so it could have named any file on the computer. Over MCP an assistant can still set the plugin's parameters, load its presets and copy its state from another place in the project.
- **AI assistants can no longer restart Gridline or switch on what listens to you.** Over MCP an assistant could choose **Restart in safe mode**, which closes Gridline, and switch on **Keep the last minutes of audio** and **Listen to what I play** through the menus. Only you can do these now; an assistant may still switch listening off.
- **Surround and locations set by an AI assistant.** Turning on 5.1 or 7.1 over MCP now places the tracks from their pan, as the Surround switch does (they stayed unplaced), and a location number given to another marker moves there instead of being on two markers.
- **A minus sign shows at every interface size.** At 125 % and other uneven sizes the "-" before a number could disappear.
- **No light line under a window's title bar.** Above 100 %, what lay behind a floating window showed through as a thin line there.
- **Chord progression: nothing is covered in the Performance box.** Each slider has room for its number and its name, and all of them stay inside the box.
- **Installing Gridline's plugins leaves other files alone, and says so.** When a file Gridline did not put there has the name of one of its plugins, it is kept with `.gridline-old` added to its name. **Settings > Files** now names these files, and a button beside them opens their folder. If the list of installed plugins is damaged, Settings says "not known" instead of "none installed" and names the plugins it cannot vouch for; nothing is removed. A plugin you deleted by hand is no longer downloaded again, and you can untick plugins without an internet connection.
- **A failed plugin install puts the old file back.** When a new plugin file cannot be put in place, the plugin that was there before is back under its own name. The suites' own installers do the same. Tested on Linux; the macOS installer script was only tried on Linux, and the Windows installer has not been run yet.
- **Export: Enter in a field starts no export.** Typing the file name, the folder or a number and pressing Enter kept it and started the export at once. Enter in the window itself still exports.
- **Joined buttons have no dead spot.** In a row of joined choices, a click exactly between two of them did nothing. It now picks one of the two.
- **Tracks put in above no longer mix up what belongs to which track.** When a playlist track was inserted or deleted, by you, by undo or by a collaborator, the selected tracks and a launched clip kept their old numbers: the selection sat one track off, and the launched clip fell silent. In a shared session everybody's own row heights, folds and open lanes moved to the wrong tracks too. They all follow their track now.
- **Recording into a clip slot in Pads.** The record button of an empty slot lit up, but the new clip did not play, no notes went in, and the light stayed on after Stop. The clip now plays, takes your notes or your audio input, grows by whole bars and ends with Stop, with another clip on the track or when Pads closes; one undo takes the whole recording back.
- **A track the clip grid has taken stays taken when tracks move.** When clips were launched or stopped over the arrangement and a playlist track was then put in, deleted or moved above them, a silent track's arrangement could come back and another track fell silent (0.7.9 does this too). That, the selected slot, tracks armed for MIDI in the grid and a recording in progress now go with their tracks. Deleting a track while it records finishes the recording first, so undo brings back both. When someone else in a shared song deletes it, the audio recorded so far goes to a new track.
- **A long recording stays protected on Windows.** The safety copy of a running recording stopped at 2 GB, about an hour and a half of stereo. It goes on to 4 GB now, the most a WAV file holds, and a copy that large is read back after a crash.
- **A recording whose track is deleted meanwhile gets a track of its own.** The take of a Playlist recording went onto another track then, on top of the clips there. It is now on a new track at the end, and one undo takes back both.
- **Long WAV files need less memory while they load.** The file and its decoded sound were held side by side; it is read in pieces now, so loading needs little more than the sound itself (a 6 million frame stereo file: 48 MB at the peak, before 115 MB).
- **Band Splitter: silent bands can be told apart.** A band that is muted, or silent because another one is soloed, stands darker in the graph and without its colour, and its M and S buttons keep a thin outline.
- **F1 opens the right help while a tooltip shows.** F1 over a control whose tooltip shows now opens that control's help. Before, it opened the general help for that kind of control, such as "Icon button".
- **A tooltip no longer covers the help card.** With F1 pressed while a control's tooltip shows, the tooltip stayed on top of the help card and hid its title. It now gives way to the card.
- **A Gridline Suite plugin fills its window.** In a host, every plugin of Gridline Suite and Suite Mini left a narrow strip free at the right and bottom of its window and drew a frame of its own around itself. It now reaches every edge, without the frame. When a host does not give a plugin the size it asks for, the plugin still fits into the smaller window, but that size is no longer saved with the project, so it does not open small elsewhere.
- **A Gridline Suite plugin opens at the right size at once.** A host is now told each plugin's real size before the plugin is drawn. Before, it heard an estimate, then a request for a 16 x 16 window and sometimes other sizes on the way, so a window could shrink and grow as it opened, and a host that keeps the first size showed the plugin too small.
- **A Gridline Suite plugin's right-click menu shows only what works there.** In a host, a knob's menu of one plugin also offered automation clips, pattern events, the Front panel, controller links and Modulate. A single plugin has no playlist, patterns or controller inputs, and the host's project did not keep the modulation, so these rows are gone; the host automates and links the plugin's knobs. Gridline itself keeps them all.
- **Chater's knob menu shows all of every row.** With a pattern's name in it, the menu's right column (Enter, the default value, the arrows) and the end of the name were cut. The menu is now as wide as its longest row.
- **A zipped project survives a power cut.** The archive is now forced to the disk before it takes the old file's place, as a project file is, so afterwards you have the old one or the whole new one. The same goes for every other archive Gridline writes.
- **Revert in an unsaved project no longer brings in another song.** With no version of its own yet, **File > Revert to last version** replaced an unsaved project with the newest old backup named "Untitled", whichever song that was. It now says there is no earlier version; the old backups are still listed in Settings.
- **Exporting a DAWproject no longer freezes the window.** The export runs in the background with a progress window, and Cancel leaves the file that was there as it was. It also asks third-party plugins for their current settings first; changes made in a plugin's own window could be missing from the file before.
- **The open tab looks open in the Performance window.** The closed page had the darker face, so it looked chosen. The AI assistant's three levels are now one joined control, and long plugin names wrap in the Tracker's narrow panel instead of being cut.
- **Words no longer drawn over each other with a sound loaded.** In Seltmann's Sound panel, "Mono" and "Base" ran into the switches beside them. In Kerf, Convolver and Sampler, curves and lines ran through some words, and the last time on Kerf's ruler could be cut.
- **Crest no longer sends a loud burst after silence.** With **Master on whole input** and **Linear phase** (or **Older linear phase**) both on, the sound left Crest too early, about 35 ms with the usual setting, and for that moment it got the gain meant for silence: a very loud burst when the Mid curve lifts quiet sounds. The sound and its gain now arrive together. Songs that use both switches now play in time with the other tracks. So do songs with **Older linear phase** and both **Low** and **High** off, which played 2 ms early.
- **Step Bass: the sequence's name no longer gains a | with every edit**; names that have them are cleaned.
- **Names and numbers read in high contrast.** In both High contrast themes, the name on every Playlist clip is now black or white, whichever reads better on the clip's colour, also on muted and selected clips. In the Tracker, the notes and numbers of the current row read there too.
- **The Tracker's current row reads in Light.** The instrument and volume numbers on it were almost the colour of the row's brown bar. In Dark, the note in the cursor's box is easier to read.
- **Loupe: the small words beside its headings are whole.** At 100 % the last letter of "ready" and "selection" was cut.
- **Waveshaper's live level stays clear of the words.** The blue dot no longer covers the numbers at the
  pointer, and its line no longer runs through "UNITY (y = x)" at a low level.
- **Loop recording over a time selection: every take keeps its level.** Depending on where the end of the loop fell, each full pass faded out over almost its whole length, so a take picked later for the comp died away. Now only the short punch fade is at its end. The recorded sound was always whole: in a project recorded before, set the clip's fade out back to a short one.
- **A recording stays whole when the internet goes away.** With a collaborative project open and no internet, Gridline could stand still for 10 to 20 seconds at a time while it looked for its address servers, and a recording made meanwhile lost some seconds of sound. It no longer waits for them.
- **Settings keeps its size.** A size you give the Settings window stays when you close it, change the page or start Gridline again. The same goes for the other windows whose size you can change. Thanks to 7jrxt42BxFZo4iAnN4CX (GitHub #116).
- **The MIDI lamp in Settings is dark again when nothing arrives.** It was lit all the time. The lamp in the controller link box now blinks while it listens.
- **Plugins in their own process start after a crash too (Linux).** When Gridline was killed while such plugins ran, small blocks of memory stayed in use until the computer was restarted, and now and then a plugin failed to start with "cannot create shared memory". Now the plugin starts, and Gridline clears away what an earlier run left.
- **Samples of a project from another system are found beside it.** A project saved on Windows keeps paths like C:\Users\me\..., which name nothing on Linux and macOS, and the other way round. Gridline now looks for the files beside the project, in the folders of the same name.
- **A small archive that unpacks to gigabytes is refused.** Such a DAWproject file or preset bank filled the memory until Gridline closed. Now a message says that it is too large.
- **No lock while audio starts on NetBSD.** A processing thread that started late looked up a setting in the environment while a block was already being worked out. The setting is now read before the threads start.
- **Ticking samples in Track Receipt no longer closes Gridline.** In a project with very many samples the first tick in the list could close Gridline, and in any project the names after the changed row could be wrong for a moment. The same goes for what you type on the results page.
- **Cancel invite in the Tracker is safe.** On the Tracker's Collaboration page the button still read the invite after it was gone, which could close Gridline in rare cases.

## 0.7.9

### Added

- **Autox: a pitch corrector for voices.** A new effect (under Pitch in the plugin picker) that follows a singing voice and pulls it onto the nearest note of a key and scale (Chromatic by default, 18 scales), the notes you switch on, or the MIDI notes you hold. The editor is a pitch stage: Key, Scale and the **heard key** (the key of what was sung, with **Apply**), the note with how far off it was, note lanes you click to switch notes on, off or through, and the sung and tuned pitch over the last 2.5, 5 or 10 seconds (click to freeze). Two buttons in Autox's title band switch this Graph view to a **Needle** view, a dial that shows how far each note is from the one it is tuned to, from flat to sharp, with the in-tune zone shaded, the note in large type and a reading such as "sung +23 ct, tuned to A3"; under it, a three-octave piano around the voice range sets each note to tuned, off or passed through, just like the keys in the Graph view, with the same undo. Each Autox remembers its view in the project. Beside the pitch stage, **Speed**, **Humanize** and **Flex**; natural and added vibrato (with shape, onset, variation, and the level and formants moving with it); **Throat**, **Transpose** and **Mix**; per-note detune; **On** without a click and **Correction** to hear only what Autox changes. Three engines: **Live** with about 2 milliseconds of delay for singing through it, **Live HQ** (about 9 ms) which also keeps the voice's character while you sing, both staying on while recording with low-latency monitoring, and **Studio**, the most natural for recorded vocals, which also shifts a voice down by a fifth or an octave onto the note you asked for. Live HQ and Studio sing up to two **harmonies** (in the scale, on held MIDI notes, or as a double); every engine reports its latency so the track stays in time. Breaths and s, sh and t sounds come through at their own level without clicks, and an instance uses little processor time, so every vocal track can have one. Autox checks a voice's harmonics before it decides on a note, so it very rarely jumps an octave, and it keeps its note through vocal fry and creak. Ten presets. See [docs/plugins/autox.md](docs/plugins/autox.md).
- **The chord lane and the song key.** A chord lane under the ruler (in Studio, Smooth and the Clips arrangement) holds the song's chords: double-click it or press K to type them, drag to move or resize them, and click one for its root, quality, bass, extensions and alternatives. The song has a key track too, and key markers can be moved onto it. The **chord tool** offers the key's chords and borrowed ones, **Suggest** and **Listen**, and sends chords to the lane or takes them from it. **Read chords from the selected clips** fills the lane from what plays, **Melody...** writes a melody over the chords as ghost notes until you keep one, and Clips' notes editor can **Show chord tones** and **Snap to chord tones**. Clips shows chords on its scenes, the Tracker has a chord column, Smooth's score shows chord symbols, and the chord track exports as MIDI. Every change is one undo step and reaches collaborators. **View > Panels > Chord lane** shows or folds it.
- **Fit to chords.** In the piano roll, choose **Edit > Fit to chords...** (also in the Tracker's block menu and the command palette) to move the selected notes, or all of them, onto the song's chords: keep passing notes, nearest chord tone or follow the root. If the pattern also plays under other chords, Gridline asks whether to fit a copy for this place. It is one undo step.
- **The next chord.** In the last beat before a chord change, the chord lane, the piano roll's keyboard and the Tracker's chord column show the chord that comes next (**View > Chord lane > Show next chord**). A **+** after the last chord on the lane suggests three chords that could follow, each with a word on what it does.
- **More chord help in the piano roll.** With **Show chord tones** on, the keys of the chord carry a dot, and pointing at a note says what it is in the chord ("E4, the 3rd of C"). **Snap to chord tones** now also works on notes you move and on what you play on a MIDI keyboard while the song plays. The stamp menu has **Chord of the lane**.
- **Plugins follow the song's key and chords.** Autox and Plasma have **Key from** and can take the song's key; Autox can take its chords too. The arpeggiator's **Notes from**, the chord effect's **Lane chord** and Key Remap's **Key from** follow the chord lane or the song's key, and Scribe can take its key **From the song's key**. VST3 plugins that read chords get the lane's chord while the song plays (**Send song chords** in the plugin window's settings turns it off).
- **Pads: a performance view in every layout.** The Pads window is now a clip grid for playing a song live, Clips' own clip grid with its look, its launch keys, follow actions, selection, slot edits and drag and drop, with a rail beside it that shows what plays next. A crossfader fades the tracks on side A against the tracks on side B (each track's side is under its stop button), eight performance macros work across the whole song, and a clip can record up to 16 loop layers over itself, one per pass, which **Merge layers** turns into one recording. The controller ring shows which pads a controller reaches. With no clip grid yet, **Make a clip grid from this song** makes one. In Studio it opens as a tab beside the Playlist and the Piano roll, and you can drag it out to float or back into that area like any other window; a layout you saved keeps the place you gave it. In Smooth it fills the main area in place of the tracks: the control bar starts with Clips' own view button (the same icon, tooltip and shortcut), which switches between the arrangement and the Pads, the **Window** menu names the two views **Arrangement** and **Pads** with the one in front checked, and Smooth reopens on the one you used last. Clips shows it as a Perform rail beside its own grid and the Tracker as a Pads page of its own. The grid sizes its columns to fit the window, so whole columns fill it with no gap; with more tracks than fit, it scrolls one column at a time and a **+N tracks** button on the edge shows how many are out of view. Where the window is too narrow for the grid and the rail together, the rail folds into a **Grid | Performance** switch and the toolbar buttons that do not fit move into a **More** menu, so nothing wraps. A track with several mixer tracks (a drum pattern, say) shows a combined meter and a count. Every edit is one undo step and reaches collaborators, and the crossfader can be automated or linked to a controller.
- **ARA plugins edit audio clips.** With an installed VST3, CLAP or Audio Unit plugin that supports ARA 2, choose **Edit in ARA plug-in** on an audio clip (in every layout): the plugin reads the clip's audio and the song's tempo, bars and key, opens its own window with the clip selected, and the clip plays with its edits through the clip's gain, pan and fades, in exports too. The edits are saved with the project, can be undone and reach collaborators. **Print edits to audio** turns the clip into an audio clip of what the plugin plays, and **Remove** plays the clip's own audio again. A plugin set to run in the sandbox cannot edit clips, and when the plugin is missing the clip plays unedited and keeps its edits for later.
- **Note Script 2, with a code editor.** Note Script can now add notes, wait, hold notes for a length, answer note releases and run on the song grid. Blocks (`on note`, `on release`, `on start`, `every 1/16`), `if` and `else`, `repeat 4 as i`, `add(pitch, vel, delay = 1/8, length = 1/16)`, names kept between notes and with each sounding note, note names such as `C4`, note lengths such as `1/8.`, a `scale A minor` line with functions that snap, step and build chords in the scale, rhythm and random functions, and a `seed` line for randomness that repeats. Knob lines name a knob and give it a range (`knob a "Echoes" 0..4 = 2`), and there are five more knobs, d to h. Scripts written before keep playing exactly as they did. Everything runs within fixed limits on the audio thread, and the editor says when a limit is reached. A script that uses `rand()` makes the same choices each time playback or a render starts from the same place, so a render matches what you heard. The editor has line numbers, colours, every error marked on its line with a hint, completion and signatures for every name and function, templates on Tab, ten example scripts, and **Apply live**: a valid script runs as you pause typing, and while the text has an error the last valid script keeps playing. **Preview** shows the notes in and out, the ones just played or a short test phrase run with no sound. The editor also opens in its own window from the note processor row. See [docs/plugins/note-script.md](docs/plugins/note-script.md).
- **One Export audio window, and export marker areas.** Rendering a song, a selection, a pattern or marker areas now happens in one window. Four cards at the top choose what to export, and the rest is set out in three columns: what it covers and how it ends, how it splits and what the files are called, then the format, quality and processing. A line beside **Render** says how many files you will get, how long they are and in which format. The ending is in plain words (cut at the end, let sounds ring out, add a fixed tail of a few seconds, or fold the ring-out into the start), and it has a new choice, a fixed tail. File names are built from pieces (Project, Marker, Track, Number, Date and your own text) with an example under them. The folder shows on one line, and the whole path is in its tooltip. To keep several songs in one arrangement, put a marker at the start of each and choose **File > Export > Marker areas...** (in Clips **File > Other imports and exports > Export marker areas...**): the same window opens with the areas chosen and writes each stretch from one marker to the next as its own file. It lists the areas with their name, start and length, each with a tick box, and names the files by default from the project and the marker's name. Each area starts at time 0 with the tempo and automation it has in the song, keeps its tail without taking any of the next area's notes, and with stems on gets a folder of its own. Cancel keeps the areas already finished. See [docs/rendering.md](docs/rendering.md#the-export-audio-window) and [exporting marker areas](docs/rendering.md#exporting-marker-areas).
- **Braid, the Device chain as a graph.** A **Row | Braid** switch on the Device chain (in every layout) shows the same chain as a board of cards joined by cables: the channel's instrument on one side, its mixer track's effects on the other. Split the sound into parallel paths, bands or layers, wire sidechains, tidy the board, and press Space to open a device's controls right on the board (installed plugins keep their own window). Each branched part is a Junction, so the sound and the project stay the same in Row view. A Front panel holds up to 16 knobs with snapshots, and **Add to Front panel** is on every control's menu of a chain device. Every edit is one undo step and reaches collaborators; which view you use is your own and never shared. In the Tracker an open card uses Tracker value bars. See [docs/device-chain.md](docs/device-chain.md).
- **Notes: a rich text editor.** The Notes plugin's pages, and the project and track notes, take headings, bold, italic, strike, highlight, code, lists, checklists, dividers, times and links, from a toolbar, a format bar over the selection, typed shortcuts or the **/** insert menu. Type **@** to mention, or drag in, almost anything in the project (a channel, pattern, track, marker, clip, plugin, scene, chord or file): it becomes a live chip that keeps its name and colour and opens what it points to when clicked. Knobs have **Copy note reference**. **To-dos** lists every task of every page, to tick in place. In a shared project two people's edits to one page are merged line by line, and notes in imported projects keep their bold, italic, strike and highlight.
- **Chat in a shared project.** While you collaborate, a Chat panel (beside the Browser in Studio, and in every layout) shows the session's messages with an unread count. **Send to chat...** on the right-click menu of clips, patterns, channels, mixer tracks, plugins, knobs, notes and markers sends a message that points at it, and **View** on that message takes you there and flashes it. The chat is saved with the project.
- **Automatic updates on the start screen.** Where Gridline can update itself (the AppImage, the `.tar.gz` folder, the macOS app, the `.deb` and `.rpm` packages and the Windows setup), the start screen downloads the new version with a progress bar, checks it, installs it and restarts. The old version is kept until the new one has started and comes back by itself if it doesn't, a cut-off download is resumed, and a failure never stops Gridline from starting. The start screen has no buttons: a slow or stalled download carries on behind Gridline and installs at the next start, and package and Windows installs bring up the system's own password or permission prompt. Settings > General > Updates has **Check for updates** and **Install updates automatically** (both on) and shows how Gridline was installed. Store and package manager installs are left to them. See [docs/updates.md](docs/updates.md#automatic-updates-on-the-start-screen).
- **yt-dlp and FFmpeg stay up to date by themselves.** Once a day, while Gridline starts, it looks for newer copies of the two programs Import from URL uses and installs them in the background, so the start screen never waits. FFmpeg is now updated too, from Gridline's own releases, the same way as yt-dlp: each new copy is checked against its published checksum and run once before it is used, and the old one stays if anything goes wrong (the next start tries again). Copies installed by your system's package manager are left alone. **Settings > Files > Import from URL** shows both versions and when they were last checked, with **Update now**. See [docs/updates.md](docs/updates.md#yt-dlp-and-ffmpeg).
- **A setup wizard and a guided tour.** On first start four short steps pick the layout, the look and theme (with a live preview), and the audio device and plugins (with a test tone). The guided tour then points out the real panels of the layout you use. Both open again from **Help > Setup wizard...** and **Help > Guided tour...**; existing installs skip the wizard.
- **Smooth: an event list, notes and a score editor.** Smooth's Lists drawer has an Event list (events, markers, tempo and signature) with filters for notes, velocity and controllers, editing by click, drag or typing, and the same selection as the piano roll. The Notes drawer has Project and Track notes. The lower pane has a **Score** editor beside the piano roll, with staves, key and time signatures, beamed notes and the playhead, where notes can be selected, dragged, drawn and deleted.
- **Arrangements in every layout.** Studio, Clips, Smooth and the Tracker have an arrangement switcher in their header that shows which one plays and how many bars each has, and adds, duplicates, renames, reorders and deletes them. The Export audio window can render the current arrangement, a chosen one, or every arrangement to its own file.
- **Platter: CUE taps, rim nudges and jog wheel encodings.** CUE can be tapped as fast as you like: every tap plays from the cue point, with sync on as well (sync used to move each start up to half a beat away from the cue). Dragging the rim of the platter (the band round the edge, lit under the pointer) speeds the deck up or slows it down for a moment, as on a turntable, and the scroll wheel over the platter nudges too; with VINYL off the whole platter nudges. The controller mapping list shows how a jog wheel bound to a control change sends its turns (centred on 64, two's complement, or a sign bit), and clicking it picks the next one, for a wheel that turns the wrong way or in jumps after learning.
- **Platter: the controller jog wheel now uses Mixxx's scratch code.** A DDJ-200 or any MIDI jog wheel scratches exactly as it does in Mixxx 2.4.2 with the same controller mapping. The code comes from Mixxx (GPL-2.0-or-later) and is credited in About and in `third_party/NOTICE.md`.
- **Response curves for macro, LFO and controller links.** Every mapping row (a macro's targets, the LFO board inspector's targets, the link to controller settings) shows its curve as a small picture with the source's position as a moving dot. Click it to pick a curve: the earlier ones, **Steps** with your own count from 2 to 32 (to match fixed hardware settings), **Exponential** and **S curve** with a bend you set with a slider or by dragging the picture, or **Drawn**, drawn with the LFO board's points (Line, Smooth and Step). Each target has its own curve; every change is one undo step, reaches collaborators and is saved with the project. Older projects open and sound as before.
- **Track Receipt: one entry per song, licence details from the song pages, and results by marker area.** Files such as `VOCALS_86BPM_GMinor_VBV3_bless_ya_life.wav` and `DRUMS_86BPM_GMinor_VBV3_bless_ya_life.wav` are now counted as one song, read from the words of the name once tempo, key, stem, take, part, pack code and store notes are left out; songs whose names differ in any other word stay apart. Point at a group to see why its files were grouped. **Group...** on the files page counts a song with another one or keeps its files apart, and a file's **Song...** menu can keep it on its own; each change is one undo step and reaches collaborators. A name that says clearance required is ticked for you. While **Calculate** runs, Gridline quietly reads the public song page of each sample whose file name shows it came from a sample clearance service with such pages, and shows its licence category (for example **Licence: C**, with a link to the page) and its release year, genres, key, label and region on the song's card and in the files list, the spreadsheet and the PDF. The licence fills the song's category only when you have not chosen one, marked as from the song page, so the share is calculated for you; anything you type is never replaced. One page at a time, a second apart, nothing about you or the project is sent, and what was read is kept for 30 days so calculating again does not ask again. A song without a page, or a page that looks different, is skipped with a short note. In a shared project the details reach the others. Turn it off under **Settings > General > Track Receipt**. With markers in the arrangement, the results, the spreadsheet (a new **Areas** sheet) and the PDF list for each marker area the seconds of each original used there, its tier, how long it plays and its files, as if each area were a song of its own. Useful when one project holds several songs that share samples. See [docs/track-receipt.md](docs/track-receipt.md), [licence details](docs/track-receipt.md#licence-details-from-the-song-pages) and [by marker area](docs/track-receipt.md#by-marker-area).
- **Block internet access for single plugins.** Any installed plugin can be kept off the internet: click **OFFLINE** on its window's bar (the **Internet** page opens with the choice), the globe in the Plugin Manager's new **Internet** column, or pick several plugins there (Ctrl or Cmd and Shift) and block or allow them together. A blocked plugin runs in its own process that the system keeps off the internet, and so does the scan that reads it; Gridline itself still connects. **Allow until Gridline closes** lets a plugin sign in or activate its licence once. **Settings > Plugins** sets whether plugins found from now on start blocked. If blocking cannot be applied the plugin does not load rather than run unblocked. Works on macOS and Linux; elsewhere the option is shown but off, with the reason. It does not cover licence managers or other programs that run on their own. See [docs/plugin-network.md](docs/plugin-network.md).
- **Write an instrument's sequence into the piano roll.** Acid Bass, Step Bass and Plasma have **Write the sequence to the piano roll** in the channel menu, the plugin window menu (every layout) and the piano roll's Tools menu: one pass of the pattern becomes notes (accents at full velocity, slides as overlapping notes) and the instrument's sequencer switches off, in one undo step that reaches collaborators. **Bake note effects** is now in the plugin window menu too. In Plasma, with both the arpeggiator and the clip player on, it asks which part to write, so no note is written twice, and Plasma's **MIDI Out** has a new **Arpeggiator** choice that sends the arpeggiator's notes only. See [docs/channel-rack.md](docs/channel-rack.md#writing-a-sequencers-notes-into-the-pattern).
- **Turn a plugin's MIDI output into notes.** Arpeggiator, sequencer and chord plugins (VST3, VST2, CLAP, AU and LV2) have **Write its MIDI output to the piano roll**, which plays one pass of the pattern and writes the notes the plugin sends into a new pattern, and **Record this plugin's MIDI output into a pattern**, which records what it sends while the transport plays and keeps it in a new pattern when you stop. Both are in the plugin window menu (every layout) and the channel menu, are one undo step and reach collaborators. See [docs/channel-rack.md](docs/channel-rack.md#an-installed-plugins-midi-output).
- **Sequencers send MIDI to other channels.** Acid Bass and Step Bass send the notes of their sequence on a MIDI output port, and Plasma's MIDI Out setting now reaches other channels: pick the port under **MIDI** on the Misc tab of the channel settings. See [docs/midi-devices.md](docs/midi-devices.md#midi-out-to-other-channels).
- **Draw your own LFO shapes, and LFO presets.** Pick **Draw** on the LFO board, or **Edit this shape** to turn any shape into points, and the inspector's wave becomes an editor: add, move and bend points, draw by hand with the pencil, snap to a grid of 4 to 64 steps, set each point to a line, a smooth curve or a step, and flip, invert or clear the shape. Each stroke is one undo step, the shape is saved with the project and reaches everyone in a shared session as one change. See [docs/lfo-board.md](docs/lfo-board.md#drawing-a-shape). Save a source's shape, rate, restart and knobs as a preset (its targets stay out of it) and load it into any source or start a new one from it: from the card's menu, the inspector, **New LFO from a preset** and the Browser's new **LFO presets** list. Eleven factory presets, including drawn ones such as Stutter gate and Sidechain pump; your own go to the user preset folder. See [docs/lfo-board.md](docs/lfo-board.md#lfo-presets).
- **Slide notes glide velocity: fade in, fade out and swell.** A slide note now takes the notes it slides from their velocity to its own over its length, as well as to its pitch. Draw a 0% note with a slide note on it to fade a sound in, a slide at 0% to fade it out, louder or softer slides for a crescendo or a decrescendo, and chain slides for swells. Velocity can now be set to 0% in the piano roll, its velocity lane and properties, the Smooth event list and the Tracker. Slide notes that change the velocity show the fade inside the note and in the velocity lane. Built-in instruments fade each note on its own; installed plugins that take a per-note volume (VST3 note expression) do too, and other plugins have their output faded. A slide at the note's own velocity plays exactly as before, projects saved earlier whose slides would change a velocity keep playing as they did, and **Slides glide velocity** under **Slide and portamento** turns it on or off for a project. See [docs/slide-notes.md](docs/slide-notes.md#velocity).
- **Studio's Device chain shows the plugins themselves.** The Device chain shows the selected channel's instrument and its mixer track's effects side by side, scaled to the panel's height: built-in plugins as their own editors, installed plugins as compact cards with their window a click away. Each has a header with its power light, fold, drag to reorder, presets, mix, its window and remove, and **+ Add effect** and **+ Junction** add effects there. Folded and hidden devices cost no drawing time.
- **Linux: JACK / PipeWire audio driver with named ports.** Opt in under **Settings > Audio > Driver type** to expose named inputs (`In 1`, `In 2`, ...) and outputs (`Out 1`, `Out 2`, and optional extra stereo pairs `Out 3` and up) directly in your JACK or PipeWire audio graph, loaded at runtime without compile-time JACK dependencies. Audio track input menus show what each input port is connected to, input port aliases follow track names, connections are saved per computer with the project and made when the other app starts, sample rate and buffer follow the server, and if the server stops Gridline falls back to the system audio and returns automatically when it is back. See [docs/jack.md](docs/jack.md).
- **Effects on a sample in the Tracker.** The Sample editor's **Effects...** runs up to four of Gridline's own effects over the range or the whole sample, each with its presets, its settings and a mix, and a tail so echoes and reverb ring out. **Preview** plays the result first; **Apply** keeps it, one undo step. See [docs/tracker-sampler.md](docs/tracker-sampler.md#effects-on-a-sample).
- **Take the sounds out of a module.** The Tracker's instrument menu has **Save as preset...**, **Load preset**, **Export samples as WAV...** and **Save every instrument as a preset**, which puts each instrument of an opened .xm or .mod file into your presets in a folder named after the song. A Tracker Sampler preset now carries its samples in a folder beside it, so it plays after the module or project it came from is closed or the cache is cleared (before, it kept the original sound only while that was open); samples from your own folders are still only referred to. **Save preset to file...** now saves and loads the whole instrument with its samples (it saved only the knobs, so a Tracker Sampler or sampler preset loaded from a file kept the sound that was already there). See [docs/tracker-sampler.md](docs/tracker-sampler.md#presets-that-keep-their-sound).
- **Cuts snap to transients, and Loupe shares warp markers.** Cutting or slicing an audio clip on the playlist can snap to the nearest transient (**Snap to transients** in the snap menu; hold Ctrl and Alt to flip it while you cut). A clip's warp markers open in Loupe as markers you can edit, and edits there go back to the clip. Double-click a marker in Loupe to select up to the next marker. Loupe's window can be resized freely, with its own size from 75% to 200%.
- **Browser previews in time with the song.** Loops preview locked to the song's tempo and beat (one-shots play as they are), you can scrub the waveform with a click and drag, and a pitch knob transposes the preview by up to 12 semitones, optionally carried onto the file when you drag it into the project.
- **Transpose on every channel.** The Misc tab of the channel settings has **Transpose** (from -48 to +48 semitones) beside the fine tune, for built-in and installed instruments: saved, undoable, automatable and shared in a collaboration session, without stuck notes when it changes. Semitone knobs of the built-in instruments now move in whole semitones (hold Shift or Alt for fine steps).
- **Gain and pan on audio clips.** Each audio clip on the playlist has its own gain and pan, the gain set with the handle on the clip under the pointer, both in the clip's menu and the clip window. A changed gain or pan shows in the clip's name strip, and plays in exports too.
- **Piano roll: lane snap grids, double the pattern and quiet preview.** Each event lane has its own snap grid (for example semitones or octaves for fine pitch, steps of a quarter to a sixteenth or 10% for velocity), with grid lines; hold Alt to drag freely. The piano roll's **×2** pill beside the channel picker, a **+** at the end of the pattern in the Tracker and **Double pattern** in the piano roll's menu double the pattern, notes, steps and automation, in one undo step. Notes no longer sound when you click them while the song plays, unless **Preview notes while playing** is on. Automation lanes in the channel rack now stay when you switch patterns.
- **Delete several channels at once.** Select channels in the channel rack and use the right-click menu's Delete or Shift+Delete: one question, one undo step, and their mixer routing, patterns and track links are cleaned up. The same works for tracks in Clips and Smooth and for instruments in the Tracker, and in a shared project.
- **Trackpad gestures on macOS and Windows.** Pinch to zoom, pan with two fingers in both directions at once, and use smart zoom in the playlist, the piano roll, the automation editor and Loupe. Turn it off with **Trackpad gestures** under **Settings > Interface**.
- **Windows: exclusive audio mode.** **Exclusive mode (low latency)** under **Settings > Audio** gives Gridline the audio device to itself for a shorter delay, and goes back to shared mode by itself when the device cannot be used that way. Settings > Audio shows which audio system is in use and its latency on every platform.
- **Tempo, swing, master pitch and accents follow controllers, macros and LFOs.** Linking them to a controller plugin, a macro or the LFO board now moves them while the song plays, with their readouts following in every layout.
- **Type the tempo, and drag it as far as you like.** Double-click the tempo, or right-click it and choose **Type a value...**, in every layout. Decimals are kept, and the change is one undo step. While you drag the tempo up or down, the pointer hides and stays put, so the drag no longer stops at the edge of the window or screen; let go and it shows again where you started. Scrolling and Shift for finer steps work as before.
- **Rename a pattern from anywhere.** Right-click a pattern in the top bar's pattern picker and its list, the Browser's current project, the playlist header and the Tracker's pattern bank for its menu, with **Rename...**.
- **Plugins that are not scanned yet.** A project that uses an installed plugin Gridline has not scanned yet now says so, on its placeholder, its mixer slot, the missing plugins window and the import window, with a **Scan for plugins** button; once found it loads in place with its saved settings.
- **Drop audio on the channel rack for a Sampler.** Files from the browser or your file manager, the playlist's clip sources and audio clips moved out of the playlist all become Sampler channels on the rack, at the end, between rows or right below a row; a clip keeps its trimmed edges, reverse, pitch and stretch, and the row of an instrument that plays no sample (a synth, a plugin) stays as it is. See [docs/channel-rack.md](docs/channel-rack.md#dropping-audio-on-the-rack).
- **AI assistants reach the new parts of the song.** Over MCP an assistant can now set the song's key and write, type, generate, edit and read chords on the chord lane (also into and out of a pattern's notes), read and write the project notes, track notes and Notes plugin pages with their to-dos and references, edit LFOs of the LFO board and the scenes of the clip grid, move the Pads crossfader and song macros, list and switch the window layouts, search the browser's library and make a Sampler channel from an audio file in the project folder, the export folder or the library. Every edit is one undo step and reaches collaborators. See [docs/mcp.md](docs/mcp.md). Changes to the Pads crossfader and macros, the rack's song lanes and kept sends now reach the song, and Load demo song, Welcome screen, Close project and the DAWproject import are refused in every layout's menus, as New, Open, Revert and Quit already were.
- **Export a song as an .xm module.** **File > Export > Tracker module (.xm)...**, in every layout, and `gridline export-xm song.gridline -o song.xm` write the song as an .xm tracker module that plays as the playlist does: clip offsets, lengths and loop passes, gaps and overlapping clips, transposed notes and notes moved in the piano roll, notes between rows (as note delays) and an opened module's speed changes. Muted clips, tracks and notes are left out, patterns longer than 256 rows are split, and effects a module cannot hold are left out instead of written as broken cells. **Strict .xm mode**, a switch on the Tracker header's **Settings > Miscellaneous** page, keeps a song within what a module can hold while you write it: the row of page tabs shows the compatibility check and the channel limit, and the check follows the same rules and uses the same words as the export (GitHub #81).

### Changed

- **One header for every plugin window.** Every built-in plugin, and every installed plugin's window, now has the same header row: the menu, the plugin's name (its description on hover), the presets, A/B compare and copy, the plugin's own switches on the right, then the window's items (Plugin / Misc for instruments, On and mix for effects). Page tabs sit in a strip under the row. In a narrow window the preset box narrows first, then the switches move to the strip, then compare moves into the menu, then the name shows as its icon only. Plasma, Chater and Terrace show their sound picker and switches on it. Nothing was removed: every menu item and button of the old headers is still there.
- **Clips and Smooth are marked Beta.** A small Beta tag beside their names (View > Window layout, the layout cards, Settings) and in their own top bar says they are still being finished; you can use them and tell us what you find. Studio and Tracker are unchanged.
- **Platter: the pitch fader is now a tempo fader.** Each deck's fader works like the TEMPO slider of a DJ controller such as the Pioneer DDJ-200 does in DJ software: up plays slower, down plays faster, and above the fader you see the tempo change in percent and the BPM it gives. Its range button steps through 6 %, 10 %, 16 % and WIDE (100 %), and new decks start at 10 %. A DDJ-200's slider moves it the same way round. With key lock on, the track keeps its key while the tempo changes. Projects saved before keep the range they had (4, 8, 16 or 50 %) and play at the same tempo until you pick a new range.
- **Platter's decks start as plain turntables.** Key lock and tempo sync now start off on new decks, so playing, holding, pushing and scratching a record sound like a turntable: the record is only ever sped up or slowed down, never time-stretched, and nothing changes the sound when you grab or let go. Turn key lock or sync on per deck, or pick the Club Mix setup, which turns both on. With key lock on, it is no longer used while your hand is on the record or until the motor has settled after you let go, it is skipped at the record's own speed, and it comes in and goes out without a click. With sync on, a deck is never jumped back onto the beat after you let go: it eases back in phase by at most 1%, and it starts on the beat at full speed. Saved projects keep the key lock and sync they were saved with.
- **Platter: scratching with the mouse follows the hand evenly and smoothly.** Each mouse move on the platter is now timed by the start of the screen frame that read it, not by the moment the editor happened to draw, so a steady drag plays a steady speed: at 120 frames a second the speed wobbled by about 50 percent, now by 1 to 2 percent. The record is pulled toward the hand's place over a few frames instead of being given a new speed at every mouse move, so slow drags, slow back and forth and holding still play smoothly at 30 to 240 frames a second (a slow drag used to play in stops and jumps), and the record still turns where the hand turns. A pixel crossed and crossed back by the pointer's rounding no longer turns the record, so a held record stays still (before, it ran back up to 8 times in a quarter of a second). Grabbing a playing record no longer brakes it: it keeps going with your hand, and while it plays a steady hand is followed along its recent path, so the speed holds within about 1 % (it used to wobble by 3 to 5 %) and riding, pushing and pulling a playing record sound like playback. Letting go brings the record back to the motor's speed over the deck's **Start time** (at least a few hundredths of a second) instead of jumping there. Recorded performances and their replays play as before. See [docs/plugins/platter-scratching.md](docs/plugins/platter-scratching.md#why-it-stays-smooth).
- **Clips: a new layout.** Clips are tiles on a stage, with a scene column and level meters in the track headers, the Browser opens as a drawer, and one detail band below holds the clip, the devices and the mixer. Plugin editors open in the room above that band. The view switch is one icon button beside Draw and Typing (or press Tab), and the arrangement now draws clips, track headers, markers and the ruler as Studio's playlist does. Clips has no channel rack any more: its menus speak of clips, tracks, the notes editor and the arrangement. The Main column always sits at the right edge of the grid (in the Pads grid too): track columns fill from the left, the space between them and Main is where you drop files and instruments to make new tracks, and with more tracks than fit they scroll under Main.
- **Clips: right-click deletes clips in the Arrangement, as in Studio's playlist.** A right-click on a clip deletes it, and holding the right button while sweeping over clips deletes each one it touches (of overlapping clips only the one on top), as one undo step that reaches collaborators. The clip menu opens from the arrow at the start of the clip's title bar (any click) or a right-click on the clip's name, with all the same commands. Smooth and the Tracker are unchanged.
- **Smooth: a calmer layout.** The lower editor spans the whole width, track rows are taller with a colour bar, regions are softly tinted and the display is flat and quiet. The inspector shows one channel card with every function of the channel strip, following the channel window, and floating windows open over the tracks.
- **Every built-in plugin shows its own icon, redrawn so no two look alike.** The icon of each built-in instrument and effect (its tile, as on its editor's title) now shows wherever the plugin does: the browser's plugin lists, the plugin picker, the channel rack, the plugin window's title bar or tab, the mixer's effect slots, the Stage's effect lists, the master chain, the device chain in Clips, the strips and library in Smooth, the Tracker's instrument lists and effect menus, the plugin menus and their search, the Device chain's buttons, every plugin window's tab (also behind another tab), the command palette and while you drag a plugin. A channel with an icon of its own keeps it. Installed plugins keep their usual symbols. Plugins that shared a picture (for example the two kick designers, the two FM synths, the filters, the phasers and many effects of Gridline Suite Mini) each have their own now, several pictures were made clearer at small sizes, and every icon is drawn sharp at every interface scale. In Smooth and Clips the transport, metronome, record, library, inspector and zoom symbols are sharp icons too, in both themes at every scale.
- **New editors for the note processors.** Arpeggiator, Chord Generator, Note Sequencer, Key Remap, Key Zones, Velocity Scale and Colour Router have redrawn editors on one even grid with their name in a title band. Graphs and keyboards are editable: drag the Chord Generator's strum graph and the Velocity Scale curve, draw the sequencer's lanes, move a key's line in Key Remap, drag a Key Zones velocity range by either end. Every control has its right-click menu, and every gesture is one undo step that reaches collaborators. The Note Sequencer also opens in its own window. Every setting is where it was, and the processors play exactly as before.
- **New editors for the controllers.** Peak Follower leads with its three outputs and draws the level law and one LFO cycle over their knobs, with the Legacy / Reference engine switch in the title. X-Y Pad and X-Y-Z Pad show both (or all three) axis mappings at once beside the pad, and the smoothing glide. Formula Mod has a coloured code field, the live variables and a preview of the next half bar. Control Deck has no separate edit mode: click a control and set its type and name in the inspector, add or remove rows of eight (16 to 64 controls). The mouse wheel over the X-Y, X-Y-Z or Control Deck pad moves Y, Shift + wheel (or a sideways scroll) moves X; each wheel run is one undo step and reaches everyone in a shared project.
- **New editors for Mixer Send, Bus Send and Bus Return.** Each draws its signal path. Mixer Send has a switch to number targets by mixer track or by route of this track, and draws its pan law. The eight buses have their own colours, and Bus Send and Bus Return list each other on the same bus.
- **Suite Mini editors redrawn.** All 35 Suite Mini effects share one compact layout: the name shows once, in the plugin bar (or above the editor where the bar leaves it out); one wide display with a caption and a live read-out; one row of knobs and one row of options, lined up on the same grid in every plugin; knobs, switches and graphs in the colour of the plugin family. Controls the effect ignores at the moment (Echo's time while synced, for example) are dimmed but still editable. Vowel's pad, Weave's matrix cells and Pulse's steps are controls you can drag or click. Parameters, presets, saved projects and the sound are unchanged.
- **New editors for Patch Player, Keyboard Mod, Voltage Out, Voltage In, Envelope Mod, Turntable and Sidechain Ducker.** Each has the plugin's title band and its controls in cards on one grid. Patch Player puts **Patches** and **Sound** on two pages under the patch strip and shows the patch's zones on the keys. Turntable is one editor for both versions: drag the platter up or down to scratch, scroll to nudge it, double-click to go back to the start; its hand spring knobs are now called Settle, Momentum, Stiffness and Carry. Sidechain Ducker draws the ducking over two kick hits; drag that graph to set Release and Threshold, scroll for Attack. Every control has the parameter menu on a right-click and undoes in one step. The sound, the parameters and old projects are unchanged.
- **New editors for eight drum and string instruments.** Drum Model, Kick Sculptor, Membrane Kit, Membrane Pad, Sweep Kick, Pluck Model, Twin String and Step Bass have redrawn editors with their rows and columns on one even grid and their name in a title band. Sweep Kick draws its pitch sweep and level, Kick Sculptor its pitch and level with the far end of each hit's variation, Pluck Model how long each harmonic rings, and Drum Model the modes of the selected pad, all worked out as the engines play them. Sweep Kick, Membrane Pad and Twin String have an **Engine** switch in the title band (First, Modal or Waveguide, and Reference): new instances use Reference, projects saved earlier keep the engine they were made with, and a change takes effect from the next note. Sweep Kick has two new presets for the reference engine, Round body and Hard knock. Membrane Kit and Step Bass keep their step sequencers, and every step edit is one undo step. Every setting is where it was in a project, and the plugins sound as before.
- **New editors for Clock, Spectrogram and Level Meter.** In Clock, bar, beat and tick sit over minutes, seconds and hundredths in large digit cards, with the play light, tempo and source on one line, then the Display and Source switches. The Spectrogram's display now has frequency and level axes and follows the theme's colours, with mode, stereo, peaks, windowing, speed, amp and log scale in one column beside it. In Level Meter, the stereo meter and its dB ruler sit beside the readout (click a maximum to reset it) and the meter settings, all following the Dark and Light themes.
- **New editors for Turntable FX (old), Spline Scratch, Grain Scanner, Spectra Morph and Image Synth.** In Turntable FX (old) the spinning platter stays and scratches as before: scroll on it to nudge the record, hold Shift for a fine scratch, and double-click to go back to the live position; beside it, graphs show the selected pattern's hand motion and fader gate and the crossfader curve, then come the Pattern, Fader, Motor, Hand and recorded input sections. In Spline Scratch the sample shows its play window and the part the shown patch plays, with Window and Playback cards beside and under it, then a two-octave patch keyboard and the patch's position or volume spline with its mute steps. In Grain Scanner the sample runs across the top, with the start point and the first grains drawn where they read it, at their real length and spacing; Grains, Time, Effects, Transients and the volume envelope sit in cards below, and Load and URL are in the title band. In Spectra Morph the morph square is a pad: drag left and right for X, up and down for Y, scroll for the motion rate, hold Shift for fine moves and double-click to reset. It shows the path the motion takes, and each corner program shows its timbre and its share of the sound; click a corner to see that program's frames over time with its loop. In Image Synth the picture plays as a spectrogram with its frequency axis (in Hz, key tracked) at the left and its time axis under it; Range and Play sit above it on one row, with the source switch, its pattern, file or brush tools, Copy to canvas and Voices under them. Every setting is where it was in a project, and they open and sound as before.
- **New editors for Pinch, Reverb, Hit Repeater, Pocket FX, Band Splitter, Stereo Matrix and Mute.** Each has its name in a title band and its controls on one even grid. In Reverb, the room picture is a control: drag it up or down for the size, left or right for the decay, and scroll on it for the damping (Shift is finer, a double-click resets). In Band Splitter the graph is a control: drag a split line to move it (Alt snaps it to the nearest note, Ctrl or Cmd moves it without its linked neighbours), scroll on it for its slope, drag a band up or down for its level and sideways for its pan, scroll on a band for its width, use the M and S chips to mute or solo a band, or click a line or band and use the arrow keys. Hit Repeater now has controls for tempo length and trigger, retrigger A, B and both, clear loops, bypass, both routes and look-ahead; turning look-ahead off removes its 5 ms delay. Pocket FX folds empty slots to one row. Stereo Matrix draws what its four gains do to a test figure. Every gesture is one undo step. Every setting is where it was in a project, and the plugins sound as before.
- **New editors for the EQs, filters, Limiter and Transient Split.** Parametric EQ, Curve EQ, Morph EQ, Biquad Filter, Quick Lowpass, Bass Boost, Limiter and Transient Split have redrawn editors with every control on one grid. Their graphs set what they show: drag a response, a band or a point (hold Shift for fine moves), scroll over it to step a value, double-click to set it back, and read the values at the pointer. The Limiter has a new **Knee** knob on its compressor page (the soft knee in dB), and Transient Split shows its Engine switch in the title band. Every setting is where it was in a project, and the plugins sound as before.
- **New editors for Halftone, Facet, Alloy and String Model.** Halftone: one page shows the part you edit: its partials before and after the filters with both filter responses and the phaser, worked out from the sound itself (drag the graph to move the first filter), the two timbres, the image layer, the X / Y / Z pad, and every timbre, blur, prism, pitch, unison, filter, pluck and phaser control. **Edit part A** and **Edit part B** pick the part, each with its own on switch. The lower panel has the **Curves**, **Image**, **Effects** and **Advanced** pages: the articulator and shaping curve editor, audio and picture loading, the effects and the voice settings. Facet: the **Synth** page has every control at once: the partials before and after the filter with the filter and phaser responses, worked out from the sound itself (drag the graph for the cutoff and resonance), the drawn partials and the harmonic mask to draw on, both timbres and the morph, then cards for the timbre and its EQ, the harmonic filter, unison and amplitude, the phaser and harmonizer, the LFO and the effects. **Partials** shows the drawn partials, the mask and the spectrum at full size with the custom timbre table (**Analyse a cycle**, **Clear table**). **Modulation** shows the LFO's shape with every route, both envelopes and the velocity switches. Alloy: one page shows the partials at the strike and as they ring out, worked out from the sound itself, next to the X / Y pad, magic dust and the mix EQ response. Timbre, unison and filter, the articulators with their curve editor (pick the target and the part, then draw), chorus, delay and reverb, and the velocity and EQ scaling all sit below it. String Model: one page shows the string with its strike and pickup points (drag them), how long each frequency rings, the body response and when each string of a strum starts, all worked out from the sound itself. The exciter and filter, strings and second string, body, amp and envelope, strummer and motion, and effects sit below. Every setting and preset of the four loads as it was, and each sounds as before.
- **Alloy: every reverb control works.** Low cut, high cut, predelay (with its Tempo switch), diffusion and damping now shape the reverb; they used to be saved but did nothing. Projects and presets saved before keep their sound: they open with the new **Classic** switch on, which plays the reverb as it was. Turn it off to use all eight controls.
- **New editors for Loudness, Multi FX, Pedal Rack and Crest.** Loudness shows its level history with the ceiling and the gain it takes off, the limiting curve, the stages that are running and its meters. Multi FX has the X / Y pad with the path the modulation takes, the output spectrum, the modulation cycle at the song tempo and all twelve effects as buttons. Pedal Rack shows the chain of pedals, the tone of its amp and graphic EQ pedals over the output, the output stage and every pedal at once, with the module rack and pedal board redrawn to match. Crest keeps its transfer curve and band monitor beside cards for mode, gain, envelope and crossover, with its options on the face. Each editor shows only the controls of the engine or rack model in use. Projects open and sound as before.
- **New editors for eight more tools.** Shaper, Utility, Hardware Insert, MIDI Out, Pixel Tone, Finger Bass, Enhance and Overdrive have redrawn editors with their rows and columns on one even grid. Overdrive draws its real transfer curve for both engines, Finger Bass draws the response of its tone stack (drag a point to change a band), Utility has a level meter for each side, and Enhance shows the controls of the program it runs with its gain reduction. MIDI Out shows its controllers eight to a page, with a button on each to set its type, number, channel and range. Every setting is where it was in a project, and the plugins sound as before.
- **New editors for Folio, Multisampler and Preset Stand-in.** Folio shows its zones on a key and velocity map with a keyboard to play, the selected zone's sample, filter response, envelopes and matrix slots, and has switches for its play mode, high quality, automatic glide, drives, send buses and LFO waves (each one undo step, shared in a collaboration session). Multisampler puts the zone list, the key and velocity map and the selected zone (Sample, Mapping and Envelope pages) above cards for the voice, the filter with its response, the LFO with its shape, and the amp and mod envelopes drawn as the engine plays them; samples still drop onto the list or a key, and SoundFont and SFZ instruments load as before. Preset Stand-in shows the original preset, the stand-in category as a grid of buttons, its output and envelope, and greys the controls the stand-in does not play. Projects open and sound as before.
- **New editors for 43 built-in plugins.** Tercet, Compressor, Distortion, Acid Bass, Sampler, Flanger, Phaser, Bitcrusher, Gate, Multiband Compressor, Transient Shaper, Waveshaper, Filter, Keys, Abacus, Analog Synth, Saw Swarm, FM Synth, Chorus, Isoline, Warm Trio, Lattice, Hybrid Synth, Convolver, Cloister, Cipher, Plumb, DCO Synth, FM Duo, Hex Synth, Twin VA, Pocket Synth, Sample Keys, Multi Delay, Band Delay, Ensemble, Bucket Chorus, Swirl, Retro Phaser, Pitch Shifter, Stereo Spread, Octa Filter and Clip Dist have redrawn editors: the graphs show what the plugin really does (drag a graph to change what it shows), meters read the audio, and every knob and switch has its right-click menu for automation, MIDI links and macros. The Compressor keeps its **Type** switch (Hard, Medium, Vintage, Soft). DCO Synth's filter and saturation graphs are drawn from the engine's own cutoff, slope and curve. The Octa Filter draws the response of its filter units, and Clip Dist draws both of its clip curves side by side (click one to use it). Every setting is where it was in a project, and the plugins sound as before.
- **Tracker Sampler: a new editor in Studio, Smooth and Clips.** A rail down the left shows all 16 sounds and a card for the chosen one (load, from URL, order, duplicate, remove, save as WAV). The **Sample** page has the waveform with every tool as a button, and the **Instrument** page both envelopes at full width, the key map and the fade and vibrato curves. The Tracker layout keeps its own editor. Every edit is one undo step.
- **Seltmann: a new editor.** The source and tempo cards sit at the top, the layout library is a column beside the chop card with its waveform and sequence, one card holds the transport, and in Full size the pattern and pads sit below. The library shows your starred, recent and own layouts first, with **Save...** beside the search. Every function, setting and preset is where it was.
- **Tracer Echo and Graticule: new editors.** Tracer Echo has large cards for time, echoes and feedback over a picture of the echoes, its character controls on one row and a mix strip. Graticule puts tabs for its views above the display and an inspector beside it with the input and the settings of the view in use. Older engines keep their editors and sound.
- **Import from URL in every plugin that loads audio.** Each one now has it beside its own Load button and in its window's menu, with the same popup and options as **File > Import > Import from URL**: Abacus (the selected pad), Tercet's custom wave, Granular, Kerf, Seltmann, Convolver, Turntable, Grain Scanner, Spline Scratch, Multisampler (also **Replace from URL...** on a zone), Halftone, Facet, Plasma's wavetable editor and the Tracker layout's Sample editor and entry menu. The channel rack's **Add** menu has **Audio from URL as sampler...**. Every plugin loads the file as its own Load button does, the whole import is one undo step (a playlist into Multisampler or Tracker Sampler too), a Sampler takes the title as its name as a dropped file does (so does a file chosen with the Sampler's **Load sample...** in its channel settings, now one undo step too), and in a collaborative project the file and the change reach everyone. See [docs/import-url.md](docs/import-url.md#into-a-plugin).
- **Tidier clip menus in the playlist.** A clip's menu (right-click, or the arrow on its name) no longer shows value fields or parameter names in the list. An audio clip's gain, pan, pitch and fades are in a **Gain, pan, pitch and fades** submenu (and in the Audio clip window), and an automation clip names what it drives in the hint of **Edit automation...**. Every clip kind's menu now has the same order: the clip's name, how to open it, its switches (mute, loop, reverse), its settings and tools in submenus (a pattern clip's split and merge commands are in **Split and merge**), render, the Stage, then **Delete** last (audio and automation clips have **Delete** too now). In the Tracker the clip menu no longer lists Delete and the render rows twice. Every command is still there.
- **A calmer LFO board.** Each source is a quiet card with its wave and a summary, and the selected one shows everything in an inspector beside the cards (in two columns where the board is short), with the knobs in the source's colour, target rows with their owner and an amount bar, and larger text throughout. An empty board offers New LFO, Chaos and Random. The compact rows scroll a row at a time, and the LFO detail window shows the same inspector.
- **A fresh Multisampler takes your first sample.** Adding a sample to a Multisampler you have not changed replaces its factory zones (undo brings them back), and the zone list and keys take several files at once.
- **Song mode loops at the end of the song.** Playback now goes back to the start when it reaches the end of the song (or of the arrangement in Clips). Tick **Stop at end of song** in the Stop button's menu to stop there instead. Exports are unchanged.
- **Audio clips keep to the bars when the tempo changes.** Switching a clip or a sampler to Stretch, or giving a sample its tempo, locks its clips on the playlist to the song's grid, so they stay on their bars and beats when the tempo changes. Setting the sample tempo back to 0 unlocks them.
- **Plasma: imported presets sound closer to the original.** Many rounds of work on the import and on Plasma's own sound (effects, noise, unison, folds and warps, LFO shapes, spectral effects, wavetable reads and the reverb) bring presets opened from other synths much nearer to how they sounded there. The Diffuser filter, in the filter and the filter effect, now spreads a sound out from the very first moment and holds low notes back by the right amount for its frequency, spread and resonance, where it used to add a plain echo; Plasma's own sounds are unchanged by this.
- **Gridline uses less processor time while nothing plays.** When no sound, tail, preview or input is running, the audio engine rests and wakes before the next sound, so an idle Gridline uses far less processor time.

### Fixed

- **Platter: a controller's jog wheel turns the record once per turn, and a DDJ-200 keeps scratching when its touch sensor drops out.** Jog sensitivity now starts at 1.0, so riding a playing record on the wheel at its own speed plays it at its own speed (at 0.8 it played about 4 semitones low and every scratch came out a fifth short). Decks in projects saved before keep the sensitivity they were saved with; set it to 1.0 in the deck's settings. The top of a DDJ-200's wheel can report a release while your hand is still scratching; the record now goes on following your hand until the top is really let go, instead of playing on by itself.
- **Platter: sync and key lock keep the pitch steady.** A synced deck used to play each beat of the track's analysed grid at that beat's own length, and an analysed grid's beats sit a few milliseconds early or late each, so the speed and pitch moved at every beat (up to 3 semitones on real music). A synced deck now plays at the track's own tempo and only gently corrects its timing. With key lock on, the key lock engine now stays in while sync corrects the timing, instead of dropping out and letting the real pitch through. Jogging and scratching are unchanged.
- **Speech: a full stop no longer silences the words before it.** With the Natural or Random style, a text with a full stop, question mark, exclamation mark or new line (such as the dialog's own "Hello, I am Gridline.") could come out silent before the stop and as flat buzzing after it. Every word is heard again. Damaged voice settings are held to their range, and Add channel in a song that cannot take another channel (Strict .xm) now says why and leaves no file behind; a channel that is added is one undo step.
- **Backups and saves are safer.** Saving a project and writing a backup now make sure the file is fully on the disk before it replaces the old one, so a power cut right after a save cannot leave an empty or cut-short file. The recovery copy is never replaced by a broken one: if writing it fails, for example on a full disk, the last good copy stays as it was. Two projects called the same in different folders no longer share or remove each other's backups, and Revert to last backup always loads a backup of the open project; backups made before this change are still listed. A failing backup shows its message once instead of every few seconds and tries again after longer and longer waits, up to every 10 minutes, until a backup works again. At the Frequently and Very frequently levels, "before risky edits" backups now happen: one is written right before restoring a backup or a checkpoint and before newly found plugins replace parts of the project.
- **Undo uses far less memory on big imported projects.** Each step of a whole-project edit no longer keeps a full copy of the imported project's data, so the undo history keeps its full depth.
- **Samples play again as soon as their file is there.** A sample whose file was missing or could not be read stayed silent and marked missing for the rest of the session, even after the file was back in its folder or replaced. Samplers, audio clips, the Tracker Sampler and every other instrument that plays files now play it as soon as the file is there. Presets and projects that named a sample in Gridline's own settings or cache folder at an older place (another home folder, a moved settings folder, a module opened again) now find the sample where that folder is now.
- **A render with Opus ticked writes the Opus file.** Before, the Opus tick was left out.
- **Bake note effects bakes steps where and as they play.** It put every step at its plain grid place and at its key without its fine pitch; shifted steps and fine pitch now bake where and as they play.
- **A busy plugin no longer freezes Gridline.** A plugin running in the sandbox that is busy, holds the mouse in a loop of its own or is slow to open its interface no longer holds up Gridline: everything keeps working, its window's bar and panel say **Not responding**, its window still closes at once, and a plugin that does not answer for 30 seconds is stopped and shown as crashed, ready to reload. Before, Gridline froze until the plugin answered, and stopped it after 5 seconds. See [docs/plugin-window.md](docs/plugin-window.md#a-plugin-that-is-busy-or-stops-responding).
- **Plugin windows open at their full size and no longer flicker.** In Clips, a plugin window that does not fit above the clip and device band now uses the whole height, in front of the band, instead of opening at its smallest size with its lower rows cut off. An effect window drawn smaller than 100 % no longer scrolls sideways because of the macro row under it. A plugin that asks for its size again each time it is given one is now resized once; its window flickered and kept Gridline busy until it was closed.
- **An audio clip's root note and fine tune now change its pitch on the playlist.** Setting the root note (or the fine tune) of the channel that plays an audio clip, in the clip window, the sampler or the channel rack, plays the clip higher or lower exactly as the channel's notes on C5 do, in every time mode, for tempo-synced clips and for clips launched in Clips. The clip keeps its length, the change is one undo step and reaches everyone in a collaboration session.
- **Automated controls move while the song plays.** Knobs, faders, sliders, switches and plugin parameter lists follow their automation, macros, LFOs and controller links on screen in every layout: the channel rack, the mixer (faders, sends, effect parameters), built-in plugin windows and installed plugins' parameter lists, not only the mixer's own controls. Grab one and it starts where it is drawn; while you hold and move it, your value shows. When the song stops, they show their own values again.
- **Right-click menus on every Audio clip window control.** The switches, segmented choices and value fields of the sampler in the Audio clip window (Loop, Ping-pong, Reverse, One shot, the stretch engine, the tempo it follows, Remove DC, Invert polarity, Swap stereo, the filter type, the LFO's target and shape, the FX switches, the room, the sample's start and end) now have the same right-click menu as every other plugin control: reset to default, type a value, automation, Modulate and the controller link. This works in every layout.
- **Seltmann's loops are easy to place and to find.** Right-click Seltmann's LOOP or MIDI chip, or a row of the Loops card, for **Add to the playlist**, **Add to the channel rack** and **Show in Files**: the loop goes on the playlist at the playhead without dragging. The Slicer's drag handle has the same menu. **Make loops** now says the whole folder path, with a button that opens it, and the Make loops button's hint shows it too. Every folder and file in the browser has **Show in Files**, and the Clips layout lists the Seltmann loops folder under Samples.
- **Seltmann stays in tune on tempo ramps while playing.** Steep and stepped tempo ramps now stay within a few cents during playback, also on a busy computer. Exports are unchanged.
- **Split stems takes only the part you chose.** A clip sliced or trimmed out of a whole song, or cut with the split tool, now separates just the part it plays, not the whole file, so it also finishes much sooner. A time selection that covers part of a clip splits only that part, as do the Audio clip window's selection and Loupe's selection. The stems land exactly on the part, sample for sample, with the clip's stretch, pitch, reverse and warp markers, and **Mute that part of the original clip** mutes only that part. The command line has `--from` and `--to`. The Split stems window no longer grows when a split starts: it keeps its size from the moment it opens, and its first line is as large as the rest of the window at every interface scale. See [docs/stems.md](docs/stems.md#what-is-split).
- **The typing keyboard: a held note is one note, and it keeps playing a plugin after a click in its window.** Holding a note key no longer stops and starts the note again when the key's auto-repeat arrives as a release and a new press (as remote desktop and screen sharing apps, virtual machines, key remapping tools and some keyboards' own software send it, and as a key held while the focus moves between Gridline's windows is reported). This holds in every layout, the piano roll, the Tracker's pattern editor and its Instrument screens; in the Tracker's edit mode a held key still types on down the rows (GitHub #88). On Windows and Linux, once you clicked inside an installed plugin's own window (to pick a preset, for example), the computer keyboard's note keys went only to the plugin and played nothing until the plugin was opened again. While the typing keyboard is on, they now play the instrument wherever the click left the keyboard. Typing in the plugin's own text fields still reaches them.
- **Arm arms the track and it records.** Arming a mixer track while no input device was chosen in Settings > Audio armed it but nothing could record. Arming now opens the computer's default input when none is chosen (shown in Settings > Audio > Input device, where another can be picked), from the mixer, the track headers and menus of every layout (GitHub #89).
- **Recording on Linux AppImages: fixes for choppy capture and mono microphones (GitHub #84).** Recording from a USB microphone or another input through PipeWire or PulseAudio could click many times a second or record nothing, and a mono input or one at another sample rate could fail to open. Gridline now opens the input as it is, converts its rate and buffers it more smoothly. Settings > Audio shows a live input meter and what the input is doing, and the AppImage ships a newer audio layer.
- **Linux: the menus no longer vanish in Clips, Smooth and Tracker (GitHub #85).** Where the desktop had a global menu service running but nothing on screen showing its menus, these layouts moved their menus there a few seconds after starting and the window was left without any. The menus now leave the window only once the desktop's menu bar has actually picked them up.
- **The welcome screen shows on every start in Clips too (GitHub #86).** Started in the Clips layout, Gridline skipped the welcome screen and opened an empty project. It now opens on the welcome screen in every layout, as Settings > General says.
- **"Stop returns to the set position" works in Smooth.** Smooth's Stop and Space always stopped where the playhead was, while the Stop menu's box read ticked. Smooth now has its own box, unticked at first (stopping in place is how that layout works); tick it and Stop and Space go back to the set position. The other layouts are unchanged (GitHub #92).
- **Plugins that change their latency while you play stay lined up, and more plugins load on the first scan.** A plugin whose latency changes without saying so (or says so later, from its own window) after a preset, an undo or a switch such as a linear phase mode is now compensated within a few frames in playback and at once in an export; latencies of a second and more are compensated in full. A plugin whose first load ends with an error, or that lists only some of its plugins, is tried again by itself in the same scan, and one that failed a whole scan is tried again at the next start (twice at most, then it waits for **Retry** or an update), so plugins that loaded only after **Retry** in the Plugin Manager now load by themselves. Exports also measure each plugin once it has its settings and is in its rendering mode, so a plugin that reports a different latency once its settings are loaded, or in its offline rendering mode, no longer comes out late against the others in an export. Plugins that record to disk, analysers and meters keep getting called while the transport is stopped and nothing comes in: the plugin window's **Processing** page has **Keep processing in silence**, and effects that ask for an endless tail are never rested (GitHub #92).
- **Linux: a plugin's window error no longer closes Gridline.** On Wayland and XWayland, an error from an installed plugin's window could quit Gridline at once. Such errors are now logged and Gridline carries on, and closing no longer crashes when background work is still running.
- **Stretched audio no longer crashes.** Very short samples, extreme stretch amounts, replacing a sample while it plays and other rare cases could crash Gridline or stall the sound in the sampler, the Slicer, Platter, the pitch effect and stretched audio clips.
- **Deleting tracks in Clips.** Deleting tracks from the right-click menu, Edit > Delete, the Tracks menu or several Delete presses in a row now works every time, and the last shown track cannot be deleted.
- **A new Mixer Send targets no track.** It used to target track 1, which could be its own track. Saved projects keep their targets.
- **Theme colours stay put.** Colours could swap or go wrong between windows, menus and plugin windows after a theme change or a focus change. They now stay as the theme sets them.
- **Easier to read in the Light theme.** Junction's status line and Track outs caption, and the header row of hosted plugins, are legible in the Light theme. Number fields such as the Steps bar's length are easier to read, the pattern editor's cursor row stands out, project export progress fills in the accent colour, and Seltmann's empty-state buttons keep their labels. The Smooth layout's radio buttons drew every option as an empty circle in the light theme, so you could not tell which was chosen: the chosen one is now filled with the layout's blue and a white dot, in the light and dark themes, as its ticked boxes are, and its progress bars fill with the same blue instead of near black. Hints too long for their space wrap instead of being cut off, and a hosted plugin's Processing page is translated.
- **Controller links: Inverted works on every kind of control.** Inverted now works for relative encoders and increment buttons, and pickup and scale start afresh when a link is changed.
- **Fine pitch on installed instruments.** Fine tune and pitch bend now reach installed instruments correctly in every plugin format: a CLAP instrument's glide no longer keeps its first fine pitch, VST3 pitch bend is centred, and fine tune no longer leaks onto other notes.
- **Smooth's lower pane shows the chord and automation editors' tabs.** Opened from the piano roll they used to hide behind it without a tab; now each has its tab while open and comes to the front.
- **Dialogs and editors fit their windows.** At 200% on a laptop screen the Render dialog could lose its lower part, Cancel and Start with it, when the screen's usable area was smaller than Gridline's window; MIDI import and Render to sampled instrument did the same. Their settings now scroll and the buttons always stay on screen. Track Receipt's file and result lists get shorter on a short screen, so Close and Calculate stay visible too. In a narrow window or at a large interface scale the plugin picker's guide button no longer covers the filter and thumbnail buttons: the header's parts wrap onto a second row (the search narrowing first) and never overlap. Kerf, Seltmann, Loupe and the Note Sequencer's own window give their waveform or lane the height the window has instead of leaving empty space below. At 1440 x 900 the Tracker's Sample editor left Exit out of an audio clip's settings pages for want of a few pixels; the page buttons now share the column's height with it.
- **Markers at the same place sit side by side, and the CPU readouts wait for a real reading.** Two markers at the same place in the ruler, such as a key and a section on bar 1, sit side by side in Studio, Smooth and Clips instead of on top of each other, and a name with no room before the next marker is cut with an ellipsis. The CPU readouts show a dash instead of a reading made of startup blocks or of a test audio driver with no real time deadline.

## 0.7.8

### Added

- **The LFO board: move any knob with an LFO.** Up to 32 LFOs per song, each a card with its wave, eight shapes (including one you draw), a rate in Hz or note values, and a restart choice (free, locked to the song, or on each note). Drag an LFO's handle onto any knob, or right-click a knob and choose **Modulate > LFO**: a new target swings around the knob by 25 percent, and each target has its own amount, direction, invert, curve and smoothing. Knobs an LFO moves show the swing and a live dot, and Alt-drag sets the amount. LFOs can move macros and each other's settings. Open the board with **Alt+F9** or **View > LFO board**: a tab beside the Mixer in Studio, in the mixer band in Clips, in the lower pane in Smooth and as the LFO page in the Tracker. Older projects play exactly as before. See [docs/lfo-board.md](docs/lfo-board.md).
- **Chaos and Random on the LFO board.** Two new sources move any knob the way an LFO does, with the same targets, amounts, directions, curves, Alt-drag and marks on the knob. **Chaos** is a smooth movement that never repeats: a **Character** from calm (one slow bend) to wild (faster layers and sudden turns), a rate in Hz or note values, depth, smoothing, offset, a seed, up only or both ways, and a restart that runs freely, follows the song, starts again on every note or at every bar. **Random** holds a random value until the next trigger (a note value of the tempo, a rate in Hz, every note of a channel, or the **Roll** button), with a glide, values spread evenly or gathered round the middle, a snap to 2 to 16 steps, a seed and up only or both ways. Each card shows its movement (the walk ahead, or the steps) in every layout. The same seed plays the same movement from the same place every time, so exports come out the same on every run and computer, and in a shared session the sources, seeds and every Roll reach everyone. Add them from **+ Chaos** and **+ Random**, the dashed new card, or a knob's menu. A source that moves nothing costs nothing. See [docs/lfo-board.md](docs/lfo-board.md#chaos-and-random).
- **One Modulate menu on every knob.** A knob's right-click menu has one **Modulate** submenu with every source in the same order: **LFO**, **Chaos** and **Random**, then **Macro** and **Controller plugin**. Each lists what you have (a check on the ones moving the knob) and a **New** row; under them are the settings of whatever moves the knob, **Remove all modulation** (one undo step) and **Open the LFO board**. The same menu is on built-in knobs, plugin parameter lists, an installed plugin's parameters and **Tools > Last moved control**.
- **Macro knobs in every plugin window.** Every channel has eight macro knobs on the Misc page of its window, and every mixer track has eight under the editor of each of its effects. Right-click any control of a plugin, built-in or installed, and choose **Link to macro**; one macro can move many controls, each with its own range and curve, shown under the knobs with a button to unlink each. **Map** under a macro links a control by moving it (also on a plugin's own interface) or from a searchable list, and **Tools > Last moved control > Link to macro** links the control you just moved. Macros can be renamed, automated, linked to MIDI controls and to each other, are listed in the channel rack's **Add automation clip for** menu and under **Current project > Automation** in the browser, are saved with the project and shared in a collaboration session. See [docs/plugin-window.md](docs/plugin-window.md#macro-knobs).
- **The Audio clip window.** Double-click an audio clip, in any layout, for one window with everything about the clip and the sampler channel that plays it: the clip's waveform as it plays (warped, looped, at its gain) inside the rest of its sample, with handles to trim, slip, fade, bend the fades and set the volume; tools for warp markers, slicing, drawing the volume, scrubbing and zooming; a spectrum view; and the settings of the clip, its sample and its channel. It opens on a calm **Main** page with the sampler's settings under the sample; **Advanced** shows the full window with the waveform editor and tabs of modules (Clip, Warp, Sample, Playback, Envelope, Filter, Sample FX, Channel, Note effects, MIDI and macros, then Edit audio and Analysis), and Gridline remembers which you used. Tabs that change the sample are outlined in orange, as they change every clip of it. The mixer track box sits in the header, as in a plugin window. **Edit clip...** replaces **Clip properties...**, and **Settings > Interface > Double-click an audio clip** picks the Clip tab, the Playback tab or Loupe. Projects open and sound as before. See [docs/audio-clip-editor.md](docs/audio-clip-editor.md).
- **Audio tools on audio clips.** Right-click an audio clip, in any layout, and choose **Audio tools** for Loupe's tools right on the clip: Clean up, Declick, Declip, Deverb, Noise gate, Equalize, Reverb, Blur, Normalize, Amplify, Fade in, Fade out, Reverse and Drum loop stretch, with the same settings, presets and Preview as in Loupe. Each works on the part the clip plays (or the editor's selection) and writes a new file in the project's Edited audio folder: the original file is never changed, other clips that share the sample keep it, several selected clips are done together, and one undo brings the original back, for everyone in a collaboration session too. An audio clip's menu also has **Send to Loupe**. See [docs/playlist.md](docs/playlist.md#audio-tools).
- **Render to audio from anywhere.** Right-click a clip in the playlist (in every layout) and choose **Render clip to audio** or **Render clip to file...**: it is rendered through its track's effects with its automation and comes back on the same track as an audio clip of the same place and length, or as a WAV file; with several clips selected each gets its own. A channel in the channel rack, an instrument in Clips or Tracker, a track in Smooth or notes in the piano roll have **Render to audio** too: the part becomes an audio clip, a slicer channel, a one-shot sampler channel, a drum pad, a take in Loupe, a file in the project's Rendered folder or a WAV or FLAC file. **Render options...** has a live preview, dry or with effects, loops, tails that ring or wrap and where to slice. Renders are sample for sample what the song plays and each is one undo step. See [docs/rendering.md](docs/rendering.md).
- **Trim silence at the ends, and Remove silence.** In an audio clip's menu (every layout), Loupe's Edit menu, a sample channel's menu and Kerf's Edit menu. **Trim silence at the ends** takes the silence off the start and the end; **Remove silence** also cuts out every silence inside, splitting a clip into its parts. The threshold follows the noise floor (or set one), short pauses and quiet breaths between phrases stay unless you say otherwise, a margin is kept around every sound and each cut gets a short fade. In the playlist, **Close the gaps** packs the parts together. Each is one undo step and reaches collaborators. See [docs/playlist.md](docs/playlist.md#silence).
- **Warp markers on samples.** The sampler and Kerf have the same Warp button as the clip editor: markers on the sample's waveform stretch it, and every note plays the warped sample. A sample can have a loop BPM (typed or detected). Kerf shows its markers in a lane under the wave, slices the warped audio and can **Slice at warp markers**. In Smooth the button is called Flex. Warp mode is W in Studio and Alt+W in Clips, Smooth and Tracker. See [docs/warp-markers.md](docs/warp-markers.md#warp-mode-in-every-waveform).
- **Loupe: Deverb, Declip, Drum loop stretch and a rebuilt Clean up.** **Deverb** takes the room's reverb out of a recording, with the reverb time measured from the audio (or set by ear), an Amount and an option to keep the early reflections. **Declip** finds the clipped peaks, marks them and rebuilds them, and can lower the gain to fit. **Drum loop stretch** sets a loop to a new tempo or length in bars: every hit lands on its new place with its attack sharp, and the result loops cleanly. **Clean up** learns the noise from a selection or follows it as it changes and keeps drum hits sharp, **Declick** finds clicks and crackle more reliably, the noise gate no longer chatters and the spectral brush has soft edges. Every tool dialog has a **Preview** that loops the result while you change the settings, with **A/B** and **C: Removed** to hear only what a repair takes out, and long edits show their progress and can be stopped. See [docs/plugins/loupe.md](docs/plugins/loupe.md#repair-tools).
- **Seltmann: a new editor.** The waveform and the sequence share one line, so each step sits under the bars it plays. Click a region or a step for a card with everything about it; **Sound**, **Grid** and **Loops** open from the header and every chop mode from **More...**. A **Play / Cut / Grid** tool picks what a click does, with a hint line. The editor fits its room as **Compact**, **Standard** or **Full**, picked by Auto or by you. Hold the mouse on a layout card to hear it on your chop and click to keep it; star layouts, and the last three you used are under **Recent**. Left and Right pick a region, S splits, J joins and 1 to 6 set the chop size. Every control of the old editor is still there. See [docs/plugins/seltmann.md](docs/plugins/seltmann.md#the-editor).
- **Seltmann: the sent pattern follows, and record a take.** **Send to project** links the pattern to the editor: change the sequence, the chop or the tempo and its notes follow, in the same undo step and for everyone in a collaboration session, until you edit its notes in the piano roll (it then shows **edited** with **Relink**). The piano roll names a Seltmann channel's keys after its regions. **Record take** in the header records a new take into a loaded instance, keeping the chop or analysing it fresh, and the **Takes** card lists the takes.
- **Seltmann in Smooth and in the Tracker.** Seltmann has a tab in Smooth's lower pane, and opening a Seltmann channel brings it to the front there. In the Tracker, with a Seltmann as the current instrument, the lower band shows its own **Chop** screen (Ctrl+Alt+E) with the lettered waveform and the sequence as rows, and an **Instrument** screen (Ctrl+Alt+I) with Sound, Layouts, Grid and the key map; a **Chop** page has it all on one page, and the pattern names the region each note plays. See [docs/plugins/seltmann.md](docs/plugins/seltmann.md#in-the-tracker).
- **Terrace, a multiband rhythmic gate.** A new effect that splits the sound into 3 or 4 bands and gives each band its own volume, cutoff and pan steps (1 to 64 steps, step size, swing, depth, curve, chance and repeats), solo, mute and gain. Two LFOs, an envelope follower and a sidechain from another track's level or a channel's notes move any setting through up to 16 routes. 8 patterns with a chain, picked by automation or notes, and 32 presets in groups, each level matched. Right-click a step to split it into 2, 3 or 4 hits, set its chance or level, or give the lane a ready grid such as triplet eighths. In the plugin picker under Dynamics and in the Gridline Suite. See [docs/plugins/terrace.md](docs/plugins/terrace.md).
- **Shaper: lanes of their own length, a band split, step sizes, swing, chance, repeats and 8 patterns.** Each of the Shaper's volume, cutoff and pan lanes has its own number of steps (up to 64), step size and swing; draw each step's **Chance** (the same result on every play and export) and **Repeats**. **Band** shapes only the lows or only the highs around a **Split** frequency. The Shaper holds 8 patterns, picked by the Pattern control, a chain of up to 16 slots or notes. Projects open sounding exactly as before. See [docs/plugins/shaper.md](docs/plugins/shaper.md).
- **Patch Player: SF2 files played as their patches.** A new instrument plays `.sf2` and `.sf3` files the way the file describes them: every zone with its envelopes, LFOs, filter and modulators, exclusive classes and stereo samples. It answers program change and bank select, so a General MIDI file plays with every part on the right sound, and the patch can be automated. Its window has a **Patches** tab (banks, starred and recent patches, a search, the zones on a keyboard) and a **Sound** tab; **Sends to mixer** routes its reverb and chorus outputs to tracks with Gridline's own effects. In the browser an SF2 file opens like a folder of patches, Smooth's Library lists the patches of the files you used, and the MIDI import window can put each track on its own Patch Player (GitHub #74). See [docs/patch-player.md](docs/patch-player.md).
- **Kerf: Fit to tempo keeps the pitch.** With **Keep the pitch when fitting** on (Kerf's options menu, and on for every new Kerf), a loop fitted to the song's tempo plays at the new tempo and keeps its pitch. Projects saved before open with it off and sound exactly as before.
- **Polyrhythms: a grid and a length for each row.** Each row of the channel rack can have its own grid (1 to 64 a bar, per beat or per pattern, also 5 or 7 to the bar) and its own length, which keeps running through a longer clip or starts again with the pattern. Turn on **Show row grids and lengths** in the rack's options menu; **Burn into the pattern** writes a row out as plain steps. The piano roll gets a **Row grid** snap and the Tracker shows track loops (Ctrl+Alt+L). Works in every layout and in a collaboration session; existing songs play exactly as before. See [docs/channel-rack.md](docs/channel-rack.md#polyrhythms-a-grid-and-a-length-for-each-row).
- **Novation Launchpad Pro [MK3] support.** Plug it in and Gridline lights it with your project: in Clips the pads are the clip grid (launch clips and scenes, record, clear, duplicate, double and quantise clips, arm, mute, solo and stop tracks), in Studio and Smooth an overview of the arrangement, and in the Tracker the patterns. Other pages play the selected instrument in the song's key, play drums, edit steps and use the touch faders for volume, pan, sends and macros. Quitting or unplugging puts it back in its standalone mode. See [docs/controllers/launchpad-pro-mk3.md](docs/controllers/launchpad-pro-mk3.md).
- **Novation FLkey keyboards as full controllers.** Every FLkey (Mini, 37, 49, 61 and FLkey 2 Mini 25, 37, 49, 61) is found by its port name. The pads step-sequence the selected channel, select channels, pick patterns or play in the song's key; the knobs move the focused plugin, its macros or the mixer; the faders set the mixer; the Preset buttons step through presets; the transport, Score Log, Quantise, Metronome, Undo and Redo buttons do what they say; the screen shows what moves; and the keyboard's scale follows the song's key. Several keyboards work at once and quitting hands the keyboard back. See [docs/controllers/novation-flkey.md](docs/controllers/novation-flkey.md).
- **Installed plugins in collaborative projects.** VST3, VST2, CLAP, Audio Unit and LV2 plugins now work in a collaborative project. Their knobs reach your collaborators as you turn them, and their whole state is sent (compressed, in pieces) when you close their interface, load a preset or change them. Someone who doesn't have a plugin keeps its channel untouched and is told which plugin, vendor and version to install. See [docs/collaboration.md](docs/collaboration.md#installed-plugins).
- **The Stage in the Tracker.** The Tracker has a Stage page right after Mix (Ctrl+Alt+G, View > Stage), the same stage as in the other layouts drawn in the Tracker's own look, with a column of the stage's buttons, the selected track's place and level and the groups. See [docs/stage-view.md](docs/stage-view.md#in-the-tracker).
- **Tracker: samples played backwards.** The Tracker Sampler has a **Backwards** box beside the loop type: the sample, or its loop, plays from its end without changing the audio, and the play line runs to the left. The sample list marks it with a **B**, **Cut after loop** and **Minimise** trim the right part, and converting a Sampler keeps its reverse setting. See [docs/tracker-sampler.md](docs/tracker-sampler.md#playing-a-sample-backwards).
- **Tracker: sample entries 01 to 10 in every Tracker Sampler.** The header's sample list always shows the current instrument's 16 entries. Click one to edit it, load into an empty one by any of the usual ways, and right-click to clear, duplicate, copy, exchange, rename or give it every key; **Ctrl+Alt+Up** and **Down** pick the next one. In the Sample editor, **To entry** makes a dragged range the next free entry, playing that part of the same file. See [docs/tracker-sampler.md](docs/tracker-sampler.md).
- **Tracker: a program change effect.** Type **I** and two digits (00 to 7F) in a note's effect field: the instrument switches to that program as the note starts. It plays in renders, is written to MIDI files as a program change and is shared in a collaboration session. See [docs/patch-player.md](docs/patch-player.md#in-the-tracker).
- **My keys say: shortcuts named by the keys you press.** A new choice in **Settings > Shortcuts** says what is printed on your keys: **Same as my computer**, **QWERTY**, **QWERTZ**, **AZERTY**, **Dvorak** or **Colemak**. Menus, tooltips, help screens, the command palette and the typing keyboard then name every shortcut by the printed key that runs it. No shortcut moves. Tooltips now name the key of the shortcut set in use and keys you set yourself. It replaces the typing keyboard's own Keyboard layout choice, which carries over. See [docs/keyboard-shortcuts.md](docs/keyboard-shortcuts.md#my-keys-say).
- **Swing automation moves the swing step by step.** An automation clip on the swing amount or the groove's accents now changes the feel inside a pattern clip, in playback and exports, placed to the sample, and the Swing and Accent knobs follow it. Songs without swing automation play exactly as before. See [docs/swing-presets.md](docs/swing-presets.md#automating-the-swing-and-the-accents).
- **Opus export, and loop points in loop exports.** The export window writes Opus (.opus) files through ffmpeg or opusenc when one is installed. A WAV exported with **Wrap remainder** also carries sampler loop points over the whole file. See [docs/rendering.md](docs/rendering.md#export-formats-and-loop-files).
- **Browser tabs of your own, and hidden folders.** Add folders as browser tabs, close the tabs you don't use, rename them and drag them into order; a closed tab comes back from the **+** menu. Right-click a folder and choose **Hide folder** to keep it and its files out of the way; an eye button shows hidden folders again. Both are kept for you in every project and layout. See [docs/browser-tabs.md](docs/browser-tabs.md).
- **Hide, narrow and collapse mixer tracks.** Right-click a mixer track to hide its strip (it still plays) or make it a narrow strip; a group can collapse to one slim strip. The toolbar shows how many are hidden, with **Show all**. Saved with the project, in every layout's mixer, and a Mackie Control surface skips hidden tracks. See [docs/mixer.md](docs/mixer.md#hiding-tracks-narrow-strips-and-collapsed-groups).
- **Hide channels from the rack.** **Hide from the rack** takes channels out of the rack while they keep playing; the rack's toolbar shows how many are hidden. See [docs/channel-rack.md](docs/channel-rack.md#hiding-channels).
- **Audio clips in the channel rack.** Every channel a playlist audio clip plays from now shows in the channel rack, in every layout, as a row like any sample channel's, with steps that play its sample. The rack's display filter has **Audio clips**. See [docs/channel-rack.md](docs/channel-rack.md#audio-clips-in-the-rack).
- **Clone and copy without the notes.** A channel's menu has **Clone without notes** (Alt+Shift+C) and **Clone with this pattern's notes**, and **Copy to a new pattern** or **Move to a new pattern** puts a channel's sequence in a new pattern of its own. In Clips and Smooth a track's menu has **Duplicate without notes** and **Copy to a new pattern**, and the Tracker's instrument menu has the same (GitHub #74). See [docs/channel-rack.md](docs/channel-rack.md#a-channels-sequence-in-a-new-pattern).
- **Note vibrato.** A **Vibrato** tool in the piano roll (V in Studio and Tracker) gives each note its own vibrato: drag for depth and rate, drag the handles for fade in and fade out, and right-click for the shape, a synced rate, its direction, presets and a natural variation. It plays in every instrument, is saved and shared, and is written to MIDI files as pitch bend. See [docs/piano-roll.md](docs/piano-roll.md#vibrato).
- **Every grid and snap option.** The snap list in every note and clip editor now offers Main, Line, Cell and None, step fractions and Step, 1/6 to 1/2 beat, Beat and Bar, dotted values and 1/5 and 1/7 beat. Step follows the pattern's own steps, and a fine snap draws its own lines (GitHub #58). See [docs/piano-roll.md](docs/piano-roll.md#snap-and-grid).
- **Resize every selected note at once.** Dragging the end of one selected note resizes them all, and **Note lengths** in the piano roll menu doubles, halves, extends or sets the lengths (GitHub #74). See [docs/piano-roll.md](docs/piano-roll.md#resizing-many-notes).
- **Copy notes with the Pointer in Smooth and Clips.** Hold Cmd (Ctrl on Windows and Linux) and drag a note to copy it with the other selected notes. See [docs/piano-roll.md](docs/piano-roll.md#moving-notes-in-smooth-and-clips).
- **Time knobs everywhere.** Every time control of Gridline's plugins pulls to note values and round milliseconds, and slow rates in Hz pull to the note values at the song's tempo ("1/4 (2.00 Hz)"); typing a note value works too. See [docs/plugin-window.md](docs/plugin-window.md#time-knobs).
- **Customise every layout's control bar.** Right-click an empty bit of the control bar in any layout to switch parts off, drag them by their name to another place or side, mark them **Always shown** or find a command; **Reset** puts the bar back. See [docs/workspaces.md](docs/workspaces.md#customising-a-control-bar).
- **Pinned commands.** In the command palette, **Ctrl+Enter** (or the star) pins a command, menu item or window as a button on the control bar; in the Tracker the pins are a column in the header. See [docs/workspaces.md](docs/workspaces.md#pinned-commands).
- **Workspace cards and Settings > Layouts.** Click the layout's name on the workspace strip for a card of each workspace; turn a card over to choose what it keeps (windows, pane sizes, its own control bar and pins). In Studio a workspace keeps the whole arrangement of its panes. **Settings > Layouts** has a page for each layout: its control bar, where each window lives, its workspaces, its pins and when the strip shows. See [docs/workspaces.md](docs/workspaces.md#the-workspace-cards).
- **Zone keys in Studio.** Hold Tab and press 1 for the playlist, 2 for the piano roll or 3 for the mixer; zones 4 to 9 can hold any window. Off at first, in Settings > Layouts > Studio (GitHub #74). See [docs/workspaces.md](docs/workspaces.md#zone-keys-studio).
- **Choose the colour of new channels and patterns** in **Settings > Project > New channels and patterns** (GitHub #74). See [docs/channel-rack.md](docs/channel-rack.md#colours-of-new-channels-and-patterns).
- **A guide to the instruments.** [docs/instruments.md](docs/instruments.md) lists every built-in instrument with its kind of sound engine, what it is good for and a picture, flagships first. The instrument menus and the plugin picker link to it.

### Changed

- **The Audio clip window in each layout's own places.** Studio keeps the window. In Clips the band at the bottom shows an audio clip or a sampler as the band's own cards side by side (with **Launch** and **Follow** for a clip of the clip grid), scrolling sideways and folding like devices; nothing opens over the grid any more. In Smooth a region's settings are rows of the inspector's Region card, and the lower pane's Audio tab is an audio editor with a local inspector. In the Tracker the Sample editor opens a Sampler in its classic view (waveform, range, loop handles, edits) with a **Sample editor** | **Advanced** switch to the Audio clip window's pages; **Convert to Tracker Sampler...** is in the instrument list's menu. See [docs/tracker-sampler.md](docs/tracker-sampler.md#a-samplers-sample-in-the-sample-editor).
- **A sharp spectrum in the audio clip editor.** The Spectrum view is drawn for your screen's pixels with Loupe's analysis, follows the clip's loops, stretch, warp markers and reverse exactly, and is worked out only when something changes.
- **Loupe: a sharper spectrogram.** Drawn for your screen's pixels and redrawn sharp after every zoom, with long analysis windows for low notes and short ones for high notes, true levels, smooth colours, more grid labels and a readout of frequency, note and level under the pointer. **View > Spectrogram range** and **Spectrogram resolution** set it up. The spectrogram key is now Shift+W, since W (Alt+W outside Studio) is warp mode in every waveform. See [docs/plugins/loupe.md](docs/plugins/loupe.md#the-spectrogram).
- **Loupe's warp markers are saved with the project.** Markers not yet applied come back when you open the project, follow the song's undo and are shared in a collaboration session; **Apply warp to a new file** writes the warped audio. See [docs/warp-markers.md](docs/warp-markers.md).
- **Seltmann: Follow is Stretch, Resample or Off, and no letters on the layouts.** The tempo choice and the stretch type are one choice (projects sound the same; the high-quality stretch type now uses Stretch, which sounds very close), and a layout's steps name the regions they play.
- **Much lower processor use while idle (GitHub #66).** With nothing playing, Gridline's own instruments and effects rest once their sound has died away (also those moved by automation, the LFO board or a sidechain), a mixer track whose instruments and effects all rest is skipped as a whole, the extra processing threads stay asleep, and a stopped project at rest costs a small fraction of what it did (the demo song about a sixth). Third-party instruments that keep a faint sound of their own rest once it stays below -90 dBFS for four seconds, third-party effects rest while stopped with nothing coming in, and a plugin whose window is open rests while you are not using it. Instruments and effects with their own movement (LFOs, choruses, arpeggiators) carry on while resting, so the next note sounds as it would have. A note, a MIDI message or Play wakes everything on the note's own sample, and exports are unchanged. See [docs/freeze.md](docs/freeze.md#resting).
- **The interface rests while you are away.** Minimised, hidden or covered, Gridline draws nothing while nothing plays and sleeps until input, sound, a MIDI message or a timed job; on screen and still it draws ten frames a second, then four. OSC and assistant requests, controller moves and collaborators' edits wake it at once. Open plugin windows reuse their drawing (the big synths' windows take about a third less time a frame), and large projects draw much faster in the Tracker, Clips and Smooth.
- **Background services rest while there is nothing to do.** The MIDI sync output sleeps until its next message is due (it took about 2.5 percent of a core in every project), the OSC server and the collaboration network sleep until a message arrives, sandboxed plugins with their windows closed stay asleep (on Windows one no longer keeps a core busy while the audio waits for it), and on Linux MIDI devices plugged in or out are noticed when the system reports them. Gridline's threads have names, so system tools and crash reports show which part is busy.
- **Installed plugins open inside Gridline.** A VST3, CLAP, VST2, AU or LV2 plugin's own interface now sits in its plugin window inside the main window, under Gridline's header, just like the built-in plugins, and menus and notices stay in front of it. The pop-out button puts it in a window of its own; **Settings > Interface > Open installed plugins > In their own windows** keeps the earlier behaviour. Sandboxed plugins on macOS keep a window of their own. See [docs/plugin-window.md](docs/plugin-window.md#installed-plugins-inside-gridline).
- **Plugins float in the Tracker.** Plugin editors and channel settings open in floating windows inside Gridline, as in the other layouts; the lower band under the pattern shows only the Tracker's own screens.
- **The Tracker's own look for more of its screens.** The Browser beside the pattern and the Performance panel (with a new graph of the audio load over 30 seconds) are drawn in the Tracker's look, the Browser's tabs keep their whole names, Alt+P plays the clip or sample in the audio editors, and the workspace keys are Ctrl+Alt+Shift+1 to 9.
- **Clips: the clip band and the device band share one place.** The piano roll (or an audio clip's settings) and the selected track's devices take turns in the same spot; **Shift+Tab** and the **Clip** and **Devices** buttons switch between them. See [docs/workspaces.md](docs/workspaces.md#the-detail-area-clips).
- **A new metronome box in the Clips control bar**, right after the time signature, with two circles that swap sides on every beat and a menu arrow. The metronome button in the other layouts no longer flips from side to side while it clicks.
- **Looped regions in Smooth show where each repeat starts** with a small divot at every loop point, thinned out when zoomed out.
- **Smooth: arrow keys stay with an open plugin window** instead of selecting another region or track.
- **Studio's piano roll keeps its zoom buttons in a narrow toolbar**: the tools at its end fold into one **...** button.
- **Stage groups stay out of the way.** Tracks that share a spot rest as a small stack you click to open; **Compact groups** brings back the always-open trays. See [docs/stage-view.md](docs/stage-view.md#groups).
- **Mixer: a tidier top on every strip.** The track's icon stands right above its name and the number in the top right
  corner. The thin CPU line shows only while a track uses 2% of a core or more; the strip's hint always has the figure,
  and it now names a surround bus as well.
- **Mixer: the master zone and the inspector keep to their content**, and the line between the strips and the inspector drags (GitHub #74). See [docs/mixer.md](docs/mixer.md#the-master-zone-the-strips-and-the-inspector).
- **New channels come into view in the channel rack**, and **Select unused channels** leaves channels that audio clips play alone.
- **Clearer piano roll grid**, with the Contrast setting in Settings > Theme moving it too.
- **Exports with tempo changes and Seltmann are much faster** (a 32-bar tempo ramp about ten times), and the Track Receipt calculates such songs several times faster, with the same results.
- **Track Receipt: the trail survives renames and lost origin notes.** Files are recognised by their content, and origin notes can name several source files with the part taken from each.
- **Renders to the library tag themselves** as a loop or a one-shot, with a chip to change it. See [docs/rendering.md](docs/rendering.md#loop-or-one-shot).
- **Projects imported from other programs use the Patch Player** for their SF2 players; the import report says it starts on the file's first patch.
- **MIDI and project exports play step loops** as the notes they play.
- **Linux: Gridline's audio streams are named Gridline** in PipeWire and PulseAudio. See [docs/recording.md](docs/recording.md#recording-from-other-apps-on-linux).
- **Chater is listed under Multi FX**, next to Pocket FX.

### Fixed

- **Piano roll keys play the key you click.** The white edge to the right of a black key now plays the white key, for clicks, hover and glissandos. Thanks to donmakarona (GitHub #82).
- **Seltmann no longer crashes when you switch layouts while it plays (GitHub #80).** A slice that is playing now keeps the audio it reads until it ends.
- **Seltmann stays in tune.** Under tempo changes every slice keeps its pitch in exports and within a few cents in playback, a new layout plays in tune from its first step, and **Remove from the sequence** leaves a blank instead of moving the later steps.
- **Notes and clips follow the pointer until you let go.** On macOS, drags in Clips, Smooth and Tracker stopped after one step when the menu bar refreshed or another window came to the front; in Smooth's piano roll and Clips' notes editor a note pressed with the Pointer drew a selection box instead of moving. Notes, regions, clips, edges and markers now move as far as you drag them, each drag one undo step, and notes held on the typing keyboard keep playing.
- **The browser indexes gently (GitHub #66).** The index runs in the background at the lowest priority and a limited pace, waits while the song plays, goes on from where it stopped and only walks Gridline's own folders and the ones you added. See [docs/sound-library.md](docs/sound-library.md#what-the-browser-indexes).
- **Effects sound the same after resting.** Choruses, flangers, phasers, modulated delays and other effects with movement come back from a rest where they would have been, so what you hear matches an export.
- **Smooth: the pane buttons open, close and switch as they should**, and the lit button always matches what the pane shows.
- **Smooth's zoom sliders follow the pointer** smoothly, keep the song position and zoom gently.
- **Clips: calmer track meters**, from -60 dB to 0 dB, green, yellow and red only over 0 dB.
- **Clips: the arrow on a device folds it** in place instead of opening a copy of its window over the band.
- **Tracker fixes.** The frame round the pattern no longer flickers, the Browser opens beside the pattern and never hides the header band (layouts saved that way open whole), Exit on the LFO page closes the board, the Sample editor's buttons show their whole names, its loop can be dragged anywhere along its lines, and the play line runs back on a ping-pong loop.
- **The effect list of an empty mixer slot is never cut off**, and effect and instrument pickers show each category once.
- **Moving an effect keeps its settings**, for third-party plugins too, with its window open; a plugin that is still loading says so instead of "could not be loaded".
- **Plugin windows no longer cover Gridline's menus and notices**, and the sandbox switch keeps the plugin's interface.
- **Link to controller links the control you move.** The dialog listens, shows the control you move with a meter, and ignores clock, repeats, jitter and keys; NRPN, RPN and 14-bit controls link at full resolution, and an FLkey's DAW controls can be linked. Song settings no longer offer internal controllers that could not move them. See [docs/midi-devices.md](docs/midi-devices.md#linking-a-control-to-your-controller).
- **Every shortcut has a key on Dvorak**, and the typing keyboard plays the same octave whatever has the keyboard.
- **Progress windows keep their size** from start to end.
- **Exporting with several kinds of split at once no longer overwrites files**: each kind goes in its own folder.
- **Exports on Linux arm64** that stop on an error show it instead of closing Gridline.
- **No key keeps sounding when you switch apps mid-drag.**
- **Audio clip editor: a looping clip edits what it plays**, and warp markers in Kerf, the sampler and Loupe take clicks and undo as they should.
- **Audio clip window: tidier at small sizes**, with Note effects and the Clips band cards fitting their room.
- **Granular plays as loud as Grain Scanner** (songs saved before keep their level: the new **Level** parameter switches), Grain Scanner's preview shows every Grains dial, and note names show on every key control.
- **Small instrument editors sit in the middle of their window**, Terrace's and the Shaper's controls line up, the Patch Player's Sound tab has no empty space, Junction's minimap follows the pointer, and the workspace cards' Switch and Done look like buttons.
- **MIDI files keep every program change**, read and written back at the right time.
- **Track Receipt: very short uses count**, and a sound read after the song end is counted the same way in both calculations.
- **Fewer pauses on slow drives** in collaboration sessions, saves, quitting and loading.
- **The command palette shows the Settings key once.**
- **The command palette opened from a plugin's window takes the keyboard.** Its shortcut typed into a plugin's interface opens it in the main window, which now comes to the front, so the next keys go into the palette instead of being half shared with the plugin.

## 0.7.7

### Added

- **Recording: take lanes and comping.** Loop recording now keeps every pass of a track on that track: the newest take plays, and the track opens lanes under it, one per take. Drag across a lane to play that take over the range, click a lane to pick it for the part under the pointer, or click a lane's header to play that take wherever it has audio; each change is one undo step and the track's row plays the result. Right-click a lane for **Flatten the comp** (one audio clip with short crossfades at the joins), **Remove unused takes** and **Hide the take lanes** (the track's menu shows them again). The takes, the comp and the lanes are saved with the song and shared in a collaboration session. **Loop passes as take lanes** in Recording options turns it off (the passes then stack on the tracks below, as before), and **Takes > Move the takes into lanes** in a take's clip menu converts takes from older songs. See [docs/recording.md](docs/recording.md).
- **Recording: the Recording card.** Clicking the record button on opens a small card at the bottom right: before recording it lists the armed tracks with their input levels and the disk time left, with **Record and play**; while recording it shows the time, the mode and pass, the take and the levels, with **Stop** and **Discard take**. **H** folds it to a small REC pill. **Recording options > Record controls** chooses every time (the default), the first time in each song, or never; Shift+click on Record skips it. See [docs/recording.md](docs/recording.md#the-recording-card).
- **Recording: the Record window, and a record strip.** **Full options** on the Recording card opens a window with every recording setting on pages: Ready (a summary of the next take), Mode and punch, Count-in and start, Takes, Notes (what records from MIDI and the typing keyboard, merge or replace, takes per pass, quantize, and where controller moves go), Inputs and monitoring (each armed track's input panel), and Files. The record controls can show as the card (the default), as a strip under the top bar (time, take, the armed tracks' levels, disk time left, Stop, Discard take, Full options; the views move down to make room), or the Record window can stay open while recording, with the time, the take, Stop and Discard take in its footer. Choose on the Record window's Ready page or in **Recording options > Record controls**. The card, the strip, the Record window and the record options menu have a calmer look: one grid, aligned label and value columns, quiet group headings, one main action, slim level meters and a mono time readout; the menu is grouped (what to record, punch and count-in, audio takes, monitoring, notes) and opens the Record window from its first row.
- **Recording: quick punch, punch crossfades, capture while armed, start on the first note, and a loopback latency check.** With **Quick punch** on, the record key, the record button or the card's Punch in / Punch out button punches in and out while the song plays; the pieces of one pass stay one take. Takes that start or end at a punch now crossfade with the audio already on the track (Crossfade: Off, 5, 10, 20 or 50 ms, 10 ms by default) instead of cutting in. Armed tracks keep the last minute of what they hear while the transport plays (Keep: Off, 30 s, 1 min, 2 min), so **Recover the last pass** can bring back a take played without Record. **On the first note** makes Play wait for the first note played, or for an armed input above a level, and starts recording from it. **Settings > Audio > Measure...** measures the device's round trip through a loopback cable to the sample, and recordings use it instead of the estimate. Existing songs sound and save exactly as before. See [docs/recording.md](docs/recording.md#quick-punch).
- **Recording: input monitoring, pre-roll and post-roll.** Each mixer track's input has a **Trim** (-24 to +24 dB) and an input polarity switch, both before the meter, the monitoring and the recording; the input meter holds its peak and lights a clip lamp at 0 dBFS (click to clear). Armed tracks in Auto monitoring hear their input tape style: inside the punch range while recording, the playback around it. **Input only monitoring** keeps the input on all the time, and **Low latency monitoring** skips an armed track's latency-adding effects while it records (Recording options and Settings > Audio). With a punch range, **Pre-roll** starts playback 1 to 16 beats ahead of the punch in and **Post-roll** plays on past the punch out and stops. In a shared session the trim and polarity stay each person's own. With the record button armed and punching at the time selection, the pre-roll and post-roll show as hatched areas on the playlist ruler. A mixer track can be made **record safe** (right-click its record button, or the Arm button in the mixer's input panel): it shows a lock, can't be armed until record safe is turned off, and the setting is saved in the song and shared with collaborators.
- **Recording: rate, solo and audition takes; arm instruments; choose what MIDI records; recover what you just played.** A take lane's header has three rating dots and an **S** that solos the take without changing the comp; right-click a lane to rate, solo, or audition a take from its start. The Record window's **Takes** page lists every track's takes with their ratings and Solo and Audition buttons, in every layout. Ratings are saved with the song, undoable and shared; soloing is listening only. Instrument channels can be **armed** from the channel rack, the Studio playlist's instrument track headers and the Tracker's track headers (Smooth's R buttons are the same switch): what you play goes to the armed instruments and records there. **Recording options > What to record** now also chooses pitch bend, pressure and program changes, each person's own. **Recover what I just played** puts the notes played in the last two minutes while nothing recorded back where you played them. See [docs/recording.md](docs/recording.md#recording-notes).
- **Hardware Insert.** A new mixer effect puts outboard gear in a mixer insert: it sends the track to an extra output pair of the audio device and takes it back from a pair of inputs, with send and return levels and a dry / wet mix. **PING** sends one click and times its way back, and that round trip becomes the insert's latency, so plugin delay compensation lines the gear up with the rest of the mix (an offset trims it). With the send set to **None** it is an audio return for an external instrument that a MIDI Out channel plays, its latency compensated the same way. It works with the system audio on macOS and Linux too: **Settings > Audio > Output channels** opens 4, 6 or 8 outputs, and channels 3-4, 5-6 and 7-8 become extra pairs (Voltage Out's direct mode uses them as well); the default stays stereo. On a device without the pairs it names, and in exports, it passes the sound on unchanged. In a shared session each person keeps their own wiring and round trip. See [docs/midi-devices.md](docs/midi-devices.md#hardware-insert).
- **Mackie Control and HUI surfaces.** In **Settings > MIDI**, a device's controller type can be a control surface: **Mackie Control** (main unit), **extender 1 to 3** (eight more strips each, to the right of the main unit), **Mackie Control, one strip** (surfaces with a single fader that follows the selected insert) or **HUI**. The faders move the mixer inserts' volumes and follow them, the encoders pan (their LED rings show it), each strip has rec arm, solo, mute and select, the bank and channel buttons move the strips along the mixer, and play, stop, record, rewind, fast forward, loop (song mode), metronome and the jog wheel drive the transport. The scribble strips show the inserts' names, the timecode display shows bars, beats and ticks, and the strip meters show the levels. Every change is one undo step, as from the mouse. For keyboards whose transport buttons speak Mackie, the new **Mackie Control transport** controller template maps play, stop, record, loop, metronome, undo and the pattern buttons. See [docs/midi-devices.md](docs/midi-devices.md#control-surfaces-mackie-control-and-hui).
- **MIDI Out plays other channels.** A MIDI Out channel now sends its notes, controller knobs and their automation, program changes, pitch bend and RPN and NRPN knobs to every channel listening on its port, not only to the MIDI output device, and they arrive on the same sample. Every instrument and controller channel, Envelope Mod included, has a **MIDI input** port in its channel settings (Misc tab); it starts at None and older projects open unchanged. MIDI that would go round in a circle is cut. See [docs/midi-devices.md](docs/midi-devices.md#midi-out-to-other-channels).
- **Sustain holds notes.** **Settings > MIDI > Pedals** has a **Sustain holds notes** switch beside Sostenuto and Soft. It stays on, so Gridline's own instruments keep sustaining; turn it off for piano plugins that model their own pedal, and notes end when the keys lift while the instrument gets the pedal and decides. MIDI Out channels pass the pedals on, and recording keeps the pedal as you played it (as the channel's Sustain pedal automation) with the notes as long as the keys were held. See [docs/midi-devices.md](docs/midi-devices.md#pedals).
- **Full MPE.** Recording from an MPE controller keeps each note's pitch, pressure and timbre in the note's bend line and its pressure and timbre lanes. The piano roll's lane under the notes has **Note pressure** and **Note timbre**: drag to paint them, right-drag for a straight line and Alt+drag to take them back to neutral. Notes send their pressure and timbre to plugins as CLAP note expressions, VST3 poly pressure and brightness, or poly aftertouch, and as channel pressure and CC 74 on each note's own channel when a plugin is set to MPE. A MIDI Out channel has an **MPE out** switch that sends every note on its own channel with its own bend, pressure and CC 74. MIDI files keep it too: channels with pressure or timbre are written as MPE tracks, and MPE files open with each note's bend, pressure and timbre. See [docs/mpe.md](docs/mpe.md).
- **Kerf: Mod X, Mod Y and velocity go where you choose.** In Kerf's Classic engine, Mod X, Mod Y and velocity can each be sent to the level, filter cutoff, resonance, pitch, pan or the slice's start point, with an amount (negative turns it around), on the new **MOD** tab of the view column. Moving Mod X or Y now changes notes that are already playing, and each note's own Mod X / Y adds to the knobs. The X / Y pad's captions show the chosen targets. Projects open as before: X on cutoff, Y on resonance, velocity on the level (GitHub #54).
- **Kerf: speed per slice, and slides that glide into the next slice.** Each slice of Kerf's Classic engine has a **speed** (x0.25 to x4, beside its pitch in the region panel): like a tape, x2 plays the slice an octave up in half the time. A slide note to a key that plays another slice now moves on to that slice: it starts at the pitch sounding at the moment of the slide and glides to its own, while the slice before fades out. A slide on a slice played across the keyboard retunes it as before (GitHub #54).
- **Kerf: envelope sets and an LFO.** Kerf's Classic engine has four envelope sets (Main, 2, 3 and 4) on the new **ENV** tab. Each has a volume envelope (attack, decay, sustain, release) and pan, pitch and filter envelopes with an amount (pan, semitones, octaves of cutoff; at 0 they are off). Every slice plays with Main unless you pick another set for it (the field beside the envelope choice shows and sets the selected region's set), so one slice can have its own envelopes while the rest share the global ones. Main's attack and release are the AMP tab's knobs; projects open sounding as before. It also has an LFO on the new **LFO** tab: sine, triangle, rising or falling saw, square or random, at a rate in Hz or synced to the tempo (4 bars to 1/32), with a delay it fades in over, restarting with each note or running free, and a depth for each of volume, pan, pitch (up to 12 semitones) and filter cutoff (up to 4 octaves). At depth 0 it does nothing, so projects sound as before (GitHub #54).
- **Kerf: two slice layers.** Kerf's Classic engine can cut the same loop two ways: layer **B** has its own cuts and its own settings for every slice (gain, pan, pitch, speed, filter, start, end, key, envelope set...). The **A / B** switch beside REGION shows and plays a layer; slicing B (hits, even slices, the beat grid, markers by hand) writes B's own markers and leaves A as it is. Until it has cuts of its own, B cuts where A does. Right-click the switch (or the Regions menu) to copy A to B, send B back to A's cuts, or pick **layer switch keys**: a key that switches to A and the key above it to B, neither of which sounds. The **Slice layer** parameter can be automated. Projects open on layer A, sounding as before (GitHub #54).
- **Kerf: imported slice loops keep their modulation in the Classic engine.** A slice loop imported from another program's project still opens on the Regions engine, which plays it as before. Switched to the Classic engine, it now keeps what the imported state carries: the first four articulator groups become envelope sets (each envelope approximated as attack, decay, sustain and release; the speed envelope moves the pitch), each region plays with its amp group's set, the first group's LFO becomes Kerf's LFO, Mod X / Mod Y / velocity go to the targets their maps were drawn for (Mod X / Y do nothing until mapped, as in the original), and each region's start offset becomes its start point (GitHub #54).
- **Your sound libraries, found and understood.** Gridline checks once whether the usual loop and sample library folders exist on this computer (it never looks inside them, or in your personal folders) and asks once before adding them to the browser. While the browser indexes, it listens to files whose names say nothing about them and finds their tempo, key and sound kind (kick, snare, hat, cymbal, perc, bass, vocal, drums, tonal, fx), in the background and cached. The sound kinds appear as filter chips and tags (in every layout's browser: Clips shows the chips over its file lists, Studio and Smooth on the Sounds tab and while you search), and the search takes `sound:`, `scale:` and `beats:` filters. See [docs/sound-library.md](docs/sound-library.md).
- **DAWproject files.** **File > Export > DAWproject** writes the song as a `.dawproject` file for other music programs, and **File > Import > DAWproject file** (or opening one) makes a new project from one: tempo and meter, channels with their instruments and levels, mixer tracks with their effects, routing and sends, clips with their notes (and each note's pitch, pressure and timbre), audio clips with their files, volume, pan and tempo automation, and markers. Afterwards Gridline lists what it could not carry over exactly. See [docs/dawproject.md](docs/dawproject.md).
- **Speech.** **Speech...** in the channel rack's add menu turns typed text into a voice: pick one of nine voices (robots included) from its chips, shape it with knobs for pitch, speed, intonation and voice size, give it breath, vibrato, a robot sound and ring modulation, and see the last preview's waveform. Enter previews, Ctrl+Enter (Cmd+Enter on macOS) adds a sampler channel playing the speech under the name you give it, Escape closes, and the last voice and settings are remembered. A number in brackets after a word raises or lowers it in semitones (`up(3) down(-2)`), underscores join words, and a Style choice says it naturally, sings every word on one note plus its mark (melodies), or picks a random pitch per word. The file is kept in the Speech folder with a slice at every word, and works like any other sample: in the playlist, **Chop** (the clip menu, or the Chop and stutter window's **File's slices**) cuts its clip into one piece per word, and does the same for other files that mark their own slices. See [docs/speech.md](docs/speech.md#pitch-per-word).
- **Type a value into any plugin control.** Right-click any knob, slider or parameter in Gridline's plugin editors (in the app and in the plugins as VST3, CLAP and AU) and choose **Type a value...**: the box shows the value with its unit, and takes it the way you would say it: `2.5k` or `2.5 kHz`, `-6` or `-6 dB`, `250 ms`, `50%`, `1/4` or `1/8 dotted` on a delay time, `C4`, `30 R`, `4:1`, or a choice by name. Enter applies it as one undo step, Escape cancels, and values beyond the range stop at its ends. See [docs/plugin-window.md](docs/plugin-window.md#typing-a-value).
- **Play Gridline with a game controller.** On a Steam Deck in Game mode (or with any controller once you press a button) the buttons run the main commands: A plays and stops, X undoes, L1 + X redoes, L1 + Y saves, the D-pad steps through the windows, and View opens the command palette. D-pad up and down pick the channel, and a window that is open already comes to the front instead of closing. While a menu, a dialog or the command palette is in front, the D-pad moves in it, A picks and B closes. Menu opens the command pad, a panel of large tiles for transport, undo, save, the windows, note entry, the typing keyboard and the on-screen keyboard, that works with the D-pad and with a finger. R1 turns on note entry: the D-pad and the face buttons play eight notes of the scale on the selected channel (L1 a semitone higher, the left stick moves the octave). In Game mode Gridline's plugin windows open as tabs beside the main view. **Settings > General > Game controller** turns the controller on or off and chooses how plugin windows open, and **Settings > Shortcuts** lists the buttons. See [docs/game-controller.md](docs/game-controller.md).
- **Edit several channels' notes together.** In a piano roll that edits more channels than its target, the selection now spans them all: drag a box over the notes, press Ctrl+A, or Shift+click a note of another edited channel to add it. Dragging any selected note moves every selected note of every channel (Shift+drag copies them), and the arrow keys, transposing, octave moves, quantize, Delete, cut, copy and paste take them all as well, each as one undo step. Pasted notes go back to the channels they came from. A click on a note of another edited channel still makes that channel the target.
- **Groove accents can be automated.** The Groove editor's Accent knob is now a song parameter like the swing amount: right-click it to make an automation clip or link a controller. In song mode each pass of a pattern clip plays with the accent the automation has where the pass starts. See [docs/swing-presets.md](docs/swing-presets.md#automating-the-swing-and-the-accents).
- **Assistants can propose.** The AI assistant window has three levels at its top: Read only, Propose and Allow changes. At Propose an assistant's change waits in the window, described in words, until you accept it (one undo step) or discard it. The window also holds a conversation with the connected assistant: type a request there, and its answers appear below. See [docs/mcp.md](docs/mcp.md#safety).

### Changed

- **Clips, Smooth and Tracker are complete layouts.** The three layouts are no longer marked as previews: each has its own panels, bars and menus, in every build, and all four layouts show the same project, so you can switch at any time. **Clips** puts a launch grid or the arrangement above a mixer, with the notes editor and a device band along the bottom. **Smooth** has the tracks in the centre, a Library of sounds and an inspector with the track's channel strips on the left, and one shared lower pane for the piano roll, steps, audio, mixer and Smart Controls. **Tracker** shows the song as rows of notes typed from the computer keyboard, with a header band of order list, scopes, instruments and buttons, and pages for the song, piano roll, steps, mixer, pads and audio. The two former previews are now called Clips (the one that puts the playlist or pads above the mixer) and Smooth (the one with the tracks in the centre and one shared bottom pane); a layout you chose before stays chosen, with its shortcut set, menus and your changes to them. If you used the Clips or Smooth preview before, the layout opens in its new arrangement the first time; Studio and your other settings stay as they were. In the Tracker, Help > About Gridline opens the Tracker's own About screen, with a button for the licences and credits.
- **The Clips layout gets its own look.** Clips has a compact control bar (the key and scale, overdub and record automation beside record, punch in and out beside the loop range, and **Capture**, **Session record** and **Draw mode**), a browser with its places on the left, their files beside them and tag chips to filter by, and track headers on the right of the arrangement (the name in the track's colour, on and off, solo, arm, volume, pan and a meter), with the return tracks and Main at the foot, each with a lane of its own. The launch grid has fixed-width columns with a stop button under each and Stop all under the scenes, and compact mixer strips under it for every track, return and Main. Along the bottom sit the notes editor and the device band. The notes editor has a clip column with the clip's name, length, meter and launch settings, Fold, the scale, tabs for Notes, Envelopes and MPE, envelopes drawn over the notes, and a button that pops it out into its own window. The device band shows the selected track's instrument and effects side by side, each with a picture of what it does (the EQ curve, the filter response, the compressor's and limiter's curves, the reverb's decay, the delay's echoes and more) that can be dragged to set it, and its main knobs; a click opens its whole editor in a panel above the band. Devices can be selected, folded, cut, copied, pasted, moved along the chain and swapped for another, and an installed plugin shows Gridline's own sliders for up to 64 of its parameters (**Configure** picks them). Installed plugins' own windows can open when you add one, several at once, showing only the selected track's (Settings > Interface; Ctrl+Alt+P hides or shows them all). Select an audio clip and the band shows its settings, its loop and its waveform instead. Menus, Settings and the dialogs are flat and set on one grid. The Studio layout is unchanged. See [docs/plugin-window.md](docs/plugin-window.md) and [docs/themes.md](docs/themes.md).
- **The channel pitch knob is in cents and works on every instrument.** The Pitch knob in every instrument window's channel strip now reads in cents (+100 ct is a semitone, -2400 to +2400) and takes any value in between: drag, Shift-drag for fine steps, double-click to reset or type a value. Notes already sounding follow the knob and its automation smoothly, on Gridline's own instruments and on plugins: through each note's own tuning where the plugin has it (CLAP and VST3 note expressions), and otherwise as MIDI pitch bend, added to bend lines and the pitch wheel, over the channel's new **Bend range** (Misc tab, 2 semitones by default: set the plugin's own bend range to match). Older projects open sounding the same (their whole semitones become cents), and scripts keep `pitch` in semitones with `pitchCents` beside it.
- **An idle project costs close to nothing.** Instruments that are silent with no notes to play now rest: they stop using the processor until a note, a MIDI message or the transport wakes them, on the same sample the note starts on, after their tail has ended, so the sound is unchanged. Muted channels rest too. Playback now shares a block out over several processor threads only when it holds several heavy plugins (before, every thread waited for the slowest plugin, so one large synth cost its time on every thread), and only when that work is a large share of the block's time. While a plugin runs in its own process, Gridline now sleeps until the plugin's block is ready instead of keeping a processor busy waiting for it (macOS and Linux). The clipper now rests after a second of silence, as the EQ, delay and reverb do. While nothing happens the interface draws about ten frames a second instead of every display refresh, and returns to full rate on any input or sound. **Options > Rest silent instruments** turns resting off, and **Keep running when silent** in a channel's menu keeps an instrument that makes sound on its own running. See [docs/freeze.md](docs/freeze.md#resting).
- **Track Receipt calculates much faster.** Calculate used to play the whole mix, every instrument and effect, on one processor core, which took minutes for a long project (longer than the song itself on a busy computer). It now plays only what reads your samples: instruments that use no file, mixer effects and automation that only change levels are left out, audio clips only note which part of their file they play, the files are read on several cores at once, and the end of the song plays on only while a sample is still sounding. A 4½-minute project with 32 sample channels and 300 audio clips now takes a few seconds instead of about three minutes, and the results (used parts, lengths, shares, the spreadsheet and the PDF) are exactly the same. Effects that play a file themselves and modulation links keep the full mix, as before. The progress page also shows about how long is left.
- **The pads window is now called Pads.** The window that launches the clips of the live area, and its entries in the View menu, the playlist menu, the command palette and the tooltips, now read Pads (before, Live pads). Saved window layouts and collaboration keep working, and Live mode keeps its name.

### Fixed

- **MIDI devices plugged in while Gridline runs are picked up.** A keyboard or controller connected after Gridline started used to need a restart (on macOS even **Rescan devices** did not see it). Gridline now notices MIDI devices plugged in or out while it runs: a new one opens as it would at startup, and unplugging one releases the notes and the sustain pedal it held, so nothing sticks.
- **Smooth moves regions across several tracks at once.** Regions dragged down in the Smooth layout now move across several tracks, onto the spare tracks below the last one too (in a new project with one track they could not move down at all). In every layout, a track that does not take the dragged clips leaves them on the nearest track that does while they go on following the pointer, and a drag carries on when a pane opens or closes under it.
- **The Clips arrangement moves clips by dragging their body.** A press on a clip's body moves it, MIDI and audio alike; Shift+drag copies it, a click selects it alone and Alt+drag selects time inside it. A clip moved to another track stays selected, and clips dragged from the launch grid to the arrangement never land on a track of the other kind.
- **Clips: effects onto any strip, instruments onto the chosen track.** Effects dragged from the browser now land on any strip of the grid's mixer, Main and the returns included, and on the device band's drop place; with Main or a return chosen, a double-clicked effect goes on it and the band shows its chain. An instrument double-clicked in the browser goes onto the chosen MIDI track (or a new one) instead of a new channel. Notes drawn in the clip band no longer move the view under the pointer, and **View > Stage** opens the Stage in Clips.
- **Smooth's top bar meter no longer flickers.** The master level meter in Smooth's top bar flashed empty between audio buffers while the song played; it now rises at once and falls smoothly, like the strip meters.
- **Plugin scans on Windows.** Most plugins could fail to scan on Windows, crashing, timing out or failing to start, while they worked in other programs. The scanner now prepares plugins as Windows hosts do (OLE on the plugin's thread and a message loop, the host context given to the plugin factory), keeps a plugin's result when the plugin misbehaves only while its scan process ends, no longer rejects protected plugins from their file alone, finds a bundle's binary when its name differs from the bundle's, and searches inside a folder named like a plugin bundle that holds plugins. The first plugin of a file gets two minutes before it counts as hung (a first start may check a licence), and a plugin that crashed or timed out is tried once more, alone, after the others. Every failed scan is now written to `plugin-scan.log` in Gridline's settings folder (on Windows `%APPDATA%\gridline\plugin-scan.log`), whatever the debug log setting; the plugin manager shows its location under a failed plugin.
- **Plugin pop-up menus on Windows.** A plugin's own pop-up menus could close at once in its window until the plugin had been moved to the sandbox and back: Gridline could give the keyboard back to the plugin's last control when its window came to the front, which closed a menu the same click had just opened.
- **A crash after edits while instruments rest.** Playback could crash a moment after an edit, such as a new Stage room made with the settings of a room that holds many tracks, when a resting instrument (one that is silent with no notes to play, a stand-in for a plugin brought in from another format for example) was asked about its notes: it still read the settings of the version of the project it last played, which the edit had replaced and freed. An instrument at rest now keeps those settings until it plays again.
- **Exports no longer crash on a plugin's saved text.** Some hosted plugins (a reverb with a list of impulse names, for one) save text that looks a little like a file name; the Track Receipt pass that runs with every export took it for a Windows path and asked the file system about it, which failed with "File name too long" and stopped the export with a crash report. Text that cannot name a file (lines, names longer than the system allows) is now left alone, the receipt can no longer stop an export, and file checks on names that come from projects, plugins, drops and the command line no longer throw.
- **A new project's first export no longer clips.** The New project's starter kit (kick, clap, hat, snare and synth) played every instrument at full level, so hits that landed together went past full scale: a short song from the kit exported with thousands of clipped samples. The kit's channels now start lower (kick, clap and snare about 7 to 8 dB down, hat and synth about 4 dB), so four hits together peak near -2 dBFS, and the master of a new project ends with the Limiter at a -1 dB ceiling, as the Beat starter template already did, to catch the rare overs without squashing the kit. Projects and templates you already have are unchanged.
- **Volume and pan automation no longer slows exports or changes other tracks.** While a mixer track's or a channel's volume or pan automation moved, the whole song was rendered in very short pieces: an export took up to several times longer, and instruments and effects that never see that automation could sound slightly different from the song without it. Gridline now renders those stretches in full-length pieces and moves the volume and pan in the same small steps as before, so the automated track sounds exactly as it did and every other track sounds exactly as it does without the automation. Automation of other parameters (effect knobs, EQ, instrument settings) still renders in short pieces.
- **Collaboration between two homes that can't connect directly.** Each computer now learns whether its router is a symmetric NAT (a new public port for every destination) when it makes an invite or joins, and the invite and reply codes carry it. When one side is symmetric and nothing opens a way in, the join window says within seconds that the two routers can't connect directly and what works instead (a TURN relay you run yourself, with a new step-by-step guide, a forwarded port, a private network that both computers join, or a collaborator who reaches you both), instead of trying for 15 minutes; the inviter sees the same when the reply code arrives. A second reply code with new addresses now replaces the first one (it used to be ignored, so the connection kept trying the old addresses). Address servers have backups: when one does not answer, the next in the list is asked (Settings > Collaboration > **Backup servers**), and **Test my connection** says which ones answered. A new **UDP port** setting, with "My router forwards this UDP port to this computer", lets collaborators reach a computer through a port forwarded by hand, and IPv6 addresses are always kept in the codes. A TURN user name or password without a server says "TURN server missing", and **Test my connection** now tries the TURN server when one is set, waits up to 15 seconds for the router's automatic port opening, and says which method the router refused or ignored. "Cone NAT" no longer reads as a promise that it will work. When the person you invite sends a reply code with no public internet address, the invite now says the problem is on their computer instead of a general hint. A TURN relay user name and password with no relay address now say that no relay is used (GitHub #42).
- **Controllers drive the knobs of built-in plugins.** A knob in the window of a built-in plugin, such as a MIDI Out controller knob, had no way to link Envelope Mod, Peak Follower, X-Y Pad or another controller, only a MIDI device. Its menu now has **Link to controller** as every other knob does, and **Remote control settings** has an **Internal controller** section to pick one. A MIDI Out knob linked this way sends its CC as the controller moves. A MIDI Out controller knob, and its value under it, now shows the value automation or a linked controller such as Envelope Mod gives it, as it changes, and so does every knob, slider and value box in the windows of Gridline's own plugins: with a controller linked, also while the song is stopped. A knob linked to a controller shows the small link dot (GitHub #60).
- **The piano roll shows the play position in song mode.** The play line, its marker in the ruler and the mark in the scroll bar showed only while the pattern played in pattern mode. In song mode they now show wherever a clip of the pattern is playing, at the pattern's own position, and Follow the pattern position pages along with it (GitHub #70).
- **Loupe keeps the selection after every edit that moves the audio.** Stretching or varispeeding a selection left the selection at its old length, so it covered only part of the new audio; it now covers what it became, longer or shorter, and so does a paste over a selection. The selection and the play cursor now keep covering the same sound after a cut or delete before them, Trim to selection (the selection becomes the whole file left), Trim side silence, Resample, Insert silence and a paste with no selection. Undo brings back the selection an edit started from, and redo the one it left (GitHub #69).
- **Step recording goes back, and held notes grow.** While step recording in the piano roll, Left (or Shift+Left) moves the step cursor back one step, as Right moves it on, and a click or drag on the piano roll's ruler places the step cursor there. Holding a note or a chord while pressing Right makes it one grid step longer per press (on the 1/16 grid, C held with Right pressed twice is three steps, a dotted eighth), and Left takes a step back off; the step cursor's tint shows the length as it grows, and releasing the keys writes the notes as one undo step. This works in every layout's piano roll (GitHub #71).
- **Platter's scratches are sharp.** Quick scratches came out smeared: the record followed the jog wheel and the mouse through heavy smoothing, so a baby scratch lost a fifth of each stroke and lagged the hand by up to 36 ms, a chirp lost a third, and short flicks or quick mouse strokes were almost gone. The record now follows the hand from the timing of its moves, so a wheel stroke comes through nearly whole about 15 ms behind the hand (an audio buffer later) and turns a few ms after the wheel does, flicks of 20 to 40 ms keep most of their travel, and a mouse scratch follows a frame or two behind the pointer. A steady hand still plays a steady speed, slow drags and normal playback sound as before, and nothing clicks.
- **Plugin windows keep their place and tidy their header.** A plugin window closed and opened again comes back where you left it instead of in the middle of the screen. A preset picked from the window's menu (Presets, Load preset from file, Reset to default) now shows in the preset box, and the previous and next buttons go on from it instead of from the first preset. An effect's bypass button and mix knob line up with the window's right edge, also when they wrap onto their own row, an editor narrower than its window sits in the middle instead of against the left edge, an installed plugin's name in the header sits on the row's middle, and the resize corner stays clear of the editor. In the Smooth layout, an instrument window's two header rows no longer lie over the top of its editor.
- **Panel tabs fit the same on native Wayland.** Where panels cannot pop out into windows of their own (native Wayland, or with **Allow windows outside the main window** off), the pop-out button at the right of each tab bar is now shown dimmed instead of left out, and its tooltip says why. The tab bars are as wide as everywhere else, so a narrow column no longer shows a sliver of a tab it has scrolled away.
- **The first switch into a layout is quick on big projects.** The first visit to a layout drew every icon it had not shown before at its exact size in that one frame, a few milliseconds each (the Smooth layout's track icons and control bar on a big project), so its first switch took about 30 ms where later ones took under 10. Icons new to a layout now stand in at a size already made during the switch frame, under the switch's snapshot, and get their exact size over the next frames: on a 2000-clip project the first switch into Smooth now takes about 7 ms.
- **Channel rack names stay readable.** With a 2-bar pattern in the floating channel rack (the demo song at 1920x1080, for example) every channel name was cut to three letters (Ope..., Sha..., Haz...). The name buttons now keep the room the names need, up to about ten letters; the steps of a pattern of up to 32 get one pixel narrower so the whole pattern still fits, and a rack too narrow for both scrolls its last steps under the time scroller. Longer names still show in full in their tooltip.
- **New from template lists Empty project once.** File > New from template showed Empty project twice in every layout: the built-in empty project, and a shipped Basics template with the same name. The Basics template is now called Empty with mixer tracks, which says what sets it apart (sixteen unused mixer tracks ready to route); the built-in Empty project, with your project defaults, keeps its name.
- **Voltage Out no longer says direct output needs a particular driver.** In Direct mode with no extra output pairs open, it now says "No extra outputs open" (the system audio device can open extra pairs too, under Settings > Audio).

## 0.7.6

### Added

- **The Stage view of the mixer.** **Mix | Stage** at the left of the mixer's toolbar shows your tracks standing on a stage seen from where you sit: left and right is the pan, near and far the distance (further back is quieter, duller, narrower and roomier), the oval under a track its stereo width. Drag tracks to place them; drop one on another to share its spot, and tracks that share a spot sit together in a tray you drag them out of again, so tracks never cover each other. Dragging on the empty stage draws a selection box with a count of the tracks it holds (Shift adds, Ctrl or Cmd flips tracks in or out, Esc puts the selection back). The panel under the stage has knobs with words for one track, several or the whole stage, with the space's size, depth, room width and level, and **Spread out** and **Arrange by sound** show where every track would go before you apply it as one undo step. Arrange by sound looks at what plays on each track and how it sounded, and marks a track it is unsure of. Projects start with No space, where distance and focus are kept but not heard; pick one of nine spaces from the **Space** button (small room to church, a plate or open air), each tuned as a stage, and the Room track (an ordinary mixer track with Gridline's reverb) is made then. Six stage presets, Focus and a pan law that keeps a stereo track whole when it moves to the side come with it. Everything is automatable, undoable and synced with collaborators, and projects that never use the Stage sound exactly as before. See [docs/stage-view.md](docs/stage-view.md).
- **Stage rooms.** A big project can group its mixer tracks into rooms, for example one for each song of an album, each with its own stage: its own space, back of the stage, room width and echoes. The rooms column runs down the left of the Stage in every project, even one with a single room. A tab with an arrow on its edge slides it out and back, and dragging its edge sets the width, down to a slim rail of room floors: make a new room from the one you are on or from one of six templates, and right-click a room to rename, colour, reorder or delete it or save it as your own template. A room is deleted only once its tracks have moved to another room, after you confirm. Drag a selection of tracks onto a room to move them all at once (and back again), or use **Bring tracks in...** to pick them by arrangement, pattern, colour or name. Moved tracks keep their places, effects and routing and take on the new room's sound, in one undo step. Each room has headphones like the channel rack's: click them to solo the room and click others to add them, or right-click to hear one room only. Soloing rooms is for your computer only and is never saved or shared. The Mix view gets a room colour line under each strip and a filter for the room shown. Projects with one room are saved exactly as before. See [docs/stage-view.md](docs/stage-view.md#rooms).
- **Chater, a dreamy glitch, glitter and sparkle effect.** Chater keeps the last bars of its track in a rolling capture and breaks gently into them by chance on the tempo grid, on the input's own hits or both: soft stutters, reverse swells, tape stops, scrubs, jumps and skips that can blur and wash into the space or, with the Glitch tile up, cut sharp. Around the breaks it adds pitched grain sparkle, a shimmer tail, six ringing crystal resonators and a lifted halo on the highs, then damps, warms and wobbles the sound like a worn tape (wow, flutter, ensemble, tape age, quiet hiss and crackle) and sends it into a long diffuse hall with shimmer and Freeze. Eight macro tiles drive it all, the glitch tape shows each break over the audio it replaced, and two sways, a follower and eight links move any control. Breaks repeat exactly from the seed and the song position, so renders match playback. It comes with 40 presets in eight banks by source (pads, vocals, keys, plucks, drums, ambient, lo-fi and glitch), dice with locks and history, and an editor in its own colours that works in dark and light themes. See [docs/plugins/chater.md](docs/plugins/chater.md).
- **Draw stepped, linear or smooth in the automation editor.** The automation clip editor's toolbar now has the curve chooser of the piano roll's automation lane, and the two share it: pick **Stepped**, **Linear** or **Smooth** in either one and new points and strokes in both use it. Gridline remembers the choice. With points selected, the chooser's menu also sets their curve in one step, as a point's right-click menu does, and the editor's curve menus now start with the three common curves. See [docs/automation.md](docs/automation.md#drawing-curves).
- **OSC in and out.** Gridline can receive Open Sound Control messages, so touch surfaces on a phone or tablet, other music software, modular and lighting tools can drive it: play, stop, record, tempo, the position and the loop; mixer volume, pan, mute, solo, sends and effect slots; channel volume, pan and mute; notes to play any instrument; any plugin parameter by number or name; patterns and markers. "Link to controller" learns an OSC address just like a MIDI control, with the same range, curve and invert options, and the link is saved with the project. Feedback can go back to the surface so its faders and buttons follow what happens in Gridline. Switch it on in **Settings > MIDI > OSC**: it is off by default and listens on this computer only until you allow the network. See [docs/osc.md](docs/osc.md).
- **A better Open and Save dialog.** The file dialog now has places on the left: this computer's drives and volumes (USB sticks, network drives and discs with their own icons and the free space), Home, Desktop, Documents, Music and Downloads, the project's Recorded and Rendered folders, favourite folders you pin with the star, and recent folders. A path bar shows where you are: click a part to jump there, or click into it and type a path, with Tab to complete. Back, Forward and Up, a list with Name, Size, Kind and Modified columns that sorts by any of them, icons for projects, sounds, MIDI files and presets, a filter box and a hidden files switch come with it, and the keyboard works throughout (arrows, typing to jump, Enter, Backspace). In a Save dialog the name box holds the name alone, with the chosen type's extension shown beside it and added when the file is written. The dialog remembers its size and the last folder of each kind of dialog. See [docs/opening-files.md](docs/opening-files.md#the-open-and-save-dialog).
- **Rearrange mixer tracks and playlist tracks by dragging.** Drag a mixer track by its name plate, or a playlist track by its header, to a new place; several selected tracks move together, an insertion line shows where they land, and Esc cancels. Routing follows the tracks, not their numbers: sends, sidechains, the Room, effects that send to or listen to another track, send automation and controller links keep pointing at the same tracks, so the project sounds exactly the same. Playlist tracks take their clips, settings and links along, and groups stay together. **Move left / right** (Alt+Left / Alt+Right) in the mixer and **Move up / down** (Alt+Up / Alt+Down) in the playlist move the selected tracks one place. Each move is one undo step and reaches collaborators. See [docs/mixer.md](docs/mixer.md#moving-tracks) and [docs/playlist.md](docs/playlist.md).
- **Search in the plugin pickers.** Clicking a mixer effect slot, or adding or replacing an instrument or effect from a menu, now starts with a search field: type part of a name, a category or a format and the list shows the matching plugins, built-in and installed, best first. Enter loads the first one, Escape closes the picker, and small typing mistakes still find it. See [docs/mixer.md](docs/mixer.md).
- **The Stage view of the mixer.** **Mix | Stage** at the left of the mixer's toolbar shows your tracks standing on a stage seen from where you sit: left and right is the pan, near and far the distance (further back is quieter, duller, narrower and roomier), the oval under a track its stereo width. Drag tracks to place them; drop one on another to share its spot, and tracks that share a spot sit together in a tray you drag them out of again, so tracks never cover each other. The panel under the stage has knobs with words for one track, several or the whole stage, and **Spread out** and **Arrange by sound** show where every track would go before you apply it as one undo step. Arrange by sound looks at what plays on each track and how it sounded, and marks a track it is unsure of. Projects start with No room, where distance and focus are kept but not heard; pick one of nine rooms (small room to church, a plate or open air), each tuned as a stage, and the Room track (an ordinary mixer track with Gridline's reverb) is made then. Six stage presets, Focus and a pan law that keeps a stereo track whole when it moves to the side come with it. Everything is automatable, undoable and synced with collaborators, and projects that never use the Stage sound exactly as before. See [docs/stage-view.md](docs/stage-view.md).
- **Play a pattern clip transposed, softer, later or quantised.** A pattern clip's right-click menu has **Playback**: transpose it in semitones, raise or lower its velocity, delay it in ticks or quantise its notes to a grid as it plays. The pattern stays as written, so other clips of the same pattern play it unchanged; the clip's title shows what is set, and **Reset** clears it. Each change is one undo step and reaches collaborators.
- **Collapse all folders in the browser.** A button beside the plugin button at the top of the browser folds every open folder and section at once, keeping your search text. It is also in the browser's right-click menus. See [docs/browser-keys.md](docs/browser-keys.md#collapse-all-folders).
- **The typing keyboard remembers whether it was on.** Gridline now opens with the typing keyboard on if it was on when you closed it. **Settings > MIDI > Typing keyboard > When Gridline starts** can instead always start it **On** or **Off**. See [docs/typing-keyboard.md](docs/typing-keyboard.md).
- **Scripts read the meter at any position.** In project scripts, `project.song.bar(tick)` and `project.song.beat(tick)` give the length of a bar and a beat in the meter in force at that tick; without a tick they still give the song's meter at its start. See [docs/scripting.md](docs/scripting.md).
- **Go to what a collaborator is on.** In a shared project, right-click someone in the Collaboration panel and choose **Go to what they are on** to select the channel, mixer track, pattern or clip under their pointer and show it in your own window layout, whichever layout they use. Their cursor also shows at the same channel, mixer track or playlist track when they work in a panel your layout does not have. See [docs/collaboration.md](docs/collaboration.md).
- **More panels in View > Panels.** An inspector for the selected channel and mixer track, a library of instruments and effects to add, lists of the project's markers and of its tempo and meter, a device chain that lists the selected instrument and its mixer track's effects and opens their windows, a clip panel, track scopes, an info box, a files list and project notes can each be opened from View > Panels as a floating window. They are closed until you open them, and the rest of the window stays as it is.
- **Octave commands for the typing keyboard.** Settings > Shortcuts lists Typing keyboard octave 1 to 8, each setting the typing keyboard's octave at once. They have no shortcut unless you give them one.
- **Why a plugin window closed.** Each time a plugin's interface window closes, Settings > Debug notes why (its close button, the plugin being reloaded, the interface closing itself, or Gridline), which helps track down a window that opens and closes at once.

### Changed

- **Plasma's Patch view, redone.** The Patch view is now a calm canvas with no writing on it: the sound reads left to right (sources, shape, amp, effects, out, the sends under the amp) with every movement source in use as a tile below it. Every line runs from a dot on one box's edge to its own port on the next box by the shortest way round the others, with no dashed lines, no lines through boxes and none running backwards; a link runs from the top of its tile to the bottom of the box it moves. Boxes show how many links move them; point at a tile to see one path to each control it moves with the amounts, or at a box to see what moves it, and the rest fades. Drag a tile's dot onto a box and pick from a short list of its controls to link it (a new link starts at 25 %), drag a link's end off its box to unlink it, and drag an amount to change it. Boxes and tiles move freely, snap to the grid and their neighbours, and their places are saved with the sound. **Clean up** sorts everything back into a tidy flow (no overlaps, no lines through boxes) in one undo step, and **Fit** frames it. See [docs/plugins/plasma.md](docs/plugins/plasma.md#patch).
- **Plasma opens at its full size.** On a 1920 x 1080 screen or larger, Plasma now opens at 100 % so its larger text is shown as designed, whatever the plugin window size in Settings > Interface; on a smaller screen it is reduced just enough to fit. A size picked in its window menu (Editor size) still wins. Every instrument window is also shorter: the menu and A/B buttons sit on the Plugin / Misc tab row when there is room, and a channel without note processors shows one slim row with Add note processor instead of an empty panel.
- **Plasma's text is larger and easier to read.** Plasma keeps its clean layout, and every label, value, dial name, block title, section head, the parts and library at the side, the tabs and the play bar are a step larger and keep a clear size even when the editor is shown smaller to fit the screen. Quieter notes and hints are brighter so they read in every theme. Dials take the room their names need, an empty "add a layer or filter" spot is compact, and the blocks in a row share its width evenly. The sound is unchanged.
- **Plasma's blocks have a full coloured border.** Every block in the Synth panels, the Effects lanes, the Play page and the Patch view, and the large editor a block opens into, now has a border in its colour all the way round instead of a coloured line along its top only. A selected block shows a heavier border with a soft glow, and a block that is turned off shows its border quieter.
- **A click brings a window to the front.** Pressing any mouse button anywhere on a floating window (the piano roll, channel rack, mixer, browser, a plugin window, its knobs and editor included) now brings it in front of the others and gives it the keyboard, the first time and every time. With several plugin windows open, clicking one puts it on top. Docked panels stay docked and take the keyboard; dialogs that must be answered stay on top, and drags already under way are not interrupted. See [docs/detachable-windows.md](docs/detachable-windows.md#input).
- **The chord stamp has its own button.** It now sits beside the piano roll's menu button with a stamp icon, and is always there however narrow the piano roll is. Click it to pick a chord from a compact picker (recent chords first, chord types in groups, scale chords, inversion); the stamp turns on with that chord, and the button shows which one. Click it again or press Esc to turn it off. See [docs/piano-roll.md](docs/piano-roll.md#the-chord-stamp).
- **MPE pressure and timbre now act note by note.** On an MPE controller, pressing harder on one key raises that note alone, and sliding one finger up or down brightens that note alone, on nearly every built-in instrument; the notes you hold beside it stay as they are. Notes' pressure and timbre lanes play the same way. A released note keeps its last values while it fades. Drum kits, the decks and scratch players, the mono step bass, Plasma and instruments playing their own sequence still answer pressure and timbre as a whole. Notes without expression sound exactly as before. See [docs/mpe.md](docs/mpe.md).
- **Everything follows the meter in force.** The live launch grid counts beats of the meter at the transport position, and the metronome, count-in and plugin bar position in Live mode follow the song's meter changes too. In the playlist, chopping clips every bar or beat, duplicating and pasting by whole bars, painting and dropping clips, adding a marker every few bars, placing a new pattern on a track, finding a free spot after a clip, merging pattern clips, stutters, imported loops and recorded automation clips all use the bars and beats of the section they are in, and so do the automation clip editor's grid, ruler and snap, the browser's drop hint and the project preview's bar count. Tools that work on a pattern's notes (chord progressions, the riff and random tools, keeping notes by beat or bar) use the pattern's own meter. The piano roll's toolbar shows the pattern's meter, lit when its first clip starts in a section with another meter; click it to change the meter. Songs without meter changes behave exactly as before.

### Fixed

- **Creating an automation clip no longer closes Gridline.** Right-clicking a volume or pan knob in the channel rack and choosing **Create automation clip** crashed the app (GitHub issue #58). The cause was that every edit of the whole project copied all of it, so a window still drawing a pattern or channel read the old copy; such edits now keep everything they do not change in place, which also makes them faster on big projects.
- **More edits keep Gridline running.** Some windows went on drawing from the project as it was before an edit made in the same moment, which could close the app: routing a channel to a free mixer track from its rack row, dropping a file or instrument on a rack row, dragging mixer tracks to a new place, moving or copying an effect onto another mixer track, adding a mixer track with **+**, a pattern's automation clip moved to the playlist from its channel rack row or from the piano roll, channel rack or pattern list menus, duplicating or adding a layer child, and undo or redo from the slicer's own buttons. These edits now take effect before anything is drawn from the project again.
- **Small memory safety fixes.** The crash report window no longer reads its session after letting go of it when it closes, which could make the report window itself fail. The Hall reverb's classic editor shows its three freeze modes (Off, Freeze, Infinite) instead of a fourth position with a stray label, which also happened in the browser's editor previews. The key strips of the scratch sampler and the tracker, the image synth's canvas, and the interface icons no longer compute out-of-range positions when the mouse is outside the window or a shape has a nearly flat edge.
- **The keyboard works as soon as Gridline opens on Linux.** On some Linux desktops the keyboard did nothing for the first minute or two after Gridline started: text fields took no typing and Space did not play. Keys that reach Gridline before the desktop says which window has the focus now go to the main window, and the window is no longer hidden and shown again at the end of loading, which could leave it without the focus. (GitHub issue #52)
- **The main window tiles on Hyprland and other tiling window managers that decide once.** On Linux, Gridline now starts in its main window, an ordinary resizable window from the moment it appears, and shows the loading screen inside it. Window managers that choose whether a window floats only when it first appears, such as Hyprland, no longer leave Gridline floating. (GitHub issue #33)
- **The main window opens the way you left it.** Gridline now remembers the main window's size and place, and whether it was maximised, and opens that way next time, as it already did for the panels inside it and the windows popped out of it. If the saved size no longer fits (a display unplugged, a lower resolution), the window opens at the largest size that fits the display it opens on. A window left in full screen opens maximised.
- **A plugin's window stays in front when it opens.** On Linux desktops that keep new windows from taking the focus, a plugin's own window could open behind the main window, so it seemed to flash and close, and the next click on its channel closed it. It now always opens in front of the main window and stays there.
- **Controls along the bottom of a smaller plugin editor can be clicked.** Any control along the bottom of a plugin editor shown smaller than its full size could not be clicked, such as Plasma's play bar and its Keyboard button (Alt+K) on a 1440 x 900 or 1280 x 800 screen. They can now.
- **Plasma's keyboard drawer takes its own clicks and looks the part.** Clicks, drags and the mouse wheel over the drawer no longer reach the controls under it, at every editor size and in a popped-out window, and the controls along the bottom of a reduced editor no longer pass clicks to the panel below the editor. The drawer is redrawn: bend and mod wheels in recessed slots whose grip turns with them, a lit value and the value shown while they move (double-click resets, right-click gives the usual control menu); bend up, bend down and the trigger octave as clear fields with minus and plus; and a keyboard with shaded keys, octave names on each C, keys lit as they sound (from the mouse, MIDI or the song), the layers' key zones above it, velocity by where you press a key (lower plays louder) and gliding: hold the button and slide across the keys to play each in turn, with no key left sounding when you let go, press Escape, close the drawer or the window, or switch away. The drawer also shows in the Patch view, where it used to stay blank while a box was selected. The Keyboard button has a cleaner piano icon in line with its text.
- **Plugin windows keep their own controls at the normal size.** When a built-in plugin's editor is shown smaller or larger, only the editor itself changes size: the channel name, instrument and mixer route, the Plugin and Misc tabs, the preset and A/B row and the note processors stay at the interface size. Plasma's echo names its left and right times plainly.
- **Every built-in keyboard follows the mouse.** Holding the mouse on a key and sliding across the keys now plays each key in turn, the one left behind stopping as the next starts, on the on-screen keyboards of Lattice, Twin VA, the Multisampler and the other built-in instruments, the channel window's preview keyboard, Kerf's key pads, the Tracker Sampler's key map, the SFZ key strip and the Scratch moves, as it already did on the piano roll. The key strips of FM Duo and Warm Trio, which did not play at all, now play too. No key is left sounding when you press Escape, move the pointer out of the window, switch to another app or close the editor while holding a key.
- **Import from URL is more dependable.** A download a site refuses for a moment (HTTP 403, common on video sites) or a connection that breaks off is now tried again, up to three times, instead of failing at once. A film's surround track no longer comes in as a six-channel file the clip plays only the front left and right of: the stereo track is taken, and a source with only surround sound is mixed down to stereo. Playlist items a site lists only by number are named by their own titles, a video link opened from a playlist imports that video instead of the playlist's first item, and titles a site gives as HTML come in as plain text. Every failure says what went wrong and what to try (check the link or the connection, wait and try again, update yt-dlp, or reinstall the tools), a page that is not found says so instead of blaming the connection, and the error screen has **Copy details** with the command that failed and its output, for a bug report. Gridline also hands an installed JavaScript runtime (deno, Node.js or bun, also where their installers put them in the home folder or in Homebrew's folders) to the downloader, which some video sites need for their full list of formats. See [docs/import-url.md](docs/import-url.md).
- **Import from URL works again on macOS.** When Gridline.app had been dragged out of the downloaded disk image, macOS stopped the downloader and converter that come with it the moment an import started, and the import failed with an unclear message. Gridline now makes its own copies ready to run (or uses a copy in its own tools folder when the app cannot be changed), so links import as they should. **Settings > File > Import from URL** has **Reinstall the tools**, **Set up now** installs both programs when either is missing, and **Update yt-dlp now** reports when the copy that comes with Gridline is already current, or says what went wrong and what to try when a newer yt-dlp could not be installed (for example waiting a while when GitHub is limiting requests).
- **Projects from older FL Studio versions open with their clips on the right tracks.** Projects saved by FL Studio 10 or earlier, whose playlist had 99 tracks, used to open with every clip 100 tracks too low, while the track settings stayed on the right tracks. The number of playlist tracks is now taken from the version that saved the project (99, 199 or 500), or from the clips themselves when the project does not say, so clips and track settings land on the same tracks. (GitHub issue #51)
- **Link to controller on an installed plugin's parameters.** Right-clicking a parameter on an installed plugin's Parameters page now offers **Link to controller** and its link settings, as built-in knobs do, so an X-Y pad, a Peak Follower or Voltage In can drive it. See [docs/cv-gate.md](docs/cv-gate.md#cv-to-any-parameter).
- **Alt+L and Ctrl+Alt+L in the mixer now work.** The mixer track menu's **Select** items showed these shortcuts, but the keys did nothing. With the mixer focused, Alt+L selects the channels routed to the focused track and Ctrl+Alt+L (Cmd+Alt+L on a Mac) selects the tracks routed to it. Both can be changed under Options > Keyboard shortcuts. See [docs/mixer.md](docs/mixer.md#selecting-tracks).
- **Plugins see a meter change on its first sample.** A meter change in the middle of an audio block used to reach plugins from the next block; the block is now split at the change, so a plugin's bar and time signature are right from the change on.
- **Plugins see the right meter after a loop.** When the song loops from a section in one meter back into another, a plugin now gets the meter, bar and position of the loop start from the first sample after the wrap, instead of from the next audio block.
- **Swinging an audio clip follows its section's meter.** Grooving an audio clip to the song's swing counts the bars and steps of the meter where the clip starts.
- The Draw tool's tooltip in the piano roll now says that Shift+click and drag sets a new note's length.

## 0.7.5

### Added

- **Meter changes across the song.** A song can now change its time signature as it goes, say a verse in 4/4, a bridge in 7/8 and an ending in 6/8. Add a change from the playlist ruler's menu, with Alt+Shift+T at the song position, or by double-clicking the new meter lane above the ruler, which shows once a song has a change. Click a change to edit its meter, name and start bar, drag it to another bar line (hold Alt to place it freely), or right-click it for more. The playlist's grid, bar numbers, snapping, the position display, the metronome, the count-in and the bar position sent to plugins all follow the meter in force. Compound meters such as 6/8, 9/8 and 12/8 click every eighth with a lighter accent on each group of three. A change inside a bar leaves a short bar, drawn hatched, which keeps its number. A meter is notation only: clips and notes never move or change length, and the song sounds the same. Each pattern can follow the song's meter or have one of its own (**Meter** in the pattern menus), and new patterns made at a change take its meter with steps that stay sixteenths. Meter changes save with the project, go through FL Studio and MIDI files both ways, become cue points in WAV exports, can be made from scripts and the MCP tools, and reach everyone in a shared project. MIDI import can also split a file into one pattern per meter section. See [docs/meter-changes.md](docs/meter-changes.md).
- **Warp markers on audio clips.** The playlist's new Warp tool (W) pins points of an audio clip to the timeline: click to add a marker, which lands on the nearest transient, and drag it to move that part of the audio while the sections on both sides stretch to fit with their pitch kept. Shift+drag slides the audio under a marker instead, and double-click removes one. The clip menu's **Warp markers** can add markers at every transient or quantize the audio to the grid with a strength you choose. Warped clips play the same in playback, renders and exports, keep their markers when stretched or reversed, save with the project and can be edited by two collaborators at once; FL Studio export writes one stretched clip per section. See [docs/warp-markers.md](docs/warp-markers.md).
- **Drum kits in the `.h2drumkit` format.** Packed `.h2drumkit` kits and unpacked kit folders (a `drumkit.xml` with its samples) load onto Abacus: each instrument becomes a named pad with its velocity layers, round robin, mute groups as cut groups, level, pan, pitch and envelope. Double-click a kit in the browser or drag it onto the channel rack or an Abacus window. The browser shows a kit's instruments, each one playing with a click, and a report after loading names the kit's author and licence and anything that could not be carried over. Every version of the kit file loads. See [docs/drum-kits.md](docs/drum-kits.md).
- **Swing presets and grooves.** A preset menu now sits beside the channel rack's Swing knob: pick a factory feel (Gentle 16ths, Easy shuffle, Deep pocket, Triplet 16ths, Lilting 8ths, Triplet 8ths, Behind the beat, Ahead of the beat, Loose hands, Backbeat accents, Late hats), save your own, and import or export them as small files to share. A preset can swing 8ths, 16ths or 32nds whatever the pattern's steps, and can set its own timing and accent for each step of a repeating cycle; the new Groove editor (View menu, or the preset menu) lets you draw both. Grooves can be taken from a pattern's notes, a MIDI file or an audio clip's transients, and an audio clip can be swung to the song's groove through warp markers. Presets also show in the browser (double-click or drag onto the rack), the Tools menu and the command palette, and the piano roll's quantize tool uses them. Applying a preset is one undo step and reaches everyone in a shared project. Projects without a preset play exactly as before; FL Studio export writes the swing amount where FL can play it the same and says when a groove stays in Gridline only. Importing FL Studio's presets also brings in its quantize grooves as swing presets.
- **Voltage In: control voltages into Gridline.** A new controller reads pitch, gate, clock and four CV inputs from a DC-coupled audio interface. The pitch and gate play notes into any channel (pick it under **Play into**), timed to the sample, with gate threshold and hysteresis, 1 or 1.2 V/oct, snapping to semitones or a scale, glide, and legato or retrigger. Its eight outputs can drive any parameter through **Link to controller**, hosted plugins included, and a clock input can set the tempo and start and stop the song. See [docs/cv-gate.md](docs/cv-gate.md).
- **Voltage calibration.** A new window, opened with **Calibrate** in Voltage In or Voltage Out, checks whether the interface passes steady voltages, fits the round trip from an output back into an input, and tunes an output's volts per octave with a tuner. Calibration is kept on this computer for each audio device and channel, never in the project.
- **More from Voltage Out.** New sources (a linkable value, run and reset), the interface's full-scale voltage, fine trims per side, and a direct mode that sends the voltages straight to an extra output pair without the mixer (with the ASIO driver on Windows for now). Existing projects sound exactly as before.
- **Browse samples with the keyboard.** Click in the browser, then use the Up and Down arrows to walk through its rows: each sample you land on previews at once, replacing the one before and following the Sync button. Left and Right fold and unfold folders, Enter loads a sample into a new sampler channel as a double-click does, and Page Up, Page Down, Home and End jump through the list, which scrolls to keep your place. W and S also move up and down while the typing keyboard is off. See [docs/browser-keys.md](docs/browser-keys.md).
- **Split and layered instruments.** A layer channel now gives each child a key zone and a velocity zone with crossfades, a transpose and a solo, and two more ways to share notes: **Cycle** (round robin) and **No repeat** (random, never the same child twice in a row). Its Plugin tab is a layer editor with a lane per child, zone bars to drag, **Split** and **Reset**, and eight macro knobs that each turn any controls of the children at once. Layers save as `.gllayer` presets with their instruments, effects, zones and macros, and four built-in ones are included; drag one from the browser onto the channel rack. See [docs/layers.md](docs/layers.md).
- **Slide notes on every instrument.** A slide note now glides the notes it meets on every built-in instrument, drums with a pitch included, and on plugins: the note moves smoothly to the slide's pitch over the slide's length, and a slide never starts a note of its own. Instruments that cannot glide a single note bend their sounding notes instead. Every engine of Tercet and Lattice, the kicks, the clap, the membrane drum, the pad sampler, the slicers and the scratch sampler (with pitched keys) glide too, DCO Synth and Plasma follow a slide in a straight line, and synths that read pitch bend themselves are bent once, not twice. In the piano roll, Shift+S turns slide mode on and off (also in the command palette), and a faint arrow shows which notes each slide moves. MIDI Out now passes on pitch bend, channel pressure, key pressure and controllers. See [docs/slide-notes.md](docs/slide-notes.md).
- **SFZ instruments in the Multisampler.** The Multisampler plays `.sfz` instruments as they are written: every opcode of SFZ v1 and v2 and the widely used extensions is read, with region and group logic, keyswitches, round robins, release regions, pedals, envelopes, LFOs, controller modulation and curves, both filters, the EQ bands, noise, lo-fi, built-in waves, wavetable oscillators and the instrument's own effects. Opcodes Gridline has no counterpart for, unknown words and missing samples are listed in the editor and never stop the instrument from loading. The editor shows the region map, keyswitches and a knob for each named controller, and can convert the instrument to editable zones. The browser lists `.sfz` and `.sf2` files as multisample instruments: click to hear one, double-click or drag it onto the rack, a channel or the Multisampler; **File > Import > Multisample instrument** does the same. Zipped projects carry the instrument with its samples. See [docs/sfz.md](docs/sfz.md).
- **MPE on Gridline's own instruments.** Tick **MPE controller** in **Settings > MIDI** and an MPE keyboard or pad surface plays every built-in instrument note by note: sliding a finger bends just that note (48 semitones by default), pressing harder raises its level and sliding up and down (CC 74) brightens it. Each channel's settings have an **Expression** section to choose what pressure and timbre do (the instrument's choice, level, brightness or nothing), how much, and whether notes bend on their own. An SFZ instrument in the Multisampler hears pressure and timbre through its own aftertouch and CC 74 opcodes. Notes can also carry pressure and timbre lanes, saved with the project, kept by note edits and readable and writable from scripts. Without MPE turned on nothing changes. See [docs/mpe.md](docs/mpe.md).
- **Per-note pitch for plugins.** The **Processing** tab of a plugin's window has a **Per-note pitch** choice: Automatic (the plugin's own note tuning where it has one), MPE (each note on a channel of its own, so slides and bend lines move single notes on MPE instruments, with a bend range of 2 to 96 semitones), Channel pitch bend, or Off.
- **Slides in MIDI files.** Exporting a pattern with slide notes to a MIDI file writes them as pitch bends of the notes they glide.
- **Native Wayland.** Settings > Interface > Window system can now run Gridline on Wayland itself instead of through XWayland (it applies the next time Gridline starts). Plugin interfaces then open in windows of their own on XWayland instead of not at all, panels stay inside the main window, and the setting explains what each choice means. The default stays Automatic: on a Wayland desktop Gridline runs through XWayland, so plugin interfaces sit inside their plugin windows and panels can be detached. See [docs/wayland.md](docs/wayland.md).
- **Freeze channels and mixer tracks.** Right click a channel, a mixer track or a linked playlist track and choose **Freeze**: its sound is rendered once and its plugins unload, so it costs no processing time, while its volume, pan, sends and their automation stay live. A mixer track's freeze also unloads the channels and tracks that play only into it. **Unfreeze** brings back the plugins exactly as they were. A snowflake marks a frozen unit and shows the render's progress; an edit the render depends on plays it live and renders it again a second later (or, with the option off, keeps the old render with an amber mark), and opening a frozen plugin asks to unfreeze it first. Pattern mode, live mode and playing it on the keyboard load it live for the moment. Freezes are shared in collaborative projects and go into zipped projects unless **Leave out frozen audio** is on. See [docs/freeze.md](docs/freeze.md).
- **Hibernate plugins.** **Hibernate** unloads a channel's or mixer track's plugins on this computer without a render (marked with a moon); they load again by themselves when their editor opens, a few seconds before the song plays them, or when you play them, and unload again after 30 seconds unused. **Tools > Macros** can hibernate every unused plugin at once and wake everything again, and an option does it automatically.
- **Select and reset many mixer tracks at once.** With the mixer focused, Ctrl+A (Cmd+A on macOS) selects every insert track and Ctrl+D goes back to one. Double-clicking a fader or knob of a selected track, or choosing its **Reset**, resets that control on all selected tracks as one undo step: volume, pan, stereo separation and the strip EQ. The track menu has **Reset selected tracks**, for those controls together or one by one. See [docs/mixer.md](docs/mixer.md).
- **Scroll bars in the piano roll.** A slim scroll bar above the ruler shows every note of the pattern at a glance, with the playback position: drag it to move through the pattern, click beside it to jump a page, drag either end to zoom with the other end staying put, and double-click it to fit the pattern. A second bar left of the keyboard scrolls the keys, marks each pitch in use, and its ends change the key height. They work like the playlist's. The wheel over the bar and the ruler now scrolls sideways, and the piano roll scrolls up to eight bars past the end of the pattern. The automation clip editor has the same time bar, showing the clip's curve. See [docs/piano-roll.md](docs/piano-roll.md).
- **Scroll through mixer tracks with the wheel.** Over the empty part of a strip or the track names, the mouse wheel now moves the mixer sideways, as a horizontal or Shift wheel does, smoothly and at the playlist's speed. Over a fader or knob the wheel still changes that control.
- **Edit in Loupe from the browser and the channel settings.** Right click an audio file in the browser and choose **Edit in Loupe** to open it in Loupe on its own. The file itself is never changed: your edits stay in Loupe, ready to drag onto the playlist or the channel rack, send to the playlist or save as a new file. A sampler channel's settings window also has an **Edit in Loupe** button beside **Load sample...**; every edit you make comes back to the channel, as with **Edit sample in Loupe** in the channel's menu.
- **Loupe's auto-scroll has its own default.** Settings > Interface has **Loupe: Follow the playhead while playing**. The auto-scroll toggle beside Loupe's waveform (and in its View menu) changes the same setting, so your choice is kept for every Loupe and the next session.
- **REX2 and Apple Loops.** Gridline now opens sliced loops in the REX2 format (`.rx2`) and Apple Loops (`.caf`), and reads the loop information in AIFF and WAV loops. The browser shows a loop's own tempo, key, slices and tags (category, genre, descriptors) and finds them in searches. A REX2 loop dropped on the channel rack or the playlist becomes a Kerf channel cut at its own slices with a pattern that plays each slice on its beat, so it follows the song tempo without stretching (hold Ctrl on the playlist for a plain audio clip). A loop that states its tempo becomes a sampler or audio clip that follows the song tempo with its pitch kept; undo once to keep it as it is. REX2 audio is decoded by Gridline itself on every system. See [docs/loop-files.md](docs/loop-files.md).
- **Darker themes and white text.** Settings > Theme > Brightness now goes all the way down to pitch black, in the dark and the light theme, and the text stays readable on the way. A new **White text and glyphs** option draws text, browser folders and idle icons in pure white on dark panels. The top bar, browser folders and icons, audio waveforms, plugin window bars and the title bar the desktop draws above Gridline all follow the theme now, so no light bar is left over a dark theme. The default dark and light themes look as before. See [docs/themes.md](docs/themes.md).


### Changed

- **Imported meter changes now shape the grid.** FL Studio and MIDI projects that already had time signature markers now show their bars, beats and metronome in each marker's meter, where earlier versions kept the song's first meter all the way through. Nothing in the song moves. Changing the meter at the song start keeps existing patterns in their old meter unless you tick **Also change the meter of existing patterns**. Projects without meter changes look, save and sound exactly as before; a project with meter changes opened in an earlier version of Gridline keeps its changes as plain time signature markers, though patterns with a meter of their own take the song's meter there. Shared projects need everyone on this version: an older collaborator is told to update when joining.
- **Plasma has a new editor.** Five tabs (Synth, Effects, Links, Play, Setup) give every setting one home. The Synth tab shows the sound as blocks in signal order (up to three layers, Root, Texture, two filters, the amp) with the modulation under them (LFOs with large shapes, envelopes, macros, key and touch, chance), each block with its live picture, an on light or link dot, More, fold and remove; a Simple / Full switch folds or shows the secondary controls. A parts sidebar at the right lists what you can add (Layers 2 of 3, LFOs 1 of 10 and so on) and a library of tables, LFO shapes and sounds: drag a part into the synth to add it, a table onto a layer, a shape onto an LFO. Each layer's table display is edited in place (drag through the table, 2D or 3D, the morphs shown live). Effects get their own tab with lanes for the main chain and both sends. A Patch view (Tab) draws the same sound as boxes and wires. The LFO editor spans the whole editor, and the keyboard drawer (Alt+K) slides up with new bend and mod wheels. The top bar's Library opens a full page of tables, LFO shapes and sounds with pictures, filters and previews. Each block's menu opens its advanced panel, resets it, copies and pastes its settings to another block of its kind, loads or saves a layer's wavetable and shows it in the Patch view. The LFO and envelope editors are redrawn as large panels with quick shapes, cards and their links. Sounds, projects, automation, MIDI links and collaboration work exactly as before, and every sound plays the same. Parts that are not in use now cost no processing time: a one-layer sound takes a fraction of the time of a sound with everything on.
- **Shorter right-click menus.** The channel, mixer track, channel rack, playlist track and audio clip menus and the Tools menu no longer need scrolling: each section keeps its most used commands, and the rest sit in a submenu named after the section (for example **Fill**, **Steps**, **Instrument and routing** and **Properties** for a channel; **Stereo and polarity**, **Routing**, **Group** and **CPU** for a mixer track; **Composing**, **Macros**, **Freeze and hibernate** and **Clean up** in Tools). Every command is still there, with the same shortcut, and the command palette still finds them all. Commands that can never apply are left out instead of greyed (the sample commands on a channel without a sample, **Disarm** when nothing is armed, and only the one of **Make an audio track** and **Drop its audio track link** that applies). See [docs/context-menus.md](docs/context-menus.md).
- **A headphones button on every channel.** Each channel rack row starts with a headphones button again, where the green light used to be. It shows soft green while the channel is on and grey while it is muted, and glows while the channel plays. Click it to mute or unmute the channel. Right-click it and only that channel plays, its button turning amber; right-click it again and every channel goes back to how it was, also the ones that were already muted. Right-clicking another channel while one plays alone moves the solo there. Unmuting another channel yourself ends the solo: the amber goes, your change stays, and the next right-click starts a new solo. Ctrl+click (Cmd+click on macOS) also solos, Shift+click selects, and each of these is one undo step. The headphones button is now the one place to mute and solo: the light between the name and the steps only shows the channel's sound, glowing while it plays and dark while it is silent or muted, and no longer reacts to clicks. The knobs, the mixer track number and the name move a little to the right to make room.
- **The channel rack sets automation apart.** When a pattern has automation clips, a thin line with a small "Automation" caption now sits between the instrument rows and the automation rows, so you can tell them apart at a glance. Drop a channel on that line to move it to the end of the instrument rows.
- **Adjust a selection in Loupe without starting again.** Each edge of the selection now has a small grip: drag an edge to move just that edge (the pointer shows it can be dragged). Shift-click extends the selection to where you click, or from the play position when there is no selection yet. A click that moves the mouse a pixel or two no longer leaves a tiny selection behind; it only sets the play position.
- **Loupe plays what you see.** A new selection made while Loupe plays is heard at once: the loop follows the new selection straight away (playback carries on where it is when that is inside the new selection, otherwise it goes to its start), instead of looping the old one until Play is pressed again. Clicking the waveform or the ruler while playing jumps there, and Play always starts from where you last clicked. A song transport that Loupe follows starts from there too. With loop points set and Loop on, playback starts at the play position too: from before the loop it plays on into the loop and then loops it, and from past the loop it plays on to the end, so a click while looping always jumps where you click.
- **Loop works everywhere in Loupe.** Loop (or L) was only available with Loupe in a mixer slot; on a channel's sample or a file from the browser, Play went through the selection once. Loop now plays the selection, the loop points or the whole file over and over there too, with no gap, starting from the play position, and turning Loop on or off while playing takes effect at once.
- **Scrubbing in Loupe works everywhere.** With the Scrub button on, or holding Alt, dragging in the waveform plays the audio at the speed and in the direction you move, up to four times normal speed; dragging along the ruler scrubs too. It now also works when Loupe edits a channel's sample or a file from the browser, not only in a mixer slot, and the play position stays where you let go, so you can find a spot by ear and then play, mark or cut from there.
- **Loop a cut clip from where it was cut.** Holding Ctrl (Cmd on macOS) and dragging the edge of a pattern, audio or automation clip that shows only part of its content (it was trimmed at either end) now repeats the part the clip showed, whatever the cut point. Dragging the edge back to the cut point in the same drag gives back the plain clip exactly as it was, with no loop; the edge snaps to that point so it is easy to hit, and inside it the clip is simply shorter. With the left edge, dragging out loops the part and sets where its loop starts. Several selected clips loop together, each from its own cut point, and the whole drag is one undo step. FL Studio export writes such a loop as repeated clips of the cut length.
- **Recordings draw as they record.** Loupe now draws a take while it records, from its first moment, in its own waveform colours with a red line where the recording has got to; Seltmann's recorder draws its take the same way. While the recording still fits, it grows from left to right; once it reaches the right edge, the view keeps fitting the whole recording into its width, smoothly as it grows, so you always see all of it, even on an hour-long take. When recording stops, the finished take shows in the normal view. While Loupe records, the readout under the waveform shows the take's length and peak level.
- **Edit automation points in the piano roll.** The automation lane under the piano roll now works like the automation clip editor: select points with the Select tool or Ctrl+drag, move them, erase them with the Delete tool, copy, cut and paste them (also between the lane and the automation editor), quantize them and set their curve from a right-click menu. A small chip under the lane's name chooses whether drawing writes stepped, linear or smooth values; linear and smooth lines are just their two ends. **Simplify points...** thins dense automation, such as recorded controller moves, to a few linear or smooth points within a tolerance you choose, with a live preview. The lane can be resized by dragging the bar above it. See [docs/automation.md](docs/automation.md).
- **Recorded controller moves take far fewer points.** Moves recorded from a MIDI controller are thinned as they are written, within 0.4 % of what you played, as knob moves already were, so a take no longer holds one stepped point per message.
- **Main buttons no longer look pressed.** The main action of a window or dialog (Start in the render dialog, OK, Save, Create, Accept and the rest) is now a raised button filled with the theme's highlight colour, and it only sinks for the moment you click it. Buttons that switch something on show it as a lit inset, and a button you are holding down looks held, so the three are easy to tell apart in every control style and both themes. Mode switches in a few plugin editors that always looked switched on now look like ordinary buttons showing their value.


### Fixed

- The chord progression editor fits its window again: its Accept, Reset and Cancel buttons are no longer cut off at the bottom with a scroll bar beside them.
- **Gridline keeps running when the program reading its output stops** (started from a terminal into a pager that was closed, or from a launcher that stopped listening). It used to end at its next message.
- **Collaboration works on OpenBSD.** Invites made there had no public address, so nobody outside the local network could join: Gridline's network port could not reach IPv4 addresses, which is how home connections and address lookup servers are reached. It now uses IPv4 there.
- **An SFZ instrument edited twice in quick succession plays the latest edit.** On file systems that keep file times to the second, a second save within that second went unnoticed and the instrument kept playing the earlier version. The file's size and contents now count too.
- **Collaborators' cursors no longer dim during a long pause in drawing.** A cursor dims after a few seconds without moving; a frame that took seconds to draw (a slow computer, a busy moment) counted as that time and dimmed a cursor that had just moved.
- **MIDI export of a later part of the song starts in the right meter.** Exporting a range that begins after a time signature change wrote the song's first meter at its start; it now writes the meter in force there.
- **A stuck MIDI system no longer stops Gridline.** When the computer's MIDI service hangs or refuses to start, Gridline used to freeze at startup or quit. It now starts as usual without MIDI devices, and audio, projects and everything else work. **Settings > MIDI** says what happened, Gridline tries again on its own, and **Retry now** asks again at once; your devices open as soon as the service answers. See [docs/midi-devices.md](docs/midi-devices.md).
- **Shared projects keep "Swing piano roll notes".** Switching it on or off now reaches everyone in a collaborative project.
- **Channel rack group menu.** Adding channels to a group, making, renaming or deleting a group from the rack's group menu could crash Gridline; it no longer does.
- **Deleting mixer tracks.** Deleting a mixer track that sits between other tracks, or several selected tracks at once, from the track's right-click menu crashed Gridline; it no longer does. Sends to and from the deleted tracks and the channels routed to them are updated, and one undo brings them all back. The menu no longer shows a Del shortcut that does nothing.
- **Right-click menus that add, move or remove things.** Cloning, freezing, unfreezing, deleting or moving a channel from its right-click menu, and inserting, moving, soloing or deleting mixer tracks, cloning or resizing playlist tracks, and inserting, splitting, moving or deleting patterns from their menus could crash Gridline or draw the wrong thing for a moment; these edits now take effect on the next frame and no longer do.
- **The typing keyboard keeps its octave.** Over a long session the octave could move up or down by itself. Now only a press of an octave key changes it, one step per press: holding the key, a key reported twice, or keys you hold while the keyboard focus moves between Gridline's windows (on Linux these came back as new presses) no longer step it. A note you hold while the focus moves keeps sounding without starting again. Leaving Gridline lets go of every key and modifier, so nothing stays held when you come back. Also, while the typing keyboard is on, a shortcut on one of its keys alone (no Ctrl, Cmd or Alt) now does nothing until you turn it off: keypad minus and plus only change the octave and no longer switch the pattern, minus and equals only change the velocity and no longer zoom, and single-letter shortcuts play notes instead. See [docs/typing-keyboard.md](docs/typing-keyboard.md).
- **Changes made in an installed plugin's own window now stick.** Turning a knob, dragging a slider, choosing from a menu or flipping a switch in the interface of a VST3 instrument or effect (also one running in the sandbox, and Windows plugins run through a bridge on Linux) could jump straight back to the value it had before: Gridline handed the plugin its previous value again in the moment before the project took the new one, so a drag kept being pulled back and a menu choice was undone. This showed most on Linux and Windows, where plugins are VST3 rather than Audio Units. The plugin's own change now stays, it is still one undo step per change, and automation, controller links and Gridline's own knobs still move the plugin's controls.
- **The song position's time format and Show played chords now stay as chosen.** Picking minutes and seconds, timecode, a timecode frame rate or bars and steps from the song position's right-click menu went straight back to bars and beats, and turning on Show played chords switched itself off again. The choice now sticks and is remembered the next time Gridline opens.
- **The main window tiles on tiling window managers (Linux and the BSDs).** Gridline's window opened floating on i3, sway, Hyprland, bspwm and other tiling setups, because it starts as the small fixed size loading window and the window manager kept treating it that way. Once loading is done the window is now handed to the window manager again as an ordinary resizable window, so it is tiled, placed and sized like any other application. The loading window and dialogs still float, as they should. On other desktops nothing changes.
- **Joining a collaborative project from another network.** When both computers sit behind home routers, the join needs the reply code, and it used to work only if that code came back within about half a minute: by the time it arrived through a chat, both computers had stopped trying and their routers had closed the way in. Now the join window and the invite keep trying on their own (for up to 15 minutes), so a reply code that takes minutes to come back still connects, and an invite that sat in a chat for a while keeps its address open. Both windows show what is happening, for how long and what to do next, and a failed or refused join says why in plain words (the invite expired, was used or cancelled, the other computer runs another version, this computer has no public address, a router or firewall blocks direct connections) with what to try. Invite and reply codes now survive what chat apps and mail programs do to them: line breaks, invisible or non-breaking spaces, typographic dashes, quoting and a capitalised start; a code that arrived cut off or changed says so, and a reply code pasted where an invite goes (or the other way round) says where it belongs. When the usual address server does not answer, Gridline asks a second one, and this also works on Linux computers without IPv6. See [docs/collaboration.md](docs/collaboration.md).
- **Dragging audio out of Loupe onto the channel rack or the playlist.** Loupe's window usually covers much of the channel rack and the playlist, and letting go over it dropped the audio back into Loupe itself, so nothing seemed to happen. While you drag audio out, Loupe now turns see-through and lets the drop reach whatever is under it, and it no longer accepts its own audio.
- **Edit sample in Loupe on a Kerf channel with named regions.** Loupe opened such a channel's sample empty ("Cannot open"); it now opens the sample, and its edits come back to the channel with the region names kept.
- **Cut groups and mono work on the Sampler.** A channel set to be cut by another now stops when that channel plays, and mono now ends the previous note, also when the earlier note was a short step whose one-shot sample was still ringing (before, only notes still held down were cut, so most drum steps rang on). This works the same for notes played live from the computer keyboard, a MIDI keyboard or the pads, which used to ignore cut groups, mono and the voice limit altogether. A cut is exact to the sample and fades out over a few milliseconds, so it never clicks. The voice limit now counts ringing one-shots too. The built-in drum instruments also stop when cut, where before a cut had no effect on them.
- **Pitched samples cost far less processing time.** Every note the Sampler plays at another pitch than its root, or from a file at another sample rate than the project (a 44.1 kHz sample in a 48 kHz project), now takes about a quarter of the processing time it did, and notes pitched up about half, with exactly the same sound. Holding a few notes on a long sample could push the audio load to 100% on some computers, and one-shot notes played again and again, which each play to the end of the file, added up quickly. The drum sampler, the slicer, the granular instruments, the multisampler and the other sample players, and pitched or stretched audio clips, gain the same way.
- **Knobs follow every drag.** Knobs over whole numbers or choices no longer stick when you drag slowly or hold Shift for a fine drag: the piano roll tools (Randomize: Octave, Range, Max notes, Bars; Limit; Riff), the channel settings and envelope pages, the step tools, the chop window, the tracker and sampler editors and the slicer's Choke now move with the pointer from where you grabbed them and stay where you let go. Choice knobs no longer jump on the first pixel of a drag, the wheel moves whole-number knobs one step a notch (trackpad scrolling adds up), and a double-click on the piano roll tools' whole-number knobs puts them back on their default.
- **Large LV2 bundles load.** A bundle that holds hundreds of plugins in one folder used up gigabytes of memory within seconds while Gridline checked it, so its plugins never appeared and the check started again at every launch. Gridline now reads each plugin's own description files once and shares them, closes each plugin as soon as it has been checked, and looks through your other LV2 folders once instead of once per plugin, so the whole bundle is checked in about the memory of one plugin and is remembered afterwards. A plugin in such a bundle that will not start is now listed on its own with the failed plugins, and the rest of the bundle loads. A VST2 shell of many plugins is also checked one plugin at a time.
- **Files dropped on Gridline on Wayland land where you let go of them.** They used to land where the pointer was before the drag began.
- **Opening a file from the file manager brings the running Gridline forward on Wayland.** A second launch now hands over the token the desktop gave it, so GNOME and KDE let the window come to the front instead of only showing a notice.
- **No double interface size on Wayland.** A session that sets GDK_SCALE or QT_SCALE_FACTOR for every program no longer makes Gridline's interface twice as large when it runs on Wayland itself; the display scale comes from the compositor there.
- **A plugin that misbehaves while it is scanned can no longer use up the computer's memory.** Gridline checks every installed plugin in a separate helper process the first time it starts, while you work. A plugin that got stuck in a loop while it loaded could make that helper, or a program the plugin started itself (such as a bridge for Windows plugins), grow without limit until the whole computer ran out of memory, often within seconds of opening the demo song. Each plugin's check now has a memory limit that scales with the computer's memory (a quarter of it, between 2 and 8 GB), and it is stopped early if the computer is close to running out of memory, so a check can no longer push the computer into swap. A plugin stopped this way is listed with the other plugins that failed, as "used too much memory while loading", and is skipped by later scans until you retry it or rescan everything. Programs a plugin starts during its check or in the sandbox are now always ended with it, never left running. Checking a CLAP file that holds many plugins also takes far less memory, as each of its plugins is closed once it has been described instead of all of them staying open together.
- **M4A samples have their exact length on Linux and the BSDs.** AAC files in .m4a decoded with FFmpeg no longer carry up to a tenth of a second of extra silence at the end, and no longer start late: Gridline now reads the start delay and the real length the file states and trims to the sample, as macOS and Windows do, so loops close cleanly and tempo fitting lines up.
- **The loop badge by the pointer.** The badge that shows a Ctrl (Cmd) edge drag will loop is now larger, so its loop arrows read as arrows instead of a small ring, sits below and to the right of the pointer, clear of the resize arrows, is drawn crisply at every interface size and stands out in both themes, and appears only where a drag of that edge really loops: not over a clip's body, not on the left edge of a clip at the very start of the song, and during a drag only while the clip loops. It appears and goes the moment the key is pressed or released. The loop mark in the title bar of a looping clip is larger and readable too.
- **A sampler's start and end handles now trim its audio clips.** Moving the START or END handle on the sample page changes what every playlist clip of that channel plays, in playback, renders, exports and bounces, and the clips' waveforms, lengths, loops, trims and slips follow. The handles can no longer be dragged past each other, the waveform at the top of the channel settings is now the one you drag them on, and the sample page no longer waits for a long file to load. The sample page's processing (normalize, remove DC, polarity, swap stereo and the fades over the region) and its precomputed effects now also reach the clips, as they do the notes.
- **Reversing an audio clip keeps its own audio.** A trimmed clip used to play another part of the file once reversed; it now plays the same audio backwards.
- **FL Studio projects with trimmed samples.** Audio clips on a channel whose sample start was moved in FL Studio now open at the right place, and export back the same way; warped clips are written to FL Studio as one stretched clip per section.

## 0.7.4

### Added

- **Chromebook support.** Gridline installs on Chromebooks in ChromeOS's Linux development environment, with the Linux `.deb` for Intel and AMD Chromebooks or for ARM ones (MediaTek, Qualcomm); every release is now installed and started on Google's own Chromebook Linux image before it is published. On a Chromebook a new installation starts at 48000 Hz with a 1024 frame buffer, which is what the Chromebook's Linux sound system runs at, the file dialogs get a **Shared folders** button and explain how to share folders with Linux, and the MIDI settings say how to give a USB MIDI device to Linux. See [docs/chromeos.md](docs/chromeos.md) for the install steps.
- **Debian support.** The Linux `.deb`, AppImage and `.tar.gz` now install and run on Debian 11, 12 and 13 and on Ubuntu 22.04 and later, for Intel, AMD and ARM computers, and on Chromebooks whose Linux is still Debian 11; every release is installed and started on each of them before it is published. See [docs/debian.md](docs/debian.md) for the install steps.
- **Keyboard layout for the typing keyboard.** Settings > MIDI and the typing keyboard menu now let you pick Standard (QWERTY), QWERTZ, AZERTY, Dvorak, Colemak or Follow the computer; the keys are named after that layout and still play by where they sit. Standard is the default.
- **Window layouts (preview).** Choose how the main window is arranged in Settings > Interface, in View > Window layout or from Layout on the welcome screen. Studio is the arrangement you know and stays the default. Live and Logic are marked as previews: they arrange the windows and bring their own shortcuts and menus, and more of each style follows in later updates. Every layout keeps your theme: the slate look, or the colours, accent, control style and interface size you chose, stay the same whichever layout you pick. Live puts the browser on the left, the playlist and the live pads as one main view (Tab switches between them) with the mixer under it, and the editors and channel settings along the bottom; the status bar gets Editor, Channel and Mixer toggles. Logic puts the tracks in the centre with the browser on the left, one pane at the bottom that the mixer and the editors share (opening one closes the other, and each keeps its own height), the undo history on the right, and a two-row top bar with the menus above the pane toggles, the transport, the position, tempo and metre display and the modes.
- Each layout can bring its own shortcuts and menus; two ticks in the chooser let you keep yours. Live uses single keys such as O for the metronome, M for the typing keyboard and Ctrl+D to duplicate. Logic uses single letters for the panes and the transport (B browser, X mixer, E editors, P piano roll, R record, K metronome, Return to the start), and its menus read File, Edit, Track, Patterns, Navigate, Record, Mix, View, Tools and Help, with the settings in the menu on the logo. On macOS the Logic shortcuts tell Command from Control. Every menu command stays reachable in every layout, and Settings > Shortcuts shows which shortcut set is in use; your changes to shortcuts are kept per set.
- Each layout remembers your own changes to it in its own file, and switching back restores them. The layout is your own setting: projects never store or change it, a project saved in one layout is the same file as in any other, collaborators can each use their own, and the welcome screen looks the same in every layout.
- **Projects open with whichever format of a plugin your computer has.** A project made with the Audio Unit of a plugin now opens on a computer that has only its VST3, VST2 or CLAP version (and the other way round), with that version and its settings. Gridline checks that it really is the same plugin: the plugin's ids where the formats share them, its name and maker, whether it is an instrument or an effect, its outputs and its parameter names. The plugin's own saved state moves into the other format where the plugin allows it; Gridline then reads the parameters back, and if they do not match, sets every parameter that has the same name instead. Automation follows its parameters. The open message lists every plugin that opened in another format and what was carried over. When the match is not certain, nothing is swapped: the plugin's window lists the possible matches and you pick one. Projects now remember every format each plugin was installed in, so a project can go back and forth between computers. Your preferred format in the plugin manager decides when several are installed. FL Studio projects use the same matching, and now carry the plugin's settings over to the other format too.
- **Gridline plugins open live in FL Studio.** When you export an FL Studio project, Gridline instruments and effects that FL Studio has no exact counterpart for (Seltmann, Plasma, Platter, Junction and the rest) can now be written as the matching Gridline Suite plugin with all their settings. With the Gridline Suite installed, FL Studio opens them live and editable instead of as rendered audio. Samples the plugins use travel inside their settings (up to 64 MB of files per plugin), so they play on the other computer too. Choose how in **Settings, Project, FL Studio export**: Gridline Suite plugins with muted audio copies (the default: each instrument also gets a muted copy of its channel playing it as audio, for computers without the Suite), Gridline Suite plugins only, or rendered to audio as before. **File, Export, FL Studio project** shows the choice and can change it for one export or for the project. The export report lists how each channel and effect went. Gridline reads these plugins back as its own when it opens the project again, with their exact settings, whether or not the Suite is installed. `gridline export-flp` and `export-flp-zip` take `--gridline-plugins fallback|suite|render`.
- **Tracker modules open as projects.** Open an .xm or .mod file like any project (File > Open, the browser, a drop on the window, the start screen or `gridline render`) and Gridline converts it: every instrument becomes a channel with the new Tracker Sampler, holding its samples, envelopes, key map, vibrato and fadeout; every note becomes a piano roll note; the order list becomes playlist clips, one per stretch of a pattern as the module plays it, so pattern breaks, jumps and loops play in order. Speed and tempo changes become tempo automation, the global volume automation of the master volume, and a song that loops gets a loop marker. Each note keeps the effect column of the rows it sounds through, so slides, vibrato, arpeggios, retriggers, note delays and the rest play as the module does, with the same pitch tables, volume ramps and interpolation. The converted project opens from the cache, the original file is never changed, and Save asks where to save the project.
- **Tracker Sampler**, a sampler instrument for tracker instruments: up to 16 samples on a key map, forward and ping-pong loops, volume and panning envelopes, fadeout and auto vibrato, a choice of interpolation (none, linear, cubic, sinc), linear or period-table pitch, and click removal. Notes you draw or play on it use its own ticks per row. It also plays as an ordinary sampler: drop audio files from the browser or the desktop onto it to add samples, then name, reorder or remove them and set each one's volume, pan, fine tune, transpose and root key. The selected sample shows its waveform, where you drag the sample start and end and the loop points, pick no loop, forward or ping-pong, and zoom and scroll. The volume and panning envelopes are editable (add, move and delete points, set the sustain point and loop, switch them on or off), fadeout and auto vibrato (shape, sweep, depth, rate) are knobs, and dragging across the key map gives those keys the selected sample. Played notes follow their fine pitch, pan and the pitch wheel, and stereo files play in stereo. A new Tracker Sampler stays silent until you drop a sample, pick one of its built-in sounds or choose one of its six presets. Imported modules sound exactly as before. The Tracker Sampler is also part of the Gridline Suite, for other DAWs.
- **More Tracker Sampler settings.** Name the instrument; keep six volume and six panning envelope shapes of your own in numbered slots (a click uses one, a right click keeps the current envelope there; a volume slot also keeps the fadeout and vibrato); play any sample at 8 or 16 bits; copy a sample into a free slot; add a sample from a file with Add file... at the end of the samples list, just as dropping the file adds it. A MIDI panel sends the notes the instrument plays to your MIDI output on a channel and program of your choice, sets how far the pitch wheel bends, and can mute the instrument's own sound.
- **Edit samples in the Tracker Sampler.** Drag across the waveform to mark a range, then use the edit menu (the button beside the zoom buttons, or a right click on the waveform): cut, copy, paste over the range or where you clicked, crop, delete or silence the range, reverse, fade in or out, a volume ramp from one level to another, normalise, remove DC offset, resample by semitones (the transpose follows, so the pitch stays), echo, mix another sample in, crossfade the loop, trim what follows the loop, select all and zoom to the range. Every edit can be undone; the edited audio is saved next to the project and travels with it, its zip and collaboration.
- **Hear a sample with one click.** Clicking a sample in the Tracker Sampler's list plays it once through the instrument at its own pitch; click it again or press Esc to stop, and a click on another one plays that instead.
- **The Tracker Sampler's key strip lights up** every key that sounds, from the piano roll, the song, the typing keyboard, MIDI and the strip itself; pressing a key on the strip plays it.
- `gridline import-module <file> -o <project>` converts a module into a project file and reports what it found.
- **M4A and AAC samples.** Audio files in .m4a (AAC, HE-AAC or Apple Lossless) and .aac now load everywhere samples do: the browser and its preview, channels, audio clips, drag and drop, the file dialogs, collaborative projects and FL Studio projects whose clips use them (they used to play as silence). On macOS and Windows the system's own decoder reads them; on Linux and the BSDs Gridline uses FFmpeg, the copy that comes with the package or the one installed on the computer. A file that cannot be decoded shows that it could not load, with the reason.
- **Double click to open.** Gridline projects, zipped Gridline projects and tracker modules (.xm, .mod) now open in Gridline from the file manager. On macOS a file opened while Gridline is running, or one that starts Gridline, now opens as a project (it used to be lost while starting, or dropped where the pointer was). The Linux packages add the zipped project type and list Gridline for tracker modules, and the Windows installer adds Gridline to Open with for projects and modules, on by default. Gridline never takes over another program's file types: where a type already has a default program, choose Gridline once with Open with. See [docs/opening-files.md](docs/opening-files.md).
- **Esc takes you back to the playlist.** Press Esc in the piano roll, the channel rack, the mixer, a plugin window, the automation editor or the audio editor and the playlist comes to the front, also where it shares a pane with other windows. Esc still closes menus, popups and dialogs, cancels drags, selections and text edits and clears a selection first, and only goes on to the playlist when it has nothing else to do. Change or remove the key under Back to the playlist in Settings > Shortcuts.
- **Plugin window size.** Settings > Interface has a new Plugin window size, from 75 % to 150 %, for every built-in instrument and effect window: text, knobs and spacing change together and the window follows. Each plugin window's menu still has Editor size, now from 75 % to 200 %, to give one plugin a size of its own; it is remembered for that plugin. Plugins you install keep their own size.

### Changed

- **Plugin windows are more compact.** Built-in instrument and effect windows now open at 85 %, closer to the size of the mixer and the channel rack, and no longer grow by themselves on large screens. To get the earlier sizes back, set Plugin window size to 100 % in Settings > Interface, and tick Open small plugin windows larger on big screens there for the earlier automatic size.
- **The channel rack is never taller than its channels.** A floating channel rack now stops growing when it is as tall as its header, its rows and the add button; it grows when you add a channel and shrinks when you delete one. The add button sits right under the last channel, also when the rack is docked in a taller panel, where the space below stays empty. A long list of channels still scrolls.
- **Projects now end in .gridline, zipped projects in .gridlinez.** macOS and Windows tell a file's type by its last extension only, so they saw a Gridline project as a plain JSON or zip file and opened it in another program. With a single extension of their own, Gridline projects open in Gridline by double click on every system, and the Windows installer now makes Gridline the program for them. Projects saved with the earlier names (.gridline.json, .gridline.zip) still open everywhere, Save keeps their name, and Save as can still write the earlier names for someone on an earlier Gridline. New saves, templates, backups, recovery copies, exported project folders and collaborative projects use the new names. See [docs/opening-files.md](docs/opening-files.md).
- **One Gridline at a time on Linux and Windows.** Opening a file while Gridline is running now opens it in that Gridline, as on macOS: it asks about unsaved changes first and comes to the front. Starting Gridline again from the menu brings the running window forward. To run several windows side by side, start Gridline with the environment variable `GRIDLINE_SINGLE_INSTANCE=0`.
- **A clearer layout chooser.** Layout on the welcome screen now opens its own page with large cards, each showing a true miniature of its layout (the control bar, browser, playlist with clips, mixer strips, editors and side panels, in your theme and accent colours); the layout in use has an accent ring and a check mark. The arrow keys move between the cards, Enter picks one and the window switches at once, and Esc goes back. Settings > Interface uses the same cards, with Matching shortcuts and Matching menus as switches with a short hint each and Reset this layout beside them. View > Window layout shows a small picture of each layout next to its name.
- **A new instrument opens straight away.** Adding an instrument opens its window at once, in front, ready to play: from the channel rack's add menu, Insert instrument below, Replace instrument, the plugin picker, the browser, a drop on the channel rack or the playlist, and the playlist's new instrument tracks. Installed plugins open their own window. Opening a project, undo and redo, a collaborator's changes and pasted or cloned channels open nothing.
- **One light per channel, before its steps.** Each channel rack row now has a single green light, between the channel's name and its steps: it is lit while the channel is on, dark while it is muted, and glows brighter while the channel plays. Click it to mute or unmute. Right-click it (or Ctrl+click) and only that channel plays; do it again and every channel goes back to how it was. Each is one undo step. Shift+click adds the channel to the selection or takes it out. The separate light at the start of the row is gone, so the knobs, the mixer track number and the name move a little to the left. Selected channels show a frame around their name.
- **Clips loop only when you ask.** Dragging the right edge of a clip now simply makes it longer: a pattern clip is empty past the end of its pattern (notes you add there later fill it), an audio clip shows more of its file and stops at the file's end, and an automation clip holds its last value. Hold Ctrl (Cmd on macOS) while you drag the edge to loop the clip instead: its content repeats as far as you drag, for pattern, audio and automation clips alike, and pressing or letting go of the key during the drag switches between the two. Ctrl with the left edge loops the clip and sets where its loop starts. Looping now belongs to each clip, so two clips of the same pattern can differ; the clip menu has a Loop switch, a looped clip dragged back to its own length stops looping, and looped clips show a small notch at each repeat. Projects made before this, and FL Studio projects, play exactly as before.
- **Menus are in a clearer, more consistent order.** The main menus and the right-click menus of channels, patterns, clips, playlist tracks, mixer tracks, effect slots and plugin windows now follow the same order: open, create, edit, properties, arrange, and removals last, so Delete is always at the bottom and Rename, Colour and Icon are always together. Options and Tools are split into sections (Playback, Recording, Keyboard and controllers, Editing; Composing, Audio and recording, Macros, Clean up). The two Recording options menus are now one, also on the record button; Plugin manager moved from File to Options. Every command and shortcut is unchanged. A few duplicate entries in the channel rack menu are listed once, and stray dividers at the top of the playlist View menu and in File inside another host are gone.
- **Piano roll notes are slightly see-through.** A note lying under or over another on the same key now shows through it, and where two notes overlap the colour gets denser, so an accidental double note is easy to spot. Note edges, names and marks stay sharp, in the dark and light themes and with any accent colour.

### Fixed

- **No dropout when you add a Junction during playback.** Junction and Junction FX now prepare the built-in instruments and effects inside them before they start playing, as other plugins do, so adding one while the song plays no longer risks a short dropout. Installed plugins inside a Junction are left alone until they play.
- **Download installer gets the .deb on Debian, Ubuntu and their relatives.** On Zorin OS, Linux Mint, Pop!_OS, elementary OS, Debian on a Chromebook and any other system that calls itself Ubuntu or Debian based, the update popup downloads the .deb package for your processor, also when you run Gridline from the AppImage. When the system description cannot be read, Gridline looks at how the system installs software, and a Gridline installed from our .deb keeps getting the .deb on systems we make no package for. The AppImage is offered only where no package fits. Versions before 0.7.0, its test versions included, download the AppImage on every Linux system, so if you are updating from one of those, install the .deb from the release page once.
- **A clip dragged back to the start of the playlist lands on the beat.** A clip, or a note in the piano roll, that sits slightly off the beat and is dragged past the start now stops there exactly, on the first beat, instead of keeping its small offset. Clips dragged together stop together, the first one on the beat.
- **Gridline starts on graphics that offer only older OpenGL.** Where OpenGL 3.0 is refused, as on some virtual machines and older drivers, Gridline now falls back to an OpenGL 3.0 compatibility context or to OpenGL 2.1 instead of failing to open its window, and says which one it uses when started from a terminal.
- **Idle Plasma instances no longer load the processor.** A Plasma that is not playing used to keep running its whole effect rack and its oversampling filters for good, so a project with many complex Plasma sounds (or Serum sounds opened in Plasma) could overload the processor with the transport stopped. Once its notes and effect tails have died away, Plasma now rests and costs next to nothing until the next note or a change to its settings wakes it, at once and with the same sound. It waits for the longest delay or pre-delay in its effects, so no echo is cut, and its silence lets the effects on its mixer track rest too. Exports are unchanged.
- **Scanning plugins no longer freezes Gridline.** The window stays responsive while plugins are scanned, however many you have. A few plugins are scanned at a time, so one that hangs or starts slowly no longer holds up the rest, and the scan shows which plugin it is on and, after a few seconds, how long that plugin has taken. Rescanning a folder no longer freezes the window while the folder is searched, folders that link back to themselves are searched only once, and the scan says when it is still looking for plugins. `gridline scan-plugins` prints its progress too.
- **Menus no longer flicker.** Menus, lists and hints opened in the main window now always stay inside it. Before, a menu that reached past the window's edge, such as the add instrument menu of a Channel Rack docked at the right, opened in small separate windows that came and went as you moved through it, and on some Linux desktops the whole window flickered each time. On Linux and other X11 desktops, menus, lists and hints of a window you have moved outside the main one also open inside that window wherever they fit, and Gridline's windows no longer ask the desktop to stop compositing them, which made some desktops flash the whole screen when a menu or plugin window appeared over a full-screen Gridline. On macOS and Windows, menus of a window you have moved outside the main one can still reach past that window's edge.
- **Large plugin collections stay smooth.** With thousands of plugins, the plugin manager, the browser's plugin list and the plugin picker no longer sort and redraw every plugin on every frame, so the window stays quick during a scan and after it. The plugin folders lists no longer check the disk on every frame, so a slow network folder cannot hold up the window.
- **Plugin files holding hundreds of plugins finish scanning.** A plugin file that holds many plugins (such as a shell of a whole bundle) was given up after a minute and listed as failed. The time limit now counts from the last plugin it described, so it finishes; a plugin that stops answering is still given up after a minute.
- VST3 folders are searched like the other formats: each folder once even when it links back to itself, plugin names in any letter case, and the search stops at once when you quit. Before, a folder that linked back to itself could list the same plugins hundreds of times.
- On Windows, 32-bit plugins in a 64-bit plugin folder and the helper files plugins install beside themselves are recognised without being loaded, so they no longer take a scan slot each, and a plugin that crashes while it is scanned no longer shows a Windows error window.
- A scanner process that cannot be stopped no longer holds up the rest of the scan, and a file name the system cannot read no longer ends the scan.
- The Live pads window, opened in the default layout, now opens in front of the channel rack, so its "No live area" note is no longer hidden behind it.
- In a song with many tempo changes, a note placed exactly on a sample no longer slips one sample late. The tempo map's rounding could push such a note to the next sample after a minute or so of tempo changes.
- **Exporting project bones over an earlier export can no longer damage it.** The new files are now written to a hidden folder beside the export first and replace the earlier ones only once every file was written, so a Cancel, a full disk or a file in the way leaves the earlier export exactly as it was.
- **A graphics driver restart at the start screen or in the crash report window is now handled as in the main window.** The window is drawn again where the driver allows it; where it does not, Gridline writes a graphics report (at start) or keeps the crash report for the next start and says so, instead of ending without a word.
- **Plugin windows come back after a graphics driver restart.** A plugin's own interface that was open is closed and opened again, so it draws again instead of staying black.
- **Track Receipt tells you when a calculation fails.** It used to note the error only in the log and show nothing; it now says that the receipt could not be calculated, with the reason, and that nothing was changed.
- **Work that stops moving on is reported.** When a render, a background file job or a render to a sampled instrument shows no progress for a long time, Gridline says so with the job's last step, and says again when it moves on, so a plugin or a disk that stopped responding no longer looks like a frozen window.
- **Pitch Shifter's Music engine in imported projects** now reads its grains one sample sooner and sums them into a soft clip, so denser grains play louder and sit one sample earlier against the dry signal. Projects made before keep their sound.
- **The vocoder's output enhancer in imported projects** no longer gets louder and brighter as its amount goes up; the amount now changes the sound only a little. Projects made before keep their sound.
- **Bucket Chorus and Retro Phaser start their sweep at the start phase when playback starts.** With the transport stopped the sweep runs from its beginning; the start phase applies when you press play.
- **Imported sampler channels stretched to a time follow the tempo.** In an FL Studio project, a sampler channel whose sample is stretched to a number of beats now keeps that length in beats when tempo automation changes the tempo: a stretch follows the tempo as it changes, and a channel that resamples plays each note at the rate the tempo gives when the note starts. Before, such a channel stayed fitted to the project tempo.
- **Pitch automation on imported channels plays smoothly and replaces the pitch knob.** Automation or a controller on the pitch knob of a channel in an FL Studio project now moves the pitch in fine steps instead of whole semitones, and it takes the knob's place instead of adding to it, on sampler channels and on audio clip channels alike; the channel's fine tune stays on top. Projects made in Gridline keep their whole-semitone steps, so they sound as before.
- **Automation of a missing plugin survives the FL Studio export.** A plugin that is not installed and plays through its built-in stand-in (such as the tape stop effect opening as Gridline Suite Mini Halt) now keeps its automation clips when the project is exported to FL Studio: they are written onto the plugin's own settings, and the exported project opens with them still linked, on a computer with the plugin and on one without. Missing VST3 effects of that kind are now written with their parameter list, so FL Studio links the clips to the right settings.
- **Instruments in a patch keep their notes when the patch's latency changes.** Switching an effect in a patch to a mode with more or less latency used to stop every note its instruments were holding; they now play on.
- **Reports follow automation.** A channel or mixer track that starts muted or at zero volume but is brought up by its automation now counts as heard in the track reports, and its plugins are listed as used; one that its automation keeps silent is still left out.
- **Replacing a plugin shows the busy indicator.** Loading a plugin or handing it its settings while you replace one now shows the busy indicator instead of looking frozen.
- **An idle string instrument holds far less memory.** A Twin String instrument that is not playing now keeps about 14 MB instead of about 56 MB; its string memory is only taken as voices play. It sounds exactly as before.
- **Plasma loads wavetables, samples, impulse responses and noise files that arrive late.** In a collaborative project, a file that reaches your computer after the project opened now loads into Plasma as soon as it arrives; before, the project had to be opened again.
- Settings > MIDI: the soft pedal's velocity slider no longer covers its own caption and value; both now sit beside it.

## 0.7.3

### Added

- **Track Receipt calculates each song's revenue share.** Choose the category on the license and the share follows from it and the measured length, in the window, the spreadsheet and the PDF: category A 10, 25 or 50%, B 5, 15 or 30%, C 2, 10 or 20%, for up to 2, 15 or 60 seconds. A share you type replaces the calculated one. Check the figures against your license.
- **Crash reports and project recovery.** If Gridline crashes or freezes, a window now says what happened and gives you a code to copy. The code tells developers exactly where it failed: version, system, graphics card, the failing thread and functions, and your last few actions. It holds no file paths and no project names, and Gridline never sends it anywhere: you choose where to share it. See [docs/crash-reports.md](docs/crash-reports.md).
- After a serious error Gridline cannot safely keep running, so it closes and offers to restart with a recovery copy of your project. On macOS, Linux and the BSDs that copy is normally saved at the moment of the crash; on Windows it is the last automatic one, from at most about 30 seconds earlier. Lesser errors (a failed load, export or plugin call) show the same window while Gridline keeps running.
- If the interface stops answering for 30 seconds, the window offers to keep waiting or to force a restart, and closes itself if Gridline comes back. Long work such as loading, exporting and saving does not trigger it, nor does a computer waking from sleep.
- **Tap tempo button** beside the BPM display in the top bar. Click on every beat: from the second tap the song tempo follows, a whole run of taps is one undo step, and a pause of over 2 seconds starts over. It shares its count with Tools > Tempo tapper and the controller action, can be linked to a controller from its right-click menu, and has a key, Ctrl+Shift+T, which Settings > Shortcuts can change.

### Changed

- **Projects on web and network drives open properly** (Google Drive, Dropbox, OneDrive, iCloud, rclone, gvfs, SMB, NFS): the file is read once, off the interface, with a progress bar in bytes, the speed, the time left and a Cancel that returns at once. If the drive stops answering the window says so; if the file is gone or cut short, it says why.
- A zipped project on such a drive unpacks to a cache on this computer (`gridline/unpacked` in your cache folder) and nothing is written to the drive. Opening the same archive again needs no read, and when the drive is offline the last copy opens with a note. Save asks where to put the project. The cache trims itself oldest first, down to 16 GB, and keeps anything a saved project points at.
- **Zipped projects keep their folders clean**: every zipped project, on a local disk too, now unpacks to the same cache instead of beside the archive, and Save asks where (a Gridline zipped project offers to replace its archive). Folders earlier versions unpacked beside an archive are left alone, and projects saved there keep working. When a project from a local disk closes its copy is deleted, unless it is open in another Gridline, a saved project uses it, or a recent backup or a crash recovery copy uses it; a copy from a web or network drive stays, for quick and offline opening. What a crash leaves behind is cleared in the background at the next start.
- **Clear cache**: Settings > Files shows the size of the unpacked project cache and clears everything nothing needs, then says what it kept and why.
- An archive with several projects asks which one to open. One named like the archive opens straight away, and copies in backup folders and macOS leftovers no longer count as projects.
- Gridline never writes to a drive on its own: autosave of a project on a web or network drive is off there, and timed backups stay on this computer even if they are set to the project folder. Save still writes there.
- The browser's search index no longer walks web or network drives, and Search folder in the missing samples window stays in the folder you pick there. Folders on a drive still browse one at a time.
- **Crest has a cleaner interface**: every knob, button and caption now sits on one grid with one knob size, in the same panels as the other flagship plugins, in both themes.
- Crest's display buttons stay readable when they are off, and the spectrum heatmap button has its own icon. It looked blank when off.
- Crest in new instances and FL imports now reacts differently while a control moves. A new band delay or master attack length starts from an empty delay, a new sustain window or detector starts fresh, a new curve stage count restarts its envelope, a new slope restarts the engine, and stereo separation moves in a short straight line, the same at every buffer size. Moving the delay or attack knob therefore makes a short gap in the sound. Saved projects and saved presets keep the behaviour they had, and sound the same when nothing moves.

### Fixed

- A Cancel during the last moment of saving a zipped project or exporting project data files now cancels too. It used to be ignored there, so the archive or the folder stayed. A Cancel after a sample or clip export has written its file no longer reports the export as cancelled.
- Whole-number knobs in the piano roll script window follow a slow drag. A knob such as a ratchet's Repeats only moved when the mouse moved fast, because each small step was rounded away; now every drag adds up. A double-click on one of these knobs goes back to the script's own value, where before it did nothing.
- A collaborative project you are working on from another computer no longer reads "is working on it now" with no name on the welcome screen. It says so in full.
- Soloing and unsoloing no longer freezes a large project. Bringing back a playlist track used to rebuild every clip's playback and throw away most of its finished renders (up to 7 seconds of frozen interface on a project with thousands of clips, then minutes of extra CPU); a muted clip now keeps them, and a toggle takes about 50 ms. Soloing a channel no longer does slow tempo work once per channel (over 2 seconds on the same project, now under 50 ms)
- Playback uses far less CPU on large arrangements. Channels and effects with nothing to play used to run all the time; sampler channels with no sound near, and EQs, delays and reverbs that have gone fully silent, now rest until sound reaches them. It applies to playback only: exports run everything and stay bit-identical, and modulated effects never rest. A project of 222 channels and 125 inserts went from about 39% to between 19% and 31% on the CPU meter, and the work done per block fell by about 40%
- Far fewer dropouts just after opening a project, while clips are still rendering in the background (from about 184 to 2 at a 512 sample buffer on a large project, from about 213 to 8 at 256). A clip's realtime stretch now does its start-up over the blocks before the clip and shares each of its steps out over several blocks, with the same output. Background renders use several low-priority threads and start with what is about to play (about four times faster on an 8 core machine)
- **Plugin interfaces open on Wayland desktops where they failed.** On systems whose SDL chooses Wayland by itself (Arch, CachyOS and other systems where SDL2 is sdl2-compat over SDL3), or with `SDL_VIDEODRIVER=wayland` set for the whole session, every plugin's Interface button said "its interface could not be attached". Plugin interfaces are X11 windows, so Gridline now runs through XWayland whenever it is available, and starts on Wayland only when there is none or when `GRIDLINE_VIDEO_DRIVER=wayland` asks for it. If an interface still cannot open, the message gives the real reason and repeated clicks no longer stack it.
- Platter no longer plays out of tune after a scratch with Sync on. When you let go, the deck was out of phase and ran up to 4% fast or slow until the beats lined up, sometimes for several seconds. It now falls back in phase at once with a short crossfade and plays at its right speed. In Deck to Deck sync, the following deck no longer chases a deck being scratched.
- Turntable no longer lurches when you scratch across the start of the sample. For a moment the record was told to go a whole turn away.
- **Clips and notes placed off the grid stay where you put them.** A click no longer moves or resizes them. Dragged, they now move by whole grid steps from where they are, one bar at a time with Bar snap for example, and keep their offset instead of jumping onto the grid. Hold Alt to drag freely. Resizing still lands on the grid.
- **The typing keyboard follows where keys sit, on any keyboard layout.** On Dvorak, AZERTY, QWERTZ and others the notes came out jumbled, some keys played nothing, and the octave and velocity keys moved, because Gridline read the character a key types. The bottom row now plays C D E F G A B whatever the layout, with plugin windows in focus too, and the hints, the menu and the keys list in Settings name the keys as your layout does.
- **Builds with assertions on start again.** A build without `NDEBUG`, such as the AUR source package (`CMAKE_BUILD_TYPE=None`), stopped at startup wherever detached windows are available, because the interface's own consistency check failed on the first frame. Release downloads were not affected.
- **A crash during long mixer edits.** Dragging a send level for a long time, or any fast run of edits, could crash Gridline if a block of audio was taking long at that moment, as when a bridged plugin stops answering for a while. The audio engine could free a compiled copy of the project that the block was still using.
- FL Studio projects: notes on sampler channels now play at the level the project's settings give them, up to about 6 dB quieter than before at usual channel volumes. The louder level pushed drums into the master limiter and made them sound distorted. Import the project again to get the new levels.
- Hybrid Synth's wave files and Halftone's image source no longer stay missing when the file was still loading as the project opened.
- The Convolver no longer stays silent after opening a project. If its impulse file was still loading when the project opened, the wet signal stayed off until you changed a setting; it now comes in as soon as the file has loaded.
- The Convolver in FL Studio projects now sounds as saved. Volume, pan and separation curves spread over the whole impulse instead of being read as seconds, so a reverb tail decays at the right time and level. Separation, pre-delay, stretch, gain at other sample rates and automation of its knobs also follow the stored values more closely.
- Stretched and pitched audio from files above or below the project's sample rate is much cleaner. The stretch sized its windows for the output rate instead of the file's own, so a 96 kHz bass at a 44.1 kHz output had far more noise between its notes' partials and an unsteady pitch. A file now sounds the same whatever its sample rate. Stretched clips and sampler notes from such files can sound different in existing projects, in the Rubber Band mode too.
- A low monophonic sound such as a bass line, slowed down in a playlist clip, now keeps its waveform and its attacks: its render repeats whole periods of the sound instead of going through the spectral stretch. Gridline decides this from the audio, per clip. Other sounds are not affected, and clips that play back faster stay on the spectral stretch.
- Two clips of one pattern back to back no longer lose the new note when a long note ends right where the same note starts again. Installed plugins of every format (VST3, CLAP, VST2, AU, LV2), the MIDI Out channel and the two built-in instruments that had the problem now end the old note first or keep the new one, in playback and in exports.
- FL projects: an audio clip on a channel stretched to a time more than four times longer or shorter than its sample now lasts that time and, when the channel resamples, is heard at the matching pitch.
- Audio clips from very high sample rate files (192 kHz, for example) pitched far up or read fast no longer play flat while the clip's final render is being prepared.
- Adding a built-in instrument or effect during playback no longer risks a dropout on its first block: some sized their buffers on the audio thread, and the slowest took longer than a whole block. They now do it before audio reaches them, and they sound exactly the same.
- FL Studio projects with a tempo automation clip now play at the right tempo. The importer used one fixed range for every tempo clip; it now reads the range each automation clip stores, for every kind of target, and FL export writes it back.
- Audio clips in imported FL Studio projects no longer stop before their end when the tempo is automated. Clips whose channel is stretched to a time and keeps its pitch now follow the automated tempo. On a channel that resamples each clip takes the speed that fits it at the tempo where it starts and holds that speed and pitch while it plays, so its audio reaches the clip's end and stays on the beat in every tempo section. The clip end FL works out from the project tempo no longer cuts the audio.
- FL projects: Limiter now keeps its 0.2 dB safety margin when the project says so. The stored setting was read the wrong way round, so most imported limiters ran 0.2 dB above their ceiling.
- Automatic crossfades in FL Studio projects with tempo automation are recognised as automatic, so they follow the overlap of their clips.
- AIFF samples now load.
- Browser moves and renames now follow file references that spell a path with different letter case, on Windows (including the drive letter) and on macOS volumes that ignore case. Linux and case-sensitive macOS volumes still treat them as different paths. Stored paths keep their spelling.
- Undoing a rename that only changes letter case now restores the old spelling on disk on those systems, and a file's sidecars now follow such a rename.
- Audio Units: fixed a race between edits made in a plugin's window and Gridline reading the plugin's parameter list again. It was found with a test tool and never seen crashing.
- **Saving a zipped project, exporting project data files or bones, and exporting a clip or sample as WAV no longer freeze the window.** They now run in the background with a progress bar and Cancel, and you can keep editing. Rendering mixer tracks to wave files and saving into a new folder work the same way. A Cancel or a failure leaves no partial file, and an earlier archive under the same name stays as it was. Changes you make while a project saves stay marked as unsaved.
- A copied effect chain keeps its sound after the zipped project it came from closes: the unpacked files it uses stay in the cache while the clipboard holds it, and pasting it into another project keeps them.
- **Gridline can now recover from a graphics driver reset.** On Windows and Linux, where the driver reports a reset, the window rebuilds its graphics and the project stays open as it was. If the graphics do not come back, or the driver keeps resetting, Gridline closes and offers to restart with a recovery copy of your project. On macOS the system does not report resets.
- The percentage of a render or export can now be read to the end. It used to sit on the bar's fill, which hid it.
- A loop dropped into Kerf no longer stays silent until the next edit on a busy computer.
- **Exporting a project with installed plugins no longer freezes the window.** Such a project used to render on the interface thread, so Gridline stopped responding until the end, with no progress and no Cancel, and Windows could mark the window as not responding and paint it over. It now renders in the background like any other project, so the progress bar, Cancel and quitting all work. Render to sampled instrument gets the same fix. The sound does not change.
- Exports no longer run at real-time priority. A long render took priority over the interface, the graphics driver and the rest of the computer. On Windows, live playback also leaves one processor free of real-time work.
- An export that runs out of memory or hits a file system error now reports an error instead of closing Gridline. The same goes for rendering to a sampled instrument, exporting a clip or sample as WAV, decoding a sample in the background and rendering a stretched clip.
- Cancel now stops MP3, Ogg and AAC encoding straight away, and removes the partial file. Before, it waited for the encoder to finish, and so did quitting.
- A full disk during a WAV or MP3 export is now reported as an error, and no cut-off file is left under the export's name.
- The render dialog no longer searches the disk for encoders and copies the whole project on every frame, which slowed big projects while it was open.
- Folio instruments no longer share one random number generator between threads, and the Crest editor reads the engine state safely while audio plays.
- A big project with thousands of audio clips uses about half the memory it did before. Each clip's standby stretch voice kept large buffers it almost never touches; they now take memory only if they are reached. The sound is unchanged.
- Zipped projects and FL Studio zipped loop packages over 4 GB now save correctly, and packing a large sample no longer needs its size in memory. Smaller archives are written exactly as before.
- SFZ maps that use #include or #define now play correctly, and packing follows them. Maps without those directives play as before. Include loops are skipped safely.
- In collaborative projects, an SFZ map's samples and a cabinet folder's files now reach every collaborator with the map or the folder, and copies made with Leave keep them.
- Zipped projects now carry each file's origin and source notes, so the Track Receipt still maps a derived file back to its original after unpacking. Files named inside third-party plugins that sit inside a patch are now packed and named in the notice too, and a third-party plugin's saved state is never edited, at any depth.
- A zipped project now holds every file the project uses. It used to leave out Abacus pads after the first and their layers, Multisampler zones and sound fonts, the other deck of a region model, wave programs, Plasma wavetables, samples, sample maps and impulses, and files used by a plugin inside a patch, while reporting nothing missing. An SFZ map travels with its samples, and a cabinet folder with its files. Whatever cannot be packed is now named in a notice, and the project inside no longer points at files on your computer. The same goes for Export project data files, project bones and the FL Studio zipped loop package.
- Files that exist or are not files at all no longer show up as missing samples: Plasma wavetables on disk, built-in sounds, empty pads, generated tones and the labels inside a plugin's state.
- Large zipped projects opened far too slowly anywhere, and used as much memory as the archive: the whole file was read again for every file inside it. Archives over 4 GB (ZIP64) and file names in the older zip encoding now open too.
- A slow or offline drive no longer freezes Gridline: at startup, on the welcome screen, in the open and save dialogs, in the browser, in the missing samples window, when previewing a sound from the drive, or when quitting during a read. A project on an offline drive also stays in Recent files instead of being dropped by Remove missing.
- FL project export: a Sweep Kick whose Seed sits between two whole numbers no longer takes about half a second of extra solving.
- Piano roll: right-clicking (or using the delete tool on) overlapping notes deletes only the top note. It used to take the note underneath as well while the button was held.
- Piano roll keyboard: the key under the pointer now shows exactly the accent colour chosen in Settings, a sounding key lights in the channel's real colour instead of a dulled one, and a highlighted white key no longer changes shade beside the black keys.
- **Linux, plugins through yabridge**: the first click after moving a plugin window now lands where
  you clicked (Wine 9.0 and 9.21). A plugin whose interface never returns from closing no longer
  freezes Gridline: its window goes, after 15 seconds the plugin shows as crashed, and quitting
  ends normally.
- **Linux, Run in sandbox**: the plugin's own interface now shows, inside Gridline's plugin window on
  X11, with clicks and keys working as in process.
- **Linux, X11**: the bar of a plugin window now follows the system scale.
- **FL Studio patches line up parallel paths**: imported patches with a plugin that has latency now
  line up parallel paths at every module's input, by the latency each plugin reports, and report the
  longest path to the host. The mixer compensates for it, and uneven parallel paths sum lined up.
  A module's level from FL Studio now scales its output too. Hand-wired
  graphs already worked this way. Projects you imported before keep their sound until you import them again.
- FL imports report the delay they really have, so the mixer and patches line them up: Shuttle reports its 15 samples while playing; Retro Phaser delays and reports 44 samples at every rate; Cipher delays and reports 4 ms while its enhancer is on, plus 16 samples when the imported state asks for them. Projects you imported before keep their timing until you import them again, and new instances don't change.
- Imported patches: an edit that takes a patch's latency from zero to non-zero, or back, no longer restarts the effects inside it. Delays and reverbs keep their tails.
- Pitch bend export to FL Studio projects: a bend over another sounding note of the same colour is no longer left out. The bent note and its slides move to a colour that's free for the note's whole length, so the other note keeps its pitch. The note reads back in that colour after opening the file, since the file has no place for the old one. A bend is still left out, and counted in the export report, when no colour is free, when the instrument reads note colours (hosted plugins, MIDI Out, the slicer, the FM synth, Junction, channels with note processors, Plasma in MPE mode), or when one of your own slide notes plays over the note or counts from it.
- Curves in that export now stay within 5 cents of the line, counting the 10 cent steps of FL Studio's fine pitch, for glides of 2 beats and up at any curve amount and range (they reached about 7.7 cents), and with fewer slides (at most 32 for one glide, 64 for one note's line). Glides that are short and sharp at the same time are limited by the project's ticks: at 96 ticks per beat a 2 octave glide with the sharpest curve is off by up to 12.5 cents over half a beat, and more below that. A step is one slide of one tick, the shortest the format has.
- Limiter: the release knobs reach 0 ms. New instances and FL imports use the new range; existing projects, presets and automation keep the old one.
- Cipher, legacy engine: FL imports reach the full band range (10 Hz up) and attacks up to 1 s. Existing projects and automation keep the old ranges.
- Parametric EQ: FL imports of the classic band model reach down to 10 Hz.
- Envelope curves: the Smooth and Double curve 3 shapes are more accurate. FL imports and newly picked shapes use them; saved curves keep their old shape and sound.
- Delay Bank: automating a very long time down to a very short one with a gate on no longer stalls the audio thread for a moment.
- Multi Delay: FL imports now play the gate in whole slots of its window within each audio block, and very short slots open and close correctly. New instances and existing projects keep their sound. Projects imported before keep theirs until you import them again.
- FL imports: the newest saved states of DCO Synth and Step Bass no longer fail to load, and Kerf picks up the transpose, detune, cutoff and resonance of an empty slicer.
- Sweep Kick has a second engine for FL imports and new instances, with a reworked start phase, pitch sweep, decays, key tracking, velocity and note-off fade. Imported envelope, LFO and filter settings now work through the channel's Envelope page. Existing projects and factory presets keep the first engine and their sound.
- Freq Shifter: FL imports and new instances use a new shift curve and new filter tunings. Existing projects keep their sound.
- Retro Phaser: the echo has a new mode with unfiltered taps, filters in the feedback path, a per-channel stereo balance and revised timing. FL imports and new instances use it; existing projects and factory presets keep the first echo.
- FL Studio automation now imports for Velocity Scale (all 36 controls), Colour Router (the 16
  group outputs), Note Sequencer (steps, rate, both transpose controls), Envelope Mod (base,
  envelope and LFO level of all four envelopes, it was only the first) and Band Delay (all 12
  main controls). Band Delay's old links reached controls its imported engine doesn't read, so
  they had no effect. Automation of a single band of Band Delay still doesn't import.

## 0.7.2

Released 2026-11-03. Everything that changed since 0.7.1. Projects from 0.7.1 open as they are, except that Plasma's Linear Fold, Sine Fold and Sine Shaper distortion modes sound different at high drive.

### Added

- **Crest, full round**: new instances run the engine that FL import uses, with six new
  presets. Oversampling (2x, 4x, 8x), curves of up to 64 points, all 13 point shapes (right-click a
  point). A monitor with scrolling peaks, curve level and gain for one band or all four, pause and
  speed; a spectrum and heatmap with range, tilt and smoothing; gain meters in the band tabs; dB,
  ms and Hz readouts on the knobs; a linear-phase button with its quality menu. Older projects and
  presets keep their engine and their sound. Automating a split with linear-phase filters no
  longer allocates memory on the audio thread.
- **Junction wires anything to anything**: Junction and Junction FX now open on a map of modules
  and cables. Drag from any port to wire audio, notes or parameters, in parallel, across sidechains
  and to several outputs; a cable that closes a loop becomes a feedback cable, drawn dashed, that
  arrives 256 samples later whatever the buffer size. Each cable has its own level, and a right
  click inserts an effect into it. Modules can be renamed, coloured, bypassed, muted, duplicated
  and disconnected; note processors can sit before instruments; installed plugins run inside with
  their own interface. Latency between parallel paths is compensated. The map zooms and pans
  smoothly, with box select, automatic arrange, a minimap and filters per cable kind. The Panel
  page holds the eight macros and any parameter put on it, with names, ranges and snapshots; its
  knobs automate as before. Six new patches show what it can do. On a wired graph, turning a knob
  or a cable's level updates the running patch without rebuilding it. Every edit is one undo step, and
  existing projects and presets keep their sound and data until you rewire them.
  FL Studio import runs more patches as wired (note processors, installed plugins, sidechains,
  extra outputs and mixer track outputs), and reports exactly what it leaves out; export writes
  hand-wired graphs back in FL Studio's patch format, with cable levels, layout and exposed
  parameters.
- **Track "+" in the playlist**: hover a track header and a small "+" appears beside its mute
  switch. Its menu gives the track an instrument (your starred instruments are listed right
  there, then every instrument, or a channel already in the rack) and on an empty track starts a
  first pattern for it on the track, named after the instrument and opened in the piano roll. On
  an instrument track it makes a new pattern at the song position (or the start of the view),
  changes the instrument or makes it an ordinary track again. Each action is one undo step. Turn
  it off in the playlist menu, View, Track + button.
- **Pitch bend on piano roll notes**: a Pitch bend tool beside the pencil (key N) shows a line on
  every note. Drag anywhere on a note or its line to bend it like an automation line: semitone
  steps, the value and the note it reaches shown beside the point. Double-click a point to remove
  just that point (the points before and after it stay as they were), double-click a glide or its
  ring to make it a straight ramp again, and double-click the note itself to reset its whole line;
  each is one undo step, even when the first click slipped a few pixels. Points
  follow the piano roll's snap (the grid in view, or the size you set) and whole semitones; Alt
  frees them, or with Snap off snaps them to the grid in view. Right-click a point for its curve
  menu: the glide into the point as straight, smooth, ease in, ease out or step (hold, then jump),
  each drawn beside its name, a curve amount, Reset the curve, and Remove point (Alt+right-click
  removes at once). Every shape and curve amount plays what the line shows: glides follow their
  curve within a few cents, a step jumps on its own sample, and the channel pitch bend sent to other
  plugins and MIDI Out, MIDI file export and FL Studio slide notes follow steep curves closely.
  Drag the small ring half way along a glide to bend it. The line shows the curve exactly as it
  plays. Note names stay readable when another note's line crosses them, and the line you drag
  stays on top. With several notes selected, a chord bends as one. Back on the pencil the lines
  stay visible, dimmed. Bends play per note on Gridline's instruments and on hosted plugins with
  per-note tuning, as channel pitch bend on other plugins and MIDI Out, travel with moves, copies,
  splits, chops and glue, and are written to and read from MIDI files. FL Studio export (.flp and
  zipped) writes each bend as slide notes on the note's channel and colour (curves as several
  shorter slides, fractions of a semitone as fine pitch), which play the same pitch; a bend over
  another sounding note of the same colour is left out, since a slide would glide that note too.
  The export report counts what was converted, approximated and left out.
- **Channel rack steps in the piano roll**: open a channel with steps in the piano roll and its
  steps are there as notes, one step long, with each step's key, velocity, pan, fine pitch,
  release, mod X and Y and shift. A small "Rack steps" tag in the corner says they still belong to
  the rack; looking changes nothing. Move, resize, delete or edit any of them (or draw a note
  beside them) and the channel's steps become piano roll notes in the same undo step, so one undo
  brings the rack row back exactly; the rack then shows the channel's note preview. The notes play
  exactly as the steps did, swing, swing truncation, shift and step loops included, until one is
  given another length. Piano roll tools, scripts and the chord progression tool see the steps
  too, and cancelling them leaves the steps as they were. "Steps to piano roll" in the rack menu
  makes the same notes, and "Piano roll to steps" turns them back. FL Studio export writes them as
  step notes, and step notes in imported .flp files now keep the swing of steps.
- **Plugin folders per format**: Settings, Plugins lists where VST3, VST2, CLAP, LV2 and AU plugins
  are searched. Add your own folders per format or for every format, switch folders or the default
  folders off, and rescan one folder or all. The Plugin Manager links to it.
- The `VST3_PATH` environment variable adds VST3 search folders, as `VST_PATH`, `CLAP_PATH` and
  `LV2_PATH` already did.
- **Drag audio out of Loupe**: the grip button in Loupe's toolbar drags the selection (or the whole
  file when nothing is selected) onto the playlist, where it lands as an audio clip at the drop
  position on the grid, or onto the channel rack and samplers. A dragged selection is saved as a
  new file in the project's Edited audio folder.
- **Organise files in the browser**: right-click a file or folder to rename it in place, make a new
  folder or move it to the trash (asked first). Drag files and folders onto a folder to move them.
  Channels and clips that use a renamed or moved file follow it, in one undo step, and its
  sidecar files move along. Only your own folders and Gridline's folders can be changed; elsewhere
  the menu says why not.
- **ASIO on Windows**: Settings, Audio has a driver type switch between the system audio (WASAPI,
  still the default) and ASIO. Pick any installed ASIO driver, its sample rate and buffer size from
  the sizes the driver allows, and open the driver's control panel. Device inputs feed the mixer's
  In 1 to In 16, the main output pair is selectable and other output pairs can each carry a mixer
  track. The driver's reported latency sets the recording offset, and resets the driver asks for
  (from its control panel, a new rate or buffer, lost sync) reopen it on their own; an unplugged
  device falls back to the system audio. See `docs/asio.md`.
- **Favourite plugins**: a star on each plugin in the mixer slot list, the channel and instrument
  menus and the browser's plugin database marks it as a favourite. Favourites come first in those
  lists and have their own group in the browser, for built-in and installed plugins alike.
- **Shift+click draws a note and sets its length**: in the piano roll, Shift+click with the draw
  tool places a note where you click and the drag that follows stretches it, in one undo step. A
  Shift+click without a drag keeps the default length.
- **Plugin windows have their own size**: the menu of every built-in effect and instrument window
  has an Editor size submenu (Automatic, 100 % to 200 %), and the corner grip of the window resizes
  the editor, keeping its proportions. The size is remembered per plugin and comes on top of the
  interface scale; text and controls stay sharp at every size. Installed plugins keep their own
  interface size.
- **Loupe can be pinned into the main layout**: Loupe's View menu pins it as a tab next to the
  playlist, below the playlist, on the left with the browser, on the right with the mixer, or as a
  floating panel, and its tab can be dragged to any other dock spot. While pinned, every sample or
  Loupe effect you open shows there. In a narrow column Loupe stacks its toolbar rows instead of
  shrinking them. The pinned panel is kept with the layout; "Unpin into its own window" (or closing
  the tab) puts Loupe back in a window of its own.
- **Stretch the playlist from its scroll bars**: drag either end of the horizontal scroll bar to
  zoom the time, or either end of the vertical scroll bar to zoom the track height. The other end
  stays where it is. The ends light up under the pointer. Zoom, Default track height in the
  playlist menu brings the tracks back to their normal height.

### Changed

- **Plasma's distortion curves are rewritten.** Most modes keep their level; Linear Fold, Sine
  Fold and Sine Shaper sound different at high drive.

- **Channel rack play lights.** The green lamp at the end of each channel row now lights while
  the channel plays and fades after, in place of the small light inside the name button (the name
  gets that room back). A selected channel's lamp keeps a green rim, and a click on the lamp still
  adds the channel to the selection or takes it out.

- **Double-clicking a playlist track header.** Double-click the track's name to rename it. On a
  track that plays an instrument, double-clicking anywhere else on its header shows that
  instrument's window. The header's own controls (the "+", the mute switch, the mode controls)
  keep their normal clicks, and the hint line says what a double-click does where the pointer is.

- **Overlapping playlist clips show what lies underneath.** Where a clip lies over another on the
  same track, the notes, waveform or automation curve of the clip beneath stay visible through it,
  a little dimmed (a clip further down a stack a step dimmer), while the top clip's own content and
  name stay clear. A click in the overlap still picks the top clip. The dark shadow a top clip cast
  onto the clip beneath is gone, the end of the clip beneath shows as a thin edge in its own colour
  instead of light dashes (the lit dashed outline stays while it is selected), and the loop points of
  a repeating pattern are a crisp, quiet seam, so the grid lines read the same through every clip,
  overlapped or not.
- **Turntable is a mixer effect now.** Put it on any mixer insert: the insert's audio passes through
  unchanged and the deck plays its sample on top, with the same platter, motor, hand and editor as
  before. FL Studio projects with its scratch plugin open with Turntable on the same mixer slot, with its
  settings, its sample and its automation, and export back the same way; a Turntable made in
  Gridline exports to FL Studio as that plugin too. The pickers offer this one Turntable. Projects from
  earlier versions open and sound as before: the 0.7.1 Turntable instrument shows as Turntable (old)
  and the earlier live-input effect as Turntable FX (old); neither is offered for new use. Platter
  stays a separate DJ deck instrument.
- **Small plugin editors open larger on large screens.** On a large workspace (for example a
  1440p screen at 130 %) an effect or instrument window that would take less than about half of the
  screen opens at 125 % or more; it never opens larger than fits. Pick 100 % in Editor size to keep
  the design size.
- **Alt+wheel zooms the playlist's track height around the pointer**: the track under the pointer
  and the spot inside it stay put, with tracks of any height, folded groups and automation lanes,
  and the zoom glides like the horizontal one. At the top and bottom of the song the view stays
  against the edge. The piano roll's Alt+wheel row height zooms the same way. The track height is
  remembered for the next start.
- Ctrl+wheel over the playlist's track headers zooms around the left edge of the grid instead of
  a point left of it.
- **Same starting settings as in imported projects**: a new compressor, flanger, time gate,
  frequency shifter, low-end enhancer, bass booster, overdrive, Pinch, spreader, Bucket Chorus,
  Retro Phaser, hall reverb, X-Y-Z Pad and Formula Mod now opens with the settings
  it gets when an FL Studio project brings it in at its defaults. Projects and presets you already
  have sound exactly as before.
- **Auto scrolling can be turned off**, for the playlist and for the pattern editors on their own.
  The playlist and the piano roll each have an auto scrolling button in their toolbar, and the
  setting is also in Options, in each window's View menu and in the channel rack menu. With it off
  the view stays where you put it while the song or pattern plays; scrolling by hand works either
  way. The piano roll now follows the pattern position while it plays, as the playlist already
  did; the channel rack's step view follows it as before. Both settings are remembered.
- **Slide notes glide only the notes of their own colour** (piano roll). A slide
  note no longer bends notes of other colours playing on the same channel, in FL Studio projects
  too. Gridline projects saved before this version whose
  slides met notes of other colours keep sliding every colour, so they sound as they did.
- **Looping clips show their loop points as small notches** in the clip's top and bottom edges,
  like the loop markers on regions in other arrangers, with a faint line through the clip. The
  repeats are no longer dimmed and the bright markers are gone, so a long loop reads calmer.
  The notches scale with the zoom and the interface size and disappear when the clip is zoomed
  too far out to show them.
- **The browser's PROJECT tab lists every audio file the project uses** (edited audio,
  recordings, renders, stems and slices), and the Edited audio folder now sits in that tab.
- The mixer slot list and the channel menus also list installed plugins, not only built-in ones.
- Gridline's id for Linux software centres is now `com.lolitemaultes.Gridline` (it was
  `org.gridline.Gridline`, which the metadata lists as replaced).
- In a Flatpak or snap, the update popup no longer offers to download a setup program: those
  installations are updated by their store.

### Fixed

- A bridged plugin whose other process dies (a Windows plugin through yabridge, say) no longer takes Gridline down: it shows as crashed and goes silent, other tracks play on and the project still saves. Reload it from its plugin window.
- Quitting no longer leaves an invisible process behind when a plugin never returns from closing: Gridline leaves after 20 seconds.
- Gridline as a plugin could crash the host as it quit or unloaded the plugin while the browser was
  still indexing files. The indexing now stops first.
- Linux: Space and Gridline's other shortcuts typed into a plugin's interface no longer get lost; the watch on the interface's windows was switching itself off every second time it was read.
- **FL import, mastering dynamics**: oversampling and curves of more than eight points now load and export;
  release times, the low band's all-pass, the master mid detector and two point shapes are
  reworked for imported settings.
- A lit key on the piano roll's keyboard now lights the whole white key, including the parts beside
  the black keys, and its colour blends into the key instead of covering it, so light channel
  colours stay soft. The key you click lights the same way.
- The playlist could draw garbage on some Windows graphics drivers when a busy project was
  scrolled: the ruler and track headers went blank and lines streaked across the clips. Large
  windows now draw correctly whatever OpenGL version the driver provides.
- Dragging along the piano roll's keyboard plays and lights only the key under the pointer, one
  key at a time; the key you left stops and no longer stays lit.
- FL Studio automation that lands halfway between two steps of a switch or a mode list now picks
  the step the stored value stands for (compressor type, limiter curves and similar controls).
- Enhance presets from FL Studio now import about 13 dB louder than before.
- Reverb settings imported from FL Studio projects and presets now load in full, including the
  oldest preset files without a version number, and the reverb's Full model plays those
  settings with a new voicing: single early reflections per side, new modulation and new level
  ramps when a level moves. A
  changed reverb that came from an old preset file exports in the current layout. Projects saved
  with earlier versions keep their sound: their Full model shows V1, new reverbs and new imports
  use V2 (switch in the corner of the room view). The Full model's knobs show seconds,
  milliseconds, kHz and percentages instead of raw steps.
- FL Studio automation of Multi Delay's unit controls (pans, levels, filters, times, feedback,
  stereo separation, offset and send to the next unit) now imports, and so does automation of
  Retro Phaser's and Bucket Chorus's switches.
- FL Studio vocoder settings now import: band range, formant, invert, attack, release, hold and
  the three levels, with their automation. They used to fall back to Gridline's defaults.
- Auto Pan's LFO imported from FL Studio now runs at the speed the imported setting gives, with
  a new LFO law. A slow setting used to run far too fast. New Auto Pans use the same LFO law; projects saved earlier keep their sound
  (their LFO law parameter stays at 1), and the factory presets move at about their former rates.
- FL Studio projects saved with current versions now import their Keyboard Mod settings, and its attack and release smoothing times follow the stored settings from 0 to 1000 ms.
- A Multi Delay unit set to the shortest step in an FL Studio project now sounds at zero delay,
  instead of a few samples late. Projects saved earlier keep their timing.
- New Multi Delay, Peak Follower and Pitch Shifter instances have revised starting settings that match
  imported units (the Pitch Shifter keeps its Hi-fi engine and no delay). The factory presets and saved
  projects are unchanged.
- The snare drum track icon is no longer cut off at the bottom. Three more icons that touched or
  crossed their box at small sizes (reverb, voice and the loop arrows on looping clips) are drawn
  inside it now.
- Right-clicking the header of a folder added to the browser opens its menu again.

- **The app icon** shows on every window (plugin windows and windows dragged out of the main one),
  in the Windows taskbar at any display scale, and on Linux in the dock and task switcher (X11 and
  Wayland). The Linux packages add a scalable icon, and the AppImage's own icon is sharp.
- The Linux and BSD tarballs come with `install.sh`, which adds Gridline to the desktop menu with
  its icon (and removes it again with `--uninstall`).
- Recording armed when Play is pressed captures from the transport's first moment, also when the
  interface is slow to draw a frame (a take could start late).


## 0.7.1

Released 2026-11-01. Everything that changed since 0.7.0. Projects from 0.7.0 open as they are.

### Highlights

- **Track Receipt** (Help, Track Receipt...) measures which parts of which original recordings a
  project actually plays, merged per song across stems, samplers and plugins, and writes a
  spreadsheet and a PDF for filling in sample licenses, for example on Tracklib.
- **Turntable**, a new instrument: load a sample and scratch it on a platter. FL Studio projects
  with its scratch plugin open with it, with their settings.
- **Seltmann records from an input**, and each step of its sequence can now have its own length
  and its own pitch.
- **Recording into the playlist** draws each take's clip and waveform live while you record.
- **Track icons**: 139 icons with a searchable picker, on mixer tracks, playlist tracks and
  channels, read from and written to FL Studio projects.
- **Plasma** reads and maps many more settings of imported Serum 2 presets.
- **Loupe**'s interface is redrawn, and smaller things: Stop clicked while stopped goes back to the
  start, a "+" for new patterns in the playlist, instruments dropped onto playlist tracks.
- **Fixed**: a crash on "Make unique" in a playlist clip's menu, Sampler notes in the Stretch and
  Rubber Band modes that played silence, scratching recorded in FL Studio projects timed exactly,
  and more below.

### Added

- Audio recorded into the playlist now appears while you record: each take is drawn as a growing
  clip on the track it will land on, from its exact start, with its waveform filling in as the
  audio arrives and a red outline and record head while it is live. Loop passes stack on the
  tracks below as they record, earlier passes shown muted, and several armed tracks record side by
  side. When recording stops the finished clip takes its place without a jump or redraw, and long
  takes stay smooth to draw at any zoom.
- Seltmann can record from an audio input: Record, next to Load on its start screen, opens a
  recorder with an input picker (stereo pairs or single inputs) and a live level meter, Record,
  Pause and Resume, Finish, Clear, a running time and the take drawn as it records. It works
  with the transport stopped or playing, and says so when no input device is set up, the device
  goes away or the sample rate changes. Load recording saves the take as a WAV in the project's
  Recorded folder and loads it like any file: it is analysed, chopped and can be undone. Back
  asks before throwing away a finished take.
- Track Receipt (Help, Track Receipt...): a helper for filling in sample licenses, for example on
  Tracklib. It lists every audio file the project uses, grouped by original song, and ticks the
  files named like Tracklib downloads. Calculate plays the project through offline and measures
  which parts of each original are actually heard, in the playlist and in every built-in sampler
  (loops and repeats count once, the same part from several stems counts once, chopped parts add
  up). Results show the seconds per song, the length tier, the parts used with timestamps and where
  each comes from. Muted parts are listed but not counted, files inside third-party plugins count
  as the whole file until you type the parts used, and a song over 60 s is flagged. Save Track
  Receipt writes a spreadsheet (Licenses, Usage, Release, Splits); View results saves a PDF and
  opens it. What you type (category, share, fee, release details, writers) is saved in the
  project. Files Gridline makes from others (edits, stems, stretched clips, slices, renders) now
  remember where they came from, so their uses map back to the original. Command line:
  `gridline track-receipt <project> --out <folder>`. A helper, not legal advice. Check the figures
  against your license on Tracklib.
- Clicking the Stop button with the transport already stopped, or double-clicking it, puts the
  song and pattern position back at the beginning (the first click still returns to the set
  position; Space is unchanged).
- Turntable, a new instrument: load a sample and scratch it on a platter. Drag the platter up and
  down or the waveform sideways to scratch (Ctrl for fine moves), with the platter's speed,
  acceleration, sensitivity and hold, four smoothing controls, whole extra turns and the motor
  (reverse, pause, forward). A new Turntable plays its own built-in sound until you load a sample
  or drop one anywhere on the editor, from the browser or the desktop. Notes can start the motor
  or jump to a cue point, and key tracking sets the speed. A large view gives the waveform more
  room. Five factory presets. FL Studio projects with its scratch plugin open with it: every
  setting, the sample, the timecode options, automation clips and recorded movements
  come along, and a scratcher without a sample stays silent. Saving to FL Studio writes it back.
  The previous scratch effect is still there as Turntable FX, so projects that use it sound as
  before. Turntable is part of the Gridline Suite too (119 plugins), so it also runs in other DAWs.
- The playlist's pattern list has a "+" button under the last pattern that adds a new pattern and
  selects it, named and undone like New pattern. When the list is longer than the panel the button
  stays at the bottom of the panel.
- Drag an instrument from the browser or the plugin picker onto a playlist track, on its header or
  its lane, to make that track an instrument track playing a new channel of it. The track lights
  up while you hover it. Dropped on an instrument track, the instrument replaces the track's
  instrument; an effect dropped on an instrument or audio track goes into its mixer track. Each
  drop is one undo step. Installed plugins are loaded as themselves.
- Seltmann: turn the mouse wheel over a block in the sequence to pitch that step by a semitone
  per notch (hold Shift for tenths); the region's other steps (in "A B C A", the first A) keep
  their pitch. The block's right-click Pitch menu pitches the step too, and also offers the
  region's pitch, for every step of it. A run of notches is one undo step, and each block shows
  the pitch it plays at.
- Track icons: 139 icons in 16 categories (drums, percussion, keys, synths, guitars and strings,
  brass and wind, vocals, samples, notes, effects, mixing, surround, gear, symbols, numbers and
  faces). The icon menu has a search field, a category list and the icon's name under the grid.
  Playlist tracks and channels take icons too (track menu and channel menu): the playlist shows
  the icon before the track's name at every track height, the channel rack on the name button
  when there is room. Changing an icon is one undo step.
- FL Studio projects open with their icons on mixer tracks, playlist tracks and channels, and
  saving to FL Studio writes them back, including icons chosen in Gridline. Projects imported
  earlier show their icons when opened again.

### Changed

- Seltmann: the sequence is now separate from the regions. Drag the right edge of a block in the
  sequence to change how long that step lasts (it snaps to the chop grid; Shift for finer steps, Alt
  for no snapping; double-click for its default length) without changing its region: a shorter step
  is cut and the next step starts right after it, a longer one plays its region out and then rests.
  Two steps of the same region, for example after Duplicate step, can have different lengths. Once a
  step has its own length, the whole sequence lasts whole bars: when the steps add up to less, it
  rests until the next bar line, so the loop stays in time (sequences you already have sound as
  before). Reset length in the block's menu gives a step its default length
  back. The cuts between regions are resized in the waveform.
- Mixer: a track's icon sits in its own corner of the name plate in every strip width and
  interface scale, so it no longer crowds the number or the name; the routing overview and the
  track panel show it larger.
- Loupe's interface is redrawn on Gridline's own sizes and laid out on one grid: every button of a
  row has one size and one face, and the transport, recording controls, menus and tool buttons
  share their centre lines. The menus sit on one line beside the tool buttons (grouped by what
  they do), the info boxes carry their captions inside them, and the info line shows the cursor or
  the selection and its length and says when Loupe is armed or recording. The bottom bar has a
  wave and spectrum switch, drop-down lists for snapping and the time format, icon zoom buttons
  and evenly spaced level readouts. An empty editor says how to get audio in (and no longer shows
  a stray time), and a running edit shows a progress plate. The tool dialogs group their settings
  in titled sections with one label column and keep Accept and Cancel on the right; their sliders
  show the value in a field beside the track, where the handle never covers it, and a
  double-click on it types one. At 150 and 200 % interface scale the editor shrinks to fit the
  window instead of scrolling sideways.
- Plasma reads and maps many more settings of imported Serum 2 presets:
  - Effects: the delay (times, synced range up to 16 beats, feedback, echo filter, Ping-Pong),
    compressor and limiter, reverb (all five models, the pre-delay on every type), distortion,
    convolution (including the impulse gain), chorus, phaser, flanger, frequency shifter (shift
    direction per side, delay, blur), the dimension stage of the hyper effect and the multiband
    compressor (per-band ratios, upward compression, crossovers and switches) now take these
    settings from the preset. Each gets a Law setting that imports switch on, so Plasma's own
    projects keep their sound. The reverb knob labelled as a pre-delay now reads TAIL.
  - Filters: the dirty ladder filter grows louder and brighter when driven with the cutoff open,
    in the voice and in the filter effect. A voice filter's drive now acts on its dry signal too,
    so a driven filter with its mix turned down keeps the drive's level and colour (most types;
    the ladders, formants, distorted combs and a few others keep a clean dry signal). Driven
    filters, combs, phasers, flangers, ring mods and sample and hold run through a new drive
    stage, and the comb, flanger and phaser types lower their dry signal as the resonance rises.
    The acid ladder, Wsp and DistComb 1 low-pass filters blend with the dry signal in a new way
    when their mix is turned down, and the DistComb 2 filters play at the level the preset sets.
    A modulation route that has only its aux curve drawn now reads that curve, so routes whose aux
    source works in reverse move the filter (or any other target) as far as the preset sets. The
    distortion effect's Overdrive mode now compresses at medium drive.
  - Modulation: LFO point modulation, routes to envelope times, curves on LFO segments, routes and
    envelopes, and tempo-synced LFO divisions are read from the preset.
  - Voice: sub oscillator shapes, granular density and length, sources routed past Env 1,
    envelope and LFO time scaling (100 % is neutral), the spectral oscillator's pitch and
    frequency limits, notes that take over a voice, and effect buses that feed each other.
  - Oscillators: the waveshaper warps (tube, sine shaper, stomp box, tape and the others, on every
    oscillator type), random start phase, routes to the main tuning, the spectral oscillator's
    stereo image from stereo samples, and the loudness of multisample unison are read from the
    preset.
  - Arpeggiator and clips: launched clips follow the song position, clips that span the keyboard
    play as static, one-shot or one copy per key, clip rates, launch quantize, note chance and the
    octave, semitone and velocity variations, the arpeggiator's dotted and triplet rates and the
    timing of its first step are read from the preset.
  - Spectral oscillator: imported presets keep the same loudness on every key instead of
    jumping between notes, and a spectral oscillator without a sample stays silent.

### Fixed

- Playlist: "Make unique" in a pattern clip's menu no longer closes Gridline when the pattern has
  piano roll notes, and the clip's Chop submenu is safe in the same way.
- Sampler: in the Stretch and Rubber Band time modes, a note no longer plays silence when the
  sample start (or, in reverse, the sample end) falls between two samples of the file. Depending
  on the file length this hit about half of all start and end settings, live and in exports.
- Runs of Gridline started with command-line options (automated checks, screenshots, layout
  audits) no longer save their window layout over yours; only a normal start saves it.
- Plasma: a noise oscillator that follows the keys now also follows the pitch wheel and the cents
  of the main tuning, like the other oscillators (a noise that does not follow the keys stays at
  one pitch, as before). The noise also gets a key range, with Fold, on the Oscillator Mapping
  panel. Imported presets keep the noise's key range and play the noise at the pitch the preset
  was made with, also for noise samples at other sample rates, for the fine tuning of a noise
  that does not follow the keys and for modulation of its pitch.
- FL Studio projects with control changes recorded into a pattern (such as recorded scratching)
  now play them on time: each change lands on its exact sample instead of the next 64-sample
  step, and the control keeps its own value until the first change of each pass instead of
  jumping to it at the start. An imported scratch performance now plays its movements exactly as
  they were recorded.
- Importing a link with "Browser only" in a collaborative project now adds the file to the shared
  project audio (as a channel, without a clip), so collaborators receive it too.
- Replacing a channel's instrument now renames the channel after the new instrument when it still
  had an automatic name (a name you typed stays), and the plugin window's preset selector starts
  at the new plugin's default instead of showing the old plugin's preset. Undo restores the old
  instrument, its name and the preset its selector showed. Replacing an effect resets its preset
  selector the same way.

## 0.7.0

Released 2026-10-31. Everything that changed since 0.6.1, including the four 0.7.0 betas. Projects
from 0.6.1 and from every 0.7.0 beta open as they are.

### Highlights

- **Make music together.** Collaborative projects let two or more people work on one project
  live, on the same network or across the internet, peer to peer and end-to-end encrypted, with
  no server and no account. Invite someone with a one-time code; channels, notes, the playlist,
  the mixer, automation, Gridline plugin settings and audio files sync in a fraction of a second,
  while everyone keeps their own windows and transport and sound stays on each computer.
  Collaborators' cursors and changes show in their colour, undo takes back only your own changes,
  work done while apart comes together through a Sync review, and the welcome screen's
  Collaborative view shows who is working on each shared project right now. See
  docs/collaboration.md.
- **The Gridline Suite.** Gridline's own instruments and effects run in any DAW: 118 plugins as
  VST3, CLAP and, on macOS, Audio Unit, each with the same sound and the same editor as inside
  Gridline, named and automatable parameters, the factory presets and a sidechain input where the
  effect uses one. Gridline Suite Mini adds 35 compact single-purpose effects. Every download
  carries both, and a new Gridline brings the installed copies to its own version. See
  docs/gridline-suite.md.
- **Platter.** Two DJ decks and a mixer on a channel: tempo and beat grid detection, sync, key
  lock, hot cues, loops, slip mode and a pitch fader, scratching that feels like a record, ready
  mappings for three DJ controllers (or your own MIDI learn), and performances recorded as
  automation clips that you can see, edit and play from anywhere.
- **Seltmann.** Drop in any audio and it finds the tempo, chops it into lettered regions and
  flips it with ready-made layouts. The sequence lane reorders, splits and joins regions, each
  region can be pitched right where it is, the sequence can start on any cell, and the result
  goes out as a loop or a pattern.
- **Plasma**, a wavetable hybrid synth with three oscillators, two filters, a 64-slot modulation
  matrix and three effect racks, in a calmer editor. It can also read your own Serum 2 and Serum
  presets (`.SerumPreset`, `.fxp`) and set up Plasma sounds from their settings, with the audio they carry.
- **Split stems** separates an audio clip or a file into vocals, drums, bass and other (or six
  stems with guitar and piano), on your computer, onto new tracks lined up with the clip.
- **Import from URL** brings the audio of a web page into the project as a lossless WAV clip; the
  packages carry the programs it needs.
- **Kerf**, the slicer, is laid out like a full region slicer, slices on the beat grid and has
  time, marker and region name settings. **Pixel Tone** plays your own pictures.
- **Audio clips follow the tempo**, a **welcome screen**, a **loading window** for big projects,
  **automation clips inside patterns**, **one smooth stretch and pitch engine** with Rubber Band
  as a third time mode, **smooth zooming and snapping**, **windows on every monitor**, **five
  control styles** and **sound themes**, one undo step per gesture in every plugin editor, a new
  plugin manager and a new demo song.
- **FL Studio projects** open with their whole arrangement, also from its 2026 version, with
  Slicex chops arriving in Kerf exactly and channel stretch times kept.

### Known limits

- Plasma does not read every setting an imported preset stores yet; more are read in each
  update.
- Collaborative projects use Gridline's own plugins only, and everyone in a session needs the
  same Gridline version.
- Half-time grooves may still read at half speed in Platter and Seltmann; the /2 and x2 buttons
  put them right.
- Notes played live on a Rubber Band instrument start the moment you play them, so their start-up
  work is not spread out ahead.

### Added since 0.7.0-beta.4

- Route to a free mixer track, one click. The channel window of every channel (an audio clip, a
  sampler, a Gridline instrument or an installed plugin) has a new button next to its mixer track
  list: it routes the channel to the lowest mixer track nothing uses yet (no channel, effect, send,
  playlist track link, recording arm or input), adds a new track when none is left, names and
  colours the track after the channel and selects it, all in one undo step. A channel that already
  has a track of its own keeps it and only renames it. The same action is the first entry of the
  mixer track list, of the channel rack's mixer track menu, and a button in an installed
  instrument's own window bar. Free-track routing (Ctrl+L and the rack menus) now also leaves alone
  tracks used by extra plugin outputs, audio tracks, armed tracks and audio inputs, and says when
  the mixer is full.
- Import from URL. File > Import > Import from URL... (Ctrl+Shift+U) brings the audio of a web
  page into the project: paste a link (a link on the clipboard is filled in already), Fetch shows
  the title, uploader, length and a playlist's items, and Import downloads the best audio and saves
  it as a lossless 32-bit float WAV in the project's Imported folder, placed as a clip on a new
  track at the playhead (one undo step) or only listed in the browser. A range can be kept instead
  of the whole item, and a playlist imports its first item or chosen items. The popup shows the
  progress of each step, Cancel stops at once, and errors (sign-in needed, private, copy protected,
  unsupported, offline) are named plainly. The title, uploader, length and link stay with the file
  and show in the clip's properties. The release packages carry the downloader (yt-dlp) and the
  converter (FFmpeg, audio only, LGPL); builds without them set them up the first time, checked
  against published checksums, and yt-dlp keeps itself up to date at most once a day (Settings >
  File, can be turned off). Import only media you have the rights to use: Gridline does not sign
  in to sites or get around copy protection. See docs/import-url.md.
- Split stems. Right-click an audio clip (or open its title menu) and pick Split stems... to
  separate it into vocals, drums, bass and other; the six-stem model adds guitar and piano. Choose
  the stems to keep and where they go: new tracks right under the clip, lined up with it and with
  the clip's settings (one undo step, the original clip muted if you like), or files in the
  project's Stems folder, which the browser lists. The split runs in the background on this
  computer with progress, time left and Cancel. Samples in the browser and the audio editor's File
  menu have Split stems... too. The separation is Gridline's own implementation of the published
  Hybrid Transformer Demucs models (Standard, High quality, Six stems); a model is downloaded from
  its official address the first time it is used, after its licence note is shown, and checked
  against its SHA-256 (Import model file... takes a copy you already have). Nothing is sent
  anywhere. On the command line: `gridline stems <audio> --model htdemucs --out <dir>`. See
  docs/stems.md.
- Kerf slices on the beat grid. The SLICES card has a beat grid choice next to hits, 4, 8, 16, 32
  and by hand, with a field for the slice size: 1 bar, 1/2 bar, 1/4, 1/8, 1/16, 1/32 or the
  triplets 1/4 T, 1/8 T and 1/16 T (also in the Regions menu). Kerf finds the loop's tempo, its
  first downbeat, its meter and how its timing moves, the same way Seltmann does, so the cuts land
  on the beats even when the loop starts with a pickup, drifts or is in 3/4. The meter can be set
  by hand (2/4, 3/4, 4/4, 5/4, 6/8). Cuts move onto the nearest hit and then the nearest zero
  crossing (both can be turned off), and the grid can follow the loop's length in beats instead
  (Fit tempo and the beat count) when the detected beat is not wanted. The beat is found in the
  background and remembered per file; while that runs the field shows a busy line and the loop is
  cut by its length. The bars and beats ruler, the grid lines and marker snapping follow the same
  grid. Settings are saved with the project; FL Studio project export writes the cuts as markers.
- Play lights. Every channel rack row has a small light bar at the right end of its name button
  that lights up when a note starts on the channel (from pattern steps, the piano roll, a MIDI
  keyboard, the typing keyboard or a preview), stays lit while the channel sounds (audio clips and
  installed plugins too, following the output level) and fades out smoothly after; muted channels
  stay dark. Kerf lights the regions that are sounding: the region in the wave view, its flag and
  its pad on the keyboard light up (several at once when notes overlap), a thin line shows where
  each voice is reading, and the light fades after the note ends. A region that plays only for a
  moment still blinks.
- Kerf time and marker settings. The ruler under the wave view shows seconds or bars and beats
  (click it, or use the View menu); bars and beats follow the loop's length in beats. Faint beat grid
  lines (bars stronger than beats) show the snap size and can be hidden in the View menu. Markers
  snap to a bar, half bar, beat, 1/2, 1/3, 1/4, 1/6 or 1/8 beat, to zero crossings, or to the grid
  and then the nearest zero crossing, when dragged, added with a double-click or with the add
  buttons; hold Alt while dragging to place a marker freely. Regions can be named (right-click a
  flag, or the name field of the region panel) and the name shows on the flag; a marker's exact
  position can be typed in seconds, samples or bars:beats:ticks, and the arrow keys over the wave
  view (or the nudge buttons and menu items) move it one snap step. Snap, ruler, grid and names
  are saved with the project, and every edit is one undo step.
- Pixel Tone plays your own pictures. "Load picture..." in its editor opens PNG, JPEG, BMP, GIF
  (first frame), TGA, PSD and HDR files, and a picture dragged from the desktop or from the
  browser onto the picture, the plugin window or a Pixel Tone channel in the channel rack loads
  there (the picture lights up while you hover). Photos are reduced to the "Max rows" height with
  their proportions kept (at most 1024 columns and 262144 pixels, so large photos stay quick and
  projects small), transparent parts play as silence, and decoding runs in the background. Each
  load is one undo step and is saved with the project. The editor shows the file name and sizes,
  and can reverse, flip, invert or reset the picture. Files that are not pictures are refused with
  a message and leave the picture as it was. The browser now lists pictures. WebP is not supported.
- Dev scripts: `dialogok <file>` presses OK with that file on the file dialog that is open.
- Seltmann: pitch each region right where it is. Every pad and every region in the waveform shows a
  small pitch readout (pitched ones always, the others under the pointer): drag it up or down for
  semitones (Shift for finer steps), turn the mouse wheel over a pad or a region, double-click the
  readout to go back to 0, or right-click for a Pitch menu (a semitone or an octave up or down,
  reset). Each edit is one undo step and plays at once.
- Seltmann: start the sequence on any cell. Right-click a sequence block, a pad or a region and pick
  "Start the sequence here": it plays from that cell on and the cells before move to the end, so
  the loop keeps its length. "Start here, leave out the steps before" drops them instead. A START
  flag in the waveform shows where the sequence begins; drag it onto another region to start there.
  Saved with the project, one undo step, and the pattern sent to the project follows the new order.
- Seltmann: resize regions directly again. Hover the cut between two regions in the waveform and drag
  it: both neighbours resize (the chop's snap applies, hold Alt to place it freely) and the cuts are
  kept by hand. While the sequence plays every region in order, the edges between its blocks drag
  the same cuts and the steps follow the new lengths. A click on a region still plays it.

### Changed since 0.7.0-beta.4

- Plasma: changes that also affect existing projects:
  - Hyper uses new voice counts: 1, 2, 3, 5, 5 and 7 voices per side for unison 2 to 7,
    each a short swept delay of 1 to 10 samples plus about 10 per detune percent, summed through a
    low cut at 253 Hz; the dry part falls to 4/9 at full mix. Its sweep is slow at low rates (100
    s per cycle at rate 10, 1 s at 100). Projects that use Hyper sound different.
  - Hyper's voices each start at their own point of the sweep and run at their own speed, with
    different values on the left and the right, so a stereo spread is there even at zero detune.
  - The distorting filter types are reworked: the ring mods (an oscillator at the cutoff,
    and for the second type a second one set by VAR), the sample and hold types (a new value at
    twice the cutoff, resonance coarsens the steps), the first distorted comb type (its delay set
    by VAR, resonance gives back level), the screamer's feedback loop and the dirty ladder's VAR,
    which now lifts the lows below the cutoff. Projects that use these types sound different.
  - The X-Shaper is reworked: its curve shapes the input's size (the sign is kept), and
    the drive fades from the first curve to the second (a straight line when an imported preset
    has none) instead of doing nothing. Imported curves bend as the preset draws them. Projects
    with a drawn X-Shaper curve sound different.
  - The flanger sweeps over 3.5 ms at full depth (before: 4.5 ms). The comb and flanger filter
    types with a low cut or high cut in the loop are revised at mid VAR settings and keep
    their top end in check at high VAR.
  - The phaser sweeps upward from its resting notches, linearly in frequency, as far as 14 kHz at
    full depth (before: three octaves each way). The vintage reverb's tail ends at 16 kHz.
  - Imported presets: the Mg ladder filters keep their resonance under drive (the input clips
    before the resonance loop), and a bus output set to the direct out now skips the main effects.
  - The noise has a new Tone control: a filter that darkens or brightens the noise. It is off in
    older projects.
  - The delay effect's mix, feedback, echo filter and ping-pong now use new laws.
    Projects that use it sound different: at mid mix the dry signal is lower and the echo louder,
    feedback is weaker, and ping-pong repeats are louder.
  - Spectral oscillators play 25 dB louder. Their Low and High band limits now read as
    frequencies from 8 Hz to 22 kHz, no longer as fractions of the sample rate.
  - Arpeggiator patterns keep their step timing, so gaps between steps are rests, and a step plays
    for its full length times the gate.
  - The Geiger noise loops.
  - A new Unison Mix setting picks how unison voices share the stereo field: Even (as before) or
    Alternating, which imported presets use. Existing projects keep Even.
  - More effect laws are new. The EQ's Q and shelf slopes are new. The compressor's
    threshold, release, limiter (ratios from 100 up), makeup and latency compensation are new;
    projects that use it compress less at the same threshold. Each reverb type now has its own
    decay, tone, width, pre-delay and mix laws: a project with a reverb sounds different (the dry
    signal stays louder at mid mix, Hall, Vintage and Abyss are always wide, Space is mono). Imported
    presets fill effect values they leave unset with the defaults that preset format assumes.
  - A new Filter Drive Mode setting: Leveled (as before) keeps the level about even as the drive
    rises; Boost, which imported presets use, raises it. Existing projects keep Leveled.
  - Two new settings that imported presets use and existing projects keep off: Filter Key Centre
    (C4 as before, or G#1) and Multisample Level (Unity as before, or Mapped: the kit's own level,
    velocity and envelope).
  - Mono: releasing a key that a later key took over now forgets it, so a mono chord ends when
    its keys are released.
  - A new Envelope Curves setting: Gentle (as before) or Steep, which imported presets use.
- Plasma's editor has a cleaner, calmer look. It now uses Gridline's slate panels and text tones
  and follows the theme. It has one text scale with nothing below 8 px, values in the mono face, and
  one knob size. The pages sit in a segmented switch, and graphs sit in their own wells away from
  their fields. Outputs are named in words (MAIN, DIR, F1+2). Empty matrix rows show only their
  source and destination, the effects rack uses a single accent, and the clip editor has a real
  piano keyboard. The CLIP and ARP blocks in the bottom strip open their editors with a button.
  Every control works as before.
- Tempo display: drag or scroll the whole number to step whole BPM while the decimals stay
  (96.250 becomes 97.250, 98.250, ...); drag the decimals to fine-tune as before, or scroll them
  by 0.1 (Shift: 0.01). A short line under the digits shows which part a drag or scroll moves.
- Zooming glides. Wheel notches, the zoom keys and buttons, the zoom tool, zoom to fit, zoom to the
  selection and the zoom menus ease the zoom over about a tenth of a second in the playlist, the
  piano roll and the automation editor, with the point under the pointer (or the zoom's anchor)
  staying in place on every frame. Quick notches add up and end at exactly the same zoom as before.
  Zooming with a trackpad still follows the fingers directly. Settings > Interface > Motion has a
  new "Smooth zooming" switch (on by default; off with Interface animations or when the system asks
  for reduced motion).
- Dev scripts: `setting <key> on|off` changes a switch the way the Settings dialog does.
- The playlist's slip tool works on a selection: dragging inside a selected clip slips the content of
  every selected clip by the same amount (one undo step); an unselected clip still slips alone.
- Kerf's editor has a cleaner layout. The top band is split into three cards: the level and
  tuning sliders, MODULATION (the X / Y pad with its two wheels) and PLAYBACK. In PLAYBACK one
  menu sets how a region plays (gated or one shot, the region alone or on to the end of the
  loop), with fit to tempo, beats, mono and declick in two rows under it. The region panel has a
  REGION card (selector, key and cut, then AMP, FILTER, PITCH and START rows) and a SLICES card
  (hits, 4, 8, 16, 32 or by hand, and the filter). The deck bar keeps its buttons in one row with
  captions over the loop's details. The wave view has an overview on top and a row of switches
  for snapping, the region's name and its position. The keyboard is two rows of pads. Controls
  sit in even rows, nothing overlaps, and text keeps a readable size at 1280 x 800 and at 150%.
- Kerf's editor is laid out band by band like a classic region slicer and finished in Gridline's
  own style. The view beside the filter has tabs: AMP (envelope and a velocity curve), REGION
  (the selected region's audio) and DETECT (slicing method, the loop with its cuts, sensitivity and
  gap). The deck bar gains a loop button for region playback, File, Sample, Edit, Tools, Regions,
  View, Snap, Select and Zoom menus, undo and redo, a button that writes the regions into the
  current pattern as notes, and a handle to drag the loop out. The wave view draws peaks and RMS in
  layers, highlights the selected and hovered regions, has a time ruler, zooms smoothly (Shift +
  wheel scrolls) and, when empty, shows a drop zone that also opens the file picker. Markers can
  snap to zero crossings or sixteenths. A display selector hides the wave editor or the region
  panel (or both), a button hides the keyboard, an options menu holds key macros and playback
  settings, and right-clicking a key assigns the current region to it. The editor now scales down
  to fit short windows (such as 1280 x 800) instead of being cut off at the bottom.
- A song-mode Platter pass is one new pattern holding all its automation clips ("Platter take
  1"), placed once on the playlist where you played it and as long as the pass, instead of a
  stack of separate clips on many tracks. The curves show on that clip, a double-click opens one
  in the automation editor, and moving, trimming, cutting or copying the clip takes the whole
  pass along; it still replays exactly and plays from any point. Platter's new Song choice
  (Pattern or Clips) keeps the separate playlist clips for those who want them, and projects
  with passes recorded that way play as before.
- Kerf's window is laid out like a full region slicer: a larger wave view with numbered (and
  named) region flags, zoom and a scroller across the whole loop; a region list to pick any
  region; a deck bar with load, slicing and view menus, tool buttons and the loop's details; a
  view of the selected region; and controls that do nothing for the current engine are dimmed.

### Fixed since 0.7.0-beta.4

- The update popup on Linux downloads your distribution's own package: the `.deb` on Ubuntu, Debian
  and their derivatives (Mint, Pop!_OS, elementary and others), the `.rpm` on Fedora, RHEL, Rocky,
  AlmaLinux and openSUSE. Other distributions, and a processor a release has no package for, still
  get the AppImage. The distribution is read from `/etc/os-release`.
- Installing a new Gridline now always brings the Gridline Suite and Gridline Suite Mini to the same
  version. Copies in your plug-in folders are replaced at the first start, whatever the install
  answer in Settings, and a suite that is new in this version joins them; the Windows installer
  replaces the suite bundles whole, so no file of an older version stays behind. Settings, Files,
  Gridline Suite: "Install the Gridline Suite automatically" now only decides about installing where
  the suite is missing, and Remove keeps it removed.
- Platter's hot cue pads take fast taps. A pad held while Shift went down left a stopped deck
  playing on from the pad until the end of the track. A pad now always sends its release, never
  a release without its press, and Shift or the right button only clear when the click starts
  with them. A pad pressed while another one previews takes the preview over, so its release
  returns there and stops. A pad set right after a jump stores the place the jump went to, and a
  newly set pad is always saved with the project, even when it was set moments before saving.
- Plasma reads and maps more settings of imported Serum 2 presets:
  - Noise pitch and key tracking are read from the preset. The noise pitch knob is a playback rate
    covering 96 semitones above its centre and 384 below. With key tracking on it spans 128
    semitones, with the noise's own pitch at key 72 and its stored detune applied. Sample noises
    play 2 dB quieter than before.
  - White, pink and brown noise use the knob as a tone filter and play at the level the preset
    sets. Geiger keeps clicking on held notes.
  - Main tuning covers its full range of plus or minus 64 semitones, where before it moved by less
    than a cent. The oscillator Hz offset only applies in Ratio mode.
  - Spectral oscillators no longer go silent when the preset limits their frequency band. They
    also play at the level the preset sets, 25 dB louder than before.
  - Arpeggiator rates use the divisions the preset sets, and dotted rates play the next faster
    division dotted. Pattern steps keep their timing, so gaps between steps are rests. Pattern rows
    beyond the held notes repeat those notes instead of jumping octaves.
  - A clip player with no active clip passes the keys through instead of looping a clip.
  - The delay effect uses the times, mix, feedback and echo filter the preset sets, with new laws.
    Its ping-pong echoes no longer lose level, and high feedback no longer runs away.
  - Unison detune spreads the voices as wide as the preset sets, and the default detune of
    presets that do not store one is now applied. Voices go hard left and right in turn, with new
    blend and voice-count levels: a 3-voice unison at no blend plays 7 dB quieter than before, and
    at full blend its side voices are louder.
  - Filter drive raises the level, up to 24 dB at full drive, and clips about 8 dB later. Driven
    filters and filter effects play up to 19 dB louder than before.
  - The filter types in imported presets now map their settings more fully: the low, high, band,
    peak and notch types at 6 to 24 dB, the dual types and the three-way morph types take their
    resonance, level and VAR from the preset across cutoff, resonance and VAR, and the classic
    ladder low-pass types get back all the level the resonance takes at full VAR. The five ladder
    types (including the diode-style acid and EMS ladders) have a reworked cutoff, resonance,
    level and drive, and the A and dirty ladders self-oscillate at full resonance. The combs,
    flangers and phasers have a reworked feedback, mix and level (a comb at no resonance is now a
    clean level drop instead of a comb), and so do the gentle and morphing low/high types, the
    band reject (VAR sets the width of the rejected band), the ring modulator, the pole-zero type
    (now a straight wire) and the diffuser (no colouring). The filter stereo spread is reworked
    too: small around the centre and up to 32 semitones each way at the ends. This voicing comes
    with the Boost drive mode that imports set; Plasma's own projects keep the Leveled mode and
    sound as before.
  - More filter types in imported presets now map their settings: the allpass chain, the
    eight-comb bank, the pre-delayed comb, the reverb (with a reworked tail), the three scream
    types, the five EQ shelves and bell, the filtered 8-stage phasers, the flange-phase type, the
    DJ mixer (low-pass below the middle of the knob, high-pass above it) and the three formant
    types (five vowel bands whose positions follow cutoff and VAR). The cubic stereo spread now
    applies to every filter type, combs and phasers included.
  - Multisample kits play at the level the kit sets, about 9 dB louder than before. Velocity
    follows the kit's own velocity tracking (half tracking at half velocity: 6 dB down), and each
    kit's own envelope shapes its notes, with a half-second release when the kit names none. Imports use this; Plasma's own projects keep their level (new Multisample Level setting).
  - Multisample kits that were silent now play: kits whose sample folder is written without a
    trailing slash, and presets that carry the kit's map but not its audio (the samples are found
    below the library's multisample folder, also when the kit file has moved).
  - Filter key tracking in imported presets centres on G#1: at middle C the cutoff is 28
    semitones higher than before. Filter X and Y are no longer imported.
  - Mono presets no longer go silent after a chord. Releasing the keys of a mono chord left the
    note held, so later notes joined it without starting again.
  - Imported envelopes keep the curve shapes the preset sets. Curves bend harder towards the ends
    of the knob (at curve 90 a 0.3 s decay is now about 45 dB down halfway through), and settings
    a preset leaves unset take the defaults that preset format assumes (attack curve 60 on the
    first envelope and 40 on the others, decay and release curves 60, and a 0.5 ms attack on
    envelopes 2 to 4).
  - Wavetable oscillators in imported presets use a new Wavetable Law setting (Plasma's own
    projects keep the Classic law). The table position spreads the frames evenly and keeps each
    frame's DC offset (pulse frames play up to 9 dB louder than before). Tables step from frame to
    frame unless the table file asks for blended frames. FM from another oscillator is a fixed
    deviation in Hz at any pitch, and phase distortion has a new depth. Sync, bend, asymmetry,
    flip, quantize, even/odd and the low-pass and high-pass warps have new curves, and the tube
    and soft saturation warps are gentler (at half way the tube warp plays 4 dB quieter than
    before). Ring and amplitude modulation are deeper (their sidebands are 6 to 12 dB louder than
    before), and FM and phase distortion from the sub oscillator have a new depth.
  - The modulation matrix in imported presets uses a new Matrix Law setting (Plasma's own
    projects keep the Classic law). Bipolar routes swing half their amount each way, input curves
    bend more steeply (at curve -50 a route at half way gives 6 % of its amount), a macro moved by
    another route passes that on, and routes to bus sends and the utility width move them on a new
    knob curve. Routes to the voice amp add to its gain in a straight line and can push it past
    the knob's top or through zero (velocity at full amount lifts a centred amp by 9.5 dB, where it
    used to hit the 12 dB top already at half velocity). Route smoothing is no longer imported.
  - Wavetable oscillators in imported presets start at half a cycle, the default phase that
    preset format assumes, and a free-running oscillator starts there too. The mirror, quantize
    and self phase distortion warps are reworked (quantize at 0.7 was a plain saw before). A
    multisample is silent on keys and velocities no zone covers, where it used to play the nearest
    zone.
  - LFOs in imported presets use a new LFO Law setting (Plasma's own projects keep
    the Classic law). Rise and delay are times, in seconds on a free LFO and in beats on a synced
    one, and smoothing is a fixed time rather than a share
    of the LFO's cycle (at 50 % about 12 ms, where a 2 Hz LFO used to lose most of its swing).
  - An imported clip player that holds a looping clip across the keyboard stays on when the
    preset names no active clip.
  - A macro moved by another route passes that on whatever order the routes are in (before, a
    route into a macro in a later slot never reached the routes reading that macro). Routes to
    the compressor's gain move it on a new knob curve (a route at half lifts it by about 19 dB,
    where it gave 15).
  - An effect bus whose output is the other bus now feeds that bus, through both bus volumes (new
    Bus Chain setting; before, it went to the main output).
  - The voice filters' pad switch is imported (new Filter 1 Pad and Filter 2 Pad settings): a
    fully driven filter with pad on now plays 3 dB louder than before.
  - The distortion effect has new curves for every mode and drive, a new filter (a fade from
    low-pass through band-pass to high-pass, with its own resonance), new downsample rates, a new
    mix law and the level knob after the mix. Presets that leave the filter type unset now get a
    low-pass instead of a band-pass.
  - The multiband compressor takes its thresholds, ratios, upward compression, deadbands and band
    thresholds from the preset with new laws, catches a note at once and stops near 40 dB of gain
    change. Before, it was up to 12 dB louder on the default settings and pushed quiet parts up
    even with upward compression off.
  - The frequency shifter puts the down shift on the left and the up shift on the right by
    default, with new direction, width and mix laws. Its two shifts are now cleanly apart
    (before, each side carried both at the same level).
  - Effects that a preset leaves unset take the defaults that preset format assumes: shifter
    width and direction, phaser feedback, convolver mix and the chorus, phaser and flanger rates.
  - Chorus, flanger, phaser and convolver share a new mix law, so half mixes play up to 9 dB
    louder than before. Flanger and phaser feedback no longer turn negative at low settings, the
    flanger's shortest delay and the phaser's notch positions are revised, and the convolver's
    wet path has no delay (an empty impulse slot passes the sound unchanged).
  - Hyper with one voice passes the sound untouched, and more voices keep about the same level
    (four voices play up to 7 dB louder than before).
  - The reverb types in imported presets map their settings more fully. Imported presets now set
    each reverb type's tone, low cut and high cut from the preset's settings (the plate's low cut
    reaches far higher, the other types' cuts are gentle slopes), and the low, mid and high bands
    decay at the times the preset sets, per size (and on the hall per size and delay setting): a
    large plate no longer loses its highs early, and a small hall with a long delay rings in the
    lows. The wet level follows the preset's size (a large plate plays up to 10 dB quieter than
    before).
  - The utility's low cut is steeper (24 dB per octave instead of 12), and the utility and the
    filter effect use a new mix law (a half mix keeps more of the dry sound). A multiband compressor at a part mix no longer cuts deep notches around its
    crossover points.
  - Comb and flanger filters ring at a higher pitch than before at high cutoffs (most near
    7 kHz) and keep more of their highs. The filter effect's pad switch keeps the drive's gain and
    only removes its clipping (it used to switch the drive off, 16 dB quieter at drive 60).
- Import from URL: a missing downloader or converter is reported as missing on the BSDs too.
- Platter picks up very quick jog moves from a controller. A flick out and back in 30 ms now
  reaches about 90% of the hand's travel instead of 54% (in 15 ms: 80% instead of 33%), about
  7 ms behind the hand instead of 24 ms, and the record always ends where the hand put it. The
  smoothing adapts to the hand: quick moves are followed closely, slow drags on a coarse wheel
  stay as smooth as before, and Hand feel still sets how close it follows. The wheel's touch,
  its turns and the release now each play on the sample they arrived on, so a touch, a flick
  and a release in quick succession keep their order. Recorded passes keep the quick moves and
  play them back exactly.
- The clear button in the browser search field works again: it empties the field (also while you
  are typing in it) and leaves the cursor in the field.
- Dragging the volume or fades of several selected audio clips no longer loads the CPU and makes
  the interface lag. Volume, fade and fade curve changes now go straight to the playing song
  instead of preparing the whole song again on every frame of the drag (with 24 stretched clips a
  frame of the drag took about 50 ms longer before, and 70 ms while playing; now no longer than
  any other frame).
- Turning a pitch knob or field of audio clips (the clip's pitch, the channel's pitch, fine tune and
  time knobs) is smooth again. While you turn it the clips play through the realtime stretch, which
  follows the knob at once without restarting the sound, and the high quality render of the new
  pitch starts once you let go. Before, every step of the knob started a new render of every clip
  (the last one could arrive many seconds late), prepared new playback voices for every clip on
  each frame (up to a second per frame with Rubber Band) and restarted the sound.
- Audio clips no longer shrink or get cut off when the tempo changes. A clip you stretch (by
  dragging an edge in stretch mode, typing a Time value or using Fit to tempo) now follows the
  project tempo: it keeps its bars and plays faster or slower with the tempo, also through tempo
  automation. With a time mode that keeps the pitch the pitch stays; in Resample mode the pitch
  follows the speed, like a record. A clip you never stretched keeps the audio it was cut to and
  plays it at the same speed: its border on the playlist grows or shrinks with the tempo, so no
  audio is cut off and no silent tail appears (one undo step with the tempo change; clips after it
  stay where they are). "Follow the project tempo" in the clip menu and in the clip settings turns
  this on or off for any audio clip; turning it off keeps the clip's current speed. Projects open
  unchanged, and clips that already followed the tempo keep their pitch as before. FL Studio
  project export writes a clip that follows the tempo as the stretch it plays at the song tempo.
- Smooth snapping no longer trails behind a fast drag: when the pointer crosses cells faster than a
  glide can land, the drawn clip or note speeds up and stays close to the pointer (about a sixth of a
  cell behind at one cell per frame, was over a cell); slow single steps glide as before.
- Smooth snapping can be seen again. Dragged clips, notes, selection edges, automation points and
  cut lines did glide between grid lines, but the glide covered three quarters of each step in the
  first frame and was over in about 50 ms, so it looked like a jump. It now takes about 140 ms to
  settle and still starts moving at once. Switching smooth snapping on in the middle of a drag
  applies to the next step instead of the next drag.
- FL Studio projects: audio clips whose channel stretches its sample to a set time (a number of
  beats) now play at that length, so loops and one-shots line up with the beat grid. Resample channels change the pitch with the stretch, the other modes keep it. Sampler
  channels with a set time are stretched the same way. Saving back to FL Studio keeps the time.
- Slicex channels from FL Studio projects now open in Kerf with all their chops when the loop's
  stored file path is 255 characters or longer (common in projects that moved between computers):
  every region comes across in place, plays on the same key, and exports back unchanged. Loops
  with hundreds of regions keep every region, with keys from the bottom of the keyboard up.
- Plasma's preset library: clicking a folder of the Serum library now shows its presets. The
  library is a folder tree at any depth (arrows open and close folders, each shows its preset
  count), a folder lists its own presets and its sub-folders', the search looks inside the selected
  folder, the column heads sort the list, the tree scrolls without moving the window, and the
  selected preset stays selected while you search or sort.
- Plasma opens Serum 2 and Serum 1 presets with the audio they carry. Wavetables, samples,
  multisample kits, noises, impulse responses and microtunings stored inside a preset now play
  instead of a "file not found" stand-in, and they are saved with the project, so it plays the same
  on a computer without the preset. A table stored in the preset wins over a file of the same name.
  Files a preset only refers to are also found next to the preset (a pack's own folders). Levels
  follow the volume curve the preset format uses (oscillators, noise, sub, master, amp, direct
  and bus outputs play louder than before; sends to the effect buses are lower), the table
  position spans the whole table, oscillator pans follow the pan curve the preset format uses, filter drive keeps its driven level, and a wide unison no longer starts with a click.
- Notes with a fine pitch now keep their pitch in Kerf: a note tuned up or down (up to an octave
  either way) plays the chop of its own key at that pitch, so imported FL Studio projects that pitch
  Slicex chops this way play as written. Before, the tuning moved the note to another key, so it
  played a different chop or nothing. The channel and master pitch also tune the chops without changing which chop plays,
  and the same holds for drum pads and kit pieces. The channel's key range checks the written key.

### Added in 0.7.0-beta.4

- Opening a project no longer freezes Gridline. The open dialog, menu or welcome screen closes
  right away and a loading window shows the project's name, a progress bar that counts every
  sample and plugin, what is loading at the moment (which plugin is starting, 3 of 9) and a log
  of everything loaded with its time, so a slow plugin is easy to spot. Missing samples, plugins
  that are not installed and stand-ins are listed as warnings and stay on a notification card
  afterwards. Cancel (or Esc) goes back to the project you had open, exactly as it was. Quick
  projects open without the window flashing up, and a project that cannot be read says why in
  the same window. This works the same for Gridline projects, FL Studio projects, zipped
  projects and collaborative projects.
- Platter passes are recorded as automation clips: in song mode each pass becomes a grouped set
  of clips in the playlist, one per control you used, named like "Platter A wheel", with the
  record's position, play, the wheel and its touch, the mouse, loops, reverse and pitch bend as
  curves you can see and edit. No piano roll notes any more, so a pass plays from wherever
  playback starts: cut its clips, trim their start or move them and the decks pick the pass up
  there. Unedited, a pass still replays exactly as played, at any buffer size. Passes recorded
  as notes earlier keep playing as before.
- Tideline follows a source you pick in its own window. In Audio mode, choose a mixer track or a
  channel (also an audio clip channel) from the new Source list: Tideline makes the sidechain
  route for you, and it shows in the mixer. A channel that plays into the master or into
  Tideline's own track gets a track of its own first. A new Look-ahead control (up to 10 ms)
  lets the duck land right on the hit; the project stays in time.
- Tideline's MIDI mode can follow a channel: every note of its patterns and the playlist, notes
  you play live on it, and each start of its audio clips, exactly on the sample, with no
  detection. It can also follow the MIDI input (your controller, or the host's MIDI in plugin
  builds) or MIDI Out ports as before. A note filter takes one note or a range.
- Tideline's MIDI triggers are now sample-accurate (they used to fire at the start of the
  audio block).
- Patterns can hold automation clips. A clip in a pattern plays wherever the pattern plays and
  is edited in the automation editor like any other: points, curve shapes, the LFO tool, a
  name and a colour. Add one from a control's right-click menu ("Create automation clip in
  pattern"), from the channel rack's or the pattern's menu, or move or copy a playlist
  automation clip into the pattern. The pattern's clips in the playlist draw the curves over
  the notes (the View menu can show notes only or automation only); double-click a curve to
  edit it. The channel rack lists a pattern's clips as rows below the channels, and the
  browser lists them under Current project. You no longer have to open the piano roll's event
  lane to change a pattern's pitch wheel or volume. Clips come along when a pattern is cloned
  or made unique, and they are saved, synced in collaboration, exported to FL Studio projects
  and to MIDI (volume and pan). Pattern lanes from older projects open as clips and sound
  exactly the same.
- Platter's pattern-mode passes are written as named, coloured automation clips of the pattern
  ("Platter A wheel"), the same as in song mode, so the wheel shows moving on the pattern's
  playlist clips. Unedited passes still replay exactly as played.

### Fixed in 0.7.0-beta.4

- A Platter performance recorded in song mode is no longer cut into pieces at the song end. On a short or empty
  song the playlist looped back to the start while you were still playing the decks, and every loop ended the pass
  and began a new one, so one performance landed as several sets of clips. Recording in song mode without a time
  selection now plays on past the song end, as audio recording already did, and the whole performance is one pass.
  With a time selection the selection still loops and punches in and out as before, now also when no audio track is
  armed.
- Platter and Seltmann read drum and bass at its real tempo again. A 174 BPM track used to show about 116 BPM (two
  thirds of the tempo, with a grid that drifted off the beats) or 87 BPM; the tempo analysis now checks that the beat
  it picks fits every hit of the groove and recognises the snare backbeat at fast tempos, so drum and bass from 160 to
  185 BPM, breaks and boom bap read at their own tempo and their beat grids sit on the hits. Half-time grooves may
  still read at half speed. Platter decks get /2 and x2 buttons next to the load button, like Seltmann's, for when the
  analysis hears half or double time. Tracks analysed before are analysed again.
- Rubber Band notes and clips no longer cause crackles when they start. Rubber Band has to work through a long
  stretch of audio before a note's first sound, and Gridline did all of that in the one audio block where the note
  started, so a chord, or a few clips starting on the same beat, could take several blocks' worth of CPU at once
  (worst at 96 kHz and small buffers). Notes in patterns and the playlist and audio clips on the playlist now do
  that work in small pieces during the blocks before they play, and sound exactly as before. Notes played live
  still start the moment you play them. Two smaller fixes come with it: a few pitches no longer make the audio
  thread allocate memory the first time they play, and a sampler note now sounds the same whichever note played on
  its voice before.
- Changing the pitch of an audio clip on the playlist no longer changes how its audio fits the clip. In every time
  mode the clip keeps its length and its audio still runs from the clip start to exactly the clip end: no silent gap
  after pitching up, nothing cut off after pitching down. In Resample mode a stretched clip still sounds resampled
  (twice as long plays an octave lower) and the pitch moves on top of that. Clips in projects made before this fix
  fill their clip again too. Imported FL Studio projects keep their original timing.
- Switching an audio clip's time mode no longer resizes the clip, and a trimmed clip stays trimmed when its time
  factor changes.
- A resampled, stretched audio clip on a channel with its pitch knob turned now renders at the same pitch it plays at.
- FL Studio projects saved by its 2026 version open with their whole playlist arrangement again: pattern clips and
  audio clips land on their tracks with their lengths, offsets, fades and gain. Before, the arrangement came in empty.
  If a project ever stores its playlist in a layout Gridline does not know, the clips are still read wherever the
  layout allows, and the import report says which arrangement lost what instead of dropping it quietly. Such
  projects also save back to the FL Studio format with their clips.
- Slicex channels in imported FL Studio projects now open in Kerf with exactly the chops they were saved with: every
  region in its saved order, on the key it was assigned (including keys moved away from the usual C5 upwards layout),
  with its own start, end and name, even when two regions share a start. Kerf's editor shows these regions as they
  play, region starts can be dragged, and markers no longer land one sample early. Exporting the project back to the
  FL Studio format keeps the chops, including keys, starts and ends changed in Gridline.
- Third-party plugins such as Serum 2 now export to the FL Studio format exactly. A plugin that came from an FL Studio
  project keeps all of its original plugin host settings, and only its sound settings are updated to what the plugin
  holds now. A plugin that was missing and played by a stand-in is written back as the original plugin, still as an
  instrument and with its name, instead of being rebuilt as an effect without one. The command line export and round
  trip now know which plugins are installed, as the app does.

### 0.7.0-beta.3 in short

- Platter, a two-deck DJ instrument on a channel: decks A and B with a mixer and crossfader,
  tempo and beat grid detection, sync, key lock, hot cues, loops and a pitch fader, ready
  mappings for the Pioneer DDJ-200, Hercules DJControl Inpulse 200 and Numark Mixtrack Pro FX
  (or your own MIDI learn), and scratching that feels like a record, built on the model Mixxx uses.
- Platter performances are recorded as pattern data you can see and edit: every control you move
  becomes an automation lane, every button press (play, cue, hot cues, loops, beat jumps) a note
  on a named key, and scratches lanes for the mouse hand, the jog wheel and nudges. Unedited, a
  recording replays exactly as played, at any buffer size. A second pass never records over the
  first: it goes into a new pattern. Record as: Take keeps the one-note takes.
- Drag audio onto Platter's deck A or deck B to load it there, and Platter's EQ and master knobs
  have 0 dB at 12 o'clock, so a mixer set by eye no longer sounds far too quiet.
- A welcome screen: recent projects as tiles with a sketch of each arrangement, favourites,
  templates and the demo song, and a Collaborative view that shows who is working on each shared
  project right now.
- One smooth stretch and pitch engine for all audio, with far fewer glitches and the same sound
  live and in renders, and Rubber Band as a third time mode for clips, the sampler and the audio
  editor.
- The plugin manager is redesigned: one row per plugin with its formats, clean categories, a
  preferred format and a details panel; the browser lists each plugin once.
- Playlist: changes to one of several selected audio clips (level, fades, pitch) apply to all of
  them by the same amount.
- Seltmann: a sequence lane to reorder, split and join regions, in a shorter editor.
- Fixes: big plugin windows stay inside the main window and scroll when they do not fit, the OUT
  meter in the top bar is a real master output meter, and meters fall more calmly.

### One smooth stretch and pitch engine for all audio

- One smooth stretch and pitch engine for all audio: audio clips (rendered or played in
  realtime, tempo-synced or following tempo changes), the sampler, slices, the audio editor,
  the Pitch Shifter, Platter and the other pitch and time effects all use the same continuous
  stretch. Every picker now offers two choices: Stretch (time and pitch apart) and Resample
  (pitch and speed together, like a turntable).
- Clips can use Rubber Band for stretching and pitch: a third choice in the time mode pickers
  (the clip menu and clip properties, the sampler, the audio editor), next to Stretch and
  Resample. It uses the Rubber Band Library's R3 engine, which keeps drums and transients
  sharper and costs more CPU, in renders and in realtime playback alike. Projects keep the
  choice; FL Studio project export writes it as the stretch.
- Stretched and shifted audio stays smooth from x0.5 to x4 and up to an octave either way:
  far fewer clicks and glitches (the worst realtime case drops from dozens per second to a few),
  no crackle or hop-rate ripple, and bass notes no longer drift or warble near the original
  speed.
- The noise left around steady notes after a stretch or shift is 15 to 20 dB lower, and a bass
  line under drum hits holds its level instead of dipping.
- Realtime playback (sampler notes, clips while the channel pitch moves, Platter) sounds the
  same as a render and is the same for any audio buffer size; pitch changes glide instead of
  stepping.
- Pitched material no longer folds back as aliasing (high tones an octave up drop from full
  level to below -80 dB).
- Projects saved with the older Auto, Mono, Transient, Formant, Voice or Beats modes open with
  Stretch.
- Drum hits keep the silence ahead of them: nothing of a stretched or shifted hit sounds before
  it (pre-echo below -60 dB at every stretch and shift). Hits stretched far (x4) or shifted
  down an octave sound a little softer than the original (3 to 4 dB at the very attack).
- The Pitch Shifter's Hi-fi engine uses a shorter block for live use (latency about 0.24 s,
  covered by delay compensation) and no longer offers formant keeping.

### Platter scratching

- Scratching on Platter is rebuilt on the model Mixxx uses, so it feels like a record with
  some weight instead of a buzzing follower. A jog wheel sets the record's speed from how fast
  its ticks arrive, smoothed the way each controller's Mixxx mapping does it (DDJ-200 and
  Inpulse 200 alike, Mixtrack Pro FX snappier). Strokes come out as clean sweeps with no
  zipper noise, about 30 ms behind the hand.
- Mouse scratching works like Mixxx's: drag the record round and it follows smoothly. Let go
  faster than 2.5x and it is thrown: it coasts and slows down. Let go slower and it goes
  straight back to the motor's speed.
- Touching a playing record catches it smoothly and letting go ramps it back up to speed,
  instead of a hard stop and a jump. At low speeds the level fades the way vinyl does.
- Jog ticks are placed at the moment they arrived, so slow drags on a coarse jog wheel play as
  one tone instead of a stutter, and a record held still by the hand is silent.
- New per-deck Jog knob (next to Hand) sets how far the record moves for each jog tick, from
  0.25x to 2x. The default is 0.8x, a little less sensitive than before. Projects saved
  earlier load with the default.
- Hand feel sets how heavy the record feels: loose is smoother and slower to follow, tight
  follows the hand about twice as fast. The middle setting is Mixxx's own feel.

### Platter performances recorded as automation

- Platter now records what you play as pattern data you can see and edit, instead of only as
  a take. Every control you move (faders, EQ, filter, pitch, the crossfader) becomes an
  automation lane, every button press (play, cue, hot cues, loops, beat jumps) becomes a note
  on a named key in the piano roll, and scratches become lanes for the mouse hand, the jog
  wheel and rim nudges. A "Performance start" note puts both decks back where they were.
- Played back without edits, a recorded performance is exactly what you played: the same
  control values on the same sample and the same audio, at any audio buffer size. Edit the
  notes and lanes and the sound changes with them.
- Recording a second pass never records over the first: if the selected pattern already holds
  a performance, Gridline makes a new pattern (for example "Platter take 2"), selects it and
  records there (in song mode it is placed where the pass started). Each pass is one undo
  step.
- Loop recording makes one performance per loop pass, each in its own pattern, and punch in
  and out works in song mode.
- The Platter window has a choice between Automation (the default) and Take. Takes still work,
  follow the same new pattern rule, and takes recorded earlier keep playing.
- The piano roll shows the names of an instrument's named keys on its notes and keys.

### Added in 0.7.0-beta.3

- Collaborative projects can be favourites too: the heart on a tile in the welcome screen's
  Collaborative view (or F, or the tile menu) marks it, and the heart badge takes the mark off.
- Platter, a new instrument in the Gridline Suite: a whole two-deck DJ setup on a channel, deck
  A and deck B with a mixer between them. Drop a track on each deck and it finds the tempo and
  beat grid and plays in time with the project or with the other deck (the padlock frees it to
  its own tempo), with key lock, a platter you scratch with the mouse or a jog wheel, stacked
  three-band colour waveforms with beat grids and a phase meter, cue and play, eight hot cues,
  loops and beat jumps, and a pitch fader. The mixer has trim, three-band EQ with kills and a
  filter per channel, channel faders with level meters and a curve, a crossfader with assign,
  curve, cut and reverse, and the master level with its meter. On first open it asks whether to
  use a DJ controller: ready mappings for the Pioneer DDJ-200, Hercules Inpulse 200 and Numark
  Mixtrack Pro FX map both decks and the mixer at once (with LEDs that follow each deck), or no
  controller and your own MIDI learn mapping per deck and for the mixer. A one-deck layout is
  there too. Mappings are saved with the project and as presets. While Gridline records, what
  you play is kept as a take: a note in the pattern that replays both decks, the scratches and
  the mixer moves exactly. Every control can be automated. The older Turntable effect is
  unchanged.
- A welcome screen, Gridline's new home: recent projects in a large grid, each tile with a
  sketch of the project's arrangement (or its pattern, channels or mixer), when it was last
  opened, its tempo and length. The first tile starts a new project. Open a project from disk,
  start from a template or the demo song, search, and tidy the list (remove a project, remove
  missing ones, show a project in its folder) from the same place. Fully keyboard driven.
- A click on the Gridline logo now shows the welcome screen, with the open project marked and a
  Back to project button; a right click still opens the main menu. Opening another project from
  there asks about unsaved changes first.
- Gridline starts on the welcome screen. The first launch still opens the demo song, and
  projects opened from files, the command line or a drop go straight in. Settings > General >
  On startup: Show the welcome screen turns it off.
- Sketches are cached in the settings folder and made when a project is saved or opened, so the
  welcome screen opens at once; the recent list keeps up to 24 projects.
- Favourite projects on the welcome screen: the heart button on a project's tile (or its menu,
  or the F key) marks it, and a heart badge shows on its tile. Favourites are never pushed off
  the recent list by newer projects and stay when the list is cleared.
- A Collaborative view on the welcome screen: join with a code, start a new collaborative
  project or share the open one, and every collaborative project on this computer as a tile with
  its members' pictures, your role, the Sync review or unsent changes waiting, missing folders,
  needed updates and, above all, who is working on it right now. Presence is checked directly
  with your collaborators, encrypted and only while the view is shown, with no server; a silent
  computer shows as not reachable, never as offline. The collaboration settings are right there
  too, with a new Show that I am online to collaborators option.

### Changed in 0.7.0-beta.3

- The plugin manager is redesigned. Each plugin is one row with the formats it is installed in
  (VST3, CLAP, AU, VST2, LV2) shown as tags, a clean category (Synth, Drums, Reverb, Analyzer and
  so on) instead of raw format strings, a star for favourites and a sortable table. Choose a
  preferred format, or pick one per plugin; the browser and the plugin picker now list each
  plugin once, in that format (a setting lists every format again). Gridline Suite builds are
  kept in a collapsed group and no longer appear in the browser, since the same plugins are
  built in. A details panel shows every format with its version and location, scan problems
  with retry, the sandbox switch, a category override and Add to project. The view tabs show
  counts, the search can be cleared, the folder list shows the home folder as ~, marks missing
  folders and can remove your own, Add folder opens a folder chooser, failed plugins can be
  retried one by one, and the arrow keys move through the list. Favourites and sandbox
  settings carry over unchanged.
- Playlist: with several audio clips selected, changing one clip's level, fades, fade curves or
  pitch changes every selected clip by the same amount. A +2 dB drag adds 2 dB to each clip, a
  longer fade-in lengthens each clip's own fade-in by the same time, and clips keep their
  differences. Each clip stops at its own limits while the others keep moving. One drag is one
  undo step. Reset sets every selected clip back to the default; a typed value goes to the
  clicked clip and moves the others by the same difference.
- Playlist: a right-click on a clip's title strip deletes the clip like a right-click on its body
  (right-drag deletes across clips from there too). Only the clip's name and its small menu arrow
  open the clip menu, and the name highlights where a right-click opens it.
- Seltmann: a new Sequence lane under the waveform. After a drop the regions play in order,
  A B C D, and each region keeps its letter in the waveform, the pads and the lane. Drag a block
  to put the sequence in your own order (Alt+Left and Alt+Right move the selected one).
  Right-click a block, a region in the waveform or a pad to split the region into 2 to 8 equal
  parts: the first part keeps its letter and the later letters move on, so splitting B in
  A B C D gives A B C D E. Delete joins a region to its neighbour (the first one to the next)
  without ever reaching past the chopped region. Splits and joins keep the loop sounding the
  same, every edit is one undo step, and projects saved earlier open and play as before.
- Seltmann: the editor follows Gridline's look: panel title strips, segmented selectors and the
  control styles, with the controls row lined up on one baseline.
- Seltmann is a quarter shorter (the editor body went from 674 to 506 px at 100% scale) and
  reads in the order of the work: a header with the file, its facts and the tempo; the waveform
  with the sequence right under it on the same time axis; one action bar to play, choose the
  chop and take the result out; then the layouts and the pads side by side, the pads in two rows
  of eight. The whole editor now fits a 1280 x 800 screen and a 1440 x 960 one at 125% scale.
  Region colours are calmer: eight muted hues that follow the letters, quiet tinted pads and
  steps, and only the playing region lights up in full. The Edit drawer takes only the height
  its tab needs.

### Fixed in 0.7.0-beta.3

- Big plugin windows (Platter, Seltmann, Plasma, Edison and the other wide editors) no longer pop
  out of Gridline into a separate window by themselves. This happened when a plugin window was
  last used on a larger Gridline window (for example maximised) and then opened in a smaller one.
  Plugin windows now always open inside the main window; they leave it only with the pop-out
  button.
- A plugin window larger than the space between the top bar and the status bar is now capped to
  that space and its content scrolls, down and sideways, instead of running past the edge of the
  main window where part of it could not be reached. With room to spare, windows keep their
  natural size. Small screens and large interface scales (125 %, 150 %) benefit most.
- Platter fits short windows better: the waveforms, platters and pads get more compact before the
  window has to scroll, and it follows a narrow main window more closely.
- Dragging audio onto Platter now loads it on the deck you drop it on: anywhere on deck A or deck
  B, its waveform or its deck panel. Deck B's waveform used to send the track to deck A. Files from
  the browser or the desktop and audio clips from the playlist's clip list all work, and only the
  deck under the pointer lights up while you drag, with its name in the hint.
- Platter no longer sounds far too quiet when its mixer is set by eye. The EQ and master knobs now
  have 0 dB at 12 o'clock, like a DJ mixer: turning them to the centre used to cut each EQ band by
  10 dB and the master by 17 dB, up to 27 dB in all. Turning them right still boosts up to +6 dB,
  and fully left still kills the band or mutes the master. A track on a deck at the default
  settings plays at the file's own level, the same as an audio clip; saved projects keep their
  sound.
- The automation clip editor no longer runs under the status bar on small screens, and the Save as
  template dialog no longer grows past the main window when the templates folder has a long path.
- Welcome screen: the menu button on a project tile now opens the tile's menu, in the
  Collaborative view too.
- The OUT meter in the top bar is now a real master output meter: it shows the master track after
  its effects and fader (the same level as the mixer's master meter), on the same dB scale, with a
  steady fall that does not depend on the frame rate, a short peak hold per channel and a clip lamp
  that lights only above 0 dBFS. It used to hold on to the loudest moment ever played, so it stayed
  lit after the music stopped, and it also counted the metronome click.
- Meters no longer show a lit peak marker at the bottom of the scale in silence; the mixer meters
  fall a little more calmly and hold each channel's peak on its own.

### Removed in 0.7.0-beta.3

- The "Song sketch" project template (and its Songwriting category).

### 0.7.0-beta.2 in short

- The Gridline Suite: Gridline's instruments and effects as VST3, CLAP and Audio Unit plugins
  for other DAWs, plus Gridline Suite Mini, 35 compact effects.
- Control styles: Slate (the new default), Graphite, Hairline, Lumen and Classic, chosen in
  Settings > Theme, and sound themes for the interface sounds (Graphite by default).
- Every built-in plugin shows its own wordmark, in its window header and in its own editor.
- Knobs: double-click resets to the default, or opens the value box when the knob is already
  there; the right-click menu starts with Reset to default.
- Swing that feels right: smooth at every setting, and piano roll notes swing as well as steps.
- A new demo song, "Gridline", which opens once on the first launch of a new install.
- Installers in Gridline's design on macOS and Windows, and AppStream metadata on Linux.
- Fixes: faders centred on their tracks in every style, highlights and outlines no longer cut
  off at the edge of their panel, a tidier Theme page, quieter song markers in the playlist, and
  the details below.

### New: Plasma, a wavetable hybrid synth (`gl.plasma`)

- Three oscillators (wavetable, multisample, sample, granular or spectral) with two warp slots
  each (103 modes, among them FM / PD / AM / RM between sources and spectral warps), unison up to
  16 voices, a sub oscillator, a noise layer (19 noises or your own file) and two filters with 106
  types. Each source picks the filter(s) it feeds or goes straight to the effects.
- Modulation: 4 envelopes, 10 LFOs (drawn shapes with loop points, path and chaos modes, sample
  and hold), 8 macros, velocity and note curves, MPE and more as sources; a 64-slot matrix with
  curves, smoothing and an auxiliary source. Drag a source onto any knob, or use the knob's menu.
  Each source's drag handle on the ENV, LFO, VELO / NOTE tabs and the macros is a small live
  meter of its current output.
- Three effect racks with up to 24 modules (distortion, flanger, phaser, chorus, delay,
  compressor, reverb, EQ, filter, hyper / dimension, frequency shifter, convolution, utility and
  band splitters), an arpeggiator with 12 pattern slots and a clip player with 12 clips (piano
  roll, automation lanes, recording).
- A wavetable editor: harmonics and phases, brushes, snap grid, processing, morphing between
  frames, formulas, WAV import and export.
- Reads Serum 2 presets (`.SerumPreset`) and Serum 1 `.fxp` files from your own folders and sets
  up Plasma sounds from their settings. There is one Open path for every preset type (the preset menu's Open
  preset..., the browser, drag and drop, the plugin header's preset menu); what was approximated
  or not found stays with the sound behind an info mark next to the preset name. The browser's
  Serum library lists the Serum 2 and Serum preset folders found on this computer (and folders you
  add), indexed in the background, grouped by bank and searchable as a whole. Projects that host
  the original plugin keep hosting it. See `docs/plugins/plasma.md`.

### New: the Gridline Suite, Gridline's plugins in any DAW

- Every built-in instrument and effect that works on its own is now also a plugin for other music
  programs, in one bundle per format: `Gridline Suite.vst3` and `Gridline Suite.clap` on every
  system and `Gridline Suite.component` (Audio Unit) on macOS. Each plugin has its own name,
  vendor Gridline, a category, its automatable parameters with value text, factory presets, a
  sidechain input where the effect uses one, latency reporting, its resizable Gridline editor, and
  the same state as inside Gridline. The suite is installed with the application: by the Windows
  installer and the Linux packages, and on macOS, with the AppImage and the archives Gridline
  offers to copy it into your plug-in folders and keeps it up to date (Settings, Files, Gridline
  Suite, or `gridline suite install`). See `docs/gridline-suite.md`.

### Sound themes for the interface sounds

- The interface sounds were redesigned and come in five themes: Graphite (warm wood, the
  default), Prism (struck crystal), Tine (electric piano), Signal (clean electronics) and
  Classic (the earlier glass sounds). Pick one in Settings > Theme > Sounds, where each theme
  and each sound has a preview button; the switch takes effect at once, no restart needed. All
  themes share one motif and the same loudness per event, stay at least 3 dB below full scale,
  and the volume and per-sound switches apply to every theme.

### New: Gridline Suite Mini, 35 compact effects

- A second suite of small single-purpose effects, each one plain word: Trim, Breadth, Skew,
  Weave (utility); Bands, Sieve, Rungs, Scorch, Vowel, Tines, Chime (tone); Press, Ceiling,
  Shear, Pack, Span, Latch, Punch (dynamics); Burn, Bend, Warp, Crumble, Clang (drive); Slide,
  Interval (pitch); Double, Crowd, Jet, Orbit (motion); Echo, Volley, Vault, Rewind, Halt,
  Pulse (time). They sit under Gridline Suite Mini in the effect picker.
- Every editor is the same compact card: a title strip with the family colour, a display that
  explains the effect (response curve over the live spectrum, transfer curve, gain reduction,
  delay taps, decay, speed curve, a vowel pad, 16 clickable gate steps), one knob grid and one
  option row. 2 to 6 factory presets each.
- Press, Latch and Clang can follow the track's sidechain input. Ceiling (2 ms look-ahead),
  Pack (10 ms), Shear, Burn, Bend and Warp report their latency for delay compensation.
- Gridline Suite Mini is also a plugin bundle for other music programs: `Gridline Suite Mini.vst3`,
  `.clap` and `.component` (macOS), installed with the Gridline Suite.
- A project that uses one of the Kilohearts single effects that is not installed on this computer
  opens with its Gridline Suite Mini counterpart in the slot (Compressor as Press, Delay as Echo,
  and so on for all 35). The saved values carry over where the settings mean the same thing, the
  rest starts from the Mini defaults, and automation follows. Opening the project says which
  plugin is missing and what plays instead, and the slot shows a marker. The original plugin and
  its own state are kept untouched in the project, so a computer that has it installed hosts the
  real plugin again. An installed plugin is always hosted as itself.

### Every plugin has its own wordmark

- Every built-in instrument and effect now shows a designed text logo at the top left of its
  editor in place of the plain name: a tile in the plugin's family colour with its own small
  pictogram cut out of it (an arcade for Cloister, a plumb bob for Plumb, formant bars for
  Cipher), then the name in the Gridline logo lettering. Gridline Suite and Gridline Suite Mini
  have suite logos of their own. Hover a wordmark to see the name and tagline.
- The wordmarks are drawn from vector sources at the exact pixel size of your interface scale and
  display, so they stay sharp at 100 %, 150 % and 200 %. They take their colours from the theme,
  so they also read well on the light theme.
- The plugins' own interfaces show the wordmark too: Plasma's header, and every editor that
  printed its name as plain text in its title strip or name plate (Isoline, Kerf, Abacus, Keys,
  Tercet, Lattice, Convolver, Stereo Width, Clipper, Plumb, Loupe, the note processors and more).
  The name stays as text only where a plugin has no wordmark.

### Knobs: double-click resets, then types

- Double-click any knob or slider in a built-in plugin to put it back to its default value, as
  one undo step. When it already is at its default, the double-click opens the box where you type
  a value instead.
- Right-click a knob or slider: Reset to default is now the first item of its menu, greyed out
  when the value already is the default. The other items (type a value, automation, links, MIDI
  control) stay. Ctrl+click still resets.
- This works the same in every built-in editor, Plasma's own knobs, its arpeggiator knobs (which
  now reset to their real defaults), faders, the Seltmann slice knobs and the X / Y pads included.

### New: control styles (Settings > Theme > Controls)

- Choose how knobs, faders, buttons, meters, fields and displays are drawn, in the main window and
  every plugin editor: Slate (the default: the studio slate look with one consistent finish),
  Graphite (machined graphite with recessed Paper light, the material of the app icon), Hairline
  (flat lines with one accent), Lumen (dark glass, values drawn as light) or Classic (the look
  before control styles). Each card in the picker is a live preview; a new style applies at once,
  open plugin windows included, and can be kept or reverted like the other theme settings.
- Styles change drawing only: sizes, layouts and click areas stay the same. They follow dark or
  light mode, your accent and role colours, and each plugin's own palette where the style uses one.
- The Theme page is now grouped as Appearance, Controls and Sounds.
- Fixed on the Theme page: the selection ring of the first and last style card was cut off; the
  style previews now show the real knob, fader and meter of each style at their real size,
  centred in the card, so a wide window no longer spreads them apart; the cards wrap to fewer
  columns on a narrow page; long names and descriptions end with an ellipsis instead of being
  cut; the sound theme and sound rows keep their Preview and Play buttons inside the page; the
  colour preview's toolbar no longer overlaps itself on a narrow page; in the light theme the
  style previews show the light surfaces the plugin windows really use; and the Keep or Revert
  prompt for a style change names both styles and previews each one.
- Fixed: the outline of the playing step in the channel rack was cut off on its left edge in
  the first column. Selection, focus and highlight outlines on rack steps, mixer strips, playlist
  clips and fields are now drawn inside their control in every style, so a neighbouring control
  or a pane edge can no longer cover or cut them.
- Mixer strip meters follow the control style too, like every other meter.
- Fixed: fader caps sat to the side of their track. In Slate the cap was 3 px left of the slot
  (mixer strips, the Theme page preview, plugin faders), and in Graphite, Hairline and Lumen the
  whole fader sat 4 px left of its place. In every style the cap, the slot, the value fill, the
  ruler and the unity mark now share one centre line, on whole pixels, at every interface scale;
  the ruler shows on both sides of the slot, and the cap lines up exactly with the tick of its
  value. Sliders in plugin editors are centred on their slot the same way.

### Playlist: quieter song markers

- A song marker (Intro, Verse, Chorus and so on) no longer draws a bright line through the whole
  ruler. Its tick is now the left edge of the marker's label, only as tall as the label, in a
  soft shade of the theme's text colour (the loop marker keeps its lit colour).

### New demo song: "Gridline"

- Demo song (File > New from template, or Help > Load demo song) now opens "Gridline", a 4:25
  atmospheric liquid drum & bass track at 174 BPM in D-flat major, made only with the built-in
  instruments, effects and automation (no samples). It has eight sections, each a named marker:
  Intro, Verse, Chorus, Verse 2, Bridge, Breakdown, Chorus 2 and Outro. The lead is a felted
  wooden mallet built from the Graphite interface sound and plays its motif. Underneath are a
  moving reese over a mono sub, a synthesised rain bed with distant thunder, and buses with
  sidechains. In the second chorus the felt keys answer the mallet's hook. Automation lanes shape
  every section.
- It is mixed and mastered to -10 LUFS with a true peak of -1.2 dBTP. The song is compiled into
  the programs, so it opens instantly on every system and package without looking for files,
  and it renders the same every time.
- The demo song opens by itself once, on the first launch of a new install. Later launches
  follow Settings > General > On startup.
- `gridline demo out.json` writes the same song. `tools/make_demo_song.py` is the script that
  composes it, and test `j135_demo_song` checks its markers, loudness and true peak.
- The earlier 16-bar house demo is gone from the programs. The tests keep it as their own test
  song (`tests/fixtures/`), and the command line examples in the README now start from
  `gridline demo song.json`.

### Swing that feels right

- Song swing now moves piano roll notes as well as channel rack steps. Inside every pair of
  steps, counted from the bar line, the off-beat moves later by the swing amount and everything
  between moves in proportion, so 16ths swing like steps while 32nds and triplets bend with them.
  Notes keep their written positions in the piano roll; only playback swings. Channel swing mix
  and truncated swing apply to notes too. Imported projects whose source swung steps only keep
  doing so; right-click the Swing label in the channel rack to choose.
- The swing knob is smooth: swung steps and notes are placed between ticks and played to the
  sample, so every percent of the knob is heard, at any PPQ. Before, small amounts did nothing
  and the knob moved in coarse jumps.
- The loop starter now writes its parts straight and leaves the swing to the song setting.
  MIDI export writes straight notes, as before.
- Note Sequencer and Arpeggiator steps follow the song grid while the song plays: a key pressed
  a little late or early still swings in time, and after the song loops the steps land on the
  grid again. Turning the swing knob takes effect from the next step.
- Note Sequencer: swing pairs restart with each pass of the pattern, so odd lengths keep the
  first step straight. A new Velocity choice: Step x played (new default) scales each step's
  velocity by how hard the key is played; Step only plays the step velocity as before. Projects
  saved earlier keep Step only. A step at velocity 0 rests.
- Arpeggiator: a fixed velocity of 0 rests instead of sending silent notes, and Accent first in
  Chord mode accents one chord per cycle instead of every chord.
- Drum sequencer steps no longer drift from the tempo, odd-length patterns stay on the grid with
  swing, and the Plasma arpeggiator now swings on the song grid when it follows the song.
  Plasma's clip player no longer skips the first notes of a loop, and the Drum Model's driven
  pads now respond to velocity.

### Stand-ins for a missing Serum or Kickstart

- A project (Gridline or FL Studio) whose Serum or Serum 2 is not installed plays it with Plasma;
  a missing Kickstart or Kickstart 2 plays with Tideline. The plugin's saved state is mapped onto
  the stand-in, automation and controller links follow, and the original plugin with its state is
  kept untouched: once it is installed, the project opens with it again. Installed plugins are
  never substituted. The plugin window notes the stand-in, and Replace with Plasma / Tideline
  keeps it for good. See `docs/plugins/plasma.md` and `docs/plugins/tideline.md`.

### Plugin windows: the channel strip hides

- The strip at the top of a plugin's channel window (volume, pan, pitch and the preview keyboard)
  is now hidden by default, which leaves more room for the plugin's editor. The eye button at the
  right of the window's header row (the same eye the mixer uses to show and hide a plugin's
  window) shows it: it slides down in about 140 ms and slides back up when you hide it again. The
  knobs and the keyboard work exactly as before while it is shown.
- It never shows by itself: a plugin window always opens with the strip hidden (after a restart,
  with a project, and when you close the window and open it again). The eye shows it for that
  window while it stays open; nothing of it is saved. With Interface animations off, or when the
  system asks for reduced motion, it switches at once.
- The window grows and shrinks with the strip, docked or popped out into its own window. Installed
  plugins (VST3, CLAP, AU, ...) that open their own interface do so in a window without this strip,
  so their view never moves.

### Undo in plugin editors: one step per gesture

- Ctrl+Z (Cmd+Z on macOS) undoes, and Ctrl+Shift+Z / Ctrl+Y redo, what you did in any Gridline
  plugin editor, also in a plugin window popped out of the main window and while the keyboard is
  in that window. Text fields keep their own undo while you type in them.
- Every gesture is one undo step, whatever the editor: a knob or slider drag, a turn of the mouse
  wheel over a control (the steps of one turn), a typed value, a menu pick, one stroke on a drawn
  shape (Plasma's LFO shapes and curves, wavetable editor, clip and arp editors), an effect added,
  removed or moved in a rack, a preset loaded. Before, two strokes on the same shape could merge
  into one step, one stroke could leave two steps (a parameter and the shape apart), and each
  wheel step was a step of its own.
- External plugins (VST3, CLAP, AU, VST2): an edit gesture in the plugin's own interface and the
  plugin state it reports right after are one undo step, and the plugin following an undo or
  redo no longer adds a step that threw the redo history away.
- In a collaborative project undo still takes back only your own changes, plugin edits included.

### Tidier layouts in plugin editors and panels

- Knobs in a row now share one centre line and their labels one baseline, labels sit centred
  under their knobs, and captions beside menus and value boxes sit on the field's own text line,
  in the built-in plugin editors and the app panels, at 100, 150 and 200 % UI scale. Text is
  placed to the nearest pixel instead of being cut down, so centred labels no longer lean left.
- Fixed overlaps and cut-off text: Plasma's sub oscillator shapes ran into the phase box,
  Halftone's FX rail ran under the clip menu, Saw Swarm's matrix knobs and SYNC button touched
  their neighbours, Retro Phaser's dB scale labels collided, the Maximizer's axis value sat under
  its IN caption, and a note in Crest and Band Splitter's last frequency label were cut off. The channel rack's pattern length buttons sit on one line again.
- A layout check now runs in the test suite: it measures every editor's rows, labels, gaps,
  baselines, overlaps and cut-off text and fails when a change makes any of them worse.

### Every icon is an SVG

- The icons that were still drawn as shapes in code or as text characters are now SVG icons from
  the same set as the rest of the interface: ImGui's tree, combo and menu arrows, check marks,
  close crosses and step buttons; the mixer track icons and plugin category glyphs; the track
  header arm, input and monitor glyphs; playlist clip, loop and fold glyphs; the plugin window
  header's gear, power and preset arrows; the pop out / dock in button; Edison's toolbar; Plasma's
  arrows, gear, pencil, power, save, browse, close, more, undo, redo and audition buttons; and the
  "<", ">", "+", "-", "?", "i" and "=" captions on plugin editor buttons. 88 new icons are drawn
  for Gridline on the same 24-unit grid (`assets/icons/ui/NOTICE.md`).
- Each one is fitted into the pixels the old glyph covered, so nothing grows and no layout or
  click area moves; colours, hover, lit and disabled states and both themes are as before. A
  caption too small for its icon (a 2 px minus) stays text.

### Collaboration: rename in place

- The Collaboration panel no longer has a Rename... button: the project's name at the top is the
  field. A faint box shows around it on hover; click it to edit, then Enter or clicking anywhere
  else renames the project for everyone, and Escape keeps the old name.

### New: windows outside the main window

- Every panel (mixer, channel rack, playlist, piano roll, browser, ...) and every Gridline plugin
  editor has a small pop-out button in its title bar or tab bar: "Pop out into its own window". It
  opens where it was last outside, or beside the main window with the panel's size. The button is
  the only way to detach: dragging a window by its title bar or tab works exactly as before
  (docking, dock targets, Shift keeps it floating), even past the edge of the main window.
- A detached window is an ordinary window of your system: move it by its title bar, resize it by
  its edges and corner (never smaller than the panel allows; fixed-size editors stay fixed). Its
  contents follow the resize live, on every system. Moving it over the main window never docks it.
- To bring it back: its "Dock back into Gridline" button, or its own close button (the red button
  on macOS, X on Windows and Linux, Cmd+W): either docks it back where it was, it stays open.
- Space, shortcuts, the typing keyboard, text fields and drag and drop (browser items, files from
  other applications, drop-to-replace on the channel rack) work in detached windows. Moving
  between Gridline's windows no longer releases held keys; switching to another application still
  does.
- Detached panels reopen where they were, on the same monitor (saved with your window layout,
  never in the project); a window left on a monitor that is gone comes back on one that is there.
- Gridline's plugin windows (a channel's window, an effect editor) are outside the main window
  only while they stay open after you popped them out. Opened again, after a restart, with a
  project, or after you closed one that was popped out, they always open inside the main window;
  the pop-out button puts them back where they last were outside.
  View > Bring all windows back into Gridline returns them all; minimising the main window hides
  them. Dialogs open over the window they were opened from.
- Settings > Interface > "Allow windows outside the main window" (on by default). Off: everything
  stays inside, exactly as before. Not available with the native Wayland driver (XWayland works)
  or inside a plugin host.
- Plugin editor windows (VST3, CLAP, AU, ...) reopen on the monitor you left them on.
- Fixed: the window layout (panel sizes, docking, the rack's position) was saved but never
  loaded; it now comes back at the next start.
- Fixed: resizing the main window on macOS and Windows showed its last picture stretched until the
  mouse was let go; it now redraws continuously while you resize.
  On a slow or busy computer each step of a resize no longer draws the same picture several times
  over.

### Windows inside the main window stay inside it

- Floating windows inside Gridline (the channel rack, the mixer or piano roll when undocked, a
  group of tabs floating together, plugin editors, dialogs) can no longer be dragged off the edge
  and lost. Dragged past an edge of the work area (the top bar, the status bar, the sides) they
  follow with growing resistance, a little way only, and spring back inside when let go, the same
  elastic feel as scrolling past the end of a list. A window larger than the work area keeps its
  title bar and left side in reach. Making the main window smaller brings the windows back inside
  it. Docking by dragging works as before, also on the targets by the main window's edges. With
  "Elastic edges" off (Settings > Interface, or reduced motion) the edge is a hard stop. Windows
  outside the main window (popped out) are not affected.
- Fixed: the pop-out button of the channel rack came away from its title bar (drawn up to ~60 px
  to the right of the close button) while the rack was dragged past the edge of the main window.

### Playlist: paint the clip you clicked, clearer crossfades

- Clicking a clip in the playlist now makes that clip, as it is, what the draw and paint tools
  place. A resized or trimmed audio clip paints with its length, its start in the sample, its fades
  and fade curves, gain, pitch, stretch, tempo sync and reverse; pattern and automation clips keep
  their length and offset. Painted copies are new clips: not muted, in no group. Before, a click
  with the draw tool placed the whole sample at its full length.
- Picking a pattern, sample or automation in the picker (or the source menu) still places it at
  its natural length, with default settings.
- Where two audio clips on a track crossfade, the overlap now shows both clips blended the way
  they play: the outgoing clip's waveform fades out as the incoming one fades in, and the colour of
  the body and title bar moves from one clip to the other, so the pair reads as one cell with no
  edge or outline in the middle. The two fade curves are drawn as faint lines. A selected clip
  still shows where it starts and ends. Only the drawing changed; the crossfade sounds as before.

### New: collaborative projects

- Work on one project together, live, on the same network or across the internet, peer to peer:
  no server and no account. Each person keeps their own windows and transport; channels, notes,
  the playlist, the mixer, automation, Gridline plugin settings and audio files sync in a fraction
  of a second. See docs/collaboration.md.
- Invite with a one-time code that expires (15 minutes to 24 hours); the invitee pastes it in File >
  Join collaborative project... and chooses where the project folder goes. A reply code covers
  routers that need both sides to open the connection. Members reconnect by themselves, through
  each other, or with a reconnect code.
- Connections: direct (same network, IPv6), hole punching (ICE with STUN), automatic router port
  opening (UPnP-IGD, NAT-PMP, PCP; can be turned off), through another collaborator, or an optional
  TURN relay. "Test my connection" reports the router's behaviour, port opening and IPv6.
- End-to-end encrypted (X25519, XChaCha20-Poly1305), changes signed by their authors (EdDSA),
  safety codes and fingerprints to compare. Nothing goes anywhere but to invited people and the
  STUN / TURN server you configure.
- The project saves itself continuously (a crash-safe log with compaction) and stays a normal
  project folder; audio files are stored and sent once, by content, with a silent "Loading"
  placeholder until they have arrived and been checked.
- Colour-coded cursors in the windows you both have open, collaborators in the top bar,
  remote changes flash in their author's colour, "Follow their playhead".
- Collaborators' cursors point at the same thing on every screen whatever the window size,
  layout, interface scale, scroll or zoom: a playlist track and time, a piano roll key and time, a
  channel rack row, a mixer strip, or the button, knob or step under the pointer. They draw on top
  of every window, floating window, popup and menu, fade out quickly where that spot isn't shown
  (a closed or hidden window, another tab or pattern, scrolled away) and back in where it is. The
  cursor is a plain pointer arrow in the collaborator's colour with a thin white rim and a soft
  shadow, sharp at any scale; the name tag is gone (the colour says who it is).
- Collaborators' cursors and pictures: the arrow is the size of your own mouse pointer
  (macOS, Linux and Windows pointer size settings) with softer, rounded corners and a thinner
  outline; it no longer blinks out and in while someone moves between windows (it waits a moment
  before fading, and moves to another window without fading); a plugin editor you have open hides
  the cursors of people who are not in that same plugin. Collaborators' profile pictures now
  actually arrive (they were announced but never sent), update when changed, and are kept for
  offline members and reopened projects (also when you join and someone's greeting reaches you
  before their membership record: their picture was shown but never kept).
- Sound stays on each computer: playback, held keys, previews, plugins playing on their own,
  recording, solo, record arm, input monitoring and plugins' listening switches are never shared,
  and a collaborator's edits never make sound on yours.
- Undo undoes only your own changes. Offline work is normal: changes travel the next time two
  computers that have them are online together, also through a third collaborator. Changes made to
  the same thing while apart go to the admin's Sync review (who, when, before and after, each side's
  change log, preview, keep, restore later).
- Settings > Collaboration: display name, optional contact email (shared only if you allow it),
  profile picture (cropped, made small and stripped of metadata), colour, identity fingerprint,
  connection settings.
- Only Gridline's own plugins in a collaborative project: projects with VST3, VST2, CLAP, AU or LV2
  plugins can't become collaborative (each one is listed), and such plugins are hidden and refused
  in a collaborative project.
- Collaboration needs the newest Gridline: behind the newest release, the buttons are greyed out
  with an Update button, and collaborative projects ask for the update before they open. Peers on
  different versions or builds are refused politely when they connect.
- The Collaboration panel, Join window and Sync review follow the Settings window's layout: section
  panels, a label column, short captions, lit primary and red destructive buttons. People are listed
  with their picture, "you" / "admin" badges, a status lamp (online direct / relayed, connecting,
  offline with the last sync) and Reconnect / Invite again for those offline; invites show their
  state (preparing, the code with a countdown, joined with a large safety code, expired); long
  folders are cut in the middle with the full path on hover; the Join window shows its steps.
- Removing someone: the admin removes a member from the "..." menu in People, with an
  optional note. The removal is signed and checked on every computer: they can't connect, be
  relayed or join with old invites any more, and anything they change after the removal is dropped
  everywhere, while their earlier work stays (with their name in Sync review). With the project
  open they see "You were removed from ... by ..." with Keep a private copy / Close project
  (editing stops, playback doesn't); offline, they learn it the next time they connect. Removed
  (n) in People shows who, when and why, with Re-invite for the admin. The collaboration protocol
  is now version 2.
- What happens to the files: Leave asks whether to keep the folder as a normal project or
  move it to the Trash, with sizes, and offers Wait for sync when some changes aren't confirmed
  yet. Stop sharing reaches everyone (also later, when someone offline reconnects) and is never
  undone by an old copy. Your collaborative projects marks removed, stopped and missing projects
  (Keep a private copy, Locate, Forget); a copied folder can't sync next to the original. This
  project shows the folder (Show in Finder / Files), its size and history, and Clean up unused
  audio; after 30 days without anyone it offers to make the project a normal one. Ending a project
  deletes the other members' cached details on this computer. docs/collaboration.md: "Removing
  someone" and "What happens to the files".
- `gridline collab-run` runs a collaborative session without a window (scripts and tests).
- Collaborative projects have a shared name. "Make this project collaborative..." asks for it
  first (prefilled from the open project; any language, at most 80 characters). Any member renames
  it from the Collaboration panel's header, Project info or Project settings > Collaboration
  ("Rename..."). Online collaborators see the new name at once (window title, panel, top bar, a
  notice "Sam renamed the project to ..."); the others get it when they catch up. Renames made
  while apart on both sides go to the Sync review like other conflicting changes. A rename is one
  undo step. Each computer's project file is renamed to match (made safe as a file name; another
  file is never replaced; case-only renames work on macOS and Windows); folders keep their names
  unless you choose "Also rename the project folder on this computer". Exports, Recent files and
  Recent collaborative projects use the new name, and projects with the same name are told apart by
  their folder. A project file renamed by hand is still found.
- Sharing and renaming in place: the Collaboration panel's "Share this project" section
  holds the name (prefilled, checked as you type) and the folder (next to the project file by
  default, Choose...) with a caption of what happens, and "Make collaborative": no separate name
  window any more. Rename... turns the panel's title, or the Shared name row of Project info and
  Project settings, into a name field with Rename / Cancel and the "Also rename the project folder
  on this computer" option under it. Fixed: a dialog that sizes itself to its content (the old
  name window) shrank by a pixel every frame for over a second after it opened: sections reserved
  one pixel less than their width.
- Collaborators' cursors go behind your windows: every window you have open in front of
  the one a cursor points into covers it (Settings, Project info, the Collaboration panel, dialogs,
  the floating channel rack, mixer or piano roll, popups and menus), cut at the window's edge, not
  faded; in that same window it is drawn on top. Behind a modal it is dimmed with everything else.
- New third-party code: libjuice 1.7.4 and libplum 0.6.0 (MPL-2.0), Monocypher 4.0.2 (BSD-2-Clause
  or CC0), stb_image 2.30 and stb_image_write 1.16 (public domain or MIT); see third_party/NOTICE.md.

### New: Seltmann, the automatic sample chopper (`gl.seltmann`)

- One simple flow: drop audio on Seltmann (from Finder or Explorer, Tracklib, the browser, the
  playlist or the audio editor, or on a Seltmann row in the channel rack; or "Open in Seltmann" in
  the browser), it analyses on its own, pick a layout card and it plays. A calm main view: one
  waveform with the bars and the slices by letter, the tempo with x2 / /2, the chop size (Auto,
  1 bar ... 1/16), the tempo mode, play, drag handles, Make loops and Send to project, the layout
  cards and the pads. Everything advanced (slice inspector, manual cuts, steps and the step
  language, grid tools, sound, loop list) is in a collapsible Edit drawer.
- Reads any material: breaks and drum loops (also with leading silence, a pickup, hits behind the
  beat or a ring-out tail), melodic loops, whole songs (sections and phrases), one-shots and
  ambient textures. Loops lock to their length (whole bars, exact tempo), the tempo and key in
  the file name are used when they are there, and the automatic chop size suits the material:
  breaks on their hits in eighths or sixteenths, songs in bars.
- No more tiny first slice: chops always start on bar 1, and no slice is shorter than half a step.
- 59 chop layouts in tabs (Flip, Phrase, Breaks, Micro, Creative, Mine), six of them new instant
  flips; every layout fits breaks, songs and one-shots alike and never refers to a missing slice.
- Plays as an instrument (slices on keys, the pattern on the octave below, locked to the song,
  following the project tempo by stretching or resampling); loops out as WAV files, drags into the
  playlist, rack or piano roll, or a pattern sent to the project.
- `gridline seltmann-analyse` prints what Seltmann hears in a set of files.

### Stop silences everything

- Stop now stops every sound, not only the song: notes from the piano roll and channel keyboards,
  typed keys, a MIDI keyboard (sustain pedal included), drum and Seltmann pads, the arpeggiator,
  the browser and audio editor previews, and installed plugins (note-offs plus All Notes Off) are
  released with their normal tails. Press Stop again to silence everything at once, delay and reverb
  tails included, with a short fade so nothing clicks; "Panic: stop all sound" is also in the Stop
  button's menu (Ctrl+H). Keys held when Gridline loses focus no longer get stuck.
- Plugins' own Play buttons follow Stop: Seltmann's pattern button (and Kerf's region play, the
  chord editor's preview) shows stopped as soon as Stop, Space, Stop twice, Tools > Stop all sound,
  a MIDI controller's Stop or a focus loss silences it, starts again from the first step with one
  click, and goes off by itself when the sound ends. Stop also ends the audio editor's playback in
  a mixer slot, Shuttle's free-running bar repeat and the effects inside Junction FX. Recordings,
  renders and loops dragged from the playlist's clip list now load into Seltmann (and onto channel
  rows) like browser audio files.
- Play stops a plugin playing on its own first: with the pattern or song stopped, pressing Play
  (Space, the Play button, a MIDI controller's or remote Play / Pause) while Seltmann's pattern,
  Kerf's region play, the chord editor's preview, Loupe's Play (in a mixer slot or on its own),
  Shuttle's free-running held bar or one of them inside Junction FX is sounding stops that playback
  (with its normal release, tails ring on) and leaves Gridline stopped; the next Play plays the
  pattern or song as usual. This works whichever window has the focus; the hint line says what was
  stopped and the Play button's tooltip says so beforehand. Keys you hold, the browser's sample
  preview (it plays on over the song) and effect tails do not count, and starting the song any other
  way (the playlist's play tool, a launched live clip, external sync) still lets the plugin play along.

### Installers in Gridline's design

- The macOS disk image opens as a designed window: a dark Gridline header, Gridline and the
  Applications folder side by side with a drag hint between them, the plugins, command line tool
  and read me in a row below, a Retina background and Gridline's own disk icon.
- The Windows setup is dark, with Gridline artwork for every display scale, a welcome page, the
  license shown as information, a Gridline setup icon and clearer wording.
- Linux packages carry AppStream metadata (description, screenshots, releases), so software
  centres such as GNOME Software and KDE Discover show Gridline properly.
- The read me files in every download start with a short Gridline header.
- macOS: the small Gridline icon in the system's password prompts (for example when Gridline
  reads the access token of its AI assistant connection) is sharp instead of noisy.

## 0.6.1

### Drawing, Convolver and stability

- Smooth drawing: strokes drawn into Cipher's bands, Morph EQ, Curve EQ, Band Delay, Facet's partials,
  Lattice harmonics and Keyboard Mod fill every band between mouse samples and are smoothed
  automatically (Alt draws raw). Each stroke is one undo step. Amount in Settings > Interface >
  Drawing, plus an on/off chip on each surface.
- Convolver: the IR EQ and the IR envelope are edited with points again, never painted. A click adds
  exactly one point (keep the button down to place it), dragging a point moves it with the pointer
  (Shift for fine moves) without adding any, double-click deletes a point, right-click opens a point
  menu (delete, straighten, reset), Alt-drag bends a segment. Every gesture is one undo step, and a
  drag released outside the graph ends cleanly. The editor is redesigned: a large EQ graph with a
  log-frequency grid, dB axis, the impulse's spectrum behind a filled curve and a hover readout; a
  waveform view with a time axis; a source area that takes dropped audio files; knobs grouped into
  Source, Shape, Space, Character and Output sections with value readouts.
- Convolver: new IR EQ and IR envelope curves are smooth. The curve runs through every point with no
  corners and never overshoots between points. One SMOOTH / STRAIGHT button above the graph switches
  the curve on view back to straight segments, which Alt-drag can bend. The switch is one undo step
  and keeps your points and bends. The audio follows the drawn curve exactly. Existing projects,
  presets and FL imports stay straight and sound the same. FL export writes a smooth curve as
  straight points that stay within 0.1 dB of it.
- Quitting while the background plugin scan was still running (first start, new or updated plugins)
  could crash on the way out ("mutex lock failed", a crash report on macOS). Quitting now stops the
  scan (the plugins not reached yet are scanned at the next start) and every other background job
  before Gridline closes; settings and projects are saved as before.

### Fixes from issue #1

- Linux and BSD: the automatic interface scale now follows the desktop's scale setting (Xft.dpi,
  GDK_SCALE, Qt and Wayland scaling) instead of the panel's physical pixel density, so a 1920x1080
  laptop at 100% opens at 100%. A new option, Settings > Interface "Follow the system's display
  scale", can be turned off to set the size yourself.
- Auto Pan: the pad's live dot used the wrong volume scale and could sit outside the pad. The dot and
  the setting ring now share one mapping, stay inside the pad and follow the pointer. The X-Y Pad
  output dot is clamped the same way.
- Floating windows dragged against the top no longer leave an empty band above their content.
- Linux: Space, F1 to F12 and Ctrl/Alt shortcuts reach Gridline while a hosted plugin's own window
  has focus. Windows uses the same rule.
- The play, stop and record buttons act on press.
- The metronome icon ticks on every beat while the metronome is on and the song plays: it snaps
  between facing right and mirrored exactly on the beat, with no in-between frames, and switching the
  metronome on or off only shows its rest pose. A new "Interface animations" switch (Settings >
  Interface > Motion) turns decorative animations off and follows the system's reduced motion setting.
- Channel rack: dropping an audio file or an instrument from the browser (or a file from another
  application) onto a channel row replaces that channel's content. A sample
  channel loads the file; any other instrument becomes a sampler holding it; an instrument or
  instrument preset replaces the channel's instrument. The channel keeps its mixer track, volume,
  pan, steps and notes, and its name unless the name was automatic. The row shows "Replace <name>"
  while you drag. Dropping on the edge between two rows inserts a new channel there, and dropping
  under the rows adds one as before. Each drop is one undo step. A MIDI file dropped on a row fills
  that channel's notes. Mixer slots and strips now refuse instruments, and the playlist and rack
  refuse effects, with a reason. The playlist's clip source picker accepts drops. Loupe loads an
  audio file dropped on its waveform. A file from another application dropped on a plugin's sample
  slot no longer also opens as a new channel.

### Bitcrusher and Tideline

- Bitcrusher: redesigned around a Rate control in Hz. Rate sets the sample rate the signal is held
  at, from 50 Hz up to Off, on a logarithmic knob that reads "11.0 kHz" or "820 Hz". Any rate works,
  not only whole divisions of the audio sample rate, and sweeping or automating it is smooth, with no
  clicks or zipper noise. It replaces Downsample, which divided the audio sample rate by a whole number.
- Bitcrusher: Bits is the second control. It keeps its logarithmic knob, where 1 to 8 bits take 65%
  of the travel, and fractional depths ("5.6 bits"). New Anti-alias and Smoothing controls filter
  the signal before and after the hold. At 0% they let all the crunchy aliasing through; at 100%
  they give a clean, dull lo-fi sound. A new Dither control trades the bit-depth distortion for
  hiss. Mix, Gain, the filter, Squarize and Punch stay.
- Bitcrusher: a new editor puts Rate on a large knob with its readout. Bits sits beside it on a
  second knob, with the number of levels. A live display between them shows the held,
  quantised output over the input wave. Drag the display sideways to set the rate, or up and down
  to set the bits. New factory presets: Handheld 4-bit, Telephone, Sampler 12-bit and Crushed
  sweep.
- Projects, presets and effect chains saved by earlier versions keep their sound. Downsample N
  becomes the audio sample rate set in Settings divided by N (/4 at 44.1 kHz is 11.0 kHz). Automation, pattern
  automation and controller links on Downsample (project schema 8) and on Bits (schema 7) are
  moved to the new knobs when the project loads.
- Tideline: the Split slider's handle now stays under the pointer. It used to move 1.25 times
  as fast as the pointer and drifted after the pointer went past either end. Clicking no longer
  makes it jump, and Shift drags finer. All slider controls in the plugin editors now follow
  the pointer the same way.
- Tideline: the playhead, the output trace, the one-shot End marker and the custom curve points
  now line up with the curve when Shift or Duration are set. Points and the End marker no longer
  jump when you grab them off centre. Shift-dragging the curve wraps around the cycle.
- Tideline Listen plays only the part being ducked: the band in Lows / Highs, and the mid or
  side component when one is selected. Full band with Mid or Side used to ignore Listen. With
  Full band in Stereo everything is ducked, so the button is drawn faint and its tooltip explains
  why.

### Plugin editors

- One shared knob renderer for every built-in editor: anti-aliased rings, hover glow, shaded caps.
- Refined section headers, recessed value fields, gradient graph fills and hover readouts on the
  filter, maximizer, band delay and envelope editors.
- Shuttle: time and volume colour coding, cleaner slot cells and a readout while dragging a point.
- Shuttle: new layout. A header with the Hold pad, the two mix dials and the slots playing now; both
  slot banks with readable names; a large envelope editor with a labelled tool bar, axis labels and
  the smoothing dials beside it; slot settings underneath; an Options panel that also shows the quick
  effect, step gate, scratch and engine settings. Follows the light theme.

### Every parameter checked

- New `gridline param-audit` command and test: every parameter of every built-in plugin is checked
  for an audible effect, engine use, editor wiring, automation and save/load.
- Fixed crashes or runaway output in Crest, Enhance, Lattice ring-mod loops, Octa Filter ALT
  resonance, and Isoline when an oscillator was switched on during playback.
- Wired parameters the engines ignored: pitch bend range (Hybrid, DCO and Hex synths), Hex Synth
  modulation sources, Pocket Synth mod wheel, MIDI Out bend range and pass-through, Spectra Morph
  chorus rate, Grain Scanner volume and transient hold, Kerf minimum slice gap, Pitch Shifter Hi-fi
  tempo sync, Alloy and Halftone chorus, Pixel Tone rows, Pedal Rack boost and more.
- Saw Swarm and Twin VA glide fixes; Note Sequencer ties hold their note.
- Missing editor controls added (Facet fine tune, Folio program controls); percentage readouts that
  showed values like "10000%" fixed.
- Abacus and the sampler no longer misbehave when a sample's start is set to its very end; the
  same kind of fix for the slicer's slice ends, plugin event timing and a few editor labels.

### Gridline's own sound data

- Hex Synth has its own 32 wave tables (classic shapes, tonal shapes, bit noise, formant and sync
  waves), generated by Gridline, so every wave works without FL Studio installed. Imported
  patches keep their wave numbers and get a Gridline wave of the same kind. Kick Sculptor's eight
  noise layers are synthesised too, so they also work without FL Studio.

### Plugins renamed

Gridline's built-in plugins now follow one naming system. Flagships carry their own one-word
names, a family accent and a wordmark in their editor's title bar; everyday studio tools keep
plain descriptive names (Compressor, Parametric EQ, Arpeggiator). Type ids (`gl.*`) are unchanged,
so projects, presets, scripts and FL Studio imports keep working; former names stay searchable in
the plugin picker, the browser and the MCP catalogue (`list_plugin_catalog`), except where a former
name was also the name of an FL Studio plugin. Existing projects keep the channel names they
were saved with.

| Before | Now | Type | Tagline |
|---|---|---|---|
| Trio Synth | **Tercet** | `gl.synth` | Three oscillators, one clean line. |
| Drum Pads | **Abacus** | `gl.pads` | Sixteen pads, counted out on a grid. |
| Slicer | **Kerf** | `gl.slicer` | Cuts loops into slices along the beat. |
| Wavetable | **Isoline** | `gl.wavetable` | Wavetables scanned like contour lines. |
| Matrix FM | **Lattice** | `gl.matrixfm` | Six FM operators wired through one modulation grid. |
| Wave Program | **Folio** | `gl.waveprogram` | Zones, layers and loops bound into one instrument. |
| Additive | **Facet** | `gl.additive` | Additive synthesis, one harmonic facet at a time. |
| Resynth | **Halftone** | `gl.harmor` | Resynthesis that prints sound as fields of partials. |
| Patch Host | **Junction** | `gl.patcher` | Patch plugins together into one instrument. |
| Patch Host FX | **Junction FX** | `gl.patcherfx` | Patch plugins together into one effect. |
| Delay | **Tracer** | `gl.delay` | Echoes that trace the beat, from tape to digital. |
| Hall | **Cloister** | `gl.hall` | Long algorithmic halls with a quiet floor. |
| Time Gate | **Shuttle** | `gl.timegate` | Redraws time and volume on the grid. |
| Mastering Dynamics | **Crest** | `gl.master` | Multiband loudness for the master. |
| Vocoder | **Cipher** | `gl.vocoder` | Speaks any sound through a voice. |
| Pitch Corrector | **Plumb** | `gl.pitcher` | Pulls every note true to the scale. |
| Scope | **Graticule** | `gl.scope` | Scope, spectrum and phase on one measured screen. |
| Audio Editor | **Loupe** | `gl.edison` | The close-up audio editor: waveform, spectrum, markers. |
| Analog | **Analog Synth** | `gl.analog` | tool |
| Groove Synth | **Hybrid Synth** | `gl.gms` | tool |
| Plucker | **Pluck Model** | `gl.plucker` | tool |
| Envelope Controller | **Envelope Mod** | `gl.envctl` | tool |
| Keyboard Controller | **Keyboard Mod** | `gl.keyctl` | tool |
| Formula Controller | **Formula Mod** | `gl.formulactl` | tool |
| Control Surface | **Control Deck** | `gl.surface` | tool |
| Soft Clipper | **Clipper** | `gl.clipper` | tool |
| Stereo Shaper | **Stereo Width** | `gl.stereo` | tool |
| Low Lifter | **Sub Focus** | `gl.lowlift` | tool |
| Scratcher | **Turntable** | `gl.scratcher` | tool |
| Spreader | **Stereo Spread** | `gl.spread` | tool |
| Hit Looper | **Hit Repeater** | `gl.hitloop` | tool |
| Amp Rack | **Pedal Rack** | `gl.amprack` | tool |
| Squeeze | **Pinch** | `gl.squeeze` | tool |
| Pocket Rack | **Pocket FX** | `gl.pocketrack` | tool |
| Key Mapper | **Key Remap** | `gl.keymap` | tool |
| Key Splitter | **Key Zones** | `gl.split` | tool |
| Level Scaler | **Velocity Scale** | `gl.velscale` | tool |
| Free Filter | **Biquad Filter** | `gl.freefilter` | tool |
| Spline Scratcher | **Spline Scratch** | `gl.splinescratch` | tool |

- Editor title strips and the audio editor's window take their titles from the catalogue.
- The FL Studio import report lists every plugin as "FL plugin → Gridline plugin"; the export
  report names the Gridline side by its display name and type.

### New plugin

- New effect: Tideline (`gl.tideline`, Dynamics). It is a rhythmic volume ducker with one big Amount
  dial, 16 pump, sub, trim, reverse and rhythm curves plus a drawable curve, and rates from 1/16
  to 2 bars (triplet and dotted included). It can follow the tempo or be triggered by audio (track
  sidechain) or MIDI, in loop or one-shot mode with an end marker. Duration and shift are
  adjustable, it can duck only the lows or highs, or only the mid or side, and it adds no latency.
  It exports to FL Studio as a Gross Beat volume envelope. See `docs/plugins/tideline.md`.

## 0.6.0

### Pitch and time stretching

- New stretch engine (Signalsmith Stretch, MIT) with a band-limited sinc resampler for pitch:
  pitch shifts land within a hundredth of a cent, drum hits stay sharp and the level no longer
  flutters. Used by playlist audio clips, the sampler, the slicers, the audio editor and the
  pitch shifter.
- Stretch modes: Resample, Auto, Mono / vocal, Transient and Formant keep. They are read from
  and written to FL Studio projects.
- Resample mode and sample playback are band-limited, so pitching up no longer aliases.
- The pitch shifter has a new Hi-fi engine.


### Platforms

- Gridline now builds, tests and ships on Windows (x64 and ARM64), Linux (x86_64 and aarch64),
  macOS (Intel and Apple Silicon, one universal app), FreeBSD, OpenBSD and NetBSD. Every
  platform is built and tested on each change.
- Windows: audio through SDL (WASAPI), MIDI devices through Windows Multimedia, plugin hosting
  (VST3, CLAP, VST2, LV2) with the plugins' own interfaces in Gridline's plugin windows, the
  plugin sandbox (separate process, shared memory, pipes), drag and drop from Explorer and
  browsers with the drop target shown while hovering, the MCP token in the Windows Credential
  Manager, settings in `%APPDATA%\gridline`.
- Gridline as a plugin on Windows: `Gridline.vst3` and `Gridline.clap` with their own editor.
- Linux: the X11 plugin windows and plugin editor are compiled and tested on every
  distribution in the matrix (Ubuntu, Debian, Fedora, Arch, openSUSE, Alpine with musl).
  Wayland sessions run Gridline natively through SDL; plugin interfaces, which are X11
  windows, open through XWayland.
- FreeBSD, OpenBSD, NetBSD: audio through SDL (sndio / OSS), MIDI devices through sndio,
  plugin interfaces on X11.
- Number parsing and formatting in project files no longer depends on the system locale.

### Releases

- Downloads for every platform: a macOS disk image (universal app, plugins, command line tool),
  Windows installers and zip files, Linux AppImages, `.deb`, `.rpm` and `.tar.gz`, BSD
  `.tar.gz` archives, all with SHA-256 checksums.
- Automatic update check: at most once a day Gridline looks for a newer release on GitHub and
  offers to download it, remind you later or skip that version. Turn it off in Settings, General;
  Help, Check for updates checks right away.
- `gridline --version` prints the version.

## 0.5.1

- FL Studio project export: files written by Gridline open in FL Studio 2026, with the effects
  of each mixer insert in their slots and complete states for the formula controller, MIDI out
  and the audio editor.
- Song loop marker: one marker loops the song between itself and the next one; marker actions
  run inside the audio engine, sample accurate.
- The channel rack keeps its volume and pan knobs with long patterns, and the step sequencer
  scrolls sideways.
- Thin mixer: the mouse wheel scrolls the strips instead of changing a fader.
- The playlist's clip source picker can delete audio and automation clip sources.
- Editing tools: right-click deletes only the topmost item, audio clips show a volume line,
  zero-crossing snapping and time stretching have toggles with keys.
- Notifications can be copied and dismissed without clicking through to the playlist.
- Edited audio is saved to a neutral "Edited audio" folder that the browser lists.
- FL Studio project export carries Gridline's own instruments and effects with their sound.
- Interface scale, theme, language, layout reset and audio device changes ask to Keep or
  Revert, and revert by themselves after 15 seconds.
- Piano roll keys light up for sounding notes, drum machine pads flash when hit, and the tool
  strip icons are 16 px.

## 0.5.0

- Drag and drop from other applications: files, file promises, web links and audio data from
  file managers, browsers and sample stores, with the drop target shown under the pointer.
- New interface icons drawn from SVG geometry at the exact screen size.
- Channel envelopes, LFOs and filter: imported projects keep the timing their settings store and
  new ones get smooth timing, in one system.
- Looping pattern clips, Shift+drag copies, an eye toggle for hidden items, a shared minimum
  inset for every editor with an automatic layout audit, effect reordering with the mouse wheel,
  an interactive reverb room display.
- Event lane editing follows the piano roll's rules (nearest stem, line tool).
- FL Studio project import keeps note velocities as MIDI velocities and finds samples that were
  moved next to the project.
- The version comes from one place (`project(VERSION)`), shown in the app, the command line
  and the plugins.
