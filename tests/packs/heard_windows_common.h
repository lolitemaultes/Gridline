// Gridline - K-321o: shared by the Track Receipt's "Heard in windows" tests (test_track_receipt_heard_windows,
// test_track_receipt_heard_auto, test_track_receipt_heard_tails): small projects, and both ways of measuring compared as text.
#pragma once
#include <cstdio>
#include <cstdlib>
#include "../../src/core/Demo.h"
#include "../../src/core/PluginParams.h"
#include "../../src/core/ReceiptHeard.h"
#include "../../src/engine/TrackReceiptHeard.h"
#include "track_receipt_projects.h"

namespace {

using namespace prj;

// `loud` seconds of a sweep, then silence up to `seconds`.
std::string loudThenSilent(const std::string& dir, const std::string& name, double loud, double seconds) {
  fs::create_directories(dir);
  const size_t n = static_cast<size_t>(seconds * kRate), l = static_cast<size_t>(loud * kRate);
  AudioBuffer b(2, n);
  for (size_t i = 0; i < l; ++i) {
    const double t = static_cast<double>(i) / kRate;
    b.at(0, i) = b.at(1, i) = static_cast<float>(0.4 * std::sin(2 * 3.141592653589793 * (220.0 + 40.0 * t) * t));
  }
  const std::string path = (fs::path(dir) / name).string();
  writeWav(path, b, kRate, 16);
  return path;
}

// A new insert track (sending to the master), its index.
size_t newInsert(Song& s) {
  MixerTrack t;
  t.id = s.allocateId();
  t.sends.push_back({s.masterId(), 1.0f, false});
  s.mixer.push_back(t);
  return s.mixer.size() - 1;
}
// Channel `c` plays through mixer insert `mi`.
void route(Song& s, ObjectId c, size_t mi) { chan(s, c).mixerTrack = s.mixer[mi].id; }
void delayOn(Song& s, size_t mi, float feedback) {
  PluginState d = defaultPluginState("gl.delay");
  d.params[pp::DlyFeedback] = feedback;
  d.params[pp::DlyWet] = 1.0f;
  s.mixer[mi].slots[0].plugin = d;
}

struct Result {
  Measurement m;
  HeardStats stats;
  bool ran = false;
};

Result heardOf(const Song& s, HeardWindows w, int threads = 0) {  // (0: as in the app, half the cores)
  PassOptions po;
  po.sampleRate = kRate;
  Result r;
  r.m = measure(s, po);
  const Report rep = build(r.m, {}, "windows");
  HeardOptions ho;
  ho.sampleRate = kRate;
  ho.windows = w;
  ho.stats = &r.stats;
  ho.threads = threads;
  r.ran = measureHeard(s, r.m, rep, ho);
  return r;
}

std::string text(const Ranges& rs) {
  std::string t;
  char buf[64];
  for (const Range& x : rs) std::snprintf(buf, sizeof buf, "[%.4f %.4f]", x.a, x.b), t += buf;
  return t.empty() ? "(none)" : t;
}

// Every use's heard seconds, the songs, the unsilenced ones and the floor, as text (equal or not).
std::string heardText(const Measurement& m) {
  std::string t = "songs:";
  for (const std::string& k : m.heard.songs) t += " " + k;
  t += "\nunsilenced:";
  for (const std::string& k : m.heard.unsilenced) t += " " + k;
  char buf[96];
  std::snprintf(buf, sizeof buf, "\nfloor %.3f raised %d\n", m.heard.floorDb, m.heard.raised ? 1 : 0);
  t += buf;
  for (const Use& u : m.uses)
    if (u.heardKnown) t += baseName(u.file) + " " + text(u.ranges) + " heard " + text(u.heard) + "\n";
  return t;
}

bool same(const char* what, const Result& full, const Result& win) {
  const std::string a = heardText(full.m), b = heardText(win.m);
  if (a != b) std::printf("# %s, full renders:\n%s# windows:\n%s", what, a.c_str(), b.c_str());
  std::printf("# %s: windows %d (merged %d), %.1f s rendered in windows; %d songs in windows, %d full\n", what, win.stats.windows,
              win.stats.merges, win.stats.windowSeconds, win.stats.windowSongs, win.stats.fullSongs);
  return a == b;
}

// The heard seconds of the read of `stem` starting at file second `srcA`.
double heardSeconds(const Measurement& m, const std::string& stem, double srcA) {
  for (const Use& u : m.uses)
    if (u.heardKnown && baseName(u.file).find(stem) != std::string::npos)
      for (const Use::Timed& t : u.timed)
        if (std::abs(t.srcA - srcA) < 0.01) {
          Ranges in;
          for (const Range& h : u.heard)
            if (h.b > t.srcA && h.a < t.srcB) in.push_back({std::max(h.a, t.srcA), std::min(h.b, t.srcB)});
          return total(in);
        }
  return -1;
}

// The demo song with 3 licensed songs in sections: parts 4 s apart, many short parts, and a reverb whose tail reaches the
// next read (test_track_receipt_heard_windows, test_track_receipt_heard_auto).
[[maybe_unused]] Song demoWithParts(const fs::path& dir) {
  Song s = makeDemoTrack();
  const int track = static_cast<int>(s.tracks.size());
  auto stem = [&](int song, int k) {
    return writeFile(dir.string(), "Window Test-Song " + std::to_string(song) + "-Stem" + std::to_string(k) + "--120.00bpm-Am-[Clearance Required].wav", 12.0);
  };
  const ObjectId a0 = audioChannel(s, stem(0, 0), "a0"), a1 = audioChannel(s, stem(0, 1), "a1");
  const ObjectId b0 = audioChannel(s, stem(1, 0), "b0");
  const ObjectId r0 = audioChannel(s, loudThenSilent(dir.string(), "Window Test-Song 2-Stem0--120.00bpm-Am-[Clearance Required].wav", 1.0, 6.0), "r0");
  const size_t ma = newInsert(s), mb = newInsert(s), mr = newInsert(s);
  route(s, a0, ma), route(s, a1, ma), route(s, b0, mb), route(s, r0, mr);
  s.mixer[ma].slots[0].plugin = defaultPluginState("gl.eq");
  delayOn(s, mb, 0.6f);
  delayOn(s, mr, 0.95f);
  s.mixer[mr].slots[1].plugin = defaultPluginState("gl.hall");
  for (double t = 30.0; t < 50.0; t += 4.0) addClip(s, a0, 1, 3, t, track), addClip(s, a1, 4, 5, t + 1.0, track + 1);
  for (double t = 150.0; t < 170.0; t += 2.5) addClip(s, b0, t - 150.0, t - 150.0 + 0.2, t, track + 2);
  addClip(s, r0, 0, 1, 250.0, track + 3), addClip(s, r0, 2, 3, 258.0, track + 3);
  return s;
}

}  // namespace
