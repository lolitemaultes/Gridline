// Gridline — compiled, immutable snapshot of a Song for the audio thread.
// The UI thread builds a Program after every edit; runtimes (instrument and
// effect DSP state) are shared between successive Programs so sound continues
// across edits. A few `mutable` members (marked "audio thread") are rewritten
// by the engine while internal controller links drive them; the UI never reads
// them.
#pragma once
#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <set>
#include <tuple>
#include <unordered_map>
#include <vector>
#include "../core/Lfo.h"
#include "../core/Automation.h"
#include "../core/Expr.h"
#include "../core/Groove.h"
#include "../core/LayerPick.h"
#include "../core/Meter.h"
#include "../core/MidiSync.h"
#include "../core/Fades.h"
#include "../core/NoteBend.h"
#include "../core/NoteVibrato.h"
#include "../core/Params.h"
#include "../core/Song.h"
#include "DepthStage.h"
#include "Effects.h"
#include "Generators.h"
#include "NoteActivity.h"
#include "NoteFx.h"
#include "Pdc.h"
#include "Sample.h"
#include "SampleTap.h"
#include "Scope.h"
#include "Spatial.h"
#include "StripEq.h"
#include "TimeStretch.h"
#include "ExternalClips.h"
#include "VideoSound.h"

namespace gl::packs::edison {
class CaptureRing;  // recording capture (packs/edison/edison.h)
}

namespace gl {

class ArmedRing;  // K-123 (0.7.7): capture while armed (engine/ArmedRing.h)

struct NoteEv {
  Tick on = 0, off = 0;
  // J-138: fractions of a tick (0 <= frac < 1) added to on / off. Swing places notes between
  // ticks, so the swing amount moves them smoothly at any PPQ; the engine schedules in samples.
  float onFrac = 0, offFrac = 0;
  float pitch = 60;
  float velocity = 0.8f;
  NoteProps props;     // pan, release velocity, mod X / Y, colour
  uint8_t flags = 0;   // kNoteSlide, kNotePorta
  // K-25: the note's pitch bend line (null = none), ticks from `on`. Built on the UI thread and
  // never copied by the audio thread, which copies the points into a fixed slot of the channel
  // runtime when the note starts (core/NoteBend.h evaluates both).
  std::shared_ptr<const std::vector<BendPoint>> bend;
  // K-144: the note's pressure and timbre lanes (null = none), the same form (Note::pressure / timbre).
  std::shared_ptr<const std::vector<BendPoint>> pressure, timbre;
  // K-262: the note's vibrato (depth 0 = none), added to the bend line; copied into the bend slot.
  NoteVibrato vib;
  // K-76: the note's tracker cells (null = none); props.tracker points into them.
  std::shared_ptr<const std::vector<uint8_t>> tracker;
  std::shared_ptr<const singing::SungNote> sung;  // K-603: the same for props.sung
  // grid-1118: the playlist track of the arrangement clip it came from (song events only; -1: none). A
  // track whose clip grid clip overrides the arrangement skips it (AudioEngine::setSessionOverArrangement).
  int16_t track = -1;
  // K-348: a program change (0..127) sent to the instrument just before the note (-1: none).
  int16_t program = -1;
  // Its articulation: an index into ProgChannel::articulations (-1: none).
  int16_t articulation = -1;
  // GitHub #87: a 0% note that slide notes fade in: the loudest velocity they take it to (0: none).
  // The note starts at this velocity, silenced, so a slide can raise it (Program build, UI thread).
  float slideVelRef = 0;
};
inline constexpr uint8_t kNoteSlide = 1;        // glides sounding notes instead of starting one
inline constexpr uint8_t kNotePorta = 2;        // starts at the previous note's pitch and glides
inline constexpr uint8_t kNoteSwingTiming = 4;  // 0.7.9: eligible for live SongParam::Swing timing warp
inline constexpr uint8_t kNoteSwingAccent = 8;  // 0.7.9: eligible for live SongParam::GrooveAccent velocity

// What an articulation sends its instrument (Articulation without the name).
struct ArtSend {
  ArtSwitch kind = ArtSwitch::Count;  // Count: nothing
  uint8_t number = 0, value = 0;
  uint8_t channel = 0;  // MIDI channel (the note's colour group)
  bool operator==(const ArtSend& o) const { return kind == o.kind && number == o.number && value == o.value && channel == o.channel; }
};

inline constexpr int kMaxPendingNotes = 512;
// Internal controller links are evaluated once per control block; while a
// program has links the engine renders in blocks aligned to this grid, so the
// result is the same for any audio buffer size.
inline constexpr int kControlBlock = 64;
inline constexpr int kAudioBuses = 8;  // named buses for bus send / return effects
inline constexpr int kEngineMaxBlock = 1024;  // largest block the engine renders at once
// K-317: control blocks in one engine block. Volume / pan automation renders in long blocks with the
// strip gains of each control block kept here, ramped per control block as with 64-frame blocks.
inline constexpr int kMaxGainSteps = kEngineMaxBlock / kControlBlock;
struct GainSteps {
  float l[kMaxGainSteps] = {}, r[kMaxGainSteps] = {};    // gainL / gainR at each control block's start
  float xl[kMaxGainSteps] = {}, xr[kMaxGainSteps] = {};  // mixer tracks: xlr / xrl
};
// PH-09: host parameters of the plugin build that can be linked to any parameter.
inline constexpr int kHostMacros = 16;
// J-131: host parameters of a single-plugin build (Gridline Suite): one per parameter of
// the plugin (index = parameter index), applied when they change.
inline constexpr int kMaxHostParams = 4096;

// Per-object CPU time (opt-in profiling, see AudioEngine::setProfiling):
// nanoseconds spent, accumulated by the audio thread / workers; the UI
// differentiates it over time.
struct CpuStat {
  std::atomic<uint64_t> ns{0};
  void add(uint64_t v) { ns.fetch_add(v, std::memory_order_relaxed); }
  uint64_t load() const { return ns.load(std::memory_order_relaxed); }
};

struct Program;

// K-142e: bumps whenever any channel or effect runtime's editorOpen flag transitions to true,
// letting a deeply sleeping audio graph detect an engaged editor in O(1) without scanning nodes.
inline std::atomic<uint64_t>& editorOpenChanges() {
  static std::atomic<uint64_t> n{0};
  return n;
}
struct EditorFlag {
  std::atomic<bool> v{false};
  bool load(std::memory_order mo = std::memory_order_seq_cst) const { return v.load(mo); }
  void store(bool on, std::memory_order mo = std::memory_order_seq_cst) {
    const bool prev = v.exchange(on, mo);
    if (on && !prev) editorOpenChanges().fetch_add(1, std::memory_order_release);
  }
  operator bool() const { return v.load(); }  // NOLINT
};

// K-142e: shared counter for whole-graph deep sleep. While deeply asleep the audio thread
// increments one atomic (`blocks`) instead of touching every channel and effect runtime;
// RestCounter::load() combines the node's own base count with the active ledger lock-free.
struct SleepLedger {
  std::atomic<uint64_t> seq{0};     // even = stable, odd = audio thread attaching/detaching
  std::atomic<uint64_t> blocks{0};  // deep-sleep blocks accumulated in the current sleep
  std::atomic<bool> active{false};
};

struct RestCounter {
  std::atomic<uint64_t> base{0};
  std::atomic<const SleepLedger*> ledger{nullptr};

