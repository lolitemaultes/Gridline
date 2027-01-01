// Gridline: K-525 (GitHub #101, #93 item 4): more than 10 effect slots on a mixer track (up to 50).
//  * edits: an effect goes into slot 11..50 (Document, the wheel step, a drop onto a full track); undo;
//    a move past slot 10 takes its automation and links along;
//  * the AI tools and the Lua API reach slots past 10 (and refuse 51);
//  * save / load: slots past 10 survive; a track with at most 10 slots saves as today; controller
//    links from and plugin windows of slot 11+ survive;
//  * the engine plays slot 11+ (and compensates its latency) with no allocation in process();
//  * FL export: FL has 10 slots: what is past them is left out with a line in the report.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <new>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/Document.h"
#include "core/EffectSlots.h"
#include "core/Json.h"
#include "core/Macros.h"
#include "core/Mcp.h"
#include "core/MixerOps.h"
#include "core/Params.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/ProjectScript.h"
#include "core/flp/FlpExport.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"

// ---- allocation counter (the audio thread never allocates) ----
namespace {
thread_local bool gCount = false;
std::atomic<long> gAllocs{0};
}  // namespace
void* operator new(std::size_t n) {
  if (gCount) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (gCount) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"  // the replaced operator new is malloc
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#include "AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

using namespace gl;

namespace {

const char* const kFx[] = {"gl.eq",      "gl.comp",  "gl.dist",    "gl.chorus", "gl.delay",     "gl.reverb", "gl.phaser",
                           "gl.filter",  "gl.stereo", "gl.limiter", "gl.transient", "gl.flanger", "gl.autopan", "gl.bitcrush"};

ObjectId insert1(const Document& d) { return d.song().mixer[1].id; }
const MixerTrack& track(const Document& d, ObjectId id) { return *d.song().mixerTrack(id); }
int filled(const MixerTrack& m) {
  int n = 0;
  for (const auto& s : m.slots) n += s.plugin.empty() ? 0 : 1;
  return n;
}
// Fills slots 0..n-1 of insert 1.
void fill(Document& d, int n) {
  for (int k = 0; k < n; ++k) d.setSlotPlugin(insert1(d), k, kFx[k % 14]);
}

void edits() {
  {  // an effect goes into slot 14 (index 13), one undo step takes it back
    Document d(makeEmptySong());
    const ObjectId mt = insert1(d);
    expect(d.setSlotPlugin(mt, 13, "gl.eq"), "an effect goes into slot 14");
    expect(track(d, mt).slots.size() >= 14 && track(d, mt).slots[13].plugin.type == "gl.eq", "the track holds it");
    expect(d.setSlotPlugin(mt, 49, "gl.comp"), "slot 50 is the last one");
    expect(!d.setSlotPlugin(mt, 50, "gl.comp"), "slot 51 is refused");
    d.undo();
    d.undo();
    expect(track(d, mt).slots.size() == 10 && filled(track(d, mt)) == 0, "undo takes both back (the track has 10 slots again)");
    d.redo();
    expect(track(d, mt).slots.size() >= 14 && track(d, mt).slots[13].plugin.type == "gl.eq", "redo brings slot 14 back");
  }
  {  // a move past slot 10 takes its automation and controller links along
    Document d(makeEmptySong());
    const ObjectId mt = insert1(d);
    fill(d, 14);
    expect(filled(track(d, mt)) == 14, "14 effects on one track");
    const ParamId p13 = slotParam(mt, 13, 0);
    d.editSong("auto", [&](Song& x) {
      AutomationClip c;
      c.id = x.allocateId();
      c.owner = p13.owner;
      c.index = p13.index;
      c.points.push_back(AutoPoint{});
      x.automations.push_back(c);
    });
    expect(d.moveSlot(mt, 13, 2), "slot 14 moves to slot 3");
    expect(track(d, mt).slots[2].plugin.type == "gl.bitcrush" && track(d, mt).slots[13].plugin.type == "gl.autopan", "the effects shift");
    expect(!d.song().automations.empty() && d.song().automations[0].index == slotParam(mt, 2, 0).index, "its automation follows it");
    expect(d.moveSlot(mt, 2, 13), "and back to slot 14");
    expect(!d.song().automations.empty() && d.song().automations[0].index == p13.index, "the automation is back on slot 14");
  }
  {  // a macro knob drives a control of slot 14; the link follows the effect and survives save / load
    Document d(makeEmptySong());
    const ObjectId mt = insert1(d);
    fill(d, 14);
    expect(macro::link(d, slotParam(mt, 13, 0), mt, 0), "macro 1 drives a control of slot 14");
    d.moveSlot(mt, 13, 0);
    expect(macro::links(d.song(), mt, 0).size() == 1 && macro::links(d.song(), mt, 0)[0]->index == slotParam(mt, 0, 0).index,
           "the macro link follows the effect to slot 1");
    d.moveSlot(mt, 0, 13);
    Song back;
    expect(songFromJson(songToJson(d.song()), back) && macro::links(back, mt, 0).size() == 1 &&
               macro::links(back, mt, 0)[0]->index == slotParam(mt, 13, 0).index,
           "the macro link on slot 14 survives save / load");
  }
  {  // the wheel step works past slot 10
    Document d(makeEmptySong());
    const ObjectId mt = insert1(d);
    fill(d, 14);
    expect(mixops::stepSlot(d, mt, 11, 1) == 12, "the wheel moves slot 12 down to slot 13");
    expect(track(d, mt).slots[12].plugin.type == "gl.flanger", "the effect is there");
  }
  {  // a copy dropped onto a full track: the effects below move down, the track grows
    Document d(makeEmptySong());
    const ObjectId mt = insert1(d), other = d.song().mixer[2].id;
    fill(d, 10);
    d.setSlotPlugin(other, 0, "gl.reverb");
    expect(mixops::moveSlotTo(d, other, 0, mt, 3, true), "a copy fits onto a full track");
    expect(filled(track(d, mt)) == 11 && track(d, mt).slots[3].plugin.type == "gl.reverb" && track(d, mt).slots[10].plugin.type == "gl.limiter",
           "the effects below it move down into slot 11");
  }
}

// The effect list (the Slots view, A): the wheel over an effect moves it past its neighbouring effect,
// whatever empty slots lie between (the list shows no empty rows); the list's ends stop it.
void listStep() {
  Document d(makeEmptySong());
  const ObjectId mt = insert1(d);
  d.setSlotPlugin(mt, 0, "gl.eq");
  d.setSlotPlugin(mt, 3, "gl.comp");
  d.setSlotPlugin(mt, 12, "gl.reverb");  // slot 13: past the first ten
  auto order = [&] {
    std::string o;
    for (const auto& es : track(d, mt).slots)
      if (!es.plugin.empty()) o += (o.empty() ? "" : " ") + es.plugin.type;
    return o;
  };
  const size_t h0 = d.history().position();
  const int a = mixops::stepEffect(d, mt, 3, 1);
  expect(order() == "gl.eq gl.reverb gl.comp", "list: wheel down moves the Compressor past the Reverb (over 8 empty slots)");
  expect(a >= 0 && static_cast<size_t>(a) < track(d, mt).slots.size() && track(d, mt).slots[static_cast<size_t>(a)].plugin.type == "gl.comp",
         "list: it returns the slot the effect ends in");
  expect(d.history().position() == h0 + 1, "list: one undo step");
  const int b = mixops::stepEffect(d, mt, a, 1);
  expect(b == a && order() == "gl.eq gl.reverb gl.comp", "list: the last effect does not move down");
  const int top = mixops::stepEffect(d, mt, a, -2);
  expect(order() == "gl.comp gl.eq gl.reverb" && top == 0, "list: two notches up go past two effects, to the top");
  expect(mixops::stepEffect(d, mt, 0, -1) == 0 && order() == "gl.comp gl.eq gl.reverb", "list: the first effect does not move up");
  expect(mixops::stepEffect(d, mt, 5, 1) == 5, "list: an empty slot does not move");
  d.undo();
  expect(order() == "gl.eq gl.reverb gl.comp", "list: undo takes back that move (one step per call)");
  // the list's add row puts an effect after the last one, not in a gap above it
  expect(fxslots::endSlot(track(d, mt)) == 13, "add row: after the last effect (slot 14), not in the gap at slot 2");
  Document f(makeEmptySong());
  const ObjectId fm = insert1(f);
  expect(fxslots::endSlot(track(f, fm)) == 0, "add row: an empty track starts at slot 1");
  for (int k = 0; k < kMaxEffectSlots; ++k) f.setSlotPlugin(fm, k, kFx[k % 14]);
  expect(fxslots::endSlot(track(f, fm)) == -1, "add row: none when all 50 are taken");
  f.setSlotPlugin(fm, 7, "");
  expect(fxslots::endSlot(track(f, fm)) == 7, "add row: slot 50 taken, the gap at slot 8");
}

void tools() {
  Document d(makeEmptySong());
  const ObjectId mt = insert1(d);
  fill(d, 10);
  script::SimpleProjectHost host(d);
  mcp::Environment env(d, host);
  double fakeNow = 1000.0;
  env.now = [&fakeNow] { return fakeNow += 0.5; };
  mcp::Session session(env);
  session.handle(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"t","version":"1"}}})");
  session.handle(R"({"jsonrpc":"2.0","method":"notifications/initialized"})");
  session.handle(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"add_plugin","arguments":{"mixer":1,"plugin":"gl.delay"}}})");
  expect(track(d, mt).slots.size() >= 11 && track(d, mt).slots[10].plugin.type == "gl.delay", "AI tool: add_plugin on a full track uses slot 11");
  session.handle(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"add_plugin","arguments":{"mixer":1,"slot":20,"plugin":"gl.reverb"}}})");
  expect(track(d, mt).slots.size() >= 20 && track(d, mt).slots[19].plugin.type == "gl.reverb", "AI tool: add_plugin into slot 20");
  const float before = track(d, mt).slots[19].mix;
  session.handle(R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"set_parameter","arguments":{"mixer":1,"slot":20,"param":"mix","value":0.25}}})");
  (void)before;
  const std::string r5 = session.handle(R"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"remove_plugin","arguments":{"mixer":1,"slot":20}}})");
  expect(track(d, mt).slots.size() < 20 || track(d, mt).slots[19].plugin.empty(), "AI tool: remove_plugin from slot 20");
  (void)r5;

  script::Vm vm;
  script::openProjectApi(vm, host);
  auto run = [&](const std::string& code) {
    const script::ProjectRunResult r = script::runProject(vm, host, code, "test", "script: test");
    return r.ok ? std::string() : (r.error.empty() ? std::string("?") : r.error);
  };
  auto eval = [&](const std::string& e) {
    vm.clearLog();
    const std::string err = run("print(" + e + ")");
    return !err.empty() ? "ERR " + err : vm.log().empty() ? std::string() : vm.log().back();
  };
  expect(run("project.mixer.setSlot(1, 14, 'gl.chorus')").empty() && track(d, mt).slots.size() >= 14 &&
             track(d, mt).slots[13].plugin.type == "gl.chorus",
         "Lua: setSlot(1, 14) puts an effect into slot 14");
  expect(eval("project.mixer.slot(1, 14).type") == "gl.chorus", "Lua: slot(1, 14) reads it");
  expect(std::atoi(eval("project.mixer.slotCount(1)").c_str()) >= 14, "Lua: slotCount is the track's own count");
  const std::string e51 = run("project.mixer.setSlot(1, 51, 'gl.chorus')");
  expect(e51.find("1..50") != std::string::npos, "Lua: slot 51 is refused (effect slots are 1..50)");
}

