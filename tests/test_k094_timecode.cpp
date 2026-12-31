// Gridline — K-94 step 1: core/Timecode, the one timecode module (rates, drop-frame labels, parsing, sample <->
// frame), checked at every rate Gridline offers:
//   TC-1 round trips: frame -> label -> frame and frame -> text -> parse -> frame, over 25 hours (every frame of the
//        first 11 minutes, and around every minute and every tenth minute after that);
//   TC-2 drop-frame: known labels (29.97 DF: frame 1800 = 00:01:00;02, 17982 = 00:10:00;00, 107892 = 01:00:00;00;
//        59.94 DF: 3600 = 00:01:00;04, 215784 = 01:00:00;00), the skipped labels do not parse, and consecutive frames
//        get consecutive labels (no number used twice, none skipped but the dropped ones) over 25 hours;
//   TC-3 the top bar's SMPTE display (MenuParity formatSongTime) and MIDI timecode (MidiSync mtcTimecode /
//        mtcFrameOf) hand core/Timecode the right rate and frame, over 25 hours of frames. Since V0 both sides use
//        core/Timecode, so this checks the wiring; TC-5 is the check against the code before the move;
//   TC-4 sample <-> frame: each frame's first sample maps back to it and the sample before it to the frame before,
//        at 44.1, 48, 96 and 192 kHz, up to 3 hours;
//   TC-5 K-94 V0 (the display and MTC moved onto core/Timecode): their output, hashed, equals the hash taken from the
//        code before the move: the top bar's SMPTE text at all 13 rates, MTC labels at its four rates, and
//        mtcFrameOf on every label a master could send (skipped drop-frame numbers and out-of-range fields too).
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <string>
#include "Check.h"
#include "../src/core/MenuParity.h"
#include "../src/core/MidiSync.h"
#include "../src/core/Song.h"
#include "../src/core/Timecode.h"

using namespace gl;
using gl::ops::formatSongTime;
using gl::ops::smpteRates;
using gl::ops::TimeFormat;