  uint64_t fetch_add(uint64_t d, std::memory_order mo = std::memory_order_seq_cst) { return base.fetch_add(d, mo); }
  void store(uint64_t v, std::memory_order mo = std::memory_order_seq_cst) { base.store(v, mo); }
  void attach(const SleepLedger* lg) { ledger.store(lg, std::memory_order_release); }
  void detach(const SleepLedger* lg, uint64_t delta) {
    if (ledger.load(std::memory_order_relaxed) != lg) return;
    if (delta > 0) base.fetch_add(delta, std::memory_order_relaxed);
    ledger.store(nullptr, std::memory_order_release);
  }
  uint64_t load(std::memory_order mo = std::memory_order_seq_cst) const {
    for (int tries = 0; tries < 16; ++tries) {
      const SleepLedger* lg = ledger.load(std::memory_order_acquire);
      if (!lg) return base.load(mo);
      const uint64_t s0 = lg->seq.load(std::memory_order_acquire);
      if (s0 & 1u) continue;
      const uint64_t b = base.load(std::memory_order_acquire);
      const uint64_t cur = lg->active.load(std::memory_order_acquire) ? lg->blocks.load(std::memory_order_acquire) : 0;
      const uint64_t s1 = lg->seq.load(std::memory_order_acquire);
      if (s0 == s1 && ledger.load(std::memory_order_acquire) == lg) return b + cur;
    }
    return base.load(mo);
  }
};

// Audio-thread state of one channel. Only the audio thread touches the
// non-atomic members.
struct ChannelRuntime {
  std::string type;
  std::unique_ptr<Generator> gen;
  bool warmed = false;  // UI thread: the builder ran warmUp on it (never read by the audio thread)
  // K-288: the Program whose ProgChannel::aux the instrument last took (Generator::process; the
  // builder's warm-up). Instruments keep pointers into that aux between blocks, and an instrument at
  // rest is not run, so it can still hold them after newer Programs arrive; the engine keeps that
  // Program alive (AudioEngine::collectGarbage) until the instrument takes a newer one.
  // Written on the audio thread (UI thread before the runtime is shared), read on the UI thread.
  std::atomic<const Program*> configuredIn{nullptr};
  float curL = 0, curR = 0;  // smoothed strip gains
  float fromL = 0, fromR = 0;  // gains at the start of the current control block (links)
  bool primed = false;
  struct Pending {
    uint32_t id;
    double off;         // end tick (with its fraction)
    int64_t at = 0;     // absolute start sample (cut groups spare notes that start together)
    float pitch = 60;   // played pitch without the channel offset (slides are relative to it)
    int color = 0;      // K-5: note colour group (a slide note glides only the notes of its colour)
    double on = 0;      // K-25: start tick (with its fraction): bend line times count from here
    int bendSlot = -1;  // K-25: its bend line in bendSlots (-1 = none)
    int64_t bendFrom = 0;  // K-25: absolute sample the bend starts to apply (after a porta glide)
    int exprSlot[2] = {-1, -1};  // K-144: its pressure / timbre lanes in exprSlots (-1 = none)
    float vel = 0;  // GitHub #87: the velocity it plays at, or the last slide took it to (0..1)
  };
  Pending pending[kMaxPendingNotes];
  int pendingCount = 0;
  // K-25: bend lines of the sounding notes, copied in at note start (a note keeps playing its
  // line when a new Program replaces the one it started in). A slot is free when no pending
  // note owns its id. A note finding no free slot plays unbent.
  struct BendSlot {
    uint32_t id = 0;
    int count = 0;
    BendPoint pts[bend::kMaxPoints];
    double sent = 0;  // semitones last sent (glide target)
    NoteVibrato vib;  // K-262: the note's vibrato (bend slots only), added to the line
    double len = 0;   // K-262: the note's length in ticks (the vibrato's fades)
  };
  static constexpr int kBendSlots = 32;
  BendSlot bendSlots[kBendSlots];
  // K-144: the pressure ([0]) and timbre ([1]) lanes of the sounding notes, as the bend lines
  // (`sent` holds the value last sent).
  static constexpr int kExprSlots = 16;
  BendSlot exprSlots[2][kExprSlots];
  // K-25: instruments without per-note pitch (hosted plugins without note tuning, MIDI Out):
  // the channel pitch bend sent per MIDI channel, semitones (0 = centred).
  float chanBend[16] = {};
  // The channel's sustain pedal (audio thread): down from its Sustain parameter (automation, a
  // recorded pedal) or from CC 64 that another channel's MIDI output sent it. While either is
  // down and Settings > MIDI > Sustain holds notes is on, its note-offs wait here for the pedal.
  bool pedalParam = false, pedalMidi = false;
  static constexpr int kPedalHeld = 128;
  uint32_t pedalHeld[kPedalHeld] = {};
  int pedalHeldCount = 0;
  // GitHub #109: the controllers last sent from the channel's MIDI controller parameters (-1: none yet).
  std::array<int16_t, 128> ccSent = [] {
    std::array<int16_t, 128> a{};
    a.fill(-1);
    return a;
  }();
  bool ccUsed = false;  // one of them was sent
  std::atomic<float> level{0};  // recent output peak, for the UI
  // J-186: the last block's output peak after the strip gains (overwritten every block, so any
  // number of UI readers; the channel rack's play light follows it).
  std::atomic<float> peak{0};
  std::atomic<int> lastStep{-1};
  // J-110: the instrument reported a voice sounding after its last block
  // (Generator::active(); editors' own Play buttons follow it).
  std::atomic<bool> sounding{false};
  NoteActivity keys;  // J-77: sounding keys + per-key hits (piano roll keyboard, pad flashes)
  ScopeTap tap;  // channel output (pre-fader)
  MidiOutRing midiOut;  // MIDI Out channels
  // Controller instruments: latest outputs (audio thread) + copies for the UI.
  float ctl[kMaxControllerOutputs] = {};
  std::atomic<float> ctlUi[kMaxControllerOutputs] = {};
  // Note processors: events waiting for the chain this block, and the
  // identity of the chain last run (a rebuilt chain releases held notes).
  NoteBuffer inbox;
  uintptr_t chainSig = 0;
  // K-630: notes the chain plays on other channels now (Colour Router): released when the chain changes.
  struct Routed {
    uint32_t channel = 0, note = 0;
  };
  static constexpr int kRouted = 64;
  Routed routed[kRouted] = {};
  int routedCount = 0;
  // Note dispatch state (slides / porta): pitch of the last started note,
  // and (K-5) of the last started note of each colour group (slides).
  float lastPitch = -1;
  float lastPitchColor[16] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
  // The articulation switch last sent (kind Count: none since the start, a stop or a jump) and the
  // key held for it (0: none).
  ArtSend artSent;
  uint32_t artKey = 0, artSeq = 0;
  int64_t artAt = 0;  // engine clock when it was sent
  const void* artData = nullptr;  // what the instrument played from then: one with new data starts at its default
  void forgetArtKey() {  // its key was let go or never arrived: the next note sends it again
    if (artSent.kind == ArtSwitch::Key) artSent = {};
    artKey = 0;
  }
  // Note ids: sequenced notes and notes made by the note processors are
  // numbered per channel, so the numbering (instruments seed randomness with
  // it) does not depend on how blocks interleave channels (J-30).
  uint32_t noteSeq = 0;
  uint32_t fxIdSeq = 0;
  // K-165: notes whose note-off went out but whose sound may still ring (one-shot samples,
  // release tails), oldest first: cut groups, mono and the voice limit cut them too.
  static constexpr int kGoneNotes = 64;
  uint32_t gone[kGoneNotes] = {};
  int goneCount = 0;
  // K-165: live notes held now (computer keyboard, MIDI, pads), with their start sample, so that
  // cut groups, mono and the voice limit apply to live playing as well.
  struct LiveHeld {
    uint32_t id = 0;
    int64_t at = 0;
  };
  static constexpr int kLiveHeld = 64;
  LiveHeld live[kLiveHeld];
  int liveCount = 0;
  layer::PickState layerPick;  // K-169: cycle / no-repeat state of a layer's live notes (audio thread)
  // K-64 (audio thread): an idle channel left outL / outR out of this block: its output is silence.
  bool outZero = false;
  // K-142 (0.7.8, audio thread): the block before left this idle channel out (K-64) and nothing
  // ran it since: it is still idle unless an event came.
  bool idleHeld = false;
  // K-142 (0.7.8 follow-up, audio thread): how the last block left it: 0 it ran (or a muted rest),
  // 1 at rest (K-277), 2 idle (K-64). AudioEngine::sleepGraph repeats that way while nothing changes.
  uint8_t restWay = 0;
  // K-277 (audio thread): Rest silent instruments. Frames in a row the instrument was silent
  // (below kRestFloor) with no note and no event; resting: left out of the blocks until a note, an
  // event, a transport jump or an open editor wakes it; mutedRest: a muted channel at rest (its
  // voices were stopped when it began, events are dropped until it is heard again); selfSound: it
  // sounded without being given anything (it makes sound on its own: never rests).
  int64_t quietFrames = 0;
  bool resting = false, mutedRest = false, selfSound = false;
  // GitHub #66 (audio thread): the quiet frames counted so far held faint sound (above kRestFloor,
  // at or below kRestFaint), so the longer kRestHoldFaint applies.
  bool faintQuiet = false;
  // K-277: blocks left out / processed while the channel may rest (tests, the interface).
  RestCounter restBlocks, runBlocks;
  std::atomic<bool> restingUi{false};  // (relaxed) resting now
  // K-142 (0.7.8): blocks the instrument's process() ran while the CPU report counts
  // (AudioEngine::setCallCounting); untouched otherwise.
  std::atomic<uint64_t> dspCalls{0};
  // K-277 (UI thread writes): its plugin's own editor is open (the editor may play notes itself).
  EditorFlag editorOpen;
  // This block's output after the strip gains (the mixer pulls it).
  std::vector<float> outL = std::vector<float>(kEngineMaxBlock, 0.f), outR = std::vector<float>(kEngineMaxBlock, 0.f);
  CpuStat cpu;
};

struct NoteFxRuntime {
  std::string type;
  std::unique_ptr<NoteFx> fx;
  std::atomic<int> position{-1};  // editors: current step
};

// K-142 (0.7.8 close): counts every hand hold and release of an automation target
// (ProgramBuilder::holdAutomation and the releases): the audio thread sees a new hold or release while
// it leaves a stopped block's link evaluation out (AudioEngine::processBlock).
inline std::atomic<uint64_t>& automationHoldChanges() {
  static std::atomic<uint64_t> n{0};
  return n;
}

// Smoothing state and live value of one internal controller link.
struct LinkRuntime {
  double value = -1;              // smoothed normalized target value (-1 = not started)
  uint32_t rng = 0x2545F491u;     // rand() in mapping formulas
  std::atomic<float> display{0};  // live target value in plugin units (UI)
  std::atomic<bool> active{false};
  // Checkpoint 60 (N59-01): a hand override of the target's automation (ProgramBuilder::holdAutomation):
  // while `held`, its automation lanes play `heldValue` (normalized: the control's own value) instead.
  std::atomic<bool> held{false};
  std::atomic<float> heldValue{0};
  // K-247 (audio thread only): the normalized value last applied to the target and the control block
  // it was applied in (AudioEngine's control stamp), so the board's LFOs move around a value a
  // controller link or automation set in the same block.
  double appliedNorm = 0;
  uint64_t appliedStamp = 0;
  // K-247 (UI): LFOs move the target. `display` is then the moved value; `baseDisplay` the value they
  // move around (the knob's own, or what a link or automation set), in plugin units.
  std::atomic<bool> lfoMoved{false};
  std::atomic<float> baseDisplay{0};
};

// K-247: the running state of one board LFO, kept from build to build by its id.
struct LfoRuntime {
  // (audio thread)
  double phase = 0;        // running phase (cycles, 0..1) of Free and Each note LFOs, and while stopped
  uint64_t cycle = 0;      // whole cycles run (random shapes)
  double smooth = 0;       // the smoothed output
  double fade = 0;         // since the last restart: bars (tempo synced) or seconds
  double fadeStart = 0;    // On play: the tick the play started from
  double lastTick = -1;
  bool started = false, wasPlaying = false;
  // (UI) the output (-1..1, or 0..1 Up only) and the phase of the last control block.
  std::atomic<float> display{0};
  std::atomic<float> phaseUi{0};
  std::atomic<bool> running{false};
  // 0.7.8 (UI): Chaos: where on its walk (cycles); Random: the trigger number of the value now.
  std::atomic<double> xUi{0};
  // 0.7.8 (audio thread): Random, Note trigger: the notes counted since the start.
  uint64_t notes = 0;
  // Set by a note of the channel an Each note LFO follows (or by a test): the next block restarts it.
  std::atomic<uint32_t> restartPending{0};
  // K-476 M2 (audio thread): an Envelope's stage machine.
  lfo::EnvState env;
};
// K-247: the smoothing state of one LFO link (kept by LFO id and target).
struct LfoLinkRuntime {
  double value = 0;
  bool started = false;
};

// K-480 S6a: how a slot on a bed track (the Master or a surround bus, surround on) takes the bed.
//   Linked: Effect::processBed over every channel (one detector, the LFE left out of it);
//   Pairs: the effect on L/R and copies of it (EffectRuntime::bedCopy) on C and the LFE (each dual mono)
//          and on each surround pair;
//   Front: only L/R (sends, returns, side inputs, controllers: their routing is stereo);
//   Bypassed: an installed plugin is stereo-only: left out in surround (the strip says so).
enum class BedFx : uint8_t { None, Linked, Pairs, Front, Bypassed };

// K-480 S6a: a BedFx::Bypassed slot's delay on the bed: every bed channel held back by the latency the
// slot reports (the delay compensation counts it), so the bed stays aligned with the Master's other
// inputs. Made by the builder (UI thread); the audio thread only reads and writes the samples.
struct BedDelay {
  int len = 0;             // samples (the slot's ProgSlot::latency)
  int pos = 0;             // (audio thread) the ring's write position
  std::vector<float> buf;  // len samples per channel, kMaxBed channels (Spatial.h)
};

struct EffectRuntime {
  std::string type;
  std::unique_ptr<Effect> fx;
  // K-480 S6a: BedFx::Pairs copies (C, LFE, Ls/Rs, Lb/Rb), made by the builder (UI thread) the first time
  // the effect sits on a bed, kept for the runtime's life (never replaced while a Program may run them).
  static constexpr int kBedCopies = 4;
  std::unique_ptr<Effect> bedCopy[kBedCopies];
  // K-480 S6a (UI thread only): the BedDelay the last build gave this slot, handed to the next build while
  // the latency is unchanged, so a rebuild keeps the samples in flight. The audio thread reads
  // ProgSlot::bedDelay, never this.
  std::shared_ptr<BedDelay> bedDelayKeep;
  int64_t quiet = 0;  // K-64 (audio thread): frames in a row of exact silence in and out
  // GitHub #66 (audio thread): a hosted effect (ProgSlot::hostedRest) fed exact silence: frames in
  // a row its output stayed inaudible (AudioEngine::kRestFaint); resting: left out until sound
  // comes in, the transport starts or its editor is in use; selfSound: it sounded from silence
  // with nothing coming in (it makes sound by itself: never rests).
  int64_t faintFrames = 0;
  bool resting = false, selfSound = false;
  RestCounter restBlocks;               // blocks left out at rest (tests)
  std::atomic<uint64_t> dspCalls{0};    // K-142: blocks it ran while the CPU report counts
  // GitHub #66 (UI thread writes): its plugin's own editor is in use (open, and under the pointer
  // or holding the keyboard, or Gridline cannot tell).
  EditorFlag editorOpen;
  bool warmed = false;  // the builder ran warmUp on it (UI thread; K-471 P7: or a loader warm thread before Ready); never read by the audio thread
  // K-471 P7: the sample rate a preload warmed it up at, until the first build that takes it (0 then, and
  // for every other runtime). That build warms it up again when its own rate differs: nothing else
  // holds the runtime yet, and its first block would allocate on the audio thread.
  double preloadRate = 0;
  std::atomic<float> meter{0};
  std::atomic<float> input{-120};
  std::atomic<float> bands[4] = {};
  ScopeTap tap;    // post-effect output
  ScopeTap inTap;  // pre-effect input (displays that monitor the input, e.g. the EQ)
  float ctl[kMaxControllerOutputs] = {};
  std::atomic<float> ctlUi[kMaxControllerOutputs] = {};
  // Send effects (mixer send, bus send): what this slot sent this block; the
  // destination pulls it. Allocated by the builder for those types only.
  std::vector<float> sendL, sendR;
  // Multi-output send effects (PluginInfo::sendParams): one buffer per output.
  std::vector<float> multiL[kMaxSendOutputs], multiR[kMaxSendOutputs];
  bool sent = false;  // (audio thread) sendL/R (and multiL/R) hold this block's audio
  CpuStat cpu;
};

struct MixerRuntime {
  float curL = 0, curR = 0;
  float fromL = 0, fromR = 0;  // gains at the start of the current control block (links)
  bool primed = false;
  std::atomic<float> peakL{0}, peakR{0};  // max |x| since the UI last read it
  std::atomic<float> rmsL{0}, rmsR{0};    // max block RMS since the UI last read it (RMS meters)
  // K-480 S5: a bed track (the Master, a surround bus): max |x| of each bed channel since the UI last read
  // it, in the layout's order (engine/Spatial.h; 8 = spatial::kMaxBed). Metering only.
  std::atomic<float> bedPeak[8]{};
  ScopeTap tap;  // post-fader output
  StripEqState eq;  // strip EQ filter memory (audio thread)
  depth::ShelfState depthShelf;  // Stage distance air shelf and focus bell (audio thread, DepthStage.h)
  float curXL = 0, curXR = 0;    // Stage placement cross gains (left in -> right out, right in -> left out), smoothed
  bool sent = false;  // (audio thread) processed and audible this block (destinations pull its output)
  int64_t quiet = 0;  // K-64 (audio thread): frames in a row of exact silence through the strip
  bool hushed = false;  // K-142 (0.7.8 follow-up, audio thread): the last block left the track out whole (trackHushed)
  CpuStat cpu;        // inputs, strip and sends (slots count separately)
  // Audio input (J-8): input level since the UI last read it, and the disk
  // recording capture (allocated on the UI thread while the track is armed).
  std::atomic<float> inPeakL{0}, inPeakR{0};
  std::vector<float> inL, inR;  // K-123: the trimmed input (kEngineMaxBlock frames, sized on the UI thread)
  std::shared_ptr<packs::edison::CaptureRing> rec;
  std::shared_ptr<ArmedRing> armRing;  // K-123 (0.7.7): interface thread only (the Program holds its own copy)
  bool recActive = false;   // (audio thread) a take is being captured
  double recLastTick = -1;  // (audio thread) position of the last captured frame
};

struct ProgNoteFx {
  std::shared_ptr<NoteFxRuntime> rt;
  PluginState state;
  NoteFxAux aux;
  mutable PluginState live;  // state with linked parameters applied (audio thread)
  bool modded = false;       // a link targets this processor
};

// J-153: the realtime stretch of a clip (engine/TimeStretch voice): plays
// while the clip's render is not ready yet and while the channel pitch moves
// off the render's pitch. One continuous stream from where playback starts;
// a jump (seek, loop) restarts it, primed with the audio before. J-196: a
// new program keeps it while the clip plays the same sound (pitch, levels);
// a changed timing (speed, window, position) gives the clip a new
// ProgAudioClip::rtGen, which restarts the stream where the clip now is.
struct ClipVoice {
  stretch::Voice voice;
  uint32_t gen = 0;  // J-196: the rtGen the stream was started for (audio thread)
  const Sample* src = nullptr;  // reader state (audio thread)
  bool reverse = false;
  int64_t cursor = 0, endFrame = 0;  // next source frame (clip direction); silence from endFrame on
  int64_t next = -(int64_t{1} << 62);  // clip frame the stream plays next
  double pos = 0;  // K-85: source seconds (clip direction) of the frame it plays next
  // J-170: a Rubber Band stream begun ahead of the clip's start (next == 0)
  // and primed over the blocks before it: the speed, pitch and source frame
  // it began with, and the start-up work it may do now (input frames).
  bool primed = false;
  double primeSpeed = 0, primePitch = 0, credit = 0;
  int64_t primeCursor = 0;
  static constexpr int kOut = 1024;
  float out[2][kOut] = {};
};
// UI thread (allocates). J-157: Rubber Band clips get its realtime engine.
// sourceRate: the clip's sample rate (0: the engine's). The voice works in source frames per output
// frame, so its range follows that rate and a 192 kHz file keeps the range a 44.1 kHz one has.
std::shared_ptr<ClipVoice> makeClipVoice(double sampleRate, stretch::Engine engine = stretch::Engine::Stretch, double sourceRate = 0, bool spread = false);

// J-196: a value the UI thread may change in a playing Program (relaxed
// atomic; the audio thread reads it once per block). Copies take the value.
template <typename T>
class Relaxed {
 public:
  Relaxed(T v = T{}) : v_(v) {}  // NOLINT: implicit, used like a plain T
  Relaxed(const Relaxed& o) : v_(o.get()) {}
  Relaxed& operator=(const Relaxed& o) {
    set(o.get());
    return *this;
  }
  Relaxed& operator=(T v) {
    set(v);
    return *this;
  }
  operator T() const { return get(); }  // NOLINT
  T get() const { return v_.load(std::memory_order_relaxed); }
  void set(T v) { v_.store(v, std::memory_order_relaxed); }

