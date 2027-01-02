// Gridline — parameter addressing (AU-01). Every automatable value in a project
// is reachable through a ParamId, so automation, controller links, undo and the
// UI share one path to it.
#pragma once
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "PluginInfo.h"
#include "Song.h"

namespace gl {

// Owner object + parameter index within that owner.
struct ParamId {
  ObjectId owner = kNoId;
  uint32_t index = 0;

  uint64_t packed() const { return (static_cast<uint64_t>(owner) << 32) | index; }
  static ParamId unpack(uint64_t v) { return {static_cast<ObjectId>(v >> 32), static_cast<uint32_t>(v)}; }
  bool operator==(const ParamId& o) const { return owner == o.owner && index == o.index; }
  bool operator!=(const ParamId& o) const { return !(*this == o); }
};

// Parameter index layout per owner kind:
//   song         SongParam
//   channel      ChannelParam, then generator plugin params at kChannelPluginBase + k,
//                note processor params at kNoteFxBase + fx*kNoteFxStride + k,
//                MIDI controllers at kChannelCcBase + cc
//   mixer track  MixerParam, then slot params at kSlotBase + slot*kSlotStride + k,
//                slot mix at kSlotBase + slot*kSlotStride + kSlotMix
// GrooveAccent (K-152): how much of the groove's accents plays (SongGroove::accent), automatable like swing.
enum class SongParam : uint32_t { Tempo = 0, Swing, MasterPitch, GrooveAccent, Count };
// Sustain: the channel's sustain pedal (CC 64), down at 1. Recorded from a keyboard's pedal and
// automatable: the instrument gets CC 64 when it moves, and while it is down Gridline holds the
// channel's note-offs (Settings > MIDI > Pedals > Sustain holds notes).
// Transpose (K-411): whole-semitone channel transpose (-48..48 st), applied to every native and
// installed instrument (MIDI note transpose with active-note tracking for installed plugins).
enum class ChannelParam : uint32_t { Volume = 0, Pan, Mute, Pitch, Sustain, Transpose, Count };
// ChannelParam::Pitch is in cents (Channel::pitchCents), -2400..2400: the same span as the
// whole-semitone knob before 0.7.7 (-24..24), so automation saved then means the same pitch.
inline constexpr double kChannelPitchMaxCents = 2400.0;
inline constexpr int kChannelBendRangeMax = 48;
inline constexpr int kChannelTransposeMax = 48;

// K-411: true when a linear continuous parameter is a coarse semitone pitch / transpose control
// (unit "st" with integer endpoints spanning at least 4 semitones). These step in whole semitones
// by default on drag and wheel; holding a fine modifier (Shift / Alt / Ctrl-drag) allows fine values.
inline bool isSemitonePitchParam(const ParamDesc& d) {
  if (d.kind != ParamKind::Continuous || d.scale != ParamScale::Linear || d.unit != "st") return false;
  if (d.max - d.min < 4.0) return false;
  return std::fabs(d.min - std::round(d.min)) < 1e-6 && std::fabs(d.max - std::round(d.max)) < 1e-6;
}
inline double snapSemitonePitch(const ParamDesc& d, double v, bool fine) {
  if (!fine && isSemitonePitchParam(d)) return d.clamp(std::round(v));
  return d.clamp(v);
}
enum class MixerParam : uint32_t {
  Volume = 0, Pan, StereoSep, Mute,
  // Strip EQ (MixerTrack::eqGain / eqFreq / eqQ), bands low · mid · high.
  EqLowGain, EqMidGain, EqHighGain, EqLowFreq, EqMidFreq, EqHighFreq, EqLowQ, EqMidQ, EqHighQ,
  Depth,  // Stage distance (MixerTrack::depth), 0..1
  Focus,  // Stage focus (MixerTrack::focus), -1..1
  // K-480 surround (appended: saved by index). Listed for automation only in a surround project.
  Azimuth,  // MixerTrack::az, -180..180 degrees (automation takes the shorter way round)
  Spread,   // MixerTrack::spread, 0..1
  SubSend,  // MixerTrack::sub, 0..1
  Count
};
inline constexpr uint32_t kChannelPluginBase = 100;
inline constexpr uint32_t kLayerMacroBase = 60;  // K-169: a layer's macro knobs, kLayerMacroBase + 0..7
inline constexpr uint32_t kSlotBase = 1000;
inline constexpr uint32_t kSlotStride = 1000;  // schema v6 (was 100: effects with 99+ params aliased)
inline constexpr uint32_t kSlotMix = 999;
inline constexpr uint32_t kSlotEnable = 998;  // slot on/off (toggle)
inline constexpr uint32_t kSendBase = 200;    // mixer track: send level to mixer index d at kSendBase + d
inline constexpr uint32_t kNoteFxBase = 5000;
inline constexpr uint32_t kNoteFxStride = 200;
inline constexpr int kMaxNoteFx = 8;  // note processors per channel
inline constexpr uint32_t kChannelCcBase = 8000;
inline bool isChannelCc(uint32_t index) { return index >= kChannelCcBase && index < kChannelCcBase + 128; }

inline ParamId songParam(SongParam p) { return {kSongId, static_cast<uint32_t>(p)}; }
inline ParamId channelParam(ObjectId ch, ChannelParam p) { return {ch, static_cast<uint32_t>(p)}; }
inline ParamId layerMacroParam(ObjectId layer, int k) { return {layer, kLayerMacroBase + static_cast<uint32_t>(k)}; }
inline ParamId channelPluginParam(ObjectId ch, int k) { return {ch, kChannelPluginBase + static_cast<uint32_t>(k)}; }
inline ParamId noteFxParam(ObjectId ch, int fx, int k) {
  return {ch, kNoteFxBase + static_cast<uint32_t>(fx) * kNoteFxStride + static_cast<uint32_t>(k)};
}
inline ParamId channelCcParam(ObjectId ch, int cc) { return {ch, kChannelCcBase + static_cast<uint32_t>(cc)}; }
inline ParamId mixerParam(ObjectId t, MixerParam p) { return {t, static_cast<uint32_t>(p)}; }
inline ParamId slotParam(ObjectId t, int slot, int k) {
  return {t, kSlotBase + static_cast<uint32_t>(slot) * kSlotStride + static_cast<uint32_t>(k)};
}
inline ParamId slotMixParam(ObjectId t, int slot) { return slotParam(t, slot, static_cast<int>(kSlotMix)); }
inline ParamId slotEnableParam(ObjectId t, int slot) { return slotParam(t, slot, static_cast<int>(kSlotEnable)); }
// Level of the send from mixer track t to the track at mixer index `destIndex`.
inline ParamId sendParam(ObjectId t, int destIndex) { return {t, kSendBase + static_cast<uint32_t>(destIndex)}; }

// GitHub #109: MIDI controllers a channel sends its instrument (Channel::midiCc); CC 64 is ChannelParam::Sustain.
bool channelCcAllowed(int cc);
std::string midiCcName(int cc);  // "Modulation (CC 1)", "CC 20"
const char* midiCcRefusal(int cc);  // why a number can't be one, in a sentence ("" when it can)
// Where a controller usually rests: what a MIDI reset sets (modulation 0, expression 127), centre for those with one.
constexpr int channelCcRest(int cc) {
  return cc == 7 || cc == 11 ? 127 : cc == 2 || cc == 10 || (cc >= 71 && cc <= 74) ? 64 : 0;
}
// The channel's entry for a controller, added with `value` (channelCcRest when below 0); nullptr when not allowed.
ChannelCc* ensureChannelCc(Channel& c, int cc, float value = -1);
// Takes a controller out of its channel once no lane, clip or link moves it. False: it is still in use, or not there.
bool channelCcUsed(const Song& song, ParamId id);  // automation or a link moves it
bool dropUnusedChannelCc(Song& song, ParamId id);

// Descriptor for a parameter, or nullopt if the ParamId does not resolve in `song`.
std::optional<ParamDesc> describeParam(const Song& song, ParamId id);
std::optional<double> getParam(const Song& song, ParamId id);
// Sets a clamped value. Returns false if the ParamId does not resolve.
bool setParam(Song& song, ParamId id, double value);
// J-92 parameter audit (UI thread, dev runs): called with every ParamId that
// describeParam / getParam resolve, so the editor audit can record which
// parameters an editor's controls read. nullptr (the default) = off.
using ParamReadHook = void (*)(ParamId);
void setParamReadHook(ParamReadHook hook);
// Display name including the owner, e.g. "Kick › Volume".
std::string paramDisplayName(const Song& song, ParamId id);
// K-545: the same with the setting in the interface language, for menus and rows (never stored: a clip's name stays English).
std::string paramShownName(const Song& song, ParamId id);
// All parameters currently present in the song (song params, then per channel).
std::vector<ParamId> listParams(const Song& song);

// --- internal controller links (UI queries) ---------------------------------
// One controller output that links can use as a source.
struct ControllerOutput {
  ObjectId owner = kNoId;  // channel or mixer track
  int slot = -1;           // -1 = channel instrument, else mixer slot
  int output = 0;
  std::string label;       // e.g. "Insert 1 › Peak Follower › Peak"
};
// Every controller output present in the song (channels first, then mixer slots).
std::vector<ControllerOutput> listControllerOutputs(const Song& song);
// Display name of a link source ("?" when it does not resolve).
std::string controllerOutputName(const Song& song, ObjectId owner, int slot, int output);
// 0.7.9: whether the engine applies an internal controller link (Peak Follower, X-Y Pad,
// Envelope Mod, Formula Mod, LFO, a macro, ...) to this parameter. True for every resolvable
// parameter in the song, including song settings (tempo, swing, master pitch, groove accents).
bool internalLinkApplies(const Song& song, ParamId id);
// True when an enabled internal controller link drives the parameter (knobs
// draw a marker and show the live value instead of the stored one).
bool isModulated(const Song& song, ParamId id);
// GitHub #60: whether a control shows the engine's live value of a parameter (`live`: the engine
// has one) instead of the stored one, as every plugin knob does: never while it is being edited;
// when an internal controller drives it always (controllers run with the transport stopped);
// when automation drives it while the song plays.
bool showsLiveValue(const Song& song, ParamId id, bool live, bool playing, bool editing);

// Linear ramp to the latest target over a fixed number of samples, so value
// jumps don't click. Realtime-safe (no allocation).
class Smoother {
 public:
  void reset(double value) { cur_ = target_ = value; left_ = 0; }
  void setRampSamples(int n) { ramp_ = n > 0 ? n : 1; }
  void setTarget(double v) {
    if (v == target_) return;
    target_ = v;
    left_ = ramp_;
    step_ = (target_ - cur_) / ramp_;
  }
  double next() {
    if (left_ > 0) {
      cur_ += step_;
      if (--left_ == 0) cur_ = target_;
    }
    return cur_;
  }
  double current() const { return cur_; }
  bool ramping() const { return left_ > 0; }

