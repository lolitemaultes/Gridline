// Gridline — K-91: ARA 2 hosting core (see AraHost.h). Gridline's own code over the Celemony ARA SDK's
// host dispatch (third_party/ara/ARA_Library/Dispatch, Apache-2.0).
#include "AraHost.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>
#include <thread>
#include "AraSdk.h"
#include "ARA_Library/Dispatch/ARAHostDispatch.h"

namespace gl::host::ara {

using namespace ::ARA;
using namespace ::ARA::Host;

bool tempoEntriesValid(const std::vector<TempoEntry>& t) {
  if (t.size() < 2) return false;
  for (size_t i = 1; i < t.size(); ++i)
    if (!(t[i].seconds > t[i - 1].seconds) || !(t[i].quarters > t[i - 1].quarters)) return false;
  return true;
}

// ---------------------------------------------------------------- asserts

namespace {

std::atomic<int> gAsserts{0};
std::mutex gAssertLock;
std::string gLastAssert;

void ARA_CALL onAssert(ARAAssertCategory category, const void* arg, const char* diagnosis) {
  (void)arg;
  ++gAsserts;
  const char* kind = category == kARAAssertInvalidArgument ? "invalid argument"
                     : category == kARAAssertInvalidState  ? "invalid state"
                     : category == kARAAssertInvalidThread ? "invalid thread"
                                                           : "unspecified";
  std::lock_guard<std::mutex> g(gAssertLock);
  gLastAssert = std::string(kind) + ": " + (diagnosis ? diagnosis : "");
  std::fprintf(stderr, "[ara] the plug-in reported an API problem (%s)\n", gLastAssert.c_str());
}
ARAAssertFunction gAssertFunction = &onAssert;

// Factories initialised in this process, with how many documents use them.
struct FactoryUse {
  int documents = 0;
  ARAAPIGeneration generation = 0;
};
std::map<const ARAFactory*, FactoryUse>& factoryUses() {
  static auto* m = new std::map<const ARAFactory*, FactoryUse>;  // never destroyed: plug-ins outlive statics
  return *m;
}

std::string str(const char* s) { return s ? std::string(s) : std::string(); }

// The highest generation both sides speak, at least 2.0 final (roles, partial persistence).
ARAAPIGeneration pickGeneration(const ARAFactory* f) {
  const ARAAPIGeneration ours = kARAAPIGeneration_2_3_Final;
  const ARAAPIGeneration g = std::min<ARAAPIGeneration>(ours, f->highestSupportedApiGeneration);
  return g >= kARAAPIGeneration_2_0_Final && g >= f->lowestSupportedApiGeneration ? g : 0;
}

}  // namespace

int assertCount() { return gAsserts.load(); }
std::string lastAssert() {
  std::lock_guard<std::mutex> g(gAssertLock);
  return gLastAssert;
}
void resetAssertCount() {
  gAsserts.store(0);
  std::lock_guard<std::mutex> g(gAssertLock);
  gLastAssert.clear();
}

FactoryInfo describeFactory(const void* p) {
  FactoryInfo i;
  const auto* f = static_cast<const ARAFactory*>(p);
  if (!f) return i;
  i.factoryId = str(f->factoryID);
  i.plugInName = str(f->plugInName);
  i.manufacturer = str(f->manufacturerName);
  i.version = str(f->version);
  i.informationUrl = str(f->informationURL);
  i.documentArchiveId = str(f->documentArchiveID);
  for (ARASize k = 0; k < f->compatibleDocumentArchiveIDsCount; ++k) i.compatibleArchiveIds.push_back(str(f->compatibleDocumentArchiveIDs[k]));
  i.lowestGeneration = static_cast<int>(f->lowestSupportedApiGeneration);
  i.highestGeneration = static_cast<int>(f->highestSupportedApiGeneration);
  for (ARASize k = 0; k < f->analyzeableContentTypesCount; ++k) i.analyzableContentTypes.push_back(static_cast<int>(f->analyzeableContentTypes[k]));
  i.timestretch = (f->supportedPlaybackTransformationFlags & kARAPlaybackTransformationTimestretch) != 0;
  i.timestretchReflectingTempo = (f->supportedPlaybackTransformationFlags & kARAPlaybackTransformationTimestretchReflectingTempo) != 0;
  i.contentBasedFades = (f->supportedPlaybackTransformationFlags & kARAPlaybackTransformationContentBasedFades) != 0;
  if (f->structSize > offsetof(ARAFactory, supportsStoringAudioFileChunks)) i.storesAudioFileChunks = f->supportsStoringAudioFileChunks != kARAFalse;
  return i;
}

// ---------------------------------------------------------------- implementation objects

namespace {

ARAColor toColor(uint32_t rgb) {
  return ARAColor{((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f};
}

struct ContextObj {
  ARAMusicalContextRef ref = nullptr;
  ARAColor color{};
};
struct SequenceObj {
  SequenceDesc desc;
  ARARegionSequenceRef ref = nullptr;
  ARAColor color{};
};
struct SourceObj {
  SourceDesc desc;
  ARAAudioSourceRef ref = nullptr;
  int channels = 0;
  std::shared_ptr<std::atomic<int64_t>> framesRead = std::make_shared<std::atomic<int64_t>>(0);  // K-465: what the plug-in read
};
struct ModificationObj {
  ModificationDesc desc;
  ARAAudioModificationRef ref = nullptr;
};
struct RegionObj {
  RegionDesc desc;
  ARAPlaybackRegionRef ref = nullptr;
  ARAColor color{};
};

// An audio reader over one source's immutable samples (plug-ins call it from any thread).
struct Reader {
  SamplePtr sample;
  int channels = 1;
  bool use64 = false;
  std::shared_ptr<std::atomic<int64_t>> framesRead;
};

// A host content reader: a snapshot of events.
struct ContentSnapshot {
  ARAContentType type = kARAContentTypeTempoEntries;
  std::vector<ARAContentTempoEntry> tempo;
  std::vector<ARAContentBarSignature> bars;
  std::vector<ARAContentKeySignature> keys;
  std::vector<ARAContentChord> chords;
  std::vector<std::string> names;  // storage of the names the events point at
};

// Archive reader / writer.
struct ArchiveIn {
  const std::string* bytes = nullptr;
  std::string archiveId;
};
struct ArchiveOut {
  std::string* bytes = nullptr;
};

}  // namespace

struct Document::Impl final : public AudioAccessControllerInterface,
                              public ArchivingControllerInterface,
                              public ContentAccessControllerInterface,
                              public ModelUpdateControllerInterface,
                              public PlaybackControllerInterface {
  Document* owner = nullptr;
  const ARAFactory* factory = nullptr;
  DocumentControllerHostInstance hostInstance;
  std::unique_ptr<DocumentController> dc;
  ARAAPIGeneration generation = 0;
  ContextObj context;
  MusicalContext contextDesc;
  std::map<std::string, std::unique_ptr<SequenceObj>> sequences;
  std::map<std::string, std::unique_ptr<SourceObj>> sources;
  std::map<std::string, std::unique_ptr<ModificationObj>> modifications;
  std::map<std::string, std::unique_ptr<RegionObj>> regions;
  std::map<const SourceObj*, Document::SourceStatus> status;
  std::vector<Document::PlaybackRequest> requests;
  std::vector<Instance*> instances;
  bool editing = false;
  std::map<int, int> contextReads;
  Document::Notifications counts;  // K-465  // K-465: content readers the plug-in made of the musical context, by type

  Impl() : hostInstance(this, this, this, this, this) {}

  // ---- audio access (any thread for reads) ----
  ARAAudioReaderHostRef createAudioReaderForSource(ARAAudioSourceHostRef src, bool use64BitSamples) noexcept override {
    const auto* s = reinterpret_cast<const SourceObj*>(src);
    if (!s || !s->desc.sample) return nullptr;
    auto* r = new Reader;
    r->sample = s->desc.sample;
    r->channels = s->channels;
    r->use64 = use64BitSamples;
    r->framesRead = s->framesRead;
    return reinterpret_cast<ARAAudioReaderHostRef>(r);
  }
  bool readAudioSamples(ARAAudioReaderHostRef ref, ARASamplePosition pos, ARASampleCount count, void* const buffers[]) noexcept override {
    const auto* r = reinterpret_cast<const Reader*>(ref);
    if (!r || !r->sample || count < 0) return false;
    const Sample& s = *r->sample;
    const int64_t frames = static_cast<int64_t>(s.frames());
    if (r->framesRead) r->framesRead->fetch_add(count, std::memory_order_relaxed);
    for (int c = 0; c < r->channels; ++c) {
      const float* src = c == 0 ? s.left.data() : s.right.data();
      for (ARASampleCount i = 0; i < count; ++i) {
        const int64_t k = pos + i;
        const float v = k >= 0 && k < frames ? src[k] : 0.0f;  // outside the source: silence (ARA's rule)
        if (r->use64)
          static_cast<double*>(buffers[c])[i] = v;
        else
          static_cast<float*>(buffers[c])[i] = v;
      }
    }
    return true;
  }
  void destroyAudioReader(ARAAudioReaderHostRef ref) noexcept override { delete reinterpret_cast<Reader*>(ref); }

  // ---- archiving ----
  ARASize getArchiveSize(ARAArchiveReaderHostRef ref) noexcept override {
    const auto* a = reinterpret_cast<const ArchiveIn*>(ref);
    return a && a->bytes ? a->bytes->size() : 0;
  }
  bool readBytesFromArchive(ARAArchiveReaderHostRef ref, ARASize position, ARASize length, ARAByte buffer[]) noexcept override {
    const auto* a = reinterpret_cast<const ArchiveIn*>(ref);
    if (!a || !a->bytes || position > a->bytes->size() || length > a->bytes->size() - position) return false;
    std::memcpy(buffer, a->bytes->data() + position, length);
    return true;
  }
  bool writeBytesToArchive(ARAArchiveWriterHostRef ref, ARASize position, ARASize length, const ARAByte buffer[]) noexcept override {
    auto* a = reinterpret_cast<ArchiveOut*>(ref);
    if (!a || !a->bytes) return false;
    try {
      if (a->bytes->size() < position + length) a->bytes->resize(position + length);
      std::memcpy(&(*a->bytes)[position], buffer, length);
    } catch (...) {
      return false;
    }
    return true;
  }
  void notifyDocumentArchivingProgress(float) noexcept override {}
  void notifyDocumentUnarchivingProgress(float) noexcept override {}
  ARAPersistentID getDocumentArchiveID(ARAArchiveReaderHostRef ref) noexcept override {
    const auto* a = reinterpret_cast<const ArchiveIn*>(ref);
    return a && !a->archiveId.empty() ? a->archiveId.c_str() : (factory ? factory->documentArchiveID : nullptr);
  }

  // ---- content access: the musical context's timeline and harmony ----
  bool hasContextContent(ARAContentType type) const {
    switch (type) {
      case kARAContentTypeTempoEntries: return tempoEntriesValid(contextDesc.tempo);
      case kARAContentTypeBarSignatures: return !contextDesc.bars.empty();
      case kARAContentTypeKeySignatures: return !contextDesc.keys.empty();
      case kARAContentTypeSheetChords: return contextDesc.hasChords;
      default: return false;
    }
  }
  bool isMusicalContextContentAvailable(ARAMusicalContextHostRef, ARAContentType type) noexcept override { return hasContextContent(type); }
  ARAContentGrade getMusicalContextContentGrade(ARAMusicalContextHostRef, ARAContentType) noexcept override {
    return kARAContentGradeAdjusted;  // the song's own timeline: set by the person, not detected
  }
  ARAContentReaderHostRef createMusicalContextContentReader(ARAMusicalContextHostRef, ARAContentType type,
                                                            const ARAContentTimeRange* range) noexcept override {
    if (!hasContextContent(type)) return nullptr;
    ++contextReads[static_cast<int>(type)];
    auto* c = new ContentSnapshot;
    c->type = type;
    auto inRange = [&](double quarters) {  // range is in seconds: convert through the tempo map
      if (!range) return true;
      const double sec = secondsAtQuarter(quarters);
      return sec >= range->start - 1e-9 && sec < range->start + range->duration + 1e-9;
    };
    if (type == kARAContentTypeTempoEntries) {
      for (const auto& t : contextDesc.tempo) c->tempo.push_back(ARAContentTempoEntry{t.seconds, t.quarters});  // whole map (ARA wants it bracketing)
    } else if (type == kARAContentTypeBarSignatures) {
      for (size_t i = 0; i < contextDesc.bars.size(); ++i) {
        const auto& b = contextDesc.bars[i];
        // ARA's rule: the signature in effect at the range start comes first, so keep the last one before it.
        const bool keep = !range || inRange(b.quarters) || i + 1 == contextDesc.bars.size() || !inRange(contextDesc.bars[i + 1].quarters) ||
                          secondsAtQuarter(contextDesc.bars[i + 1].quarters) > range->start;
        if (keep) c->bars.push_back(ARAContentBarSignature{b.numerator, b.denominator, b.quarters});
      }
    } else if (type == kARAContentTypeKeySignatures) {
      c->names.reserve(contextDesc.keys.size());
      for (const auto& k : contextDesc.keys) {
        ARAContentKeySignature e{};
        e.root = k.root;
        for (int i = 0; i < 12; ++i) e.intervals[i] = k.intervals[static_cast<size_t>(i)] ? kARAKeySignatureIntervalUsed : kARAKeySignatureIntervalUnused;
        c->names.push_back(k.name);
        e.position = k.quarters;
        c->keys.push_back(e);
      }
      for (size_t i = 0; i < c->keys.size(); ++i) c->keys[i].name = c->names[i].empty() ? nullptr : c->names[i].c_str();
    } else if (type == kARAContentTypeSheetChords) {
      c->names.reserve(contextDesc.chords.size());
      for (const auto& k : contextDesc.chords) {
        ARAContentChord e{};
        e.root = k.root;
        e.bass = k.bass;
        for (int i = 0; i < 12; ++i) e.intervals[i] = k.intervals[static_cast<size_t>(i)] ? kARAChordIntervalUsed : kARAChordIntervalUnused;
        c->names.push_back(k.name);
        e.position = k.quarters;
        c->chords.push_back(e);
      }
      for (size_t i = 0; i < c->chords.size(); ++i) c->chords[i].name = c->names[i].empty() ? nullptr : c->names[i].c_str();
    }
    return reinterpret_cast<ARAContentReaderHostRef>(c);
  }
  double secondsAtQuarter(double q) const {
    const auto& t = contextDesc.tempo;
    if (t.size() < 2) return q * 0.5;
    size_t i = 1;
    while (i + 1 < t.size() && t[i].quarters < q) ++i;
    const auto& a = t[i - 1];
    const auto& b = t[i];
    return a.seconds + (q - a.quarters) * (b.seconds - a.seconds) / (b.quarters - a.quarters);
  }
  bool isAudioSourceContentAvailable(ARAAudioSourceHostRef, ARAContentType) noexcept override { return false; }
  ARAContentGrade getAudioSourceContentGrade(ARAAudioSourceHostRef, ARAContentType) noexcept override { return kARAContentGradeInitial; }
  ARAContentReaderHostRef createAudioSourceContentReader(ARAAudioSourceHostRef, ARAContentType, const ARAContentTimeRange*) noexcept override {
    return nullptr;
  }
  ARAInt32 getContentReaderEventCount(ARAContentReaderHostRef ref) noexcept override {
    const auto* c = reinterpret_cast<const ContentSnapshot*>(ref);
    if (!c) return 0;
    switch (c->type) {
      case kARAContentTypeTempoEntries: return static_cast<ARAInt32>(c->tempo.size());
      case kARAContentTypeBarSignatures: return static_cast<ARAInt32>(c->bars.size());
      case kARAContentTypeKeySignatures: return static_cast<ARAInt32>(c->keys.size());
      case kARAContentTypeSheetChords: return static_cast<ARAInt32>(c->chords.size());
      default: return 0;
    }
  }
  const void* getContentReaderDataForEvent(ARAContentReaderHostRef ref, ARAInt32 i) noexcept override {
    const auto* c = reinterpret_cast<const ContentSnapshot*>(ref);
    if (!c || i < 0) return nullptr;
    const auto k = static_cast<size_t>(i);
    switch (c->type) {
      case kARAContentTypeTempoEntries: return k < c->tempo.size() ? &c->tempo[k] : nullptr;
      case kARAContentTypeBarSignatures: return k < c->bars.size() ? &c->bars[k] : nullptr;
      case kARAContentTypeKeySignatures: return k < c->keys.size() ? &c->keys[k] : nullptr;
      case kARAContentTypeSheetChords: return k < c->chords.size() ? &c->chords[k] : nullptr;
      default: return nullptr;
    }
  }
  void destroyContentReader(ARAContentReaderHostRef ref) noexcept override { delete reinterpret_cast<ContentSnapshot*>(ref); }

  // ---- model updates (arrive during notifyModelUpdates, on the model thread) ----
  void notifyAudioSourceAnalysisProgress(ARAAudioSourceHostRef src, ARAAnalysisProgressState state, float value) noexcept override {
    ++counts.analysisProgress;
    auto& st = status[reinterpret_cast<const SourceObj*>(src)];
    st.known = true;
    st.analysing = state != kARAAnalysisProgressCompleted;
    st.progress = state == kARAAnalysisProgressCompleted ? 1.0f : std::max(0.0f, std::min(1.0f, value));
  }
  void notifyAudioSourceContentChanged(ARAAudioSourceHostRef src, const ARAContentTimeRange*, ContentUpdateScopes) noexcept override {
    ++counts.sourceContent;
    status[reinterpret_cast<const SourceObj*>(src)].contentChanged = true;
    // K-465: a source's content (its analysis included) is archived state at every API generation (ARA's
    // rule: "plug-ins must send this notification reliably to avoid data loss"); notifyDocumentDataChanged
    // (2.3) covers only the document's own data, not that of sources and modifications.
    owner->dataChanged_ = true;
  }
  void notifyAudioModificationContentChanged(ARAAudioModificationHostRef, const ARAContentTimeRange*, ContentUpdateScopes) noexcept override {
    ++counts.modificationContent;
    owner->dataChanged_ = true;  // K-465: the plug-in's edits of a clip, at every generation (Melodyne 5 sends nothing else)
  }
  void notifyPlaybackRegionContentChanged(ARAPlaybackRegionHostRef, const ARAContentTimeRange*, ContentUpdateScopes) noexcept override {
    ++counts.regionContent;
  }
  void notifyDocumentDataChanged() noexcept override {
    ++counts.documentData;
    owner->dataChanged_ = true;
  }

  // ---- playback requests from the plug-in's editor ----
  void requestStartPlayback() noexcept override { requests.push_back({Document::PlaybackRequest::Start, 0, 0}); }
  void requestStopPlayback() noexcept override { requests.push_back({Document::PlaybackRequest::Stop, 0, 0}); }
  void requestSetPlaybackPosition(ARATimePosition t) noexcept override { requests.push_back({Document::PlaybackRequest::Position, t, 0}); }
  void requestSetCycleRange(ARATimePosition s, ARATimeDuration d) noexcept override { requests.push_back({Document::PlaybackRequest::Cycle, s, d}); }
  void requestEnableCycle(bool on) noexcept override { requests.push_back({Document::PlaybackRequest::EnableCycle, on ? 1.0 : 0.0, 0}); }

  // ---- model building ----
  void fillContext(ARAMusicalContextProperties& p, const MusicalContext& c) {
    p = ARAMusicalContextProperties{};
    p.structSize = sizeof p;
    p.name = c.name.empty() ? nullptr : c.name.c_str();
    p.orderIndex = 0;
    context.color = toColor(c.color);
    p.color = &context.color;
  }
  void fillSequence(ARARegionSequenceProperties& p, SequenceObj& s) {
    p = ARARegionSequenceProperties{};
    p.structSize = sizeof p;
    p.name = s.desc.name.empty() ? nullptr : s.desc.name.c_str();
    p.orderIndex = s.desc.order;
    p.musicalContextRef = context.ref;
    s.color = toColor(s.desc.color);
    p.color = &s.color;
  }
  static void fillSource(ARAAudioSourceProperties& p, const SourceObj& s) {
    p = ARAAudioSourceProperties{};
    p.structSize = sizeof p;
    p.name = s.desc.name.empty() ? nullptr : s.desc.name.c_str();
    p.persistentID = s.desc.id.c_str();
    p.sampleCount = s.desc.sample ? static_cast<ARASampleCount>(s.desc.sample->frames()) : 0;
    p.sampleRate = s.desc.sample ? s.desc.sample->sampleRate : 44100.0;
    p.channelCount = s.channels;
    p.merits64BitSamples = kARAFalse;
    p.channelArrangementDataType = kARAChannelArrangementUndefined;  // mono / stereo need none
    p.channelArrangement = nullptr;
  }
  static void fillModification(ARAAudioModificationProperties& p, const ModificationObj& m) {
    p = ARAAudioModificationProperties{};
    p.structSize = sizeof p;
    p.name = m.desc.name.empty() ? nullptr : m.desc.name.c_str();
    p.persistentID = m.desc.id.c_str();
  }
  void fillRegion(ARAPlaybackRegionProperties& p, RegionObj& r) {
    p = ARAPlaybackRegionProperties{};
    p.structSize = sizeof p;
    p.transformationFlags = r.desc.timestretch ? kARAPlaybackTransformationTimestretch : kARAPlaybackTransformationNoChanges;
    p.startInModificationTime = r.desc.modStart;
    p.durationInModificationTime = r.desc.modDuration;
    p.startInPlaybackTime = r.desc.playStart;
    p.durationInPlaybackTime = r.desc.playDuration;
    p.musicalContextRef = context.ref;
    auto it = sequences.find(r.desc.sequence);
    p.regionSequenceRef = it != sequences.end() ? it->second->ref : nullptr;
    p.name = r.desc.name.empty() ? nullptr : r.desc.name.c_str();
    r.color = toColor(r.desc.color);
    p.color = &r.color;
  }
  void begin() {
    if (!editing) dc->beginEditing();
    editing = true;
  }
  void end() {
    if (editing) dc->endEditing();
    editing = false;
  }
};

// ---------------------------------------------------------------- Document

std::unique_ptr<Document> Document::create(const void* factoryPtr, const std::string& name, std::string* err) {
  auto fail = [&](const std::string& m) {
    if (err) *err = m;
    return std::unique_ptr<Document>();
  };
  const auto* f = static_cast<const ARAFactory*>(factoryPtr);
  if (!f || f->structSize < kARAFactoryMinSize) return fail("the plug-in has no usable ARA factory");
  const ARAAPIGeneration g = pickGeneration(f);
  if (!g) return fail("the plug-in speaks ARA " + std::to_string(f->highestSupportedApiGeneration) + ", Gridline needs ARA 2.0 or newer");
  auto& use = factoryUses()[f];
  if (use.documents == 0) {
    ARAInterfaceConfiguration cfg{};
    cfg.structSize = sizeof cfg;
    cfg.desiredApiGeneration = g;
    cfg.assertFunctionAddress = &gAssertFunction;
    f->initializeARAWithConfiguration(&cfg);
    use.generation = g;
  }
  std::unique_ptr<Document> d(new Document);
  d->factory_ = f;
  d->info_ = describeFactory(f);
  d->info_.usedGeneration = static_cast<int>(use.generation);
  d->impl_ = std::make_unique<Impl>();
  d->impl_->owner = d.get();
  d->impl_->factory = f;
  d->impl_->generation = use.generation;
  d->model_.documentName = name;
  ARADocumentProperties props{};
  props.structSize = sizeof props;
  props.name = name.empty() ? nullptr : name.c_str();
  const ARADocumentControllerInstance* inst = f->createDocumentControllerWithDocument(&d->impl_->hostInstance, &props);
  if (!inst) {
    if (use.documents == 0) {
      f->uninitializeARA();
      factoryUses().erase(f);
    }
    return fail("the plug-in refused to create an ARA document");
  }
  ++use.documents;
  d->impl_->dc = std::make_unique<DocumentController>(inst);
  return d;
}

Document::~Document() {
  if (!impl_ || !impl_->dc) return;
  Impl& m = *impl_;
  // Instances first (their renderers reference regions), then the graph, then the controller.
  for (Instance* i : m.instances) {
    if (!i->regions_.empty()) i->setRegions({});
    i->doc_ = nullptr;
  }
  m.instances.clear();
  m.begin();
  for (auto& [id, r] : m.regions) m.dc->destroyPlaybackRegion(r->ref);
  for (auto& [id, x] : m.modifications) m.dc->destroyAudioModification(x->ref);
  for (auto& [id, s] : m.sources) {
    m.dc->enableAudioSourceSamplesAccess(s->ref, false);
    m.dc->destroyAudioSource(s->ref);
  }
  for (auto& [id, s] : m.sequences) m.dc->destroyRegionSequence(s->ref);
  if (m.context.ref) m.dc->destroyMusicalContext(m.context.ref);
  m.end();
  m.dc->destroyDocumentController();
  m.dc.reset();
  const auto* f = static_cast<const ARAFactory*>(factory_);
  auto it = factoryUses().find(f);
  if (it != factoryUses().end() && --it->second.documents <= 0) {
    f->uninitializeARA();
    factoryUses().erase(it);
  }
}

bool Document::sync(const Model& want) {
  Impl& m = *impl_;
  bool ok = true;
  // What changes, before the edit cycle starts (no cycle at all when nothing does).
  std::set<std::string> wantSeq, wantSrc, wantMod, wantReg;
  for (const auto& s : want.sequences) wantSeq.insert(s.id);
  for (const auto& s : want.sources) wantSrc.insert(s.id);
  for (const auto& s : want.modifications) wantMod.insert(s.id);
  for (const auto& s : want.regions) wantReg.insert(s.id);
  const bool contextChanged = !m.context.ref || !m.contextDesc.sameTimeline(want.context) || !m.contextDesc.sameHarmony(want.context) ||
                              m.contextDesc.name != want.context.name || m.contextDesc.color != want.context.color;
  bool any = contextChanged || want.documentName != model_.documentName;
  for (const auto& [id, o] : m.sequences) any = any || !wantSeq.count(id);
  for (const auto& [id, o] : m.sources) any = any || !wantSrc.count(id);
  for (const auto& [id, o] : m.modifications) any = any || !wantMod.count(id);
  for (const auto& [id, o] : m.regions) any = any || !wantReg.count(id);
  for (const auto& s : want.sequences) {
    auto it = m.sequences.find(s.id);
    any = any || it == m.sequences.end() || !(it->second->desc == s);
  }
  for (const auto& s : want.sources) {
    auto it = m.sources.find(s.id);
    any = any || it == m.sources.end() || !(it->second->desc == s);
  }
  for (const auto& s : want.modifications) {
    auto it = m.modifications.find(s.id);
    any = any || it == m.modifications.end() || it->second->desc.name != s.name;
  }
  for (const auto& r : want.regions) {
    auto it = m.regions.find(r.id);
    any = any || it == m.regions.end() || !it->second->desc.sameProperties(r) || it->second->desc.modification != r.modification;
  }
  if (!any) return true;

  // What goes: sources not wanted or whose audio changed, modifications not wanted or moved to another
  // source (or whose source goes), regions not wanted or moved to another modification (or whose
  // modification goes).
  std::set<std::string> goneSrc, goneMod, goneReg;
  for (const auto& [id, o] : m.sources) {
    const SourceDesc* w = nullptr;
    for (const auto& x : want.sources)
      if (x.id == id) w = &x;
    if (!w || w->sample != o->desc.sample) goneSrc.insert(id);
  }
  for (const auto& [id, o] : m.modifications) {
    const ModificationDesc* w = nullptr;
    for (const auto& x : want.modifications)
      if (x.id == id) w = &x;
    if (!w || w->source != o->desc.source || goneSrc.count(o->desc.source)) goneMod.insert(id);
  }
  for (const auto& [id, o] : m.regions) {
    const RegionDesc* w = nullptr;
    for (const auto& x : want.regions)
      if (x.id == id) w = &x;
    if (!w || w->modification != o->desc.modification || goneMod.count(o->desc.modification)) goneReg.insert(id);
  }
  // Renderers let go of the regions that go first (outside the edit cycle, while not rendering).
  if (!goneReg.empty() && !m.editing)
    for (Instance* i : m.instances) {
      std::vector<std::string> keep;
      for (const auto& x : i->regions_)
        if (!goneReg.count(x)) keep.push_back(x);
      if (keep.size() != i->regions_.size()) i->setRegions(keep);
    }
  const bool wasEditing = m.editing;
  m.begin();
  if (want.documentName != model_.documentName) {
    ARADocumentProperties p{};
    p.structSize = sizeof p;
    p.name = want.documentName.empty() ? nullptr : want.documentName.c_str();
    m.dc->updateDocumentProperties(&p);
  }
  for (const auto& id : goneReg) {
    m.dc->destroyPlaybackRegion(m.regions[id]->ref);
    m.regions.erase(id);
  }
  for (const auto& id : goneMod) {
    m.dc->destroyAudioModification(m.modifications[id]->ref);
    m.modifications.erase(id);
  }
  for (const auto& id : goneSrc) {
    auto& o = m.sources[id];
    m.dc->enableAudioSourceSamplesAccess(o->ref, false);
    m.dc->destroyAudioSource(o->ref);
    m.status.erase(o.get());
    m.sources.erase(id);
  }
  // The musical context (one per document: the song).
  if (!m.context.ref) {
    m.contextDesc = want.context;
    ARAMusicalContextProperties p;
    m.fillContext(p, want.context);
    m.context.ref = m.dc->createMusicalContext(reinterpret_cast<ARAMusicalContextHostRef>(&m.context), &p);
    if (!m.context.ref) ok = false;
  } else if (contextChanged) {
    const bool timeline = !m.contextDesc.sameTimeline(want.context), harmony = !m.contextDesc.sameHarmony(want.context);
    const bool props = m.contextDesc.name != want.context.name || m.contextDesc.color != want.context.color;
    m.contextDesc = want.context;
    if (props) {
      ARAMusicalContextProperties p;
      m.fillContext(p, want.context);
      m.dc->updateMusicalContextProperties(m.context.ref, &p);
    }
    if (timeline || harmony) {
      ContentUpdateScopes scopes = ContentUpdateScopes::nothingIsAffected();
      if (timeline) scopes += ContentUpdateScopes::timelineIsAffected();
      if (harmony) scopes += ContentUpdateScopes::harmoniesAreAffected();
      m.dc->updateMusicalContextContent(m.context.ref, nullptr, scopes);
    }
  }
  // Creations and updates, owners first.
  for (const auto& s : want.sequences) {
    auto& slot = m.sequences[s.id];
    if (!slot) {
      slot = std::make_unique<SequenceObj>();
      slot->desc = s;
      ARARegionSequenceProperties p;
      m.fillSequence(p, *slot);
      slot->ref = m.dc->createRegionSequence(reinterpret_cast<ARARegionSequenceHostRef>(slot.get()), &p);
      if (!slot->ref) {
        ok = false;
        m.sequences.erase(s.id);
      }
    } else if (!(slot->desc == s)) {
      slot->desc = s;
      ARARegionSequenceProperties p;
      m.fillSequence(p, *slot);
      m.dc->updateRegionSequenceProperties(slot->ref, &p);
    }
  }
  for (const auto& s : want.sources) {
    if (!s.sample) {
      ok = false;
      continue;
    }
    auto& slot = m.sources[s.id];
    if (!slot) {
      slot = std::make_unique<SourceObj>();
      slot->desc = s;
      slot->channels = s.sample->mono() ? 1 : 2;
      ARAAudioSourceProperties p;
      Impl::fillSource(p, *slot);
      slot->ref = m.dc->createAudioSource(reinterpret_cast<ARAAudioSourceHostRef>(slot.get()), &p);
      if (!slot->ref) {
        ok = false;
        m.sources.erase(s.id);
        continue;
      }
      m.dc->enableAudioSourceSamplesAccess(slot->ref, true);
    } else if (slot->desc.name != s.name) {
      slot->desc.name = s.name;
      ARAAudioSourceProperties p;
      Impl::fillSource(p, *slot);
      m.dc->updateAudioSourceProperties(slot->ref, &p);
    }
  }
  for (const auto& x : want.modifications) {
    auto src = m.sources.find(x.source);
    if (src == m.sources.end()) {
      ok = false;
      continue;
    }
    auto& slot = m.modifications[x.id];
    if (!slot) {
      slot = std::make_unique<ModificationObj>();
      slot->desc = x;
      ARAAudioModificationProperties p;
      Impl::fillModification(p, *slot);
      auto from = x.cloneOf.empty() ? m.modifications.end() : m.modifications.find(x.cloneOf);
      if (from != m.modifications.end() && from->second && from->second->ref && from->second->desc.source == x.source)
        slot->ref = m.dc->cloneAudioModification(from->second->ref, reinterpret_cast<ARAAudioModificationHostRef>(slot.get()), &p);
      else
        slot->ref = m.dc->createAudioModification(src->second->ref, reinterpret_cast<ARAAudioModificationHostRef>(slot.get()), &p);
      if (!slot->ref) {
        ok = false;
        m.modifications.erase(x.id);
      }
    } else if (slot->desc.name != x.name) {
      slot->desc.name = x.name;
      ARAAudioModificationProperties p;
      Impl::fillModification(p, *slot);
      m.dc->updateAudioModificationProperties(slot->ref, &p);
    }
  }
  for (const auto& r : want.regions) {
    auto mod = m.modifications.find(r.modification);
    if (mod == m.modifications.end() || !m.context.ref) {
      ok = false;
      continue;
    }
    RegionDesc d = r;
    if (d.timestretch && !info_.timestretch) d.timestretch = false;  // only flags the plug-in lists
    auto& slot = m.regions[r.id];
    if (!slot) {
      slot = std::make_unique<RegionObj>();
      slot->desc = d;
      ARAPlaybackRegionProperties p;
      m.fillRegion(p, *slot);
      slot->ref = m.dc->createPlaybackRegion(mod->second->ref, reinterpret_cast<ARAPlaybackRegionHostRef>(slot.get()), &p);
      if (!slot->ref) {
        ok = false;
        m.regions.erase(r.id);
      }
    } else if (!slot->desc.sameProperties(d)) {
      slot->desc = d;
      ARAPlaybackRegionProperties p;
      m.fillRegion(p, *slot);
      m.dc->updatePlaybackRegionProperties(slot->ref, &p);
    }
  }
  // Sequences last (regions may have left them).
  for (auto it = m.sequences.begin(); it != m.sequences.end();) {
    if (!wantSeq.count(it->first)) {
      m.dc->destroyRegionSequence(it->second->ref);
      it = m.sequences.erase(it);
    } else {
      ++it;
    }
  }
  if (!wasEditing) m.end();
  model_ = want;
  return ok;
}

bool Document::store(std::string& bytes) {
  Impl& m = *impl_;
  bytes.clear();
  ArchiveOut out{&bytes};
  const auto ref = reinterpret_cast<ARAArchiveWriterHostRef>(&out);
  bool ok;
  if (m.generation >= kARAAPIGeneration_2_0_Final) {
    ok = m.dc->storeObjectsToArchive(ref, nullptr);  // every source and modification
  } else {
    ok = m.dc->storeDocumentToArchive(ref);
  }
  if (ok) dataChanged_ = false;
  return ok;
}

bool Document::restore(const std::string& bytes, const Model& want, std::string* err) {
  Impl& m = *impl_;
  ArchiveIn in{&bytes, info_.documentArchiveId};
  const auto ref = reinterpret_cast<ARAArchiveReaderHostRef>(&in);
  bool ok = true;
  if (m.generation >= kARAAPIGeneration_2_0_Final) {
    m.begin();
    sync(want);
    ok = m.dc->restoreObjectsFromArchive(ref, nullptr);
    m.end();
  } else {
    m.begin();
    ok = m.dc->beginRestoringDocumentFromArchive(ref);
    sync(want);
    ok = m.dc->endRestoringDocumentFromArchive(ref) && ok;
    m.end();
  }
  if (!ok && err) *err = "the plug-in could not read its saved edits";
  dataChanged_ = false;
  return ok;
}

std::unique_ptr<Instance> Document::bind(std::unique_ptr<Backend> b, uint32_t roles, std::string* err) {
  if (!b) {
    if (err) *err = "no plug-in instance";
    return nullptr;
  }
  const uint32_t known = kARAPlaybackRendererRole | kARAEditorRendererRole | kARAEditorViewRole;
  uint32_t assigned = 0;
  if (roles & Instance::kPlaybackRenderer) assigned |= kARAPlaybackRendererRole;
  if (roles & Instance::kEditorRenderer) assigned |= kARAEditorRendererRole;
  if (roles & Instance::kEditorView) assigned |= kARAEditorViewRole;
  const void* ext = b->araBind(impl_->dc->getRef(), known, assigned);
  if (!ext) {
    if (err) *err = "the plug-in instance refused to join the ARA document";
    return nullptr;
  }
  std::unique_ptr<Instance> i(new Instance);
  i->doc_ = this;
  i->backend_ = std::move(b);
  i->extension_ = ext;
  i->roles_ = roles;
  impl_->instances.push_back(i.get());
  return i;
}

void Document::idle() {
  if (impl_ && impl_->dc && !impl_->editing) impl_->dc->notifyModelUpdates();
}

Document::SourceStatus Document::sourceStatus(const std::string& id) const {
  auto it = impl_->sources.find(id);
  if (it == impl_->sources.end()) return {};
  auto st = impl_->status.find(it->second.get());
  SourceStatus s = st != impl_->status.end() ? st->second : SourceStatus{};
  s.known = true;
  return s;
}

bool Document::analysisIncomplete(const std::string& id, int type) {
  auto it = impl_->sources.find(id);
  return it != impl_->sources.end() && impl_->dc->isAudioSourceContentAnalysisIncomplete(it->second->ref, static_cast<ARAContentType>(type));
}

void Document::requestAnalysis(const std::string& id, const std::vector<int>& types) {
  auto it = impl_->sources.find(id);
  if (it == impl_->sources.end() || types.empty()) return;
  std::vector<ARAContentType> t;
  for (int x : types) t.push_back(static_cast<ARAContentType>(x));
  impl_->dc->requestAudioSourceContentAnalysis(it->second->ref, t.size(), t.data());
}

bool Document::noteContentAvailable(const std::string& id) {
  auto it = impl_->sources.find(id);
  return it != impl_->sources.end() && impl_->dc->isAudioSourceContentAvailable(it->second->ref, kARAContentTypeNotes);
}

std::vector<NoteContent> Document::notes(const std::string& id) {
  std::vector<NoteContent> out;
  auto it = impl_->sources.find(id);
  if (it == impl_->sources.end() || !impl_->dc->isAudioSourceContentAvailable(it->second->ref, kARAContentTypeNotes)) return out;
  ARAContentReaderRef r = impl_->dc->createAudioSourceContentReader(it->second->ref, kARAContentTypeNotes, nullptr);
  if (!r) return out;
  const ARAInt32 n = impl_->dc->getContentReaderEventCount(r);
  for (ARAInt32 k = 0; k < n; ++k) {
    const auto* e = static_cast<const ARAContentNote*>(impl_->dc->getContentReaderDataForEvent(r, k));
    if (!e) continue;
    NoteContent c;
    c.frequency = e->frequency;
    c.volume = e->volume;
    c.pitch = e->pitchNumber;
    c.start = e->startPosition;
    c.attack = e->attackDuration;
    c.duration = e->noteDuration;
    c.signal = e->signalDuration;
    out.push_back(c);
  }
  impl_->dc->destroyContentReader(r);
  return out;
}

std::vector<ChordEvent> Document::hostChords(bool* available) {
  std::vector<ChordEvent> out;
  Impl& m = *impl_;
  const auto ctx = reinterpret_cast<ARAMusicalContextHostRef>(&m.context);
  const bool has = m.isMusicalContextContentAvailable(ctx, kARAContentTypeSheetChords);
  if (available) *available = has;
  if (!has) return out;
  ARAContentReaderHostRef r = m.createMusicalContextContentReader(ctx, kARAContentTypeSheetChords, nullptr);
  if (!r) return out;
  const ARAInt32 n = m.getContentReaderEventCount(r);
  for (ARAInt32 k = 0; k < n; ++k) {
    const auto* e = static_cast<const ARAContentChord*>(m.getContentReaderDataForEvent(r, k));
    if (!e) continue;
    ChordEvent c;
    c.root = e->root;
    c.bass = e->bass;
    for (int i = 0; i < 12; ++i) c.intervals[static_cast<size_t>(i)] = e->intervals[i] != kARAChordIntervalUnused;
    c.name = e->name ? e->name : "";
    c.quarters = e->position;
    out.push_back(std::move(c));
  }
  m.destroyContentReader(r);
  return out;
}

Document::Content Document::content(Scope scope, const std::string& id, int typeInt) {
  Content out;
  Impl& m = *impl_;
  if (!m.dc) return out;
  const auto type = static_cast<ARAContentType>(typeInt);
  ARAContentReaderRef r = nullptr;
  if (scope == Scope::Source) {
    auto it = m.sources.find(id);
    if (it == m.sources.end() || !m.dc->isAudioSourceContentAvailable(it->second->ref, type)) return out;
    out.grade = static_cast<int>(m.dc->getAudioSourceContentGrade(it->second->ref, type));
    r = m.dc->createAudioSourceContentReader(it->second->ref, type, nullptr);
  } else if (scope == Scope::Modification) {
    auto it = m.modifications.find(id);
    if (it == m.modifications.end() || !m.dc->isAudioModificationContentAvailable(it->second->ref, type)) return out;
    out.grade = static_cast<int>(m.dc->getAudioModificationContentGrade(it->second->ref, type));
    r = m.dc->createAudioModificationContentReader(it->second->ref, type, nullptr);
  } else {
    auto it = m.regions.find(id);
    if (it == m.regions.end() || !m.dc->isPlaybackRegionContentAvailable(it->second->ref, type)) return out;
    out.grade = static_cast<int>(m.dc->getPlaybackRegionContentGrade(it->second->ref, type));
    r = m.dc->createPlaybackRegionContentReader(it->second->ref, type, nullptr);
  }
  if (!r) return out;
  out.available = true;
  const ARAInt32 n = m.dc->getContentReaderEventCount(r);
  for (ARAInt32 k = 0; k < n; ++k) {
    const void* e = m.dc->getContentReaderDataForEvent(r, k);
    if (!e) continue;
    switch (type) {
      case kARAContentTypeNotes: {
        const auto* x = static_cast<const ARAContentNote*>(e);
        NoteContent c;
        c.frequency = x->frequency;
        c.volume = x->volume;
        c.pitch = x->pitchNumber;
        c.start = x->startPosition;
        c.attack = x->attackDuration;
        c.duration = x->noteDuration;
        c.signal = x->signalDuration;
        out.notes.push_back(c);
        break;
      }
      case kARAContentTypeTempoEntries: {
        const auto* x = static_cast<const ARAContentTempoEntry*>(e);
        out.tempo.push_back({x->timePosition, x->quarterPosition});
        break;
      }
      case kARAContentTypeBarSignatures: {
        const auto* x = static_cast<const ARAContentBarSignature*>(e);
        out.bars.push_back({x->numerator, x->denominator, x->position});
        break;
      }
      case kARAContentTypeKeySignatures: {
        const auto* x = static_cast<const ARAContentKeySignature*>(e);
        KeySignature c;
        c.root = x->root;
        for (int i = 0; i < 12; ++i) c.intervals[static_cast<size_t>(i)] = x->intervals[i] != kARAKeySignatureIntervalUnused;
        c.name = x->name ? x->name : "";
        c.quarters = x->position;
        out.keys.push_back(std::move(c));
        break;
      }
      case kARAContentTypeSheetChords: {
        const auto* x = static_cast<const ARAContentChord*>(e);
        ChordEvent c;
        c.root = x->root;
        c.bass = x->bass;
        for (int i = 0; i < 12; ++i) c.intervals[static_cast<size_t>(i)] = x->intervals[i] != kARAChordIntervalUnused;
        c.name = x->name ? x->name : "";
        c.quarters = x->position;
        out.chords.push_back(std::move(c));
        break;
      }
      case kARAContentTypeStaticTuning: out.concertA = static_cast<const ARAContentTuning*>(e)->concertPitchFrequency; break;
      default: break;
    }
  }
  m.dc->destroyContentReader(r);
  return out;
}

int64_t Document::framesRead(const std::string& sourceId) const {
  auto it = impl_->sources.find(sourceId);
  return it != impl_->sources.end() ? it->second->framesRead->load() : -1;
}

Document::Notifications Document::notifications() const { return impl_->counts; }

int Document::contextReads(int type) const {
  auto it = impl_->contextReads.find(type);
  return it != impl_->contextReads.end() ? it->second : 0;
}

bool Document::modificationPreservesSource(const std::string& id) {
  auto it = impl_->modifications.find(id);
  if (it == impl_->modifications.end()) return true;
  if (impl_->generation < kARAAPIGeneration_2_0_Final || !impl_->dc->supportsIsAudioModificationPreservingAudioSourceSignal()) return true;
  return impl_->dc->isAudioModificationPreservingAudioSourceSignal(it->second->ref);
}

std::vector<Document::PlaybackRequest> Document::takePlaybackRequests() {
  std::vector<PlaybackRequest> r;
  r.swap(impl_->requests);
  return r;
}

// ---------------------------------------------------------------- Instance

Instance::~Instance() {
  enabled_.store(false);
  while (busy_.load()) std::this_thread::yield();
  if (doc_ && doc_->impl_) {
    if (!regions_.empty()) setRegions({});
    auto& v = doc_->impl_->instances;
    v.erase(std::remove(v.begin(), v.end(), this), v.end());
  }
  backend_.reset();
}

bool Instance::prepare(double sampleRate, int maxBlock) {
  if (!backend_) return false;
  enabled_.store(false);
  while (busy_.load()) std::this_thread::yield();
  sampleRate_ = sampleRate;
  maxBlock_ = maxBlock;
  const bool ok = backend_->prepare(sampleRate, maxBlock);
  enabled_.store(ok);
  return ok;
}

bool Instance::setRegions(const std::vector<std::string>& ids) {
  if (!doc_ || !doc_->impl_ || !extension_) return false;
  if (ids == regions_) return true;
  auto& m = *doc_->impl_;
  const auto* ext = static_cast<const ARAPlugInExtensionInstance*>(extension_);
  // Deactivate around the change (renderers take regions only while not rendering).
  const bool wasActive = backend_->active();
  enabled_.store(false);
  while (busy_.load()) std::this_thread::yield();
  if (wasActive) backend_->suspendProcessing();
  auto refOf = [&](const std::string& id) -> ARAPlaybackRegionRef {
    auto it = m.regions.find(id);
    return it != m.regions.end() ? it->second->ref : nullptr;
  };
  PlaybackRenderer pr(ext);
  EditorRenderer er(ext);
  for (const auto& id : regions_) {
    if (std::find(ids.begin(), ids.end(), id) != ids.end()) continue;
    if (ARAPlaybackRegionRef r = refOf(id)) {
      if ((roles_ & kPlaybackRenderer) && pr.isProvided()) pr.removePlaybackRegion(r);
      if ((roles_ & kEditorRenderer) && er.isProvided()) er.removePlaybackRegion(r);
    }
  }
  std::vector<std::string> now;
  for (const auto& id : regions_)
    if (std::find(ids.begin(), ids.end(), id) != ids.end()) now.push_back(id);
  for (const auto& id : ids) {
    if (std::find(regions_.begin(), regions_.end(), id) != regions_.end()) continue;
    ARAPlaybackRegionRef r = refOf(id);
    if (!r) continue;
    if ((roles_ & kPlaybackRenderer) && pr.isProvided()) pr.addPlaybackRegion(r);
    if ((roles_ & kEditorRenderer) && er.isProvided()) er.addPlaybackRegion(r);
    now.push_back(id);
  }
  regions_ = now;
  bool ok = true;
  if (wasActive) ok = backend_->prepare(sampleRate_, maxBlock_);
  enabled_.store(ok && backend_->active());
  return ok;
}

void Instance::notifySelection(const std::vector<std::string>& ids) {
  if (!doc_ || !doc_->impl_ || !(roles_ & kEditorView)) return;
  EditorView v(static_cast<const ARAPlugInExtensionInstance*>(extension_));
  if (!v.isProvided()) return;
  std::vector<ARAPlaybackRegionRef> refs;
  for (const auto& id : ids) {
    auto it = doc_->impl_->regions.find(id);
    if (it != doc_->impl_->regions.end()) refs.push_back(it->second->ref);
  }
  ARAViewSelection sel{};
  sel.structSize = sizeof sel;
  sel.playbackRegionRefsCount = refs.size();
  sel.playbackRegionRefs = refs.empty() ? nullptr : refs.data();
  sel.regionSequenceRefsCount = 0;
  sel.regionSequenceRefs = nullptr;
  sel.timeRange = nullptr;
  v.notifySelection(&sel);
}

bool Instance::render(int n, const RenderClock& c, float* L, float* R) {
  busy_.store(true);
  if (!enabled_.load() || !backend_ || n <= 0 || n > maxBlock_) {
    busy_.store(false);
    return false;
  }
  Backend& b = *backend_;
  // The plug-in renders from the regions; its inputs carry silence.
  for (int ch = 0; ch < b.mainInputChannels(); ++ch)
    if (float* in = b.inputChannel(ch)) std::memset(in, 0, sizeof(float) * static_cast<size_t>(n));
  Transport t;
  t.sampleRate = sampleRate_;
  t.tempo = c.tempo;
  // ARA renderers pull their audio by position: a plug-in latency is compensated by asking for the
  // audio that far ahead, so the output lines up with the song without delaying anything else.
  const double ahead = static_cast<double>(b.latency()) / std::max(1.0, sampleRate_);
  t.projectSeconds = c.songSeconds + ahead;
  t.projectQn = c.quarters + ahead * c.tempo / 60.0;
  t.barQn = c.barQuarters;
  t.projectSamples = static_cast<int64_t>(std::llround(t.projectSeconds * sampleRate_));
  t.continuousSamples = continuous_;
  t.tsNum = c.tsNum;
  t.tsDen = c.tsDen;
  t.playing = c.playing;
  t.offline = c.offline;
  t.changed = c.playing != wasPlaying_ || std::fabs(c.songSeconds - nextSeconds_) * sampleRate_ > 0.5;  // a jump (seek, loop)
  const bool ok = b.process(n, t);
  continuous_ += n;
  wasPlaying_ = c.playing;
  nextSeconds_ = c.songSeconds + static_cast<double>(n) / std::max(1.0, sampleRate_);
  if (ok) {
    const int outs = b.outputChannels(0);
    const float* o0 = outs > 0 ? b.outputChannel(0, 0) : nullptr;
    const float* o1 = outs > 1 ? b.outputChannel(0, 1) : o0;
    if (o0)
      for (int i = 0; i < n; ++i) {
        L[i] += o0[i];
        if (R) R[i] += o1[i];
      }
  }
  busy_.store(false);
  return ok;
}

}  // namespace gl::host::ara