 private:
  std::atomic<T> v_;
};

// An audio clip compiled for playback (arrangement). Plain reads are
// stateless: the source position follows from the song position, so seeking
// and looping need no state. The realtime stretch (ClipVoice) restarts itself
// after a jump.
struct ProgAudioClip {
  Tick start = 0, end = 0;          // song ticks
  double startSec = 0, durSec = 0;  // song time at the clip start (tempo map), playback length
  SamplePtr sample;                 // prepared on the UI thread
  double srcStart = 0, srcEnd = 0;  // source window, seconds
  double speed = 1;                 // source seconds per playback second (not tempo-synced)
  double secPerTick = 0;            // > 0: tempo-synced, source seconds per song tick
  double pitch = 1;                 // frequency ratio (granular mode)
  bool granular = false;            // pitch independent from speed (the stretch)
  bool resampleSync = false;        // J-193: tempo-locked, resampled: pitch = speed x `pitch`
  stretch::Engine engine = stretch::Engine::Stretch;  // J-157: what keeps the pitch (the channel's time mode)
  bool reverse = false;
  // K-85: the clip's warp markers (core/TimeWarp.h) in its direction: it
  // plays source warpSourceAt(warp, warpBase + p) where an unwarped clip
  // plays srcStart + p. Empty: not warped. Warped clips keep their pitch
  // (granular) whatever the channel's time mode.
  std::vector<WarpPoint> warp;
  double warpBase = 0;
  uint64_t warpKey = 0;             // identifies `warp` (voice reuse)
  ObjectId clip = kNoId;            // J-196: Clip::id
  int track = -1;                   // grid-1118: the clip's playlist track (arrangement clips; -1: none)
  // K-114: a looping clip plays as one ProgAudioClip per pass (engine/ClipOps.h,
  // audioLoopPasses): the pass number, and whether the pass holds the clip's
  // own start / end (its fades are there only).
  int pass = 0;
  bool head = true, tail = true;
  // J-196: the clip's levels; the UI thread patches them into the playing
  // Program while only they change (ProgramBuilder::patchClipLevels).
  mutable Relaxed<float> gain = 1;
  mutable Relaxed<float> pan = 0;  // K-414: -1..+1 stereo pan
  mutable Relaxed<double> fadeIn = 0, fadeOut = 0;  // seconds of playback time
  mutable Relaxed<FadeShape> shapeIn = FadeShape::Smooth, shapeOut = FadeShape::Smooth;  // J-38: curve shapes
  mutable Relaxed<float> tensionIn = 0, tensionOut = 0;                                  // J-38 / J-43: curve tension (FL unit)
  mutable Relaxed<uint8_t> declickIn = 0, declickOut = 0;  // J-43: FL edge declicker mode (Clip::fadeInDeclick)
  bool cutEnd = false;              // the clip ends while its audio still plays (declick)
  // J-87: the clip's audio rendered once at offline quality (pitch, stretch,
  // tempo sync, resampling) at the program's sample rate: frame j plays j
  // frames after the clip's first sample. Used while ready and while the
  // channel pitch is still `hqSemis`; the realtime stretch covers the rest.
  stretch::RenderedClipPtr hq;
  double hqSemis = 0;
  bool hqNeeded = false;            // J-196: the clip wants a render (hq null: deferred or not possible)
  std::shared_ptr<ClipVoice> rt;  // J-153: the realtime stretch (null: not needed)
  uint32_t rtGen = 0;              // J-196: the timing `rt` plays (a new one restarts its stream)
  // J-145: the share of the render in the output (0 realtime ... 1 render) and
  // the frame it applies to next: switches between the two crossfade.
  mutable double rtMix = 0;
  mutable int64_t rtMixAt = -(int64_t{1} << 62);
  // K-321: its Track Receipt slot (renderAudioClips; the thread that renders the clip's channel).
  mutable tap::SlotCache tapSlot;
};

// Adds a channel's audio clips to L/R for block samples [from, from + len),
// whose first sample sits `clock` samples after `anchorTick` (engine clock).
// `pitchSemis` is the channel pitch (knob, master pitch, automation): it
// transposes the clips without changing their timing.
// K-64: does a clip of `clips` (sorted by start) play or start priming between ticks t0 and tA, the
// end of the block plus audioClipLookahead() seconds?
bool audioClipsNear(const std::vector<ProgAudioClip>& clips, double t0, double tA);
double audioClipLookahead();
// grid-1118: `skipTrack` (null: none): per playlist track, nonzero skips that track's clips (a clip grid clip
// overrides the arrangement there).
void renderAudioClips(const std::vector<ProgAudioClip>& clips, const TempoMap& map, double sampleRate, double anchorTick,
                      int64_t clock, int from, int len, float* L, float* R, double pitchSemis = 0, const uint8_t* skipTrack = nullptr);

struct ProgChannel {
  ObjectId id = kNoId;
  bool restable = false;  // K-64: an idle channel with nothing near may be left out of a block
  // K-277: Rest silent instruments: the instrument may rest once silent with nothing playing it
  // (an instrument channel, not kept running, nothing reads its outputs or drives its parameters).
  bool restSilent = false;
  std::vector<ProgAudioClip> audio;  // audio clips played through this channel (song mode), by start
  // K-91: the channel's clips another renderer plays (an ARA plug-in; engine/ExternalClips.h), added
  // where `audio` plays (song mode). Null: none.
  std::shared_ptr<ExternalClipRenderer> external;
  // K-87: a frozen channel's render (or, on a channel the builder adds for a frozen mixer track,
  // the track's render): frame k plays at song sample k, in song mode, instead of an instrument.
  SamplePtr frozen;
  double frozenDelay = 0;  // frames (engine rate) the render plays late: the frozen effects' latency, compensated
  // K-94: on the channel the builder adds for the video: its sound, and the song sample its first picture is on.
  std::shared_ptr<VideoSoundPlayer> video;
  int64_t videoStart = 0;
  // K-87: the instrument is unloaded (frozen, covered by a frozen track, hibernating): notes played
  // by hand are held until a build loads it; `asleep` (hibernating): the song's notes are held too.
  bool unloaded = false, asleep = false;
  std::shared_ptr<ChannelRuntime> rt;
  PluginState plugin;
  ChannelAux aux;
  mutable float gainL = 0, gainR = 0;  // target strip gains (taper, pan, mute applied)
  // Channel pitch (transpose + knob + fine tune) + master pitch, semitones: what notes started in
  // this block add (audio thread: changes only where the engine tells the instrument,
  // AudioEngine::syncChannelPitch).
  mutable float pitchOffset = 0;
  // The pitch automation and links ask for (semitones, as pitchOffset); taken at the next block.
  mutable float pitchTarget = 0;
  mutable bool pitchLinked = false;    // automation / a link has set pitchCentsLive in this Program
  bool pitchMoves = false;             // J-153: automation / a link moves the channel pitch
  float volume = 0.78f, pan = 0, masterPitch = 0;  // unlinked strip values (masterPitch includes the channel fine tune)
  float finePitch = 0;                 // 0.7.9: Channel::fine in semitones (separate from song.masterPitch)
  float swingMix = 1.0f;               // 0.7.9: Channel::swingMix (0..1) for live SongSwing / SongGrooveAccent
  bool swingTruncate = false;          // 0.7.9: Channel::swingTruncate for live SongSwing
  float pitchCents = 0;                // Channel::pitchCents
  mutable float pitchCentsLive = 0;    // audio thread: live channel pitch in cents
  int transpose = 0;                   // K-411: Channel::transpose (whole semitones, -48..48)
  mutable int transposeLive = 0;       // audio thread: live integer semitone transpose
  mutable bool transposeLinked = false;
  bool transposeMoves = false;         // K-411: automation / link moves ChannelParam::Transpose
  bool hosted = false;                 // K-411: hosted VST3/AU/CLAP/LV2 instrument
  int bendRange = 2;                   // Channel::bendRange
  bool muted = false;
  int mixer = 0;               // index into Program::mixer
  std::vector<int> auxMixer;   // multi-output instruments: mixer index per extra output (-1 = unused)
  std::vector<NoteEv> song;    // song-mode events, sorted by `on`
  std::vector<ProgNoteFx> noteFx;  // note processors, in order
  mutable PluginState live;    // instrument state with linked parameters applied (audio thread)
  bool modded = false;         // a link targets an instrument parameter
  // K-142 (0.7.8, audio thread): a link, automation or the host bank changed a value of `live`
  // since the channel's last block (a resting instrument wakes for it; runChannel clears it).
  mutable bool liveMoved = false;
  bool controller = false;     // instrument has control outputs
  bool stripLinked = false;    // a link drives volume, pan or mute
  int latency = 0;             // K-471 P2: the instrument's latency the build compensated (compileGraph)
  mutable float modVolume = 0.78f, modPan = 0;  // (audio thread)
  mutable GainSteps steps;     // K-317: strip gains per control block of a stepped block (audio thread)
  mutable bool modMuted = false;
  // Note settings (see Channel).
  int polyphony = 0;
  bool mono = false, porta = false;
  float portaTime = 0.1f;
  std::vector<ArtSend> articulations;  // the channel's articulation map
  ExprSettings expr;  // K-144
  int cutGroup = 0, cutBy = 0;
  std::vector<int> layer;  // layer children (Program channel indices), for live notes
  int layerMode = 0;
  // K-169: the zone of each child in `layer` (same order), whether the layer uses zones / the
  // newer modes (else the older all / random dispatch runs), whether a child is soloed, and the
  // layer's macro values (set from the song, automation and links; read by the macro links).
  std::vector<LayerZone> layerZones;
  bool layerRack = false, layerSolo = false;
  mutable float macroLive[kLayerMacros] = {};
  int keyLo = 0, keyHi = 127;  // J-31: Channel key range (live notes outside it do not play)
  int midiPort = -1;           // J-165: MIDI Out channels (gl.midiout): their port, else -1
  // Channels listening on this channel's MIDI output port (hosted plugins'
  // MIDI out, see Channel::midiOutPort; MIDI Out channels' Port): Program channel indices.
  // Links that would close a loop are left out (ProgramBuilder).
  std::vector<int> midiTargets;
  // A MIDI Out channel with listeners: it runs before the other instruments of the block and
  // its messages reach them in the same block, at their sample offsets (Program::midiOrder).
  bool midiFirst = false;
  // The channel listens to a MIDI Out channel: its note processors run after the delivery.
  bool midiFed = false;
  // Sustain pedal (ChannelParam::Sustain): its unlinked value, whether automation or a link
  // moves it, and its value now (audio thread).
  bool sustain = false, sustainMoves = false;
  mutable bool sustainLive = false;
  // GitHub #109: the channel's MIDI controllers (Channel::midiCc).
  struct Cc {
    uint8_t cc = 0;
    float base = 0;
    mutable float live = 0;
    bool moves = false;          // automation or a link moves it (one that nothing moves is not sent)
    int from = -1, fromCc = -1;  // a layer's controller, for the channels it plays: that channel, and its entry
  };
  std::vector<Cc> cc;  // (every entry of the channel, then those of the layers above it)
};


// One input a mixer node pulls (summed in list order, so the result does not
// depend on which thread produced it), with its delay compensation.
struct ProgInput {
  enum Kind : uint8_t { Channel, Send, SlotSend, Sidechain, ChannelAux, Track };  // Track: a track's output at unity (J-45)
  Kind kind = Channel;
  int src = 0;    // Channel / ChannelAux: channel index; others: source mixer index
  int index = 0;  // Send / Sidechain: index into the source's list; SlotSend: slot index; ChannelAux: extra output
  int out = -1;   // SlotSend from a multi-output effect: output (PluginInfo::sendParams index)
  PdcTap tap;
  bool fromChannel() const { return kind == Channel || kind == ChannelAux; }
};

struct ProgSlot {
  std::shared_ptr<EffectRuntime> rt;
  BedFx bedMode = BedFx::None;  // K-480 S6a: on a bed track with surround on (else None)
  std::shared_ptr<BedDelay> bedDelay;  // K-480 S6a: BedFx::Bypassed with latency: the bed's delay
  PluginState plugin;
  ChannelAux aux;  // pack effects (see packs::prepareAux)
  mutable bool enabled = true;  // (audio thread when linked)
  mutable float mix = 1;     // (audio thread when linked)
  mutable PluginState live;  // state with linked parameters applied (audio thread)
  bool modded = false;
  bool controller = false;   // effect has control outputs
  // K-64: realtime playback leaves this effect out once this many frames in a row were exact silence
  // in and out, until sound comes again (0: it always runs). See restSeconds() in Program.cpp.
  int restFrames = 0;
  // GitHub #66: a hosted plugin (not a send, return, side input or controller) that may rest while
  // the transport is stopped, its input is silence and its output stays inaudible.
  bool hostedRest = false;
  // GitHub #66: a built-in effect that rests by the same rule (restsWhenStopped(); hostedRest is
  // set too). A hosted one asks its plugin (Effect::restsWhenFaint).
  bool builtinRest = false;
  // K-546: a hosted plugin that may also rest while the transport plays, by the K-64 rule on exact
  // silence (its side input silent too) over Effect::restFramesNow (its reported tail and a hold).
  // Not a send, return, controller or bus (as restFrames).
  bool playRest = false;
  int sendTo = -1;           // send effects: destination mixer index
  int busSend = -1;          // audio bus written by a bus send
  int busRecv = -1;          // audio bus read by a bus return
  int multiSend[kMaxSendOutputs] = {-1, -1, -1, -1};  // PluginInfo::sendParams destinations
  // J-45 (PluginInfo::sideInParam): the slot's sidechain input is its own
  // (sideOwn) — the output of track sideSrc (-1 = none: no sidechain).
  bool sideOwn = false;
  int sideSrc = -1;
  std::vector<ProgInput> sideIn;  // the source's output, compensated to this slot
  int latency = 0;           // samples this slot adds (0 when bypassed)
  bool liveSafe = false;     // K-400b: stays in the path under low-latency monitoring (Effect::liveMonitorSafe)
  // Bus returns: the senders of the bus that run before this track, in
  // summation order, each compensated to this slot's position.
  std::vector<ProgInput> auxIn;
};

// K-224: one Stage room as the engine plays it.
struct ProgRoom {
  double depthK = 0.75;  // the distance gain's exponent (the room's depth strength)
  bool front = true, preDelay = true, earlyOn = true;
  bool on = false;  // a space is chosen (StageSettings::roomType): without one, distance and focus change nothing
  double halfW = 6, depth = 8, wall = 0.5;  // the space's walls (core/StageRooms.h)
};
// The room's width on a track's pan and stereo separation (exactly the track's own at width 1).
inline float roomPan(float pan, float w) { return w == 1.0f ? pan : std::clamp(pan * w, -1.0f, 1.0f); }
inline float roomSep(float sep, float w) { return w == 1.0f ? sep : std::clamp((1.0f + sep) * w - 1.0f, -1.0f, 1.0f); }

// K-480: one send of a placed track into a bed: its panner and the place it was last aimed at
// (audio thread only; the panner is configured there too, so a build never touches it).
struct BedSend {
  spatial::Panner pan;
  float az = 0, spread = 0, sub = 0;
  spatial::Layout layout = spatial::Layout::Stereo;
  spatial::Centre centre = spatial::Centre::All;
  double sampleRate = 0, lfeHz = 0;
  bool primed = false;  // targets set once (the first block takes them at once)
};

// K-480: a track's surround audio state, made by the builder (UI thread) and kept from build to build
// by track id: a placed track's panners (one per send into a bed), a bed track's bed (the Master with a
// surround layout, or a surround bus) and scratch for the sends it pulls. Fixed size: nothing grows.
struct SurroundState {
  static constexpr int kSends = 4;  // a placed track's sends into beds (more: it stays stereo)
  BedSend send[kSends];
  float bed[spatial::kMaxBed][kEngineMaxBlock] = {};
  float tmpL[kEngineMaxBlock] = {}, tmpR[kEngineMaxBlock] = {};
  // K-480 S6a (a bed track): the dry bed of a slot mixed in part; the strip EQ on C/LFE and the surround
  // pairs (MixerRuntime::eq has L/R).
  float dry[spatial::kMaxBed][kEngineMaxBlock] = {};
  StripEqState eqBed[3];
  float gain = 0;  // a bed track's fader on its bed (ramped)
  int64_t stamp = -1;  // the engine block whose bed this holds (a bed left out of a block is not read)
  bool gainPrimed = false;
};

struct ProgMixer {
  size_t room = 0;      // K-224: Program::rooms index
  float roomW = 1.0f;   // K-224: the room's width (1: as the track says)
  ObjectId id = kNoId;
  std::shared_ptr<MixerRuntime> rt;
  mutable float gainL = 0, gainR = 0;  // (audio thread when linked)
  mutable float sep = 0;
  float volume = 0.8f, pan = 0, sepBase = 0;  // unlinked values
  bool invert = false, swap = false;
  mutable StripEqSettings eq;  // strip EQ (MixerTrack::eqGain/eqFreq/eqQ); linked bands change it (audio thread)
  mutable float depth = 0;     // Stage distance (MixerTrack::depth); a link changes it (audio thread)
  mutable float focus = 0;     // Stage focus (MixerTrack::focus); a link changes it (audio thread)
  // K-480: surround. `placed`: panned into its destinations' beds at `az` (degrees, 0 front, + right)
  // with `spread` and the Sub send `sub` (links change them on the audio thread); `bed`: a bed track (the
  // Master of a surround layout, or a surround bus). Both false with no layout: the stereo path, as ever.
  bool placed = false, bed = false;
  mutable float az = 0, spread = 0, sub = 0;
  std::shared_ptr<SurroundState> surr;
  mutable float macroLive[kLayerMacros] = {};  // K-245: the track's macro knobs (automation and links move them)
  uint8_t xfSide = 0;  // K-100: the crossfader side of the clip grid track playing into it (0 none, 1 A, 2 B)
  // K-142 (0.7.8 follow-up): the indices of `slots` that hold an effect (a runtime): the rest are
  // empty slots (most of them), which the graph at rest need not walk.
  std::vector<uint16_t> filledSlots;
  mutable float xlr = 0, xrl = 0;  // Stage placement law: cross gains (left in -> right out, right in -> left out)
  bool silent = false;      // muted, or silenced by another track's solo
  bool soloSilent = false;  // silenced by another track's solo
  mutable bool muteMod = false;  // mute state set by a link (audio thread)
  bool muteLinked = false;
  bool stripLinked = false;  // a link drives volume or pan
  mutable float modVolume = 0.8f, modPan = 0;  // (audio thread)
  mutable GainSteps steps;   // K-317: strip gains per control block of a stepped block (audio thread)
  std::vector<ProgSlot> slots;
  mutable std::vector<std::pair<int, float>> sends;  // (mixer index, level); linked levels change (audio thread, no resize)
  std::vector<std::pair<int, float>> sidechain;  // sidechain-only sends (mixer index, level)
  std::vector<uint8_t> sendPre, sidechainPre;    // per send: taps the pre-fader signal (Send::preFader)
  std::vector<uint8_t> sendRoom;                 // per send: the Stage room send (Send::stageRoom)
  std::shared_ptr<depth::RoomTap> roomTap;       // the room send's pre-delay and reflections (UI-allocated, audio state)
  std::shared_ptr<depth::RoomEarly> roomEarly;   // the Stage room track: its senders' reflections, added after its effects
  bool hasPreSend = false;   // some send taps the pre-fader signal (the engine keeps a copy)
  bool disabled = false;     // MixerTrack::disabled: input passes straight through
  bool threaded = true;      // MixerTrack::threaded: off = runs on the audio thread only
  int latencyManual = 0;     // MixerTrack::latencyOffset (samples, part of latOwn)
  bool hasSidechain = false;  // some track feeds this track's sidechain input
  // Graph (see Program::graph): inputs pulled into the bus and the sidechain
  // buffer, and plugin delay compensation figures.
  std::vector<ProgInput> inputs, scInputs;
  // Audio input (MixerTrack::input): first device channel (-1 = none), pair or
  // mono, monitoring mode (InputMonitor) and the record arm.
  int inFirst = -1;
  bool inStereo = true;
  float inGain = 1.0f;     // K-123: the input's trim (linear; negative = polarity inverted)
  bool inProcessed = false;  // inGain != 1: the input is read from MixerRuntime::inL / inR
  uint8_t monitor = 0;
  bool armed = false;
  uint8_t recPoint = 0;  // J-31: RecordPoint (MixerTrack::recPoint)
  // K-123 (0.7.7): capture while armed (an armed track recording its input); shared with the
  // builder, which keeps it from build to build and makes a new one only when its length changes.
  std::shared_ptr<ArmedRing> armRing;
  int latIn = 0;    // path latency at the track input (compensated: all inputs arrive aligned)
  int latOwn = 0;   // latency of the track's own effects
  int latOut() const { return latIn + latOwn; }
};

// Compiled internal controller link (see ModLink).
struct ProgLink {
  enum Kind : uint8_t {
    ChanPlugin, ChanVolume, ChanPan, ChanPitch, ChanMute, ChanNoteFx,
    MixVolume, MixPan, MixSep, MixMute, SlotParam, SlotMix,
    MixEqGain, MixEqFreq, MixEqQ,  // param = band 0..2
    MixSend,                       // param = index into ProgMixer::sends
    SlotEnable,
    ChanMacro,                     // K-169: a layer's macro (param = the macro)
    MixDepth,                      // Stage distance (MixerTrack::depth)
    MixFocus,                      // Stage focus (MixerTrack::focus)
    ChanSustain,                   // the channel's sustain pedal (ChannelParam::Sustain)
    ChanCc,                        // a MIDI controller of the channel (param = index into ProgChannel::cc)
    ChanTranspose,                 // K-411: per-channel semitone transpose (ChannelParam::Transpose)
    MixMacro,                      // K-245: a mixer track's macro (param = the macro)
    LfoSetting,                    // K-247: a board LFO's own setting (fx = the LFO, param = lfo::LfoParam)
    SongTempo,                     // 0.7.9: song tempo (SongParam::Tempo, BPM)
    SongSwing,                     // 0.7.9: global swing amount (SongParam::Swing, 0..1)
    SongMasterPitch,               // 0.7.9: master pitch (SongParam::MasterPitch, semitones)
    SongGrooveAccent,              // 0.7.9: groove accent depth (SongParam::GrooveAccent, 0..1)
    SongXfade,                     // K-100: the Pads view's crossfader (0..1)
    SongMacro,                     // K-100: a performance macro (param = the macro)
    MixAzimuth,                    // K-480: a placed track's direction (MixerParam::Azimuth, degrees)
    MixSpread,                     // K-480: its spread (MixerParam::Spread, 0..1)
    MixSubSend                     // K-480: its Sub send (MixerParam::SubSend, 0..1)
  };
  // source: a channel instrument (srcChannel) or a mixer slot (srcMixer, srcSlot); K-169: a
  // channel's macro (srcChannel = the channel, srcMacro = the macro); K-245: a mixer track's macro
  // (srcMixer = the track, srcMacro = the macro)
  int srcChannel = -1, srcMixer = -1, srcSlot = -1, output = 0, srcMacro = -1;
  Kind kind = ChanPlugin;
  int chan = -1, mixer = -1, slot = -1, fx = -1, param = -1;
  ParamDesc desc;
  double base = 0;  // unlinked normalized value (formula variable `base`)
  float min = 0, max = 1, smoothMs = 0;
  ModCurve curve = ModCurve::Linear;
  bool invert = false;
  // 0.7.9: the curve's settings; a drawn curve is baked into curveTable here (the builder, UI thread).
  int curveSteps = kCurveDefaultSteps;
  float curveBend = kCurveDefaultBend;
  std::shared_ptr<const CurveTable> curveTable;
  Expr formula;     // ModCurve::Formula; variables: input, base, t, beat
  std::shared_ptr<LinkRuntime> rt;
  // K-247: its source is a macro an LFO moves: applied in the LFO pass (Program::lfoOps), after that
  // LFO, instead of the first pass over the links.
  bool late = false;
};

// K-247: a board LFO compiled for the audio thread (Song::lfos).
struct ProgLfo {
  ObjectId id = kNoId;
  bool on = true;
  LfoShape shape = LfoShape::Sine;
  float pulseWidth = 0.5f;
  int randomSteps = 4;
  uint32_t seed = 1;
  std::shared_ptr<const std::array<float, 512>> table;  // Drawn: one cycle (built on the UI thread)
  bool tempoSync = true;
  int rateKind = 0;
  float fadeIn = 0;
  bool unipolar = false;
  LfoRestart restart = LfoRestart::OnPlay;
  int noteChannel = -1;  // Each note: Program channel index
  // 0.7.8: Chaos and Random (SongLfo::kind and their settings). A Random source's trigger is compiled
  // to tempoSync / restart (Tempo: synced, On play; Hz: Free; Note: Each note; Roll: none).
  LfoKind kind = LfoKind::Lfo;
  RandomTrigger trigger = RandomTrigger::Tempo;
  bool centred = false;
  int quantise = 0;
  uint32_t roll = 0;
  // Its own settings (lfo::LfoParam order: depth, offset, phase, smooth, rate Hz, rate note,
  // character; K-476 M2: attack, decay, sustain, release), live: links and automation write them
  // (applyLinkValue, LfoSetting).
  mutable float live[lfo::kLfoLiveParams] = {1, 0, 0, 0, 1, 5, 0.5f, 5, 300, 0.6f, 400};
  // K-476 M2: an Envelope's switches (its times are live[7..10]).
  bool legato = false;
  float velAmount = 0;
  mutable float value = 0;  // this control block's output
  std::shared_ptr<LfoRuntime> rt;
};
// K-247: one LFO link of a target.
struct ProgLfoLink {
  int lfo = 0;  // index into Program::lfos
  float amount = 0, min = 0, max = 1, smoothMs = 0;
  uint8_t mode = kModAround, direction = kModBothWays;
  bool invert = false;
  ModCurve curve = ModCurve::Linear;
  int curveSteps = kCurveDefaultSteps;       // 0.7.9 (as ProgLink)
  float curveBend = kCurveDefaultBend;
  std::shared_ptr<const CurveTable> curveTable;
  std::shared_ptr<LfoLinkRuntime> rt;
};
// K-247: a parameter the board's LFOs move, with all its LFO links (applied once per block, added up).
struct ProgLfoTarget {
  ProgLink target;  // target fields and the target's link runtime
  std::vector<ProgLfoLink> links;
};
// K-247: one step of the LFO pass, in an order that lets every value pass on in the same block.
struct ProgLfoOp {
  enum Kind : uint8_t { Eval, Target, Late };
  Kind kind = Eval;
  int index = 0;  // Program::lfos / lfoTargets / links
};

// PH-09: a host macro linked to a parameter (plugin build).
struct ProgMacro {
  bool valid = false;
  ProgLink target;  // target fields only
};

// Automation of one parameter by playlist automation clips (arrangement):
// evaluated every control block in song mode, applied like a controller link.
struct ProgAutoLane {
  ProgLink target;  // target fields (kind, indices, desc, rt); source fields unused
  AutomationLane lane;
  bool events = false;  // J-210: plays recorded events (stepped on their samples, see AutomationClip::events)
};

struct ProgPattern {
  ObjectId id = kNoId;
  Tick length = 0;
  Tick bar = 384, beat = 96;  // K-179: the pattern's own meter (pattern mode metronome and transport)
  int group = 0;              // compound meter: beats per accent group (else 0)
  std::vector<std::vector<NoteEv>> perChannel;  // index = channel index, sorted by `on`
  std::vector<ProgAutoLane> autos;              // pattern automation (pattern mode), pattern ticks
};

// Live mode: a clip of the live area compiled for launching. Content ticks
// run from 0 (the clip's start, its offset applied) to `length`.
struct ProgLiveClip {
  ObjectId clip = kNoId;  // Clip::id
  int track = 0;
  Tick length = 1;
  bool once = false;  // Clip::launchOnce: the track stops at its end
  // grid2-1118: the clip's own launch settings (Clip::launchSet: -1 = its track's) and its scene.
  int pad = -1;
  int quant = -1;
  bool legato = false;
  FollowSpec follow;
  int scene = -1;
  struct Ev {
    int channel = 0;  // Program channel index
    NoteEv e;         // content ticks
  };
  std::vector<Ev> notes;             // sorted by e.on
  std::vector<ProgAutoLane> autos;   // pattern automation / automation clip, content ticks
  int audioChannel = -1;             // audio clip: Program channel index
  std::vector<ProgAudioClip> audio;  // audio clip compiled at tick 0 on the constant tempo map (0 or 1 entry)
  // K-100: the clip's audible audio loop layers (each on its own take channel; MIDI layers' notes are
  // in `notes`, scaled by their gain). Built on the UI thread; at most kMaxClipLayers.
  struct LayerAudio {
    int channel = -1;  // Program channel index
    std::vector<ProgAudioClip> audio;
  };
  std::vector<LayerAudio> layerAudio;
  int layers = 0;  // the clip's layers (all of them, audible or not)
};
// Live settings of one playlist track that has live clips.
struct ProgLiveTrack {
  int track = 0;
  LaunchGrid launch = LaunchGrid::FourBeats;
  PadMode pad = PadMode::Trigger;
  FollowMode follow = FollowMode::Loop;
  LaunchGrid syncStart = LaunchGrid::Now;
  std::vector<int> clips;  // indices into Program::liveClips, by playlist position
};
// grid2-1118: a scene of the Clips grid, launched as one (AudioEngine::launchScene): per playlist track the
// clip of its slot (kNoId: an empty slot) and whether an empty slot has its stop button; the scene's tempo
// and time signature (0: none) and follow actions.
struct ProgScene {
  std::vector<ObjectId> clips;
  std::vector<uint8_t> stop;
  double tempo = 0;
  int sigNum = 0, sigDen = 0;
  FollowSpec follow;
};

// Task graph of one block: channels (generators) feed mixer tracks, tracks
// feed tracks. Tasks 0..C-1 are channels, C.. are mixer tracks (by index);
// absent tasks (no instrument, track not processed) have deps < 0.
struct ProgGraph {
  int channels = 0, tasks = 0, active = 0;
  std::vector<int> deps;                     // predecessors per task (-1 = absent)
  std::vector<std::vector<int>> dependents;  // tasks unblocked when a task completes
  std::vector<int> serial;                   // single-thread order (channels by index, then mixer order)
  std::vector<uint8_t> mainOnly;             // per task: must run on the audio thread (worker 0)
  // K-474 I-5 (critical path first): the tasks without predecessors in the order the ready queue starts
  // with, heaviest remaining path first; `dependents` lists are in the same order. Only the order work
  // is handed out in follows it: what each task computes and the order inputs are summed do not.
  std::vector<int> seedOrder;
  std::vector<double> priority;  // per task: its longest weighted path to the output (0: absent)
  // Audio-thread scratch for task handout, sized here (UI thread).
  std::unique_ptr<std::atomic<int>[]> pending, ready;
};

// J-85: a marker action compiled for the audio thread (song mode, realtime
// playback). Playback acts when it reaches `tick` from earlier positions.
struct ProgMarkerEvent {
  enum Kind : uint8_t { Skip, Pause, Stop, LoopBack };
  double tick = 0;
  double from = -1;   // LoopBack (FL marker loop): applies only from this position on
  double target = 0;  // Skip / LoopBack: where playback continues
  Kind kind = Skip;
};

struct Program;
// K-179: the metronome's next beat line at or after `first` and its accent (2 bar start, 1 compound
// group start, 0 other beat): the song's meter map in song time, the pattern's meter in pattern
// mode (`pat`), the song's meter at the start otherwise. No allocation (audio thread).
struct MetronomeBeat {
  Tick tick;
  int accent;
};
MetronomeBeat metronomeBeat(const Program* p, const ProgPattern* pat, bool song, Tick first);

struct Program {
  // K-471 P2: this Program's number among every Program built in the process (later builds have higher
  // ones); parameter patches (AudioEngine::patchProgram) name the Program they are for by it.
  uint64_t serial = 0;
  double tempo = 140;
  int ppq = kDefaultPpq;
  std::vector<uint32_t> trackKeys;  // K-94: a key per playlist track that goes with it when tracks are inserted, deleted or moved
  MtcSong mtc;  // K-94: the song's own timecode, for MIDI timecode out
  Tick barTicks = 384;   // the song's meter at the start (song time later follows `meter`)
  Tick beatTicks = 96;
  // K-179: the song's meter changes (built on the UI thread; the audio thread only searches it).
  MeterMap meter;
  Tick songEnd = 0;      // last clip end (0 = empty)
  Tick songLoopEnd = 0;  // song end rounded up to whole bars (>= one bar)
  // J-85 marker actions: events sorted by tick, and where the song end wraps
  // to (the last song loop marker before songLoopEnd; < 0 = the song start).
  std::vector<ProgMarkerEvent> markerEvents;
  double songLoopStart = -1;
  // K-477 H1: the song's chords and keys (ops::harmonyTimeline; empty: none), read by ProcessContext::harmony.
  std::vector<HarmonySpan> harmony;
  std::vector<ProgChannel> channels;
  // MIDI Out delivery order: MIDI Out channels with listeners and the channels they feed, each
  // after every MIDI Out channel that feeds it (Program channel indices).
  std::vector<int> midiOrder;
  // The song's master pitch (semitones): MIDI Out channels send notes with it, so the channels
  // they feed (which add it again) get notes without it.
  float masterPitch = 0;
  // 0.7.9: live internal-controller links on song settings (audio thread, zero allocation).
  mutable double modTempo = 0;
  mutable float modMasterPitch = 0;
  mutable float modSwing = 0;
  mutable float modGrooveAccent = 1;
  // K-100: the crossfader (the song's value; automation, links and macros move it on the audio thread)
  // and its curve; the performance macros' live values (links read them).
  mutable float xfadeLive = 0.5f;
  uint8_t xfadeCurve = 0;
  bool xfadeUsed = false;  // some mixer track has a side
  mutable float perfMacroLive[kPerfMacros] = {};
  bool tempoLinked = false;
  bool masterPitchLinked = false;
  bool swingLinked = false;
  bool grooveAccentLinked = false;
  groove::Warp liveGroove;  // full-strength groove shape (amount=1, accent=1), UI-built, fixed-size
  // Links between MIDI ports left out because they would feed a channel's MIDI back to itself
  // (for the interface: which channels, as (sender, listener) channel ids).
  std::vector<std::pair<ObjectId, ObjectId>> midiLoops;
  std::vector<ProgPattern> patterns;
  std::vector<ProgMixer> mixer;
  std::vector<int> order;  // mixer processing order (indices), master last
  int master = 0;
  ProgGraph graph;
  bool pdc = true;        // plugin delay compensation applied
  int outputLatency = 0;  // samples from the transport to the master output (PDC on); renders skip them
  std::vector<std::shared_ptr<PdcDelay>> pdcLines;  // owners of the delay lines the inputs use
  std::vector<ProgLink> links;  // internal controller links
  // K-247: the LFO board: its LFOs (song order), the parameters they move, and the pass that runs
  // them after the links and automation (empty: no LFOs, the links run exactly as before).
  std::vector<ProgLfo> lfos;
  std::vector<ProgLfoTarget> lfoTargets;
  std::vector<ProgLfoOp> lfoOps;
  // The Stage (Song::panLaw, Song::stage; engine/DepthStage.h).
  int panLaw = 0;             // 0 Balance, 1 Constant power, 2 Stage placement
  // K-224: the Stage rooms (Song::stage, Song::stageRooms), never empty; ProgMixer::room indexes it.
  std::vector<ProgRoom> rooms = std::vector<ProgRoom>(1);
  const ProgRoom& roomOf(const ProgMixer& m) const { return rooms[m.room < rooms.size() ? m.room : 0]; }
  // K-480: the surround layout (Song::surround; Stereo: off, the engine as before), its centre rule and
  // the Sub send's low-pass.
  spatial::Layout layout = spatial::Layout::Stereo;
  spatial::Centre centre = spatial::Centre::All;
  double lfeHz = 120;
  bool hasNoteFx = false;       // some channel has note processors
  // Arrangement: automation clips, tempo map (song mode), constant map (pattern mode).
  std::vector<ProgAutoLane> autos;
  TempoMap tempoMap, flatMap;
  // Links and automation are evaluated on a fixed control-block grid.
  // (0.7.8: lfoOps, not lfos: a Chaos or Random source that moves nothing is not run, see compileLfoPass)
  bool movesCc = false;  // automation or a link moves a channel's MIDI controller
  bool controlGrid() const { return !links.empty() || !autos.empty() || hasPatternAutos || hasMacros || hasHostBank || !lfoOps.empty(); }
  // PH-09: host macros (index = macro) and whether any is linked.
  std::vector<ProgMacro> macros;
  bool hasMacros = false;
  // J-131: the plugin whose parameters the host parameters drive (target fields of
  // parameter 0; ProgramBuilder::setHostParamBank) and its descriptors.
  ProgLink hostBank;
  bool hasHostBank = false;
  const PluginInfo* hostBankInfo = nullptr;
  bool hasCutGroups = false;    // some channel cuts channels (cut groups)
  bool hasPatternAutos = false;  // some pattern or live clip carries automation
  bool hasEventLanes = false;    // J-210: some lane plays recorded events (blocks split on their steps)
  // K-193: the meter changes and a hosted plugin reads the meter: blocks split at each change, so
  // the plugin sees the new meter from the change's first sample. Built-in plugins never read it.
  bool meterReaders = false;
  // K-5: slide notes glide the sounding notes of every colour (Song::slidesAnyColour, projects
  // saved before slides kept to their colour group); false: only the notes of their own colour.
  bool slidesAnyColour = false;
  // GitHub #87: slide notes glide the velocity of the notes they slide too (Song::slidesVelocity).
  bool slidesVelocity = true;
  // Live mode: the live area's clips and the tracks they sit on.
  std::vector<ProgLiveClip> liveClips;
  std::vector<ProgLiveTrack> liveTracks;
  // grid2-1118: the Clips grid's scenes (every scene up to the last one with a clip or settings), the live
  // area's end (where the Clips Arrangement starts) and the project it was built for (ProgramBuilder::
  // setOriginEpoch; 0: a render). A new program of the same project whose live area ends elsewhere moved
  // the Arrangement (a scene inserted or deleted): the engine moves the transport with it.
  std::vector<ProgScene> scenes;
  Tick liveOrigin = 0;
  uint64_t originEpoch = 0;
  int liveTrackIndex(int track) const {
    for (size_t i = 0; i < liveTracks.size(); ++i)
      if (liveTracks[i].track == track) return static_cast<int>(i);
    return -1;
  }
  int liveClipIndex(ObjectId clip) const {
    for (size_t i = 0; i < liveClips.size(); ++i)
      if (liveClips[i].clip == clip) return static_cast<int>(i);
    return -1;
  }