namespace {

std::string rateName(const tc::Rate& r) {
  char b[48];
  std::snprintf(b, sizeof b, "%lld/%lld%s", static_cast<long long>(r.num), static_cast<long long>(r.den), r.drop ? " DF" : "");
  return b;
}

// Frames to check over 25 hours: every frame of the first 11 minutes, then a window around every minute start.
template <class F>
void eachFrame(const tc::Rate& r, F&& f) {
  const int64_t fpsN = tc::nominalFps(r), perMin = fpsN * 60, end = static_cast<int64_t>(25.0 * 3600.0 * tc::fps(r));
  for (int64_t k = 0; k < 11 * perMin && k < end; ++k) f(k);
  for (int64_t m = 11 * perMin - perMin; m < end; m += perMin - tc::dropPerMinute(r))
    for (int64_t k = std::max<int64_t>(11 * perMin, m - 5); k < m + 6 && k < end; ++k) f(k);
}

void roundTrips() {
  for (const tc::Rate& r : tc::standardRates()) {
    int64_t bad = -1, badText = -1, n = 0;
    std::string seen;
    eachFrame(r, [&](int64_t k) {
      ++n;
      if (bad < 0 && tc::frameOf(r, tc::labelOf(r, k)) != k) bad = k;
      int64_t back = -1;
      if (badText < 0 && (!tc::parse(r, tc::format(r, k), back) || back != k)) badText = k, seen = tc::format(r, k);
    });
    char why[200];
    std::snprintf(why, sizeof why, "TC-1 %s: %lld frames round trip through their labels and their text (first bad: %lld, %lld '%s')",
                  rateName(r).c_str(), static_cast<long long>(n), static_cast<long long>(bad), static_cast<long long>(badText), seen.c_str());
    expect(bad < 0 && badText < 0, why);
  }
}

void label(const tc::Rate& r, int64_t frame, const char* want, const char* what) {
  const std::string got = tc::format(r, frame);
  expect(got == want, (std::string(what) + " (" + got + ")").c_str());
}

void dropFrame() {
  const tc::Rate df30{30000, 1001, true}, df60{60000, 1001, true};
  label(df30, 1800, "00:01:00;02", "TC-2 29.97 DF: frame 1800 is 00:01:00;02");
  label(df30, 1799, "00:00:59;29", "TC-2 29.97 DF: frame 1799 is 00:00:59;29");
  label(df30, 17982, "00:10:00;00", "TC-2 29.97 DF: frame 17982 is 00:10:00;00");
  label(df30, 107892, "01:00:00;00", "TC-2 29.97 DF: one hour is 107892 frames");
  label(df60, 3600, "00:01:00;04", "TC-2 59.94 DF: frame 3600 is 00:01:00;04");
  label(df60, 215784, "01:00:00;00", "TC-2 59.94 DF: one hour is 215784 frames");
  int64_t f = 0;
  expect(!tc::parse(df30, "00:01:00;00", f) && !tc::parse(df30, "00:01:00;01", f) && tc::parse(df30, "00:01:00;02", f) && f == 1800 &&
             tc::parse(df30, "00:10:00;00", f) && f == 17982,
         "TC-2 29.97 DF: the skipped labels ;00 and ;01 do not parse, except at every tenth minute");
  expect(!tc::parse(df60, "00:01:00;03", f) && tc::parse(df60, "00:01:00;04", f) && f == 3600,
         "TC-2 59.94 DF: the skipped labels ;00 to ;03 do not parse");
  expect(!tc::parse(df30, "00:61:00;00", f) && !tc::parse(df30, "00:00:00;30", f) && !tc::parse(df30, "1:2:3", f) &&
             !tc::parse(df30, "00:00:00;x0", f) && tc::parse(df30, "1:00:00.00", f) && f == 107892,
         "TC-2 malformed or out-of-range labels do not parse; '.' is taken before the frames");
  for (const tc::Rate& r : {df30, df60}) {
    // consecutive labels over 25 hours: each one frame on from the last, or the first kept number of a new minute
    const int fpsN = tc::nominalFps(r), dropN = tc::dropPerMinute(r);
    const int64_t end = static_cast<int64_t>(25.0 * 3600.0 * tc::fps(r));
    tc::Label prev = tc::labelOf(r, 0);
    int64_t bad = -1;
    for (int64_t k = 1; k < end && bad < 0; ++k) {
      const tc::Label l = tc::labelOf(r, k);
      tc::Label want = prev;
      if (++want.f == fpsN) {
        want.f = 0;
        if (++want.s == 60) {
          want.s = 0;
          if (++want.m == 60) want.m = 0, ++want.h;
          if (want.m % 10 != 0) want.f = dropN;  // the dropped numbers
        }
      }
      if (!(l == want)) bad = k;
      prev = l;
    }
    char why[160];
    std::snprintf(why, sizeof why, "TC-2 %s: 25 hours of consecutive labels, none repeated, none skipped but the dropped ones (first bad: %lld)",
                  rateName(r).c_str(), static_cast<long long>(bad));
    expect(bad < 0, why);
  }
}

void sameAsToday() {
  // the top bar's SMPTE display: a song at 120 BPM, the tick at the middle of each frame
  Song s;
  s.tempo = 120.0;
  const auto& rates = smpteRates();
  const auto& mine = tc::standardRates();
  expect(rates.size() == mine.size(), "TC-3 the same rates as the top bar's list");
  for (size_t i = 0; i < rates.size() && i < mine.size(); ++i) {
    const tc::Rate& r = mine[i];
    const bool sameRate = std::fabs(rates[i].fps - tc::fps(r)) < 1e-9 && rates[i].drop == r.drop;
    int64_t bad = -1, n = 0;
    std::string a, b;
    eachFrame(r, [&](int64_t k) {
      if (bad >= 0 || k % 3 != 0) return;  // (a third of them: the display builds a tempo map each call)
      ++n;
      const double sec = (static_cast<double>(k) + 0.5) / tc::fps(r);
      const double tick = sec * s.tempo / 60.0 * s.ppq;
      const std::string old = formatSongTime(s, tick, TimeFormat::Smpte, false, static_cast<int>(i));
      if (old != tc::format(r, k)) bad = k, a = old, b = tc::format(r, k);
    });
    char why[240];
    std::snprintf(why, sizeof why, "TC-3 %s (%s): the same labels as the top bar's display over 25 hours (%lld frames; first different: %lld '%s' / '%s')",
                  rates[i].name, rateName(r).c_str(), static_cast<long long>(n), static_cast<long long>(bad), a.c_str(), b.c_str());
    expect(sameRate && bad < 0, why);
  }
  // MIDI timecode: its four rates (it wraps at 24 hours)
  const struct {
    SyncOut out;
    tc::Rate r;
  } mtc[] = {{SyncOut::Mtc24, {24, 1, false}}, {SyncOut::Mtc25, {25, 1, false}}, {SyncOut::Mtc2997Drop, {30000, 1001, true}}, {SyncOut::Mtc30, {30, 1, false}}};
  for (const auto& m : mtc) {
    int64_t bad = -1, badBack = -1, n = 0;
    eachFrame(m.r, [&](int64_t k) {
      ++n;
      const Timecode old = mtcTimecode(m.out, k);
      const tc::Label l = tc::labelOf(m.r, k);
      if (bad < 0 && !(old.h == static_cast<int>(l.h % 24) && old.m == l.m && old.s == l.s && old.f == l.f)) bad = k;
      if (badBack < 0 && l.h < 24 && mtcFrameOf(m.out, old) != tc::frameOf(m.r, l)) badBack = k;
    });
    char why[200];
    std::snprintf(why, sizeof why, "TC-3 MIDI timecode %s: the same labels both ways over 25 hours (%lld frames; first different: %lld, back %lld)",
                  syncOutName(m.out), static_cast<long long>(n), static_cast<long long>(bad), static_cast<long long>(badBack));
    expect(bad < 0 && badBack < 0, why);
  }
}

void samples() {
  for (const tc::Rate& r : tc::standardRates())
    for (const int64_t sr : {44100, 48000, 96000, 192000}) {
      const int64_t end = static_cast<int64_t>(3.0 * 3600.0 * tc::fps(r));
      int64_t bad = -1;
      for (int64_t k = 1; k < end && bad < 0; k += (k < 5000 ? 1 : 997)) {
        const int64_t s0 = tc::sampleAtFrame(r, k, sr);
        if (tc::frameAtSample(r, s0, sr) != k || tc::frameAtSample(r, s0 - 1, sr) != k - 1) bad = k;
      }
      char why[160];
      std::snprintf(why, sizeof why, "TC-4 %s at %lld Hz: each frame starts on one exact sample, up to 3 hours (first bad: %lld)",
                    rateName(r).c_str(), static_cast<long long>(sr), static_cast<long long>(bad));
      expect(bad < 0, why);
    }
  const tc::Rate ntsc{30000, 1001, false};
  expect(tc::sampleAtFrame(ntsc, 30000, 48000) == 48048000 && tc::frameAtSample(ntsc, 48048000, 48000) == 30000,
         "TC-4 29.97 at 48 kHz: frame 30000 starts at sample 48048000 (1001 seconds)");
}

// FNV-1a, 64 bits.
struct Fnv {
  uint64_t h = 1469598103934665603ull;
  void add(const void* p, size_t n) {
    for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const unsigned char*>(p)[i]) * 1099511628211ull;
  }
  void add(int64_t v) { add(&v, sizeof v); }
  void add(const std::string& t) { add(t.data(), t.size() + 1); }
};

