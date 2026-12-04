// Gridline - the round 22 G2 editors (option B): the controllers Peak Follower (gl.peakctl), X-Y Pad (gl.xyctl),
// X-Y-Z Pad (gl.xyzctl), Formula Mod (gl.formulactl), Control Deck (gl.surface) and the routing plugins Mixer Send
// (gl.send), Bus Send (gl.bussend), Bus Return (gl.busreturn). The editors change the drawing only, plus one fix: a
// new Mixer Send targets no track (it used to target mixer track 1, which is often its own track); states saved
// before keep their target. This checks the parameter tables, the title band, the default state and every factory
// preset (finite, block-size independent, silence in giving silence out), that the controllers' outputs and the
// routing in whole songs are what they were (the --hashes dev mode prints them for a before / after comparison),
// the laws the editors draw against the engines themselves, the Control Deck's inspector data edits, and the
// states saved by main (tests/fixtures/k401_g2_states.json).
//
// Dev modes (not run by ctest):
//   gridline_test_k401_g2 --hashes          one line per type / preset / song: a hash of the processed samples and of
//                                           the controller outputs, and of whole-song renders with sends, buses and
//                                           controller links (run with the build before and after and compare)
//   gridline_test_k401_g2 --states <file>   the fixture lines (a state with every parameter away from its default,
//                                           and the parameter table) in the format of tests/fixtures/k401_main_states.json
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <deque>
#include <vector>
#include "../Check.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/PluginInfo.h"
#include "core/PluginParams.h"
#include "core/Project.h"
#include "engine/Effects.h"
#include "engine/Program.h"
#include "engine/Render.h"
#include "packs/Packs.h"
#include "packs/modulation/modulation.h"
#include "packs/modulation/modulation_dsp.h"
#include "packs/modulation/g2_model.h"

using namespace gl;
namespace mod = gl::packs::modulation;

