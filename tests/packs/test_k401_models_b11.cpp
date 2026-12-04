// Gridline - the redrawn editors of Halftone, Facet, Alloy and String Model (batch 11) leave the
// instruments as they were:
//   1. sound: the default state and every factory preset render bit for bit as before the new
//      editors (hashes taken from the build before them: GL_B11_PRINT=1 prints the table);
//   2. state: every parameter (name, range, default, kind, choices) is unchanged, so a project or
//      preset saved before loads with every value identical, and a short (old) parameter vector is
//      padded with the same defaults;
//   3. collaboration: a knob drag, a switch and a drawn-data edit (the curve / partial editors go
//      through one whole-state edit) reach the other person, and one undo takes each back for them.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/core/Params.h"
#include "../../src/core/Project.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../Check.h"
#include "../RenderPrint.h"
#include "../collab/CollabSim.h"

using namespace gl;

namespace {

const char* const kTypes[] = {"gl.harmor", "gl.additive", "gl.alloy", "gl.string"};

uint64_t fnv(uint64_t h, const void* p, size_t n) {
  const auto* b = static_cast<const unsigned char*>(p);
  for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  return h;
}
uint64_t fnvStr(uint64_t h, const std::string& s) { return fnv(h, s.data(), s.size()); }

// Two notes (one held over the other), 1.5 s at 44.1 kHz in 256-sample blocks: the hash of every sample.
uint64_t renderHash(const PluginState& st, std::string* print = nullptr) {
  auto g = packs::createGenerator(st.type);
  if (!g) return 0;
  ChannelAux aux;
  packs::prepareAux(st, aux);
  ProcessContext ctx;
  ctx.sampleRate = 44100;
  ctx.tempo = 120;
  constexpr int total = 66150, block = 256;
  std::vector<float> L(block), R(block), allL, allR;
  uint64_t h = 1469598103934665603ull;
  for (int pos = 0; pos < total; pos += block) {
    const int n = std::min(block, total - pos);
    if (pos == 0) g->noteOn(1, 60, 0.8f, 0);
    if (pos == 11008) g->noteOn(2, 67, 0.6f, 32);
    if (pos == 33024) g->noteOff(1, 0);
    if (pos == 44032) g->noteOff(2, 10);
    std::fill(L.begin(), L.end(), 0.0f);
    std::fill(R.begin(), R.end(), 0.0f);
    g->process(st, aux, ctx, L.data(), R.data(), n);
    h = fnv(h, L.data(), sizeof(float) * static_cast<size_t>(n));
    h = fnv(h, R.data(), sizeof(float) * static_cast<size_t>(n));
    allL.insert(allL.end(), L.begin(), L.begin() + n);
    allR.insert(allR.end(), R.begin(), R.begin() + n);
  }
  if (print) *print = test::renderPrint(allL, allR);
  return h;
}

uint64_t paramHash(const PluginInfo& info) {
  uint64_t h = 1469598103934665603ull;
  for (const ParamDesc& d : info.params) {
    h = fnvStr(h, d.name);
    h = fnvStr(h, d.unit);
    const double nums[3] = {d.min, d.max, d.def};
    h = fnv(h, nums, sizeof nums);
    const int kind = static_cast<int>(d.kind), scale = static_cast<int>(d.scale);
    h = fnv(h, &kind, sizeof kind);
    h = fnv(h, &scale, sizeof scale);
    for (const std::string& c : d.choices) h = fnvStr(h, c);
  }
  return h;
}

struct Golden {
  const char* type;
  int preset;  // -1 default state
  uint64_t hash;
};
// Taken from the build before the new editors (ca2a0100).
const Golden kRender[] = {
#include "k401_models_b11_golden.inc"
    {"", -2, 0}};
// The same renders as portable prints (RenderPrint.h), for machines whose last bits differ.
struct PrintGolden {
  const char* type;
  int preset;
  const char* print;
};
const PrintGolden kPrints[] = {
#include "k401_models_b11_prints.inc"
    {"", -2, ""}};
struct ParamGolden {
  const char* type;
  size_t count;
  uint64_t hash;
};
const ParamGolden kParams[] = {
#include "k401_models_b11_params.inc"
    {"", 0, 0}};

double paramOf(const sim::Peer& p, ParamId pid) {
  const std::optional<double> v = getParam(p.doc.song(), pid);
  return v ? *v : std::nan("");
}

}  // namespace