// A song whose insert 1 holds `n` effects in a list of `size` slots (built directly, as a file would).
Song songWith(int n, int size) {
  Song s = makeEmptySong();
  s.mixer[1].slots.assign(static_cast<size_t>(size), EffectSlot{});
  for (int k = 0; k < n; ++k) s.mixer[1].slots[static_cast<size_t>(k)].plugin = defaultPluginState(kFx[k % 14]);
  return s;
}

size_t savedSlots(const Song& s, size_t mixer) {
  const Json j = songToJson(s);
  const Json* mx = j.find("mixer");
  if (!mx || mx->array.size() <= mixer) return 0;
  const Json* sl = mx->array[mixer].find("slots");
  return sl ? sl->array.size() : 0;
}

void saveLoad() {
  {
    const Song s = songWith(14, 14);
    Song back;
    expect(songFromJson(songToJson(s), back), "a 14-slot project loads");
    expect(back.mixer[1].slots.size() >= 14 && filled(back.mixer[1]) == 14, "all 14 effects load");
    expect(back.mixer[1].slots[13].plugin.type == "gl.bitcrush", "slot 14 keeps its effect");
    expect(jsonStringify(songToJson(back), 0) == jsonStringify(songToJson(s), 0), "and saves the same again");
  }
  expect(savedSlots(songWith(3, 10), 1) == 10, "a track with 3 effects saves its 10 slots, as today");
  expect(savedSlots(songWith(10, 10), 1) == 10, "a full track of 10 saves 10 slots, as today");
  expect(savedSlots(songWith(12, 20), 1) == 12, "a list of 20 with 12 effects saves 12 slots (no empty tail)");
  expect(savedSlots(songWith(0, 20), 1) == 10, "never fewer than 10 slots in the file");
  // The save notice (an older Gridline opens only the first 10 slots of a track).
  expect(!fxslots::usesMoreThanDefault(songWith(10, 20)), "no notice: every effect within the first 10 slots");
  expect(fxslots::usesMoreThanDefault(songWith(11, 11)), "a notice: an effect in slot 11");
  {  // a controller in slot 13 drives the volume of insert 2; its plugin window on slot 13 is open
    Song s = songWith(12, 13);
    s.mixer[1].slots[12].plugin = defaultPluginState("gl.xyctl");
    ModLink l;
    l.sourceOwner = s.mixer[1].id;
    l.sourceSlot = 12;
    l.owner = s.mixer[2].id;
    l.index = static_cast<uint32_t>(MixerParam::Volume);
    s.modLinks.push_back(l);
    s.pluginWindows.push_back({s.mixer[1].id, 12});
    Song back;
    expect(songFromJson(songToJson(s), back), "the project with a controller in slot 13 loads");
    expect(back.modLinks.size() == 1 && back.modLinks[0].sourceSlot == 12, "the link from slot 13 survives save / load");
    expect(back.pluginWindows.size() == 1 && back.pluginWindows[0].slot == 12, "the open window of slot 13 survives save / load");
  }
}

