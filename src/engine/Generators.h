// Gridline — instrument (generator) runtime. One instance per channel, used
// only by the audio thread (or the offline renderer).
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <atomic>
#include <cmath>
#include <memory>
#include <vector>
#include "../core/HarmonySpan.h"
#include "../core/PluginInfo.h"
#include "../core/Types.h"
#include "Sample.h"

namespace gl {
class RegionActivity;  // J-186 (RegionActivity.h)

struct AutomationLane;
class TempoMap;  // core/Automation.h

// J-159: a pattern / arrangement lane on one of the instrument's own parameters, for
// instruments that evaluate their automation themselves (Generator::wantsLanes): the
// normalized value at transport tick t is lane->valueAt(t - origin).
struct ParamLane {
  int param = 0;
  const AutomationLane* lane = nullptr;
  double origin = 0;
};
inline constexpr int kMaxParamLanes = 128;

// Notes held on numbered MIDI ports (0..255) during the current block: MIDI Out
// channels publish the notes they play on their port, effects with a MIDI
// input (the pitch corrector's MIDI / harmonize modes) read them. Owned by the
// engine, touched only by the audio thread.
struct MidiPortBus {
  static constexpr int kPorts = 256;
  // Relaxed atomics: MIDI Out channels may render on different worker threads
  // (the readers run in mixer tasks ordered after them by the task graph).
  std::array<std::array<std::atomic<uint8_t>, 128>, kPorts> vel{};  // 0 = released, else velocity 1..127
  std::array<std::atomic<bool>, kPorts> used{};
  void set(int port, int note, int velocity) {
    if (port < 0 || port >= kPorts || note < 0 || note > 127) return;
    vel[static_cast<size_t>(port)][static_cast<size_t>(note)].store(static_cast<uint8_t>(std::clamp(velocity, 0, 127)),
                                                                     std::memory_order_relaxed);
    if (velocity > 0) used[static_cast<size_t>(port)].store(true, std::memory_order_relaxed);
  }
  uint8_t get(int port, int note) const {
    if (port < 0 || port >= kPorts || note < 0 || note > 127) return 0;
    return vel[static_cast<size_t>(port)][static_cast<size_t>(note)].load(std::memory_order_relaxed);
  }
  // Start of a block (audio thread, before any task): publishers re-announce
  // what they still hold.
  void beginBlock() {
    for (size_t p = 0; p < used.size(); ++p)
      if (used[p].load(std::memory_order_relaxed)) {
        for (auto& v : vel[p]) v.store(0, std::memory_order_relaxed);
        used[p].store(false, std::memory_order_relaxed);
      }
  }
};

// J-165: every note that started in the current block, with its sample offset:
// sequenced and live notes reaching a channel's instrument (after its note
// processors), audio clip starts (song mode) and notes from the MIDI input.
// Filled by the engine on the audio thread before the mixer graph runs, so
// effects (Tideline's note trigger) read it complete. Fixed size; extra hits
// in one block are dropped.
struct NoteHitBus {
  enum Kind : uint8_t { Note = 0, ClipStart, Input };
  struct Hit {
    uint32_t channel = 0;  // Channel::id (Input: the channel the note was routed to, 0 = none)
    int16_t offset = 0;    // sample in the block
    int16_t port = -1;     // MIDI Out port of the channel (gl.midiout), else -1
    uint8_t note = 0;      // 0..127 (clip starts: 0)
    uint8_t kind = Note;
  };
  static constexpr int kMax = 512;
  std::array<Hit, kMax> hits{};
  int count = 0;
  void clear() { count = 0; }
  void add(uint32_t channel, int offset, int note, int port, Kind kind) {
    if (count >= kMax) return;
    Hit& h = hits[static_cast<size_t>(count++)];
    h.channel = channel;
    h.offset = static_cast<int16_t>(std::clamp(offset, 0, 32767));
    h.port = static_cast<int16_t>(port);
    h.note = static_cast<uint8_t>(std::clamp(note, 0, 127));
    h.kind = kind;
  }
};

// A parameter's value from frame `offset` of the block on (its value at frame 0 is in the state).
struct ParamStep {
  int param, offset;
  float value;
};

struct ProcessContext {
  double sampleRate = 44100.0;
  double tempo = 140.0;
  int ppq = 96;
  double tick = 0;       // song/pattern position at the start of the block
  bool playing = false;  // transport running
  MidiPortBus* ports = nullptr;  // engine's MIDI port notes (null offline / in previews)
  const NoteHitBus* hits = nullptr;  // J-165: notes started in this block (null outside the engine)
  // Transport details for hosted plugins (time info).
  int tsNum = 4, tsDen = 4;            // time signature
  // K-179: the bar line at or before `tick` and its 0-based number (song meter changes, or the
  // pattern's meter); barStart < 0: not known (one meter, from the start).
  double barStart = -1;
  int64_t barIndex = 0;
  bool looping = false;                // playback wraps from loopEnd back to loopStart (ticks)
  double loopStart = 0, loopEnd = 0;
  bool recording = false;
  double punchIn = 0, punchOut = 0;    // J-159: recording only from punchIn to punchOut (ticks; punchOut <= punchIn: no punch)
  bool offline = false;                // offline render (export), faster than real time
  int interp = 0;                      // offline render: sampler interpolation (RenderInterp; 0 = linear)
  bool jumped = false;                 // the position jumped (play, seek, loop wrap) in this block
  // J-159: while playing, the lanes on this instrument's parameters (only for instruments
  // whose wantsLanes() is true; the engine still applies them per control block too).
  const ParamLane* lanes = nullptr;
  int laneCount = 0;
  // Automated values inside the block, in time order (only for plugins whose takesParamSteps() is true).
  const ParamStep* steps = nullptr;
  int stepCount = 0;
  // K-170: this block's audio device input (one buffer per input channel, the block's n frames,
  // after the input jitter buffer). Null offline, in previews and with no input device open.
  const float* const* deviceIn = nullptr;
  int deviceInCount = 0;
  // K-170: extra device output pairs a generator may write straight to (Generator::directOutput);
  // 0 where the audio driver has none (only the ASIO driver opens extra pairs today).
  int directOutPairs = 0;
  // 0.8.0: in song mode, the tempo map the transport runs on (tempo automation, a followed host's
  // tempo), for an instrument that plays audio in time with the song (seconds at `tick`:
  // songMap->secondsAt). Null in pattern and live mode, offline pattern renders and previews.
  // Owned by the program (read-only; valid for the process() call).
  const TempoMap* songMap = nullptr;
  // K-477 H1: the song's chords and keys (song mode; null in pattern and live mode, previews and
  // single-plugin builds), sorted spans owned by the program. A plugin that follows the chord lane reads
  // harmonyAt(tick): plain data, no allocation, valid for the process() call.
  const HarmonySpan* harmony = nullptr;
  int harmonyCount = 0;
  const HarmonySpan* harmonyAt(double t) const { return harmonySpanAt(harmony, harmonyCount, t); }
};

// Lock-free ring of outgoing MIDI messages (audio thread → UI thread).
struct MidiOutRing {
  struct Msg {
    uint8_t s, a, b;
  };
  static constexpr size_t kSize = 1024;
  Msg buf[kSize];
  std::atomic<size_t> head{0}, tail{0};
  void push(uint8_t s, uint8_t a, uint8_t b) {
    size_t h = head.load(std::memory_order_relaxed);
    if (h - tail.load(std::memory_order_acquire) >= kSize) return;
    buf[h % kSize] = {s, a, b};
    head.store(h + 1, std::memory_order_release);
  }
  bool pop(Msg& m) {
    size_t t = tail.load(std::memory_order_relaxed);
    if (t == head.load(std::memory_order_acquire)) return false;
    m = buf[t % kSize];
    tail.store(t + 1, std::memory_order_release);
    return true;
  }
};

// Pack-defined prepared data (parsed tables, compiled formulas, hosted
// plugin graphs…). Built on the UI thread, read-only on the audio thread.
struct AuxData {
  virtual ~AuxData() = default;
  // K-471 P5: true when `o` holds the same data. Only for data worked out of the plugin's stored text
  // alone; the default says no, so a changed parameter builds the program.
  virtual bool same(const AuxData& o) const { return this == &o; }
};

struct InsSettings;  // engine/ChannelIns.h

// Data an instrument needs besides its parameters, prepared on the UI thread.
struct ChannelAux {
  std::vector<SamplePtr> samples;  // sampler: [0]; drum pads: one per pad (may be null)
  std::vector<int64_t> slices;     // slicer: slice start frames
  std::shared_ptr<const AuxData> custom;  // pack data (see packs::prepareAux)
  // Channel instrument envelopes / filter (PluginState::ins, J-33); null = none.
  std::shared_ptr<const InsSettings> ins;
  SamplePtr sample(size_t i = 0) const { return i < samples.size() ? samples[i] : nullptr; }
};

namespace singing {
struct SungNote;
}

// Per-note properties beyond pitch and velocity (piano-roll note properties).
// All values are neutral by default.
struct NoteProps {
  // K-603: what the note sings (core/SingVoice.h), null = nothing said. The program that sent the note owns it, as `tracker`.
  const singing::SungNote* sung = nullptr;
  float pan = 0;         // -1 (left) .. 1 (right)
  float release = 0.5f;  // release velocity 0..1
  float modX = 0.5f;     // instrument-defined 0..1 (sampler: filter cutoff), 0.5 = neutral
  float modY = 0.5f;     // instrument-defined 0..1 (sampler: filter resonance), 0.5 = neutral
  int color = 0;         // colour group / MIDI channel 0..15
  // J-180: semitones of the note-on pitch beyond the note's key: the note's fine pitch plus the
  // channel / master pitch. Key-mapped instruments (slices, pads, kit pieces) pick what they play
  // by noteKey() and tune it by the rest, so a fine-pitched note never lands on another key.
  float detune = 0;
  // K-76: the tracker cells of an imported module note (core/TrackerStream.h), null = none. The
  // program that sent the note owns them; they stay valid until the process() call that fires the
  // note returns, so an instrument that needs them later copies them.
  const uint8_t* tracker = nullptr;
  uint32_t trackerLen = 0;
  // K-144: the note's starting expression (MPE): pressure 0..1 and timbre 0..1 (0.5 = centre).
  float pressure = 0, timbre = 0.5f;
  bool neutral() const {
    return pan == 0 && release == 0.5f && modX == 0.5f && modY == 0.5f && color == 0 && detune == 0 && tracker == nullptr && sung == nullptr && pressure == 0 &&
           timbre == 0.5f;
  }
};
// J-180: the key a note was written on (its pitch without the detune).
inline int noteKey(double pitch, const NoteProps& p) { return static_cast<int>(std::lround(pitch - static_cast<double>(p.detune))); }

// Linear pitch glide helper for voices (slide notes, porta). Advance once per sample.
struct PitchGlide {
  double step = 0, to = 0;
  int64_t left = 0;
  void start(double from, double target, double seconds, double sampleRate) {
    left = std::max<int64_t>(1, static_cast<int64_t>(seconds * sampleRate));
    to = target;
    step = (target - from) / static_cast<double>(left);
  }
  bool active() const { return left > 0; }
  // Moves `pitch` one sample along the glide.
  void advance(double& pitch) {
    if (left <= 0) return;
    pitch = --left == 0 ? to : pitch + step;
  }
  // K-144: moves `pitch` `samples` samples along the glide at once (voices that update their
  // pitch once per control period).
  void advance(double& pitch, int64_t samples) {
    if (left <= 0 || samples <= 0) return;
    if (samples >= left) {
      left = 0;
      pitch = to;
      return;
    }
    left -= samples;
    pitch += step * static_cast<double>(samples);
  }
  void stop() { left = 0; }
};

// GitHub #87: one voice's velocity glide (slide notes glide the velocity of the notes they slide):
// a gain on the voice's output, the note's new velocity level over the level it started with
// (Generator::velocityLevel), ramped linearly per sample. Generator::velVoice keeps it up to date
// with its note; a voice that never had one stays at exactly 1 (off()).
struct VoiceVel {
  uint32_t id = 0;   // the note it follows
  bool seen = false;
  uint32_t seq = 0;  // the glide last taken from the note
  int delay = 0;     // samples before the ramp starts (instruments that render whole blocks)
  int64_t left = 0;  // samples of the ramp to go
  double g = 1, to = 1, step = 0;
  bool choked = false;  // K-567 b: faded out for good (Generator::chokeNote)
  bool on() const { return g != 1.0 || left > 0 || delay > 0; }
  float next() {
    if (delay > 0) {
      --delay;
      return static_cast<float>(g);
    }
    if (left > 0) g = --left == 0 ? to : g + step;
    return static_cast<float>(g);
  }
};

// K-193: one voice's own response to its note's pressure and timbre (the level and brightness
// responses, per note). A voice keeps one of these; the instrument calls
// Generator::exprVoice(vx, id) at the start of each render() for each sounding voice, then
// vx.apply(l, r) (or vx.apply(m)) on the voice's samples while vx.on. Notes without expression
// leave vx.on false and their samples untouched. A note that ends keeps its last values for its
// release. Level: up to +6 dB per unit; brightness: a high shelf at about 1.5 kHz, +-9 dB per unit;
// both smoothed per sample over about 5 ms, as the channel-wide response.
struct VoiceExpr {
  bool on = false;
  bool seen = false;    // tracks a note (id)
  uint32_t id = 0;
  float lt = 0, bt = 0;  // targets: level 0..1, brightness -1..1
  float lc = 0, bc = 0;  // current
  float g = 1, hg = 1;   // gains of lc, bc
  float coef = 0, shelfA = 0;
  float sl = 0, sr = 0;  // the shelf's low-pass state
  VoiceVel vel;          // GitHub #87: the note's velocity glide (1 without one)
  void step() {
    const float dl = (lt - lc) * coef, db = (bt - bc) * coef;
    if (dl != 0 || db != 0) {
      lc += dl;
      bc += db;
      g = std::exp2(lc);
      hg = std::exp2(bc * 1.5f);
    }
  }
  template <class T>
  void apply(T& l, T& r) {
    step();
    sl += (static_cast<float>(l) - sl) * shelfA;
    sr += (static_cast<float>(r) - sr) * shelfA;
    const float v = vel.next();
    l = static_cast<T>((sl + (static_cast<float>(l) - sl) * hg) * g * v);
    r = static_cast<T>((sr + (static_cast<float>(r) - sr) * hg) * g * v);
  }
  template <class T>
  void apply(T& m) {
    step();
    sl += (static_cast<float>(m) - sl) * shelfA;
    const float v = vel.next();
    m = static_cast<T>((sl + (static_cast<float>(m) - sl) * hg) * g * v);
  }
};

class Generator {
 public:
  virtual ~Generator() = default;

