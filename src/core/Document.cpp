#include "ClipLock.h"
#include "Document.h"
#include "EffectSlots.h"
#include "TrackOrder.h"
#include "TrackModes.h"
#include "Meter.h"
#include "Lanes.h"
#include <atomic>
#include <type_traits>
#include "Crash.h"
#include <algorithm>
#include <filesystem>
#include "Arrangements.h"
#include "ExternalDrop.h"
#include "../engine/ClipOps.h"
#include "../packs/modulation/braid.h"
#include "PluginParams.h"
#include "Lfo.h"
#include "ClampSafe.h"

namespace gl {

struct ReplacedParts {
  int frames = 0;
  std::vector<std::unique_ptr<Song>> songs;  // (what an edit did not change is empty in them)
  void keep(Song& old) {
    if (frames > 0 && songs.size() < Document::kReplacedMax) songs.push_back(std::make_unique<Song>(std::move(old)));
  }
  // The LFO board and the links, before they grow or shrink (an edit that keeps their number writes in place).
  void keepBoard(Song& s, size_t lfos, size_t links) {
    if (s.lfos.size() == lfos && s.modLinks.size() == links) return;
    Song old;
    if (s.lfos.size() != lfos) old.lfos.swap(s.lfos);
    if (s.modLinks.size() != links) old.modLinks.swap(s.modLinks);
    keep(old);
  }
};

std::shared_ptr<ReplacedParts> Document::newReplacedParts() { return std::make_shared<ReplacedParts>(); }
size_t Document::replacedKept() const { return replaced_->songs.size(); }
Document::FrameScope::FrameScope(Document& d) : parts_(d.replaced_) { ++parts_->frames; }
Document::FrameScope::~FrameScope() {
  if (--parts_->frames == 0) parts_->songs.clear();
}

namespace {

// K-141: rough memory of the objects commands copy (the history's byte budget).
size_t approxOf(const PluginState& p) {
  return sizeof(PluginState) + p.params.size() * sizeof(float) + p.data.size() + p.ins.size() + p.original.size() + p.warp.size();
}
size_t approxOf(const Channel& c) {
  size_t n = sizeof(Channel) + approxOf(c.plugin) + c.name.size();
  for (const auto& f : c.noteFx) n += approxOf(f);
  return n;
}
size_t approxOf(const Pattern& p) {
  size_t n = sizeof(Pattern) + p.name.size();
  for (const auto& kv : p.notes) n += 48 + kv.second.size() * sizeof(Note);
  for (const auto& kv : p.steps) n += 48 + kv.second.size();
  for (const auto& a : p.automation) n += sizeof(a) + a.points.size() * sizeof(AutoPoint);
  return n;
}
size_t approxOf(const MixerTrack& m) {
  size_t n = sizeof(MixerTrack) + m.name.size() + m.sends.size() * sizeof(Send);
  for (const auto& sl : m.slots) n += approxOf(sl.plugin);
  return n;
}
size_t approxOf(const Clip& c) { return sizeof(Clip) + c.warp.size() * sizeof(WarpMarker); }  // K-85: its warp markers
size_t approxOf(const AutomationClip& a) { return sizeof(AutomationClip) + a.points.size() * sizeof(AutoPoint); }
size_t approxOf(const OwnWord& w) { return sizeof(OwnWord) + w.word.size() + w.split.size() + w.sounds.size(); }  // K-603
size_t approxOf(const std::string& t) { return sizeof(std::string) + t.size(); }
size_t approxOf(const FlOrigin& o) {  // an FL import's raw event data: megabytes
  size_t n = sizeof(FlOrigin);
  for (const auto& kv : o.blobs) n += 64 + kv.first.size() + kv.second.size();
  return n;
}
template <typename T>
size_t approxOf(const T&) {
  return sizeof(T);
}
template <typename T>
size_t approxOf(const std::vector<T>& v) {
  size_t n = sizeof(v);
  for (const auto& x : v) n += approxOf(x);
  return n;
}

// Parameter change; consecutive changes of one parameter merge.
class ParamCommand final : public Command {
 public:
  ParamCommand(ParamId id, double before, double after, bool mergeable, bool channelOwned = false)
      : id_(id), before_(before), after_(after), mergeable_(mergeable), channelOwned_(channelOwned) {}
  void apply(Song& s) override { setParam(s, id_, after_); }
  void revert(Song& s) override { setParam(s, id_, before_); }
  std::string label() const override { return "change parameter"; }
  size_t approxBytes() const override { return sizeof(*this); }
  bool mayMoveTempo() const override { return !channelOwned_; }
  uint64_t mergeKey() const override { return mergeable_ ? id_.packed() : 0; }
  bool mergeWith(const Command& next) override {
    auto* n = dynamic_cast<const ParamCommand*>(&next);
    if (!n || n->id_ != id_) return false;
    after_ = n->after_;
    return true;
  }

 private:
  ParamId id_;
  double before_, after_;
  bool mergeable_;
  bool channelOwned_;  // a channel's or (K-471 P2) a mixer track's parameter: never the tempo
};

// Replaces one object (found by id) with a before/after copy.
template <typename T>
class ObjectEdit final : public Command {
 public:
  using Getter = T* (*)(Song&, ObjectId);
  ObjectEdit(std::string label, Getter get, ObjectId id, T before, T after, uint64_t key)
      : label_(std::move(label)), get_(get), id_(id), before_(std::move(before)), after_(std::move(after)), key_(key) {}
  // (A guard: the object should be there whenever the history steps, since a collaborative
  // undo / redo never runs the step's command; if it is gone, there is nothing to restore.)
  void apply(Song& s) override {
    if (T* p = get_(s, id_)) *p = after_;
  }
  void revert(Song& s) override {
    if (T* p = get_(s, id_)) *p = before_;
  }
  std::string label() const override { return label_; }
  uint64_t mergeKey() const override { return key_; }
  size_t approxBytes() const override { return 64 + approxOf(before_) + approxOf(after_); }
  bool mayMoveTempo() const override { return !std::is_same<T, Channel>::value && !std::is_same<T, MixerTrack>::value; }
  bool mergeWith(const Command& next) override {
    auto* n = dynamic_cast<const ObjectEdit<T>*>(&next);
    if (!n || n->id_ != id_ || n->get_ != get_) return false;
    after_ = n->after_;
    return true;
  }

 private:
  std::string label_;
  Getter get_;
  ObjectId id_;
  T before_, after_;
  uint64_t key_;
};

// Replaces the internal controller link list; consecutive edits with the same key merge. K-476 M6: the song's
// next id is part of the step, because keying new links hands out ids (undo gives them back).
class ModLinksCommand final : public Command {
 public:
  ModLinksCommand(std::string label, std::vector<ModLink> before, std::vector<ModLink> after, uint64_t key, ObjectId nextBefore,
                  ObjectId nextAfter, std::shared_ptr<ReplacedParts> replaced)
      : label_(std::move(label)), before_(std::move(before)), after_(std::move(after)), key_(key), nextBefore_(nextBefore),
        nextAfter_(nextAfter), replaced_(std::move(replaced)) {}
  void apply(Song& s) override {
    replaced_->keepBoard(s, s.lfos.size(), after_.size());
    s.modLinks = after_;
    s.nextId = nextAfter_;
  }
  void revert(Song& s) override {
    replaced_->keepBoard(s, s.lfos.size(), before_.size());
    s.modLinks = before_;
    s.nextId = nextBefore_;
  }
  std::string label() const override { return label_; }
  size_t approxBytes() const override { return 64 + (before_.size() + after_.size()) * sizeof(ModLink); }
  uint64_t mergeKey() const override { return key_; }
  bool mergeWith(const Command& next) override {
    auto* n = dynamic_cast<const ModLinksCommand*>(&next);
    if (!n) return false;
    after_ = n->after_;
    nextAfter_ = n->nextAfter_;
    return true;
  }

 private:
  std::string label_;
  std::vector<ModLink> before_, after_;
  uint64_t key_;
  ObjectId nextBefore_, nextAfter_;
  std::shared_ptr<ReplacedParts> replaced_;
};

// K-476 M6: keys `links` from a copy of the song's id counter and returns the counter after it, so the
// step that applies the links records it (keying on the song itself moved nextId outside undo).
ObjectId keyLinksOnCopy(const Song& song, std::vector<ModLink>& links) {
  Song ids;  // only its id fields
  ids.nextId = song.nextId;
  ids.idSlot = song.idSlot;
  ids.idStride = song.idStride;
  keyModLinks(links, ids);
  return ids.nextId;
}

// K-247: the LFO board (Song::lfos), its links and the next id, as one step; consecutive edits with
// the same key merge (a knob drag on the board).
class LfoBoardCommand final : public Command {
 public:
  struct State {
    std::vector<SongLfo> lfos;
    std::vector<ModLink> links;
    ObjectId nextId = kNoId;
  };
  LfoBoardCommand(std::string label, State before, State after, uint64_t key, std::shared_ptr<ReplacedParts> replaced)
      : label_(std::move(label)), before_(std::move(before)), after_(std::move(after)), key_(key), replaced_(std::move(replaced)) {}
  void apply(Song& s) override { put(s, after_); }
  void revert(Song& s) override { put(s, before_); }
  std::string label() const override { return label_; }
  bool mayMoveTempo() const override { return false; }
  size_t approxBytes() const override {
    return 128 + (before_.lfos.size() + after_.lfos.size()) * sizeof(SongLfo) + (before_.links.size() + after_.links.size()) * sizeof(ModLink);
  }
  uint64_t mergeKey() const override { return key_; }
  bool mergeWith(const Command& next) override {
    auto* n = dynamic_cast<const LfoBoardCommand*>(&next);
    if (!n) return false;
    after_ = n->after_;
    return true;
  }

 private:
  void put(Song& s, const State& st) const {
    replaced_->keepBoard(s, st.lfos.size(), st.links.size());  // (a menu of one LFO reads on after "Duplicate")
    s.lfos = st.lfos;
    s.modLinks = st.links;
    s.nextId = st.nextId;
  }
  std::string label_;
  State before_, after_;
  uint64_t key_;
  std::shared_ptr<ReplacedParts> replaced_;
};

// K-102: the song's harmony and the next id, as one step; consecutive edits with the same key merge.
class HarmonyCommand final : public Command {
 public:
  struct State {
    Harmony harmony;
    ObjectId nextId = kNoId;
  };
  HarmonyCommand(std::string label, State before, State after, uint64_t key)
      : label_(std::move(label)), before_(std::move(before)), after_(std::move(after)), key_(key) {}
  void apply(Song& s) override { put(s, after_); }
  void revert(Song& s) override { put(s, before_); }
  std::string label() const override { return label_; }
  bool mayMoveTempo() const override { return false; }
  size_t approxBytes() const override {
    return 128 + (before_.harmony.chords.size() + after_.harmony.chords.size()) * sizeof(HarmonyChord) +
           (before_.harmony.keys.size() + after_.harmony.keys.size()) * sizeof(HarmonyKey);
  }
  uint64_t mergeKey() const override { return key_; }
  bool mergeWith(const Command& next) override {
    auto* n = dynamic_cast<const HarmonyCommand*>(&next);
    if (!n) return false;
    after_ = n->after_;
    return true;
  }

 private:
  static void put(Song& s, const State& st) {
    s.harmony = st.harmony;
    s.nextId = st.nextId;
  }
  std::string label_;
  State before_, after_;
  uint64_t key_;
};

// Link maintenance when plugins, slots or note processors move or disappear.
bool slotOf(uint32_t index, uint32_t& slot) {
  if (index < kSlotBase) return false;
  slot = (index - kSlotBase) / kSlotStride;
  return true;
}
bool noteFxOf(uint32_t index, uint32_t& fx) {
  if (index < kNoteFxBase || isChannelCc(index)) return false;
  fx = (index - kNoteFxBase) / kNoteFxStride;
  return true;
}
// New position of element `i` after moving `from` to `to` (erase + insert).
int movedIndex(int i, int from, int to) {
  if (i == from) return to;
  int j = i > from ? i - 1 : i;  // after erase
  return j >= to ? j + 1 : j;    // after insert
}

Channel* getChannel(Song& s, ObjectId id) { return s.channel(id); }
Pattern* getPattern(Song& s, ObjectId id) { return s.pattern(id); }
Clip* getClip(Song& s, ObjectId id) { return s.clip(id); }
AutomationClip* getAutomation(Song& s, ObjectId id) { return s.automation(id); }
MixerTrack* getMixer(Song& s, ObjectId id) { return s.mixerTrack(id); }
PlaylistTrack* getTrack(Song& s, ObjectId index) { return index < s.tracks.size() ? &s.tracks[index] : nullptr; }

template <typename T>
void insertAt(std::vector<T>& v, int index, T value) {
  if (index < 0 || index > static_cast<int>(v.size())) index = static_cast<int>(v.size());
  v.insert(v.begin() + index, std::move(value));
}

// Distinct, readable default colours for new channels and patterns.
Rgb paletteColor(size_t i) {
  static const Rgb pal[] = {0x5A8FD8, 0xD8775A, 0x6EBF6A, 0xC9A43C, 0xA56CD8, 0x4FB8B0, 0xD85A8F, 0x8FA0B5};
  return pal[i % (sizeof pal / sizeof pal[0])];
}

// J-193: an edit that changed the tempo, with the audio clips it refitted
// (clips that do not follow the tempo keep their audio; their length
// follows). One history step; a tempo drag stays one step (merges like the
// edit it wraps, the clip changes fold together).
class TempoRefitCommand final : public Command {
 public:
  struct Patch {
    ObjectId id;
    Clip before, after;
  };
  TempoRefitCommand(CommandPtr inner, std::vector<Patch> patches) : inner_(std::move(inner)), patches_(std::move(patches)) {}
  void apply(Song& s) override {
    inner_->apply(s);
    for (const auto& p : patches_)
      if (Clip* c = s.clip(p.id)) *c = p.after;
  }
  void revert(Song& s) override {
    for (auto it = patches_.rbegin(); it != patches_.rend(); ++it)
      if (Clip* c = s.clip(it->id)) *c = it->before;
    inner_->revert(s);
  }
  std::string label() const override { return inner_->label(); }
  size_t approxBytes() const override { return inner_->approxBytes() + patches_.size() * 2 * sizeof(Clip); }
  uint64_t mergeKey() const override { return inner_->mergeKey(); }
  bool mergeWith(const Command& next) override {
    const auto* n = dynamic_cast<const TempoRefitCommand*>(&next);
    if (!inner_->mergeWith(n ? *n->inner_ : next)) return false;
    if (n)
      for (const auto& p : n->patches_) {
        auto it = std::find_if(patches_.begin(), patches_.end(), [&](const Patch& q) { return q.id == p.id; });
        if (it != patches_.end()) it->after = p.after;
        else patches_.push_back(p);
      }
    return true;
  }

