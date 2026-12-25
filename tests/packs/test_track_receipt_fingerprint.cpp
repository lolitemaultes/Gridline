// Gridline - K-321i: recognising licensed samples by sound. A made-up "licensed" recording (a
// melody of harmonic notes over a beat) is found from an excerpt of it as it is, trimmed, pitched up
// and down (played faster or slower, as a sampler does), with the part of the original and the
// pitch; an unrelated recording is not; fingerprints round-trip on disk; the folder index reuses
// what has not changed.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <random>
#include "../../src/core/AudioBuffer.h"
#include "../../src/core/ReceiptHashes.h"
#include "../../src/core/ReceiptMatch.h"
#include "../../src/core/TrackReceipt.h"
#include "../../src/core/WavWriter.h"
#include "../../src/engine/Fingerprint.h"
#include "../Check.h"

using namespace gl;

namespace {

void check(bool ok, const char* name) { expect(ok, name); }

constexpr double kRate = 44100;

// `seconds` of a melody (notes of 0.25 s with five harmonics) over a kick every 0.5 s; `seed` picks the notes.
// `stretch` plays it slower (2: twice as long) at the same pitch, as a time stretch does.
std::vector<float> recording(double seconds, unsigned seed, double stretch = 1.0) {
  std::mt19937 rng(seed);
  // 0 to 24, the same notes with every C++ library (a uniform_int_distribution differs between them).
  auto note = [](std::mt19937& r) {
    constexpr uint32_t k = 25;
    uint64_t p = uint64_t{r()} * k;
    while (static_cast<uint32_t>(p) < (0u - k) % k) p = uint64_t{r()} * k;
    return static_cast<int>(p >> 32);
  };
  const size_t n = static_cast<size_t>(seconds * kRate);
  std::vector<float> x(n);
  double f = 220;
  const double nd = 0.25 * stretch, kd = 0.5 * stretch;
  int last = -1;
  for (size_t i = 0; i < n; ++i) {
    const double t = static_cast<double>(i) / kRate;
    if (static_cast<int>(t / nd) != last) last = static_cast<int>(t / nd), f = 220.0 * std::exp2(note(rng) / 12.0);
    const double ph = std::fmod(t, nd) / stretch;
    double v = 0;
    for (int h = 1; h <= 5; ++h) v += std::sin(2 * M_PI * f * h * t) / h;
    v *= 0.25 * std::exp(-ph * 6);
    const double kt = std::fmod(t, kd) / stretch;
    v += 0.4 * std::sin(2 * M_PI * 60 * kt) * std::exp(-kt * 30);
    x[i] = static_cast<float>(v);
  }
  return x;
}

// x[a, b) seconds played `semis` semitones up (faster), as a sampler pitches.
std::vector<float> excerpt(const std::vector<float>& x, double a, double b, double semis = 0) {
  const double sp = std::exp2(semis / 12.0);
  std::vector<float> y;
  for (double pos = a * kRate; pos < b * kRate - 1; pos += sp) {
    const size_t i = static_cast<size_t>(pos);
    const double fr = pos - static_cast<double>(i);
    y.push_back(static_cast<float>(x[i] * (1 - fr) + x[i + 1] * fr));
  }
  return y;
}

void testMatch() {
  const std::vector<float> lic = recording(20.0, 7), other = recording(8.0, 99);
  fp::Index ix;
  fp::Entry e;
  e.name = "Licensed.wav", e.sha256 = std::string(64, 'a');
  e.print = fp::analyse(lic.data(), lic.size(), kRate);
  check(e.print.frames > 800 && e.print.marks.size() > 1000, "a 20 s recording has a fingerprint (frames and landmarks)");
  ix.add(e);
  struct Case {
    const char* name;
    double a, b, semis;
  } cases[] = {{"as it is, trimmed to 6-10 s", 6.0, 10.0, 0}, {"pitched up 2 semitones", 6.0, 10.0, 2.0}, {"pitched down 3 semitones", 3.0, 9.0, -3.0}};
  for (const Case& c : cases) {
    const std::vector<float> q = excerpt(lic, c.a, c.b, c.semis);
    const std::vector<fp::Match> ms = ix.query(fp::analyse(q.data(), q.size(), kRate));
    const fp::Match* m = ms.empty() ? nullptr : &ms[0];
    if (m) std::printf("# %s: score %.2f votes %d ref %.2f-%.2f semis %.2f scale %.3f\n", c.name, m->score, m->votes, m->refA, m->refB, m->semitones, m->scale);
    char msg[160];
    std::snprintf(msg, sizeof msg, "found %s: at least 80 %% sure, the part of the original (within 0.15 s), its pitch", c.name);
    check(m && m->score >= 0.8 && std::fabs(m->refA - c.a) < 0.15 && std::fabs(m->refB - c.b) < 0.15 && std::fabs(m->semitones - c.semis) < 0.4 &&
              std::fabs(m->scale - std::exp2(c.semis / 12.0)) < 0.05,
          msg);
  }
  const std::vector<fp::Match> none = ix.query(fp::analyse(other.data(), other.size(), kRate));
  if (!none.empty()) std::printf("# unrelated: score %.2f votes %d\n", none[0].score, none[0].votes);
  check(none.empty(), "an unrelated recording is not proposed");
  const std::vector<float> silence(static_cast<size_t>(4 * kRate), 0.0f);
  check(ix.query(fp::analyse(silence.data(), silence.size(), kRate)).empty(), "silence matches nothing");
}

void testDisk(const std::string& dir) {
  namespace fs = std::filesystem;
  fs::create_directories(dir + "/lib/sub");
  auto wav = [](const std::string& path, const std::vector<float>& x) {
    AudioBuffer b(2, x.size());
    for (size_t i = 0; i < x.size(); ++i) b.at(0, i) = b.at(1, i) = x[i];
    writeWav(path, b, static_cast<int>(kRate), 16);
  };
  wav(dir + "/lib/Licensed one.wav", recording(10.0, 7));
  wav(dir + "/lib/sub/Licensed two.wav", recording(10.0, 8));
  fp::Index a = fp::buildIndex(dir + "/lib", dir + "/fp");
  size_t fps = 0;
  for (const auto& de : fs::directory_iterator(dir + "/fp")) fps += de.path().extension() == ".fp" ? 1 : 0;
  check(a.files().size() == 2 && fps == 2, "the folder index: every audio file of the folder (and below), one .fp each");
  fp::Entry back;
  check(fp::loadPrint(dir + "/fp/" + a.files()[0].sha256 + ".fp", back) && back.print.spec == a.files()[0].print.spec &&
            back.print.marks.size() == a.files()[0].print.marks.size() && back.name == a.files()[0].name,
        "a fingerprint reads back as it was written");
  const auto t0 = fs::last_write_time(dir + "/fp/" + a.files()[0].sha256 + ".fp");
  fp::Index b = fp::buildIndex(dir + "/lib", dir + "/fp");
  check(b.files().size() == 2 && fs::last_write_time(dir + "/fp/" + a.files()[0].sha256 + ".fp") == t0, "built again: unchanged files are not analysed again");
  check(fp::loadIndex(dir + "/fp").files().size() == 2, "the index loads without looking at the folder");
  const std::vector<float> q = excerpt(recording(10.0, 8), 2.0, 5.0, 1.0);
  const std::vector<fp::Match> ms = b.query(fp::analyse(q.data(), q.size(), kRate));
  check(!ms.empty() && b.files()[static_cast<size_t>(ms[0].file)].name == "Licensed two.wav", "the right file of the folder is found");
  {  // K-321i: the Files page asks the cache only (the picker does not read whole files)
    gl::receipt::HashCache hc("");
    const std::string one = dir + "/lib/Licensed one.wav";
    const bool before = hc.cached(one).empty();
    const std::string h = hc.get(one);
    check(before && !h.empty() && hc.cached(one) == h && hc.hashed() == 1, "a hash from the cache only: none before it was read, the same after");
  }
  fs::remove(dir + "/lib/sub/Licensed two.wav");
  fp::buildIndex(dir + "/lib", dir + "/fp");
  check(fp::loadIndex(dir + "/fp").files().size() == 1, "built again: a file gone from the folder leaves the index");
}

// A used match counts the matched part of the licensed original for the project file (no path of
// the licensed file is kept); turned down, it is not offered again; the project keeps it all.
void testUse() {
  using namespace gl::receipt;
  const std::string kH(64, 'f'), kLic(64, 'a');
  const std::string licName = "Test Artist-Made Up Song-Master--120.00bpm-Am-[Clearance Required].wav";
  Measurement m;
  m.mode = "song";
  FileIn f;
  f.path = "/p/loop 7.wav", f.seconds = 4.0, f.hash = kH;
  m.files.push_back(f);
  Use u;
  u.file = f.path, u.owner = 5, u.where = "Playlist track 1, audio clip", u.ranges = {{0, 4}}, u.measured = true, u.plays = 1;
  m.uses.push_back(u);
  check(build(m, {}, "p").songs.empty(), "before: a file of no known song counts for none");
  MatchRec rec;
  rec.licensed = kLic, rec.name = licName, rec.a = 12, rec.b = 16, rec.qa = 0, rec.qb = 4, rec.score = 0.93, rec.date = "2026-12-18";
  Saved s;
  check(proposeMatch(s, kH, rec) && build(m, s, "p").songs.empty(), "a proposal changes nothing by itself");
  useMatch(s, kH);
  const Report r = build(m, s, "p");
  const SongRow* sr = r.songs.empty() ? nullptr : &r.songs[0];
  check(sr && sr->title == "Made Up Song" && sr->timelines.size() == 1 && sr->timelines[0].used.size() == 1 &&
            std::fabs(sr->timelines[0].used[0].a - 12) < 1e-6 && std::fabs(sr->timelines[0].used[0].b - 16) < 1e-6,
        "used: the file counts 0:12-0:16 of the licensed song");
  check(sr && sr->sourceName == licName, "its original is shown by the licensed file's name, not its hash");
  check(savedToJson(s).find("/") == std::string::npos || savedToJson(s).find(licName) != std::string::npos, "the project keeps the licensed file's name and hash");
  check(savedFromJson(savedToJson(s)) == s, "the project reads the match back as it wrote it");
  rejectMatch(s, kH);
  check(build(m, s, "p").songs.empty() && s.origins.count(kH) == 0, "turned down: counts for none again, its origin gone");
  check(!proposeMatch(s, kH, rec), "a match turned down is not offered again");
  MatchRec other = rec;
  other.licensed = std::string(64, 'b');
  check(proposeMatch(s, kH, other), "another licensed file can still be proposed");
}

// Which project files Calculate listens to: only those of no known song, each once.
void testCandidates() {
  using namespace gl::receipt;
  Measurement m;
  auto add = [&](const std::string& path, const std::string& hash, bool exists = true, bool derived = false) {
    FileIn f;
    f.path = path, f.hash = hash, f.exists = exists, f.derived = derived;
    m.files.push_back(f);
  };
  add("/p/loop.wav", std::string(64, '1'));
  add("/p/Artist-Song-Drums--90.00bpm-C-[Clearance Required].wav", std::string(64, '2'));
  add("/p/render.wav", std::string(64, '3'), true, true);
  add("/p/gone.wav", std::string(64, '4'), false);
  add("/p/unhashed.wav", "");
  add("/p/copy of loop.wav", std::string(64, '1'));
  add("/p/renamed.wav", std::string(64, '5'));
  add("/p/proposed.wav", std::string(64, '6'));
  add("/p/turned down.wav", std::string(64, '7'));
  Saved s;
  s.names[std::string(64, '5')] = "Artist-Song-Bass--90.00bpm-C-[Clearance Required].wav";
  MatchRec r;
  r.licensed = std::string(64, 'a'), r.name = "x.wav", r.b = 1, r.qb = 1;
  proposeMatch(s, std::string(64, '6'), r);
  proposeMatch(s, std::string(64, '7'), r);
  rejectMatch(s, std::string(64, '7'));
  std::string got;
  for (const ListenFile& f : listenCandidates(m, s)) got += f.path + ";";
  check(got == "/p/loop.wav;/p/turned down.wav;", "listens to files of no known song, each once");
  if (got != "/p/loop.wav;/p/turned down.wav;") std::printf("# got %s\n", got.c_str());
}

// As the plan asks: quieter, time-stretched at the same pitch, under another recording, through a
// lossy-like copy; and 200 unrelated loops are never proposed.
void testRobust() {
  const std::vector<float> lic = recording(20.0, 7);
  fp::Index ix;
  fp::Entry e;
  e.name = "Licensed.wav", e.sha256 = std::string(64, 'a');
  e.print = fp::analyse(lic.data(), lic.size(), kRate);
  ix.add(e);
  auto best = [&](const std::vector<float>& q) {
    const std::vector<fp::Match> ms = ix.query(fp::analyse(q.data(), q.size(), kRate));
    return ms.empty() ? fp::Match{} : ms[0];
  };
  std::vector<float> q = excerpt(lic, 6.0, 10.0);
  for (float& v : q) v *= 0.25f;  // -12 dB
  fp::Match m = best(q);
  check(m.file == 0 && std::fabs(m.refA - 6.0) < 0.15 && std::fabs(m.refB - 10.0) < 0.15, "12 dB quieter: found, the same part");
  for (double k : {0.9, 1.25}) {  // the same notes, slower or faster, at the same pitch
    const std::vector<float> st = recording(20.0 * k, 7, k);
    const std::vector<float> sq = excerpt(st, 6.0 * k, 10.0 * k);
    m = best(sq);
    std::printf("# stretched %.2f: score %.2f ref %.2f-%.2f semis %.2f scale %.3f\n", k, m.score, m.refA, m.refB, m.semitones, m.scale);
    char msg[120];
    std::snprintf(msg, sizeof msg, "time-stretched %.2fx at the same pitch: found, the part, no pitch change", k);
    check(m.file == 0 && std::fabs(m.refA - 6.0) < 0.3 && std::fabs(m.refB - 10.0) < 0.3 && std::fabs(m.semitones) < 0.4 && std::fabs(m.scale - 1.0 / k) < 0.05, msg);
  }
  {  // 4 s of it under another recording at the same level
    const std::vector<float> other = recording(8.0, 42);
    std::vector<float> mix = other;
    const std::vector<float> part = excerpt(lic, 6.0, 10.0);
    for (size_t i = 0; i < part.size(); ++i) mix[static_cast<size_t>(2.0 * kRate) + i] += part[i];
    m = best(mix);
    std::printf("# in a mix: score %.2f ref %.2f-%.2f query %.2f-%.2f\n", m.score, m.refA, m.refB, m.queryA, m.queryB);
    check(m.file == 0 && std::fabs(m.refA - 6.0) < 0.5 && std::fabs(m.refB - 10.0) < 0.5 && std::fabs(m.queryA - 2.0) < 0.5,
          "a span in a mix: found where it plays, the part of the original");
  }
  {  // a lossy-like copy (no encoder here): low-passed at about 7 kHz, noise at -40 dB, 8-bit steps
    std::vector<float> lq = excerpt(lic, 6.0, 10.0);
    std::mt19937 rng(3);
    std::normal_distribution<float> noise(0.0f, 0.01f);
    float y = 0;
    for (float& v : lq) y += 0.65f * (v - y), v = std::round((y + noise(rng)) * 127.0f) / 127.0f;
    m = best(lq);
    check(m.file == 0 && std::fabs(m.refA - 6.0) < 0.15 && m.score >= fp::kMinScore, "a lossy-like copy: found");
  }
  int falses = 0;
  double worst = 0;
  for (unsigned seed = 1000; seed < 1200; ++seed) {
    const std::vector<float> loop = recording(2.0, seed);
    const std::vector<fp::Match> ms = ix.query(fp::analyse(loop.data(), loop.size(), kRate), 0.0);
    if (!ms.empty()) worst = std::max(worst, ms[0].score);
    falses += !ix.query(fp::analyse(loop.data(), loop.size(), kRate)).empty();
  }
  std::printf("# 200 unrelated loops: %d proposed, best score %.2f\n", falses, worst);
  check(falses == 0, "200 unrelated 2 s loops: none proposed (at least 80 % sure)");
}

}  // namespace

int main() {
  const std::string dir = (std::filesystem::temp_directory_path() / "gl_receipt_fp").string();
  std::filesystem::remove_all(dir);
  testMatch();
  testRobust();
  testDisk(dir);
  testUse();
  testCandidates();
  std::filesystem::remove_all(dir);
  return finish();
}
