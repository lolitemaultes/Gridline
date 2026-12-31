// Gridline - K-476 M2: the Envelope source (an ADSR on a channel's notes, LfoKind::Envelope).
// 1. the stage machine (lfo::envAdvance): exact attack, decay, sustain and release times at 44.1, 48 and
//    96 kHz; retrigger and legato; velocity amount; a release with no note; extreme settings stay finite;
// 2. the engine: an envelope follows its channel's notes only (kNoId: every channel's), opens on a note,
//    holds the sustain while it is held, releases after it; nothing allocates while it plays;
// 3. its settings as targets (LfoParam::Attack .. Release): an LFO moves its decay; it cannot move its own;
// 4. the file: its settings round-trip, other sources write none of them, a kind this version does not
//    know is dropped with its links (and nothing else); three factory presets; the layer names it.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/Lfo.h"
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

bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

// ---------------------------------------------------------------- 1. the stage machine

// Steps of 64 frames at `sr` until `ms` have passed; the level then.
double runFor(lfo::EnvState& e, const lfo::EnvSettings& s, bool gate, double ms, double sr, bool trigger = false, float vel = 1) {
  const double dt = 64.0 / sr;
  double level = e.level;
  const int n = static_cast<int>(std::lround(ms * 0.001 / dt));
  for (int k = 0; k < n; ++k) level = lfo::envAdvance(e, s, gate, trigger && k == 0, vel, dt);
  return level;
}

void testStages() {
  for (double sr : {44100.0, 48000.0, 96000.0}) {
    const double q = 64.0 / sr * 1000.0;  // one step in ms: the timing tolerance
    lfo::EnvSettings s;
    s.attackMs = 20, s.decayMs = 100, s.sustain = 0.5, s.releaseMs = 200;
    lfo::EnvState e;
    const std::string at = " at " + std::to_string(static_cast<int>(sr)) + " Hz";
    // Half the attack: halfway up; the whole attack: the peak.
    double l = runFor(e, s, true, 10, sr, true);
    expect(near(l, 0.5, q / 20 + 0.02), ("half the attack time: half way up" + at).c_str());
    l = runFor(e, s, true, 10 + q, sr);
    expect(l >= 0.97 && e.stage != lfo::EnvStage::Attack, ("after the attack time it has peaked" + at).c_str());
    l = runFor(e, s, true, 100 + q, sr);
    expect(near(l, 0.5, 0.02) && e.stage == lfo::EnvStage::Sustain, ("after the decay time it holds the sustain" + at).c_str());
    l = runFor(e, s, true, 500, sr);
    expect(near(l, 0.5, 1e-9), ("it holds while the note is held" + at).c_str());
    l = runFor(e, s, false, 100, sr);
    expect(near(l, 0.25, q / 200 * 0.5 + 0.02), ("half the release time: half way down" + at).c_str());
    l = runFor(e, s, false, 100 + q, sr);
    expect(l <= 1e-9 && e.stage == lfo::EnvStage::Idle, ("after the release time it rests at 0" + at).c_str());
  }
}

