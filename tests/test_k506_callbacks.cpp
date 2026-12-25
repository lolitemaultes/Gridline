// Gridline — K-506 (GitHub #46): host callbacks a plugin's interface makes the wrong way.
// The in-tree test effects (tests/vst3/TestPlugin.cpp, tests/clap/TestPlugin.cpp) get an interface of
// their own that draws nothing (GRIDLINE_TEST_VST3_GUI, GRIDLINE_TEST_GAIN_GUI + GRIDLINE_TEST_PLAIN_GUI)
// and make the calls GRIDLINE_TEST_PLUGIN_FAULT names (ui-...) from inside the host's own calls into
// them: restarts with every flag, sizes no window can have, a size asked for again from inside
// onSize / set_size, edits outside a gesture with unknown ids and values that are none, dirty, editor
// and context-menu requests, a frame kept after the host took it back, and an interface that says it
// is gone. Each is made with the plugin in this process and in the sandbox; the host must not crash,
// recurse, pass such a size or value on, or call into a window it closed.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/Document.h"
#include "core/Project.h"
#include "engine/Effects.h"
#include "host/Backend.h"
#include "host/Dylib.h"
#include "host/EditorSize.h"
#include "host/HostedPlugins.h"
#include "host/PluginPrefs.h"
#include "host/PluginScan.h"
#include "host/sandbox/Sandbox.h"
#include "host/vst3/Vst3Editor.h"
#include "host/vst3/Vst3Module.h"
#include "host/vst3/Vst3Scan.h"
#include "clap/Probe.h"
#include "vst3/Probe.h"
#ifdef _WIN32
namespace {
int setenv(const char* n, const char* v, int) { return _putenv_s(n, v); }
int unsetenv(const char* n) { return _putenv_s(n, ""); }
}  // namespace
#endif

using namespace gl;

namespace {

const std::string kClapBundle = GRIDLINE_CLAP_TESTPLUG;
const std::string kVst3Bundle = GRIDLINE_TESTPLUG_BUNDLE;
const std::string kClapGain = "clap:org.gridline.test.gain";
const std::string kVst3Gain = "vst3:47524944" "4C494E45" "54535931" "00000003";
constexpr uint32_t kVst3Poke = 15;  // the VST3 gain's hidden "its interface acts on its own" parameter

template <class T>
T* probe(const std::string& binary, const char* symbol) {
  void* h = host::dl::loaded(binary);
  if (!h) h = host::dl::open(binary, nullptr, true);
  void* f = h ? host::dl::sym(h, symbol) : nullptr;
  return f ? host::toFunction<T* (*)()>(f)() : nullptr;
}
std::string clapBinary() {
#if defined(__APPLE__)
  return kClapBundle + "/Contents/MacOS/GridlineTest";
#else
  return kClapBundle;
#endif
}
GridlineVst3Probe* vst3Probe() { return probe<GridlineVst3Probe>(vst3::bundleBinaryPath(kVst3Bundle), "gridline_vst3_probe"); }
GridlineClapProbe* clapProbe() { return probe<GridlineClapProbe>(clapBinary(), "gridline_clap_probe"); }

void* fakeParent() { return reinterpret_cast<void*>(static_cast<uintptr_t>(0x4A00007)); }

bool registerBundle(const char* format, const std::string& bundle) {
  const host::Format* f = host::findFormat(format);
  host::ScanResult r = f ? f->scanInProcess(bundle) : host::ScanResult{};
  if (r.ok) host::registerScanResult(r);
  return r.ok;
}

void setFault(const char* f) {
  if (f) ::setenv("GRIDLINE_TEST_PLUGIN_FAULT", f, 1);
  else ::unsetenv("GRIDLINE_TEST_PLUGIN_FAULT");
}

// Every size the host passed on to the window, and whether any was one no window can have.
struct SizeLog {
  int calls = 0, bad = 0;
  int lastW = 0, lastH = 0;
  void take(int w, int h) {
    ++calls;
    if (w <= 0 || h <= 0 || w > host::kMaxEditorSize || h > host::kMaxEditorSize) ++bad;
    lastW = w, lastH = h;
  }
};

// A running instance of one test effect (in this process or in the sandbox) with its interface.
struct Rig {
  std::string type;
  bool sandbox = false;
  std::unique_ptr<Effect> fx;
  PluginState st;
  host::HostedInstance* hi = nullptr;
  std::unique_ptr<host::Editor> editor;
  std::shared_ptr<SizeLog> sizes = std::make_shared<SizeLog>();
  std::string tag;

