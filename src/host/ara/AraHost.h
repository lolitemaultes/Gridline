// Gridline — K-91: ARA 2 hosting core (Celemony ARA SDK 2.3, Apache-2.0; third_party/ara).
//
// ARA ("Audio Random Access") lets a plug-in such as a pitch editor see and render the host's audio
// directly: the host describes its arrangement as an ARA document (a musical context, region
// sequences, audio sources with their samples, audio modifications and playback regions), the plug-in
// reads the sources' samples whenever it likes through the host's audio readers, analyses them, and
// plays the playback regions itself when one of its instances is bound to the document as a playback
// renderer.
//
// This file is format-neutral: a Document wraps one ARA document controller created from an ARA
// factory, which comes from a plug-in instance (host::Backend::araFactory, VST3 or CLAP). The caller
// describes the wanted model as plain data (Model) and Document::sync turns the difference into one
// ARA edit cycle. Instances (Instance) are host::Backend objects bound to the document with roles;
// a playback renderer plays the regions it is given (Instance::setRegions) on the audio thread.
//
// Threads: everything here runs on one thread, the document's "model" thread (the UI thread), except
// Instance::render (audio thread: no allocation, no lock, no I/O) and the audio readers, which plug-ins
// call from their own threads (they read immutable sample data only).
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "../../engine/Sample.h"
#include "../Backend.h"

