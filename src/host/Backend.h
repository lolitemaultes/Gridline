// Gridline — format-neutral interface of one hosted plugin instance.
//
// Every plugin format Gridline hosts (VST3, CLAP, VST2, AU, LV2) and the
// out-of-process sandbox proxy implement Backend; the engine adapters in
// HostedPlugins.cpp (parameters, notes, state, UI pump) only talk to this
// interface.
//
// Threads: description, prepare, state, parameter text, programs, editor and
// idle() on the UI thread; the audio-thread section (input/output buffers,
// addParamChange, addEvent, process) on the audio thread only — it never
// allocates and never locks.
#pragma once
#include <atomic>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "KeyForward.h"

namespace gl::host {

// Parameter flags (format-neutral).
enum ParamFlag : int32_t {
  kParamAutomatable = 1,
  kParamReadOnly = 2,
  kParamHidden = 4,
  kParamBypass = 8,
  kParamModulatable = 16,
  kParamProgramChange = 32,
};

struct ParamInfo {
  uint32_t id = 0;
  std::string title, units;
  int stepCount = 0;  // 0 continuous, 1 toggle, n: n+1 discrete values
  double def = 0;     // normalized default
  int32_t flags = 0;  // ParamFlag
  bool automatable() const { return (flags & kParamAutomatable) != 0; }
  bool exposed() const { return !(flags & (kParamReadOnly | kParamHidden | kParamBypass)); }
};

// Restart requests (HostEvent::Restart flags).
enum RestartFlag : int32_t {
  kRestartReload = 1,       // re-prepare (bus layout / io changed, plugin asked for a restart)
  kRestartLatency = 2,      // latency changed
  kRestartParamValues = 4,  // many parameter values changed (program load…): read them back
  kRestartParamInfo = 8,    // parameter titles / ranges changed
};

// Calls from the plugin (its editor, its controller), queued for the UI thread.
struct HostEvent {
  enum Kind { BeginEdit, PerformEdit, EndEdit, Restart, Dirty } kind = PerformEdit;
  uint32_t id = 0;
  double value = 0;  // PerformEdit: normalized value
  int32_t flags = 0;  // Restart: RestartFlag
};

// Bounded multi-producer / single-consumer queue of host events (plugins may
// report edits from the UI thread, the audio thread or their own threads).
// push never blocks and never allocates; it drops when full.
class HostEventQueue {
 public:
  static constexpr size_t kSize = 2048;  // power of two
  HostEventQueue();
  bool push(const HostEvent& e);
  bool pop(HostEvent& e);  // single consumer (UI thread)

