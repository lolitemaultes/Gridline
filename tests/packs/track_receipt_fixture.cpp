// Gridline - K-321 (0.8.0): projects for the Track Receipt window's app tests and screenshots.
//   gridline_track_receipt_fixture <dir> <kind> [<config dir>]
// kind: unmeasured (a third-party plugin plays a licensed stem: "Not measured"), entered (the same with
// parts and a length typed for it), areas (entered with markers: the areas section, K-321o), compare (entered with Master used longer, K-321j), heard (a part read but
// not heard, K-321h), listen (K-321i: a file cut from a licensed stem, 2 semitones up, under a plain name;
// the stem in <dir>/licensed), detail (transformed uses: pitch, reverse, chops, effects), crumb (a
// render of an edit of a stem). Writes <dir>/<kind>.json and the audio files beside it; with a config
// dir, also <config dir>/plugin-cache.json naming the plugin, as a scan on that computer would.
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>
#include "../../src/core/ReceiptEntered.h"
#include "../../src/core/ReceiptOrigin.h"
#include "../../src/host/PluginScan.h"
#include "track_receipt_projects.h"

using namespace gl;

namespace {
const char* kPlugin = "vst3:00000000000000000000000000000001";
// (the shared project helpers come with the tests' own; a fixture uses none of those)
// A file shaped like music (a hit every beat at 120 bpm, a swell over each 8 s phrase), so its waveform reads as one
// in screenshots; every moment still sounds.
std::vector<float> musicSamples(double seconds) {
  const int rate = prj::kRate;
  const size_t n = static_cast<size_t>(seconds * rate);
  std::vector<float> x(n);
  uint32_t seed = 12345;
  for (size_t i = 0; i < n; ++i) {
    const double t = static_cast<double>(i) / rate, beat = std::fmod(t, 0.5);
    seed = seed * 1664525u + 1013904223u;
    const double noise = (static_cast<double>(seed >> 8) / 16777216.0 - 0.5) * 0.1;
    const double env = (0.12 + 0.8 * std::exp(-beat / 0.09)) * (0.65 + 0.35 * std::sin(2 * 3.141592653589793 * t / 8.0));
    x[i] = static_cast<float>(env * (std::sin(2 * 3.141592653589793 * (110.0 + 20.0 * t) * t) + noise));
  }
  return x;
}
// K-321i: a melody (notes of 0.25 s with five harmonics) over a kick every 0.5 s, as the fingerprint test's recordings.
std::vector<float> melody(double seconds, unsigned seed) {
  std::mt19937 rng(seed);
  std::uniform_int_distribution<int> note(0, 24);
  const double rate = prj::kRate, pi = 3.141592653589793;
  std::vector<float> x(static_cast<size_t>(seconds * rate));
  double f = 220;
  for (size_t i = 0; i < x.size(); ++i) {
    const double t = static_cast<double>(i) / rate;
    if (i % static_cast<size_t>(0.25 * rate) == 0) f = 220.0 * std::exp2(note(rng) / 12.0);
    double v = 0;
    for (int h = 1; h <= 5; ++h) v += std::sin(2 * pi * f * h * t) / h;
    v *= 0.25 * std::exp(-std::fmod(t, 0.25) * 6);
    const double kt = std::fmod(t, 0.5);
    x[i] = static_cast<float>(v + 0.4 * std::sin(2 * pi * 60 * kt) * std::exp(-kt * 30));
  }
  return x;
}
std::string writeMono(const std::string& dir, const std::string& name, const std::vector<float>& x) {
  const int rate = prj::kRate;
  AudioBuffer b(2, x.size());
  for (size_t i = 0; i < x.size(); ++i) b.at(0, i) = b.at(1, i) = x[i];
  const std::string path = (std::filesystem::path(dir) / name).string();
  writeWav(path, b, rate, 16);
  return path;
}
std::string musicFile(const std::string& dir, const std::string& name, double seconds) { return writeMono(dir, name, musicSamples(seconds)); }

void unused() { (void)&prj::writeFile, (void)&finish, (void)&prj::run, (void)&prj::secondsOf, (void)&prj::within; }
}

