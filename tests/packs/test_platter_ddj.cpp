// Gridline: "platter" pack tests: a Pioneer DDJ-200 jog wheel through Platter's own DDJ-200
// profile (its real mapping, the controller hub, the deck's jog path), with the wheel's messages
// arriving as a USB MIDI driver hands them over (one report per millisecond, or bunched).
//
// Test mode: a touch and one turn of the wheel (128 ticks) on a stopped deck moves the record one
// turn times the deck's jog sensitivity and it stays there; the side of the wheel nudges a
// playing record faster and it comes back to its speed.
//
// c080-mixxx-jog: the jog runs code ported from Mixxx 2.4.2 (platter_mixxx_scratch.h); a baby
// scratch on a stopped deck is checked against Mixxx's own engine code with the DDJ-200 mapping,
// run on the same messages at the same callback size (reference numbers below).
//
// Export mode (scratch tooling): GL_DDJ_STREAMS=<dir of streams> GL_DDJ_TRACK=<wav> GL_DDJ_OUT=<dir>
//   [GL_DDJ_TAG=now] [GL_DDJ_BLOCK=256] [GL_DDJ_SENS=<jog sensitivity, default the deck's>]
//   [GL_DDJ_START=<the motor's start time in s, default 0: Mixxx starts a deck at its speed at once>]
// writes <out>/<stream>_<tag>.f32 (stereo float, 44.1 kHz) and <stream>_<tag>.pos.csv (per callback: ms at
// its end, the deck's read place in frames, its speed). A stream file holds what reaches the
// host: "play <0|1>", "dur <ms>", then "<arrive ms> <status> <d1> <d2>" (hex bytes) per message.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iterator>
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
#ifdef _WIN32
namespace {
[[maybe_unused]] int setenv(const char* n, const char* v, int) { return _putenv_s(n, v); }
[[maybe_unused]] int unsetenv(const char* n) { return _putenv_s(n, ""); }
}  // namespace
#endif

using namespace gl;
namespace pl = gl::packs::platter;
namespace fs = std::filesystem;