  // Events for the next process() call, at sample offsets within that block.
  // `id` identifies the note for its later noteOff. pitch is fractional MIDI.
  void noteOn(uint32_t id, double pitch, float velocity, int offset) { push(Ev::make(Ev::On, id, pitch, velocity, offset)); }
  // Note-on with per-note properties (pan, release velocity, mod X/Y, colour).
  void noteOn(uint32_t id, double pitch, float velocity, int offset, const NoteProps& props) {
    Ev e = Ev::make(Ev::On, id, pitch, velocity, offset);
    e.props = props;
    e.hasProps = !props.neutral();
    push(e);
  }
  void noteOff(uint32_t id, int offset) { push(Ev::make(Ev::Off, id, 0, 0, offset)); }
  void allNotesOff(int offset) { push(Ev::make(Ev::AllOff, 0, 0, 0, offset)); }
  // Glides the sounding note `id` to `pitch` over `seconds` (slide notes,
  // porta, mono legato). Only instruments with supportsGlide() follow it.
  void glide(uint32_t id, double pitch, double seconds, int offset) {
    Ev e = Ev::make(Ev::Glide, id, pitch, 0, offset);
    e.time = seconds;
    push(e);
  }
  // GitHub #87: glides the sounding note `id`'s velocity to `velocity` (0..1) over `seconds`, from
  // where it is (slide notes; 0 s: at once). Instruments scale the note by its velocity level
  // (velocityLevel) over the level it started at: per voice (perVoiceVelocity), through the
  // instrument's own means (ownVelocityGlide: hosted plugins with per-note volume), or else on the
  // instrument's whole output. A note started at 0% has no level to scale and stays silent.
  void glideVelocity(uint32_t id, float velocity, double seconds, int offset) {
    Ev e = Ev::make(Ev::VelGlide, id, 0, velocity, offset);
    e.time = seconds;
    push(e);
  }
  // Cuts the note `id` quickly (cut groups, polyphony limit, mono) — unlike
  // noteOff this also ends one-shot voices.
  void cut(uint32_t id, int offset) { push(Ev::make(Ev::Cut, id, 0, 0, offset)); }
  // K-567: a cut group cuts this channel at `offset`: beside its notes (cut()) everything else the
  // instrument sounds ends too. Sent before the notes' cuts, and only when cutAllMatters(); mono and the
  // voice limit never send it.
  void cutAll(int offset) { push(Ev::make(Ev::CutAll, 0, 0, 0, offset)); }
  // K-567 b: a host chokes the note `id`, sounding or let go: silent within kChokeSeconds in every instrument
  // (cut() lets most synths play their release). The id must not be used for a later note.
  void chokeNote(uint32_t id, int offset) { push(Ev::make(Ev::Choke, id, 0, 0, offset)); }
  // K-567 b: ... all of the instrument at once, its own effects too; notes sent after it play from their start.
  // Only when chokesWhole(), else chokeNote() for each note.
  void chokeAll(int offset) { push(Ev::make(Ev::ChokeAll, 0, 0, 0, offset)); }
  bool chokesWhole() const { return !wholeBlock() && auxOutputCount() == 0; }
  static constexpr double kChokeSeconds = 0.004;
  // Whether cutAll() would end anything (hosted plugins only; built-in instruments' voices are all notes).
  // `resting`: the engine leaves it out for silence now.
  virtual bool cutAllMatters(bool resting) const {
    (void)resting;
    return false;
  }
  // K-144: per-note expression of the sounding note `id` (MPE input, a note's pressure and
  // timbre lanes). Pitch moves the note through the instrument's glide unless the instrument
  // takes it itself (ownExpression). Pressure and timbre go to the instrument's own response, or
  // to the channel's generic one (level, brightness) as the channel's ExprSettings say.
  void expr(uint32_t id, ExprDim dim, float value, int offset) {
    Ev e = Ev::make(Ev::Expr, id, value, 0, offset);
    e.dim = dim;
    push(e);
  }
  // K-144: the channel's expression setting (Channel::expr). Audio thread, before process().
  void setExpression(const ExprSettings& s) { exprSet_ = s; }
  // The channel pitch (the knob in the channel strip, its fine tune and the master pitch), in
  // semitones, from the event's offset on. Notes started after it already include it in their
  // pitch; notes held then move by the change: instruments that glide follow it over `seconds`
  // (onChannelPitch; hosted plugins without per-note tuning send it as pitch bend). Audio thread.
  void channelPitch(double semis, double seconds, int offset) {
    chanPitchSent_ = semis;
    Ev e = Ev::make(Ev::ChanPitch, 0, semis, 0, offset);
    e.time = seconds;
    push(e);
  }
  // The channel pitch last given to channelPitch() (audio thread).
  double channelPitchSent() const { return chanPitchSent_; }
  // Semitones a full MIDI pitch bend means to this instrument (Channel::bendRange; audio thread).
  void setChannelBendRange(int semis) { chanBendRange_ = std::clamp(semis, 1, 48); }
  // K-144: an expression value of a held note, as last received (Pitch: semitones; for a note
  // without any: 0, or 0.5 for timbre). Instruments read it per voice; audio thread.
  float noteExpr(uint32_t id, ExprDim dim) const;
  virtual bool supportsGlide() const { return false; }
  // True when a parameter can change at a frame inside a block (ProcessContext::steps).
  virtual bool takesParamSteps() const { return false; }
  // K-25: instruments that cannot glide each note get note bend lines as channel pitch bend
  // (midi 0xE0): the semitones a full bend means to them (General MIDI's default: 2).
  virtual float noteBendRange() const { return 2.0f; }
  // K-144: the instrument applies the live pitch wheel (0xE0 through midi()) itself, with its own
  // bend range; the engine then does not also glide its held notes by the wheel.
  virtual bool handlesPitchBend() const { return false; }
  // J-68: the step an instrument's own sequencer is playing (−1 = none), for
  // the editor's running-step display. Read on the UI thread: implementations
  // publish it through an atomic.
  virtual int displayStep() const { return -1; }
  // J-186: slicing instruments (Kerf) publish which regions their voices play
  // (RegionActivity.h), for the editor's lit regions; read on the UI thread.
  virtual const RegionActivity* regionActivity() const { return nullptr; }
  // A raw MIDI channel message for the instrument (controllers, pitch bend,
  // channel / poly pressure from a MIDI keyboard). Hosted plugins and the
  // instruments that override onMidi read it.
  void midi(uint8_t status, uint8_t d1, uint8_t d2, int offset) {
    if ((status & 0xF0) == 0xB0) byHand_[(d1 & 0x7F) >> 6] |= uint64_t{1} << (d1 & 63);
    Ev e = Ev::make(Ev::Midi, static_cast<uint32_t>(status) | (static_cast<uint32_t>(d1) << 8) | (static_cast<uint32_t>(d2) << 16), 0, 0, offset);
    push(e);
  }
  // A controller at a frame of the block, ahead of the notes already waiting there. False: no room.
  bool controllerFirst(uint8_t cc, uint8_t value, int offset) {
    if (count_ >= events_.size()) return false;
    const std::array<uint64_t, 2> hand = byHand_;
    midi(0xB0, cc, value, offset);
    byHand_ = hand;
    events_[count_ - 1].velocity = 1;  // (onController)
    std::rotate(events_.begin(), events_.begin() + static_cast<std::ptrdiff_t>(count_ - 1), events_.begin() + static_cast<std::ptrdiff_t>(count_));
    return true;
  }
  // Controllers that came as messages (a keyboard's wheel), not from controllerFirst, since handsOff().
  bool byHand(int cc) const { return (byHand_[static_cast<size_t>(cc & 0x7F) >> 6] >> (cc & 63)) & 1; }
  void handsOff() { byHand_ = {}; }
  // Silences immediately (stop / panic).
  void kill() {
    takeDroppedPitch();
    count_ = 0;
    for (auto& x : exprNotes_) x.on = false;  // K-144
    chanVel_ = VoiceVel{};                      // GitHub #87
    chokeLeft_ = 0, chokeMute_ = false;
    onKill();
  }