int main() {
  const bool print = std::getenv("GL_B11_PRINT") != nullptr;
  // 1. Sound.
  for (const char* type : kTypes) {
    const PluginInfo* info = findPlugin(type);
    expect(info != nullptr, (std::string(type) + ": registered").c_str());
    if (!info) continue;
    for (int i = -1; i < static_cast<int>(info->presets.size()); ++i) {
      const PluginState st = i < 0 ? defaultPluginState(type) : presetState(*info, static_cast<size_t>(i));
      std::string pr;
      const uint64_t h = renderHash(st, &pr);
      if (print) std::printf("{\"%s\", %d, 0x%016llxull},\n", type, i, static_cast<unsigned long long>(h));
      if (std::getenv("GL_RENDER_PRINTS")) std::printf("{\"%s\", %d, \"%s\"},\n", type, i, pr.c_str());
      bool printSame = false;
      for (const PrintGolden& p : kPrints)
        if (std::strcmp(p.type, type) == 0 && p.preset == i) printSame = test::printsClose(p.print, pr);
      bool found = false;
      for (const Golden& g : kRender)
        if (std::strcmp(g.type, type) == 0 && g.preset == i) {
          found = true;
          const std::string what = std::string(type) + (i < 0 ? std::string(" default") : " preset '" + info->presets[static_cast<size_t>(i)].name + "'") +
                                   ": renders bit for bit as before";
          expect(g.hash == h || printSame, what.c_str());
        }
      if (!print) expect(found, (std::string(type) + " " + std::to_string(i) + ": has a recorded render").c_str());
    }
  }
  // 2. State.
  for (const char* type : kTypes) {
    const PluginInfo* info = findPlugin(type);
    if (!info) continue;
    const uint64_t h = paramHash(*info);
    if (print) std::printf("PARAMS {\"%s\", %zu, 0x%016llxull},\n", type, info->params.size(), static_cast<unsigned long long>(h));
    for (const ParamGolden& g : kParams)
      if (std::strcmp(g.type, type) == 0) {
        expect(g.count == info->params.size(), (std::string(type) + ": same number of parameters").c_str());
        expect(g.hash == h, (std::string(type) + ": every parameter's name, range, default and choices unchanged").c_str());
      }
    PluginState old = defaultPluginState(type);
    const size_t n = old.params.size();
    for (size_t k = 0; k < n; ++k) {
      const ParamDesc& d = info->params[k];
      old.params[k] = static_cast<float>(d.clamp(d.min + (d.max - d.min) * static_cast<double>((k * 37) % 101) / 100.0));
    }
    PluginState shorter = old;
    shorter.params.resize(n / 2);
    normalizePluginState(shorter);
    bool same = shorter.params.size() == n;
    for (size_t k = 0; same && k < n; ++k) {
      float def = static_cast<float>(info->params[k].def);
      for (const auto& [idx, was] : info->legacyDefaults)  // K-464: a parameter newer than the state keeps its old default
        if (static_cast<size_t>(idx) == k) def = was;
      same = k < n / 2 ? shorter.params[k] == old.params[k] : shorter.params[k] == def;
    }
    expect(same, (std::string(type) + ": an old short state keeps its values and pads the rest with the defaults").c_str());
    PluginState full = old;
    normalizePluginState(full);
    expect(full.params == old.params, (std::string(type) + ": a saved state loads with every value identical").c_str());
  }
  // 3. Collaboration.
  {
    using namespace sim;
    Clock clock;
    Net net(1101);
    Peer A, B;
    A.label = "Alex";
    B.label = "Sam";
    for (Peer* p : {&A, &B}) p->id = crypto::Identity::generate();
    A.doc.reset(makeEmptySong());
    A.folder = tmpDir("k401_b11_a");
    B.folder = tmpDir("k401_b11_b");
    std::string err;
    A.s = Session::create(A.doc, config(A.folder, A.id, A.label, &clock), &err);
    net.add(&A);
    B.s = Session::join(B.doc, config(B.folder, B.id, B.label, &clock), ticketOf(*A.s), &err);
    A.s->admitMember(memberOf(B));
    net.add(&B);
    net.connect(&A, &B);
    auto sync = [&] { settle(net, {&A, &B}, clock); };
    sync();
    for (const char* type : kTypes) {
      A.doc.addChannel(type, type);
      sync();
    }
    for (const char* type : kTypes) {
      const Channel* ch = nullptr;
      for (const Channel& c : A.doc.song().channels)
        if (c.plugin.type == type) ch = &c;
      expect(ch != nullptr, (std::string(type) + ": channel").c_str());
      if (!ch) continue;
      const ObjectId id = ch->id;
      const PluginInfo* info = findPlugin(type);
      int knob = -1, sw = -1;
      for (size_t k = 0; k < info->params.size(); ++k) {
        const ParamDesc& d = info->params[k];
        if (knob < 0 && d.kind == ParamKind::Continuous) knob = static_cast<int>(k);
        if (sw < 0 && (d.kind == ParamKind::Choice || d.kind == ParamKind::Toggle)) sw = static_cast<int>(k);
      }
      for (int k : {knob, sw}) {
        if (k < 0) continue;
        const ParamDesc& d = info->params[static_cast<size_t>(k)];
        const ParamId pid = channelPluginParam(id, k);
        const double before = paramOf(A, pid);
        double target = d.kind == ParamKind::Continuous ? before + (d.max - d.min) * 0.25 : (before >= d.max ? d.min : before + 1);
        if (target > d.max) target = before - (d.max - d.min) * 0.25;
        if (d.kind == ParamKind::Continuous)
          for (int s = 1; s <= 4; ++s) A.doc.setParam(pid, before + (target - before) * s / 4.0, true);
        else
          A.doc.setParam(pid, target, false);
        A.doc.endGesture();
        sync();
        const std::string what = std::string(type) + " " + d.name;
        expect(std::abs(paramOf(B, pid) - paramOf(A, pid)) < 1e-6 && std::abs(paramOf(B, pid) - before) > 1e-9, (what + ": the edit reaches the collaborator").c_str());
        A.doc.undo();
        sync();
        expect(std::abs(paramOf(B, pid) - before) < 1e-6, (what + ": one undo takes it back for the collaborator").c_str());
      }
      // Drawn data (curves, partial tables): one whole-state edit, as the editors make it.
      std::string dataBefore;
      for (const Channel& c : B.doc.song().channels)
        if (c.id == id) dataBefore = c.plugin.data;
      A.doc.editChannel(id, "Edit curve", [&](Channel& c) { c.plugin.data += " "; });
      sync();
      std::string seen;
      for (const Channel& c : B.doc.song().channels)
        if (c.id == id) seen = c.plugin.data;
      expect(seen == dataBefore + " ", (std::string(type) + ": a drawn-data edit reaches the collaborator").c_str());
      A.doc.undo();
      sync();
      for (const Channel& c : B.doc.song().channels)
        if (c.id == id) seen = c.plugin.data;
      expect(seen == dataBefore, (std::string(type) + ": one undo takes the drawn-data edit back for the collaborator").c_str());
    }
    expect(songText(A) == songText(B), "both projects end identical");
  }
  return finish();
}
