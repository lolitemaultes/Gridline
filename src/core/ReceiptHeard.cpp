// Gridline - K-321h: Heard, the maths (see ReceiptHeard.h).
#include "ReceiptHeard.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

namespace gl::receipt {

double heardFloorDb(const Saved& s) {
  const char* p = s.heardFloor.c_str();
  while (*p == ' ') ++p;
  if (!*p) return kHeardFloorDb;
  char* end = nullptr;
  const double v = std::strtod(p, &end);
  if (end == p || !std::isfinite(v)) return kHeardFloorDb;
  return std::clamp(v, -90.0, -20.0);
}

std::vector<float> diffWindowsDb(const std::vector<float>& a, size_t aFrames, const std::vector<float>& b, size_t bFrames, size_t channels, int rate,
                                 double win) {
  std::vector<float> out;
  const size_t n = std::max(aFrames, bFrames);
  const size_t w = std::max<size_t>(1, static_cast<size_t>(std::llround(win * std::max(1, rate))));
  if (!n || !channels) return out;
  out.reserve(n / w + 1);
  for (size_t at = 0; at < n; at += w) {
    const size_t to = std::min(n, at + w);
    double sum = 0;
    for (size_t c = 0; c < channels; ++c)
      for (size_t i = at; i < to; ++i) {
        const double x = i < aFrames ? static_cast<double>(a[c * aFrames + i]) : 0.0;
        const double y = i < bFrames ? static_cast<double>(b[c * bFrames + i]) : 0.0;
        sum += (x - y) * (x - y);
      }
    const double ms = sum / static_cast<double>((to - at) * channels);
    out.push_back(ms > 0 ? static_cast<float>(std::max(-200.0, 10.0 * std::log10(ms))) : -200.0f);
  }
  return out;
}

std::vector<char> heardWindows(const std::vector<float>& db, double floorDb) {
  std::vector<char> h(db.size());
  for (size_t i = 0; i < db.size(); ++i) h[i] = static_cast<double>(db[i]) >= floorDb ? 1 : 0;
  return h;
}

float loudestDb(const std::vector<float>& db) {
  float m = -200.0f;
  for (float v : db) m = std::max(m, v);
  return m;
}

Ranges heardSource(const std::vector<Use::Timed>& segments, const std::vector<char>& heard, double win) {
  Ranges out;
  if (win <= 0) return out;
  for (const Use::Timed& t : segments) {
    if (!(t.b > t.a)) continue;
    const long long w0 = std::max(0LL, static_cast<long long>(std::floor(t.a / win)));
    const long long w1 = std::min(static_cast<long long>(heard.size()), static_cast<long long>(std::ceil(t.b / win)));
    for (long long w = w0; w < w1; ++w) {
      if (!heard[static_cast<size_t>(w)]) continue;
      // The heard run of windows from w on, inside the segment.
      long long e = w;
      while (e + 1 < w1 && heard[static_cast<size_t>(e + 1)]) ++e;
      const double oa = std::max(t.a, static_cast<double>(w) * win), ob = std::min(t.b, static_cast<double>(e + 1) * win);
      if (ob > oa) {
        const double fa = (oa - t.a) / (t.b - t.a), fb = (ob - t.a) / (t.b - t.a);
        const double sa = t.srcA + (t.srcB - t.srcA) * fa, sb = t.srcA + (t.srcB - t.srcA) * fb;
        out.push_back({std::min(sa, sb), std::max(sa, sb)});
      }
      w = e;
    }
  }
  return unite(out);
}

namespace {

// a, cut to what b holds (both merged).
Ranges intersect(const Ranges& a, const Ranges& b) {
  Ranges out;
  for (const Range& x : a)
    for (const Range& y : b) {
      const double lo = std::max(x.a, y.a), hi = std::min(x.b, y.b);
      if (hi > lo) out.push_back({lo, hi});
    }
  return unite(out);
}

}  // namespace

Measurement heardOnly(const Measurement& m) {
  Measurement h = m;
  h.heard.ran = false;
  for (Use& u : h.uses)
    if (u.heardKnown && u.source == Use::Source::Measured) {
      u.ranges = intersect(u.heard, unite(u.ranges));  // (never more than is read)
      u.timed.clear();  // (the areas keep what is read)
    }
  return h;
}

void applyHeard(Report& read, const Report& heard, const Measurement& m) {
  if (!m.heard.ran) return;
  for (SongRow& s : read.songs) {
    if (std::find(m.heard.songs.begin(), m.heard.songs.end(), s.key) == m.heard.songs.end()) continue;
    const bool unsure = std::find(m.heard.unsilenced.begin(), m.heard.unsilenced.end(), s.key) != m.heard.unsilenced.end();
    const SongRow* h = nullptr;
    for (const SongRow& x : heard.songs)
      if (x.key == s.key) h = &x;
    s.heardUnsure = unsure;
    double secs = 0;
    for (Timeline& t : s.timelines) {
      t.heardKnown = true;
      t.heard.clear();
      if (unsure) {
        t.heard = t.used;  // (not silenced: what is read)
      } else if (h) {
        for (const Timeline& ht : h->timelines)
          if (ht.part == t.part) t.heard = intersect(ht.used, t.used);
      }
      t.heardSeconds = total(t.heard);
      secs += t.heardSeconds + t.enteredSeconds;
    }
    s.heardSeconds = std::round(secs * 10.0) / 10.0;
    if (s.fields.basis == "heard" && h && !unsure) {
      s.heardBasis = true;
      s.readSeconds = s.seconds;
      s.seconds = h->seconds, s.tier = h->tier, s.over = h->over, s.autoShare = h->autoShare, s.share = h->share;
      s.warnings = h->warnings;
    }
  }
  read.totalShare = 0;
  read.sharesComplete = !read.songs.empty();
  for (const SongRow& s : read.songs) {
    if (s.seconds <= 0) continue;
    if (s.share >= 0) read.totalShare += s.share;
    else read.sharesComplete = false;
  }
}

}  // namespace gl::receipt
