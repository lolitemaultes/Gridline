// Gridline: "platter" pack tests (c080-tempo): the deck's tempo fader, as a DJ controller's TEMPO
// slider works in DJ software. A Pioneer DDJ-200's slider (through Platter's own DDJ-200 profile and
// the controller hub) plays slowest at its top and fastest at its bottom; the ranges are +-6, 10,
// 16 % and wide (+-100 %), 10 % for a new deck; the deck's tempo is the track's BPM times
// 1 + fader x range; a project saved before the ranges keeps its old range (and so its tempo).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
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

int64_t gNs = 0;
int64_t fakeNow() { return gNs; }
int64_t nsOfSec(double s) { return 1000000000LL + static_cast<int64_t>(std::llround(s * 1e9)); }

struct Result {
  pl::LiveView lv;
  bool finite = true;
  double peak = 0;
};

// Deck A with a 120 BPM track and the DDJ-200 profile; `slider` >= 0 moves the TEMPO slider there
// (14 bits) before play; then 1.5 s of play. `edit` changes the state first.
template <class Edit>
Result playDeck(const std::string& track, int slider, Edit edit) {
  SamplePtr src = sampleCache().get(track);
  pl::Model m;
  pl::DeckModel dm = pl::deckModel(*src, gl::packs::seltmann::flatGrid(*src, 120), true);
  dm.cue = 0;
  pl::loadTrack(m, 0, track, dm);
  m.map = pl::profileMapping("ddj200", 0);
  PluginState ps = defaultPluginState(pl::kType);
  ps.params[pl::PSync] = 0;
  ps.params[pl::PKeyLock] = 0;
  ps.params[pl::PStartTime] = 0;
  edit(ps);
  ps.data = pl::formatData(track, m);
  ChannelAux aux;
  packs::prepareAux(ps, aux);
  auto g = createGenerator(pl::kType);
  g->prepareHost(ps, kSr);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  ctx.ppq = 96;
  ctx.offline = false;
  pl::hub::setClock(fakeNow);
  pl::hub::setTapped(true);
  const int B = 256;
  std::vector<float> bl(B), br(B);
  Result r;
  const auto total = static_cast<int64_t>(1.5 * kSr);
  for (int64_t s = 0; s < total; s += B) {
    gNs = nsOfSec(static_cast<double>(s) / kSr);
    if (s == 0 && slider >= 0) {  // the slider's place: MSB then LSB (CC 0x00 / 0x20 on channel 1)
      pl::hub::push(0, 0xB0, 0x00, static_cast<uint8_t>((slider >> 7) & 0x7F));
      pl::hub::push(0, 0xB0, 0x20, static_cast<uint8_t>(slider & 0x7F));
    }
    if (s == 8 * B) {
      pl::Cmd k;
      k.kind = pl::CmdButton, k.a = pl::CtlPlay, k.v = 1;
      pl::command(g.get(), k);
      k.v = 0;
      pl::command(g.get(), k);
    }
    std::fill(bl.begin(), bl.end(), 0.f);
    std::fill(br.begin(), br.end(), 0.f);
    ctx.tick = static_cast<double>(s) / kSr * ctx.tempo / 60.0 * ctx.ppq;
    ctx.jumped = s == 0;
    g->process(ps, aux, ctx, bl.data(), br.data(), B);
    for (int i = 0; i < B; ++i) {
      const float x = bl[static_cast<size_t>(i)], y = br[static_cast<size_t>(i)];
      if (!std::isfinite(x) || !std::isfinite(y)) r.finite = false;
      r.peak = std::max(r.peak, static_cast<double>(std::max(std::fabs(x), std::fabs(y))));
    }
  }
  pl::liveView(g.get(), 0, r.lv);
  pl::hub::setTapped(false);
  pl::hub::setClock(nullptr);
  return r;
}

