// Gridline: "platter" pack tests: key lock and tempo sync against a plain turntable, on music with
// sharp drums (a kick, snare and hat loop with a bass line, made here). The deck plays, is held
// and let go, pushed and pulled, scratched and let go, at the project's tempo and at a different
// one, with key lock and sync on and off. The same physics with key lock off is the plain record
// (resampling only), so each run with key lock on is measured against it: how often the key lock
// engine came in or went out, whether it was ever in use while the hand was on, the clicks and
// level dips where it came in or went out (worst 2 ms window against the plain record), how much
// the drums' attacks lost (pre-echo and crest of the hats and snares) and how far the sound is
// from the plain record (signal to difference).
//
// Checked: the defaults are a plain turntable (no key lock engine at all, the same samples as key
// lock and sync off); with key lock on, the engine is never in use under the hand or before the
// motor has settled, at 1x it is not used (the samples equal the plain record's), where it comes
// in or goes out there is no click or dip, and with sync on the record never jumps by itself.
//
// GL_KEY_OUT=<dir>: writes every run as a WAV and a table of the numbers (README.txt).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/AudioBuffer.h"
#include "core/PluginInfo.h"
#include "core/WavWriter.h"
#include "engine/Generators.h"
#include "engine/Sample.h"
#include "packs/Packs.h"
#include "packs/platter/platter.h"

using namespace gl;
namespace pl = gl::packs::platter;
namespace fs = std::filesystem;