int main(int argc, char** argv) {
  using namespace prj;
  (void)&unused;
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s <dir> unmeasured|entered|areas|compare|heard|listen|detail|crumb [<config dir>]\n", argv[0]);
    return 2;
  }
  const std::string dir = argv[1], kind = argv[2];
  std::filesystem::create_directories(dir);
  if (argc > 3) {  // the plugin as a scan names it
    std::filesystem::create_directories(argv[3]);
    host::ScanResult r;
    r.format = "vst3", r.bundle = dir + "/Sample Box.vst3", r.ok = true;
    host::ScannedClass c;
    c.uid = std::string(kPlugin).substr(5), c.name = "Sample Box", c.vendor = "Test Audio", c.instrument = true, c.outputChannels = 2;
    r.classes.push_back(c);
    host::ScanCache cache(std::string(argv[3]) + "/plugin-cache.json");
    cache.put(r);
    cache.markScanned("vst3");
    if (!cache.save()) return 1;
  }
  const std::string m = musicFile(dir, nameA("Master"), 20.0), d = musicFile(dir, nameA("Drums"), 12.0);
  Song s = base();
  const ObjectId cm = audioChannel(s, m, "Master");
  for (int i = 0; i < 4; ++i) addClip(s, cm, 1.0, 3.0, 2.0 * i, 0);
  const ObjectId lead = addChannel(s, kPlugin, d, "Lead");
  addNotes(s, lead, {{0.0, 0.5}, {1.0, 0.5}, {2.0, 0.5}, {3.0, 1.0}});
  if (kind == "crumb") {
    const std::string edit = musicFile(dir, "Vox edit.wav", 6.0), bounce = musicFile(dir, "Bounce 3.wav", 4.0);
    receipt::Origin e;
    e.source = d, e.start = 2.0, e.kind = "edit";
    receipt::Origin b;
    b.source = edit, b.start = 1.0, b.kind = "render";
    receipt::writeOrigin(edit, e);
    receipt::writeOrigin(bounce, b);
    addClip(s, audioChannel(s, bounce, "Bounce"), 0.0, 2.0, 10.0, 3);
  } else if (kind == "detail") {
    s = base();
    const ObjectId lp = audioChannel(s, m, "Loop");
    for (int i = 0; i < 16; ++i) addClip(s, lp, 1.0, 3.0, 2.0 * i, 0);
    const ObjectId dr = audioChannel(s, d, "Chops");
    for (int i = 0; i < 24; ++i) {
      const ObjectId c = addClip(s, dr, 0.15 * (i % 8), 0.15 * (i % 8) + 0.15, 8.0 + 0.25 * i, 1);
      s.clip(c)->pitch = -500.0f;
      if (i % 3 == 0) s.clip(c)->reverse = true;
    }
    MixerTrack t;
    t.id = s.allocateId();
    t.name = "Grit";
    t.slots[0].plugin = defaultPluginState("gl.dist");
    t.slots[1].plugin = defaultPluginState("gl.filter");
    t.slots[2].plugin = defaultPluginState("gl.reverb");
    s.mixer.push_back(t);
    chan(s, dr).mixerTrack = t.id;
  } else if (kind == "entered" || kind == "areas" || kind == "compare") {  // parts for Lead, a length for Pad
    // compare (K-321j): the same, and Master's 1-12 s played once more (the song: 8.5 s used -> 15.5 s, over 15 s: tier 60)
    if (kind == "compare") addClip(s, cm, 1.0, 12.0, 10.0, 0);
    if (kind == "areas") {  // (at 120 bpm: 0, 4 and 6 s; Master plays in each, the longest name a marker is likely to have)
      const std::pair<int, const char*> at[] = {{0, "Intro"}, {8, "Verse with the long second half"}, {12, "Drop"}};
      for (const auto& [beat, name] : at) {
        Marker mk;
        mk.pos = static_cast<Tick>(beat) * s.ppq, mk.name = name;
        s.markers.push_back(mk);
      }
    }
    const ObjectId pad = addChannel(s, kPlugin, d, "Pad");
    addNotes(s, pad, {{0.0, 2.0}, {2.0, 2.0}});
    receipt::Saved sv;
    sv.files[d].uses[receipt::useKey(lead, -1)] = "0:02-0:04, 0:06-0:07";
    sv.files[d].uses[receipt::useKey(pad, -1)] = "4.5";
    s.trackReceipt = receipt::savedToJson(sv);
  } else if (kind == "heard") {  // K-321h: Master 1-3 s loud, then the Drums 0-4 s at -80 dB: 4 s read, 2 s heard
    s = base();
    addClip(s, audioChannel(s, m, "Master"), 1.0, 3.0, 0.0, 0);
    const ObjectId dq = audioChannel(s, d, "Drums (quiet)");
    chan(s, dq).gain = 0.0001f;
    addClip(s, dq, 0.0, 4.0, 4.0, 1);
  } else if (kind == "listen") {  // K-321i: 6-10 s of the stem, played 2 semitones up, as "loop 7.wav"
    std::filesystem::create_directories(dir + "/licensed");
    std::filesystem::remove(m);
    const std::vector<float> src = melody(20.0, 7);
    writeMono(dir + "/licensed", nameA("Master"), src);
    const double r = std::pow(2.0, 2.0 / 12.0), from = 6.0 * prj::kRate;
    std::vector<float> x(static_cast<size_t>(4.0 / r * prj::kRate));
    for (size_t i = 0; i < x.size(); ++i) {
      const double p = from + static_cast<double>(i) * r;
      const size_t k = static_cast<size_t>(p);
      const double f = p - static_cast<double>(k);
      x[i] = static_cast<float>(src[k] * (1.0 - f) + src[k + 1] * f);
    }
    const std::string loop = writeMono(dir, "loop 7.wav", x);
    s = base();
    addClip(s, audioChannel(s, loop, "Loop"), 0.0, 4.0 / r, 0.0, 0);
  } else if (kind != "unmeasured") {
    std::fprintf(stderr, "unknown kind %s\n", kind.c_str());
    return 2;
  }
  std::string err;
  if (!saveProject(dir + "/" + kind + ".json", s, &err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  return 0;
}
