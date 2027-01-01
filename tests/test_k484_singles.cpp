// Gridline tests — K-484: single-plugin files (Plasma.clap, Plasma.vst3, ...) through Gridline's own
// plugin host, the way any other host loads them. For every single file given (the sample the
// default build makes, cmake/GridlineSingles.cmake; GRIDLINE_SINGLES_FILES for others): the scan
// finds exactly one class, with the identity, name, vendor, buses and parameters of the suite
// member. The one-bundle suite of the same build is the control: the single makes sound when the
// suite's plugin does, and the same sound sample for sample (unless two instances of the suite's
// plugin already differ: some seed their randomness per instance); a state saved by either loads in
// the other with the same bytes; a project made with the suite bundle plays the same with the single.
// Its editor opens with the fonts the file carries inside it, unpacked once, byte for byte.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <thread>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/Platform.h"
#include "core/PluginInfo.h"
#include "core/PluginSuite.h"
#include "core/Project.h"
#include "core/Singles.h"
#include "engine/AudioEngine.h"
#include "engine/Effects.h"
#include "engine/Generators.h"
#include "engine/Program.h"
#include "host/Backend.h"
#include "host/EditorLayout.h"
#include "host/sandbox/Sandbox.h"
#if defined(GL_TEST_X11)
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#endif
#include "host/HostedPlugins.h"
#include "host/PluginScan.h"

namespace fs = std::filesystem;
using namespace gl;

namespace {

constexpr double kSr = 48000.0;
constexpr int kBlock = 512;

std::vector<std::string> split(const std::string& s, char sep) {
  std::vector<std::string> out;
  std::stringstream ss(s);
  for (std::string x; std::getline(ss, x, sep);)
    if (!x.empty()) out.push_back(x);
  return out;
}

float peak(const std::vector<float>& v) {
  float p = 0;
  for (float x : v) p = std::max(p, std::fabs(x));
  return p;
}
bool finite(const std::vector<float>& v) {
  return std::all_of(v.begin(), v.end(), [](float x) { return std::isfinite(x); });
}

std::string vst3Key(const suite::Member& m) {
  char buf[40];
  std::snprintf(buf, sizeof buf, "%08X%08X%08X%08X", m.vst3Uid[0], m.vst3Uid[1], m.vst3Uid[2], m.vst3Uid[3]);
  return buf;
}
std::string keyOf(const std::string& format, const suite::Member& m) { return format == "clap" ? m.clapId : vst3Key(m); }
std::string wrap(const std::string& format, const std::string& s) {
  return format == "clap" ? "clap1:" + host::base64Encode(s) : "vst3s1:" + host::base64Encode(s) + ":";
}

struct Inst {
  std::unique_ptr<Generator> gen;
  std::unique_ptr<Effect> fx;
  PluginState st;
  host::HostedInstance* hi = nullptr;
};

Inst make(const std::string& type, bool instrument, const std::string& data = "") {
  Inst i;
  i.st = defaultPluginState(type);
  i.st.data = data;
  if (instrument) {
    i.gen = createGenerator(type);
    if (i.gen) i.gen->prepareHost(i.st, kSr);
    i.hi = i.gen ? host::hostedInstance(i.gen.get()) : nullptr;
  } else {
    i.fx = createEffect(type);
    if (i.fx) i.fx->prepareHost(i.st, kSr);
    i.hi = i.fx ? host::hostedInstance(i.fx.get()) : nullptr;
  }
  return i;
}

ProcessContext context() {
  ProcessContext c;
  c.sampleRate = kSr;
  c.tempo = 120;
  c.ppq = 96;
  return c;
}

std::vector<float> render(Inst& i, bool instrument, int frames) {
  ProcessContext ctx = context();
  std::vector<float> out;
  if (instrument) {
    for (int k = 0; k < 20; ++k) {  // hosts idle between loading and playing (tables are built there)
      std::vector<float> l(kBlock, 0.f), r(kBlock, 0.f);
      i.gen->process(i.st, ChannelAux{}, ctx, l.data(), r.data(), kBlock);
      host::UiUpdate u;
      i.hi->pumpUi(u);
    }
    i.gen->noteOn(1, 60, 1.0f, 0);
    for (int pos = 0; pos < frames; pos += kBlock) {
      std::vector<float> l(kBlock, 0.f), r(kBlock, 0.f);
      if (pos == frames / 2) i.gen->noteOff(1, 0);
      i.gen->process(i.st, ChannelAux{}, ctx, l.data(), r.data(), kBlock);
      out.insert(out.end(), l.begin(), l.end());
      out.insert(out.end(), r.begin(), r.end());
    }
  } else {
    for (int pos = 0; pos < frames; pos += kBlock) {
      std::vector<float> l(kBlock), r(kBlock);
      for (int k = 0; k < kBlock; ++k) {
        l[static_cast<size_t>(k)] = 0.5f * std::sin(static_cast<float>(pos + k) * 0.03f);
        r[static_cast<size_t>(k)] = 0.5f * std::sin(static_cast<float>(pos + k) * 0.031f);
      }
      i.fx->processAux(i.st, ChannelAux{}, ctx, l.data(), r.data(), kBlock);
      out.insert(out.end(), l.begin(), l.end());
      out.insert(out.end(), r.begin(), r.end());
    }
  }
  return out;
}

// ---- editors: an offscreen parent (macOS) or an X11 window of this test (Linux, the BSDs) ----
#if defined(GL_TEST_X11)
struct X11Parent {
  Display* dpy = nullptr;
  Window win = 0;
  X11Parent(int w, int h) {
    dpy = XOpenDisplay(nullptr);
    if (!dpy) return;
    win = XCreateSimpleWindow(dpy, DefaultRootWindow(dpy), 0, 0, static_cast<unsigned>(w), static_cast<unsigned>(h), 0, 0, 0);
    XMapWindow(dpy, win);
    XSync(dpy, False);
  }
  ~X11Parent() {
    if (win) XDestroyWindow(dpy, win);
    if (dpy) XCloseDisplay(dpy);
  }
  void pump() {
    while (dpy && XPending(dpy)) {
      XEvent ev;
      XNextEvent(dpy, &ev);
    }
  }
  // The window's pixels as a binary PPM (checks of how the editor looks; GRIDLINE_SINGLES_SHOTS).
  bool save(const std::string& file, int w, int h) {
    XSync(dpy, False);
    // (the root window: the editor's own GL window is a child of a different visual, which a
    // read of this window does not include)
    XImage* img = XGetImage(dpy, DefaultRootWindow(dpy), 0, 0, static_cast<unsigned>(w), static_cast<unsigned>(h), AllPlanes, ZPixmap);
    if (!img) return false;
    std::ofstream f(file, std::ios::binary);
    f << "P6\n" << w << " " << h << "\n255\n";
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        const unsigned long px = XGetPixel(img, x, y);
        const char rgb[3] = {static_cast<char>((px >> 16) & 0xff), static_cast<char>((px >> 8) & 0xff), static_cast<char>(px & 0xff)};
        f.write(rgb, 3);
      }
    XDestroyImage(img);
    return static_cast<bool>(f);
  }
};
#endif

