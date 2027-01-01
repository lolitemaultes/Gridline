// Gridline - Scribe golden renders (K-470 K0, the gate of every Scribe 1.1 slice): a Scribe made before 1.1 keeps
// its analysis and its sound bit for bit.
//
// The fixture is an old project's Scribe, frozen in tests/fixtures/scribe_golden/:
//   * take.glpitch: the analysis (analyser 2) the old project saved beside its audio, made by main 4dbb863f;
//   * models.json: the old project's Scribe models (analyser 2, no renderer key: renderer 1), one per case (pitch
//     moves, fine moves and formant, time moves and stretches, vibrato, level, deleted notes, consonants, the
//     global wheels, a drawn curve), plus two cases rendered with test options (the spectral fallback for every
//     edited note, and every segment rendered instead of copied);
//   * golden.tsv: per machine kind (system, CPU, C library: their maths round the last bit differently) the hash of
//     the audio, of a fresh analyser-2 run and of every case's take, and their take keys; under "any" each take's
//     level and its difference from the source (checked within 1e-3 on every machine).
// The audio is generated (tests/packs/scribe_synth.h, 4 s, 24 kHz, stereo) and rounded to 16 bits, which makes
// it the same on every machine; its hash is checked first. Every take is rendered twice: by the renderer straight
// from the saved analysis, and by the Scribe service from an old project folder (Audio/<sha256>.glpitch), as a
// program build asks for it; both must be the same take.
// Recording (only for a machine kind that has no lines yet; the fixture files are never rewritten):
//   gridline_test_scribe_golden --record tests/fixtures/scribe_golden
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>
#include "../../src/core/Json.h"
#include "../../src/core/Sha256.h"
#include "../../src/engine/pitch/AnalysisFile.h"
#include "../../src/engine/pitch/CurveRender.h"
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../../src/engine/pitch/ScribeEngine.h"
#include "../../src/engine/pitch/ScribeLink.h"
#include "../../src/engine/pitch/ScribeModel.h"
#include "../Check.h"
#include "scribe_synth.h"

namespace gp = gl::pitch;
namespace sc = gl::pitch::scribe;
namespace lk = gl::pitch::link;
namespace fs = std::filesystem;

namespace {

const char* kDir = "tests/fixtures/scribe_golden";
constexpr double kSr = 24000;

std::string machine() {
#if defined(__APPLE__)
  std::string os = "mac";
#elif defined(_WIN32)
  std::string os = "win";
#elif defined(__linux__) && defined(__GLIBC__)
  std::string os = "linux";
#elif defined(__linux__)
  std::string os = "linux-musl";
#elif defined(__FreeBSD__)
  std::string os = "freebsd";
#else
  std::string os = "other";
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
  return os + "-arm64";
#else
  return os + "-x64";
#endif
}

std::string hex(uint64_t h) {
  char b[24];
  std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(h));
  return b;
}
uint64_t hashOf(const std::vector<std::vector<float>>& ch) {
  uint64_t h = gp::fnv1a64(nullptr, 0);
  for (const auto& c : ch) h = gp::fnv1a64(c.data(), c.size() * sizeof(float), h);
  return h;
}

// The fixture take: a sung phrase, rounded to 16 bits (the same on every machine), right = 0.8 x left.
std::vector<std::vector<float>> fixtureAudio() {
  scribe_synth::Opts o;
  o.seed = 4242, o.seconds = 4, o.sr = kSr, o.lo = 55, o.hi = 70, o.root = 2;
  const scribe_synth::Voice v = scribe_synth::sing(o);
  std::vector<std::vector<float>> ch(2, std::vector<float>(v.x.size()));
  for (size_t i = 0; i < v.x.size(); ++i) {
    const double s = std::clamp(static_cast<double>(v.x[i]), -1.0, 1.0);
    ch[0][i] = static_cast<float>(std::lround(s * 32767.0) / 32767.0);
    ch[1][i] = static_cast<float>(std::lround(s * 0.8 * 32767.0) / 32767.0);
  }
  return ch;
}
std::vector<float> monoOf(const std::vector<std::vector<float>>& ch) {
  std::vector<float> m(ch[0].size());
  for (size_t i = 0; i < m.size(); ++i) m[i] = 0.5f * (ch[0][i] + ch[1][i]);
  return m;
}
gl::SamplePtr sampleOf(const std::vector<std::vector<float>>& ch) {
  auto s = std::make_shared<gl::Sample>();
  s->sampleRate = kSr;
  s->left = ch[0];
  s->right.resize(ch[1].size());
  for (size_t i = 0; i < ch[1].size(); ++i) s->right[i] = ch[1][i];
  return s;
}

