// Gridline - Scribe document model (see ScribeModel.h and analysis/reports/k084-scribe/MODEL.md).
#include "ScribeModel.h"
#include "../../core/ClampSafe.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace gl::pitch::scribe {

namespace {

float clampf(double v, double lo, double hi, double dflt) {
  if (!std::isfinite(v)) return static_cast<float>(dflt);
  return static_cast<float>(gl::clampSafe(v, lo, hi));
}
// Floats are written with 4 decimals so a model always serialises to the same bytes.
Json numq(double v) { return Json::makeNumber(std::round(v * 10000.0) / 10000.0); }
Json numi(int64_t v) { return Json::makeNumber(static_cast<double>(v)); }

std::string curveText(const std::vector<CurvePoint>& c) {
  std::string s;
  char buf[64];
  for (size_t i = 0; i < c.size(); ++i) {
    std::snprintf(buf, sizeof buf, "%s%lld:%.4g", i ? "," : "", static_cast<long long>(c[i].t), static_cast<double>(c[i].st));
    s += buf;
  }
  return s;
}
std::vector<CurvePoint> parseCurve(const std::string& s) {
  std::vector<CurvePoint> c;
  size_t p = 0;
  while (p < s.size() && c.size() < kMaxCurvePoints * 4) {
    char* e = nullptr;
    const long long t = std::strtoll(s.c_str() + p, &e, 10);
    if (!e || *e != ':') break;
    char* e2 = nullptr;
    const double st = std::strtod(e + 1, &e2);
    if (e2 == e + 1) break;
    c.push_back({static_cast<int64_t>(t), static_cast<float>(st)});
    p = static_cast<size_t>(e2 - s.c_str());
    if (p < s.size() && s[p] == ',') ++p;
    else break;
  }
  return c;
}

// Thins a curve to at most kMaxCurvePoints by dropping the points that matter least (smallest
// deviation from the line through their neighbours); deterministic.
void thin(std::vector<CurvePoint>& c) {
  while (c.size() > kMaxCurvePoints) {
    size_t best = 1;
    double bd = 1e30;
    for (size_t i = 1; i + 1 < c.size(); ++i) {
      const double span = static_cast<double>(c[i + 1].t - c[i - 1].t);
      const double u = span > 0 ? static_cast<double>(c[i].t - c[i - 1].t) / span : 0.5;
      const double d = std::fabs(c[i].st - (c[i - 1].st + u * (c[i + 1].st - c[i - 1].st)));
      if (d < bd) bd = d, best = i;
    }
    c.erase(c.begin() + static_cast<long>(best));
  }
}

const char* const kNoteKeys[] = {"t0", "t1", "o0", "o1", "orig", "p", "dr", "vb", "vs", "ve", "vr", "vd", "vo", "tr", "f",
                                 "gn", "fi", "fo", "gi", "go", "cs", "br", "cv", "on", "lk", "nz", "oc"};
const char* const kTopKeys[] = {"v", "src", "ana", "g", "notes"};
const char* const kAnaKeys[] = {"key", "hash", "ver", "renderer", "mode", "lo", "hi", "sens", "file"};

template <size_t N>
Json unknownKeys(const Json& j, const char* const (&known)[N]) {
  Json x = Json::makeObject();
  for (const auto& kv : j.object) {
    bool k = false;
    for (const char* s : known) k = k || kv.first == s;
    if (!k) x.object[kv.first] = kv.second;
  }
  return x;
}

}  // namespace

bool NoteEdit::neutral() const {
  return on && !noise && pitch == orig && drift == 1 && vib == 1 && vibStart == 1 && vibEnd == 1 && vibRate == 0 && trem == 0 &&
         formant == 0 && gainDb == 0 && fadeIn == 0 && fadeOut == 0 && consDb == 0 && breathDb == 0 && o0 == 0 && o1 == 0 &&
         curve.empty();
}

int Model::index(const std::string& id) const {
  for (size_t i = 0; i < notes.size(); ++i)
    if (notes[i].id == id) return static_cast<int>(i);
  return -1;
}