void testEditor(const std::string& pluginType, bool instrument, const std::string& tag, const std::string& fileName) {
  Inst ed = make(pluginType, instrument);
  std::unique_ptr<host::Editor> e = ed.hi ? ed.hi->backend()->createEditor() : nullptr;
  if (e) {
    host::Editor* ep = e.get();
    e->requestResize = [ep](int rw, int rh) {
      ep->setSize(rw, rh);
      return true;
    };
  }
  void* parent = nullptr;
#if defined(GL_TEST_X11)
  X11Parent x(1600, 1200);
  if (x.win) parent = reinterpret_cast<void*>(static_cast<uintptr_t>(x.win));
#else
  parent = host::offscreenEditorParent(1280, 900);
#endif
  if (!parent || !e) {
    std::printf("# %s: no parent window here (or no editor): editor not opened\n", fileName.c_str());
    expect(e != nullptr, (tag + "has an editor").c_str());
    return;
  }
  const bool attached = e->attach(parent);
  for (int k = 0; k < 60; ++k) {
    e->idle();
    ed.hi->backend()->idle();  // (the host's timers: the editor draws on them)
#if defined(GL_TEST_X11)
    x.pump();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
#else
    host::pumpOffscreenEvents(0.01);
#endif
  }
  int w = 0, h = 0;
  const bool sized = e->size(w, h) && w >= 200 && h >= 120;
  std::printf("# %s editor %dx%d\n", fileName.c_str(), w, h);
  expect(attached && sized, (tag + "the editor opens and takes its size").c_str());
#if defined(GL_TEST_X11)
  if (const char* shots = std::getenv("GRIDLINE_SINGLES_SHOTS"); shots && *shots && sized)
    x.save((fs::path(shots) / (fileName + ".ppm")).string(), std::min(w, 1600), std::min(h, 1200));
#endif
  e.reset();
#if !defined(GL_TEST_X11)
  host::closeOffscreenEditorParent();
  host::pumpOffscreenEvents(0.02);
#endif
}