// Insert 1 plays a synth; `slot` holds a distortion (and slot 14 a limiter, for its latency).
struct Rig {
  static constexpr double kSr = 48000.0;
  static constexpr int kBlock = 256;
  Document d{makeEmptySong()};
  ObjectId mt = kNoId;
  Rig() {
    mt = insert1(d);
    const ObjectId ch = d.addChannel("Lead", "gl.synth");
    d.routeChannel(ch, mt);
    d.editSong("notes", [&](Song& x) {
      Pattern& p = x.patterns[0];
      std::vector<uint8_t> steps(16, 0);
      for (int i = 0; i < 16; i += 2) steps[static_cast<size_t>(i)] = 110;
      p.steps[ch] = steps;
      Clip c;
      c.id = x.allocateId();
      c.pattern = p.id;
      x.playlist.push_back(c);
    });
  }
  // Renders `frames`; returns the samples and counts allocations inside process().
  std::vector<float> render(int frames, long& allocs) {
    ProgramBuilder b;
    b.setSampleRate(kSr);
    AudioEngine eng{kSr};
    eng.setProgram(b.build(d.song()));
    eng.setMode(PlayMode::Pattern);
    eng.setPattern(d.song().patterns[0].id);
    eng.play();
    std::vector<float> out;
    out.reserve(static_cast<size_t>(frames) * 2 + kBlock * 2);
    std::vector<float> L(kBlock), R(kBlock);
    allocs = 0;
    for (int n = 0; n < frames; n += kBlock) {
      gAllocs = 0;
      gCount = true;
      eng.process(L.data(), R.data(), kBlock);
      gCount = false;
      if (n >= kBlock * 8) allocs += gAllocs.load();  // (the first blocks may start voices / caches)
      out.insert(out.end(), L.begin(), L.end());
    }
    return out;
  }
};

