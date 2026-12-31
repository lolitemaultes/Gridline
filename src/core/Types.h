// Gridline — clean-room DAW core. Types & timeline constants.
// Reimplements the *workflow model* of a pattern-based DAW (patterns, channel
// rack, playlist clips, per-project PPQ) from scratch. No Image-Line code or assets.
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include "TimeWarp.h"

namespace gl {

using Tick = int64_t;

// Every model object (channel, pattern, clip, …) has an ID that is unique within
// its project and never reused, so commands and links survive reordering/deletion.
using ObjectId = uint32_t;
inline constexpr ObjectId kNoId = 0;
inline constexpr ObjectId kSongId = 1;      // the song itself (owner of song params)
inline constexpr ObjectId kFirstObjectId = 2;

// Time resolution is chosen per project (CORE-01). The selectable set matches
// what users of pattern DAWs expect; 96 is the default.
inline constexpr int kDefaultPpq = 96;
inline constexpr std::array<int, 11> kPpqChoices = {24, 48, 72, 96, 120, 144, 168, 192, 384, 768, 960};
inline bool isValidPpq(int ppq) {
  for (int p : kPpqChoices)
    if (p == ppq) return true;
  return false;
}

// Rescales a tick value between resolutions, rounding to the nearest tick.
inline Tick rescaleTick(Tick t, int fromPpq, int toPpq) {
  if (fromPpq == toPpq) return t;
  long double v = static_cast<long double>(t) * toPpq / fromPpq;
  return static_cast<Tick>(std::llround(v));
}

// Per-note property ranges (the piano roll's property lane edits these).
inline constexpr int kNotePanMax = 64;        // pan -64 (left) .. 64 (right), 0 = centre
inline constexpr int kNoteFineMax = 1200;     // fine pitch, cents -1200 .. 1200
inline constexpr int kNoteModMax = 255;       // mod X / mod Y 0..255, 128 = neutral
inline constexpr int kNoteModCentre = 128;
inline constexpr int kNoteReleaseDefault = 64;  // release velocity 0..127
inline constexpr int kNoteColors = 16;

// K-25: one point of a note's pitch bend line. `tick` counts from the note's start (fractions
// allowed), `semis` is the offset from the note's pitch, `curve` shapes the segment that ends at
// this point (BendCurve in core/NoteBend.h). Before the first point the line starts at 0.
// K-28: `tension` (-1..1, 0 = the shape as named) bends or softens that segment's curve.
struct BendPoint {
  float tick = 0;
  float semis = 0;
  uint8_t curve = 0;
  float tension = 0;
  BendPoint() = default;
  BendPoint(float t, float v, uint8_t c = 0, float k = 0) : tick(t), semis(v), curve(c), tension(k) {}
  bool operator==(const BendPoint& o) const { return tick == o.tick && semis == o.semis && curve == o.curve && tension == o.tension; }
};

// K-144: per-note expression (MPE). Pitch is semitones from the note's own pitch, Pressure 0..1,
// Timbre 0..1 (centre 0.5: a controller's slide, CC74).
enum class ExprDim : uint8_t { Pitch = 0, Pressure = 1, Timbre = 2 };
// What a channel does with pressure or timbre: the instrument's own choice, nothing, the level
// (up to +6 dB at full amount) or the brightness (a high shelf, up to +-9 dB at full amount).
enum class ExprUse : uint8_t { Instrument = 0, Off = 1, Level = 2, Brightness = 3 };
// A channel's expression setting (Channel::expr).
struct ExprSettings {
  bool pitch = true;  // per-note pitch (MPE bend) moves each note
  ExprUse pressure = ExprUse::Instrument, timbre = ExprUse::Instrument;
  float amount = 1.0f;  // 0..1
  bool neutral() const { return pitch && pressure == ExprUse::Instrument && timbre == ExprUse::Instrument && amount == 1.0f; }
  bool operator==(const ExprSettings& o) const { return pitch == o.pitch && pressure == o.pressure && timbre == o.timbre && amount == o.amount; }
};

// K-262: a note's vibrato (its math in core/NoteVibrato.h). depth 0 = none. Times are fractions of
// the note, so moves, copies and resizes carry it.
struct NoteVibrato {
  float depth = 0;           // cents, the peak swing (0..1200)
  float rate = 5.5f;         // Hz; with `sync`: one cycle's length in beats (0.25 = a sixteenth)
  bool sync = false;
  float delay = 0;           // fraction of the note before it starts (0..1)
  float fadeIn = 0.25f;      // fraction of the note over which the depth grows from 0 (after the delay)
  float fadeOut = 0;         // fraction at the end over which it falls to 0
  float fadeInCurve = 0;     // tension -1..1 (0 straight)
  float fadeOutCurve = 0;
  uint8_t shape = 0;         // vib::Shape in core/NoteVibrato.h
  float phase = 0;           // start phase 0..1
  float rateEnd = 0;         // 0 = steady; else the rate (same unit) it sweeps to by the note's end
  float centre = 0.5f;       // 0.5 around the pitch, 0 only above, 1 only below
  bool active() const { return depth > 0; }
  bool operator==(const NoteVibrato& o) const {
    return depth == o.depth && rate == o.rate && sync == o.sync && delay == o.delay && fadeIn == o.fadeIn && fadeOut == o.fadeOut &&
           fadeInCurve == o.fadeInCurve && fadeOutCurve == o.fadeOutCurve && shape == o.shape && phase == o.phase && rateEnd == o.rateEnd &&
           centre == o.centre;
  }
  bool operator!=(const NoteVibrato& o) const { return !(*this == o); }
};

// One piano-roll note.
// K-603: how a word is sung in this song, as the user corrected it. `split`: its syllables ("riv-er"), empty = worked out. `sounds`:
// how it is said ("R IH1 V ER0"), empty = worked out.
struct OwnWord {
  std::string word;  // in small letters, without signs around it
  std::string split, sounds;
  bool operator==(const OwnWord& o) const { return word == o.word && split == o.split && sounds == o.sounds; }
};
// K-603: what a note sings (core/SingWords.h). "-" holds the vowel of the note before.
struct NoteWord {
  std::string text;     // its word, or its part of one ("ri" of "river"); empty = none
  std::string sounds;   // how it is sung ("R IH1"), empty = as the word is said
  bool goesOn = false;  // the word goes on in the next note that has one
  bool empty() const { return text.empty() && sounds.empty(); }
  bool operator==(const NoteWord& o) const { return text == o.text && sounds == o.sounds && goesOn == o.goesOn; }
};

struct Note {
  Tick start = 0;               // ticks from pattern/clip start
  Tick length = kDefaultPpq;    // ticks
  int pitch = 60;               // MIDI note number (60 = middle C)
  int velocity = 100;           // 0..127
  // Per-note properties. Defaults are neutral, so notes without them play as
  // before and old projects load unchanged.
  int pan = 0;                          // -64..64
  int fine = 0;                         // cents -1200..1200 (added to the pitch)
  int release = kNoteReleaseDefault;    // release velocity 0..127
  int modX = kNoteModCentre;            // instrument-defined modulation 0..255 (sampler: cutoff)
  int modY = kNoteModCentre;            // instrument-defined modulation 0..255 (sampler: resonance)
  int color = 0;                        // colour group 0..15
  bool slide = false;  // glides the channel's sounding notes to this pitch over its length (no new note)
  bool porta = false;  // starts at the previous note's pitch and glides to its own (channel porta time)
  bool muted = false;  // J-11: kept in the pattern but not played (mute tool)
  int group = 0;       // J-31: note group (0 = none); grouped notes are selected together
  // K-348: a program change (0..127) the instrument gets just before this note starts (the
  // Tracker's I effect); -1 = none. The instrument keeps the program for the notes after it.
  int program = -1;
  // Articulation::id of the channel's articulation map (0: the map's first).
  int articulation = 0;
  // J-159: sub-tick timing (recorded performances keep their exact sample): the note starts
  // at start + frac (0 <= frac < 1) and ends at start + length + endFrac (-1 < endFrac < 1).
  // Edits that move or copy notes keep them; 0 for every ordinary note.
  float frac = 0, endFrac = 0;
  // K-25: the note's pitch bend line (core/NoteBend.h), empty = none. Point times count from the
  // note's start, so moves, transposes and copies carry it and a resize keeps its timing.
  std::vector<BendPoint> bend;
  // K-144: the note's expression lanes (MPE pressure and timbre), the same point shape as `bend`
  // with `semis` holding the value: pressure 0..1, timbre -0.5..0.5 from its centre (so 0 is
  // neutral in both, as before a line's first point). Empty = none. Moves, copies and resizes
  // carry them as they carry `bend`.
  std::vector<BendPoint> pressure, timbre;
  // K-262: the note's vibrato (depth 0 = none), added to the bend line wherever it plays.
  NoteVibrato vib;
  // K-22: a channel rack step shown in (or moved into) the piano roll, FL's step note (stored with
  // length 0 in .flp files). While it lasts one step of its pattern it plays exactly as the step
  // did: its step's swing, its offset inside the step, one step long (or truncated by the channel's
  // swing truncation), whatever Song::swingNotes says. Given another length it is an ordinary note.
  bool step = false;
  // K-76: a note imported from a tracker module carries its voice's tracker cells (the channel
  // state it starts with and the volume column / effect of every row it sounds through:
  // core/TrackerStream.h). The Tracker Sampler plays them exactly; every other instrument and
  // edit treats the note as an ordinary one (moves, copies and transposes carry the data). Empty
  // for every other note.
  std::vector<uint8_t> tracker;
  // K-657: the name a person chose for it in the Score ("Db", not "C#"), 0 = none (core/NoteSpelling.h). For reading only; it
  // counts while the note has that pitch class.
  uint8_t writtenAs = 0;
  NoteWord word;  // K-603: what it sings; every instrument that does not sing leaves it alone

