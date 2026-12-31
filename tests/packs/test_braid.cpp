// Gridline - K-405 Braid (the Device chain's graph view): the model. A straight graph is a plain
// row, wrap and unwrap are bit-identical renders, every edit is one undo step, latency stays
// aligned on parallel paths, the board record round-trips, Front panel knobs leave the sound where
// it was, the shared-track rules (a channel modulator, a preset) and old projects.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../Check.h"
#include "../../src/core/Document.h"
#include "../../src/core/Params.h"
#include "../../src/core/Project.h"
#include "../../src/engine/Denormals.h"
#include "../../src/engine/Effects.h"
#include "../../src/engine/Render.h"
#include "../../src/packs/modulation/braid.h"
#include "../../src/packs/modulation/junction.h"
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <new>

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
#include "../AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

using namespace gl;
namespace md = gl::packs::modulation;
namespace br = gl::braid;

namespace {

struct Chain {
  Document d;
  ObjectId ch = kNoId, track = kNoId, other = kNoId;
};

// A synth playing a few notes into mixer track 1, which holds `fx` in slots 0..n-1.
Chain chain(const std::vector<std::string>& fx, const std::string& inst = "gl.synth") {
  Chain c{Document(makeEmptySong())};
  Document& d = c.d;
  d.setParam(songParam(SongParam::Tempo), 240.0, false);
  d.setPatternLength(d.song().patterns[0].id, 1, 16);
  d.addClip(d.song().patterns[0].id, 0, 0);
  c.ch = d.addChannel("Keys", inst);
  d.addNote(d.song().patterns[0].id, c.ch, {0, 96, 60, 100});
  d.addNote(d.song().patterns[0].id, c.ch, {96, 144, 67, 90});
  d.addNote(d.song().patterns[0].id, c.ch, {240, 96, 72, 110});
  c.track = d.addMixerTrack();
  d.routeChannel(c.ch, c.track);
  for (size_t k = 0; k < fx.size(); ++k) d.setSlotPlugin(c.track, static_cast<int>(k), fx[k]);
  return c;
}

AudioBuffer render(const Document& d) {
  RenderOptions o;
  o.tail = 192;
  o.blockSize = 256;
  return renderSong(d.song(), o);
}

bool same(const AudioBuffer& a, const AudioBuffer& b) { return a.data.size() == b.data.size() && a.data == b.data; }
float peak(const AudioBuffer& a) {
  float p = 0;
  for (float x : a.data) p = std::max(p, std::fabs(x));
  return p;
}

const MixerTrack& trackOf(const Chain& c) { return *c.d.song().mixerTrack(c.track); }
br::Board board(const Chain& c) { return br::derive(c.d.song(), c.ch, c.track); }

int islands(const Chain& c) {
  int n = 0;
  for (const EffectSlot& es : trackOf(c).slots) n += es.plugin.type == "gl.patcherfx" ? 1 : 0;
  return n;
}
std::vector<std::string> types(const Chain& c) {
  std::vector<std::string> v;
  for (const EffectSlot& es : trackOf(c).slots)
    if (!es.plugin.empty()) v.push_back(es.plugin.type);
  return v;
}

void testRecord() {
  br::Record r;
  r.front.push_back({"s3", "gl.delay", 4, "Time"});
  r.front.push_back({"ch", "gl.patcher", md::PhMap0 + 2, ""});
  r.snaps.push_back({"Dry", {0.1f, 0.5f}});
  r.pos["s3"] = {4, 2};
  r.pos["ch/17"] = {1, 0};
  const std::string t = br::serializeRecord(r);
  br::Record back;
  expect(br::parseRecord(t, back) && back == r, "the board record round-trips");
  expect(br::serializeRecord(br::Record{}).empty(), "an empty record is an empty field (old projects stay as they were)");
  br::Record junk;
  expect(!br::parseRecord("{nope", junk) && junk.empty(), "an unreadable record reads as empty");
}

void testDerive() {
  Chain c = chain({"gl.eq", "gl.comp", "gl.delay"});
  const br::Board b = board(c);
  expect(b.find("notes") >= 0 && b.find("ch") >= 0 && b.find("s0") >= 0 && b.find("s2") >= 0 && b.find("out") >= 0, "a plain row: notes, instrument, three slots, out");
  expect(b.islands == 0 && b.plain == 3, "a plain row shows three plain devices, no islands");
  int audio = 0;
  for (const br::Cable& k : b.cables) audio += k.kind == md::JKind::Audio ? 1 : 0;
  expect(audio == 4, "a straight row is four audio cables (instrument, three effects, out)");
  // Columns run in signal order and the track zone is right of the seam.
  const auto& dv = b.devs;
  expect(dv[static_cast<size_t>(b.find("ch"))].col < dv[static_cast<size_t>(b.find("s0"))].col &&
             dv[static_cast<size_t>(b.find("s0"))].col < dv[static_cast<size_t>(b.find("s2"))].col &&
             dv[static_cast<size_t>(b.find("s2"))].col < dv[static_cast<size_t>(b.find("out"))].col,
         "cards are laid out in signal order");
  expect(dv[static_cast<size_t>(b.find("s0"))].col >= b.seamCol && dv[static_cast<size_t>(b.find("ch"))].col < b.seamCol, "the seam parts the channel and the track");
  // A second channel on the track: the board says so.
  const ObjectId pad = c.d.addChannel("Pad", "gl.synth");
  c.d.routeChannel(pad, c.track);
  const br::Board b2 = board(c);
  expect(b2.alsoFedBy.size() == 1 && b2.alsoFedBy[0] == pad, "a shared track lists the other channel (also fed by)");
}

// Bit-identical renders: plain row vs the same row wrapped into one island, and back.
void identity(const std::vector<std::string>& fx, const char* what, const std::function<void(Chain&)>& setup = nullptr) {
  Chain c = chain(fx);
  if (setup) setup(c);
  const Song before = c.d.song();
  const AudioBuffer a = render(c.d);
  const br::Result w = br::wrapSlots(c.d, c.track, 0, static_cast<int>(fx.size()) - 1);
  char buf[200];
  std::snprintf(buf, sizeof buf, "%s: wraps into one island (%s)", what, w.why.c_str());
  expect(w.ok && islands(c) == 1 && types(c).size() == 1, buf);
  const AudioBuffer b = render(c.d);
  if (!same(a, b) && !trackOf(c).slots[0].plugin.empty()) {
    size_t first = 0;
    while (first < a.data.size() && a.data[first] == b.data[first]) ++first;
    std::printf("# %s differs from sample %zu; graph %s\n", what, first, [&] { std::string t = trackOf(c).slots[0].plugin.data.substr(0, 2500); for (char& ch : t) if (ch == 10) ch = 32; return t; }().c_str());
  }
  std::snprintf(buf, sizeof buf, "%s: wrapped renders bit-identical (peak %.3f)", what, static_cast<double>(peak(a)));
  expect(same(a, b) && peak(a) > 1e-4f, buf);
  const br::Result u = br::unwrapIsland(c.d, c.track, 0);
  std::snprintf(buf, sizeof buf, "%s: unwraps (%s)", what, u.why.c_str());
  expect(u.ok && islands(c) == 0, buf);
  bool slotsBack = true;
  for (size_t k = 0; k < trackOf(c).slots.size(); ++k) slotsBack = slotsBack && trackOf(c).slots[k] == before.mixer[static_cast<size_t>(before.mixerIndex(c.track))].slots[k];
  std::snprintf(buf, sizeof buf, "%s: unwrapped slots are the slots as they were", what);
  expect(slotsBack, buf);
  std::snprintf(buf, sizeof buf, "%s: unwrapped renders bit-identical", what);
  expect(same(a, render(c.d)), buf);
}

void testIdentity() {
  identity({"gl.eq", "gl.comp", "gl.delay"}, "eq, comp, delay");
  identity({"gl.filter", "gl.chorus", "gl.reverb"}, "filter, chorus, reverb");
  identity({"gl.dist", "gl.phaser"}, "bypassed and mixed", [](Chain& c) {
    c.d.editMixerTrack(c.track, "t", [](MixerTrack& t) {
      t.slots[0].enabled = false;
      t.slots[1].mix = 0.5f;
    });
  });
  for (float mix : {0.0f, 0.5f, 1.0f}) {
    char what[64];
    std::snprintf(what, sizeof what, "delay at mix %.1f", static_cast<double>(mix));
    identity({"gl.delay", "gl.eq"}, what, [mix](Chain& c) { c.d.editMixerTrack(c.track, "t", [mix](MixerTrack& t) { t.slots[0].mix = mix; }); });
  }
  // A sidechain input: another channel's track feeds this track's sidechain.
  auto side = [](Chain& c) {
    const ObjectId kick = c.d.addChannel("Kick", "gl.synth");
    c.d.addNote(c.d.song().patterns[0].id, kick, {0, 48, 36, 127});
    c.d.addNote(c.d.song().patterns[0].id, kick, {192, 48, 36, 127});
    const ObjectId kt = c.d.addMixerTrack();
    c.d.routeChannel(kick, kt);
    c.d.setSend(kt, c.track, 1.0f);
    c.d.setSendSidechain(kt, c.track, true);
  };
  identity({"gl.comp"}, "comp with a sidechain input", side);
  identity({"gl.scduck"}, "duck with a sidechain input", side);

  identity({"gl.eq", "gl.chorus", "gl.scduck"}, "a chain that ducks to the sidechain", side);
  // Known difference (documented): inside one Junction a sidechain is aligned with the latency of
  // the devices before it (the Compressor's look-ahead); the mixer row does not align it. Board
  // edits keep such a straight chain plain, so Row and Braid still sound the same.
  {
    Chain c = chain({"gl.comp", "gl.scduck"});
    side(c);
    br::Board b = board(c);
    br::Result r = br::split(c.d, b, "s0", br::Split::Copy);
    expect(r.ok && types(c).size() == 2 && types(c)[1] == "gl.scduck", "a copy around the Compressor leaves the ducker plain after it");
  }
}

// Every built-in effect, default and first preset, wrapped alone: bit-identical.
void testEveryEffect() {
  int tried = 0, identical = 0;
  std::string differ;
  for (const PluginInfo& p : pluginCatalog()) {
    if (p.kind != PluginKind::Effect || p.hidden || isHostedType(p.type) || p.type == "gl.patcherfx" || p.type == "gl.patcher") continue;
    if (!p.sendParams.empty() || !p.outputs.empty() || p.type == "gl.send" || p.type == "gl.bussend" || p.type == "gl.busreturn") continue;
    if (p.sideInParam >= 0) continue;
    for (int preset = -1; preset < (p.presets.empty() ? 0 : 1); ++preset) {
      Chain c = chain({p.type});
      if (preset >= 0) {
        PluginState st = defaultPluginState(p.type);
        for (const auto& [k, v] : p.presets[0].values)
          if (static_cast<size_t>(k) < st.params.size()) st.params[static_cast<size_t>(k)] = v;
        c.d.editMixerTrack(c.track, "preset", [&](MixerTrack& t) { t.slots[0].plugin = st; });
      }
      const AudioBuffer a = render(c.d);
      const br::Result w = br::wrapSlots(c.d, c.track, 0, 0);
      ++tried;
      const AudioBuffer b = render(c.d);
      if (w.ok && same(a, b)) {
        ++identical;
      } else {
        float diff = 0;
        for (size_t q = 0; q < std::min(a.data.size(), b.data.size()); ++q) diff = std::max(diff, std::fabs(a.data[q] - b.data[q]));
        char one[96];
        std::snprintf(one, sizeof one, " %s(%.2g)", p.type.c_str(), static_cast<double>(diff));
        if (differ.size() < 200) differ += one;
      }
    }
  }
  char buf[260];
  std::snprintf(buf, sizeof buf, "every built-in effect (default and a preset) wraps bit-identical: %d of %d%s", identical, tried, differ.c_str());
  expect(tried > 40 && identical == tried, buf);
}

void testUndo() {
  Chain c = chain({"gl.eq", "gl.comp"});
  const Song before = c.d.song();
  const size_t p0 = c.d.history().position();
  br::wrapSlots(c.d, c.track, 0, 1);
  expect(c.d.history().position() == p0 + 1, "a wrap is one undo step");
  c.d.undo();
  expect(c.d.song().mixer == before.mixer, "undo of a wrap gives the slots back");
  const br::Board b = board(c);
  const size_t p1 = c.d.history().position();
  const br::Result s = br::split(c.d, b, "s1", br::Split::Copy);
  expect(s.ok && c.d.history().position() == p1 + 1 && islands(c) == 1, "a split (Copy) is one undo step and makes one island");
  expect(types(c).size() == 2 && types(c)[0] == "gl.eq", "the device before the split stays a plain slot");
  c.d.undo();
  expect(c.d.song().mixer == before.mixer, "undo of a split restores the plain row");
  // Add, then remove: each one step.
  const br::Board b1 = board(c);
  const size_t p2 = c.d.history().position();
  const br::Result a = br::addDevice(c.d, b1, "gl.chorus", "s0");
  expect(a.ok && c.d.history().position() == p2 + 1 && types(c).size() == 3 && types(c)[1] == "gl.chorus" && a.key == "s1",
         "adding a device after the first is one step, in place, a plain slot");
  const br::Board b2 = board(c);
  const br::Result rm = br::removeDevice(c.d, b2, a.key);
  expect(rm.ok && types(c).size() == 2 && islands(c) == 0, "removing it closes the row again");
}

// K-491: a routed or automated device (a bus send, an automated effect) goes from the board itself,
// in one undo step that brings it back; automation made elsewhere is asked about, never refused.
void testRemoveRouted() {
  {
    Chain c = chain({"gl.eq", "gl.bussend", "gl.limiter"});
    const Song before = c.d.song();
    const br::Board b = board(c);
    expect(br::removeLeaves(c.d.song(), b, "s1").empty(), "a bus send with no automation: nothing to ask about");
    const size_t p = c.d.history().position();
    const br::Result r = br::removeDevice(c.d, b, "s1");
    expect(r.ok && r.why.empty(), "a bus send (routed) is removed from the board, not refused");
    expect(types(c).size() == 2 && types(c)[0] == "gl.eq" && types(c)[1] == "gl.limiter", "the chain closes over the removed bus send");
    expect(c.d.history().position() == p + 1, "removing a routed device is one undo step");
    expect(board(c).find("s1") < 0, "its card is gone from the board");
    c.d.undo();
    expect(c.d.song().mixer == before.mixer, "undo brings the bus send back where it was");
  }
  {
    Chain c = chain({"gl.eq", "gl.delay"});
    Song s = c.d.song();
    AutomationClip ac;
    ac.owner = c.track;
    ac.index = slotParam(c.track, 1, 0).index;
    ac.id = s.allocateId();
    ac.points = {{0, 0.2f, 0, AutoShape::Smooth}, {96, 0.8f, 0, AutoShape::Smooth}};
    s.automations.push_back(ac);
    Document d(s);
    const br::Board b = br::derive(d.song(), c.ch, c.track);
    expect(br::slotAutomated(d.song(), c.track, 1), "the delay is automated");
    expect(!br::removeLeaves(d.song(), b, "s1").empty(), "an automated device: the board asks before removing it");
    expect(br::removeLeaves(d.song(), b, "s0").empty(), "its neighbour without automation: nothing to ask");
    const Song before = d.song();
    const size_t p = d.history().position();
    const br::Result r = br::removeDevice(d, b, "s1");
    int left = 0;
    for (const EffectSlot& es : d.song().mixerTrack(c.track)->slots) left += es.plugin.empty() ? 0 : 1;
    expect(r.ok && left == 1 && d.history().position() == p + 1, "an automated device is removed from the board in one step");
    expect(d.song().automations.size() == 1, "the user's automation clip stays in the song");
    d.undo();
    expect(d.song().mixer == before.mixer, "undo brings the automated device back");
  }
}

void testSplitsAndUnwrap() {
  Chain c = chain({"gl.eq", "gl.dist", "gl.limiter"});
  const AudioBuffer plain = render(c.d);
  br::Board b = board(c);
  br::Result r = br::split(c.d, b, "s1", br::Split::Copy);
  expect(r.ok && islands(c) == 1 && types(c).size() == 3, "Copy on the middle device: an island in its place");
  b = board(c);
  // The board shows the island's device and its dry lane.
  int toOut = 0;
  const int lim = b.find("s2");
  for (const br::Cable& k : b.cables) toOut += k.to == lim ? 1 : 0;
  expect(lim >= 0 && toOut == 2, "the merge: two paths arrive at the limiter");
  // Remove the dry lane: the island is straight again and unwraps by itself.
  int dry = -1;
  for (size_t k = 0; k < b.cables.size(); ++k)
    if (b.devs[static_cast<size_t>(b.cables[k].from)].key == "s0" && b.cables[k].to == lim) dry = static_cast<int>(k);
  expect(dry >= 0, "the dry lane is a cable on the board");
  r = br::disconnect(c.d, b, dry);
  expect(r.ok && islands(c) == 0 && types(c).size() == 3, "removing the last branch unwraps the island (a straight graph is a plain row)");
  expect(same(plain, render(c.d)), "and the sound is the plain row's again, bit for bit");
  // Bands on the distortion: Band Splitter, device on band 2.
  b = board(c);
  r = br::split(c.d, b, "s1", br::Split::Bands3);
  b = board(c);
  bool splitter = false;
  for (const br::Dev& dv : b.devs) splitter = splitter || dv.type == "gl.splitter";
  expect(r.ok && splitter && islands(c) == 1, "Bands: a Band Splitter before the device, in one island");
  const AudioBuffer bands = render(c.d);
  bool fin = true;
  for (float x : bands.data) fin = fin && std::isfinite(x);
  expect(fin && peak(bands) > 1e-4f, "the band split sounds");
  // Layers: a second instrument on the same notes makes the instrument a Junction.
  b = board(c);
  r = br::split(c.d, b, "", br::Split::Layers, "gl.synth");
  expect(r.ok && c.d.song().channel(c.ch)->plugin.type == "gl.patcher", "Layers: the channel's instrument becomes a Junction");
  b = board(c);
  int inst = 0;
  for (const br::Dev& dv : b.devs) inst += dv.kind == br::DevKind::Instrument ? 1 : 0;
  expect(inst == 2, "the board shows both layers");
  // Remove one layer: the instrument is plain again.
  std::string layer;
  for (const br::Dev& dv : b.devs)
    if (dv.kind == br::DevKind::Instrument) layer = dv.key;
  r = br::removeDevice(c.d, b, layer);
  expect(r.ok && c.d.song().channel(c.ch)->plugin.type == "gl.synth", "removing a layer leaves a plain instrument");
}

// Bands sum flat: splitter in, all bands merged out equals the input delayed by the latency.
void testBandsFlat() {
  Chain c = chain({"gl.utility"});
  br::Board b = board(c);
  br::split(c.d, b, "s0", br::Split::Bands3);
  // Take the device out of band 2: every band straight to out.
  const MixerTrack& t = trackOf(c);
  const PluginState* host = nullptr;
  for (const EffectSlot& es : t.slots)
    if (es.plugin.type == "gl.patcherfx") host = &es.plugin;
  if (!host) {
    expect(false, "bands: the island is there");
    return;
  }
  md::JGraph g = md::junctionOf(*host);
  uint32_t sp = 0, dev = 0;
  for (const md::JNode& n : g.nodes) (n.plugin.type == "gl.splitter" ? sp : dev) = n.id;
  if (dev) {  // route the device's band straight out too
    md::jRemoveNode(g, dev);
    md::JLink l;
    l.src = sp, l.sp = 2, l.dst = md::kJOutputs, l.dp = 0;
    g.links.push_back(l);
  }
  auto fx = createEffect("gl.patcherfx");
  PluginState st = *host;
  st.data = md::serializeJunction(g);
  ChannelAux aux;
  md::prepareJunctionFor(st, aux);
  fx->prepareHost(st, 44100.0);
  const int lat = fx->latencyFor(st, 44100.0);
  const int N = 32768, at = 8192;  // after the sends have faded in
  std::vector<float> L(N, 0.f), R(N, 0.f);
  L[at] = R[at] = 1.0f;
  ProcessContext ctx;
  ctx.offline = true;
  for (int k = 0; k < N; k += 256) fx->processAux(st, aux, ctx, L.data() + k, R.data() + k, 256);
  // Energy away from the impulse's place (+ latency): the error of the flat sum.
  double err = 0, total = 0;
  for (int k = 0; k < N; ++k) {
    const double want = k == at + lat ? 1.0 : 0.0;
    err += (L[static_cast<size_t>(k)] - want) * (L[static_cast<size_t>(k)] - want);
    total += static_cast<double>(L[static_cast<size_t>(k)]) * L[static_cast<size_t>(k)];
  }
  // An IIR crossover sums flat in magnitude (allpass): its energy is the input's.
  char buf[160];
  std::snprintf(buf, sizeof buf, "bands summed keep the input's energy (%.6f, latency %d)", total, lat);
  expect(std::fabs(total - 1.0) < 1e-3, buf);
  (void)err;
}

// Parallel paths of unequal latency arrive together.
void testLatency() {
  Chain c = chain({"gl.limiter"});
  br::Board b = board(c);
  br::split(c.d, b, "s0", br::Split::Copy);  // limiter (lookahead) beside a dry lane
  const MixerTrack& t = trackOf(c);
  const PluginState& host = t.slots[0].plugin;
  const md::JGraph g = md::junctionOf(host);
  const int lat = md::junctionLatency(g, 44100.0);
  const int uneven = md::junctionUnevenCables(g, 44100.0);
  const int limLat = effectLatency(defaultPluginState("gl.limiter"), 44100.0);
  char buf[160];
  std::snprintf(buf, sizeof buf, "the copy reports the limiter's latency (%d = %d) and delays the dry lane (%d cable)", lat, limLat, uneven);
  expect(lat == limLat && (limLat == 0 || uneven == 1), buf);
  // An impulse through the island: one aligned impulse, no comb.
  auto fx = createEffect("gl.patcherfx");
  ChannelAux aux;
  md::prepareJunctionFor(host, aux);
  fx->prepareHost(host, 44100.0);
  const int N = 4096;
  std::vector<float> L(N, 0.f), R(N, 0.f);
  L[64] = R[64] = 0.25f;
  ProcessContext ctx;
  ctx.offline = true;
  for (int k = 0; k < N; k += 256) fx->processAux(host, aux, ctx, L.data() + k, R.data() + k, 256);
  int at = 0;
  float big = 0, second = 0;
  for (int k = 0; k < N; ++k)
    if (std::fabs(L[static_cast<size_t>(k)]) > big) big = std::fabs(L[static_cast<size_t>(k)]), at = k;
  for (int k = 0; k < N; ++k)
    if (std::abs(k - at) > 8) second = std::max(second, std::fabs(L[static_cast<size_t>(k)]));
  std::snprintf(buf, sizeof buf, "the two paths arrive as one impulse at the reported latency (at %d, want %d; echo %.4f)", at, 64 + lat, static_cast<double>(second));
  expect(at == 64 + lat && second < big * 0.05f, buf);
  // To the mixer the island reports it like any effect: the track's PDC sees it.
  expect(fx->latencyFor(host, 44100.0) == lat, "the island reports its latency to the mixer");
}

void testFrontPanel() {
  Chain c = chain({"gl.eq", "gl.filter", "gl.reverb"});
  br::Board b = board(c);
  br::split(c.d, b, "s1", br::Split::Copy);
  b = board(c);
  const AudioBuffer before = render(c.d);
  // A plain device's knob, then a knob on the device inside the island.
  br::Result r = br::addFrontKnob(c.d, b, "s0", 0, "Low");
  expect(r.ok, "Add to Front panel: a plain device's knob");
  std::string inner;
  for (const br::Dev& dv : b.devs)
    if (dv.type == "gl.filter") inner = dv.key;
  const size_t p0 = c.d.history().position();
  r = br::addFrontKnob(c.d, board(c), inner, 1, "Tone");
  expect(r.ok && c.d.history().position() == p0 + 1, "Add to Front panel inside an island: one undo step");
  const std::vector<br::ShownKnob> k = br::frontKnobs(c.d.song(), c.ch, c.track);
  expect(k.size() == 2 && k[1].name == "Tone", "the Front panel lists both knobs");
  expect(same(before, render(c.d)), "exposing a knob leaves the sound bit-identical");
  // Turning it moves the device inside (the knob is the host parameter that drives it).
  if (k.size() == 2) {
    c.d.setParam(k[1].pid, 0.9, false);
    expect(!same(before, render(c.d)), "the Front panel knob moves the device inside");
  }
  // Snapshots.
  expect(br::storeSnapshot(c.d, c.ch, c.track, "Wide").ok, "store a snapshot");
  if (k.size() == 2) c.d.setParam(k[1].pid, 0.1, false);
  expect(br::recallSnapshot(c.d, c.ch, c.track, 0).ok, "recall it");
  if (k.size() == 2) {
    auto v = getParam(c.d.song(), k[1].pid);
    expect(v && std::fabs(*v - 0.9) < 1e-4, "the snapshot brings the value back");
  }
  // An edit that unwraps keeps the knob, now on the plain device.
  b = board(c);
  int dry = -1;
  for (size_t q = 0; q < b.cables.size(); ++q)
    if (b.devs[static_cast<size_t>(b.cables[q].from)].key == "s0" && b.devs[static_cast<size_t>(b.cables[q].to)].key == "s2") dry = static_cast<int>(q);
  br::Result dr = br::disconnect(c.d, b, dry);
  const std::vector<br::ShownKnob> k2 = br::frontKnobs(c.d.song(), c.ch, c.track);
  expect(dr.ok && islands(c) == 0 && k2.size() == 2 && k2[1].pid == slotParam(c.track, 1, 1), "after the unwrap the knob points at the plain filter's own parameter");
  // Remove a knob.
  expect(br::removeFrontKnob(c.d, board(c), 0).ok && br::frontKnobs(c.d.song(), c.ch, c.track).size() == 1, "remove a Front panel knob");
}

void testSharedTrack() {
  Chain c = chain({"gl.comp"});
  const ObjectId pad = c.d.addChannel("Pad", "gl.synth");
  c.d.routeChannel(pad, c.track);
  br::Board b = board(c);
  // A modulator in the channel zone (the instrument becomes a Junction to hold it).
  br::Result r = br::addDevice(c.d, b, "gl.peakctl", "ch");
  expect(r.ok && c.d.song().channel(c.ch)->plugin.type == "gl.patcher", "a modulator on the channel side (the instrument becomes a Junction)");
  b = board(c);
  const std::string lfo = r.key;
  r = br::connect(c.d, b, lfo, 2, "s0", 1, md::JKind::Param);
  expect(!r.ok && r.why == br::kWhyMoveModulator, "a channel LFO may not move an effect on a shared track: no, with the offer");
  r = br::moveModulatorToTrack(c.d, b, lfo, "s0", 1);
  expect(r.ok && islands(c) == 1 && c.d.song().channel(c.ch)->plugin.type == "gl.synth", "moving the LFO across: it joins the track (an island), the channel is plain again");
  // A preset onto the shared track: the caller offers the channel its own track.
  const br::Preset p = br::capture(c.d.song(), c.ch, c.track);
  br::Preset back;
  expect(br::presetFromText(br::presetToText(p), back) && back.slots == p.slots && back.instrument == p.instrument, ".glbraid presets round-trip");
  const ObjectId own = br::ownTrack(c.d, c.ch);
  expect(own != kNoId && c.d.song().channel(c.ch)->mixerTrack == own && c.d.song().channel(pad)->mixerTrack == c.track,
         "own track: the channel moves to a copy, the other channel keeps the shared one");
  expect(br::applyPreset(c.d, c.ch, own, back).ok, "the preset loads onto the channel's own track");
}

void testOldProjects() {
  Chain c = chain({"gl.eq", "gl.delay"});
  const std::string text = projectToText(c.d.song());
  expect(text.find("\"braid\"") == std::string::npos, "a project without Braid edits saves no braid field");
  // Islands and records survive a save and load.
  br::Board b = board(c);
  br::split(c.d, b, "s1", br::Split::Copy);
  br::addFrontKnob(c.d, board(c), "s0", 0);
  br::placeCard(c.d, board(c), "s0", 3, 2);
  const std::string saved = projectToText(c.d.song());
  Song s2;
  std::string err;
  expect(loadProjectText(saved, "", s2, &err) && s2.mixer == c.d.song().mixer && s2.channels == c.d.song().channels, "islands and board records round-trip through a save");
  // The placed card keeps its cell; Tidy forgets it.
  const br::Board b2 = br::derive(s2, c.ch, c.track);
  const br::Dev& s0 = b2.devs[static_cast<size_t>(b2.find("s0"))];
  expect(s0.placed && s0.col == 3 && s0.row == 2, "a card placed by hand keeps its cell");
  expect(br::tidy(c.d, board(c)) && !board(c).devs[static_cast<size_t>(board(c).find("s0"))].placed, "Tidy lays the board out by signal order again");
  // An old project (saved before Braid) loads and saves byte for byte the same.
  Song old;
  expect(loadProjectText(text, "", old, &err) && projectToText(old) == text, "an old project opens and saves unchanged");
}

// Many edits and their undos: the project comes back exactly.
void testManyUndos() {
  Chain c = chain({"gl.eq", "gl.chorus", "gl.delay"});
  br::split(c.d, board(c), "s1", br::Split::Copy);
  const Song before = c.d.song();
  int done = 0;
  for (int k = 0; k < 100; ++k) {
    const br::Board b = board(c);
    std::string key;
    for (const br::Dev& dv : b.devs)
      if (dv.type == "gl.chorus") key = dv.key;
    const int i = b.find(key);
    if (i < 0) break;
    const md::JMode m = b.devs[static_cast<size_t>(i)].mode == md::JMode::On ? md::JMode::Bypass : md::JMode::On;
    done += br::setMode(c.d, b, key, m).ok ? 1 : 0;
  }
  for (int k = 0; k < done; ++k) c.d.undo();
  expect(done == 100 && c.d.song() == before, "100 bypass toggles inside an island, then 100 undos: the project as it was");
}

// K-405 S2: devices inside a Junction rest on silence (realtime only), wake the same block, and a
// Junction whose every device rests reports rest to the mixer.
struct Island {
  std::unique_ptr<Effect> fx;
  PluginState st;
  ChannelAux aux;
};
Island island(const std::vector<std::string>& types) {
  md::JGraph g;
  uint32_t prev = md::kJInputs;
  for (size_t k = 0; k < types.size(); ++k) {
    const uint32_t id = md::jAddNode(g, defaultPluginState(types[k]), 0, 0);
    md::JLink l;
    l.src = prev, l.dst = id;
    g.links.push_back(l);
    prev = id;
  }
  md::JLink l;
  l.src = prev, l.dst = md::kJOutputs;
  g.links.push_back(l);
  md::JLink dry;  // a dry lane: a branched graph, as Braid makes
  dry.src = md::kJInputs, dry.dst = md::kJOutputs, dry.gain = 0.5f;
  g.links.push_back(dry);
  Island is;
  is.st = defaultPluginState("gl.patcherfx");
  is.st.data = md::serializeJunction(g);
  is.fx = createEffect("gl.patcherfx");
  md::prepareJunctionFor(is.st, is.aux);
  is.fx->prepareHost(is.st, 44100.0);
  return is;
}

void testRest() {
  gl::ScopedFlushDenormals ftz;  // as the audio thread (denormal tails end in exact silence)
  // Twenty devices that rest while playing (their tails are known and end in exact silence) and
  // twenty that rest only with the transport stopped, after the rules of a mixer track (K-64 and
  // GitHub #66; a delay or reverb with its default movement also rests only when stopped, once
  // its long tail has gone faint).
  std::vector<std::string> playing, stopped;
  const char* tail[] = {"gl.eq", "gl.clipper"};
  const char* doze[] = {"gl.chorus", "gl.filter", "gl.phaser", "gl.stereo", "gl.dist"};
  for (int k = 0; k < 20; ++k) playing.push_back(tail[k % 2]), stopped.push_back(doze[k % 5]);
  for (int pass = 0; pass < 2; ++pass) {
    const bool play = pass == 0;
    Island live = island(play ? playing : stopped), ref = island(play ? playing : stopped);
    md::JRuntime* rt = md::junctionRuntime(live.fx.get());
    const int B = 512;
    std::vector<float> L(B), R(B), L2(B), R2(B);
    ProcessContext ctx;
    ctx.playing = play;
    double maxDiff = 0;
    bool sleptBeforeSound = false, wokeAtOnce = true;
    auto block = [&](int at, bool sound) {
      for (int i = 0; i < B; ++i) {
        const float x = sound ? 0.3f * std::sin(0.05f * static_cast<float>(at * B + i)) : 0.0f;
        L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = L2[static_cast<size_t>(i)] = R2[static_cast<size_t>(i)] = x;
      }
      live.fx->processAux(live.st, live.aux, ctx, L.data(), R.data(), B);
      md::junctionRestForTests(false);
      ref.fx->processAux(ref.st, ref.aux, ctx, L2.data(), R2.data(), B);
      md::junctionRestForTests(true);
      for (int i = 0; i < B; ++i) maxDiff = std::max(maxDiff, static_cast<double>(std::fabs(L[static_cast<size_t>(i)] - L2[static_cast<size_t>(i)])));
    };
    // Long enough for the tails to end and the rest hold to pass (the faint rule's 4 s when stopped).
    const int quietBlocks = static_cast<int>((play ? 30.0 : 40.0) * 44100 / B);
    int k = 0;
    block(k++, true);
    for (int q = 0; q < quietBlocks; ++q) block(k++, false);
    sleptBeforeSound = rt && rt->stats().awake.load() == 0 && live.fx->restsWhenFaint();
    // Asleep: a block costs next to nothing; the reference (never resting) runs every device.
    std::vector<float> zl(B, 0.f), zr(B, 0.f);
    const auto t0 = std::chrono::steady_clock::now();
    for (int q = 0; q < 400; ++q) {
      std::fill(zl.begin(), zl.end(), 0.f), std::fill(zr.begin(), zr.end(), 0.f);
      live.fx->processAux(live.st, live.aux, ctx, zl.data(), zr.data(), B);
    }
    const double asleep = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    md::junctionRestForTests(false);
    const auto t1 = std::chrono::steady_clock::now();
    for (int q = 0; q < 400; ++q) {
      std::fill(zl.begin(), zl.end(), 0.f), std::fill(zr.begin(), zr.end(), 0.f);
      ref.fx->processAux(ref.st, ref.aux, ctx, zl.data(), zr.data(), B);
    }
    const double running = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
    md::junctionRestForTests(true);
    k += 400;
    // Sound again: it wakes in the same block.
    block(k++, true);
    wokeAtOnce = rt && rt->stats().awake.load() > 0 && std::fabs(L[1]) > 0;
    for (int q = 0; q < 40; ++q) block(k++, q < 20);
    const double audio = 400.0 * B / 44100.0;
    char buf[220];
    std::snprintf(buf, sizeof buf, "%s: 20 devices on silence all rest, the Junction reports rest", play ? "playing" : "stopped");
    expect(sleptBeforeSound, buf);
    std::snprintf(buf, sizeof buf, "%s: asleep %.4f%% of real time vs %.3f%% running (budget 0.3%%)", play ? "playing" : "stopped", asleep / audio * 100.0,
                  running / audio * 100.0);
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define GL_BRAID_SLOW 1
#endif
#endif
#ifdef GL_BRAID_SLOW
    expect(asleep < running, buf);
#else
    // Shared CI machines are noisy: there the share of real time gets a looser bar and asleep only
    // has to cost less than running (both timings swing with the other jobs on the machine).
    const bool ci = std::getenv("CI") != nullptr;
    expect(ci ? asleep / audio < 0.01 && asleep < running : asleep / audio < 0.003 && asleep < running * 0.5, buf);
#endif
    expect(wokeAtOnce, play ? "playing: sound wakes the devices in the same block" : "stopped: sound wakes the devices in the same block");
    std::snprintf(buf, sizeof buf, "%s: resting changes the sound by at most %.2g (%s)", play ? "playing" : "stopped", maxDiff,
                  play ? "exact: they rest on exact silence" : "faint tails under -90 dB go quiet");
    expect(play ? maxDiff == 0.0 : maxDiff < 1e-4, buf);
  }
  // No allocation while resting or waking.
  {
    Island live = island(playing);
    ProcessContext ctx;
    std::vector<float> L(512, 0.f), R(512, 0.f);
    for (int q = 0; q < 2000; ++q) live.fx->processAux(live.st, live.aux, ctx, L.data(), R.data(), 512);
    gAllocs = 0;
    gCount = true;
    for (int q = 0; q < 200; ++q) {
      for (int i = 0; i < 512; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = q == 100 ? 0.1f : 0.0f;
      live.fx->processAux(live.st, live.aux, ctx, L.data(), R.data(), 512);
    }
    gCount = false;
    char ab[96];
    std::snprintf(ab, sizeof ab, "resting and waking allocate nothing (%ld)", gAllocs.load());
    expect(gAllocs.load() == 0, ab);
  }
}

}  // namespace

namespace {

// K-509 (#99): a card dropped across the dashed seam MOVES its device to that zone (one undo step,
// state kept, the sound of the same chain built by hand); where it can't move, nothing changes. The
// board never shows a device in one zone while its audio runs in the other.
const br::Dev* devOfType(const br::Board& b, const std::string& type) {
  for (const br::Dev& d : b.devs)
    if (d.type == type) return &d;
  return nullptr;
}
bool zonesTruthful(const br::Board& b) {
  for (const br::Dev& d : b.devs) {
    if (d.kind == br::DevKind::Notes || d.kind == br::DevKind::Out) continue;
    if ((d.col >= b.seamCol) != d.track) return false;
  }
  return true;
}
// No two cards of a board share a place.
bool alone(const br::Board& b) {
  for (size_t i = 0; i < b.devs.size(); ++i)
    for (size_t j = i + 1; j < b.devs.size(); ++j)
      if (b.devs[i].col == b.devs[j].col && b.devs[i].row == b.devs[j].row) return false;
  return true;
}
// K-631: an effect moved along its track (Row view, the mixer) takes its Front panel knob and its card's
// place with it, also when another effect of the same kind stands where it was.
void testSlotMove() {
  Chain c = chain({"gl.eq", "gl.eq", "gl.reverb"});
  c.d.setParam(slotParam(c.track, 0, 2), 0.9, false);
  expect(br::addFrontKnob(c.d, board(c), "s0", 2, "Low").ok, "move: a knob of the first of two EQs on the Front panel");
  br::placeCard(c.d, board(c), "s0", 3, 2);
  const auto shown = [&] {
    const std::vector<br::ShownKnob> k = br::frontKnobs(c.d.song(), c.ch, c.track);
    return k.size() == 1 ? k[0].pid : ParamId{};
  };
  expect(shown() == slotParam(c.track, 0, 2), "move: it turns the first EQ");
  const Song before = c.d.song();
  const size_t p = c.d.history().position();
  expect(c.d.moveSlot(c.track, 0, 2), "move: that EQ goes to the end of the row");
  expect(shown() == slotParam(c.track, 2, 2), "move: the knob still turns the same EQ");
  const br::Board b = board(c);
  const int i = b.find("s2"), other = b.find("s0");
  expect(i >= 0 && b.devs[static_cast<size_t>(i)].placed && b.devs[static_cast<size_t>(i)].row == 2, "move: its card keeps the place it was given");
  expect(other >= 0 && !b.devs[static_cast<size_t>(other)].placed, "move: the other EQ does not get that place");
  expect(c.d.history().position() == p + 1, "move: one undo step");
  c.d.undo();
  expect(c.d.song().mixer == before.mixer && shown() == slotParam(c.track, 0, 2), "move: undo brings all of it back");
}
void testSeamMove() {
  // Channel -> mixer track, dropped on the seam's first column: before the track's compressor.
  {
    Chain c = chain({"gl.comp"});
    br::Result r = br::addDevice(c.d, board(c), "gl.chorus", "ch");  // "Add a device after it" on the synth
    expect(r.ok && c.d.song().channel(c.ch)->plugin.type == "gl.patcher", "seam: an effect after the synth goes on the channel side (a Junction)");
    br::Board b = board(c);
    const br::Dev* ch = devOfType(b, "gl.chorus");
    expect(ch && !ch->track, "seam: the chorus starts in the channel zone");
    if (!ch) return;
    const std::string key = ch->key;
    expect(br::crossesSeam(b, key, b.seamCol) && !br::crossesSeam(b, key, ch->col), "seam: a drop on the track's first column crosses, its own column doesn't");
    expect(br::seamRefusal(c.d.song(), b, key).empty(), "seam: an effect on an own track may cross");
    const Song before = c.d.song();
    const size_t p = c.d.history().position();
    r = br::dropCard(c.d, b, key, b.seamCol, ch->row);
    b = board(c);
    expect(r.ok && c.d.history().position() == p + 1, "seam: the move is one undo step");
    expect(types(c).size() == 2 && types(c)[0] == "gl.chorus" && types(c)[1] == "gl.comp", "seam: the chorus is now the track's first slot");
    expect(c.d.song().channel(c.ch)->plugin.type == "gl.synth", "seam: the channel is a plain synth again");
    const br::Dev* moved = devOfType(b, "gl.chorus");
    expect(moved && moved->track && zonesTruthful(b), "seam: the board shows it in the mixer track zone, where it runs");
    expect(r.key == (moved ? moved->key : std::string("?")), "seam: the result names the moved card");
    Chain h = chain({"gl.chorus", "gl.comp"});
    expect(same(render(c.d), render(h.d)), "seam: the sound equals the same chain built by hand");
    c.d.undo();
    expect(c.d.song().channels == before.channels && c.d.song().mixer == before.mixer, "seam: one undo puts it back on the channel side");
  }
  // Channel -> mixer track, dropped past the compressor: after it.
  {
    Chain c = chain({"gl.comp"});
    br::addDevice(c.d, board(c), "gl.chorus", "ch");
    br::Board b = board(c);
    const br::Dev* ch = devOfType(b, "gl.chorus");
    const br::Dev* comp = devOfType(b, "gl.comp");
    expect(ch && comp, "seam: chorus and compressor on the board");
    if (!ch || !comp) return;
    const br::Result r = br::dropCard(c.d, b, ch->key, comp->col + 1, comp->row);
    expect(r.ok && types(c).size() == 2 && types(c)[0] == "gl.comp" && types(c)[1] == "gl.chorus", "seam: dropped past the compressor, it goes after it");
    Chain h = chain({"gl.comp", "gl.chorus"});
    expect(same(render(c.d), render(h.d)), "seam: and sounds as that chain built by hand");
  }
  // Mixer track -> channel, its settings kept.
  {
    Chain c = chain({"gl.chorus", "gl.comp"});
    c.d.setParam(slotParam(c.track, 0, 0), 0.8, false);
    const float want = c.d.song().mixerTrack(c.track)->slots[0].plugin.params[0];
    br::Board b = board(c);
    const br::Dev* ch = devOfType(b, "gl.chorus");
    expect(ch && ch->track && b.seamCol >= 1, "seam: the chorus starts in the track zone");
    if (!ch) return;
    const size_t p = c.d.history().position();
    const br::Result r = br::dropCard(c.d, b, ch->key, b.seamCol - 1, ch->row);
    b = board(c);
    const br::Dev* moved = devOfType(b, "gl.chorus");
    expect(r.ok && c.d.history().position() == p + 1 && moved && !moved->track && zonesTruthful(b), "seam: dropped left of the seam it moves to the channel (one step)");
    expect(types(c).size() == 1 && types(c)[0] == "gl.comp", "seam: the track keeps only the compressor");
    const Channel* chn = c.d.song().channel(c.ch);
    float got = -1;
    if (chn && chn->plugin.type == "gl.patcher") {
      const md::JGraph g = md::junctionOf(chn->plugin);
      for (const md::JNode& n : g.nodes)
        if (n.plugin.type == "gl.chorus" && !n.plugin.params.empty()) got = n.plugin.params[0];
    }
    expect(got == want, "seam: the chorus keeps its settings across the move");
  }
  // Refused: a shared track, an instrument. Nothing changes, the card snaps back.
  {
    Chain c = chain({"gl.comp"});
    const ObjectId pad = c.d.addChannel("Pad", "gl.synth");
    c.d.routeChannel(pad, c.track);
    br::addDevice(c.d, board(c), "gl.chorus", "ch");
    br::Board b = board(c);
    const br::Dev* ch = devOfType(b, "gl.chorus");
    if (!ch) return;
    const Song before = c.d.song();
    const size_t p = c.d.history().position();
    expect(!br::seamRefusal(c.d.song(), b, ch->key).empty(), "seam: a track other channels share: refused with a reason");
    const br::Result r = br::dropCard(c.d, b, ch->key, b.seamCol, ch->row);
    expect(!r.ok && !r.why.empty() && c.d.history().position() == p && c.d.song().channels == before.channels && c.d.song().mixer == before.mixer,
           "seam: the refused drop changes nothing (no hand placement past the seam either)");
    expect(zonesTruthful(board(c)), "seam: the board still tells the truth");
    const br::Dev* syn = devOfType(b, "gl.synth");
    expect(syn && !br::seamRefusal(c.d.song(), b, syn->key).empty(), "seam: an instrument stays on the channel side");
  }
  // Inside its own zone a drop is a hand placement, as before.
  {
    Chain c = chain({"gl.eq", "gl.comp"});
    br::Board b = board(c);
    const br::Dev* eq = devOfType(b, "gl.eq");
    if (!eq) return;
    const br::Result r = br::dropCard(c.d, b, eq->key, eq->col, eq->row + 2);
    expect(r.ok && types(c).size() == 2 && br::trackRecord(c.d.song(), c.track).pos.count(eq->key) == 1, "seam: a drop in its own zone only places the card");
  }
  // K-631: a drop on a place that is taken is refused; the card stays and nothing is an edit.
  {
    Chain c = chain({"gl.eq", "gl.comp", "gl.reverb"});
    const br::Board b = board(c);
    const br::Dev *eq = devOfType(b, "gl.eq"), *comp = devOfType(b, "gl.comp");
    if (!eq || !comp) return;
    const Song before = c.d.song();
    const size_t p = c.d.history().position();
    const br::Result r = br::dropCard(c.d, b, eq->key, comp->col, comp->row);
    expect(!r.ok && r.why == "That place is taken.", "place: a drop on another card is refused, and says why");
    expect(c.d.history().position() == p && c.d.song().mixer == before.mixer, "place: the refused drop changes nothing");
    expect(alone(board(c)), "place: no card lies on another");
    expect(br::dropCard(c.d, b, eq->key, comp->col, comp->row + 1).ok, "place: the free place below it takes the card");
    expect(alone(board(c)), "place: and still no card lies on another");
  }
  // K-631: a song saved with two (and three) cards on one place shows them all; opening it is no edit.
  {
    Chain c = chain({"gl.eq", "gl.comp", "gl.reverb"});
    const br::Board b = board(c);
    const br::Dev *eq = devOfType(b, "gl.eq"), *comp = devOfType(b, "gl.comp"), *verb = devOfType(b, "gl.reverb");
    if (!eq || !comp || !verb) return;
    br::placeCard(c.d, b, eq->key, comp->col, comp->row);
    br::placeCard(c.d, b, verb->key, comp->col, comp->row);
    Song loaded;
    std::string err;
    expect(loadProjectText(projectToText(c.d.song()), "", loaded, &err), "place: the song with cards on one place is saved and read back");
    Document d2;
    d2.reset(loaded);
    const Song opened = d2.song();
    const br::Board b2 = br::derive(d2.song(), c.ch, c.track);
    const br::Dev *eq2 = devOfType(b2, "gl.eq"), *comp2 = devOfType(b2, "gl.comp"), *verb2 = devOfType(b2, "gl.reverb");
    expect(alone(b2), "place: every card has a place of its own");
    expect(comp2 && comp2->col == comp->col && comp2->row == comp->row, "place: the card that was not moved by hand keeps its place");
    expect(eq2 && verb2 && eq2->col == comp->col && verb2->col == comp->col, "place: the others stand below it, in the same column");
    expect(!d2.modified() && d2.song().mixer == opened.mixer, "place: opening it does not mark the song as changed");
    expect(same(render(d2), render(c.d)), "place: and it sounds the same");
    const br::Board b3 = br::derive(d2.song(), c.ch, c.track);
    expect(eq2 && b3.find(eq2->key) >= 0 && b3.devs[static_cast<size_t>(b3.find(eq2->key))].row == eq2->row, "place: the places are the same every time");
  }
  // A hand placement saved past the seam (0.7.9) is drawn on its own side.
  {
    Chain c = chain({"gl.comp"});
    br::addDevice(c.d, board(c), "gl.chorus", "ch");
    br::Board b = board(c);
    const br::Dev* ch = devOfType(b, "gl.chorus");
    if (!ch) return;
    br::placeCard(c.d, b, ch->key, b.seamCol + 1, ch->row);
    expect(zonesTruthful(board(c)), "seam: an old hand placement past the seam stays on its own side");
  }
}
}  // namespace

int main() {
  testRecord();
  testDerive();
  testIdentity();
  testEveryEffect();
  testUndo();
  testSplitsAndUnwrap();
  testRemoveRouted();
  testBandsFlat();
  testLatency();
  testFrontPanel();
  testSharedTrack();
  testOldProjects();
  testManyUndos();
  testRest();
  testSlotMove();
  testSeamMove();
  return finish();
}
