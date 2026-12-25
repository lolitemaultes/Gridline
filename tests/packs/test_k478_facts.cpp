// Gridline — K-478 L2: the measurements behind the library's facts (core/SoundFacts.h), one at a time:
// brightness follows a low-pass, loudness follows BS.1770 and the gain, the root of a pitched one-shot is
// the note it plays, a loop's first beat is found wherever it starts, an unclear sound is marked unsure,
// one-shot / loop / long follow the length, tempo and the file's own word, and odd input (silence, a few
// samples, a clipped square, DC) gives finite answers.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/SoundAnalysis.h"
#include "core/SoundFacts.h"
#include "k478_corpus.h"

using namespace gl;

namespace {

sound::Facts facts(const std::vector<float>& L, const std::string& k218 = "", double bpm = 0, bool nameLoop = false, bool fileOneShot = false,
                   const std::vector<float>* R = nullptr) {
  sound::FactsInput in;
  in.left = L.data();
  in.right = R ? R->data() : nullptr;
  in.frames = L.size();
  in.rate = k478::kSr;
  in.k218 = k218.empty() ? sound::analyse(L, k478::kSr) : sound::Analysis{};
  if (!k218.empty()) in.k218.kind = k218;
  in.bpm = bpm;
  in.nameSaysLoop = nameLoop;
  in.fileSaysOneShot = fileOneShot;
  return sound::describe(in);
}

std::vector<float> lowPass(std::vector<float> v, double hz) {
  const float k = k478::onePoleK(hz);
  for (int pass = 0; pass < 2; ++pass) {
    float y = 0;
    for (float& x : v) y += k * (x - y), x = y;
  }
  return v;
}

std::vector<float> sine(double hz, double sec, float amp) {
  std::vector<float> v(static_cast<size_t>(sec * k478::kSr));
  for (size_t i = 0; i < v.size(); ++i) v[i] = amp * static_cast<float>(std::sin(2 * k478::kPi * hz * static_cast<double>(i) / k478::kSr));
  return v;
}

bool finite(const sound::Facts& f) {
  bool ok = std::isfinite(f.kindConf) && std::isfinite(f.tone) && std::isfinite(f.toneHz) && std::isfinite(f.lufs) && std::isfinite(f.peakDb) &&
            std::isfinite(f.attackMs) && std::isfinite(f.decayMs) && std::isfinite(f.width) && std::isfinite(f.salience) && std::isfinite(f.beat0);
  return ok;
}

void testTone() {
  int darker = 0, n = 0;
  for (const auto& it : {k478::snare(2), k478::hat(3), k478::cymbal(1), k478::pluck(5), k478::drumLoop(4), k478::pad(2)}) {
    const auto a = facts(it.L), b = facts(lowPass(it.L, 1500));
    ++n;
    darker += b.toneHz < a.toneHz && b.tone <= a.tone;
  }
  expect(darker == n, "tone: a low-passed copy is darker");
  expect(sound::toneOf(30) == 0.0f && sound::toneOf(12000) == 1.0f && sound::toneOf(1000) > 0.5f && sound::toneOf(1000) < 0.65f, "tone: scale ends");
  const float kick = facts(k478::kick(0).L).tone, loop = facts(k478::drumLoop(0).L).tone;
  expect(kick > 0.0f && loop > kick, "tone: dark sounds still apart (kick < drum loop), not floored");
  expect(sound::toneOf(0) < 0, "tone: none for no centroid");
}

void testLoudness() {
  // BS.1770: a 997 Hz sine at full scale in one channel reads -3.01 LUFS (K-weighting about 0 dB there);
  // engine/Loudness meters a mono file as dual mono (both speakers), so it reads 0 LUFS here.
  const auto longSine = facts(sine(997, 5, 1.0f), "tonal");
  expect(std::fabs(longSine.lufs) < 0.3f, "lufs: full-scale 997 Hz sine, 5 s, mono as dual mono: about 0 LUFS");
  const std::vector<float> half = sine(997, 5, 1.0f);
  const std::vector<float> none(half.size(), 0.0f);
  expect(std::fabs(facts(half, "tonal", 0, false, false, &none).lufs - (-3.01f)) < 0.3f, "lufs: the same sine in one of two channels, about -3 LUFS");
  const auto shortSine = facts(sine(997, 1, 1.0f), "tonal");
  expect(std::fabs(shortSine.lufs - longSine.lufs) < 0.3f, "lufs: a short file reads its loudest 400 ms");
  const auto quiet = facts(sine(997, 5, 0.1f), "tonal");
  expect(std::fabs((longSine.lufs - quiet.lufs) - 20.0f) < 0.1f, "lufs: -20 dB of gain reads 20 LU less");
  expect(std::fabs(quiet.peakDb - (-20.0f)) < 0.05f, "peak: -20 dBFS");
  const auto kick = k478::kick(1);
  expect(std::fabs((facts(kick.L).lufs - facts(k478::gain(kick, -12).L).lufs) - 12.0f) < 0.1f, "lufs: a kick 12 dB down reads 12 LU less");
}

void testRoot() {
  int ok = 0, n = 0;
  for (int note = 28; note <= 84; note += 5) {
    const double f = k478::mtof(note + 0.3);  // 30 cents sharp still names the note
    std::vector<float> v(static_cast<size_t>(1.0 * k478::kSr));
    k478::addHarm(v, 0, 1.0, [&](double) { return f; }, [](double t) { return std::min(1.0, t / 0.005) * std::exp(-t / 0.4); }, {1, 0.5, 0.25}, 0.7f);
    ++n;
    ok += facts(v).root == note;
  }
  std::printf("root: %d/%d\n", ok, n);
  expect(ok == n, "root: pitched one-shots from E1 to C6, 30 cents sharp");
  expect(facts(k478::snare(1).L).root == -1, "root: none for a snare");
  expect(facts(k478::chordLoop(1).L, "tonal", 100, true).root == -1, "root: none for a chord loop");
  expect(sound::midiOf(440) == 69 && sound::midiOf(0) == -1, "midiOf");
  expect(sound::scaleMask(9, true) == sound::scaleMask(0, false) && sound::scaleMask(0, false) == 0xab5, "scaleMask: A minor = C major");
}

void testFirstBeat() {
  int ok = 0, n = 0;
  for (double shift : {0.0, 0.013, 0.05, 0.11, 0.2, 0.31}) {
    auto it = k478::drumLoop(3);  // 124 bpm, starting on its beat
    std::vector<float> v(it.L.size());
    const size_t s = static_cast<size_t>(shift * k478::kSr);
    for (size_t k = 0; k < v.size(); ++k) v[(k + s) % v.size()] = it.L[k];
    const auto f = facts(v, "drums", it.bpm);
    const double period = 60.0 / it.bpm;
    double d = std::fmod(std::fabs(static_cast<double>(f.beat0) - shift), period);
    d = std::min(d, period - d);
    ++n;
    ok += d <= 0.010;
    if (d > 0.010) std::printf("beat0: shift %.3f got %.3f\n", shift, static_cast<double>(f.beat0));
  }
  expect(ok == n, "first beat: within 10 ms wherever the loop starts");
  expect(facts(k478::kick(2).L).beat0 < 0, "first beat: none for a one-shot");
}

void testUnsure() {
  std::vector<float> noise(static_cast<size_t>(0.7 * k478::kSr));
  k478::Noise n(3);
  for (size_t i = 0; i < noise.size(); ++i) noise[i] = 0.4f * n.next();
  const auto f = facts(noise, "fx");
  expect(f.kindConf < sound::kUnsure, "unsure: plain noise K-218 calls fx");
  const auto k = facts(k478::kick(0).L);
  expect(k.kind == "kick" && k.kindConf >= 0.7f, "sure: a clean kick");
  const auto s = facts(std::vector<float>(44100, 0.0f));
  expect(s.kind.empty() && s.kindConf == 0 && s.lufs <= -100 && !s.hasLike, "silence: nothing claimed");
}

void testShot() {
  const auto loop = k478::drumLoop(2);
  expect(facts(loop.L, "drums", loop.bpm).shot == sound::Shot::Loop, "shot: whole bars at its tempo, many onsets: a loop");
  expect(facts(loop.L, "drums", loop.bpm, false, true).shot == sound::Shot::OneShot, "shot: the file says one-shot");
  expect(facts(k478::kick(1).L).shot == sound::Shot::OneShot, "shot: a kick");
  std::vector<float> longPad;
  for (int i = 0; i < 4; ++i) {
    const auto p = k478::pad(i);
    longPad.insert(longPad.end(), p.L.begin(), p.L.end());
  }
  expect(facts(longPad).shot == sound::Shot::Long, "shot: 12 s with no tempo: long");
  const auto lead = k478::lead(1);
  expect(facts(lead.L, "tonal", lead.bpm, true).shot == sound::Shot::Loop, "shot: a loop by name with its tempo");
  for (const char* s : {"oneshot", "loop", "long"}) {
    sound::Shot x;
    expect(sound::shotFromName(s, x) && std::string(sound::shotName(x)) == s, (std::string("shot names: ") + s).c_str());
  }
}

void testOdd() {
  const auto tiny = facts(std::vector<float>(10, 0.5f), "perc");
  expect(finite(tiny) && tiny.kind == "perc" && tiny.kindConf < sound::kUnsure, "odd: 10 samples: K-218's kind, unsure");
  std::vector<float> sq(44100);
  for (size_t i = 0; i < sq.size(); ++i) sq[i] = (i / 50) % 2 ? 1.0f : -1.0f;
  expect(finite(facts(sq)), "odd: a full-scale square");
  expect(finite(facts(std::vector<float>(44100, 0.3f))), "odd: DC");
  std::vector<float> big(static_cast<size_t>(40 * k478::kSr));
  k478::Noise n(9);
  for (float& x : big) x = 0.1f * n.next();
  const auto f = facts(big, "fx");
  expect(finite(f) && f.shot == sound::Shot::Long, "odd: 40 s of noise is long");
  const auto st = k478::pad(3);
  const auto fs = facts(st.L, "", 0, false, false, &st.R);
  expect(fs.width > 0.01f && fs.width < 0.6f, "stereo: a detuned pad has width");
  expect(facts(st.L).width == 0.0f, "stereo: mono has none");
}

void testLikeness() {
  // A sound and its slightly changed copy are nearer than two sounds of other classes.
  const auto a = facts(k478::snare(3).L), b = facts(k478::changedCopy(k478::snare(3)).L), c = facts(k478::hat(3).L), d = facts(k478::kick(3).L);
  const double ab = sound::likeDistance(a.like, b.like, true), ac = sound::likeDistance(a.like, c.like, true),
               ad = sound::likeDistance(a.like, d.like, true);
  std::printf("like: copy %.3f hat %.3f kick %.3f\n", ab, ac, ad);
  expect(sound::likeDistance(a.like, a.like, true) == 0, "like: a sound is nearest itself");
  expect(ab < ac && ab < ad, "like: the changed copy is nearer than a hat or a kick");
  expect(a.hasLike, "like: present");
}

}  // namespace

