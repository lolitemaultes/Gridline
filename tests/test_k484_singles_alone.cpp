// Gridline tests — K-484: a single-plugin file works on its own. Each file of the sample (an
// instrument CLAP, an effect VST3, a Suite Mini CLAP) is copied into an empty folder, the way a
// user copies one plugin from a zip, and loaded from there through Gridline's own host with a
// fresh, empty cache: it needs nothing but system libraries (no other Gridline file, no library of
// the build, no optional system package such as JACK or ALSA a plugin never uses), the scan finds
// its one plugin in the copy, it renders sound, no file of the build's plugin folder is loaded, and
// its interface fonts and translations come out of the file itself. The one-bundle suites of the
// build need only system libraries too.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/Platform.h"
#include "core/PluginInfo.h"
#include "core/PluginSuite.h"
#include "core/Singles.h"
#include "engine/Effects.h"
#include "engine/Generators.h"
#include "host/Backend.h"
#include "host/HostedPlugins.h"
#include "host/PluginScan.h"

namespace fs = std::filesystem;
using namespace gl;

namespace {

constexpr double kSr = 48000.0;
constexpr int kBlock = 512;

std::vector<std::string> split(const std::string& s, char sep) {
  std::vector<std::string> v;
  size_t a = 0;
  while (a <= s.size()) {
    const size_t b = s.find(sep, a);
    const std::string part = s.substr(a, b == std::string::npos ? std::string::npos : b - a);
    if (!part.empty()) v.push_back(part);
    if (b == std::string::npos) break;
    a = b + 1;
  }
  return v;
}

std::string read(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

// The shared object inside a single: the file itself (CLAP on Linux, Windows) or the binary in a bundle.
[[maybe_unused]] fs::path binaryOf(const fs::path& copy) {
  if (fs::is_regular_file(copy)) return copy;
  for (const auto& e : fs::recursive_directory_iterator(copy))
    if (e.is_regular_file() && e.path().parent_path().parent_path().filename() == "Contents" &&
        e.path().parent_path().filename() != "Resources")
      return e.path();
  return {};
}

// ---- ELF: the libraries a shared object needs and its search paths (Linux, the BSDs; [[maybe_unused]]: macOS has no ELF) ----
struct Dynamic {
  bool ok = false;
  std::vector<std::string> needed, paths;  // DT_NEEDED; DT_RPATH and DT_RUNPATH
};

template <class T>
bool at(const std::string& b, uint64_t off, T& v) {
  if (off > b.size() || b.size() - off < sizeof(T)) return false;
  std::memcpy(&v, b.data() + off, sizeof(T));
  return true;
}

[[maybe_unused]] Dynamic dynamicOf(const fs::path& file) {
  Dynamic d;
  const std::string b = read(file);
  // 64-bit little-endian ELF only (the systems the singles build for).
  if (b.size() < 64 || b.compare(0, 4, "\x7f" "ELF") != 0 || b[4] != 2 || b[5] != 1) return d;
  uint64_t shoff = 0;
  uint16_t shentsize = 0, shnum = 0;
  if (!at(b, 0x28, shoff) || !at(b, 0x3a, shentsize) || !at(b, 0x3c, shnum) || shentsize < 64) return d;
  auto section = [&](uint16_t i, uint32_t& type, uint64_t& off, uint64_t& size, uint32_t& link) {
    const uint64_t h = shoff + uint64_t{i} * shentsize;
    return at(b, h + 4, type) && at(b, h + 24, off) && at(b, h + 32, size) && at(b, h + 40, link);
  };
  for (uint16_t i = 0; i < shnum; ++i) {
    uint32_t type = 0, link = 0;
    uint64_t off = 0, size = 0;
    if (!section(i, type, off, size, link) || type != 6 /* SHT_DYNAMIC */) continue;
    uint32_t stype = 0, slink = 0;
    uint64_t soff = 0, ssize = 0;
    if (!section(static_cast<uint16_t>(link), stype, soff, ssize, slink)) return d;
    auto str = [&](uint64_t o) {
      if (o >= ssize || soff + o >= b.size()) return std::string();
      return std::string(b.c_str() + soff + o);
    };
    for (uint64_t e = off; e + 16 <= off + size; e += 16) {
      int64_t tag = 0;
      uint64_t val = 0;
      if (!at(b, e, tag) || !at(b, e + 8, val) || tag == 0) break;
      if (tag == 1) d.needed.push_back(str(val));                      // DT_NEEDED
      if (tag == 15 || tag == 29) d.paths.push_back(str(val));         // DT_RPATH, DT_RUNPATH
    }
    d.ok = true;
  }
  return d;
}

// What a plugin may need from the system: the C and C++ runtimes, OpenGL and X11 for its window.
[[maybe_unused]] bool systemLibrary(const std::string& lib) {
#if !defined(__linux__)
  // The BSDs count their libraries' versions up on their own: by name. libexecinfo: backtrace(), of their base systems.
  static const std::set<std::string> names = {"libc", "libm", "libstdc++", "libgcc_s", "libpthread", "libthr", "libdl", "librt", "libGL",
                                              "libX11", "libc++", "libc++abi", "libcxxrt", "libexecinfo"};
  return names.count(lib.substr(0, lib.find(".so"))) > 0;
#else
  static const std::set<std::string> allowed = {"libc.so.6",      "libm.so.6",   "libstdc++.so.6", "libgcc_s.so.1", "libpthread.so.0",
                                                "libdl.so.2",     "librt.so.1",  "libGL.so.1",     "libX11.so.6",   "libc++.so.1",
                                                "libgcc_s.so"};
  return allowed.count(lib) || lib.rfind("ld-linux", 0) == 0 || lib.rfind("libc.musl-", 0) == 0;  // (Alpine's C runtime)
#endif
}

// The libraries a plugin file needs from the system, and its own search paths (ELF systems).
void checkDependencies(const fs::path& file, const std::string& label, const std::string& tag, [[maybe_unused]] bool bundle = false) {
#if defined(__linux__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
  auto name = [&](const char* s) { return tag + s; };
  const fs::path bin = binaryOf(file);
  const Dynamic d = dynamicOf(bin);
  expect(d.ok, name("is a shared object with a dynamic section").c_str());
  std::string extra;
  for (const auto& lib : d.needed)
    if (!systemLibrary(lib) && !(bundle && lib.rfind("libsndio.", 0) == 0))  // (the BSDs' MIDI; the bundles are for tests only)
      extra += " " + lib;
  if (!extra.empty()) std::printf("# %s needs:%s\n", label.c_str(), extra.c_str());
  expect(d.ok && extra.empty(), name("needs only the C/C++ runtimes, OpenGL and X11 from the system").c_str());
  for (const auto& p : d.paths) std::printf("# %s searches: %s\n", label.c_str(), p.c_str());
  bool ownPath = false;
#if defined(__linux__)
  ownPath = !d.paths.empty();
#else
  // Where the BSDs' packages put their libraries (NetBSD's linker looks there only when told so).
  static const std::set<std::string> system = {"", "/usr/lib", "/usr/local/lib", "/usr/pkg/lib", "/usr/X11R6/lib", "/usr/X11R7/lib"};
  for (const auto& p : d.paths)
    for (const auto& one : split(p, ':')) ownPath = ownPath || !system.count(one);
#endif
  expect(!ownPath, name("has no library search path of its own (RPATH, RUNPATH)").c_str());
#else
  (void)file, (void)label, (void)tag;
#endif
}

// The files this process has mapped (Linux).
[[maybe_unused]] std::vector<std::string> mappedFiles() {
  std::vector<std::string> v;
  std::ifstream f("/proc/self/maps");
  for (std::string line; std::getline(f, line);) {
    const size_t slash = line.find('/');
    if (slash != std::string::npos) v.push_back(line.substr(slash));
  }
  return v;
}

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

std::string pluginKey(const std::string& format, const suite::Member& m) {
  if (format == "clap") return m.clapId;
  char buf[40];
  std::snprintf(buf, sizeof buf, "%08X%08X%08X%08X", m.vst3Uid[0], m.vst3Uid[1], m.vst3Uid[2], m.vst3Uid[3]);
  return buf;
}

// Renders a note (instrument) or a tone through it (effect); returns the output's peak, -1 when not finite.
float renderPeak(const std::string& pluginType, bool instrument) {
  PluginState st = defaultPluginState(pluginType);
  std::unique_ptr<Generator> gen;
  std::unique_ptr<Effect> fx;
  host::HostedInstance* hi = nullptr;
  if (instrument) {
    gen = createGenerator(pluginType);
    if (gen) gen->prepareHost(st, kSr), hi = host::hostedInstance(gen.get());
  } else {
    fx = createEffect(pluginType);
    if (fx) fx->prepareHost(st, kSr), hi = host::hostedInstance(fx.get());
  }
  if (!hi) return -2;
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  ctx.ppq = 96;
  float peak = 0;
  bool finite = true;
  std::vector<float> l(kBlock), r(kBlock);
  for (int blk = 0; blk < 64; ++blk) {
    if (instrument) {
      std::fill(l.begin(), l.end(), 0.f), std::fill(r.begin(), r.end(), 0.f);
      if (blk == 20) gen->noteOn(1, 60, 1.0f, 0);  // (after the idle blocks a host gives after loading)
      gen->process(st, ChannelAux{}, ctx, l.data(), r.data(), kBlock);
    } else {
      for (int k = 0; k < kBlock; ++k) {
        l[static_cast<size_t>(k)] = 0.5f * std::sin(static_cast<float>(blk * kBlock + k) * 0.03f);
        r[static_cast<size_t>(k)] = 0.5f * std::sin(static_cast<float>(blk * kBlock + k) * 0.031f);
      }
      fx->processAux(st, ChannelAux{}, ctx, l.data(), r.data(), kBlock);
    }
    host::UiUpdate u;
    hi->pumpUi(u);
    for (int k = 0; k < kBlock; ++k) {
      const float a = l[static_cast<size_t>(k)], b = r[static_cast<size_t>(k)];
      finite = finite && std::isfinite(a) && std::isfinite(b);
      peak = std::max(peak, std::max(std::fabs(a), std::fabs(b)));
    }
  }
  return finite ? peak : -1;
}

void testAlone(const fs::path& original, const fs::path& folder, const std::string& caches) {
  const std::string tag = "alone " + original.filename().string() + ": ";
  auto name = [&](const char* s) { return tag + s; };
  const std::string format = original.extension() == ".clap" ? "clap" : "vst3";
  const suite::Member* m = memberOfFile(original);
  expect(m && fs::exists(original), name("is a built suite member").c_str());
  if (!m || !fs::exists(original)) return;

  // An empty folder per file, the copy's own name: <folder>/<File>.<ext>, nothing beside it.
  const fs::path dir = folder / (format + "-" + original.stem().string());
  fs::create_directories(dir);
  // A cache of its own, empty: with a shared one the first file's fonts would pass for every other's.
  const std::string cache = caches + "/" + format + "-" + original.stem().string();
  expect(!fs::exists(cache), name("its cache is empty before it loads").c_str());
  platform::setEnv("XDG_CACHE_HOME", cache.c_str());
  const fs::path copy = dir / original.filename();
  fs::copy(original, copy, fs::copy_options::recursive);
  size_t entries = 0;
  for ([[maybe_unused]] const auto& e : fs::directory_iterator(dir)) ++entries;
  expect(entries == 1, name("the folder holds the plugin and nothing else").c_str());

  checkDependencies(copy, original.filename().string(), tag);

  // The host finds its one plugin in the copy, and plays it from there.
  const host::ScanResult r = host::findFormat(format)->scanInProcess(copy.string());
  if (!r.ok) std::printf("# scan error: %s\n", r.error.c_str());
  expect(r.ok && r.classes.size() == 1 && r.classes[0].uid == pluginKey(format, *m), name("scan finds its one plugin in the copy").c_str());
  if (!r.ok || r.classes.empty()) return;
  host::registerScanResult(r);
  const float peak = renderPeak(format + ":" + pluginKey(format, *m), m->instrument);
  std::printf("# %s peak %.4f\n", original.filename().string().c_str(), static_cast<double>(peak));
  // A sample player is silent until a sample is loaded (as built in), and Sample Keys until it is
  // pointed at a sound set (none ship with Gridline); they still render, finite.
  if (m->instrument && ((m->info && m->info->usesSample) || m->type == "gl.samplekeys"))
    expect(peak >= 0, name("loads from the copy and renders (a sample player: silent without a sample, finite)").c_str());
  else
    expect(peak > 1e-3f, name("loads from the copy and makes sound (finite)").c_str());

  // K-480: a single leaves the measured head's data out. With Head: Measured and Headphones (3D) set on this computer it
  // plays as before, not silence and not something else.
  if (!m->instrument) {
    const fs::path cfg = fs::path(platform::configRoot()) / "gridline" / "settings.json";
    const std::string before = read(cfg);
    fs::create_directories(cfg.parent_path());
    std::ofstream(cfg) << "{\"format\": \"gridline-settings\", \"values\": {\"audio.listenOn\": \"headphones\", \"audio.headphoneHead\": \"measured\"}}";
    const float with = renderPeak(format + ":" + pluginKey(format, *m), false);
    expect(with == peak, name("sounds the same with the measured head chosen, which it does not carry").c_str());
    expect(read(cfg).find("measured") != std::string::npos, name("... and the choice stays in the settings").c_str());
    if (before.empty()) fs::remove(cfg);
    else std::ofstream(cfg) << before;
  }

#if defined(__linux__)
  bool fromCopy = false, fromBuild = false;
  const std::string copyBin = fs::weakly_canonical(binaryOf(copy)).string();
  const std::string buildPlugins = fs::weakly_canonical(GRIDLINE_PLUGIN_DIR).string() + "/";
  for (const auto& f : mappedFiles()) {
    fromCopy = fromCopy || f == copyBin;
    if (f.rfind(buildPlugins, 0) == 0) fromBuild = true, std::printf("# mapped from the build: %s\n", f.c_str());
  }
  expect(fromCopy, name("the code running is the copy's").c_str());
  expect(!fromBuild, name("no file of the build's plugin folder is loaded").c_str());
#endif

  // Its fonts and translations: unpacked from the file into its own cache.
  const fs::path assets = fs::path(cache) / "gridline" / "plugin-assets";
  bool fonts = false;
  if (fs::is_directory(assets))
    for (const auto& e : fs::recursive_directory_iterator(assets))
      if (e.is_regular_file() && e.path().extension() == ".ttf") fonts = true;
  expect(fonts, name("its interface fonts come out of the file itself").c_str());
}

}  // namespace

int main() {
  const std::string& hermetic = test::hermeticTestEnv("k484-alone");
  const std::string caches = hermetic + "/cache";
  platform::setEnv("GRIDLINE_ASSETS", "");
  platform::setEnv("HOME", hermetic.c_str());  // (no ~/.local/share/gridline/assets to fall back on)
  // GRIDLINE_SINGLES_ALONE_FILES (environment): other files to check the same way.
  const char* list = std::getenv("GRIDLINE_SINGLES_ALONE_FILES");
  const std::vector<std::string> files = split(list && *list ? list : GRIDLINE_SINGLES_ALONE, '|');
  expect(!files.empty(), "alone: files to check");
  const fs::path folder = fs::path(hermetic) / "plugins";
  for (const auto& f : files) testAlone(fs::path(f), folder, caches);
  // The one-bundle suites (kept for moving from them): the same system libraries only.
  for (const auto& f : split(GRIDLINE_SUITE_BUNDLES, '|'))
    checkDependencies(fs::path(f), fs::path(f).filename().string(), "suite bundle " + fs::path(f).filename().string() + ": ", true);
  return finish();
}