  const ProgPattern* pattern(ObjectId id) const {
    for (const auto& p : patterns)
      if (p.id == id) return &p;
    return nullptr;
  }
  int channelIndex(ObjectId id) const {
    for (size_t i = 0; i < channels.size(); ++i)
      if (channels[i].id == id) return static_cast<int>(i);
    return -1;
  }
};

// Builds Programs and owns the runtime registries (UI thread only).
// K-59: the builder's first-block warm-up (setWarmUp) for a new built-in instrument or effect
// a host of plugins keeps inside (Junction), on the preparing thread before any audio thread
// sees it. Installed plugins are never run here; types that need no warm-up are left alone.
// (K-471 P7: an effect the loader preloads is warmed up by preload(), so the swap's build does none.)
void warmUpBuiltin(Generator& g, const std::string& type, const PluginState& state, const ChannelAux& aux, double sampleRate);
void warmUpBuiltin(Effect& fx, const std::string& type, const PluginState& state, const ChannelAux& aux, double sampleRate);
// K-471 P7: one deferred warm-up (any thread; the job's runtime is shared with nothing else meanwhile).
// Marks the runtime warmed.
void runWarmJob(std::shared_ptr<EffectRuntime>& rt, const PluginState& state, const ChannelAux& aux, double sampleRate);
// K-142 (0.7.8, tests): the engine's resting rules for a built-in effect: K-64, seconds of exact
// silence in and out before realtime playback leaves it out (0: never by that rule); GitHub #66,
// whether it rests by the faint rule as the engine's own (without asking Effect::restsWhenFaint).
double effectRestSeconds(const PluginState& state);
bool effectRestsWhenStopped(const std::string& type);

class ProgramBuilder {
 public:
  std::shared_ptr<const Program> build(const Song& song);
  // grid2-1118: the project the next builds are for (Document::projectEpoch; 0: none, as renders).
  void setOriginEpoch(uint64_t e) { originEpoch_ = e; }
  // Sample rate the program will run at (hosted plugins prepare for it).
  void setSampleRate(double sr) { sampleRate_ = sr; }
  double sampleRate() const { return sampleRate_; }
  // Plugin delay compensation (Options): delays earlier paths so every input
  // of a mixing point arrives aligned. Off: latencies are reported only.
  void setPdc(bool on) { pdc_ = on; }
  // K-474 I-5: the measured cost of channels and mixer tracks (any unit, e.g. a smoothed share of one
  // core), by id, for the order parallel blocks hand their tasks out in (critical path first). Absent
  // ids weigh as the lightest measured one; with none at all, every task weighs 1 (the path length).
  // It changes the order work is handed out in, never the sound.
  void setTaskWeights(std::map<ObjectId, double> w) { taskWeights_ = std::move(w); }
  // Whether `now` differs from the weights last handed over enough to hand them over again: another
  // set of ids, or any weight moved by more than `rel` of its old value (UI thread; keeps a smoothed,
  // always-moving measure from being copied into the builder every frame).
  static bool taskWeightsDiffer(const std::map<ObjectId, double>& sent, const std::map<ObjectId, double>& now, double rel = 0.05) {
    if (sent.size() != now.size()) return true;
    for (auto a = sent.begin(), b = now.begin(); a != sent.end(); ++a, ++b) {
      if (a->first != b->first) return true;
      const double d = a->second - b->second;
      if ((d < 0 ? -d : d) > rel * (a->second > 0 ? a->second : 0)) return true;
    }
    return false;
  }
  bool pdc() const { return pdc_; }
  // J-30: builds never wait for sample decoding (SampleCache::NonBlocking):
  // samples not decoded yet are queued and left out (silence) until a later
  // build; the caller rebuilds when SampleCache::generation() changes. Off by
  // default (offline renders and tools need every sample).
  void setAsyncSamples(bool on) { asyncSamples_ = on; }
  // K-94: the video's own sound plays (straight into the Master), and Song mode goes on to the video's end. Off by
  // default: a render leaves it out unless it was asked for (RenderJob::videoSound).
  // `live`: playing never waits for the disk (a render does).
  void setVideoSound(bool on, bool live = false) { videoSound_ = on, videoLive_ = live; }
  std::shared_ptr<VideoSoundPlayer> videoSound() const { return video_; }  // of the last build; null: none plays
  // Instruments and effects that size their buffers in their first block get
  // that block here, on the builder's thread, before the audio thread sees
  // them. Off only in the test that proves it does not change the sound.
  void setWarmUp(bool on) { warmUp_ = on; }
  // J-196: while an edit goes on (a knob or handle held), builds start no
  // new clip renders (pitch, stretch): renders already made still play, the
  // realtime stretch plays the rest. deferredRenders(): the last build left
  // some out (the caller builds again once the edit is over).
  void setDeferRenders(bool on) { deferRenders_ = on; }
  // K-123 (0.7.7): seconds of input every armed track keeps while not recording (capture while
  // armed). 0 (the default, offline renders): only the short ring a punch crossfade reaches into.
  // The rings of all armed tracks together stay within kArmedCaptureBudget bytes; tracks past it
  // keep the short ring. A ring is made here (never on the audio thread) and kept while its length
  // stays the same.
  void setArmedCapture(double seconds) { armedSeconds_ = seconds; }
  double armedCapture() const { return armedSeconds_; }
  static constexpr double kArmedCaptureBudget = 512.0 * 1024.0 * 1024.0;
  bool deferRenders() const { return deferRenders_; }
  bool deferredRenders() const { return deferred_; }
  // J-196: the last build (an edit in progress) left some clips without the
  // realtime voice they need (a few new ones per build): build again.
  bool voicesPending() const { return voicesPending_; }
  // J-196: writes the clip levels of `song` (gains, fades, declick; see
  // clipLevelsOnly in Document.h) into the Program this builder built last,
  // while it plays, instead of a build. Only valid when nothing else changed
  // since that build; false when it cannot (that Program is gone, a clip it
  // plays is missing): build instead.
  bool patchClipLevels(const Song& song);
  // K-471 P2: a run of plain parameter value edits (Document::paramsOnlySince) written into the
  // Program this builder built last, instead of a build: each write is a float of that Program and its
  // new value, the same value a build of `song` would give it, which the audio thread stores at the
  // start of a block (AudioEngine::patchProgram). `song` is the edited song (the song the last build
  // played, plus these edits). False when a build is needed instead: a parameter that does more than
  // set its own value (routing, latency, rest time, prepared data, MIDI ports, an automated or linked
  // parameter), frozen or sleeping units, a missing object, or that Program is gone.
  struct ParamWrite {
    float* at = nullptr;
    float value = 0;
    int wakeChannel = -1;  // a channel whose resting instrument this write wakes (-1: none)
  };
  bool patchParams(const Song& song, const std::vector<ParamId>& ids, std::vector<ParamWrite>& out);
  // The Program this builder built last (null when it is gone).
  std::shared_ptr<const Program> lastProgram() const { return last_.lock(); }
  uint64_t paramPatches() const { return paramPatches_; }
  // The next build does not compare effect states with the Program built last (the audio thread may
  // still be storing parameter patches into it: AudioEngine::programPatchesPending); its effects are
  // matched by their slot ids and places only.
  void ignorePreviousStatesOnce() { ignorePrevStates_ = true; }
  // J-196: counters (tests): builds, level patches, clip voices made / kept.
  uint64_t builds() const { return builds_; }
  uint64_t patches() const { return patches_; }
  uint64_t voicesMade() const { return voicesMade_; }
  uint64_t voicesReused() const { return voicesReused_; }
  // K-471 P7: effects a build warmed up itself (a first block on the builder's thread; for an open the
  // loader's preload does it, a slice at a time, so the swap's build does none).
  uint64_t buildFxWarmUps() const { return buildFxWarmUps_; }
  // K-471 P7 (tests): effects preload() warmed up itself (on the calling thread), not deferred.
  uint64_t preloadFxWarmUps() const { return preloadFxWarmUps_; }
  // K-471 P7 (tests): effects whose prepared data preload() made (only those it warms up need it there;
  // the build prepares every effect's own).
  uint64_t preloadFxAux() const { return preloadFxAux_; }
  // PH-09: parameters the host macros drive (index = macro, owner kNoId = not
  // linked); compiled into Program::macros by the next build.
  void setHostMacros(const std::vector<ParamId>& targets) { macroTargets_ = targets; }
  const std::vector<ParamId>& hostMacros() const { return macroTargets_; }
  // J-131: host parameter k drives parameter k of the plugin at `firstParam`
  // (channelPluginParam(ch, 0) / slotParam(track, slot, 0)); kNoId owner = none.
  void setHostParamBank(ParamId firstParam) { bankTarget_ = firstParam; }
  // Checkpoint 60 (N59-01): the automation override of the live builder (the app's; a render's own
  // builder never has one, so renders and exports always follow the automation). While a parameter
  // is held, its automation lanes play `normalized` (the control's own value) instead of their
  // curve; no build is needed (the flag sits in the target's link runtime, read by the audio thread).
  void holdAutomation(ParamId pid, double normalized);
  void releaseAutomation(ParamId pid);
  void releaseAllAutomation();
  bool automationHeld(ParamId pid) const;
  // True when a hosted plugin's reported latency differs from the one the
  // last Program was compensated for (the caller rebuilds).
  bool latencyChanged() const;
  // True when a hosted instance asks to be replaced (reload after a crash,
  // sandbox or processing options changed): the caller rebuilds.
  bool staleInstances() const;
  // K-87: renders of frozen units for the next builds (app: freeze::Plan with decoded files):
  // a frozen channel plays its file instead of an instrument; a frozen mixer track gets one
  // added channel (id = the track's id, after the song's channels) playing its file into it.
  void setFrozenAudio(std::map<ObjectId, SamplePtr> channels, std::map<ObjectId, SamplePtr> mixers) {
    frozenChannels_ = std::move(channels);
    frozenMixers_ = std::move(mixers);
  }
  // K-87: channels whose instrument the next builds leave unloaded (ProgChannel::unloaded), and of
  // those the hibernating ones (ProgChannel::asleep).
  void setUnloaded(std::set<ObjectId> channels, std::set<ObjectId> asleep) {
    unloadedChannels_ = std::move(channels);
    asleepChannels_ = std::move(asleep);
  }
  // Runtime access for the UI (meters). May return nullptr.
  std::shared_ptr<ChannelRuntime> channelRuntime(ObjectId id) const;
  std::shared_ptr<MixerRuntime> mixerRuntime(ObjectId id) const;
  std::shared_ptr<EffectRuntime> effectRuntime(ObjectId track, int slot) const;
  std::shared_ptr<NoteFxRuntime> noteFxRuntime(ObjectId channel, int index) const;
  // Live value (plugin units) of a parameter driven by an internal controller
  // link, as last computed by the audio thread. False when not linked/running.
  bool modulatedValue(ParamId id, double& value) const;
  // K-247: the value the board's LFOs move `id` to (plugin units), as last computed. False when no
  // LFO moves it (or it has not run yet).
  bool lfoValue(ParamId id, double& value) const;
  // K-247: a board LFO's running state (output, phase), nullptr when absent.
  std::shared_ptr<LfoRuntime> lfoRuntime(ObjectId lfo) const;
  // Latest output (0..1) of a controller, for editors and meters. 0 when absent.
  float controllerOutput(ObjectId owner, int slot, int output) const;

