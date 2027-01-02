// Gridline — minimal VST3 plugin used by the host tests (built in-tree as
// GridlineTest.vst3; never installed). Written against the SDK interface
// headers only. Two audio classes:
//   "Gridline Test Synth"  instrument, separate controller class, connection
//                          points + messages, note expression (tuning); a
//                          single sine voice started/stopped sample-accurately;
//                          MIDI mapping (pitch bend, CC 7), a program list
//                          (IUnitInfo) and a second output bus ("Sub", one
//                          octave lower); its own interface on macOS (a
//                          fixed 360 x 220 NSView).
//   "Gridline Test Gain"   effect, single component (processor = controller),
//                          sidechain bus, 32 samples reported latency; a "Linear"
//                          switch adds a second (48000 samples) the way a linear
//                          phase mode does, announced with restartComponent from
//                          the thread that switched it (GitHub #92); a state can
//                          ask for an infinite tail (a recorder's "keep running").
// K-506: GRIDLINE_TEST_VST3_GUI gives the gain an interface of its own on every system (it draws nothing
// and takes any window). GRIDLINE_TEST_PLUGIN_FAULT then names the host calls it makes the wrong way
// from that interface, from its state calls and (X11) from a run-loop timer: a comma list of ui-restart,
// ui-resize, ui-reenter, ui-edit, ui-dirty, ui-open, ui-menu, ui-keep-frame, or ui-all (see UiFaults).
// GRIDLINE_TEST_CHIP="<floor dBFS>:<busy microseconds per 256 frames>" makes the synth behave like a chip-level
// emulation (GitHub #66): a faint noise floor and a fixed cost in every block whatever it plays,
// and an infinite tail; "<floor>:<busy>:fx" does the same to the gain effect instead.
#include <algorithm>
#include <atomic>
#include <iterator>
#include <limits>
#include <chrono>
#include <cmath>
#include <cstdlib>
#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#endif
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/vst/ivstattributes.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivstcontextmenu.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivsthostapplication.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstnoteexpression.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/vst/ivstunits.h"
#include "pluginterfaces/vst/vstspeaker.h"
#include "../common/TestEnv.h"
#include "Probe.h"
#include "pluginterfaces/gui/iplugview.h"
#if defined(__APPLE__) || defined(GRIDLINE_TEST_X11_VIEW)
#include "../common/TestView.h"
#endif
#if defined(_WIN32)
#include <windows.h>
#endif

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace Steinberg {
DEF_CLASS_IID(IPlugView)
DEF_CLASS_IID(IPlugFrame)
namespace Linux {
DEF_CLASS_IID(IRunLoop)
DEF_CLASS_IID(ITimerHandler)
}  // namespace Linux
namespace Vst {
DEF_CLASS_IID(IComponent)
DEF_CLASS_IID(IAudioProcessor)
DEF_CLASS_IID(IEditController)
DEF_CLASS_IID(IConnectionPoint)
DEF_CLASS_IID(IMessage)
DEF_CLASS_IID(IAttributeList)
DEF_CLASS_IID(IHostApplication)
DEF_CLASS_IID(IComponentHandler)
DEF_CLASS_IID(IComponentHandler2)
DEF_CLASS_IID(IComponentHandler3)
DEF_CLASS_IID(IContextMenu)
DEF_CLASS_IID(INoteExpressionController)
DEF_CLASS_IID(IParamValueQueue)
DEF_CLASS_IID(IParameterChanges)
DEF_CLASS_IID(IEventList)
DEF_CLASS_IID(IMidiMapping)
DEF_CLASS_IID(IUnitInfo)
}  // namespace Vst
}  // namespace Steinberg

namespace {

GridlineVst3Probe gProbe;

// GitHub #66: a chip emulator's idle behaviour (see the header). Read when an instance is made.
struct Chip {
  bool on = false;
  float floor = 0;    // peak of the noise floor (linear)
  double busyUs = 0;  // processor time each block costs
  uint32_t rng = 0x1234567u;
  explicit Chip(bool forEffect) {
    const char* e = testEnv("GRIDLINE_TEST_CHIP");
    double db = 0, us = 0;
    char kind[8] = {};
    if (!e) return;
    const int got = std::sscanf(e, "%lf:%lf:%7s", &db, &us, kind);
    if (got < 2 || (got == 3 && std::strcmp(kind, "fx") == 0) != forEffect) return;
    on = true;
    floor = db <= -400 ? 0.f : static_cast<float>(std::pow(10.0, db / 20.0));
    busyUs = us;
  }
  // Adds the floor (an offset with noise on it, never above `floor`) and spends the block's cost.
  void block(float* L, float* R, int32 n) {
    for (int32 i = 0; i < n; ++i) {
      rng = rng * 1664525u + 1013904223u;
      const float x = floor * (0.5f + 0.5f * static_cast<float>(rng >> 8) / 16777216.0f);
      L[i] += x;
      R[i] -= x;
    }
    if (busyUs <= 0 || n <= 0) return;  // (busyUs per 256 frames: an emulation costs by the sample)
    const auto until = std::chrono::steady_clock::now() + std::chrono::nanoseconds(static_cast<int64_t>(busyUs * 1000.0 * n / 256.0));
    volatile double sink = 0;
    while (std::chrono::steady_clock::now() < until) sink = sink + 1.0;
  }
};

void noteContext(const ProcessData& d) {
  gProbe.hadContext = d.processContext != nullptr;
  if (d.processContext) gProbe.context = *d.processContext;
  gProbe.processMode = d.processMode;
  ++gProbe.blocks;
}

const FUID kSynthUid(0x47524944, 0x4C494E45, 0x54535931, 0x00000001);
const FUID kSynthCtrlUid(0x47524944, 0x4C494E45, 0x54535931, 0x00000002);
const FUID kGainUid(0x47524944, 0x4C494E45, 0x54535931, 0x00000003);

enum SynthParam : ParamID { kGain = 0, kWave = 1, kPing = 2, kMode = 3, kPreset = 4, kPoke = 5, kBend = 6, kProgram = 7 };
// Programs: gain per program.
const double kProgramGain[3] = {0.25, 0.5, 1.0};
const char* const kProgramNames[3] = {"Quiet", "Normal", "Loud"};
enum GainParam : ParamID { kFxGain = 10, kFxSide = 11, kFxBypass = 12, kFxLinear = 13, kFxClick = 14, kFxUiPoke = 15 };
// GitHub #92: the latency the gain's Linear switch adds (one second at 48 kHz).
constexpr int32 kLinearLatency = 48000;

bool same(const TUID a, const FUID& b) { return std::memcmp(a, b.toTUID(), sizeof(TUID)) == 0; }

template <class T>
bool readValue(IBStream* s, T& v) {
  int32 got = 0;
  return s && s->read(&v, sizeof v, &got) == kResultOk && got == static_cast<int32>(sizeof v);
}
template <class T>
void writeValue(IBStream* s, T v) {
  s->write(&v, sizeof v, nullptr);
}
void setString(String128 dst, const char* src) {
  size_t i = 0;
  for (; src[i] && i < 127; ++i) dst[i] = static_cast<TChar>(src[i]);
  dst[i] = 0;
}
void setText(String128 dst, const char* fmt, double v) {
  char buf[64];
  std::snprintf(buf, sizeof buf, fmt, v);
  setString(dst, buf);
}

// Reference counting shared by every class below.
class RefCounted {
 public:
  virtual ~RefCounted() = default;

 protected:
  uint32 add() { return ++refs_; }
  uint32 rel() {
    uint32 r = --refs_;
    if (r == 0) delete this;
    return r;
  }

