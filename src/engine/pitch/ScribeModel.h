// Gridline - Scribe document model (K-84 phase 5 interface, written with the phase-3 renderer).
//
// The edits a person makes to one take: notes (keyed by id, flat fields that merge one by one in a
// collaborative project), the scale and the global wheels, and links to the source audio and its
// .glpitch analysis by hash. Times are source samples, pitch is MIDI; drift, vibrato, level and
// formant are scales / offsets of what the analysis found, so a model at its defaults asks for no
// change at all. The JSON layout (short keys, defaults left out) is described in
// analysis/reports/k084-scribe/MODEL.md. Plain C++ apart from core/Json; never used on the audio thread.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "../../core/HarmonySpan.h"
#include "../../core/Json.h"
#include "MelodicAnalysis.h"

namespace gl::pitch::scribe {

inline constexpr int kModelVersion = 1;
inline constexpr size_t kMaxNotes = 4096;       // hard cap: split / re-detect refuse beyond it
inline constexpr size_t kMaxCurvePoints = 256;  // drawn offsets per note

struct SourceRef {
  std::string id;          // the audio's content hash
  double sampleRate = 0;
  int64_t frames = 0;
  int channels = 1;
};

struct AnalysisRef {
  std::string key;         // analysisKey(...) of the .glpitch file
  std::string hash;        // FNV-1a 64 of the file's bytes (16 hex digits)
  uint32_t version = 0;    // analyser version
  // K-470 K1: the renderer the take is made with (CurveRender.h kRendererVersion when it was seeded); written only
  // when not 1, so every Scribe made before 1.1 reads as renderer 1 and sounds as it did.
  uint32_t renderer = 1;
  std::string mode = "melodic";
  double lo = 65, hi = 1100, sensitivity = 0.5;
  // K-84 phase 5: the shared analysis file, "Audio/<sha256 of its bytes>.glpitch" (in the project's Audio
  // folder, so a collaborative project sends it like audio); empty = not shared yet. Written only when set.
  std::string file;
  Json extra;  // unknown keys, kept
};

struct CurvePoint {
  int64_t t = 0;  // samples from the note's t0
  float st = 0;   // offset, semitones
};

struct NoteEdit {
  std::string id;
  int64_t t0 = 0, t1 = 0;  // source span [t0, t1)
  int64_t o0 = 0, o1 = 0;  // output offsets of the start and the end (samples)
  float orig = 60;         // detected centre (MIDI)
  float pitch = 60;        // target centre (MIDI)
  float drift = 1;         // drift keep 0..2
  float vib = 1;           // sung vibrato depth scale 0..2
  float vibStart = 1, vibEnd = 1;   // depth shape over the note (multipliers at start and end)
  float vibRate = 0;       // Hz; > 0 replaces the sung vibrato with a synthetic one
  float vibDepth = 0;      // synthetic depth, semitones (0 = the depth found by the analysis)
  float vibOnset = 0;      // synthetic onset, seconds from the note start
  float trem = 0;          // tremolo amount 0..1
  float formant = 0;       // semitones -12..12
  float gainDb = 0;        // -60..12
  float fadeIn = 0, fadeOut = 0;    // seconds
  float glideIn = 0, glideOut = 0;  // seconds (0 = automatic)
  float consDb = 0, breathDb = 0;   // level of the consonant / breath spans leading into the note
  std::vector<CurvePoint> curve;    // drawn offsets, ascending t
  bool on = true, locked = false, noise = false;
  int octave = 0;          // octave-fix hint: -1, 0, +1
  Json extra;              // unknown keys, kept

  // Every field that changes the sound at its default (and the note enabled, not noise).
  bool neutral() const;
};

struct Globals {
  int key = 0;
  bool minor = false;
  uint16_t mask = 0xAB5;   // pitch classes of the scale relative to key (bit 0 = the root)
  double ref = 440;
  float pull = 0;          // 0..1: centres pulled to the nearest scale pitch
  float steady = 1;        // 0..2: drift scale for every note
  float glide = 0;         // seconds: minimum transition between notes
  float formant = 0;       // semitones, every note
  float consDb = 0, breathDb = 0;
  bool neutral() const { return pull == 0 && steady == 1 && formant == 0 && consDb == 0 && breathDb == 0; }
  // K-477 H5: the scale from the song's key where the take starts (saved); songKey / songMask are resolved
  // at run time (applySongKey) and never saved, so the take's own key and scale stay as they were.
  bool fromSong = false;
  int songKey = -1;
  uint16_t songMask = 0;
  int scaleKey() const { return songKey >= 0 ? songKey : key; }          // the key in use
  uint16_t scaleMask() const { return songKey >= 0 ? songMask : mask; }  // its pitch classes from the key
};

struct Model {
  SourceRef src;
  AnalysisRef ana;
  Globals g;
  std::vector<NoteEdit> notes;
  Json extra;  // unknown top-level keys, kept
  int index(const std::string& id) const;
};

// The singer's own A4 in Hz from the analysis' tuning (its notes' common offset from the 440 Hz grid),
// to 0.1 Hz; exactly 440 when within 2 cents of it, and kept to 400..480.
double singerA4(const MelodicAnalysis& a);
// The analysis notes as a fresh model (ids "a.<index base36>"); its reference is the singer's A4.
Model seedFromAnalysis(const MelodicAnalysis& a, const SourceRef& src, const AnalysisRef& ana);
// Clamps every field to its range, sorts by (t0, id), removes overlaps (a note starting inside its
// predecessor starts at the predecessor's end), drops notes past kMaxNotes, thins curves.
// Deterministic: every peer gets the same result from the same document.
void normalize(Model& m);
// P: the target centre after the global Pull.
double targetCentre(const Model& m, const NoteEdit& n);
// The nearest pitch of the model's scale to `midi` (with the reference tuning).
double nearestScalePitch(const Globals& g, double midi);
// K-477 H5: with g.fromSong, the song's key at `tick` (the take's start; one key per take) becomes the scale
// for snapping, Pull and Correct (g.songKey / g.songMask, run time only); else, or with no key there, clears it.
void applySongKey(Model& m, const HarmonySpan* spans, int count, double tick);

Json toJson(const Model& m);
bool fromJson(const Json& j, Model& m, std::string* err = nullptr);
std::string idBase36(uint64_t v);

}  // namespace gl::pitch::scribe
