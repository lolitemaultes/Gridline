// Gridline - Note Script 2 (gl.notescript): the language, the engine and its limits, without a window.
//   1 compatibility with today's three-formula scripts (note for note against the old evaluation)
//   2 compiler errors (line, column range, hint; all reported; a broken line leaves the rest running)
//   3 literals (note names, note lengths, knob lines, all 15 scales)
//   4 add (all 18 chord shapes, echoes with delay and length, every note-off matched)
//   5 limits (adds per event, repeat cap, the step budget, a full pending queue: clean, flagged)
//   6 release blocks (note variables, the held length)
//   7 clock blocks (on the song grid, the same at block sizes 1, 64, 512, 4096)
//   8 randomness (seeded runs repeat, also after reset; editing one line keeps the others' streams)
//   9 audio-thread safety (no allocation in process or reset)
//  10 parameter extremes (finite, clamped)
//  11 saved state (four-value saves get d..h at 0.5; empty data is the default script)
//  12 collaboration (two edits to different lines of one script merge)
//  13 preview (the headless test phrase matches a normal run)
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include <vector>
#include "../../src/core/Expr.h"
#include "../../src/core/NoteText.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/NoteFx.h"
#include "../../src/packs/modulation/modulation.h"
#include "../../src/packs/modulation/modulation_dsp.h"
#include "../../src/packs/modulation/notescript.h"
#include "../../src/packs/modulation/notescript_engine.h"
#include "../Check.h"

static std::atomic<bool> gArmed{false};
static std::atomic<long> gAllocs{0};
void* operator new(std::size_t n) {
  if (gArmed.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) { return operator new(n); }
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#include "../AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

using namespace gl;
namespace mod = gl::packs::modulation;
namespace ns = gl::packs::modulation::ns;

namespace {

void ok(bool c, std::string m) {
  for (char& ch : m)
    if (ch == '\n') ch = '|';
  expect(c, m.c_str());
}

struct In {
  double beat, len;
  float pitch, vel;
};
struct Out {
  int64_t at;
  int kind;
  uint32_t id;
  float pitch, vel;
  int16_t target;
};

PluginState stateOf(const std::string& script, float a = 0.5f, float b = 0.5f, float c = 0.5f) {
  PluginState s = defaultPluginState("gl.notescript");
  s.params[mod::NsA] = a, s.params[mod::NsB] = b, s.params[mod::NsC] = c;
  s.data = makeNoteFxData({}, script);
  return s;
}

// Runs `fx` over the input notes (plus an optional all-notes-off at `allOffBeat`) at `block` samples.
std::vector<Out> run(mod::NoteScriptFx& fx, const PluginState& st, const NoteFxAux& aux, const std::vector<In>& in, double beats, int block,
                     double allOffBeat = -1, bool arm = false) {
  NoteFxContext ctx;
  ctx.sampleRate = 48000, ctx.tempo = 120, ctx.ppq = 96;
  ctx.spt = ctx.sampleRate * 60.0 / ctx.tempo / ctx.ppq;
  ctx.playing = true;
  static uint32_t ids;
  ids = 1;
  ctx.idCounter = &ids;
  struct Ev {
    int64_t at;
    NoteMsg m;
  };
  std::vector<Ev> evs;
  uint32_t id = 100;
  const double spb = ctx.ppq * ctx.spt;
  for (const auto& n : in) {
    NoteMsg on;
    on.kind = NoteMsg::On, on.id = ++id, on.pitch = n.pitch, on.velocity = n.vel;
    NoteMsg off = on;
    off.kind = NoteMsg::Off;
    evs.push_back({std::llround(n.beat * spb), on});
    evs.push_back({std::llround((n.beat + n.len) * spb), off});
  }
  if (allOffBeat >= 0) {
    NoteMsg ao;
    ao.kind = NoteMsg::AllOff;
    evs.push_back({std::llround(allOffBeat * spb), ao});
  }
  std::stable_sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.at < y.at; });
  std::vector<Out> out;
  out.reserve(4096);
  static NoteBuffer inb, outb;
  const int64_t total = std::llround(beats * spb);
  size_t ei = 0;
  for (int64_t t = 0; t < total; t += block) {
    ctx.clock = t, ctx.from = 0, ctx.len = static_cast<int>(std::min<int64_t>(block, total - t));
    inb.clear(), outb.clear();
    while (ei < evs.size() && evs[ei].at < t + ctx.len) {
      NoteMsg m = evs[ei].m;
      m.offset = static_cast<int>(evs[ei].at - t);
      inb.push(m);
      ++ei;
    }
    if (arm) gArmed = true;
    fx.process(st, aux, ctx, inb, outb);
    if (arm) gArmed = false;
    for (int i = 0; i < outb.count; ++i) {
      const NoteMsg& m = outb.ev[i];
      out.push_back({t + m.offset, static_cast<int>(m.kind), m.id, m.pitch, m.velocity, m.target});
    }
  }
  return out;
}