bool readBytes(const std::string& p, std::vector<uint8_t>& out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  out.assign(std::istreambuf_iterator<char>(f), {});
  return true;
}

struct Case {
  std::string name, opt;  // opt: "" | "fallback" | "nevercopy"
  sc::Model model;
};

// ---- recording: the cases are built once, from the seeded model, and saved as the old project's models ----
std::vector<Case> buildCases(const gp::MelodicAnalysis& a, const sc::SourceRef& src, const sc::AnalysisRef& ana) {
  const sc::Model seed = sc::seedFromAnalysis(a, src, ana);
  std::vector<Case> v;
  auto at = [](sc::Model& m, size_t i) -> sc::NoteEdit& { return m.notes[std::min(i, m.notes.size() - 1)]; };
  auto add = [&](const std::string& n, sc::Model m, const std::string& opt = "") {
    sc::normalize(m);
    v.push_back({n, opt, m});
  };
  add("neutral", seed);
  sc::Model m = seed;
  at(m, 1).pitch += 2, at(m, 3).pitch -= 1;
  add("pitch", m);
  add("pitch-fallback", m, "fallback");
  add("pitch-nevercopy", m, "nevercopy");
  m = seed;
  for (sc::NoteEdit& n : m.notes) n.pitch += 0.37f;
  at(m, 0).formant = 3;
  add("fine-formant", m);
  m = seed;
  at(m, 2).o0 = at(m, 2).o1 = static_cast<int64_t>(0.03 * kSr);
  at(m, 4).o1 = static_cast<int64_t>(0.05 * kSr);
  add("time", m);
  m = seed;
  size_t longest = 0;
  for (size_t i = 0; i < m.notes.size(); ++i)
    if (m.notes[i].t1 - m.notes[i].t0 > m.notes[longest].t1 - m.notes[longest].t0) longest = i;
  m.notes[longest].vibRate = 5.5f, m.notes[longest].vibDepth = 0.4f, m.notes[longest].vibOnset = 0.1f;
  at(m, 0).drift = 0, at(m, 1).trem = 0.3f, at(m, 2).vib = 1.6f;
  add("vibrato", m);
  m = seed;
  at(m, 0).gainDb = -6, at(m, 0).fadeIn = 0.02f, at(m, 0).fadeOut = 0.05f;
  at(m, 2).on = false;
  at(m, 3).consDb = -12, at(m, 3).breathDb = -6;
  add("level", m);
  m = seed;
  m.g.pull = 1, m.g.steady = 0.5f, m.g.glide = 0.05f, m.g.formant = 1;
  add("globals", m);
  m = seed;
  {
    sc::NoteEdit& n = at(m, 1);
    const int64_t len = n.t1 - n.t0;
    n.curve = {{len / 4, 0.5f}, {len / 2, -0.3f}, {3 * len / 4, 0.8f}};
  }
  add("curve", m);
  return v;
}