namespace {

constexpr double kSr = 44100;
constexpr double kPi = 3.14159265358979323846;
constexpr double kTrackSec = 20;
constexpr double kSrcRate = 44100;  // the track's own rate
constexpr double kTurnsPerSecAt1x = 1.0 / pl::kSecondsPerRev;

fs::path tmpDir() {
  const fs::path d = fs::temp_directory_path() / "gl_platter_keylock_test";
  std::error_code ec;
  fs::create_directories(d, ec);
  return d;
}

// ------------------------------------------------------------------ the music
// 120 BPM: kick on every beat, snare on 2 and 4, a closed hat on every eighth (a few ms long), a
// bass line on the eighths.
struct Noise {
  uint32_t s = 22222;
  double next() {
    s = s * 1664525u + 1013904223u;
    return static_cast<double>(s >> 8) / 8388608.0 - 1.0;
  }
};
std::vector<float> gSrc;  // mono source (both channels carry it)
std::string writeDrums() {
  const auto n = static_cast<size_t>(kTrackSec * kSr);
  gSrc.assign(n, 0.f);
  Noise nz;
  double hp = 0, lastN = 0, bassPh = 0, bassLp = 0;
  const double beat = 0.5;
  const double bassNotes[8] = {55, 55, 82.4, 55, 73.4, 73.4, 65.4, 49};
  for (size_t i = 0; i < n; ++i) {
    const double t = static_cast<double>(i) / kSr;
    const double inBeat = std::fmod(t, beat), inEighth = std::fmod(t, beat * 0.5);
    const int beatNo = static_cast<int>(std::floor(t / beat)), eighthNo = static_cast<int>(std::floor(t / (beat * 0.5)));
    const double w = nz.next();
    hp = 0.6 * (hp + w - lastN);  // a bright noise
    lastN = w;
    double x = 0;
    // kick: a falling sine with a click at the start
    const double kf = 45 + 90 * std::exp(-inBeat * 30);
    x += 0.55 * std::exp(-inBeat * 9) * std::sin(2 * kPi * (45 * inBeat + 90 * (1 - std::exp(-inBeat * 30)) / 30));
    (void)kf;
    if (inBeat < 0.002) x += 0.25 * (1 - inBeat / 0.002) * w;
    // snare on 2 and 4
    if (beatNo % 2 == 1) x += std::exp(-inBeat * 28) * (0.3 * w + 0.2 * std::sin(2 * kPi * 190 * inBeat));
    // hat on every eighth: about 4 ms
    x += 0.35 * std::exp(-inEighth * 250) * hp;
    // bass: a soft saw, a new note every eighth
    const double bf = bassNotes[eighthNo % 8];
    bassPh += bf / kSr;
    bassPh -= std::floor(bassPh);
    const double saw = 2 * bassPh - 1;
    bassLp += 0.08 * (saw - bassLp);
    x += 0.22 * bassLp * std::min(1.0, inEighth / 0.003) * std::exp(-inEighth * 3);
    gSrc[i] = static_cast<float>(0.8 * x);
  }
  AudioBuffer b(2, n);
  for (size_t i = 0; i < n; ++i) b.data[i] = b.data[n + i] = gSrc[i];
  const std::string path = (tmpDir() / "drums120.wav").string();
  writeWav(path, b, static_cast<int>(kSr), 24);
  return path;
}

// ------------------------------------------------------------------ the gestures
using HandFn = std::function<double(double)>;  // turns since the hand went down, t s after it
struct Scene {
  std::string name;
  double tempo = 120;      // the project's
  double downAt = -1;      // the hand goes down (s); < 0: never
  double holdSec = 0;      // and lets go this much later
  HandFn hand;             // its travel
  double totalSec = 5;
  float pitch = 0;         // the tempo fader (-1..1 of the 10 % range)
  float startTime = -1;    // the motor's start time (< 0: the default)
};
std::vector<Scene> scenes() {
  std::vector<Scene> v;
  v.push_back({"play 1x", 120, -1, 0, nullptr, 5});
  v.push_back({"play, project 126 BPM", 126, -1, 0, nullptr, 5});
  v.push_back({"play, pitch +5%", 120, -1, 0, nullptr, 5, 0.5f});
  v.push_back({"grab, hold, let go, pitch +5%", 120, 2.0, 0.5, [](double) { return 0.0; }, 5, 0.5f});
  v.push_back({"grab, hold, let go", 120, 2.0, 0.5, [](double) { return 0.0; }, 5});
  v.push_back({"grab, hold, let go, 126 BPM", 126, 2.0, 0.5, [](double) { return 0.0; }, 5});
  v.push_back({"push and pull", 120, 2.0, 1.5,
               [](double t) { return kTurnsPerSecAt1x * (t + 0.15 * (1.0 - std::cos(2 * kPi * 2 * t)) / (2 * kPi * 2)); }, 6});
  v.push_back({"baby scratch, let go", 120, 2.0, 1.0,
               [](double t) {
                 const double ms = 125, a = 1.5 * kTurnsPerSecAt1x * ms * 1e-3, k = t * 1e3 / ms;
                 if (k >= 8) return 0.0;
                 const double ph = k - 2 * std::floor(k / 2), u = ph < 1 ? ph : 2 - ph;
                 return a * 0.5 * (1.0 - std::cos(kPi * u));
               },
               6});
  return v;
}

int64_t gNs = 0;
int64_t fakeNow() { return gNs; }
int64_t nsOfSec(double s) { return 1000000000LL + static_cast<int64_t>(std::llround(s * 1e9)); }

struct Run {
  std::vector<float> L, R;
  std::vector<uint8_t> key;   // per block: the key lock engine in use
  std::vector<uint8_t> hand;  // per block: the hand is on
  std::vector<double> pos;    // per block: the record's place (source frames)
  int block = 64;
};

double gJitterMs = 0;  // > 0: every beat of the grid is moved up to this far, as an analysed grid's are
// keyLock / sync: < 0 keeps the defaults.
Run perform(const std::string& track, const Scene& sc, int keyLock, int sync) {
  SamplePtr src = sampleCache().get(track);
  pl::Model m;
  gl::packs::seltmann::Analysis an = gl::packs::seltmann::flatGrid(*src, 120);
  if (gJitterMs > 0) {
    uint32_t r = 777;
    for (size_t i = 1; i < an.beats.size(); ++i) {
      r = r * 1664525u + 1013904223u;
      an.beats[i] += (static_cast<double>(r >> 8) / 8388608.0 - 1.0) * gJitterMs * 1e-3 * kSr;
    }
  }
  pl::DeckModel dm = pl::deckModel(*src, an, true);
  dm.cue = 0;
  pl::loadTrack(m, 0, track, dm);
  PluginState st = defaultPluginState(pl::kType);
  if (keyLock >= 0) st.params[pl::PKeyLock] = static_cast<float>(keyLock);
  if (sync >= 0) st.params[pl::PSync] = static_cast<float>(sync);
  st.params[pl::PPitch] = sc.pitch;
  if (sc.startTime >= 0) st.params[pl::PStartTime] = sc.startTime;
  st.data = pl::formatData(track, m);
  ChannelAux aux;
  packs::prepareAux(st, aux);
  auto g = createGenerator(pl::kType);
  g->prepareHost(st, kSr);  // (the key lock voices, as the program build makes them)
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = sc.tempo;
  ctx.ppq = 96;
  ctx.playing = true;
  ctx.offline = false;
  pl::hub::setClock(fakeNow);
  pl::hub::setTapped(false);
  Run run;
  const int B = run.block;
  std::vector<float> bl(static_cast<size_t>(B)), br(static_cast<size_t>(B));
  bool played = false, down = false, up = false;
  double lastMove = -1;
  for (int64_t s = 0; static_cast<double>(s) < sc.totalSec * kSr; s += B) {
    const double wall = static_cast<double>(s) / kSr;
    gNs = nsOfSec(wall);
    pl::Cmd k;
    if (!played && wall >= 0.05) {
      k.kind = pl::CmdButton, k.a = pl::CtlPlay, k.v = 1;
      pl::command(g.get(), k);
      k.v = 0;
      pl::command(g.get(), k);
      played = true;
    }
    if (sc.downAt >= 0 && !down && wall >= sc.downAt) {
      k = pl::Cmd{};
      k.kind = pl::CmdHandDown;
      pl::command(g.get(), k);
      down = true, lastMove = wall;
    }
    if (down && !up && wall >= sc.downAt + sc.holdSec) {
      k = pl::Cmd{};
      k.kind = pl::CmdHandUp;
      pl::command(g.get(), k);
      up = true;
    } else if (down && !up && wall - lastMove >= 1.0 / 60.0) {  // the editor: once a UI frame
      k = pl::Cmd{};
      k.kind = pl::CmdHandMove;
      k.v = sc.hand(wall - sc.downAt);
      pl::command(g.get(), k);
      lastMove = wall;
    }
    std::fill(bl.begin(), bl.end(), 0.f);
    std::fill(br.begin(), br.end(), 0.f);
    ctx.tick = static_cast<double>(s) / kSr * ctx.tempo / 60.0 * ctx.ppq;
    ctx.jumped = s == 0;
    g->process(st, aux, ctx, bl.data(), br.data(), B);
    run.L.insert(run.L.end(), bl.begin(), bl.end());
    run.R.insert(run.R.end(), br.begin(), br.end());
    pl::LiveView lv;
    pl::liveView(g.get(), 0, lv);
    run.key.push_back(lv.keylockActive ? 1 : 0);
    run.hand.push_back(lv.touched ? 1 : 0);
    pl::StepState ss;
    pl::stepState(g.get(), ss);
    run.pos.push_back(ss.pos[0]);
  }
  pl::hub::setClock(nullptr);
  return run;
}

// ------------------------------------------------------------------ measures
// High-frequency envelope: |third difference|, smoothed over 0.5 ms.
std::vector<double> hfEnv(const std::vector<float>& x) {
  std::vector<double> e(x.size(), 0.0);
  double a = 0;
  const double k = 1.0 - std::exp(-1.0 / (0.0005 * kSr));
  for (size_t i = 3; i < x.size(); ++i) {
    const double d = std::fabs(static_cast<double>(x[i]) - 3.0 * x[i - 1] + 3.0 * x[i - 2] - x[i - 3]);
    a += k * (d - a);
    e[i] = a;
  }
  return e;
}
double rmsOf(const std::vector<float>& x, size_t a, size_t b) {
  double s = 0;
  for (size_t i = a; i < b && i < x.size(); ++i) s += static_cast<double>(x[i]) * x[i];
  return std::sqrt(s / std::max<size_t>(1, b - a));
}
double db(double r) { return 20.0 * std::log10(std::max(1e-12, r)); }

struct Stats {
  int switches = 0;            // key lock engine in or out
  int keyUnderHand = 0;        // blocks with the engine in use while the hand is on
  double keyFrac = 0;          // share of the run the engine is in use
  double snrDb = 300;          // the plain record against the difference (where the motor plays)
  double clickDb = -300;       // sharpest edge at a switch (motor alone) against the plain record's sharpest (dB)
  double dipDb = 0;            // worst level dip at a switch (50 ms windows, dB under the plain record)
  double crestDb = 0;          // drum attacks: crest of the high band, mean, against the plain record (dB, < 0 duller)
  double preDb = -300;         // pre-echo before the attacks, mean, against the plain record (dB, > 0 smeared)
  int flams = 0;               // attacks with a second attack 3..30 ms after it (above half), more than the plain record
  bool identical = false;      // the same samples as the plain record
  double clickAt = 0;
  double vMin = 1e9, vMax = -1e9;  // the settled motor's speed (x normal)
  int jumps = 0;               // the record jumped with no hand on it (after the start)
  double maxSpeedDev = 0;      // steady motor play: the largest change of speed between blocks (x normal)
};

Stats compare(const Run& on, const Run& ref, double fromSec) {
  Stats s;
  const size_t n = std::min(on.L.size(), ref.L.size());
  for (size_t b = 1; b < on.key.size(); ++b)
    if (on.key[b] != on.key[b - 1]) ++s.switches;
  int keyBlocks = 0;
  for (size_t b = 0; b < on.key.size(); ++b) {
    keyBlocks += on.key[b];
    if (on.key[b] && on.hand[b]) ++s.keyUnderHand;
  }
  for (size_t b = 2; b < on.pos.size(); ++b) {
    if (on.hand[b] || on.hand[b - 1] || static_cast<double>(b * static_cast<size_t>(on.block)) < 0.3 * kSr) continue;
    const double v = (on.pos[b] - on.pos[b - 1]) / on.block, v0 = (on.pos[b - 1] - on.pos[b - 2]) / on.block;
    if (std::fabs(v - v0) > 0.5) ++s.jumps;
    // the motor's speed once it has settled (not within 0.6 s of the start or of a hand)
    bool calm = static_cast<double>(b * static_cast<size_t>(on.block)) > 0.6 * kSr;
    for (size_t k = b > 420 ? b - 420 : 0; k <= b && calm; ++k) calm = !on.hand[k];
    if (calm) s.vMin = std::min(s.vMin, v / (kSrcRate / kSr)), s.vMax = std::max(s.vMax, v / (kSrcRate / kSr));
  }
  s.keyFrac = static_cast<double>(keyBlocks) / std::max<size_t>(1, on.key.size());
  s.identical = true;
  for (size_t i = 0; i < n; ++i)
    if (on.L[i] != ref.L[i] || on.R[i] != ref.R[i]) {
      s.identical = false;
      break;
    }
  const auto a0 = static_cast<size_t>(fromSec * kSr);
  double sig = 0, err = 0;
  for (size_t i = a0; i < n; ++i) {
    const double d = static_cast<double>(on.L[i]) - ref.L[i];
    sig += static_cast<double>(ref.L[i]) * ref.L[i], err += d * d;
  }
  s.snrDb = err > 0 ? 10 * std::log10(sig / err) : 300;
  const std::vector<double> eo = hfEnv(on.L), er = hfEnv(ref.L);
  // switches with the motor alone (not where a hand takes the record: the plain record stops dead
  // there): the sharpest edge within 15 ms of the switch against the sharpest edge anywhere in
  // the plain record (a click is far sharper than any drum; a hat inside the 10 ms crossfade, the
  // two paths' copies summed at equal power, can be up to 3 dB sharper), and the level in 50 ms windows (the bass's cycles and a drum each) against the
  // plain record's
  const size_t B = static_cast<size_t>(on.block);
  double edgeRef = 0;
  for (size_t i = 3; i < n; ++i)
    edgeRef = std::max(edgeRef, std::fabs(static_cast<double>(ref.L[i]) - 3.0 * ref.L[i - 1] + 3.0 * ref.L[i - 2] - ref.L[i - 3]));
  const size_t near = static_cast<size_t>(0.03 * kSr) / B + 1;
  for (size_t b = 1; b < on.key.size(); ++b) {
    if (on.key[b] == on.key[b - 1]) continue;
    bool handNear = false;
    for (size_t k = b > near ? b - near : 0; k < std::min(on.key.size(), b + near); ++k) handNear = handNear || on.hand[k];
    if (handNear) continue;
    const size_t c = b * B, w = static_cast<size_t>(0.015 * kSr);
    const size_t a = c > w ? c - w : 3, e = std::min(n, c + w);
    for (size_t i = std::max<size_t>(a, 3); i < e; ++i) {
      const double d = std::fabs(static_cast<double>(on.L[i]) - 3.0 * on.L[i - 1] + 3.0 * on.L[i - 2] - on.L[i - 3]);
      if (db(d / std::max(1e-12, edgeRef)) > s.clickDb) s.clickDb = db(d / std::max(1e-12, edgeRef)), s.clickAt = static_cast<double>(i) / kSr;
    }
    const size_t h5 = static_cast<size_t>(0.05 * kSr), wd = static_cast<size_t>(0.06 * kSr);
    for (size_t i = c > wd ? c - wd : 0; i + h5 < std::min(n, c + wd); i += h5 / 4) {
      const double ro = rmsOf(on.L, i, i + h5), rr = rmsOf(ref.L, i, i + h5);
      if (rr > 1e-3) s.dipDb = std::min(s.dipDb, db(ro / rr));
    }
  }
  // drum attacks: peaks of the plain record's high band (40 ms apart at least)
  double mx = 0;
  for (size_t i = a0; i < n; ++i) mx = std::max(mx, er[i]);
  const size_t ms = static_cast<size_t>(kSr / 1000);
  double crest = 0, pre = 0;
  int count = 0, flOn = 0, flRef = 0;
  for (size_t i = a0 + 30 * ms; i + 40 * ms < n; ++i) {
    if (er[i] < 0.3 * mx || er[i] < er[i - 1] || er[i] < er[i + 1]) continue;
    // a peak: the attack
    auto peak = [&](const std::vector<double>& e, size_t a, size_t b) {
      double p = 0;
      for (size_t j = a; j < b; ++j) p = std::max(p, e[j]);
      return p;
    };
    auto mean = [&](const std::vector<double>& e, size_t a, size_t b) {
      double p = 0;
      for (size_t j = a; j < b; ++j) p += e[j];
      return p / static_cast<double>(b - a);
    };
    auto flam = [&](const std::vector<double>& e, double pk) {
      // a second rise after the attack has fallen below a third of its peak
      bool fell = false;
      for (size_t j = i + 3 * ms; j < i + 30 * ms; ++j) {
        if (e[j] < pk / 3) fell = true;
        if (fell && e[j] > pk / 2) return 1;
      }
      return 0;
    };
    const double pkO = peak(eo, i - ms, i + 2 * ms), pkR = peak(er, i - ms, i + 2 * ms);
    crest += db((pkO / std::max(1e-12, mean(eo, i - 25 * ms, i + 25 * ms))) / (pkR / std::max(1e-12, mean(er, i - 25 * ms, i + 25 * ms))));
    pre += db((mean(eo, i - 15 * ms, i - 3 * ms) / std::max(1e-12, pkO)) / std::max(1e-12, mean(er, i - 15 * ms, i - 3 * ms) / pkR));
    flOn += flam(eo, pkO), flRef += flam(er, pkR);
    ++count;
    i += 40 * ms;
  }
  if (count > 0) s.crestDb = crest / count, s.preDb = pre / count;
  s.flams = flOn - flRef;
  return s;
}

void writeRun(const fs::path& dir, const std::string& name, const Run& r) {
  AudioBuffer b(2, r.L.size());
  for (size_t i = 0; i < r.L.size(); ++i) b.data[i] = r.L[i], b.data[r.L.size() + i] = r.R[i];
  writeWav((dir / (name + ".wav")).string(), b, static_cast<int>(kSr), 24);
}
std::string fileName(std::string s) {
  for (char& c : s)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) c = '_';
  return s;
}

}  // namespace