std::vector<Out> runScript(const std::string& script, const std::vector<In>& in, double beats = 8, int block = 256, float a = 0.5f,
                           double allOffBeat = -1) {
  PluginState st = stateOf(script, a);
  NoteFxAux aux;
  for (int i = 0; i < 8; ++i) aux.targets[i] = 10 + i;
  prepareNoteFxAux(st, aux);
  mod::NoteScriptFx fx;
  return run(fx, st, aux, in, beats, block, allOffBeat);
}

int ons(const std::vector<Out>& o) {
  int n = 0;
  for (const auto& e : o) n += e.kind == NoteMsg::On;
  return n;
}
bool balanced(const std::vector<Out>& o) {
  for (const auto& e : o)
    if (e.kind == NoteMsg::On) {
      bool off = false;
      for (const auto& f : o) off = off || (f.kind == NoteMsg::Off && f.id == e.id && f.at >= e.at);
      if (!off) return false;
    }
  return true;
}
bool same(const std::vector<Out>& x, const std::vector<Out>& y) {
  if (x.size() != y.size()) return false;
  for (size_t i = 0; i < x.size(); ++i)
    if (x[i].at != y[i].at || x[i].kind != y[i].kind || std::fabs(x[i].pitch - y[i].pitch) > 1e-5f || std::fabs(x[i].vel - y[i].vel) > 1e-5f)
      return false;
  return true;
}

const std::vector<In> kPhrase = {{0, 0.5, 60, 0.8f}, {0.5, 0.5, 64, 0.6f}, {1, 0.5, 67, 0.9f}, {1.5, 0.25, 72, 0.4f},
                                 {2, 1, 59, 0.7f},   {3, 0.5, 62, 0.5f},   {3.5, 0.5, 65, 1.0f}, {4, 0.5, 69, 0.3f}};

// Today's evaluation of a three-formula script (the reference the legacy path must match).
std::vector<Out> referenceV1(const std::string& script, float a, int block) {
  mod::NoteScriptProgram p;
  mod::compileNoteScript(script, p);
  std::vector<Out> out;
  uint32_t rng = 0xC0FFEEu;
  const double spb = 96 * (48000.0 * 60.0 / 120.0 / 96);
  uint64_t count = 0;
  std::vector<uint32_t> dropped;
  uint32_t id = 100;
  struct Ev {
    int64_t at;
    int kind;
    uint32_t id;
    float pitch, vel;
  };
  std::vector<Ev> evs;
  for (const auto& n : kPhrase) {
    ++id;
    evs.push_back({std::llround(n.beat * spb), 0, id, n.pitch, n.vel});
    evs.push_back({std::llround((n.beat + n.len) * spb), 1, id, n.pitch, n.vel});
  }
  std::stable_sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.at < y.at; });
  (void)block;
  for (const auto& e : evs) {
    if (e.kind == 0) {
      const double v[9] = {e.pitch, e.vel, 0, a, 0.5, 0.5, static_cast<double>(e.at) / spb, static_cast<double>(e.at) / 48000.0, static_cast<double>(count)};
      ++count;
      if (!p.play.empty() && p.play.eval(v, &rng) < 0.5) {
        dropped.push_back(e.id);
        continue;
      }
      float pitch = e.pitch, vel = e.vel;
      if (!p.pitch.empty()) pitch = static_cast<float>(std::clamp(p.pitch.eval(v, &rng), 0.0, 127.0));
      if (!p.velocity.empty()) vel = static_cast<float>(std::clamp(p.velocity.eval(v, &rng), 0.0, 1.0));
      out.push_back({e.at, 0, e.id, pitch, vel, -1});
    } else {
      if (std::find(dropped.begin(), dropped.end(), e.id) != dropped.end()) continue;
      out.push_back({e.at, 1, e.id, e.pitch, e.vel, -1});
    }
  }
  return out;
}

}  // namespace