 private:
  CommandPtr inner_;
  std::vector<Patch> patches_;
};

// K-431: a sampler stretch-mode / source-BPM / time-stretch edit together with
// the playlist audio clips it locks or resizes. One mergeable undo step.
class ChannelAndClipsCommand final : public Command {
 public:
  ChannelAndClipsCommand(std::string label, ObjectId chId, Channel chBefore, Channel chAfter,
                         std::vector<TempoRefitCommand::Patch> patches, uint64_t key)
      : label_(std::move(label)),
        chId_(chId),
        chBefore_(std::move(chBefore)),
        chAfter_(std::move(chAfter)),
        patches_(std::move(patches)),
        key_(key) {}
  void apply(Song& s) override {
    if (Channel* ch = s.channel(chId_)) *ch = chAfter_;
    for (const auto& p : patches_)
      if (Clip* c = s.clip(p.id)) *c = p.after;
  }
  void revert(Song& s) override {
    for (auto it = patches_.rbegin(); it != patches_.rend(); ++it)
      if (Clip* c = s.clip(it->id)) *c = it->before;
    if (Channel* ch = s.channel(chId_)) *ch = chBefore_;
  }
  std::string label() const override { return label_; }
  size_t approxBytes() const override { return 64 + approxOf(chBefore_) + approxOf(chAfter_) + patches_.size() * 2 * sizeof(Clip); }
  bool mayMoveTempo() const override { return false; }
  uint64_t mergeKey() const override { return key_; }
  bool mergeWith(const Command& next) override {
    const auto* n = dynamic_cast<const ChannelAndClipsCommand*>(&next);
    if (!n || n->chId_ != chId_ || key_ == 0 || n->key_ != key_) return false;
    chAfter_ = n->chAfter_;
    for (const auto& p : n->patches_) {
      auto it = std::find_if(patches_.begin(), patches_.end(), [&](const TempoRefitCommand::Patch& q) { return q.id == p.id; });
      if (it != patches_.end()) it->after = p.after;
      else patches_.push_back(p);
    }
    return true;
  }

 private:
  std::string label_;
  ObjectId chId_;
  Channel chBefore_, chAfter_;
  std::vector<TempoRefitCommand::Patch> patches_;
  uint64_t key_;
};

// Checkpoint 58 (N57-01): an edit that moved a track's output off the return its kept send waits for
// (Studio's routing, a script, any layout), with that send put back (trackmodes::restoreKeptSends):
// one history step. It never merges (a drag that crosses it starts a new step).
class KeptSendsCommand final : public Command {
 public:
  struct Patch {
    ObjectId id;
    std::vector<Send> before, after;
  };
  KeptSendsCommand(CommandPtr inner, std::vector<Patch> patches, std::vector<KeptSend> keptBefore,
                   std::vector<KeptSend> keptAfter)
      : inner_(std::move(inner)), patches_(std::move(patches)), keptBefore_(std::move(keptBefore)), keptAfter_(std::move(keptAfter)) {}
  void apply(Song& s) override {
    inner_->apply(s);
    for (const Patch& p : patches_) {
      if (MixerTrack* m = s.mixerTrack(p.id)) {
        m->sends = p.after;
      }
    }
    s.keptSends = keptAfter_;
  }
  void revert(Song& s) override {
    s.keptSends = keptBefore_;
    for (const Patch& p : patches_) {
      if (MixerTrack* m = s.mixerTrack(p.id)) {
        m->sends = p.before;
      }
    }
    inner_->revert(s);
  }
  std::string label() const override { return inner_->label(); }
  bool mayMoveTempo() const override { return inner_->mayMoveTempo(); }
  size_t approxBytes() const override { return inner_->approxBytes() + 256 + patches_.size() * 128; }

