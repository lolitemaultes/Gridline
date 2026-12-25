// Gridline - K-321i: fingerprints (see Fingerprint.h).
#include "Fingerprint.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <tuple>
#include "../core/Sha256.h"
#include "Fft.h"
#include "Sample.h"
#include "TrackReceiptPass.h"

namespace gl::fp {

namespace fs = std::filesystem;

namespace {

constexpr double kTargetRate = 11025.0;
constexpr int kN = 1024, kHop = 256;
constexpr double kMinHz = 110.0;
constexpr int kPeaksPerFrame = 5;
constexpr int kFanFrames = 40;  // how far after a peak its partners may be
constexpr int kFan = 6;         // partners looked at per peak
constexpr int kMaxDf = 60;      // bins between partners
constexpr int kMinVotes = 6;
constexpr int kScaleCells = 3;  // vote cells (1/24 octave each) either side searched for the scale
constexpr double kAgree = 0.5;  // a stretch agrees where its smoothed correlation is at least this

uint8_t toByte(double db) { return static_cast<uint8_t>(std::clamp(std::lround((db + 100.0) * 2.0), 0L, 255L)); }

uint32_t hashOf(int d2, int d3, int t1, int t2, int t3) {
  const double r = static_cast<double>(t2 - t1) / static_cast<double>(std::max(1, t3 - t1));
  const uint32_t q = static_cast<uint32_t>(std::clamp(static_cast<int>(r * 32.0), 0, 31));
  return static_cast<uint32_t>(d2 + 64) << 12 | static_cast<uint32_t>(d3 + 64) << 5 | q;
}

}  // namespace

Print analyse(const float* mono, size_t n, double rate) {
  Print p;
  if (!mono || n == 0 || rate <= 0) return p;
  // About 11 kHz: an average over each `d` samples (enough against aliasing for peaks under 3.5 kHz).
  const size_t d = std::max<size_t>(1, static_cast<size_t>(std::lround(rate / kTargetRate)));
  const double r = rate / static_cast<double>(d);
  std::vector<float> x(n / d);
  for (size_t i = 0; i < x.size(); ++i) {
    float s = 0;
    for (size_t k = 0; k < d; ++k) s += mono[i * d + k];
    x[i] = s / static_cast<float>(d);
  }
  p.frameSeconds = kHop / r;
  if (x.size() < static_cast<size_t>(kN)) x.resize(kN, 0.0f);
  p.frames = static_cast<int>((x.size() - kN) / kHop) + 1;
  p.spec.assign(static_cast<size_t>(p.frames) * kBins, 0);
  std::vector<float> win(kN);
  for (int i = 0; i < kN; ++i) win[static_cast<size_t>(i)] = static_cast<float>(0.5 - 0.5 * std::cos(2 * 3.14159265358979323846 * i / kN));
  std::vector<std::complex<float>> buf(kN);
  std::vector<double> mag(kN / 2 + 1);
  std::vector<double> db(static_cast<size_t>(p.frames) * kBins);
  for (int t = 0; t < p.frames; ++t) {
    for (int i = 0; i < kN; ++i) buf[static_cast<size_t>(i)] = {x[static_cast<size_t>(t * kHop + i)] * win[static_cast<size_t>(i)], 0.0f};
    fft::transform(buf);
    for (int k = 0; k <= kN / 2; ++k) mag[static_cast<size_t>(k)] = std::norm(buf[static_cast<size_t>(k)]);
    for (int b = 0; b < kBins; ++b) {  // the power at the bin's centre, between the two FFT bins around it
      const double hz = kMinHz * std::exp2(static_cast<double>(b) / kBinsPerOctave);
      const double fk = hz * kN / r;
      const size_t k0 = static_cast<size_t>(fk);
      const double fr = fk - static_cast<double>(k0);
      const double pw = k0 + 1 < mag.size() ? mag[k0] * (1 - fr) + mag[k0 + 1] * fr : 0.0;
      const double v = 10.0 * std::log10(pw / (kN * kN / 4.0) + 1e-10);
      db[static_cast<size_t>(t) * kBins + static_cast<size_t>(b)] = v;
      p.spec[static_cast<size_t>(t) * kBins + static_cast<size_t>(b)] = toByte(v);
    }
  }
  // Peaks: the loudest in their neighbourhood, over the frame's mean, a few per frame.
  std::vector<std::vector<int>> peaks(static_cast<size_t>(p.frames));
  for (int t = 0; t < p.frames; ++t) {
    const double* row = &db[static_cast<size_t>(t) * kBins];
    double mean = 0;
    for (int b = 0; b < kBins; ++b) mean += row[b];
    mean /= kBins;
    std::vector<std::pair<double, int>> cand;
    for (int b = 0; b < kBins; ++b) {
      const double v = row[b];
      if (v < mean + 6.0 || v < -80.0) continue;
      bool top = true;
      for (int dt = -3; dt <= 3 && top; ++dt) {
        const int tt = t + dt;
        if (tt < 0 || tt >= p.frames) continue;
        for (int df = -4; df <= 4; ++df) {
          const int bb = b + df;
          if ((dt || df) && bb >= 0 && bb < kBins && db[static_cast<size_t>(tt) * kBins + static_cast<size_t>(bb)] > v) {
            top = false;
            break;
          }
        }
      }
      if (top) cand.push_back({v, b});
    }
    std::sort(cand.begin(), cand.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (size_t i = 0; i < cand.size() && i < static_cast<size_t>(kPeaksPerFrame); ++i) peaks[static_cast<size_t>(t)].push_back(cand[i].second);
  }
  // Triplets: each peak with pairs of the next few peaks after it.
  for (int t1 = 0; t1 < p.frames; ++t1)
    for (int f1 : peaks[static_cast<size_t>(t1)]) {
      std::vector<std::pair<int, int>> next;  // (t, f)
      for (int t = t1 + 1; t < std::min(p.frames, t1 + kFanFrames) && next.size() < static_cast<size_t>(kFan); ++t)
        for (int f : peaks[static_cast<size_t>(t)])
          if (std::abs(f - f1) <= kMaxDf && next.size() < static_cast<size_t>(kFan)) next.push_back({t, f});
      for (size_t i = 0; i < next.size(); ++i)
        for (size_t j = i + 1; j < next.size(); ++j) {
          if (next[j].first <= next[i].first) continue;
          Landmark m;
          m.hash = hashOf(next[i].second - f1, next[j].second - f1, t1, next[i].first, next[j].first);
          m.t = t1, m.f = static_cast<int16_t>(f1), m.dt = static_cast<int16_t>(next[j].first - t1);
          p.marks.push_back(m);
        }
    }
  return p;
}

Print analyseFile(const std::string& path) {
  SamplePtr s = sampleCache().get(path);
  if (!s || s->frames() == 0) return {};
  std::vector<float> mono(s->frames());
  for (size_t i = 0; i < mono.size(); ++i) mono[i] = 0.5f * (s->left[i] + s->right[i]);
  return analyse(mono.data(), mono.size(), s->sampleRate);
}

void Index::add(Entry e) {
  for (Entry& x : files_)
    if (!e.sha256.empty() && x.sha256 == e.sha256) {
      x.path = e.path, x.name = e.name, x.size = e.size, x.mtime = e.mtime;
      return;
    }
  const int id = static_cast<int>(files_.size());
  for (const Landmark& m : e.print.marks) postings_[m.hash].push_back(Posting{id, m.t, m.f, m.dt});
  files_.push_back(std::move(e));
}

size_t Index::bytes() const {
  size_t b = 0;
  for (const Entry& e : files_) b += e.print.spec.size() + e.print.marks.size() * sizeof(Landmark);
  return b;
}

std::vector<Match> Index::query(const Print& q, double minScore) const {
  std::vector<Match> out;
  // Votes: (file, log time scale in 1/24 octaves, bin shift, offset in 4-frame steps).
  struct Key {
    int file, scale, shift, offset;
    bool operator<(const Key& o) const { return std::tie(file, scale, shift, offset) < std::tie(o.file, o.scale, o.shift, o.offset); }
  };
  std::map<Key, int> votes;
  for (const Landmark& m : q.marks) {
    auto it = postings_.find(m.hash);
    if (it == postings_.end() || m.dt <= 0) continue;
    for (const Posting& p : it->second) {
      const double s = static_cast<double>(p.dt) / m.dt;  // (licensed frames per query frame)
      if (s < 0.5 || s > 2.0) continue;
      const int ls = static_cast<int>(std::lround(std::log2(s) * 24.0));
      const double off = p.t - std::exp2(ls / 24.0) * m.t;
      ++votes[Key{p.file, ls, p.f - m.f, static_cast<int>(std::lround(off / 4.0))}];
    }
  }
  std::map<int, std::pair<Key, int>> best;  // per file
  for (const auto& [k, n] : votes) {
    // Neighbouring offset cells count together (an offset on a cell's edge).
    int sum = n;
    for (int d : {-1, 1})
      if (auto it = votes.find(Key{k.file, k.scale, k.shift, k.offset + d}); it != votes.end()) sum += it->second;
    auto b = best.find(k.file);
    if (b == best.end() || sum > b->second.second) best[k.file] = {k, sum};
  }
  for (const auto& [file, kv] : best) {
    const auto& [k, n] = kv;
    if (n < kMinVotes) continue;
    const Print& r = files_[static_cast<size_t>(file)].print;
    // The pairs of frames (query, licensed) that voted for this shift, at this scale or the next.
    std::vector<std::pair<double, double>> pairs;
    for (const Landmark& m : q.marks) {
      auto it = postings_.find(m.hash);
      if (it == postings_.end() || m.dt <= 0) continue;
      for (const Posting& p : it->second)
        if (p.file == file && p.f - m.f == k.shift && std::abs(std::lround(std::log2(static_cast<double>(p.dt) / m.dt) * 24.0) - k.scale) <= kScaleCells)
          pairs.push_back({static_cast<double>(m.t), static_cast<double>(p.t)});
    }
    if (pairs.empty()) continue;
    // The correlation of each query frame with the licensed frame it lands on (scale s, offset o).
    auto along = [&, k = k](double s, double o) {
      std::vector<double> c(static_cast<size_t>(q.frames), -2.0);
      for (int t = 0; t < q.frames; ++t) {
        const int tr = static_cast<int>(std::lround(o + s * t));
        if (tr < 0 || tr >= r.frames) continue;
        double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
        int cnt = 0;
        for (int b = 0; b < kBins; ++b) {
          const int br = b + k.shift;
          if (br < 0 || br >= kBins) continue;
          const double x = q.spec[static_cast<size_t>(t) * kBins + static_cast<size_t>(b)], y = r.spec[static_cast<size_t>(tr) * kBins + static_cast<size_t>(br)];
          sa += x, sb += y, saa += x * x, sbb += y * y, sab += x * y, ++cnt;
        }
        if (cnt < kBins / 2) continue;
        const double va = saa - sa * sa / cnt, vb = sbb - sb * sb / cnt;
        if (va < 1e-6 || vb < 1e-6) continue;  // (silence: no say)
        double cf = (sab - sa * sb / cnt) / std::sqrt(va * vb);
        // Under other sounds (a mix): the licensed frame's louder half of the bins, where it is
        // heard over them, still follows it. Its correlation there counts when it is the better.
        const double mean = sb / cnt;
        double ta = 0, tb = 0, taa = 0, tbb = 0, tab = 0;
        int tn = 0;
        for (int b = 0; b < kBins; ++b) {
          const int br = b + k.shift;
          if (br < 0 || br >= kBins) continue;
          const double y = r.spec[static_cast<size_t>(tr) * kBins + static_cast<size_t>(br)];
          if (y <= mean) continue;
          const double x = q.spec[static_cast<size_t>(t) * kBins + static_cast<size_t>(b)];
          ta += x, tb += y, taa += x * x, tbb += y * y, tab += x * y, ++tn;
        }
        if (tn >= 8) {
          const double ua = taa - ta * ta / tn, ub = tbb - tb * tb / tn;
          if (ua > 1e-6 && ub > 1e-6) cf = std::max(cf, (tab - ta * tb / tn) / std::sqrt(ua * ub));
        }
        c[static_cast<size_t>(t)] = cf;
      }
      return c;
    };
    auto offsetFor = [&](double s) {  // the median of the pairs' offsets at this scale
      std::vector<double> offs;
      offs.reserve(pairs.size());
      for (const auto& [tq, tr] : pairs) offs.push_back(tr - s * tq);
      std::nth_element(offs.begin(), offs.begin() + static_cast<long>(offs.size() / 2), offs.end());
      return offs[offs.size() / 2];
    };
    // The scale, refined over the neighbouring vote cells in 0.25 % steps (a frame's jitter in the
    // peaks' time gaps spreads the votes over a few cells).
    double s = std::exp2(k.scale / 24.0), o = offsetFor(s), bestMean = -2;
    std::vector<double> corr;
    for (double ls = (k.scale - kScaleCells) / 24.0; ls <= (k.scale + kScaleCells) / 24.0 + 1e-9; ls += std::log2(1.0025)) {
      const double sc = std::exp2(ls), oc = offsetFor(sc);
      std::vector<double> c = along(sc, oc);
      double sum = 0;
      int cnt = 0;
      for (double v : c)
        if (v > -2) sum += v, ++cnt;
      const double mean = cnt ? sum / cnt : -1;
      if (mean > bestMean) bestMean = mean, s = sc, o = oc, corr = std::move(c);
    }
    // The matched stretch: the longest run where the correlation, averaged over about half a second,
    // agrees (frames of silence on both sides have no say: they neither break a run nor count).
    const int half = std::max(1, static_cast<int>(std::lround(0.25 / q.frameSeconds)));
    std::vector<double> smooth(corr.size(), -2.0);
    for (int t = 0; t < q.frames; ++t) {
      double sm = 0;
      int n2 = 0;
      for (int u = std::max(0, t - half); u <= std::min(q.frames - 1, t + half); ++u)
        if (corr[static_cast<size_t>(u)] > -2.0) sm += corr[static_cast<size_t>(u)], ++n2;
      if (n2 * 2 > half) smooth[static_cast<size_t>(t)] = sm / n2;
    }
    int a = -1, b = -1;
    for (int t = 0, start = -1, last = -1; t <= q.frames; ++t) {
      const double v = t < q.frames ? smooth[static_cast<size_t>(t)] : 0.0;
      if (v <= -2.0) continue;
      if (v >= kAgree) {
        if (start < 0) start = t;
        last = t;
      } else {
        if (start >= 0 && last - start > b - a) a = start, b = last;
        start = -1;
      }
    }
    if (a < 0 || (b + 1 - a) * q.frameSeconds < kMinSeconds) continue;
    double sum = 0;
    int cnt = 0;
    for (int t = a; t <= b; ++t)
      if (corr[static_cast<size_t>(t)] > -2.0) sum += corr[static_cast<size_t>(t)], ++cnt;
    const double score = cnt ? sum / cnt : 0.0;
    if (score < minScore) continue;
    Match m;
    m.file = file, m.votes = n, m.score = score;
    m.queryA = a * q.frameSeconds, m.queryB = (b + 1) * q.frameSeconds;
    m.refA = std::max(0.0, (o + s * a) * r.frameSeconds), m.refB = std::min(r.seconds(), (o + s * (b + 1)) * r.frameSeconds);
    m.scale = s * r.frameSeconds / std::max(1e-9, q.frameSeconds);
    m.semitones = -static_cast<double>(k.shift) / (kBinsPerOctave / 12.0);
    out.push_back(m);
  }
  std::sort(out.begin(), out.end(), [](const Match& x, const Match& y) { return x.score > y.score; });
  return out;
}

namespace {
constexpr char kMagic[8] = {'G', 'L', 'F', 'P', '0', '0', '0', '1'};
template <class T>
void put(std::ofstream& f, const T& v) { f.write(reinterpret_cast<const char*>(&v), sizeof v); }
template <class T>
bool get(std::ifstream& f, T& v) { return static_cast<bool>(f.read(reinterpret_cast<char*>(&v), sizeof v)); }
void putStr(std::ofstream& f, const std::string& s) {
  put(f, static_cast<uint32_t>(s.size()));
  f.write(s.data(), static_cast<std::streamsize>(s.size()));
}
bool getStr(std::ifstream& f, std::string& s) {
  uint32_t n = 0;
  if (!get(f, n) || n > (1u << 16)) return false;
  s.resize(n);
  return static_cast<bool>(f.read(s.data(), n));
}
}  // namespace

bool savePrint(const std::string& path, const Entry& e) {
  std::ofstream f(fs::u8path(path), std::ios::binary);
  f.write(kMagic, sizeof kMagic);
  putStr(f, e.path), putStr(f, e.name), putStr(f, e.sha256);
  put(f, e.size), put(f, e.mtime), put(f, e.print.frameSeconds), put(f, static_cast<int32_t>(e.print.frames));
  put(f, static_cast<uint32_t>(e.print.marks.size()));
  f.write(reinterpret_cast<const char*>(e.print.spec.data()), static_cast<std::streamsize>(e.print.spec.size()));
  f.write(reinterpret_cast<const char*>(e.print.marks.data()), static_cast<std::streamsize>(e.print.marks.size() * sizeof(Landmark)));
  return static_cast<bool>(f);
}

bool loadPrint(const std::string& path, Entry& e) {
  std::ifstream f(fs::u8path(path), std::ios::binary);
  char magic[8];
  if (!f.read(magic, sizeof magic) || std::memcmp(magic, kMagic, sizeof kMagic) != 0) return false;
  int32_t frames = 0;
  uint32_t marks = 0;
  if (!getStr(f, e.path) || !getStr(f, e.name) || !getStr(f, e.sha256) || !get(f, e.size) || !get(f, e.mtime) || !get(f, e.print.frameSeconds) ||
      !get(f, frames) || !get(f, marks) || frames < 0 || frames > (1 << 24) || marks > (1u << 26))
    return false;
  e.print.frames = frames;
  e.print.spec.resize(static_cast<size_t>(frames) * kBins);
  e.print.marks.resize(marks);
  return f.read(reinterpret_cast<char*>(e.print.spec.data()), static_cast<std::streamsize>(e.print.spec.size())) &&
         f.read(reinterpret_cast<char*>(e.print.marks.data()), static_cast<std::streamsize>(marks * sizeof(Landmark)));
}

Index loadIndex(const std::string& dir) {
  Index ix;
  std::error_code ec;
  std::vector<std::string> paths;
  for (const auto& de : fs::directory_iterator(fs::u8path(dir), ec))
    if (de.path().extension() == ".fp") paths.push_back(de.path().u8string());
  std::sort(paths.begin(), paths.end());
  for (const std::string& p : paths) {
    Entry e;
    if (loadPrint(p, e)) ix.add(std::move(e));
  }
  return ix;
}

Index buildIndex(const std::string& folder, const std::string& dir, const std::atomic<bool>* cancel, const std::function<void(double)>& progress) {
  std::error_code ec;
  fs::create_directories(fs::u8path(dir), ec);
  // What was there: by path, size and time.
  std::map<std::string, Entry> had;
  for (const auto& de : fs::directory_iterator(fs::u8path(dir), ec)) {
    Entry e;
    if (de.path().extension() == ".fp" && loadPrint(de.path().u8string(), e)) had[e.path] = std::move(e);
  }
  std::vector<fs::path> files;
  for (auto it = fs::recursive_directory_iterator(fs::u8path(folder), fs::directory_options::skip_permission_denied, ec);
       !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
    if (it->is_regular_file(ec) && receipt::isAudioName(it->path().u8string())) files.push_back(it->path());
  std::sort(files.begin(), files.end());
  Index ix;
  for (size_t i = 0; i < files.size(); ++i) {
    if (cancel && cancel->load()) break;
    if (progress) progress(static_cast<double>(i) / static_cast<double>(files.size()));
    const std::string p = files[i].u8string();
    const int64_t size = static_cast<int64_t>(fs::file_size(files[i], ec));
    const int64_t mtime = static_cast<int64_t>(fs::last_write_time(files[i], ec).time_since_epoch().count());
    if (auto h = had.find(p); h != had.end() && h->second.size == size && h->second.mtime == mtime) {
      ix.add(std::move(h->second));
      continue;
    }
    Entry e;
    e.path = p, e.name = files[i].filename().u8string(), e.size = size, e.mtime = mtime;
    e.sha256 = sha256File(p);
    e.print = analyseFile(p);
    sampleCache().trim();  // (a folder of samples is not kept decoded)
    if (e.print.frames <= 0 || e.sha256.empty()) continue;
    savePrint((fs::u8path(dir) / fs::u8path(e.sha256 + ".fp")).u8string(), e);
    ix.add(std::move(e));
  }
  if (!(cancel && cancel->load())) {  // the folder as it is now: prints of files gone from it go
    std::set<std::string> keep;
    for (const Entry& e : ix.files()) keep.insert(e.sha256 + ".fp");
    std::vector<fs::path> stale;
    for (const auto& de : fs::directory_iterator(fs::u8path(dir), ec))
      if (de.path().extension() == ".fp" && !keep.count(de.path().filename().u8string())) stale.push_back(de.path());
    for (const fs::path& p : stale) fs::remove(p, ec);
  }
  if (progress) progress(1.0);
  return ix;
}

}  // namespace gl::fp