namespace {

constexpr double kSr = 44100;
constexpr double kPi = 3.14159265358979323846;

int64_t gNs = 0;
int64_t fakeNow() { return gNs; }
int64_t nsOfMs(double ms) { return 1000000000LL + static_cast<int64_t>(std::llround(ms * 1e6)); }

struct Msg {
  double ms;
  unsigned s, a, b;
};
struct Stream {
  int play = 0;
  double durMs = 3000;
  std::vector<Msg> msgs;
};

bool readStream(const std::string& path, Stream& st) {
  FILE* f = std::fopen(path.c_str(), "r");
  if (!f) return false;
  char line[256];
  while (std::fgets(line, sizeof line, f)) {
    Msg m{};
    int d = 0;
    if (std::sscanf(line, "play %d", &st.play) == 1) continue;
    if (std::sscanf(line, "dur %lf", &st.durMs) == 1) continue;
    if (std::sscanf(line, "ticks %d", &d) == 1 || std::sscanf(line, "hold %d", &d) == 1) continue;
    if (std::sscanf(line, "%lf %x %x %x", &m.ms, &m.s, &m.a, &m.b) == 4) st.msgs.push_back(m);
  }
  std::fclose(f);
  return true;
}

double envNum(const char* k, double d) {
  const char* v = std::getenv(k);
  return v && *v ? std::atof(v) : d;
}

// The deck with the track cued at 10 s, the DDJ-200 profile on deck A, the messages pushed into the
// controller hub at their arrival times (stamped then), audio callbacks of B frames.
struct Pos {
  double ms, pos, speed;
  int key;
  double beat;
};
std::vector<Pos> gPos;  // the deck's place after each callback (live view)
double gTrackBpm = 120;
std::vector<float> render(const std::string& track, const Stream& st, int B, double sens, double startTime = -1) {
  gPos.clear();
  SamplePtr src = sampleCache().get(track);
  pl::Model m;
  // (GL_DDJ_ANALYSE=1: the track's own analysed grid, as the app makes it; else a flat 120 BPM grid)
  gl::packs::seltmann::Analysis an = gl::packs::seltmann::flatGrid(*src, 120);
  if (envNum("GL_DDJ_ANALYSE", 0) > 0) gl::packs::seltmann::analyse(*src, an);
  pl::DeckModel dm = pl::deckModel(*src, an, true);
  dm.cue = std::floor(envNum("GL_DDJ_CUE", 10.0) * kSr);
  gTrackBpm = dm.grid.bpm;
  pl::loadTrack(m, 0, track, dm);
  m.map = pl::profileMapping("ddj200", 0);
  PluginState ps = defaultPluginState(pl::kType);
  // (GL_DDJ_SYNC / GL_DDJ_KEY = 1: the deck's sync / key lock on; GL_DDJ_TEMPO: the project's tempo,
  // or GL_DDJ_TEMPOX: that many times the track's own)
  ps.params[pl::PSync] = static_cast<float>(envNum("GL_DDJ_SYNC", 0));
  ps.params[pl::PKeyLock] = static_cast<float>(envNum("GL_DDJ_KEY", 0));
  if (sens > 0) ps.params[static_cast<size_t>(pl::deckParam(0, pl::DJog))] = static_cast<float>(sens);
  if (startTime >= 0) ps.params[static_cast<size_t>(pl::deckParam(0, pl::DStartTime))] = static_cast<float>(startTime);
  ps.data = pl::formatData(track, m);
  ChannelAux aux;
  packs::prepareAux(ps, aux);
  auto g = createGenerator(pl::kType);
  g->prepareHost(ps, kSr);  // (the key lock voices, as the program build makes them)
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = envNum("GL_DDJ_TEMPOX", 0) > 0 ? envNum("GL_DDJ_TEMPOX", 1) * gTrackBpm : envNum("GL_DDJ_TEMPO", 120);
  ctx.ppq = 96;
  ctx.playing = envNum("GL_DDJ_TRANSPORT", 0) > 0;  // (the project plays: sync's phase lock follows it)
  ctx.offline = false;
  pl::hub::setClock(fakeNow);
  pl::hub::setTapped(true);
  std::vector<float> out;
  std::vector<float> bl(static_cast<size_t>(B)), br(static_cast<size_t>(B));
  size_t next = 0;
  bool played = st.play == 0;
  const auto total = static_cast<int64_t>(st.durMs * 1e-3 * kSr);
  for (int64_t s = 0; s < total; s += B) {
    const double wall = static_cast<double>(s) / kSr * 1000.0;
    if (!played) {
      gNs = nsOfMs(wall);
      pl::Cmd k;
      k.kind = pl::CmdButton, k.a = pl::CtlPlay, k.v = 1;
      pl::command(g.get(), k);
      k.v = 0;
      pl::command(g.get(), k);
      played = true;
    }
    for (; next < st.msgs.size() && st.msgs[next].ms <= wall; ++next) {
      const Msg& e = st.msgs[next];
      gNs = nsOfMs(e.ms);
      pl::hub::push(0, static_cast<uint8_t>(e.s), static_cast<uint8_t>(e.a), static_cast<uint8_t>(e.b));
    }
    gNs = nsOfMs(wall);
    std::fill(bl.begin(), bl.end(), 0.f);
    std::fill(br.begin(), br.end(), 0.f);
    ctx.tick = static_cast<double>(s) / kSr * ctx.tempo / 60.0 * ctx.ppq;
    ctx.jumped = s == 0;
    g->process(ps, aux, ctx, bl.data(), br.data(), B);
    for (int i = 0; i < B; ++i) out.push_back(bl[static_cast<size_t>(i)]), out.push_back(br[static_cast<size_t>(i)]);
    pl::LiveView lv;
    if (pl::liveView(g.get(), 0, lv)) gPos.push_back({static_cast<double>(s + B) / kSr * 1000.0, lv.pos, lv.speed, lv.keylockActive ? 1 : 0, lv.beat});
  }
  pl::hub::setTapped(false);
  pl::hub::setClock(nullptr);
  return out;
}

// The read place (frames, unwrapped) per sample of a render of the place track (L sin, R cos of
// the place, 8192 frames a turn).
std::vector<double> places(const std::vector<float>& x) {
  std::vector<double> p(x.size() / 2);
  double last = 0;
  for (size_t i = 0; i < p.size(); ++i) {
    double f = std::atan2(x[2 * i], x[2 * i + 1]) / (2 * kPi) * 8192.0;
    f += 8192.0 * std::round((last - f) / 8192.0);
    p[i] = last = f;
  }
  return p;
}

// A stream: touch at 500 ms, `ticks` ticks (one report a ms, `perMs` ticks each) on CC `cc`, release.
Stream wheel(int play, unsigned cc, int ticks, int everyMs, bool touch, double durMs) {
  Stream st;
  st.play = play, st.durMs = durMs;
  if (touch) st.msgs.push_back({500.1, 0x90, 0x36, 0x7F});
  const int dir = ticks < 0 ? -1 : 1;
  double t = 500.1;
  for (int k = 0; k < std::abs(ticks); ++k) {
    t += everyMs;
    st.msgs.push_back({t, 0xB0, cc, static_cast<unsigned>(64 + dir)});
  }
  if (touch) st.msgs.push_back({t + 0.5, 0x90, 0x36, 0x00});
  return st;
}

// The oracle check's stream: a stopped deck, a touch at 100.3 ms, three baby scratch strokes of
// 16 ticks out and back in 2 x 40 ms (a report a millisecond from 105.6 ms), a release at 400.6 ms.
Stream oracleStream() {
  Stream st;
  st.play = 0, st.durMs = 900;
  st.msgs.push_back({100.3, 0x90, 0x36, 0x7F});
  int sent = 0;
  for (int k = 0; k < 240; ++k) {
    const int u = k % 80;
    const int want = u < 40 ? 16 * u / 40 : 16 * (80 - u) / 40;
    if (want != sent) st.msgs.push_back({105.6 + k, 0xB0, 0x22, static_cast<unsigned>(64 + want - sent)}), sent = want;
  }
  st.msgs.push_back({400.6, 0x90, 0x36, 0x00});
  return st;
}
// The record's read place (frames, as heard: decoded from the place track) at the end of each
// 1024-frame callback of oracleStream(), from the place before the touch, played by Mixxx 2.4.2's
// own scratch code (ControllerScriptInterfaceLegacy, RateControl, EngineBufferScaleLinear,
// ReadAheadManager and the DDJ-200 script, built outside Gridline with the messages at their
// arrival times and the 1 ms timer run from the touch).
constexpr double kOraclePlace1024[] = {
    0.00,    0.00,    0.00,    0.00,    0.00,    291.75,  2331.49, 4925.44, 4679.12, 4035.08, 5593.68, 6000.90, 4334.42,
    4427.79, 5958.60, 5381.51, 2863.26, 1478.83, 955.37,  777.03,  719.35,  701.49,  695.79,  693.97,  693.40,  693.22,
    693.21,  693.21,  693.21,  693.21,  693.21,  693.21,  693.21,  693.21,  693.21,  693.21,  693.21,  693.21,  693.21,
};

}  // namespace

