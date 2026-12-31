// Mix check (engine/MixCheck.h): what it finds in a song and what it leaves alone.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/PluginParams.h"
#include "core/Project.h"
#include "core/WavWriter.h"
#include "engine/Freeze.h"
#include "engine/Loudness.h"
#include "engine/MixCheck.h"
#include "packs/spacefx/spacefx.h"
#include "packs/spectral/spectral.h"

using namespace gl;
using mixcheck::Finding;
using mixcheck::Kind;

namespace {

constexpr int kSr = 44100;
constexpr double kTau = 6.283185307179586;

Song song(int tracks) {
  Song s = makeEmptySong();
  s.tempo = 120;  // a bar of 4/4 lasts 2 s
  while (static_cast<int>(s.mixer.size()) < tracks + 1) {
    MixerTrack m;
    m.id = s.allocateId();
    m.sends.push_back({s.mixer[0].id, 1.0f});
    s.mixer.push_back(m);
  }
  return s;
}

void feed(Song& s, size_t track) {
  Channel c;
  c.id = s.allocateId();
  c.mixerTrack = s.mixer[track].id;
  s.channels.push_back(c);
}

EffectSlot effect(const std::string& type, const std::vector<std::pair<int, float>>& values = {}) {
  EffectSlot e;
  e.plugin = defaultPluginState(type);
  for (const auto& [k, v] : values) e.plugin.params[static_cast<size_t>(k)] = v;
  return e;
}

void sendTo(Song& s, size_t from, std::vector<std::pair<size_t, float>> to) {
  s.mixer[from].sends.clear();
  for (const auto& [t, level] : to) s.mixer[from].sends.push_back({s.mixer[t].id, level});
}

// Two tones a bar: `level` on both sides, `side` with its polarity turned on the right.
AudioBuffer tones(const std::vector<std::pair<double, double>>& bars, double tailBars = 0) {
  const size_t bar = kSr * 2;
  AudioBuffer b(2, bar * bars.size() + static_cast<size_t>(tailBars * static_cast<double>(bar)));
  for (size_t i = 0; i < bar * bars.size(); ++i) {
    const auto& [level, side] = bars[i / bar];
    const double t = static_cast<double>(i) / kSr, m = level * std::sin(kTau * 500 * t), d = side * std::sin(kTau * 700 * t);
    b.at(0, i) = static_cast<float>(m + d), b.at(1, i) = static_cast<float>(m - d);
  }
  return b;
}

mixcheck::Report checked(const Song& s, AudioBuffer a) {
  RenderResult r;
  r.audio = std::move(a);
  r.sampleRate = kSr;
  return mixcheck::check(s, r);
}

int count(const mixcheck::Report& r, Kind k) {
  return static_cast<int>(std::count_if(r.findings.begin(), r.findings.end(), [&](const Finding& f) { return f.kind == k; }));
}
const Finding* first(const mixcheck::Report& r, Kind k) {
  for (const Finding& f : r.findings)
    if (f.kind == k) return &f;
  return nullptr;
}
bool near(double a, double b, double by) { return std::fabs(a - b) <= by; }

void reverb() {
  const auto wet = effect("gl.reverb", {{pp::RvbDry, 0.f}, {pp::RvbWet, 1.f}});
  Song s = song(4);  // 1 strings, 2 reverb, 3 group, 4 not used
  feed(s, 1);
  s.mixer[2].slots[0] = wet;
  sendTo(s, 1, {{2, 0.25f}});
  const auto found = mixcheck::reverbOnlyTracks(s);
  expect(found.size() == 1 && found[0].track == s.mixer[1].id && found[0].reverb == s.mixer[2].id, "a track sent only to a wet reverb is found");
  expect(!found.empty() && found[0].causes.size() == 1 && found[0].causes[0].track == s.mixer[1].id && found[0].wholeSong, "its cause is the track's routing");

  const auto none = [&](const Song& t, const char* name) { expect(mixcheck::reverbOnlyTracks(t).empty(), name); };
  Song t = s;
  sendTo(t, 1, {{2, 0.25f}, {3, 1.f}});
  none(t, "a second way to a group is a direct path");
  t = s, sendTo(t, 1, {{2, 0.25f}, {0, 1.f}});
  none(t, "a second way to the Master is a direct path");
  t = s, sendTo(t, 1, {{2, 0.25f}, {0, 0.f}});
  expect(mixcheck::reverbOnlyTracks(t).size() == 1, "a send turned right down is no path");
  t = s, sendTo(t, 1, {{2, 0.25f}, {0, 1.f}}), t.mixer[1].sends[1].sidechain = true;
  expect(mixcheck::reverbOnlyTracks(t).size() == 1, "a sidechain is no path");
  t = s, t.mixer[2].slots[0] = effect("gl.reverb");
  none(t, "a reverb that lets the dry sound through is no echo only");
  t = s, t.mixer[2].slots[0].mix = 0.5f;
  none(t, "nor is one mixed with the dry sound in its slot");
  t = s, t.mixer[2].slots[0].enabled = false;
  none(t, "nor is one that is off");
  t = s, t.mixer[1].muted = true;
  none(t, "a muted track is not heard at all");
  t = s, t.mixer[2].muted = true;
  none(t, "nor is one behind a muted reverb");
  t = s, sendTo(t, 1, {{0, 1.f}}), sendTo(t, 4, {{2, 1.f}});
  none(t, "a track nothing plays on is left alone");
  t = s, sendTo(t, 1, {});
  none(t, "a track that goes nowhere is another matter");
  t = s, t.mixer[2].slots[0] = effect("gl.reverb", {{pp::RvbModel, 2.f}, {pp::RvbFDry, 0.f}, {pp::RvbDry, 1.f}});
  expect(mixcheck::reverbOnlyTracks(t).size() == 1, "the full model's own dry knob counts");
  t = s, t.mixer[2].slots[0] = effect("gl.convolver", {{packs::spacefx::CvDry, 0.f}});
  expect(mixcheck::reverbOnlyTracks(t).size() == 1, "a wet convolver is a reverb");
  t.mixer[2].slots[0].plugin.params[packs::spacefx::CvSource] = packs::spacefx::SrcCabinet;
  none(t, "a speaker cabinet is not");
  t = s, t.mixer[2].slots[0] = effect("gl.hall");
  none(t, "Cloister with its dry sound is none");
  t.mixer[2].slots[0].plugin.params[packs::spacefx::HvDry] = -60;
  expect(mixcheck::reverbOnlyTracks(t).size() == 1, "Cloister with the dry level down is one");
}

// What the mixer's tracks would have sent: tone `hz` at `level` on both sides (or on one: `pan` -1 left, 1 right,
// 2 the right side turned over), for the seconds [from, to) of `length`.
struct Tone {
  ObjectId track;
  double hz, level, from = 0, to = 1e9;
  int pan = 0;
};
mixcheck::TrackLevels heardBy(const std::vector<Tone>& tones, double length, AudioBuffer* sum = nullptr, int latency = 0) {
  mixcheck::TrackMeter meter(kSr);
  const int block = 256, n = static_cast<int>(length * kSr);
  if (sum) *sum = AudioBuffer(2, static_cast<size_t>(n));
  for (int at = 0; at < n + latency; at += block)
    for (const Tone& t : tones) {
      std::vector<float> L(block), R(block);
      bool any = false;
      for (int i = 0; i < block; ++i) {
        const double sec = static_cast<double>(at + i - latency) / kSr;
        if (sec < t.from || sec >= t.to || sec < 0) continue;
        const float x = static_cast<float>(t.level * std::sin(kTau * t.hz * sec));
        L[static_cast<size_t>(i)] = t.pan == 1 ? 0 : x, R[static_cast<size_t>(i)] = t.pan == -1 ? 0 : t.pan == 2 ? -x : x, any = true;
        if (const int k = at + i - latency; sum && k < n) sum->at(0, static_cast<size_t>(k)) += L[static_cast<size_t>(i)], sum->at(1, static_cast<size_t>(k)) += R[static_cast<size_t>(i)];
      }
      meter.hear({t.track, any ? L.data() : nullptr, any ? R.data() : nullptr, block, latency});
    }
  return meter.take();
}
double energy(const mixcheck::Step& s) {
  double e = 0;
  for (float b : s.bands) e += b;
  return e;
}

void meter() {
  auto v = heardBy({{7, 1000, 0.5}, {9, 100, 0.2, 2, 3}, {11, 60, 0.2, 0, 1e9, 2}}, 6);
  expect(v.ids == std::vector<ObjectId>({7, 9, 11}) && v.steps() > 60 && near(v.seconds, 4096.0 / kSr, 1e-9), "every track is measured, in steps");
  const auto& mid = v.tracks[0][30];
  expect(near(10 * std::log10(energy(mid)), 10 * std::log10(0.25), 0.05), "a sine's energy, both sides together");
  expect(near(mid.bands[static_cast<size_t>(mixcheck::bandOf(1000))] / energy(mid), 1, 0.01), "sits in its band");
  expect(near(10 * std::log10((mid.left + mid.right) / 0.25), 0.69, 0.1) && near(mid.mono / (mid.left + mid.right), 1, 1e-3), "weighted as the loudness is, and nothing goes in mono");
  expect(energy(v.tracks[1][5]) == 0 && energy(v.tracks[1][27]) > 0.03 && energy(v.tracks[1][45]) == 0, "silence is zero, and the time is right");
  const auto& turned = v.tracks[2][30];
  expect(turned.lowMono < 1e-4 * energy(turned) && turned.mono < 1e-4 * turned.left, "a side turned over is gone in mono");
  const auto late = heardBy({{9, 100, 0.2, 2, 3}}, 6, nullptr, 9000);
  expect(near(energy(late.tracks[0][27]), energy(v.tracks[1][27]), 1e-3) && energy(late.tracks[0][20]) == 0, "a track that comes late is put back in time");
  const auto left = heardBy({{7, 1000, 0.5, 0, 1e9, -1}}, 2);
  expect(left.tracks[0][10].left > 0.1 && left.tracks[0][10].right < 1e-6, "the sides are told apart");
}

void sharing() {
  Song s = song(4);  // 1 -> group 3 at half -> Master, 2 -> Master and reverb 4
  feed(s, 1), feed(s, 2);
  s.mixer[4].slots[0] = effect("gl.reverb", {{pp::RvbDry, 0.f}, {pp::RvbWet, 1.f}});
  sendTo(s, 1, {{3, 0.5f}}), sendTo(s, 2, {{0, 1.f}, {4, 1.f}});
  const auto id = [&](size_t i) { return s.mixer[i].id; };
  const auto a = mixcheck::shares(s, heardBy({{id(1), 1000, 0.4}, {id(2), 300, 0.2}, {id(3), 1000, 0.1}, {id(4), 300, 0.05}}, 4));
  expect(a.size() == 3 && a[0].track == id(1) && a[1].track == id(2) && a[2].track == id(4) && a[2].reverb && !a[0].reverb, "tracks with sound of their own and reverb returns, no groups");
  expect(near(energy(a[0].steps[20]), 0.01, 3e-4), "a track counts with what its group makes of it");
  expect(near(energy(a[1].steps[20]), 0.04, 1e-3), "and with its own way to the Master");
}

void covered() {
  Song s = song(3);
  feed(s, 1), feed(s, 2), feed(s, 3);
  const auto id = [&](size_t i) { return s.mixer[i].id; };
  const auto found = [&](const std::vector<Tone>& t, double length = 16) {
    AudioBuffer mix;
    const auto levels = heardBy(t, length, &mix);
    RenderResult r;
    r.audio = std::move(mix), r.sampleRate = kSr;
    return mixcheck::check(s, r, {}, levels);
  };
  auto r = found({{id(1), 500, 0.4}, {id(2), 520, 0.02}, {id(3), 5000, 0.02}});
  const Finding* f = first(r, Kind::Buried);
  expect(count(r, Kind::Buried) == 1 && f->track == id(2) && f->amount > 0.95 && f->tracks == std::vector<ObjectId>({id(1)}), "a quiet track under a loud one in the same range is found, with what covers it");
  expect(mixcheck::keyOf(*f, r.bars) == "buried/" + std::to_string(id(2)), "it is known by its track");
  expect(count(found({{id(1), 500, 0.4}, {id(2), 5000, 0.02}}), Kind::Buried) == 0, "a quiet track with a range of its own is heard");
  expect(count(found({{id(1), 500, 0.4, 0, 13}, {id(2), 520, 0.02}}), Kind::Buried) == 0, "nor is one that comes out for a while");
  expect(count(found({{id(1), 500, 0.4}, {id(2), 520, 0.02, 4, 7}}), Kind::Buried) == 0, "a short sound is left alone");
  Song keep = s;
  s.mixer[2].sends.clear();
  expect(count(found({{id(1), 500, 0.4}, {id(2), 520, 0.02}}), Kind::Buried) == 0, "a track that goes nowhere is another matter");
  s = keep;

  r = found({{id(1), 500, 0.1}, {id(2), 700, 0.3, 0, 1e9, 2}});
  f = first(r, Kind::MonoLoss);
  expect(f && f->tracks == std::vector<ObjectId>({id(2)}), "what goes in mono is named");
  r = found({{id(1), 500, 0.1}, {id(2), 700, 0.3, 0, 1e9, 1}});
  f = first(r, Kind::Side);
  expect(f && f->amount < 0 && f->tracks == std::vector<ObjectId>({id(2)}), "what leans to a side is named");
  r = found({{id(1), 500, 0.3, 0, 6}, {id(1), 500, 0.3, 10, 16}, {id(2), 900, 0.1}});
  f = first(r, Kind::Drop);
  expect(f && f->firstBar == 3 && f->lastBar == 4 && f->tracks == std::vector<ObjectId>({id(1)}), "what stops at a drop is named");
  r = found({{id(1), 500, 0.2}, {id(2), 60, 0.2, 0, 1e9, 2}});
  f = first(r, Kind::WideBass);
  expect(f && f->amount > 3 && f->tracks == std::vector<ObjectId>({id(2)}), "bass that differs between the sides is found and named");
  expect(count(found({{id(1), 500, 0.2}, {id(2), 60, 0.2}}), Kind::WideBass) == 0, "bass in the middle is fine");
  expect(count(found({{id(1), 500, 0.4}, {id(2), 60, 0.01, 0, 1e9, 2}}), Kind::WideBass) == 0, "and very little of it does not matter");
  AudioBuffer mix;
  heardBy({{id(1), 500, 0.2}, {id(2), 520, 0.005}}, 16, &mix);
  r = checked(s, mix);
  expect(r.findings.empty(), "without the tracks' levels nothing is said about them");
}

void edges() {
  Song s = song(1);
  feed(s, 1);
  AudioBuffer a(2, kSr * 12);
  for (size_t i = 0; i < a.frames; ++i) {
    const float x = static_cast<float>(1.2 * std::sin(kTau * (kSr / 4.0) * static_cast<double>(i) / kSr + kTau / 8));  // samples at 0.85, the curve at 1.2
    a.at(0, i) = a.at(1, i) = i > kSr * 6 && i < kSr * 6 + 4000 ? x : 0.05f * x;
  }
  auto r = checked(s, a);
  const Finding* f = first(r, Kind::Between);
  expect(f && f->amount > 1.5 && f->amount < 2.6 && f->worstBar == 3 && count(r, Kind::Peaks) == 0, "a curve over full scale between its samples is found");
  for (size_t c = 0; c < 2; ++c)
    for (size_t i = 0; i < a.frames; ++i) a.at(c, i) *= 0.8f;
  expect(count(checked(s, a), Kind::Between) == 0, "one that stays under is fine");

  for (double hz : {41.0, 50.0, 80.0, 997.0}) {
    AudioBuffer low(2, kSr * 12);
    for (size_t i = 0; i < low.frames; ++i) low.at(0, i) = low.at(1, i) = static_cast<float>(0.97 * std::sin(kTau * hz * static_cast<double>(i) / kSr));
    expect(count(checked(s, low), Kind::Between) == 0, "a loud low note that stays under full scale is fine");
  }

  AudioBuffer flat(2, kSr * 12);
  for (size_t i = 0; i < flat.frames; ++i) flat.at(0, i) = flat.at(1, i) = std::sin(kTau * 900 * static_cast<double>(i) / kSr) > 0 ? 0.6f : -0.6f;
  f = first(r = checked(s, flat), Kind::Squashed);
  expect(f && f->amount < 6, "peaks that hardly stand out are found");
  for (size_t c = 0; c < 2; ++c)
    for (size_t i = 0; i < flat.frames; ++i) flat.at(c, i) *= 0.1f;
  expect(count(checked(s, flat), Kind::Squashed) == 0, "a soft steady sound is left alone");
  AudioBuffer hits(2, kSr * 12);
  for (size_t i = 0; i < hits.frames; ++i) hits.at(0, i) = hits.at(1, i) = static_cast<float>((i % (kSr / 2) < 2000 ? 0.6 : 0.1) * std::sin(kTau * 900 * static_cast<double>(i) / kSr));
  expect(count(checked(s, hits), Kind::Squashed) == 0, "a mix with its peaks left is not");

  AudioBuffer late(2, kSr * 12);
  for (size_t i = kSr * 4; i < late.frames; ++i) late.at(0, i) = late.at(1, i) = hits.at(0, i);
  f = first(r = checked(s, late), Kind::StartSilence);
  expect(f && near(f->amount, 4, 0.1) && f->firstBar == 2 && mixcheck::keyOf(*f, r.bars) == "start", "silence before the first sound is found");
  expect(count(checked(s, hits), Kind::StartSilence) == 0, "a song that starts at once has none");
  AudioBuffer sharp(2, kSr * 12);
  for (size_t i = kSr * 4; i < sharp.frames; ++i) sharp.at(0, i) = sharp.at(1, i) = flat.at(0, i);
  f = first(r = checked(s, sharp), Kind::StartSilence);
  expect(f && f->firstBar == 2, "a sound that starts right on a bar line belongs to that bar");
}

void mono() {
  Song s = song(2);
  auto r = checked(s, tones(std::vector<std::pair<double, double>>(8, {0.2, 0.0})));
  expect(r.bars.size() == 8 && near(r.monoLoss, 0, 0.01) && r.findings.empty(), "the same sound on both sides loses nothing");
  r = checked(s, tones(std::vector<std::pair<double, double>>(8, {0.2, 0.2})));
  const Finding* f = first(r, Kind::MonoLoss);
  expect(f && near(f->amount, 3.0, 0.3) && f->wholeSong && f->causes.empty(), "half the sound cancels: 3 dB, the whole song, no cause in the mixer");

  s.mixer[1].slots[2] = effect("gl.stereo", {{pp::StSep, -0.5f}});
  s.mixer[0].slots[3] = effect("gl.stereo", {{pp::StPhaseK, 0.3f}});
  r = checked(s, tones(std::vector<std::pair<double, double>>(8, {0.2, 0.2})));
  f = first(r, Kind::MonoLoss);
  expect(f && f->causes.size() == 2 && f->causes[0] == mixcheck::Place{s.mixer[0].id, 3} && f->causes[1] == mixcheck::Place{s.mixer[1].id, 2}, "the wideners are named, the Master's first");
  s.mixer[0].slots[3].enabled = false;
  s.mixer[1].slots[2] = effect("gl.stereo", {{pp::StSep, 0.5f}});
  expect(mixcheck::wideners(s).empty(), "one that is off or makes the sound narrower is no cause");
  s.mixer[1].slots[2] = effect("gl.spread");
  s.mixer[2].stereoSep = 0.4f;
  const auto w = mixcheck::wideners(s);
  s.mixer[1].slots[2].uid = 77;
  expect(mixcheck::wideners(s)[0].uid == 77, "an effect is known wherever it moves");
  expect(w.size() == 2 && w[0].slot == 2 && w[1] == mixcheck::Place{s.mixer[2].id, -1}, "Stereo Spread and the separation knob are");

  std::vector<std::pair<double, double>> part(12, {0.2, 0.02});
  for (int i = 4; i < 9; ++i) part[static_cast<size_t>(i)] = {0.1, 0.2};
  part[6] = {0.05, 0.2};
  r = checked(s, tones(part));
  f = first(r, Kind::MonoLoss);
  expect(f && (f->wholeSong || (f->firstBar == 4 && f->lastBar == 8)) && f->worstBar == 6, "the worst bar is named");
  std::vector<std::pair<double, double>> louder(24, {0.3, 0.02});
  for (int i = 4; i < 9; ++i) louder[static_cast<size_t>(i)] = {0.1, 0.2};
  r = checked(s, tones(louder));
  f = first(r, Kind::MonoLoss);
  expect(f && !f->wholeSong && f->firstBar == 4 && f->lastBar == 8 && count(r, Kind::MonoLoss) == 1, "a part of the song is given with its bars");
}

void drop() {
  const Song s = song(1);
  const std::pair<double, double> loud{0.2, 0}, quiet{0.08, 0}, soft{0.15, 0};  // -8 dB, -2.5 dB
  auto r = checked(s, tones({loud, loud, loud, quiet, quiet, loud, loud, loud}));
  const Finding* f = first(r, Kind::Drop);
  expect(f && f->firstBar == 3 && f->lastBar == 4 && near(f->amount, 8, 0.3) && count(r, Kind::Drop) == 1, "two quiet bars in the middle, 8 dB down");
  r = checked(s, tones({loud, loud, loud, loud, quiet, quiet}));
  expect(count(r, Kind::Drop) == 0, "a song that ends quietly has no drop");
  r = checked(s, tones({quiet, quiet, loud, loud, loud, loud}));
  expect(count(r, Kind::Drop) == 0, "nor has a quiet start");
  r = checked(s, tones({loud, loud, loud, soft, loud, loud}));
  expect(count(r, Kind::Drop) == 0, "a little less is no drop");
  std::vector<std::pair<double, double>> verse(20, loud);
  for (size_t i = 4; i < 14; ++i) verse[i] = quiet;
  expect(count(checked(s, tones(verse)), Kind::Drop) == 0, "ten quiet bars are a section");
  verse[9] = {0.005, 0};
  f = first(r = checked(s, tones(verse)), Kind::Drop);
  expect(count(r, Kind::Drop) == 1 && f->firstBar == 9 && f->lastBar == 9, "a hole inside it is still a drop");
  for (size_t i = 14; i < 20; ++i) verse[i] = quiet;
  f = first(r = checked(s, tones(verse)), Kind::Drop);
  expect(count(r, Kind::Drop) == 1 && f->firstBar == 9 && f->lastBar == 9, "also when the song never gets as loud again");
}

void bars() {
  Song s = song(1);
  auto r = checked(s, tones({{0.2, 0}, {0.2, 0}, {0.2, 0}}, 0.3));
  expect(r.bars.size() == 3, "less than half a bar at the end is left out");
  r = checked(s, tones({{0.2, 0}, {0.2, 0}, {0.2, 0}}));
  expect(near(r.bars[1].level, r.loudness, 0.05), "a steady bar measures what the song measures");
  Marker m;
  m.pos = s.barTicks();
  m.timeSigNum = 3, m.timeSigDen = 4;
  s.markers.push_back(m);
  r = checked(s, tones({{0.2, 0}, {0.2, 0}, {0.2, 0}, {0.2, 0}}));  // 8 s: one bar of 2 s, four of 1.5 s
  expect(r.bars.size() == 5 && r.bars[1].end - r.bars[1].start == s.barTicks() * 3 / 4, "meter changes move the bar lines");
  r = checked(s, AudioBuffer(2, kSr * 8));
  expect(r.findings.empty() && r.loudness <= -70, "silence has nothing to check");
  r = checked(s, AudioBuffer());
  expect(r.bars.empty() && r.findings.empty(), "nor has nothing");
}

void rendered() {
  AudioBuffer b(2, kSr * 2);
  for (size_t i = 0; i < b.frames; ++i) b.at(0, i) = b.at(1, i) = static_cast<float>(0.3 * std::sin(kTau * 440 * static_cast<double>(i) / kSr));
  const std::string wav = "test_mix_check.wav";
  writeWav(wav, b, kSr, 16);
  Song s = song(2);
  Channel c;
  c.id = s.allocateId();
  c.plugin = defaultPluginState("gl.sampler");
  c.plugin.data = wav;
  c.mixerTrack = s.mixer[1].id;
  s.channels.push_back(c);
  s.patterns[0].bars = 1;
  Note n;
  n.start = 0, n.length = s.barTicks(), n.pitch = 60;
  s.patterns[0].notes[c.id].push_back(n);
  for (int i = 0; i < 6; ++i) {
    Clip k;
    k.id = s.allocateId();
    k.pattern = s.patterns[0].id;
    k.start = i * s.barTicks();
    if (i != 3) s.playlist.push_back(k);
  }
  const Song before = s;
  auto r = mixcheck::run(s);
  const Finding* f = first(r, Kind::Drop);
  expect(r.error.empty() && r.bars.size() == 6 && f && f->firstBar == 3 && f->lastBar == 3 && f->tracks == std::vector<ObjectId>({s.mixer[1].id}), "a song is rendered, its missing bar found and the track that stops");
  expect(s == before, "the song is not changed");
  RenderJob plain, heard;
  mixcheck::TrackMeter meter(heard.sampleRate);
  heard.trackOut = [&](const TrackOut& o) { meter.hear(o); };
  const AudioBuffer x = renderAudio(s, plain).audio, y = renderAudio(s, heard).audio;
  bool same = x.frames == y.frames && x.frames > 0;
  for (size_t i = 0; same && i < x.frames; ++i) same = x.at(0, i) == y.at(0, i) && x.at(1, i) == y.at(1, i);
  expect(same, "measuring the tracks leaves the render as it is, sample for sample");
  const auto levels = meter.take();
  double played = 0, mixed = 0;
  for (size_t k = 0; k < levels.ids.size(); ++k)
    if (levels.ids[k] == s.mixer[1].id)
      for (const auto& st : levels.tracks[k]) played += energy(st) * levels.seconds;
  for (size_t i = 0; i < x.frames; ++i) mixed += (x.at(0, i) * x.at(0, i) + x.at(1, i) * x.at(1, i)) / static_cast<double>(kSr);
  expect(mixed > 0 && near(10 * std::log10(played / mixed), 0, 0.2), "the only track measures what the mix measures");
  s.mixer[0].slots[0] = effect("gl.stereo", {{pp::StClassic, 0.f}, {pp::StInvert, 2.f}});
  r = mixcheck::run(s);
  f = first(r, Kind::MonoLoss);
  expect(f && f->amount > 20 && !f->causes.empty() && f->causes[0] == mixcheck::Place{s.mixer[0].id, 0}, "one side turned over on the Master: lost in mono, and why");
  std::atomic<bool> stop{true};
  RenderJob job;
  job.cancel = &stop;
  r = mixcheck::run(s, job);
  expect(r.cancelled && r.findings.empty(), "a cancelled check reports nothing");
}

// A sampler that plays one tone in every bar, on the given mixer track.
Channel& plays(Song& s, ObjectId track, double hz, double level) {
  AudioBuffer b(2, kSr * 2);
  for (size_t i = 0; i < b.frames; ++i) b.at(0, i) = b.at(1, i) = static_cast<float>(level * std::sin(kTau * hz * static_cast<double>(i) / kSr));
  const std::string wav = "test_mix_check_" + std::to_string(static_cast<int>(hz)) + "_" + std::to_string(static_cast<int>(level * 1000)) + ".wav";
  writeWav(wav, b, kSr, 24);
  Channel c;
  c.id = s.allocateId();
  c.plugin = defaultPluginState("gl.sampler");
  c.plugin.data = wav;
  c.mixerTrack = track;
  s.channels.push_back(c);
  s.patterns[0].bars = 1;
  Note n;
  n.start = 0, n.length = s.barTicks(), n.pitch = 60;
  s.patterns[0].notes[c.id].push_back(n);
  return s.channels.back();
}
void arrange(Song& s, int bars) {
  for (int i = 0; i < bars; ++i) {
    Clip k;
    k.id = s.allocateId();
    k.pattern = s.patterns[0].id;
    k.start = i * s.barTicks();
    s.playlist.push_back(k);
  }
}

// Sound that takes another way than a plain send after the fader.
void routes() {
  const auto id = [](const Song& s, size_t i) { return s.mixer[i].id; };
  Song s = song(2);
  plays(s, id(s, 0), 500, 0.4), plays(s, id(s, 1), 520, 0.02), arrange(s, 6);
  auto r = mixcheck::run(s);
  const Finding* f = first(r, Kind::Buried);
  expect(f && f->track == id(s, 1) && f->tracks == std::vector<ObjectId>({id(s, 0)}), "routes: a channel straight on the Master covers a track");

  s = song(2);
  plays(s, id(s, 1), 520, 0.02), plays(s, id(s, 2), 500, 0.4), arrange(s, 6);
  sendTo(s, 1, {{2, 1.f}});
  r = mixcheck::run(s), f = first(r, Kind::Buried);
  expect(count(r, Kind::Buried) == 1 && f->track == id(s, 1) && f->tracks == std::vector<ObjectId>({id(s, 2)}), "routes: a group's own instrument covers a track inside it");

  s = song(3);
  Channel& c = plays(s, id(s, 1), 500, 0.2);
  c.auxOuts = {id(s, 2)};
  const auto a = mixcheck::shares(s, heardBy({{id(s, 1), 500, 0.2}, {id(s, 2), 900, 0.2}}, 4));
  expect(a.size() == 2 && a[1].track == id(s, 2), "routes: an instrument's other outputs are tracks with sound");

  s = song(2);
  plays(s, id(s, 1), 500, 0.4), arrange(s, 6);
  s.mixer[1].volume = 0;
  s.mixer[1].sends = {{id(s, 2), 1.f}};
  s.mixer[1].sends[0].preFader = true;
  s.mixer[0].volume = 1.25f, s.mixer[2].volume = 1.25f;
  r = mixcheck::run(s), f = first(r, Kind::Peaks);
  expect(f && f->tracks == std::vector<ObjectId>({id(s, 1)}), "routes: a track heard through a send before its fader is named");

  s.mixer[2].volume = 0.8f, s.mixer[0].volume = 0.8f;
  s.mixer[2].slots[0] = effect("gl.reverb", {{pp::RvbDry, 0.f}});
  expect(count(mixcheck::run(s), Kind::ReverbOnly) == 1, "routes: with its fader down, only its reverb is heard");

  s = song(3);
  feed(s, 1), feed(s, 2);
  s.mixer[1].stereoSep = 0.3f, s.mixer[3].stereoSep = 0.3f;
  sendTo(s, 2, {{3, 1.f}});
  AudioBuffer wide;
  const auto lv = heardBy({{id(s, 1), 900, 0.05}, {id(s, 2), 500, 0.3, 0, 1e9, 2}, {id(s, 3), 500, 0.3, 0, 1e9, 2}}, 16);
  heardBy({{id(s, 1), 900, 0.05}, {id(s, 3), 500, 0.3, 0, 1e9, 2}}, 16, &wide);
  RenderResult w;
  w.audio = std::move(wide), w.sampleRate = kSr;
  r = mixcheck::check(s, w, {}, lv), f = first(r, Kind::MonoLoss);
  expect(f && f->tracks == std::vector<ObjectId>({id(s, 2)}) && f->causes.size() == 1 && f->causes[0].track == id(s, 3), "routes: only what the lost sound goes through can be the cause");

  s = song(2);
  plays(s, id(s, 1), 500, 0.2), arrange(s, 6);
  s.mixer[1].sends.clear();
  s.mixer[1].slots[0] = effect("gl.send", {{0, 0.f}});
  r = mixcheck::run(s);
  expect(r.loudness > -40 && count(r, Kind::NoPath) == 0 && mixcheck::noPath(s).empty(), "routes: an effect that sends the sound on is a way");
  s.mixer[1].slots[0].enabled = false;
  r = mixcheck::run(s);
  expect(r.loudness <= -70 && count(r, Kind::NoPath) == 1 && r.findings.size() == 1, "routes: one that is off is none: the song is silent and this is why");
  s.patterns[0].notes.clear();
  expect(mixcheck::run(s).findings.empty(), "routes: a track that never plays is not missed");

  s = song(1);
  Channel& kept = plays(s, id(s, 1), 500, 0.2);
  arrange(s, 6);
  AudioBuffer made(2, 48000 * 12);
  for (size_t i = 0; i < made.frames; ++i) made.at(0, i) = made.at(1, i) = static_cast<float>(0.2 * std::sin(kTau * 6000 * static_cast<double>(i) / 48000));
  writeWav("test_mix_check_frozen.wav", made, 48000, 24);
  kept.freeze.render = defaultPluginState("gl.sampler");
  kept.freeze.render.data = "test_mix_check_frozen.wav";
  kept.freeze.sampleRate = 48000, kept.freeze.seconds = 12;
  kept.freeze.fingerprint = freeze::fingerprint(s, freeze::channelUnit(kept.id));
  r = mixcheck::run(s);
  expect(r.error.empty() && r.profile.tones[3] > r.profile.tones[1] + 30, "routes: a frozen channel is heard as its render");

  s = song(3);
  plays(s, id(s, 1), 900, 0.2), plays(s, id(s, 3), 6100, 0.004), arrange(s, 6);
  sendTo(s, 1, {{2, 1.f}, {0, 0.1f}});
  s.mixer[2].freeze.render = defaultPluginState("gl.sampler");
  s.mixer[2].freeze.render.data = "test_mix_check_frozen.wav";
  s.mixer[2].freeze.sampleRate = 48000, s.mixer[2].freeze.seconds = 12;
  s.mixer[2].freeze.fingerprint = freeze::fingerprint(s, freeze::mixerUnit(id(s, 2)));
  r = mixcheck::run(s), f = first(r, Kind::Buried);
  expect(count(r, Kind::Buried) == 1 && f->track == id(s, 3) && f->tracks == std::vector<ObjectId>({id(s, 2)}), "routes: a frozen group covers a track");

  mixcheck::Finding one, two;
  one.kind = two.kind = Kind::Doubled;
  one.tracks = two.tracks = {5};
  one.reverb = 7, two.reverb = 8;
  expect(mixcheck::keyOf(one, {}) != mixcheck::keyOf(two, {}), "routes: heard twice through two groups is two findings");
  one = {}, one.kind = Kind::Side, one.amount = 4;
  two = one, two.amount = -4;
  expect(mixcheck::keyOf(one, {}) != mixcheck::keyOf(two, {}), "routes: leaning to the left is not leaning to the right");
}

// `level` at 500 Hz, `high` at 8 kHz, one pair a bar.
AudioBuffer bright(const std::vector<std::pair<double, double>>& bars) {
  const size_t bar = kSr * 2;
  AudioBuffer b(2, bar * bars.size());
  for (size_t i = 0; i < b.frames; ++i) {
    const auto& [level, high] = bars[i / bar];
    const double t = static_cast<double>(i) / kSr;
    b.at(0, i) = b.at(1, i) = static_cast<float>(level * std::sin(kTau * 500 * t) + high * std::sin(kTau * 8000 * t));
  }
  return b;
}

void dull() {
  const Song s = song(1);
  std::vector<std::pair<double, double>> v(30, {0.2, 0.02});
  for (size_t i = 18; i < 30; ++i) v[i] = {0.2, 0.002};
  auto r = checked(s, bright(v));
  const Finding* f = first(r, Kind::Dull);
  expect(f && f->firstBar == 18 && f->lastBar == 29 && near(f->amount, 20, 1.5) && !f->wholeSong, "a part whose highs are gone, 20 dB down");
  for (size_t i = 18; i < 30; ++i) v[i] = {0.08, 0.002};
  expect(count(checked(s, bright(v)), Kind::Dull) == 0, "a quiet part may be dark");
  for (size_t i = 18; i < 30; ++i) v[i] = {0.2, 0.01};
  expect(count(checked(s, bright(v)), Kind::Dull) == 0, "6 dB less is no finding");
  for (size_t i = 0; i < 30; ++i) v[i] = {0.2, i < 12 ? 0.002 : 0.02};
  expect(count(checked(s, bright(v)), Kind::Dull) == 0, "a song may start dark");
  for (size_t i = 0; i < 30; ++i) v[i] = i < 20 ? std::pair<double, double>{0.2, 0.02} : std::pair<double, double>{0.002, 0};
  expect(count(checked(s, bright(v)), Kind::Dull) == 0, "a long fade at the end is no dull part");
  for (size_t i = 0; i < 30; ++i) v[i] = i < 25 ? std::pair<double, double>{0.2, 0.02} : std::pair<double, double>{0.06 - 0.008 * static_cast<double>(i - 25), 0.0002};
  expect(count(checked(s, bright(v)), Kind::Dull) == 0, "nor is a reverb dying away");
}

void lows() {
  const auto lift = [](float dB) { return effect("gl.eq", {{pp::eqParam(0, pp::EqType), static_cast<float>(pp::EqLowShelf)}, {pp::eqParam(0, pp::EqFreq), 150.f}, {pp::eqParam(0, pp::EqGain), dB}}); };
  expect(near(mixcheck::lowBoost(lift(6)), 5, 1.5), "an EQ's low shelf is heard as a low boost");
  expect(mixcheck::lowBoost(lift(0)) < 0.5 && mixcheck::lowBoost(lift(-6)) < 0.5, "a flat one and a cut are none");
  auto off = lift(6);
  off.enabled = false;
  expect(mixcheck::lowBoost(off) == 0 && mixcheck::lowBoost(effect("gl.reverb")) == 0, "nor is one that is off, nor a reverb");
  auto louder = effect("gl.eq");
  louder.plugin.params[pp::EqMain] = 6;
  expect(mixcheck::lowBoost(louder) < 0.5, "louder everywhere is no low boost");
  expect(mixcheck::lowBoost(effect("gl.bassboost", {{0, 80.f}, {1, 1.f}})) > 2, "Bass Boost turned up is one");
  Song s = song(1);
  feed(s, 1);
  s.mixer[1].slots[0] = lift(6), s.mixer[1].slots[1] = effect("gl.geq", {{0, 6.f}, {1, 4.f}}), s.mixer[1].slots[4] = lift(4);
  const auto found = mixcheck::lowBoosts(s);
  expect(found.size() == 1 && found[0].track == s.mixer[1].id && found[0].causes.size() == 3 && found[0].causes[2].slot == 4, "three on one track are found, with their slots");
  s.mixer[1].slots[4].enabled = false;
  expect(mixcheck::lowBoosts(s).empty(), "two are not");
}

void rooms() {
  Song s = song(3);
  feed(s, 1), feed(s, 3);
  s.mixer[2].slots[0] = effect("gl.reverb", {{pp::RvbDry, 0.f}});
  sendTo(s, 1, {{0, 1.f}, {2, 0.3f}}), sendTo(s, 3, {{0, 1.f}, {2, 0.3f}});
  expect(mixcheck::twoReverbs(s).empty(), "one shared reverb is usual");
  s.mixer[1].slots[3] = effect("gl.reverb"), s.mixer[3].slots[0] = effect("gl.hall");
  auto found = mixcheck::twoReverbs(s);
  expect(found.size() == 1 && found[0].tracks.size() == 2 && found[0].causes[0] == mixcheck::Place{s.mixer[1].id, 3} && found[0].reverb == s.mixer[2].id, "tracks with one of their own too are one finding");
  const std::string key = mixcheck::keyOf(found[0], {});
  s.mixer[3].slots[0].enabled = false;
  found = mixcheck::twoReverbs(s);
  expect(found.size() == 1 && found[0].tracks.size() == 1 && mixcheck::keyOf(found[0], {}) != key, "other tracks are another finding");
  s.mixer[1].slots[3].plugin.params[pp::RvbWet] = 0;
  expect(mixcheck::twoReverbs(s).empty(), "a reverb turned right down is none");
}

void ways() {
  Song s = song(5);
  feed(s, 1), feed(s, 2), feed(s, 3);
  const auto count1 = [&] { return mixcheck::noPath(s).size(); };
  for (int i : {1, 2, 3}) sendTo(s, i, {{0, 1.f}});
  expect(count1() == 0, "tracks on the Master are heard");
  sendTo(s, 1, {});
  expect(count1() == 1 && mixcheck::noPath(s)[0].track == s.mixer[1].id, "one sent nowhere is not");
  sendTo(s, 1, {{0, 0.f}});
  expect(count1() == 1, "nor one whose send is right down");
  s.mixer[1].sends = {{s.mixer[2].id, 1.f}};
  s.mixer[1].sends[0].sidechain = true;
  expect(count1() == 0, "one that only drives a sidechain is silent on purpose");
  s.mixer[1].sends.clear(), s.mixer[1].muted = true;
  expect(count1() == 0, "so is a muted one");
  s.mixer[1].muted = false;
  sendTo(s, 5, {{0, 1.f}});
  for (int i : {1, 2}) sendTo(s, i, {{5, 1.f}});
  sendTo(s, 3, {{5, 1.f}, {0, 1.f}});
  auto d = mixcheck::doubled(s);
  expect(d.size() == 1 && d[0].tracks.size() == 1 && d[0].track == s.mixer[3].id && d[0].reverb == s.mixer[5].id, "through its group and on its own: twice");
  sendTo(s, 2, {{0, 1.f}});
  expect(mixcheck::doubled(s).empty(), "beside one other track it may be a parallel effect");
  sendTo(s, 2, {{5, 1.f}}), sendTo(s, 3, {{5, 1.f}, {0, 0.f}});
  expect(mixcheck::doubled(s).empty(), "a send right down does not count");
}

void levels() {
  const Song s = song(1);
  const std::vector<std::pair<double, double>> v(8, {0.2, 0});
  AudioBuffer b = bright(v);
  b.at(1, kSr * 5) = 1.5f;
  auto r = checked(s, b);
  const Finding* f = first(r, Kind::Peaks);
  expect(f && f->firstBar == 2 && near(f->amount, 3.5, 0.1), "a peak over full scale, in its bar");
  b.at(1, kSr * 5) = 0.99f;
  expect(count(checked(s, b), Kind::Peaks) == 0, "one just under it is none");
  for (size_t i = 0; i < b.frames; ++i) b.at(1, i) *= 0.5f;
  r = checked(s, b), f = first(r, Kind::Side);
  expect(f && near(f->amount, 6, 0.2), "the left side twice as loud");
  for (size_t i = 0; i < b.frames; ++i) b.at(1, i) *= 1.6f;
  expect(count(checked(s, b), Kind::Side) == 0, "2 dB is no lean");
  b = bright(v);
  expect(count(checked(s, b), Kind::Rumble) == 0, "no rumble in a plain tone");
  for (size_t i = 0; i < b.frames; ++i) b.at(0, i) = b.at(1, i) += static_cast<float>(0.15 * std::sin(kTau * 12 * static_cast<double>(i) / kSr));
  r = checked(s, b), f = first(r, Kind::Rumble);
  expect(f && near(f->amount, 4.5, 1), "12 Hz nearly as strong as the music");
  b = bright(v);
  for (size_t i = 0; i < b.frames; ++i) b.at(0, i) = b.at(1, i) += static_cast<float>(0.3 * std::sin(kTau * 41 * static_cast<double>(i) / kSr));
  expect(count(checked(s, b), Kind::Rumble) == 0, "a low bass note is no rumble");
}

void ending() {
  const Song s = song(1);
  auto r = checked(s, tones({{0.2, 0}, {0.2, 0}, {0.2, 0}, {0.2, 0}}, 2));
  const Finding* f = first(r, Kind::EndSilence);
  expect(f && f->firstBar == 3 && near(f->amount, 4, 0.05), "four seconds of silence after bar 4");
  expect(count(r, Kind::Drop) == 0, "that is no drop");
  expect(count(checked(s, tones({{0.2, 0}, {0.2, 0}, {0.2, 0}, {0.2, 0}}, 1)), Kind::EndSilence) == 0, "two seconds are left alone");
}

void intended() {
  Song s = song(2);
  feed(s, 1);
  s.mixer[2].slots[0] = effect("gl.reverb", {{pp::RvbDry, 0.f}});
  sendTo(s, 1, {{2, 1.f}});
  std::vector<std::pair<double, double>> part(8, {0.2, 0});
  part[3] = {0.05, 0};
  const auto r = checked(s, tones(part));
  const Finding *rev = first(r, Kind::ReverbOnly), *dip = first(r, Kind::Drop);
  expect(rev && dip && mixcheck::keyOf(*rev, r.bars) == "reverb/" + std::to_string(s.mixer[1].id), "a finding is known by its track");
  expect(dip && mixcheck::keyOf(*dip, r.bars) == "drop/" + std::to_string(3 * s.barTicks()), "or by where it starts");
  Document d(s);
  d.editSong("mark as intended", [&](Song& x) { x.mixIntended.push_back(mixcheck::keyOf(*dip, r.bars)); });
  expect(d.modified() && d.song().mixIntended.size() == 1, "marking one is a change to save");
  Song back;
  std::string err;
  expect(songFromJson(songToJson(d.song()), back, &err) && back.mixIntended == d.song().mixIntended, "it is saved with the project");
  d.undo();
  expect(d.song().mixIntended.empty() && !d.modified(), "and undone");
}

// `seconds` of sines at 80, 300, 1000 and 8000 Hz; every other ten seconds `dip` times as loud.
AudioBuffer chord(double seconds, const std::vector<double>& levels, double dip = 1) {
  const double hz[] = {80, 300, 1000, 8000};
  AudioBuffer b(2, static_cast<size_t>(seconds * kSr));
  for (size_t i = 0; i < b.frames; ++i) {
    const double t = static_cast<double>(i) / kSr;
    double v = 0;
    for (size_t k = 0; k < 4; ++k) v += levels[k] * std::sin(kTau * hz[k] * t);
    b.at(0, i) = b.at(1, i) = static_cast<float>(static_cast<int>(t / 10) % 2 ? v * dip : v);
  }
  return b;
}

void reference() {
  const std::vector<double> even = {0.1, 0.1, 0.1, 0.05};
  const auto of = [](const AudioBuffer& b) {
    mixcheck::Report r;
    r.profile = mixcheck::profileOf(b, kSr);
    return r;
  };
  const auto ref = mixcheck::profileOf(chord(60, even), kSr);
  expect(mixcheck::against(of(chord(60, even)), ref).empty(), "reference: a song is like itself");
  const auto soft = mixcheck::against(of(chord(60, {0.05, 0.05, 0.05, 0.025})), ref);
  expect(soft.size() == 1 && soft[0].kind == Kind::RefLoudness && std::fabs(soft[0].amount + 6.02) < 0.1, "at half the level only the loudness differs, not the tone");
  auto dark = of(chord(60, {0.1, 0.1, 0.1, 0.05 / 4}));
  dark.toneTracks[3] = {7};
  const auto d = mixcheck::against(dark, ref);
  expect(d.size() == 1 && d[0].kind == Kind::RefTone && d[0].tone == 3 && d[0].amount < -10 && d[0].amount > -13 && d[0].tracks.empty(), "weaker highs, in dB");
  auto heavy = of(chord(60, {0.4, 0.1, 0.1, 0.05}));
  heavy.toneTracks[0] = {7};
  const auto h = mixcheck::against(heavy, ref);
  const auto bass = std::find_if(h.begin(), h.end(), [](const Finding& f) { return f.kind == Kind::RefTone && f.tone == 0; });
  expect(bass != h.end() && bass->amount > 6 && bass->tracks == std::vector<ObjectId>{7} && mixcheck::keyOf(*bass, {}) == "reference/tone/0/more/" + std::to_string(ref.id), "more bass, and the tracks it comes from");
  const auto flat = mixcheck::against(of(chord(60, even)), mixcheck::profileOf(chord(60, even, 0.25), kSr));
  expect(std::any_of(flat.begin(), flat.end(), [](const Finding& f) { return f.kind == Kind::RefRange && std::fabs(f.amount + 12.04) < 0.5; }), "less contrast between its quiet and loud parts");
  const auto brief = mixcheck::against(of(chord(20, even)), mixcheck::profileOf(chord(20, even, 0.25), kSr));
  expect(std::none_of(brief.begin(), brief.end(), [](const Finding& f) { return f.kind == Kind::RefRange; }), "which a short piece cannot tell");
  expect(mixcheck::against(of(AudioBuffer(2, kSr * 40)), ref).empty() && mixcheck::against(dark, mixcheck::Profile{}).empty(), "silence is compared with nothing");
  AudioBuffer both = chord(20, even), one(1, both.frames);
  for (size_t i = 0; i < one.frames; ++i) one.at(0, i) = both.at(0, i);
  const auto p1 = mixcheck::profileOf(one, kSr), p2 = mixcheck::profileOf(both, kSr);
  expect(std::fabs(p1.loudness - p2.loudness) < 0.01 && std::fabs(p1.tones[1] - p2.tones[1]) < 0.01, "a mono file measures like the same sound on both sides");
  const auto r = checked(song(1), chord(20, even));
  expect(std::fabs(r.profile.loudness - r.loudness) < 1e-9 && r.profile.seconds == 20, "a measured song brings what is compared");
}

void oneTrackInMono() {
  const auto share = [](ObjectId id, float level, float mono, bool reverb = false) {
    mixcheck::Share a;
    a.track = id, a.reverb = reverb;
    a.steps.resize(50);
    for (auto& s : a.steps) s.left = s.right = level, s.mono = mono;
    return a;
  };
  const auto f = mixcheck::trackMono({share(1, 1, 2), share(2, 0.1f, 0.01f), share(3, 0.1f, 0.1f), share(4, 0.1f, 0.001f, true), share(5, 0.0001f, 0)});
  expect(f.size() == 1 && f[0].kind == Kind::TrackMono && f[0].track == 2 && std::fabs(f[0].amount - 13.01) < 0.05, "one track cancels itself out; a wide one, a reverb and one too soft to matter do not count");
  expect(!f.empty() && mixcheck::keyOf(f[0], {}) == "trackmono/2", "known by its track");
  const auto gone = mixcheck::trackMono({share(1, 1, 2), share(2, 0.1f, 0)});
  expect(gone.size() == 1 && gone[0].amount == mixcheck::kMaxMonoLoss, "a track that is gone altogether");
}

}  // namespace

int main() {
  oneTrackInMono();
  reference();
  intended();
  reverb();
  meter();
  sharing();
  covered();
  edges();
  mono();
  drop();
  bars();
  dull();
  lows();
  rooms();
  ways();
  levels();
  ending();
  rendered();
  routes();
  return finish();
}