std::string idBase36(uint64_t v) {
  static const char d[] = "0123456789abcdefghijklmnopqrstuvwxyz";
  std::string s;
  do {
    s.insert(s.begin(), d[v % 36]);
    v /= 36;
  } while (v);
  return s;
}

double singerA4(const MelodicAnalysis& a) {
  const double t = std::isfinite(a.tuning) ? static_cast<double>(a.tuning) : 0.0;
  const double base = a.settings.a4 > 0 && std::isfinite(a.settings.a4) ? a.settings.a4 : 440.0;
  const double hz = base * std::exp2(t / 12.0);
  if (std::fabs(1200.0 * std::log2(hz / 440.0)) < 2.0) return 440.0;
  return std::clamp(std::round(hz * 10.0) / 10.0, 400.0, 480.0);
}

Model seedFromAnalysis(const MelodicAnalysis& a, const SourceRef& src, const AnalysisRef& ana) {
  Model m;
  m.src = src;
  m.ana = ana;
  if (a.mode == 1) m.ana.mode = "polyphonic";  // (K-470 K4: its notes may overlap)
  m.g.ref = singerA4(a);
  m.g.key = a.key.root;
  m.g.minor = a.key.minor;
  m.g.mask = a.key.minor ? 0x5AD : 0xAB5;
  for (size_t i = 0; i < a.notes.size() && i < kMaxNotes; ++i) {
    NoteEdit n;
    n.id = "a." + idBase36(i);
    n.t0 = a.notes[i].start, n.t1 = a.notes[i].end;
    n.orig = n.pitch = a.notes[i].pitch;
    m.notes.push_back(n);
  }
  return m;
}

double nearestScalePitch(const Globals& g, double midi) {
  const double off = 12.0 * std::log2(std::max(1.0, g.ref) / 440.0);
  const double x = midi - off;
  const int base = static_cast<int>(std::floor(x));
  double best = std::round(x), bd = 1e9;
  const int key = g.songKey >= 0 ? g.songKey : g.key;  // K-477 H5: the song's key when it follows the song
  const uint16_t mask = g.songKey >= 0 ? g.songMask : g.mask;
  for (int m = base - 12; m <= base + 13; ++m) {
    const int pc = ((m - key) % 12 + 12) % 12;
    if (!(mask & (1u << pc))) continue;
    const double d = std::fabs(m - x);
    if (d < bd) bd = d, best = m;
  }
  return best + off;
}

void applySongKey(Model& m, const HarmonySpan* spans, int count, double tick) {
  m.g.songKey = -1, m.g.songMask = 0;
  if (!m.g.fromSong) return;
  const HarmonySpan* sp = harmonySpanAt(spans, count, tick);
  if (!sp || !sp->hasKey()) return;
  const int root = ((sp->keyRoot % 12) + 12) % 12;
  uint16_t rel = 0;  // the key's pitch classes from its root (as g.mask)
  for (int k = 0; k < 12; ++k)
    if ((sp->keyMask >> ((root + k) % 12)) & 1u) rel = static_cast<uint16_t>(rel | (1u << k));
  m.g.songKey = root, m.g.songMask = rel;
}

double targetCentre(const Model& m, const NoteEdit& n) {
  if (m.g.pull <= 0) return n.pitch;
  return n.pitch + m.g.pull * (nearestScalePitch(m.g, n.pitch) - n.pitch);
}