  // J-167: project loads prepare the plugins one at a time, between interface frames, in a
  // builder of their own (the playing project keeps this one), then hand them over: the
  // next build() of that song reuses them (same id and type) instead of creating them.
  struct PreloadItem {
    bool effect = false;    // a mixer slot effect, else a channel's instrument
    ObjectId owner = kNoId;  // channel / mixer track
    int slot = -1;           // effect slot (effects only)
    std::string type;        // plugin type
  };
  // Every channel instrument and mixer slot effect of `song`, in build order (K-87: not those a
  // freeze or hibernate leaves unloaded).
  static std::vector<PreloadItem> preloadItems(const Song& song);
  // Creates the runtime of one item and restores its state (prepareHost), as build() would.
  // False when the plugin could not be created (unknown or unavailable type).
  bool preload(const Song& song, const PreloadItem& item);
  // K-471 P7: an effect's first-block warm-up (a built-in type that allocates there), taken out of
  // preload() to run on another thread (the loader's warm threads: runWarmJob). The runtime is not
  // shared with anything yet; it reaches an audio thread only through adoptPreloaded() and a build, which
  // the loader allows only after every job has finished (an acquire of the finished count).
  struct WarmJob {
    std::shared_ptr<EffectRuntime> rt;
    PluginState state;
    ChannelAux aux;
    double sampleRate = 0;
  };
  // On: preload() queues the warm-ups of the listed built-in effects (takeWarmJobs) instead of running them.
  void setDeferPreloadWarmUps(bool on) { deferWarm_ = on; }
  std::vector<WarmJob> takeWarmJobs() {
    std::vector<WarmJob> out;
    out.swap(warmJobs_);
    return out;
  }
  // Takes over the runtimes `from` prepared (replacing ours with the same id); `from` is left empty.
  void adoptPreloaded(ProgramBuilder&& from);