namespace gl::host::ara {

// ---------------------------------------------------------------- the model, as plain data

struct TempoEntry {  // a point of the tempo map: seconds and quarter notes since the song start
  double seconds = 0, quarters = 0;
  bool operator==(const TempoEntry& o) const { return seconds == o.seconds && quarters == o.quarters; }
};
struct BarSignature {  // a meter from `quarters` on
  int numerator = 4, denominator = 4;
  double quarters = 0;
  bool operator==(const BarSignature& o) const { return numerator == o.numerator && denominator == o.denominator && quarters == o.quarters; }
};
struct KeySignature {  // a key from `quarters` on: root on the circle of fifths (C 0, G 1, F -1), used intervals
  int root = 0;
  std::array<bool, 12> intervals{};
  std::string name;
  double quarters = 0;
  bool operator==(const KeySignature& o) const { return root == o.root && intervals == o.intervals && name == o.name && quarters == o.quarters; }
};
struct ChordEvent {  // a chord from `quarters` on (circle of fifths roots, used intervals)
  int root = 0, bass = 0;
  std::array<bool, 12> intervals{};
  std::string name;
  double quarters = 0;
  bool operator==(const ChordEvent& o) const {
    return root == o.root && bass == o.bass && intervals == o.intervals && name == o.name && quarters == o.quarters;
  }
};
struct MusicalContext {
  std::string name;
  uint32_t color = 0;  // 0xRRGGBB
  std::vector<TempoEntry> tempo;  // at least two entries (ARA's rule); see tempoEntriesValid
  std::vector<BarSignature> bars;  // at least one
  std::vector<KeySignature> keys;  // empty: the song states no key (content not available)
  // The song's chords. Gridline has no chord track yet: hasChords stays false and the content type
  // is reported as not available. Filled by the song's harmony once it exists (makeModel's hook).
  bool hasChords = false;
  std::vector<ChordEvent> chords;
  bool sameTimeline(const MusicalContext& o) const { return tempo == o.tempo && bars == o.bars; }
  bool sameHarmony(const MusicalContext& o) const { return keys == o.keys && hasChords == o.hasChords && chords == o.chords; }
};
struct SequenceDesc {  // an ARA region sequence: a playlist track
  std::string id, name;
  int order = 0;
  uint32_t color = 0;
  bool operator==(const SequenceDesc& o) const { return id == o.id && name == o.name && order == o.order && color == o.color; }
};
struct SourceDesc {  // an ARA audio source: a sample file
  std::string id;  // the persistent id (stable across computers: from the audio's content)
  std::string name;
  SamplePtr sample;  // decoded audio; the plug-in reads it through audio readers
  bool operator==(const SourceDesc& o) const { return id == o.id && name == o.name && sample == o.sample; }
};
struct ModificationDesc {  // an ARA audio modification: one clip's edits
  std::string id;      // persistent id
  std::string source;  // SourceDesc::id
  std::string name;
  std::string cloneOf;  // when created: copy the edits of this modification (a duplicated clip)
};
struct RegionDesc {  // an ARA playback region: one clip on the timeline
  std::string id;
  std::string modification, sequence;
  double playStart = 0, playDuration = 0;  // song seconds
  double modStart = 0, modDuration = 0;    // seconds of the audio modification (= of the source)
  bool timestretch = false;                // the region's two durations differ and the plug-in may stretch
  std::string name;
  uint32_t color = 0;
  bool sameProperties(const RegionDesc& o) const {
    return playStart == o.playStart && playDuration == o.playDuration && modStart == o.modStart && modDuration == o.modDuration &&
           timestretch == o.timestretch && sequence == o.sequence && name == o.name && color == o.color;
  }
};
struct Model {
  std::string documentName;
  MusicalContext context;
  std::vector<SequenceDesc> sequences;
  std::vector<SourceDesc> sources;
  std::vector<ModificationDesc> modifications;
  std::vector<RegionDesc> regions;
};
// ARA requires a tempo map of at least two entries with rising positions.
bool tempoEntriesValid(const std::vector<TempoEntry>& t);

// ---------------------------------------------------------------- factories

// What an ARA factory says about itself.
struct FactoryInfo {
  std::string factoryId, plugInName, manufacturer, version, informationUrl;
  std::string documentArchiveId;
  std::vector<std::string> compatibleArchiveIds;
  int lowestGeneration = 0, highestGeneration = 0;
  int usedGeneration = 0;  // the generation Gridline runs it with
  bool timestretch = false, timestretchReflectingTempo = false, contentBasedFades = false;
  bool storesAudioFileChunks = false;
  std::vector<int> analyzableContentTypes;  // ARAContentType values
};
FactoryInfo describeFactory(const void* araFactory);
// How many API misuses plug-ins reported through ARA's assert hook (tests require none) and the last one.
int assertCount();
std::string lastAssert();
void resetAssertCount();

// ---------------------------------------------------------------- the document

// The playback state a renderer is given for one block (audio thread).
struct RenderClock {
  double songSeconds = 0;  // where the block starts in the song (tempo map seconds)
  bool playing = false;
  double tempo = 120, quarters = 0, barQuarters = 0;
  int tsNum = 4, tsDen = 4;
  bool offline = false;
};

class Document;

// One plug-in instance bound to a document.
class Instance {
 public:
  enum Role : uint32_t { kPlaybackRenderer = 1, kEditorRenderer = 2, kEditorView = 4 };
  ~Instance();
  Instance(const Instance&) = delete;
  Instance& operator=(const Instance&) = delete;
  Backend* backend() { return backend_.get(); }
  uint32_t roles() const { return roles_; }
  // Prepares (activates) the instance for playback; UI thread.
  bool prepare(double sampleRate, int maxBlock);
  // The regions this instance plays (playback renderer) and previews (editor renderer), by RegionDesc::id.
  // A change deactivates the instance around it (ARA's rule) and prepares it again. UI thread.
  bool setRegions(const std::vector<std::string>& regionIds);
  const std::vector<std::string>& regions() const { return regions_; }
  // Tells the plug-in's editor which regions are selected (editor view role). UI thread.
  void notifySelection(const std::vector<std::string>& regionIds);
  // Audio thread: renders n <= maxBlock frames of the regions at `clock`, added into L / R (R may be
  // null for mono). Silent (and false) while the instance is being reconfigured or not prepared.
  bool render(int n, const RenderClock& clock, float* L, float* R);
  int latency() const { return backend_ ? backend_->latency() : 0; }

 private:
  friend class Document;
  Instance() = default;
  Document* doc_ = nullptr;
  std::unique_ptr<Backend> backend_;
  const void* extension_ = nullptr;  // const ARAPlugInExtensionInstance*
  uint32_t roles_ = 0;
  std::vector<std::string> regions_;
  double sampleRate_ = 0;
  int maxBlock_ = 0;
  std::atomic<bool> enabled_{false}, busy_{false};
  int64_t continuous_ = 0;
  bool wasPlaying_ = false;   // audio thread
  double nextSeconds_ = -1;   // where the next block continues without a jump (audio thread)
};

// Plug-in content read back from a source (analysis results).
struct NoteContent {
  float frequency = 0, volume = 0;
  int pitch = 0;
  double start = 0, attack = 0, duration = 0, signal = 0;  // seconds of the source
};

class Document {
 public:
  // `factory`: a const ARAFactory* (from Backend::araFactory). Initialises ARA for that factory when this
  // is its first document. nullptr + err when the plug-in cannot be hosted (too old an API, refused).
  static std::unique_ptr<Document> create(const void* factory, const std::string& name, std::string* err);
  ~Document();
  Document(const Document&) = delete;
  Document& operator=(const Document&) = delete;