 private:
  std::atomic<uint32> refs_{1};
};

#define TEST_REFCOUNT                                      \
  uint32 PLUGIN_API addRef() override { return add(); }   \
  uint32 PLUGIN_API release() override { return rel(); }

#define TEST_QI(I)                       \
  if (same(iid, I::iid)) {               \
    *obj = static_cast<I*>(this);        \
    addRef();                            \
    return kResultOk;                    \
  }

// --------------------------------------------------------------- interface

#if defined(__APPLE__) || defined(GRIDLINE_TEST_X11_VIEW)
#if defined(__APPLE__)
const FIDString kViewType = kPlatformTypeNSView;
bool ownGui() { return true; }
#else
const FIDString kViewType = kPlatformTypeX11EmbedWindowID;
bool ownGui() { return testEnv("GRIDLINE_TEST_X11_GUI") != nullptr; }
#endif
// The synth's own interface: a fixed 360 x 220 view (macOS; Linux with GRIDLINE_TEST_X11_GUI set).
class TestView final : public RefCounted, public IPlugView {
 public:
  ~TestView() override { removed(); }
  TEST_REFCOUNT
  tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
    TEST_QI(IPlugView)
    if (same(iid, FUnknown::iid)) {
      *obj = static_cast<IPlugView*>(this);
      addRef();
      return kResultOk;
    }
    *obj = nullptr;
    return kNoInterface;
  }
  tresult PLUGIN_API isPlatformTypeSupported(FIDString type) override {
    return type && std::strcmp(type, kViewType) == 0 ? kResultTrue : kResultFalse;
  }
  tresult PLUGIN_API attached(void* parent, FIDString type) override {
    if (isPlatformTypeSupported(type) != kResultTrue || view_) return kResultFalse;
    view_ = gridlineTestViewAttach(parent, kW, kH, "VST3 test interface", 0.55f, 0.24f, 0.62f);
    if (!view_) return kResultFalse;
    ++gProbe.views;
    return kResultOk;
  }
  tresult PLUGIN_API removed() override {
    if (view_) {
      gridlineTestViewRemove(view_);
      view_ = nullptr;
      --gProbe.views;
    }
    return kResultOk;
  }
  tresult PLUGIN_API onWheel(float) override { return kResultFalse; }
  tresult PLUGIN_API onKeyDown(char16, int16, int16) override { return kResultFalse; }
  tresult PLUGIN_API onKeyUp(char16, int16, int16) override { return kResultFalse; }
  tresult PLUGIN_API getSize(ViewRect* r) override {
    if (!r) return kInvalidArgument;
    *r = ViewRect(0, 0, kW, kH);
    return kResultOk;
  }
  tresult PLUGIN_API onSize(ViewRect*) override { return kResultOk; }
  tresult PLUGIN_API onFocus(TBool) override { return kResultOk; }
  tresult PLUGIN_API setFrame(IPlugFrame*) override { return kResultOk; }
  tresult PLUGIN_API canResize() override { return kResultFalse; }
  tresult PLUGIN_API checkSizeConstraint(ViewRect* r) override {
    if (!r) return kInvalidArgument;
    *r = ViewRect(0, 0, kW, kH);
    return kResultOk;
  }

 private:
  static constexpr int kW = 360, kH = 220;
  void* view_ = nullptr;
};
#endif

// --------------------------------------------------------------- K-506: an interface that misbehaves

bool vst3GuiWanted() {
  return testEnv("GRIDLINE_TEST_VST3_GUI") != nullptr;
}
// What GRIDLINE_TEST_PLUGIN_FAULT asks of the gain's interface (read at each call: a test may change it).
struct UiFaults {
  bool restart = false;   // restartComponent with every flag, alone and all together
  bool resize = false;    // resizeView with sizes no window can have (0, negative, inverted, 100000)
  bool reenter = false;   // resizeView from inside onSize and checkSizeConstraint (bounded at kMaxDepth)
  bool edit = false;      // performEdit outside beginEdit/endEdit, unknown ids, NaN/inf/out of range, endEdit twice
  bool dirty = false;     // setDirty on and off
  bool open = false;      // requestOpenEditor, group edits never opened / never closed
  bool menu = false;      // IComponentHandler3: a context menu made and used
  bool keepFrame = false; // keeps the IPlugFrame after the host takes it back; kFxUiPoke resizes through it
  bool any() const { return restart || resize || reenter || edit || dirty || open || menu || keepFrame; }
};
UiFaults uiFaults() {
  UiFaults f;
  const char* e = testEnv("GRIDLINE_TEST_PLUGIN_FAULT");
  if (!e) return f;
  auto has = [e](const char* w) {
    const size_t n = std::strlen(w);
    for (const char* p = e; (p = std::strstr(p, w)) != nullptr; p += n)
      if ((p == e || p[-1] == ',') && (p[n] == 0 || p[n] == ',')) return true;
    return false;
  };
  const bool all = has("ui-all");
  f.restart = all || has("ui-restart");
  f.resize = all || has("ui-resize");
  f.reenter = all || has("ui-reenter");
  f.edit = all || has("ui-edit");
  f.dirty = all || has("ui-dirty");
  f.open = all || has("ui-open");
  f.menu = all || has("ui-menu");
  f.keepFrame = all || has("ui-keep-frame");
  return f;
}

class FaultView;
// The gain: the calls each place of its interface makes (FaultView calls back).
struct UiFaultOwner {
  virtual void uiCalls(const char* where, FaultView* view) = 0;

 protected:
  ~UiFaultOwner() = default;
};