 private:
  // K-247: the LFO links grouped by target and the LFO pass's order (Program::lfoTargets, lfoOps);
  // marks the links that must run after an LFO (ProgLink::late).
  void compileLfoPass(const Song& song, Program& prog, std::map<uint64_t, std::shared_ptr<LinkRuntime>>& linkRts,
                      std::map<std::pair<ObjectId, uint64_t>, std::shared_ptr<LfoLinkRuntime>>& lfoLinkRts);
  std::map<ObjectId, std::shared_ptr<ChannelRuntime>> channels_;
  std::map<ObjectId, std::shared_ptr<MixerRuntime>> mixers_;
  std::map<ObjectId, std::shared_ptr<depth::RoomTap>> roomTaps_;  // the Stage room sends' delay lines
  std::map<ObjectId, std::shared_ptr<depth::RoomEarly>> roomEarly_;
  std::map<ObjectId, std::shared_ptr<SurroundState>> surr_;  // K-480: the tracks' surround state
  std::map<std::pair<ObjectId, int>, std::shared_ptr<EffectRuntime>> effects_;
  std::unordered_map<uint64_t, std::shared_ptr<EffectRuntime>> effectByUid_;  // 0.7.8: the same runtimes by EffectSlot::uid
  std::map<std::pair<ObjectId, int>, std::shared_ptr<NoteFxRuntime>> noteFx_;
  std::map<uint64_t, std::shared_ptr<LinkRuntime>> links_;  // by target ParamId
  std::map<ObjectId, std::shared_ptr<LfoRuntime>> lfos_;    // K-247: by LFO id
  std::map<std::pair<ObjectId, uint64_t>, std::shared_ptr<LfoLinkRuntime>> lfoLinks_;  // K-247: by (LFO, target)
  std::map<ObjectId, SamplePtr> frozenChannels_, frozenMixers_;  // K-87
  void addVideoSound(const Song& song, Program& prog, std::map<ObjectId, std::shared_ptr<ChannelRuntime>>& chans);  // K-94
  std::set<ObjectId> unloadedChannels_, asleepChannels_;          // K-87
  double sampleRate_ = 44100.0;
  uint64_t originEpoch_ = 0;  // grid2-1118 (setOriginEpoch)
  std::vector<uint64_t> trackTrace_;  // K-94: the tracks of the last build (core/TrackOrder.h) and their keys
  std::vector<uint32_t> trackKeys_;
  int trackArrangement_ = 0;
  uint64_t trackEpoch_ = 0;
  void keepTrackKeys(const Song& song);
  bool pdc_ = true;
  bool asyncSamples_ = false;
  bool warmUp_ = true;
  bool videoSound_ = false, videoLive_ = false;                  // K-94
  std::shared_ptr<VideoSoundPlayer> video_;  // kept from build to build while it is the same copy
  bool deferWarm_ = false;  // K-471 P7 (setDeferPreloadWarmUps)
  std::vector<WarmJob> warmJobs_;
  double armedSeconds_ = 0;  // K-123 (0.7.7)
  bool deferRenders_ = false, deferred_ = false, voicesPending_ = false;
  std::weak_ptr<const Program> last_;
  uint64_t builds_ = 0, patches_ = 0, voicesMade_ = 0, voicesReused_ = 0, paramPatches_ = 0, buildFxWarmUps_ = 0, preloadFxWarmUps_ = 0, preloadFxAux_ = 0;
  bool ignorePrevStates_ = false;
  // J-196: the realtime stretch voice of each audio clip (id, live area) and
  // how it plays, kept from build to build (`same`: the same sound; `inPlace`:
  // also at the same place in it, else a new `gen` restarts the stream).
  struct ClipVoiceSlot {
    std::shared_ptr<ClipVoice> voice;
    const Sample* sample = nullptr;
    stretch::Engine engine = stretch::Engine::Stretch;
    bool reverse = false, resampleSync = false;
    Tick start = 0;
    double srcStart = 0, srcEnd = 0, speed = 0, secPerTick = 0;
    uint64_t warpKey = 0;  // K-85
    uint32_t gen = 0;
    bool same(const ClipVoiceSlot& o) const;
    bool inPlace(const ClipVoiceSlot& o) const;
  };
  std::map<std::pair<ObjectId, int>, ClipVoiceSlot> clipVoices_;  // (clip, pass; live clips: -1 - pass)
  // K-64: the render of each playlist clip of the last build. A clip muted since (a solo, its track's
  // mute) keeps its render and voice here, so bringing it back costs nothing: no new voices on the
  // interface thread, and the renders are still there instead of being made again.
  std::unordered_map<ObjectId, stretch::RenderedClipPtr> clipRenders_;
  std::vector<ParamId> macroTargets_;
  ParamId bankTarget_;
  // Plugin delay compensation: computes latencies and fills ProgMixer::inputs
  // and the task graph (ProgramGraph.cpp).
  void compileGraph(Program& prog);
  // Delay lines by edge (destination track, kind, source, index, slot).
  using EdgeKey = std::tuple<ObjectId, int, ObjectId, int, int>;
  struct EdgeLine {
    std::shared_ptr<PdcDelay> line, old;
  };
  std::map<EdgeKey, EdgeLine> lines_;
  std::map<ObjectId, double> taskWeights_;  // K-474 I-5
  bool built_ = false;
  // Hosted plugins whose live latency the last build used.
  struct LiveLatency {
    std::shared_ptr<EffectRuntime> fx;
    std::shared_ptr<ChannelRuntime> gen;
    int value = 0;
  };
  std::vector<LiveLatency> liveLatency_;
};

// Note events of one pattern for one channel (steps + piano roll), in pattern
// ticks, with the channel's time shift, swing mix and echo applied, plus the
// notes of layer channels that trigger this channel.
std::vector<NoteEv> compilePatternChannel(const Song& song, const Pattern& p, ObjectId channel);
// Tests (K-471): how many channel rows this thread compiled (rows with neither steps nor notes are skipped), plus
// its searches for layer channels above a row (none in a song without layers).
uint64_t noteRowsCompiled();
// The same for one channel's own notes only (no layer parents).
std::vector<NoteEv> compileChannelNotes(const Song& song, const Pattern& p, const Channel& c);
// J-138: song swing as a time warp of pattern tick `x` (steps and piano-roll notes alike):
// inside each pair of steps, counted from the bar line, the pair's midpoint moves
// `swing` x half a step later and the pair's ends stay put. Odd steps per bar leave
// the bar's last step straight. swing 0 returns x unchanged.
double swingWarp(double x, double swing, Tick stepTicks, int stepsPerBar);
inline double noteOnTick(const NoteEv& e) { return static_cast<double>(e.on) + e.onFrac; }
inline double noteOffTick(const NoteEv& e) { return static_cast<double>(e.off) + e.offFrac; }

// Data an instrument or effect needs besides its parameters (samples, slices,
// pack data), prepared on the UI thread. Used by the builder and plugin hosts.
void prepareChannelAux(const PluginState& state, ChannelAux& aux);

}  // namespace gl