namespace {

struct Kind {
  const char* type;
  size_t count;
};
const Kind kTypes[8] = {{"gl.peakctl", 25}, {"gl.xyctl", 10},  {"gl.xyzctl", 10},   {"gl.formulactl", 4},
                        {"gl.surface", 65}, {"gl.send", 5},    {"gl.bussend", 3},   {"gl.busreturn", 3}};

struct Buf {
  std::vector<float> L, R;
  std::vector<float> ctl;  // controller outputs after each block
  bool finite = true;
  float peak = 0;
};

// A test signal: a decaying two-tone burst every 6000 frames plus a little noise (deterministic).
Buf input(int total) {
  Buf b;
  b.L.assign(static_cast<size_t>(total), 0.f);
  b.R.assign(static_cast<size_t>(total), 0.f);
  uint32_t seed = 22022u;
  for (int i = 0; i < total; ++i) {
    const int ph = i % 6000;
    const double env = std::exp(-ph / 1500.0);
    seed = seed * 1664525u + 1013904223u;
    const double nz = (static_cast<double>(seed >> 8) / 16777216.0 - 0.5) * 0.04;
    b.L[static_cast<size_t>(i)] = static_cast<float>(env * 0.5 * std::sin(i * 0.031) + nz);
    b.R[static_cast<size_t>(i)] = static_cast<float>(env * 0.5 * std::sin(i * 0.047 + 0.3) - nz);
  }
  return b;
}

Buf run(const PluginState& st, const Buf& in, int block, bool playing = true) {
  Buf o = in;
  o.ctl.clear();
  auto fx = createEffect(st.type);
  if (!fx) {
    o.finite = false;
    return o;
  }
  ChannelAux aux;
  packs::prepareAux(st, aux);
  fx->prepareHost(st, 48000.0);
  ProcessContext ctx;
  ctx.sampleRate = 48000.0;
  ctx.tempo = 120.0;
  ctx.ppq = 96;
  ctx.playing = playing;
  std::vector<float> sl(static_cast<size_t>(block)), sr(static_cast<size_t>(block));
  SideIo io;
  io.sendL = sl.data();
  io.sendR = sr.data();
  fx->setSideIo(io);
  const int total = static_cast<int>(in.L.size());
  const double spt = ctx.sampleRate * 60.0 / (ctx.tempo * ctx.ppq);
  for (int pos = 0; pos < total; pos += block) {
    const int n = std::min(block, total - pos);
    std::fill(sl.begin(), sl.end(), 0.f);
    std::fill(sr.begin(), sr.end(), 0.f);
    ctx.tick = pos / spt;
    fx->processAux(st, aux, ctx, o.L.data() + pos, o.R.data() + pos, n);
    float c[64] = {};
    const int k = fx->controlOutputs(c, 64);
    for (int q = 0; q < k; ++q) o.ctl.push_back(c[q]);
    for (int i = 0; i < n; ++i) o.L[static_cast<size_t>(pos + i)] += sl[static_cast<size_t>(i)] * 0.5f, o.R[static_cast<size_t>(pos + i)] += sr[static_cast<size_t>(i)] * 0.5f;
  }
  for (size_t i = 0; i < o.L.size(); ++i) {
    if (!std::isfinite(o.L[i]) || !std::isfinite(o.R[i])) o.finite = false;
    o.peak = std::max({o.peak, std::fabs(o.L[i]), std::fabs(o.R[i])});
  }
  for (float v : o.ctl)
    if (!std::isfinite(v)) o.finite = false;
  return o;
}

uint64_t hashFloats(uint64_t h, const std::vector<float>& v) {
  for (float x : v) {
    uint32_t b;
    std::memcpy(&b, &x, 4);
    h = (h ^ b) * 1099511628211ull;
  }
  return h;
}
uint64_t hashOf(const Buf& o) { return hashFloats(hashFloats(hashFloats(1469598103934665603ull, o.L), o.R), o.ctl); }

// A value of parameter d away from its default (deterministic).
float awayFrom(const ParamDesc& d, uint32_t salt) {
  if (d.kind == ParamKind::Choice) {
    const int n = static_cast<int>(d.choices.size());
    return n > 1 ? static_cast<float>((static_cast<int>(std::lround(d.def)) + 1 + static_cast<int>(salt % static_cast<uint32_t>(n - 1))) % n)
                 : static_cast<float>(d.def);
  }
  if (d.kind == ParamKind::Toggle) return d.def >= 0.5 ? 0.0f : 1.0f;
  const double f = 0.05 + 0.9 * static_cast<double>((salt * 2654435761u) >> 8 & 0xFFFF) / 65535.0;
  double v = d.min + (d.max - d.min) * f;
  if (std::fabs(v - d.def) < (d.max - d.min) * 0.02) v = d.min + (d.max - d.min) * (f < 0.5 ? f + 0.3 : f - 0.3);
  v = std::round(v * 1000.0) / 1000.0;
  return static_cast<float>(d.clamp(v));
}

Json tableOf(const PluginInfo& info) {
  Json t = Json::makeArray();
  for (const ParamDesc& d : info.params) {
    Json row = Json::makeArray();
    row.array.push_back(Json::makeString(d.name));
    row.array.push_back(Json::makeNumber(d.min));
    row.array.push_back(Json::makeNumber(d.max));
    row.array.push_back(Json::makeNumber(d.def));
    row.array.push_back(Json::makeNumber(static_cast<double>(static_cast<int>(d.kind))));
    row.array.push_back(Json::makeNumber(static_cast<double>(static_cast<int>(d.scale))));
    row.array.push_back(Json::makeNumber(static_cast<double>(d.choices.size())));
    t.array.push_back(row);
  }
  return t;
}

// ---- whole songs: sends, buses and controller links (the routing and the controllers' targets)
// (Filled in place: MSVC will not return a Document by value, its undo groups can only move.)
void baseDoc(Document& d) {
  d.reset(makeEmptySong());
  d.setParam(songParam(SongParam::Tempo), 128.0, false);
  d.setPatternLength(d.song().patterns[0].id, 2, 16);
  d.addClip(d.song().patterns[0].id, 0, 0);
}
ObjectId leadInto(Document& d, size_t insert) {
  const ObjectId c = d.addChannel("lead", "gl.synth");
  d.routeChannel(c, d.song().mixer[insert].id);
  for (int k = 0; k < 8; ++k) d.addNote(d.song().patterns[0].id, c, {k * 48, 36, 48 + (k * 5) % 19, 100});
  return c;
}
ModLink linkOf(ObjectId srcOwner, int srcSlot, int output, ParamId target) {
  ModLink l;
  l.sourceOwner = srcOwner;
  l.sourceSlot = srcSlot;
  l.sourceOutput = output;
  l.owner = target.owner;
  l.index = target.index;
  return l;
}
struct SongCase {
  std::string name;
  Document doc;
};
// (a deque: it never moves the cases it holds; a vector growing would copy them on MSVC, where a
// Document's move is not noexcept, and a Document cannot be copied)
std::deque<SongCase> songCases() {
  std::deque<SongCase> v;
  auto ins = [](Document& d, size_t i) { return d.song().mixer[i].id; };
  {  // Mixer Send, mixer-track numbering, with pan
    Document d;
    baseDoc(d);
    leadInto(d, 1);
    d.setSlotPlugin(ins(d, 1), 0, "gl.send");
    d.setParam(slotParam(ins(d, 1), 0, mod::SnTarget), 3);
    d.setParam(slotParam(ins(d, 1), 0, mod::SnLevel), 0.8);
    d.setParam(slotParam(ins(d, 1), 0, mod::SnPan), -0.4);
    d.setParam(slotParam(ins(d, 1), 0, mod::SnDry), 0.6);
    d.setSlotPlugin(ins(d, 3), 0, "gl.filter");
    v.push_back({"send track numbering", std::move(d)});
  }
  {  // Mixer Send, route numbering (the hosting track's second route), with the route pan matrix
    Document d;
    baseDoc(d);
    leadInto(d, 1);
    d.setSend(ins(d, 1), ins(d, 4), 1.0f);
    d.setSlotPlugin(ins(d, 1), 0, "gl.send");
    d.setParam(slotParam(ins(d, 1), 0, mod::SnRoute), 1);
    d.setParam(slotParam(ins(d, 1), 0, mod::SnTarget), 2);
    d.setParam(slotParam(ins(d, 1), 0, mod::SnPan), 0.55);
    d.setParam(slotParam(ins(d, 1), 0, mod::SnDry), 0.3);
    v.push_back({"send route numbering", std::move(d)});
  }
  {  // Mixer Send targeting no track: only the dry part plays
    Document d;
    baseDoc(d);
    leadInto(d, 2);
    d.setSlotPlugin(ins(d, 2), 0, "gl.send");
    d.setParam(slotParam(ins(d, 2), 0, mod::SnTarget), -1);
    d.setParam(slotParam(ins(d, 2), 0, mod::SnDry), 0.5);
    v.push_back({"send to none", std::move(d)});
  }
  {  // Bus Send on 1 and 2 to bus 3, Bus Return of bus 3 on 5, a return of another bus on 6
    Document d;
    baseDoc(d);
    leadInto(d, 1);
    const ObjectId c2 = d.addChannel("bass", "gl.synth");
    d.routeChannel(c2, ins(d, 2));
    d.addNote(d.song().patterns[0].id, c2, {0, 300, 36, 110});
    for (size_t t : {1u, 2u}) {
      d.setSlotPlugin(ins(d, t), 0, "gl.bussend");
      d.setParam(slotParam(ins(d, t), 0, mod::BsBus), 2);
      d.setParam(slotParam(ins(d, t), 0, mod::BsLevel), t == 1 ? 1.1 : 0.4);
      d.setParam(slotParam(ins(d, t), 0, mod::BsDry), t == 1 ? 0.2 : 0.9);
    }
    d.setSlotPlugin(ins(d, 5), 0, "gl.busreturn");
    d.setParam(slotParam(ins(d, 5), 0, mod::BrBus), 2);
    d.setParam(slotParam(ins(d, 5), 0, mod::BrLevel), 0.7);
    d.setParam(slotParam(ins(d, 5), 0, mod::BrDry), 0.5);
    d.setSlotPlugin(ins(d, 6), 0, "gl.busreturn");
    d.setParam(slotParam(ins(d, 6), 0, mod::BrBus), 4);
    v.push_back({"bus send and return", std::move(d)});
  }
  // Controllers on insert 1 driving the lead's mixer track volume (insert 2) and pan through links.
  for (const char* ctl : {"gl.peakctl", "gl.xyctl", "gl.xyzctl", "gl.formulactl", "gl.surface"}) {
    Document d;
    baseDoc(d);
    leadInto(d, 1);
    const ObjectId c3 = d.addChannel("pad", "gl.synth");
    d.routeChannel(c3, ins(d, 2));
    d.addNote(d.song().patterns[0].id, c3, {0, 380, 60, 90});
    d.setSlotPlugin(ins(d, 1), 0, ctl);
    const std::string t = ctl;
    if (t == "gl.peakctl") {
      d.setParam(slotParam(ins(d, 1), 0, mod::LfRAmount), 180);
      d.setParam(slotParam(ins(d, 1), 0, mod::LfShape), 1);
    } else if (t == "gl.xyctl") {
      d.setParam(slotParam(ins(d, 1), 0, mod::XyX), 0.8);
      d.setParam(slotParam(ins(d, 1), 0, mod::XyY), 0.2);
      d.setParam(slotParam(ins(d, 1), 0, mod::XyXTension), 0.5);
      d.setParam(slotParam(ins(d, 1), 0, mod::XyInvertY), 1);
    } else if (t == "gl.xyzctl") {
      d.setParam(slotParam(ins(d, 1), 0, mod::XzZ), 0.9);
      d.setParam(slotParam(ins(d, 1), 0, mod::XzX), 0.3);
      d.setParam(slotParam(ins(d, 1), 0, mod::XzZMin), 0.2);
    } else if (t == "gl.formulactl") {
      d.setParam(slotParam(ins(d, 1), 0, mod::FmA), 0.7);
      d.setParam(slotParam(ins(d, 1), 0, mod::FmB), 0.2);
      PluginState st = d.song().mixer[1].slots[0].plugin;
      st.data = "tri(bar) * a + b * (1 - a)";
      d.editMixerTrack(ins(d, 1), "formula", [&](MixerTrack& m) { m.slots[0].plugin = st; });
    } else {
      d.setParam(slotParam(ins(d, 1), 0, 0), 0.3);
      d.setParam(slotParam(ins(d, 1), 0, 1), 0.9);
    }
    d.setModLink(linkOf(ins(d, 1), 0, 0, mixerParam(ins(d, 2), MixerParam::Volume)));
    d.setModLink(linkOf(ins(d, 1), 0, std::min(1, static_cast<int>(findPlugin(ctl)->outputs.size()) - 1), mixerParam(ins(d, 2), MixerParam::Pan)));
    v.push_back({std::string("links from ") + ctl, std::move(d)});
  }
  return v;
}
uint64_t renderHash(const Song& s, float* peak) {
  RenderOptions o;
  o.sampleRate = 44100;
  const AudioBuffer b = renderSong(s, o);
  *peak = 0;
  for (float x : b.data) *peak = std::max(*peak, std::fabs(x));
  return hashFloats(1469598103934665603ull, b.data);
}

}  // namespace

