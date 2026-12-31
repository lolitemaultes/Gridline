<p align="center">
  <img src="docs/images/banner.png" alt="Gridline" width="100%">
</p>

<h3 align="center">A free, open source music workstation built around the grid.</h3>

<p align="center">
  Channel rack, step sequencer, piano roll, playlist and mixer, written from scratch in C++17 and built to run everywhere.
</p>

<p align="center">
  <img alt="Version 0.8.0" src="https://img.shields.io/badge/version-0.8.0-0B0B0B?style=flat-square&labelColor=1F1F1F">
  <img alt="License: GPL-3.0" src="https://img.shields.io/badge/license-GPL--3.0-0B0B0B?style=flat-square&labelColor=1F1F1F">
  <img alt="C++17" src="https://img.shields.io/badge/C%2B%2B-17-0B0B0B?style=flat-square&labelColor=1F1F1F">
  <img alt="Plugins: VST3, CLAP, VST2, AU, LV2" src="https://img.shields.io/badge/plugins-VST3%20%7C%20CLAP%20%7C%20VST2%20%7C%20AU%20%7C%20LV2-0B0B0B?style=flat-square&labelColor=1F1F1F">
  <img alt="Platforms: Windows, macOS, Linux, BSD" src="https://img.shields.io/badge/platforms-Windows%20%7C%20macOS%20%7C%20Linux%20%7C%20BSD-0B0B0B?style=flat-square&labelColor=1F1F1F">
</p>

<p align="center">
  <a href="https://github.com/lolitemaultes/Gridline/releases/latest"><img alt="Download the latest release" src="https://img.shields.io/badge/Download-latest%20release-0B0B0B?style=for-the-badge&logo=github&logoColor=white"></a>
  &nbsp;
  <a href="https://discord.gg/hGXRCcNvjC"><img alt="Join the Gridline Discord" src="https://img.shields.io/badge/Discord-join%20the%20community-5865F2?style=for-the-badge&logo=discord&logoColor=white"></a>
  &nbsp;
  <a href="https://www.reddit.com/r/GridlineDAW/"><img alt="Gridline on Reddit" src="https://img.shields.io/badge/Reddit-r%2FGridlineDAW-FF4500?style=for-the-badge&logo=reddit&logoColor=white"></a>
</p>

<p align="center">
  <a href="#highlights">Highlights</a> &middot;
  <a href="#download">Download</a> &middot;
  <a href="#layouts">Layouts</a> &middot;
  <a href="#screenshots">Screenshots</a> &middot;
  <a href="#features">Features</a> &middot;
  <a href="#building-from-source">Build</a> &middot;
  <a href="#documentation">Docs</a> &middot;
  <a href="#community">Community</a>
</p>

<br>

## Highlights

<table>
<tr>
<td width="33%" valign="top">

**Make music together**<br>
Work on one project live with other people, peer to peer and end-to-end encrypted. No server, no account.

</td>
<td width="33%" valign="top">

**184 instruments and effects**<br>
Led by the flagships Plasma, Seltmann, Platter, Tideline, Chater and Loupe, each with its own editor.

</td>
<td width="33%" valign="top">

**The Gridline Suite**<br>
126 of Gridline's own instruments and effects for any DAW, each its own VST3, CLAP and AU file: take only the ones you want.

</td>
</tr>
<tr>
<td valign="top">

**Real plugins, real interfaces**<br>
Host VST3, CLAP, VST2, AU and LV2 plugins with their own interface, optionally sandboxed.

</td>
<td valign="top">

**DJ decks and a sample chopper**<br>
Platter puts two decks and a mixer on a channel. Seltmann finds the tempo, chops and flips any audio.

</td>
<td valign="top">

**One smooth stretch engine**<br>
Clips, the sampler, slices and Platter share one engine that sounds the same live and in a render.

</td>
</tr>
<tr>
<td valign="top">

**Split stems on your computer**<br>
Separate any clip into vocals, drums, bass and other, right onto new tracks.

</td>
<td valign="top">

**A mixer that keeps time**<br>
Delay compensation, parallel processing, sidechains and a Stage view. Renders are bit-identical.

</td>
<td valign="top">

**Runs everywhere**<br>
Windows, macOS, Linux, FreeBSD, OpenBSD and NetBSD, on x86 and ARM.

</td>
</tr>
</table>

## Download

