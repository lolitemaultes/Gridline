// Gridline - "autox" pack: Autox (gl.autox), a live pitch corrector.
//
// A YIN pitch detector (difference function by FFT) follows the voice; every new estimate picks the
// target note (the key and scale, the per-note states, or held MIDI notes) and the correction
// glides towards it at the retune speed, slowed on long notes by Humanize, left alone inside the
// Flex window, with the singer's own vibrato scaled and an added vibrato on top. Two engines move
// the pitch:
//   Live    a delay-line read head moving at the pitch ratio, re-spliced by whole periods (found by
//           cross-correlation) with a one-period crossfade: a few ms of delay, formants follow the
//           (small) correction; Transpose works too and moves the formants, Throat does nothing.
//   Studio  streaming TD-PSOLA on pitch marks tracked by cross-correlation: formants kept, Throat
//           shifts them, a constant latency reported to the host (it depends on the voice range).
// Both engines link the stereo channels: the pitch is found on their sum and both move together.
// The DSP lives in autox_core.h (plain C++, no Gridline types) so offline tools can run it.
#pragma once
#include <atomic>
#include <cstdint>
#include "../../core/PluginInfo.h"

namespace gl {
class Effect;
}  // namespace gl

namespace gl::packs::autox {

inline constexpr const char* kType = "gl.autox";

enum Param : int {
  AxKey = 0,      // choice C..B
  AxScale,        // choice (kScaleCount)
  AxNote0,        // 12 per-note states: 0 scale decides, 1 pass through, 2 off, 3 tune
  AxNoteLast = AxNote0 + 11,
  AxVoice,        // choice: soprano, alto / tenor, low male, bass, instrument
  AxEngine,       // choice: Live, Studio
  AxSpeed,        // ms: retune speed (1 = hard)
  AxHumanize,     // 0..1: slower retune on sustained notes
  AxFlex,         // ct: deviation left alone around the target
  AxNatVib,       // -1..1: the singer's own vibrato, removed .. doubled
  AxVibDepth,     // ct: added vibrato depth
  AxVibRate,      // Hz
  AxVibDelay,     // ms after a note starts
  AxThroat,       // st: formant shift (Studio)
  AxTranspose,    // st
  AxFine,         // ct
  AxKeepFormants, // toggle (Studio)
  AxTracking,     // 0..1: how readily breathy / noisy sound counts as a note
  AxReference,    // Hz: A4
  AxMidiTargets,  // toggle: held MIDI notes are the targets
  AxMidiOctave,   // toggle: MIDI targets keep their octave
  AxMidiPort,     // -1 any MIDI port, else that port
  AxHold,         // toggle: keep the current target
  AxMix,          // 0..1
  AxOutput,       // dB
  // ---- K-400b (appended: older projects load with these at their defaults, which sound as before)
  AxOn,           // toggle: the correction on (off: the input at the same latency, ramped)
  AxListen,       // choice: tuned voice, correction only (tuned minus original)
  AxFlexShape,    // choice: dead zone (as before), smooth
  AxDetune0,      // 12 per-note detunes, ct (-50..50)
  AxDetuneLast = AxDetune0 + 11,
  AxVibShape,     // choice: sine, triangle, soft square
  AxVibOnset,     // ms: the added vibrato's fade-in (150 as before)
  AxVibVariation, // 0..1: random drift of the added vibrato's rate and depth
  AxVibLevel,     // 0..1: the added vibrato on the level too
  AxVibFormant,   // 0..1: the added vibrato on the formants too (Studio)
  AxHarmMode,     // choice: off, scale harmony, MIDI chord, double
  AxHarm1,        // choice: the first harmony's interval
  AxHarm2,        // choice: the second harmony's interval (or none)
  AxHarmLevel,    // dB
  AxHarmSpread,   // 0..1: pan spread of the harmonies
  AxHarmHumanize, // 0..1: drift of the harmonies' pitch and timing
  // ---- appended (0.7.9): editor view state, saved per instance; never automated, sounds the same either way
  AxView,         // choice: Graph (the pitch history), Needle (a tuner dial and a piano)
  // ---- K-477 H5 (appended): the key it tunes to (Own: Key and Scale above, as before)
  AxKeyFrom,      // choice: Own, Song key, Song chords (KeyFrom)
  AxCount
};
// K-477 H5: Song key tunes to the song's key at the playhead (song mode); Song chords to that key's
// tones with the current chord's tones preferred (a chord tone wins unless a scale tone is more than
// kChordPreferSemis nearer). Where the song has no key (and no chord) it uses Key and Scale.
enum KeyFrom : int { KfOwn = 0, KfSongKey, KfSongChords, KfCount };
inline constexpr double kChordPreferSemis = 0.35;
inline constexpr double kKeyChangeHoldS = 0.05;  // a new key or chord waits for the next note, at most this long

enum NoteState : int { NsScale = 0, NsPass, NsOff, NsTune, NsCount };
enum Engine : int { EnLive = 0, EnStudio, EnLiveHq, EnCount };  // EnLiveHq: K-400b E4 (appended)
enum Listen : int { LsTuned = 0, LsCorrection };
enum FlexShape : int { FsDeadZone = 0, FsSmooth };
enum VibShape : int { VsSine = 0, VsTriangle, VsSquare, VsCount };
enum HarmMode : int { HmOff = 0, HmScale, HmMidi, HmDouble, HmCount };
// Harmony intervals: scale steps (a third is two steps of the scale, in a chromatic scale the major
// interval) or a fixed octave. kHarmNone only for the second voice.
enum HarmInterval : int { HiThirdUp = 0, HiFourthUp, HiFifthUp, HiSixthUp, HiOctaveUp, HiThirdDown, HiFourthDown, HiFifthDown, HiSixthDown,
                          HiOctaveDown, HiNone, HiCount };
enum View : int { AvGraph = 0, AvNeedle, AvCount };
enum Voice : int { VcSoprano = 0, VcAltoTenor, VcLowMale, VcBass, VcInstrument, VcCount };

inline constexpr int kScaleCount = 18;
// Interval masks (bit k = k semitones above the key).
inline constexpr uint16_t kScaleMask[kScaleCount] = {
    0xFFF,                                                           // chromatic
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 11),   // major
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10),   // natural minor
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 11),   // harmonic minor
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 11),   // melodic minor
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 10),   // dorian
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 10),   // mixolydian
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 7) | (1 << 9),                         // pentatonic major
    (1 << 0) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 10),                        // pentatonic minor
    (1 << 0) | (1 << 3) | (1 << 5) | (1 << 6) | (1 << 7) | (1 << 10),             // blues
    // K-400b (appended)
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 6) | (1 << 7) | (1 << 9) | (1 << 11),   // lydian
    (1 << 0) | (1 << 1) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10),   // phrygian
    (1 << 0) | (1 << 1) | (1 << 3) | (1 << 5) | (1 << 6) | (1 << 8) | (1 << 10),   // locrian
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 6) | (1 << 8) | (1 << 10),             // whole tone
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 6) | (1 << 8) | (1 << 9) | (1 << 11),  // diminished (whole-half)
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 6) | (1 << 7) | (1 << 8) | (1 << 11),   // hungarian minor
    (1 << 0) | (1 << 1) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 11),   // double harmonic
    (1 << 0) | (1 << 1) | (1 << 5) | (1 << 7) | (1 << 8),                         // in (japanese pentatonic)
};
// Lowest and highest pitch the detector looks for, per voice range (Hz).
inline constexpr double kVoiceLo[VcCount] = {170, 85, 65, 48, 40};
inline constexpr double kVoiceHi[VcCount] = {1100, 900, 600, 400, 1600};