void testRetriggerLegatoVelocity() {
  const double sr = 48000;
  lfo::EnvSettings s;
  s.attackMs = 10, s.decayMs = 50, s.sustain = 0.4, s.releaseMs = 50;
  {
    lfo::EnvState e;
    runFor(e, s, true, 200, sr, true);  // sustaining at 0.4
    const double l = runFor(e, s, true, 3, sr, true);  // a second note while the first is held
    expect(l > 0.45, "retrigger: a new note while one is held climbs again");
  }
  {
    s.legato = true;
    lfo::EnvState e;
    runFor(e, s, true, 200, sr, true);
    const double l = runFor(e, s, true, 3, sr, true);
    expect(near(l, 0.4, 1e-6), "legato: a note while one is held does not restart");
    runFor(e, s, false, 100, sr);
    const double l2 = runFor(e, s, true, 3, sr, true);
    expect(l2 > 0.2, "legato: a note after all were released does");
    s.legato = false;
  }
  {
    s.velAmount = 1;
    lfo::EnvState e;
    const double l = runFor(e, s, true, 12, sr, true, 0.5f);
    expect(near(l, 0.5, 0.03), "velocity amount 1: a half-velocity note peaks at half");
    lfo::EnvState f;
    s.velAmount = 0;
    const double l2 = runFor(f, s, true, 12, sr, true, 0.5f);
    expect(near(l2, 1.0, 0.03), "velocity amount 0: every note peaks at the top");
  }
  {
    lfo::EnvState e;
    const double l = runFor(e, s, false, 50, sr);
    expect(l == 0 && e.stage == lfo::EnvStage::Idle, "a release with no note before it does nothing");
  }
  {
    lfo::EnvSettings x;
    x.attackMs = 0, x.decayMs = 0, x.sustain = 1, x.releaseMs = 0;
    lfo::EnvState e;
    double l = runFor(e, x, true, 1, sr, true);
    expect(std::isfinite(l) && near(l, 1, 1e-9), "0 ms attack and decay: at the top at once, finite");
    l = runFor(e, x, false, 1.4, sr);
    expect(std::isfinite(l) && l == 0, "0 ms release: at 0 at once");
    x.attackMs = 10000, x.decayMs = 10000, x.releaseMs = 10000;
    lfo::EnvState f;
    l = runFor(f, x, true, 100, sr, true);
    expect(std::isfinite(l) && l > 0 && l < 0.02, "10 s attack: a slow rise, finite");
  }
}

// ---------------------------------------------------------------- 2. the engine

struct Rig {
  Document d{makeEmptySong()};
  ObjectId lead = kNoId, pad = kNoId, pat = kNoId;
  Rig() {
    d.setParam(songParam(SongParam::Tempo), 120.0, false);
    pat = d.song().patterns[0].id;
    lead = d.addChannel("Lead", "gl.synth");
    pad = d.addChannel("Pad", "gl.synth");
  }
};

SongLfo envelope(const Song& s, ObjectId channel) {
  SongLfo l = lfo::makeDefault(s, LfoKind::Envelope);
  l.attackMs = 10, l.decayMs = 40, l.sustain = 0.5f, l.releaseMs = 60;
  l.noteChannel = channel;
  return l;
}

// The envelope's live output (0..1) after each of `blocks` blocks of 256 frames, the song playing.
std::vector<float> play(const Song& s, ObjectId env, int blocks) {
  ProgramBuilder pb;
  AudioEngine eng(48000);
  eng.setMode(PlayMode::Pattern);
  eng.setPattern(s.patterns[0].id);
  eng.setProgram(pb.build(s));
  eng.play();
  std::vector<float> l(256), r(256), out;
  const auto rt = pb.lfoRuntime(env);
  for (int k = 0; k < blocks; ++k) {
    eng.process(l.data(), r.data(), 256);
    out.push_back(rt ? rt->display.load() : -1.0f);
  }
  return out;
}