int main() {
  const std::string track = writeDrums();
  const char* outEnv = std::getenv("GL_KEY_OUT");
  const fs::path out = outEnv ? fs::path(outEnv) : fs::path();
  if (!out.empty()) fs::create_directories(out);
  std::string table;
  char line[512];
  std::snprintf(line, sizeof line, "%-30s %-12s %4s %5s %6s %8s %8s %7s %7s %7s %5s %5s %5s %s\n", "scene", "run", "sw", "under", "key%",
                "snr dB", "click dB", "dip dB", "crestdB", "pre dB", "flam", "same", "jumps", "speed");
  table += line;

  // the defaults are a plain turntable
  {
    const PluginState st = defaultPluginState(pl::kType);
    for (int d = 0; d < pl::kDecks; ++d) {
      expect(st.params[static_cast<size_t>(pl::deckParam(d, pl::DKeyLock))] == 0.f, "key lock starts off");
      expect(st.params[static_cast<size_t>(pl::deckParam(d, pl::DSync))] == 0.f, "tempo sync starts off");
    }
  }

  // c080: an analysed grid's beats sit a few ms early or late each: a synced deck holds one speed
  // (it played each beat at its own length, and its pitch moved at every beat), and with key lock
  // on the engine stays in (it went out at every change of speed)
  {
    gJitterMs = 15;
    Scene sc{"sync on an uneven grid, project 126 BPM", 126, -1, 0, nullptr, 8};
    for (int key = 0; key <= 1; ++key) {
      const Run r = perform(track, sc, key, 1);
      const size_t a = static_cast<size_t>(2.0 * kSr / r.block);
      double lo = 1e9, hi = -1e9, step = 0;
      int sw = 0;
      double prev = -1;
      for (size_t i = a + 1; i < r.pos.size(); ++i) {
        const double sp = (r.pos[i] - r.pos[i - 1]) / r.block;
        lo = std::min(lo, sp), hi = std::max(hi, sp);
        if (prev > 0) step = std::max(step, std::fabs(sp - prev) / prev);
        prev = sp;
        if (r.key[i] != r.key[i - 1]) ++sw;
      }
      std::printf("# sync, uneven grid (15 ms), key lock %d: speed %.4f..%.4f, largest change a block %.3f %%, key lock in/out %d\n", key, lo, hi, 100 * step, sw);
      expect(hi - lo < 0.012 && step < 0.001, "sync on an uneven grid: the speed holds (no jump at every beat)");
      if (key) expect(sw == 0 && r.key.back(), "sync on an uneven grid, key lock on: the key lock engine stays in");
    }
    gJitterMs = 0;
  }

  for (const Scene& sc : scenes()) {
    const double from = 0.3;
    for (int sync = 0; sync <= 1; ++sync) {
      const Run plain = perform(track, sc, 0, sync);
      const Run keyed = perform(track, sc, 1, sync);
      const Stats sk = compare(keyed, plain, from);
      const Stats sp = compare(plain, plain, from);
      const std::string tag = std::string(sync ? "sync on" : "sync off");
      for (int k = 0; k < 2; ++k) {
        const Stats& s = k ? sk : sp;
        std::snprintf(line, sizeof line, "%-30s %-12s %4d %5d %5.1f%% %8.1f %8.1f %7.1f %7.2f %7.2f %5d %5s %5d %.4f..%.4f\n", sc.name.c_str(),
                      (tag + (k ? " KL" : "")).c_str(), s.switches, s.keyUnderHand, 100 * s.keyFrac, s.snrDb, s.clickDb, s.dipDb, s.crestDb,
                      s.preDb, s.flams, s.identical ? "yes" : "no", s.jumps, s.vMin, s.vMax);
        if (k && s.switches) std::fprintf(stderr, "  worst switch window at %.4f s\n", s.clickAt);
        table += line;
      }
      const std::string what = sc.name + ", " + tag + ", key lock on: ";
      // sync: after a hand the record never jumps to the beat by itself
      expect(sp.jumps == 0 && sk.jumps == 0, (sc.name + ", " + tag + ": the record never jumps by itself").c_str());
      // key lock on: never under the hand, and where it comes in or goes out nothing is heard
      expect(sk.keyUnderHand == 0, (what + "the key lock engine is never in use under the hand").c_str());
      expect(sk.clickDb < 3.0, (what + "no click where the key lock engine comes in or goes out").c_str());
      expect(sk.dipDb > -3.0, (what + "no level dip where the key lock engine comes in or goes out").c_str());
      // at exactly 1x (no sync to another tempo) the engine is not used: the plain record's samples
      if ((sc.tempo == 120 || !sync) && sc.pitch == 0 && (!sync || sc.downAt < 0)) expect(sk.identical && sk.switches == 0, (what + "at 1x the plain record, sample for sample").c_str());
      if (!out.empty()) {
        writeRun(out, fileName(sc.name + " " + tag + " keylock off"), plain);
        writeRun(out, fileName(sc.name + " " + tag + " keylock on"), keyed);
      }
    }
    // the defaults: the same samples as key lock and sync off, the engine never used
    const Run def = perform(track, sc, -1, -1);
    const Run plain = perform(track, sc, 0, 0);
    const Stats sd = compare(def, plain, 0.3);
    expect(sd.identical && sd.switches == 0 && sd.keyFrac == 0, (sc.name + ": the defaults play the plain record").c_str());
    if (!out.empty()) writeRun(out, fileName(sc.name + " defaults"), def);
  }
  // plain play at 1x with the defaults (the motor up to speed at once, so the record sits on whole
  // frames) is the file itself: the file read at the record's place against what the deck played
  {
    Scene sc = scenes()[0];
    sc.startTime = 0;
    const Run r = perform(track, sc, -1, -1);
    auto cubic = [](double p) {
      const auto i = static_cast<int64_t>(std::floor(p));
      const double t = p - static_cast<double>(i);
      auto at = [](int64_t k) { return k >= 0 && k < static_cast<int64_t>(gSrc.size()) ? static_cast<double>(gSrc[static_cast<size_t>(k)]) : 0.0; };
      const double y0 = at(i - 1), y1 = at(i), y2 = at(i + 1), y3 = at(i + 2);
      return y1 + 0.5 * t * (y2 - y0 + t * (2 * y0 - 5 * y1 + 4 * y2 - y3 + t * (3 * (y1 - y2) + y3 - y0)));
    };
    double best = -300;
    for (int off = -1; off <= 1; ++off) {
      double xy = 0, yy = 0;
      std::vector<double> ref;
      const size_t b0 = static_cast<size_t>(0.5 * kSr) / static_cast<size_t>(r.block), b1 = static_cast<size_t>(4.5 * kSr) / static_cast<size_t>(r.block);
      std::vector<float> got;
      for (size_t blk = b0; blk < b1; ++blk)
        for (int j = 0; j < r.block; ++j) {
          const double p = r.pos[blk] - static_cast<double>(r.block - j + off);
          ref.push_back(cubic(p));
          got.push_back(r.L[blk * static_cast<size_t>(r.block) + static_cast<size_t>(j)]);
        }
      for (size_t i = 0; i < ref.size(); ++i) xy += ref[i] * got[i], yy += ref[i] * ref[i];
      const double g = xy / std::max(1e-12, yy);
      double err = 0, sig = 0;
      for (size_t i = 0; i < ref.size(); ++i) err += (got[i] - g * ref[i]) * (got[i] - g * ref[i]), sig += got[i] * static_cast<double>(got[i]);
      best = std::max(best, 10 * std::log10(sig / std::max(1e-20, err)));
    }
    std::snprintf(line, sizeof line, "\nplain play 1x with the defaults (instant start) against the file at the record's place: %.1f dB signal to difference\n", best);
    table += line;
    expect(best > 60, "plain play at 1x with the defaults is the file itself");
  }
  std::printf("%s", table.c_str());
  if (!out.empty()) {
    std::ofstream f(out / "numbers.txt");
    f << table;
  }
  return finish();
}