// The member a single file holds, from its file name and folder (<format>/<suite name>/<File>.<ext>).
const suite::Member* memberOfFile(const fs::path& file) {
  const std::string stem = file.stem().string();
  const std::string suiteName = file.parent_path().filename().string();
  for (const auto& s : suite::suites()) {
    if (suiteName != s.name) continue;
    for (const auto& m : suite::members(s.id))
      if (singles::fileName(m.name) == stem) return &m;
  }
  return nullptr;
}

// A Gridline plugin state with one parameter moved (so state and sound differ from the defaults).
std::string changedState(const suite::Member& m) {
  PluginState gs = defaultPluginState(m.type);
  const auto& ps = m.info->params;
  size_t k = 0;
  while (k < ps.size() && ps[k].kind != ParamKind::Continuous) ++k;
  if (k < ps.size() && k < gs.params.size()) gs.params[k] = static_cast<float>(ps[k].min + 0.3 * (ps[k].max - ps[k].min));
  return jsonStringify(pluginStateToJson(gs), 0);
}

struct Scanned {
  host::ScanResult r;
  bool ok = false;
};

Scanned scanAndRegister(const std::string& format, const std::string& path) {
  Scanned s;
  s.r = host::findFormat(format)->scanInProcess(path);
  s.ok = s.r.ok;
  if (s.ok) host::registerScanResult(s.r);
  return s;
}

// Largest sample difference between two renders (1e9 when their lengths differ).
double maxDiff(const std::vector<float>& x, const std::vector<float>& y) {
  if (x.size() != y.size()) return 1e9;
  double d = 0;
  for (size_t i = 0; i < x.size(); ++i) d = std::max(d, static_cast<double>(std::fabs(x[i] - y[i])));
  return d;
}

// A project that used the plugin (an instrument channel holding `data`), saved and opened again,
// played through Gridline's engine: the first channel's note.
std::vector<float> playProject(const std::string& pluginType, const std::string& data) {
  Song song = makeEmptySong();
  Document doc(song);
  const ObjectId ch = doc.addChannel("Single", pluginType);
  Song saved = doc.song();
  for (auto& cc : saved.channels)
    if (cc.id == ch) cc.plugin.data = data;
  Json j;
  Song reopened;
  std::string err;
  if (!jsonParse(jsonStringify(songToJson(saved, false), 0), j) || !songFromJson(j, reopened, &err)) return {};
  AudioEngine eng(kSr);
  ProgramBuilder pb;
  pb.setSampleRate(kSr);
  eng.setProgram(pb.build(reopened));
  std::vector<float> L(kBlock), R(kBlock), out;
  for (int k = 0; k < 8; ++k) eng.process(L.data(), R.data(), kBlock);  // idle first, as a host does
  eng.noteOn(ch, 60, 1.0f);
  for (int pos = 0; pos < 16384; pos += kBlock) {
    eng.process(L.data(), R.data(), kBlock);
    out.insert(out.end(), L.begin(), L.end());
    out.insert(out.end(), R.begin(), R.end());
  }
  return out;
}