// A routing project for the editors' screenshots: inserts 1-5 send to bus 2, inserts 6-10 return it (five partners
// each way, so four rows and "+1 more"), insert 1 and insert 6 named with 30 characters, a Mixer Send on insert 1
// (slot 2) at the widest label (125 %, L100) to insert 6.
void routingShotDoc(Document& d) {
  d.reset(makeEmptySong());
  auto ins = [&](size_t i) { return d.song().mixer[i].id; };
  const char* names[11] = {"", "A track name of thirty letters", "Snare", "Hat", "Clap", "Perc",
                           "Reverb return with a long name", "Delay", "Chorus", "Plate", "Room"};
  for (size_t i = 1; i <= 10 && i < d.song().mixer.size(); ++i) {
    d.editMixerTrack(ins(i), "name", [&](MixerTrack& m) { m.name = names[i]; });
    d.setSlotPlugin(ins(i), 0, i <= 5 ? "gl.bussend" : "gl.busreturn");
    d.setParam(slotParam(ins(i), 0, 0), 1);
    d.setParam(slotParam(ins(i), 0, 1), 1.25);
  }
  d.setSlotPlugin(ins(1), 1, "gl.send");
  d.setParam(slotParam(ins(1), 1, mod::SnTarget), 6);
  d.setParam(slotParam(ins(1), 1, mod::SnLevel), 1.25);
  d.setParam(slotParam(ins(1), 1, mod::SnPan), -1);
}