class FaultView final : public RefCounted, public IPlugView, public Linux::ITimerHandler {
 public:
  static constexpr int kMaxDepth = 16;  // the plugin's own limit on nested size calls (a host that recurses stops here)
  explicit FaultView(UiFaultOwner* owner) : owner_(owner) {}
  ~FaultView() override {
    if (frame_) frame_->release();
    if (kept_) kept_->release();
  }
  TEST_REFCOUNT
  tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
    TEST_QI(IPlugView)
    TEST_QI(Linux::ITimerHandler)
    if (same(iid, FUnknown::iid)) {
      *obj = static_cast<IPlugView*>(this);
      addRef();
      return kResultOk;
    }
    *obj = nullptr;
    return kNoInterface;
  }
  tresult PLUGIN_API isPlatformTypeSupported(FIDString type) override { return type ? kResultTrue : kResultFalse; }
  tresult PLUGIN_API attached(void* parent, FIDString type) override {
    if (!parent || !type || attached_) return kResultFalse;
    attached_ = true;
    ++gProbe.views;
    startTimer();
    owner_->uiCalls("attached", this);
    return kResultOk;
  }
  tresult PLUGIN_API removed() override {
    if (!attached_) return kResultOk;
    owner_->uiCalls("removed", this);
    stopTimer();
    attached_ = false;
    --gProbe.views;
    return kResultOk;
  }
  tresult PLUGIN_API onWheel(float) override { return kResultFalse; }
  tresult PLUGIN_API onKeyDown(char16, int16, int16) override { return kResultFalse; }
  tresult PLUGIN_API onKeyUp(char16, int16, int16) override { return kResultFalse; }
  tresult PLUGIN_API getSize(ViewRect* r) override {
    if (!r) return kInvalidArgument;
    *r = ViewRect(0, 0, w_, h_);
    return kResultOk;
  }
  tresult PLUGIN_API onSize(ViewRect* r) override {
    if (!r) return kInvalidArgument;
    Nest nest(*this);
    w_ = r->getWidth(), h_ = r->getHeight();
    gProbe.uiLastW = w_, gProbe.uiLastH = h_;
    owner_->uiCalls("onSize", this);
    if (uiFaults().reenter) askSize(w_ + 10, h_ + 10);  // from inside the host's onSize: a new size, every time
    return kResultOk;
  }
  tresult PLUGIN_API onFocus(TBool) override { return kResultOk; }
  tresult PLUGIN_API setFrame(IPlugFrame* f) override {
    if (f) f->addRef();
    if (frame_ && !f && uiFaults().keepFrame) {  // the host takes it back: kept anyway
      if (kept_) kept_->release();
      kept_ = frame_;
    } else if (frame_) {
      frame_->release();
    }
    frame_ = f;
    return kResultOk;
  }
  tresult PLUGIN_API canResize() override { return kResultTrue; }
  tresult PLUGIN_API checkSizeConstraint(ViewRect* r) override {
    if (!r) return kInvalidArgument;
    Nest nest(*this);
    const int32 w = std::clamp<int32>(r->getWidth(), 200, 1000), h = std::clamp<int32>(r->getHeight(), 100, 800);
    if (uiFaults().reenter) askSize(w + 10, h + 10);  // from inside the host's size check
    *r = ViewRect(r->left, r->top, r->left + w, r->top + h);
    return kResultOk;
  }
  void PLUGIN_API onTimer() override { owner_->uiCalls("timer", this); }

  IPlugFrame* frame() const { return frame_; }
  bool isAttached() const { return attached_; }
  // A size asked for from wherever the plugin is (its result: the host's answer).
  tresult askSize(int32 w, int32 h) {
    if (!frame_ || depth_ >= kMaxDepth) return kResultFalse;
    ViewRect r(0, 0, w, h);
    return frame_->resizeView(this, &r);
  }
  tresult askSizeRect(const ViewRect& rect) {
    if (!frame_ || depth_ >= kMaxDepth) return kResultFalse;
    ViewRect r = rect;
    const tresult res = frame_->resizeView(this, &r);
    if (testEnv("GRIDLINE_TEST_LOG_GUI"))  // (as the CLAP gain's "testgui" lines)
      std::fprintf(stderr, "testgui vst3 resizeView %dx%d -> %d\n", static_cast<int>(rect.getWidth()), static_cast<int>(rect.getHeight()), static_cast<int>(res));
    return res;
  }
  // ui-keep-frame: a resize through the frame the host took back (its window may be long gone).
  void lateResize() {
    if (!kept_) return;
    ViewRect r(0, 0, 400, 300);
    gProbe.uiLateResize = kept_->resizeView(this, &r);
    ++gProbe.uiLateResizes;
  }

 private:
  struct Nest {  // onSize / checkSizeConstraint nesting (the host calling them again from inside)
    FaultView& v;
    explicit Nest(FaultView& view) : v(view) {
      ++v.depth_;
      gProbe.uiSizeDepthMax = std::max(gProbe.uiSizeDepthMax, v.depth_);
    }
    ~Nest() { --v.depth_; }
  };
  void startTimer() {
#if !defined(__APPLE__) && !defined(_WIN32)
    if (!frame_ || runLoop_ || !uiFaults().any()) return;
    void* rl = nullptr;
    if (frame_->queryInterface(Linux::IRunLoop::iid, &rl) == kResultOk && rl) {
      runLoop_ = static_cast<Linux::IRunLoop*>(rl);
      runLoop_->registerTimer(this, 50);
    }
#endif
  }
  void stopTimer() {
    if (!runLoop_) return;
    runLoop_->unregisterTimer(this);
    runLoop_->release();
    runLoop_ = nullptr;
  }
  UiFaultOwner* owner_;
  IPlugFrame* frame_ = nullptr;
  IPlugFrame* kept_ = nullptr;
  Linux::IRunLoop* runLoop_ = nullptr;
  int32 w_ = 320, h_ = 200;
  int depth_ = 0;
  bool attached_ = false;
};

// --------------------------------------------------------------- synth processor