int main() {
  // ---- 1. compatibility
  {
    const char* const kOld[] = {"",
                                "play = rand() < a\n",
                                "pitch = pitch + 12\n",
                                "pitch = pitch + round(a * 12)\nvelocity = vel * b\nplay = 1\n",
                                "# from an import\npitch = pitch + (n % 3) * 7\nvel = clamp(vel * (0.5 + rand()), 0, 1)\n",
                                "velocity = rand() * 0.5 + 0.5\nplay = rand() > 0.3\npitch = pitch - 12 * (beat > 2)\n"};
    for (const char* s : kOld) {
      ns::Program p;
      ns::compile(s, p);
      ok(p.legacy && p.error.empty(), std::string("compat: \"") + s + "\" runs the old way");
      for (float a : {0.0f, 0.5f, 1.0f}) {
        const auto got = runScript(s, kPhrase, 6, 256, a);
        const auto want = referenceV1(s[0] ? s : mod::defaultNoteScript(), a, 256);
        bool eq = got.size() == want.size();
        for (size_t i = 0; eq && i < got.size(); ++i)
          eq = got[i].at == want[i].at && got[i].kind == want[i].kind && std::fabs(got[i].pitch - want[i].pitch) < 1e-5f && std::fabs(got[i].vel - want[i].vel) < 1e-5f;
        ok(eq, std::string("compat: \"") + s + "\" plays note for note as before (a = " + std::to_string(a) + ")");
      }
    }
    ns::Program p;
    ns::compile("pitch = snap(pitch)\n", p);
    ok(!p.legacy && p.error.empty(), "compat: a script using a new function becomes a Note Script 2 program");
  }

  // ---- 2. compiler errors
  {
    ns::Program p;
    ns::compile("on note\n  velocty = vel\n  pitch = pich + 1\n  pitch = pitch + 2\n", p);
    ok(p.diags.size() == 2, "errors: every error is reported (" + std::to_string(p.diags.size()) + ")");
    ok(!p.diags.empty() && p.diags[0].line == 2 && p.diags[0].col == 3 && p.diags[0].len == 7, "errors: the unknown name has its line and column range");
    ok(!p.diags.empty() && p.diags[0].hint.find("velocity") != std::string::npos, "errors: the hint names the closest output (" + (p.diags.empty() ? std::string() : p.diags[0].hint) + ")");
    ok(p.diags.size() > 1 && p.diags[1].line == 3 && p.diags[1].hint.find("pitch") != std::string::npos, "errors: an unknown name in a formula has a hint");
    ok(p.diags.size() > 1 && p.diags[1].col == 11, "errors: the formula's column is counted from the line's start");
    const auto out = runScript("on note\n  velocty = vel\n  pitch = pitch + 12\n", {{0, 0.5, 60, 0.8f}}, 2);
    ok(!out.empty() && std::fabs(out[0].pitch - 72) < 1e-4f, "errors: the lines that compiled still run");
    ns::compile("on note\n  if pitch > 60\n    add(pitch, vel, lenght = 1/16)\n  repeat\n  fizz\n", p);
    ok(p.diags.size() >= 3, "errors: add() names, an empty repeat and a stray word are all reported");
    bool hint = false;
    for (const auto& d : p.diags) hint = hint || d.hint.find("length") != std::string::npos;
    ok(hint, "errors: add() suggests the closest named value");
    ns::compile("on note\n  beat = 1\n", p);
    ok(!p.diags.empty() && p.diags[0].message.find("can be read but not set") != std::string::npos, "errors: an input can't be set");
  }

  // ---- 3. literals
  {
    auto val = [](const std::string& f) {
      Expr e;
      Expr::Options o;
      o.music = true;
      std::string err;
      e.compile(f, {}, o, &err);
      return e.eval(nullptr);
    };
    ok(val("C4") == 60 && val("F#3") == 54 && val("Bb2") == 46 && val("A-1") == 9, "literals: note names are MIDI numbers");
    ok(std::fabs(val("1/16") - 0.25) < 1e-12 && std::fabs(val("1/8.") - 0.75) < 1e-12 && std::fabs(val("1/8t") - 1.0 / 3.0) < 1e-12 && val("2 bars") == 8,
       "literals: note lengths in beats (1/16, dotted, triplet, bars)");
    ok(val("C4 + 1/4") == 61, "literals: they mix with arithmetic");
    ns::Program p;
    ns::compile("knob a \"Echoes\" 0..4 = 2\nknob h 1..3\non note\n  pitch = pitch + a\n", p);
    ok(p.knobs[0].declared && p.knobs[0].name == "Echoes" && p.knobs[0].lo == 0 && p.knobs[0].hi == 4 && p.knobs[0].def == 2, "literals: a knob line names it, its range and default");
    ok(p.knobs[7].declared && p.knobs[7].def == 2, "literals: a knob line without a default takes the middle");
    const auto out = runScript("knob a \"Shift\" 0..4 = 2\non note\n  pitch = pitch + a\n", {{0, 0.5, 60, 0.8f}}, 2, 256, 0.5f);
    ok(!out.empty() && std::fabs(out[0].pitch - 62) < 1e-4f, "literals: a knob reads its display range (0.5 of 0..4 = 2)");
    const auto& sc = mod::scales();
    int okScales = 0;
    for (const auto& s : sc) {
      ns::compile(std::string("scale D ") + s.name + "\npitch = snap(pitch)\n", p);
      okScales += p.error.empty() && p.scaleRoot == 2 && p.scaleMask == s.mask;
    }
    ok(okScales == static_cast<int>(sc.size()) && sc.size() == 15, "literals: all 15 scales by name (" + std::to_string(okScales) + ")");
    ns::compile("scale A minor\n", p);
    ok(p.scaleRoot == 9 && p.scaleMask == sc[2].mask, "literals: 'minor' is the natural minor");
  }

  // ---- 4. add
  {
    const char* names[18] = {"major", "minor", "dom7", "maj7", "min7", "sus2", "sus4", "dim", "aug", "maj6", "min6", "add9", "min9", "maj9", "power", "octaves", "fifths", "fourths"};
    int good = 0;
    for (int i = 0; i < 18; ++i) {
      const std::string s = std::string("on note\n  repeat chordsize(") + names[i] + ") - 1 as k\n    add(pitch + chord(" + names[i] + ", k + 1), vel)\n";
      const auto out = runScript(s, {{0, 1, 60, 0.8f}}, 2);
      const auto& sh = mod::chordShapes()[static_cast<size_t>(i)];
      bool pitches = ons(out) == sh.count;
      for (const auto& e : out)
        if (e.kind == NoteMsg::On) {
          bool found = false;
          for (int k = 0; k < sh.count; ++k) found = found || std::fabs(e.pitch - (60 + sh.notes[k])) < 1e-4f;
          pitches = pitches && found;
        }
      good += pitches && balanced(out);
    }
    ok(good == 18, "add: all 18 chord shapes through chord() (" + std::to_string(good) + ")");
    const auto echo = runScript("on note\n  repeat 3 as i\n    add(pitch, vel * 0.5, delay = (i + 1) * 1/8, length = 1/16)\n", {{0, 1, 60, 0.8f}}, 4);
    const double spb = 48000.0 * 60.0 / 120.0;
    bool times = ons(echo) == 4;
    int k = 0;
    for (const auto& e : echo)
      if (e.kind == NoteMsg::On && e.vel < 0.5f) times = times && std::llabs(e.at - std::llround((++k) * 0.5 * spb)) <= 1;
    ok(times && k == 3, "add: echoes start at their delays");
    bool lens = true;
    for (const auto& e : echo)
      if (e.kind == NoteMsg::On && e.vel < 0.5f)
        for (const auto& f : echo)
          if (f.kind == NoteMsg::Off && f.id == e.id) lens = lens && std::llabs((f.at - e.at) - std::llround(0.25 * spb)) <= 1;
    ok(lens && balanced(echo), "add: each echo ends after its length; every note-on has its note-off");
    const auto held = runScript("on note\n  add(pitch + 7, vel)\n", {{0, 1, 60, 0.8f}, {0.5, 3, 64, 0.8f}}, 6, 256, 0.5f, 2.0);
    ok(ons(held) == 4 && balanced(held), "add: notes without a length end with their key, and all notes off ends everything");
    mod::NoteScriptFx fx;
    PluginState st = stateOf("on note\n  add(pitch + 12, vel, delay = 1)\n");
    NoteFxAux aux;
    prepareNoteFxAux(st, aux);
    auto r1 = run(fx, st, aux, {{0, 0.25, 60, 0.8f}}, 2, 128);
    ok(ons(r1) == 1 && balanced(r1), "add: a delayed note whose key ends first never starts (nothing left hanging)");
  }

  // ---- 5. limits
  {
    const auto many = runScript("on note\n  repeat 100 as i\n    add(pitch + i, vel)\n", {{0, 1, 40, 0.8f}}, 2);
    ok(ons(many) == 17 && balanced(many), "limits: repeat stops at 16 and 16 adds per event (" + std::to_string(ons(many)) + " notes)");
    PluginState st = stateOf("on note\n  repeat 16 as i\n    repeat 16 as j\n      repeat 16 as k\n        let x = i + j + k\n");
    NoteFxAux aux;
    prepareNoteFxAux(st, aux);
    mod::NoteScriptFx fx;
    const auto r = run(fx, st, aux, {{0, 1, 60, 0.8f}}, 2, 256);
    ok(fx.overflow.load() == 2 && ons(r) == 1, "limits: the step budget ends a long event cleanly and flags it");
    PluginState st2 = stateOf("on note\n  repeat 16 as i\n    add(pitch, vel, delay = 2 + i / 8, length = 4)\n");
    NoteFxAux aux2;
    prepareNoteFxAux(st2, aux2);
    mod::NoteScriptFx fx2;
    std::vector<In> lots;
    for (int i = 0; i < 64; ++i) lots.push_back({i * 0.02, 3, static_cast<float>(40 + i % 40), 0.7f});
    const auto r2 = run(fx2, st2, aux2, lots, 12, 256);
    ok(fx2.overflow.load() == 1 && balanced(r2), "limits: a full pending queue drops the newest and flags it, and nothing hangs");
    std::vector<In> chord;
    for (int i = 0; i < 140; ++i) chord.push_back({0.001 * i, 2, static_cast<float>(i % 128), 0.7f});
    PluginState st3 = stateOf("on note\n  add(pitch, vel)\n");
    NoteFxAux aux3;
    prepareNoteFxAux(st3, aux3);
    mod::NoteScriptFx fx3;
    const auto r3 = run(fx3, st3, aux3, chord, 4, 256);
    ok(fx3.overflow.load() == 1, "limits: a full note table flags it");
  }

  // ---- 6. release blocks
  {
    const auto out = runScript("on note\n  note.v = vel * 0.5\non release\n  add(pitch + 12, note.v)\n", {{0, 1, 60, 0.8f}}, 3);
    bool found = false;
    for (const auto& e : out) found = found || (e.kind == NoteMsg::On && std::fabs(e.pitch - 72) < 1e-4f && std::fabs(e.vel - 0.4f) < 1e-4f);
    ok(found && balanced(out), "release: a note variable set on the note is read on its release");
    const auto out2 = runScript("on release\n  add(pitch, min(1, length / 4))\n", {{0, 2, 60, 0.8f}}, 4);
    bool lenOk = false;
    for (const auto& e : out2) lenOk = lenOk || (e.kind == NoteMsg::On && std::fabs(e.vel - 0.5f) < 1e-3f);
    ok(lenOk, "release: length is how long the key was held (2 beats)");
  }

  // ---- 7. clock blocks
  {
    const char* s = "every 1/16\n  add(60 + step16, 0.5, length = 1/32)\n";
    const auto ref = runScript(s, {}, 2, 1);
    ok(ons(ref) == 8, "clock: every 1/16 fires 8 times in 2 beats (" + std::to_string(ons(ref)) + ")");
    const double spb = 48000.0 * 60.0 / 120.0;
    bool grid = true;
    int i = 0;
    for (const auto& e : ref)
      if (e.kind == NoteMsg::On) grid = grid && std::llabs(e.at - std::llround(i++ * 0.25 * spb)) <= 1;
    ok(grid, "clock: the steps are on the song grid");
    bool inv = true;
    for (int block : {64, 512, 4096}) inv = inv && same(runScript(s, {}, 2, block), ref);
    ok(inv, "clock: the same notes at block sizes 1, 64, 512 and 4096");
  }

  // ---- 8. randomness
  {
    const char* s = "seed 5\non note\n  pitch = pitch + randint(0, 12)\n  velocity = rand()\n";
    const auto r1 = runScript(s, kPhrase, 6), r2 = runScript(s, kPhrase, 6);
    ok(same(r1, r2), "random: a seeded script plays the same twice");
    PluginState st = stateOf(s);
    NoteFxAux aux;
    prepareNoteFxAux(st, aux);
    mod::NoteScriptFx fx;
    const auto a1 = run(fx, st, aux, kPhrase, 6, 256);
    fx.reset();
    const auto a2 = run(fx, st, aux, kPhrase, 6, 256);
    ok(same(a1, a2), "random: the same after a reset (an offline render matches playback)");
    const auto e1 = runScript("seed 5\non note\n  pitch = pitch + randint(0, 12)\n  velocity = rand() * 0.5\n", kPhrase, 6);
    bool pitches = e1.size() == r1.size();
    for (size_t k = 0; pitches && k < e1.size(); ++k) pitches = std::fabs(e1[k].pitch - r1[k].pitch) < 1e-5f;
    ok(pitches, "random: editing one line keeps the other lines' random numbers");
    const auto u1 = runScript("on note\n  velocity = rand()\n  pitch = pitch\n  play = 1\n  delay = 0\n", kPhrase, 6);
    mod::NoteScriptFx fx3;
    PluginState st3 = stateOf("on note\n  velocity = rand()\n  delay = 0\n");
    NoteFxAux aux3;
    prepareNoteFxAux(st3, aux3);
    const auto b1 = run(fx3, st3, aux3, kPhrase, 6, 256);
    fx3.reset();
    const auto b2 = run(fx3, st3, aux3, kPhrase, 6, 256);
    ok(same(b1, b2) && !u1.empty(), "random: without a seed line the shared stream also starts over on reset");
  }

  // ---- 9. no allocation on the audio thread
  {
    const char* s = "scale A minor\nseed 2\nknob a \"Echoes\" 0..4 = 2\nvar total = 0\non note\n  total = total + 1\n  note.v = vel\n  pitch = snap(pitch + walk(2))\n"
                    "  repeat round(a) as i\n    add(transpose(pitch, 2 * (i + 1)), vel * 0.7, delay = (i + 1) * 1/8, length = 1/16)\n  if count(4) == 0\n    add(diatonic(pitch, 2, 3), 0.5)\n"
                    "on release\n  add(pitch - 12, note.v, length = 1/8)\nevery 1/8\n  if chance(0.3)\n    add(choose(C4, E4, G4), gauss(0.6, 0.1), length = 1/16)\n";
    PluginState st = stateOf(s);
    NoteFxAux aux;
    prepareNoteFxAux(st, aux);
    const auto* sa = dynamic_cast<const mod::NoteScriptAux*>(aux.custom.get());
    ok(sa && sa->prog.error.empty(), "safety: the busy script compiles (" + (sa ? sa->prog.error : std::string("no program")) + ")");
    auto fx = std::make_unique<mod::NoteScriptFx>();
    run(*fx, st, aux, kPhrase, 1, 256);  // warm the test harness itself
    gAllocs = 0;
    run(*fx, st, aux, kPhrase, 8, 256, 6.0, true);
    gArmed = true;
    fx->reset();
    gArmed = false;
    ok(gAllocs.load() == 0, "safety: no allocation in process or reset (" + std::to_string(gAllocs.load()) + ")");
  }

  // ---- 10. extremes
  {
    bool fin = true;
    for (float a : {0.0f, 1.0f})
      for (const auto& e : runScript("knob a 0..1000\non note\n  pitch = pitch * a\n  velocity = vel * a - 3\n  add(pitch + 500, 9, delay = -4, length = 1e9)\n", kPhrase, 6, 256, a))
        fin = fin && std::isfinite(e.pitch) && e.pitch >= 0 && e.pitch <= 127 && e.vel >= 0 && e.vel <= 1;
    ok(fin, "extremes: knobs at 0 and 1, out-of-range pitches and levels are clamped and finite");
  }

  // ---- 11. saved state
  {
    PluginState old = defaultPluginState("gl.notescript");
    old.params.resize(4);
    normalizePluginState(old);
    bool pad = old.params.size() == static_cast<size_t>(mod::NsCount);
    for (int k = mod::NsD; pad && k <= mod::NsH; ++k) pad = std::fabs(old.params[static_cast<size_t>(k)] - 0.5f) < 1e-6f;
    ok(pad, "state: a four-value save gets knobs d..h at 0.5");
    ns::Program p;
    ns::compile("", p);
    ok(p.legacy && p.error.empty(), "state: empty data is the default script");
    ok(mod::NsEnable == 3 && mod::NsA == 0 && mod::NsC == 2, "state: a, b, c and Enabled keep their places");
  }

  // ---- 11b. a knob line's default: "knob a "Notes" 2..5 = 3" starts the knob at 3, not the middle (3.5)
  {
    PluginState st = defaultPluginState("gl.notescript");
    const std::string chord = "scale A minor\nknob a \"Notes\" 2..5 = 3\nknob d 0..1\n\non note\n  pitch = snap(pitch)\n";
    const int set = mod::applyKnobDefaults("", chord, st.params);
    const float a = st.params[static_cast<size_t>(mod::NsA)], d = st.params[static_cast<size_t>(mod::NsD)];
    ok(set == 2 && std::fabs(2.0 + 3.0 * a - 3.0) < 1e-6, "knob default: a new knob line starts its knob at its default (a reads " +
                                                              std::to_string(2.0 + 3.0 * a) + ")");
    ok(std::fabs(d - 0.5f) < 1e-6f, "knob default: a line without = starts in the middle of its range");
    st.params[static_cast<size_t>(mod::NsA)] = 1.0f;  // the user turns Notes to 5
    const std::string edited = chord + "  velocity = vel\n";
    ok(mod::applyKnobDefaults(chord, edited, st.params) == 0 && st.params[static_cast<size_t>(mod::NsA)] == 1.0f,
       "knob default: editing other lines keeps the knob where the user put it");
    const std::string redeclared = "scale A minor\nknob a \"Notes\" 2..5 = 4\nknob d 0..1\n\non note\n  pitch = snap(pitch)\n";
    mod::applyKnobDefaults(chord, redeclared, st.params);
    ok(std::fabs(2.0 + 3.0 * st.params[static_cast<size_t>(mod::NsA)] - 4.0) < 1e-6, "knob default: a changed default moves the knob to it");
    const float b = st.params[static_cast<size_t>(mod::NsB)];
    mod::applyKnobDefaults("", "knob b 0..1 = 9\n", st.params);
    ok(st.params[static_cast<size_t>(mod::NsB)] == 1.0f && b == 0.5f, "knob default: a default outside the range is clamped to it");
  }

  // ---- 12. collaboration: edits to different lines merge
  {
    const std::string base = "on note\n  pitch = pitch\n  play = 1\n  velocity = vel\n";
    const std::string mine = "on note\n  pitch = pitch + 12\n  play = 1\n  velocity = vel\n";
    const std::string theirs = "on note\n  pitch = pitch\n  play = 1\n  velocity = vel * 0.5\n";
    bool conflict = true;
    const std::string merged = notetext::merge3(base, mine, theirs, &conflict);
    ok(!conflict && merged == "on note\n  pitch = pitch + 12\n  play = 1\n  velocity = vel * 0.5\n", "collab: two edits to different lines of one script merge");
  }

  // ---- 13. preview
  {
    const char* s = "seed 9\non note\n  repeat 2 as i\n    add(pitch + 7 * (i + 1), vel * 0.5, delay = 1/8 * (i + 1), length = 1/8)\n";
    PluginState st = stateOf(s);
    NoteFxAux aux;
    prepareNoteFxAux(st, aux);
    auto sa = std::dynamic_pointer_cast<const mod::NoteScriptAux>(aux.custom);
    std::vector<mod::PhraseNote> phrase = {{0, 0.5, 60, 0.8f}, {1, 0.5, 64, 0.7f}, {2, 0.5, 67, 0.6f}, {3, 0.5, 72, 0.9f}};
    const auto p1 = mod::runPhrase(st, sa, phrase, 120, 6), p2 = mod::runPhrase(st, sa, phrase, 120, 6);
    bool eq = p1.size() == p2.size() && p1.size() == 12;
    for (size_t i = 0; eq && i < p1.size(); ++i) eq = p1[i].beat == p2[i].beat && p1[i].pitch == p2[i].pitch;
    ok(eq, "preview: the test phrase gives the same notes every time (" + std::to_string(p1.size()) + ")");
    std::vector<In> same4;
    for (const auto& n : phrase) same4.push_back({n.beat, n.len, n.pitch, n.vel});
    const auto live = runScript(s, same4, 6);
    ok(ons(live) == static_cast<int>(p1.size()), "preview: it matches a normal run of the same notes");
  }
  return finish();
}