  Rig(const std::string& t, bool sb) : type(t), sandbox(sb) {
    tag = std::string(t.rfind("vst3:", 0) == 0 ? "VST3" : "CLAP") + (sb ? " (sandbox)" : " (in process)");
    host::setRunInSandbox(type, sandbox);
    fx = createEffect(type);
    st = defaultPluginState(type);
    if (fx) fx->prepareHost(st, 48000);
    hi = fx ? host::hostedInstance(fx.get()) : nullptr;
  }
  ~Rig() {
    editor.reset();
    fx.reset();
    host::setRunInSandbox(type, false);
  }
  host::Backend* backend() { return hi ? hi->backend() : nullptr; }
  bool open() {
    host::Backend* b = backend();
    editor = b ? b->createEditor() : nullptr;
    if (!editor) return false;
    std::shared_ptr<SizeLog> log = sizes;  // (the log outlives the editor: a late call is seen, not a crash)
    editor->requestResize = [log](int w, int h) {
      log->take(w, h);
      return true;
    };
    return editor->attach(fakeParent());
  }
  // One UI frame: the editor's idle, the plugin's frame (timers, edits, restarts), the X11 run loop.
  host::UiUpdate frame() {
    host::UiUpdate u;
    if (editor) editor->idle();
    if (hi) hi->pumpUi(u);
#if !defined(__APPLE__) && !defined(_WIN32)
    vst3::runLoop()->pump();
#endif
    return u;
  }
  void frames(int n, std::vector<host::UiUpdate>* out = nullptr) {
    for (int i = 0; i < n; ++i) {
      host::UiUpdate u = frame();
      if (out) out->push_back(u);
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  }
  // A block of audio through the effect (its process call: CLAP's edits come out of it).
  bool process(int blocks = 4) {
    if (!fx) return false;
    std::vector<float> L(256), R(256);
    ProcessContext c;
    c.sampleRate = 48000;
    c.tempo = 120;
    bool finite = true;
    for (int b = 0; b < blocks; ++b) {
      for (int i = 0; i < 256; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = 0.25f * std::sin(static_cast<float>(i) * 0.05f);
      fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), 256);
      for (int i = 0; i < 256; ++i) finite = finite && std::isfinite(L[static_cast<size_t>(i)]) && std::isfinite(R[static_cast<size_t>(i)]);
    }
    return finite;
  }
  bool alive() { return hi && !hi->crashed() && backend() && !backend()->lost(); }
};

// The plugin's sizes: none reaches the window outside 1..kMaxSize, the host never calls onSize /
// set_size again from inside one, and it keeps working.
void testSizes(const std::string& type, bool sandbox) {
  {
    setFault("ui-resize");
    Rig r(type, sandbox);
    expect(r.hi != nullptr && r.hi->sandboxed() == sandbox, (r.tag + ": instance, " + (sandbox ? "in the sandbox" : "in this process")).c_str());
    if (!r.hi) return;
    expect(r.open(), (r.tag + " ui-resize: its interface opens").c_str());
    r.frames(10);
    if (r.editor) r.editor->setSize(400, 300);
    r.frames(10);
    expect(r.sizes->bad == 0, (r.tag + " ui-resize: no size outside 1.." + std::to_string(host::kMaxEditorSize) + " reaches the window (" +
                               std::to_string(r.sizes->bad) + " of " + std::to_string(r.sizes->calls) + ")")
                                  .c_str());
    expect(r.alive(), (r.tag + " ui-resize: the plugin goes on").c_str());
  }
  {
    setFault("ui-reenter");
    if (!sandbox) {
      if (auto* p = vst3Probe()) p->uiSizeDepthMax = 0;
      if (auto* p = clapProbe()) p->uiSizeDepthMax = 0;
    }
    Rig r(type, sandbox);
    if (!r.hi) return;
    expect(r.open(), (r.tag + " ui-reenter: its interface opens").c_str());
    for (int i = 0; i < 6; ++i) {
      if (!r.editor) break;
      r.editor->setSize(400 + 20 * i, 300);
      int w = 500 + 20 * i, h = 360;
      r.editor->constrain(w, h);
      r.frames(3);
    }
    if (!sandbox) {
      const int depth = type.rfind("vst3:", 0) == 0 ? (vst3Probe() ? vst3Probe()->uiSizeDepthMax : -1) : (clapProbe() ? clapProbe()->uiSizeDepthMax : -1);
      expect(depth == 1, (r.tag + " ui-reenter: a size asked for from inside onSize / set_size waits; the host never nests them (depth " +
                          std::to_string(depth) + ")")
                             .c_str());
    }
    expect(r.sizes->bad == 0 && r.sizes->calls > 0, (r.tag + " ui-reenter: the sizes it asked for still reach the window").c_str());
    expect(r.alive(), (r.tag + " ui-reenter: the plugin goes on").c_str());
  }
}

// Edits from its interface: only listed ids, never a value that is none or outside the parameter.
void testEdits(const std::string& type, bool sandbox) {
  setFault("ui-edit");
  Rig r(type, sandbox);
  if (!r.hi) return;
  expect(r.open(), (r.tag + " ui-edit: its interface opens").c_str());
  std::vector<host::UiUpdate> us;
  for (int i = 0; i < 8; ++i) {
    if (type.rfind("vst3:", 0) == 0) r.backend()->setParamNormalized(kVst3Poke, 1.0);  // the interface acts (a click)
    r.process(2);
    r.frames(2, &us);
  }
  int edits = 0, bad = 0;
  const PluginInfo* info = findPlugin(type);
  for (const auto& u : us)
    for (const auto& e : u.edits) {
      ++edits;
      const bool inRange = info && e.index >= 0 && static_cast<size_t>(e.index) < info->params.size() &&
                           e.value >= info->params[static_cast<size_t>(e.index)].min - 1e-6 &&
                           e.value <= info->params[static_cast<size_t>(e.index)].max + 1e-6;
      if (!std::isfinite(e.value) || !inRange) ++bad;
    }
  expect(edits > 0, (r.tag + " ui-edit: its edits reach the song (" + std::to_string(edits) + ")").c_str());
  expect(bad == 0, (r.tag + " ui-edit: no edit with a value that is none or out of range (" + std::to_string(bad) + ")").c_str());
  expect(r.process(4) && r.alive(), (r.tag + " ui-edit: the audio stays finite, the plugin goes on").c_str());
}

// Everything at once, through what the window's buttons do: open, sizes, state saved and loaded
// (A/B, presets), closed and opened again, many times.
void testAll(const std::string& type, bool sandbox) {
  setFault("ui-all");
  Rig r(type, sandbox);
  if (!r.hi) return;
  bool opened = true, states = true;
  for (int round = 0; round < 3; ++round) {
    opened = r.open() && opened;
    r.frames(4);
    if (r.editor) r.editor->setSize(360 + 10 * round, 240);
    if (type.rfind("vst3:", 0) == 0) r.backend()->setParamNormalized(kVst3Poke, 1.0);
    r.process(2);
    r.frames(4);
    std::string data;
    states = r.hi->captureState(data) && states;  // (A/B, presets: the state taken and given back)
    host::UiUpdate u;
    r.hi->pumpUi(u);
    r.frames(4);
    r.editor.reset();  // the window's close button
    r.frames(2);
  }
  expect(opened, (r.tag + " ui-all: its interface opens again and again").c_str());
  expect(states, (r.tag + " ui-all: its state is taken while it misbehaves").c_str());
  expect(r.sizes->bad == 0, (r.tag + " ui-all: no impossible size reaches the window").c_str());
  expect(r.process(4) && r.alive(), (r.tag + " ui-all: the audio stays finite, the plugin goes on").c_str());
}

// VST3: a plugin that keeps the IPlugFrame after the host took it back (setFrame(nullptr)) and asks it
// for a size once its window closed: the host's closed view must not be reached (it is freed).
void testKeptFrame() {
  setFault("ui-keep-frame");
  GridlineVst3Probe* p = vst3Probe();
  expect(p != nullptr, "VST3 ui-keep-frame: probe reachable");
  if (!p) return;
  Rig r(kVst3Gain, false);
  if (!r.hi) return;
  expect(r.open(), "VST3 ui-keep-frame: its interface opens");
  r.frames(3);
  const int before = r.sizes->calls;
  r.editor.reset();  // the window closes; the plugin still holds the frame
  p->uiLateResizes = 0;
  p->uiLateResize = -1;
  r.backend()->setParamNormalized(kVst3Poke, 1.0);  // its interface asks for a size through the kept frame
  expect(p->uiLateResizes == 1, "VST3 ui-keep-frame: the plugin asked through the frame it kept");
  expect(p->uiLateResize != 0 /* kResultOk */, "VST3 ui-keep-frame: the frame of a closed window says no");
  expect(r.sizes->calls == before, "VST3 ui-keep-frame: nothing reaches the closed window");
  expect(r.open(), "VST3 ui-keep-frame: its interface opens again");
  r.frames(3);
  expect(r.alive(), "VST3 ui-keep-frame: the plugin goes on");
}

// CLAP: an interface that says it is gone (closed(true)): its window closes (isOpen), the plugin is
// told with gui destroy, and it opens again.
void testClapClosed(bool sandbox) {
  setFault("ui-closed");
  Rig r(kClapGain, sandbox);
  if (!r.hi) return;
  expect(r.open(), (r.tag + " ui-closed: its interface opens").c_str());
  bool closed = false;
  for (int i = 0; i < 60 && !closed; ++i) {  // its timer says it (every 50 ms)
    r.frames(1);
    closed = r.editor && !r.editor->isOpen();
  }
  if (!sandbox) expect(closed, (r.tag + " ui-closed: the window learns that its interface is gone").c_str());
  r.editor.reset();
  setFault(nullptr);
  expect(r.open(), (r.tag + " ui-closed: it opens again afterwards (its interface was destroyed as CLAP asks)").c_str());
  r.frames(3);
  expect(r.alive(), (r.tag + " ui-closed: the plugin goes on").c_str());
}

}  // namespace