void engine() {
  Rig r;
  long a0 = 0, a1 = 0;
  for (int k = 0; k < 13; ++k) r.d.setSlotPlugin(r.mt, k, "gl.utility");  // 13 effects that leave the sound alone
  const std::vector<float> plain = r.render(48000, a0);
  expect(r.d.setSlotPlugin(r.mt, 13, "gl.dist"), "a distortion goes into slot 14");
  const std::vector<float> dist = r.render(48000, a1);
  double diff = 0;
  for (size_t i = 0; i < plain.size() && i < dist.size(); ++i) diff += std::fabs(plain[i] - dist[i]);
  float peak = 0;
  for (float v : plain) peak = std::max(peak, std::fabs(v));
  std::printf("# peak %.4f diff %.4f\n", static_cast<double>(peak), diff);
  expect(peak > 0.01f, "the synth plays through 13 effects");
  expect(diff > 1.0, "slot 14 is heard");
  expect(a1 == 0, "no allocation in process() with 14 effects");
  {
    ProgramBuilder b;
    b.setSampleRate(Rig::kSr);
    r.d.setSlotPlugin(r.mt, 14, "gl.limiter");
    const auto prog = b.build(r.d.song());
    const int mi = r.d.song().mixerIndex(r.mt);
    expect(prog && mi >= 0 && prog->mixer[static_cast<size_t>(mi)].slots.size() >= 15, "the program holds 15 slots");
    expect(prog && mi >= 0 && prog->mixer[static_cast<size_t>(mi)].latOwn > 0, "the limiter in slot 15 counts for delay compensation");
  }
  {  // grow to 50 and back while nothing is allocated in process()
    for (int k = 15; k < 50; ++k) r.d.setSlotPlugin(r.mt, k, "gl.utility");
    long a2 = 0;
    r.render(24000, a2);
    expect(filled(track(r.d, r.mt)) == 50 && a2 == 0, "50 effects play with no allocation in process()");
  }
}

