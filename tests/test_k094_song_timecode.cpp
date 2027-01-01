// K-94 V6: a song with its own timecode, in the top bar and in MIDI timecode. Out: the labels count from the song's start
// timecode at the song's frame rate, whatever kind was chosen; in: a master there finds the song's start. A song without one
// sends today's bytes. The whole way through the engine too.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/core/HeldFeatures.h"
#include "../src/core/Arrangements.h"
#include "../src/core/Automation.h"
#include "../src/core/MenuParity.h"
#include "../src/core/MidiSync.h"
#include "../src/core/Song.h"
#include "../src/core/Timecode.h"
#include "../src/engine/AudioEngine.h"
#include "../src/engine/Program.h"
#include "Check.h"

using namespace gl;
static void check(bool ok, const std::string& name) { expect(ok, name.c_str()); }
static constexpr double kRate = 48000;

static Song timed(const tc::Rate& r, const char* start) {
  Song s = makeEmptySong();
  s.tempo = 120;
  s.timecode.set = true, s.timecode.rate = r;
  expect(tc::parse(r, start, s.timecode.startFrame), start);
  return s;
}

using Bytes = std::vector<std::vector<uint8_t>>;
struct Sent {
  Bytes msg;
  std::vector<int64_t> at;
};
static void take(MidiEventRing& ring, Sent& out) {
  MidiOutEvent e;
  while (ring.pop(e)) out.msg.emplace_back(e.data, e.data + e.size), out.at.push_back(e.sample);
}
// `seconds` from song second `from`.
static Sent send(SyncOut mode, const MtcSong& song, double from, double seconds) {
  MidiEventRing ring;
  MidiClockOut gen;
  gen.out = &ring;
  gen.setMode(mode), gen.setSong(song), gen.setSampleRate(kRate);
  gen.start(0, from, 0);
  Sent out;
  const int block = 480;
  for (int64_t at = 0; at < static_cast<int64_t>(seconds * kRate); at += block) {
    gen.segment(0, 0, from + at / kRate, from + (at + block) / kRate, at, block, [](double) { return 0.0; });
    take(ring, out);
  }
  return out;
}
static std::string full(const Sent& s) {
  char b[32] = "";
  if (!s.msg.empty() && s.msg[0].size() == 10) std::snprintf(b, sizeof b, "%02d:%02d:%02d:%02d/%d", s.msg[0][5] & 0x1F, s.msg[0][6], s.msg[0][7], s.msg[0][8], s.msg[0][5] >> 5);
  return b;
}
static MtcReceiver hear(const Sent& s) {
  MtcReceiver rx;
  for (size_t i = 0; i < s.msg.size(); ++i) rx.message(s.msg[i].data(), s.msg[i].size(), static_cast<double>(s.at[i]) / kRate);
  return rx;
}