  // Adds n frames to L/R. `state` holds the current parameter values.
  void process(const PluginState& state, const ChannelAux& aux, const ProcessContext& ctx, float* L, float* R,
               int n);
  // K-474 M9 (early dispatch, audio thread): a whole-block instrument that can hand its block to a
  // plugin in its own process before its channel's task runs. prefetch() takes exactly what the next
  // process() will get and does process()'s work up to the plugin call (its parameters, then every
  // waiting event, as process() would); that process() then only collects the answer. The waiting
  // events stay counted (hasEvents) until that process(). False: nothing was done.
  bool prefetch(const PluginState& state, const ChannelAux& aux, const ProcessContext& ctx, int n);
  // Whether prefetch() may hand the block over (cheap: the engine asks every instrument each block).
  virtual bool mayStartEarly() const { return false; }
  // Whether the last prefetch() handed the block over (a block split at a note, or a plugin on
  // fixed-size buffers, is configured early but called when its task runs).
  bool handedOver() const { return handedOver_; }
  virtual bool active() const = 0;  // any voice sounding
  // K-64: no voice sounding and no event waiting for the next block.
  bool idle() const { return count_ == 0 && chokeLeft_ == 0 && !active(); }
  // K-277 (audio thread): events wait for the next block.
  bool hasEvents() const { return count_ > 0; }
  // K-277 (audio thread): drops the events waiting (a muted channel at rest never hears them).
  void dropEvents() {
    takeDroppedPitch();
    count_ = 0;
  }
  // K-277 (audio thread): a raw MIDI message waits (a controller, pitch bend, program change:
  // state the instrument keeps, so a muted channel at rest still takes it).
  bool hasMidi() const {
    for (size_t i = 0; i < count_; ++i)
      if (events_[i].kind == Ev::Midi) return true;
    return false;
  }
  // Audio thread: the instrument's controllers are not what was sent any more (a new state or file): send them again.
  bool takeControllersLost() { return controllersLost_.load(std::memory_order_relaxed) && controllersLost_.exchange(false); }
  void controllersLost() { controllersLost_ = true; }
  // Nothing waits but controllers: the instrument follows them without having been played.
  bool onlyControllers() const {
    for (size_t i = 0; i < count_; ++i)
      if (events_[i].kind != Ev::Midi || (events_[i].id & 0xF0) != 0xB0) return false;
    return count_ > 0;
  }
  bool noteWaits() const {
    for (size_t i = 0; i < count_; ++i)
      if (events_[i].kind == Ev::On) return true;
    return false;
  }
  // K-277: the channel's own output pan and expression response have reached their targets
  // (leaving blocks out then changes nothing they would do later).
  bool smoothersSettled() const {
    return std::fabs(panTarget_ - panCur_) < 1e-7f && !chanVel_.on() && (!exprUsed_ || (std::fabs(levelTarget_ - levelCur_) < 1e-7f && std::fabs(brightTarget_ - brightCur_) < 1e-7f &&
                                                                     levelTarget_ == 0 && brightTarget_ == 0));
  }
  // K-277: may the engine leave this instrument out of blocks while it is silent, no note plays
  // and nothing arrives for it (Rest silent instruments)? False for instruments that make sound
  // without notes (an audio input, a deck, a module player, their own sequence).
  virtual bool mayRest() const { return true; }
  // K-277: true when active() reports the sound itself (built-in instruments); false when the
  // engine must listen for the end of the tail (hosted plugins, which keep it to themselves).
  virtual bool tailKnown() const { return true; }
  // K-277: notes this instrument still holds (hosted plugins: notes sent without their note-off).
  virtual bool notesHeld() const { return false; }
  // K-277: `n` frames went by at rest (the block was not run): free-running state (a tremolo's
  // phase) moves on as if it had, so the next note sounds as it would have.
  // K-142e: the default is a no-op and marks restedIsNoop_ so whole-graph deep sleep knows it can
  // skip this instrument in O(1). Subclasses that override rested() with O(1) clock catch-up also
  // override canDeferRest() and restedLong(int64_t); subclasses that run per-sample DSP in rested()
  // leave canDeferRest() false so they are never skipped.
  virtual void rested(int n) {
    (void)n;
    restedIsNoop_ = true;
  }
  virtual bool canDeferRest() const { return restedIsNoop_; }
  virtual void restedLong(int64_t n) { (void)n; }
  // J-112: the instrument plays on its own (its own sequence, not notes it is
  // given: Seltmann's latched pattern). Audio thread, after a block; the
  // engine publishes it as plugin playback (AudioEngine::pluginPlayback).
  virtual bool ownPlayback() const { return false; }
  // J-112: stop that playback with a normal release (Play pressed while the
  // transport is stopped). Audio thread, between blocks; no allocation.
  virtual void stopOwnPlayback() {}
  // MIDI Out channels send their notes here (set once by the program builder).
  virtual void setMidiOut(MidiOutRing*) {}
  // Hosted plugins: called on the UI thread every time a Program is built,
  // with the state the next blocks will use and the engine's sample rate
  // (loads changed state chunks, re-prepares processing). Never concurrent
  // with itself; may run while the audio thread is inside process().
  virtual void prepareHost(const PluginState& state, double sampleRate) {
    (void)state;
    (void)sampleRate;
  }
  // J-87: UI thread, Program build, before prepareHost: the channel only
  // feeds playlist audio clips (no notes in any pattern), so instruments can
  // skip per-note resources (the sampler's stretch voices).
  virtual void setClipOnly(bool clipOnly) { (void)clipOnly; }
  // The channel this instance plays (its ObjectId), told once when the program builder makes the
  // instance, on the builder's thread, before the runtime is shared. Instruments that draw random
  // numbers start their generator from it: renders repeat (the same channel, the same draws) while
  // two channels of one instrument do not play the same random choices in lockstep.
  virtual void setInstanceKey(uint32_t key) { (void)key; }
  // J-170: notes due soon in song and pattern playback (never live input).
  // Audio thread, before process(): while wantsNoteLookahead() is true the
  // engine announces each sequenced note up to kNoteLookaheadSec ahead, again
  // every block until it starts, `framesAhead` frames from the start of the
  // coming process() call, with the pitch noteOn() will be given. Instruments
  // whose note start is costly (the sampler's Rubber Band voices) prepare the
  // note over the blocks before it; the note still comes through noteOn().
  static constexpr double kNoteLookaheadSec = 0.15;
  virtual bool wantsNoteLookahead() const { return false; }
  virtual void noteAhead(double pitch, int64_t framesAhead) {
    (void)pitch;
    (void)framesAhead;
  }
  // K-603: how far ahead this instrument wants its notes, and what else is known of them: where the note ends (frames from the
  // same point), its velocity and its properties. The pointers in `props` are the program's; copy what is kept.
  virtual double noteLookaheadSec() const { return kNoteLookaheadSec; }
  virtual void noteAheadEx(double pitch, int64_t framesAhead, int64_t endFramesAhead, float velocity, const NoteProps& props) {
    (void)endFramesAhead, (void)velocity, (void)props;
    noteAhead(pitch, framesAhead);
  }
  // J-150: live MIDI notes reach this instrument as raw messages (onMidi), not
  // as notes (DJ decks decode their controller's notes themselves).
  virtual bool rawMidi() const { return false; }
  // J-159: the instrument reads its automation lanes itself (ProcessContext::lanes), at
  // the sample positions it needs (the Platter: every 32-sample step).
  virtual bool wantsLanes() const { return false; }
  // Processing latency in samples (for plugin delay compensation).
  virtual int latencySamples() const { return 0; }
  // Latency with `state` at `sampleRate` (UI thread, Program build; see
  // Effect::latencyFor). Built-in instruments render without latency.
  virtual int latencyFor(const PluginState& state, double sampleRate) const {
    (void)state;
    (void)sampleRate;
    return latencySamples();
  }
  // UI thread, Program build: true when this instance must be replaced by a
  // fresh one of the same type (hosted plugin reload, sandbox switch).
  virtual bool stale() const { return false; }
  // Multi-output instruments: extra stereo outputs, valid for the frames of
  // the last process() call (the engine routes them to mixer tracks).
  virtual int auxOutputCount() const { return 0; }
  virtual bool auxOutput(int k, const float*& L, const float*& R) const {
    (void)k;
    (void)L;
    (void)R;
    return false;
  }
  // Controller instruments: current control outputs (0..1), as listed in
  // PluginInfo::outputs. Returns how many were written. Read after process().
  virtual int controlOutputs(float* out, int max) const {
    (void)out;
    (void)max;
    return 0;
  }
  // K-170: a generator that writes to a device output pair of its own (Voltage Out's direct mode):
  // pair k of ProcessContext::directOutPairs and its frames of the last process() call. The engine
  // adds them to that pair, after everything the mixer sends there.
  virtual bool directOutput(int& pair, const float*& L, const float*& R) const {
    (void)pair;
    (void)L;
    (void)R;
    return false;
  }