int main(int argc, char** argv) {
  // (never this test again as a sandbox child: that would start the test, and its sandboxes, again)
  if (argc > 2 && std::string(argv[1]) == "--plugin-sandbox") return host::sandboxChildMain(argv[2]);
  gl::test::hermeticTestEnv("k506");
  host::setChildExecutable(GRIDLINE_CLI_EXE);  // sandboxed instances run in the gridline CLI, as in the app
  ::setenv("GRIDLINE_TEST_VST3_GUI", "1", 1);
  ::setenv("GRIDLINE_TEST_GAIN_GUI", "1", 1);
  ::setenv("GRIDLINE_TEST_PLAIN_GUI", "1", 1);
  ::setenv("GRIDLINE_DEV_SANDBOX_EMBED", "1", 1);  // sandboxed interfaces go inside Gridline's window (Linux)
  expect(registerBundle("vst3", kVst3Bundle), "VST3 test bundle scanned");
  expect(registerBundle("clap", kClapBundle), "CLAP test bundle scanned");
  for (const std::string& type : {kVst3Gain, kClapGain})
    for (bool sandbox : {false, true}) {
#if defined(_WIN32)
      if (sandbox) continue;  // (the sandbox's embedded interfaces are a Linux / macOS path; Windows: the PC list)
#endif
      testSizes(type, sandbox);
      testEdits(type, sandbox);
      testAll(type, sandbox);
    }
  testClapClosed(false);
#if !defined(_WIN32)
  testClapClosed(true);
#endif
  testKeptFrame();  // (last: before the fix it crashed the host)
  setFault(nullptr);
  return finish();
}