void normalize(Model& m) {
  Globals& g = m.g;
  g.key = ((g.key % 12) + 12) % 12;
  g.mask = static_cast<uint16_t>(g.mask & 0xFFF);
  if (!g.mask) g.mask = 0xFFF;
  g.ref = std::isfinite(g.ref) ? std::clamp(g.ref, 400.0, 480.0) : 440.0;
  g.pull = clampf(g.pull, 0, 1, 0);
  g.steady = clampf(g.steady, 0, 2, 1);
  g.glide = clampf(g.glide, 0, 1, 0);
  g.formant = clampf(g.formant, -12, 12, 0);
  g.consDb = clampf(g.consDb, -60, 12, 0);
  g.breathDb = clampf(g.breathDb, -60, 12, 0);
  const int64_t N = m.src.frames > 0 ? m.src.frames : INT64_MAX / 4;
  for (NoteEdit& n : m.notes) {
    n.t0 = gl::clampSafe<int64_t>(n.t0, 0, N);
    n.t1 = gl::clampSafe<int64_t>(n.t1, n.t0, N);
    n.orig = clampf(n.orig, 0, 127, 60);
    n.pitch = clampf(n.pitch, 0, 127, n.orig);
    n.drift = clampf(n.drift, 0, 2, 1);
    n.vib = clampf(n.vib, 0, 2, 1);
    n.vibStart = clampf(n.vibStart, 0, 2, 1);
    n.vibEnd = clampf(n.vibEnd, 0, 2, 1);
    n.vibRate = clampf(n.vibRate, 0, 12, 0);
    if (n.vibRate > 0 && n.vibRate < 1) n.vibRate = 1;
    n.vibDepth = clampf(n.vibDepth, 0, 3, 0);
    n.vibOnset = clampf(n.vibOnset, 0, 10, 0);
    n.trem = clampf(n.trem, 0, 1, 0);
    n.formant = clampf(n.formant, -12, 12, 0);
    n.gainDb = clampf(n.gainDb, -60, 12, 0);
    n.fadeIn = clampf(n.fadeIn, 0, 10, 0);
    n.fadeOut = clampf(n.fadeOut, 0, 10, 0);
    n.glideIn = clampf(n.glideIn, 0, 1, 0);
    n.glideOut = clampf(n.glideOut, 0, 1, 0);
    n.consDb = clampf(n.consDb, -60, 12, 0);
    n.breathDb = clampf(n.breathDb, -60, 12, 0);
    n.octave = std::clamp(n.octave, -1, 1);
    const int64_t lim = static_cast<int64_t>(std::max(1.0, m.src.sampleRate) * 4.0);  // offsets up to 4 s
    n.o0 = gl::clampSafe<int64_t>(n.o0, -lim, lim);
    n.o1 = gl::clampSafe<int64_t>(n.o1, -lim, lim);
    std::vector<CurvePoint> c;
    for (const CurvePoint& p : n.curve)
      if (std::isfinite(p.st) && p.t >= 0 && p.t <= n.t1 - n.t0) c.push_back({p.t, std::clamp(p.st, -24.f, 24.f)});
    std::stable_sort(c.begin(), c.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.t < b.t; });
    c.erase(std::unique(c.begin(), c.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.t == b.t; }), c.end());
    thin(c);
    n.curve = std::move(c);
  }
  const bool poly = m.ana.mode == "polyphonic";
  std::stable_sort(m.notes.begin(), m.notes.end(), [](const NoteEdit& a, const NoteEdit& b) { return a.t0 != b.t0 ? a.t0 < b.t0 : a.id < b.id; });
  if (!poly)
    for (size_t i = 1; i < m.notes.size(); ++i) {
      NoteEdit& n = m.notes[i];
      const int64_t prevEnd = m.notes[i - 1].t1;
      if (n.t0 < prevEnd) n.t0 = std::min(prevEnd, n.t1);
    }
  if (m.notes.size() > kMaxNotes) m.notes.resize(kMaxNotes);
}