void testEngine() {
  // A lead note from 0 to 1/4 (0.5 s at 120 BPM): 48 ticks at 96 PPQ.
  Rig g;
  g.d.addNote(g.pat, g.lead, {0, 96, 60, 127});
  const ObjectId env = g.d.addLfo(envelope(g.d.song(), g.lead));
  lfo::link(g.d, env, channelParam(g.pad, ChannelParam::Pan), 0.4f);  // (a source that moves nothing is not run)
  const std::vector<float> v = play(g.d.song(), env, 200);  // ~1.07 s
  const float atPeak = *std::max_element(v.begin(), v.begin() + 10);
  const float held = v[60];   // 0.32 s: sustaining
  const float after = v[190];  // 1.01 s: the note ended at 0.5 s, released by 0.56 s
  std::printf("# envelope: peak %.3f held %.3f after %.3f\n", static_cast<double>(atPeak), static_cast<double>(held), static_cast<double>(after));
  expect(atPeak > 0.9f, "the lead's note opens the envelope to its peak");
  expect(near(held, 0.5, 0.02), "while the note is held it sits at the sustain");
  expect(after < 0.01f, "after the note it releases to 0");
  // A pad note only: an envelope on the lead's notes stays closed; one on every channel's opens.
  Rig h;
  h.d.addNote(h.pat, h.pad, {0, 96, 60, 127});
  const ObjectId e1 = h.d.addLfo(envelope(h.d.song(), h.lead));
  lfo::link(h.d, e1, channelParam(h.lead, ChannelParam::Pan), 0.4f);
  const ObjectId e2 = h.d.addLfo(envelope(h.d.song(), kNoId));
  lfo::link(h.d, e2, channelParam(h.lead, ChannelParam::Volume), 0.4f);
  const std::vector<float> a = play(h.d.song(), e1, 30), b = play(h.d.song(), e2, 30);
  expect(*std::max_element(a.begin(), a.end()) < 0.001f, "another channel's note leaves an envelope on the lead closed");
  expect(*std::max_element(b.begin(), b.end()) > 0.9f, "an envelope on every channel opens on it");
  // It moves its target, up from the knob (unipolar).
  {
    ProgramBuilder pb;
    AudioEngine eng(48000);
    eng.setMode(PlayMode::Pattern);
    eng.setPattern(g.d.song().patterns[0].id);
    eng.setProgram(pb.build(g.d.song()));
    eng.play();
    std::vector<float> l(256), r(256);
    double mx = -1;
    for (int k = 0; k < 20; ++k) {
      eng.process(l.data(), r.data(), 256);
      double x = 0;
      if (pb.lfoValue(channelParam(g.pad, ChannelParam::Pan), x)) mx = std::max(mx, x);
    }
    std::printf("# pad pan moved up to %.3f\n", mx);
    expect(mx > 0.3, "the envelope moves its target up from the knob (pan +0.4 of the range at the peak)");
    // No allocation while it plays.
    gAllocs = 0;
    gCounting = true;
    for (int k = 0; k < 200; ++k) eng.process(l.data(), r.data(), 256);
    gCounting = false;
    expect(gAllocs.load() == 0, "an envelope playing allocates nothing");
  }
}

// ---------------------------------------------------------------- 3. its settings as targets

void testSettingsAsTargets() {
  Rig g;
  g.d.addNote(g.pat, g.lead, {0, 384, 60, 127});
  const ObjectId env = g.d.addLfo(envelope(g.d.song(), g.lead));
  lfo::link(g.d, env, channelParam(g.pad, ChannelParam::Pan), 0.4f);
  const ParamId decay = lfo::lfoParam(env, lfo::LfoParam::Decay);
  const auto dd = describeParam(g.d.song(), decay);
  expect(dd.has_value() && dd->unit == "ms", "an envelope's decay is a parameter (ms)");
  expect(lfo::isLfoParam(g.d.song(), lfo::lfoParam(env, lfo::LfoParam::Release)), "its release too");
  const ObjectId plain = lfo::addNew(g.d);
  expect(!lfo::isLfoParam(g.d.song(), lfo::lfoParam(plain, lfo::LfoParam::Attack)), "an LFO has no attack");
  // An LFO moves the envelope's decay; the envelope cannot move its own.
  expect(lfo::link(g.d, plain, decay, 0.5f), "an LFO can move an envelope's decay");
  std::string why;
  expect(!mod::canLink(g.d.song(), mod::boardSource(g.d.song(), env), decay, &why), "an envelope cannot move its own decay");
  expect(mod::boardSource(g.d.song(), env).kind == mod::ModKind::Envelope, "the layer names it an envelope source");
  // The engine writes the live settings past the old bound (live[7..10]) and plays on.
  ProgramBuilder pb;
  AudioEngine eng(48000);
  eng.setMode(PlayMode::Pattern);
  eng.setPattern(g.d.song().patterns[0].id);
  auto prog = pb.build(g.d.song());
  eng.setProgram(prog);
  eng.play();
  std::vector<float> l(256), r(256);
  bool finite = true;
  for (int k = 0; k < 40; ++k) {
    eng.process(l.data(), r.data(), 256);
    for (float x : l) finite = finite && std::isfinite(x);
  }
  const int ei = std::max(0, static_cast<int>(std::find_if(prog->lfos.begin(), prog->lfos.end(), [&](const ProgLfo& f) { return f.id == env; }) - prog->lfos.begin()));
  const float liveDecay = ei < static_cast<int>(prog->lfos.size()) ? prog->lfos[static_cast<size_t>(ei)].live[static_cast<int>(lfo::LfoParam::Decay)] : -1;
  std::printf("# live decay %.1f ms\n", static_cast<double>(liveDecay));
  expect(finite && liveDecay > 0 && std::fabs(liveDecay - 40.0f) > 1.0f, "the LFO's link writes the envelope's live decay (live[8])");
}