int main(int argc, char** argv) {
  if (argc > 2 && std::strcmp(argv[1], "--routing-project") == 0) {
    std::string err;
    Document d;
    routingShotDoc(d);
    const bool ok = saveProject(argv[2], d.song(), &err);
    std::printf("%s\n", ok ? "saved" : err.c_str());
    return ok ? 0 : 1;
  }
  if (argc > 1 && std::strcmp(argv[1], "--hashes") == 0) {
    const Buf in = input(24000);
    for (const Kind& k : kTypes) {
      const PluginInfo* info = findPlugin(k.type);
      if (!info) continue;
      std::printf("%s | params %zu\n", k.type, info->params.size());
      for (size_t pi = 0; pi <= info->presets.size(); ++pi) {
        PluginState st = pi == 0 ? defaultPluginState(k.type) : presetState(*info, pi - 1);
        if (std::string(k.type) == "gl.send") st.params[mod::SnTarget] = 3;  // the default target changed (the fix); compare the sound
        const Buf o = run(st, in, 256);
        std::printf("%s | %s | %016llx | peak %.6f\n", k.type, pi == 0 ? "(default)" : info->presets[pi - 1].name.c_str(),
                    static_cast<unsigned long long>(hashOf(o)), static_cast<double>(o.peak));
      }
      if (std::string(k.type) == "gl.peakctl")
        for (int m = 0; m < 2; ++m) {
          PluginState st = defaultPluginState(k.type);
          st.params[mod::PkModel] = static_cast<float>(m);
          st.params[mod::LfRAmount] = 160.f;
          st.params[mod::LfAmount] = 0.6f;
          const Buf o = run(st, in, 256);
          std::printf("%s | engine %d | %016llx | peak %.6f\n", k.type, m, static_cast<unsigned long long>(hashOf(o)), static_cast<double>(o.peak));
        }
    }
    for (SongCase& c : songCases()) {
      float pk = 0;
      const uint64_t h = renderHash(c.doc.song(), &pk);
      std::printf("song | %s | %016llx | peak %.6f\n", c.name.c_str(), static_cast<unsigned long long>(h), static_cast<double>(pk));
    }
    return 0;
  }
  if (argc > 2 && std::strcmp(argv[1], "--states") == 0) {
    std::ofstream out(argv[2]);
    out << "{\"plugins\": [\n";
    bool first = true;
    for (const Kind& k : kTypes) {
      const PluginInfo* info = findPlugin(k.type);
      if (!info) continue;
      PluginState st = info->presets.empty() ? defaultPluginState(k.type) : presetState(*info, info->presets.size() - 1);
      for (size_t i = 0; i < info->params.size(); ++i) st.params[i] = awayFrom(info->params[i], static_cast<uint32_t>(i * 7919u + 13u));
      if (std::string(k.type) == "gl.surface") st.data = "0 Cutoff\n1 Fader\n2 Hit\n3 Hold\n4 Pad\n5 \n0 Control 7\n0 Control 8\n";
      if (std::string(k.type) == "gl.formulactl") st.data = "saw(beat) * a";
      Json e = Json::makeObject();
      e.object["state"] = pluginStateToJson(st);
      e.object["table"] = tableOf(*info);
      out << (first ? "" : ",\n") << jsonCompact(e);
      first = false;
    }
    out << "\n]}\n";
    return 0;
  }

  // ---- tables, title band, presets, audio
  for (const Kind& k : kTypes) {
    const std::string type = k.type;
    const PluginInfo* info = findPlugin(k.type);
    expect(info != nullptr, (type + ": registered").c_str());
    if (!info) continue;
    expect(info->params.size() == k.count, (type + ": keeps all " + std::to_string(k.count) + " parameters").c_str());
    expect(info->ownTitleBand, (type + ": the editor draws the title band, so the window header leaves out the name").c_str());
    expect(info->editorWidth >= 440 && info->editorWidth <= 1000, (type + ": editor width fits a 1280 px screen").c_str());
    expect(info->presets.size() >= 2 && info->presets.size() <= 6, (type + ": 2 to 6 factory presets").c_str());
    bool rangesOk = true;
    for (const ParamDesc& d : info->params)
      if (d.name.empty() || d.clamp(d.def) != d.def) rangesOk = false;
    expect(rangesOk, (type + ": every parameter named, every default inside its range").c_str());
    PluginState shortSt;
    shortSt.type = type;
    shortSt.params = {0.5f, 0.25f};
    normalizePluginState(shortSt);
    expect(shortSt.params.size() == info->params.size(), (type + ": a short state normalises to the full table").c_str());
    expect(run(shortSt, input(6000), 256).finite, (type + ": a short (old) state processes finite audio").c_str());
    {
      Buf z;
      z.L.assign(48000, 0.f);
      z.R.assign(48000, 0.f);
      const Buf o = run(defaultPluginState(k.type), z, 256);
      expect(o.finite && o.peak < 1e-6f, (type + ": silence in gives silence out").c_str());
    }
    const Buf in = input(24000);
    for (size_t pi = 0; pi <= info->presets.size(); ++pi) {
      const PluginState st = pi == 0 ? defaultPluginState(k.type) : presetState(*info, pi - 1);
      const std::string name = pi == 0 ? "default" : info->presets[pi - 1].name;
      const Buf o = run(st, in, 256);
      expect(o.finite && o.peak < 16.0f, (type + " " + name + ": processes finite audio").c_str());
    }
    for (int side = 0; side < 2; ++side) {
      PluginState st = defaultPluginState(k.type);
      for (size_t i = 0; i < info->params.size() && i < st.params.size(); ++i)
        st.params[i] = static_cast<float>(side == 0 ? info->params[i].min : info->params[i].max);
      const Buf o = run(st, input(12000), 256);
      expect(o.finite, (type + (side == 0 ? ": every parameter at its minimum" : ": every parameter at its maximum") + " gives finite audio").c_str());
    }
    if (type != "gl.peakctl" && type != "gl.formulactl") {  // these two evaluate on the song's ticks / a 16-sample grid
      const PluginState st = defaultPluginState(k.type);
      const Buf in2 = input(12000);
      const Buf a = run(st, in2, 64), b = run(st, in2, 997);
      float diff = 0;
      for (size_t i = 0; i < a.L.size(); ++i) diff = std::max({diff, std::fabs(a.L[i] - b.L[i]), std::fabs(a.R[i] - b.R[i])});
      expect(a.finite && b.finite && diff < 1e-6f, (type + ": the same audio in blocks of 64 and 997 frames").c_str());
    }
  }

  // ---- Mixer Send: a new one targets no track; states saved before keep their target
  {
    const PluginState fresh = defaultPluginState("gl.send");
    expect(fresh.params[mod::SnTarget] == -1.0f, "gl.send: a new Mixer Send targets no track (not mixer track 1)");
    Document d;
    baseDoc(d);
    leadInto(d, 1);
    const ObjectId i1 = d.song().mixer[1].id;
    expect(d.setSlotPlugin(i1, 0, "gl.send"), "gl.send: placed on insert 1");
    expect(d.song().mixer[1].slots[0].plugin.params[mod::SnTarget] == -1.0f, "gl.send: placed on mixer track 1, it does not target its own track");
    {
      ProgramBuilder b;
      auto prog = b.build(d.song());
      expect(prog && prog->mixer[1].slots[0].sendTo < 0, "gl.send: a new send routes nowhere until a target is picked");
    }
    // A project saved with the former default (target 1) keeps it.
    PluginState saved = defaultPluginState("gl.send");
    saved.params[mod::SnTarget] = 1.0f;
    const std::string text = jsonCompact(pluginStateToJson(saved));
    Json j;
    expect(jsonParse(text, j), "gl.send: saved state parses");
    const PluginState back = pluginStateFromJson(j);
    expect(back.params[mod::SnTarget] == 1.0f, "gl.send: a saved target of 1 loads as 1");
    // The target is the first parameter, so every saved state carries it: a state saved with only the target keeps
    // it; an empty list is a new instance and targets none.
    PluginState shortSt;
    shortSt.type = "gl.send";
    shortSt.params = {1.0f};
    normalizePluginState(shortSt);
    expect(shortSt.params.size() == mod::SnCount && shortSt.params[mod::SnTarget] == 1.0f, "gl.send: a short saved state keeps its target 1");
    PluginState empty;
    empty.type = "gl.send";
    normalizePluginState(empty);
    expect(empty.params.size() == mod::SnCount && empty.params[mod::SnTarget] == -1.0f, "gl.send: an empty state is a new send and targets none");
    // Factory presets set the levels only: none of them points the send at a track.
    const PluginInfo* si = findPlugin("gl.send");
    bool none = true;
    for (size_t p = 0; si && p < si->presets.size(); ++p) none = none && presetState(*si, p).params[mod::SnTarget] == -1.0f;
    expect(none, "gl.send: no factory preset points the send at a track");
    // The target saved in a whole project survives a save and load.
    Document e;
    baseDoc(e);
    leadInto(e, 1);
    const ObjectId e1 = e.song().mixer[1].id;
    e.setSlotPlugin(e1, 0, "gl.send");
    e.setParam(slotParam(e1, 0, mod::SnTarget), 4);
    Song loaded;
    std::string err;
    expect(songFromJson(songToJson(e.song()), loaded, &err) && loaded.mixer[1].slots[0].plugin.params[mod::SnTarget] == 4.0f,
           "gl.send: a project's send target survives save and load");
  }

  // ---- the routing and the controllers' targets in whole songs: finite and sounding
  for (SongCase& c : songCases()) {
    float pk = 0;
    renderHash(c.doc.song(), &pk);
    expect(std::isfinite(pk) && pk > 1e-4f, ("song " + c.name + ": renders finite sound").c_str());
  }

  // ---- the laws the editors draw, against the engines
  {
    namespace g2 = gl::packs::modulation::g2;
    // Peak Follower: the level -> output law the Peak card draws equals the engine's steady output for a steady input.
    for (int model = 0; model < 2; ++model)
      for (double amp : {0.1, 0.35, 0.7}) {
        PluginState st = defaultPluginState("gl.peakctl");
        st.params[mod::PkModel] = static_cast<float>(model);
        st.params[mod::PkRTension] = 40.f;
        st.params[mod::PkTension] = 0.3f;
        st.params[mod::PkRamp] = 0.f;
        Buf c;
        c.L.assign(24000, static_cast<float>(amp));
        c.R = c.L;
        const Buf o = run(st, c, 256);
        const float out = o.ctl.size() >= 3 ? o.ctl[o.ctl.size() - 2] : -1.f;  // output 1 = Peak
        const double law = mod::peakLevelLaw(st, amp);
        expect(std::fabs(out - law) < (model ? 2e-3 : 2e-3),
               ("gl.peakctl: the drawn level law matches the engine (model " + std::to_string(model) + ", input " + std::to_string(amp) + ")").c_str());
      }
    // Peak Follower reference LFO: the drawn cycle is the engine's (no peak, the LFO output 2 over two periods).
    {
      PluginState st = defaultPluginState("gl.peakctl");
      st.params[mod::PkModel] = 1.f;
      st.params[mod::PkRAmount] = 0.f;
      st.params[mod::LfRAmount] = 200.f;
      st.params[mod::LfRBase] = 9000.f;
      st.params[mod::LfShape] = 1.f;
      st.params[mod::PkRamp] = 0.f;
      const int period = mod::peakLfoPeriodTicks(st, 96);
      expect(period == 384, "gl.peakctl: the default speed is one bar (384 ticks at 96 PPQ)");
      // Engine: one block per tick, read output 2 after each.
      auto fx = createEffect("gl.peakctl");
      ProcessContext ctx;
      ctx.sampleRate = 48000.0, ctx.tempo = 120.0, ctx.ppq = 96, ctx.playing = true;
      const int spt = 250;  // samples per tick at 120 BPM, 96 PPQ, 48 kHz
      std::vector<float> L(static_cast<size_t>(spt), 0.f), R(static_cast<size_t>(spt), 0.f);
      double worst = 0;
      for (int tk = 0; tk < 200; ++tk) {
        ctx.tick = tk + 0.5;  // a block from the middle of one tick to the middle of the next: one tick falls inside
        fx->process(st, ctx, L.data(), R.data(), spt);
        float c[3] = {};
        fx->controlOutputs(c, 3);
        // after tick tk the engine sent the LFO at phase tk / period (within one song tick: where a block's tick
        // falls depends on the sample counting)
        double best = 1;
        for (int d = -1; d <= 1; ++d) best = std::min(best, std::fabs(c[2] - mod::peakLfoValue(st, static_cast<double>(tk + d) / period)));
        worst = std::max(worst, best);
      }
      expect(worst < 1e-3, ("gl.peakctl: the drawn LFO cycle matches the engine (worst " + std::to_string(worst) + ")").c_str());
    }
    // Mixer Send pan law: the gains drawn equal what the engine sends (track numbering and route numbering).
    for (int route = 0; route < 2; ++route)
      for (double pan : {-1.0, -0.4, 0.0, 0.55, 1.0}) {
        PluginState st = defaultPluginState("gl.send");
        st.params[mod::SnRoute] = static_cast<float>(route);
        st.params[mod::SnPan] = static_cast<float>(pan);
        st.params[mod::SnLevel] = 1.f;
        auto fx = createEffect("gl.send");
        std::vector<float> L(8, 1.f), R(8, 0.f), sl(8, 0.f), sr(8, 0.f);
        SideIo io;
        io.sendL = sl.data(), io.sendR = sr.data();
        fx->setSideIo(io);
        ProcessContext ctx;
        fx->process(st, ctx, L.data(), R.data(), 8);
        const g2::SendGains gl1 = g2::sendGains(route == 1, pan);  // left input: to left, to right
        std::vector<float> L2(8, 0.f), R2(8, 1.f), sl2(8, 0.f), sr2(8, 0.f);
        io.sendL = sl2.data(), io.sendR = sr2.data();
        fx->setSideIo(io);
        fx->process(st, ctx, L2.data(), R2.data(), 8);
        const bool same = std::fabs(sl[0] - gl1.ll) < 1e-6 && std::fabs(sr[0] - gl1.lr) < 1e-6 && std::fabs(sr2[0] - gl1.rr) < 1e-6 &&
                          std::fabs(sl2[0] - gl1.rl) < 1e-6;
        expect(same, ("gl.send: the drawn pan law equals the engine's (" + std::string(route ? "route" : "track") + " numbering, pan " + std::to_string(pan) + ")").c_str());
      }
    // Pads: the drawn mapping equals the engine's output once settled.
    {
      PluginState st = defaultPluginState("gl.xyctl");
      st.params[mod::XyX] = 0.7f, st.params[mod::XyY] = 0.2f, st.params[mod::XyXMin] = 0.1f, st.params[mod::XyXMax] = 0.8f;
      st.params[mod::XyXTension] = -0.4f, st.params[mod::XyYTension] = 0.6f, st.params[mod::XyInvertY] = 1.f, st.params[mod::XySmooth] = 0.001f;
      const Buf o = run(st, input(4800), 256);
      const double x = g2::padOut(0.7, 0.1, 0.8, -0.4), y = g2::padOut(1.0 - 0.2, 0.0, 1.0, 0.6);
      expect(o.ctl.size() >= 2 && std::fabs(o.ctl[o.ctl.size() - 2] - x) < 1e-5 && std::fabs(o.ctl.back() - y) < 1e-5,
             "gl.xyctl: the drawn axis mapping (min, max, tension, invert) equals the engine's output");
    }
    // Bus colours: eight, one per bus, from the theme's LFO board roles.
    expect(g2::kBusCount == 8, "bus switches: one per bus");
    // Control Deck inspector: the data edits.
    {
      std::string d;  // a new deck (no data): 16 controls
      expect(g2::deckCount(d) == 16, "gl.surface: a new deck shows 16 controls");
      std::string e = g2::deckSetKind(d, 2, mod::SkToggle);
      expect(g2::deckItems(e)[2].kind == mod::SkToggle && g2::deckItems(e)[0].kind == mod::SkKnob && g2::deckItems(e)[14].kind == mod::SkPadX,
             "gl.surface: the inspector's type sets one control, the others keep theirs");
      e = g2::deckSetLabel(e, 2, "Hold");
      expect(g2::deckItems(e)[2].label == "Hold" && g2::deckItems(e)[3].label == "Control 4", "gl.surface: the inspector's name sets one control");
      e = g2::deckAddRow(e);
      expect(g2::deckCount(e) == 24 && g2::deckItems(e)[23].kind == mod::SkKnob && g2::deckItems(e)[23].label == "Control 24",
             "gl.surface: Add 8 adds a row of eight knobs");
      for (int i = 0; i < 6; ++i) e = g2::deckAddRow(e);
      expect(g2::deckCount(e) == 64 && g2::deckAddRow(e) == e, "gl.surface: rows stop at 64 controls");
      e = g2::deckRemoveRow(e);
      expect(g2::deckCount(e) == 56, "gl.surface: Remove 8 removes the last row");
      std::string f = g2::deckRemoveRow(g2::deckRemoveRow(g2::deckSetKind(d, 0, mod::SkSlider)));
      expect(g2::deckCount(f) == 16, "gl.surface: rows never go below 16");
      // A kept FL surface line stays at the end through every edit.
      std::string fl = "0 A\n1 B\n#fl 00ff\n";
      std::string g = g2::deckAddRow(g2::deckSetLabel(fl, 1, "Bee"));
      expect(g.find("#fl 00ff") != std::string::npos && g2::deckItems(g)[1].label == "Bee" && mod::surfaceControlCount(g) == 24,
             "gl.surface: an imported surface's #fl line is kept through the inspector's edits");
    }
  }

  // ---- states saved by main load with every value, and the tables are the same (gl.send: only the target's default moved)
  {
    std::ifstream in("tests/fixtures/k401_g2_states.json");
    std::stringstream ss;
    ss << in.rdbuf();
    Json root;
    expect(jsonParse(ss.str(), root), "fixture parses");
    const Json* list = root.find("plugins");
    expect(list && list->is(Json::Type::Array) && list->array.size() == 8, "fixture lists the eight plugins");
    for (size_t n = 0; list && list->is(Json::Type::Array) && n < list->array.size(); ++n) {
      const Json& e = list->array[n];
      const Json* js = e.find("state");
      const Json* table = e.find("table");
      if (!js || !table) continue;
      const std::string type = js->text("type");
      const PluginInfo* info = findPlugin(type);
      if (!info) continue;
      bool same = table->array.size() == info->params.size();
      int firstDiff = -1;
      for (size_t i = 0; same && i < table->array.size(); ++i) {
        const auto& row = table->array[i].array;
        const ParamDesc& d = info->params[i];
        const bool movedDefault = type == "gl.send" && i == static_cast<size_t>(mod::SnTarget);
        if (!(row.size() == 7 && row[0].str == d.name && row[1].number == d.min && row[2].number == d.max &&
              (movedDefault ? (row[3].number == 1.0 && d.def == -1.0) : row[3].number == d.def) &&
              static_cast<int>(row[4].number) == static_cast<int>(d.kind) && static_cast<int>(row[5].number) == static_cast<int>(d.scale) &&
              static_cast<size_t>(row[6].number) == d.choices.size()))
          same = false, firstDiff = static_cast<int>(i);
      }
      expect(same, (type + ": parameter ids, order, ranges and defaults unchanged" + (firstDiff >= 0 ? " (first difference " + std::to_string(firstDiff) + ")" : "")).c_str());
      const PluginState st = pluginStateFromJson(*js);
      const Json* saved = js->find("params");
      bool kept = saved && st.params.size() == info->params.size() && saved->array.size() == info->params.size();
      for (size_t i = 0; kept && i < saved->array.size(); ++i)
        if (static_cast<float>(saved->array[i].number) != st.params[i]) kept = false;
      expect(kept, (type + ": every saved parameter value survives the load").c_str());
      expect(jsonCompact(pluginStateToJson(st)) == jsonCompact(*js), (type + ": saves back unchanged (data included)").c_str());
    }
  }

  // ---- the Path cards' geometry: every cable label and note keeps g2::kClear px from every box (node, pill,
  // button row), stays inside its card, and Bus Return is Bus Send mirrored. Text widths are taken generously
  // (7 px per character; the editors' mono 10.5 px measures 6.3), at the widest values each text can show.
  {
    namespace g2 = gl::packs::modulation::g2;
    auto tw = [](const std::string& s) {
      float n = 0;
      for (unsigned char ch : s) n += (ch & 0xC0) != 0x80 ? 1.0f : 0.0f;  // characters, not bytes
      return 7.0f * n;
    };
    auto inside = [](const g2::Rect& r, float x, float y, float w, float h) { return r.x >= x + 12 && r.r() <= x + w - 12 && r.y >= y + 24 && r.b() <= y + h - 4; };
    const float cx = 12, cy = 126, cw = 416;  // the bus editors' Path card (440 wide, 12 px margins)
    bool clear = true, in = true, mirror = true, centred = true;
    std::string worst;
    for (bool ret : {false, true})
      for (int shown = 0; shown <= 4; ++shown)
        for (const char* more : {"", "+12 more"}) {
          if (*more && shown < 4) continue;
          const std::string lvl = ret ? "return 125%" : "send 125%";
          const std::string own = ret ? "+ own signal 100%" : "dry 100% stays here";
          const std::string pn = shown == 1 && !*more ? (ret ? "sends from slot 10" : "picks it up: slot 10") : "";
          const g2::BusPathGeo g = g2::busPathGeo(ret, cx, cy, cw, shown, tw(lvl), tw(own), tw(pn), tw(more));
          std::vector<g2::Rect> boxes = {g.own, g.pill};
          for (const g2::Rect& r : g.partners) boxes.push_back(r);
          std::vector<std::pair<const char*, g2::Rect>> texts = {{"level", g.label}, {"own note", g.ownNote}};
          if (!pn.empty()) texts.push_back({"partner note", g.partnerNote});
          if (*more) texts.push_back({"more", g.more});
          const float h = g2::busPathHeight(shown);
          for (const auto& [name, t] : texts) {
            for (const g2::Rect& b : boxes)
              if (g2::rectGap(t, b) < g2::kClear - 1e-3f) clear = false, worst = std::string(ret ? "return " : "send ") + name + " " + std::to_string(shown);
            if (!inside(t, cx, cy, cw, h)) in = false, worst = std::string(ret ? "return " : "send ") + name + " outside " + std::to_string(shown);
          }
          for (size_t i = 0; i < boxes.size(); ++i)  // the boxes keep apart too
            for (size_t j = i + 1; j < boxes.size(); ++j)
              if (g2::rectGap(boxes[i], boxes[j]) < g2::kClear - 1e-3f) clear = false, worst = "boxes " + std::to_string(shown);
          // the level label is centred on its cable segment
          const float segMid = (g.ownEdge + g.pillEdge) * 0.5f;
          if (std::fabs(g.label.x + g.label.w * 0.5f - segMid) > 0.01f) centred = false;
          if (ret) {  // the same widths for both: every box mirrored about the centre line
            const g2::BusPathGeo s = g2::busPathGeo(false, cx, cy, cw, shown, tw(lvl), tw(own), tw(pn), tw(more));
            auto mir = [&](const g2::Rect& a, const g2::Rect& b) {
              return std::fabs((a.x + a.r()) - (4 * (cx + cw * 0.5f) - (b.x + b.r()))) < 0.01f && a.y == b.y && a.w == b.w && a.h == b.h;
            };
            bool m = mir(g.own, s.own) && mir(g.pill, s.pill) && mir(g.label, s.label) && mir(g.ownNote, s.ownNote) && mir(g.more, s.more) &&
                     mir(g.partnerNote, s.partnerNote) && g.partners.size() == s.partners.size();
            for (size_t i = 0; m && i < g.partners.size(); ++i) m = mir(g.partners[i], s.partners[i]);
            if (!m) mirror = false;
          }
        }
    expect(clear, ("bus Path: every label and note keeps 8 px from every box, and the boxes from each other " + worst).c_str());
    expect(in, ("bus Path: every label and note stays inside the card " + worst).c_str());
    expect(centred, "bus Path: the level label is centred on its cable between the node and the pill");
    expect(mirror, "bus Path: Bus Return is Bus Send mirrored, box for box");
    // Mixer Send: the widest labels; dry from 0 % to 100 %, the send at 125 % and L100, and "no target".
    bool sclear = true, sin = true, scentred = true;
    for (const char* sl : {"send 125% \xC2\xB7 L100", "send 0% \xC2\xB7 C", "no target"})
      for (const char* dl : {"dry 100%", "dry 0%"}) {
        const float x = 12, y = 48, w = 436;
        const g2::SendPathGeo g = g2::sendPathGeo(x, y, w, tw(dl), tw(sl));
        for (const g2::Rect& t : {g.dryLabel, g.sendLabel}) {
          for (const g2::Rect& b : {g.self, g.dry, g.target, g.buttons})
            if (g2::rectGap(t, b) < g2::kClear - 1e-3f) sclear = false;
          if (!inside(t, x, y, w, 150)) sin = false;
        }
        if (g.dryLabel.x < g.xm + 4) sclear = false;  // clear of the cable's turn
        if (std::fabs(g.dryLabel.x + g.dryLabel.w * 0.5f - (g.xm + g.dry.x) * 0.5f) > 0.01f) scentred = false;
        if (std::fabs(g.sendLabel.x + g.sendLabel.w * 0.5f - (g.self.r() + g.target.x) * 0.5f) > 0.01f) scentred = false;
      }
    expect(sclear, "Mixer Send Path: the dry and send labels keep 8 px from every box and the dry label from the cable's turn");
    expect(sin, "Mixer Send Path: the labels stay inside the card");
    expect(scentred, "Mixer Send Path: each label is centred on its cable");
  }
  return finish();
}
