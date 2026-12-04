// Gridline — K-259 (GitHub #58): clean-room offline Audio-to-MIDI engine.
//
// Analyses mono/stereo audio strictly off the audio thread (never allocates or
// runs on the realtime audio callback) and produces sorted piano-roll Notes
// timed in project ticks. Three modes:
//   - Melody (monophonic): FFT-accelerated YIN F0 tracking, spectral-flux onset
//     segmentation, median pitch smoothing, RMS loudness velocity, optional fine
//     pitch / vibrato capture.
//   - Chords (polyphonic): high-resolution spectral salience with iterative
//     harmonic-series subtraction (suppressing 2f/3f/4f overtones without losing
//     real chord tones) and onset-aware chord re-articulation.
//   - Rhythm (drums / percussive): log spectral-flux transient onset detection
//     with attack-start refinement, mapping either to one chosen MIDI pitch or
//     a 3-band spectral-centroid split (Kick 36 / Snare 38 / Hi-Hat 42).
#pragma once
#include <atomic>
#include <cstddef>
#include <string>
#include <vector>
#include "../core/Document.h"
#include "../core/Song.h"
#include "Sample.h"

namespace gl::a2m {

enum class Mode : int {
  Melody = 0,
  Chords = 1,
  Rhythm = 2,
  Count = 3,
};

enum class MinNoteLen : int {
  Free = 0,
  ThirtySecond = 1,
  Sixteenth = 2,
  Eighth = 3,
  Count = 4,
};

enum class QuantizeGrid : int {
  Off = 0,
  Sixteenth = 1,
  Eighth = 2,
  Quarter = 3,
  Count = 4,
};

enum class TargetChannel : int {
  NewInstrument = 0,
  CurrentChannel = 1,
  ExistingChannel = 2,
};

enum class TargetPattern : int {
  CurrentPattern = 0,
  NewPattern = 1,
};

// Standard GM drum notes used by Rhythm 3-band mode.
inline constexpr int kRhythmKickPitch = 36;   // C2
inline constexpr int kRhythmSnarePitch = 38;  // D2
inline constexpr int kRhythmHatPitch = 42;    // F#2

struct Options {
  Mode mode = Mode::Melody;
  float sensitivity = 0.65f;  // 0.0 .. 1.0 (0% .. 100%)
  MinNoteLen minNoteLen = MinNoteLen::Sixteenth;
  QuantizeGrid quantize = QuantizeGrid::Off;
  int minPitch = 36;           // C2
  int maxPitch = 96;           // C7
  int scaleRoot = 0;           // 0..11 (C..B)
  int scaleIndex = 0;          // tools::scales() index; 0 = Chromatic
  bool captureFinePitch = false;  // Melody: store fine pitch (cents) & vibrato bends
  bool rhythmThreeBand = false;   // Rhythm: split hits into Kick/Snare/Hat by band energy
  int rhythmPitch = 60;           // Rhythm single-pitch target (default C4 / Sampler root)
  double bpm = 120.0;             // project tempo
  int ppq = kDefaultPpq;          // project ticks per quarter note
  double tempoScale = 1.0;        // playback speed multiplier (clip stretch / sync)
};

// Prepared mono audio segment ready for offline analysis.
struct AudioInput {
  std::vector<float> mono;
  double sampleRate = 44100.0;
  double tempoScale = 1.0;  // played seconds -> audio seconds ratio (1.0 = natural speed)
  std::string name;
};

struct AnalysisResult {
  std::vector<Note> notes;
  double durationSec = 0.0;   // effective played duration in seconds
  Tick durationTicks = 0;     // effective played duration in project ticks
  int lowestPitch = -1;       // -1 when notes is empty
  int highestPitch = -1;      // -1 when notes is empty
  bool cancelled = false;
  // Compact waveform min/max peaks (normalised to [-1, 1]) and RMS envelope ([0, 1]) for UI preview.
  std::vector<float> waveMin;
  std::vector<float> waveMax;
  std::vector<float> waveRms;
};

struct ApplyOptions {
  TargetChannel targetChannel = TargetChannel::NewInstrument;
  TargetPattern targetPattern = TargetPattern::CurrentPattern;
  ObjectId sourceChannel = kNoId;
  ObjectId existingChannel = kNoId;
  ObjectId currentPattern = kNoId;
  std::string sourceName;
  Mode mode = Mode::Melody;
  bool rhythmThreeBand = false;
  bool replaceExisting = true;
};

struct ApplyResult {
  ObjectId channel = kNoId;
  ObjectId pattern = kNoId;
  size_t noteCount = 0;
  bool ok() const { return channel != kNoId && pattern != kNoId; }
};

// English names (translate with i18n::tr in UI code).
const char* modeName(Mode m);
const char* minNoteLenName(MinNoteLen l);
const char* quantizeGridName(QuantizeGrid g);

// Tick durations for minimum note length & quantize grids.
Tick minNoteLenTicks(MinNoteLen l, int ppq, double bpm, double tempoScale = 1.0);
Tick quantizeGridTicks(QuantizeGrid g, int ppq);

// Builds a mono AudioInput from a Sample, a playlist Audio Clip, or a Sampler channel.
AudioInput extractFromSample(const Sample& sample, double startSec = 0.0, double endSec = 0.0, bool reversed = false,
                             double tempoScale = 1.0, const std::string& name = "");
bool extractFromClip(const Song& song, ObjectId clipId, AudioInput& out, std::string* err = nullptr);
bool extractFromChannel(const Song& song, ObjectId channelId, AudioInput& out, std::string* err = nullptr);

// Pure offline audio-to-MIDI analysis. Thread-safe; respects `cancel` when non-null.
AnalysisResult analyze(const float* mono, size_t frames, double sampleRate, const Options& opts,
                       const std::atomic<bool>* cancel = nullptr);
AnalysisResult analyze(const Sample& sample, const Options& opts, const std::atomic<bool>* cancel = nullptr);
AnalysisResult analyze(const AudioInput& input, const Options& opts, const std::atomic<bool>* cancel = nullptr);

// Writes `notes` into the project in a single undo step ("Sample to MIDI"),
// synced over collaboration, never mutating the source audio file.
ApplyResult apply(Document& doc, const std::vector<Note>& notes, const ApplyOptions& opts);

// Offline audition synthesiser: renders `notes` to a SamplePtr for AudioEngine::preview().
SamplePtr synthesizePreview(const std::vector<Note>& notes, const Options& opts, double sampleRate = 44100.0);

}  // namespace gl::a2m