  // {start, length, pitch, velocity} keeps working everywhere (without
  // missing-initializer warnings for the property fields).
  Note() = default;
  Note(Tick start_, Tick length_, int pitch_, int velocity_)
      : start(start_), length(length_), pitch(pitch_), velocity(velocity_) {}

  // (writtenAs is none: it does not play)
  bool hasProps() const {
    return pan != 0 || fine != 0 || release != kNoteReleaseDefault || modX != kNoteModCentre || modY != kNoteModCentre ||
           color != 0 || slide || porta || muted || group != 0 || program >= 0 || articulation != 0 || !bend.empty() || step || !tracker.empty() ||
           !pressure.empty() || !timbre.empty() || vib.active() || !word.empty();
  }
  bool operator==(const Note& o) const {
    return start == o.start && length == o.length && pitch == o.pitch && velocity == o.velocity && pan == o.pan &&
           fine == o.fine && release == o.release && modX == o.modX && modY == o.modY && color == o.color &&
           slide == o.slide && porta == o.porta && muted == o.muted && group == o.group && program == o.program && articulation == o.articulation && frac == o.frac && endFrac == o.endFrac &&
           bend == o.bend && step == o.step && tracker == o.tracker && pressure == o.pressure && timbre == o.timbre && vib == o.vib && writtenAs == o.writtenAs && word == o.word;
  }
};

// What a playlist clip plays (arrangement).
enum class ClipKind : uint8_t {
  Pattern = 0,     // a pattern (Clip::pattern)
  Audio = 1,       // a sample, played through a channel's strip and mixer insert (Clip::source = Channel::id)
  Automation = 2,  // an automation curve (Clip::source = AutomationClip::id)
};

// grid2-1118: what a clip (or a scene) of the Clips grid does once its follow action time has passed.
// Previous / Next (both wrap), First, Last, Any and Other count in the clip's group: the run of filled
// slots around it in its track's column (a scene: every scene up to the last stored one). Jump goes to
// the slot (scene) `jumpA` / `jumpB`. The values are saved by number: new ones go at the end.
enum class FollowAction : uint8_t { None = 0, Stop, PlayAgain, Previous, Next, First, Last, Any, Other, Jump, Count };

// grid2-1118: a clip's or a scene's follow actions. Off by default. Once `time` has passed since the
// launch (0: one bar of the meter at the start; a clip `linked`: `loops` times its length), action A or
// B runs, picked by their chances (weights 0..100; both 0: nothing happens).
struct FollowSpec {
  bool on = false;
  FollowAction a = FollowAction::Next;
  FollowAction b = FollowAction::None;
  uint8_t chanceA = 100;
  uint8_t chanceB = 0;
  int jumpA = 0;  // Jump: the slot (scene index from 0)
  int jumpB = 0;
  Tick time = 0;        // ticks after the launch (0 = one bar)
  bool linked = false;  // clips: at the clip's end, after `loops` passes
  int loops = 1;
  bool isDefault() const { return *this == FollowSpec{}; }
  bool operator==(const FollowSpec& o) const {
    return on == o.on && a == o.a && b == o.b && chanceA == o.chanceA && chanceB == o.chanceB && jumpA == o.jumpA && jumpB == o.jumpB &&
           time == o.time && linked == o.linked && loops == o.loops;
  }
};

// grid2-1118: a Clips grid clip's own launch settings, over its track's (PlaylistTrack launch / pad):
// mode -1 is the track's launch mode (else a PadMode), quant -1 "Global" (the track's launch grid,
// which the control bar's global quantisation sets on every track; else a LaunchGrid), legato takes over
// the play position of the clip playing on the track. Written only when not the defaults.
struct ClipLaunch {
  int8_t mode = -1;
  int8_t quant = -1;
  bool legato = false;
  FollowSpec follow;
  bool isDefault() const { return *this == ClipLaunch{}; }
  bool operator==(const ClipLaunch& o) const { return mode == o.mode && quant == o.quant && legato == o.legato && follow == o.follow; }
};

// K-100: one record pass stacked on a clip of the clip grid (a loop layer). The clip's own content is
// the base (pass 0); every layer plays with it, in step, from the clip's start. MIDI: `source` is a
// pattern holding this pass's notes only; audio: a sample channel holding this pass's recording (as a
// take is stored). Song data, written only when a clip has layers.
inline constexpr int kMaxClipLayers = 16;
struct ClipLayer {
  ObjectId source = kNoId;  // MIDI: Pattern::id; audio: Channel::id
  int pass = 1;             // 1, 2, ... (the base is 0)
  float gain = 1.0f;        // 0..2
  bool muted = false;
  bool solo = false;
  // Audio: where the pass lies in the source (seconds), how long it is, and the tempo it was recorded
  // at (the layer keeps its length in beats at any tempo: the loop's tempo is locked at its first pass).
  double offset = 0, seconds = 0, bpm = 0;
  bool operator==(const ClipLayer& o) const {
    return source == o.source && pass == o.pass && gain == o.gain && muted == o.muted && solo == o.solo && offset == o.offset &&
           seconds == o.seconds && bpm == o.bpm;
  }
};

// One arrangement clip: a pattern, audio or automation clip placed on a playlist track.
struct Clip {
  ObjectId id = kNoId;
  ObjectId pattern = kNoId;  // Pattern::id
  int track = 0;             // playlist track lane
  Tick start = 0;            // ticks from song start
  Tick length = 0;           // ticks (0 = pattern natural length)
  // --- arrangement: clip kinds, offsets, mute, audio clip settings ---
  ClipKind kind = ClipKind::Pattern;
  ObjectId source = kNoId;   // Audio: Channel::id (sample + strip + insert); Automation: AutomationClip::id
  Tick offset = 0;           // pattern / automation clips: content ticks skipped at the clip start
  // K-114: the clip repeats its content past the content's end (core/ClipLoop.h):
  // a pattern clip its pattern, an audio clip its audio window [audioStart,
  // audioEnd) (`offset` is then where the first pass starts inside the window),
  // an automation clip its curve every AutomationClip::loop ticks. Off, the
  // content plays once: an empty pattern past its end, audio up to the end of
  // its window, automation holding its last value.
  bool loop = false;
  // R07-01: the region's own name (the Tracks layout's Text tool); empty: its pattern's or sound's.
  // Written only when set, so projects without one save byte for byte as before.
  std::string name;
  // K-140: a looping pattern or automation clip that was cut short (it showed
  // less than its pattern or curve) repeats what it showed: content ticks
  // [loopStart, loopStart + loopLength). loopLength 0: the content's own loop
  // (the pattern's length, the curve's loop length). Audio clips keep 0 (their
  // loop is their audio window). Only meaningful while `loop` is on.
  Tick loopStart = 0;
  Tick loopLength = 0;
  bool muted = false;
  // Audio clips (source times in seconds of the sample).
  double audioStart = 0;     // source position at the clip start
  double audioEnd = 0;       // source position where playback stops (0 = sample end)
  double fadeIn = 0, fadeOut = 0;  // fade lengths, seconds of playback time
  float gain = 1.0f;         // linear clip gain
  float pan = 0.0f;          // K-414: per-clip stereo pan, -1 (left) .. +1 (right), 0 = centre
  float pitch = 0.0f;        // cents, added to the channel's pitch shift
  double stretch = 1.0;      // time factor (2 = plays half as fast)
  // J-164: the cents of the clip's whole pitch (channel pitch shift + `pitch`)
  // that also set its speed in Resample mode (core/ClipRate.h). Gridline's
  // own clips keep 0: no pitch edit changes their timing. FL projects: the
  // pitch at import (FL plays a resampled pitch faster or slower).
  float speedPitch = 0.0f;
  // FL projects under tempo automation, on a channel that resamples: a factor on
  // the clip's time (core/ClipRate.h) for the rate the channel's time and the
  // clip's stretch cannot say (the tempo where the clip starts, a stored window
  // that disagrees with the time, a time beyond the sampler's range). The clip
  // holds that rate while it plays. 1 everywhere else. Not the clip's stretch,
  // which is FL's own value and goes back to FL as it was.
  double rateFit = 1.0;
  double syncBpm = 0;        // > 0: follows the song tempo, natural speed at this tempo
  // J-193: tempo-locked by the user (a stretch, Fit to tempo or "Follow the
  // project tempo"): follows the tempo through syncBpm like any synced clip
  // and, when its channel resamples, its pitch follows its speed (a record
  // played faster or slower). Synced clips without it keep their pitch.
  bool tempoLock = false;
  // K-94: an audio clip separated from the song's video keeps to its picture: its start follows from the video's place
  // and `audioStart` when the tempo or the video moves (its sample's time 0 is the video's). Moved by hand: no longer.
  bool withVideo = false;
  // ... where its sound is to begin (its sample's seconds). `audioStart` can lie up to a tick later: clips begin on ticks.
  double videoEdge = 0;
  bool reverse = false;
  // Recording takes (J-8): clips recorded in the same loop-recording session
  // share a take group; `take` is the pass number (0 = first). kNoId = none.
  ObjectId takeGroup = kNoId;
  int take = 0;
  // K-123 (2.3): the take's rating, 0 (none) to 3 dots; every clip of a take carries it (engine/TakeLanes
  // setRating). Song data, written only when set.
  uint8_t takeRating = 0;
  // Live area (J-32): the clip was playing when the project was saved (FL's
  // performance state); offline renders launch it at the song start.
  bool launched = false;
  // K-112c checkpoint 54 (N53-02): a live-area clip that plays once when launched (the reference's Loop
  // off: a one-shot): at its end the track stops, whatever its follow action. Clips sets it on short
  // samples it does not warp. Written only when set.
  bool launchOnce = false;
  // grid2-1118: the clip's own launch settings and follow actions (Clips grid clips; ClipLaunch).
  ClipLaunch launchSet;
  // J-31: clip group (kNoId = none); grouped clips are selected together.
  ObjectId group = kNoId;
  // J-38: fade curves and automatic crossfades (core/Fades.h). An edge whose
  // fade was set by hand (or fadeIn / fadeOut > 0) keeps it; otherwise an
  // overlapping audio clip on the same track crossfades automatically.
  uint8_t fadeInShape = 0, fadeOutShape = 0;     // FadeShape (0 = smooth, 1 = straight)
  float fadeInTension = 0, fadeOutTension = 0;   // FL tension unit (core/Fades.h), 0 = plain curve
  uint8_t fadeInDeclick = 0, fadeOutDeclick = 0; // J-43: FL edge declicker mode (0 auto, 1 on, 2 off; kept as read)
  bool fadeInManual = false, fadeOutManual = false;  // set by hand (a zero length then means "no fade")
  // K-85: warp markers (core/TimeWarp.h): audio clips only; sections between
  // markers play at their own speed, pitch kept. Empty: not warped.
  std::vector<WarpMarker> warp;
  // K-112b3: playback of a pattern clip's notes, applied as it plays (the pattern stays as written).
  // All 0: plays as written (and nothing is saved). See core/ClipPlayback.h.
  int playTranspose = 0;   // semitones, -48 .. 48
  int playVelocity = 0;    // added to each note's velocity, MIDI steps -127 .. 127
  Tick playDelay = 0;      // ticks, earlier (< 0) or later (> 0)
  Tick playQuantize = 0;   // ticks of the grid the notes' starts snap to (0 = off)
  // K-84 (Scribe clip link): audio clips only, compact JSON {"model": {...}, "bypass": 0|1} (the
  // note-by-note edits of the clip's sound, engine/pitch/ScribeLink.h); empty = none (plays as it
  // always did). Written only when set, as an object, so projects without it save byte for byte as before.
  std::string scribe;
  // K-100: loop layers recorded over the clip (at most kMaxClipLayers; "Merge layers" folds them in).
  std::vector<ClipLayer> layers;