class SynthProcessor final : public RefCounted, public IComponent, public IAudioProcessor, public IConnectionPoint {
 public:
  TEST_REFCOUNT
  tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
    TEST_QI(IComponent)
    TEST_QI(IAudioProcessor)
    TEST_QI(IConnectionPoint)
    if (same(iid, IPluginBase::iid)) {
      *obj = static_cast<IPluginBase*>(static_cast<IComponent*>(this));
      addRef();
      return kResultOk;
    }
    if (same(iid, FUnknown::iid)) {
      *obj = static_cast<FUnknown*>(static_cast<IComponent*>(this));
      addRef();
      return kResultOk;
    }
    *obj = nullptr;
    return kNoInterface;
  }
  // IPluginBase
  tresult PLUGIN_API initialize(FUnknown* context) override {
    host_ = context;
    return kResultOk;
  }
  tresult PLUGIN_API terminate() override {
    host_ = nullptr;
    return kResultOk;
  }
  // IComponent
  tresult PLUGIN_API getControllerClassId(TUID classId) override {
    std::memcpy(classId, kSynthCtrlUid.toTUID(), sizeof(TUID));
    return kResultOk;
  }
  tresult PLUGIN_API setIoMode(IoMode) override { return kResultOk; }
  int32 PLUGIN_API getBusCount(MediaType type, BusDirection dir) override {
    if (type == kAudio && dir == kOutput) return 2;
    if (type == kEvent && dir == kInput) return 1;
    return 0;
  }
  tresult PLUGIN_API getBusInfo(MediaType type, BusDirection dir, int32 index, BusInfo& bus) override {
    if (index < 0 || index >= getBusCount(type, dir)) return kInvalidArgument;
    bus.mediaType = type;
    bus.direction = dir;
    bus.channelCount = type == kAudio ? 2 : 16;
    setString(bus.name, type == kAudio ? (index == 0 ? "Out" : "Sub") : "Notes");
    bus.busType = index == 0 ? kMain : kAux;
    bus.flags = index == 0 ? BusInfo::kDefaultActive : 0;
    return kResultOk;
  }
  tresult PLUGIN_API getRoutingInfo(RoutingInfo&, RoutingInfo&) override { return kNotImplemented; }
  tresult PLUGIN_API activateBus(MediaType, BusDirection, int32, TBool) override { return kResultOk; }
  tresult PLUGIN_API setActive(TBool state) override {
    if (!state && testEnv("GRIDLINE_TEST_THROW_ON_CLOSE")) throw std::runtime_error("write: Broken pipe");
    active_ = state;
    return kResultOk;
  }
  tresult PLUGIN_API setState(IBStream* s) override {
    double g, w, m;
    int32 n;
    if (!readValue(s, g) || !readValue(s, w) || !readValue(s, n) || !readValue(s, m)) return kResultFalse;
    gain_ = g;
    wave_ = w;
    notesPlayed_ = n;
    mode_ = m;
    // GitHub #92: an optional fifth value, a latency (samples) the synth reports from then on (a
    // lookahead setting) without announcing it: the processor has no component handler.
    double la = 0;
    lookahead_ = readValue(s, la) ? std::clamp(la, 0.0, 1048576.0) : 0.0;
    return kResultOk;
  }
  tresult PLUGIN_API getState(IBStream* s) override {
    if (!s) return kInvalidArgument;
    writeValue(s, gain_);
    writeValue(s, wave_);
    writeValue(s, notesPlayed_);
    writeValue(s, mode_);
    if (lookahead_ > 0) writeValue(s, lookahead_);
    return kResultOk;
  }
  // IAudioProcessor
  tresult PLUGIN_API setBusArrangements(SpeakerArrangement*, int32 numIns, SpeakerArrangement* outputs, int32 numOuts) override {
    return numIns == 0 && numOuts >= 1 && outputs[0] == SpeakerArr::kStereo ? kResultTrue : kResultFalse;
  }
  tresult PLUGIN_API getBusArrangement(BusDirection dir, int32 index, SpeakerArrangement& arr) override {
    if (dir != kOutput || index < 0 || index > 1) return kInvalidArgument;
    arr = SpeakerArr::kStereo;
    return kResultOk;
  }
  tresult PLUGIN_API canProcessSampleSize(int32 s) override { return s == kSample32 ? kResultTrue : kResultFalse; }
  uint32 PLUGIN_API getLatencySamples() override { return static_cast<uint32>(lookahead_); }
  tresult PLUGIN_API setupProcessing(ProcessSetup& setup) override {
    sr_ = setup.sampleRate;
    return kResultOk;
  }
  tresult PLUGIN_API setProcessing(TBool) override { return kResultOk; }
  uint32 PLUGIN_API getTailSamples() override { return chip_.on ? kInfiniteTail : 0; }
  tresult PLUGIN_API process(ProcessData& d) override {
    noteContext(d);
    const bool ramps = testEnv("GRIDLINE_TEST_VST3_RAMP") != nullptr;  // (as the gain's below)
    IParamValueQueue* gq = nullptr;
    int32 gi = 0, rampAt = -1;
    double rampFrom = gain_;
    if (IParameterChanges* pc = d.inputParameterChanges)
      for (int32 i = 0; i < pc->getParameterCount(); ++i) {
        IParamValueQueue* q = pc->getParameterData(i);
        int32 off;
        ParamValue v;
        if (!q || q->getPointCount() <= 0 || q->getPoint(q->getPointCount() - 1, off, v) != kResultOk) continue;
        if (q->getParameterId() == kGain && ramps) gq = q;
        else if (q->getParameterId() == kGain) gain_ = v;
        if (q->getParameterId() == kWave) wave_ = v;
        if (q->getParameterId() == kMode) mode_ = v;
        if (q->getParameterId() == kBend) midiBend_ = (v - 0.5) * 4.0;  // +-2 semitones
        if (q->getParameterId() == kProgram) gain_ = kProgramGain[v >= 0.75 ? 2 : v >= 0.25 ? 1 : 0];
      }
    if (d.numOutputs < 1 || d.outputs[0].numChannels < 2) return kResultOk;
    float* L = d.outputs[0].channelBuffers32[0];
    float* R = d.outputs[0].channelBuffers32[1];
    float* SL = d.numOutputs > 1 && d.outputs[1].numChannels >= 2 ? d.outputs[1].channelBuffers32[0] : nullptr;
    float* SR = SL ? d.outputs[1].channelBuffers32[1] : nullptr;
    IEventList* ev = d.inputEvents;
    int32 evCount = ev ? ev->getEventCount() : 0, ei = 0;
    Event e{};
    for (int32 i = 0; i < d.numSamples; ++i) {
      while (ei < evCount && ev->getEvent(ei, e) == kResultOk && e.sampleOffset <= i) {
        ++ei;
        if (e.type == Event::kNoteOnEvent) {
          gProbe.notes.add(true, e.noteOn.pitch, e.noteOn.noteId, e.sampleOffset);
          noteId_ = e.noteOn.noteId;
          pitch_ = e.noteOn.pitch + e.noteOn.tuning / 100.0;
          bend_ = 0;
          amp_ = e.noteOn.velocity;
          noteVol_ = 1;
          phase_ = 0;
          ++notesPlayed_;
        } else if (e.type == Event::kNoteOffEvent) {
          gProbe.notes.add(false, e.noteOff.pitch, e.noteOff.noteId, e.sampleOffset);
          if (e.noteOff.noteId == noteId_ || e.noteOff.noteId == -1) amp_ = 0;
        } else if (e.type == Event::kNoteExpressionValueEvent && e.noteExpressionValue.typeId == kTuningTypeID &&
                   e.noteExpressionValue.noteId == noteId_) {
          bend_ = 240.0 * (e.noteExpressionValue.value - 0.5);
        } else if (e.type == Event::kNoteExpressionValueEvent && e.noteExpressionValue.typeId == kVolumeTypeID &&
                   e.noteExpressionValue.noteId == noteId_) {
          noteVol_ = 4.0 * e.noteExpressionValue.value;  // GitHub #87: 0.25 = unity, 1 = +12 dB
        }
      }
      if (gq) {
        int32 off = 0;
        ParamValue v = 0;
        while (gi < gq->getPointCount() && gq->getPoint(gi, off, v) == kResultOk && off <= i) rampAt = off, rampFrom = gain_ = v, ++gi;
        if (gi < gq->getPointCount()) gain_ = rampFrom + (v - rampFrom) * (i - rampAt) / static_cast<double>(off - rampAt);
      }
      float s = 0, sub = 0;
      if (amp_ > 0) {
        double f = 440.0 * std::pow(2.0, (pitch_ + bend_ + midiBend_ - 69.0) / 12.0);
        phase_ += f / sr_;
        phase_ -= std::floor(phase_);
        subPhase_ += 0.5 * f / sr_;
        subPhase_ -= std::floor(subPhase_);
        double x = std::sin(2.0 * M_PI * phase_);
        if (wave_ >= 0.5) x = x >= 0 ? 1.0 : -1.0;
        s = static_cast<float>(x * amp_ * gain_ * noteVol_);
        sub = static_cast<float>(std::sin(2.0 * M_PI * subPhase_) * amp_ * gain_ * noteVol_);
      }
      L[i] = R[i] = s;
      if (SL) SL[i] = SR[i] = sub;
    }
    if (chip_.on) chip_.block(L, R, d.numSamples);
    gProbe.notes.frames += d.numSamples;
    return kResultOk;
  }
  // IConnectionPoint: greets the controller with a message on connect.
  tresult PLUGIN_API connect(IConnectionPoint* other) override {
    peer_ = other;
    IHostApplication* app = nullptr;
    if (host_ && host_->queryInterface(IHostApplication::iid.toTUID(), reinterpret_cast<void**>(&app)) == kResultOk && app) {
      void* obj = nullptr;
      TUID cid, iid;
      std::memcpy(cid, IMessage::iid.toTUID(), sizeof cid);
      std::memcpy(iid, IMessage::iid.toTUID(), sizeof iid);
      if (app->createInstance(cid, iid, &obj) == kResultOk && obj) {
        auto* m = static_cast<IMessage*>(obj);
        m->setMessageID("Ping");
        m->getAttributes()->setInt("value", 42);
        other->notify(m);
        m->release();
      }
      app->release();
    }
    return kResultOk;
  }
  tresult PLUGIN_API disconnect(IConnectionPoint*) override {
    peer_ = nullptr;
    return kResultOk;
  }
  tresult PLUGIN_API notify(IMessage*) override { return kResultOk; }

 private:
  FUnknown* host_ = nullptr;
  IConnectionPoint* peer_ = nullptr;
  bool active_ = false;
  double sr_ = 44100, gain_ = 0.5, wave_ = 0, mode_ = 0;
  double lookahead_ = 0;  // GitHub #92 (see setState)
  int32 notesPlayed_ = 0;
  int32 noteId_ = -1;
  double pitch_ = 60, bend_ = 0, midiBend_ = 0, amp_ = 0, phase_ = 0, subPhase_ = 0, noteVol_ = 1;
  Chip chip_{false};
};

// --------------------------------------------------------------- synth controller

