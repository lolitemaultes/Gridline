#include "Settings.h"
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "DrawSmooth.h"
#include "Project.h"
#include "Platform.h"

namespace gl {

namespace fs = std::filesystem;

namespace {
Json b(bool v) {
  Json j;
  j.type = Json::Type::Bool;
  j.boolean = v;
  return j;
}
}  // namespace

Settings::Settings() {
  defaults_ = {
      {"undo.maxLevels", Json::makeNumber(100)},
      {"undo.skipEmpty", b(false)},            // K-141 (shared projects)
      {"undo.showCollaborators", b(false)},    // K-141: history panel
      {"backup.frequency", Json::makeNumber(3)},  // BackupFrequency (Backup.h)
      {"backup.maxCount", Json::makeNumber(100)},
      {"backup.location", Json::makeString("global")},  // "global" | "project"
      {"project.defaultPpq", Json::makeNumber(96)},
      {"project.defaultTempo", Json::makeNumber(140)},
      {"import.flData", Json::makeString("")},  // FL Studio factory data folder ("" = detect)
      // K-333: the Patch Player's own lists ("<file>|<bank>|<program>" or a file per line) and the
      // MIDI import's instrument choice (a Patch Player on this SF2 file, or the synths as before).
      {"patchplayer.starred", Json::makeString("")},
      {"patchplayer.recent", Json::makeString("")},
      {"patchplayer.files", Json::makeString("")},
      {"midiImport.patchPlayer", b(false)},
      {"midiImport.sf2", Json::makeString("")},
      {"import.urlAutoUpdate", b(true)},           // J-192: keep yt-dlp and ffmpeg current (at most once a day: at start-up and when used)
      {"import.urlLastUpdateCheck", Json::makeNumber(0)},  // J-192: seconds since 1970 of the last complete yt-dlp / ffmpeg check
      {"import.urlPlacement", Json::makeNumber(0)},  // J-192: 0 = clip on a new track at the playhead, 1 = browser only
      // The Open / Save dialog: pinned folders, recent folders, the last folder per dialog ("title\tfolder"
      // lines), hidden files, the sort column (0 name, 1 size, 2 kind, 3 modified) and its size (0 = default).
      {"input.gamepad", Json::makeString("auto")},  // K-199: game controller: "auto" (Game mode or a pad pressed), "on", "off"
      {"input.gamepadHintShown", b(false)},  // K-199: the one-time "Menu opens the command pad" note
      {"input.dockPlugins", Json::makeString("auto")},  // K-199: built-in plugin windows docked with the main view: "auto" (Game mode), "on", "off"
      {"input.trackpadGestures", b(true)},  // K-410: native trackpad gestures (pinch zoom, 2D pan, smart-zoom; macOS + Windows)
      {"speech.voice", Json::makeString("")},  // K-107: the Speech dialog's last voice and settings (SpeechUi.cpp)
      {"files.dialogFavourites", Json::makeString("")},
      {"files.dialogRecent", Json::makeString("")},
      {"files.dialogLast", Json::makeString("")},
      {"files.dialogHidden", b(false)},
      {"files.dialogSort", Json::makeNumber(0)},
      {"files.dialogSortDesc", b(false)},
      {"files.dialogW", Json::makeNumber(0)},
      {"files.dialogH", Json::makeNumber(0)},
      {"audio.sampleRate", Json::makeNumber(44100)},
      {"audio.bufferFrames", Json::makeNumber(256)},
      {"audio.pdc", b(true)},                  // plugin delay compensation
      // K-87: freeze and hibernate. An out-of-date frozen unit renders again by itself; plugins the
      // song does not use hibernate; a woken hibernating plugin sleeps again after this many seconds
      // (0 = never).
      {"freeze.autoRefreeze", b(true)},
      {"freeze.autoHibernate", b(false)},
      {"freeze.sleepSeconds", Json::makeNumber(30)},
      {"freeze.zipLeaveOut", b(false)},
      {"rack.selectionFollows", b(true)},  // K-234: rack and mixer selections follow each other
      {"ui.channelHeader", b(true)},  // K-279: the channel window's header row (colour, name, instrument, route)
      {"playlist.pickerAudition", b(true)},  // K-235: pressing a clip source in the picker auditions it
      {"playlist.pickerFloating", b(false)},  // the clip source picker as its own dockable window (not in the Playlist)
      {"browser.dropSampler", Json::makeString("")},  // sampler for audio dropped on the rack ("" = built-in gl.sampler, else a hosted type)
      {"smooth.libraryPreview", b(true)},  // Smooth's Library: a click on a patch plays a C5 note of it (the header's speaker)
      {"freeze.restSilent", b(true)},  // K-277: silent instruments rest (Options > Rest silent instruments)
      {"audio.threads", Json::makeNumber(0)},  // mixer processing threads (0 = automatic)
      // Audio input & recording (J-8).
      {"audio.inputDevice", Json::makeString("")},     // "" = none, "*" = system default
      {"audio.inputChannels", Json::makeNumber(2)},
      {"audio.outputChannels", Json::makeNumber(2)},    // K-101: system audio outputs (3-4, 5-6, ... are extra pairs)
      {"audio.inputOffsetMs", Json::makeNumber(0)},    // manual recording offset (+ = later)
      {"audio.loopbackLatency", Json::makeNumber(0)},  // K-123: measured round trip (samples; 0 = not measured)
      {"audio.loopbackSetup", Json::makeString("")},   //   the devices, rate and buffer it was measured with
      {"audio.loopbackInput", Json::makeNumber(0)},    //   the input channel the cable comes back on
      {"audio.recordBits", Json::makeNumber(32)},      // 32 = float, 24 / 16 = PCM
      // K-6 / K-95 / K-357: audio backend. "system" = SDL (WASAPI / DirectSound / CoreAudio / PulseAudio / PipeWire) or WASAPI
      // Exclusive when enabled (Windows), "asio" = an ASIO driver (Windows), "jack" = JACK / PipeWire named ports (Linux).
      {"audio.backend", Json::makeString("system")},
      {"audio.wasapi.exclusive", b(false)},            // K-95: Windows WASAPI Exclusive event-driven low-latency mode (falls back to shared automatically)
      {"audio.asio.driver", Json::makeString("")},
      {"audio.asio.buffer", Json::makeNumber(0)},       // frames, 0 = the driver's preferred size
      {"audio.asio.sampleRate", Json::makeNumber(0)},   // 0 = the device's current rate
      {"audio.asio.inFirst", Json::makeNumber(0)},      // first device input (0-based) = mixer In 1
      {"audio.asio.inCount", Json::makeNumber(2)},      // device inputs opened (0 = none: the system input device)
      {"audio.asio.outMain", Json::makeNumber(0)},      // first device output of the main pair
      {"audio.asio.extraOuts", Json::makeString("")},   // "mixer:firstOut,..." extra output pairs
      // K-357: JACK / PipeWire audio driver (Linux; simulated server with GRIDLINE_FAKE_JACK).
      {"audio.jack.inputs", Json::makeNumber(2)},          // input ports (0..16)
      {"audio.jack.extraPairs", Json::makeNumber(0)},      // extra stereo output pairs (0..15)
      {"audio.jack.extraOuts", Json::makeString("")},      // "mixer:pair,..." mixer tracks sent to extra pairs
      {"audio.jack.connectOutputs", b(true)},              // main outputs to physical playback on new projects
      {"audio.jack.connectInputs", b(false)},              // inputs to physical capture (off avoids mic feedback)
      {"audio.jack.restoreLinks", b(true)},                // save and restore port connections per project
      {"audio.jack.autoReturn", b(true)},                  // return to JACK when the server comes back
      {"audio.jack.bufferRequest", Json::makeNumber(0)},   // 0 = server default; requested frames otherwise
      {"audio.jack.clientName", Json::makeString("Gridline")},
      {"audio.jack.library", Json::makeString("")},        // explicit libjack.so.0 path (advanced)
      {"master.targetLufs", Json::makeNumber(-14)},    // RN-09: master chain loudness target
      // J-31: recording extras, audio logger, piano roll extras, quantized jumps.
      {"record.autoUnarm", b(false)},                  // disarm the tracks after a recording
      {"record.ignoreSilent", b(false)},               // takes quieter than -60 dBFS are not kept
      {"record.naming", Json::makeNumber(0)},          // clip names: 0 insert name, 1 input name
      {"record.nameTracks", b(true)},                  // name empty playlist tracks after the take
      {"record.takeLanes", b(true)},                   // K-123: loop passes as take lanes on the track (off: tracks below)
      {"record.window", Json::makeNumber(0)},          // K-123: the Recording card opens on Record: 0 always, 1 first time per song, 2 never
      {"record.form", Json::makeNumber(0)},            // K-123: record controls as 0 the card, 1 a strip under the top bar, 2 the card + keep the Record window
      // K-226: the record options, kept between runs (loadRecordOptions / saveRecordOptions).
      {"record.midi.overdub", b(true)},                // notes: merge (off: replace what a pass plays over)
      {"record.midi.quantize", b(true)},               // note starts snap to the piano roll grid
      {"record.midi.quantizeLength", b(false)},        // note lengths snap too
      {"record.midi.takes", b(false)},                 // loop recording: a new take per pass
      {"record.midi.takeFolders", b(true)},            // K-112B (R14-04): Smooth, merging: a pass over regions makes a take folder (off: stacks)
      {"record.midi.notes", b(true)},                  // what records: notes
      {"record.midi.automation", b(true)},             // what records: linked controller moves
      {"record.midi.bend", b(true)},                   // K-123: what records: pitch bend (an MPE note's bend, linked bend moves)
      {"record.midi.pressure", b(true)},               // K-123: what records: pressure (aftertouch)
      {"record.midi.program", b(true)},                // K-123: what records: program changes (linked)
      {"record.midi.autoTarget", Json::makeNumber(0)}, // controller moves into: 0 automatic, 1 pattern events, 2 automation clips
      {"record.countInBars", Json::makeNumber(0)},     // count-in before recording: 0 (off), 1, 2 or 4 bars
      {"record.monitor.inputOnly", b(false)},          // K-123: armed tracks in Auto hear the input all the time (off: tape style around the punch)
      {"record.monitor.lowLatency", b(false)},         // K-123: while recording, armed tracks skip effects that add latency
      {"record.preRoll", b(false)},                    // K-123: play from before the punch in
      {"record.preRollBeats", Json::makeNumber(4)},    //   by this many beats
      {"record.postRoll", b(false)},                   // K-123: play on past the punch out, then stop
      {"record.postRollBeats", Json::makeNumber(4)},
      {"record.punch", b(true)},                       // punch in and out at the playlist time selection
      {"record.audio", b(true)},                       // what records: audio into the playlist (armed tracks)
      {"record.audioEditor", b(false)},                // what records: audio into the audio editor
      // K-123 (0.7.7, core A): quick punch, capture while armed, start on the first note, punch crossfades.
      {"record.quickPunch", b(false)},                 // while playing, Record punches in and out (one take, one undo step)
      {"record.captureSeconds", Json::makeNumber(60)}, // input every armed track keeps while not recording (0 = off)
      {"record.startOnNote", b(false)},                // with Record on, Play waits for the first note (or sound)
      {"record.startLevelDb", Json::makeNumber(-30)},  //   or an armed input this loud (dBFS; 0 = notes only)
      {"record.punchFadeMs", Json::makeNumber(10)},    // crossfade at the punch points (0 = off)
      {"logger.enabled", b(false)},                    // audio logger keeps the last minutes
      {"logger.minutes", Json::makeNumber(2)},         // 1 / 2 / 5 / 10
      {"logger.source", Json::makeNumber(0)},          // AudioLogger::Source: 0 armed inputs, 1 master
      // J-79: playlist audio clip editing toggles (global, like FL's toolbar switches).
      {"playlist.stretchResize", b(false)},            // resizing audio clips time-stretches them
      {"playlist.showFades", b(true)},                 // fade + volume handles on audio clips
      {"playlist.zeroCross", b(false)},                // audio clip edits land on zero crossings
      {"playlist.patternPreview", Json::makeNumber(0)}, // J-173: pattern clips show 0 notes + automation, 1 notes, 2 automation
      {"piano.snapIncomingMidi", b(false)},            // played notes land on the highlighted scale
      {"piano.editableGhosts", b(false)},              // clicking a ghost note edits it in place
      {"piano.followKeyMarkers", b(true)},             // scale highlighting follows key markers
      {"piano.previewWhilePlaying", b(false)},         // K-422: note preview while transport plays (off by default)
      {"piano.laneGrid.velocity", Json::makeNumber(0)},  // K-423: event-lane snap grid index per lane
      {"piano.laneGrid.pan", Json::makeNumber(0)},
      {"piano.laneGrid.release", Json::makeNumber(0)},
      {"piano.laneGrid.fine", Json::makeNumber(0)},
      {"piano.laneGrid.modX", Json::makeNumber(0)},
      {"piano.laneGrid.modY", Json::makeNumber(0)},
      {"piano.recentChords", Json::makeString("")},    // the chord stamp's recent chords (chord indices, most recent first)
      {"piano.laneHeight", Json::makeNumber(0)},       // K-171: the lower lane's height in px (0 = automatic)
      {"piano.smoothLane", b(false)},                  // K-112D (audit G9): Smooth's velocity lane shown (hidden until asked for)
      {"piano.smoothNoteColour", Json::makeString("velocity")},  // K-112D D4: Smooth's notes by "velocity" or "region" colour
      {"piano.autoDrawCurve", Json::makeNumber(1)},    // K-171/K-202: curve the lane and the clip editor draw: 0 stepped, 1 linear (default), 2 smooth
      {"transport.jumpQuantize", Json::makeNumber(0)}, // ops::jumpGrid mode (0 = jump at once)
      {"transport.rememberSeek", b(true)},             // J-49: Stop returns to the last set song position
      {"transport.smoothRememberSeek", b(false)},      // GitHub #92: the same in Smooth, whose Stop stops in place unless this is on
      {"transport.stopAtEnd", b(false)},               // K-415: Song mode stops at end instead of looping back to start
      {"ui.scale", Json::makeNumber(1.0)},
      {"ui.windowSystem", Json::makeString("auto")},  // K-153: "auto" (X11 through XWayland when there is one) or "wayland" (Linux, BSD)
      {"ui.scaleAuto", b(true)},             // J-91: ui.scale is multiplied by the desktop's scale (core/UiScale.h)
      {"ui.detachWindows", b(true)},         // J-113: windows can be dragged out of the main window
      {"ui.pluginsInside", b(true)},         // 0.7.8: installed plugins' interfaces open inside Gridline (off: in windows of their own)
      {"ui.pluginsInDeviceChain", b(false)}, // open channel plugins inline in the Device chain when it is in view
      {"ui.editorZoom", Json::makeString("")},  // K-19: plugin editor sizes per type ("gl.eq=1.5;..."), core/EditorZoom.h
      {"ui.pluginWindowSize", Json::makeNumber(1.0)},   // K-136, K-147: built-in plugin editors' size, 0.6 .. 1.5 (edzoom::kGlobalDefault)
      {"ui.pluginWindowFit", b(false)},                 // K-136: small editors open larger on a large screen (K-19's automatic size)
      {"ui.loupePinned", b(false)},          // K-15: Loupe is a panel of the main layout
      {"ui.clipDoubleClick", Json::makeString("editor")},
      {"ui.clipWindowView", Json::makeString("main")},  // 0.7.8: the Audio clip window's view: "main" (one page) or "advanced" (the tabs)
      {"ui.clipWindowPanel", Json::makeNumber(0)},  // 0.7.8: the Audio clip window's settings, a share of its height as last dragged (0: as they need)  // K-249: a double-click on an audio clip opens "editor", "channel" (channel settings) or "loupe"
      {"export.clipsDir", Json::makeString("")},  // K-251: the folder the last "each clip to a file" went to
      {"render.lastOptions", Json::makeString("")},  // K-254: the render sheet's remembered options
      // K-253: Trim silence at the ends / Remove silence (engine/Silence.h Options), the same everywhere.
      {"silence.autoThreshold", b(true)},
      {"silence.thresholdDb", Json::makeNumber(-50)},
      {"silence.minGapMs", Json::makeNumber(300)},
      {"silence.marginMs", Json::makeNumber(25)},
      {"silence.fadeMs", Json::makeNumber(5)},
      {"silence.keepBreaths", b(true)},
      {"silence.ripple", b(false)},
      {"tracker.volumeColumn", b(true)},     // K-106: the pattern editor shows the volume sub-column
      {"tracker.panColumn", b(true)},        // K-106: ... the pan sub-column
      {"tracker.effectColumn", b(true)},     // K-106: ... the effect sub-column
      {"tracker.rowBase", Json::makeString("hex")},  // K-106: row numbers "hex" or "dec"
      {"tracker.emptyDots", b(true)},        // K-106: empty fields show dots (off: blank)
      {"tracker.flats", b(false)},          // K-106: note names with flats (Db4) instead of sharps (C#4)
      {"tracker.multiEdit", b(false)},      // K-106: notes typed together go to the next enabled tracks, on one row
      {"tracker.trackBase", Json::makeNumber(1)},  // K-106, R6-04: track numbers count from 1 (2.08, refs 149 and 165; one number per track and instrument) or 0
      {"tracker.trackWidth", Json::makeNumber(0)},     // K-106 cp16: characters every track is widened by (a header edge dragged)
      {"tracker.visibleTracks", Json::makeNumber(0)},  // K-106: tracks in view at most (0: as many as fit; 4, 6, 8, 12, 16)
      {"tracker.patternZoom", Json::makeNumber(0)},    // K-106 cp17: the pattern's sideways zoom (0 as set .. 6 the narrowest tracks)
      {"tracker.patternFit", b(false)},                // K-106 cp17: the zoom follows "every track in view"
      {"tracker.frameFold", Json::makeNumber(0)},      // K-106 cp24: the Channel frame (0 folds it in a short window, 1 folded, 2 whole)
      {"tracker.songLaneWidth", Json::makeNumber(0)},  // K-106 cp17: the Song page's lane width in px (0: the lanes share the width)
      {"tracker.timelineZoom", Json::makeNumber(1)},   // K-106 cp17: the Song timeline's zoom (1: the whole song in view)
      {"tracker.volumeMacros", Json::makeString("")},  // K-106: the ten volume macros ("20,,40,...")
      {"tracker.effectMacros", Json::makeString("")},  // K-106: the ten effect macros ("P01,,...")
      {"tracker.multiRecord", b(false)},   // K-106: each recorded note goes to the next enabled track
      {"tracker.multiJazz", b(false)},     // K-106: notes only played sound on the enabled tracks in turn
      {"tracker.recSnap", Json::makeNumber(0)},  // K-106 cp15: record quantize (0 off; 1, 2, 4, 8, 16 rows)
      {"tracker.recordKeyOff", b(false)},  // K-106: a key let go while recording writes the note's end there
      {"tracker.cutCopies", b(true)},      // K-106: a cut keeps what it took in the clipboard (off: it only deletes)
      {"tracker.insDelLength", b(false)},  // K-106, R7-15: a line inserted / deleted on every track changes the pattern length
      {"tracker.tallRows", b(false)},      // K-106: taller pattern rows (more space between them)
      {"tracker.beatHighlight", b(true)},  // K-106: beat and bar rows lit (and their row numbers)
      {"tracker.trackFrames", b(true)},    // K-106: lines between the tracks
      {"tracker.trackNumbers", b(true)},   // K-106: the track headers show the track's number
      {"tracker.scopeLines", b(false)},    // K-106: the scopes draw a line, not filled bars
      {"tracker.diskFolder", Json::makeString("")},   // K-106: the Files screen's folder (empty: the project's, else home)
      {"tracker.diskSort", Json::makeString("name")},  // K-106: the Files list by "name" or by "type" (extension first)
      {"tracker.sampleView", Json::makeString("classic")},  // K-391: a Sampler's Sample editor in the Tracker: "classic" or "advanced"
      {"tracker.diskAll", b(false)},       // K-106: the Files list shows every file, not only the kind picked
      {"ui.plasmaFull", b(false)},           // K-164: Plasma editor shows every control in place (Full) instead of Simple
      {"loupe.autoScroll", b(true)},         // Loupe follows the playhead while it plays (its own toggle sets it)
      {"loupe.specRange", Json::makeNumber(100)},     // Loupe's spectrogram shows this many dB below 0 dBFS (60, 80, 100, 120)
      {"loupe.specResolution", Json::makeNumber(1)},  // Loupe's spectrogram: 0 sharper in time, 1 balanced, 2 sharper in frequency
      {"loupe.uiScale", Json::makeNumber(1.0)},       // K-421: Loupe editor scale (0.75 .. 2.0, remembered across sessions)
      {"loupe.windowW", Json::makeNumber(0)},         // K-421: Loupe floating window width in logical px (0 = default for scale)
      {"loupe.windowH", Json::makeNumber(0)},         // K-421: Loupe floating window height in logical px (0 = default for scale)
      {"ui.animations", b(true)},            // J-91: decorative interface animations (metronome tick, light fades, glides)
      {"ui.showHints", b(true)},
      // K-256: Smooth's control bar switches (ui.cbar.*) moved into its bar model (layout.logic.toolbar); a
      // value a person had set is read once (layout.logic.toolbarMigrated); the keys stay registered only so
      // that read sees them (nothing else reads or writes them).
      {"ui.cbar.nav", b(true)},  {"ui.cbar.toStart", b(false)}, {"ui.cbar.cycle", b(true)}, {"ui.cbar.countIn", b(true)},
      {"ui.cbar.click", b(true)}, {"ui.cbar.typing", b(true)},  {"ui.cbar.master", b(true)},
      {"ui.lcdMode", Json::makeNumber(0)},     // K-112b: the Tracks layout display (0 beats and project, 1 custom)
      {"ui.timeFormat", Json::makeNumber(0)},  // J-27, K-168: the song position shows ops::TimeFormat (0 bars, 1 minutes, 2 timecode)
      {"ui.timeSteps", b(false)},              // J-27, K-168: bars : steps : ticks instead of beats
      {"ui.smpteRate", Json::makeNumber(1)},   // J-27, K-168: the timecode's frame rate, an index of ops::smpteRates (24 fps)
      {"ui.showPlayedChords", b(false)},       // J-27, K-168: the hint bar names the chord held on MIDI input
      {"view.chordLane", b(false)},            // K-102: show the chord lane even when the song has no chords yet
      {"view.chordLaneFolded", b(false)},      // K-102: the chord lane folded to a thin strip
      {"harmony.noAudition", b(false)},        // K-102: clicking a chord does not play it
      {"piano.chordTones", b(false)},          // K-102: piano roll shades the chord's tones
      {"piano.snapChordTones", b(false)},      // K-102: piano roll snaps note pitch to chord tones
      {"ui.lfoHideOnKnobs", b(false)},         // K-247: knobs a song LFO moves stop showing its swing and live dot (LfoUi.cpp)
      {"ui.confirmAutoRevert", b(true)},     // J-77: unconfirmed display / audio changes go back after 15 s
      {"playlist.warpSnapTransients", b(true)},  // K-85: a new warp marker lands on the nearest transient
      {"playlist.sliceSnapTransients", b(false)},  // K-418: Slice tool snaps cuts to the nearest transient on audio clips
      {"playlist.quantizeStrength", Json::makeNumber(1.0)},  // K-85: audio quantize strength (0 .. 1)
      {"ui.autoScroll", b(true)},              // the playlist follows the song position while playing
      {"ui.autoScrollPattern", b(true)},       // K-4: the piano roll and channel rack follow the pattern position
      {"rack.laneColumn", b(false)},           // K-255: the channel rack shows each row's grid and length (also shown while a row has one)
      {"rack.showGraph", b(false)},            // J-11: the channel rack's graph / keyboard editor open (kept between runs)
      {"rack.graphLane", Json::makeNumber(0)},  //   its lane (tools::StepLane)
      {"rack.graphHeight", Json::makeNumber(0)},  //   its height in px (0 = automatic, as the piano roll's lane)
      {"ui.smoothSnap", b(true)},              // J-37: snapped drags glide from cell to cell (drawing only)
      // K-405: the Device chain shows Braid (the graph board) instead of Row view, per layout.
      {"ui.braid.studio", b(false)},
      {"ui.braid.smooth", b(false)},
      {"ui.braid.clips", b(false)},
      {"ui.braid.tracker", b(false)},
      {"ui.smoothScroll", b(true)},            // J-67: wheel scrolling glides to its step (trackpads stay 1:1)
      {"ui.smoothZoom", b(true)},              // J-188: zoom steps glide (the point under the pointer stays put; trackpads stay 1:1)
      {"ui.elasticEdges", b(true)},            // J-67: scrolling past an edge stretches a little and springs back
      {"ui.darkTheme", b(true)},
      // J-55: Settings > Theme (app/ThemeSettings.h).
      {"theme.mode", Json::makeString("")},          // "dark" | "light" | "system" ("" = ui.darkTheme)
      {"theme.accent", Json::makeString("")},        // "#RRGGBB" overrides ("" = the theme's role colour)
      {"theme.hot", Json::makeString("")},
      {"theme.led", Json::makeString("")},
      {"theme.playhead", Json::makeString("")},
      {"theme.contrast", Json::makeNumber(0)},       // -1 .. 1
      {"theme.brightness", Json::makeNumber(0)},     // -1 .. 1 (-1 = pitch black)
      {"theme.whiteText", b(false)},                 // K-177: white text and glyphs on dark faces
      {"theme.hue", Json::makeNumber(0)},            // K-104: the panels' tint, -1 .. 1 (half a turn each way)
      {"theme.saturation", Json::makeNumber(0)},     // K-104: -1 grey .. 1 coloured panels
      {"theme.stepEven", Json::makeString("")},      // K-104: step sequencer off colours ("" = the theme's)
      {"theme.stepOdd", Json::makeString("")},
      {"theme.controls", Json::makeString("slate")}, // control style: slate | graphite | hairline | lumen | classic (J-129)
      {"ui.mixerWheel", Json::makeNumber(2)},  // J-83: wheel over mixer controls: 0 adjust, 1 scroll the mixer, 2 auto (scroll when narrow)
      {"ui.mixerLayout", Json::makeNumber(1)},  // mixer strip width: 0 compact, 1 normal, 2 wide
      {"ui.mixerInspectorW", Json::makeNumber(0)},  // K-338: the side-by-side mixer's inspector width (dragged), 0 automatic
      // Stage (app/StageView.cpp, docs/stage-view.md): view options per user, never in a project.
      {"ui.mixerView", Json::makeNumber(0)},       // the mixer window shows 0 the strips (Mix), 1 the Stage
      {"ui.stage.tracks", Json::makeNumber(0)},    // tracks on the stage: 0 used tracks, 1 every insert track
      {"ui.stage.snap", b(true)},                  // drags snap to the five distances and the centre
      {"ui.stage.labels", b(true)},                // track names under the tokens
      {"ui.stage.welcomed", b(false)},             // the first-run card was answered
      {"ui.stage.trackerFold", Json::makeString("aaaa")},  // the Tracker's Stage column: Arrange, Track, Place, Level each a(uto), o(pen) or f(olded)
      {"ui.stage.compactGroups", b(true)},         // groups rest as a small chip and open when focused (off: trays always open)
      {"ui.stage.roomHinted", b(false)},           // "Pick a room to hear depth" was shown once
      {"ui.stage.roomsList", Json::makeNumber(1)},  // K-224 / K-270: the rooms panel beside the stage is open
      {"ui.stage.roomsWidth", Json::makeNumber(264)},  // K-270: the rooms column's width (px); under 150 the slim rail
      {"ui.stage.pickBuses", b(true)},             // tracks from the playlist: the buses they send into come too
      {"ui.stage.pickMuted", b(false)},            // ... and muted clips count
      {"ui.mix.roomFilter", Json::makeNumber(0)},   // K-224: the Mix view shows 0 every track, 1 the Stage's shown room only
      {"ui.playlistTrackHeight", Json::makeNumber(46)},  // K-24: the playlist's vertical zoom (base track height, px; 24 .. 120)
      // K-112b: whether that height is one the person chose; until then each layout's own default
      // applies (the Tracks layout's rows are lower). Not shown in Settings.
      {"ui.playlistTrackHeightSet", b(false)},
      {"ui.playlistTrackPlus", b(true)},  // K-12: the "+" on a hovered playlist track header (View menu)
      {"ui.trackPlusPattern", b(true)},   // K-12: an instrument given to an empty track from the "+" starts a pattern
      {"ui.layoutVersion", Json::makeNumber(0)},  // J-28: default workspace version the saved layout.ini was built with
      // K-79: window layout presets (core/LayoutPreset.h): "studio" | "live" | "logic". Per user, never in a project.
      {"ui.layout", Json::makeString("studio")},
      {"ui.layoutChosen", b(false)},                 // the welcome screen has offered the choice once
      {"ui.setupDone", b(false)},                    // K-105: first-run setup wizard completed or dismissed
      {"ui.logicGlobalTracks", b(true)},             // R01-15: the Tracks layout's global tracks (the markers lane; G)
      {"ui.logicToolbar", b(false)},
      {"ui.logicAutoAsLanes", b(true)},              // K-112B cp46: automation-only tracks show as curves on their tracks' lanes
      {"ui.logicAutoFolderOpen", b(false)},          // K-112B cp46: the Automation folder row is open
      {"ui.logicHeaderHide", Json::makeNumber(0)},   // R04-09: the track header parts hidden (Configure track header)
      {"ui.logicDragMode", Json::makeNumber(1)},     // R01-26: the Tracks layout's drag mode (0 overlap, 1 no overlap)                 // K-112b: the Logic layout shows the tracks area toolbar (its TB switch)
      {"ui.logicMixerDetail", b(false)},             // K-112b: the Logic layout shows the detailed mixer instead of its strips
      {"ui.logicPluginLink", Json::makeNumber(0)},   // K-112b: plugin windows: 0 off, 1 single window, 2 follow the selected strip
      {"ui.logicControlsTypes", Json::makeString("")},  // K-112b: plugin types whose window shows the parameter list (one per line)
      {"ui.logicPluginHeaderCompact", b(false)},     // K-112b: the plugin header's second row folded away
      {"ui.layoutLinkKeys", b(true)},                // choosing a layout also switches the shortcut set ...
      {"ui.layoutLinkMenus", b(true)},               // ... and the menu bar style (never the theme or colours, K-122)
      {"ui.layoutVersion.live", Json::makeNumber(0)},  // like ui.layoutVersion, per preset layout file
      {"ui.layoutVersion.logic", Json::makeNumber(0)},
      {"ui.layoutVersion.tracker", Json::makeNumber(0)},
      {"ui.layoutVersion.live.shell", Json::makeNumber(0)},   // K-112: the region shell's own layout file
      {"ui.layoutVersion.logic.shell", Json::makeNumber(0)},
      // K-112b: the Tracks layout's library and right pane start closed; set once a person who had
      // them open by the old default has had that kept as their own choice.
      {"layout.logic.panesKept", b(false)},
      {"layout.logic.lowerKept", b(false)},
      // 0.7.8 Seltmann's Ribbon editor: its height (auto: by the room where it sits; compact, standard,
      // full) and whether a layout card plays while the pointer rests on it (else while it is held).
      {"seltmann.height", Json::makeString("auto")},
      {"seltmann.hoverPreview", b(false)},
      {"ui.logicQuickHelp", b(false)},  // R01-08: the Tracks layout's floating Quick help  // K-112B cp40: the editors pane kept open for someone who used the layout
      {"ui.layoutDev", b(false)},  // K-112: developer commands of development builds (K-329: the layouts ship to everyone)
      {"ui.systemMenuBar", b(true)},
      // K-112: installed plugins' windows in the Live layout (HostedUi.h PluginWindowPolicy).
      {"live.pluginWindowsOnLoad", b(true)},        // a plugin put on a track opens its window
      {"live.pluginWindowsSeveral", b(true)},       // several plugin windows at once
      {"live.pluginWindowsSelectedOnly", b(true)},  // only the selected track's plugin windows show  // K-112: layouts with a menu row put their menus in the system menu bar (macOS, Linux global menu)
      // K-112: what each layout's dock file cannot hold (core/LayoutShell.h: hidden regions, group members
      // shown, member sizes), a small JSON object per layout. Per person, never in a project.
      {"layout.studio.state", Json::makeString("")},
      {"layout.live.state", Json::makeString("")},
      {"layout.logic.state", Json::makeString("")},
      {"layout.tracker.state", Json::makeString("")},
      // K-297 (round 7): the windows open in each layout at quit, for the next start (LayoutShellUi.h)
      {"layout.studio.panes", Json::makeString("")},
      {"layout.live.panes", Json::makeString("")},
      {"layout.logic.panes", Json::makeString("")},
      {"layout.tracker.panes", Json::makeString("")},
      // K-237: each layout's named workspaces (core/Workspaces.h); "" = one workspace, today's arrangement.
      {"layout.studio.workspaces", Json::makeString("")},
      {"layout.live.workspaces", Json::makeString("")},
      {"layout.logic.workspaces", Json::makeString("")},
      {"layout.tracker.workspaces", Json::makeString("")},
      // K-256: each layout's control bar (core/Toolbar.h: its parts, their order and the pinned commands);
      // "" = the bar as designed with no pins. Per person, never in a project.
      {"layout.studio.toolbar", Json::makeString("")},
      {"layout.live.toolbar", Json::makeString("")},
      {"layout.logic.toolbar", Json::makeString("")},
      {"layout.tracker.toolbar", Json::makeString("")},
      {"layout.logic.toolbarMigrated", b(false)},
      // K-256: when the workspace strip shows: 0 always, 1 once a layout has two workspaces, 2 never.
      {"ui.workspaceStrip", Json::makeNumber(1)},
      // K-340: Studio's zone keys (hold Tab and press a digit), off by default, and what each zone opens
      // (core/ZoneKeys.h text; "" = 1 playlist, 2 piano roll, 3 mixer and channel rack).
      {"studio.zoneKeys", b(false)},
      {"studio.zones", Json::makeString("")},
      {"ui.layout.live.view", Json::makeString("playlist")},  // main view in front: "playlist" | "pads"
      {"ui.layout.logic.view", Json::makeString("playlist")},  // c080-pads-dock: Smooth's main area: "playlist" | "pads"
      // N45-10: the sets last saved in the Clips layout with the Arrangement in front (one path a line,
      // newest first, at most 40); any other set opens in Clips on the clip grid. Per person, never in a project.
      {"clips.arrangementSets", Json::makeString("")},
      {"clips.returnTracks", b(true)},  // C47: View > Return tracks: the returns shown beside Main (Clips)
      {"clips.tileSize", Json::makeNumber(1)},  // c080-clips-c: View > Clip tiles: 0 compact, 1 normal, 2 large (per person)
      // Checkpoint 55 (gap 5): Clips' Arrangement row heights the person dragged, per set and track
      // ("<set>\t<track key>\t<scale per mille>" a line, at most 400 lines). Per person, never in a project.
      {"clips.rowHeights", Json::makeString("")},
      {"clips.punch", b(false)},
      {"pads.clipsRail", b(false)},  // K-100: Clips' Perform rail beside the clip grid (per person, never in a project)
      {"clips.followActions", b(true)},  // grid2-1118: the global follow action switch (per person, never in a project)   // checkpoint 56 (N55-04): Clips' Punch switch (off by default, as the reference's punch-in and -out)
      // Checkpoint 56 (N55-06, N55-07): per Set, outside the song: the files a Set's row heights were last
      // saved as ("<path>\t<fingerprint>" lines), and the Sets whose short looping samples were answered.
      {"clips.rowHeightFiles", Json::makeString("")},
      {"clips.oneShotAnswers", Json::makeString("")},
      {"clips.midiMonitor", Json::makeString("")},  // checkpoint 56 (N55-10): MIDI tracks' Monitor In / Off ("<set>\t<instrument>\t<mode>" lines)
      {"clips.showIO", b(false)},  // checkpoint 55 (gap 2): View > In/Out, the I/O section on strips and headers (Clips)
      {"ui.menuStyle", Json::makeString("studio")},
      // The Web Browser panel (macOS CEF build, webbrowser/): the last page open, the bookmarks and
      // sample folders (JSON), the zoom level and the sizes of its parts. Per person, never in a project.
      {"webBrowser.url", Json::makeString("")},
      {"webBrowser.bookmarks", Json::makeString("")},
      {"webBrowser.folders", Json::makeString("")},
      {"webBrowser.activeFolder", Json::makeString("")},
      {"webBrowser.zoom", Json::makeNumber(0)},
      {"webBrowser.bottomHeight", Json::makeNumber(200)},
      {"webBrowser.recordAuto", b(false)},
      {"keys.profile", Json::makeString("studio")},
      {"keys.bindings.live", Json::makeString("")},  // shortcut overrides of the other shortcut sets
      {"keys.bindings.logic", Json::makeString("")},
      {"ui.paletteRecent", Json::makeString("")},  // K-93: the command palette's recent rows (one id per line, newest first)
      // J-24: general, file, project defaults, backup / autosave, hints, debug, scripting.
      {"general.startup", Json::makeString("template")},   // "template" | "empty" | "last"
      {"general.demoShown", b(false)},                       // J-135: the first launch has opened the demo song
      {"general.launcher", b(true)},                         // J-141: plain launches open the welcome launcher
      {"general.defaultTemplate", Json::makeString("")},   // "<Category>/<Name>" ("" = built-in starter kit)
      {"general.language", Json::makeString("en")},        // i18n code ("en", "pseudo", catalogue stem)
      {"keys.bindings", Json::makeString("")},             // J-55: shortcut overrides, JSON (keys::Keymap::serialize)
      {"keys.typingLayout", Json::makeString("standard")},  // (0.7.7 and before: read once into keys.myKeys)
      // GitHub #79: "My keys say", what is printed on the keys (keycaps::capsFromId): "computer" (the
      // computer's own layout: every name as before), "qwerty", "qwertz", "azerty", "dvorak", "colemak".
      // Shortcuts and the typing keyboard's note keys are named after it.
      {"keys.myKeys", Json::makeString("computer")},
      {"keys.typingRows", Json::makeString("auto")},  // R06-15: "auto" (home row in the Tracks layout), "two", "home"  // K-113: what the typing keys are called (typingLayoutFromId)
      {"keys.typingAtStart", Json::makeString("last")},  // the typing keyboard when Gridline starts: "last" (as it was left) | "on" | "off"
      {"keys.typingOn", b(false)},                     // the typing keyboard was on when Gridline last closed
      {"file.scriptEditor", Json::makeString("")},         // command that opens a script ("" = system default)
      {"export.flGridlinePlugins", Json::makeString("suite+fallback")},  // K-110: Gridline-only plugins in FL Studio exports (flp::GridlinePlugins key)
      {"project.defaultNum", Json::makeNumber(4)},
      {"project.defaultDen", Json::makeNumber(4)},
      {"project.defaultAuthor", Json::makeString("")},
      {"project.defaultPatternBars", Json::makeNumber(1)},
      // GitHub #74: the colour new channels and patterns take ("varied": the palette in turn; "one": the colour below;
      // patterns also "channel": the selected channel's colour).
      {"colors.newChannels", Json::makeString("varied")},
      {"colors.newChannelColor", Json::makeNumber(0x5A8FD8)},
      {"colors.newPatterns", Json::makeString("varied")},
      {"colors.newPatternColor", Json::makeNumber(0x6E9F4B)},
      {"backup.autosave", b(false)},                       // also save the project file itself (saved projects only)
      {"backup.autosaveMinutes", Json::makeNumber(5)},
      {"ui.hintDelay", Json::makeNumber(0.5)},             // tooltip delay, seconds
      {"debug.logLevel", Json::makeNumber(2)},             // logging::Level: 0 errors … 3 verbose
      {"debug.logToFile", b(false)},                       // <config>/gridline.log
      {"scripts.enabled", b(true)},
      {"scripts.allowTransport", b(false)},  // J-57: project scripts may start / stop / move the transport
      {"scripts.maxSeconds", Json::makeNumber(2)},         // per script run / controller hook
      {"scripts.maxMillionInstructions", Json::makeNumber(20)},
      // SC-07: MCP server for AI assistants (Settings > Integrations); off until the user opts in.
      {"mcp.enabled", b(false)},                 // listen on 127.0.0.1 for assistants
      {"mcp.allowEdits", b(false)},              // assistants may change the project and write files
      {"mcp.propose", b(false)},                 // K-92: with allowEdits, changes wait for the user to accept them
      {"mcp.port", Json::makeNumber(47390)},     // loopback port (0 = any free port)
      {"mcp.token", Json::makeString("")},       // bearer token ("" = generated on first start)
      {"mcp.listen", Json::makeString("loopback")},  // K-264: loopback / vms / address / all (core/McpListen.h)
      {"mcp.listenAddress", Json::makeString("")},   // K-264: the address for "address"
      {"mcp.listenConfirmed", b(false)},             // K-264: the user confirmed listening beyond this computer once
      {"mcp.exportFolder", Json::makeString("")},  // extra folder assistants may write renders / exports to
      // OSC (Settings > MIDI, docs/osc.md): off until switched on, this computer only by default.
      {"osc.enabled", b(false)},                       // receive OSC
      {"osc.port", Json::makeNumber(9000)},            // UDP (and TCP) port, 0 = any free port
      {"osc.network", b(false)},                       // listen on the network, not only 127.0.0.1
      {"osc.allowedHosts", Json::makeString("")},      // network on: addresses or a.b.c.d/nn ranges ("" = any)
      {"osc.tcp", b(false)},                           // also accept OSC over TCP
      {"osc.feedback", b(false)},                      // send state and values back to a surface
      {"osc.feedbackHost", Json::makeString("127.0.0.1")},
      {"osc.feedbackPort", Json::makeNumber(9001)},    // 0 = reply to the address the last message came from
      // J-48: interface sounds (engine/UiSounds.h); per-event switches "sounds.<event>".
      {"sounds.enabled", b(true)},
      {"sounds.volume", Json::makeNumber(0.7)},
      {"sounds.startup", b(true)},
      {"sounds.open", b(true)},
      {"sounds.save", b(true)},
      {"sounds.export", b(true)},
      {"sounds.import", b(true)},
      {"sounds.task_done", b(true)},
      {"sounds.warning", b(false)},
      {"sounds.error", b(true)},
      {"sounds.record_start", b(false)},
      {"sounds.record_stop", b(false)},
      // J-133: sound theme, a folder under assets/sounds ("graphite" | "prism" | "tine" | "signal" | "classic").
      {"sound.theme", Json::makeString("graphite")},
      // J-89: update check (core/Update.h, docs/updates.md).
      {"update.auto", b(true)},                     // check GitHub for a newer release at startup (once a day)
      {"update.autoInstall", b(true)},              // install it by itself at start-up, where this copy can update itself
      {"update.lastResult", Json::makeString("")},  // what the last start-up check found (English, Settings shows it)
      {"update.beta", b(false)},                    // include prereleases
      {"update.lastCheck", Json::makeNumber(0)},    // seconds since 1970 of the last check (0 = never)
      {"update.skipVersion", Json::makeString("")}, // "Skip this version"
      {"update.remindAfter", Json::makeNumber(0)},  // "Remind me later": not offered again before this time
      {"receipt.lookupOnline", b(true)},            // Track Receipt: read each Tracklib sample's song page for its licence (core/TracklibLookup.h)
      {"suite.install", Json::makeString("ask")},   // J-131: Gridline Suite into the plug-in folders: ask, yes, no
      // J-111: collaboration (src/collab, docs/collaboration.md). The profile itself lives in <config>/gridline/collab.
      {"collab.stunHost", Json::makeString("stun.l.google.com")},  // address discovery ("" = same network only)
      {"collab.stunPort", Json::makeNumber(19302)},
      // K-312: backup address servers, in order (collab::kDefaultStunBackups; "" = none)
      {"collab.stunBackups", Json::makeString("stun.cloudflare.com:3478, stun1.l.google.com:19302")},
      {"collab.udpPort", Json::makeNumber(0)},      // K-312: "Use this UDP port" (0 = any)
      {"collab.portForwarded", b(false)},           // K-312: the router forwards that port here
      {"collab.turnHost", Json::makeString("")},    // optional relay server (password: secret store)
      {"collab.turnPort", Json::makeNumber(3478)},
      {"collab.turnUser", Json::makeString("")},
      {"collab.portMapping", b(true)},              // ask the router for a temporary port (UPnP-IGD / NAT-PMP / PCP)
      {"collab.showOnline", b(true)},               // J-146: answer collaborators' presence checks (and check theirs)
      {"collab.favourites", Json::makeString("")},  // favourite collaborative projects (their ids, one per line)
      {"collab.showCursors", b(true)},              // draw collaborators' cursors
      {"collab.inviteMinutes", Json::makeNumber(60)},  // invite lifetime
      {"collab.latestVersion", Json::makeString("")},  // newest eligible release seen by the collaboration version check
      {"collab.latestCheckedAt", Json::makeNumber(0)},  // when (seconds since 1970)
  };
  // J-99: smooth freehand drawing (core/DrawSmooth.h): one amount, a switch per surface.
  defaults_["draw.smoothAmount"] = Json::makeNumber(drawsmooth::kDefaultAmount);
  for (const char* s : drawsmooth::kSurfaces) defaults_[std::string("draw.smooth.") + s] = b(true);
  values_ = defaults_;
}

std::string Settings::defaultPath() {
  // GRIDLINE_CONFIG_HOME (J-68): an isolated config root for automated runs
  // (screenshots, scripted runs) that does not touch other tools' XDG configuration;
  // else $XDG_CONFIG_HOME, %APPDATA% (Windows) or ~/.config (see core/Platform.h).
  return (fs::path(platform::configRoot()) / "gridline" / "settings.json").string();
}

namespace {
// K-122: a window layout no longer brings its own colours. Older files kept the layout's
// palette (theme.palette), the link tick (ui.layoutLinkPalette) and the control style kept
// per palette (theme.controlsFor.*). They are dropped; a file left on the live or logic
// palette gets back the control style the user had before the layout replaced it.
void retireLayoutPalette(std::map<std::string, Json>& values) {
  auto str = [&](const char* key) -> std::string {
    auto it = values.find(key);
    return it != values.end() && it->second.is(Json::Type::String) ? it->second.str : std::string();
  };
  std::string pal = str("theme.palette");
  for (auto& c : pal) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  const char* kept = pal == "live" || pal == "performance" ? "live" : pal == "logic" || pal == "tracks" ? "logic" : nullptr;
  if (kept) {
    // The style the layout put in place: its own kept one, else the one it shipped with.
    std::string applied = str((std::string("theme.controlsFor.") + kept).c_str());
    if (applied.empty()) applied = std::string(kept) == "live" ? "hairline" : "graphite";
    const std::string own = str("theme.controlsFor.studio");
    auto cur = values.find("theme.controls");
    // Only when the layout's style is still in use: a style the user picked since stays.
    if (!own.empty() && cur != values.end() && cur->second.is(Json::Type::String) && cur->second.str == applied)
      cur->second = Json::makeString(own);
  }
  for (const char* key : {"theme.palette", "ui.layoutLinkPalette", "theme.controlsFor.studio", "theme.controlsFor.live",
                          "theme.controlsFor.logic"})
    values.erase(key);
}
}  // namespace

bool Settings::load(const std::string& path, std::string* err) {
  std::ifstream is(path, std::ios::binary);
  if (!is) return true;  // first run
  std::stringstream ss;
  ss << is.rdbuf();
  Json j;
  if (!jsonParse(ss.str(), j) || !j.is(Json::Type::Object)) {
    if (err) *err = "settings file is not valid JSON: " + path;
    return false;
  }
  if (j.num("version", 1) > kVersion) {
    if (err) *err = "settings were written by a newer Gridline";
    return false;
  }
  if (const Json* v = j.find("values"); v && v->is(Json::Type::Object))
    for (const auto& [k, val] : v->object) {
      auto d = defaults_.find(k);
      if (d == defaults_.end() || d->second.type == val.type) values_[k] = val;
    }
  // Retired: the channel strip of plugin windows is no longer remembered (it opens
  // hidden, app/ChannelStrip.h); older files that still have it load as before.
  values_.erase("ui.channelStrip");
  // GitHub #79: the typing keyboard's own layout choice became "My keys say". A layout chosen there
  // carries over. "standard" was also the starting value, so it does not say the keys are QWERTY:
  // it becomes "computer", which keeps every shortcut's name as it was (and the note keys' names on
  // a QWERTY computer).
  const Json* saved = j.find("values");
  if (saved && saved->is(Json::Type::Object) && !saved->find("keys.myKeys"))
    if (const Json* t = saved->find("keys.typingLayout"); t && t->is(Json::Type::String)) {
      const std::string& was = t->str;
      if (was == "qwertz" || was == "azerty" || was == "dvorak" || was == "colemak" || was == "computer")
        values_["keys.myKeys"] = Json::makeString(was);
    }
  retireLayoutPalette(values_);
  return true;
}

bool Settings::save(const std::string& path, std::string* err) const {
  std::error_code ec;
  fs::path p(path);
  if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
  Json j = Json::makeObject();
  j.object["format"] = Json::makeString("gridline-settings");
  j.object["version"] = Json::makeNumber(kVersion);
  Json v = Json::makeObject();
  v.object = values_;
  j.object["values"] = std::move(v);
  return writeFileAtomic(path, jsonStringify(j) + "\n", err);
}

const Json* Settings::lookup(const std::string& key, Json::Type t) const {
  auto it = values_.find(key);
  if (it != values_.end() && it->second.type == t) return &it->second;
  auto d = defaults_.find(key);
  return d != defaults_.end() && d->second.type == t ? &d->second : nullptr;
}

std::vector<std::string> Settings::keys() const {
  std::vector<std::string> v;
  v.reserve(defaults_.size());
  for (const auto& [k, d] : defaults_) v.push_back(k);
  return v;
}

const Json* Settings::defaultValue(const std::string& key) const {
  auto d = defaults_.find(key);
  return d == defaults_.end() ? nullptr : &d->second;
}

const Json* Settings::value(const std::string& key) const {
  const Json* d = defaultValue(key);
  return d ? lookup(key, d->type) : nullptr;
}

bool Settings::getBool(const std::string& key) const {
  const Json* j = lookup(key, Json::Type::Bool);
  return j && j->boolean;
}
double Settings::getNumber(const std::string& key) const {
  const Json* j = lookup(key, Json::Type::Number);
  return j ? j->number : 0.0;
}
std::string Settings::getString(const std::string& key) const {
  const Json* j = lookup(key, Json::Type::String);
  return j ? j->str : std::string();
}

bool Settings::set(const std::string& key, bool v) {
  auto d = defaults_.find(key);
  if (d == defaults_.end() || d->second.type != Json::Type::Bool) return false;
  values_[key] = b(v);
  return true;
}
bool Settings::set(const std::string& key, double v) {
  auto d = defaults_.find(key);
  if (d == defaults_.end() || d->second.type != Json::Type::Number) return false;
  values_[key] = Json::makeNumber(v);
  return true;
}
bool Settings::setDefault(const std::string& key, double v) {
  auto d = defaults_.find(key);
  if (d == defaults_.end() || d->second.type != Json::Type::Number) return false;
  auto cur = values_.find(key);
  if (cur == values_.end() || (cur->second.type == Json::Type::Number && cur->second.number == d->second.number)) values_[key] = Json::makeNumber(v);
  d->second = Json::makeNumber(v);
  return true;
}

bool Settings::set(const std::string& key, const std::string& v) {
  auto d = defaults_.find(key);
  if (d == defaults_.end() || d->second.type != Json::Type::String) return false;
  values_[key] = Json::makeString(v);
  return true;
}

}  // namespace gl
