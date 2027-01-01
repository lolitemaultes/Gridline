// Gridline — K-478 L0/L2: the library analysis scored on the synthetic corpus (k478_corpus.h).
// Per class: the type must be right in 90 % of clean sounds and 80 % of noisy ones; one-shot / loop
// must be right in 98 %; a pitched one-shot's root must be the note it plays; a loop's tempo and its
// first beat must be found; tonal sounds must not claim notes outside their key; brightness must order
// kick < snare < hat. Set K478_DUMP=1 to print every sound's measurements (for tuning).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include "../Check.h"
#include "core/SoundAnalysis.h"
#include "core/SoundFacts.h"
#include "k478_corpus.h"

using namespace gl;

namespace {

bool dump() {
  const char* e = std::getenv("K478_DUMP");
  return e && *e && *e != '0';
}

struct Scored {
  sound::Facts f;
  sound::Analysis a;
  double bpmUsed = 0;
};

Scored run(const k478::Item& it) {
  std::vector<float> mono = it.L;
  if (!it.R.empty())
    for (size_t i = 0; i < mono.size(); ++i) mono[i] = 0.5f * (it.L[i] + it.R[i]);
  Scored s;
  s.a = sound::analyse(mono, k478::kSr, static_cast<double>(mono.size()) / k478::kSr);
  sound::FactsInput in;
  in.left = it.L.data();
  in.right = it.R.empty() ? nullptr : it.R.data();
  in.frames = it.L.size();
  in.rate = k478::kSr;
  in.k218 = s.a;
  s.bpmUsed = it.tempoInName ? it.bpm : s.a.bpm;
  in.bpm = s.bpmUsed;
  in.nameSaysLoop = it.tempoInName && it.shot == 2;
  s.f = sound::describe(in);
  if (dump())
    std::printf("%-22s want %-6s got %-6s c%.2f k218 %-6s shot %d/%d sal %.2f att %6.1f dec %7.1f tone %6.0f root %d/%d bpm %.1f/%.1f b0 %.3f/%.3f pcs %03x/%03x\n",
                it.name.c_str(), it.kind.c_str(), s.f.kind.c_str(), static_cast<double>(s.f.kindConf), s.a.kind.c_str(), it.shot,
                static_cast<int>(s.f.shot), static_cast<double>(s.f.salience), static_cast<double>(s.f.attackMs), static_cast<double>(s.f.decayMs),
                static_cast<double>(s.f.toneHz), it.root, s.f.root, it.bpm, s.a.bpm, it.beat0, static_cast<double>(s.f.beat0),
                it.keyPc >= 0 ? k478::scaleOf(it.keyPc, it.minor) : 0, s.f.pcMask);
  if (dump()) {
    auto db = [&](int i) { return (s.f.like[static_cast<size_t>(i)] / 127.0 + 1) / 2 * 60 - 60; };
    std::printf("    flat %.2f onsets/s %.1f low %.2f bands", (s.f.like[15] / 127.0 + 1) / 2, (s.f.like[18] / 127.0 + 1) * 5,
                (s.f.like[19] / 127.0 + 1) / 2);
    for (int b = 0; b < 13; ++b) std::printf(" %.0f", db(b));
    std::printf("\n");
  }
  return s;
}

struct Tally {
  int n = 0, ok = 0;
  double rate() const { return n ? static_cast<double>(ok) / n : 1.0; }
};

// Scores one variant set; returns per-class type accuracy.
std::map<std::string, Tally> score(const std::vector<k478::Item>& items, const char* label, Tally& shot, Tally& root, Tally& tempo,
                                   Tally& beat0, Tally& inKey, std::map<std::string, double>& toneMean) {
  std::map<std::string, Tally> perClass, k218;
  std::map<std::string, int> toneN;
  for (const auto& it : items) {
    const Scored s = run(it);
    auto& t = perClass[it.kind];
    ++t.n;
    t.ok += s.f.kind == it.kind;
    auto& b = k218[it.kind];
    ++b.n;
    b.ok += s.a.kind == it.kind;
    if (it.shot) {
      ++shot.n;
      shot.ok += static_cast<int>(s.f.shot) == it.shot;
    }
    if (it.root >= 0) {
      ++root.n;
      root.ok += s.f.root == it.root;
    }
    if (it.kind == "drums") {
      ++tempo.n;
      tempo.ok += std::fabs(s.a.bpm - it.bpm) <= 0.02 * it.bpm;
      ++beat0.n;
      const double period = 60.0 / it.bpm;
      double d = std::fmod(std::fabs(static_cast<double>(s.f.beat0) - it.beat0), period);
      d = std::min(d, period - d);
      beat0.ok += s.f.beat0 >= 0 && d <= 0.010;
    }
    if (it.keyPc >= 0) {
      ++inKey.n;
      const uint16_t sc = k478::scaleOf(it.keyPc, it.minor);
      int bits = 0;
      for (int k = 0; k < 12; ++k) bits += (s.f.pcMask >> k) & 1;
      inKey.ok += bits >= 3 && (s.f.pcMask & ~sc) == 0;
    }
    toneMean[it.kind] += static_cast<double>(s.f.tone);
    ++toneN[it.kind];
  }
  for (auto& [k, v] : toneMean) v /= std::max(1, toneN[k]);
  std::printf("[%s]", label);
  for (const auto& [k, t] : perClass) std::printf(" %s %d/%d", k.c_str(), t.ok, t.n);
  std::printf("\n[%s, K-218 alone]", label);
  for (const auto& [k, t] : k218) std::printf(" %s %d/%d", k.c_str(), t.ok, t.n);
  std::printf("\n");
  return perClass;
}

void testClean() {
  const auto items = k478::clean();
  Tally shot, root, tempo, beat0, inKey;
  std::map<std::string, double> tone;
  const auto pc = score(items, "clean", shot, root, tempo, beat0, inKey, tone);
  for (const auto& [k, t] : pc) expect(t.rate() >= 0.9, ("clean type: " + k).c_str());
  std::printf("[clean] shot %d/%d root %d/%d tempo %d/%d beat0 %d/%d in-key %d/%d\n", shot.ok, shot.n, root.ok, root.n, tempo.ok, tempo.n,
              beat0.ok, beat0.n, inKey.ok, inKey.n);
  expect(shot.rate() >= 0.98, "clean: one-shot / loop");
  expect(root.rate() >= 0.9, "clean: root note of pitched one-shots");
  expect(tempo.rate() >= 0.9, "clean: drum loop tempo");
  expect(beat0.rate() >= 0.9, "clean: drum loop first beat within 10 ms");
  expect(inKey.rate() >= 0.9, "clean: tonal sounds stay in their key");
  expect(tone["kick"] < tone["snare"] && tone["snare"] < tone["hat"], "clean: brightness orders kick < snare < hat");
}

void testVariants() {
  const auto base = k478::clean();
  std::vector<k478::Item> noisy, room, quiet, crushed;
  uint32_t seed = 900;
  for (const auto& it : base) {
    noisy.push_back(k478::noisy(it, seed++));
    room.push_back(k478::reverb(it));
    quiet.push_back(k478::gain(it, -12));
    crushed.push_back(k478::crush(it, 8));
  }
  Tally shot, root, tempo, beat0, inKey;
  std::map<std::string, double> tone;
  for (const auto& [k, t] : score(noisy, "noisy", shot, root, tempo, beat0, inKey, tone))
    expect(t.rate() >= 0.8, ("noisy type: " + k).c_str());
  expect(shot.rate() >= 0.95, "noisy: one-shot / loop");
  Tally s2, r2, t2, b2, k2;
  int roomOk = 0, roomN = 0;
  for (const auto& [k, t] : score(room, "room", s2, r2, t2, b2, k2, tone)) roomOk += t.ok, roomN += t.n;
  expect(roomOk >= 0.8 * roomN, "room: type right in 80 % overall");
  Tally s4, r4, t4, b4, k4;
  int crushOk = 0, crushN = 0;
  for (const auto& [k, t] : score(crushed, "8-bit", s4, r4, t4, b4, k4, tone)) crushOk += t.ok, crushN += t.n;
  expect(crushOk >= 0.85 * crushN, "8-bit: type right in 85 % overall");
  Tally s3, r3, t3, b3, k3;
  for (const auto& [k, t] : score(quiet, "-12 dB", s3, r3, t3, b3, k3, tone))
    expect(t.rate() >= 0.9, ("-12 dB type: " + k).c_str());
}

}  // namespace

int main() {
  testClean();
  testVariants();
  return finish();
}
