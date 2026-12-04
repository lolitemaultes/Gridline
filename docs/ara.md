# Editing audio clips in an ARA plugin

Some installed plugins can edit an audio clip directly instead of processing the sound that passes
through a mixer track: pitch and timing editors, for example. They do this through ARA 2. Gridline
hosts ARA 2 for VST3, CLAP and (on macOS) Audio Unit plugins: the plugin reads the clip's audio and the song's
tempo, bars, key and chords, shows the clip in its own window, and from then on the clip plays with the
plugin's edits.

## Editing a clip

Right-click an audio clip (or open its menu from the arrow on its name) and choose **Edit in ARA
plug-in**, then **Edit in** *plugin name*. The menu is the same in Studio, Smooth, the Tracker and
Clips. It lists every installed plugin that offers ARA 2; with none installed it says **No ARA
plug-ins installed**.

The plugin starts a document for the song, reads the clip and opens its own window (titled with the
plugin's name and "ARA") with the clip selected. If the plugin cannot edit the clip, Gridline says why.

What the plugin is given:

- the clip's audio, as the clip's channel plays it;
- the song's tempo map and its bar signatures;
- the song's key from its key markers, and the chords of the [chord lane](chord-lane.md) when there are any.

A greyed-out plugin in the list shows the reason on hover. A clip cannot be edited when:

- it plays reversed (ARA plays audio forwards);
- it has warp markers (remove them first);
- it sits in the Clips grid (those clips are launched by hand; ARA edits arrangement clips);
- its audio is missing.

## How the clip plays

Once a clip is edited, its menu shows the plugin's name and its state instead of **Edit in ARA
plug-in**:

- The state row, for example *plugin*: **edits play**, **analysing** with a percentage while the
  plugin reads the audio, or **not installed: plays unedited**. Point at it for the reason when the
  edits are not playing.
- **Open** *plugin* opens the plugin's window again, with this clip selected.
- **Print edits to audio** turns the clip into an audio clip of what the plugin plays, in its place.
  The new clip no longer needs the plugin.
- **Remove** *plugin* **edits** plays the clip's own audio again. Undo brings the edits back.

The edited sound plays through the clip's own gain, pan and fades, exactly where the clip sits in the
arrangement, and it is in exports and renders as well.

## Saving, undo and sharing

The plugin's edits are saved with the project. Each edit you make in the plugin's window becomes an
undo step in Gridline; the plugin's own analysis of the audio is not a separate step. In a
collaboration session the edits reach the others.

## When the plugin cannot run

- **Run in sandbox.** ARA cannot cross the sandbox's process boundary, so a plugin set to run in the
  sandbox cannot edit clips. Turn off **Run in sandbox** for it (in its plugin settings) to use it here.
- **Plugin missing.** On a computer without the plugin, the clip plays its own audio, unedited, and
  its state reads **not installed: plays unedited**. The edits stay in the project, so they play again
  where the plugin is installed.
- The plugin's window opens only in the Gridline app itself, not when Gridline runs as a plugin inside
  another host.

## See also

- [Audio clip editor](audio-clip-editor.md)
- [Plugin windows](plugin-window.md)
- [The chord lane and the song key](chord-lane.md)
- [Rendering](rendering.md)
- [Collaboration](collaboration.md)