std::vector<Case> loadCases(const std::string& path) {
  std::vector<Case> v;
  std::ifstream f(path, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  gl::Json j;
  if (!gl::jsonParse(ss.str(), j)) return v;
  const gl::Json* cs = j.find("cases");
  if (!cs || !cs->is(gl::Json::Type::Array)) return v;
  for (const gl::Json& c : cs->array) {
    Case k;
    k.name = c.text("name");
    k.opt = c.text("opt");
    const gl::Json* mj = c.find("model");
    if (mj && sc::fromJson(*mj, k.model)) v.push_back(std::move(k));
  }
  return v;
}

gp::RenderOptions optionsOf(const std::string& opt) {
  gp::RenderOptions o;
  o.forceFallback = opt == "fallback";
  o.neverCopy = opt == "nevercopy";
  return o;
}

struct Rendered {
  std::vector<std::vector<float>> take;
  bool ok = false;
};
Rendered renderCase(const std::shared_ptr<const std::vector<std::vector<float>>>& audio, const std::shared_ptr<const gp::MelodicAnalysis>& an, const Case& c) {
  Rendered r;
  gp::CurveRenderer cr;
  gp::RenderOptions o = optionsOf(c.opt);
  o.version = sc::rendererFor(c.model);  // (K-470 K1: the renderer the old project's Scribe was made with)
  if (!cr.prepare(audio, kSr, an, o)) return r;
  cr.setModel(c.model);
  if (!cr.render()) return r;
  r.take = cr.take();
  r.ok = true;
  return r;
}

double rmsOf(const std::vector<std::vector<float>>& t) {
  double e = 0;
  size_t n = 0;
  for (const auto& c : t)
    for (float v : c) e += static_cast<double>(v) * v, ++n;
  return n ? std::sqrt(e / static_cast<double>(n)) : 0;
}
double rmsDiff(const std::vector<std::vector<float>>& a, const std::vector<std::vector<float>>& b) {
  double e = 0;
  size_t n = 0;
  for (size_t c = 0; c < std::min(a.size(), b.size()); ++c)
    for (size_t i = 0; i < std::min(a[c].size(), b[c].size()); ++i) e += (static_cast<double>(a[c][i]) - b[c][i]) * (static_cast<double>(a[c][i]) - b[c][i]), ++n;
  return n ? std::sqrt(e / static_cast<double>(n)) : 0;
}

std::map<std::string, std::string> loadGolden(const std::string& path) {
  std::map<std::string, std::string> g;
  std::ifstream in(path);
  std::string line;
  while (std::getline(in, line)) {
    const size_t b = line.rfind('\t');
    if (b == std::string::npos || line.empty() || line[0] == '#') continue;
    g[line.substr(0, b)] = line.substr(b + 1);
  }
  return g;
}

int record(const std::string& dir) {
  const auto audio = std::make_shared<const std::vector<std::vector<float>>>(fixtureAudio());
  const std::vector<float> mono = monoOf(*audio);
  const std::string anaPath = dir + "/take.glpitch", modelsPath = dir + "/models.json", goldenPath = dir + "/golden.tsv";
  const gl::SamplePtr smp = sampleOf(*audio);
  const std::string srcId = lk::soundId(*smp);
  if (!fs::exists(anaPath)) {  // the old project's analysis: made once, never again
    gp::MelodicAnalysis a;
    if (!gp::analyseMelodicVersion(2, mono.data(), static_cast<int64_t>(mono.size()), kSr, gp::MelodicSettings{}, a)) return 1;
    if (!gp::writeAnalysisFile(anaPath, a, srcId)) return 1;
  }
  std::vector<uint8_t> bytes;
  readBytes(anaPath, bytes);
  auto an = std::make_shared<gp::MelodicAnalysis>();
  gp::AnalysisFileInfo info;
  if (!gp::decodeAnalysis(bytes.data(), bytes.size(), *an, &info)) return 1;
  if (!fs::exists(modelsPath)) {
    sc::AnalysisRef ana;
    ana.key = gp::analysisKey(srcId, gp::MelodicSettings{}, info.analyserVersion);
    ana.hash = hex(gp::fnv1a64(bytes.data(), bytes.size()));
    ana.version = info.analyserVersion;
    ana.file = "Audio/" + gl::sha256Hex(bytes.data(), bytes.size()) + ".glpitch";
    const sc::SourceRef src{srcId, kSr, static_cast<int64_t>(mono.size()), 2};
    gl::Json root = gl::Json::makeObject(), arr = gl::Json::makeArray();
    for (const Case& c : buildCases(*an, src, ana)) {
      gl::Json e = gl::Json::makeObject();
      e.object["name"] = gl::Json::makeString(c.name);
      e.object["opt"] = gl::Json::makeString(c.opt);
      e.object["model"] = sc::toJson(c.model);
      arr.array.push_back(e);
    }
    root.object["cases"] = arr;
    std::ofstream(modelsPath) << gl::jsonCompact(root) << "\n";
  }
  // this machine's lines (others kept)
  const std::string mk = machine();
  std::vector<std::string> keep;
  {
    std::ifstream in(goldenPath);
    std::string line;
    while (std::getline(in, line))
      if (line.rfind(mk + "\t", 0) != 0 && (line.rfind("any\t", 0) != 0 || mk != "mac-x64")) keep.push_back(line);
  }
  std::ofstream out(goldenPath);
  for (const auto& l : keep) out << l << "\n";
  out << mk << "\taudio\t" << hex(hashOf(*audio)) << "\n";
  {
    gp::MelodicAnalysis a;
    gp::analyseMelodicVersion(2, mono.data(), static_cast<int64_t>(mono.size()), kSr, gp::MelodicSettings{}, a);
    const std::vector<uint8_t> b = gp::encodeAnalysis(a, srcId);
    out << mk << "\tanalysis\t" << hex(gp::fnv1a64(b.data(), b.size())) << "\n";
  }
  for (const Case& c : loadCases(modelsPath)) {
    const Rendered r = renderCase(audio, an, c);
    out << mk << "\ttake " << c.name << "\t" << hex(hashOf(r.take)) << "\n";
    out << mk << "\tkey " << c.name << "\t" << gp::takeKey(c.model, kSr) << "\n";
    if (mk == "mac-x64") {
      char b[64];
      std::snprintf(b, sizeof b, "%.9g %.9g", rmsOf(r.take), rmsDiff(r.take, *audio));
      out << "any\trms " << c.name << "\t" << b << "\n";
    }
  }
  std::printf("recorded %s\n", mk.c_str());
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 3 && std::string(argv[1]) == "--record") return record(argv[2]);
  const std::string dir = kDir;
  const std::string mk = machine();
  const auto g = loadGolden(dir + "/golden.tsv");
  auto gold = [&](const std::string& item) {
    auto it = g.find(mk + "\t" + item);
    return it == g.end() ? std::string() : it->second;
  };
  const auto audio = std::make_shared<const std::vector<std::vector<float>>>(fixtureAudio());
  const std::vector<float> mono = monoOf(*audio);
  // 1. the audio is the fixture's on this machine (else the exact checks cannot apply here)
  const bool exact = !gold("audio").empty() && gold("audio") == hex(hashOf(*audio));
  if (gold("audio").empty()) std::printf("# no golden hashes for %s: exact checks skipped, tolerances only\n", mk.c_str());
  else expect(exact, "the generated fixture audio is the same as when the golden hashes were made");

  // 2. the old project's saved analysis reads back as analyser 2
  std::vector<uint8_t> bytes;
  expect(readBytes(dir + "/take.glpitch", bytes) && !bytes.empty(), "the old project's analysis file is there");
  auto an = std::make_shared<gp::MelodicAnalysis>();
  gp::AnalysisFileInfo info;
  std::string err;
  expect(gp::decodeAnalysis(bytes.data(), bytes.size(), *an, &info, &err), ("the old analysis decodes " + err).c_str());
  expect(info.analyserVersion == 2 && an->notes.size() >= 5, "it was made by analyser 2 and holds the phrase's five notes");

  // 3. analyser 2 (by version: the frozen copy once the live analyser moves on) run again gives the same analysis (bit for bit on this machine kind; the notes everywhere)
  {
    gp::MelodicAnalysis a;
    gp::analyseMelodicVersion(2, mono.data(), static_cast<int64_t>(mono.size()), kSr, gp::MelodicSettings{}, a);
    const std::vector<uint8_t> b = gp::encodeAnalysis(a, info.sourceId);
    if (exact) {
      expect(hex(gp::fnv1a64(b.data(), b.size())) == gold("analysis"), "analyser 2 on the fixture: bit-identical to its golden analysis");
      expect(b == bytes, "analyser 2 on the fixture: the same bytes as the old project's file");
    }
    bool same = a.notes.size() == an->notes.size();
    for (size_t i = 0; same && i < a.notes.size(); ++i)
      same = std::fabs(a.notes[i].pitch - an->notes[i].pitch) < 0.05 && std::llabs(a.notes[i].start - an->notes[i].start) <= 2 * a.hop;
    expect(same, "analyser 2 on the fixture: the old project's notes (every machine)");
  }

  // 4. every case: the take straight from the renderer, and from the service in an old project folder
  const std::vector<Case> cases = loadCases(dir + "/models.json");
  expect(cases.size() >= 10, "the old project's Scribe models load");
  const fs::path tmp = fs::temp_directory_path() / ("gl_scribe_golden_" + std::to_string(static_cast<long long>(std::chrono::steady_clock::now().time_since_epoch().count())));
  const fs::path proj = tmp / "project", cache = tmp / "cache";
  std::error_code ec;
  fs::create_directories(proj / "Audio", ec);
  const std::string shared = "Audio/" + gl::sha256Hex(bytes.data(), bytes.size()) + ".glpitch";
  fs::copy_file(dir + "/take.glpitch", proj / shared, fs::copy_options::overwrite_existing, ec);
  lk::Service& svc = lk::Service::get();
  svc.setFolders(proj.string(), cache.string());
  const gl::SamplePtr smp = sampleOf(*audio);
  int differ = 0, checked = 0;
  for (const Case& c : cases) {
    expect(c.model.ana.version == 2 && c.model.ana.file == shared, ("case " + c.name + ": an old project's model (analyser 2, its shared file)").c_str());
    const Rendered r = renderCase(audio, an, c);
    expect(r.ok, ("case " + c.name + ": renders").c_str());
    const std::string h = hex(hashOf(r.take));
    if (exact) {
      ++checked;
      if (h != gold("take " + c.name)) {
        ++differ;
        std::printf("# take differs: %s (%s, golden %s)\n", c.name.c_str(), h.c_str(), gold("take " + c.name).c_str());
      }
      expect(gp::takeKey(c.model, kSr) == gold("key " + c.name), ("case " + c.name + ": its take key is unchanged (cached takes still found)").c_str());
    }
    {
      auto it = g.find("any\trms " + c.name);
      double r0 = 0, d0 = 0;
      if (it != g.end() && std::sscanf(it->second.c_str(), "%lf %lf", &r0, &d0) == 2) {
        const double r1 = rmsOf(r.take), d1 = rmsDiff(r.take, *audio);
        expect(std::fabs(r1 - r0) <= 1e-3 * r0 + 1e-9 && std::fabs(d1 - d0) <= 1e-3 * std::max(d0, r0 * 1e-3) + 1e-7,
               ("case " + c.name + ": level and difference from the source as golden (every machine)").c_str());
      }
    }
    // The service: what a program build of the old project plays (options are test-only: not through it).
    if (c.opt.empty() && !lk::modelNeutral(c.model)) {
      gl::SamplePtr t = svc.take("golden:" + c.name, c.model, smp, true);
      bool same = t && t->frames() == r.take[0].size() && !t->mono();
      for (size_t i = 0; same && i < t->frames(); ++i) same = t->left[i] == r.take[0][i] && t->right[i] == r.take[1][i];
      expect(same, ("case " + c.name + ": the service plays the same take from the old project folder").c_str());
    }
  }
  if (exact) {
    std::printf("# golden takes: %d checked on %s, %d differ\n", checked, mk.c_str(), differ);
    expect(differ == 0, "every old Scribe renders bit-identically to its golden take");
  }
  svc.reset();

  // 5. K-470 K1: an old project copied without its analysis file (or a collaborator's file not here yet). Its own
  // analyser reads the sound again: the same notes, the same take, and (bytes equal on this machine) the file back.
  const Case* pc = nullptr;
  for (const Case& c : cases)
    if (c.name == "pitch") pc = &c;
  expect(pc != nullptr, "the pitch case is there");
  if (pc) {
    const Rendered want = renderCase(audio, an, *pc);
    auto sameTake = [&](const gl::SamplePtr& t) {
      bool same = t && t->frames() == want.take[0].size() && !t->mono();
      for (size_t i = 0; same && i < t->frames(); ++i) same = t->left[i] == want.take[0][i] && t->right[i] == want.take[1][i];
      return same;
    };
    // (a) an offline render (export) of the project
    const fs::path p2 = tmp / "nofile", c2 = tmp / "cache2";
    fs::create_directories(p2 / "Audio", ec);
    svc.setFolders(p2.string(), c2.string());
    gl::SamplePtr t = svc.take("golden:nofile", pc->model, smp, true);
    expect(t != nullptr, "missing analysis file: an offline render still plays the edited take (not the original)");
    if (exact) {
      expect(sameTake(t), "missing analysis file: the offline take is bit-identical to the old project's");
      std::vector<uint8_t> back;
      expect(readBytes((p2 / shared).string(), back) && back == bytes, "missing analysis file: the same bytes, so the file is back under its name");
    }
    svc.reset();
    // (b) the app: the service's own loop, as the editor and the program builds drive it
    const fs::path p3 = tmp / "nofile2", c3 = tmp / "cache3";
    fs::create_directories(p3 / "Audio", ec);
    svc.setFolders(p3.string(), c3.string());
    const std::string owner = "golden:nofile2";
    lk::Status st;
    sc::Model wb;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    while (std::chrono::steady_clock::now() < until) {
      svc.update(owner, smp, pc->model, &wb);
      st = svc.status(owner);
      if (st.takeReady || st.phase == lk::Phase::Failed) break;
      svc.waitIdle(50);
    }
    std::printf("# missing file, app loop: phase %s, take %s %s\n", lk::phaseName(st.phase), st.takeReady ? "ready" : "not ready", st.error.c_str());
    expect(st.takeReady, "missing analysis file: the app makes the take again (it no longer waits forever)");
    if (exact && st.takeReady) expect(sameTake(svc.take(owner, pc->model, smp, true)), "missing analysis file: the app's take is bit-identical to the old project's");
    svc.reset();
  }
  fs::remove_all(tmp, ec);
  return finish();
}