int main() {
  held::offerVideoForDevelopment();  // held back from 0.8.0 (core/HeldFeatures.h): this test checks it
  const tc::Rate r24{24, 1, false}, r23{24000, 1001, false}, r25{25, 1, false}, r2997d{30000, 1001, true}, r2997{30000, 1001, false}, r50{50, 1, false}, r60{60, 1, false},
      r5994d{60000, 1001, true}, r120{120, 1, false};
  // ---- the kind sent ----
  const auto kind = [](const tc::Rate& r) {
    Song s = makeEmptySong();
    s.timecode.set = true, s.timecode.rate = r;
    return mtcSong(s);
  };
  expect(!mtcSong(makeEmptySong()).on(), "a song without a timecode: nothing of its own");
  expect(kind(r24).kind == SyncOut::Mtc24 && kind(r23).kind == SyncOut::Mtc24 && std::fabs(kind(r23).fps - 24000.0 / 1001) < 1e-9, "23.976 is sent as 24, 0.1 % slower");
  expect(kind(r25).kind == SyncOut::Mtc25 && kind(r50).kind == SyncOut::Mtc25 && kind(r50).fps == 25, "50 as 25");
  expect(kind(r2997d).kind == SyncOut::Mtc2997Drop && kind(r5994d).kind == SyncOut::Mtc2997Drop && kind(r60).kind == SyncOut::Mtc30 && kind(r120).kind == SyncOut::Mtc30, "drop frame as drop frame, 60 and 120 as 30");
  expect(kind(r2997).kind == SyncOut::Mtc30 && std::fabs(kind(r2997).fps - 30000.0 / 1001) < 1e-9, "29.97 without drop frame as 30, 0.1 % slower");
  bool all = true;
  for (const tc::Rate& r : tc::standardRates()) all = all && kind(r).on();
  expect(all, "every rate Gridline offers can be sent");

  // ---- out ----
  for (SyncOut m : {SyncOut::Mtc24, SyncOut::Mtc25, SyncOut::Mtc2997Drop, SyncOut::Mtc30, SyncOut::Clock}) {
    const Sent a = send(m, {}, 3.21, 2);
    check(!a.msg.empty() || m == SyncOut::Clock, std::string("without one: ") + syncOutName(m));
    if (m != SyncOut::Clock) check(full(a).substr(0, 8) == "00:00:03", "... counts from zero");
  }
  {
    const Sent a = send(SyncOut::Mtc30, mtcSong(timed(r25, "01:00:00:00")), 2.0, 1.0);
    check(full(a) == "01:00:02:00/1", "from the song's start timecode, at the song's rate (" + full(a) + ")");
    expect(a.msg.size() == 101, "a hundred quarter frames a second at 25");
    const MtcReceiver rx = hear(a);
    check(std::fabs(rx.seconds(1.0) - 3603.0) < 0.011, "a machine reads it there (" + std::to_string(rx.seconds(1.0)) + ")");
  }
  {  // an hour of 23.976: the labels run 0.1 % slower than the clock, and no quarter frame is off its sample
    const Sent a = send(SyncOut::Mtc30, mtcSong(timed(r23, "10:00:00:00")), 1001.0, 1.0);
    check(full(a) == "10:16:40:00/0", "23.976: 1001 seconds are 1000 labelled ones (" + full(a) + ")");
    bool on = a.msg.size() == 97 || a.msg.size() == 96 + 1;
    for (size_t i = 1; i < a.at.size(); ++i) on = on && a.at[i] == static_cast<int64_t>(std::ceil(static_cast<double>(i - 1) * 1001 / 96000 * kRate - 1e-6));
    expect(on, "each quarter frame on its sample");
  }
  {  // the piece counts from the label, not from the song's start: an odd start frame begins with piece 4
    const Sent a = send(SyncOut::Mtc24, mtcSong(timed(r24, "01:00:00:01")), 0, 0.5);
    expect(a.msg.size() > 5 && a.msg[1].size() == 2 && (a.msg[1][1] >> 4) == 4, "an odd start frame: quarter frame 4 comes first");
    expect(std::fabs(hear(a).seconds(0.5) - (3600.5 + 1 / 24.0)) < 0.011, "and is read right");
  }
  // ---- in ----
  {
    const MtcSong s = mtcSong(timed(r25, "01:00:00:00"));
    expect(std::fabs(mtcSongSeconds(s, SyncOut::Mtc25, 3600.0)) < 1e-9 && std::fabs(mtcSongSeconds(s, SyncOut::Mtc25, 3612.5) - 12.5) < 1e-9, "01:00:00:00 is the song's start");
    expect(std::fabs(mtcSongSeconds(s, SyncOut::Mtc25, 3590.0) + 10) < 1e-9, "ten seconds before it: before the song");
    expect(std::fabs(mtcSongSeconds(s, SyncOut::Mtc30, 3605.0) - 5) < 1e-9, "a master at another rate: by the time of day");
    expect(mtcSongSeconds({}, SyncOut::Mtc25, 3600.0) == 3600.0, "a song without one: as before");
    const MtcSong f = mtcSong(timed(r23, "01:00:00:00"));
    expect(std::fabs(mtcSongSeconds(f, SyncOut::Mtc24, 3600.0 + 1000.0) - 1001.0) < 1e-6, "23.976: a thousand labelled seconds are 1001");
    const MtcSong d = mtcSong(timed(r2997d, "00:59:58;00"));
    const double at = static_cast<double>(mtcFrameOf(SyncOut::Mtc2997Drop, {1, 0, 0, 0})) * 1001 / 30000;
    expect(std::fabs(mtcSongSeconds(d, SyncOut::Mtc2997Drop, at) - 60 * 1001 / 30000.0) < 1e-6, "drop frame: two labelled seconds are sixty frames");
    const MtcSong n = mtcSong(timed(r25, "23:59:50:00"));
    expect(std::fabs(mtcSongSeconds(n, SyncOut::Mtc25, 5.0) - 15.0) < 1e-6, "past midnight");
    for (const tc::Rate& r : tc::standardRates()) {  // out and in again
      const MtcSong m = mtcSong(timed(r, "09:58:00:10"));
      const Sent out = send(SyncOut::Mtc25, m, 77.0, 1.0);
      const MtcReceiver rx = hear(out);
      const double back = mtcSongSeconds(m, rx.rate(), rx.seconds(1.0));
      check(rx.rate() == m.kind && std::fabs(back - 78.0) < 0.012, "out and in again at " + std::to_string(tc::fps(r)) + " (" + std::to_string(back) + ")");
    }
  }
  // ---- the display ----
  {
    Song s = timed(r2997d, "01:00:00;00");
    const auto show = [&](double tick) { return ops::formatSongTime(s, tick, ops::TimeFormat::Smpte, false, 2, songZero(s)); };
    expect(show(0) == "01:00:00;00", "the top bar: the song's start timecode");
    expect(show(s.ppq * 20) == "01:00:09;29", "ten seconds on, at the song's rate");
    s.live.areaEnd = s.barTicks() * 4, s.live.gridOnly = true;
    expect(show(static_cast<double>(s.live.areaEnd)) == "01:00:00;00", "behind a clip grid: from the song's start");
    s.timecode = {}, s.live = {};
    expect(show(0) == "00:00:00:00", "a song without one: as before");
  }
  // ---- through the engine ----
  {
    Song s = timed(r25, "01:00:00:00");
    s.live.areaEnd = s.barTicks() * 4, s.live.gridOnly = true;
    Clip c;  // (an empty song goes back to its start at once)
    c.id = s.allocateId(), c.pattern = s.patterns.front().id, c.start = s.live.areaEnd, c.length = s.barTicks() * 4;
    s.playlist.push_back(c);
    ProgramBuilder b;
    b.setSampleRate(kRate);
    AudioEngine e(kRate);
    e.setProgram(b.build(s));
    e.setMode(PlayMode::Song);
    e.setSyncOut(SyncOut::Mtc30);
    std::vector<float> L(480), R(480);
    Sent out;
    const auto run = [&](int blocks) {
      for (int i = 0; i < blocks; ++i) e.process(L.data(), R.data(), 480), take(e.syncEvents(), out);
    };
    e.setPosition(s.live.areaEnd);
    run(4);
    e.play();
    run(50);
    check(full(out) == "01:00:00:00/1", "the engine sends the song's timecode (" + full(out) + ")");
    out = {};
    s.timecode.startFrame += 25 * 60;
    e.setProgram(b.build(s));
    run(20);
    size_t i = 0;
    while (i < out.msg.size() && out.msg[i].size() != 10) ++i;
    expect(i < out.msg.size() && out.msg[i][5] == ((1 << 5) | 1) && out.msg[i][6] == 1, "changed while it plays: a full frame says so");
  }
  {  // the rate's name, for the menus
    std::string all;
    for (size_t i = 0; i < tc::standardRates().size(); ++i) all += ops::rateName(tc::standardRates()[i]) == ops::smpteRates()[i].name ? "" : ops::rateName(tc::standardRates()[i]) + " ";
    check(all.empty(), "every rate has its name from the list (" + all + ")");
    check(ops::rateName({24000, 1001, false}) == "23.976 fps" && ops::rateName({50, 2, false}) == "25 fps" && ops::rateName({15, 1, false}) == "15 fps", "also in other terms, and one that is not in the list");
  }
  return finish();
}