 protected:
  virtual void onNoteOn(uint32_t id, double pitch, float velocity) = 0;
  // Note-on with properties. Instruments that place, filter or modulate each
  // voice override this (and handlesNotePan() when they pan voices
  // themselves); the default plays a plain note and the base class pans the
  // instrument's output by the most recent note's pan.
  virtual void onNoteOnEx(uint32_t id, double pitch, float velocity, const NoteProps& props) {
    (void)props;
    onNoteOn(id, pitch, velocity);
  }
  virtual bool handlesNotePan() const { return false; }
  virtual void onNoteOff(uint32_t id) = 0;
  // Cut: default is a normal release.
  virtual void onCut(uint32_t id) { onNoteOff(id); }
  virtual void onCutAll() {}  // K-567 (cutAll)
  virtual void onGlide(uint32_t id, double pitch, double seconds) {
    (void)id;
    (void)pitch;
    (void)seconds;
  }
  virtual void onMidi(uint8_t status, uint8_t d1, uint8_t d2) {
    (void)status;
    (void)d1;
    (void)d2;
  }
  // A controller of the channel itself (controllerFirst).
  virtual void onController(uint8_t cc, uint8_t value) { onMidi(0xB0, cc, value); }
  // The channel pitch moved by `delta` semitones to `semis` (Generator::channelPitch). The default
  // glides every held note by the change over `seconds` (instruments that glide).
  virtual void onChannelPitch(double semis, double delta, double seconds);
  // The channel pitch now (semitones, as the last channelPitch event set it).
  double channelPitchNow() const { return chanPitch_; }
  int channelBendRange() const { return chanBendRange_; }
  // K-144: the expression dimensions the instrument answers per voice itself (bits 1 << ExprDim);
  // those reach onExpr when the channel leaves them to the instrument. The others get the base
  // class's response: pitch through onGlide (instruments that glide), pressure on the level and
  // timbre on the brightness of the instrument's output (following the held notes together).
  virtual unsigned ownExpression() const { return 0; }
  virtual void onExpr(uint32_t id, ExprDim dim, float value) {
    (void)id;
    (void)dim;
    (void)value;
  }
  // K-193: the instrument applies the level and brightness responses to each voice itself
  // (exprVoice / VoiceExpr), so the base class does not apply them to its whole output.
  virtual bool perVoiceExpression() const { return false; }
  // K-193: brings a voice's expression response up to date with its note `id` (call at the start
  // of render() for each sounding voice). A new id restarts the response at the note's values.
  // Until any note of this instrument has had pressure or timbre, vx.on stays false.
  void exprVoice(VoiceExpr& vx, uint32_t id) const;
  // GitHub #87: the level a note's velocity `v` (0..1) gives (the default: v, a level linear in
  // velocity). A velocity glide scales the note by level(new) / level(at its start).
  virtual double velocityLevel(float v) const { return static_cast<double>(v); }
  // GitHub #87: the instrument applies velocity glides to each voice itself (VoiceVel through
  // velVoice; by default where it applies the expression response per voice, VoiceExpr::vel).
  // Otherwise (and without ownVelocityGlide) the base class scales the instrument's whole output.
  virtual bool perVoiceVelocity() const { return perVoiceExpression(); }
  // GitHub #87: brings a voice's velocity glide up to date with its note `id` (the start of
  // render(), for each sounding voice; exprVoice does it for VoiceExpr::vel).
  void velVoice(VoiceVel& vv, uint32_t id) const;
  // GitHub #87: the instrument glides a note's level itself (hosted plugins with per-note volume):
  // onVelocityGlide gets the gain to reach (level over the note's start level) over `seconds`.
  virtual bool ownVelocityGlide() const { return false; }
  // (`velocity`: the slide's own, 0..1, for instruments that glide the velocity they play with.)
  virtual void onVelocityGlide(uint32_t id, double gain, float velocity, double seconds) {
    (void)id;
    (void)gain;
    (void)velocity;
    (void)seconds;
  }
  virtual void onAllOff() = 0;
  virtual void onKill() = 0;
  // Called once per process() before rendering, to read parameters.
  virtual void configure(const PluginState& state, const ChannelAux& aux, const ProcessContext& ctx) = 0;
  virtual void render(float* L, float* R, int n) = 0;  // adds
  // K-474 M9: after configure() and the block's events (prefetch): hand the block to the plugin now;
  // render() then collects it. Instruments that cannot keep their default (render() does it all).
  // Returns whether the block was handed over (the plugin computes it now).
  virtual bool startRender(int n) {
    (void)n;
    return false;
  }
  // Hosted plugins: every event of the block fires first (eventOffset() is
  // its sample offset while it fires), then one render() covers the whole
  // block — the plugin places the events itself, sample-accurately.
  virtual bool wholeBlock() const { return false; }
  int eventOffset() const { return evOffset_; }