 private:
  CommandPtr inner_;
  std::vector<Patch> patches_;
  std::vector<KeptSend> keptBefore_, keptAfter_;
};

}  // namespace

CommandPtr Document::withKeptSends(CommandPtr cmd) {
  if (song_.keptSends.empty() || !trackmodes::keptSendsStale(song_)) {
    return cmd;
  }
  std::vector<KeptSendsCommand::Patch> patches;
  for (const KeptSend& k : song_.keptSends) {
    const MixerTrack* m = song_.mixerTrack(k.mixer);
    const bool seen = std::any_of(patches.begin(), patches.end(), [&](const KeptSendsCommand::Patch& p) { return p.id == k.mixer; });
    if (m && !seen) {
      patches.push_back({k.mixer, m->sends, {}});
    }
  }
  std::vector<KeptSend> before = song_.keptSends;
  trackmodes::restoreKeptSends(song_);
  for (KeptSendsCommand::Patch& p : patches) {
    if (const MixerTrack* m = song_.mixerTrack(p.id)) {
      p.after = m->sends;
    }
  }
  return std::make_unique<KeptSendsCommand>(std::move(cmd), std::move(patches), std::move(before), song_.keptSends);
}

void Document::tagSlots() {
  static std::atomic<uint64_t> next{1};
  std::unordered_map<uint64_t, std::vector<EffectSlot*>> seen;
  std::unordered_map<const EffectSlot*, std::pair<ObjectId, int>> where;
  for (MixerTrack& m : song_.mixer)
    for (size_t k = 0; k < m.slots.size(); ++k) {
      EffectSlot& e = m.slots[k];
      if (e.plugin.empty()) {
        e.uid = 0;
        continue;
      }
      where[&e] = {m.id, static_cast<int>(k)};
      if (e.uid == 0) e.uid = next++;
      else seen[e.uid].push_back(&e);
    }
  for (auto& [uid, v] : seen) {
    if (v.size() < 2) continue;
    auto at = slotAt_.find(uid);
    EffectSlot* keep = v.front();
    if (at != slotAt_.end())
      for (EffectSlot* e : v)
        if (where[e] == at->second) keep = e;
    for (EffectSlot* e : v)
      if (e != keep) e->uid = next++;
  }
  slotAt_.clear();
  for (const auto& [e, w] : where) slotAt_[e->uid] = w;
}

void Document::followTracks(bool tell) {
  if (!tracksMoved && !tracksPlaced) return;
  std::vector<uint64_t> now = trackorder::trackTrace(song_.tracks, song_.playlist);
  if (now == trackTrace_ && traceArrangement_ == song_.currentArrangement) return;
  tell = tell && traceArrangement_ == song_.currentArrangement;
  const std::vector<int> to = tell && tracksMoved ? trackorder::trackMoves(trackTrace_, now) : std::vector<int>{};
  const std::vector<int> places = tell && tracksPlaced ? trackorder::trackPlaces(trackTrace_, now) : std::vector<int>{};
  trackTrace_ = std::move(now), traceArrangement_ = song_.currentArrangement;
  if (!to.empty()) tracksMoved(to);
  if (!places.empty()) tracksPlaced(places);
}

void Document::reset(Song song) {
  song_ = std::move(song);  // (K-476 M6: as given: a loaded project's links have their ids from the loader)
  groups_.clear();
  placed_.clear();
  undo_.clear();
  savedSerial_ = undo_.stateSerial();
  ++revision_;
  tagSlots();
  followTracks(false);
  ++projectEpoch_;
}

void Document::exec(CommandPtr cmd, bool mayJoin, bool clipLevels) {
  if (const std::string what = cmd->label(); !what.empty()) crash::crumb("edit", what.c_str());
  const bool join = mayJoin && groups_.empty() && pointerGesture_ && gestureSerial_ != 0 && undo_.canAmend() &&
                    undo_.stateSerial() == gestureSerial_;
  if (beforeChange && groups_.empty() && !join && !undo_.wouldMerge(*cmd)) beforeChange();
  if (clipLevels) {
    // J-196: clip levels never change the tempo map (no refit; the map stays
    // valid if it was), and a run of them can be patched into a built program.
    const bool mapCurrent = tempoMapOk_ && tempoMapRev_ == revision_;
    cmd->apply(song_);
    if (levelTail_ != revision_) levelRunStart_ = revision_;
    ++revision_;
  tagSlots();
    levelTail_ = revision_;
    tempoMapRev_ = revision_;
    if (!mapCurrent) tempoMapOk_ = false;
  } else if (!cmd->mayMoveTempo()) {  // K-64: a mute, a solo, a channel knob: the tempo map stays valid if it was
    const bool mapCurrent = tempoMapOk_ && tempoMapRev_ == revision_;
    cmd->apply(song_);
    if (hasVideoClips(song_)) {  // K-94: a channel given another speed: its clips no longer follow the video
      TempoMap map;
      map.build(song_);
      const std::vector<Clip> was = song_.playlist;
      std::vector<TempoRefitCommand::Patch> patches;
      if (keepClipsWithVideo(song_, was, videoHold(song_), map, map) > 0)
        for (size_t i = 0; i < was.size(); ++i)
          if (!(was[i] == song_.playlist[i])) patches.push_back({was[i].id, was[i], song_.playlist[i]});
      if (!patches.empty()) cmd = std::make_unique<TempoRefitCommand>(std::move(cmd), std::move(patches));
    }
    ++revision_;
  tagSlots();
    tempoMapRev_ = revision_;
    if (!mapCurrent) tempoMapOk_ = false;
  } else {
    cmd = applyWithTempoRefit(std::move(cmd));  // (applied)
    ++revision_;
  tagSlots();
  followTracks();
    tempoMapRev_ = revision_;
  }
  if (!clipLevels) {
    cmd = withKeptSends(std::move(cmd));  // checkpoint 58 (N57-01): in the same step (sends never move the tempo map)
  }
  if (!groups_.empty()) {
    groups_.back()->add(std::move(cmd));
    return;
  }
  if (join) {
    undo_.amendTop(std::move(cmd));
  } else {
    undo_.pushApplied(std::move(cmd));
  }
  if (pointerGesture_ && mayJoin) gestureSerial_ = undo_.stateSerial();
}

CommandPtr Document::applyWithTempoRefit(CommandPtr cmd) {
  // Audio clips that play fixed seconds (the only ones a tempo change moves).
  std::vector<Clip> before;
  for (const Clip& c : song_.playlist)
    if (c.kind == ClipKind::Audio && c.syncBpm <= 0) before.push_back(c);
  const VideoHold hold = videoHold(song_);  // K-94
  if (!before.empty() && (!tempoMapOk_ || tempoMapRev_ != revision_)) tempoMap_.build(song_), ++tempoMapBuilds_;
  cmd->apply(song_);
  const bool withVideo = hasVideoClips(song_);
  if (before.empty() && !withVideo) {  // nothing to refit (the tempo map is rebuilt when needed)
    tempoMapOk_ = false;
    return cmd;
  }
  TempoMap map;
  map.build(song_), ++tempoMapBuilds_;
  tempoMapOk_ = true;
  if (before.empty()) tempoMap_ = map;
  const bool refit = map.signature() != tempoMap_.signature() && song_.ppq == hold.ppq;  // (a PPQ change keeps every clip's seconds itself)
  if (!refit && !withVideo) {
    tempoMap_ = map;
    return cmd;
  }
  std::vector<TempoRefitCommand::Patch> patches;
  {
    const std::vector<Clip> was = song_.playlist;
    int n = refit ? refitClipsToTempo(song_, before, tempoMap_, map) : 0;
    if (withVideo) n += keepClipsWithVideo(song_, before, hold, tempoMap_, map);
    if (n > 0)
      for (size_t i = 0; i < was.size() && i < song_.playlist.size(); ++i)
        if (!(was[i] == song_.playlist[i])) patches.push_back({was[i].id, was[i], song_.playlist[i]});
  }
  // The refit can move the song's end (the map's extent with tempo automation).
  if (!patches.empty() && !map.constant()) map.build(song_);
  tempoMap_ = map;
  if (!refit && patches.empty()) return cmd;
  return std::make_unique<TempoRefitCommand>(std::move(cmd), std::move(patches));
}

void Document::beginPointerGesture() {
  pointerGesture_ = true;
  gestureSerial_ = 0;
}

void Document::endPointerGesture() {
  if (!pointerGesture_) return;
  pointerGesture_ = false;
  gestureSerial_ = 0;
  undo_.breakMerge();  // the next gesture starts a step of its own (editors that never said so)
}

bool Document::amendStep(uint64_t serial, const std::function<void()>& fn) {
  if (!groups_.empty() || serial == 0 || !undo_.canAmend() || undo_.stateSerial() != serial) {
    fn();
    return false;
  }
  groups_.push_back(std::make_unique<GroupCommand>(""));
  fn();
  auto g = std::move(groups_.back());
  groups_.pop_back();
  if (!g->empty()) undo_.amendTop(std::move(g));
  flushPlaced();
  return true;
}

void Document::beginGroup(const std::string& label) {
  if (beforeChange && groups_.empty()) beforeChange();
  groups_.push_back(std::make_unique<GroupCommand>(label));
}

void Document::endGroup(bool joinGesture) {
  if (groups_.empty()) return;
  auto g = std::move(groups_.back());
  groups_.pop_back();
  if (!groups_.empty()) {
    if (!g->empty()) groups_.back()->add(std::move(g));  // already applied
    return;
  }
  if (!g->empty()) {
    const bool join = joinGesture && pointerGesture_ && gestureSerial_ != 0 && undo_.canAmend() && undo_.stateSerial() == gestureSerial_;
    if (join) {
      undo_.amendTop(std::move(g));
    } else {
      undo_.breakMerge();
      undo_.pushApplied(std::move(g));
      undo_.breakMerge();
    }
    if (pointerGesture_) gestureSerial_ = undo_.stateSerial();
    for (auto& [slot, n] : commitNotes_) undo_.setNote(undo_.position() - 1, slot, std::move(n));  // K-479 P6b
  }
  commitNotes_.clear();
  flushPlaced();  // the outermost group ended: what it put on a track is told now
}

// K-112: a plugin put on a track; told at once outside a group, else when the outermost one ends.
void Document::notePlaced(ObjectId owner, int slot, const std::string& type) {
  if (type.empty()) return;
  placed_.push_back(Placement{owner, slot, type, quietPlacements_ > 0});
  if (groups_.empty()) flushPlaced();
}

void Document::flushPlaced() {
  std::vector<Placement> p;
  p.swap(placed_);
  if (p.size() == 1 && !p[0].quiet && quietPlacements_ == 0 && onPluginPlaced) onPluginPlaced(p[0].owner, p[0].slot, p[0].type);
}

void Document::setStepNoteOnCommit(NoteSlot slot, StepNotePtr n) {
  if (groups_.empty()) {
    if (undo_.position() > 0) undo_.setNote(undo_.position() - 1, slot, std::move(n));
    return;
  }
  commitNotes_.push_back({slot, std::move(n)});
}

void Document::cancelGroup() {
  if (groups_.empty()) return;
  auto g = std::move(groups_.back());
  groups_.pop_back();
  // Its placements are undone: nothing of the action is told (a quiet mark keeps an outer group from it).
  placed_.clear();
  if (!groups_.empty()) placed_.push_back(Placement{kNoId, -1, "-", true});
  if (groups_.empty()) commitNotes_.clear();  // K-479 P6b: the step they were for is not made
  if (g->empty()) return;
  g->revert(song_);
  ++revision_;
  tagSlots();
  followTracks();
}

void Document::recordMark(const std::string& label) {
  exec(std::make_unique<LambdaCommand>(label, [](Song&) {}, [](Song&) {}), false);
}

bool Document::stepHistory(int dir, Song* scratch) {
  if (!groups_.empty() || !undo_.stepPosition(dir, scratch)) return false;
  ++revision_;
  tagSlots();
  followTracks();
  moveSerial_ = undo_.stateSerial();
  if (onHistoryMove) onHistoryMove(dir, dir < 0 ? undo_.position() : undo_.position() - 1);
  return true;
}

void Document::clearHistory() {
  const bool wasModified = modified();
  groups_.clear();
  placed_.clear();
  undo_.clear();
  savedSerial_ = wasModified ? ~uint64_t{0} : undo_.stateSerial();
  pointerGesture_ = false;
  gestureSerial_ = 0;
}

void Document::restoreHistory(const std::vector<std::string>& labels, size_t position, std::vector<StepNotePtr> collabNotes) {
  const bool wasModified = modified();
  undo_.clear();
  for (size_t i = 0; i < labels.size(); ++i) {
    undo_.breakMerge();
    undo_.pushApplied(std::make_unique<LambdaCommand>(labels[i], [](Song&) {}, [](Song&) {}));
    if (i < collabNotes.size() && undo_.size() > 0) undo_.setNote(undo_.size() - 1, NoteSlot::Collab, std::move(collabNotes[i]));
  }
  undo_.breakMerge();
  while (undo_.position() > position && undo_.stepPosition(-1)) {
  }
  savedSerial_ = wasModified ? ~uint64_t{0} : undo_.stateSerial();
}

void Document::replaceSong(Song song) {
  song_ = std::move(song);
  ++revision_;
  tagSlots();
  followTracks();
}

bool Document::undo() {
  crash::crumb("undo");
  if (historyHook) return groups_.empty() && undo_.canUndo() && historyHook(-1);
  if (!groups_.empty() || !undo_.undo(song_)) return false;
  ++revision_;
  tagSlots();
  followTracks();
  moveSerial_ = undo_.stateSerial();
  if (onHistoryMove) onHistoryMove(-1, undo_.position());
  return true;
}

bool Document::redo() {
  crash::crumb("redo");
  if (historyHook) return groups_.empty() && undo_.canRedo() && historyHook(1);
  if (!groups_.empty() || !undo_.redo(song_)) return false;
  ++revision_;
  tagSlots();
  followTracks();
  moveSerial_ = undo_.stateSerial();
  if (onHistoryMove) onHistoryMove(1, undo_.position() - 1);
  return true;
}

void Document::jumpTo(size_t position) {
  if (!groups_.empty()) return;
  if (historyHook) {
    if (position > undo_.size()) position = undo_.size();
    while (undo_.position() > position && historyHook(-1)) {
    }
    while (undo_.position() < position && historyHook(1)) {
    }
    return;
  }
  if (position > undo_.size()) position = undo_.size();
  const size_t from = undo_.position();
  undo_.jumpTo(song_, position);
  ++revision_;
  tagSlots();
  followTracks();
  moveSerial_ = undo_.stateSerial();
  if (onHistoryMove && from != position) onHistoryMove(position < from ? -1 : 1, position < from ? position : position - 1);
}

// --- generic edits ----------------------------------------------------------------

#define GL_OBJECT_EDIT(T, getter, lookup)                                                                \
  T* obj = lookup;                                                                                       \
  if (!obj) return false;                                                                                \
  T after = *obj;                                                                                        \
  fn(after);                                                                                             \
  if (after == *obj) return true;                                                                        \
  exec(std::make_unique<ObjectEdit<T>>(label, getter, id, *obj, std::move(after), mergeKey));            \
  return true;

bool Document::editChannel(ObjectId id, const std::string& label, const std::function<void(Channel&)>& fn,
                           uint64_t mergeKey) {
  GL_OBJECT_EDIT(Channel, getChannel, song_.channel(id))
}
bool Document::editPattern(ObjectId id, const std::string& label, const std::function<void(Pattern&)>& fn,
                           uint64_t mergeKey) {
  GL_OBJECT_EDIT(Pattern, getPattern, song_.pattern(id))
}
bool Document::editClip(ObjectId id, const std::string& label, const std::function<void(Clip&)>& fn, uint64_t mergeKey) {
  Clip* obj = song_.clip(id);
  if (!obj) return false;
  Clip after = *obj;
  fn(after);
  if (after == *obj) return true;
  if (!pastLocks_ && ((cliplock::locked(song_, *obj) && cliplock::changes(*obj, after)) || (after.track != obj->track && cliplock::locked(song_, after)))) {
    refuseLocked(cliplock::locked(song_, *obj) ? obj->track : after.track);  // K-581
    return false;
  }
  const bool levels = clipLevelsOnly(*obj, after);  // J-196
  exec(std::make_unique<ObjectEdit<Clip>>(label, getClip, id, *obj, std::move(after), mergeKey), true, levels);
  return true;
}
bool Document::editAutomation(ObjectId id, const std::string& label, const std::function<void(AutomationClip&)>& fn,
                              uint64_t mergeKey) {
  GL_OBJECT_EDIT(AutomationClip, getAutomation, song_.automation(id))
}
bool Document::editMixerTrack(ObjectId id, const std::string& label, const std::function<void(MixerTrack&)>& fn,
                              uint64_t mergeKey) {
  MixerTrack* obj = song_.mixerTrack(id);
  if (!obj) return false;
  MixerTrack after = *obj;
  fn(after);
  fxslots::normalize(after);  // K-525: the slot list runs to its last effect (10 at least)
  // 0.7.8: two of the same effect with the same saved settings swapped places are equal, but their
  // running instances are not (EffectSlot::uid): the swap is an edit, so each instance follows.
  bool same = after == *obj;
  for (size_t k = 0; same && k < after.slots.size() && k < obj->slots.size(); ++k) same = after.slots[k].uid == obj->slots[k].uid;
  if (same) return true;
  exec(std::make_unique<ObjectEdit<MixerTrack>>(label, getMixer, id, *obj, std::move(after), mergeKey));
  return true;
}
bool Document::editPlaylistTrack(int index, const std::string& label, const std::function<void(PlaylistTrack&)>& fn) {
  if (index < 0) return false;
  ObjectId id = static_cast<ObjectId>(index);
  uint64_t mergeKey = 0;
  GL_OBJECT_EDIT(PlaylistTrack, getTrack, getTrack(song_, id))
}
#undef GL_OBJECT_EDIT

namespace {

// Whole-song edit stored as a delta (J-25): the large containers are kept
// (before and after) only when the edit changed them; everything else lives
// in two small "rest" copies whose large containers are empty. A tempo change
// on a big project used to keep two full copies of the song per undo step.
// Every member that can grow with the project belongs on this list: one left off
// is copied whole into both rest copies of every step (an FL import's flOrigin made
// each step about 33 MB). Members not compared by Song::operator== (view and session
// state such as pluginWindows or collabChat) are listed too: an edit that did not
// change them leaves them as they are on undo and redo.
#define GL_SONG_BIG_FIELDS(X) \
  X(channels)                 \
  X(patterns)                 \
  X(playlist)                 \
  X(tracks)                   \
  X(mixer)                    \
  X(links)                    \
  X(modLinks)                 \
  X(automations)              \
  X(markers)                  \
  X(arrangements)             \
  X(channelGroups)            \
  X(patternGroups)            \
  X(stageRooms)               \
  X(historyCheckpoints)       \
  X(lfos)                     \
  X(rackAutoLanes)            \
  X(ownWords)                 \
  X(keptSends)                \
  X(trackReceipt)             \
  X(flExportGridline)         \
  X(flOrigin)                 \
  X(pluginWindows)            \
  X(unknownParts)             \
  X(workspaceCopy)            \
  X(collabChat)               \
  X(portLinks)                \
  X(videoRow)                 \
  X(ara)

class SongDeltaCommand final : public Command {
 public:
  // `cur` is the song before the edit (left unchanged), `after` the edited copy.
  SongDeltaCommand(std::string label, Song& cur, Song after, std::shared_ptr<ReplacedParts> replaced)
      : label_(std::move(label)), replaced_(std::move(replaced)) {
#define GL_TAKE(f)                                  \
  if (!(cur.f == after.f)) {                        \
    f##_.changed = true;                            \
    f##_.before = cur.f;                            \
    f##_.after = std::move(after.f);                \
  }                                                 \
  after.f = decltype(Song::f)(); /* frees the capacity too */
    GL_SONG_BIG_FIELDS(GL_TAKE)
#undef GL_TAKE
    restAfter_ = std::move(after);
    // The small part of the current song: move its large containers out
    // around the copy so they are not duplicated.
#define GL_OUT(f) auto f##Tmp = std::move(cur.f); cur.f = decltype(Song::f)();
    GL_SONG_BIG_FIELDS(GL_OUT)
#undef GL_OUT
    restBefore_ = cur;
#define GL_BACK(f) cur.f = std::move(f##Tmp);
    GL_SONG_BIG_FIELDS(GL_BACK)
#undef GL_BACK
  }
  void apply(Song& s) override { set(s, restAfter_, true); }
  void revert(Song& s) override { set(s, restBefore_, false); }
  std::string label() const override { return label_; }
  size_t approxBytes() const override {
    size_t n = 2 * sizeof(Song);
#define GL_SIZE(f) \
  if (f##_.changed) n += approxOf(f##_.before) + approxOf(f##_.after);
    GL_SONG_BIG_FIELDS(GL_SIZE)
#undef GL_SIZE
    return n;
  }

 private:
  template <typename V>
  struct Field {
    bool changed = false;
    V before, after;
  };
  void set(Song& s, const Song& rest, bool after) const {
    Song next = rest;
    // Issue 58: an unchanged container is moved over, so it keeps its buffer and every pointer into
    // it stays valid across the edit. (A `changed ? stored : std::move(s.f)` expression made a copy:
    // a conditional between a const lvalue and an xvalue is a prvalue, so every container was copied,
    // and an editor holding a pattern or channel across a whole-song edit read freed memory.)
#define GL_SET(f)                                         \
  if (f##_.changed) next.f = after ? f##_.after : f##_.before; \
  else                                                    \
    next.f = std::move(s.f);
    GL_SONG_BIG_FIELDS(GL_SET)
#undef GL_SET
    // What this edit replaces is moved aside, not freed: the frame that is being drawn may still read it (FrameScope).
    std::swap(s, next);
    replaced_->keep(next);
  }
  std::string label_;
  std::shared_ptr<ReplacedParts> replaced_;
  Song restBefore_, restAfter_;
#define GL_FIELD(f) Field<decltype(Song::f)> f##_;
  GL_SONG_BIG_FIELDS(GL_FIELD)
#undef GL_FIELD
};
#undef GL_SONG_BIG_FIELDS

}  // namespace

bool Document::editHarmony(const std::string& label, const std::function<void(Harmony&, Song&)>& fn, uint64_t mergeKey) {
  Harmony h = song_.harmony;
  Song ids;  // only its id fields: the edit hands out ids as the song would
  ids.nextId = song_.nextId;
  ids.idSlot = song_.idSlot;
  ids.idStride = song_.idStride;
  fn(h, ids);
  harmony::normalize(h);
  if (h == song_.harmony) return false;
  HarmonyCommand::State before{song_.harmony, song_.nextId};
  HarmonyCommand::State after{std::move(h), std::max(song_.nextId, ids.nextId)};
  if (!mergeKey) undo_.breakMerge();
  exec(std::make_unique<HarmonyCommand>(label, std::move(before), std::move(after), mergeKey));
  if (!mergeKey) undo_.breakMerge();
  return true;
}

void Document::refuseLocked(int track, const std::string& kept, int arrangement) {
  lockedTrack_ = track, lockedArrangement_ = arrangement;
  lockedText_ = cliplock::trackText(song_, {track, arrangement});
  ++lockedCount_;
  if (onLocked) onLocked(lockedText_, kept.empty() || arrangement < 0 ? kept : kept + " (" + arrangementName(song_, arrangement) + ")");
}

EditResult Document::attempt(const std::function<void()>& edits) {
  const uint64_t before = lockedCount_;
  edits();
  return {lockedCount_ == before ? std::string() : "This track is locked: " + lockedText_};
}

EditResult Document::editSong(const std::string& label, const std::function<void(Song&)>& fn) {
  return attempt([&] { applySong(label, fn); });
}

void Document::applySong(const std::string& label, const std::function<void(Song&)>& fn) {
  Song after = song_;
  fn(after);
  // K-476 M6: an edit of the links (layer rack, menu commands, MCP patch) keys the new ones; others never add ids.
  if (after.modLinks != song_.modLinks) keyModLinks(after);
  if (after == song_) return;
  if (const int t = pastLocks_ ? -1 : cliplock::touched(song_, after); t >= 0) return refuseLocked(t);  // K-581
  if (const cliplock::Held h = pastLocks_ ? cliplock::Held{} : cliplock::touchedParked(song_, after)) return refuseLocked(h.track, {}, h.arrangement);
  // The edit is already in `after`: record it, then take it over.
  auto cmd = std::make_unique<SongDeltaCommand>(label, song_, std::move(after), replaced_);
  exec(std::move(cmd));
}

Rgb Document::newChannelColor() const {
  if (newColors_.channels == NewColors::One) return newColors_.channel;
  return paletteColor(song_.channels.size());
}

Rgb Document::newPatternColor() const {
  if (newColors_.patterns == NewColors::One) return newColors_.pattern;
  if (newColors_.patterns == NewColors::Channel && newColors_.hasHint) return newColors_.channelHint;
  return paletteColor(song_.patterns.size() + 2);
}

// --- channels ---------------------------------------------------------------

namespace {
// K-477 H5: a new instance made in a song that has a key starts on "Song key" (PluginInfo::keyFromParam).
PluginState newPluginState(const Song& song, const std::string& type) {
  PluginState st = defaultPluginState(type);
  const PluginInfo* info = findPlugin(type);
  if (!info || info->keyFromParam < 0 || static_cast<size_t>(info->keyFromParam) >= st.params.size()) return st;
  bool hasKey = !song.harmony.keys.empty();
  for (const Marker& m : song.markers) hasKey = hasKey || m.isKey();
  if (hasKey) st.params[static_cast<size_t>(info->keyFromParam)] = 1.0f;
  return st;
}
}  // namespace

ObjectId Document::addChannel(const std::string& name, const std::string& pluginType, int index) {
  Channel c;
  c.id = song_.peekId();  // allocated in apply so redo reproduces the same ID
  c.name = name;
  c.color = newChannelColor();
  c.plugin = newPluginState(song_, pluginType);
  c.mixerTrack = song_.masterId();
  ObjectId id = c.id;
  exec(std::make_unique<LambdaCommand>(
      "add channel",
      [c, index](Song& s) {
        insertAt(s.channels, index, c);
        s.nextId = std::max(s.nextId, c.id + 1);
      },
      [id](Song& s) {
        s.channels.erase(s.channels.begin() + s.channelIndex(id));
        s.nextId = id;  // undo runs LIFO, so this was the latest ID
      }));
  if (song_.channel(id)) notePlaced(id, -1, pluginType);
  return id;
}

bool Document::removeChannel(ObjectId id) {
  int idx = song_.channelIndex(id);
  if (idx < 0) return false;
  if (const cliplock::Held h = pastLocks_ ? cliplock::Held{} : cliplock::holder(song_, ClipKind::Audio, id))  // K-581: its clips would go with it
    return refuseLocked(h.track, song_.channels[static_cast<size_t>(idx)].name, h.arrangement), false;
  Channel saved = song_.channels[static_cast<size_t>(idx)];
  // Pattern data that belongs to the channel goes with it.
  std::vector<std::pair<ObjectId, std::vector<uint8_t>>> steps;
  std::vector<std::pair<ObjectId, std::vector<Note>>> notes;
  std::vector<std::pair<ObjectId, std::vector<StepProps>>> props;
  std::vector<std::pair<ObjectId, int>> loops;  // J-36: J-31 step loops went missing on reload when left behind
  std::vector<std::pair<ObjectId, PatternLane>> laneSpecs;  // K-255
  for (const auto& p : song_.patterns) {
    if (auto it = p.steps.find(id); it != p.steps.end()) steps.push_back({p.id, it->second});
    if (auto it = p.notes.find(id); it != p.notes.end()) notes.push_back({p.id, it->second});
    if (auto it = p.stepProps.find(id); it != p.stepProps.end()) props.push_back({p.id, it->second});
    if (auto it = p.stepLoop.find(id); it != p.stepLoop.end()) loops.push_back({p.id, it->second});
    if (auto it = p.lanes.find(id); it != p.lanes.end()) laneSpecs.push_back({p.id, it->second});
  }
  beginGroup("delete channel");
  exec(std::make_unique<LambdaCommand>(
      "delete channel",
      [id](Song& s) {
        s.channels.erase(s.channels.begin() + s.channelIndex(id));
        for (auto& p : s.patterns) {
          p.steps.erase(id);
          p.notes.erase(id);
          p.stepProps.erase(id);
          p.stepLoop.erase(id);
          p.lanes.erase(id);
        }
      },
      [saved, idx, steps, notes, props, loops, laneSpecs](Song& s) {
        insertAt(s.channels, idx, saved);
        for (const auto& [pid, row] : steps) s.pattern(pid)->steps[saved.id] = row;
        for (const auto& [pid, ns] : notes) s.pattern(pid)->notes[saved.id] = ns;
        for (const auto& [pid, pr] : props) s.pattern(pid)->stepProps[saved.id] = pr;
        for (const auto& [pid, n] : loops) s.pattern(pid)->stepLoop[saved.id] = n;
        for (const auto& [pid, l] : laneSpecs) s.pattern(pid)->lanes[saved.id] = l;
      }));
  {
    std::vector<ModLink> links = song_.modLinks;
    links.erase(std::remove_if(links.begin(), links.end(),
                               [id](const ModLink& l) { return l.owner == id || (l.sourceOwner == id && l.sourceSlot < 0); }),
                links.end());
    setModLinks(std::move(links), "delete channel");
  }
  // Audio clips playing through the channel (every arrangement) and layer
  // references to it go too: left behind they dangle, and a saved project
  // silently lost them on load (J-21 undo/save stress).
  bool refs = false;
  auto audioOf = [id](const Clip& c) { return c.kind == ClipKind::Audio && c.source == id; };
  for (const auto& c : song_.playlist) refs = refs || audioOf(c);
  for (const auto& a : song_.arrangements)
    for (const auto& c : a.playlist) refs = refs || audioOf(c);
  for (const auto& ch : song_.channels) refs = refs || std::find(ch.layer.begin(), ch.layer.end(), id) != ch.layer.end();
  // J-82 / K-425: MIDI controller links, pattern automation, persistent rack lanes, playlist track
  // links, and LFO note channels referencing this channel go cleanly too. Automation clips stay (with
  // their clips in the playlist): their target is gone, the curve is the person's work.
  auto linkOf = [id](const ControllerLink& l) { return l.owner == id && l.action == RemoteAction::None; };
  auto laneOf = [id](const PatternAutomation& l) { return l.owner == id; };
  auto rackLaneOf = [id](const SongAutoLane& l) { return l.owner == id; };
  auto trackRef = [id](const PlaylistTrack& t) {
    return t.channel == id || t.sound == id || (t.laneSet && t.laneOwner == id);
  };
  for (const auto& l : song_.links) refs = refs || linkOf(l);
  for (const auto& p : song_.patterns)
    for (const auto& l : p.automation) refs = refs || laneOf(l);
  for (const auto& l : song_.rackAutoLanes) refs = refs || rackLaneOf(l);
  for (const auto& t : song_.tracks) refs = refs || trackRef(t);
  for (const auto& ar : song_.arrangements)
    for (const auto& t : ar.tracks) refs = refs || trackRef(t);
  for (const auto& lf : song_.lfos) refs = refs || lf.noteChannel == id || lf.home == id;  // (K-476 M4: home)
  if (refs)
    editSong("delete channel", [&](Song& s) {
      auto drop = [&](std::vector<Clip>& v) { v.erase(std::remove_if(v.begin(), v.end(), audioOf), v.end()); };
      auto cleanTracks = [&](std::vector<PlaylistTrack>& ts) {
        for (auto& t : ts) {
          if (t.channel == id) {
            t.channel = kNoId;
            if (t.mode == TrackMode::Instrument) t.mode = TrackMode::Unassigned;
          }
          if (t.sound == id) t.sound = kNoId;
          if (t.laneSet && t.laneOwner == id) t.laneSet = false, t.laneOwner = kNoId;
        }
      };
      drop(s.playlist);
      cleanTracks(s.tracks);
      for (auto& a : s.arrangements) {
        drop(a.playlist);
        cleanTracks(a.tracks);
      }
      s.rackAutoLanes.erase(std::remove_if(s.rackAutoLanes.begin(), s.rackAutoLanes.end(), rackLaneOf), s.rackAutoLanes.end());
      for (auto& lf : s.lfos) {
        if (lf.noteChannel == id) lf.noteChannel = kNoId;
        if (lf.home == id) lf.home = kNoId;  // K-476 M4
      }
      for (auto& ch : s.channels) {
        ch.layer.erase(std::remove(ch.layer.begin(), ch.layer.end(), id), ch.layer.end());
        ch.layerZones.erase(std::remove_if(ch.layerZones.begin(), ch.layerZones.end(), [id](const LayerZone& z) { return z.child == id; }),
                            ch.layerZones.end());  // K-169
      }
      s.links.erase(std::remove_if(s.links.begin(), s.links.end(), linkOf), s.links.end());
      for (auto& p : s.patterns) p.automation.erase(std::remove_if(p.automation.begin(), p.automation.end(), laneOf), p.automation.end());
    });
  endGroup();
  return true;
}

bool Document::moveChannel(ObjectId id, int newIndex) {
  int from = song_.channelIndex(id);
  int n = static_cast<int>(song_.channels.size());
  if (from < 0 || newIndex < 0 || newIndex >= n) return false;
  if (from == newIndex) return true;
  auto move = [id](int to) {
    return [id, to](Song& s) {
      int f = s.channelIndex(id);
      Channel c = s.channels[static_cast<size_t>(f)];
      s.channels.erase(s.channels.begin() + f);
      s.channels.insert(s.channels.begin() + to, c);
    };
  };
  exec(std::make_unique<LambdaCommand>("move channel", move(newIndex), move(from)));
  return true;
}

bool Document::renameChannel(ObjectId id, const std::string& name) {
  return editChannel(id, "rename channel", [&](Channel& c) { c.name = name; });
}

namespace {
// The sample path a channel's instrument holds ("" when it holds none).
std::string channelSamplePath(const PluginState& p) {
  switch (xdrop::sampleSlot(p.type)) {
    case xdrop::SampleSlot::Whole: return p.data;
    case xdrop::SampleSlot::FirstLine: return p.data.substr(0, p.data.find('\n'));
    case xdrop::SampleSlot::None: break;
  }
  return {};
}
}  // namespace

bool channelNameIsAutomatic(const Channel& c) {
  const PluginInfo* info = findPlugin(c.plugin.type);
  if (xdrop::autoChannelName(c.name, info ? info->name : std::string(), channelSamplePath(c.plugin))) return true;
  if (info)
    for (const auto& p : info->presets)
      if (xdrop::numberedName(c.name, p.name)) return true;
  return false;
}

bool Document::setChannelPlugin(ObjectId id, const std::string& pluginType) {
  const PluginInfo* info = findPlugin(pluginType);
  if (!info) return false;
  const Channel* old = song_.channel(id);
  bool typeChanged = old && old->plugin.type != pluginType;
  // Only a sample player hands over its sample: the data of any other instrument (a Junction's modules, an
  // installed plugin's state) means nothing to the new one.
  // Projects saved before 0.8.0 can still hold such data in a sample player; it is kept on load. Only a Junction's
  // (it begins with {"v":3,) is certain not to be a sample, should it ever be dropped there.
  const PluginInfo* oldInfo = old ? findPlugin(old->plugin.type) : nullptr;
  const bool keepsData = info->usesSample && oldInfo && oldInfo->usesSample;
  // J-213: an automatic name follows the instrument (a sample's name stays
  // while the new instrument keeps that sample).
  bool rename = false;
  if (old && typeChanged && channelNameIsAutomatic(*old)) {
    const std::string sample = channelSamplePath(old->plugin);
    const bool sampleName = !sample.empty() && old->name == std::filesystem::path(sample).stem().string();
    rename = !(sampleName && info->usesSample);
  }
  beginGroup("replace channel instrument");
  bool ok = editChannel(id, "replace channel instrument", [&](Channel& c) {
    std::string data = c.plugin.data;
    c.plugin = newPluginState(song_, pluginType);
    if (keepsData) c.plugin.data = data;
    if (rename) c.name = info->name;
  });
  if (ok && typeChanged) {  // the old instrument's parameters and outputs are gone
    std::vector<ModLink> links = song_.modLinks;
    links.erase(std::remove_if(links.begin(), links.end(),
                               [id](const ModLink& l) {
                                 return (l.owner == id && l.index >= kChannelPluginBase && l.index < kNoteFxBase) ||
                                        (l.sourceOwner == id && l.sourceSlot < 0);
                               }),
                links.end());
    setModLinks(std::move(links), "replace channel instrument");
    dropSmartControls(id, -1, "replace channel instrument");  // K-112D D7 (R13-01)
  }
  endGroup();
  if (ok) notePlaced(id, -1, pluginType);
  return ok;
}

// R12-06: a clone of "Kick #2" is "Kick #3" (not "Kick #2 #2"); any other name gets " #2".
static std::string cloneName(const std::string& n) {
  const size_t h = n.rfind(" #");
  if (h != std::string::npos && h + 2 < n.size() && n.size() - h < 8 && n.find_first_not_of("0123456789", h + 2) == std::string::npos)
    return n.substr(0, h) + " #" + std::to_string(std::stoi(n.substr(h + 2)) + 1);
  return n + " #2";
}

ObjectId Document::cloneChannel(ObjectId id, CloneNotes what, ObjectId pattern) {
  int idx = song_.channelIndex(id);
  if (idx < 0) return kNoId;
  Channel src = song_.channels[static_cast<size_t>(idx)];
  beginGroup(what == CloneNotes::All ? "clone channel" : what == CloneNotes::None ? "clone channel without its notes" : "clone channel with one pattern's notes");
  ObjectId nid = addChannel(cloneName(src.name), src.plugin.type, idx + 1);
  editChannel(nid, "clone channel", [&](Channel& c) {
    ObjectId keep = c.id;
    Rgb color = c.color;
    c = src;
    c.id = keep;
    c.color = color;
    c.name = cloneName(src.name);
    c.rackHidden = false;  // a clone shows in the rack, its original hidden or not
  });
  for (const auto& p : song_.patterns) {
    if (what == CloneNotes::None || (what == CloneNotes::OnePattern && p.id != pattern)) continue;
    auto st = p.steps.find(id);
    auto nt = p.notes.find(id);
    auto pt = p.stepProps.find(id);
    auto lt = p.stepLoop.find(id);
    auto lnt = p.lanes.find(id);
    if (st == p.steps.end() && nt == p.notes.end()) continue;
    editPattern(p.id, "clone channel", [&](Pattern& q) {
      if (st != p.steps.end()) q.steps[nid] = st->second;
      if (nt != p.notes.end()) q.notes[nid] = nt->second;
      if (pt != p.stepProps.end()) q.stepProps[nid] = pt->second;
      if (lt != p.stepLoop.end()) q.stepLoop[nid] = lt->second;  // J-31: its step loop goes with its steps
      if (lnt != p.lanes.end()) q.lanes[nid] = lnt->second;      // K-255: and its grid and mode
    });
  }
  endGroup();
  return nid;
}

bool Document::routeChannel(ObjectId id, ObjectId mixerTrack) {
  if (!song_.mixerTrack(mixerTrack)) return false;
  return editChannel(id, "route channel to mixer track", [&](Channel& c) { c.mixerTrack = mixerTrack; });
}

// --- parameters ---------------------------------------------------------------

namespace {
bool gGroupLinking = false;  // K-238: a linked group's members are being set (no recursion)
}  // namespace

bool Document::setParam(ParamId id, double value, bool merge) {
  auto before = getParam(song_, id);
  if (!before) return false;
  double after = describeParam(song_, id)->clamp(value);
  // K-238: a linked mixer group: the members' volume (the same change in dB), pan (the same
  // move) and mute follow, in the same undo step.
  if (!gGroupLinking && (id.index == static_cast<uint32_t>(MixerParam::Volume) || id.index == static_cast<uint32_t>(MixerParam::Pan) ||
                         id.index == static_cast<uint32_t>(MixerParam::Mute)) && after != *before) {
    const MixerTrack* t = song_.mixerTrack(id.owner);
    if (t && t->groupLink && !t->group.empty()) {
      std::vector<std::pair<ParamId, double>> follow;
      for (const auto& m : song_.mixer) {
        if (m.id == t->id || m.group != t->group || !m.groupLink) continue;
        const ParamId pid{m.id, id.index};
        const auto cur = getParam(song_, pid);
        if (!cur) continue;
        double v = after;
        if (id.index == static_cast<uint32_t>(MixerParam::Volume)) v = *before > 1e-9 ? *cur * (after / *before) : after;
        else if (id.index == static_cast<uint32_t>(MixerParam::Pan)) v = *cur + (after - *before);
        follow.emplace_back(pid, v);
      }
      if (!follow.empty()) {
        gGroupLinking = true;
        beginGroup(id.index == static_cast<uint32_t>(MixerParam::Mute) ? "mute linked group" : "change linked group");
        setParam(id, value, merge);
        for (const auto& [pid, v] : follow) setParam(pid, v, merge);
        endGroup();
        lastTouched_ = id;  // the control the user moved
        gGroupLinking = false;
        return true;
      }
    }
  }
  if (id != lastTouched_ && lastTouched_.owner != kNoId) prevTouched_ = lastTouched_;  // J-27: next to last tweaked
  lastTouched_ = id;
  ++touchSerial_;
  // K-431: sampler time mode, source BPM (SmpFitTempo) and TIME knob stay in
  // sync with playlist audio clips (locking Stretch/Rubber Band clips to the
  // tempo grid and keeping dialed-in BPM locked across tempo changes).
  if (const Channel* ch = song_.channel(id.owner); ch && ch->plugin.type == "gl.sampler" && id.index >= kChannelPluginBase) {
    const uint32_t pi = id.index - kChannelPluginBase;
    // Without audio clips on the channel the mode and TIME edits change only the parameter: they take
    // the plain path below, so knob drags, MIDI and remote links never copy the whole song.
    const auto hasClips = [&] {
      for (const Clip& c : song_.playlist)
        if (c.kind == ClipKind::Audio && c.source == ch->id) return true;
      return false;
    };
    if ((pi == static_cast<uint32_t>(pp::SmpStretchMode) || pi == static_cast<uint32_t>(pp::SmpFitTempo) ||
         pi == static_cast<uint32_t>(pp::SmpTimeStretch)) &&
        (pi == static_cast<uint32_t>(pp::SmpFitTempo) || hasClips())) {
      Song trial = song_;
      bool ok = false;
      if (pi == static_cast<uint32_t>(pp::SmpStretchMode))
        ok = setChannelStretchMode(trial, ch->id, static_cast<int>(std::lround(after)));
      else if (pi == static_cast<uint32_t>(pp::SmpFitTempo))
        ok = setChannelSourceBpm(trial, ch->id, after);
      else
        ok = applyChannelTimeStretch(trial, ch->id, after);
      if (!ok) return true;
      const Channel* chAfter = trial.channel(ch->id);
      if (!chAfter) return true;
      std::vector<TempoRefitCommand::Patch> patches;
      for (size_t i = 0; i < song_.playlist.size() && i < trial.playlist.size(); ++i)
        if (!(song_.playlist[i] == trial.playlist[i])) patches.push_back({song_.playlist[i].id, song_.playlist[i], trial.playlist[i]});
      if (*chAfter == *ch && patches.empty()) return true;
      if (!merge) undo_.breakMerge();
      exec(std::make_unique<ChannelAndClipsCommand>("change parameter", ch->id, *ch, *chAfter, std::move(patches), merge ? id.packed() : 0));
      if (!merge) undo_.breakMerge();
      paramBefore = *before;
      if (paramObserver) paramObserver(id, after);
      return true;
    }
  }
  if (after == *before) return true;
  if (!merge) undo_.breakMerge();
  const uint64_t revBefore = revision_;
  const std::vector<KeptSend> keptBefore = song_.keptSends;  // (usually none)
  // K-471 P2: a channel's or a mixer track's parameter never moves the tempo map (no refit to look for).
  exec(std::make_unique<ParamCommand>(id, *before, after, merge, song_.channel(id.owner) != nullptr || song_.mixerTrack(id.owner) != nullptr));
  noteParamEdit(id, revBefore, !(song_.keptSends == keptBefore));
  if (!merge) undo_.breakMerge();
  paramBefore = *before;
  if (paramObserver) paramObserver(id, after);
  return true;
}

// K-471 P2: a plain parameter edit just made (revBefore: the revision before it) joins the run of them,
// or starts one; anything more than one plain value change (a group, kept sends restored with it) leaves
// the run ended (the revision moved past its tail).
void Document::noteParamEdit(ParamId id, uint64_t revBefore, bool keptSendsMoved) {
  // (K-471 P5: the group setParam opens for a linked mixer group holds nothing but such edits.)
  const bool alone = groups_.empty() || (gGroupLinking && groups_.size() == 1);
  if (!alone || keptSendsMoved || revision_ != revBefore + 1 || (!song_.channel(id.owner) && !song_.mixerTrack(id.owner))) return;
  if (paramTail_ != revBefore) {
    paramRun_.clear();
    paramRunStart_ = revBefore;
    paramRunShapes_ = false;
  }
  paramTail_ = revision_;
  // A send level may add or drop the send (routing): it changes the song's shape (shapeRevision).
  if (id.index >= kSendBase && id.index < kSlotEnable && song_.mixerTrack(id.owner)) paramRunShapes_ = true;
  for (auto& [was, at] : paramRun_)
    if (was == id) {
      at = revision_;
      return;
    }
  if (paramRun_.size() >= kParamRunMax) {
    paramTail_ = ~uint64_t{0};
    paramRun_.clear();
    return;
  }
  paramRun_.emplace_back(id, revision_);
}

// --- patterns -----------------------------------------------------------------

ObjectId Document::addPattern(const std::string& name, int bars, int stepsPerBar, int index, int meterNum, int meterDen) {
  if (bars <= 0 || stepsPerBar <= 0 || bars > kMaxPatternBars || stepsPerBar > kMaxStepsPerBar ||
      static_cast<int>(song_.patterns.size()) >= kMaxPatterns)
    return kNoId;
  Pattern p;
  p.id = song_.peekId();
  p.name = name;
  p.bars = bars;
  p.stepsPerBar = stepsPerBar;
  if (meterNum > 0 && meterDen > 0 && normalizeMeter(meterNum, meterDen, song_.ppq) &&
      (meterNum != song_.timeSigNum || meterDen != song_.timeSigDen)) {
    p.meterNum = meterNum;
    p.meterDen = meterDen;
  }
  p.color = newPatternColor();
  ObjectId id = p.id;
  exec(std::make_unique<LambdaCommand>(
      "add pattern",
      [p, index](Song& s) {
        insertAt(s.patterns, index, p);
        s.nextId = std::max(s.nextId, p.id + 1);
      },
      [id](Song& s) {
        s.patterns.erase(s.patterns.begin() + s.patternIndex(id));
        s.nextId = id;  // undo runs LIFO, so this was the latest ID
      }));
  return id;
}

bool Document::removePattern(ObjectId id) {
  int idx = song_.patternIndex(id);
  if (idx < 0) return false;
  Pattern saved = song_.patterns[static_cast<size_t>(idx)];
  std::vector<std::pair<int, Clip>> clips;  // (index, clip) in ascending order
  for (size_t i = 0; i < song_.playlist.size(); ++i)
    if (song_.playlist[i].pattern == id) clips.push_back({static_cast<int>(i), song_.playlist[i]});
  if (const cliplock::Held h = pastLocks_ ? cliplock::Held{} : cliplock::holder(song_, ClipKind::Pattern, id))  // K-581
    return refuseLocked(h.track, saved.name, h.arrangement), false;
  std::vector<Arrangement> parked = song_.arrangements;  // other arrangements lose their clips of it too
  std::vector<PatternGroup> groups = song_.patternGroups;  // J-36: it leaves its pattern group too
  exec(std::make_unique<LambdaCommand>(
      "delete pattern",
      [id](Song& s) {
        s.patterns.erase(s.patterns.begin() + s.patternIndex(id));
        s.playlist.erase(std::remove_if(s.playlist.begin(), s.playlist.end(),
                                        [id](const Clip& c) { return c.kind == ClipKind::Pattern && c.pattern == id; }),
                         s.playlist.end());
        pruneParkedArrangements(s);
        for (auto& g : s.patternGroups) g.patterns.erase(std::remove(g.patterns.begin(), g.patterns.end(), id), g.patterns.end());
        s.patternGroups.erase(std::remove_if(s.patternGroups.begin(), s.patternGroups.end(),
                                             [](const PatternGroup& g) { return g.patterns.empty(); }),
                              s.patternGroups.end());
      },
      [saved, idx, clips, parked, groups](Song& s) {
        insertAt(s.patterns, idx, saved);
        for (const auto& [i, c] : clips) insertAt(s.playlist, i, c);
        s.arrangements = parked;
        s.patternGroups = groups;
      }));
  return true;
}

ObjectId Document::clonePattern(ObjectId id) {
  int idx = song_.patternIndex(id);
  if (idx < 0) return kNoId;
  Pattern src = song_.patterns[static_cast<size_t>(idx)];
  beginGroup("clone pattern");
  ObjectId nid = addPattern(cloneName(src.name), src.bars, src.stepsPerBar, idx + 1);
  editPattern(nid, "clone pattern", [&](Pattern& p) {
    ObjectId keep = p.id;
    p = src;
    p.id = keep;
    p.name = cloneName(src.name);
  });
  endGroup();
  return nid;
}

bool Document::renamePattern(ObjectId id, const std::string& name) {
  const Pattern* cur = song_.pattern(id);
  if (!cur) return false;
  const std::string was = cur->name;
  Song probe = song_;
  probe.pattern(id)->name = name;
  if (trackmodes::followPatternName(probe, id, was) == 0) return editPattern(id, "rename pattern", [&](Pattern& p) { p.name = name; });
  return editSong("rename pattern", [&](Song& s) {
    s.pattern(id)->name = name;
    trackmodes::followPatternName(s, id, was);
  });
}

bool Document::setPatternLength(ObjectId id, int bars, int stepsPerBar) {
  if (bars <= 0 || stepsPerBar <= 0 || bars > kMaxPatternBars || stepsPerBar > kMaxStepsPerBar) return false;
  return editPattern(id, "change pattern length", [&](Pattern& p) {
    p.bars = bars;
    p.stepsPerBar = stepsPerBar;
  });
}

bool Document::setSteps(ObjectId pattern, ObjectId channel, std::vector<uint8_t> row) {
  if (!song_.pattern(pattern) || !song_.channel(channel)) return false;
  for (auto& v : row) v = std::min<uint8_t>(v, 127);
  bool empty = std::all_of(row.begin(), row.end(), [](uint8_t v) { return v == 0; });
  return editPattern(pattern, "edit steps", [&](Pattern& p) {
    if (empty)
      p.steps.erase(channel);
    else
      p.steps[channel] = row;
  });
}

bool Document::setStep(ObjectId pattern, ObjectId channel, int step, uint8_t velocity) {
  const Pattern* p = song_.pattern(pattern);
  if (!p || step < 0) return false;
  std::vector<uint8_t> row;
  if (auto it = p->steps.find(channel); it != p->steps.end()) row = it->second;
  const int total = lanes::steps(*p, channel);  // K-255: the row's own steps
  if (step >= total) return false;
  if (static_cast<int>(row.size()) < total) row.resize(static_cast<size_t>(total), 0);
  row[static_cast<size_t>(step)] = velocity;
  return setSteps(pattern, channel, std::move(row));
}

bool Document::setNotes(ObjectId pattern, ObjectId channel, std::vector<Note> notes, const std::string& label,
                        uint64_t mergeKey) {
  if (!song_.pattern(pattern) || !song_.channel(channel)) return false;
  for (auto& n : notes) {
    n.pitch = std::clamp(n.pitch, 0, 127);
    n.velocity = std::clamp(n.velocity, 0, 127);  // GitHub #87: 0% is a note a slide can fade in
    n.start = std::max<Tick>(n.start, 0);
    n.length = std::max<Tick>(n.length, 1);
  }
  std::stable_sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) {
    return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
  });
  return editPattern(
      pattern, label,
      [&](Pattern& p) {
        if (notes.empty())
          p.notes.erase(channel);
        else
          p.notes[channel] = notes;
      },
      mergeKey);
}

bool Document::addNote(ObjectId pattern, ObjectId channel, const Note& note) {
  const Pattern* p = song_.pattern(pattern);
  if (!p) return false;
  std::vector<Note> ns;
  if (auto it = p->notes.find(channel); it != p->notes.end()) ns = it->second;
  ns.push_back(note);
  return setNotes(pattern, channel, std::move(ns), "add note");
}

// --- playlist -----------------------------------------------------------------

ObjectId Document::addClip(ObjectId pattern, int track, Tick start, Tick length) {
  if (!song_.pattern(pattern) || track < 0 || track >= kMaxPlaylistTracks || start < 0 || length < 0) return kNoId;
  if (!pastLocks_ && cliplock::locked(song_, track)) return refuseLocked(track), kNoId;  // K-581
  Clip c;
  c.id = song_.peekId();
  c.pattern = pattern;
  c.track = track;
  c.start = start;
  c.length = length;
  ObjectId id = c.id;
  size_t tracksBefore = song_.tracks.size();
  exec(std::make_unique<LambdaCommand>(
      "add clip",
      [c](Song& s) {
        s.playlist.push_back(c);
        s.nextId = std::max(s.nextId, c.id + 1);
        if (static_cast<size_t>(c.track) >= s.tracks.size()) s.tracks.resize(static_cast<size_t>(c.track) + 1);
      },
      [id, tracksBefore](Song& s) {
        s.playlist.erase(s.playlist.begin() + s.clipIndex(id));
        s.tracks.resize(tracksBefore);
        s.nextId = id;  // undo runs LIFO, so this was the latest ID
      }));
  return id;
}

bool Document::removeClip(ObjectId id) {
  int idx = song_.clipIndex(id);
  if (idx < 0) return false;
  if (!pastLocks_ && cliplock::locked(song_, id)) return refuseLocked(song_.playlist[static_cast<size_t>(idx)].track), false;  // K-581
  Clip saved = song_.playlist[static_cast<size_t>(idx)];
  exec(std::make_unique<LambdaCommand>(
      "delete clip", [id](Song& s) { s.playlist.erase(s.playlist.begin() + s.clipIndex(id)); },
      [saved, idx](Song& s) { insertAt(s.playlist, idx, saved); }));
  return true;
}

bool Document::moveClip(ObjectId id, int track, Tick start) {
  if (track < 0 || track >= static_cast<int>(song_.tracks.size()) || start < 0) return false;
  return editClip(id, "move clip", [&](Clip& c) {
    c.track = track;
    c.start = start;
  });
}

bool Document::setClipLength(ObjectId id, Tick length) {
  if (length < 0) return false;
  return editClip(id, "resize clip", [&](Clip& c) { c.length = length; });
}

bool clipLevelsOnly(const Clip& a, const Clip& b) {
  Clip x = b;
  x.gain = a.gain;
  x.pan = a.pan;  // K-414: live-patched with gain into the playing Program
  x.fadeIn = a.fadeIn, x.fadeOut = a.fadeOut;
  x.fadeInManual = a.fadeInManual, x.fadeOutManual = a.fadeOutManual;
  x.fadeInShape = a.fadeInShape, x.fadeOutShape = a.fadeOutShape;
  x.fadeInTension = a.fadeInTension, x.fadeOutTension = a.fadeOutTension;
  x.fadeInDeclick = a.fadeInDeclick, x.fadeOutDeclick = a.fadeOutDeclick;
  return x == a;
}

namespace {
// The clips an edit of several clips changed (J-196: only those, not two
// copies of the whole playlist per step; the playlist keeps its order and ids).
class ClipsEdit final : public Command {
 public:
  struct Change {
    size_t index;  // position in the playlist (checked against the id)
    Clip before, after;
  };
  ClipsEdit(std::string label, std::vector<Change> changes, uint64_t key)
      : label_(std::move(label)), changes_(std::move(changes)), key_(key) {}
  void apply(Song& s) override {
    for (const Change& c : changes_)
      if (Clip* k = at(s, c)) *k = c.after;
  }
  void revert(Song& s) override {
    for (auto it = changes_.rbegin(); it != changes_.rend(); ++it)
      if (Clip* k = at(s, *it)) *k = it->before;
  }
  std::string label() const override { return label_; }
  uint64_t mergeKey() const override { return key_; }
  bool mergeWith(const Command& next) override {
    auto* n = dynamic_cast<const ClipsEdit*>(&next);
    if (!n) return false;
    for (size_t k = 0; k < n->changes_.size(); ++k) {
      const Change& c = n->changes_[k];
      if (k < changes_.size() && changes_[k].before.id == c.before.id) {  // (a drag: the same clips each frame)
        changes_[k].after = c.after;
        continue;
      }
      auto it = std::find_if(changes_.begin(), changes_.end(), [&](const Change& q) { return q.before.id == c.before.id; });
      if (it != changes_.end()) it->after = c.after;
      else changes_.push_back(c);
    }
    return true;
  }