// The shipped templates and the demo song save to the same bytes as before K-525 (hashes taken with the
// build before it: FNV-1a 64 of jsonStringify(songToJson(loaded song), 2)).
uint64_t fnv(const std::string& t) {
  uint64_t h = 1469598103934665603ull;
  for (unsigned char c : t) h = (h ^ c) * 1099511628211ull;
  return h;
}
void sameBytes() {
  const struct {
    const char* file;
    uint64_t hash;
  } files[] = {
      {"assets/templates/Basics/Beat starter.gridline", 2407017340802335368ull},
      {"assets/templates/Basics/Empty with mixer tracks.gridline", 2997574650079768735ull},
      {"assets/templates/Mixing/Mixing desk.gridline", 7000620356775249181ull},
      {"assets/demo/Gridline.gridline.json", 1609654438664932004ull},
  };
  const std::string root = GL_SOURCE_DIR;
  for (const auto& f : files) {
    Song s;
    std::string err;
    const bool ok = loadProject(root + "/" + f.file, s, &err);
    const uint64_t h = ok ? fnv(jsonStringify(songToJson(s), 2)) : 0;
    std::printf("# %s %llu\n", f.file, static_cast<unsigned long long>(h));
    expect(ok && h == f.hash, (std::string("saves as before: ") + f.file).c_str());
  }
}

void flExport() {
  const Song s = songWith(14, 14);
  flp::Bytes out;
  flp::ExportReport rep;
  flp::ExportOptions o;
  o.useOrigin = false;
  expect(flp::exportFlp(s, out, rep, o), "a 14-effect track exports");
  bool said = false;
  for (const std::string& w : rep.warnings) said = said || (w.find("11") != std::string::npos && w.find("14") != std::string::npos && w.find("FL") != std::string::npos);
  expect(said, "the report says slots 11-14 are left out (FL has 10)");
  int written = 0;
  for (const auto& p : rep.plugins) written += p.where.rfind("insert 1 ", 0) == 0 ? 1 : 0;
  expect(written == 10, "10 effects of insert 1 are written");
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k525slots");
  edits();
  listStep();
  tools();
  saveLoad();
  engine();
  flExport();
  sameBytes();
  return finish();
}