void testFile(const std::string& path) {
  const fs::path p(path);
  const std::string format = p.extension() == ".clap" ? "clap" : "vst3";
  const suite::Member* m = memberOfFile(p);
  const std::string tag = "single " + p.filename().string() + ": ";
  const std::string file = p.filename().string();
  auto name = [&](const char* s) { return tag + s; };
  expect(m != nullptr, name("is a suite member").c_str());
  if (!m) return;
  expect(fs::exists(p), name("was built").c_str());
  const std::string suiteBundle = m->suite == "mini" ? (format == "clap" ? GRIDLINE_MINI_CLAP : GRIDLINE_MINI_VST3)
                                                     : (format == "clap" ? GRIDLINE_SUITE_CLAP : GRIDLINE_SUITE_VST3);

  // Scan: exactly one class, the member's identity.
  Scanned single = scanAndRegister(format, path);
  if (!single.ok) std::printf("# scan error: %s\n", single.r.error.c_str());
  expect(single.ok && single.r.classes.size() == 1, name("scan finds exactly one plugin").c_str());
  if (!single.ok || single.r.classes.size() != 1) return;
  const host::ScannedClass& c = single.r.classes[0];
  const size_t nParams = hostedParamCount(*m->info);  // (not the hidden ones at the end)
  const bool desc = c.uid == keyOf(format, *m) && c.name == m->name && c.vendor == "Gridline" && c.instrument == m->instrument &&
                    c.outputChannels == 2 && c.params.size() == nParams + (m->instrument ? 0 : format == "vst3" ? 1 : 2) &&
                    (m->instrument || (c.inputChannels == 2 && (c.sidechainChannels == 2) == m->sidechain));
  if (!desc)
    std::printf("# class uid %s name '%s' vendor '%s' params %zu in %d sc %d\n", c.uid.c_str(), c.name.c_str(), c.vendor.c_str(), c.params.size(),
                c.inputChannels, c.sidechainChannels);
  expect(desc, name("same id, name, vendor, buses and parameters as the suite member").c_str());
  const std::string pluginType = format + ":" + keyOf(format, *m);
  const int frames = m->instrument ? 16384 : 32768;

  // The one-bundle suite of this build is the control (same id, other file): two of its instances
  // tell whether the plugin sounds the same every time (some seed their randomness per instance).
  const Scanned suiteScan = scanAndRegister(format, suiteBundle);
  Inst ctlA = make(pluginType, m->instrument), ctlB = make(pluginType, m->instrument);
  const bool ctlOk = suiteScan.ok && ctlA.hi && ctlB.hi;
  expect(ctlOk, name("the suite bundle makes the same plugin (the control)").c_str());
  if (!ctlOk) return;
  const std::vector<float> ctlOut = render(ctlA, m->instrument, frames), ctlOut2 = render(ctlB, m->instrument, frames);
  const bool repeatable = maxDiff(ctlOut, ctlOut2) == 0.0;
  scanAndRegister(format, path);  // the single answers this id again

  // Sound: what the suite bundle's plugin makes, the single makes.
  Inst a = make(pluginType, m->instrument);
  expect(a.hi != nullptr, name("instantiates").c_str());
  if (!a.hi) return;
  const std::vector<float> out = render(a, m->instrument, frames);
  const float pk = peak(out), ctlPk = peak(ctlOut);
  const float quiet = m->instrument ? 1e-4f : 1e-3f;
  std::printf("# %s peak %.4f (suite bundle %.4f)%s\n", file.c_str(), static_cast<double>(pk), static_cast<double>(ctlPk),
              repeatable ? "" : ", differs between instances");
  expect(finite(out) && pk < 16.f && (pk > quiet || ctlPk <= quiet), name("makes sound when the suite bundle does").c_str());
  if (repeatable) expect(maxDiff(out, ctlOut) == 0.0, name("sounds exactly like the suite bundle").c_str());
  // State round trip in the single.
  std::string d1, d2;
  const bool cap = a.hi->captureState(d1) && !d1.empty();
  Inst b = make(pluginType, m->instrument, d1);
  expect(cap && b.hi && b.hi->captureState(d2) && d1 == d2, name("state round trip: identical").c_str());

  // A state saved by the suite bundle loads in the single byte for byte, with the same sound; and
  // the other way round.
  const std::string data = wrap(format, changedState(*m));
  scanAndRegister(format, suiteBundle);
  Inst s1 = make(pluginType, m->instrument, data);
  std::string suiteState;
  const bool suiteOk = s1.hi && s1.hi->captureState(suiteState) && !suiteState.empty();
  scanAndRegister(format, path);
  Inst s2 = make(pluginType, m->instrument, suiteState);
  std::string singleState;
  expect(suiteOk && s2.hi && s2.hi->captureState(singleState) && singleState == suiteState,
         name("a state saved by the suite bundle loads in the single, same bytes").c_str());
  if (suiteOk && s2.hi) {
    Inst sA = make(pluginType, m->instrument, suiteState);
    scanAndRegister(format, suiteBundle);
    Inst sB = make(pluginType, m->instrument, suiteState);
    Inst back = make(pluginType, m->instrument, singleState);
    std::string again;
    expect(back.hi && back.hi->captureState(again) && again == singleState, name("a state saved by the single loads in the suite bundle").c_str());
    scanAndRegister(format, path);
    const std::vector<float> fromSingle = render(sA, m->instrument, 8192), fromBundle = sB.hi ? render(sB, m->instrument, 8192) : std::vector<float>();
    const double diff = maxDiff(fromSingle, fromBundle);
    std::printf("# %s single vs suite from that state: largest difference %g\n", file.c_str(), diff);
    expect(finite(fromSingle) && (!repeatable || diff == 0.0), name("the single and the suite bundle sound the same from that state").c_str());
  }

  // The editor opens as a host opens it, drawn with the fonts the file carries inside it.
  testEditor(pluginType, m->instrument, tag, file);

  // A project made with the suite bundle opens with only the single: the channel names the plugin
  // by id, so the program builds and plays it from the single file, as it played from the suite.
  if (m->instrument) {
    scanAndRegister(format, suiteBundle);
    const std::vector<float> ctlProj = playProject(pluginType, suiteState), ctlProj2 = playProject(pluginType, suiteState);
    scanAndRegister(format, path);
    const std::vector<float> proj = playProject(pluginType, suiteState);
    const bool same = maxDiff(ctlProj, ctlProj2) == 0.0;
    std::printf("# %s in a reopened project: peak %g (suite bundle %g)\n", file.c_str(), static_cast<double>(peak(proj)),
                static_cast<double>(peak(ctlProj)));
    expect(!proj.empty() && finite(proj) && (peak(proj) > 1e-4f || peak(ctlProj) <= 1e-4f) && (!same || maxDiff(proj, ctlProj) == 0.0),
           name("a project made with the suite bundle plays the same with the single").c_str());
  }
}

}  // namespace