 private:
  double cur_ = 0.0, target_ = 0.0, step_ = 0.0;
  int ramp_ = 64, left_ = 0;
};

// Single-producer/single-consumer lock-free queue of parameter changes from
// the UI/control thread to the audio thread (the "value bus").
struct ParamChange {
  ParamId id;
  double value = 0.0;
};

class ParamBus {
 public:
  explicit ParamBus(size_t capacityPow2 = 1024) : buf_(capacityPow2), mask_(capacityPow2 - 1) {}
  bool push(const ParamChange& c) {  // producer thread
    size_t h = head_.load(std::memory_order_relaxed);
    if (h - tail_.load(std::memory_order_acquire) >= buf_.size()) return false;  // full
    buf_[h & mask_] = c;
    head_.store(h + 1, std::memory_order_release);
    return true;
  }
  bool pop(ParamChange& out) {  // consumer (audio) thread
    size_t t = tail_.load(std::memory_order_relaxed);
    if (t == head_.load(std::memory_order_acquire)) return false;
    out = buf_[t & mask_];
    tail_.store(t + 1, std::memory_order_release);
    return true;
  }

 private:
  std::vector<ParamChange> buf_;
  size_t mask_;
  std::atomic<size_t> head_{0}, tail_{0};
};

}  // namespace gl
