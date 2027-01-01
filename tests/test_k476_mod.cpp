// Gridline - K-476 M1: the modulation layer (core/ModLayer.h): sources, link ids, the per-knob index,
// the reverse query, revision, canLink, depth text, edits as undo steps, paths and commands, colours,
// a plugin's own (Local) sources through a provider, and old projects read without a change.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <new>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/GsfPath.h"
#include "core/Json.h"
#include "core/Lfo.h"
#include "core/Macros.h"
#include "core/ModLayer.h"
#include "core/Params.h"
#include "core/PluginParams.h"
#include "core/Project.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"

static std::atomic<long> gAllocs{0};
static std::atomic<bool> gCounting{false};
void* operator new(std::size_t n) {
  if (gCounting.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (gCounting.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#include "AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

using namespace gl;

namespace {

bool near(double a, double b, double tol = 1e-4) { return std::fabs(a - b) <= tol; }

struct Rig {
  Document d{makeEmptySong()};
  ObjectId lead = kNoId, pad = kNoId, t1 = kNoId, t2 = kNoId;
  Rig() {
    lead = d.addChannel("Lead", "gl.synth");
    pad = d.addChannel("Pad", "gl.synth");
    t1 = d.song().mixer[1].id;
    t2 = d.song().mixer[2].id;
    d.routeChannel(lead, t1);
    d.routeChannel(pad, t2);
    d.editSong("fx", [&](Song& s) {
      s.mixer[1].slots[0].plugin = defaultPluginState("gl.filter");
      s.mixer[2].slots[0].plugin = defaultPluginState("gl.peakctl");
    });
  }
  ParamId cutoff() const { return channelPluginParam(lead, pp::SynCutoff); }
};

std::string fixturePath(const char* name) {
  for (const std::string pre : {"tests/fixtures/", "../tests/fixtures/", "../../tests/fixtures/"})
    if (std::ifstream(pre + name)) return pre + name;
  return std::string(GL_SOURCE_DIR) + "/tests/fixtures/" + name;
}

// ---------------------------------------------------------------- 1. sources, ids, linksOn

void testLinksOn() {
  Rig r;
  const ObjectId a = lfo::addNew(r.d);
  const ObjectId c = lfo::addNew(r.d, LfoKind::Chaos);
  lfo::link(r.d, a, r.cutoff(), 0.3f);
  lfo::link(r.d, c, r.cutoff(), -0.2f);
  macro::link(r.d, r.cutoff(), r.lead, 2);  // the target's one other song link
  {
    ControllerLink m;
    m.cc = 74, m.owner = r.cutoff().owner, m.index = r.cutoff().index, m.min = 0.1f, m.max = 0.6f;
    r.d.editSong("midi", [&](Song& s) { s.links.push_back(m); });
  }
  mod::LinkView v[8];
  const int n = mod::linksOn(r.d, r.cutoff(), v, 8);
  expect(n == 4, "a knob with two board links, a macro link and a MIDI link lists four links");
  if (n == 4) {
    expect(v[0].src.kind == mod::ModKind::Lfo && v[1].src.kind == mod::ModKind::Chaos && v[2].src.kind == mod::ModKind::Macro &&
               v[3].src.kind == mod::ModKind::Midi,
           "in the song's order: board links, the other song link, MIDI");
    expect(near(v[0].depth, 0.3) && near(v[1].depth, -0.2) && v[0].around && v[1].around, "board links: their signed amount, around the knob");
    const ModLink* ml = findModLink(r.d.song(), r.cutoff().owner, r.cutoff().index);
    expect(ml && near(v[2].depth, ml->max - ml->min) && !v[2].around, "a macro link: max - min");
    expect(near(v[3].depth, 0.5) && near(v[3].lo, 0.1) && near(v[3].hi, 0.6), "a MIDI link: its range");
    std::set<mod::LinkId> ids;
    for (int k = 0; k < n; ++k) ids.insert(v[k].id);
    expect(ids.size() == 4 && !ids.count(0), "every link has its own id");
    expect(v[0].src == mod::boardSource(r.d.song(), a) && v[2].src == mod::macroSource(r.lead, 2), "sources as the layer names them");
    // Ids survive a save and load (they are derived, not stored).
    Song back;
    expect(songFromJson(songToJson(r.d.song()), back), "it saves and loads");
    mod::LinkView w[8];
    const int m = mod::linksOn(back, r.cutoff(), w, 8);
    bool same = m == n;
    for (int k = 0; same && k < n; ++k) same = w[k].id == v[k].id;
    expect(same, "the same link ids after a save and load");
  }
  expect(mod::linksOn(r.d, r.cutoff(), v, 2) == 4, "a short array still tells how many there are");
  expect(mod::linksOn(r.d, channelParam(r.pad, ChannelParam::Pan), v, 8) == 0, "a knob nothing moves lists none");
  // Lo/hi around the present value.
  r.d.setParam(r.cutoff(), describeParam(r.d.song(), r.cutoff())->fromNormalized(0.5), false);
  mod::linksOn(r.d, r.cutoff(), v, 8);
  expect(near(v[0].lo, 0.2, 1e-3) && near(v[0].hi, 0.8, 1e-3), "a board link swings 0.3 either way of the knob at 0.5");
}

// ---------------------------------------------------------------- 2. revision, index, no allocation

void testRevisionAndIndex() {
  Rig r;
  const ObjectId a = lfo::addNew(r.d);
  lfo::link(r.d, a, r.cutoff(), 0.3f);
  const uint64_t r0 = mod::revision(r.d);
  expect(r0 == mod::revision(r.d), "the revision holds while nothing changes");
  r.d.setParam(channelParam(r.pad, ChannelParam::Volume), 0.5, false);
  expect(mod::revision(r.d) == r0, "a knob's value change is not a link change");
  lfo::link(r.d, a, channelParam(r.pad, ChannelParam::Pan), 0.1f);
  const uint64_t r1 = mod::revision(r.d);
  expect(r1 != r0, "a new link moves the revision");
  r.d.editLfoLink(a, r.cutoff(), "amount", [](ModLink& l) { l.amount = 0.4f; });
  expect(mod::revision(r.d) != r1, "an edited link moves the revision");
  // The per-frame queries allocate nothing once the index is built.
  mod::LinkView v[8];
  ParamId t[8];
  mod::linksOn(r.d, r.cutoff(), v, 8);
  gAllocs = 0;
  gCounting = true;
  int sum = 0;
  for (int k = 0; k < 1000; ++k) {
    sum += mod::linksOn(r.d, r.cutoff(), v, 8);
    sum += mod::targetsOf(r.d, mod::boardSource(r.d.song(), a), t, 8);
    sum += static_cast<int>(mod::revision(r.d) & 1);
  }
  gCounting = false;
  expect(sum >= 3000 && gAllocs.load() == 0, "linksOn, targetsOf and revision allocate nothing per call");
  if (gAllocs.load()) std::printf("# %ld allocations\n", gAllocs.load());
}

// A new document in the same place (same address, same revision number) gets its own answers.
void testRecycledDocument() {
  Rig r;
  const ObjectId a = lfo::addNew(r.d);
  lfo::link(r.d, a, r.cutoff(), 0.3f);
  Song with = r.d.song();
  Song without = with;
  without.modLinks.clear();
  std::optional<Document> od;
  od.emplace(with);
  mod::LinkView v[4];
  const int n1 = mod::linksOn(*od, r.cutoff(), v, 4);
  od.reset();
  od.emplace(without);
  const int n2 = mod::linksOn(*od, r.cutoff(), v, 4);
  expect(n1 == 1 && n2 == 0, "a document made where another was never sees the old one's links");
}

// ---------------------------------------------------------------- 3. targetsOf

void testTargetsOf() {
  Rig r;
  const ObjectId a = lfo::addNew(r.d);
  lfo::link(r.d, a, r.cutoff(), 0.3f);
  lfo::link(r.d, a, mixerParam(r.t1, MixerParam::Pan), 0.1f);
  macro::link(r.d, channelPluginParam(r.pad, pp::SynResonance), r.pad, 0);
  macro::link(r.d, channelParam(r.pad, ChannelParam::Pan), r.pad, 0);
  ParamId t[8];
  const int n = mod::targetsOf(r.d, mod::boardSource(r.d.song(), a), t, 8);
  expect(n == 2 && t[0] == r.cutoff() && t[1] == mixerParam(r.t1, MixerParam::Pan), "an LFO drives its two knobs");
  const int m = mod::targetsOf(r.d, mod::macroSource(r.pad, 0), t, 8);
  expect(m == 2, "a macro drives its two knobs");
  expect(mod::targetsOf(r.d, mod::macroSource(r.pad, 1), t, 8) == 0, "an unused macro drives none");
}

// ---------------------------------------------------------------- 4. canLink

void testCanLink() {
  Rig r;
  const Song& s = r.d.song();
  const ObjectId a = lfo::addNew(r.d);
  std::string why, warn;
  expect(mod::canLink(s, mod::boardSource(s, a), r.cutoff(), &why, &warn) && warn.empty(), "an LFO can move a cutoff knob");
  expect(!mod::canLink(s, mod::boardSource(s, a), songParam(SongParam::Swing), &why) && !why.empty(), "not a song-wide setting, with a reason");
  expect(!mod::canLink(s, mod::boardSource(s, a), lfo::lfoParam(a, lfo::LfoParam::Depth), &why) && !why.empty(), "not its own depth");
  // A loop through a macro: the macro moves the LFO's depth, the LFO would move the macro.
  macro::link(r.d, lfo::lfoParam(a, lfo::LfoParam::Depth), r.pad, 1);
  why.clear();
  expect(!mod::canLink(s, mod::boardSource(s, a), layerMacroParam(r.pad, 1), &why) && !why.empty(), "a loop is refused with a sentence");
  expect(!mod::canLink(s, mod::ModSourceRef{mod::ModKind::Midi, 0, -1, 0}, r.cutoff(), &why), "MIDI links are not made by dragging");
  warn.clear();
  expect(mod::canLink(s, mod::boardSource(s, a), channelPluginParam(r.lead, pp::SynFilterType), &why, &warn) && !warn.empty(),
         "a choice parameter is allowed, with a warning");
  expect(!mod::canLink(s, mod::boardSource(s, 999999), r.cutoff(), &why), "no such source");
}

// ---------------------------------------------------------------- 5. depth text

void testDepthText() {
  Rig r;
  const Song& s = r.d.song();
  const std::string pitch = mod::depthText(s, channelParam(r.lead, ChannelParam::Pitch), 0.25f);
  const std::string vol = mod::depthText(s, channelParam(r.lead, ChannelParam::Volume), -0.2f);
  const std::string cut = mod::depthText(s, r.cutoff(), 0.1f);
  std::printf("# pitch %s, volume %s, cutoff %s\n", pitch.c_str(), vol.c_str(), cut.c_str());
  expect(pitch == "+1200 ct", "pitch depth in cents, signed, plain digits");
  expect(!vol.empty() && (vol[0] == '-' || vol.rfind("\xE2\x88\x92", 0) == 0) && vol.find('%') != std::string::npos, "a negative depth reads negative");
  expect(!cut.empty() && cut.find('%') != std::string::npos, "a log-scaled knob's depth in percent of its range");
  expect(mod::depthText(s, songParam(SongParam::Tempo), 0.1f).size() > 0, "any parameter gets a text");
  const std::string pan = mod::depthText(s, mixerParam(r.t1, MixerParam::Pan), 0.6f);
  std::printf("# mixer pan %s\n", pan.c_str());
  expect(pan == "+60 %", "a parameter whose unit is no measure (pan) reads in percent");
}

// ---------------------------------------------------------------- 6. edits

void testEdits() {
  Rig r;
  const ObjectId a = lfo::addNew(r.d);
  const size_t undo0 = r.d.history().position();
  const mod::LinkId id = mod::add(r.d, mod::boardSource(r.d.song(), a), r.cutoff(), 0.2f);
  expect(id != 0 && r.d.history().position() == undo0 + 1, "add: a link in one undo step");
  mod::LinkView v;
  expect(mod::find(r.d, id, v) && near(v.depth, 0.2), "it is found by its id");
  const size_t undo1 = r.d.history().position();
  for (float x : {0.25f, 0.3f, 0.35f}) mod::setDepth(r.d, id, x, 0x4747);
  expect(r.d.history().position() == undo1 + 1 && mod::find(r.d, id, v) && near(v.depth, 0.35), "a depth drag is one undo step");
  expect(mod::setInvert(r.d, id, true) && mod::find(r.d, id, v) && v.invert, "invert");
  expect(mod::setEnabled(r.d, id, false) && mod::find(r.d, id, v) && !v.enabled, "disable");
  {
    // A disabled link moves nothing in the engine.
    ProgramBuilder pb;
    AudioEngine eng(48000);
    eng.setProgram(pb.build(r.d.song()));
    std::vector<float> l(256), rr(256);
    for (int k = 0; k < 4; ++k) eng.process(l.data(), rr.data(), 256);
    double x = 0;
    expect(!pb.lfoValue(r.cutoff(), x), "a disabled link leaves its knob alone");
  }
  expect(mod::setEnabled(r.d, id, true), "enable");
  expect(mod::remove(r.d, id) && !mod::find(r.d, id, v), "remove");
  r.d.undo();
  expect(mod::find(r.d, id, v), "undo brings the link back with the same id");
  // A macro and a controller: from the present value up by the depth.
  r.d.setParam(channelParam(r.pad, ChannelParam::Pan), 0.0, false);  // normalised 0.5
  const ParamId pan = channelParam(r.pad, ChannelParam::Pan);
  const mod::LinkId mid = mod::add(r.d, mod::macroSource(r.pad, 3), pan, 0.25f);
  const ModLink* ml = findModLink(r.d.song(), pan.owner, pan.index);
  expect(mid != 0 && ml && ml->sourceSlot == kLayerMacroSlot && near(ml->min, 0.5, 1e-3) && near(ml->max, 0.75, 1e-3),
         "a macro link from the knob's value up by the depth");
  const ParamId vol = mixerParam(r.t1, MixerParam::Volume);
  const mod::LinkId cid = mod::add(r.d, mod::controllerSource(r.t2, 0, 0), vol, -0.3f);
  const ModLink* cl = findModLink(r.d.song(), vol.owner, vol.index);
  expect(cid != 0 && cl && cl->sourceOwner == r.t2 && cl->sourceSlot == 0 && near(cl->max - cl->min, -0.3, 1e-3), "a controller link, depth down");
  expect(mod::add(r.d, mod::boardSource(r.d.song(), a), songParam(SongParam::Swing), 0.2f) == 0, "a refused add returns no id");
}

// ---------------------------------------------------------------- 7. paths and commands

void testPaths() {
  Rig r;
  const ObjectId a = lfo::addNew(r.d);
  const mod::LinkId id = mod::add(r.d, mod::boardSource(r.d.song(), a), r.cutoff(), 0.2f);
  const std::string p = mod::linkPath(r.d.song(), id);
  std::printf("# link path %s\n", p.c_str());
  std::string err;
  expect(!p.empty() && gsf::valid(p, &err), "a link's path is a valid GSF path");
  expect(p.find("/mods/lfo[#lfo:") != std::string::npos, "it names the parameter, then mods, then the source");
  expect(mod::linkFromPath(r.d, p) == id, "the path names the link back");
  const mod::LinkId mid = mod::add(r.d, mod::macroSource(r.pad, 2), channelParam(r.pad, ChannelParam::Pan), 0.2f);
  expect(mod::linkFromPath(r.d, mod::linkPath(r.d.song(), mid)) == mid, "a macro link's path too");
  expect(mod::runCommand(r.d, p + "/depth", -0.4, &err), "depth by command");
  mod::LinkView v;
  expect(mod::find(r.d, id, v) && near(v.depth, -0.4), "the depth it set");
  expect(mod::runCommand(r.d, p + "/disable", 0, &err) && mod::find(r.d, id, v) && !v.enabled, "disable by command");
  expect(mod::runCommand(r.d, p + "/invert", 0, &err) && mod::find(r.d, id, v) && v.invert, "invert by command (flips)");
  err.clear();
  expect(!mod::runCommand(r.d, p + "/explode", 0, &err) && !err.empty(), "an unknown command is refused with a reason");
  expect(mod::runCommand(r.d, p + "/remove", 0, &err) && !mod::find(r.d, id, v), "remove by command");
  expect(!mod::runCommand(r.d, p + "/remove", 0, &err), "a gone link's path runs nothing");
}

// ---------------------------------------------------------------- 8. colours

void testColours() {
  Rig r;
  SongLfo l = lfo::makeDefault(r.d.song());
  l.colour = 5;
  const ObjectId a = r.d.addLfo(l);
  const mod::ColourRole c = mod::colourOf(r.d.song(), mod::boardSource(r.d.song(), a));
  expect(c.family == mod::ColourFamily::Lfo && c.index == 5, "a board source draws in its board colour");
  expect(mod::colourOf(r.d.song(), mod::macroSource(r.pad, 3)).family == mod::ColourFamily::Macro, "a macro in the macro family");
  expect(mod::colourOf(r.d.song(), mod::controllerSource(r.t2, 0, 0)).family == mod::ColourFamily::Controller, "a controller in its family");
  mod::LinkView v[4];
  lfo::link(r.d, a, r.cutoff(), 0.2f);
  expect(mod::linksOn(r.d, r.cutoff(), v, 4) == 1 && v[0].colour == c, "a link carries its source's colour");
}

// ---------------------------------------------------------------- 9. Local sources

// A test provider: links kept in the state's data as "src,param,depth,en,inv;".
struct TextProvider : mod::LocalProvider {
  static std::vector<mod::LocalLinkInfo> parse(const std::string& t) {
    std::vector<mod::LocalLinkInfo> v;
    std::stringstream ss(t);
    std::string item;
    while (std::getline(ss, item, ';')) {
      mod::LocalLinkInfo l;
      int en = 1, inv = 0;
      if (std::sscanf(item.c_str(), "%d,%d,%f,%d,%d", &l.source, &l.param, &l.depth, &en, &inv) == 5) {
        l.enabled = en != 0, l.invert = inv != 0;
        v.push_back(l);
      }
    }
    return v;
  }
  static std::string write(const std::vector<mod::LocalLinkInfo>& v) {
    std::string t;
    char b[96];
    for (const auto& l : v) {
      std::snprintf(b, sizeof b, "%d,%d,%g,%d,%d;", l.source, l.param, static_cast<double>(l.depth), l.enabled ? 1 : 0, l.invert ? 1 : 0);
      t += b;
    }
    return t;
  }
  int sources(const PluginState&, mod::LocalSourceInfo* out, int max) const override {
    for (int k = 0; k < 2 && k < max; ++k) out[k] = {k + 1, "LFO " + std::to_string(k + 1), k};
    return 2;
  }
  int links(const PluginState& st, mod::LocalLinkInfo* out, int max) const override {
    const auto v = parse(st.data);
    for (int k = 0; k < static_cast<int>(v.size()) && k < max; ++k) out[k] = v[static_cast<size_t>(k)];
    return static_cast<int>(v.size());
  }
  bool setLink(PluginState& st, const mod::LocalLinkInfo& l) override {
    auto v = parse(st.data);
    auto it = std::find_if(v.begin(), v.end(), [&](const mod::LocalLinkInfo& x) { return x.source == l.source && x.param == l.param; });
    if (it != v.end()) *it = l;
    else v.push_back(l);
    st.data = write(v);
    return true;
  }
  bool removeLink(PluginState& st, int source, int param) override {
    auto v = parse(st.data);
    const size_t n = v.size();
    v.erase(std::remove_if(v.begin(), v.end(), [&](const mod::LocalLinkInfo& x) { return x.source == source && x.param == param; }), v.end());
    st.data = write(v);
    return v.size() != n;
  }
};

void testLocal() {
  static TextProvider prov;
  mod::registerLocal("gl.synth", &prov);
  Rig r;
  const mod::ModSourceRef src = mod::localSource(r.lead, -1, 1);
  expect(mod::exists(r.d.song(), src) && mod::sourceName(r.d.song(), src).find("LFO 1") != std::string::npos, "the plugin's own LFO 1");
  std::string why;
  expect(!mod::canLink(r.d.song(), src, channelPluginParam(r.pad, pp::SynCutoff), &why), "a plugin's own source moves only its own knobs");
  const size_t undo0 = r.d.history().position();
  const mod::LinkId id = mod::add(r.d, src, r.cutoff(), 0.3f);
  expect(id != 0 && r.d.history().position() == undo0 + 1, "a local link in one undo step");
  expect(r.d.song().channel(r.lead)->plugin.data.find("1,") == 0, "kept in the plugin's own state (a preset carries it)");
  expect(r.d.song().modLinks.empty(), "not in the song's links");
  mod::LinkView v[4];
  expect(mod::linksOn(r.d, r.cutoff(), v, 4) == 1 && v[0].src == src && near(v[0].depth, 0.3) && v[0].colour.family == mod::ColourFamily::Local,
         "the knob lists it like any other link");
  ParamId t[4];
  expect(mod::targetsOf(r.d, src, t, 4) == 1 && t[0] == r.cutoff(), "and the source lists its knob");
  for (float x : {0.35f, 0.4f}) mod::setDepth(r.d, id, x, 0x99);
  expect(mod::linksOn(r.d, r.cutoff(), v, 4) == 1 && near(v[0].depth, 0.4), "its depth set through the provider");
  expect(mod::linkFromPath(r.d, mod::linkPath(r.d.song(), id)) == id, "its path names it back");
  expect(mod::remove(r.d, id) && mod::linksOn(r.d, r.cutoff(), v, 4) == 0, "removed");
  mod::registerLocal("gl.synth", nullptr);
}

// ---------------------------------------------------------------- 10. old projects

void testOldProject() {
  std::ifstream f(fixturePath("k476_mod_baseline.gridline.json"));
  std::stringstream ss;
  ss << f.rdbuf();
  Json j;
  Song s;
  expect(jsonParse(ss.str(), j) && songFromJson(j, s), "the K-476 baseline project opens");
  Document d(s);
  int total = 0;
  std::set<mod::LinkId> ids;
  for (const ModLink& l : s.modLinks) {
    mod::LinkView v[kMaxSongLfos + 4];
    const int n = mod::linksOn(d, {l.owner, l.index}, v, kMaxSongLfos + 4);
    for (int k = 0; k < n; ++k) ids.insert(v[k].id);
    total += n > 0;
  }
  expect(ids.size() == s.modLinks.size(), "every one of its links is listed once, with its own id");
  expect(d.song() == s, "reading the layer changes nothing in the song");
  (void)total;
}

}  // namespace

// K-476 M4: every target once, in order (the Links list).
void testAllTargets() {
  Rig r;
  const ObjectId a = lfo::addNew(r.d);
  const ObjectId c = lfo::addNew(r.d, LfoKind::Chaos);
  lfo::link(r.d, a, r.cutoff(), 0.3f);
  lfo::link(r.d, c, r.cutoff(), -0.2f);
  lfo::link(r.d, a, channelParam(r.pad, ChannelParam::Pan), 0.2f);
  macro::link(r.d, mixerParam(r.t1, MixerParam::Volume), r.t1, 0);
  {
    ControllerLink m;
    m.cc = 7, m.owner = r.t2, m.index = static_cast<uint32_t>(MixerParam::Pan), m.min = 0.1f, m.max = 0.6f;
    r.d.editSong("midi", [&](Song& s) { s.links.push_back(m); });
  }
  const std::vector<ParamId> t = mod::allTargets(r.d);
  expect(t.size() == 4, "four targets (cutoff with two links counted once, pad pan, a macro's, a MIDI link's)");
  bool cut = false, pan = false, vol = false, midi = false;
  for (const ParamId& p : t) {
    cut = cut || p == r.cutoff();
    pan = pan || p == channelParam(r.pad, ChannelParam::Pan);
    vol = vol || p == mixerParam(r.t1, MixerParam::Volume);
    midi = midi || p == mixerParam(r.t2, MixerParam::Pan);
  }
  expect(cut && pan && vol && midi, "each of them listed");
  mod::LinkView v[8];
  int sum = 0;
  for (const ParamId& p : t) sum += mod::linksOn(r.d, p, v, 8);
  expect(sum == 5, "their links add up to every link (5)");
}

int main() {
  testAllTargets();
  testLinksOn();
  testRevisionAndIndex();
  testRecycledDocument();
  testTargetsOf();
  testCanLink();
  testDepthText();
  testEdits();
  testPaths();
  testColours();
  testLocal();
  testOldProject();
  return finish();
}