// The assets the singles carry: unpacked once into the cache, byte for byte the source assets.
void testEmbeddedAssets(const std::string& cache) {
  const fs::path base = fs::path(cache) / "gridline" / "plugin-assets";
  std::error_code ec;
  fs::path dir;
  for (const auto& e : fs::directory_iterator(base, ec))
    if (fs::exists(e.path() / ".complete", ec)) dir = e.path();
  expect(!dir.empty(), "singles: the embedded assets were unpacked into the cache");
  if (dir.empty()) return;
  int same = 0, files = 0;
  for (const char* rel : {"fonts/Inter-Regular.ttf", "fonts/Inter-SemiBold.ttf", "fonts/Inter-Bold.ttf", "fonts/Inter-Italic.ttf",
                          "fonts/JetBrainsMono-Regular.ttf", "fonts/JetBrainsMono-Bold.ttf", "i18n/de.po", "i18n/ja.po", "i18n/gridline.pot"}) {
    ++files;
    auto read = [](const fs::path& f) {
      std::ifstream in(f, std::ios::binary);
      return std::string(std::istreambuf_iterator<char>(in), {});
    };
    const std::string a = read(dir / rel), b = read(fs::path(GRIDLINE_SOURCE_ASSETS_DIR) / rel);
    if (!a.empty() && a == b) ++same;
    else std::printf("# %s differs\n", rel);
  }
  expect(same == files, "singles: fonts and translations unpacked byte for byte");
  int leftovers = 0;
  for (const auto& e : fs::directory_iterator(base, ec))
    if (e.path().filename().string().find(".tmp-") != std::string::npos) ++leftovers;
  expect(leftovers == 0, "singles: no half-unpacked folder is left");
}

int main() {
  const std::string& hermetic = test::hermeticTestEnv("k484-singles");
  const std::string cache = hermetic + "/cache";
  platform::setEnv("XDG_CACHE_HOME", cache.c_str());  // the embedded assets unpack into the test's folder
  platform::setEnv("GRIDLINE_ASSETS", "");  // (never a developer's assets folder: the singles' own)
  // GRIDLINE_SINGLES_FILES (environment): another list, e.g. every single file of a full build.
  const char* list = std::getenv("GRIDLINE_SINGLES_FILES");
  const std::vector<std::string> files = split(list && *list ? list : GRIDLINE_SINGLES_FILES, '|');
  std::printf("# %zu single files\n", files.size());
  expect(!files.empty(), "the build made single files");
  for (const auto& f : files) testFile(f);
  testEmbeddedAssets(cache);
  return finish();
}