 private:
  static Clip* at(Song& s, const Change& c) {
    if (c.index < s.playlist.size() && s.playlist[c.index].id == c.before.id) return &s.playlist[c.index];
    return s.clip(c.before.id);
  }
  std::string label_;
  std::vector<Change> changes_;
  uint64_t key_;
};
}  // namespace

bool Document::editClips(const std::string& label, const std::function<void(std::vector<Clip>&)>& fn, uint64_t mergeKey) {
  std::vector<Clip> after = song_.playlist;
  fn(after);
  if (after.size() != song_.playlist.size()) return false;
  for (size_t i = 0; i < after.size(); ++i) {
    // J-28: every clip kind is checked against its own source. (This used to
    // require a pattern for every clip, so any song holding an audio or
    // automation clip refused every move / resize / trim of all clips.)
    const Clip& c = after[i];
    const bool valid = c.kind == ClipKind::Audio        ? song_.channel(c.source) != nullptr
                       : c.kind == ClipKind::Automation ? song_.automation(c.source) != nullptr
                                                        : song_.pattern(c.pattern) != nullptr;
    if (c.id != song_.playlist[i].id) return false;
    if (!valid && !(c == song_.playlist[i])) return false;  // untouched dangling clips don't block the edit
    after[i].track = gl::clampSafe(after[i].track, 0, static_cast<int>(song_.tracks.size()) - 1);
    after[i].start = std::max<Tick>(0, after[i].start);
    after[i].length = std::max<Tick>(0, after[i].length);
  }
  int refused = -1;  // K-581: a locked track's clips stay, the others change
  for (size_t i = 0; !pastLocks_ && i < after.size(); ++i) {
    const Clip& was = song_.playlist[i];
    const bool from = cliplock::locked(song_, was) && cliplock::changes(was, after[i]);
    if (!from && (after[i].track == was.track || !cliplock::locked(song_, after[i]))) continue;
    if (refused < 0) refused = from ? was.track : after[i].track;
    after[i] = was;
  }
  std::vector<ClipsEdit::Change> changes;
  bool levels = true;
  for (size_t i = 0; i < after.size(); ++i)
    if (!(after[i] == song_.playlist[i])) {
      levels = levels && clipLevelsOnly(song_.playlist[i], after[i]);  // J-196
      changes.push_back({i, song_.playlist[i], std::move(after[i])});
    }
  if (changes.empty()) {
    if (refused >= 0) refuseLocked(refused);
    return refused < 0;
  }
  exec(std::make_unique<ClipsEdit>(label, std::move(changes), mergeKey), true, levels);
  return true;
}

bool Document::setPlaylistTrackCount(int count) {
  int used = 0;
  for (const auto& c : song_.playlist) used = std::max(used, c.track + 1);
  if (count < used || count < 1 || count > kMaxPlaylistTracks) return false;
  editSong("change playlist track count", [&](Song& s) { s.tracks.resize(static_cast<size_t>(count)); });
  return true;
}

// --- mixer --------------------------------------------------------------------

ObjectId Document::addMixerTrack() {
  if (static_cast<int>(song_.mixer.size()) > kMaxMixerInserts) return kNoId;
  ObjectId id = song_.peekId();
  editSong("add mixer track", [&](Song& s) {
    ensureMixer(s, 0);
    MixerTrack t;
    t.id = s.allocateId();
    t.sends.push_back({s.masterId(), 1.0f, false});
    // K-224: a new track stands in the room this computer is looking at (one that still exists).
    if (s.newTrackRoom != kNoId && s.newTrackRoom != s.stage.id)
      for (const auto& r : s.stageRooms)
        if (r.id == s.newTrackRoom) t.room = r.id;
    if (s.newTrackRoom != kNoId && s.newTrackRoom == s.stage.id) t.room = s.stage.id;
    s.mixer.push_back(t);
  });
  return song_.mixerTrack(id) ? id : song_.mixer.back().id;
}

bool Document::removeMixerTrack(ObjectId id) {
  if (!song_.mixerTrack(id) || id == song_.masterId()) return false;
  editSong("delete mixer track", [&](Song& s) {
    ObjectId m = s.masterId();
    for (auto& c : s.channels) {
      if (c.mixerTrack == id) c.mixerTrack = m;
      for (ObjectId& a : c.auxOuts)
        if (a == id) a = kNoId;
    }
    for (auto& t : s.mixer) {
      bool had = false;
      for (const auto& snd : t.sends) had = had || snd.to == id;
      t.sends.erase(std::remove_if(t.sends.begin(), t.sends.end(), [&](const Send& x) { return x.to == id; }),
                    t.sends.end());
      if (had && t.sends.empty() && t.id != m) t.sends.push_back({m, 1.0f, false});
    }
    // Moved to the end first: send levels and plugin targets that name later tracks by their
    // number keep naming them (core/TrackOrder.h).
    trackorder::reorderMixer(s, trackorder::mixerOrderAfterMove(s, {id}, static_cast<int>(s.mixer.size())));
    s.mixer.erase(s.mixer.begin() + s.mixerIndex(id));
    for (auto& lf : s.lfos)
      if (lf.home == id) lf.home = kNoId;  // K-476 M4
    s.modLinks.erase(std::remove_if(s.modLinks.begin(), s.modLinks.end(),
                                    [&](const ModLink& l) { return l.owner == id || (l.sourceOwner == id && l.sourceSlot >= 0); }),
                     s.modLinks.end());
  });
  return true;
}

bool Document::setSend(ObjectId from, ObjectId to, float level) {
  const MixerTrack* src = song_.mixerTrack(from);
  if (!src || !song_.mixerTrack(to)) return false;
  bool exists = false;
  for (const auto& s : src->sends) exists = exists || s.to == to;
  if (!exists && level > 0 && !canRoute(song_, from, to)) return false;
  return editMixerTrack(
      from, level > 0 ? "route mixer track" : "unroute mixer track",
      [&](MixerTrack& t) {
        auto it = std::find_if(t.sends.begin(), t.sends.end(), [&](const Send& s) { return s.to == to; });
        if (level <= 0) {
          if (it != t.sends.end()) t.sends.erase(it);
        } else if (it != t.sends.end()) {
          it->level = std::min(level, 1.25f);
        } else {
          t.sends.push_back({to, std::min(level, 1.25f), false});
        }
      },
      exists && level > 0 ? (static_cast<uint64_t>(from) << 32 | to) ^ 0x5E4D000000000000ull : 0);
}

bool Document::setSlotPlugin(ObjectId track, int slot, const std::string& pluginType) {
  if (!fxslots::validSlot(slot)) return false;  // K-525: slots 1..50 (the list grows to reach it)
  if (!pluginType.empty()) {
    const PluginInfo* p = findPlugin(pluginType);
    if (!p || p->kind != PluginKind::Effect) return false;
  }
  const char* label = pluginType.empty() ? "remove effect" : "insert effect";
  const MixerTrack* before = song_.mixerTrack(track);
  const std::string beforeType = before && static_cast<size_t>(slot) < before->slots.size() ? before->slots[static_cast<size_t>(slot)].plugin.type : std::string();
  const bool typeChanged = before && beforeType != pluginType;
  beginGroup(label);
  bool ok = editMixerTrack(track, label, [&](MixerTrack& t) {
    fxslots::reach(t, slot);
    const MixerTrack was = typeChanged && !t.braid.empty() ? t : MixerTrack{};
    EffectSlot& s = t.slots[static_cast<size_t>(slot)];
    s = EffectSlot{};
    if (!pluginType.empty()) s.plugin = newPluginState(song_, pluginType);
    if (typeChanged && !t.braid.empty()) braid::dropReplaced(was, t);  // K-641: its Front panel knobs go with it
  });
  if (ok) {  // links to or from the replaced plugin no longer apply
    std::vector<ModLink> links = song_.modLinks;
    links.erase(std::remove_if(links.begin(), links.end(),
                               [&](const ModLink& l) {
                                 uint32_t sl = 0;
                                 return (l.owner == track && slotOf(l.index, sl) && sl == static_cast<uint32_t>(slot) &&
                                         (l.index - kSlotBase) % kSlotStride != kSlotMix) ||
                                        (l.sourceOwner == track && l.sourceSlot == slot);
                               }),
                links.end());
    setModLinks(std::move(links), label);
    // K-112D D7 (R13-01): a Smart Control mapped to the removed or replaced plugin is dropped (the
    // screen control goes back to the pane's own pick); it never drives the new plugin's parameter.
    if (typeChanged) {
      dropSmartControls(track, slot, label);
    }
  }
  endGroup();
  if (ok) notePlaced(track, slot, pluginType);
  return ok;
}

bool Document::moveSlot(ObjectId track, int from, int to) {
  const MixerTrack* mt = song_.mixerTrack(track);
  if (!mt || from < 0 || static_cast<size_t>(from) >= mt->slots.size() || !fxslots::validSlot(to)) return false;
  for (Placement& pl : placed_)  // K-112: a copy put in a free slot, then moved into place
    if (pl.owner == track && pl.slot >= 0) pl.slot = movedIndex(pl.slot, from, to);
  beginGroup("move effect");
  bool ok = editMixerTrack(track, "move effect", [&](MixerTrack& t) {
    t.braid = braid::recordAfterMove(t, [&](int slot) { return movedIndex(slot, from, to); });  // K-631
    fxslots::reach(t, to);  // K-525: a move past the last slot grows the list
    EffectSlot s = t.slots[static_cast<size_t>(from)];
    t.slots.erase(t.slots.begin() + from);
    t.slots.insert(t.slots.begin() + to, s);
  });
  if (ok) {  // links follow their plugins
    std::vector<ModLink> links = song_.modLinks;
    for (auto& l : links) {
      uint32_t sl = 0;
      if (l.owner == track && slotOf(l.index, sl)) {
        uint32_t k = (l.index - kSlotBase) % kSlotStride;
        l.index = kSlotBase + static_cast<uint32_t>(movedIndex(static_cast<int>(sl), from, to)) * kSlotStride + k;
      }
      if (l.sourceOwner == track && l.sourceSlot >= 0) l.sourceSlot = movedIndex(l.sourceSlot, from, to);
    }
    setModLinks(std::move(links), "move effect");
    // Q-8: automation clips, pattern event lanes and MIDI controller links
    // that target a slot parameter of this track follow their effect too.
    auto remap = [&](ObjectId owner, uint32_t& index) {
      uint32_t sl = 0;
      if (owner != track || !slotOf(index, sl)) return false;
      const uint32_t k = (index - kSlotBase) % kSlotStride;
      const uint32_t n = kSlotBase + static_cast<uint32_t>(movedIndex(static_cast<int>(sl), from, to)) * kSlotStride + k;
      if (n == index) return false;
      index = n;
      return true;
    };
    auto hits = [&](ObjectId owner, uint32_t index) { return remap(owner, index); };  // by value: a dry run
    bool any = false;
    for (const auto& c : song_.automations) any = any || hits(c.owner, c.index);
    for (const auto& p : song_.patterns)
      for (const auto& l : p.automation) any = any || hits(l.owner, l.index);
    for (const auto& l : song_.links) any = any || hits(l.owner, l.index);
    for (const auto& l : song_.rackAutoLanes) any = any || hits(l.owner, l.index);  // K-641
    for (const auto& c : song_.smooth.controls) {  // K-112D D7 (R13-01)
      any = any || hits(c.owner, c.index);
    }
    if (any)
      editSong("move effect", [&](Song& x) {
        for (auto& c : x.automations) remap(c.owner, c.index);
        for (auto& p : x.patterns)
          for (auto& l : p.automation) remap(l.owner, l.index);
        for (auto& l : x.links) remap(l.owner, l.index);
        for (auto& l : x.rackAutoLanes) remap(l.owner, l.index);
        for (auto& c : x.smooth.controls) {  // Smart Controls follow their plugin
          remap(c.owner, c.index);
        }
      });
  }
  endGroup();
  return ok;
}

void Document::dropSmartControls(ObjectId owner, int slot, const std::string& label) {
  auto hit = [&](const SmartControlMap& c) {
    if (c.owner != owner) {
      return false;
    }
    if (slot < 0) {
      return c.index >= kChannelPluginBase && c.index < kNoteFxBase;  // the instrument's parameters
    }
    uint32_t sl = 0;
    return slotOf(c.index, sl) && sl == static_cast<uint32_t>(slot);
  };
  bool any = false;
  for (const auto& c : song_.smooth.controls) {
    any = any || hit(c);
  }
  if (!any) {
    return;
  }
  editSong(label, [&](Song& x) {
    auto& v = x.smooth.controls;
    v.erase(std::remove_if(v.begin(), v.end(), hit), v.end());
  });
}

bool Document::setSendSidechain(ObjectId from, ObjectId to, bool sidechainOnly) {
  const MixerTrack* src = song_.mixerTrack(from);
  if (!src) return false;
  bool exists = false;
  for (const auto& sd : src->sends) exists = exists || sd.to == to;
  if (!exists) return false;
  return editMixerTrack(from, sidechainOnly ? "sidechain to mixer track" : "route mixer track", [&](MixerTrack& t) {
    for (auto& sd : t.sends)
      if (sd.to == to) sd.sidechain = sidechainOnly;
  });
}

// --- internal controller links ------------------------------------------------

void Document::setModLinks(std::vector<ModLink> after, const std::string& label) {
  const ObjectId next = keyLinksOnCopy(song_, after);  // K-476 M6
  if (after == song_.modLinks && next == song_.nextId) return;
  exec(std::make_unique<ModLinksCommand>(label, song_.modLinks, std::move(after), 0, song_.nextId, next, replaced_));
}

bool Document::setModLink(const ModLink& link) {
  linkRefusal_.clear();
  if (!describeParam(song_, {link.owner, link.index})) return false;
  if (!isControllerSource(song_, link.sourceOwner, link.sourceSlot)) return false;
  std::vector<ModLink> links = song_.modLinks;
  // K-247: the link it replaces: the same LFO's link to the target, or the target's one other link.
  auto same = [&](const ModLink& l) {
    if (l.owner != link.owner || l.index != link.index || l.isLfo() != link.isLfo()) return false;
    return !link.isLfo() || l.sourceOwner == link.sourceOwner;
  };
  if (std::string why; lfo::wouldLoop(song_, link, &why)) {  // (it leaves out the link being replaced)
    linkRefusal_ = why;
    return false;
  }
  bool replaced = false;
  for (auto& l : links)
    if (same(l)) {
      const ObjectId keep = l.id;  // K-476 M6: the link it replaces keeps its id
      l = link;
      if (l.id == kNoId) l.id = keep;
      replaced = true;
    }
  if (!replaced) links.push_back(link);
  undo_.breakMerge();
  setModLinks(std::move(links), link.isLfo() ? "link LFO" : "link to controller");
  undo_.breakMerge();
  return true;
}

bool Document::removeModLink(ParamId target) {
  std::vector<ModLink> links = song_.modLinks;
  auto it = std::remove_if(links.begin(), links.end(),
                           [&](const ModLink& l) { return l.owner == target.owner && l.index == target.index && !l.isLfo(); });
  if (it == links.end()) return false;
  links.erase(it, links.end());
  undo_.breakMerge();
  setModLinks(std::move(links), "remove controller link");
  undo_.breakMerge();
  return true;
}

bool Document::editModLink(ParamId target, const std::string& label, const std::function<void(ModLink&)>& fn,
                           uint64_t mergeKey) {
  std::vector<ModLink> links = song_.modLinks;
  ModLink* l = nullptr;
  for (auto& x : links)
    if (x.owner == target.owner && x.index == target.index && !x.isLfo()) l = &x;
  if (!l) return false;
  const ObjectId keep = l->id;
  fn(*l);
  l->id = keep;  // K-476 M6
  l->owner = target.owner;  // the target identifies the link
  l->index = target.index;
  l->min = std::clamp(l->min, 0.0f, 1.0f);
  l->max = std::clamp(l->max, 0.0f, 1.0f);
  l->smoothMs = std::clamp(l->smoothMs, 0.0f, 10000.0f);
  if (static_cast<unsigned>(l->curve) >= static_cast<unsigned>(ModCurve::Count)) l->curve = ModCurve::Linear;
  normalizeCurveShape(l->curveShape);  // 0.7.9
  if (links == song_.modLinks) return true;
  const ObjectId next = keyLinksOnCopy(song_, links);  // K-476 M6: the first link edit keys a list loaded without ids
  exec(std::make_unique<ModLinksCommand>(label, song_.modLinks, std::move(links), mergeKey, song_.nextId, next, replaced_));
  return true;
}

// --- the LFO board (K-247) ----------------------------------------------------

namespace {
void clampLfo(SongLfo& l) {
  l.colour = std::clamp(l.colour, 0, kLfoColours - 1);
  if (static_cast<unsigned>(l.shape) >= static_cast<unsigned>(LfoShape::Count)) l.shape = LfoShape::Sine;
  if (static_cast<unsigned>(l.restart) >= static_cast<unsigned>(LfoRestart::Count)) l.restart = LfoRestart::OnPlay;
  l.pulseWidth = std::clamp(l.pulseWidth, 0.02f, 0.98f);
  l.randomSteps = std::clamp(l.randomSteps, 1, 16);
  if (l.points.size() > static_cast<size_t>(kLfoMaxPoints)) l.points.resize(static_cast<size_t>(kLfoMaxPoints));
  for (auto& p : l.points) {
    p.x = std::clamp(p.x, 0.0f, 1.0f);
    p.y = std::clamp(p.y, -1.0f, 1.0f);
    p.curve = std::clamp(p.curve, -1.0f, 1.0f);
    if (p.kind > kLfoPointStep) p.kind = kLfoPointCurve;
  }
  l.rateNote = std::clamp(l.rateNote, 0, lfo::kRateCount - 1);
  l.rateKind = std::clamp(l.rateKind, 0, 2);
  l.rateHz = std::clamp(l.rateHz, lfo::kMinHz, lfo::kMaxHz);
  l.phase = std::clamp(l.phase, 0.0f, 360.0f);
  l.depth = std::clamp(l.depth, 0.0f, 1.0f);
  l.offset = std::clamp(l.offset, -1.0f, 1.0f);
  l.smoothMs = std::clamp(l.smoothMs, 0.0f, 500.0f);
  l.fadeIn = std::clamp(l.fadeIn, 0.0f, 8.0f);
  if (l.name.size() > 32) l.name.resize(32);
  // 0.7.8: Chaos and Random.
  if (static_cast<unsigned>(l.kind) >= static_cast<unsigned>(LfoKind::Count)) l.kind = LfoKind::Lfo;
  if (l.restart == LfoRestart::EachBar && l.kind != LfoKind::Chaos) l.restart = LfoRestart::OnPlay;
  l.character = std::clamp(l.character, 0.0f, 1.0f);
  if (static_cast<unsigned>(l.trigger) >= static_cast<unsigned>(RandomTrigger::Count)) l.trigger = RandomTrigger::Tempo;
  l.quantise = l.quantise < 2 ? 0 : std::min(l.quantise, 16);
  if (l.kind == LfoKind::Random) l.tempoSync = l.trigger != RandomTrigger::Hz;  // (its rate follows the trigger)
  // K-476 M2: an Envelope's settings.
  l.attackMs = std::clamp(l.attackMs, 0.0f, 10000.0f);
  l.decayMs = std::clamp(l.decayMs, 0.0f, 10000.0f);
  l.sustain = std::clamp(l.sustain, 0.0f, 1.0f);
  l.releaseMs = std::clamp(l.releaseMs, 0.0f, 10000.0f);
  l.velAmount = std::clamp(l.velAmount, 0.0f, 1.0f);
  if (l.kind == LfoKind::Envelope) l.unipolar = true, l.restart = LfoRestart::EachNote;
}
}  // namespace

void Document::setLfoBoard(std::vector<SongLfo> lfos, std::vector<ModLink> links, ObjectId nextId, const std::string& label, uint64_t mergeKey) {
  {  // K-476 M6: new links get ids from the board's next id (recorded in the step, so undo gives it back)
    const ObjectId saved = song_.nextId;
    song_.nextId = std::max(nextId, saved);
    if (keyModLinks(links, song_)) nextId = song_.nextId;
    song_.nextId = saved;
  }
  if (lfos == song_.lfos && links == song_.modLinks && nextId == song_.nextId) return;
  LfoBoardCommand::State before{song_.lfos, song_.modLinks, song_.nextId};
  LfoBoardCommand::State after{std::move(lfos), std::move(links), nextId};
  if (!mergeKey) undo_.breakMerge();
  exec(std::make_unique<LfoBoardCommand>(label, std::move(before), std::move(after), mergeKey, replaced_));
  if (!mergeKey) undo_.breakMerge();
}

ObjectId Document::addLfo(SongLfo lfo, int index, const std::string& label) {
  if (song_.lfos.size() >= static_cast<size_t>(kMaxSongLfos)) return kNoId;
  lfo.id = song_.peekId();  // the id allocateId gives (collaborators' id partitions)
  clampLfo(lfo);
  if (lfo.noteChannel != kNoId && !song_.channel(lfo.noteChannel)) lfo.noteChannel = kNoId;
  if (lfo.home != kNoId && !song_.channel(lfo.home) && !song_.mixerTrack(lfo.home)) lfo.home = kNoId;  // K-476 M4
  std::vector<SongLfo> lfos = song_.lfos;
  const int n = static_cast<int>(lfos.size());
  if (index < 0 || index > n) index = n;
  lfos.insert(lfos.begin() + index, lfo);
  setLfoBoard(std::move(lfos), song_.modLinks, lfo.id + 1, label, 0);
  return lfo.id;
}

bool Document::removeLfo(ObjectId id) {
  const int i = song_.lfoIndex(id);
  if (i < 0) return false;
  std::vector<SongLfo> lfos = song_.lfos;
  lfos.erase(lfos.begin() + i);
  std::vector<ModLink> links = song_.modLinks;
  // Its links, and the links that move its own settings.
  links.erase(std::remove_if(links.begin(), links.end(), [id](const ModLink& l) { return (l.isLfo() && l.sourceOwner == id) || l.owner == id; }),
              links.end());
  setLfoBoard(std::move(lfos), std::move(links), song_.nextId, "remove LFO", 0);
  return true;
}

bool Document::editLfo(ObjectId id, const std::string& label, const std::function<void(SongLfo&)>& fn, uint64_t mergeKey) {
  const int i = song_.lfoIndex(id);
  if (i < 0) return false;
  std::vector<SongLfo> lfos = song_.lfos;
  SongLfo& l = lfos[static_cast<size_t>(i)];
  fn(l);
  l.id = id;
  clampLfo(l);
  if (l.noteChannel != kNoId && !song_.channel(l.noteChannel)) l.noteChannel = kNoId;
  if (l.home != kNoId && !song_.channel(l.home) && !song_.mixerTrack(l.home)) l.home = kNoId;  // K-476 M4
  if (lfos == song_.lfos) return true;
  setLfoBoard(std::move(lfos), song_.modLinks, song_.nextId, label, mergeKey);
  return true;
}

bool Document::moveLfo(ObjectId id, int to) {
  const int i = song_.lfoIndex(id);
  const int n = static_cast<int>(song_.lfos.size());
  if (i < 0) return false;
  to = gl::clampSafe(to, 0, n - 1);
  if (to == i) return true;
  std::vector<SongLfo> lfos = song_.lfos;
  SongLfo l = lfos[static_cast<size_t>(i)];
  lfos.erase(lfos.begin() + i);
  lfos.insert(lfos.begin() + to, std::move(l));
  setLfoBoard(std::move(lfos), song_.modLinks, song_.nextId, "move LFO", 0);
  return true;
}

bool Document::removeLfoLink(ObjectId lfo, ParamId target) {
  std::vector<ModLink> links = song_.modLinks;
  auto it = std::remove_if(links.begin(), links.end(), [&](const ModLink& l) {
    return l.isLfo() && l.sourceOwner == lfo && l.owner == target.owner && l.index == target.index;
  });
  if (it == links.end()) return false;
  links.erase(it, links.end());
  undo_.breakMerge();
  setModLinks(std::move(links), "remove LFO target");
  undo_.breakMerge();
  return true;
}

bool Document::editLfoLink(ObjectId lfo, ParamId target, const std::string& label, const std::function<void(ModLink&)>& fn,
                           uint64_t mergeKey) {
  std::vector<ModLink> links = song_.modLinks;
  ModLink* l = nullptr;
  for (auto& x : links)
    if (x.isLfo() && x.sourceOwner == lfo && x.owner == target.owner && x.index == target.index) l = &x;
  if (!l) return false;
  const ObjectId keep = l->id;
  fn(*l);
  l->id = keep;  // K-476 M6
  l->sourceOwner = lfo;  // the LFO and the target identify the link
  l->sourceSlot = kSongLfoSlot;
  l->sourceOutput = 0;
  l->owner = target.owner;
  l->index = target.index;
  l->min = std::clamp(l->min, 0.0f, 1.0f);
  l->max = std::clamp(l->max, 0.0f, 1.0f);
  l->amount = std::clamp(l->amount, -1.0f, 1.0f);
  l->mode = l->mode == kModAround ? kModAround : kModAbsolute;
  l->direction = std::min<uint8_t>(l->direction, kModDownOnly);
  l->smoothMs = std::clamp(l->smoothMs, 0.0f, 2000.0f);
  if (static_cast<unsigned>(l->curve) >= static_cast<unsigned>(ModCurve::Count)) l->curve = ModCurve::Linear;
  normalizeCurveShape(l->curveShape);  // 0.7.9
  if (links == song_.modLinks) return true;
  const ObjectId next = keyLinksOnCopy(song_, links);  // K-476 M6: the first link edit keys a list loaded without ids
  exec(std::make_unique<ModLinksCommand>(label, song_.modLinks, std::move(links), mergeKey, song_.nextId, next, replaced_));
  return true;
}

// --- channel note processors --------------------------------------------------

namespace {
// K-630: the switched-off bits follow their effects when one is added, removed or moved.
uint32_t offInserted(uint32_t off, int at, bool isOff = false) {
  const uint32_t low = (1u << at) - 1u;
  return (off & low) | ((off & ~low) << 1) | (isOff ? 1u << at : 0u);
}
uint32_t offErased(uint32_t off, int at) {
  const uint32_t low = (1u << at) - 1u;
  return (off & low) | ((off >> 1) & ~low);
}
}  // namespace

bool Document::addNoteFx(ObjectId channel, const std::string& type, int index) {
  const PluginInfo* info = findPlugin(type);
  const Channel* c = song_.channel(channel);
  if (!info || info->kind != PluginKind::NoteFx || !c || c->noteFx.size() >= static_cast<size_t>(kMaxNoteFx)) return false;
  int n = static_cast<int>(c->noteFx.size());
  if (index < 0 || index > n) index = n;
  beginGroup("add note effect");
  editChannel(channel, "add note effect", [&](Channel& x) {
    x.noteFx.insert(x.noteFx.begin() + index, defaultPluginState(type));
    x.noteFxOff = offInserted(x.noteFxOff, index);
  });
  std::vector<ModLink> links = song_.modLinks;
  for (auto& l : links) {
    uint32_t fx = 0;
    if (l.owner == channel && noteFxOf(l.index, fx) && fx >= static_cast<uint32_t>(index)) l.index += kNoteFxStride;
  }
  setModLinks(std::move(links), "add note effect");
  endGroup();
  return true;
}

bool Document::removeNoteFx(ObjectId channel, int index) {
  const Channel* c = song_.channel(channel);
  if (!c || index < 0 || index >= static_cast<int>(c->noteFx.size())) return false;
  beginGroup("remove note effect");
  editChannel(channel, "remove note effect", [&](Channel& x) {
    x.noteFx.erase(x.noteFx.begin() + index);
    x.noteFxOff = offErased(x.noteFxOff, index);
  });
  std::vector<ModLink> links;
  for (auto l : song_.modLinks) {
    uint32_t fx = 0;
    if (l.owner == channel && noteFxOf(l.index, fx)) {
      if (fx == static_cast<uint32_t>(index)) continue;
      if (fx > static_cast<uint32_t>(index)) l.index -= kNoteFxStride;
    }
    links.push_back(l);
  }
  setModLinks(std::move(links), "remove note effect");
  endGroup();
  return true;
}

bool Document::moveNoteFx(ObjectId channel, int from, int to) {
  const Channel* c = song_.channel(channel);
  int n = c ? static_cast<int>(c->noteFx.size()) : 0;
  if (!c || from < 0 || to < 0 || from >= n || to >= n) return false;
  if (from == to) return true;
  beginGroup("move note effect");
  editChannel(channel, "move note effect", [&](Channel& x) {
    PluginState p = x.noteFx[static_cast<size_t>(from)];
    x.noteFx.erase(x.noteFx.begin() + from);
    x.noteFx.insert(x.noteFx.begin() + to, p);
    const bool off = !x.noteFxOn(static_cast<size_t>(from));
    x.noteFxOff = offInserted(offErased(x.noteFxOff, from), to, off);
  });
  std::vector<ModLink> links = song_.modLinks;
  for (auto& l : links) {
    uint32_t fx = 0;
    if (l.owner == channel && noteFxOf(l.index, fx)) {
      uint32_t k = (l.index - kNoteFxBase) % kNoteFxStride;
      l.index = kNoteFxBase + static_cast<uint32_t>(movedIndex(static_cast<int>(fx), from, to)) * kNoteFxStride + k;
    }
  }
  setModLinks(std::move(links), "move note effect");
  endGroup();
  return true;
}

// K-630: a copy of an effect (its settings and its switch) goes right behind it.
bool Document::copyNoteFx(ObjectId channel, int from, int to) {
  const Channel* c = song_.channel(channel);
  if (!c || from < 0 || from >= static_cast<int>(c->noteFx.size())) return false;
  const PluginState st = c->noteFx[static_cast<size_t>(from)];
  const bool on = c->noteFxOn(static_cast<size_t>(from));
  if (to < 0) to = from + 1;
  beginGroup("copy note effect");
  const bool ok = addNoteFx(channel, st.type, to);
  if (ok) {
    setNoteFxState(channel, to, st, "copy note effect");
    if (!on) setNoteFxOn(channel, to, false);
  }
  endGroup();
  return ok;
}

bool Document::setNoteFxOn(ObjectId channel, int index, bool on) {
  const Channel* c = song_.channel(channel);
  if (!c || index < 0 || index >= static_cast<int>(c->noteFx.size())) return false;
  if (c->noteFxOn(static_cast<size_t>(index)) == on) return true;
  return editChannel(channel, on ? "switch note effect on" : "switch note effect off", [&](Channel& x) {
    if (on) x.noteFxOff &= ~(1u << index);
    else x.noteFxOff |= 1u << index;
  });
}

bool Document::setNoteFxState(ObjectId channel, int index, const PluginState& state, const std::string& label,
                              uint64_t mergeKey) {
  const Channel* c = song_.channel(channel);
  if (!c || index < 0 || index >= static_cast<int>(c->noteFx.size())) return false;
  PluginState st = state;
  normalizePluginState(st);
  return editChannel(channel, label, [&](Channel& x) { x.noteFx[static_cast<size_t>(index)] = st; }, mergeKey);
}

// --- song ---------------------------------------------------------------------

bool Document::setPpq(int ppq, int* roundedOut) {
  if (!isValidPpq(ppq)) return false;
  if (roundedOut) *roundedOut = countPpqRoundings(song_, ppq);
  if (ppq == song_.ppq) return true;
  // Rescaling can round, so revert restores an exact snapshot.
  const PastLocks whole(*this);  // K-581: every clip stays at its beat
  editSong("change PPQ", [ppq](Song& s) { changePpq(s, ppq); });
  return true;
}

bool Document::setTimeSignature(int num, int den, bool alsoPatterns) {
  if (num < 1 || num > 16 || (den != 2 && den != 4 && den != 8 && den != 16)) return false;
  editSong("change time signature", [num, den, alsoPatterns](Song& s) {
    const int oldNum = s.timeSigNum, oldDen = s.timeSigDen;
    for (auto& p : s.patterns) {
      if (!alsoPatterns && !p.ownMeter() && (oldNum != num || oldDen != den)) {
        p.meterNum = oldNum;  // K-179: pinned, so its length stays
        p.meterDen = oldDen;
      }
      if (p.meterNum == num && p.meterDen == den) p.meterNum = p.meterDen = 0;  // follows the song again
    }
    s.timeSigNum = num;
    s.timeSigDen = den;
  });
  return true;
}

void Document::setInfo(const SongInfo& info) {
  editSong("edit song info", [&info](Song& s) { s.info = info; });
}

}  // namespace gl
