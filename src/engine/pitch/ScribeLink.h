// Gridline - Scribe in the song (K-84 phase 5): the clip link, the plugin form's take, and the
// background service that analyses, seeds and renders them.
//
// Two owners carry a Scribe model (ScribeModel.h):
//   * a playlist audio clip (Clip::scribe: {"model": {...}, "bypass": 0|1}) - the main way in
//     ("Edit notes" on the clip; the original file is never touched);
//   * the plugin gl.scribe (PluginState::model; its sample path in PluginState::data).
// Both are compact JSON objects in the song, so a collaborative project merges them key by key.
//
// What a take is. The edits apply to the sound in its own (file) time: the take is the channel's
// audio file with the notes edited, as long as the file and at its rate. Everything the clip and its
// channel do to the file afterwards applies to the take the same way: the sample page's processing and
// precomputed effects, its start / end handles, the clip's window, reverse, pitch, stretch, tempo
// sync and warp markers. So a reversed clip plays the edited take backwards, a pitched clip
// transposes the edited take, a warped clip warps it; the editor shows the file's time.
//
// The service (UI thread in, workers out; never the audio thread):
//   1. a new link has a model without analysis or notes. The service hashes the sound (its id), runs
//      the AnalysisWorker with progress, writes the analysis as a shared file
//      "<project>/Audio/<sha256>.glpitch" (a collaborative project sends it like audio), reads that
//      file back and seeds the notes from it. The caller writes the seeded model back without an
//      undo step (MODEL.md section 6: it is derived).
//   2. a model whose "ana" names a file but has no notes yet (a collaborator analysed first) is
//      seeded only from that shared file; until it arrives the owner waits.
//   3. a seeded model with edits is rendered by the CurveRenderer on the render worker (the newest
//      model wins: an older render still running is cancelled) and written as a take file
//      "<cache>/scribe/takes/<takeKey>.wav" (32-bit float); a model without edits needs no take.
//      Takes are a local cache: every computer renders its own.
//   4. program builds ask for the take of a model (take()): the finished take of exactly that model,
//      else (while it renders) the owner's last take of the same sound, else none (the source plays).
//      The audio thread only ever plays a prepared sample; the take swaps in with the next program.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "../../core/Json.h"
#include "../../core/MidiFile.h"
#include "../Sample.h"
#include "ScribeEngine.h"
#include "ScribeModel.h"

namespace gl {
struct Clip;
struct Channel;
struct Song;
class TempoMap;
}  // namespace gl

namespace gl::pitch::link {

// A model over this many bytes of JSON is not written (MODEL.md section 7; not reachable below kMaxNotes).
inline constexpr size_t kMaxModelBytes = 2u << 20;

// ---- the clip link's text (Clip::scribe) ----
struct ClipLink {
  Json model;           // the Scribe model object (unseeded: no "notes" key)
  bool bypass = false;  // plays the original
};
bool parseClipLink(const std::string& text, ClipLink& out);
// Compact JSON; "bypass" written only when on.
std::string clipLinkText(const ClipLink& l);
// The link text with `m` as its model (bypass kept from `l`).
std::string clipLinkText(const ClipLink& l, const scribe::Model& m);
// A fresh link: an empty model (the service analyses and seeds it).
std::string newClipLinkText();
// The model of a link ("ok" false when the text is not a link or the model does not parse).
bool clipModel(const std::string& text, scribe::Model& m, bool* bypass = nullptr);
// True when the model asks for no change at all (no notes, or every note and the globals neutral).
bool modelNeutral(const scribe::Model& m);
// The model's compact JSON is small enough to keep (kMaxModelBytes).
bool modelFits(const scribe::Model& m);

// Owner keys (the service's per-owner state and "latest take" fallback).
std::string clipOwner(uint64_t clipId);
std::string pluginOwner(const std::string& samplePath);
// 0.8.0: a Scribe instrument's own owner (its channel's): two instruments on one file keep their own
// status, renders and last take. A program build asks with pluginOwner(samplePath) (it does not know the
// channel): the take it falls back on while a new one renders is that of the instrument rendering it.
std::string pluginOwner(const std::string& samplePath, uint64_t channel);

// Content id of a sound (FNV-1a 64 over its frames, rate and channels): 16 hex digits.
std::string soundId(const Sample& s);

// ---- edit ops on a model (MODEL.md section 4); the editor wraps each in one undo step ----
namespace ops {
// Moves the target pitch of the notes `ids` (all when empty) by `semis`.
void movePitch(scribe::Model& m, const std::vector<std::string>& ids, double semis);
// Every edit field of the notes `ids` (all when empty) back to its default (p = orig).
void resetNotes(scribe::Model& m, const std::vector<std::string>& ids);
// Sets one note's level (dB).
void setGain(scribe::Model& m, const std::string& id, float db);
// K-470 K6, Analyse as "Melody" (chords false) or "Chords and parts": the model reads its sound again in that mode
// (the service seeds it afresh: notes, key and tuning from the new analysis; scale mask, tuning reference and the
// global wheels as the new analysis sets them). Its notes and their edits go (the editor's undo step brings them
// back). False, and nothing changed, when the model is already in that mode.
bool setAnalyseMode(scribe::Model& m, bool chords);
// The merge key of a drag of `field` over `ids` (the same drag folds into one undo step).
uint64_t mergeKey(const char* field, const std::vector<std::string>& ids);
}  // namespace ops

// ---- MIDI export ----
// The model's notes (enabled, not marked as noise) as a MIDI file: each note at its output time, its
// target centre (with the global pull) rounded to a key, velocity from its level. `startTick` is
// where source second `sourceStart` sounds in the song, `speed` source seconds per song second.
// With `bends` (the clip's analysis) each note also carries its sung line as pitch bend as edited
// (drift, vibrato and the move from the key), every 1/32 beat, with the bend range (RPN 0) at the
// start: the widest bend rounded up, 2 to 24 semitones.
MidiFileData modelToMidi(const scribe::Model& m, const TempoMap& map, int ppq, double startTick, double sourceStart, double speed,
                         const std::string& trackName, const MelodicAnalysis* bends = nullptr);
// A linked clip's notes placed where the clip plays them (its start, window and speed; reversed and
// warped clips place the notes by the clip's start and speed, unwarped).
bool clipNotesToMidi(const Song& s, const Clip& c, MidiFileData& out, const MelodicAnalysis* bends = nullptr);

// ---- the service ----
enum class Phase : int { None = 0, Loading, Analysing, Waiting, Rendering, Ready, Failed };
struct Status {
  Phase phase = Phase::None;
  float progress = 0;   // analysing / rendering
  int notes = 0;        // seeded notes
  bool edited = false;  // the model asks for a take
  bool takeReady = false;
  std::string error;
};
const char* phaseName(Phase p);

class Service {
 public:
  static Service& get();  // one per process (never destroyed: its workers outlive static destruction)