Get the files for your system from the [latest release](https://github.com/lolitemaultes/Gridline/releases/latest).

| System | Architectures | Files |
|---|---|---|
| **Windows 10 / 11** | x64, ARM64 | `-installer.exe` or portable `.zip` |
| **macOS 11 or later** | Apple Silicon and Intel (universal) | `.dmg` with the app, the command line tool and the VST3, CLAP and AU plugins |
| **Linux** | x86_64, aarch64 | `.AppImage`, `.deb` (Debian, Ubuntu), `.rpm` (Fedora, openSUSE) or `.tar.gz` |
| **Debian 11 to 13, Ubuntu 22.04+** | amd64, arm64 | `.deb`, see [docs/debian.md](docs/debian.md) |
| **FreeBSD, OpenBSD, NetBSD** | x86_64 | `.tar.gz`, built and tested on each system |
| **Chromebooks** | Intel, AMD, ARM | the Linux `.deb` in the Linux development environment, see [docs/chromeos.md](docs/chromeos.md) |

The app downloads the [Gridline Suite](docs/gridline-suite.md) and Gridline Suite Mini plugins you tick (Settings > Files > Plugins for other programs), one file each; the app itself carries none.

### Only the plugins

For other music programs, without the app. Gridline Suite (126 instruments and effects) and Gridline Suite Mini (35 compact effects) each come two ways.

Every plugin is a file of its own per format (`Plasma.vst3`, `Plasma.clap` and, on macOS, `Plasma.component`), in a folder per suite, so your music program lists only the plugins you take.

| Way | macOS | Windows | Linux | FreeBSD, OpenBSD, NetBSD |
|---|---|---|---|---|
| **Installer**: tick the plugins your music program should list, and the formats | `Gridline-Suite-<version>-macos-universal.pkg` | `Gridline-Suite-<version>-windows-setup.exe` (x64 and ARM64) | `Gridline-Suite-<version>-linux-x86_64-setup.run` (or `aarch64`) | `Gridline-Suite-<version>-<system>-x86_64-setup.run` |
| **All plugins**: every plugin of one format, no installer | `Gridline-Suite-<version>-macos-vst3-instruments.zip` and `-effects.zip` (or `-clap-`, `-au-`) | `...-windows-x64-vst3.zip` (or `arm64`, `-clap`) | `...-linux-x86_64-vst3.zip` (or `aarch64`, `-clap`) | `...-<system>-x86_64-vst3.zip` (or `-clap`) |

Suite Mini files are named the same way with `Gridline-Suite-Mini-`; its all-plugins download is one zip for Windows, Linux and the BSDs each (`Gridline-Suite-Mini-<version>-linux-all.zip` and so on) with every format, and one per format for macOS (`Gridline-Suite-Mini-<version>-macos-vst3.zip`). Formats: VST3 and CLAP everywhere, Audio Unit on macOS.

**Which file do I want?**

- You want Gridline itself: take the app download for your system. Its plugins for other music programs are a tick away in Settings > Files > Plugins for other programs.
- You only want the plugins in another music program: take the **installer** for your system and tick the plugins and formats you want, even just one. It installs exactly those files. Run it again to change your picks.
- You cannot or do not want to run an installer: take the **all plugins** zip of your format and copy the plugins you want yourself (a README inside says where).
- Not sure about the format: CLAP or VST3 work in most programs; Audio Unit is for macOS programs that only take Audio Units.

<details>
<summary><b>Install notes: checksums, unsigned builds, Wayland and betas</b></summary>

<br>

- **Checksums.** Every release lists SHA-256 checksums in `Gridline-<version>-SHA256SUMS`.
- **Unsigned builds.** The builds are not signed by Apple or Microsoft. On macOS, open the app the first time with right-click, Open. On Windows, choose "More info", then "Run anyway" in the SmartScreen prompt.
- **Plugin installer on macOS.** The `.pkg` is not signed by Apple either. If macOS says it cannot verify it, open System Settings > Privacy & Security, scroll down and click Open Anyway, then open the installer again. Plugins copied from a zip may need the download flag removed before a music program can open them: `xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Gridline\ Suite` (the same for the CLAP folder, and for `Components/Gridline*.component`). The installer does not need this.
- **Plugin installer on Linux and BSD.** Run it with `sh Gridline-Suite-<version>-linux-x86_64-setup.run`. It installs for your user (`~/.vst3`, `~/.clap`) without root, or system-wide with `--system`; `--help` lists the scripted options, and `--uninstall` removes it.
- **Plugin update check.** The plugins look for a new version at most once a day, send no personal data, show a notice with a Download button and never install anything by themselves. Turn it off in any plugin's menu or in the installer ([docs/updates.md](docs/updates.md)).
- **Debian and Ubuntu.** Install with `sudo apt install ./Gridline-<version>-linux-amd64.deb`.
- **Wayland.** Gridline runs natively through SDL. Hosted plugin interfaces are X11 windows and open through XWayland. Windows outside the main window need X11 or XWayland (`SDL_VIDEODRIVER=x11`). See [docs/wayland.md](docs/wayland.md).
- **Updates.** The AppImage, the `.tar.gz` folder, the macOS app, the `.deb` and `.rpm` packages and the Windows setup update themselves on the start screen, and the old version comes back by itself if the new one does not start. Turn it off with **Install updates automatically** in Settings > General > Updates.
- **Beta versions** are published as GitHub [Pre-releases](https://github.com/lolitemaultes/Gridline/releases). The update check offers them only when **Include beta versions** is ticked in Settings > General > Updates ([docs/updates.md](docs/updates.md)).

The [release notes](https://github.com/lolitemaultes/Gridline/releases/latest) have the install steps for each system.

</details>

## Layouts

**One project, two ways to work.** Arrange the main window as Studio or Tracker. Both are views of the same project, with the same channels, clips, mixer and undo history, so you can start a song in one layout and finish it in another. The layout is your own setting, never part of the project: in a shared session each collaborator works in the layout they like, and every layout keeps your theme.

### Studio

<p align="center">
  <img src="docs/images/layouts/studio.png" alt="The Studio layout playing the demo song: the browser, the pattern list, the playlist arrangement and the mixer with its insert slots" width="100%">
</p>

*The pattern workflow Gridline grew up with. For beat makers who build loops first and arrange them after.*

- **Channel rack and playlist.** Build loops as patterns in the step sequencer and piano roll, then arrange them as clips beside audio and automation.
- **Mixer beside it** with insert slots, sends and the Stage view a click away.
- **Panels that pop out** onto another monitor, and windows that keep their place.

### Tracker

<p align="center">
  <img src="docs/images/layouts/tracker.png" alt="The Tracker layout playing the demo song: the header band with the order list, scopes and instruments, and the pattern editor with the drum notes of a chorus" width="100%">
</p>

*The song as rows of notes, one column per channel, typed from the computer keyboard. For keyboard-first writers and module fans.*

- **The pattern editor** takes notes from two rows of the computer keyboard, with instrument, volume and effect columns.
- **The header band** holds the order list, a live scope for each channel, the instrument list and the buttons, with pages for the song, piano roll, steps, mixer, Modulation, Stage, pads and audio below it.
- **Every edit is an ordinary edit** of the project, so the piano roll and Studio see the same notes. `.xm` and `.mod` modules open as projects.

Clips and Smooth, the two beta layouts of 0.7.9, are being rebuilt and come back in a later version. Projects keep everything they saved for them, and Gridline opens in Studio if you last used one of them. See [docs/clips-and-smooth.md](docs/clips-and-smooth.md).

### Switching layouts

Pick a layout in **View > Window layout**, from **Layout** on the welcome screen or in **Settings > Interface**. The window switches at once. Each layout can bring its own shortcuts and menus; turn off **Matching shortcuts** or **Matching menus** to keep yours. Each layout remembers your changes to it, and **View > Reset window layout** brings back its default arrangement. See [docs/workspaces.md](docs/workspaces.md) for pane tabs and workspaces.

## Screenshots

<table>
<tr>
<td width="50%"><img src="docs/images/piano-roll.png" alt="Piano roll"></td>
<td width="50%"><img src="docs/images/chord-editor.png" alt="Chord progression editor"></td>
</tr>
<tr>
<td><b>Piano roll.</b> Slides, pitch bend drawn on each note, ghost notes, scale highlighting, and tools to quantize, chop, strum, arpeggiate and randomize.</td>
<td><b>Chord progressions.</b> Pick a key, generate or type a progression, shape rhythm and voicing, and write it into the pattern.</td>
</tr>
<tr>
<td width="50%"><img src="docs/images/audio-editor.png" alt="Audio editor"></td>
<td width="50%"><img src="docs/images/automation.png" alt="Automation clip editor"></td>
</tr>
<tr>
<td><b>Loupe, the audio editor.</b> Waveform and spectral views, markers, time stretch and pitch shift, noise reduction, beat slicing and loudness readouts.</td>
<td><b>Automation.</b> Thirteen curve shapes, tension handles, an LFO tool, a shape library and recording from knob moves, in the playlist or inside a pattern.</td>
</tr>
<tr>
<td width="50%"><img src="docs/images/welcome.png" alt="The welcome screen with recent projects"></td>
<td width="50%"><img src="docs/images/plugin-picker.png" alt="Plugin picker"></td>
</tr>
<tr>
<td><b>Welcome screen.</b> Recent projects with a sketch of each arrangement, favourites, templates, search and the Collaborative view.</td>
<td><b>Plugin picker.</b> Every instrument and effect with a preview of its editor, by category, with search and favourites.</td>
</tr>
</table>

<p align="center">
  <img src="docs/images/editors.png" alt="A selection of built-in plugin editors" width="100%">
</p>

## Features

### Workflow

- **Pattern workflow.** Build loops in the channel rack, arrange them as clips in the playlist and mix them on inserts. Patterns, audio and automation share the same tracks.
- **The Score.** The piano roll's notes as written music: write and drag them on staves, put words under them, and save sheet music as a PDF or MusicXML. See [docs/score.md](docs/score.md).
- **Two window layouts.** Studio and Tracker, each a different way into the same project. See [Layouts](#layouts).
- **Meter changes, MPE and slides.** A song can change meter as it goes. MPE keyboards play every built-in instrument note by note, and each note's pressure and timbre record, edit and play back. Slide notes glide on every instrument.
- **Movement on every knob.** The Modulation board moves any knob with LFOs, envelopes, Chaos (a smooth movement that never repeats) and Random sources, the same on every export, and every plugin window has eight macro knobs. Draw your own LFO shapes or start from a preset. See [docs/lfo-board.md](docs/lfo-board.md).
- **Chords and keys.** A chord lane under the ruler holds the song's chords and key, typed, suggested or read from what plays. See [docs/chord-lane.md](docs/chord-lane.md).
- **Play it live.** The Pads view turns the song into a clip grid with a crossfader, performance macros and loop layers, in every layout. See [docs/pads.md](docs/pads.md).
- **Arrangements.** Keep several arrangements of one song and switch between them from the header of any layout, and export one or all of them.
- **Note Script.** Write a few lines that add, change or hold notes as they play, in a code editor with completion, examples and a live preview. See [docs/plugins/note-script.md](docs/plugins/note-script.md).
- **Layers, SFZ and SF2.** Layer channels split and stack instruments by key and velocity. The Multisampler plays SFZ instruments, and the Patch Player plays SF2 files as their patches.
- **Tracker modules.** Open `.xm` and `.mod` modules as projects, played by the Tracker Sampler, which also works as a sampler for your own sounds.
- **Welcome screen.** A short setup wizard and a guided tour on first start ([docs/setup-wizard.md](docs/setup-wizard.md)), then recent projects, favourites, templates and the demo song. Big projects load in a window that counts every sample and plugin, and Cancel takes you back.
- **Windows on every monitor.** Pop the mixer, piano roll, browser or any Gridline plugin editor out into its own window and put it on another screen.
- **Your look, your sounds.** Five control styles (Slate, Graphite, Hairline, Lumen and Classic), light and dark themes, your own accent and role colours, and interface sound themes.

### Recording, editing and mixing

- **Recording.** Audio input with latency compensation and input monitoring, take lanes you comp by dragging, quick punch, a Record window with every setting, and MIDI learn on every control.
- **Capture.** Play first, decide later: Capture turns what you just played into notes, even when nothing was recording.
- **Scribe.** Edit the notes inside a recording of a voice or a solo instrument: pitch, timing, length, drift, vibrato and formant. See [docs/scribe.md](docs/scribe.md).
- **Clip editing.** One Audio clip window for a clip and its sampler, with a Main page and an Advanced view, Loupe's repair tools right on the clip, and render to audio from anywhere. Several selected audio clips change together. Stretched clips follow the project tempo; clips you never stretched keep their audio when the tempo changes. See [docs/audio-clip-editor.md](docs/audio-clip-editor.md).
- **Stretch and pitch.** One continuous engine, from half speed to four times and an octave either way. Pick Stretch, Resample or, for clips and the sampler, Rubber Band.
- **Mixer.** Smooth swing, plugin delay compensation, parallel processing on several cores, sends, sidechains, groups, stems and a per-track EQ.
- **Stage view.** Place tracks on a stage: left and right, near and far, how wide. Split a big project into rooms. See [docs/stage-view.md](docs/stage-view.md).
- **Surround.** Mix in 5.1 or 7.1 on the Stage, on speakers or on headphones in 3D, and export it. See [docs/stage-view.md](docs/stage-view.md).
- **Hardware.** Mackie Control and HUI surfaces, Hardware Insert for outboard gear with its round trip measured, MIDI Out to other channels, Novation Launchpad Pro [MK3] and Novation FLkey support, and MIDI devices picked up when you plug them in. See [docs/midi-devices.md](docs/midi-devices.md).
- **Split stems and Import from URL.** Separate a clip into four or six stems on your own computer ([docs/stems.md](docs/stems.md)), or bring a web page's audio in as a lossless WAV clip ([docs/import-url.md](docs/import-url.md)).
- **Track Receipt.** Help > Track Receipt... measures which parts of which original recordings a project plays, per song or per marker area, and writes a spreadsheet and a PDF for sample licensing. A helper, not legal advice. See [docs/track-receipt.md](docs/track-receipt.md).

### Instruments and effects

184 built-in instruments and effects. Every one has its own editor, every gesture in it is one undo step, and double-clicking a knob resets it (or lets you type a value when it is already at its default). Not sure which instrument is which? The [guide to the instruments](docs/instruments.md) shows each one with what kind of sound engine it is and what it is good for.

<details>
<summary><b>The instruments and effects</b></summary>

<br>

**Flagships**

| Name | What it is |
|---|---|
| **Plasma** | Wavetable hybrid synth |
| **Seltmann** | Automatic sample chopper |
| **Platter** | Two DJ decks and a mixer |
| **Tideline** | Tempo-synced ducking, triggered by a mixer track, a channel's notes and clips or MIDI |
| **Chater** | Dreamy, spacey glitch: soft breaks, glitter, tape haze and a long shimmering hall |
| **Loupe** | Audio editor |

**More instruments and effects**

| Name | What it is |
|---|---|
| **Lattice** | Six-operator FM |
| **Isoline** | Wavetable |
| **Facet** | Additive |
| **Halftone** | Resynthesis |
| **Tercet** | Three-oscillator synth |
| **Abacus** | Drum pads |
| **Kerf** | Region slicer that cuts on the beat grid |
| **Pixel Tone** | Plays your own pictures |
| **Turntable** | Scratch a sample on a platter |
| **Folio** | Sampler |
| **Shuttle** | Time and volume |
| **Tracer** | Delay |
| **Cloister** | Reverb |
| **Crest** | Mastering |
| **Cipher** | Vocoder |
| **Plumb** | Pitch correction |
| **Autox** | Pitch correction for voices, live or recorded, with a Graph and a Needle view |
| **Junction** | Patching: modules and cables, parallel paths, sidechains, feedback and eight macros |
| **Furrow** | Moving notches, from a slow phaser to a comb that answers the drums |
| **Scribe** | The notes of a recording, one by one |
| **Graticule** | Scope |

Around them: plain-named EQs, dynamics, modulation, physical models and utilities, plus Gridline Suite Mini, 35 compact single-purpose effects.

</details>

<details>
<summary><b>Plasma, the wavetable hybrid synth</b></summary>

<br>

<p align="center">
  <img src="docs/images/plasma.png" alt="Plasma's Synth tab: the layers, Root, the filter and the amp as blocks in signal order" width="100%">
</p>

- **Sources.** Three layers that each play a wavetable, a multisample, a sample, a granular cloud or a spectral resynthesis, plus a Root oscillator and a Texture layer.
- **Morphing.** Two morph slots per layer with 103 modes (FM, PD, AM and RM among them), and stacks of up to 16 voices.
- **Filters.** Two filters with 106 types.
- **Movement.** 4 envelopes, 10 drawable LFOs, 8 macros and key, touch and chance sources. Drag a source's dot onto any control to link it: 64 links in all.
- **Effects and play.** Three effect lanes with up to 24 effects, an arpeggiator, a phrase player and a table editor.
- **Two views.** The Synth tab shows blocks in signal order. Press Tab for the Patch view, which draws the same sound as boxes and wires.
- **Presets.** Plasma can also read presets of some third-party wavetable synths. Nothing from another product ships with Gridline.

<p align="center">
  <img src="docs/images/plasma-patch.png" alt="Plasma's Patch view: sources, filters, amp and effects wired to the output" width="100%">
</p>

See [docs/plugins/plasma.md](docs/plugins/plasma.md).

</details>

<details>
<summary><b>Platter, two DJ decks on a channel</b></summary>

<br>

<p align="center">
  <img src="docs/images/platter.png" alt="Platter with a track on each deck and the mixer between them" width="100%">
</p>

- **Decks.** Drop a track and Platter finds its tempo and beat grid. A tempo fader with a 6, 10, 16 or 100 percent range, key lock and sync (both off on a new deck, so it plays like a turntable), cue and play, eight hot cues, loops, beat jumps, slip mode, motor start and brake, and stacked three-band colour waveforms.
- **Mixer.** Trim, a three-band EQ with kills, a filter per channel, channel faders and a crossfader with assign, curve, cut and reverse.
- **Scratching.** A jog wheel sets the record's speed, a mouse drag follows the hand, the rim nudges, and a fast release throws the record. See [docs/plugins/platter-scratching.md](docs/plugins/platter-scratching.md).
- **DJ controllers.** Ready mappings for the Pioneer DDJ-200, Hercules DJControl Inpulse 200 and Numark Mixtrack Pro FX, with LEDs that follow each deck. Any other controller maps through MIDI learn.
- **Recorded performances.** What you play becomes plain, editable automation that replays exactly as played. See [docs/plugins/platter-recording.md](docs/plugins/platter-recording.md).

Platter is part of the Gridline Suite, so it also runs in other DAWs.

</details>

<details>
<summary><b>Seltmann, the automatic sample chopper</b></summary>

<br>

<p align="center">
  <img src="docs/images/seltmann.png" alt="Seltmann with a chopped beat, its sequence lane, layouts and pads" width="100%">
</p>

Drop in any audio (a break, a loop, a whole song, a one-shot or a texture). Seltmann works out what it is, its tempo and where bar 1 starts, chops it into lettered regions, and plays as soon as you pick one of 59 layout cards.

- **Sequence lane.** Reorder, split and join regions; drag the cut between two regions to resize both.
- **Per-region and per-step pitch.** Drag a readout or turn the mouse wheel over it.
- **Steps with their own length.** Drag a block's right edge to shorten or lengthen that step.
- **Record from an input** with pause, a level meter and the take drawn as it records.
- **Drag out** the result as a loop, MIDI or a pattern. See [docs/plugins/seltmann.md](docs/plugins/seltmann.md).

</details>

### Work together

<p align="center">
  <img src="docs/images/collaboration.png" alt="A collaborative session: the Collaboration panel, a collaborator's cursor and their edits in the playlist" width="100%">
</p>

Two or more people can work on one project at the same time, on the same network or across the internet. Invite someone with a one-time code; each collaborator gets a colour, a cursor and a picture, and everyone keeps their own windows, transport and sound.

<details>
<summary><b>How collaboration works</b></summary>

<br>

<p align="center">
  <img src="docs/images/collaborative-view.png" alt="The welcome screen's Collaborative view: shared projects, who is working on them, changes waiting" width="100%">
</p>

- **No server, no account.** Computers connect peer to peer: directly, by hole punching (ICE with STUN), through automatic router port opening (UPnP-IGD, NAT-PMP, PCP), through another collaborator or an optional TURN relay. **Test my connection** reports what your network allows.
- **Invites** are one-time codes that expire (15 minutes to 24 hours). Both sides see the same safety code to compare.
- **Real-time sync.** Channels, notes, the playlist, the mixer, automation, Gridline plugin settings and audio files sync in a fraction of a second. **Follow their playhead** listens along.
- **Presence.** Collaborators' cursors point at the same track, note, step or knob on every screen, and their changes flash in their colour.
- **Safe.** End-to-end encrypted (X25519, XChaCha20-Poly1305), every change signed by its author, saved in a crash-safe log. Undo takes back only your own changes.
- **The Collaborative view** on the welcome screen lists every collaborative project with its members, your role and who is working on it right now.
- **Installed plugins too.** VST3, VST2, CLAP, Audio Unit and LV2 plugins share their settings; someone who lacks a plugin is told which one to install.
- **Chat** beside the Browser, with **Send to chat...** on clips, patterns, channels, tracks, plugins, knobs, notes and markers.
- Everyone in a session needs the same, newest Gridline version.

See [docs/collaboration.md](docs/collaboration.md).

</details>

### Plugins

<details>
<summary><b>The Gridline Suite: Gridline's plugins for any DAW</b></summary>

<br>

The **Gridline Suite** is 126 instruments and effects (54 instruments, 72 effects), every one a file of its own per format (`Plasma.vst3`, `Plasma.clap` and, on macOS, `Plasma.component`), listed under the vendor Gridline. Take them from Gridline (Settings > Files > Plugins for other programs downloads the ones you tick) or from the release's installers and zips. **Gridline Suite Mini**, 35 compact effects, comes the same way.

- Same DSP and the same resizable, HiDPI editor as inside Gridline.
- Every parameter named and automatable; effects add **Mix** and **Bypass**.
- Sidechain inputs where an effect uses one, factory presets, and latency reported to the host.
- State is saved the way Gridline saves it, so a sound moves between hosts unchanged.

The Windows, `.deb` and `.rpm` installers put the suite where hosts find it. On macOS, the AppImage and the `.tar.gz` builds, Gridline offers to copy it into your plug-in folders on first launch. See [docs/gridline-suite.md](docs/gridline-suite.md).

</details>

<details>
<summary><b>Plugin hosting: VST3, CLAP, VST2, AU and LV2</b></summary>

<br>

<p align="center">
  <img src="docs/images/plugin-manager.png" alt="The plugin manager: one row per plugin with its formats, and the details of the selected one" width="100%">
</p>

- **Plugin manager.** Each plugin once, with its formats, a clean category, favourites and a details panel. Pick a preferred format globally or per plugin.
- **Own interfaces.** A plugin opens with its own interface under the same header row as every built-in plugin: the menu, its name, presets, A/B compare, bypass, sandbox, CPU and latency. Edits in it can be undone.
- **ARA 2.** Plugins that support ARA edit audio clips in place, saved with the project. See [docs/ara.md](docs/ara.md).
- **Offline plugins.** Keep any plugin off the internet, one by one. See [docs/plugin-network.md](docs/plugin-network.md).
- **Safe scanning.** Plugins are scanned in a child process, so a plugin that crashes, hangs or uses too much memory is blocked instead of taking Gridline down.
- **Sandbox.** Run a plugin in its own process. If it crashes, Gridline keeps playing and you can reload it.
- **Host features.** Transport and tempo, sample-accurate notes and parameters, sidechain input, MIDI output, offline render mode, latency reporting, CLAP parameter modulation and preset discovery.
- **LV2** is read directly from each bundle's Turtle files, with presets, state, the worker and latency.
- **Missing plugins.** A few popular third-party synths and effects that are not installed play through a Gridline stand-in, while the original and its state stay in the project untouched. Installed plugins are always hosted as themselves.
- **Compatibility sweep.** `gridline plugin-check` tests every scanned plugin at several sample rates and buffer sizes.

| Format | Where Gridline looks |
|---|---|
| VST3 | `~/Library/Audio/Plug-Ins/VST3`, `/Library/Audio/Plug-Ins/VST3`; Windows `Common Files\VST3`, `%LOCALAPPDATA%\Programs\Common\VST3`; Linux / BSD `~/.vst3`, `/usr/lib/vst3`, `/usr/local/lib/vst3` |
| CLAP | `.../Plug-Ins/CLAP`; Windows `Common Files\CLAP`, `%LOCALAPPDATA%\Programs\Common\CLAP`; Linux / BSD `~/.clap`, `/usr/lib/clap`, `/usr/local/lib/clap`; `$CLAP_PATH` |
| VST2 | `.../Plug-Ins/VST`; Windows `Program Files\VSTPlugins`, `Program Files\Steinberg\VSTPlugins`, `Common Files\VST2`; Linux / BSD `~/.vst`, `/usr/lib/vst`; `$VST_PATH` |
| AU (macOS) | the system component registry |
| LV2 | `~/Library/Audio/Plug-Ins/LV2`, `/Library/Audio/Plug-Ins/LV2`, `~/.lv2`, `/usr/local/lib/lv2`; on Linux `~/.lv2`, `/usr/local/lib/lv2`, `/usr/lib/lv2`; `$LV2_PATH` |

VST2 support uses Gridline's own description of the binary interface; no VST2 SDK code is included. No plugin binaries are shipped.

</details>

<details>
<summary><b>Gridline as a plugin inside another DAW</b></summary>

<br>

The same build produces Gridline itself as a CLAP, VST3 and (on macOS) Audio Unit plugin, so the whole workstation runs inside another host.

| Plugin | Kind | Audio | MIDI |
|---|---|---|---|
| **Gridline** | instrument | stereo out, plus 15 stereo outputs for mixer inserts 1 to 15 | in |
| **Gridline FX** | effect | stereo in, sidechain in, stereo out | in (CLAP, VST3) |

- **Transport.** Follows the host's transport, tempo and position by default.
- **MIDI input** plays the selected channel, or MIDI channels 1 to 16 play rack channels 1 to 16.
- **Host parameters** are 16 macros. Right-click any control and choose **Link to host macro**.
- **State** is the whole project. Latency is reported to the host, and renders are identical from run to run.
- **Installed plugins** scanned by the Gridline app load inside it with their own interfaces.

```sh
cmake --build build --target gridline_clap gridline_vst3   # build/plugins/Gridline.clap, Gridline.vst3
cmake --build build --target gridline_au                   # macOS: build/plugins/Gridline.component
cmake --build build --target install-plugins               # copy the bundles into your user plugin folders
```

</details>

### Projects and files

- **Demo song.** File > New from template > Demo song opens "Gridline", a 4:25 liquid drum & bass track at 174 BPM made only with the built-in instruments, effects and automation: no samples.
- **Project files** are versioned JSON, saved as `.gridline` (or `.gridlinez`, zipped with their samples). Older files are upgraded on load.
- **Versions and recovery.** Gridline keeps a version of a changing project every 2 minutes and before every big change, offers a recovery copy after a crash, and has a safe mode without third-party plugins. See [docs/versions-and-recovery.md](docs/versions-and-recovery.md).
- **Import and export.** MIDI files, DAWproject files, audio export (WAV, FLAC, MP3, OGG, M4A, Opus) and stems.
- **Scripting and remote control.** Sandboxed Lua scripts, an optional, off by default MCP server for AI assistants, and OSC in and out.

<details>
<summary><b>Opening and saving <code>.flp</code> projects</b></summary>

<br>

Gridline opens `.flp` projects, zipped loop packages (`.zip`) and `.fst` presets, so existing work can be brought across. **File, Open** (or drag and drop) opens them like any project; saving asks where and in which format, so the original is never overwritten unasked.

- Channels, patterns, notes, playlist clips, automation, markers and mixer routing are imported.
- Stock instruments and effects are mapped to their Gridline equivalents with their settings.
- Third-party plugins load as the installed plugin with their saved state, or stay as placeholders until installed.
- Projects can be saved back to `.flp`, or as a zipped loop package with every sample. Unchanged parts are written back exactly as imported.
- Gridline instruments without a counterpart are written as Gridline Suite plugins (VST3), with muted audio copies by default, or as Suite plugins only, or rendered to audio.

From the command line: `gridline export-flp song.gridline -o song.flp --gridline-plugins fallback|suite|render`.

</details>

<details>
<summary><b>Command line</b></summary>

<br>

```sh
build/gridline demo    song.gridline                        # write the demo song to a project file
build/gridline info    song.gridline                        # inspect a project
build/gridline render  song.gridline -o out.wav --bits 24   # render to audio (also .flac, .mp3, .ogg, .m4a, --stems)
build/gridline export-midi song.gridline -o song.mid        # write a MIDI file
build/gridline export-xm song.gridline -o song.xm           # write a tracker module (.xm)
build/gridline import-midi song.mid -o song.gridline        # read a MIDI file
build/gridline zip     song.gridline -o song.gridlinez      # project plus samples
build/gridline export-flp-zip song.gridline -o song.zip     # zipped .flp loop package
build/gridline plugin-check --all --json report.json        # plugin compatibility sweep
build/gridline bench   song.gridline                        # load, save and render timings
build/gridline seltmann-analyse loop.wav                    # tempo, kind and slices Seltmann hears
build/gridline track-receipt song.gridline --out receipt/   # which parts of which original recordings are used
build/gridline mcp     song.gridline                        # MCP server for AI assistants (docs/mcp.md)
build/gridline collab-run --test-connection                 # router type, port mapping and IPv6 for collaboration
build/gridline suite status|install|remove                  # manage the Gridline Suite plugins
```

</details>

## Building from source

Gridline needs CMake, a C++17 compiler and SDL2. Everything else is bundled in `third_party/`.

```sh
# macOS
brew install cmake sdl2

# Debian / Ubuntu
sudo apt install build-essential cmake pkg-config libsdl2-dev libgl-dev libasound2-dev libjack-jackd2-dev libx11-dev

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4         # a fixed job count: a bare -j can run out of memory
ctest --test-dir build          # about 1,100 tests
./build/gridline-app            # start the app
```

<details>
<summary><b>Other systems and build options</b></summary>

<br>

```sh
# Fedora
sudo dnf install cmake gcc-c++ SDL2-devel alsa-lib-devel libX11-devel mesa-libGL-devel
# Arch
sudo pacman -S cmake sdl2 alsa-lib libx11 mesa
# FreeBSD
pkg install cmake ninja sdl2 libX11 sndio
# OpenBSD
pkg_add cmake ninja sdl2
```

On **Windows** (Visual Studio 2022 or its Build Tools, from a developer command prompt), SDL2 is built from source:

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DGRIDLINE_BUNDLED_SDL2=ON
cmake --build build
ctest --test-dir build
build\gridline-app.exe
```

- **Packages.** Configure with `-DGRIDLINE_BUILD_TESTS=OFF -DGRIDLINE_DEV_ASSETS=OFF` to leave out the tests, most of the build. `cmake --build build --target gridline gridline-app` builds just the app and the command line tool; for Gridline as a VST3 and CLAP plugin, add `-DGRIDLINE_INSTALL_PLUGINS=ON` and the targets `gridline_vst3 gridline_clap`. Then run `cmake --install build`.
- **Plugins.** `cmake --build build --target gridline_suite_gridline` builds the Gridline Suite into `build/plugins/`.
- **Core only.** `./build.sh` builds the command line tool, runs the core tests and renders the demo song.
- **Tests and your screen.** The tests open real windows but keep them off your screen and never take the keyboard, so they can run while you work ([docs/quiet-windows.md](docs/quiet-windows.md)).
- **CI.** Every change is built and tested on each system above; `tools/ci/install-deps.sh` installs the dependencies.
- **Audio and MIDI.** Audio goes through SDL (Core Audio, WASAPI, ALSA / PulseAudio / PipeWire / JACK, sndio / OSS). MIDI goes through RtMidi (CoreMIDI, Windows Multimedia, ALSA, JACK) and sndio on the BSDs. See [docs/midi-devices.md](docs/midi-devices.md).

</details>

<details>
<summary><b>Architecture</b></summary>

<br>

| Area | Where | What it does |
|---|---|---|
| Model | `src/core/Song`, `Types`, `Document`, `Undo` | Channels, patterns, clips and mixer with stable ids. Every edit is an undoable command. |
| Project files | `src/core/Project`, `Json` | Versioned JSON with migration, validation and atomic saves. |
| Engine | `src/engine/AudioEngine`, `Program`, `ProgramGraph` | Real-time engine with delay compensation and a parallel mixer graph. |
| Plugins | `src/packs/`, `src/engine/` | The built-in instruments and effects, one pack per family. |
| Hosting | `src/host/` | VST3, CLAP, VST2, AU and LV2 backends, scanning, sandbox and editor windows. |
| Collaboration | `src/collab/` | Invites, connections, encryption, the shared change log and file transfer. |
| Gridline as a plugin | `src/plugin/` | CLAP, VST3 and Audio Unit entry points, transport, macros, state and the embedded editor. |
| Interface | `src/app/` | SDL2, OpenGL 3 and Dear ImGui. Controls are drawn in code; icons are SVG files rasterised at the screen's pixel size. |
| Import and export | `src/core/flp/`, `src/core/MidiFile`, `src/engine/Export` | Project import, MIDI, audio export and stems. |

</details>

## Documentation

| Topic | Guides |
|---|---|
| **Editing** | [Automation](docs/automation.md), [Piano roll](docs/piano-roll.md), [Score](docs/score.md), [Playlist](docs/playlist.md), [Mixer](docs/mixer.md), [Stage view](docs/stage-view.md), [Layers](docs/layers.md), [Slide notes](docs/slide-notes.md), [Meter changes](docs/meter-changes.md), [Channel rack](docs/channel-rack.md), [Chord lane](docs/chord-lane.md), [Pads](docs/pads.md), [Device chain and Braid](docs/device-chain.md), [Swing presets](docs/swing-presets.md) |
| **Audio** | [Recording](docs/recording.md), [Split stems](docs/stems.md), [Import from URL](docs/import-url.md), [Warp markers](docs/warp-markers.md), [Freeze](docs/freeze.md), [Loop files](docs/loop-files.md), [SFZ](docs/sfz.md), [Drum kits](docs/drum-kits.md), [Sound library](docs/sound-library.md), [Speech](docs/speech.md), [Scribe](docs/scribe.md), [Audio clip window](docs/audio-clip-editor.md), [ARA plugins](docs/ara.md), [Rendering](docs/rendering.md), [Mix check](docs/mix-check.md), [Tracker Sampler](docs/tracker-sampler.md), [Track Receipt](docs/track-receipt.md) |
| **Plugins** | [Gridline Suite](docs/gridline-suite.md), [Plasma](docs/plugins/plasma.md), [Seltmann](docs/plugins/seltmann.md), [Platter scratching](docs/plugins/platter-scratching.md), [Platter recording](docs/plugins/platter-recording.md), [Autox](docs/plugins/autox.md), [Note Script](docs/plugins/note-script.md), [Tideline](docs/plugins/tideline.md), [Chater](docs/plugins/chater.md), [Loupe](docs/plugins/loupe.md), [Synths pack](docs/plugins/synths.md), [Terrace](docs/plugins/terrace.md), [Shaper](docs/plugins/shaper.md), [Patch Player](docs/patch-player.md), [Instruments](docs/instruments.md), [Modulation](docs/lfo-board.md), [Plugin window](docs/plugin-window.md), [Plugins offline](docs/plugin-network.md) |
| **Working together** | [Collaborative projects](docs/collaboration.md), [Relay server](docs/turn-relay.md), [Notes](docs/notes.md) |
| **Interface** | [Themes](docs/themes.md), [Detachable windows](docs/detachable-windows.md), [Command palette](docs/command-palette.md), [Workspaces](docs/workspaces.md), [Browser tabs](docs/browser-tabs.md), [Keyboard shortcuts](docs/keyboard-shortcuts.md), [Browser keys](docs/browser-keys.md), [Right-click menus](docs/context-menus.md), [Typing keyboard](docs/typing-keyboard.md), [Setup wizard](docs/setup-wizard.md) |
| **Hardware** | [MIDI devices](docs/midi-devices.md), [MPE](docs/mpe.md), [CV and gate](docs/cv-gate.md), [Launchpad Pro \[MK3\]](docs/controllers/launchpad-pro-mk3.md), [Novation FLkey](docs/controllers/novation-flkey.md), [ASIO on Windows](docs/asio.md), [JACK and PipeWire](docs/jack.md), [Game controller](docs/game-controller.md) |
| **Systems** | [Debian and Ubuntu](docs/debian.md), [Chromebooks](docs/chromeos.md), [Wayland](docs/wayland.md), [Opening files](docs/opening-files.md), [DAWproject](docs/dawproject.md), [Updates](docs/updates.md), [Data folder](docs/data-folder.md), [Crash reports](docs/crash-reports.md), [Versions and recovery](docs/versions-and-recovery.md) |
| **Automation and scripting** | [Lua scripting](docs/scripting.md), [AI assistants (MCP)](docs/mcp.md), [OSC](docs/osc.md) |

[CHANGELOG.md](CHANGELOG.md) lists what changed in each version.

## Community

<p>
  <a href="https://discord.gg/hGXRCcNvjC"><img alt="Join the Gridline Discord" src="https://img.shields.io/badge/Discord-join%20the%20community-5865F2?style=for-the-badge&logo=discord&logoColor=white"></a>
  &nbsp;
  <a href="https://www.reddit.com/r/GridlineDAW/"><img alt="Gridline on Reddit" src="https://img.shields.io/badge/Reddit-r%2FGridlineDAW-FF4500?style=for-the-badge&logo=reddit&logoColor=white"></a>
</p>

Join the [Gridline Discord](https://discord.gg/hGXRCcNvjC) or [r/GridlineDAW](https://www.reddit.com/r/GridlineDAW/) on Reddit to share tracks, ask questions, report bugs and follow development.

**Contributing.** Bug reports, ideas and pull requests are welcome on [GitHub](https://github.com/lolitemaultes/Gridline). Please build and run the tests (`ctest --test-dir build`) before opening a pull request.

## Credits

**[Contributors](https://github.com/lolitemaultes/Gridline/graphs/contributors)**

- [Leslie Moulatt](https://github.com/lolitemaultes) (lolitemaultes)
- [Claude](https://github.com/claude) (claude)
- [donmakarona](https://github.com/donmakarona)
- [PopcornPanda](https://github.com/PopcornPanda)
- 990x (990x4445)
- Renfeld (secretghost1911)

**Active beta testers and bug fixers on the Gridline committee**

| Name | Handle |
|---|---|
| nyzx! | nyzinux |
| 牛牛 | westley87 |
| IcedQuinn | icedquinn |
| Alexander Timothy | alexanderthegreatless |
| DigiCak3⚓ | digicak3 |
| d.jäger | theaussiecommie |

## License

Gridline is free software, released under the GNU General Public License v3.0 (see `LICENSE`).

<details>
<summary><b>Third-party licences and credits</b></summary>

<br>

- Bundled libraries keep their own licences, all GPL-compatible: Dear ImGui (MIT), Lua 5.4 (MIT), RtMidi (MIT-style), Signalsmith Stretch and Signalsmith Linear (MIT), the Rubber Band Library (GPL-2.0-or-later, used under the GPL-3.0), CLAP headers (MIT), VST3 plug-in interfaces (MIT), LV2 headers (ISC), dr_libs and stb_vorbis (public domain or MIT-0), nanosvg (zlib), and for collaborative projects libjuice and libplum (MPL-2.0), Monocypher (BSD-2-Clause or CC0), stb_image and stb_image_write (public domain or MIT). Screen reader support uses AccessKit and other Rust libraries (MIT, Apache-2.0 and similar); the Linux downloads carry their licence texts in `share/gridline/licences`. See `third_party/NOTICE.md` and each folder under `third_party/`.
- The ASIO backend on Windows uses Steinberg's ASIO interface under the GPLv3 option of its dual licence; no SDK file is included (see [docs/asio.md](docs/asio.md)). ASIO is a trademark of Steinberg Media Technologies GmbH.
- The interface icons in `assets/icons/ui/` use geometry from Lucide (ISC) and Tabler Icons (MIT); see `assets/icons/ui/NOTICE.md`.
- Platter's controller jog wheel uses scratch code from [Mixxx](https://mixxx.org) 2.4.2 ([source](https://github.com/mixxxdj/mixxx), GPL-2.0-or-later, Copyright (C) 2001-2024 Mixxx Development Team), modified for Gridline (`src/packs/platter/platter_mixxx_scratch.h`); the rest of Platter's scratching follows Mixxx's approach in Gridline's own code. See `third_party/NOTICE.md`.
- Headphones 3D uses head measurements from the [SADIE II Database](https://doi.org/10.5281/zenodo.12092466) by AudioLab, University of York (Apache License 2.0), repacked for Gridline; see `assets/hrir/NOTICE` and `assets/hrir/LICENSE`.
- Gridline is an independent project. Trademarks of other products are used only to describe file and plugin compatibility.

</details>

<sub>The README artwork is generated by `tools/make_readme_art.py` from Gridline's brand assets and screenshots of the app taken by `tools/readme_shots.sh`.</sub>