  bool operator==(const Clip& o) const {
    return id == o.id && pattern == o.pattern && track == o.track && start == o.start && length == o.length &&
           kind == o.kind && source == o.source && offset == o.offset && loop == o.loop && loopStart == o.loopStart &&
           loopLength == o.loopLength && muted == o.muted && audioStart == o.audioStart &&
           audioEnd == o.audioEnd && fadeIn == o.fadeIn && fadeOut == o.fadeOut && gain == o.gain && pan == o.pan && pitch == o.pitch &&
           speedPitch == o.speedPitch && rateFit == o.rateFit &&
           stretch == o.stretch && syncBpm == o.syncBpm && tempoLock == o.tempoLock && withVideo == o.withVideo && videoEdge == o.videoEdge && reverse == o.reverse && takeGroup == o.takeGroup &&
           take == o.take && takeRating == o.takeRating && launched == o.launched && launchOnce == o.launchOnce && launchSet == o.launchSet && group == o.group && fadeInShape == o.fadeInShape &&
           fadeOutShape == o.fadeOutShape && fadeInTension == o.fadeInTension && fadeOutTension == o.fadeOutTension &&
           fadeInManual == o.fadeInManual && fadeOutManual == o.fadeOutManual &&
           fadeInDeclick == o.fadeInDeclick && fadeOutDeclick == o.fadeOutDeclick && warp == o.warp &&
           playTranspose == o.playTranspose && playVelocity == o.playVelocity && playDelay == o.playDelay && playQuantize == o.playQuantize &&
           name == o.name && scribe == o.scribe && layers == o.layers;
  }
};

inline double midiToFreq(int note) {
  // Equal temperament, A4 = 440 Hz at MIDI 69.
  return 440.0 * std::pow(2.0, (note - 69) / 12.0);
}

}  // namespace gl