 public:
  // K-476 M3: a board source (LFO, Chaos, Random, Envelope) moved plugin parameter `param` in this
  // control pass, around `base` (plugin units: the value without the board's sources). Installed
  // plugins that take non-destructive modulation keep `base` as their value and get the rest as
  // modulation. Audio thread, before this block's process: no allocation, no locks.
  virtual void linkBase(int param, float base) {
    (void)param;
    (void)base;
  }
  // MIDI a hosted instrument sent during the last process() (arpeggiators,
  // MIDI effects); the engine routes it to the channels listening on the
  // instrument's MIDI output port. Returns how many were written.
  struct MidiOutEvent {
    int offset;
    uint8_t s, a, b;
    // K-170: a note-on's fractional pitch (MIDI semitones; < 0 = the key `a`), or the target pitch of
    // a kGlide event. Instruments that cannot tune a note get the fraction as channel pitch bend.
    float pitch = -1.0f;
    float time = 0.0f;  // kGlide: glide seconds
    // MIDI Out channels: a note-on's tuning beyond its written key (the note's fine pitch plus the
    // sending channel's pitch, NoteProps::detune), so a listener keeps the key the note was written on.
    float detune = 0.0f;
    // K-170: status of an engine-only event: glide the note started on key `a` (velocity `b`) to `pitch` over `time`.
    static constexpr uint8_t kGlide = 0xF4;
  };
  virtual int takeMidiOut(MidiOutEvent* out, int max) {
    (void)out;
    (void)max;
    return 0;
  }