 private:
  struct Cell {
    std::atomic<size_t> seq{0};
    HostEvent ev;
  };
  std::unique_ptr<Cell[]> cells_;
  std::atomic<size_t> head_{0}, tail_{0};
};

// Parameter value the plugin's processor reported (output parameter changes).
struct OutputValue {
  uint32_t id = 0;
  double value = 0;  // normalized
};

// Note / MIDI input event for the next process() call.
struct NoteEvent {
  // K-99: Expression = a held note's pressure or timbre (formats with note expressions: CLAP's
  // note dialect, VST3); `expr` says which, `value` is 0..1 (timbre: 0.5 = centre).
  // GitHub #87: ExprVolume = the note's volume as a gain, 0..4 (1 = as it started; plugins with
  // supportsNoteVolume()).
  // K-567: Choke = every voice of the plugin ends now (formats with a message for it: takesChoke()).
  enum Type : uint8_t { NoteOn, NoteOff, Tuning, Midi, Expression, Choke } type = NoteOn;
  enum Expr : uint8_t { ExprPressure = 0, ExprBrightness = 1, ExprVolume = 2 };
  uint8_t expr = ExprPressure;
  float value = 0;
  int offset = 0;       // sample offset in the block
  int32_t noteId = -1;  // host note id (NoteOn / NoteOff / Tuning)
  int16_t key = 60;     // MIDI key
  int8_t channel = 0;   // MIDI channel 0..15
  float velocity = 0;   // 0..1
  double tuning = 0;    // NoteOn: semitones off `key`; Tuning: semitones off `key` if tuningRelativeToKey(), else off started pitch
  uint8_t midi[3] = {0, 0, 0};  // Midi: status, data1, data2 (CC, pitch bend, pressure…)
  // NoteOn: per-note properties (piano roll) for formats with note
  // expressions: pan -1..1, modX / modY 0..1 (0.5 neutral; X → brightness).
  bool hasProps = false;
  float pan = 0, modX = 0.5f, modY = 0.5f;
};

// Transport for one process() call (plain data: also travels through the
// sandbox's shared memory).
struct Transport {
  double sampleRate = 44100, tempo = 120;
  double projectQn = 0, barQn = 0;  // song position / start of its bar, quarter notes
  int64_t projectSamples = 0;
  int64_t continuousSamples = 0;  // samples processed since the instance started
  int32_t barNumber = 0;          // bar of projectQn, from 0
  int tsNum = 4, tsDen = 4;
  bool playing = false;
  bool recording = false;
  bool looping = false;  // the transport wraps from loopEndQn to loopStartQn
  double loopStartQn = 0, loopEndQn = 0;
  bool changed = false;  // playing / position jumped since the previous block
  bool offline = false;  // rendering faster than real time (export)
  int64_t systemNanos = 0;  // monotonic clock at the block start
  // K-91: the song position in seconds along the song's tempo map (formats with a seconds timeline:
  // CLAP song_pos_seconds). < 0: unknown, derived from projectQn at `tempo` as before. ARA renderers
  // get it exactly, so a plugin that places regions in song seconds stays right under tempo changes.
  double projectSeconds = -1;
  // K-477 H1: the song's chord at the block start (VST3 ProcessContext::chord; core/HarmonySpan.h
  // hostChordOf). chordValid false: the song has no chord there (or not song mode).
  bool chordValid = false;
  uint8_t chordKeyNote = 0, chordRootNote = 0;
  uint16_t chordMask = 0;
};

// MIDI / note output of a plugin (arpeggiators, chord generators, MIDI
// effects), read after process().
struct MidiOut {
  int offset = 0;               // sample offset in the processed block
  uint8_t data[3] = {0, 0, 0};  // status, data1, data2 (note on / off, CC, pitch bend…)
};

// MIDI output of one block (audio thread only: filled during process(),
// read back by popMidiOut right after). Fixed capacity, kept in offset order.
class MidiOutBuffer {
 public:
  static constexpr int kMax = 1024;
  void clear() { count_ = read_ = 0; }
  void push(int offset, uint8_t s, uint8_t a, uint8_t b) {
    if (count_ >= kMax) return;
    int i = count_++;
    while (i > 0 && ev_[i - 1].offset > offset) {
      ev_[i] = ev_[i - 1];
      --i;
    }
    ev_[i].offset = offset < 0 ? 0 : offset;
    ev_[i].data[0] = s;
    ev_[i].data[1] = a;
    ev_[i].data[2] = b;
  }
  bool pop(MidiOut& m) {
    if (read_ >= count_) return false;
    m = ev_[read_++];
    return true;
  }
  int size() const { return count_; }