// Pitch classes in the key and scale (bit = pitch class, C = bit 0).
inline uint16_t scalePitchClasses(int key, int scale) {
  key = ((key % 12) + 12) % 12;
  const uint16_t m = kScaleMask[scale < 0 || scale >= kScaleCount ? 0 : scale];
  uint16_t pc = 0;
  for (int k = 0; k < 12; ++k)
    if ((m >> k) & 1) pc = static_cast<uint16_t>(pc | (1 << ((k + key) % 12)));
  return pc;
}
// The state a note has (NsTune, NsPass or NsOff) once the scale has decided the NsScale ones.
inline int effectiveNoteState(int stored, uint16_t scalePcs, int pc) {
  if (stored == NsPass || stored == NsOff || stored == NsTune) return stored;
  return ((scalePcs >> pc) & 1) ? NsTune : NsOff;
}

// Constant latency (samples) reported for these settings: Studio's fixed delay; Live's resting
// delay (its read head moves within half a period of it while correcting).
int latencyFor(int engine, int voice, double sampleRate);

// The cents strip over the editor's stage: what it reads. Silent: no note and no value (the strip then
// shows its "no voice" caption, never placeholder marks); passed: the sung note, passed through; tuned:
// the note it was tuned to and how far off it was sung (cents, -50..+50).
enum MeterKind : int { MkSilent = 0, MkPassed, MkTuned };
struct MeterReading {
  int kind = MkSilent;
  int note = -1;
  float cents = 0;
};
inline MeterReading meterReading(bool voiced, int target, float sung) {
  MeterReading r;
  if (!voiced || !(sung > 0)) return r;
  r.kind = target >= 0 ? MkTuned : MkPassed;
  r.note = target >= 0 ? target : static_cast<int>(sung + 0.5f);
  const float off = (sung - static_cast<float>(r.note)) * 100.0f;
  r.cents = off < -50.0f ? -50.0f : off > 50.0f ? 50.0f : off;
  return r;
}
// A note's name with its octave ("A3", "C#4"); empty for no note (-1).
inline void noteLabel(int midi, char* out, int n) {
  static const char* const names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  if (n <= 0) return;
  out[0] = 0;
  if (midi < 0 || midi > 127) return;
  const char* nm = names[midi % 12];
  const int oct = midi / 12 - 1;
  int i = 0;
  for (; nm[i] && i < n - 1; ++i) out[i] = nm[i];
  if (oct < 0 && i < n - 1) out[i++] = '-';  // MIDI 0..11: octave -1
  const int d = oct < 0 ? -oct : oct;
  if (d >= 10 && i < n - 1) out[i++] = static_cast<char>('0' + d / 10);
  if (i < n - 1) out[i++] = static_cast<char>('0' + d % 10);
  out[i] = 0;
}