  // projectDir: the project's folder (shared analysis files go to <projectDir>/Audio); empty for an
  // unsaved project (they stay in the cache). cacheDir: this computer's cache (takes, analysis).
  void setFolders(const std::string& projectDir, const std::string& cacheDir);
  std::string takesDir() const;

  // UI thread, for each owner every few frames. `source`: the decoded sound (the channel's file,
  // or the plugin's sample). Returns true when the model must be written back (seeded, or its source
  // filled), with that model in *writeBack; not an undo step.
  bool update(const std::string& owner, const SamplePtr& source, const scribe::Model& model, scribe::Model* writeBack);
  Status status(const std::string& owner) const;
  // K-84 phase 6: the analysis the owner's notes were seeded from (null until it is read), for the note
  // editor's curves, and the owner's source id.
  std::shared_ptr<const MelodicAnalysis> analysis(const std::string& owner) const;
  void forget(const std::string& owner);

  // K-470 K1, "Update the note engine" (ScribeEngine.h): the newest analysis of the owner's sound (shared like any
  // analysis file), then `model`'s edits mapped onto its notes. UI thread. start: false when the owner has no
  // sound yet or the model is not seeded. poll: 0 on its way, 1 done (*out filled, once), -1 failed (*err).
  // pending (K-470 K6, the MCP tool): an update was started and poll has not handed over its result or error yet.
  bool startEngineUpdate(const std::string& owner, const SamplePtr& source, const scribe::Model& model);
  int pollEngineUpdate(const std::string& owner, scribe::EngineUpdate* out, std::string* err = nullptr);
  bool engineUpdatePending(const std::string& owner) const;

  // K-470 K6, the chords hint (PLAN.md 3.3; PolyAnalysis.h chordShare): for a seeded melodic model, whether its sound
  // reads as chords, so the editor can offer "Analyse as chords and parts". UI thread, every few frames like update():
  // the first call starts a polyphonic analysis of the sound in the background (cached like any analysis, so switching
  // to chords afterwards needs no second wait). applies: false for a polyphonic or unseeded model, an owner without
  // its sound, or a sound whose reading failed; ready: the share is known; show: share above kChordHintShare.
  struct ChordHint {
    bool applies = false, ready = false, show = false;
    double share = 0;
  };
  ChordHint chordHint(const std::string& owner, const SamplePtr& source, const scribe::Model& model);

  // Program builds (UI thread, builder threads, offline renders). The take for `model` of `source`
  // (null: play the source). wait: render it now when it is not ready (offline renders; never in the
  // app's program builds, which take what is ready).
  SamplePtr take(const std::string& owner, const scribe::Model& model, const SamplePtr& source, bool wait);
  // The same from a clip link's text (parsed once per distinct text; bypass gives null).
  // K-477 H5: songTick (>= 0): where the take starts in the song; a model that takes its key from the song
  // uses the key there (SongKeysScope; one key per take).
  SamplePtr takeForLink(const std::string& owner, const std::string& linkText, const SamplePtr& source, bool wait, double songTick = -1);
  // The same from a plugin model's text (songBeat >= 0: its start in beats).
  SamplePtr takeForModelText(const std::string& owner, const std::string& modelText, const SamplePtr& source, bool wait, double songBeat = -1);

  // Tests.
  bool waitIdle(int ms);
  int rendersDone() const;
  int analysesDone() const;
  void reset();  // forgets every owner, take and analysis held in memory (files stay)

 private:
  Service();
  struct State;
  std::shared_ptr<State> st_;
};

// The take a linked audio clip plays in place of its channel's file (null: the file). `raw`: the
// channel's decoded file. Program builds (engine/ClipSource.cpp).
SamplePtr clipTake(const Clip& c, const SamplePtr& raw, bool wait);

// K-477 H5: the song's keys for the takes resolved on this thread while it lives (a program build, an
// offline render): a Scribe model with "key from the song" takes the key where its take starts.
class SongKeysScope {
 public:
  SongKeysScope(std::vector<HarmonySpan> spans, int ppq);
  ~SongKeysScope();
  SongKeysScope(const SongKeysScope&) = delete;
  SongKeysScope& operator=(const SongKeysScope&) = delete;

 private:
  std::vector<HarmonySpan> spans_;
  int ppq_;
  const SongKeysScope* prev_;
  friend struct SongKeysAccess;
};

}  // namespace gl::pitch::link