 private:
  MidiOut ev_[kMax];
  int count_ = 0, read_ = 0;
};

// A preset of the plugin's own library (CLAP preset discovery).
struct PresetRef {
  std::string name, category, creator;
  std::string location;       // file path ("" for presets inside the plugin)
  std::string key;            // load key inside the location (may be empty)
  uint32_t locationKind = 0;  // CLAP location kind (0 file, 1 plugin)
};

// A plugin editor (native view inside a host window).
class Editor {
 public:
  virtual ~Editor() = default;
  // Size the editor wants (logical pixels).
  virtual bool size(int& w, int& h) = 0;
  virtual bool canResize() const { return false; }
  // Adjusts a proposed size to what the editor accepts (resizable editors).
  virtual void constrain(int& w, int& h) { (void)w, (void)h; }
  // Embeds into the native parent (NSView* / X11 window id). False on failure.
  virtual bool attach(void* parent) = 0;
  // The host window changed size.
  virtual void setSize(int w, int h) { (void)w, (void)h; }
  // Called every UI frame while open (editor idle for formats that need it).
  virtual void idle() {}
  // K-546: whether its window can be seen (false: the user minimised it). A format that has a notion of it is told
  // (CLAP: gui show / hide, and the plugin's timers slow while hidden). UI thread.
  virtual void setVisible(bool visible) { (void)visible; }
  // The editor lives in its own top-level window owned by another process
  // (sandbox): the host opens no window and calls attach(nullptr).
  virtual bool external() const { return false; }
  // External editors: false once the user closed the window.
  virtual bool isOpen() const { return true; }
  // Out-of-process editors: still opening (its process has not said yet whether it opened; isOpen is
  // true meanwhile, false if it then refuses).
  virtual bool opening() const { return false; }
  // External editors: top-left based global frame of the editor's own
  // window (the host docks its control bar under it). False when unknown.
  virtual bool windowFrame(int& x, int& y, int& w, int& h) const { (void)x, (void)y, (void)w, (void)h; return false; }
  // 0.7.9 E3: External editors (sandbox): lock-free shared-memory in-use flag so an idle open
  // sandboxed window lets the host rest without adding wake delay when active.
  // Returns: -1 = unknown (treat as always in use), 0 = idle (may rest), 1 = active (focused or pointer over).
  virtual int externalInUse() const { return -1; }
  // External editors: where to open the window (top-left based global
  // position; set by the host before attach). kNoPlace: centred.
  static constexpr int kNoPlace = -1000000;
  int placeX = kNoPlace, placeY = kNoPlace;
  // Content scale the host renders at (X11 / Windows editors that size
  // themselves in physical pixels; macOS editors scale on their own).
  virtual void setContentScale(double scale) { (void)scale; }
  // The editor asks the host for a new window size (set by the host before attach).
  std::function<bool(int w, int h)> requestResize;
  // J-66 keys. External editors: a key the interface did not use, typed in
  // its own window (for Gridline's shortcuts); false when none is waiting.
  virtual bool popKey(KeyEvent& e) { (void)e; return false; }
  // A key typed in the host's window while the interface is shown, offered to
  // the plugin first where the format has a way to (VST3 onKeyDown / VST2
  // effEditKeyDown on X11; macOS interfaces get keys from AppKit directly).
  // True when the plugin used it. `usage`: USB HID usage, `ch`: the character
  // typed (0 for none), `mods`: KeyMods.
  virtual bool hostKey(bool down, int usage, uint32_t ch, uint32_t mods) { (void)down, (void)usage, (void)ch, (void)mods; return false; }
  // K-37: only for a plugin whose Backend::bridged() is true. The one call that takes its interface
  // down in the plugin (VST3 removed, CLAP gui destroy, VST2 editor close), made on a helper thread
  // because it can wait forever inside the bridge (host/EditorClose.h). The destructor then does the rest
  // on the UI thread. Other plugins never get this call: their editor calls stay on the UI thread.
  virtual void detachOffThread() {}
};

// One plugin instance.
class Backend {
 public:
  virtual ~Backend() = default;
  Backend() = default;
  Backend(const Backend&) = delete;
  Backend& operator=(const Backend&) = delete;

  // ---- description ----
  virtual const char* format() const = 0;  // "VST3", "CLAP", "VST2", "AU", "LV2", …
  virtual const std::vector<ParamInfo>& params() const = 0;
  int paramIndex(uint32_t id) const;  // index into params(), -1 when unknown
  virtual bool hasEventInput() const = 0;
  virtual int mainInputChannels() const = 0;
  virtual int mainOutputChannels() const = 0;
  virtual int sidechainChannels() const { return 0; }
  // Extra outputs beyond the main one (multi-output instruments), each up to
  // stereo; their names for routing menus.
  virtual int auxOutputCount() const { return 0; }
  virtual std::string auxOutputName(int k) const { return "Output " + std::to_string(k + 2); }
  // Per-note tuning (glides) is understood.
  virtual bool supportsTuning() const { return false; }
  // Q-13: true when NoteEvent::Tuning replaces the note's tuning relative to its integer `key`
  // (CLAP CLAP_NOTE_EXPRESSION_TUNING, since CLAP_EVENT_NOTE_ON carries no initial tuning), false
  // when it adds on top of the NoteOn's initial tuning (VST3 kTuningTypeID).
  virtual bool tuningRelativeToKey() const { return false; }
  // Q-13: true when MIDI channel pitch bend (0xE0) reaches the plugin. Raw MIDI formats always
  // accept it; VST3 only when the plugin maps kPitchBend via IMidiMapping.
  virtual bool supportsPitchBend() const { return hasEventInput(); }
  // The plugin sends notes / MIDI (a MIDI output; see popMidiOut).
  virtual bool hasEventOutput() const { return false; }
  // The plugin pans notes itself from NoteEvent::pan (note expression).
  virtual bool handlesNotePan() const { return false; }
  // GitHub #87: the plugin takes a held note's volume (NoteEvent::ExprVolume) as a note expression
  // it says it understands (VST3 plugins listing the volume note expression).
  virtual bool supportsNoteVolume() const { return false; }
  // K-567: NoteEvent::Choke reaches the plugin (CLAP plugins that take CLAP notes); the others are told
  // with MIDI's All Notes Off and All Sound Off.
  virtual bool takesChoke() const { return false; }
  // Non-destructive modulation (addParamMod) is understood for parameter `id`.
  virtual bool supportsParamMod(uint32_t id) const { (void)id; return false; }
  // A bypass the plugin implements itself (bypass parameter, VST2 soft
  // bypass, AU bypass property); see setBypass.
  virtual bool hasBypass() const { return false; }