class SynthController final : public RefCounted,
                              public IEditController,
                              public IConnectionPoint,
                              public INoteExpressionController,
                              public IMidiMapping,
                              public IUnitInfo {
 public:
  TEST_REFCOUNT
  ~SynthController() override {
    if (handler_) handler_->release();
  }
  tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
    TEST_QI(IEditController)
    TEST_QI(IConnectionPoint)
    TEST_QI(INoteExpressionController)
    TEST_QI(IMidiMapping)
    TEST_QI(IUnitInfo)
    if (same(iid, IPluginBase::iid) || same(iid, FUnknown::iid)) {
      *obj = static_cast<IPluginBase*>(static_cast<IEditController*>(this));
      addRef();
      return kResultOk;
    }
    *obj = nullptr;
    return kNoInterface;
  }
  tresult PLUGIN_API initialize(FUnknown*) override { return kResultOk; }
  tresult PLUGIN_API terminate() override { return kResultOk; }
  tresult PLUGIN_API setComponentState(IBStream* s) override {
    double g, w, m;
    int32 n;
    if (!readValue(s, g) || !readValue(s, w) || !readValue(s, n) || !readValue(s, m)) return kResultFalse;
    v_[kGain] = g;
    v_[kWave] = w;
    v_[kMode] = m;
    return kResultOk;
  }
  tresult PLUGIN_API setState(IBStream* s) override {
    int32 z;
    if (!readValue(s, z)) return kResultFalse;
    zoom_ = z;
    return kResultOk;
  }
  tresult PLUGIN_API getState(IBStream* s) override {
    writeValue(s, zoom_);
    return kResultOk;
  }
  int32 PLUGIN_API getParameterCount() override { return 7; }
  tresult PLUGIN_API getParameterInfo(int32 index, ParameterInfo& info) override {
    static const ParamID ids[] = {kGain, kWave, kPing, kMode, kPoke, kBend, kProgram};
    if (index < 0 || index >= 7) return kInvalidArgument;
    info = ParameterInfo{};
    info.id = ids[index];
    info.flags = ParameterInfo::kCanAutomate;
    switch (info.id) {
      case kGain:
        setString(info.title, "Gain");
        setString(info.units, "x");
        info.defaultNormalizedValue = 0.5;
        break;
      case kWave:
        setString(info.title, "Square");
        info.stepCount = 1;
        break;
      case kPing:
        setString(info.title, "Ping");
        info.flags = ParameterInfo::kIsReadOnly;
        break;
      case kMode:
        setString(info.title, "Mode");
        info.stepCount = 2;
        info.flags |= ParameterInfo::kIsList;
        break;
      case kPoke:
        setString(info.title, "Poke");
        info.flags = ParameterInfo::kIsHidden;
        break;
      case kBend:  // driven by MIDI pitch bend (IMidiMapping)
        setString(info.title, "Bend");
        info.flags = ParameterInfo::kIsHidden;
        info.defaultNormalizedValue = 0.5;
        break;
      case kProgram:
        setString(info.title, "Program");
        info.stepCount = 2;
        info.flags = ParameterInfo::kIsProgramChange | ParameterInfo::kIsList | ParameterInfo::kIsHidden;
        info.unitId = kRootUnitId;
        break;
      default:
        break;
    }
    return kResultOk;
  }
  tresult PLUGIN_API getParamStringByValue(ParamID id, ParamValue v, String128 s) override {
    if (id == kWave) {
      setString(s, v >= 0.5 ? "Square" : "Sine");
    } else if (id == kMode) {
      static const char* names[] = {"Soft", "Hard", "Fold"};
      setString(s, names[static_cast<int>(std::lround(v * 2))]);
    } else {
      setText(s, "%.2f", v * (id == kGain ? 1.0 : 100.0));
    }
    return kResultOk;
  }
  tresult PLUGIN_API getParamValueByString(ParamID, TChar*, ParamValue&) override { return kNotImplemented; }
  ParamValue PLUGIN_API normalizedParamToPlain(ParamID, ParamValue v) override { return v; }
  ParamValue PLUGIN_API plainParamToNormalized(ParamID, ParamValue v) override { return v; }
  ParamValue PLUGIN_API getParamNormalized(ParamID id) override { return id < 8 ? v_[id] : 0.0; }
  tresult PLUGIN_API setParamNormalized(ParamID id, ParamValue v) override {
    if (id >= 8) return kInvalidArgument;
    v_[id] = v;
    if (id == kProgram) v_[kGain] = kProgramGain[v >= 0.75 ? 2 : v >= 0.25 ? 1 : 0];
    if (id == kPreset && handler_) {  // test hook: a preset picked in the plugin's own browser (no parameter of its own)
      v_[kGain] = v;
      handler_->restartComponent(kReloadComponent | kParamValuesChanged);
    }
    if (id == kPoke && handler_) {  // test hook: behave like an edit in the plugin's own editor
      handler_->beginEdit(kGain);
      handler_->performEdit(kGain, v);
      v_[kGain] = v;
      handler_->endEdit(kGain);
    }
    return kResultOk;
  }
  tresult PLUGIN_API setComponentHandler(IComponentHandler* h) override {
    if (h) h->addRef();
    if (handler_) handler_->release();
    handler_ = h;
    return kResultOk;
  }
#if defined(__APPLE__) || defined(GRIDLINE_TEST_X11_VIEW)
  IPlugView* PLUGIN_API createView(FIDString name) override {
    return ownGui() && name && std::strcmp(name, ViewType::kEditor) == 0 ? new TestView : nullptr;
  }
#else
  IPlugView* PLUGIN_API createView(FIDString) override { return nullptr; }
#endif
  // IConnectionPoint
  tresult PLUGIN_API connect(IConnectionPoint*) override { return kResultOk; }
  tresult PLUGIN_API disconnect(IConnectionPoint*) override { return kResultOk; }
  tresult PLUGIN_API notify(IMessage* m) override {
    int64 v = 0;
    if (m && std::strcmp(m->getMessageID(), "Ping") == 0 && m->getAttributes()->getInt("value", v) == kResultOk)
      v_[kPing] = static_cast<double>(v) / 100.0;
    return kResultOk;
  }
  // INoteExpressionController
  // GitHub #87: GRIDLINE_TEST_NOTE_VOLUME=1 also lists the volume note expression (the processor
  // always follows it), so a test can play the synth with and without per-note volume.
  static bool noteVolume() {
    const char* v = testEnv("GRIDLINE_TEST_NOTE_VOLUME");
    return v && v[0] == '1';
  }
  int32 PLUGIN_API getNoteExpressionCount(int32 bus, int16 channel) override { return bus == 0 && channel == 0 ? (noteVolume() ? 2 : 1) : 0; }
  tresult PLUGIN_API getNoteExpressionInfo(int32 bus, int16 channel, int32 index, NoteExpressionTypeInfo& info) override {
    if (bus != 0 || channel != 0 || index < 0 || index >= getNoteExpressionCount(bus, channel)) return kInvalidArgument;
    info = NoteExpressionTypeInfo{};
    if (index == 1) {
      info.typeId = kVolumeTypeID;
      setString(info.title, "Volume");
      info.valueDesc.defaultValue = 0.25;
      info.valueDesc.minimum = 0;
      info.valueDesc.maximum = 1;
      return kResultOk;
    }
    info.typeId = kTuningTypeID;
    setString(info.title, "Tuning");
    info.valueDesc.defaultValue = 0.5;
    info.valueDesc.minimum = 0;
    info.valueDesc.maximum = 1;
    info.flags = NoteExpressionTypeInfo::kIsBipolar;
    return kResultOk;
  }
  tresult PLUGIN_API getNoteExpressionStringByValue(int32, int16, NoteExpressionTypeID, NoteExpressionValue, String128) override {
    return kNotImplemented;
  }
  tresult PLUGIN_API getNoteExpressionValueByString(int32, int16, NoteExpressionTypeID, const TChar*, NoteExpressionValue&) override {
    return kNotImplemented;
  }
  // IMidiMapping: pitch bend (all 16 channels, for channel bend & MPE) → Bend, CC 7 → Gain.
  tresult PLUGIN_API getMidiControllerAssignment(int32 bus, int16 channel, CtrlNumber ctrl, ParamID& id) override {
    if (bus != 0 || channel < 0 || channel >= 16) return kResultFalse;
    if (ctrl == kPitchBend) id = kBend;
    else if (channel == 0 && ctrl == kCtrlVolume) id = kGain;
    else return kResultFalse;
    return kResultTrue;
  }
  // IUnitInfo: the root unit with one program list.
  int32 PLUGIN_API getUnitCount() override { return 1; }
  tresult PLUGIN_API getUnitInfo(int32 index, UnitInfo& info) override {
    if (index != 0) return kInvalidArgument;
    info = UnitInfo{};
    info.id = kRootUnitId;
    info.parentUnitId = kNoParentUnitId;
    setString(info.name, "Root");
    info.programListId = 1;
    return kResultOk;
  }
  int32 PLUGIN_API getProgramListCount() override { return 1; }
  tresult PLUGIN_API getProgramListInfo(int32 index, ProgramListInfo& info) override {
    if (index != 0) return kInvalidArgument;
    info.id = 1;
    setString(info.name, "Factory");
    info.programCount = 3;
    return kResultOk;
  }
  tresult PLUGIN_API getProgramName(ProgramListID list, int32 index, String128 name) override {
    if (list != 1 || index < 0 || index > 2) return kInvalidArgument;
    setString(name, kProgramNames[index]);
    return kResultOk;
  }
  tresult PLUGIN_API getProgramInfo(ProgramListID, int32, Steinberg::Vst::CString, String128) override { return kNotImplemented; }
  tresult PLUGIN_API hasProgramPitchNames(ProgramListID, int32) override { return kResultFalse; }
  tresult PLUGIN_API getProgramPitchName(ProgramListID, int32, int16, String128) override { return kNotImplemented; }
  UnitID PLUGIN_API getSelectedUnit() override { return kRootUnitId; }
  tresult PLUGIN_API selectUnit(UnitID) override { return kResultOk; }
  tresult PLUGIN_API getUnitByBus(MediaType, BusDirection, int32, int32, UnitID& unit) override {
    unit = kRootUnitId;
    return kResultOk;
  }
  tresult PLUGIN_API setUnitProgramData(int32, int32, IBStream*) override { return kNotImplemented; }

 private:
  double v_[8] = {0.5, 0, 0, 0, 0, 0, 0.5, 0.5};
  int32 zoom_ = 100;
  IComponentHandler* handler_ = nullptr;
};

