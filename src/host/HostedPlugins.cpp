#include "HostedPlugins.h"
#include "../core/ThreadName.h"
#include "CrossFormat.h"
#include "CutGate.h"
#include "../core/Crash.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <exception>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include "../core/Json.h"
#include "../engine/AudioEngine.h"
#include "PluginFolders.h"
#include "PluginPrefs.h"
#include "SafeMode.h"
#include "ScanLog.h"
#include "sandbox/Sandbox.h"
#include "../core/ClampSafe.h"

namespace gl::host {

// ---------------------------------------------------------------- classes

double HostedClass::toNormalized(size_t k, double v) const {
  if (k >= params.size()) return std::clamp(v, 0.0, 1.0);
  if (isChoice(k)) return std::clamp(v / params[k].stepCount, 0.0, 1.0);
  return std::clamp(v, 0.0, 1.0);
}

double HostedClass::fromNormalized(size_t k, double n) const {
  n = std::clamp(n, 0.0, 1.0);
  if (k >= params.size()) return n;
  if (isChoice(k)) return std::round(n * params[k].stepCount);
  if (params[k].stepCount == 1) return n >= 0.5 ? 1.0 : 0.0;
  return n;
}

const char* HostedClass::formatLabel() const {
  const Format* f = findFormat(format);
  return f ? f->label : "Plugin";
}

HostedClass makeHostedClass(const ScannedClass& c, const std::string& bundle, const std::string& format) {
  HostedClass h;
  h.type = format + ":" + c.uid;
  h.format = format;
  h.bundle = bundle;
  h.uid = c.uid;
  h.name = c.name;
  h.vendor = c.vendor;
  h.version = c.version;
  h.subCategories = c.subCategories;
  h.instrument = c.instrument;
  h.sidechain = c.sidechainChannels > 0;
  h.eventInput = c.eventInput;
  h.eventOutput = c.eventOutput;
  h.ara = c.ara;  // K-91
  h.inputChannels = c.inputChannels;
  h.outputChannels = c.outputChannels;
  h.auxOutputs = c.auxOutputs;
  if (h.auxOutputs.size() > static_cast<size_t>(kMaxAuxOutputs)) h.auxOutputs.resize(kMaxAuxOutputs);
  h.programs = c.programs;
  const size_t cap = static_cast<size_t>(c.instrument ? kMaxInstrumentParams : kMaxEffectParams);
  // Plugins that flag automatable parameters get only those (wrappers add
  // thousands of non-automatable MIDI-controller proxies); otherwise every
  // writable, visible parameter.
  const bool anyAutomatable = std::any_of(c.params.begin(), c.params.end(), [](const ScannedParam& p) { return (p.flags & kParamAutomatable) != 0; });
  for (const auto& p : c.params) {
    if (p.flags & (kParamReadOnly | kParamHidden | kParamBypass)) continue;
    if (anyAutomatable && !(p.flags & kParamAutomatable)) continue;
    if (h.params.size() >= cap) break;
    h.params.push_back(p);
  }
  return h;
}

PluginInfo makePluginInfo(const HostedClass& c) {
  PluginInfo info;
  info.type = c.type;
  info.name = c.name;
  info.category = c.vendor.empty() ? std::string(c.formatLabel()) : c.vendor;
  info.kind = c.instrument ? PluginKind::Generator : PluginKind::Effect;
  for (size_t k = 0; k < c.params.size(); ++k) {
    const auto& p = c.params[k];
    ParamDesc d;
    d.name = p.title.empty() ? "Param " + std::to_string(p.id) : p.title;
    d.unit = p.units;
    d.min = 0;
    d.max = 1;
    if (c.isChoice(k)) {
      d.kind = ParamKind::Choice;
      d.choices = p.labels;
      d.max = p.stepCount;
      d.def = std::round(p.def * p.stepCount);
      d.unit.clear();
    } else if (p.stepCount == 1) {
      d.kind = ParamKind::Toggle;
      d.def = p.def >= 0.5 ? 1 : 0;
    } else {
      d.def = p.def;
      if (p.stepCount > 1) d.steps = p.stepCount;  // K-476 M3 (stepped, no value names)
    }
    info.params.push_back(std::move(d));
    info.hostParamIds.push_back(p.id);  // collaborators map parameters by these
  }
  // Programs are the plugin's factory presets (selected through the instance,
  // not by parameter values; see the plugin header in the app).
  for (const auto& name : c.programs) {
    PluginInfo::Preset pr;
    pr.name = name;
    info.presets.push_back(std::move(pr));
  }
  return info;
}

namespace {
// J-103: never destroyed, like the class map and the scan service: plugin threads (scanner,
// sandbox watchers, editors) may still reach them while static destructors run.
std::mutex& gClassLock = *new std::mutex;
std::map<std::string, std::shared_ptr<const HostedClass>>& classMap() {
  static auto* m = new std::map<std::string, std::shared_ptr<const HostedClass>>;
  return *m;
}
std::mutex& gErrLock = *new std::mutex;
std::string& gLastError = *new std::string;
void setError(const std::string& e) {
  std::lock_guard<std::mutex> g(gErrLock);
  gLastError = e;
}
std::atomic<uint64_t> gGeneration{0};
std::atomic<uint64_t> gLatencyTailAsks{0};  // K-546: latencyTailAsks()
// Q-14: lock-free bitmask of plugin formats scanned (or populated from cache / registration) so
// UI rows can distinguish "not scanned yet" from "not installed" without ever blocking on scan locks.
std::atomic<uint32_t> gScannedFormatBits{0};
std::atomic<bool> gCacheScanned{false};
uint32_t formatBit(const std::string& format) {
  if (format == "vst3") return 1u << 0;
  if (format == "clap") return 1u << 1;
  if (format == "vst2") return 1u << 2;
  if (format == "au") return 1u << 3;
  if (format == "lv2") return 1u << 4;
  return 1u << 5;
}
void markFormatScannedAtomic(const std::string& format) {
  gCacheScanned.store(true, std::memory_order_relaxed);
  if (!format.empty()) gScannedFormatBits.fetch_or(formatBit(format), std::memory_order_relaxed);
}
std::mutex& gExeLock = *new std::mutex;
std::string& gChildExe = *new std::string;
}  // namespace

namespace {

thread_local bool tRenderWorker = false;  // inside a UiThreadRenderScope
thread_local bool tOfflineBuild = false;  // GitHub #92: inside an OfflineBuildScope

struct UiTask {
  const std::function<void()>* fn;
  bool done = false;
  std::exception_ptr error;
};
std::mutex& gUiTaskLock = *new std::mutex;
std::condition_variable& gUiTaskDone = *new std::condition_variable;
std::deque<UiTask*>& gUiTasks = *new std::deque<UiTask*>;

// Runs `fn` on the interface thread and waits for it (a render worker, never an audio device's thread).
void callOnUiThread(const std::function<void()>& fn) {
  UiTask t{&fn, false, nullptr};
  std::unique_lock<std::mutex> lk(gUiTaskLock);
  gUiTasks.push_back(&t);
  gUiTaskDone.wait(lk, [&] { return t.done; });
  lk.unlock();
  if (t.error) std::rethrow_exception(t.error);
}

}  // namespace

UiThreadRenderScope::UiThreadRenderScope() { tRenderWorker = true; }
UiThreadRenderScope::~UiThreadRenderScope() { tRenderWorker = false; }
bool inUiThreadRenderScope() { return tRenderWorker; }
bool mayMakeHosted(const Song& song) {
  const auto may = [](const PluginState& p) { return isHostedType(p.type) || p.type == "gl.patcher" || p.type == "gl.patcherfx"; };
  for (const Channel& c : song.channels)
    if (may(c.plugin)) return true;
  for (const MixerTrack& m : song.mixer)
    for (const EffectSlot& s : m.slots)
      if (may(s.plugin)) return true;
  return false;
}

OfflineBuildScope::OfflineBuildScope() : was_(tOfflineBuild) { tOfflineBuild = true; }
OfflineBuildScope::~OfflineBuildScope() { tOfflineBuild = was_; }

void callOnUiThreadForRender(const std::function<void()>& fn) {  // K-91
  if (tRenderWorker)
    callOnUiThread(fn);
  else
    fn();
}

void runUiThreadTasks() {
  for (;;) {
    UiTask* t = nullptr;
    {
      std::lock_guard<std::mutex> lk(gUiTaskLock);
      if (gUiTasks.empty()) return;
      t = gUiTasks.front();
      gUiTasks.pop_front();
    }
    std::exception_ptr error;
    {
      // Loading a big plugin holds this frame up for as long as it takes: long work, not a freeze.
      crash::BusyScope busy("a plugin call of a render", 120);
      try {
        (*t->fn)();
      } catch (...) {
        error = std::current_exception();
      }
    }
    std::lock_guard<std::mutex> lk(gUiTaskLock);
    t->error = error;
    t->done = true;
    gUiTaskDone.notify_all();
  }
}

void serveUiThreadTasksWhile(const std::atomic<bool>& running) {
  while (running.load()) {
    crash::uiHeartbeat();  // no frames while the interface waits here (a cancelled render, leaving the app)
    runUiThreadTasks();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  runUiThreadTasks();
}

std::string lastError() {
  std::lock_guard<std::mutex> g(gErrLock);
  return gLastError;
}

void setChildExecutable(const std::string& exe) {
  std::lock_guard<std::mutex> g(gExeLock);
  gChildExe = exe;
}

std::string childExecutable() {
  std::lock_guard<std::mutex> g(gExeLock);
  return gChildExe.empty() ? selfExecutablePath() : gChildExe;
}

// K-13: an entry left the search folders (folder removed or switched off, plugin deleted): its
// classes leave the list. Projects that use them keep the plugin's state (a placeholder).
// K-71: every entry in one pass over the classes.
static void unregisterEntries(const std::set<std::pair<std::string, std::string>>& entries) {
  if (entries.empty()) return;
  bool any = false;
  {
    std::lock_guard<std::mutex> g(gClassLock);
    for (auto it = classMap().begin(); it != classMap().end();)
      if (entries.count({it->second->format, it->second->bundle})) {
        it = classMap().erase(it);
        any = true;
      } else {
        ++it;
      }
  }
  if (any) ++gGeneration;
}

void registerScanResult(const ScanResult& r) {
  if (!r.format.empty()) markFormatScannedAtomic(r.format);
  if (!r.ok) return;
  for (const auto& c : r.classes) {
    HostedClass hc = makeHostedClass(c, r.bundle, r.format);
    hc.needsBridge32 = r.needsBridge32;
    auto h = std::make_shared<const HostedClass>(std::move(hc));
    registerDynamicPlugin(makePluginInfo(*h));
    std::lock_guard<std::mutex> g(gClassLock);
    classMap()[h->type] = h;
  }
  ++gGeneration;
}

std::shared_ptr<const HostedClass> hostedClass(const std::string& type) {
  std::lock_guard<std::mutex> g(gClassLock);
  auto it = classMap().find(type);
  return it == classMap().end() ? nullptr : it->second;
}

std::vector<std::shared_ptr<const HostedClass>> hostedClasses() {
  std::lock_guard<std::mutex> g(gClassLock);
  std::vector<std::shared_ptr<const HostedClass>> v;
  for (const auto& [k, c] : classMap()) v.push_back(c);
  return v;
}

// ---------------------------------------------------------------- state chunks

std::string encodeState(const std::string& component, const std::string& controller) {
  return "vst3s1:" + base64Encode(component) + ":" + base64Encode(controller);
}

bool decodeState(const std::string& data, std::string& component, std::string& controller) {
  component.clear();
  controller.clear();
  if (data.compare(0, 7, "vst3s1:") != 0) return false;
  size_t colon = data.find(':', 7);
  if (colon == std::string::npos) return false;
  return base64Decode(data.substr(7, colon - 7), component) && base64Decode(data.substr(colon + 1), controller);
}

// ---------------------------------------------------------------- adapter core

namespace {

int64_t monoNanos() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void atomicMax(std::atomic<float>& a, float v) {
  float cur = a.load(std::memory_order_relaxed);
  while (v > cur && !a.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {
  }
}

std::atomic<int> gLiveCores{0};  // K-547 (liveHostedInstances)

// Shared by the instrument and effect adapters: parameter mapping, state
// loading, the audio-side parameter diff, event scheduling, the fixed size
// buffer and the UI pump.
//
// Scheduling: everything the engine sends (notes, MIDI, parameter values,
// modulation) is stamped with an absolute input sample position (inClock_ +
// offset) and handed to the plugin with the block that contains it, at its
// offset inside that block. Without fixed size buffers the plugin blocks
// are the engine's blocks (split at maxBlock); with them the plugin always
// processes exactly fixedSize frames through a FIFO (fixedSize frames of
// added latency, reported for delay compensation).
// K-751: the same bits in both? musl's memcmp goes byte by byte: about 1 us a block for 1,000 parameters. K-831: on
// OpenBSD the block measured as slow as that.
bool sameBits(const float* a, const float* b, size_t n) {
  size_t k = 0;
#if (defined(__linux__) && !defined(__GLIBC__)) || defined(__OpenBSD__)
  for (; k + 64 <= n; k += 64) {
    uint32_t x[64], y[64], d = 0;
    std::memcpy(x, a + k, sizeof x);
    std::memcpy(y, b + k, sizeof y);
    for (int j = 0; j < 64; ++j) d |= x[j] ^ y[j];
    if (d) return false;
  }
#endif
  return k == n || std::memcmp(a + k, b + k, (n - k) * sizeof(float)) == 0;
}

class Core final : public HostedInstance {
 public:
  static constexpr int kMaxPending = 4096;
  static constexpr int kMaxMidiOut = 1024;

  Core(std::shared_ptr<const HostedClass> cls, std::unique_ptr<Backend> b, bool sandboxed, bool netBlocked)
      : cls_(std::move(cls)), b_(std::move(b)), sandboxed_(sandboxed), netBlocked_(netBlocked), opts_(hostOptions(cls_->type)) {
    gLiveCores.fetch_add(1, std::memory_order_relaxed);
    const size_t n = cls_->params.size();
    ids_.resize(n);
    mapped_.resize(n);
    modulated_.resize(n);
    for (size_t k = 0; k < n; ++k) {
      ids_[k] = cls_->params[k].id;
      mapped_[k] = b_->paramIndex(ids_[k]) >= 0;
      modulated_[k] = opts_.modulation && mapped_[k] && b_->supportsParamMod(ids_[k]) && !cls_->isChoice(k) && cls_->params[k].stepCount == 0;
    }
    boardMod_.resize(n);
    for (size_t k = 0; k < n; ++k)
      boardMod_[k] = !modulated_[k] && opts_.boardModulation && mapped_[k] && b_->supportsParamMod(ids_[k]) && !cls_->isChoice(k) &&
                     cls_->params[k].stepCount == 0;
    lfoBase_.assign(n, 0.0f);
    softValue_.assign(n, 0.0f);
    lfoFresh_.assign(n, 0);
    soft_.assign(n, 0);
    sent_.assign(n, std::nanf(""));
    sentMod_.assign(n, 0.0);
    seen_.assign(n, 0.0f);
    ctrlKnown_.assign(n, std::nanf(""));
    ownEdit_.assign(n, std::nanf(""));
    ownEditPump_.assign(n, 0);
    audioVals_.reset(new std::atomic<float>[n == 0 ? 1 : n]);
    base_.reset(new std::atomic<float>[n == 0 ? 1 : n]);
    for (size_t k = 0; k < n; ++k) {
      audioVals_[k].store(std::nanf(""), std::memory_order_relaxed);
      base_[k].store(std::nanf(""), std::memory_order_relaxed);
    }
    pending_.reset(new Pending[kMaxPending]);
    midiOut_.reset(new Generator::MidiOutEvent[kMaxMidiOut]);
    creator_ = std::this_thread::get_id();
    fixedSize_ = opts_.fixedBuffers ? std::clamp(opts_.fixedSize, 32, AudioEngine::kMaxBlock) : 0;
    if (fixedSize_ > 0) {
      const int buses = 1 + std::min(std::max(b_->auxOutputCount(), static_cast<int>(cls_->auxOutputs.size())), kMaxAuxOutputs);
      fifoIn_.assign(static_cast<size_t>(4 * fixedSize_), 0.0f);  // main L/R, sidechain L/R
      fifoOut_.assign(static_cast<size_t>(buses * 2 * fixedSize_), 0.0f);
      fifoBuses_ = buses;
    }
  }
  ~Core() override {
    gLiveCores.fetch_sub(1, std::memory_order_relaxed);
    if (renderWorker_ && std::this_thread::get_id() != creator_) callOnUiThread([this] { goAway(); });
    else goAway();
  }
  void goAway() {
    if (b_->onGoingAway) b_->onGoingAway();
    suspend();
    crash::PluginScope scope(scopeType(), cls_->name.c_str(), crash::PluginCall::Close, cls_->ara);  // K-473
    if (!b_->lost()) {
      try {
        b_->close();
      } catch (...) {
        b_->markLost();
      }
    }
    if (b_->lost()) keepForever(b_.release());  // its destructor would call the plugin, and that throws
    b_.reset();
  }
  // This instance belongs to a render on a worker thread (UiThreadRenderScope).
  void setRenderWorker(bool on) { renderWorker_ = on; }

  Backend* backend() override { return b_.get(); }
  const HostedClass& hostedClass() const override { return *cls_; }
  bool sandboxed() const override { return sandboxed_; }
  // K-473: the type a crash report names while this thread calls the plugin (nothing for one in its own process).
  const char* scopeType() const { return sandboxed_ ? nullptr : cls_->type.c_str(); }
  bool networkBlocked() const override { return netBlocked_; }
  bool crashed() const override { return b_->crashed(); }
  std::string crashReason() const override { return b_->crashReason(); }
  void requestReload() override { reload_.store(true); }
  const HostOptions& options() const override { return opts_; }
  // K-37: nothing on the UI thread calls the plugin: it crashed, or its interface is closing on a
  // helper thread and its own UI thread may be stuck (Backend::editorClosing).
  bool uiBlocked() const { return b_->crashed() || b_->editorClosing(); }
  // K-39: a plugin threw on the UI thread. (The sandbox has its own report: the plugin is shown as crashed.)
  void reportThrow() const {
    if (!sandboxed_) crash::caught("Calling a plugin");
  }
  int totalLatency() const override {
    if (renderWorker_ && std::this_thread::get_id() != creator_) {
      int v = 0;
      const Core* self = this;
      callOnUiThread([&] { v = self->totalLatencyNow(); });
      return v;
    }
    return totalLatencyNow();
  }
  int totalLatencyNow() const {
    try {
      const int own = uiBlocked() ? 0 : b_->latency();
      latencySeen_.store(own, std::memory_order_relaxed);
      return own + fixedSize_;
    } catch (...) {
      b_->markLost();
      return fixedSize_;
    }
  }
  bool stale() const {
    const bool wantSandbox = cls_->needsBridge32 || runsInSandbox(cls_->type);
    return reload_.load() || wantSandbox != sandboxed_ || pluginDisabled(cls_->type) || blocksNetwork(cls_->type) != netBlocked_ ||
           !hostOptions(cls_->type).sameStructure(opts_);
  }
  void takeCpu(float& average, float& peak) override {
    const uint64_t ns = cpuNs_.exchange(0, std::memory_order_relaxed);
    const uint64_t frames = cpuFrames_.exchange(0, std::memory_order_relaxed);
    const double sr = b_->sampleRate() > 0 ? b_->sampleRate() : 48000.0;
    average = frames > 0 ? static_cast<float>(static_cast<double>(ns) / (static_cast<double>(frames) / sr * 1e9)) : 0.0f;
    peak = cpuPeak_.exchange(0, std::memory_order_relaxed);
  }
  uint64_t midiOutCount() const override { return midiOutTotal_.load(std::memory_order_relaxed); }
  uint64_t droppedChanges() const override { return droppedChanges_.load(std::memory_order_relaxed); }
  bool hasMidiOutput() const override { return b_->hasEventOutput(); }

  // ---- UI thread ----
  // K-78: true unless `st` holds a state moved from another format that the plugin did not take: its
  // parameters, read back now, differ from the saved values. The outcome goes to the load report.
  bool movedStateTook(const PluginState& st, bool setStateOk) {
    xformat::LoadNote n;
    if (st.ident.empty() || !xformat::loadNote(st, n) || n.via != "state" || n.to != cls_->type) return true;
    int agree = 0, total = 0;
    fixups_.clear();
    for (int k : n.verify) {
      const size_t i = static_cast<size_t>(k);
      if (k < 0 || i >= ids_.size() || i >= st.params.size() || !mapped_[i]) continue;
      ++total;
      if (std::fabs(cls_->toNormalized(i, st.params[i]) - b_->paramNormalized(ids_[i])) <= 0.01) ++agree;
      else fixups_.push_back(i);
    }
    const bool ok = setStateOk && (total == 0 || agree * 10 >= total * 9);
    const std::string name = cls_->name + " (" + cls_->formatLabel() + ")";
    if (ok)
      xformat::postLoadCheck(name + ": the moved settings loaded; " + std::to_string(agree) + " of " + std::to_string(total) +
                             " parameters read back as saved" + (fixups_.empty() ? std::string() : ", the others were set to their saved values"));
    if (!ok) {
      fixups_.clear();
      xformat::postLoadCheck(name + ": the plugin did not take the moved settings (" + std::to_string(agree) + " of " + std::to_string(total) +
                             " parameters as saved); the saved values were set by name instead");
    }
    return ok;
  }
  void prepareHost(const PluginState& st, double sr) {
    const bool offline = tOfflineBuild;  // (this thread's: the call may go on to the interface thread)
    if (renderWorker_ && std::this_thread::get_id() != creator_) {
      callOnUiThread([&] { prepareHostSafe(st, sr, offline); });
      return;
    }
    prepareHostSafe(st, sr, offline);
  }
  void prepareHostSafe(const PluginState& st, double sr, bool offline) {
    crash::InsideScope inside("a plugin taking its state:", cls_->name);
    crash::PluginScope scope(scopeType(), cls_->name.c_str(), crash::PluginCall::SetState, cls_->ara);  // K-473
    try {
      prepareHostNow(st, sr, offline);
    } catch (...) {
      reportThrow();
      b_->markLost();
    }
  }
  void prepareHostNow(const PluginState& st, double sr, bool offline) {
    // K-546: what was sent (and the song's base values) change here: the next block looks at every parameter
    // (also once this is done, whichever way it returns).
    rescan_.store(true, std::memory_order_release);
    struct Rescan {
      std::atomic<bool>& f;
      ~Rescan() { f.store(true, std::memory_order_release); }
    } rescanAfter{rescan_};
    for (size_t k = 0; k < ids_.size(); ++k) base_[k].store(k < st.params.size() ? st.params[k] : std::nanf(""), std::memory_order_relaxed);
    if (uiBlocked()) return;
    // GitHub #92: an offline render's instance is in its offline mode before it is prepared, so the
    // latency it reports is the one it renders with (its first block would switch it otherwise,
    // after the program was built on its realtime latency).
    if (offline && opts_.notifyRender && offlineApplied_ != 1) {
      suspend();
      b_->setOffline(true);
      offlineApplied_ = 1;
      resume();
    }
    // k078-collabplug: a state still arriving from a collaborator is not loaded; the plugin keeps
    // what it has until the state itself is in the song.
    const bool pending = isPendingPluginData(st.data);
    const bool needLoad = !pending && (!loaded_ || st.data != lastData_);
    const bool needPrepare = !b_->active() || b_->sampleRate() != sr;
    if (!needLoad && !needPrepare) return;
    // K-132: a big plugin can take long to take its state (a replace, a project opening): long
    // work on the interface thread, not a freeze.
    crash::BusyScope busy("a plugin taking its state", 120);
    suspend();
    if (needPrepare) b_->prepare(sr, AudioEngine::kMaxBlock);
    if (needLoad) {
      const bool took = st.data.empty() || b_->setState(st.data);
      if (!st.data.empty()) statesTaken_.fetch_add(1, std::memory_order_relaxed);
      ++textGen_;  // K-546: the plugin's texts may differ now
      lastData_ = st.data;
      loaded_ = true;
      // K-78: a state moved from another format of the plugin: its parameters must read back as saved,
      // else the saved values are set one by one (below, like a state-less load).
      // k078-collabplug: a collaborator's state: the song's values (that state's parameters and the
      // edits made after it) go to the plugin, none are read back from it.
      const bool remote = !st.data.empty() && takeRemotePluginData(st.data);
      const bool keepSong = !st.data.empty() && (!movedStateTook(st, took) || remote);
      if (st.data.empty() || keepSong) {
        // No plugin state yet (new instance, imported values): the song's
        // values are the truth — every one goes to the plugin with the next block.
        songValues_ = st.params;
        for (size_t k = 0; k < sent_.size(); ++k) {
          sent_[k] = std::nanf("");
          sentMod_[k] = 0.0;
          ctrlKnown_[k] = std::nanf("");
          ownEdit_[k] = std::nanf("");
        }
        readbackPending_ = true;  // reports the song's own values (nothing changes)
        readbackFromSong_ = true;
        if (offline) takeRestartsNow();
        syncLatencyNow();
        noteTail();
        resetSchedule();
        resume();
        return;
      }
      // The song's values are what the processor has now (no resend); the
      // controller's values are read back into the song by pumpUi.
      for (size_t k = 0; k < sent_.size(); ++k) {
        sent_[k] = k < st.params.size() ? st.params[k] : std::nanf("");
        sentMod_[k] = 0.0;
        float c = mapped_[k] ? static_cast<float>(cls_->fromNormalized(k, b_->paramNormalized(ids_[k]))) : sent_[k];
        ctrlKnown_[k] = c;
        ownEdit_[k] = std::nanf("");
        audioVals_[k].store(c, std::memory_order_relaxed);
      }
      // K-78: parameters the moved state left elsewhere than saved get their saved values.
      for (size_t k : fixups_) {
        b_->setParamNormalized(ids_[k], cls_->toNormalized(k, st.params[k]));
        sent_[k] = std::nanf("");
        ctrlKnown_[k] = st.params[k];
        audioVals_[k].store(st.params[k], std::memory_order_relaxed);
      }
      fixups_.clear();
      readbackPending_ = true;
      readbackFromSong_ = false;
      if (offline) takeRestartsNow();
      syncLatencyNow();
    }
    noteTail();
    resetSchedule();
    resume();
  }
  // GitHub #92: never left out while silent: Keep processing in silence, or an effect that asks for
  // an infinite tail (VST3 kInfiniteTail: process calls even with silence in; a recorder, an
  // analyser). Instruments keep the GitHub #66 rule (chip emulations report an infinite tail and
  // rest), unless the option is on. Audio thread.
  bool keepsRunning(bool effect) const { return opts_.keepRunning || (effect && infiniteTail_.load(std::memory_order_relaxed)); }
  // K-546: the plugin asked its latency or tail (counted: latencyTailAsks)
  int askLatency() {
    gLatencyTailAsks.fetch_add(1, std::memory_order_relaxed);
    return b_->latencyNow();
  }
  int askTail() {
    gLatencyTailAsks.fetch_add(1, std::memory_order_relaxed);
    return b_->tailNow();
  }
  int askRestTail() {
    gLatencyTailAsks.fetch_add(1, std::memory_order_relaxed);
    return b_->restTail();
  }
  void noteTail() {
    int tail = 0, rest = -1;
    try {
      tail = uiBlocked() || !b_->active() ? 0 : askTail();
      rest = uiBlocked() || !b_->active() ? -1 : askRestTail();  // K-546
    } catch (...) {
      b_->markLost();
    }
    infiniteTail_.store(tail >= (1 << 28), std::memory_order_relaxed);
    restTail_.store(rest, std::memory_order_relaxed);
    restRate_.store(b_->sampleRate(), std::memory_order_relaxed);
  }
  // K-546 (audio thread): frames of exact silence in and out after which leaving this plugin out while
  // playing cannot change its sound: its reported tail and kPlayRestHold more (plugins that report less
  // than they hold, and plugins that make sound from the transport alone: a break in their pattern
  // shorter than the hold is heard through, and the first sound out of silence marks them as such for
  // good, EffectRuntime::selfSound); -1: never (an unknown or infinite tail, Keep processing in silence, it takes
  // events, or it runs in its own process: its tail is not asked there).
  static constexpr double kPlayRestHold = 4.0;  // seconds
  int restFrames() const {
    const int tail = restTail_.load(std::memory_order_relaxed);
    if (tail < 0 || keepsRunning(true) || b_->hasEventInput()) return -1;
    const double sr = restRate_.load(std::memory_order_relaxed);
    return sr > 0 ? tail + static_cast<int>(kPlayRestHold * sr) : -1;
  }
  // K-546 (audio thread): something this plugin must get in the coming block (a parameter value or a
  // modulation amount it has not been sent, an event waiting): it runs, it is not left out.
  bool wantsBlock(const PluginState& st) const {
    if (pendingCount_ > 0) return true;
    const size_t n = std::min(sent_.size(), st.params.size());
    if (sameAsSeen(st, n)) return false;  // K-546: nothing changed since everything was sent
    for (size_t k = 0; k < n; ++k) {
      if (!mapped_[k]) continue;
      const float v = st.params[k];
      if (modulated_[k]) {
        const float base = base_[k].load(std::memory_order_relaxed);
        const float b = std::isnan(base) ? v : base;
        if (b != sent_[k] || std::fabs((cls_->toNormalized(k, v) - cls_->toNormalized(k, b)) - sentMod_[k]) > 1e-9) return true;
        continue;
      }
      if (v != sent_[k]) return true;
    }
    return false;
  }
  // GitHub #92: a latency the plugin reports now and has not announced (yet) is taken at once (the
  // instance is suspended): many plugins tell a change their state brought later, from their own
  // interface thread (which an export's build does not wait for), and some never do.
  void syncLatencyNow() {
    if (!b_->active()) return;
    const int now = askLatency();
    if (now >= 0 && now != b_->latency()) b_->restart(kRestartLatency);
  }
  // Whether a latency restart would change nothing: the plugin reports what it was activated with.
  bool latencyInEffect() {
    const int now = askLatency();
    return now >= 0 && now == b_->latency();
  }
  // GitHub #92: the restarts (latency, reload, parameter list) the plugin asked for while it took its
  // state, made now (the instance is suspended) instead of with the next pumpUi, which an offline
  // render's instances never get: the build reads the latency they bring. The events stay for
  // pumpUi, which reports them as usual without making their restarts again.
  void takeRestartsNow() {
    const size_t from = early_.size();
    b_->drainHostEvents(early_);
    int32_t flags = 0;
    for (size_t k = from; k < early_.size(); ++k)
      if (early_[k].kind == HostEvent::Restart) flags |= early_[k].flags & (kRestartReload | kRestartLatency | kRestartParamInfo);
    if (flags) b_->restart(flags);
    earlyDone_ = early_.size();
  }

  void pumpUi(UiUpdate& u) override {
    crash::InsideScope inside("a plugin's frame (idle, edits, values):", cls_->name);
    crash::PluginScope scope(scopeType(), cls_->name.c_str(), crash::PluginCall::Frame, cls_->ara);  // K-473
    try {
      pumpUiNow(u);
    } catch (...) {
      reportThrow();
      b_->markLost();  // reported with the next call
    }
  }
  void pumpUiNow(UiUpdate& u) {
    if (b_->crashed()) {
      if (!crashReported_) u.crashed = true;
      crashReported_ = true;
      return;
    }
    if (b_->editorClosing()) return;  // picked up again once it has closed
    if (const int off = offlineRequest_.exchange(-1); off >= 0 && off != offlineApplied_) {
      suspend();
      b_->setOffline(off == 1);
      offlineApplied_ = off;
      resume();
    }
    b_->idle();
    if (b_->awaitingAnswer()) return;  // busy (out of process): what it has comes with its answer, a later frame
    events_.clear();
    events_.swap(early_);  // GitHub #92: the events takeRestartsNow took (their restarts made)
    const size_t restarted = std::min(earlyDone_, events_.size());
    earlyDone_ = 0;
    b_->drainHostEvents(events_);
    if (!events_.empty()) ++textGen_;  // K-546: anything the plugin said (a restart, new parameter info, an edit)
    for (size_t ei = 0; ei < events_.size(); ++ei) {
      const HostEvent& e = events_[ei];
      switch (e.kind) {
        case HostEvent::PerformEdit: {
          int k = indexOf(e.id);
          if (k < 0 || !std::isfinite(e.value)) break;  // K-506: an id it never listed, a value that is none (any format, the sandbox too)
          float v = static_cast<float>(cls_->fromNormalized(static_cast<size_t>(k), e.value));
          ctrlKnown_[static_cast<size_t>(k)] = v;
          ownEdit_[static_cast<size_t>(k)] = v;  // the controller has it; the song takes it after this call
          ownEditPump_[static_cast<size_t>(k)] = pumps_;
          u.edits.push_back({k, v});
          break;
        }
        case HostEvent::EndEdit:
          u.gestureEnd = true;
          break;
        case HostEvent::Restart:
          // GitHub #92: a latency change already in effect (taken when the state loaded, by the poll
          // below, or announced again from inside its own activation) needs no second restart: a
          // plugin that announces one every time it is activated would otherwise restart for good.
          if (ei >= restarted && ((e.flags & (kRestartReload | kRestartParamInfo)) || ((e.flags & kRestartLatency) && !latencyInEffect()))) {
            suspend();
            b_->restart(e.flags);
            resetSchedule();
            resume();
          }
          if (e.flags & (kRestartParamValues | kRestartParamInfo)) {
            readbackPending_ = true;
            readbackFromSong_ = false;
            u.captureState = true;
          }
          break;
        case HostEvent::Dirty:
          u.captureState = true;
          break;
        case HostEvent::BeginEdit:
          break;
      }
    }
    // GitHub #92: a latency change the plugin did not announce (or announced while it was being
    // activated) is looked for a few times a second and taken like an announced one, so playback
    // compensates it too. A plugin that reports a new value again after every activation is left
    // as it is (it would restart for good).
    if (++latencyPoll_ >= kLatencyPollEvery) {
      latencyPoll_ = 0;
      noteTail();
      const int now = latencyPollOff_ ? -1 : askLatency();
      if (now >= 0 && now != b_->latency()) {
        suspend();
        b_->restart(kRestartLatency);
        resetSchedule();
        resume();
        const int after = askLatency();
        latencyPollOff_ = after >= 0 && after != b_->latency();
      }
    }
    // Values the processor changed itself go to the controller.
    OutputValue ov{};
    while (b_->popOutputValue(ov)) {
      b_->setParamNormalized(ov.id, ov.value);
      ++textGen_;  // K-546: another parameter's text may depend on it
      int k = indexOf(ov.id);
      if (k >= 0) ctrlKnown_[static_cast<size_t>(k)] = static_cast<float>(cls_->fromNormalized(static_cast<size_t>(k), ov.value));
    }
    // Values the engine sent (automation, links, knob edits) go to the controller.
    // K-168: not the ones that only lag behind an edit made in the plugin's own interface. The
    // song takes such an edit after this call and the engine sends it a block or more later, so
    // until then the engine still holds the value from before the edit (or an earlier step of the
    // same drag). Handing that back reset the plugin's knob, menu or switch to where it was the
    // moment it was changed (VST3: the controller takes the value; an AU only rereads its own).
    // The controller is the truth for that parameter until the engine sends the edit itself, or
    // for kOwnEditHold pumps when it never does (the song rounded or refused it).
    ++pumps_;
    for (size_t k = 0; k < ids_.size(); ++k) {
      float a = audioVals_[k].load(std::memory_order_relaxed);
      if (!std::isnan(ownEdit_[k])) {
        if (a == ownEdit_[k] || pumps_ - ownEditPump_[k] > kOwnEditHold) ownEdit_[k] = std::nanf("");
        if (a == ctrlKnown_[k] || !std::isnan(ownEdit_[k])) continue;
      }
      if (std::isnan(a) || a == ctrlKnown_[k] || !mapped_[k]) continue;
      b_->setParamNormalized(ids_[k], cls_->toNormalized(k, a));
      ctrlKnown_[k] = a;
      ++textGen_;  // K-546: a value moved from Gridline's side (automation, a link, a knob, the list): every text may differ
    }
    b_->flushParamValues();  // K-546: this frame's values in one go (an instance in its own process)
    if (programCapture_) {
      programCapture_ = false;
      u.captureState = true;
    }
    if (readbackPending_) {
      readbackPending_ = false;
      u.readback = true;
      u.values.resize(ids_.size());
      for (size_t k = 0; k < ids_.size(); ++k) {
        float c = readbackFromSong_ ? (k < songValues_.size() ? songValues_[k] : std::nanf(""))
                  : mapped_[k]      ? static_cast<float>(cls_->fromNormalized(k, b_->paramNormalized(ids_[k])))
                                    : sent_[k];
        u.values[k] = std::isnan(c) ? static_cast<float>(cls_->fromNormalized(k, cls_->params[k].def)) : c;
        if (!readbackFromSong_) ctrlKnown_[k] = u.values[k];
      }
      readbackFromSong_ = false;
    }
  }

  bool captureState(std::string& data) override {
    crash::InsideScope inside("a plugin giving its state:", cls_->name);
    crash::PluginScope scope(scopeType(), cls_->name.c_str(), crash::PluginCall::GetState, cls_->ara);  // K-473
    try {
      if (uiBlocked() || b_->notResponding() || !b_->getState(data)) return false;  // (not responding: the project keeps what it has)
    } catch (...) {
      reportThrow();
      b_->markLost();
      return false;  // the project keeps the state it has
    }
    lastData_ = data;
    return true;
  }

  std::string paramText(int index, float value) override {
    if (uiBlocked() || b_->notResponding() || index < 0 || static_cast<size_t>(index) >= ids_.size() || !mapped_[static_cast<size_t>(index)]) return {};
    // K-546: a list of parameters asked every row's text every frame (26 rows at 15 frames: about 400 calls a second,
    // each an RPC for a plugin in its own process). The same value's text is kept until the plugin says anything
    // (textGen_) or for kTextKeepSeconds, whichever comes first.
    const size_t ix = static_cast<size_t>(index);
    if (textMemo_.size() != ids_.size()) textMemo_.assign(ids_.size(), TextMemo{});
    TextMemo& m = textMemo_[ix];
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (m.gen == textGen_ && m.value == value && now - m.at < kTextKeepSeconds) return m.text;
    crash::InsideScope inside("a plugin's parameter text:", cls_->name);
    crash::PluginScope scope(scopeType(), cls_->name.c_str(), crash::PluginCall::Param, cls_->ara);  // K-473
    try {
      m.text = b_->paramText(ids_[ix], cls_->toNormalized(ix, value));
      m.value = value, m.at = now, m.gen = textGen_;
      return m.text;
    } catch (...) {
      reportThrow();
      b_->markLost();
      return {};
    }
  }

  int programCount() const override {
    try {
      return uiBlocked() ? 0 : b_->programCount();
    } catch (...) {
      reportThrow();
      b_->markLost();
      return 0;
    }
  }
  std::string programName(int i) const override {
    try {
      return uiBlocked() ? std::string() : b_->programName(i);
    } catch (...) {
      reportThrow();
      b_->markLost();
      return {};
    }
  }
  bool selectProgram(int i) override {
    if (uiBlocked()) return false;
    crash::InsideScope inside("a plugin selecting a program:", cls_->name);
    crash::PluginScope scope(scopeType(), cls_->name.c_str(), crash::PluginCall::Program, cls_->ara);  // K-473
    suspend();
    bool ok = false;
    try {
      ok = b_->selectProgram(i);
      ++textGen_;  // K-546
    } catch (...) {
      reportThrow();
      b_->markLost();
    }
    resume();
    if (ok) {
      readbackPending_ = true;
      readbackFromSong_ = false;
      programCapture_ = true;
    }
    return ok;
  }
  const std::vector<PresetRef>& libraryPresets() override {
    if (!presetsScanned_ && !uiBlocked()) {
      try {
        presets_ = b_->discoverPresets();
      } catch (...) {
        b_->markLost();
      }
      presetsScanned_ = true;
    }
    return presets_;
  }
  bool loadLibraryPreset(size_t i) override {
    if (uiBlocked() || i >= libraryPresets().size()) return false;
    crash::InsideScope inside("a plugin loading a preset:", cls_->name);
    crash::PluginScope scope(scopeType(), cls_->name.c_str(), crash::PluginCall::Preset, cls_->ara);  // K-473
    suspend();
    bool ok = false;
    try {
      ok = b_->loadPreset(presets_[i]);
      ++textGen_;  // K-546
    } catch (...) {
      reportThrow();
      b_->markLost();
    }
    resetSchedule();
    resume();
    if (ok) {
      readbackPending_ = true;
      readbackFromSong_ = false;
      programCapture_ = true;
    }
    return ok;
  }

  // ---- audio thread ----
  // Enter/leave the audio-side section; false while the UI reconfigures.
  bool enter() {
    busy_.store(true);
    if (suspended_.load()) {
      busy_.store(false);
      return false;
    }
    return true;
  }
  void leave() { busy_.store(false); }

  // Start of an engine block: its context and where it starts on the input clock.
  void beginBlock(const ProcessContext& ctx) {
    ctx_ = ctx;
    ctx_.steps = nullptr, ctx_.stepCount = 0;  // the caller's array: gone after this block
    ctxClock_ = inClock_;
    b_->setRenderingOffline(ctx.offline);
    const int want = ctx.offline && opts_.notifyRender ? 1 : 0;
    if (want != offlineApplied_) {
      // Offline exports run on the thread that created the instance: switch
      // right here, between two process calls; otherwise ask the UI thread.
      if (std::this_thread::get_id() == creator_) {
        b_->setOffline(want == 1);
        offlineApplied_ = want;
      } else if (renderWorker_) {  // the interface thread makes the call; this render waits for it
        callOnUiThread([&] { b_->setOffline(want == 1); });
        offlineApplied_ = want;
      } else {
        offlineRequest_.store(want);
      }
    }
  }

  // K-546 (audio thread): the song's values are those of the last pass that sent everything, and nothing
  // else changed what was sent since (prepareHostNow sets rescan_): there is nothing to send. One comparison
  // instead of a walk over every parameter each block (2048 parameters: about 2.5 us a block).
  bool sameAsSeen(const PluginState& st, size_t n) const {
    return seenN_ == n && !rescan_.load(std::memory_order_acquire) && sameBits(st.params.data(), seen_.data(), n);
  }
  // K-476 M3: a board source moved parameter k around `base` in this control pass (audio thread).
  void linkBase(int k, float base) {
    if (k < 0 || static_cast<size_t>(k) >= mapped_.size() || !mapped_[static_cast<size_t>(k)]) return;
    lfoBase_[static_cast<size_t>(k)] = base;
    lfoFresh_[static_cast<size_t>(k)] = 1;
    rescan_.store(true, std::memory_order_relaxed);  // K-546 x K-476: this pass is walked (sameAsSeen cannot skip it)
  }
  // K-476 M3: where a value a board source set lands in the block: at the control block's last frame
  // (the handover clamps it into a shorter block), so a plugin that reads its parameter queue sample
  // by sample ramps from the last block's value to this one (a two-point ramp) instead of stepping.
  static constexpr int kRampAt = kControlBlock - 1;

  // Changed parameter values (and modulation amounts) at the current input position, then the block's steps.
  void sendParams(const PluginState& st, const ProcessContext& ctx) {
    const size_t n = std::min(sent_.size(), st.params.size());
    if (!sameAsSeen(st, n)) {
      rescan_.store(false, std::memory_order_relaxed);
      bool complete = true;  // every value sent (none left for the next block, none sent again each block)
      for (size_t k = 0; k < n; ++k) {
        if (!mapped_[k]) continue;
        if (std::isnan(st.params[k])) complete = false;  // (sent again every block, as before)
        const bool board = lfoFresh_[k] != 0;  // a board source moved it in this control pass
        lfoFresh_[k] = 0;
        if (!sendParam(k, st.params[k], 0, board)) {  // full: the rest go next block
          seenN_ = SIZE_MAX;
          return;
        }
      }
      if (complete) {
        if (n) std::memcpy(seen_.data(), st.params.data(), n * sizeof(float));
        seenN_ = n;
      } else {
        seenN_ = SIZE_MAX;
      }
    }
    if (ctx.stepCount > 0) seenN_ = SIZE_MAX;  // the plugin ends the block on other values than st's: the next pass is walked
    for (int i = 0; i < ctx.stepCount; ++i) {
      const ParamStep& s = ctx.steps[i];
      const auto k = static_cast<size_t>(s.param);
      if (k >= n) continue;
      // A VST3 plugin may ramp from the point before: what it has by then holds up to the step.
      if (holdsToStep_ && mapped_[k] && sent_[k] != s.value && !queueParam(ids_[k], std::isnan(sent_[k]) ? std::nan("") : cls_->toNormalized(k, sent_[k]), s.offset - 1, false, true)) return;
      if (!sendParam(k, s.value, s.offset, false)) return;
    }
  }
  uint64_t statesTaken() const { return statesTaken_.load(std::memory_order_relaxed); }
  // (a VST2 parameter is set for the whole block, and so is an Audio Unit's where it refuses a scheduled one)
  bool takesSteps() const { return cls_->format != "vst2" && cls_->format != "au"; }

  // A note / MIDI event `offset` samples after the current input position.
  void queueEvent(const NoteEvent& e, int offset) {
    if (pendingCount_ >= kMaxPending) return;
    Pending p;
    p.at = inClock_ + std::max(0, offset);
    p.kind = Pending::Event;
    p.ev = e;
    insert(p);
  }
  // K-567 (a cut group): `later`: one of the messages that end the plugin's sound, sent once its output
  // has faded; endingFirst() brings those forward. !later: ahead of what is already due on that sample
  // (`nth`: how many went there this way before it).
  void queueEnding(const NoteEvent& e, int offset, bool later, int nth) {
    if (pendingCount_ >= kMaxPending) return;
    Pending p;
    p.at = inClock_ + std::max(0, offset);
    p.kind = Pending::Event;
    p.ending = later;
    p.ev = e;
    if (later) {
      insert(p);
      ++endings_;
      return;
    }
    int i = 0;
    while (i < pendingCount_ && pending_[i].at < p.at) ++i;
    i = std::min(i + nth, pendingCount_);
    for (int k = pendingCount_++; k > i; --k) pending_[k] = pending_[k - 1];
    pending_[i] = p;
  }
  // The endings still to come are due at `offset`, ahead of what is queued there next (a note, a message).
  void endingFirst(int offset) {
    if (endings_ <= 0) return;
    const int64_t at = inClock_ + std::max(0, offset);
    for (int i = 0; i < pendingCount_; ++i) {
      if (!pending_[i].ending || pending_[i].at <= at) continue;
      Pending p = pending_[i];
      for (int k = i + 1; k < pendingCount_; ++k) pending_[k - 1] = pending_[k];
      --pendingCount_;
      p.at = at;
      insert(p);
    }
  }
  // Its latency as last asked for on the UI thread (every compensation asks), its fixed block size included.
  int knownLatency() const { return std::max(0, latencySeen_.load(std::memory_order_relaxed)) + fixedSize_; }
  // K-474 M9: a block handed over early and not collected yet is answered (and dropped) first, so the
  // plugin's process and Gridline stay on the same block.
  void settleSubmitted() {
    if (submittedN_ <= 0) return;
    submittedN_ = 0;
    (void)b_->collect();
    MidiOut m;
    while (b_->popMidiOut(m)) {
    }
  }
  void dropInput() {
    settleSubmitted();
    pendingCount_ = endings_ = 0;
    b_->clearInput();
  }

  // Runs n engine frames. in: effect input (nullptr = silence); sc: sidechain;
  // out: overwritten (effects) or added to (instruments); aux: extra outputs
  // [k][L, R][kMaxBlock] written at auxPos.
  void run(int n, const float* inL, const float* inR, const float* scL, const float* scR, float* outL, float* outR, bool add, float* aux,
           int auxCount, int auxPos) {
    Backend* p = b_.get();
    if (submittedN_ <= 0) p->engineBlock(n);  // K-474 M9: the pieces below share this block's budget
    if (submittedN_ > 0) {  // K-474 M9: handed over early (submitRun): its answer is this block
      const int len = submittedN_;
      submittedN_ = 0;
      const int64_t t0 = monoNanos();
      bool ok = false;
      {
        crash::PluginScope scope(scopeType(), cls_->name.c_str(), crash::PluginCall::Process, cls_->ara);  // K-473
        ok = p->collect();
      }
      ok = finishBlock(inClock_, len, ok, submitNs_ + (monoNanos() - t0), submittedTr_.sampleRate);
      for (int bus = 0; bus <= auxCount; ++bus) {
        float* dl = bus == 0 ? outL : aux + static_cast<size_t>(bus - 1) * 2 * AudioEngine::kMaxBlock + auxPos;
        float* dr = bus == 0 ? outR : dl + AudioEngine::kMaxBlock;
        emit(ok, bus, 0, std::min(len, n), dl, dr, bus == 0 && add);
      }
      inClock_ += n;
      return;
    }
    if (fixedSize_ <= 0) {
      const int maxb = std::max(1, p->maxBlock());
      for (int done = 0; done < n;) {
        int len = std::min(n - done, maxb);
        if (cuts_)
          for (int q = 0; q < pendingCount_; ++q) {
            const int64_t at = pending_[q].at - (inClock_ + done);
            if (cutAt(pending_[q]) && at > 0) {
              len = static_cast<int>(std::min<int64_t>(len, at));
              break;
            }
          }
        feed(inL ? inL + done : nullptr, inR ? inR + done : nullptr, scL ? scL + done : nullptr, scR ? scR + done : nullptr, len);
        const bool ok = processBlock(inClock_ + done, len);
        for (int bus = 0; bus <= auxCount; ++bus) {
          float* dl = bus == 0 ? outL + done : aux + static_cast<size_t>(bus - 1) * 2 * AudioEngine::kMaxBlock + auxPos + done;
          float* dr = bus == 0 ? outR + done : dl + AudioEngine::kMaxBlock;
          emit(ok, bus, 0, len, dl, dr, bus == 0 && add);
        }
        done += len;
      }
    } else {
      const int N = fixedSize_;
      for (int i = 0; i < n;) {
        const int take = std::min(n - i, N - fill_);
        float* fin = fifoIn_.data();
        for (int k = 0; k < take; ++k) {
          fin[fill_ + k] = inL ? inL[i + k] : 0.0f;
          fin[N + fill_ + k] = inR ? inR[i + k] : 0.0f;
          fin[2 * N + fill_ + k] = scL ? scL[i + k] : 0.0f;
          fin[3 * N + fill_ + k] = scR ? scR[i + k] : 0.0f;
        }
        for (int bus = 0; bus <= auxCount && bus < fifoBuses_; ++bus) {
          const float* sl = fifoOut_.data() + static_cast<size_t>(bus * 2 * N + fill_);
          const float* sr = sl + N;
          float* dl = bus == 0 ? outL + i : aux + static_cast<size_t>(bus - 1) * 2 * AudioEngine::kMaxBlock + auxPos + i;
          float* dr = bus == 0 ? outR + i : dl + AudioEngine::kMaxBlock;
          for (int k = 0; k < take; ++k) {
            if (bus == 0 && add) {
              dl[k] += sl[k];
              dr[k] += sr[k];
            } else {
              dl[k] = sl[k];
              dr[k] = sr[k];
            }
          }
        }
        fill_ += take;
        i += take;
        if (fill_ == N) {
          fill_ = 0;
          feed(fin, fin + N, fin + 2 * N, fin + 3 * N, N);
          const bool ok = processBlock(inClock_ + i - N, N);
          for (int bus = 0; bus < fifoBuses_; ++bus) {
            float* dl = fifoOut_.data() + static_cast<size_t>(bus * 2 * N);
            emit(ok, bus, 0, N, dl, dl + N, false);
          }
        }
      }
    }
    inClock_ += n;
  }

  // MIDI the plugin sent since the engine last asked (see Generator::takeMidiOut).
  int takeMidiOut(Generator::MidiOutEvent* out, int max) {
    const int n = std::min(max, midiOutCount_);
    for (int i = 0; i < n; ++i) out[i] = midiOut_[i];
    midiOutCount_ = 0;
    return n;
  }

 private:
  struct Pending {
    enum Kind : uint8_t { Event, Param, Mod, Hold } kind = Event;
    bool ending = false;  // K-567 (queueEnding)
    bool ramp = false;    // a board source's value: a ramp's end (kRampAt)
    int64_t at = 0;  // absolute input sample
    NoteEvent ev;
    uint32_t id = 0;
    double value = 0;
    bool changes() const {  // a value: a parameter's or a MIDI controller's, where the plugin's block is cut
      return kind == Event ? ev.type == NoteEvent::Midi && (ev.midi[0] & 0xF0) == 0xB0 : kind != Hold && !ramp;
    }
  };

  // One parameter's value from frame `offset` on; `board`: a board source moved it in this control pass.
  // False when the queue is full.
  bool sendParam(size_t k, float v, int offset, bool board) {
    if (!mapped_[k]) return true;
    const int at = board ? kRampAt : offset;
    if (boardMod_[k]) {
      // K-476 M3: under a board source the plugin keeps the base and gets the rest as modulation.
      // A pass with no board source on it and a new value (switched off, unlinked, the base moved
      // by hand) ends that: the modulation goes back to 0 and the value is sent as it is.
      if (board) {
        soft_[k] = 1;
        softValue_[k] = v;
        return sendModulated(k, v, lfoBase_[k], at, true);
      }
      if (soft_[k]) {
        if (v == softValue_[k]) return true;  // (a pass that ran no board source: nothing moved)
        soft_[k] = 0;
      }
      if (sentMod_[k] != 0.0) {
        if (!queueParam(ids_[k], 0.0, offset, true)) return false;
        sentMod_[k] = 0.0;
      }
    }
    if (modulated_[k]) {
      // The plugin keeps the song's value; the difference is modulation.
      const float base = base_[k].load(std::memory_order_relaxed);
      return sendModulated(k, v, std::isnan(base) ? v : base, offset, false);
    }
    if (v == sent_[k]) return true;
    if (!queueParam(ids_[k], cls_->toNormalized(k, v), at, false, false, board)) return false;
    sent_[k] = v;
    audioVals_[k].store(v, std::memory_order_relaxed);
    return true;
  }
  bool sendModulated(size_t k, float v, float base, int at, bool board) {
    if (base != sent_[k]) {
      if (!queueParam(ids_[k], cls_->toNormalized(k, base), at, false, false, board)) return false;
      sent_[k] = base;
      audioVals_[k].store(base, std::memory_order_relaxed);
    }
    const double mod = cls_->toNormalized(k, v) - cls_->toNormalized(k, base);
    if (std::fabs(mod - sentMod_[k]) > 1e-9) {
      if (!queueParam(ids_[k], mod, at, true, false, board)) return false;
      sentMod_[k] = mod;
    }
    return true;
  }
  bool queueParam(uint32_t id, double v, int offset, bool mod, bool hold = false, bool ramp = false) {
    if (pendingCount_ >= kMaxPending) return false;
    Pending p;
    p.at = inClock_ + std::max(0, offset);
    p.kind = hold ? Pending::Hold : mod ? Pending::Mod : Pending::Param;
    p.ramp = ramp;
    p.id = id;
    p.value = v;
    insert(p);
    return true;
  }
  void insert(const Pending& p) {  // stable by position
    int i = pendingCount_++;
    while (i > 0 && pending_[i - 1].at > p.at) {
      pending_[i] = pending_[i - 1];
      --i;
    }
    pending_[i] = p;
  }
  void resetSchedule() {
    settleSubmitted();
    pendingCount_ = endings_ = 0;
    fill_ = 0;
    std::fill(fifoIn_.begin(), fifoIn_.end(), 0.0f);
    std::fill(fifoOut_.begin(), fifoOut_.end(), 0.0f);
    midiOutCount_ = 0;
  }

  // Plugin input buffers for the next block.
  void feed(const float* inL, const float* inR, const float* scL, const float* scR, int len) {
    Backend* p = b_.get();
    const int inCh = p->mainInputChannels();
    for (int c = 0; c < inCh; ++c) {
      float* d = p->inputChannel(c);
      if (!d) continue;
      const float* s = c == 0 ? inL : c == 1 ? inR : nullptr;
      if (inCh == 1 && inL && inR)
        for (int i = 0; i < len; ++i) d[i] = 0.5f * (inL[i] + inR[i]);
      else if (s)
        std::memcpy(d, s, sizeof(float) * static_cast<size_t>(len));
      else
        std::memset(d, 0, sizeof(float) * static_cast<size_t>(len));
    }
    const int scCh = p->sidechainChannels();
    for (int c = 0; c < scCh; ++c) {
      float* d = p->sidechainChannel(c);
      if (!d) continue;
      const float* s = c == 0 ? scL : c == 1 ? scR : nullptr;
      if (scCh == 1 && scL && scR)
        for (int i = 0; i < len; ++i) d[i] = 0.5f * (scL[i] + scR[i]);
      else if (s)
        std::memcpy(d, s, sizeof(float) * static_cast<size_t>(len));
      else
        std::memset(d, 0, sizeof(float) * static_cast<size_t>(len));
    }
  }

  // Hands the plugin what is due in [start, start + len) (events, parameter changes) and fills its
  // transport for that block.
  void handOver(int64_t start, int len, Transport& tr) {
    Backend* p = b_.get();
    int used = 0;
    for (; used < pendingCount_ && pending_[used].at < start + len; ++used) {
      Pending& q = pending_[used];
      const int off = static_cast<int>(gl::clampSafe<int64_t>(q.at - start, 0, len - 1));
      if (q.kind == Pending::Event) {
        if (q.ending) --endings_;
        NoteEvent e = q.ev;
        e.offset = off;
        p->addEvent(e);
      } else {
        const bool took = q.kind == Pending::Param  ? p->addParamChange(q.id, q.value, off)
                          : q.kind == Pending::Hold ? p->addParamHold(q.id, q.value, off)
                                                    : p->addParamMod(q.id, q.value, off);
        // K-546 fix 7: the plugin's list for this block is full: this change and everything after it go with
        // the next block, in their order (they used to be dropped while counted as sent). One the plugin
        // takes in no block at all (refused as the block's first) is dropped, so the queue always moves.
        if (!took) {
          if (used > 0) break;
          droppedChanges_.fetch_add(1, std::memory_order_relaxed);  // (counted: the plugin report shows it)
        }
      }
    }
    if (used > 0) {
      std::memmove(static_cast<void*>(pending_.get()), pending_.get() + used, sizeof(Pending) * static_cast<size_t>(pendingCount_ - used));
      pendingCount_ -= used;
    }
    context(start - ctxClock_, tr);
    tr.systemNanos = monoNanos();
  }
  // After the plugin's answer: its time (dt, ns of this thread), its MIDI out; the clock moves on.
  bool finishBlock(int64_t start, int len, bool ok, int64_t dt, double sampleRate) {
    Backend* p = b_.get();
    cpuNs_.fetch_add(static_cast<uint64_t>(std::max<int64_t>(0, dt)), std::memory_order_relaxed);
    cpuFrames_.fetch_add(static_cast<uint64_t>(len), std::memory_order_relaxed);
    const double sr = sampleRate > 0 ? sampleRate : 48000.0;
    atomicMax(cpuPeak_, static_cast<float>(static_cast<double>(dt) / (len / sr * 1e9)));
    MidiOut m;
    while (p->popMidiOut(m)) {
      midiOutTotal_.fetch_add(1, std::memory_order_relaxed);
      if (midiOutCount_ >= kMaxMidiOut) continue;
      const int64_t rel = start - ctxClock_ + m.offset;
      midiOut_[midiOutCount_++] = {static_cast<int>(std::clamp<int64_t>(rel, 0, AudioEngine::kMaxBlock - 1)), m.data[0], m.data[1], m.data[2]};
    }
    clock_ += len;
    return ok;
  }
  // Hands the plugin what is due in [start, start + len) and processes len frames.
  bool processBlock(int64_t start, int len) {
    Backend* p = b_.get();
    Transport tr;
    handOver(start, len, tr);
    const int64_t t0 = tr.systemNanos;
    bool ok = false;
    {
      crash::PluginScope scope(scopeType(), cls_->name.c_str(), crash::PluginCall::Process, cls_->ara);  // K-473
      ok = p->process(len, tr);
    }
    return finishBlock(start, len, ok, monoNanos() - t0, tr.sampleRate);
  }

 public:
  // K-474 M9 (early dispatch): whether the next run(n) is one call into the plugin that can be handed over
  // now and answered later: a backend that answers from elsewhere (the sandbox), no fixed block size, n
  // within its largest block and no note to split the block at (the same test run() makes).
  bool canSubmitRun(int n) const {
    const Backend* p = b_.get();
    if (submittedN_ > 0 || fixedSize_ > 0 || !p->canSubmitEarly() || n <= 0 || n > std::max(1, p->maxBlock())) return false;
    if (cuts_)
      for (int q = 0; q < pendingCount_; ++q) {
        const int64_t at = pending_[q].at - inClock_;
        if (cutAt(pending_[q]) && at > 0 && at < n) return false;
      }
    return true;
  }
  // ... hands it over: run(n) for the same n then only collects the answer (an instrument: no input).
  void submitRun(int n) {
    Backend* p = b_.get();
    p->engineBlock(n);
    feed(nullptr, nullptr, nullptr, nullptr, n);
    handOver(inClock_, n, submittedTr_);
    {
      crash::PluginScope scope(scopeType(), cls_->name.c_str(), crash::PluginCall::Process, cls_->ara);  // K-473
      p->submit(n, submittedTr_);
    }
    submittedN_ = n;
    submitNs_ = monoNanos() - submittedTr_.systemNanos;
  }

 private:

  // Copies (or adds) output bus `bus` of the last block to dl/dr.
  void emit(bool ok, int bus, int from, int len, float* dl, float* dr, bool add) {
    Backend* p = b_.get();
    const int ch = ok ? p->outputChannels(bus) : 0;
    if (ch <= 0) {
      if (!add) {
        std::memset(dl, 0, sizeof(float) * static_cast<size_t>(len));
        std::memset(dr, 0, sizeof(float) * static_cast<size_t>(len));
      }
      return;
    }
    const float* a = p->outputChannel(bus, 0);
    const float* c = ch > 1 ? p->outputChannel(bus, 1) : a;
    if (!a || !c) return;
    a += from;
    c += from;
    if (add) {
      for (int i = 0; i < len; ++i) {
        dl[i] += a[i];
        dr[i] += c[i];
      }
    } else {
      std::memcpy(dl, a, sizeof(float) * static_cast<size_t>(len));
      std::memcpy(dr, c, sizeof(float) * static_cast<size_t>(len));
    }
  }

  // Transport for a plugin block starting `offset` samples after the engine block's start.
  void context(int64_t offset, Transport& out) const {
    const ProcessContext& ctx = ctx_;
    out = Transport{};
    const double sr = ctx.sampleRate > 0 ? ctx.sampleRate : 44100.0;
    const double tempo = ctx.tempo > 0 ? ctx.tempo : 120.0;
    const double ppq = std::max(1, ctx.ppq);
    const double qnPerSample = tempo / 60.0 / sr;
    double qn = ctx.tick / ppq + (ctx.playing ? static_cast<double>(offset) * qnPerSample : 0.0);
    out.sampleRate = sr;
    out.tempo = tempo;
    out.playing = ctx.playing;
    out.recording = ctx.recording;
    out.tsNum = std::max(1, ctx.tsNum);
    out.tsDen = std::max(1, ctx.tsDen);
    out.looping = ctx.looping && ctx.loopEnd > ctx.loopStart;
    out.loopStartQn = ctx.loopStart / ppq;
    out.loopEndQn = ctx.loopEnd / ppq;
    if (out.looping && qn >= out.loopEndQn) qn = out.loopStartQn + std::fmod(qn - out.loopStartQn, out.loopEndQn - out.loopStartQn);
    const double barQn = 4.0 * out.tsNum / out.tsDen;
    out.projectQn = std::max(0.0, qn);
    out.barNumber = static_cast<int32_t>(std::floor(out.projectQn / barQn + 1e-9));
    out.barQn = out.barNumber * barQn;
    if (ctx.barStart >= 0 && !out.looping) {  // K-179: bars of the song's meter changes
      out.barNumber = static_cast<int32_t>(ctx.barIndex);
      out.barQn = ctx.barStart / ppq;
      for (int k = 0; k < 64 && out.projectQn >= out.barQn + barQn - 1e-9; ++k) out.barQn += barQn, ++out.barNumber;  // later in the block
    }
    out.projectSamples = static_cast<int64_t>(std::llround(out.projectQn * 60.0 / tempo * sr));
    out.continuousSamples = clock_;
    if (ctx.harmony && opts_.sendChords) {  // K-477 H1: the chord lane's chord at the block start (song mode); H5 R13: per-plugin switch
      const HostChord hc = hostChordOf(ctx.harmonyAt(ctx.tick + (ctx.playing ? static_cast<double>(offset) * qnPerSample * ppq : 0.0)));
      out.chordValid = hc.valid;
      out.chordKeyNote = hc.keyNote, out.chordRootNote = hc.rootNote, out.chordMask = hc.chordMask;
    }
    out.changed = ctx.jumped && offset <= 0;
    out.offline = ctx.offline && opts_.notifyRender;
  }

  int indexOf(uint32_t id) const {
    for (size_t k = 0; k < ids_.size(); ++k)
      if (ids_[k] == id) return static_cast<int>(k);
    return -1;
  }
  void suspend() {
    suspended_.store(true);
    if (!busy_.load()) {
      return;
    }
    crash::InsideScope inside("waiting for the audio thread to leave", cls_->name);
    while (busy_.load()) {
      std::this_thread::yield();
    }
  }
  void resume() { suspended_.store(false); }

  std::shared_ptr<const HostedClass> cls_;
  std::unique_ptr<Backend> b_;
  bool sandboxed_ = false;
  bool netBlocked_ = false;  // K-437: its process is kept off the internet
  HostOptions opts_;
  std::atomic<bool> reload_{false};
  std::vector<uint32_t> ids_;
  // K-546: the last text the plugin gave for each parameter (UI thread), kept while its value and textGen_ hold
  struct TextMemo {
    float value = 0;
    double at = -1e9;
    uint64_t gen = 0;
    std::string text;
  };
  static constexpr double kTextKeepSeconds = 1.0;
  std::vector<TextMemo> textMemo_;
  uint64_t textGen_ = 1;
  std::vector<bool> mapped_, modulated_;
  // K-476 M3: parameters the Modulation board's sources move as modulation (boardModulation), and,
  // per parameter (audio thread): the base a board source gave in this control pass (lfoBase_, with
  // lfoFresh_ set until sendParams takes it), whether it is modulated now (soft_) and the value
  // it was then (softValue_).
  std::vector<bool> boardMod_;
  std::vector<float> lfoBase_, softValue_;
  std::vector<uint8_t> lfoFresh_, soft_;
  std::vector<float> sent_;       // audio thread (UI while suspended)
  std::vector<double> sentMod_;   // audio thread: modulation amounts sent
  // K-546 (audio thread): the song's values of the last pass that sent everything (sendParams), how many
  // (SIZE_MAX: none), and whether what was sent changed elsewhere since (set by prepareHostNow, any thread).
  std::vector<float> seen_;
  size_t seenN_ = SIZE_MAX;
  // Where the block is split. Many VST3 plugins read a block's last value of a parameter alone, so each change there
  // begins a block of its own: the sound does not follow the buffer size. Without maximum size buffers, every format's
  // blocks are split there, and at each note and MIDI event.
  const bool cuts_ = !opts_.maxBuffers || cls_->format == "vst3";
  bool cutAt(const Pending& q) const { return q.changes() || (!opts_.maxBuffers && q.kind == Pending::Event); }
  std::atomic<uint64_t> statesTaken_{0};
  const bool holdsToStep_ = cls_->format == "vst3";
  std::atomic<bool> rescan_{true};
  std::vector<float> ctrlKnown_;  // UI thread
  // K-168 (UI thread): the last value the plugin's own interface gave each parameter, until the
  // engine has sent it (NaN: none pending), and the pump it came in.
  static constexpr uint64_t kOwnEditHold = 60;  // pumps (UI frames): about a second
  std::vector<float> ownEdit_;
  std::vector<uint64_t> ownEditPump_;
  uint64_t pumps_ = 0;
  std::unique_ptr<std::atomic<float>[]> audioVals_;
  std::unique_ptr<std::atomic<float>[]> base_;  // song values of the last program build (modulation)
  std::string lastData_;
  std::vector<size_t> fixups_;  // K-78: see movedStateTook
  bool loaded_ = false;
  bool readbackPending_ = false;
  bool programCapture_ = false;
  bool crashReported_ = false;
  bool presetsScanned_ = false;
  bool readbackFromSong_ = false;  // the next readback reports songValues_ (state-less load)
  std::vector<float> songValues_;
  std::vector<PresetRef> presets_;
  std::vector<HostEvent> events_;
  std::atomic<bool> suspended_{false}, busy_{false};
  std::thread::id creator_;
  bool renderWorker_ = false;
  std::vector<HostEvent> early_;  // GitHub #92: taken by takeRestartsNow, for the next pumpUi
  size_t earlyDone_ = 0;          // how many of them had their restart made
  static constexpr int kLatencyPollEvery = 15;  // GitHub #92: pumps (UI frames) between looks at the latency
  int latencyPoll_ = 0;
  bool latencyPollOff_ = false;
  std::atomic<bool> infiniteTail_{false};  // GitHub #92: see keepsRunning
  std::atomic<int> restTail_{-1};      // K-546: Backend::restTail as last asked (UI thread), -1: never rests
  std::atomic<double> restRate_{0};    // ... and the sample rate it was asked at
  int offlineApplied_ = 0;               // audio thread / UI while suspended
  std::atomic<int> offlineRequest_{-1};  // audio → UI
  // audio-thread scheduling
  ProcessContext ctx_;
  int64_t inClock_ = 0;   // input samples received
  int64_t ctxClock_ = 0;  // inClock_ at the start of the current engine block
  int64_t clock_ = 0;     // samples the plugin processed (continuous time)
  std::unique_ptr<Pending[]> pending_;
  int pendingCount_ = 0;
  int endings_ = 0;  // K-567: of them, the endings (queueEnding)
  mutable std::atomic<int> latencySeen_{0};
  int submittedN_ = 0;     // K-474 M9: a block handed over early (submitRun), collected by the next run()
  Transport submittedTr_{};
  int64_t submitNs_ = 0;
  int fixedSize_ = 0, fill_ = 0, fifoBuses_ = 0;
  std::vector<float> fifoIn_, fifoOut_;
  std::unique_ptr<Generator::MidiOutEvent[]> midiOut_;
  int midiOutCount_ = 0;
  std::atomic<uint64_t> midiOutTotal_{0};
  std::atomic<uint64_t> droppedChanges_{0};  // K-546 fix 7 (audio thread adds, any thread reads)
  std::atomic<uint64_t> cpuNs_{0}, cpuFrames_{0};
  std::atomic<float> cpuPeak_{0};
};

// ---------------------------------------------------------------- instrument

class HostedGenerator final : public Generator {
 public:
  explicit HostedGenerator(std::unique_ptr<Core> core) : core_(std::move(core)) {
    // Extra outputs as scanned (some formats only know them once prepared).
    const int scanned = static_cast<int>(core_->hostedClass().auxOutputs.size());
    auxCount_ = std::min(std::max(core_->backend()->auxOutputCount(), scanned), kMaxAuxOutputs);
    aux_.assign(static_cast<size_t>(auxCount_) * 2 * AudioEngine::kMaxBlock, 0.0f);
  }
  bool active() const override { return true; }  // tails are the plugin's business
  // K-277: the engine listens for the end of the tail; the notes Gridline started and has not ended.
  bool tailKnown() const override { return false; }
  bool takesParamSteps() const override { return core_->takesSteps(); }
  bool notesHeld() const override {
    for (const auto& n : notes_)
      if (n.used) return true;
    for (bool down : sustain_)  // K-546: a sustain pedal down holds what it was playing
      if (down) return true;
    return deferredCount_ > 0 || !gate_.idle();  // K-567: cut: it runs on until its output opens again
  }
  // K-144: per-note pitch as the plugin's options say (HostOptions::notePitch): note tuning, MPE
  // channels (every note its own pitch bend) or nothing; otherwise the engine bends the channel.
  bool supportsGlide() const override {
    switch (core_->options().notePitch) {
      case HostOptions::PitchMpe:
      case HostOptions::PitchOff: return true;
      case HostOptions::PitchChannelBend: return false;
      default: return core_->backend()->supportsTuning();
    }
  }
  bool mpe() const { return core_->options().notePitch == HostOptions::PitchMpe; }
  float noteBendRange() const override {
    return mpe() ? static_cast<float>(core_->options().mpeBendRange) : static_cast<float>(channelBendRange());
  }
  void prepareHost(const PluginState& state, double sampleRate) override {
    const uint64_t before = core_->statesTaken();
    core_->prepareHost(state, sampleRate);
    if (core_->statesTaken() != before) controllersLost();
  }
  // GitHub #92: Keep processing in silence: never rested (like the channel's own Keep running).
  bool mayRest() const override { return !core_->keepsRunning(false); }
  int latencySamples() const override { return core_->totalLatency(); }
  bool stale() const override { return core_->stale(); }
  int auxOutputCount() const override { return auxCount_; }
  bool auxOutput(int k, const float*& L, const float*& R) const override {
    if (k < 0 || k >= auxCount_) return false;
    L = aux_.data() + static_cast<size_t>(k) * 2 * AudioEngine::kMaxBlock;
    R = L + AudioEngine::kMaxBlock;
    return true;
  }
  int takeMidiOut(MidiOutEvent* out, int max) override { return core_->takeMidiOut(out, max); }
  Core& core() { return *core_; }

 protected:
  bool wholeBlock() const override { return true; }
  bool handlesNotePan() const override { return core_->backend()->handlesNotePan(); }
  void onNoteOn(uint32_t id, double pitch, float velocity) override { startNote(id, pitch, velocity, 0, nullptr); }
  void onNoteOff(uint32_t id) override { stopNote(id, 0.5f); }
  void onNoteOnEx(uint32_t id, double pitch, float velocity, const NoteProps& props) override {
    startNote(id, pitch, velocity, std::clamp(props.color, 0, 15), &props);
  }
  void onCut(uint32_t id) override { stopNote(id, 0.0f); }
  // K-567: nothing to end while it rests, or since it went silent by itself after the last cut (else a
  // cutter's every note would keep a silent plugin from resting).
  bool cutAllMatters(bool resting) const override { return hasEvents() || (!resting && !silentSinceCut_); }
  // K-567: a cut group: everything this plugin sounds ends. Its output fades over 4 ms (CutGate.h, at
  // the position the cut is heard: the plugin's latency later) and then it is told: note-offs, and
  // either CLAP's choke or, on every MIDI channel it was played on, sustain up, All Notes Off and All
  // Sound Off. A held pedal goes down again for the notes to come. A note that starts on this very
  // sample stays: then the messages go ahead of it, and nothing fades.
  void onCutAll() override {
    const int off = eventOffset();
    const int64_t now = blockStart_ + off;
    if (now == lastCutAt_) return;  // a chord of the cutting channel
    lastCutAt_ = now;
    silentSinceCut_ = false;
    bool starting = lastRawOnAt_ == now;
    for (const auto& n : notes_) starting = starting || (n.used && n.startAt == now);
    int nth = 0;
    auto tell = [&](const NoteEvent& e) {
      if (!entered_) queue(e, off);
      else core_->queueEnding(e, starting ? off : off + gate_.fadeSamples(), !starting, nth++);
    };
    auto midi = [&](int status, int ch, int d1, int d2) {
      NoteEvent e;
      e.type = NoteEvent::Midi;
      e.channel = static_cast<int8_t>(ch);
      e.midi[0] = static_cast<uint8_t>(status | ch), e.midi[1] = static_cast<uint8_t>(d1), e.midi[2] = static_cast<uint8_t>(d2);
      tell(e);
    };
    for (auto& n : notes_)
      if (n.used && n.startAt != now) {
        tell(noteOffOf(n, 0.0f));
        n.used = false;
      }
    if (!core_->backend()->hasEventInput()) return;
    for (int ch = 0; ch < 16; ++ch)
      for (int key = 0; key < 128; ++key)
        if (rawHeld_[ch][key >> 6] >> (key & 63) & 1u) midi(0x80, ch, key, 0);
    if (lastRawOnAt_ != now) std::memset(rawHeld_, 0, sizeof rawHeld_);
    if (core_->backend()->takesChoke()) {
      NoteEvent e;
      e.type = NoteEvent::Choke;
      tell(e);
    } else {
      const uint32_t played = channels_ ? channels_ : 1u;
      for (int ch = 0; ch < 16; ++ch) {
        if (!(played >> ch & 1u)) continue;
        midi(0xB0, ch, 64, 0);
        midi(0xB0, ch, 123, 0);
        midi(0xB0, ch, 120, 0);
        if (pedal_[ch] > 0) midi(0xB0, ch, 64, pedal_[ch]);
      }
      forgetBends();
      for (int& v : lastBend_)  // MPE: a bend that was not centred is sent again with its channel's next note
        if (v != 8192) v = -1;
    }
    if (!starting) gate_.close(now + core_->knownLatency());
  }
  // GitHub #87: slide notes glide a note's volume through the plugin's per-note volume (VST3's
  // volume note expression) where it has one; otherwise the base class scales the plugin's output.
  bool ownVelocityGlide() const override { return core_->backend()->supportsNoteVolume(); }
  void onVelocityGlide(uint32_t id, double gain, float velocity, double seconds) override {
    (void)velocity;
    Note* n = find(id);
    if (!n) return;
    n->volTo = std::clamp(gain, 0.0, 4.0);
    n->volLeft = std::max<int64_t>(1, static_cast<int64_t>(std::llround(seconds * sampleRate_)));
    n->volStep = (n->volTo - n->vol) / static_cast<double>(n->volLeft);
    n->volFrom = eventOffset();
  }
  void onGlide(uint32_t id, double pitch, double seconds) override {
    Note* n = find(id);
    if (!n || core_->options().notePitch == HostOptions::PitchOff || (!mpe() && !core_->backend()->supportsTuning())) return;
    n->glideTo = pitch;
    n->glideLeft = std::max<int64_t>(1, static_cast<int64_t>(seconds * sampleRate_));
    n->glideStep = (pitch - n->cur) / static_cast<double>(n->glideLeft);
    n->glideFrom = eventOffset();
  }
  // K-99: a note's pressure and timbre reach the plugin as the plugin's format carries them: MPE
  // (channel pressure and CC 74 on the note's own channel), note expressions (CLAP's note
  // dialect: pressure and brightness; VST3: poly pressure and brightness), or else the note's
  // poly aftertouch (pressure only: plain MIDI has no per-note timbre).
  unsigned ownExpression() const override {
    return (1u << static_cast<unsigned>(ExprDim::Pressure)) | (1u << static_cast<unsigned>(ExprDim::Timbre));
  }
  void onExpr(uint32_t id, ExprDim dim, float value) override {
    Note* n = find(id);
    if (!n || dim == ExprDim::Pitch || !std::isfinite(value)) return;
    const bool pressure = dim == ExprDim::Pressure;
    value = std::clamp(value, 0.0f, 1.0f);
    float& last = pressure ? n->pressure : n->timbre;
    const int v7 = std::clamp(static_cast<int>(std::lround(value * 127.0f)), 0, 127);
    NoteEvent e;
    e.channel = n->channel;
    e.key = n->key;
    e.noteId = n->noteId;
    if (mpe() || !core_->backend()->supportsTuning()) {
      if (v7 == static_cast<int>(std::lround(last * 127.0f))) return;
      if (!mpe() && !pressure) return;  // no per-note timbre in plain MIDI
      e.type = NoteEvent::Midi;
      const int ch = n->channel & 15;
      if (mpe() && pressure) e.midi[0] = static_cast<uint8_t>(0xD0 | ch), e.midi[1] = static_cast<uint8_t>(v7);
      else if (mpe()) e.midi[0] = static_cast<uint8_t>(0xB0 | ch), e.midi[1] = 74, e.midi[2] = static_cast<uint8_t>(v7);
      else e.midi[0] = static_cast<uint8_t>(0xA0 | ch), e.midi[1] = static_cast<uint8_t>(n->key & 0x7F), e.midi[2] = static_cast<uint8_t>(v7);
    } else {
      if (std::fabs(value - last) < 1e-4f) return;
      e.type = NoteEvent::Expression;
      e.expr = pressure ? NoteEvent::ExprPressure : NoteEvent::ExprBrightness;
      e.value = value;
    }
    last = value;
    queue(e, eventOffset());
  }
  // The channel's own controller goes to every MIDI channel its notes play on (an MPE zone's to its first).
  void onController(uint8_t cc, uint8_t value) override {
    ccNow_[cc & 0x7F] = static_cast<int16_t>(value);
    onMidi(0xB0, cc, value);
    if (mpe()) return;
    for (int c = 1; c < 16; ++c)
      if (ccChannels_ & (1u << c)) onMidi(static_cast<uint8_t>(0xB0 | c), cc, value);
      else handCc_[c][(cc & 0x7F) >> 6] &= ~(uint64_t{1} << (cc & 63));
  }
  void controllersTo(int channel) {
    if (mpe() || channel == 0 || (ccChannels_ & (1u << channel))) return;
    ccChannels_ |= 1u << channel;
    for (int cc = 0; cc < 128; ++cc)
      if (ccNow_[static_cast<size_t>(cc)] >= 0 && !((handCc_[channel][cc >> 6] >> (cc & 63)) & 1)) onMidi(static_cast<uint8_t>(0xB0 | channel), static_cast<uint8_t>(cc), static_cast<uint8_t>(ccNow_[static_cast<size_t>(cc)]));
  }
  void onMidi(uint8_t s, uint8_t a, uint8_t b) override {
    const uint8_t st = s & 0xF0;
    const int ch = s & 15;
    if (st == 0xB0) handCc_[ch][(a & 0x7F) >> 6] |= uint64_t{1} << (a & 63);
    if (st == 0xB0 && a == 64) sustain_[ch] = b >= 64;  // K-546 (notesHeld)
    if (st == 0xB0 && (a == 120 || a == 123)) sustain_[ch] = false;
    core_->endingFirst(eventOffset());  // K-567: a cut's messages go before anything newer
    silentSinceCut_ = false;
    if (st == 0xB0 && a == 64) pedal_[ch] = b & 0x7F;
    if (st == 0x90 || st == 0x80) {
      const uint64_t bit = uint64_t{1} << (a & 63);
      uint64_t& held = rawHeld_[ch][(a & 0x7F) >> 6];
      if (st == 0x90 && b > 0) {
        held |= bit;
        channels_ |= 1u << ch;
        lastRawOnAt_ = blockStart_ + eventOffset();
        gate_.open(lastRawOnAt_ + core_->knownLatency());
      } else {
        held &= ~bit;
      }
    }
    if (st == 0xE0 && bendMerge()) {  // the wheel / a bend line: added to the channel pitch's share
      const int raw = ((b & 0x7F) << 7) | (a & 0x7F);
      extBend_[ch] = static_cast<double>(raw - 8192) / 8192.0 * static_cast<double>(channelBendRange());
      sendMergedBend(ch);
      return;
    }
    // Q-13: a raw MIDI NoteOn arriving after an earlier detuned sequenced note has already ended
    // must not inherit that finished note's residual fine-pitch bend.
    if (st == 0x90 && b > 0 && bendMerge() && lastNote_[ch].on) {
      bool anyHeld = false;
      for (const auto& n : notes_)
        if (n.used && (n.channel & 15) == ch) {
          anyHeld = true;
          break;
        }
      if (!anyHeld) {
        lastNote_[ch].on = false;
        sendMergedBend(ch);
      }
    }
    NoteEvent e;
    e.type = NoteEvent::Midi;
    e.midi[0] = s;
    e.midi[1] = a;
    e.midi[2] = b;
    e.channel = static_cast<int8_t>(ch);
    queue(e, eventOffset());
  }
  // J-109: every note Gridline sent ends, then sustain off and All Notes Off
  // (CC 123) on every MIDI channel, for notes the plugin holds by itself
  // (its own arpeggiator / latch, notes a controller's raw MIDI started).
  void onAllOff() override {
    forgetRaw();
    for (auto& n : notes_)
      if (n.used) stopNote(n.id, 0.5f);
    for (bool& d : sustain_) d = false;  // (channelMessages sends sustain off)
    channelMessages(false);
    forgetBends();
  }
  // Panic: the same plus All Sound Off (CC 120): tails end too.
  void onKill() override {
    forgetRaw();
    for (auto& n : notes_)
      if (n.used) stopNote(n.id, 0.0f);
    for (bool& d : sustain_) d = false;
    channelMessages(true);
    forgetBends();
  }
  // The channel pitch moved: notes the plugin tunes itself glide (the base class); otherwise the
  // MIDI channels the notes play on get it as pitch bend.
  void onChannelPitch(double semis, double delta, double seconds) override {
    Generator::onChannelPitch(semis, delta, seconds);
    if (!bendMerge()) return;
    for (int c = 0; c < 16; ++c)
      if (lastNote_[c].on) sendMergedBend(c);
  }
  void linkBase(int param, float base) override { core_->linkBase(param, base); }  // K-476 M3
  void configure(const PluginState& state, const ChannelAux& aux, const ProcessContext& ctx) override {
    (void)aux;
    sampleRate_ = ctx.sampleRate;
    gate_.configure(sampleRate_);
    if (entered_) core_->leave();  // (a block that never rendered)
    entered_ = false;
    if (core_->backend()->crashed()) return;  // silent: render adds nothing
    entered_ = core_->enter();
    if (entered_) {
      try {
        core_->beginBlock(ctx);
        core_->sendParams(state, ctx);
        announceMpe();
        for (int i = 0; i < deferredCount_; ++i) core_->queueEvent(deferred_[i], 0);
        deferredCount_ = 0;
      } catch (...) {  // no allocation, lock or I/O here (Backend::markLost)
        core_->backend()->markLost();
        entered_ = false;
        core_->leave();
      }
    }
  }
  // One call per block (wholeBlock): the events of the block are already
  // queued with their offsets; Core splits the block at them when the
  // "process maximum size buffers" option is off.
  // K-474 M9 (early dispatch): a plugin in its own process takes its block at the start of the graph.
  bool mayStartEarly() const override {
    const Backend* b = core_->backend();
    return b->canSubmitEarly() && !b->crashed();
  }
  bool startRender(int n) override {
    if (!entered_) return false;
    blockStart_ += n;  // (render()'s first steps, done here)
    emitGlides(n);
    begun_ = true;
    try {
      if (core_->canSubmitRun(n)) {
        core_->submitRun(n);
        return true;
      }
    } catch (...) {  // no allocation, lock or I/O here (Backend::markLost)
      core_->backend()->markLost();
    }
    return false;
  }
  void render(float* L, float* R, int n) override {
    const bool begun = begun_;
    begun_ = false;
    if (!begun) blockStart_ += n;
    if (!entered_) {
      clearAux(0, n);
      return;
    }
    if (!begun) emitGlides(n);
    try {
      if (gate_.idle() && !silentSinceCut_) {
        core_->run(n, nullptr, nullptr, nullptr, nullptr, L, R, true, aux_.data(), auxCount_, 0);
      } else {  // K-567: cut: the plugin's own sound on its own, then into the channel
        float* own[2 + 2 * kMaxAuxOutputs] = {cutL_, cutR_};
        core_->run(n, nullptr, nullptr, nullptr, nullptr, cutL_, cutR_, false, aux_.data(), auxCount_, 0);
        for (int k = 0; k < 2 * auxCount_; ++k) own[2 + k] = aux_.data() + static_cast<size_t>(k) * AudioEngine::kMaxBlock;
        const int outs = 2 + 2 * auxCount_;
        if (gate_.idle()) {  // silent since the last cut, unless it starts again by itself
          for (int c = 0; c < outs && silentSinceCut_; ++c)
            for (int i = 0; i < n; ++i)
              if (std::fabs(own[c][i]) >= CutGate::kSilence) {
                silentSinceCut_ = false;
                break;
              }
        } else {
          gate_.process(blockStart_ - n, n, own, outs);
          silentSinceCut_ = gate_.idle() && gate_.openedInSilence();
        }
        for (int i = 0; i < n; ++i) L[i] += cutL_[i], R[i] += cutR_[i];
      }
    } catch (...) {  // no allocation, lock or I/O here (Backend::markLost)
      core_->backend()->markLost();
      clearAux(0, n);
    }
    entered_ = false;
    core_->leave();
  }

 private:
  struct Note {
    bool used = false;
    uint32_t id = 0;
    int32_t noteId = 0;
    int16_t key = 60;
    int8_t channel = 0;
    double base = 60, cur = 60;  // started pitch, current pitch
    double glideTo = 60, glideStep = 0;
    int64_t glideLeft = 0;
    int glideFrom = 0;  // offset in the block where the glide starts
    int64_t startAt = 0;  // sample it started on (frames this instrument has run)
    float pressure = 0, timbre = 0.5f;  // K-99: the expression last sent
    // GitHub #87: its volume expression (gain, 1 = as started) and the glide to volTo.
    double vol = 1, volTo = 1, volStep = 0;
    int64_t volLeft = 0;
    int volFrom = 0;
  };
  Note* find(uint32_t id) {
    for (auto& n : notes_)
      if (n.used && n.id == id) return &n;
    return nullptr;
  }
  void queue(const NoteEvent& e, int offset) {
    if (entered_)
      core_->queueEvent(e, offset);
    else if (deferredCount_ < kDeferred)
      deferred_[deferredCount_++] = e;
  }
  void clearAux(int from, int n) {
    for (int k = 0; k < auxCount_; ++k) {
      float* dl = aux_.data() + static_cast<size_t>(k) * 2 * AudioEngine::kMaxBlock + from;
      std::memset(dl, 0, sizeof(float) * static_cast<size_t>(n));
      std::memset(dl + AudioEngine::kMaxBlock, 0, sizeof(float) * static_cast<size_t>(n));
    }
  }
  // Q-13 hosted fine-pitch dispatch contract (all 5 formats: VST3, CLAP, VST2, AU, LV2):
  //   1. Fractional MIDI pitch (note key + fine cents/100 + channel pitch) splits into integer MIDI
  //      key = clamp(lround(pitch), 0, 127) and remainder rem = pitch - key (in [-0.5, +0.5] st for
  //      in-range keys, including coarse+fine offsets like +360 ct -> key+4, -40 ct).
  //   2. NoteOff always uses the stored key, channel and noteId captured here, even if channel
  //      pitch or glides moved the sounding pitch while held (zero stuck notes).
  //   3. PitchAuto + supportsTuning() (VST3 w/ kTuningTypeID, CLAP note dialect): NoteOn carries
  //      `key` + `rem`; glides/channel-pitch emit NoteEvent::Tuning (`cur - key` when
  //      tuningRelativeToKey() [CLAP], `cur - base` otherwise [VST3]).
  //   4. PitchAuto + !supportsTuning() (VST2, AU, LV2, MIDI-only CLAP, VST3 w/o kTuningTypeID) or
  //      PitchChannelBend: bendMerge() sends MIDI 0xE0 pitch bend scaled by channelBendRange()
  //      before NoteOn and clears e.tuning (unless !supportsPitchBend(), e.g. a VST3 plugin with no
  //      IMidiMapping pitch-bend target, which keeps e.tuning on NoteOnEvent::tuning).
  //   5. PitchMpe: allocates member channel 1..15, announces lower zone + RPN 0 mpeBendRange, sends
  //      member-channel 0xE0 bend scaled by mpeBendRange before NoteOn, clears e.tuning, and glides
  //      via member-channel 0xE0 (`cur - key`).
  //   6. PitchOff: sends integer `key` only with e.tuning = 0 (no per-note tuning, MPE or slides).
  void startNote(uint32_t id, double pitch, float velocity, int channel, const NoteProps* props) {
    core_->endingFirst(eventOffset());  // K-567: a cut just before it: its messages first, and the output opens
    gate_.open(blockStart_ + eventOffset() + core_->knownLatency());
    silentSinceCut_ = false;
    Note* slot = nullptr;
    for (auto& n : notes_)
      if (!n.used) {
        slot = &n;
        break;
      }
    if (!slot) {  // table full: release the oldest
      stopNote(notes_[0].id, 0.5f);
      slot = &notes_[0];
    }
    const int key = std::clamp(static_cast<int>(std::lround(pitch)), 0, 127);
    if (mpe()) channel = mpeChannel();  // K-144: each note on a member channel of its own
    channels_ |= 1u << (channel & 15);
    controllersTo(channel & 15);
    // Most plugins know a note by its key alone, so an earlier note still held on this key ends
    // first: its note-off, due now (clips back to back) or later (overlap), would otherwise end
    // the new note. Notes starting on the same sample stay a stack, as they always were.
    const int64_t startAt = blockStart_ + eventOffset();
    for (auto& n : notes_)
      if (n.used && n.key == key && n.channel == channel && n.startAt < startAt) stopNote(n.id, 0.5f);
    *slot = Note{};
    slot->used = true;
    slot->startAt = startAt;
    slot->id = id;
    slot->noteId = nextNoteId_;
    nextNoteId_ = (nextNoteId_ + 1) & 0x7fffffff;
    slot->key = static_cast<int16_t>(key);
    slot->channel = static_cast<int8_t>(channel);
    slot->base = slot->cur = slot->glideTo = pitch;
    NoteEvent e;
    e.type = NoteEvent::NoteOn;
    e.noteId = slot->noteId;
    e.key = slot->key;
    e.channel = slot->channel;
    e.velocity = std::clamp(velocity, 0.0f, 1.0f);
    e.tuning = core_->options().notePitch == HostOptions::PitchOff ? 0.0 : pitch - key;
    if (bendMerge()) {  // no per-note tuning: the pitch off its key (fine pitch, channel pitch) as the channel's bend
      if (core_->backend()->supportsPitchBend()) {
        LastNote& ln = lastNote_[channel & 15];
        ln.on = true, ln.base = pitch, ln.key = key, ln.chan = channelPitchNow();
        sendMergedBend(channel & 15);
        e.tuning = 0;  // (a plugin that could also tune the note would add it twice)
      }
    }
    if (mpe()) {  // the note's pitch off its key as its channel's bend, before it starts
      sendBend(slot->channel, e.tuning);
      e.tuning = 0;
      // K-99: its channel's pressure and timbre start neutral (a note before it may have left them moved)
      NoteEvent z;
      z.type = NoteEvent::Midi;
      z.channel = slot->channel;
      z.midi[0] = static_cast<uint8_t>(0xD0 | (slot->channel & 15)), z.midi[1] = 0, z.midi[2] = 0;
      queue(z, eventOffset());
      z.midi[0] = static_cast<uint8_t>(0xB0 | (slot->channel & 15)), z.midi[1] = 74, z.midi[2] = 64;
      queue(z, eventOffset());
    }
    if (props) {
      e.hasProps = true;
      e.pan = props->pan;
      e.modX = props->modX;
      e.modY = props->modY;
    }
    queue(e, eventOffset());
  }
  void stopNote(uint32_t id, float velocity) {
    Note* n = find(id);
    if (!n) return;
    queue(noteOffOf(*n, velocity), eventOffset());
    n->used = false;
  }
  NoteEvent noteOffOf(const Note& n, float velocity) const {
    NoteEvent e;
    e.type = NoteEvent::NoteOff;
    e.noteId = n.noteId;
    e.key = n.key;
    e.channel = n.channel;
    e.velocity = velocity;
    const bool suppressTuning = (bendMerge() && core_->backend()->supportsPitchBend()) || mpe() ||
                                core_->options().notePitch == HostOptions::PitchOff;
    e.tuning = suppressTuning ? 0.0 : n.base - n.key;
    return e;
  }
  // K-567: all notes off or a panic: a cut's messages still to come go first; no key, no pedal is down.
  void forgetRaw() {
    core_->endingFirst(eventOffset());
    std::memset(rawHeld_, 0, sizeof rawHeld_);
    std::memset(pedal_, 0, sizeof pedal_);
  }
  void channelMessages(bool soundOff) {
    if (!core_->backend()->hasEventInput()) return;
    for (int ch = 0; ch < 16; ++ch) {
      NoteEvent e;
      e.type = NoteEvent::Midi;
      e.channel = static_cast<int8_t>(ch);
      e.midi[0] = static_cast<uint8_t>(0xB0 | ch);
      e.midi[1] = 64;  // sustain pedal up
      e.midi[2] = 0;
      queue(e, eventOffset());
      e.midi[1] = 123;  // All Notes Off
      queue(e, eventOffset());
      if (soundOff) {
        e.midi[1] = 120;  // All Sound Off
        queue(e, eventOffset());
      }
    }
  }
  // Glides: one tuning value every 32 samples of the block (render span n).
  void emitGlides(int n) {
    for (auto& nt : notes_) {
      if (!nt.used || nt.glideLeft <= 0) continue;
      for (int pos = std::min(nt.glideFrom, n - 1); pos < n && nt.glideLeft > 0; pos += 32) {
        const int64_t step = std::min<int64_t>(nt.glideLeft, std::min(32, n - pos));
        nt.glideLeft -= step;
        nt.cur = nt.glideLeft == 0 ? nt.glideTo : nt.cur + nt.glideStep * static_cast<double>(step);
        if (mpe()) {  // K-144: the note's own channel bend (its key's offset included)
          sendBend(nt.channel, nt.cur - nt.key, pos);
          continue;
        }
        NoteEvent e;
        e.type = NoteEvent::Tuning;
        e.noteId = nt.noteId;
        e.key = nt.key;
        e.channel = nt.channel;
        // Q-13: CLAP note tuning expression replaces tuning relative to note.key (so initial fine
        // pitch must remain included); VST3 kTuningTypeID adds on top of NoteOn::tuning.
        e.tuning = core_->backend()->tuningRelativeToKey() ? (nt.cur - nt.key) : (nt.cur - nt.base);
        queue(e, pos);
      }
      nt.glideFrom = 0;
    }
    for (auto& nt : notes_) {  // GitHub #87: volume glides, one value every 32 samples
      if (!nt.used || nt.volLeft <= 0) continue;
      for (int pos = std::min(nt.volFrom, n - 1); pos < n && nt.volLeft > 0; pos += 32) {
        const int64_t step = std::min<int64_t>(nt.volLeft, std::min(32, n - pos));
        nt.volLeft -= step;
        nt.vol = nt.volLeft == 0 ? nt.volTo : nt.vol + nt.volStep * static_cast<double>(step);
        NoteEvent e;
        e.type = NoteEvent::Expression;
        e.expr = NoteEvent::ExprVolume;
        e.noteId = nt.noteId;
        e.key = nt.key;
        e.channel = nt.channel;
        e.value = static_cast<float>(nt.vol);
        queue(e, pos);
      }
      nt.volFrom = 0;
    }
  }

  // K-144: MPE (lower zone): member channels 1..15 (MIDI channels 2..16), each note on the one
  // that has been free the longest; the zone (RPN 6 on channel 0) and every member channel's bend
  // range (RPN 0) are announced once.
  int mpeChannel() {
    int best = 1;
    int64_t bestAt = INT64_MAX;
    bool bestFree = false;
    for (int c = 1; c < 16; ++c) {
      bool busy = false;
      for (const auto& n : notes_) busy = busy || (n.used && n.channel == c);
      if (busy && bestFree) continue;
      if ((!busy && !bestFree) || chanAt_[c] < bestAt) best = c, bestAt = chanAt_[c], bestFree = !busy;
    }
    chanAt_[best] = ++chanClock_;
    return best;
  }
  void sendBend(int channel, double semis, int offset = -1) {
    const double range = std::max(1, core_->options().mpeBendRange);
    const int v = std::clamp(8192 + static_cast<int>(std::lround(semis / range * 8192.0)), 0, 16383);
    if (v == lastBend_[channel & 15]) return;
    lastBend_[channel & 15] = v;
    NoteEvent e;
    e.type = NoteEvent::Midi;
    e.channel = static_cast<int8_t>(channel & 15);
    e.midi[0] = static_cast<uint8_t>(0xE0 | (channel & 15));
    e.midi[1] = static_cast<uint8_t>(v & 0x7F);
    e.midi[2] = static_cast<uint8_t>(v >> 7);
    queue(e, offset < 0 ? eventOffset() : offset);
  }
  void announceMpe() {
    if (!mpe() || mpeAnnounced_ || !core_->backend()->hasEventInput()) return;
    mpeAnnounced_ = true;
    auto cc = [&](int ch, int num, int val) {
      NoteEvent e;
      e.type = NoteEvent::Midi;
      e.channel = static_cast<int8_t>(ch);
      e.midi[0] = static_cast<uint8_t>(0xB0 | ch), e.midi[1] = static_cast<uint8_t>(num), e.midi[2] = static_cast<uint8_t>(val);
      core_->queueEvent(e, 0);
    };
    auto rpn = [&](int ch, int msb, int value) {
      cc(ch, 101, 0), cc(ch, 100, msb), cc(ch, 6, value), cc(ch, 38, 0), cc(ch, 101, 127), cc(ch, 100, 127);
    };
    rpn(0, 6, 15);  // MPE configuration message: lower zone, 15 member channels
    const int range = std::clamp(core_->options().mpeBendRange, 1, 96);
    for (int c = 1; c < 16; ++c) rpn(c, 0, range);
    for (auto& b : lastBend_) b = 8192;
  }
  // Hosted plugins without per-note tuning (the per-note pitch option "channel pitch bend", or a
  // plugin that has none, as most VST2, AU, LV2 and many VST3 instruments): a MIDI channel's
  // pitch bend carries the newest note's pitch beyond its key (its fine pitch and the channel pitch,
  // which moves held notes when it changes) plus the bend the engine or a keyboard sends for it
  // (bend lines, the wheel), together, over the channel's bend range (Channel::bendRange). The
  // whole semitones of the channel pitch are in the keys the notes start on.
  bool bendMerge() const { return !supportsGlide() && core_->backend()->hasEventInput(); }
  struct LastNote {
    bool on = false;
    double base = 60, chan = 0;  // its pitch, the channel pitch then (semitones)
    int key = 60;
  };
  void sendMergedBend(int c, int offset = -1) {
    c &= 15;
    const LastNote& ln = lastNote_[c];
    const double off = ln.on ? ln.base + (channelPitchNow() - ln.chan) - ln.key : 0.0;
    const double range = static_cast<double>(channelBendRange());
    const int v = std::clamp(8192 + static_cast<int>(std::lround((off + extBend_[c]) / range * 8192.0)), 0, 16383);
    if (v == sentBend_[c]) return;
    sentBend_[c] = v;
    NoteEvent e;
    e.type = NoteEvent::Midi;
    e.channel = static_cast<int8_t>(c);
    e.midi[0] = static_cast<uint8_t>(0xE0 | c);
    e.midi[1] = static_cast<uint8_t>(v & 0x7F);
    e.midi[2] = static_cast<uint8_t>(v >> 7);
    queue(e, offset < 0 ? eventOffset() : offset);
  }
  // After all notes off or a panic the plugin may reset its controllers: a bend that was not centred
  // is sent again with the next note.
  void forgetBends() {
    for (int& v : sentBend_)
      if (v != 8192) v = -1;
  }
  LastNote lastNote_[16];
  // K-567 (onCutAll): the output after a cut; whether it went silent by itself since the last one; the
  // samples of the last cut and the last raw MIDI note; the MIDI channels it was ever played on; the
  // pedal (CC 64) and the raw MIDI keys down per channel; its own output for the fade.
  CutGate gate_;
  bool silentSinceCut_ = false;
  int64_t lastCutAt_ = -1, lastRawOnAt_ = -1;
  uint32_t channels_ = 0;
  uint64_t handCc_[16][2] = {};  // controllers a channel got by itself since the channel's own last moved
  uint32_t ccChannels_ = 1;  // MIDI channels that have the channel's own controllers (onController)
  std::array<int16_t, 128> ccNow_ = [] {
    std::array<int16_t, 128> a{};
    a.fill(-1);
    return a;
  }();
  uint8_t pedal_[16] = {};
  uint64_t rawHeld_[16][2] = {};
  float cutL_[AudioEngine::kMaxBlock] = {}, cutR_[AudioEngine::kMaxBlock] = {};
  bool sustain_[16] = {};  // K-546: CC 64 down per MIDI channel (the engine does not rest it meanwhile)
  double extBend_[16] = {};
  int sentBend_[16] = {8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192};
  bool mpeAnnounced_ = false;
  int64_t chanAt_[16] = {};
  int64_t chanClock_ = 0;
  int lastBend_[16] = {8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192, 8192};

  std::unique_ptr<Core> core_;
  double sampleRate_ = 44100;
  static constexpr int kDeferred = 512;
  NoteEvent deferred_[kDeferred];  // events from outside a block (kill, panic): sent with the next one
  int deferredCount_ = 0;
  bool entered_ = false;
  bool begun_ = false;  // K-474 M9: render()'s first steps done by startRender()
  Note notes_[256];
  int32_t nextNoteId_ = 1;
  int64_t blockStart_ = 0;  // frames this instrument has run
  int auxCount_ = 0;
  std::vector<float> aux_;  // [output][L, R][kMaxBlock]
};

// ---------------------------------------------------------------- effect

class HostedEffect final : public Effect {
 public:
  explicit HostedEffect(std::unique_ptr<Core> core) : core_(std::move(core)) {}
  void process(const PluginState& state, const ProcessContext& ctx, float* L, float* R, int n) override {
    run(state, ctx, L, R, n);
  }
  void processAux(const PluginState& state, const ChannelAux& aux, const ProcessContext& ctx, float* L, float* R, int n) override {
    (void)aux;
    run(state, ctx, L, R, n);
  }
  // J-109 (audio thread: panic, bad output): a plugin's tails are its own
  // state; effects that take MIDI get All Notes Off / All Sound Off with the
  // next block.
  void reset() override { soundOff_ = true; }
  void linkBase(int param, float base) override { core_->linkBase(param, base); }  // K-476 M3
  // GitHub #66: one that takes notes may be played with nothing coming in: it keeps running.
  // GitHub #92: nor one that must hear silence too (Keep processing in silence, an infinite tail).
  bool takesParamSteps() const override { return core_->takesSteps(); }
  bool restsWhenFaint() const override { return !core_->backend()->hasEventInput() && !core_->keepsRunning(true); }
  int restFramesNow() const override { return core_->restFrames(); }                         // K-546
  bool wantsBlock(const PluginState& state) const override { return core_->wantsBlock(state); }  // K-546
  void setSideIo(const SideIo& io) override { io_ = io; }
  void prepareHost(const PluginState& state, double sampleRate) override { core_->prepareHost(state, sampleRate); }
  int latencySamples() const override { return core_->totalLatency(); }
  bool stale() const override { return core_->stale(); }
  Core& core() { return *core_; }

 private:
  void run(const PluginState& state, const ProcessContext& ctx, float* L, float* R, int n) {
    Backend* p = core_->backend();
    if (p->crashed()) {  // a crashed sandboxed plugin is silent
      std::memset(L, 0, sizeof(float) * static_cast<size_t>(n));
      std::memset(R, 0, sizeof(float) * static_cast<size_t>(n));
      return;
    }
    if (!core_->enter()) return;  // reconfiguring: pass through
    try {
      runEntered(state, ctx, L, R, n, p);
    } catch (...) {  // no allocation, lock or I/O here (Backend::markLost)
      p->markLost();
      std::memset(L, 0, sizeof(float) * static_cast<size_t>(n));
      std::memset(R, 0, sizeof(float) * static_cast<size_t>(n));
    }
    core_->leave();
  }
  void runEntered(const PluginState& state, const ProcessContext& ctx, float* L, float* R, int n, Backend* p) {
    core_->beginBlock(ctx);
    core_->sendParams(state, ctx);
    if (soundOff_) {
      soundOff_ = false;
      if (p->hasEventInput())
        for (int ch = 0; ch < 16; ++ch)
          for (uint8_t cc : {uint8_t{123}, uint8_t{120}}) {
            NoteEvent e;
            e.type = NoteEvent::Midi;
            e.channel = static_cast<int8_t>(ch);
            e.midi[0] = static_cast<uint8_t>(0xB0 | ch);
            e.midi[1] = cc;
            core_->queueEvent(e, 0);
          }
    }
    core_->run(n, L, R, io_.scL, io_.scR, L, R, false, nullptr, 0, 0);
  }

  std::unique_ptr<Core> core_;
  SideIo io_;
  bool soundOff_ = false;  // (audio thread) send All Sound Off with the next block
};

std::unique_ptr<Core> makeCore(const std::string& type) {
  auto cls = hostedClass(type);
  if (!cls) {
    setError("plugin not installed or not scanned: " + type);
    return nullptr;
  }
  if (pluginDisabled(type)) {  // K-473: turned off after a crash; the song keeps its settings
    setError(cls->name + ": turned off after a crash (Plugin Manager turns it back on)");
    return nullptr;
  }
  if (safemode::on()) {  // K-473 S5: known (no stand-in), kept as a placeholder, not loaded
    setError(cls->name + ": safe mode, plugins are off (restart normally to load it)");
    return nullptr;
  }
  // K-132: loading a plugin (adding or replacing one, a project opening) holds the interface up for
  // as long as the plugin takes: long work, not a freeze.
  crash::BusyScope busy("loading a plugin", 120);
  std::string err;
  const bool bridge32 = cls->needsBridge32;
  // K-437: a plugin kept off the internet always runs in the sandbox (runsInSandbox says so), whose
  // process restricts itself before it loads the plugin, or does not load it.
  const bool netBlock = blocksNetwork(type);
  const bool sandbox = bridge32 || runsInSandbox(type) || netBlock;
  std::string helperExe = childExecutable();
  if (bridge32) {
    helperExe = bridge32Executable(helperExe);
    std::error_code ec;
    if (helperExe.empty() || !std::filesystem::is_regular_file(std::filesystem::u8path(helperExe), ec)) {
      setError(cls->name + ": " + bridge32UnavailableError(helperExe));
      return nullptr;
    }
  }
  std::unique_ptr<Backend> b;
  if (sandbox) {
    b = createSandboxBackend(helperExe, cls->format, cls->bundle, cls->uid, &err, cls->name, netBlock);
  } else {
    crash::crumb("plugin load", cls->name.c_str());  // K-473: the last plugins loaded, in a report
    crash::notePluginBundle(cls->bundle, cls->type);  // K-473: its modules name it in a report
    crash::PluginScope scope(cls->type.c_str(), cls->name.c_str(), crash::PluginCall::Load, cls->ara);
    b = createBackend(cls->format, cls->bundle, cls->uid, &err);
  }
  if (!b) {
    setError(cls->name + ": " + err);
    return nullptr;
  }
  return std::make_unique<Core>(cls, std::move(b), sandbox, netBlock);
}

}  // namespace

std::unique_ptr<Generator> createHostedGenerator(const std::string& type) {
  std::unique_ptr<Generator> out;
  const bool worker = tRenderWorker;
  auto make = [&] {
    auto core = makeCore(type);
    if (!core) return;
    core->setRenderWorker(worker);
    out = std::make_unique<HostedGenerator>(std::move(core));
  };
  if (worker) callOnUiThread(make);
  else make();
  return out;
}

std::unique_ptr<Effect> createHostedEffect(const std::string& type) {
  std::unique_ptr<Effect> out;
  const bool worker = tRenderWorker;
  auto make = [&] {
    auto core = makeCore(type);
    if (!core) return;
    core->setRenderWorker(worker);
    out = std::make_unique<HostedEffect>(std::move(core));
  };
  if (worker) callOnUiThread(make);
  else make();
  return out;
}

int liveHostedInstances() { return gLiveCores.load(std::memory_order_relaxed); }

HostedInstance* hostedInstance(Generator* g) {
  auto* h = dynamic_cast<HostedGenerator*>(g);
  return h ? &h->core() : nullptr;
}

HostedInstance* hostedInstance(Effect* fx) {
  auto* h = dynamic_cast<HostedEffect*>(fx);
  return h ? &h->core() : nullptr;
}

// ---------------------------------------------------------------- scanning service

namespace {
using ScanClock = std::chrono::steady_clock;
constexpr double kScanTimeoutSeconds = 60;              // one entry; longer is a hung plugin (blacklisted)
// K-73: tests shorten it (GRIDLINE_SCAN_TIMEOUT, seconds).
double scanTimeout() {
  if (const char* e = std::getenv("GRIDLINE_SCAN_TIMEOUT"); e && *e) return std::clamp(std::atof(e), 0.5, 600.0);
  return kScanTimeoutSeconds;
}
constexpr auto kSaveEvery = std::chrono::seconds(2);    // K-71: the cache file is written at most this often during a scan

struct Service {
  // K-71: two locks. `lock` guards the status, the slots and the flags, and the cache against a
  // change while it is read; it is held only for short reads and changes, never across file I/O,
  // a stat or a child wait, so the interface's scanStatus() / cacheEntries() never wait long.
  // `writeLock` lets one writer at a time change the cache (scan threads, initHosting) and is held
  // while the cache is checked against the disk and saved. The cache changes only with both held.
  std::mutex lock;
  std::mutex writeLock;
  std::string cacheFile;
  ScanCache cache;
  bool dirty = false;                    // writeLock: changed since the last save
  ScanClock::time_point lastSave{};      // writeLock
  ScanClock::duration saveTook{};        // writeLock: how long the last save took (K-73)
  ScanStatus status;
  struct Slot {
    std::string entry;  // empty: idle
    ScanClock::time_point start{};
  };
  std::vector<Slot> slots;  // K-71: what each scanner child scans now
  std::thread worker;
  std::atomic<bool> cancel{false};  // J-103: quit: the running scan stops after killing its children
  std::atomic<bool> running{false};  // K-73: status.running, readable without `lock`
  bool closed = false;              // J-103: after shutdownScan() no scan starts any more
  bool pending = false;             // K-13: scan again when the running one is done (requestScan)
  std::string logFile;              // K-267: <config>/plugin-scan.log
};
Service& service() {
  static auto* s = new Service;  // never destroyed (shutdownScan() joins the worker before main returns)
  return *s;
}
// K-150: the interface's reads take `lock` through here, which keeps the longest wait for it.
std::atomic<int64_t> gReadLongestWaitNs{0};
std::unique_lock<std::mutex> lockForRead(Service& s) {
  std::unique_lock<std::mutex> g(s.lock, std::try_to_lock);
  if (g.owns_lock()) return g;
  const auto t0 = ScanClock::now();
  g.lock();
  const int64_t ns = std::chrono::duration_cast<std::chrono::nanoseconds>(ScanClock::now() - t0).count();
  int64_t prev = gReadLongestWaitNs.load();
  while (ns > prev && !gReadLongestWaitNs.compare_exchange_weak(prev, ns)) {
  }
  return g;
}
// A failed entry counts once; an entry that loaded counts its plugins that did not (K-180).
int failedOf(const ScanResult& e) { return e.ok ? static_cast<int>(e.failed.size()) : 1; }
int countFailed(const ScanCache& c) {
  int n = 0;
  for (const auto& e : c.entries()) n += failedOf(e);
  return n;
}
int countClasses() {
  std::lock_guard<std::mutex> g(gClassLock);
  return static_cast<int>(classMap().size());
}

// K-71: scanner children at once: a hung or slow plugin does not hold up the rest.
int scanJobs() {
  if (const char* e = std::getenv("GRIDLINE_SCAN_JOBS"); e && *e) return std::clamp(std::atoi(e), 1, 8);
  const int cores = static_cast<int>(std::thread::hardware_concurrency());
  return std::clamp(cores / 2, 2, 4);
}

// K-71: the worker's searches stop on quit and show the folder they are in.
DiscoveryScope searchScope(Service& sv) {
  return DiscoveryScope(&sv.cancel, [&sv](const std::string& folder) {
    std::lock_guard<std::mutex> g(sv.lock);
    sv.status.searching = folder;
  });
}

// Entries of every enabled format in its search folders (K-13: PluginFolders.h).
std::vector<std::pair<std::string, std::string>> discoverAll() {
  PluginPrefs prefs = pluginPrefs();
  std::vector<std::pair<std::string, std::string>> out;
  for (const Format& f : formats()) {
    if (prefs.disabledFormats.count(f.id)) continue;
    for (auto& e : discoverFormat(f, prefs)) out.push_back({f.id, e});
  }
  return out;
}

// Writes the cache file (writeLock held): when it changed, at most every kSaveEvery unless `now`.
// K-73: a big cache (thousands of plugins, tens of MB) takes a while to write, and every scanner
// child waits for writeLock meanwhile: saved at most once in eight times what the last save took.
void saveCache(Service& sv, bool now) {
  const auto every = std::max<ScanClock::duration>(kSaveEvery, 8 * sv.saveTook);
  if (!sv.dirty || (!now && ScanClock::now() - sv.lastSave < every)) return;
  const auto t0 = ScanClock::now();
  sv.cache.save();  // reads the cache: no other writer while writeLock is held
  sv.dirty = false;
  sv.lastSave = ScanClock::now();
  sv.saveTook = sv.lastSave - t0;
}

// K-71: the same classes as the cached result (a rescan of an unchanged plugin).
bool sameScan(const ScanResult& a, const ScanResult& b) {
  if (a.ok != b.ok || a.classes.size() != b.classes.size()) return false;
  Json ja = toJson(a), jb = toJson(b);
  ja.object.erase("mtime");
  jb.object.erase("mtime");
  return jsonStringify(ja, 0) == jsonStringify(jb, 0);
}

void finishEntry(Service& sv, ScanResult r) {
  std::lock_guard<std::mutex> w(sv.writeLock);
  // K-71: an unchanged plugin is registered already (the browser's plugin list only grows).
  ScanResult* old = sv.cache.slot(r.bundle, r.format);
  // GitHub #92: failed scans of the unchanged entry in a row (scanAgainLater).
  const bool failedNow = !r.ok || !r.failed.empty();
  r.failedScans = failedNow ? (old && old->mtime == r.mtime && (!old->ok || !old->failed.empty()) ? old->failedScans : 0) + 1 : 0;
  if (!failedNow) r.transient = false;
  // K-437: plugins never found on this computer before are kept off the internet when that is the
  // default (the known list outlives the cache, so a rebuilt cache does not make them new).
  if (r.ok) {
    std::vector<std::string> found;
    for (const ScannedClass& c : r.classes) found.push_back(r.format + ":" + c.uid);
    blockNewlyFound(found);
  }
  if (!old || !sameScan(*old, r)) registerScanResult(r);
  const int classes = countClasses();
  // K-150: the searches and counts over the cache (thousands of plugins) run before `lock` (the
  // cache changes only with writeLock held, so they stay true); under it the entry changes in
  // constant time, and the replaced result is freed after it. The less the scan holds `lock`, the
  // less a busy machine can stop it there while the interface waits.
  const int failed = countFailed(sv.cache) - (old ? failedOf(*old) : 0) + failedOf(r);
  {
    std::lock_guard<std::mutex> g(sv.lock);
    if (old) std::swap(*old, r);  // r: the replaced result
    else sv.cache.append(std::move(r));
    ++sv.status.cacheChanges;
    sv.status.classes = classes;
    sv.status.failed = failed;
    sv.status.generation = gGeneration.load();
    ++sv.status.done;
  }
  sv.dirty = true;
  saveCache(sv, false);
}

// K-437: a scan loads the plugin, so it is kept off the internet like the plugin: when one of the
// entry's plugins is blocked, or the entry is new (or only failed before) and new plugins are
// blocked by default. A plugin allowed until Gridline closes is scanned as allowed.
bool scanBlocksNetwork(Service& sv, const std::string& format, const std::string& entry) {
  std::vector<std::string> types;
  {
    std::lock_guard<std::mutex> w(sv.writeLock);
    if (const ScanResult* old = sv.cache.slot(entry, format))
      for (const ScannedClass& c : old->classes) types.push_back(format + ":" + c.uid);
  }
  if (types.empty()) return pluginPrefs().netBlockNew;
  for (const std::string& t : types)
    if (blocksNetwork(t)) return true;
  return false;
}

// K-267: crashes and timeouts are tried once more, alone, after the other entries (GRIDLINE_SCAN_RETRY=0:
// not; tests of many hung plugins).
bool scanRetries() {
  const char* e = std::getenv("GRIDLINE_SCAN_RETRY");
  return !(e && std::string(e) == "0");
}

// K-267: a failed entry (or an entry with plugins that did not load) goes to the scan log, whatever
// the debug log setting. The first one of a scan writes the scan's header line.
struct ScanLogRun {
  std::mutex lock;
  std::string file, header;
  bool headerWritten = false;
};
void logScan(ScanLogRun& run, const ScanResult& r, const ScanReport& rep, int attempt, bool retried) {
  const bool failed = !r.ok || !r.failed.empty();
  if (!failed || rep.outcome == ScanReport::Outcome::Cancelled || run.file.empty()) return;
  ScanLogEntry e;
  e.time = scanLogTime();
  e.format = r.format;
  e.entry = r.bundle;
  e.error = r.error.empty() && !r.failed.empty() ? "some of its plugins did not load" : r.error;
  e.report = rep;
  e.attempt = attempt;
  e.retried = retried;
  std::string text = formatScanLogEntry(e);
  if (r.ok)
    for (const auto& f : r.failed) text += "  plugin " + (f.name.empty() ? f.uid : f.name) + ": " + f.error + "\n";
  std::lock_guard<std::mutex> g(run.lock);
  if (!run.headerWritten) {
    text = run.header + text;
    run.headerWritten = true;
  }
  appendScanLog(run.file, text);
}

// GitHub #92: an entry's result that may pass on another try: it failed with an error, a crash or a
// timeout, or loaded with some of its plugins failing.
bool mayPassAgain(const ScanResult& r, const ScanReport& rep) {
  if (rep.outcome == ScanReport::Outcome::Cancelled) return false;
  return r.ok ? !r.failed.empty() : scanRetryable(rep);
}

// One pass over `todo`, `jobs` children at once (K-71). attempt 0: what may pass on another try
// (mayPassAgain) goes to `retry` (when given) instead of the cache, its result to `first`. The retry
// pass (attempt 1) keeps the first try's result when that one listed more plugins.
void scanPassOf(Service& sv, const std::string& exe, const std::vector<std::pair<std::string, std::string>>& todo, size_t jobs, int attempt,
                ScanLogRun& log, std::vector<size_t>* retry, std::map<size_t, ScanResult>* first = nullptr) {
  if (todo.empty()) return;
  jobs = std::max<size_t>(1, std::min(jobs, todo.size()));
  {
    std::lock_guard<std::mutex> g(sv.lock);
    sv.slots.assign(jobs, Service::Slot{});
  }
  std::mutex retryLock;
  std::atomic<size_t> next{0};
  auto run = [&](size_t slot) {
    for (;;) {
      if (sv.cancel.load()) return;  // J-103: quitting (the rest is scanned at the next start)
      const size_t i = next++;
      if (i >= todo.size()) return;
      const auto& [format, entry] = todo[i];
      {
        std::lock_guard<std::mutex> g(sv.lock);
        sv.slots[slot] = {entry, ScanClock::now()};
      }
      ScanResult r;
      ScanReport rep;
      const bool netBlock = scanBlocksNetwork(sv, format, entry);  // K-437
      try {
        r = scanIsolated(exe, format, entry, scanTimeout(), &sv.cancel, &rep, attempt, netBlock);
      } catch (const std::exception& e) {  // K-73: (a path the system cannot spell, no temp folder) one entry fails, not the app
        r = ScanResult{};
        r.format = format;
        r.bundle = entry;
        r.error = std::string("cannot be scanned: ") + e.what();
        rep = ScanReport{};
      }
      {
        std::lock_guard<std::mutex> g(sv.lock);
        sv.slots[slot] = {};
      }
      if (sv.cancel.load()) return;  // a cancelled scan is not a result: never cached
      r.transient = mayPassAgain(r, rep);  // GitHub #92
      const bool again = retry && r.transient;
      logScan(log, r, rep, attempt, again);
      if (again) {
        std::lock_guard<std::mutex> g(retryLock);
        retry->push_back(i);
        if (first) first->emplace(i, std::move(r));
        continue;
      }
      if (first) {  // the retry pass: `first` holds the first try's results by this pass's index
        std::lock_guard<std::mutex> g(retryLock);
        const auto it = first->find(i);
        if (it != first->end() && it->second.classes.size() > r.classes.size()) r = std::move(it->second);
      }
      finishEntry(sv, std::move(r));
    }
  };
  std::vector<std::thread> helpers;
  for (size_t s = 1; s < jobs; ++s) {
    try {
      helpers.emplace_back(run, s);
    } catch (const std::exception&) {
      break;  // no more threads: fewer children at once
    }
  }
  run(0);
  for (auto& t : helpers) t.join();
  std::lock_guard<std::mutex> g(sv.lock);
  sv.slots.clear();
}

// Scans the entries, a few at a time (K-71), each in its own child process. K-267: an entry that
// crashed or timed out is scanned once more after the others, alone and with longer timeouts: a
// plugin that fails only while others load at the same time (shared licence or content services),
// or that takes long the first time it starts, is not blacklisted for it; one slow plugin never
// holds up the rest, which finish first.
void scanEntries(Service& sv, const std::string& exe, const std::vector<std::pair<std::string, std::string>>& todo) {
  if (todo.empty()) return;
  const size_t jobs = std::min(static_cast<size_t>(scanJobs()), todo.size());
  ScanLogRun log;
  {
    std::lock_guard<std::mutex> g(sv.lock);
    log.file = sv.logFile;
  }
  log.header = scanLogHeader(scanLogTime(), static_cast<int>(todo.size()), static_cast<int>(jobs));
  std::vector<size_t> retry;
  std::map<size_t, ScanResult> firstTry;  // GitHub #92: by index in `todo`
  scanPassOf(sv, exe, todo, jobs, 0, log, scanRetries() ? &retry : nullptr, &firstTry);
  if (sv.cancel.load() || retry.empty()) return;
  std::sort(retry.begin(), retry.end());  // in the order they were found
  std::vector<std::pair<std::string, std::string>> again;
  std::map<size_t, ScanResult> firstByAgain;  // the first tries by index in `again`
  for (size_t k = 0; k < retry.size(); ++k) {
    again.push_back(todo[retry[k]]);
    if (auto it = firstTry.find(retry[k]); it != firstTry.end()) firstByAgain.emplace(k, std::move(it->second));
  }
  scanPassOf(sv, exe, again, 1, 1, log, nullptr, &firstByAgain);
}
}  // namespace

void initHosting(const std::string& configDir) {
  loadPluginPrefs(configDir);
  Service& s = service();
  ScanCache cache(configDir + "/plugin-cache.json");
  const bool loaded = cache.load();
  // Q-14: reflect the loaded cache's scanned state accurately (empty/missing cache -> not scanned yet).
  gCacheScanned.store(loaded && cache.scanned(), std::memory_order_relaxed);
  uint32_t bits = 0;
  if (loaded) {
    for (const auto& fmt : cache.scannedFormats()) bits |= formatBit(fmt);
    for (const auto& e : cache.entries())
      if (!e.format.empty()) bits |= formatBit(e.format);
  }
  gScannedFormatBits.store(bits, std::memory_order_relaxed);
  std::lock_guard<std::mutex> w(s.writeLock);
  std::vector<std::string> cached;  // K-437: known plugins for the first run with the known list
  for (const auto& e : cache.entries()) {
    if (findFormat(e.format)) registerScanResult(e);
    for (const ScannedClass& c : e.classes) cached.push_back(e.format + ":" + c.uid);
  }
  seedKnownPlugins(cached);
  const int classes = countClasses();
  std::lock_guard<std::mutex> g(s.lock);
  s.cacheFile = cache.file();
  s.logFile = (std::filesystem::u8path(configDir) / "plugin-scan.log").u8string();  // K-267
  s.cache = std::move(cache);
  ++s.status.cacheChanges;
  s.dirty = false;
  s.status.classes = classes;
  s.status.failed = countFailed(s.cache);
  s.status.generation = gGeneration.load();
}

namespace {
// One scan over the search folders: entries that are new or changed (every entry when forced)
// are scanned; entries no longer found leave the cache and the class list.
void scanPass(Service& sv, const std::string& exe, bool force) {
  std::vector<std::pair<std::string, std::string>> found;
  {
    DiscoveryScope scope = searchScope(sv);  // K-71: on this worker, never the interface's thread
    found = discoverAll();
  }
  if (sv.cancel.load()) return;  // a search cut short is not what the folders hold
  std::vector<std::pair<std::string, std::string>> todo;
  {
    std::lock_guard<std::mutex> w(sv.writeLock);  // K-71: the stats of stale() run without `lock`
    std::map<std::string, std::vector<std::string>> byFormat;
    for (const auto& [fid, e] : found) byFormat[fid].push_back(e);
    for (const Format& f : formats()) {
      const std::vector<std::string>& mine = byFormat[f.id];
      std::vector<std::string> due = force ? mine : sv.cache.stale(mine, f.id);
      // GitHub #92: an unchanged entry whose last scan failed in a way that may pass another time
      // is tried again (scanAgainLater), unless retries are off (tests of many broken plugins).
      if (!force && scanRetries()) {
        const std::set<std::string> found(mine.begin(), mine.end()), have(due.begin(), due.end());
        for (const ScanResult& c : sv.cache.entries())  // (one walk: a big collection has thousands)
          if (c.format == f.id && scanAgainLater(c) && found.count(c.bundle) && !have.count(c.bundle)) due.push_back(c.bundle);
      }
      for (auto& e : due) todo.push_back({f.id, e});
    }
    // Forget entries that were removed (or whose folder or format was switched off).
    const std::set<std::pair<std::string, std::string>> have(found.begin(), found.end());
    std::vector<std::pair<std::string, std::string>> gone;
    for (const auto& e : sv.cache.entries())
      if (!have.count({e.format, e.bundle})) gone.push_back({e.format, e.bundle});
    if (!gone.empty()) {
      {
        std::lock_guard<std::mutex> g(sv.lock);
        sv.cache.remove(gone);
        ++sv.status.cacheChanges;
      }
      unregisterEntries(std::set<std::pair<std::string, std::string>>(gone.begin(), gone.end()));
      sv.dirty = true;
    }
    const int classes = countClasses();
    std::lock_guard<std::mutex> g(sv.lock);
    sv.status.searching.clear();
    sv.status.done = 0;
    sv.status.total = static_cast<int>(todo.size());
    sv.status.classes = classes;
    sv.status.failed = countFailed(sv.cache);
    sv.status.generation = gGeneration.load();
  }
  scanEntries(sv, exe, todo);
  // Q-14: a completed scan pass records every enabled format as scanned (even when 0 plugins
  // were found) so subsequent opens report "not installed" instead of "not scanned yet".
  if (!sv.cancel.load()) {
    const PluginPrefs prefs = pluginPrefs();
    std::lock_guard<std::mutex> w(sv.writeLock);
    for (const Format& f : formats()) {
      if (prefs.disabledFormats.count(f.id)) continue;
      if (!sv.cache.formatScanned(f.id)) {
        sv.cache.markScanned(f.id);
        sv.dirty = true;
      }
      markFormatScannedAtomic(f.id);
    }
    if (!sv.cache.scanned()) {
      sv.cache.markScanned("");
      sv.dirty = true;
    }
    gCacheScanned.store(true, std::memory_order_relaxed);
  }
}
// K-13: a scan asked for while another ran (search folders changed): run it now.
bool takePending(Service& sv) {
  std::lock_guard<std::mutex> g2(sv.lock);
  const bool p = sv.pending && !sv.cancel.load();
  sv.pending = false;
  return p;
}
void endWorker(Service& sv) {
  {
    std::lock_guard<std::mutex> w(sv.writeLock);
    saveCache(sv, true);  // the end of a scan, or a cancel: what was scanned is kept
  }
  // The worker's last use of `lock`: a new scan joins it once `running` is false.
  std::lock_guard<std::mutex> g2(sv.lock);
  sv.status.searching.clear();
  sv.slots.clear();
  sv.status.running = false;
  sv.running = false;
  sv.status.generation = gGeneration.load();
}

// What a worker does: a pass over the search folders, given entries, or every entry found in
// some folders ({format or "*", folder}).
struct ScanJob {
  bool force = false;
  std::vector<std::pair<std::string, std::string>> entries, folders;
};
void runJob(Service& sv, const std::string& exe, const ScanJob& job) {
  if (!job.folders.empty()) {
    std::vector<std::pair<std::string, std::string>> entries;
    {
      DiscoveryScope scope = searchScope(sv);
      const PluginPrefs prefs = pluginPrefs();
      for (const auto& [format, folder] : job.folders)
        for (const Format& f : formats()) {
          if (format == "*" ? !folderSearchApplies(f.id) || prefs.disabledFormats.count(f.id) : format != f.id) continue;
          for (auto& e : f.discover({folder})) entries.push_back({f.id, std::move(e)});
        }
    }
    if (sv.cancel.load()) {
    } else if (entries.empty()) {
      scanPass(sv, exe, false);  // nothing (left) in it: a pass still drops what was found there before
    } else {
      {
        std::lock_guard<std::mutex> g(sv.lock);
        sv.status.searching.clear();
        sv.status.done = 0;
        sv.status.total = static_cast<int>(entries.size());
      }
      scanEntries(sv, exe, entries);
    }
  } else if (!job.entries.empty()) {
    scanEntries(sv, exe, job.entries);
  } else {
    scanPass(sv, exe, job.force);
  }
  while (takePending(sv)) scanPass(sv, exe, false);
  endWorker(sv);
}
void launch(const std::string& exe, ScanJob job) {
  Service& s = service();
  std::lock_guard<std::mutex> g(s.lock);
  if (s.closed || s.status.running || exe.empty()) return;
  if (s.worker.joinable()) s.worker.join();  // finished: past its last use of the lock (endWorker)
  s.status.running = true;
  s.running = true;
  s.status.done = 0;
  s.status.total = static_cast<int>(job.entries.size());
  s.status.searching.clear();
  s.pending = false;
  s.worker = std::thread([exe, job = std::move(job)]() { gl::threads::setName("gl-plug-job");
    try {
      runJob(service(), exe, job);
    } catch (const std::exception&) {  // K-73: a search the system cannot finish ends the scan, not the app
      endWorker(service());
    }
  });
}
}  // namespace

void startScan(const std::string& exe, bool force) {
  ScanJob job;
  job.force = force;
  launch(exe, std::move(job));
}

void requestScan(const std::string& exe) {
  Service& s = service();
  {
    std::lock_guard<std::mutex> g(s.lock);
    if (s.closed || exe.empty()) return;
    if (s.status.running) {
      s.pending = true;  // the running worker scans again when it is done
      return;
    }
  }
  startScan(exe, false);
}

void rescanEntry(const std::string& exe, const std::string& format, const std::string& entry) { rescanEntries(exe, {{format, entry}}); }

void rescanEntries(const std::string& exe, const std::vector<std::pair<std::string, std::string>>& entries) {
  if (entries.empty()) return;
  ScanJob job;
  job.entries = entries;
  launch(exe, std::move(job));
}

std::vector<std::pair<std::string, std::string>> discoverPluginEntries() { return discoverAll(); }

std::string scanLogFile() {
  Service& s = service();
  const auto g = lockForRead(s);
  return s.logFile;
}

void rescanFolder(const std::string& exe, const std::string& format, const std::string& folder) {
  if (format != "*" && (!findFormat(format) || !folderSearchApplies(format))) return;
  ScanJob job;
  job.folders = {{format, folder}};  // K-71: searched on the worker (a big folder takes a while)
  launch(exe, std::move(job));
}

uint64_t hostedClassesGeneration() { return gGeneration.load(); }
uint64_t latencyTailAsks() { return gLatencyTailAsks.load(std::memory_order_relaxed); }

bool scanRunning() { return service().running.load(); }

bool hasScannedPlugins() { return gCacheScanned.load(std::memory_order_relaxed); }

bool formatScanned(const std::string& format) {
  if (format.empty()) return hasScannedPlugins();
  return (gScannedFormatBits.load(std::memory_order_relaxed) & formatBit(format)) != 0;
}

MissingStatus missingStatus(const std::string& type) {
  std::string format, uid;
  if (!splitType(type, format, uid)) return MissingStatus::NotInstalled;
  if (xformat::installed(type)) return MissingStatus::Installed;
  if (!findFormat(format)) return MissingStatus::Unsupported;
  if (!formatEnabled(format)) return MissingStatus::FormatDisabled;
  if (scanRunning()) return MissingStatus::Scanning;
  if (!formatScanned(format)) return MissingStatus::NotScannedYet;
  return MissingStatus::NotInstalled;
}

void clearScanStateForTests() {
  gCacheScanned.store(false, std::memory_order_relaxed);
  gScannedFormatBits.store(0, std::memory_order_relaxed);
}

ScanStatus scanStatus() {
  Service& s = service();
  const auto now = ScanClock::now();
  const auto g = lockForRead(s);
  ScanStatus st = s.status;
  const Service::Slot* longest = nullptr;
  for (const auto& sl : s.slots) {
    if (sl.entry.empty()) continue;
    ++st.active;
    if (!longest || sl.start < longest->start) longest = &sl;
  }
  if (longest) {
    st.current = longest->entry;
    st.currentSeconds = std::chrono::duration<double>(now - longest->start).count();
  }
  return st;
}

std::string scanCurrentLabel(const ScanStatus& st) {
  if (st.current.empty()) return {};
  const size_t slash = st.current.find_last_of("/\\");  // the path's last part
  std::string out = slash == std::string::npos ? st.current : st.current.substr(slash + 1);
  if (st.currentSeconds >= 5) out += "  " + std::to_string(static_cast<int>(st.currentSeconds)) + " s";
  return out;
}

std::vector<std::pair<std::string, std::string>> blacklist() {
  Service& s = service();
  const auto g = lockForRead(s);  // K-192: the browser's tip reads it: its wait counts too
  std::vector<std::pair<std::string, std::string>> out;
  for (const auto& e : s.cache.entries())
    if (!e.ok) out.push_back({e.bundle, e.error});
  return out;
}

std::vector<CacheEntry> cacheEntries() {
  Service& s = service();
  const auto g = lockForRead(s);
  std::vector<CacheEntry> out;
  out.reserve(s.cache.entries().size());
  for (const auto& e : s.cache.entries()) {
    out.push_back({e.format, e.bundle, e.error, e.ok, static_cast<int>(e.classes.size()), {}});
    if (e.ok)  // K-180: the plugins of the entry that did not load, each on its own
      for (const auto& f : e.failed) out.push_back({e.format, e.bundle, f.error, false, 0, f.name.empty() ? f.uid : f.name});
  }
  return out;
}

double scanReadLongestWait(bool reset) {
  const int64_t ns = reset ? gReadLongestWaitNs.exchange(0) : gReadLongestWaitNs.load();
  return static_cast<double>(ns) * 1e-9;
}

void stopScan() {
  Service& s = service();
  std::thread t;
  {
    std::lock_guard<std::mutex> g(s.lock);
    t = std::move(s.worker);
  }
  if (t.joinable()) t.join();
}

void shutdownScan() {
  Service& s = service();
  {
    std::lock_guard<std::mutex> g(s.lock);
    s.closed = true;
  }
  s.cancel = true;
  stopScan();
}

}  // namespace gl::host