void pinnedOutput() {
  // The hashes taken before the move (commit 879d2c31d's MenuParity.cpp / MidiSync.cpp).
  const uint64_t wantDisplay = 0x30ce3be099b1bab6ull, wantMtc = 0x3fb4d9ee5afff720ull, wantBack = 0x90a215a5d2e3403aull;
  Song s;
  s.tempo = 120.0;
  Fnv display;
  for (size_t i = 0; i < tc::standardRates().size(); ++i) {
    const tc::Rate& r = tc::standardRates()[i];
    eachFrame(r, [&](int64_t k) {
      if (k % 3 != 0) return;
      const double sec = (static_cast<double>(k) + 0.5) / tc::fps(r);
      display.add(formatSongTime(s, sec * s.tempo / 60.0 * s.ppq, TimeFormat::Smpte, false, static_cast<int>(i)));
    });
  }
  Fnv mtc, back;
  for (int o = 0; o < static_cast<int>(SyncOut::Count); ++o) {
    const SyncOut out = static_cast<SyncOut>(o);
    eachFrame(tc::Rate{30, 1, false}, [&](int64_t k) {
      const Timecode t = mtcTimecode(out, k - 3);  // (from -3: negative frames too)
      mtc.add(int64_t{t.h}), mtc.add(int64_t{t.m}), mtc.add(int64_t{t.s}), mtc.add(int64_t{t.f});
    });
    for (int h = 0; h < 26; h += 5)
      for (int m = 0; m < 62; ++m)
        for (int sec = 0; sec < 61; sec += 3)
          for (int f = 0; f < 32; ++f) back.add(mtcFrameOf(out, Timecode{h, m, sec, f}));
  }
  if (std::getenv("GRIDLINE_TC5_PRINT"))
    std::printf("# TC-5 display 0x%llx mtc 0x%llx back 0x%llx\n", static_cast<unsigned long long>(display.h),
                static_cast<unsigned long long>(mtc.h), static_cast<unsigned long long>(back.h));
  expect(display.h == wantDisplay, "TC-5 the top bar's SMPTE text at all 13 rates is byte-identical to before the move");
  expect(mtc.h == wantMtc, "TC-5 MTC labels at every sync mode are identical to before the move (negative frames too)");
  expect(back.h == wantBack, "TC-5 mtcFrameOf on every label a master could send is identical to before the move");
}

}  // namespace

int main() {
  roundTrips();
  dropFrame();
  sameAsToday();
  samples();
  pinnedOutput();
  return finish();
}
