// Gridline - Scribe analysis cache and the analysis mode ("Melody" or "Chords and parts"):
//   1. a melodic analysis keeps the key it always had (old projects find their .glpitch by it)
//   2. the same sound and settings read as chords have another key
//   3. the analysis worker makes a polyphonic analysis when asked for one, and does not hand back the melodic
//      analysis of the same sound from memory or from its folder; the melodic one is still there afterwards
//   4. a second worker on the same folder reads both from disk, each in its own mode
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>
#include "../../src/engine/pitch/AnalysisFile.h"
#include "../../src/engine/pitch/AnalysisWorker.h"
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../Check.h"
#include "scribe_poly_synth.h"

namespace gp = gl::pitch;
namespace sp = scribe_poly;

namespace {

// Sets the settings' analysis mode (0 melodic, 1 polyphonic) where the build has one.
template <class S, class = void>
struct HasMode : std::false_type {};
template <class S>
struct HasMode<S, std::void_t<decltype(std::declval<S&>().mode)>> : std::true_type {};
template <class S>
void setMode(S& s, int mode) {
  if constexpr (HasMode<S>::value) s.mode = static_cast<decltype(s.mode)>(mode);
  else (void)s, (void)mode;
}

std::shared_ptr<const gp::MelodicAnalysis> wait(const std::shared_ptr<gp::AnalysisJob>& j) {
  for (int i = 0; i < 6000 && !j->finished(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  return j->state() == gp::AnalysisJob::Done ? j->result() : nullptr;
}

bool overlapping(const gp::MelodicAnalysis& a) {
  for (size_t i = 1; i < a.notes.size(); ++i)
    if (a.notes[i].start < a.notes[i - 1].end) return true;
  return false;
}

}  // namespace

int main() {
  // 1. the melodic key of fixed settings, as every build before the mode existed made it
  {
    gp::MelodicSettings s;
    s.fminHz = 65, s.fmaxHz = 1100, s.sensitivity = 0.5;
    const std::string k2 = gp::analysisKey("0123456789abcdef", s, 2), k3 = gp::analysisKey("0123456789abcdef", s, 3);
    std::printf("melodic keys: v2 %s v3 %s\n", k2.c_str(), k3.c_str());
    expect(k2 == "c3b3272257d333f2" && k3 == "ea5b770d2421a3bf", "a melodic analysis keeps the key it always had");
  }

  // 2. the same settings read as chords
  gp::MelodicSettings mel, poly;
  setMode(poly, 1);
  {
    const std::string a = gp::analysisKey("src", mel), b = gp::analysisKey("src", poly);
    expect(a != b, "the same sound and settings read as chords have another key");
  }

  // 3. one worker, one folder: melodic first, then chords
  sp::Opts o;
  o.seed = 9101, o.kind = sp::Kind::Keys, o.seconds = 5, o.maxVoices = 4;
  const sp::Piece p = sp::make(o);
  auto mono = std::make_shared<const std::vector<float>>(p.x);
  const std::string dir = (std::filesystem::temp_directory_path() / "gl_scribe_poly_cache").string();
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  {
    gp::AnalysisWorker w(dir);
    const auto m = wait(w.request("chords", mono, p.sr, mel));
    expect(m && m->mode == 0, "the melodic analysis is melodic");
    const auto c = wait(w.request("chords", mono, p.sr, poly));
    std::printf("chords: %zu notes, mode %d, overlapping %d\n", c ? c->notes.size() : 0, c ? int(c->mode) : -1, c ? int(overlapping(*c)) : 0);
    expect(c && c->mode == 1, "asked for chords, the worker makes a polyphonic analysis (not the melodic one from memory)");
    expect(c && overlapping(*c), "its notes overlap (the chords)");
    expect(w.computed() == 2, "both analyses were computed");
    const auto m2 = w.cached("chords", mel);
    expect(m2 && m2->mode == 0, "the melodic analysis is still the melodic one in memory");
    expect(w.cachePath(gp::analysisKey("chords", mel)) != w.cachePath(gp::analysisKey("chords", poly)), "they are two files");
  }
  // 4. a fresh worker on the same folder: both from disk
  {
    gp::AnalysisWorker w(dir);
    const auto jc = w.request("chords", mono, p.sr, poly);
    const auto c = wait(jc);
    expect(c && c->mode == 1 && jc->fromDisk(), "a second worker reads the polyphonic analysis from disk, polyphonic");
    const auto jm = w.request("chords", mono, p.sr, mel);
    const auto m = wait(jm);
    expect(m && m->mode == 0 && jm->fromDisk(), "and the melodic one, melodic");
    expect(w.computed() == 0, "nothing computed again");
  }
  // a melodic file under the polyphonic key (an older build wrote it there) is not taken for chords
  {
    gp::AnalysisWorker w(dir);
    const auto m = w.request("chords", mono, p.sr, mel);
    wait(m);
    const std::string from = w.cachePath(gp::analysisKey("chords", mel)), to = w.cachePath(gp::analysisKey("chords", poly));
    if (from != to) std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing);
  }
  {
    gp::AnalysisWorker w(dir);
    const auto c = wait(w.request("chords", mono, p.sr, poly));
    expect(c && c->mode == 1 && w.computed() == 1, "a melodic file under the chords key is made again as chords");
  }
  std::filesystem::remove_all(dir);
  return finish();
}