  // ---- UI thread ----
  virtual bool prepare(double sampleRate, int maxBlock) = 0;
  virtual double sampleRate() const = 0;
  virtual int maxBlock() const = 0;
  virtual bool active() const = 0;
  // Re-reads layout / latency / parameter info after the plugin asked for it
  // (RestartFlag). The adapter suspends processing around this call.
  virtual void restart(int32_t flags) { (void)flags; }
  virtual int latency() const = 0;
  // GitHub #92: the latency the plugin reports right now, asked of it (latency() is what it reported
  // when it was last activated, which compensation uses). They differ when its latency changed and
  // the change was not (yet) announced: restart(kRestartLatency) takes it. -1: the format (or the
  // sandbox, which answers from the plugin's process) cannot ask between activations.
  virtual int latencyNow() { return -1; }
  // GitHub #92: the tail the plugin reports right now (a state can change it after activation); the
  // activation's value where the format cannot ask between activations.
  virtual int tailNow() { return tailSamples(); }
  // K-546: the tail the plugin reports in the sense of its format's contract for leaving it out once
  // silence has gone through it (UI thread): samples, or -1 when unknown or infinite (it is then never
  // left out while playing). VST2: 0 = not told, 1 = none; VST3: kInfiniteTail; CLAP: its tail
  // extension, or 0 once it has answered CLAP_PROCESS_SLEEP. Formats without such a contract: -1.
  virtual int restTail() { return -1; }
  virtual int tailSamples() const { return 0; }
  // Plugin state as PluginState::data ("<prefix>:<base64…>"; see each format).
  virtual bool getState(std::string& data) = 0;
  virtual bool setState(const std::string& data) = 0;
  // Parameter value as the plugin (its controller / main thread side) has it.
  virtual double paramNormalized(uint32_t id) const = 0;
  // Tells the controller side about a value the engine sent (VST3 controller,
  // AU listeners); formats with one object ignore it.
  virtual void setParamNormalized(uint32_t id, double value) { (void)id, (void)value; }
  // K-546: the values given to setParamNormalized since the last call go to the plugin now, at the end of a
  // UI frame (an instance in its own process sends them as one message, not one call each). UI thread.
  virtual void flushParamValues() {}
  virtual std::string paramText(uint32_t id, double normalized) const = 0;
  // Pending calls from the plugin and processor-reported parameter values.
  virtual void drainHostEvents(std::vector<HostEvent>& out) = 0;
  virtual bool popOutputValue(OutputValue& v) { (void)v; return false; }
  // Programs / factory presets (unit program list, VST2 programs, AU factory presets).
  virtual int programCount() const { return 0; }
  virtual std::string programName(int index) const { (void)index; return {}; }
  // Selects a program (UI thread; the adapter suspends processing). The
  // parameter values are read back afterwards.
  virtual bool selectProgram(int index) { (void)index; return false; }
  virtual bool hasEditor() const { return false; }
  virtual std::unique_ptr<Editor> createEditor() { return nullptr; }
  // Once per UI frame (main-thread callbacks, editor idle).
  virtual void idle() {}
  // Rendering mode (UI thread; the adapter suspends processing): offline =
  // an export faster than real time. False when the format has no notion of it.
  virtual bool setOffline(bool offline) { (void)offline; return false; }
  // The blocks that follow are rendered offline (audio thread / render worker, every block; no
  // call into the plugin): the sandbox then waits for each block instead of its real-time budget.
  virtual void setRenderingOffline(bool offline) { (void)offline; }
  // The plugin's own bypass (UI thread; takes effect with the next block).
  virtual bool setBypass(bool on) { (void)on; return false; }
  // Presets of the plugin's own library (CLAP preset discovery; slow, UI
  // thread: cache the result) and loading one (the adapter suspends processing).
  virtual std::vector<PresetRef> discoverPresets() { return {}; }
  virtual bool loadPreset(const PresetRef& p) { (void)p; return false; }
  // Out-of-process instances: the plugin process died.
  virtual bool crashed() const { return lost(); }
  // Out-of-process instances: a request is still unanswered (the plugin's process is busy, its
  // interface thread in a long job or a loop of its own). Nothing on the UI thread waits for it: calls
  // made meanwhile wait only briefly, and the UI thread leaves the plugin alone until it answers.
  virtual bool awaitingAnswer() const { return false; }
  // ... and it has been for a while (a second; an interface opening: five): shown as not responding.
  // A plugin that stays so (30 s) counts as crashed (crashReason: it stopped responding).
  virtual bool notResponding() const { return false; }
  // `f` runs (UI thread) once nothing is awaited any more: the plugin answered, was stopped or the
  // instance went. At once elsewhere. For what the plugin's process may still use (the window an
  // interface is embedded in, Linux), so it is not destroyed under it.
  virtual void whenAnswered(std::function<void()> f) { f(); }
  virtual std::string crashReason() const { return lost() ? (lostWhy_ ? lostWhy_ : "the connection to its process was lost") : std::string(); }
  // K-9: a call into the plugin threw (a bridged plugin whose other process is gone: every call
  // does from then on). The instance counts as crashed and nothing calls it again, its destructor
  // included: the backend is left in memory. Safe on the audio thread: no allocation, lock or I/O,
  // and holding on to the exception keeps its release away from that thread.
  void markLost() noexcept {
    bool expected = false;
    if (lost_.compare_exchange_strong(expected, true)) lostError_ = std::current_exception();
  }
  // Ends the plugin (UI thread, the audio thread kept away); only the destructor may follow. It may
  // throw as any call does (a bridge whose other process is gone), which a destructor may not.
  virtual void close() {}
  bool lost() const noexcept { return lost_.load(std::memory_order_acquire); }
  // Why, when it was not a broken connection (a string literal; set before markLost).
  void setLostReason(const char* why) noexcept { lostWhy_ = why; }
  // K-37: the plugin itself runs in another process behind a bridge (yabridge), which makes its calls
  // there on that process's own UI thread: this process's thread does not matter to the plugin.
  virtual bool bridged() const { return false; }
  // K-37: the interface is being taken down on a helper thread. The plugin's UI thread may be stuck, so
  // nothing on Gridline's UI thread calls it meanwhile (HostedPlugins.cpp); the audio thread goes on.
  void setEditorClosing(bool on) noexcept { editorClosing_.store(on, std::memory_order_release); }
  bool editorClosing() const noexcept { return editorClosing_.load(std::memory_order_acquire); }
  // hasEditor() for the UI thread: a CLAP plugin is asked on every frame its panel shows, so this is
  // often the first call to meet a bridged plugin whose other process is gone.
  bool editorAvailable() noexcept {
    if (lost() || editorClosing()) return false;
    try {
      return hasEditor();
    } catch (...) {
      markLost();
      return false;
    }
  }
  // Out-of-process instances: the audio exchange so far, one line for test and log messages
  // (blocks sent / answered, budgets missed, the last wait against its budget). Empty otherwise.
  virtual std::string diagnostics() const { return {}; }
  // K-473 S3: out-of-process instances: the real-time exchange so far, for the plugin report (any thread).
  struct SandboxStats {
    uint32_t blocks = 0;       // blocks sent to the plugin's process
    uint32_t missed = 0;       // blocks that missed their budget: that plugin was silent for them
    uint32_t worstWaitUs = 0;  // the longest real-time wait for a block (µs)
    uint32_t budgetUs = 0;     // the last real-time budget (µs)
    bool realtimeAsked = false;  // its process was asked to run its audio thread with real-time scheduling
    uint32_t calls = 0;      // K-546: calls to its process from the UI thread (requests sent)
    uint32_t idles = 0;      // K-546: of them, idle polls
  };
  // False for instances that run inside Gridline.
  virtual bool sandboxStats(SandboxStats& out) const { (void)out; return false; }
  // K-437: how the instance's process is kept off the internet (sandbox/NetBlock.h NetGuard; 0: it is not).
  virtual int networkGuard() const { return 0; }
  // ---- K-91: ARA 2 (UI thread; host/ara/AraHost.h) ----
  // The plugin's ARA factory (a const ARA::ARAFactory*), nullptr when the plugin has no ARA support.
  virtual const void* araFactory() { return nullptr; }
  // Binds the instance to an ARA document controller (an ARA::ARADocumentControllerRef) with the given
  // ARA::ARAPlugInInstanceRoleFlags, before prepare(), state or editor calls; at most once per instance.
  // Returns the plugin's const ARA::ARAPlugInExtensionInstance*, nullptr when it refused.
  virtual const void* araBind(const void* documentController, uint32_t knownRoles, uint32_t assignedRoles) {
    (void)documentController, (void)knownRoles, (void)assignedRoles;
    return nullptr;
  }
  // Stops processing and deactivates until the next prepare() (an ARA playback renderer changes its
  // regions only while inactive). The caller keeps the audio thread away meanwhile.
  virtual void suspendProcessing() {}
  // Notified (UI thread) when the instance is destroyed while an editor shows it.
  std::function<void()> onGoingAway;