int main() {
  testTone();
  testLoudness();
  testRoot();
  testFirstBeat();
  testUnsure();
  testShot();
  testOdd();
  testLikeness();
  // Short sounds K-218 cannot read (under about 0.13 s, as many hats and clicks are): a kind from their
  // brightness, marked unsure; silence still has none.
  {
    std::vector<float> h(k478::at(0.08)), t(k478::at(0.08)), z(k478::at(0.08), 0.0f);
    k478::Noise n(11);
    for (size_t i = 0; i < h.size(); ++i) {
      const double e = std::exp(-static_cast<double>(i) / k478::kSr * 50.0);
      h[i] = static_cast<float>(0.6 * n.next() * e);
      t[i] = static_cast<float>(0.8 * std::sin(2 * 3.14159265358979 * 55.0 * static_cast<double>(i) / k478::kSr) * e);
    }
    expect(sound::analyse(h, k478::kSr).kind.empty(), "short: K-218 leaves an 80 ms hat unnamed (the case)");
    const sound::Facts fh = facts(h), ft = facts(t), fz = facts(z);
    expect(fh.kind == "hat" && fh.kindConf > 0 && fh.kindConf < sound::kUnsure, ("short: an 80 ms noise burst is an unsure hat: " + fh.kind).c_str());
    expect(ft.kind == "kick" && ft.kindConf < sound::kUnsure, ("short: an 80 ms low thump is an unsure kick: " + ft.kind).c_str());
    expect(fz.kind.empty() && fz.kindConf == 0, "short: 80 ms of silence has no kind");
  }

  return finish();
}