Json toJson(const Model& m) {
  Json j = m.extra.is(Json::Type::Object) ? m.extra : Json::makeObject();
  j.object["v"] = numi(kModelVersion);
  Json s = Json::makeObject();
  s.object["id"] = Json::makeString(m.src.id);
  s.object["sr"] = numq(m.src.sampleRate);
  s.object["n"] = numi(m.src.frames);
  s.object["ch"] = numi(m.src.channels);
  j.object["src"] = std::move(s);
  Json a = m.ana.extra.is(Json::Type::Object) ? m.ana.extra : Json::makeObject();
  a.object["key"] = Json::makeString(m.ana.key);
  a.object["hash"] = Json::makeString(m.ana.hash);
  a.object["ver"] = numi(m.ana.version);
  if (m.ana.renderer != 1) a.object["renderer"] = numi(m.ana.renderer);  // K-470 K1: absent = renderer 1 (every Scribe before 1.1)
  a.object["mode"] = Json::makeString(m.ana.mode);
  a.object["lo"] = numq(m.ana.lo);
  a.object["hi"] = numq(m.ana.hi);
  a.object["sens"] = numq(m.ana.sensitivity);
  if (!m.ana.file.empty()) a.object["file"] = Json::makeString(m.ana.file);
  j.object["ana"] = std::move(a);
  Json g = Json::makeObject();
  const Globals d;
  g.object["key"] = numi(m.g.key);
  if (m.g.minor) g.object["minor"] = numi(1);
  if (m.g.fromSong) g.object["fromSong"] = numi(1);  // K-477 H5
  g.object["mask"] = numi(m.g.mask);
  if (m.g.ref != d.ref) g.object["ref"] = numq(m.g.ref);
  if (m.g.pull != d.pull) g.object["pull"] = numq(m.g.pull);
  if (m.g.steady != d.steady) g.object["steady"] = numq(m.g.steady);
  if (m.g.glide != d.glide) g.object["glide"] = numq(m.g.glide);
  if (m.g.formant != d.formant) g.object["fmt"] = numq(m.g.formant);
  if (m.g.consDb != d.consDb) g.object["cons"] = numq(m.g.consDb);
  if (m.g.breathDb != d.breathDb) g.object["breath"] = numq(m.g.breathDb);
  j.object["g"] = std::move(g);
  Json ns = Json::makeObject();
  for (const NoteEdit& n : m.notes) {
    Json o = n.extra.is(Json::Type::Object) ? n.extra : Json::makeObject();
    o.object["t0"] = numi(n.t0);
    o.object["t1"] = numi(n.t1);
    o.object["orig"] = numq(n.orig);
    auto put = [&](const char* k, double v, double dflt) {
      if (static_cast<float>(v) != static_cast<float>(dflt)) o.object[k] = numq(v);
    };
    if (n.o0) o.object["o0"] = numi(n.o0);
    if (n.o1) o.object["o1"] = numi(n.o1);
    put("p", n.pitch, n.orig);
    put("dr", n.drift, 1);
    put("vb", n.vib, 1);
    put("vs", n.vibStart, 1);
    put("ve", n.vibEnd, 1);
    put("vr", n.vibRate, 0);
    put("vd", n.vibDepth, 0);
    put("vo", n.vibOnset, 0);
    put("tr", n.trem, 0);
    put("f", n.formant, 0);
    put("gn", n.gainDb, 0);
    put("fi", n.fadeIn, 0);
    put("fo", n.fadeOut, 0);
    put("gi", n.glideIn, 0);
    put("go", n.glideOut, 0);
    put("cs", n.consDb, 0);
    put("br", n.breathDb, 0);
    if (!n.curve.empty()) o.object["cv"] = Json::makeString(curveText(n.curve));
    if (!n.on) o.object["on"] = numi(0);
    if (n.locked) o.object["lk"] = numi(1);
    if (n.noise) o.object["nz"] = numi(1);
    if (n.octave) o.object["oc"] = numi(n.octave);
    ns.object[n.id] = std::move(o);
  }
  // No notes key until the model is seeded: seeding then writes the whole key at once, so two
  // concurrent seeds in a collaborative project are one key written twice (the later wins whole).
  if (!m.notes.empty()) j.object["notes"] = std::move(ns);
  return j;
}