void testCatalogue() {
  const PluginInfo* info = findPlugin(pl::kType);
  expect(info != nullptr, "platter in the catalogue");
  if (!info) return;
  const ParamDesc& fa = info->params[pl::PPitch];
  const ParamDesc& ra = info->params[pl::PTempoRangeA];
  const ParamDesc& rb = info->params[static_cast<size_t>(pl::deckParam(1, pl::DTempoRange))];
  expect(fa.name == "A tempo fader" && fa.min == -1 && fa.max == 1 && fa.def == 0, "the deck's fader is a tempo fader (-1..1, centred)");
  expect(info->params[static_cast<size_t>(pl::deckParam(1, pl::DPitch))].name == "B tempo fader", "deck B's fader is a tempo fader");
  expect(ra.name == "A tempo range" && rb.name == "B tempo range" && pl::deckParam(1, pl::DTempoRange) == pl::PTempoRangeB,
         "tempo range per deck (ids after the lanes)");
  expect(ra.def == pl::Tr10 && rb.def == pl::Tr10, "a new deck's tempo range is 10 %, as DJ software starts");
  expect(ra.choices.size() == pl::TrCount && ra.choices[pl::Tr6] == "6%" && ra.choices[pl::TrWide] == "Wide", "the ranges: 6, 10, 16 % and wide");
  int d = -1;
  expect(pl::deckOfParam(pl::PTempoRangeA, d) == 0 && d == pl::DTempoRange && pl::deckOfParam(pl::PTempoRangeB, d) == 1, "tempo range ids map to their deck");
  expect(!pl::perfParam(pl::PTempoRangeA) && !pl::stateParam(pl::PTempoRangeB), "the tempo range is no performance lane");
  expect(pl::PPitch == 7 && pl::PPitchRange == 8 && pl::PTempoRangeA == 74, "saved parameter ids unchanged");
  expect(std::string(pl::controlInfo(pl::CtlPitch).id) == "pitch" && std::string(pl::controlInfo(pl::CtlPitch).name) == "Tempo fader",
         "the controller's tempo fader (its stable id kept)");
  // the DDJ-200's TEMPO slider is bound to CC 0x00 / 0x20 (14 bits) on each deck's channel
  const pl::Mapping m = pl::profileMapping("ddj200", 0);
  bool bound = false;
  for (const auto& b : m.bindings)
    if (b.control == pl::CtlPitch && b.kind == pl::MkCC14 && b.channel == 0 && b.num == 0x00 && b.lsb == 0x20 && !b.invert) bound = true;
  expect(bound, "DDJ-200: TEMPO slider on CC 0x00 / 0x20, not inverted (0 = top = slowest)");
}

void testRanges() {
  expect(std::fabs(pl::tempoRangeOf(pl::Tr6, 0) - 0.06) < 1e-12 && std::fabs(pl::tempoRangeOf(pl::Tr10, 0) - 0.10) < 1e-12 &&
             std::fabs(pl::tempoRangeOf(pl::Tr16, 0) - 0.16) < 1e-12 && std::fabs(pl::tempoRangeOf(pl::TrWide, 0) - 1.0) < 1e-12,
         "tempo ranges: 6, 10, 16, 100 %");
  expect(std::fabs(pl::tempoRangeOf(pl::TrOld, pl::Range8) - 0.08) < 1e-12 && std::fabs(pl::tempoRangeOf(pl::TrOld, pl::Range50) - 0.5) < 1e-12,
         "old range: the project's 4 / 8 / 16 / 50 %");
  expect(pl::nextTempoRange(pl::Tr6, 0) == pl::Tr10 && pl::nextTempoRange(pl::Tr10, 0) == pl::Tr16 && pl::nextTempoRange(pl::Tr16, 0) == pl::TrWide &&
             pl::nextTempoRange(pl::TrWide, 0) == pl::Tr6,
         "the range button steps 6 -> 10 -> 16 -> wide -> 6, as a DDJ-200 does");
  expect(pl::nextTempoRange(pl::TrOld, pl::Range4) == pl::Tr6 && pl::nextTempoRange(pl::TrOld, pl::Range8) == pl::Tr10 &&
             pl::nextTempoRange(pl::TrOld, pl::Range16) == pl::TrWide && pl::nextTempoRange(pl::TrOld, pl::Range50) == pl::TrWide,
         "an old range steps on to the next wider one");
  expect(std::string(pl::tempoRangeLabel(pl::Tr10, 0)) == "\xC2\xB1" "10%" && std::string(pl::tempoRangeLabel(pl::TrWide, 0)) == "WIDE" &&
             std::string(pl::tempoRangeLabel(pl::TrOld, pl::Range8)) == "\xC2\xB1" "8%",
         "range labels");
  expect(std::fabs(pl::tempoFactorOf(0.5, 0.10) - 1.05) < 1e-12 && pl::tempoFactorOf(-1, 1.0) == 0.0 && pl::tempoFactorOf(-1, 2.0) == 0.0,
         "speed = 1 + fader x range, never below 0");
}

