// Gridline - Scribe analysis file (.glpitch). See AnalysisFile.h.
#include "AnalysisFile.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include "PolyAnalysis.h"

namespace gl::pitch {

namespace {

constexpr char kMagic[8] = {'G', 'L', 'P', 'I', 'T', 'C', 'H', '\0'};
constexpr uint64_t kMaxCount = 1ull << 31;

constexpr uint32_t tag(const char (&s)[5]) {
  return static_cast<uint32_t>(static_cast<uint8_t>(s[0])) | static_cast<uint32_t>(static_cast<uint8_t>(s[1])) << 8 |
         static_cast<uint32_t>(static_cast<uint8_t>(s[2])) << 16 | static_cast<uint32_t>(static_cast<uint8_t>(s[3])) << 24;
}

struct Writer {
  std::vector<uint8_t> b;
  void u8(uint8_t v) { b.push_back(v); }
  void u32(uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
  }
  void u64(uint64_t v) {
    for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
  }
  void i64(int64_t v) { u64(static_cast<uint64_t>(v)); }
  void f32(float v) {
    uint32_t u;
    std::memcpy(&u, &v, 4);
    u32(u);
  }
  void f64(double v) {
    uint64_t u;
    std::memcpy(&u, &v, 8);
    u64(u);
  }
  size_t open(uint32_t t) {
    u32(t);
    const size_t at = b.size();
    u64(0);
    return at;
  }
  void close(size_t at) {
    const uint64_t len = b.size() - at - 8;
    for (int i = 0; i < 8; ++i) b[at + static_cast<size_t>(i)] = static_cast<uint8_t>(len >> (8 * i));
  }
};

struct Reader {
  const uint8_t* p;
  size_t n, at = 0;
  bool ok = true;
  bool need(size_t k) {
    if (!ok || n - at < k) return ok = false;
    return true;
  }
  uint8_t u8() { return need(1) ? p[at++] : 0; }
  uint32_t u32() {
    if (!need(4)) return 0;
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(p[at++]) << (8 * i);
    return v;
  }
  uint64_t u64() {
    if (!need(8)) return 0;
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= static_cast<uint64_t>(p[at++]) << (8 * i);
    return v;
  }
  int64_t i64() { return static_cast<int64_t>(u64()); }
  float f32() {
    const uint32_t u = u32();
    float v;
    std::memcpy(&v, &u, 4);
    return v;
  }
  double f64() {
    const uint64_t u = u64();
    double v;
    std::memcpy(&v, &u, 8);
    return v;
  }
};

void putFloats(Writer& w, uint32_t t, const std::vector<float>& v) {
  const size_t at = w.open(t);
  w.u64(v.size());
  for (float x : v) w.f32(x);
  w.close(at);
}
void putI64s(Writer& w, uint32_t t, const std::vector<int64_t>& v) {
  const size_t at = w.open(t);
  w.u64(v.size());
  for (int64_t x : v) w.i64(x);
  w.close(at);
}
bool getFloats(Reader& r, uint64_t len, std::vector<float>& v) {
  const uint64_t c = r.u64();
  if (!r.ok || c > kMaxCount || c * 4 + 8 != len) return false;
  v.resize(static_cast<size_t>(c));
  for (auto& x : v) x = r.f32();
  return r.ok;
}
bool getI64s(Reader& r, uint64_t len, std::vector<int64_t>& v) {
  const uint64_t c = r.u64();
  if (!r.ok || c > kMaxCount || c * 8 + 8 != len) return false;
  v.resize(static_cast<size_t>(c));
  for (auto& x : v) x = r.i64();
  return r.ok;
}

constexpr size_t kNoteBytes = 8 + 8 + 4 * 10;
constexpr size_t kConsBytes = 8 + 8 + 1 + 4;

}  // namespace

uint64_t fnv1a64(const void* data, size_t n, uint64_t h) {
  const auto* b = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  return h;
}

std::string analysisKey(const std::string& sourceId, const MelodicSettings& s, uint32_t ver) {
  Writer w;
  for (char c : sourceId) w.u8(static_cast<uint8_t>(c));
  w.u8(0);
  if (ver == 0) ver = s.mode != 0 ? kPolyAnalyserVersion : kMelodicAnalyserVersion;  // (the newest of the mode)
  w.u32(ver);
  w.f64(s.fminHz), w.f64(s.fmaxHz), w.f64(s.sensitivity), w.f64(s.hopSeconds), w.f64(s.a4);
  if (s.mode != 0) w.u8(s.mode);  // (K-470 K6: chords and parts; a melodic key keeps its bytes)
  const uint64_t h = fnv1a64(w.b.data(), w.b.size());
  char buf[17];
  std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
  return buf;
}

std::vector<uint8_t> encodeAnalysis(const MelodicAnalysis& a, const std::string& sourceId) {
  Writer w;
  for (char c : kMagic) w.u8(static_cast<uint8_t>(c));
  w.u32(kAnalysisFormatVersion);
  w.u32(a.analyserVersion);
  size_t at = w.open(tag("SRC "));
  for (char c : sourceId) w.u8(static_cast<uint8_t>(c));
  w.close(at);
  at = w.open(tag("SETS"));
  w.f64(a.settings.fminHz), w.f64(a.settings.fmaxHz), w.f64(a.settings.sensitivity), w.f64(a.settings.hopSeconds), w.f64(a.settings.a4);
  w.close(at);
  at = w.open(tag("META"));
  w.f64(a.sampleRate), w.i64(a.frames), w.u32(static_cast<uint32_t>(a.hop)), w.f32(a.meanDeviation), w.f32(a.tuning);
  w.close(at);
  putFloats(w, tag("F0  "), a.f0);
  putFloats(w, tag("CENT"), a.centre);
  putFloats(w, tag("VOIC"), a.voicing);
  putFloats(w, tag("LEVL"), a.levelDb);
  putI64s(w, tag("MARK"), a.marks);
  putI64s(w, tag("ONST"), a.onsets);
  at = w.open(tag("CONS"));
  w.u64(a.consonants.size());
  for (const ConsonantSpan& c : a.consonants) w.i64(c.start), w.i64(c.end), w.u8(static_cast<uint8_t>(c.kind)), w.f32(c.levelDb);
  w.close(at);
  at = w.open(tag("NOTE"));
  w.u64(a.notes.size());
  for (const Note& n : a.notes) {
    w.i64(n.start), w.i64(n.end);
    for (float v : {n.pitch, n.levelDb, n.drift, n.vibRate, n.vibDepth, n.vibStart, n.vibEnd, n.vibOnset, n.confidence, static_cast<float>(n.doubt)}) w.f32(v);  // (the last: 0 before analyser 3)
  }
  w.close(at);
  if (a.mode == 1) {  // polyphonic (written only then: a melodic file keeps its bytes)
    at = w.open(tag("POLY"));
    w.u8(a.mode);
    w.u64(a.notes.size());
    for (const Note& n : a.notes) w.u8(n.voice), w.u8(n.doubled ? 1 : 0);
    w.close(at);
  }
  at = w.open(tag("KEY "));
  for (const KeyGuess& k : {a.key, a.key2}) w.u32(static_cast<uint32_t>(k.root)), w.u8(k.minor ? 1 : 0), w.f32(k.score);
  w.close(at);
  const uint64_t h = fnv1a64(w.b.data(), w.b.size());
  at = w.open(tag("HASH"));
  w.u64(h);
  w.close(at);
  return std::move(w.b);
}

bool decodeAnalysis(const uint8_t* p, size_t n, MelodicAnalysis& out, AnalysisFileInfo* info, std::string* err) {
  auto fail = [&](const char* why) {
    if (err) *err = why;
    return false;
  };
  if (!p || n < 16 || std::memcmp(p, kMagic, 8) != 0) return fail("not an analysis file");
  Reader r{p, n, 8};
  AnalysisFileInfo fi;
  fi.formatVersion = r.u32();
  fi.analyserVersion = r.u32();
  if (fi.formatVersion == 0 || fi.formatVersion > kAnalysisFormatVersion) return fail("analysis file from a newer version");
  MelodicAnalysis a;
  bool hashed = false, meta = false;
  std::vector<std::pair<uint8_t, bool>> polyNotes;  // POLY: voice and doubled per note
  while (r.at < n) {
    const size_t chunkAt = r.at;
    const uint32_t t = r.u32();
    const uint64_t len = r.u64();
    if (!r.ok || len > n - r.at) return fail("truncated analysis file");
    const size_t end = r.at + static_cast<size_t>(len);
    Reader c{p, end, r.at};
    bool ok = true;
    if (t == tag("HASH")) {
      const uint64_t h = c.u64();
      if (!c.ok || h != fnv1a64(p, chunkAt)) return fail("analysis file is damaged (hash)");
      if (end != n) return fail("data after the hash");
      hashed = true;
    } else if (t == tag("SRC ")) {
      fi.sourceId.assign(reinterpret_cast<const char*>(p + c.at), static_cast<size_t>(len));
    } else if (t == tag("SETS")) {
      a.settings.fminHz = c.f64(), a.settings.fmaxHz = c.f64(), a.settings.sensitivity = c.f64(), a.settings.hopSeconds = c.f64(), a.settings.a4 = c.f64();
      ok = c.ok;
    } else if (t == tag("META")) {
      a.sampleRate = c.f64(), a.frames = c.i64(), a.hop = static_cast<int>(c.u32()), a.meanDeviation = c.f32(), a.tuning = c.f32();
      ok = c.ok && a.sampleRate > 0 && std::isfinite(a.sampleRate) && a.frames >= 0 && a.hop > 0;
      meta = ok;
    } else if (t == tag("F0  ")) {
      ok = getFloats(c, len, a.f0);
    } else if (t == tag("CENT")) {
      ok = getFloats(c, len, a.centre);
    } else if (t == tag("VOIC")) {
      ok = getFloats(c, len, a.voicing);
    } else if (t == tag("LEVL")) {
      ok = getFloats(c, len, a.levelDb);
    } else if (t == tag("MARK")) {
      ok = getI64s(c, len, a.marks);
    } else if (t == tag("ONST")) {
      ok = getI64s(c, len, a.onsets);
    } else if (t == tag("CONS")) {
      const uint64_t k = c.u64();
      ok = c.ok && k <= kMaxCount && k * kConsBytes + 8 == len;
      if (ok) {
        a.consonants.resize(static_cast<size_t>(k));
        for (ConsonantSpan& s : a.consonants) {
          s.start = c.i64(), s.end = c.i64();
          s.kind = static_cast<SpanKind>(std::min<uint8_t>(c.u8(), 2));
          s.levelDb = c.f32();
        }
      }
    } else if (t == tag("NOTE")) {
      const uint64_t k = c.u64();
      ok = c.ok && k <= kMaxCount && k * kNoteBytes + 8 == len;
      if (ok) {
        a.notes.resize(static_cast<size_t>(k));
        for (Note& m : a.notes) {
          m.start = c.i64(), m.end = c.i64();
          m.pitch = c.f32(), m.levelDb = c.f32(), m.drift = c.f32(), m.vibRate = c.f32(), m.vibDepth = c.f32();
          m.vibStart = c.f32(), m.vibEnd = c.f32(), m.vibOnset = c.f32(), m.confidence = c.f32();
          const float dbt = c.f32();
          m.doubt = std::isfinite(dbt) && dbt > 0 && dbt <= 4 ? static_cast<uint8_t>(dbt) : 0;
        }
      }
    } else if (t == tag("POLY")) {
      const uint8_t md = c.u8();
      const uint64_t k = c.u64();
      ok = c.ok && md == 1 && k <= kMaxCount && k * 2 + 9 == len;
      if (ok) {
        a.mode = 1;
        polyNotes.resize(static_cast<size_t>(k));
        for (auto& v : polyNotes) v.first = c.u8(), v.second = c.u8() != 0;
      }
    } else if (t == tag("KEY ")) {
      for (KeyGuess* k : {&a.key, &a.key2}) k->root = static_cast<int>(c.u32() % 12), k->minor = c.u8() != 0, k->score = c.f32();
      ok = c.ok;
    }
    if (!ok) return fail("analysis file has a bad chunk");
    r.at = end;
    if (hashed) break;
  }
  if (!hashed) return fail("analysis file has no hash");
  if (!meta) return fail("analysis file has no header");
  if (a.mode == 1) {
    if (polyNotes.size() != a.notes.size()) return fail("analysis file has a bad chunk");
    for (size_t i = 0; i < polyNotes.size(); ++i) a.notes[i].voice = polyNotes[i].first, a.notes[i].doubled = polyNotes[i].second;
  }
  const size_t F = a.f0.size();
  if (a.centre.size() != F || a.voicing.size() != F || a.levelDb.size() != F) return fail("analysis file arrays differ in length");
  if (static_cast<int64_t>(F) != (a.frames + a.hop - 1) / a.hop) return fail("analysis file frame count is wrong");
  for (const Note& m : a.notes)
    if (m.start < 0 || m.end < m.start || m.end > a.frames) return fail("analysis file note out of range");
  a.analyserVersion = fi.analyserVersion;  // (K-470 K1: encoded again, it keeps the analyser that made it)
  out = std::move(a);
  if (info) *info = std::move(fi);
  return true;
}

bool writeAnalysisFile(const std::string& path, const MelodicAnalysis& a, const std::string& sourceId) {
  const std::vector<uint8_t> b = encodeAnalysis(a, sourceId);
  const std::string tmp = path + ".part";
  FILE* f = std::fopen(tmp.c_str(), "wb");
  if (!f) return false;
  const bool ok = std::fwrite(b.data(), 1, b.size(), f) == b.size();
  if (std::fclose(f) != 0 || !ok) {
    std::remove(tmp.c_str());
    return false;
  }
  std::remove(path.c_str());  // rename over an existing file fails on Windows
  if (std::rename(tmp.c_str(), path.c_str()) != 0) {
    std::remove(tmp.c_str());
    return false;
  }
  return true;
}

bool readAnalysisFile(const std::string& path, MelodicAnalysis& a, AnalysisFileInfo* info, std::string* err) {
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) {
    if (err) *err = "cannot open the analysis file";
    return false;
  }
  std::vector<uint8_t> b;
  uint8_t buf[65536];
  size_t k;
  while ((k = std::fread(buf, 1, sizeof buf, f)) > 0) {
    b.insert(b.end(), buf, buf + k);
    if (b.size() > (1ull << 32)) break;
  }
  std::fclose(f);
  return decodeAnalysis(b.data(), b.size(), a, info, err);
}

}  // namespace gl::pitch