// --------------------------------------------------------------- gain (single component)

class GainEffect final : public RefCounted, public IComponent, public IAudioProcessor, public IEditController, public UiFaultOwner {
 public:
  ~GainEffect() override {
    if (lastView_) lastView_->release();
  }
  TEST_REFCOUNT
  tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
    TEST_QI(IComponent)
    TEST_QI(IAudioProcessor)
    TEST_QI(IEditController)
    if (same(iid, IPluginBase::iid) || same(iid, FUnknown::iid)) {
      *obj = static_cast<IPluginBase*>(static_cast<IComponent*>(this));
      addRef();
      return kResultOk;
    }
    *obj = nullptr;
    return kNoInterface;
  }
  tresult PLUGIN_API initialize(FUnknown*) override { return kResultOk; }
  tresult PLUGIN_API terminate() override { return kResultOk; }
  tresult PLUGIN_API getControllerClassId(TUID) override { return kResultFalse; }
  tresult PLUGIN_API setIoMode(IoMode) override { return kResultOk; }
  int32 PLUGIN_API getBusCount(MediaType type, BusDirection dir) override {
    if (type != kAudio) return 0;
    return dir == kInput ? 2 : 1;
  }
  tresult PLUGIN_API getBusInfo(MediaType type, BusDirection dir, int32 index, BusInfo& bus) override {
    if (type != kAudio || index < 0 || index >= getBusCount(type, dir)) return kInvalidArgument;
    bus.mediaType = type;
    bus.direction = dir;
    bus.channelCount = 2;
    setString(bus.name, index == 0 ? "Main" : "Sidechain");
    bus.busType = index == 0 ? kMain : kAux;
    bus.flags = index == 0 ? BusInfo::kDefaultActive : 0;
    return kResultOk;
  }
  tresult PLUGIN_API getRoutingInfo(RoutingInfo&, RoutingInfo&) override { return kNotImplemented; }
  tresult PLUGIN_API activateBus(MediaType, BusDirection dir, int32 index, TBool state) override {
    if (dir == kInput && index == 1) scActive_ = state;
    return kResultOk;
  }
  tresult PLUGIN_API setActive(TBool on) override {
    if (on) clearDelay();
    return kResultOk;
  }
  // GitHub #92: a state may go on with two latencies (realtime, offline: int32 each, added to the
  // fixed 32). Such a state makes the effect really delay its output by what it reports, and the new
  // latency is announced with restartComponent, as plugins whose latency follows their settings do.
  tresult PLUGIN_API setState(IBStream* s) override {
    uiCalls("setState", lastView_);
    double g, sc;
    if (!readValue(s, g) || !readValue(s, sc)) return kResultFalse;
    gain_ = g;
    side_ = sc;
    int32 extra = 0, extraOff = 0;
    if (readValue(s, extra) && readValue(s, extraOff)) {
      const uint32 was = getLatencySamples();
      delays_ = true;
      extra_ = std::clamp<int32>(extra, 0, kDelayCap - kLinearLatency - 64);
      extraOffline_ = std::clamp<int32>(extraOff, 0, kDelayCap - kLinearLatency - 64);
      // GitHub #92: a third value: 1 = an infinite tail; 2 = the latency change is not announced
      // from here (a plugin that tells it later from its own interface thread, or not at all);
      // 4 = Linear on.
      int32 flags = 0;
      readValue(s, flags);
      forever_ = (flags & 1) != 0;
      quietState_ = (flags & 2) != 0;
      linear_.store((flags & 4) != 0);
      if (handler_ && getLatencySamples() != was && !quietState_) handler_->restartComponent(kLatencyChanged);
    }
    return kResultOk;
  }
  tresult PLUGIN_API getState(IBStream* s) override {
    uiCalls("getState", lastView_);
    writeValue(s, gain_);
    writeValue(s, side_);
    if (delays_ || linear_.load()) {
      writeValue(s, extra_);
      writeValue(s, extraOffline_);
      writeValue(s, static_cast<int32>((forever_ ? 1 : 0) | (quietState_ ? 2 : 0) | (linear_.load() ? 4 : 0)));
    }
    return kResultOk;
  }
  tresult PLUGIN_API setBusArrangements(SpeakerArrangement* in, int32 numIns, SpeakerArrangement* out, int32 numOuts) override {
    return numIns == 2 && numOuts == 1 && in[0] == SpeakerArr::kStereo && in[1] == SpeakerArr::kStereo && out[0] == SpeakerArr::kStereo
               ? kResultTrue
               : kResultFalse;
  }
  tresult PLUGIN_API getBusArrangement(BusDirection, int32, SpeakerArrangement& arr) override {
    arr = SpeakerArr::kStereo;
    return kResultOk;
  }
  tresult PLUGIN_API canProcessSampleSize(int32 s) override { return s == kSample32 ? kResultTrue : kResultFalse; }
  uint32 PLUGIN_API getLatencySamples() override {
    return static_cast<uint32>(32 + (delays_ ? (offline_ ? extraOffline_ : extra_) : 0) + (linear_.load() ? kLinearLatency : 0));
  }
  tresult PLUGIN_API setupProcessing(ProcessSetup& setup) override {
    offline_ = setup.processMode == kOffline;
    gProbe.setupRate = setup.sampleRate;
    gProbe.setupMode = setup.processMode;
    return kResultOk;
  }
  tresult PLUGIN_API setProcessing(TBool) override { return kResultOk; }
  // GitHub #92 (a recorder): a state may ask for process calls whatever comes in (an infinite tail).
  uint32 PLUGIN_API getTailSamples() override { return forever_ ? kInfiniteTail : 0; }
  tresult PLUGIN_API process(ProcessData& d) override {
    noteContext(d);
    // Sample-accurate gain: every point of the gain queue applies from its offset.
    IParamValueQueue* gq = nullptr;
    if (IParameterChanges* pc = d.inputParameterChanges)
      for (int32 i = 0; i < pc->getParameterCount(); ++i) {
        IParamValueQueue* q = pc->getParameterData(i);
        if (!q || q->getPointCount() <= 0) continue;
        int32 off;
        ParamValue v;
        if (q->getParameterId() == kFxGain) gq = q;
        if (q->getParameterId() == kFxSide && q->getPoint(q->getPointCount() - 1, off, v) == kResultOk) side_ = v;
        if (q->getParameterId() == kFxBypass && q->getPoint(q->getPointCount() - 1, off, v) == kResultOk) bypass_ = v >= 0.5;
        if (q->getParameterId() == kFxLinear && q->getPoint(q->getPointCount() - 1, off, v) == kResultOk) switchLinear(v >= 0.5, true);
      }
    ++gProbe.gainBlocks;
    gProbe.gainContext = d.processContext ? *d.processContext : ProcessContext{};
    gProbe.gainMode = d.processMode;
    if (d.numInputs < 1 || d.numOutputs < 1) return kResultOk;
    int32 gi = 0, gn = gq ? gq->getPointCount() : 0;
    // GRIDLINE_TEST_VST3_RAMP: the gain runs in a line from each point to the next, the first from the last block's value.
    const bool ramps = testEnv("GRIDLINE_TEST_VST3_RAMP") != nullptr;
    int32 rampAt = -1;
    double rampFrom = gain_;
    for (int32 i = 0; i < d.numSamples; ++i) {
      if (ramps && gi < gn) {
        int32 off = 0;
        ParamValue v = 0;
        while (gi < gn && gq->getPoint(gi, off, v) == kResultOk && off <= i) rampAt = off, rampFrom = gain_ = v, ++gi;
        if (gi < gn) gain_ = rampFrom + (v - rampFrom) * (i - rampAt) / static_cast<double>(off - rampAt);
      }
      while (gi < gn) {
        int32 off;
        ParamValue v;
        gq->getPoint(gi, off, v);
        if (off > i) break;
        gain_ = v;
        ++gi;
      }
      for (int c = 0; c < 2; ++c) {
        float x = d.inputs[0].channelBuffers32[c][i];
        float sc = d.numInputs > 1 && d.inputs[1].numChannels > c ? d.inputs[1].channelBuffers32[c][i] : 0.0f;
        const float y = bypass_ ? x : static_cast<float>(x * gain_ * 2.0 + sc * side_);
        if (!delays_ && !linear_.load()) {
          d.outputs[0].channelBuffers32[c][i] = y;
          continue;
        }
        const int32 lat = static_cast<int32>(getLatencySamples());
        ring_[c][static_cast<size_t>(at_)] = y;
        d.outputs[0].channelBuffers32[c][i] = ring_[c][static_cast<size_t>((at_ - lat + kDelayCap) % kDelayCap)];
      }
      if (delays_ || linear_.load()) at_ = (at_ + 1) % kDelayCap;
    }
    if (chip_.on) chip_.block(d.outputs[0].channelBuffers32[0], d.outputs[0].channelBuffers32[1], d.numSamples);
    return kResultOk;
  }
  // IEditController
  tresult PLUGIN_API setComponentState(IBStream* s) override {
    uiCalls("setComponentState", lastView_);
    double g, sc;
    if (!readValue(s, g) || !readValue(s, sc)) return kResultFalse;
    gain_ = g;
    side_ = sc;
    return kResultOk;
  }
  // setState/getState are shared with IComponent (same signature): one state.
  int32 PLUGIN_API getParameterCount() override { return 4; }
  tresult PLUGIN_API getParameterInfo(int32 index, ParameterInfo& info) override {
    if (index < 0 || index > 3) return kInvalidArgument;
    info = ParameterInfo{};
    info.id = static_cast<ParamID>(kFxGain + index);
    info.flags = index == 2 ? (ParameterInfo::kCanAutomate | ParameterInfo::kIsBypass) : ParameterInfo::kCanAutomate;
    info.stepCount = index >= 2 ? 1 : 0;
    info.defaultNormalizedValue = index == 0 ? 0.5 : 0.0;
    setString(info.title, index == 0 ? "Level" : index == 1 ? "Sidechain" : index == 2 ? "Bypass" : "Linear");
    return kResultOk;
  }
  tresult PLUGIN_API getParamStringByValue(ParamID, ParamValue v, String128 s) override {
    setText(s, "%.3f", v);
    return kResultOk;
  }
  tresult PLUGIN_API getParamValueByString(ParamID, TChar*, ParamValue&) override { return kNotImplemented; }
  ParamValue PLUGIN_API normalizedParamToPlain(ParamID, ParamValue v) override { return v; }
  ParamValue PLUGIN_API plainParamToNormalized(ParamID, ParamValue v) override { return v; }
  ParamValue PLUGIN_API getParamNormalized(ParamID id) override {
    return id == kFxGain ? gain_ : id == kFxSide ? side_ : id == kFxBypass ? (bypass_ ? 1.0 : 0.0) : id == kFxLinear ? (linear_.load() ? 1.0 : 0.0) : 0.0;
  }
  // The processor owns the values. Linear switches here too (its own interface's switch, on the
  // interface thread), as a plugin whose mode sets its latency at once does.
  tresult PLUGIN_API setParamNormalized(ParamID id, ParamValue v) override {
    if (id == kFxLinear) switchLinear(v >= 0.5, false);
    if (id == kFxUiPoke && lastView_) {  // K-506 test hook (not listed): the interface acts on its own (a timer, a click)
      uiCalls("poke", lastView_);
      lastView_->lateResize();
    }
    if (id == kFxClick) {  // test hook (not listed): Linear clicked in the plugin's own interface, which tells the host
      if (handler_) {
        handler_->beginEdit(kFxLinear);
        handler_->performEdit(kFxLinear, v >= 0.5 ? 1.0 : 0.0);
        handler_->endEdit(kFxLinear);
      }
      switchLinear(v >= 0.5, false);
    }
    return kResultOk;
  }
  tresult PLUGIN_API setComponentHandler(IComponentHandler* h) override {
    handler_ = h;
    return kResultOk;
  }
  IPlugView* PLUGIN_API createView(FIDString name) override {
    if (!vst3GuiWanted() || !name || std::strcmp(name, ViewType::kEditor) != 0) return nullptr;
    auto* v = new FaultView(this);  // (one reference for the host)
    v->addRef();                    // the gain keeps one too: a view the host closed can still act (ui-keep-frame)
    if (lastView_) lastView_->release();
    lastView_ = v;
    return v;
  }

  // K-506: the host calls GRIDLINE_TEST_PLUGIN_FAULT asks for, made from `where` (the interface's
  // callbacks, its timer, the state calls). They come from the host's own thread, often from inside
  // one of its calls into the plugin.
  void uiCalls(const char* where, FaultView* view) override {
    const UiFaults f = uiFaults();
    if (!f.any()) return;
    ++gProbe.uiCalls;
    const bool sizing = !std::strcmp(where, "onSize") || !std::strcmp(where, "removed");
    if (f.restart && handler_) {
      static const int32 flags[] = {kReloadComponent,   kIoChanged,       kParamValuesChanged,         kLatencyChanged,
                                    kParamTitlesChanged, kMidiCCAssignmentChanged, kNoteExpressionChanged, kIoTitlesChanged,
                                    kPrefetchableSupportChanged, kRoutingInfoChanged, kKeyswitchChanged, kParamIDMappingChanged};
      int32 all = 0;
      for (int32 fl : flags) {
        handler_->restartComponent(fl);
        all |= fl;
      }
      handler_->restartComponent(all);
      handler_->restartComponent(0x7FFFFFFF);  // flags no SDK has
      handler_->restartComponent(0);
    }
    if (f.edit && handler_) {
      handler_->performEdit(kFxGain, 0.3);  // no beginEdit
      handler_->endEdit(kFxGain);
      handler_->endEdit(kFxGain);  // twice
      handler_->beginEdit(0xDEADBEEFu);  // ids the plugin never listed
      handler_->performEdit(0xDEADBEEFu, 0.5);
      handler_->endEdit(0xDEADBEEFu);
      handler_->performEdit(kFxUiPoke, 1.0);  // not listed either
      handler_->beginEdit(kFxGain);
      handler_->performEdit(kFxGain, std::numeric_limits<double>::quiet_NaN());
      handler_->performEdit(kFxGain, std::numeric_limits<double>::infinity());
      handler_->performEdit(kFxGain, -std::numeric_limits<double>::infinity());
      handler_->performEdit(kFxGain, -3.0);
      handler_->performEdit(kFxGain, 7.0);
      handler_->performEdit(kFxGain, 0.5);
      handler_->endEdit(kFxGain);
      handler_->beginEdit(kFxSide);  // never ended
    }
    void* h2 = nullptr;
    if ((f.dirty || f.open) && handler_ && handler_->queryInterface(IComponentHandler2::iid, &h2) == kResultOk && h2) {
      auto* c2 = static_cast<IComponentHandler2*>(h2);
      if (f.dirty) {
        c2->setDirty(true);
        c2->setDirty(false);
        c2->setDirty(true);
      }
      if (f.open) {
        c2->requestOpenEditor(ViewType::kEditor);
        c2->requestOpenEditor("no such view");
        c2->finishGroupEdit();  // never started
        c2->startGroupEdit();
        c2->startGroupEdit();
        c2->finishGroupEdit();
      }
      c2->release();
    }
    void* h3 = nullptr;
    if (f.menu && handler_ && handler_->queryInterface(IComponentHandler3::iid, &h3) == kResultOk && h3) {
      auto* c3 = static_cast<IComponentHandler3*>(h3);
      ++gProbe.uiMenusOffered;
      const ParamID pid = kFxGain;
      if (IContextMenu* m = c3->createContextMenu(view, &pid)) {
        IContextMenu::Item item{};
        (void)m->getItemCount();
        m->getItem(0, item, nullptr);
        m->getItem(-1, item, nullptr);
        m->popup(0, 0);
        m->release();
      }
      if (IContextMenu* m = c3->createContextMenu(nullptr, nullptr)) m->release();
      c3->release();
    }
    if (f.resize && view && !sizing) {
      gProbe.uiAbsurdAnswers = 0;
      for (const ViewRect& r : {ViewRect(0, 0, 0, 0), ViewRect(0, 0, -50, -40), ViewRect(0, 0, 100000, 100000), ViewRect(30, 30, 10, 10),
                                ViewRect(0, 0, 1 << 30, 1 << 30)})
        if (view->askSizeRect(r) == kResultOk) ++gProbe.uiAbsurdAnswers;
      view->askSize(320, 200);  // and back to a sane size
    }
  }

 private:
  FaultView* lastView_ = nullptr;
  static constexpr int32 kDelayCap = 1 << 17;  // > 32 + kLinearLatency + the state's extra
  // GitHub #92: Linear on or off. The new latency is announced at once from the calling thread
  // (`audio`: from process()), as plugins do from wherever their mode changes.
  void switchLinear(bool on, bool audio) {
    if (linear_.exchange(on) == on || quietState_) return;  // (a quiet state: never announced)
    ++gProbe.latencyRestarts[audio ? 0 : 1];
    if (handler_) handler_->restartComponent(kLatencyChanged);
  }
  void clearDelay() {
    for (auto& ch : ring_) std::fill(std::begin(ch), std::end(ch), 0.0f);
    at_ = 0;
  }
  double gain_ = 0.5, side_ = 0;
  bool bypass_ = false, scActive_ = false;
  bool delays_ = false, offline_ = false;  // GitHub #92 (see setState)
  std::atomic<bool> linear_{false};        // GitHub #92: the Linear switch (any thread)
  bool forever_ = false, quietState_ = false;  // GitHub #92: the state's flags (see setState)
  int32 extra_ = 0, extraOffline_ = 0, at_ = 0;
  float ring_[2][kDelayCap] = {};
  IComponentHandler* handler_ = nullptr;
  Chip chip_{true};
};