int main() {
  const char* dir = std::getenv("GL_DDJ_STREAMS");
  const char* outDir = std::getenv("GL_DDJ_OUT");
  const char* trk = std::getenv("GL_DDJ_TRACK");
  if (dir && outDir && trk) {
    const char* tagE = std::getenv("GL_DDJ_TAG");
    const std::string tag = tagE ? tagE : "now";
    const int B = static_cast<int>(envNum("GL_DDJ_BLOCK", 256));
    const double sens = envNum("GL_DDJ_SENS", -1);
    // (Mixxx starts a deck at its speed at once: the motor's start time 0 unless asked)
    const double startTime = envNum("GL_DDJ_START", 0);
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(dir))
      if (e.path().extension() == ".txt") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (const auto& p : files) {
      Stream st;
      if (!readStream(p.string(), st)) continue;
      const auto out = render(trk, st, B, sens, startTime);
      const std::string o = std::string(outDir) + "/" + p.stem().string() + "_" + tag + ".f32";
      if (FILE* f = std::fopen(o.c_str(), "wb")) {
        std::fwrite(out.data(), sizeof(float), out.size(), f);
        std::fclose(f);
      }
      if (FILE* f = std::fopen((std::string(outDir) + "/" + p.stem().string() + "_" + tag + ".pos.csv").c_str(), "w")) {
        std::fprintf(f, "ms,pos,speed,key,beat\n");
        for (const Pos& q : gPos) std::fprintf(f, "%.3f,%.4f,%.6f,%d,%.5f\n", q.ms, q.pos, q.speed, q.key, q.beat);
        std::fclose(f);
      }
      std::printf("%s: %zu messages\n", p.stem().string().c_str(), st.msgs.size());
    }
    return 0;
  }

  // ---- test mode
  const fs::path tmp = fs::temp_directory_path() / "gl_platter_ddj_test";
  std::error_code ec;
  fs::create_directories(tmp, ec);
  const std::string track = (tmp / "place.wav").string();
  {
    const auto n = static_cast<size_t>(30 * kSr);
    AudioBuffer b(2, n);
    for (size_t i = 0; i < n; ++i) {
      const double ph = 2 * kPi * static_cast<double>(i) / 8192.0;
      b.data[i] = static_cast<float>(0.5 * std::sin(ph));
      b.data[n + i] = static_cast<float>(0.5 * std::cos(ph));
    }
    writeWav(track, b, static_cast<int>(kSr), 24);
  }
  const double turn = pl::kSecondsPerRev * kSr;  // frames of record a turn
  {  // one wheel turn on a stopped deck, 128 ticks over about 1.8 s
    render(track, wheel(0, 0x22, 128, 14, true, 3500), 256, -1);
    expect(gPos.size() > 100, "DDJ-200: the deck reports its place");
    if (gPos.size() <= 100) return finish();
    const double moved = gPos.back().pos - gPos[gPos.size() / 8].pos;
    std::printf("stopped deck, one wheel turn: %.0f frames (one record turn %.0f)\n", moved, turn);
    expect(std::fabs(moved - pl::kJogSensDefault * turn) < 0.02 * turn, "DDJ-200: a wheel turn moves the record a turn x the jog sensitivity");
    const double still = std::fabs(gPos.back().pos - gPos[gPos.size() - 40].pos);
    expect(still < 2.0, "DDJ-200: the record stays where the hand left it");
  }
  {  // the side of the wheel on a playing deck: faster while it turns, its own speed after
    const auto x = places(render(track, wheel(1, 0x21, 64, 15, false, 3500), 256, -1));
    auto speed = [&](double a, double b) {
      return (x[static_cast<size_t>(b * kSr)] - x[static_cast<size_t>(a * kSr)]) / ((b - a) * kSr);
    };
    const double during = speed(0.7, 1.4), after = speed(2.6, 3.4);
    std::printf("side nudge: %.4f x while it turns, %.4f x after\n", during, after);
    expect(during > 1.005, "DDJ-200: the side of the wheel nudges a playing record faster");
    expect(std::fabs(after - 1.0) < 1e-3, "DDJ-200: the record is back at its speed after a nudge");
  }
  {  // c080-mixxx-jog: the ported jog against Mixxx's own code on the same messages (sensitivity 1)
    const auto x = places(render(track, oracleStream(), 1024, 1.0));
    const size_t n = std::size(kOraclePlace1024);
    double worst = 0;
    if (x.size() >= n * 1024) {
      // (a stopped record is silent: from the first callback after the touch until it rests (it
      // has come within 0.2 frames of its rest by callback 25), on the place track's 8192-frame
      // turn; the track is cued at 441000)
      for (size_t i = 5; i < 26; ++i) {
        double d = x[(i + 1) * 1024 - 1] - (441000.0 + kOraclePlace1024[i]);
        d -= 8192.0 * std::round(d / 8192.0);
        worst = std::max(worst, std::fabs(d));
      }
    }
    std::printf("Mixxx reference, baby scratch at 1024: largest difference %.3f frames over 21 callbacks\n", worst);
    expect(x.size() >= n * 1024 && worst < 1.0, "DDJ-200: the jog plays a baby scratch as Mixxx 2.4.2 does (within a frame at every callback)");
  }
  {  // cue spam: quick taps of CUE on a stopped deck at its cue each play from the cue itself, with
     // sync on as well (c080: sync moved each start up to half a beat off the cue)
    for (const int sync : {0, 1}) {
      setenv("GL_DDJ_SYNC", sync ? "1" : "0", 1);
      setenv("GL_DDJ_TRANSPORT", "1", 1);
      setenv("GL_DDJ_TEMPO", "123", 1);
      Stream st;
      st.play = 0, st.durMs = 1600;
      for (int k = 0; k < 8; ++k) {
        st.msgs.push_back({500.0 + 120 * k, 0x90, 0x0C, 0x7F});
        st.msgs.push_back({560.0 + 120 * k, 0x90, 0x0C, 0x00});
      }
      render(track, st, 512, -1);
      unsetenv("GL_DDJ_SYNC"), unsetenv("GL_DDJ_TRANSPORT"), unsetenv("GL_DDJ_TEMPO");
      int starts = 0;
      double worst = 0;
      for (size_t i = 1; i < gPos.size(); ++i)
        if (gPos[i - 1].speed < 0.5 && gPos[i].speed > 0.5) {
          ++starts;
          // (one block of 512 frames played at most since the cue, at the deck's speed)
          worst = std::max(worst, std::fabs(gPos[i].pos - 441000.0 - 512.0 * gPos[i].speed));
        }
      std::printf("cue spam, sync %d: %d starts, farthest %.1f frames from the cue\n", sync, starts, worst);
      expect(starts == 8 && worst < 600, sync ? "DDJ-200: spamming CUE with sync on plays from the cue every tap"
                                              : "DDJ-200: spamming CUE plays from the cue every tap");
    }
  }
  fs::remove_all(tmp, ec);
  return finish();
}