  // ---- audio thread ----
  // Buffers to fill before process() (maxBlock() frames each): main input,
  // sidechain input. nullptr for channels that do not exist.
  virtual float* inputChannel(int ch) = 0;
  virtual float* sidechainChannel(int ch) { (void)ch; return nullptr; }
  // Outputs after process(): bus 0 = main, 1.. = aux outputs.
  virtual const float* outputChannel(int bus, int ch) = 0;
  virtual int outputChannels(int bus) const { return bus == 0 ? mainOutputChannels() : 0; }
  // Queues a parameter change for the next process(); false when full.
  // Changes of one parameter are queued in offset order.
  virtual bool addParamChange(uint32_t id, double normalized, int offset) = 0;
  // Holds a parameter up to `offset` (VST3, whose plugins may ramp from point to point): at the value it has by then, or
  // at `normalized` where that is not known (NaN: not at all).
  virtual bool addParamHold(uint32_t id, double normalized, int offset) { (void)id, (void)normalized, (void)offset; return true; }
  // Queues a modulation amount (normalized; added to the value without
  // changing it) for the next process(). False when unsupported or full.
  virtual bool addParamMod(uint32_t id, double amount, int offset) { (void)id, (void)amount, (void)offset; return false; }
  virtual void addEvent(const NoteEvent& e) = 0;
  // Drops queued parameter changes and events (block skipped).
  virtual void clearInput() = 0;
  // Runs n <= maxBlock() frames with the queued input (cleared afterwards).
  // False when inactive (outputs are then silent).
  virtual bool process(int n, const Transport& t) = 0;
  // K-474 M9 (early dispatch): a plugin in its own process can be handed its block now and answer later,
  // while the calling thread does other work. submit() hands over what process() would (same input,
  // same block); collect() then waits for the answer and returns what process() would have returned.
  // Every submit() is followed by one collect() (on that thread or another, never at the same time)
  // before anything else is queued.
  // Only backends that answer from elsewhere can (the sandbox); the others keep process().
  virtual bool canSubmitEarly() const { return false; }
  // K-474 M9: an engine block of `frames` starts; the calls until the next one are its pieces (a block
  // split at notes). A plugin in its own process gets 0.8 of the whole block for all of them together,
  // not 0.8 of each piece's own length (a 3-frame piece would have 54 us). Others ignore it.
  virtual void engineBlock(int frames) { (void)frames; }
  virtual void submit(int n, const Transport& t) { pendingN_ = n, pendingT_ = t; }
  virtual bool collect() { return process(pendingN_, pendingT_); }
  // MIDI the plugin sent during the last process(), in offset order; false
  // when there is no more.
  virtual bool popMidiOut(MidiOut& m) { (void)m; return false; }

 protected:
  // Call after (re)reading params(): rebuilds the id → index lookup.
  void indexParams();

 private:
  std::vector<std::pair<uint32_t, int>> lookup_;
  int pendingN_ = 0;     // K-474 M9: submit() of a backend that cannot submit early: process() at collect()
  Transport pendingT_{};

 private:
  std::atomic<bool> lost_{false};
  std::atomic<bool> editorClosing_{false};
  const char* lostWhy_ = nullptr;
  std::exception_ptr lostError_;
};

// Shared helpers.
// An object that stays in memory on purpose because its end can't be run (a lost plugin throws from it): the leak check
// of a sanitizer build leaves out this one object and what it holds, so that any other leak still shows.
void keepForever(const void* object);
std::string base64Encode(const std::string& bytes);
bool base64Decode(const std::string& text, std::string& bytes);

}  // namespace gl::host
