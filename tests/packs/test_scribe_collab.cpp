// Gridline - Scribe document model in a collaborative project (K-84, MODEL.md section 6), on the
// project CRDT itself (src/collab/Crdt.cpp, built into this test): two peers seeding the same take at
// once from different analyses end with one note set (never a union); different notes and different
// fields of one note merge; the same field goes to the later writer; normalize() repairs a
// concurrent overlap the same way on both peers. Silent.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../../src/collab/Crdt.cpp"
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../../src/engine/pitch/ScribeModel.h"
#include "../Check.h"
#include "scribe_synth.h"

namespace gc = gl::collab;
namespace gp = gl::pitch;
namespace sc = gl::pitch::scribe;

namespace {

struct Peer {
  gc::Replica r;
  gc::SiteId site;
  uint64_t t;
  explicit Peer(gc::SiteId s, uint64_t t0) : site(s), t(t0) {}
  std::vector<gc::Op> edit(const gl::Json& model) {
    std::vector<gc::Op> ops;
    r.diff({"model"}, model, site, [&] { return ++t; }, ops);
    return ops;
  }
  void apply(const std::vector<gc::Op>& ops, gc::SiteId s) {
    for (const gc::Op& op : ops) r.apply(op, s);
  }
  sc::Model model() const {
    sc::Model m;
    sc::fromJson(r.materialize({"model"}), m);
    return m;
  }
};

std::vector<std::string> ids(const sc::Model& m) {
  std::vector<std::string> v;
  for (const auto& n : m.notes) v.push_back(n.id + "@" + std::to_string(n.t0));
  return v;
}

}  // namespace

int main() {
  scribe_synth::Opts o;
  o.seed = 21;
  o.seconds = 10;
  const scribe_synth::Voice v = scribe_synth::sing(o);
  gp::MelodicSettings s1, s2;
  s1.fminHz = s2.fminHz = 120;
  s1.fmaxHz = s2.fmaxHz = 900;
  s2.sensitivity = 0.95;  // another peer's local analysis: other note boundaries
  s2.hopSeconds = 0.003;
  gp::MelodicAnalysis a1, a2;
  gp::analyseMelodic(v.x.data(), static_cast<int64_t>(v.x.size()), v.sr, s1, a1);
  gp::analyseMelodic(v.x.data(), static_cast<int64_t>(v.x.size()), v.sr, s2, a2);
  const sc::SourceRef src{"take", v.sr, static_cast<int64_t>(v.x.size()), 1};
  const sc::Model seedA = sc::seedFromAnalysis(a1, src, sc::AnalysisRef{}), seedB = sc::seedFromAnalysis(a2, src, sc::AnalysisRef{});
  expect(ids(seedA) != ids(seedB), "the two analyses give different note sets (the race is real)");

  // the empty model (no notes key) is in the document first
  sc::Model empty;
  empty.src = src;
  const gl::Json e = sc::toJson(empty);
  expect(!e.find("notes"), "an unseeded model has no notes key");
  Peer A(2, 1000), B(3, 1000), C(1, 10);
  {
    std::vector<gc::Op> base;
    C.r.diff({"model"}, e, C.site, [&] { return ++C.t; }, base);
    for (const auto& op : base) C.r.apply(op, C.site);
    A.apply(base, C.site);
    B.apply(base, C.site);
  }
  // both seed at once
  const auto opsA = A.edit(sc::toJson(seedA));
  const auto opsB = B.edit(sc::toJson(seedB));
  A.apply(opsA, A.site), A.apply(opsB, B.site);
  B.apply(opsB, B.site), B.apply(opsA, A.site);
  const sc::Model mA = A.model(), mB = B.model();
  std::printf("seeding race: peer A %zu notes, peer B %zu notes; merged %zu / %zu\n", seedA.notes.size(), seedB.notes.size(), mA.notes.size(), mB.notes.size());
  expect(ids(mA) == ids(mB), "concurrent seeds: both peers end with the same notes");
  expect(ids(mA) == ids(seedA) || ids(mA) == ids(seedB), "concurrent seeds: one peer's note set wins whole, never a union");

  // edits on the merged model
  const sc::Model base = mA;
  if (base.notes.size() >= 3) {
    sc::Model ea = base, eb = base;
    ea.notes[0].pitch += 2;        // A: note 0 pitch
    eb.notes[1].gainDb = -6;       // B: note 1 level
    ea.notes[2].formant = 1;       // same note, different fields
    eb.notes[2].drift = 0.5f;
    const auto oa = A.edit(sc::toJson(ea)), ob = B.edit(sc::toJson(eb));
    A.apply(oa, A.site), A.apply(ob, B.site);
    B.apply(ob, B.site), B.apply(oa, A.site);
    const sc::Model ra = A.model(), rb = B.model();
    expect(gl::jsonCompact(sc::toJson(ra)) == gl::jsonCompact(sc::toJson(rb)), "edits converge on both peers");
    expect(std::fabs(ra.notes[0].pitch - base.notes[0].pitch - 2) < 1e-3 && ra.notes[1].gainDb == -6, "different notes edited at once: both kept");
    expect(ra.notes[2].formant == 1 && ra.notes[2].drift == 0.5f, "one note, different fields: both kept");
    // same field: the later writer wins
    sc::Model fa = ra, fb = ra;
    fa.notes[0].pitch = 70, fb.notes[0].pitch = 71;
    const auto pa = A.edit(sc::toJson(fa));
    B.t = A.t + 5;  // B writes later
    const auto pb = B.edit(sc::toJson(fb));
    A.apply(pa, A.site), A.apply(pb, B.site);
    B.apply(pb, B.site), B.apply(pa, A.site);
    expect(A.model().notes[0].pitch == 71 && B.model().notes[0].pitch == 71, "one field written by both: the later write wins on both peers");
    // a concurrent timing edit that makes two notes overlap is repaired the same way everywhere
    sc::Model ga = A.model(), gb = B.model();
    ga.notes[1].t0 = ga.notes[0].t0 + 100;  // (an edit no editor makes alone; a race can)
    gb.notes[0].t1 = gb.notes[1].t1;
    gl::Json ja = sc::toJson(ga), jb = sc::toJson(gb);
    const auto qa = A.edit(ja), qb = B.edit(jb);
    A.apply(qa, A.site), A.apply(qb, B.site);
    B.apply(qb, B.site), B.apply(qa, A.site);
    const sc::Model na = A.model(), nb = B.model();
    bool ordered = true;
    for (size_t i = 1; i < na.notes.size(); ++i) ordered = ordered && na.notes[i].t0 >= na.notes[i - 1].t1;
    expect(ordered && ids(na) == ids(nb), "a racing overlap is repaired deterministically on both peers");
  }
  return finish();
}