// The project tempo a deck shows (its BPM readout and the speed it plays at) for a fader place.
void testDirectionAndBpm(const std::string& track) {
  const Result top = playDeck(track, 0, [](PluginState&) {});
  const Result mid = playDeck(track, 8192, [](PluginState&) {});
  const Result bot = playDeck(track, 16383, [](PluginState&) {});
  std::printf("# DDJ-200 TEMPO slider, 10 %%: top %.2f BPM (x%.4f), centre %.2f, bottom %.2f BPM (x%.4f)\n", top.lv.tempo, top.lv.speed, mid.lv.tempo,
              bot.lv.tempo, bot.lv.speed);
  expect(std::fabs(top.lv.tempo - 108.0) < 0.05 && std::fabs(top.lv.speed - 0.90) < 2e-3, "DDJ-200 slider at the top: -10 % (slowest), 108 BPM");
  expect(std::fabs(bot.lv.tempo - 132.0) < 0.05 && std::fabs(bot.lv.speed - 1.10) < 2e-3, "DDJ-200 slider at the bottom: +10 % (fastest), 132 BPM");
  expect(std::fabs(mid.lv.tempo - 120.0) < 0.05, "DDJ-200 slider in the centre: the track's own 120 BPM");
  // the ranges on the editor's fader (+0.5 of each range)
  for (int r : {static_cast<int>(pl::Tr6), static_cast<int>(pl::Tr16), static_cast<int>(pl::TrWide)}) {
    const Result x = playDeck(track, -1, [r](PluginState& s) {
      s.params[pl::PTempoRangeA] = static_cast<float>(r);
      s.params[pl::PPitch] = 0.5f;
    });
    const double want = 120.0 * (1.0 + 0.5 * pl::tempoRangeOf(r, 0));
    std::printf("# range %d, fader +0.5: %.2f BPM (want %.2f)\n", r, x.lv.tempo, want);
    expect(std::fabs(x.lv.tempo - want) < 0.05 && x.finite, "the deck's BPM is the track's x (1 + fader x range)");
  }
  // wide at the top: the record stands still, quietly (key lock on and off)
  for (int lock = 0; lock < 2; ++lock) {
    const Result w = playDeck(track, 0, [lock](PluginState& s) {
      s.params[pl::PTempoRangeA] = pl::TrWide;
      s.params[pl::PKeyLock] = static_cast<float>(lock);
    });
    expect(w.finite && w.lv.speed < 1e-3 && w.peak <= 1.0, lock ? "wide, -100 %, key lock on: stands still, finite" : "wide, -100 %: stands still, finite");
  }
}

// A project saved before the tempo ranges (74 parameters) keeps its old range: same tempo.
void testOldProject(const std::string& track) {
  PluginState old = defaultPluginState(pl::kType);
  old.params.resize(74);
  old.params[pl::PPitchRange] = pl::Range16;
  old.params[pl::PPitch] = 0.5f;  // +8 % then
  old.params[static_cast<size_t>(pl::deckParam(1, pl::DPitchRange))] = pl::Range4;
  normalizePluginState(old);
  expect(old.params.size() == static_cast<size_t>(pl::PCount), "an old state is padded to the new parameters");
  expect(old.params[pl::PTempoRangeA] == pl::TrOld && old.params[pl::PTempoRangeB] == pl::TrOld, "an old project's decks keep their old range");
  expect(old.params[pl::PPitchRange] == pl::Range16 && old.params[pl::PPitch] == 0.5f, "its fader and range values are unchanged");
  const PluginState fresh = defaultPluginState(pl::kType);
  expect(fresh.params[pl::PTempoRangeA] == pl::Tr10, "a new deck starts at 10 %");
  PluginState short1 = old;  // (a full state, normalized again: unchanged)
  normalizePluginState(short1);
  expect(short1.params == old.params, "normalizing twice changes nothing");
  const Result r = playDeck(track, -1, [&](PluginState& s) {
    const float sync = s.params[pl::PSync], lock = s.params[pl::PKeyLock], st = s.params[pl::PStartTime];
    s.params = old.params;
    s.params[pl::PSync] = sync, s.params[pl::PKeyLock] = lock, s.params[pl::PStartTime] = st;
  });
  std::printf("# old project, 16 %% range, fader +0.5: %.2f BPM\n", r.lv.tempo);
  expect(std::fabs(r.lv.tempo - 129.6) < 0.05, "an old project plays at the tempo it had (+8 %)");
}

}  // namespace

int main() {
  const fs::path tmp = fs::temp_directory_path() / "gl_platter_tempo_test";
  std::error_code ec;
  fs::create_directories(tmp, ec);
  const std::string track = (tmp / "tone.wav").string();
  {
    const auto n = static_cast<size_t>(20 * kSr);
    AudioBuffer b(2, n);
    for (size_t i = 0; i < n; ++i) {
      const float x = static_cast<float>(0.4 * std::sin(2 * kPi * 220.0 * static_cast<double>(i) / kSr));
      b.data[i] = x;
      b.data[n + i] = x;
    }
    writeWav(track, b, static_cast<int>(kSr), 24);
  }
  testCatalogue();
  testRanges();
  testDirectionAndBpm(track);
  testOldProject(track);
  fs::remove_all(tmp, ec);
  return finish();
}