bool fromJson(const Json& j, Model& out, std::string* err) {
  auto fail = [&](const char* why) {
    if (err) *err = why;
    return false;
  };
  if (!j.is(Json::Type::Object)) return fail("not an object");
  const double v = j.num("v", 1);
  if (v > kModelVersion) return fail("written by a newer version");
  Model m;
  m.extra = unknownKeys(j, kTopKeys);
  if (const Json* s = j.find("src"); s && s->is(Json::Type::Object)) {
    m.src.id = s->text("id");
    m.src.sampleRate = s->num("sr", 0);
    m.src.frames = jsonInt<int64_t>(s->num("n", 0));
    m.src.channels = std::clamp(jsonInt<int>(s->num("ch", 1)), 1, 8);
  }
  if (const Json* a = j.find("ana"); a && a->is(Json::Type::Object)) {
    m.ana.key = a->text("key");
    m.ana.hash = a->text("hash");
    m.ana.version = jsonInt<uint32_t>(a->num("ver", 0));
    m.ana.renderer = std::max<uint32_t>(1, jsonInt<uint32_t>(a->num("renderer", 1)));
    m.ana.extra = unknownKeys(*a, kAnaKeys);
    m.ana.mode = a->text("mode", "melodic");
    m.ana.lo = a->num("lo", 65);
    m.ana.hi = a->num("hi", 1100);
    m.ana.sensitivity = a->num("sens", 0.5);
    m.ana.file = a->text("file");
  }
  if (const Json* g = j.find("g"); g && g->is(Json::Type::Object)) {
    m.g.key = jsonInt<int>(g->num("key", 0));
    m.g.minor = g->num("minor", 0) != 0;
    m.g.fromSong = g->num("fromSong", 0) != 0;  // K-477 H5 (absent: its own key)
    m.g.mask = static_cast<uint16_t>(jsonInt<int>(g->num("mask", 0xAB5)) & 0xFFF);
    m.g.ref = g->num("ref", 440);
    m.g.pull = static_cast<float>(g->num("pull", 0));
    m.g.steady = static_cast<float>(g->num("steady", 1));
    m.g.glide = static_cast<float>(g->num("glide", 0));
    m.g.formant = static_cast<float>(g->num("fmt", 0));
    m.g.consDb = static_cast<float>(g->num("cons", 0));
    m.g.breathDb = static_cast<float>(g->num("breath", 0));
  }
  if (const Json* ns = j.find("notes"); ns && ns->is(Json::Type::Object)) {
    for (const auto& kv : ns->object) {
      const Json& o = kv.second;
      if (!o.is(Json::Type::Object) || !o.find("t0") || !o.find("t1")) continue;
      NoteEdit n;
      n.id = kv.first;
      n.extra = unknownKeys(o, kNoteKeys);
      n.t0 = jsonInt<int64_t>(o.num("t0"));
      n.t1 = jsonInt<int64_t>(o.num("t1"));
      n.o0 = jsonInt<int64_t>(o.num("o0", 0));
      n.o1 = jsonInt<int64_t>(o.num("o1", 0));
      n.orig = static_cast<float>(o.num("orig", 60));
      n.pitch = static_cast<float>(o.num("p", n.orig));
      n.drift = static_cast<float>(o.num("dr", 1));
      n.vib = static_cast<float>(o.num("vb", 1));
      n.vibStart = static_cast<float>(o.num("vs", 1));
      n.vibEnd = static_cast<float>(o.num("ve", 1));
      n.vibRate = static_cast<float>(o.num("vr", 0));
      n.vibDepth = static_cast<float>(o.num("vd", 0));
      n.vibOnset = static_cast<float>(o.num("vo", 0));
      n.trem = static_cast<float>(o.num("tr", 0));
      n.formant = static_cast<float>(o.num("f", 0));
      n.gainDb = static_cast<float>(o.num("gn", 0));
      n.fadeIn = static_cast<float>(o.num("fi", 0));
      n.fadeOut = static_cast<float>(o.num("fo", 0));
      n.glideIn = static_cast<float>(o.num("gi", 0));
      n.glideOut = static_cast<float>(o.num("go", 0));
      n.consDb = static_cast<float>(o.num("cs", 0));
      n.breathDb = static_cast<float>(o.num("br", 0));
      n.curve = parseCurve(o.text("cv"));
      n.on = o.num("on", 1) != 0;
      n.locked = o.num("lk", 0) != 0;
      n.noise = o.num("nz", 0) != 0;
      n.octave = jsonInt<int>(o.num("oc", 0));
      m.notes.push_back(std::move(n));
    }
  }
  normalize(m);
  out = std::move(m);
  return true;
}

}  // namespace gl::pitch::scribe