 private:
  int evOffset_ = 0;
  struct Ev {
    enum Kind { On, Off, AllOff, Glide, Cut, CutAll, Midi, Expr, ChanPitch, VelGlide, Choke, ChokeAll };
    Kind kind = On;
    ExprDim dim = ExprDim::Pitch;  // Expr: the dimension (value in pitch)
    uint32_t id = 0;
    double pitch = 0;
    float velocity = 0;
    int offset = 0;
    double time = 0;  // Glide, VelGlide: seconds
    NoteProps props{};
    bool hasProps = false;
    static Ev make(Kind k, uint32_t id, double pitch, float velocity, int offset) {
      Ev e;
      e.kind = k;
      e.id = id;
      e.pitch = pitch;
      e.velocity = velocity;
      e.offset = offset;
      return e;
    }
  };
  void push(const Ev& e) {
    if (count_ < events_.size()) events_[count_++] = e;
    else if (e.kind == Ev::ChanPitch) chanPitch_ = e.pitch;  // (a full queue: notes after it include it)
  }
  // Events dropped unplayed: the channel pitch they carried is still the one later notes include.
  void takeDroppedPitch() {
    for (size_t i = 0; i < count_; ++i)
      if (events_[i].kind == Ev::ChanPitch) chanPitch_ = events_[i].pitch;
  }
  void fire(const Ev& e);
  // K-567 b: chokeAll() renders the fade ahead into chokeL_/R_ and ends the instrument; render()'s output gets it
  // over the next chokeLeft_ samples. chokedIds_: the last notes chokeNote() ended (velVoice).
  void chokeNow();
  static constexpr int kChokeMax = 1024;
  std::array<float, kChokeMax> chokeL_{}, chokeR_{};
  int chokeLeft_ = 0, chokePos_ = 0;
  bool chokeMute_ = false;  // ended: what its filters still give is not heard, until the next note
  std::array<uint32_t, 64> chokedIds_{};
  unsigned chokedCount_ = 0;
  std::array<Ev, 512> events_{};
  size_t count_ = 0;
  std::atomic<bool> controllersLost_{false};
  std::array<uint64_t, 2> byHand_{};
  bool prefetched_ = false;  // K-474 M9: configured and its events fired for the next process()
  bool handedOver_ = false;  // K-474 M9: ... and its block handed to the plugin (startRender)
  // Output pan for instruments that do not pan their voices (see onNoteOnEx).
  bool panUsed_ = false;
  float panTarget_ = 0, panCur_ = 0;
  double sampleRate_ = 44100;
  // K-144: expression of the held notes, and the generic level / brightness response.
  struct ExprNote {
    uint32_t id = 0;
    bool on = false;
    double pitch = 0;  // note-on pitch (the glide's base)
    float bend = 0, pressure = 0, timbre = 0.5f;
    // GitHub #87: the velocity it started with, and its latest velocity glide (gain, samples,
    // samples before it starts; seq counts the glides, so each voice takes each one once).
    float vel0 = 0;
    uint32_t vgSeq = 0;
    double vgTo = 1;
    int64_t vgLen = 0;
    int vgDelay = 0;
  };
  static constexpr int kExprNotes = 64;
  std::array<ExprNote, kExprNotes> exprNotes_{};
  ExprSettings exprSet_{};
  ExprNote* exprNote(uint32_t id);
  void exprNoteOn(uint32_t id, double pitch, float velocity, const NoteProps* props);
  void velGlide(const Ev& e);  // GitHub #87
  bool velUsed_ = false;       // GitHub #87: some note of this instrument had a velocity glide
  VoiceVel chanVel_;           // GitHub #87: the whole output's velocity glide (instruments without per-voice ones)
  void exprNoteOff(uint32_t id);
  void exprEvent(const Ev& e);
  void exprTargets();
  ExprUse exprUse(ExprDim d) const;
  bool exprUsed_ = false;
  bool exprVoiceUsed_ = false;               // K-193: some note had a level / brightness response
  float exprCoef_ = 0, exprShelfA_ = 0;      // K-193: the smoothing and shelf coefficients
  void noteExprTargets(const ExprNote& x, float& level, float& bright) const;
  float levelTarget_ = 0, levelCur_ = 0;    // 0..1 of +6 dB
  float brightTarget_ = 0, brightCur_ = 0;  // -1..1 of +-9 dB
  float shelfL_ = 0, shelfR_ = 0;           // the shelf's low-pass state
  double chanPitch_ = 0;      // the channel pitch the held notes include (semitones)
  double chanPitchSent_ = 0;  // the last channelPitch() value (pushed, maybe not fired yet)
  int chanBendRange_ = 2;     // Channel::bendRange
  bool restedIsNoop_ = false;  // K-142e: set when base rested() runs (not overridden)
};

// Instance for a catalogue type ("gl.synth", …); nullptr for unknown types.
std::unique_ptr<Generator> createGenerator(const std::string& type);
// K-484: the drum synths alone (Kick, Snare, Hi-hat, Clap): the "builtin:" samples are rendered with
// them (Sample.cpp), also in a single-plugin file that holds no other built-in plugin.
std::unique_ptr<Generator> createBuiltinDrum(const std::string& type);

}  // namespace gl