// ---------------------------------------------------------------- 4. the file, presets

void testFile() {
  Rig g;
  SongLfo e = envelope(g.d.song(), g.lead);
  e.attackMs = 12.5f, e.decayMs = 250, e.sustain = 0.3f, e.releaseMs = 800, e.legato = true, e.velAmount = 0.6f;
  const ObjectId env = g.d.addLfo(e);
  const ObjectId plain = lfo::addNew(g.d);
  lfo::link(g.d, env, channelParam(g.pad, ChannelParam::Pan), 0.3f);
  lfo::link(g.d, plain, channelParam(g.pad, ChannelParam::Volume), 0.3f);
  const Json j = songToJson(g.d.song());
  Song back;
  expect(songFromJson(j, back), "a project with an envelope saves and opens");
  const SongLfo* b = back.lfo(env);
  expect(b && b->kind == LfoKind::Envelope && b->attackMs == 12.5f && b->decayMs == 250 && b->sustain == 0.3f && b->releaseMs == 800 && b->legato &&
             b->velAmount == 0.6f && b->noteChannel == g.lead,
         "every envelope setting comes back");
  const std::string text = jsonStringify(j);
  const size_t at = text.find("\"lfos\"");
  // The plain LFO's object writes no envelope key (older projects and LFOs stay byte-equal).
  {
    Json jl = lfoToJson(*g.d.song().lfo(plain));
    expect(!jl.find("attackMs") && !jl.find("decayMs") && !jl.find("sustain") && !jl.find("releaseMs") && !jl.find("legato") && !jl.find("velAmount"),
           "an LFO writes none of the envelope's keys");
  }
  (void)at;
  // A kind this version does not know: dropped with its links, nothing else.
  Json j2 = j;
  bool patched = false;
  if (auto it = j2.object.find("lfos"); it != j2.object.end() && it->second.is(Json::Type::Array))
    for (Json& jl : it->second.array)
      if (const Json* id = jl.find("id"); id && static_cast<ObjectId>(id->number) == env) jl.object["kind"] = Json::makeNumber(99), patched = true;
  Song back2;
  expect(patched && songFromJson(j2, back2), "a project with an unknown source kind opens");
  expect(!back2.lfo(env) && back2.lfo(plain) && back2.modLinks.size() == 1, "the unknown source and its link are left out, nothing else");
  // Presets: three envelopes.
  int envPresets = 0;
  for (const auto& p : lfo::presets(LfoKind::Envelope)) envPresets += p.lfo.kind == LfoKind::Envelope;
  int lfoEnv = 0;
  for (const auto& p : lfo::presets()) lfoEnv += p.lfo.kind == LfoKind::Envelope;
  expect(envPresets == 3 && lfoEnv == 0, "three factory envelope presets, in their own list (the LFO list is unchanged)");
  expect(std::string(lfo::kindName(LfoKind::Envelope)) == "Envelope" && lfo::number(back, env) == "Envelope 1", "it is called Envelope 1");
}

}  // namespace

int main() {
  testStages();
  testRetriggerLegatoVelocity();
  testEngine();
  testSettingsAsTargets();
  testFile();
  return finish();
}