  const FactoryInfo& factory() const { return info_; }
  const void* araFactory() const { return factory_; }

  // Brings the ARA graph to `m` in one edit cycle (creations, property updates, removals; content
  // updates for a changed tempo map, meter or key). Objects are matched by their ids. False when an
  // object could not be created (the rest is still synced). UI thread.
  bool sync(const Model& m);
  const Model& model() const { return model_; }

  // Archives. store: the document's state for the project file (partial persistence where the plug-in
  // supports ARA 2.0 final, else the whole document). restore: builds `m` and hands the archive to the
  // plug-in, which takes back the state of every audio source and modification with a matching
  // persistent id. Both UI thread.
  bool store(std::string& bytes);
  bool restore(const std::string& bytes, const Model& m, std::string* err = nullptr);
  // The plug-in said its private state changed since the last store (ARA 2.3 notifyDocumentDataChanged,
  // or any content change before 2.3).
  bool dataChanged() const { return dataChanged_; }

  // Binds a fresh plug-in instance (created, not prepared) with the given Instance::Role flags.
  std::unique_ptr<Instance> bind(std::unique_ptr<Backend> b, uint32_t roles, std::string* err);

  // Once per UI frame: lets the plug-in send its model update notifications (analysis progress,
  // content changes, document data changes).
  void idle();

  // Analysis.
  struct SourceStatus {
    bool known = false;
    bool analysing = false;
    float progress = 0;  // 0..1 while analysing
    bool contentChanged = false;
  };
  SourceStatus sourceStatus(const std::string& sourceId) const;
  // True while the plug-in still analyses `contentType` (an ARAContentType) of the source.
  bool analysisIncomplete(const std::string& sourceId, int contentType);
  void requestAnalysis(const std::string& sourceId, const std::vector<int>& contentTypes);
  // Notes the plug-in detected in a source (empty when it offers none).
  bool noteContentAvailable(const std::string& sourceId);
  std::vector<NoteContent> notes(const std::string& sourceId);
  // K-465: any content the plug-in offers (ARAContentType `type`: notes, tempo, bars, key signatures,
  // sheet chords, tuning) of a source, a modification or a playback region, through its content readers.
  enum class Scope { Source, Modification, Region };
  struct Content {
    bool available = false;
    int grade = 0;  // ARAContentGrade (0 initial, 1 detected, 2 adjusted, 3 approved)
    std::vector<NoteContent> notes;
    std::vector<TempoEntry> tempo;
    std::vector<BarSignature> bars;
    std::vector<KeySignature> keys;
    std::vector<ChordEvent> chords;
    float concertA = 0;  // tuning
  };
  Content content(Scope scope, const std::string& id, int type);
  // K-465: sample frames the plug-in has read of a source through the host's audio readers (-1: no such
  // source), and the content readers it made of the musical context (by ARAContentType).
  int64_t framesRead(const std::string& sourceId) const;
  int contextReads(int type) const;
  // K-465: the model update notifications the plug-in sent so far.
  struct Notifications {
    int analysisProgress = 0, sourceContent = 0, modificationContent = 0, regionContent = 0, documentData = 0;
  };
  Notifications notifications() const;
  // A modification still plays its source unchanged (ARA 2.2; true when the plug-in cannot tell).
  bool modificationPreservesSource(const std::string& modificationId);
  // K-102: the musical context's sheet chords exactly as a plug-in reads them through the host's content
  // access (availability, a content reader, its events); `available` false when the host states none.
  std::vector<ChordEvent> hostChords(bool* available = nullptr);

  // Calls the plug-in made back into the host while editing: requests to start / stop / move playback.
  struct PlaybackRequest {
    enum Kind { Start, Stop, Position, Cycle, EnableCycle } kind = Start;
    double a = 0, b = 0;
  };
  std::vector<PlaybackRequest> takePlaybackRequests();

  // Implementation objects (ARA host refs point at these).
  struct Impl;

 private:
  Document() = default;
  friend class Instance;
  std::unique_ptr<Impl> impl_;
  const void* factory_ = nullptr;
  FactoryInfo info_;
  Model model_;
  bool dataChanged_ = false;
};

}  // namespace gl::host::ara