// --------------------------------------------------------------- factory

class Factory final : public RefCounted, public IPluginFactory2 {
 public:
  TEST_REFCOUNT
  tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
    TEST_QI(IPluginFactory2)
    TEST_QI(IPluginFactory)
    if (same(iid, FUnknown::iid)) {
      *obj = static_cast<FUnknown*>(this);
      addRef();
      return kResultOk;
    }
    *obj = nullptr;
    return kNoInterface;
  }
  tresult PLUGIN_API getFactoryInfo(PFactoryInfo* info) override {
    *info = PFactoryInfo{};
    std::strcpy(info->vendor, "Gridline Tests");
    info->flags = PFactoryInfo::kUnicode;
    return kResultOk;
  }
  int32 PLUGIN_API countClasses() override { return 3; }
  tresult PLUGIN_API getClassInfo(int32 index, PClassInfo* info) override {
    PClassInfo2 i2{};
    if (getClassInfo2(index, &i2) != kResultOk) return kInvalidArgument;
    std::memcpy(info->cid, i2.cid, sizeof(TUID));
    info->cardinality = i2.cardinality;
    std::strcpy(info->category, i2.category);
    std::strcpy(info->name, i2.name);
    return kResultOk;
  }
  tresult PLUGIN_API getClassInfo2(int32 index, PClassInfo2* info) override {
    if (index < 0 || index > 2) return kInvalidArgument;
    *info = PClassInfo2{};
    const FUID& id = index == 0 ? kSynthUid : index == 1 ? kSynthCtrlUid : kGainUid;
    std::memcpy(info->cid, id.toTUID(), sizeof(TUID));
    info->cardinality = PClassInfo::kManyInstances;
    std::strcpy(info->category, index == 1 ? kVstComponentControllerClass : kVstAudioEffectClass);
    std::strcpy(info->name, index == 2 ? "Gridline Test Gain" : "Gridline Test Synth");
    std::strcpy(info->subCategories, index == 0 ? "Instrument|Synth" : index == 2 ? "Fx|Dynamics" : "");
    std::strcpy(info->vendor, "Gridline Tests");
    std::strcpy(info->version, "1.0.0");
    std::strcpy(info->sdkVersion, "VST 3.8.1");
    return kResultOk;
  }
  tresult PLUGIN_API createInstance(FIDString cid, FIDString iid, void** obj) override {
    *obj = nullptr;
    FUnknown* inst = nullptr;
    if (same(cid, kSynthUid)) inst = static_cast<IComponent*>(new SynthProcessor);
    else if (same(cid, kSynthCtrlUid)) inst = static_cast<IEditController*>(new SynthController);
    else if (same(cid, kGainUid)) inst = static_cast<IComponent*>(new GainEffect);
    if (!inst) return kNoInterface;
    tresult r = inst->queryInterface(iid, obj);
    inst->release();
    return r;
  }
};

}  // namespace

extern "C" {
SMTG_EXPORT_SYMBOL GridlineVst3Probe* gridline_vst3_probe() { return &gProbe; }
SMTG_EXPORT_SYMBOL IPluginFactory* PLUGIN_API GetPluginFactory() { return new Factory; }
#if defined(__APPLE__)
SMTG_EXPORT_SYMBOL bool bundleEntry(CFBundleRef) { return true; }
SMTG_EXPORT_SYMBOL bool bundleExit() { return true; }
#else
SMTG_EXPORT_SYMBOL bool ModuleEntry(void*) { return true; }
SMTG_EXPORT_SYMBOL bool ModuleExit() { return true; }
#endif
}