// ---- the Needle view (pure geometry and text, so the tests can check them without a window)
// The dial: -50..+50 cents on an arc from kNeedleA0 (flat, lower left) to kNeedleA1 (sharp, lower right),
// screen angles in radians (y down: 1.5 pi points straight up). Cents past the ends clamp to them.
inline constexpr float kNeedleA0 = 3.14159265f * 1.2f, kNeedleA1 = 3.14159265f * 1.8f;
inline constexpr float kInTuneCents = 5.0f;  // the shaded in-tune zone: +-5 ct
inline float needleAngle(float cents) {
  if (!(cents == cents)) cents = 0;  // NaN: centre
  const float c = cents < -50.0f ? -50.0f : cents > 50.0f ? 50.0f : cents;
  return kNeedleA0 + (kNeedleA1 - kNeedleA0) * (c + 50.0f) / 100.0f;
}
// The needle piano: three octaves from a C chosen by the voice range (C4, C3, C2, C2, C3).
inline constexpr int kNeedleOctaves = 3;
inline int needleLowNote(int voice) {
  static constexpr int lowC[VcCount] = {60, 48, 36, 36, 48};
  return lowC[voice < 0 ? 0 : voice >= VcCount ? VcCount - 1 : voice];
}
// What the needle view reads under the dial. Silent: no note, `status` "no voice" (the caller translates
// it), no cents. Tuned: the note, "+23 ct" and the note tuned to. Passed: the sung note, its cents and
// `status` "passed through".
struct NeedleText {
  int kind = MkSilent;
  char note[8] = {};    // the big name ("A3"); empty while silent
  char cents[12] = {};  // "+23 ct"; empty while silent
  const char* status = nullptr;  // English: "no voice", "passed through", or nullptr when tuned
};
inline constexpr const char* kNeedleNoVoice = "no voice";
inline constexpr const char* kNeedlePassed = "passed through";
inline NeedleText needleText(const MeterReading& r) {
  NeedleText t;
  t.kind = r.kind;
  if (r.kind == MkSilent) {
    t.status = kNeedleNoVoice;
    return t;
  }
  noteLabel(r.note, t.note, static_cast<int>(sizeof t.note));
  const int c = static_cast<int>(r.cents < 0 ? r.cents - 0.5f : r.cents + 0.5f);
  const int a = c < 0 ? -c : c;
  char* o = t.cents;
  *o++ = c < 0 ? '-' : '+';
  if (a >= 10) *o++ = static_cast<char>('0' + a / 10);
  *o++ = static_cast<char>('0' + a % 10);
  *o++ = ' ', *o++ = 'c', *o++ = 't', *o = 0;
  if (r.kind == MkPassed) t.status = kNeedlePassed;
  return t;
}

// The key heard in a pitch-class histogram (seconds sung on each note): the key and scale (of the
// major and natural minor scales) holding the most of it, and the share of the singing on that scale's
// notes (0..1). False with too little to go on (under 3 s of steady notes).
bool guessKey(const float* pcSeconds, int& key, int& scale, float& share);

// Harmony: the semitones from the (tuned) note `note` to the interval above or below it in the scale
// `scalePcs` (pitch classes); a chromatic or empty scale uses the major intervals.
int harmonySemis(int note, int interval, uint16_t scalePcs);

// ---- telemetry for the editor (written by the audio thread, read by the UI).
inline constexpr int kHistory = 1024;  // 10 ms per point: about 10 s
struct Live {
  bool voiced = false;
  float sung = 0;        // detected pitch (MIDI note number, fractional)
  int target = -1;       // the note it is tuned to (-1: none, passing through)
  float output = 0;      // pitch after the correction (MIDI)
  float correction = 0;  // applied correction, cents (without Transpose / Fine)
  int latency = 0;       // samples (Studio)
  float liveDelayMs = 0; // Live: the read head's current delay
  int histHead = 0;      // index of the newest point
  float histSung[kHistory] = {}, histOut[kHistory] = {};  // 0 = unvoiced
  float pcSeconds[12] = {};  // K-400b: seconds of steady singing on each pitch class (for the heard key)
};
// Reads a running instance (false when fx is not Autox).
bool liveView(const Effect* fx, Live& out);
// Asks a running instance to forget the notes heard so far (the heard key starts again).
void resetHeardKey(Effect* fx);

}  // namespace gl::packs::autox
