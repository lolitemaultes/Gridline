// Gridline - Scribe's shared analysis file in a collaborative project (K-470 K0, plan 3.7): how a collaborator
// receives "Audio/<sha256>.glpitch".
//
// The analysis decides the note ids every edit is keyed by, and two CPUs may not analyse alike; so the peer that
// analysed first shares its file and every other peer seeds and renders from that same file (ScribeLink.h step 2).
// Two peers in memory (tests/collab/CollabSim.h, the J-111 session over a simulated network): the first one has a
// Scribe instrument and an edited audio clip whose models name a shared analysis file in its project folder; the
// second one must receive that file, byte for byte, as it receives the audio. K-470 K6: the same for a Scribe switched
// to chords and parts (one undo step for the one who switched; the collaborator gets the polyphonic model and its
// file). Silent.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "../../src/core/Sha256.h"
#include "../../src/core/Update.h"
#include "../../src/engine/Export.h"
#include "../../src/engine/pitch/AnalysisFile.h"
#include "../../src/engine/pitch/MelodicAnalysis.h"
#include "../../src/engine/pitch/PolyAnalysis.h"
#include "../../src/engine/pitch/ScribeLink.h"
#include "../../src/engine/pitch/ScribeModel.h"
#include "../Check.h"
#include "../collab/CollabSim.h"
#include "scribe_poly_synth.h"
#include "scribe_synth.h"

namespace gp = gl::pitch;
namespace sc = gl::pitch::scribe;
namespace lk = gl::pitch::link;
using namespace sim;

namespace {

struct Duo {
  Clock clock;
  Net net;
  Peer a, b;
  explicit Duo(uint32_t seed, const std::string& name) : net(seed) {
    a.label = "Alex", b.label = "Sam";
    a.id = crypto::Identity::generate(), b.id = crypto::Identity::generate();
    a.doc.reset(makeEmptySong());
    a.folder = tmpDir(name + "_a"), b.folder = tmpDir(name + "_b");
    std::string err;
    a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
    if (!a.s) std::printf("create failed: %s\n", err.c_str());
    net.add(&a);
    b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
    a.s->admitMember(memberOf(b));
    net.add(&b);
    net.connect(&a, &b);
  }
};

std::string writeVoice(const std::string& path, uint64_t seed) {
  scribe_synth::Opts o;
  o.seed = seed, o.seconds = 3, o.sr = 24000;
  const scribe_synth::Voice v = scribe_synth::sing(o);
  AudioBuffer buf(1, v.x.size());
  std::copy(v.x.begin(), v.x.end(), buf.data.begin());
  std::filesystem::create_directories(std::filesystem::path(path).parent_path());
  writeWavFile(path, buf, 24000, 16);
  return path;
}

// Analyses the voice, writes its shared file into `folder`/Audio and returns a seeded model naming it.
sc::Model analysedModel(const std::string& wav, const std::string& folder, std::string* rel) {
  SamplePtr s = loadSample(wav);
  gp::MelodicAnalysis a;
  gp::analyseMelodic(s->left.data(), static_cast<int64_t>(s->frames()), s->sampleRate, gp::MelodicSettings{}, a);
  const std::string id = lk::soundId(*s);
  const std::vector<uint8_t> bytes = gp::encodeAnalysis(a, id);
  *rel = "Audio/" + sha256Hex(bytes.data(), bytes.size()) + ".glpitch";
  std::ofstream(folder + "/" + *rel, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  sc::AnalysisRef ana;
  ana.version = gp::kMelodicAnalyserVersion;
  ana.file = *rel;
  sc::Model m = sc::seedFromAnalysis(a, sc::SourceRef{id, s->sampleRate, static_cast<int64_t>(s->frames()), 1}, ana);
  if (!m.notes.empty()) m.notes[0].pitch += 1;  // an edit
  return m;
}

// K-470 K6: the same, read as chords and parts (generated chords).
sc::Model polyModel(const std::string& wav, const std::string& folder, std::string* rel) {
  SamplePtr s = loadSample(wav);
  gp::MelodicAnalysis a;
  gp::analysePolyphonic(s->left.data(), static_cast<int64_t>(s->frames()), s->sampleRate, gp::PolySettings{}, a);
  const std::string id = lk::soundId(*s);
  const std::vector<uint8_t> bytes = gp::encodeAnalysis(a, id);
  *rel = "Audio/" + sha256Hex(bytes.data(), bytes.size()) + ".glpitch";
  std::ofstream(folder + "/" + *rel, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  sc::AnalysisRef ana;
  ana.version = gp::kPolyAnalyserVersion;
  ana.file = *rel;
  return sc::seedFromAnalysis(a, sc::SourceRef{id, s->sampleRate, static_cast<int64_t>(s->frames()), 1}, ana);
}

bool overlapping(const sc::Model& m) {
  for (size_t i = 0; i < m.notes.size(); ++i)
    for (size_t j = i + 1; j < m.notes.size(); ++j)
      if (m.notes[i].t0 < m.notes[j].t1 && m.notes[j].t0 < m.notes[i].t1) return true;
  return false;
}

bool arrived(const Peer& p, const std::string& rel) {
  const std::string f = p.folder + "/" + rel;
  return std::filesystem::exists(f) && update::sha256File(f) == std::filesystem::path(rel).stem().string();
}

}  // namespace

int main() {
  // ---- the Scribe instrument (its model in the channel's plugin state)
  {
    Duo d(41, "scribe_files_plugin");
    settle(d.net, {&d.a, &d.b}, d.clock);
    const std::string wav = writeVoice(tmpDir("scribe_files_src") + "/voice.wav", 7);
    const ObjectId ch = d.a.doc.addChannel("Voice", "gl.scribe");
    d.a.doc.editChannel(ch, "sample", [&](Channel& c) { c.plugin.data = wav; });
    d.a.s->frame(d.net.now);
    const std::string local = d.a.doc.song().channel(ch)->plugin.data;
    std::string rel;
    const sc::Model m = analysedModel(local, d.a.folder, &rel);
    d.a.doc.editChannel(ch, "notes", [&](Channel& c) { c.plugin.model = jsonCompact(sc::toJson(m)); });
    for (int i = 0; i < 1500 && !(arrived(d.b, rel) && d.b.doc.song().channel(ch) && std::filesystem::exists(d.b.doc.song().channel(ch)->plugin.data)); ++i)
      run(d.net, {&d.a, &d.b}, d.clock, 0.02);
    const Channel* cb = d.b.doc.song().channel(ch);
    expect(cb && cb->plugin.model.find(rel) != std::string::npos, "the collaborator has the Scribe's model, naming the shared analysis file");
    expect(cb && std::filesystem::exists(cb->plugin.data), "the collaborator has the Scribe's audio");
    expect(arrived(d.b, rel), "the collaborator receives the Scribe's analysis file (Audio/<sha256>.glpitch), verified");
  }
  // ---- an edited audio clip (its model in the clip's link)
  {
    Duo d(43, "scribe_files_clip");
    settle(d.net, {&d.a, &d.b}, d.clock);
    const std::string wav = writeVoice(tmpDir("scribe_files_src2") + "/take.wav", 9);
    const ObjectId ch = d.a.doc.addChannel("Take", "gl.sampler");
    d.a.doc.editChannel(ch, "sample", [&](Channel& c) {
      c.plugin.data = wav;
      c.audioClip = true;
    });
    d.a.s->frame(d.net.now);
    const std::string local = d.a.doc.song().channel(ch)->plugin.data;
    std::string rel;
    const sc::Model m = analysedModel(local, d.a.folder, &rel);
    ObjectId clip = kNoId;
    d.a.doc.editSong("Add clip", [&](Song& s) {
      Clip c;
      c.id = s.allocateId();
      c.kind = ClipKind::Audio;
      c.source = ch;
      c.start = 0;
      c.length = s.ppq * 4;
      lk::ClipLink l;
      c.scribe = lk::clipLinkText(l, m);
      s.playlist.push_back(c);
      clip = c.id;
    });
    for (int i = 0; i < 1500 && !arrived(d.b, rel); ++i) run(d.net, {&d.a, &d.b}, d.clock, 0.02);
    const Clip* cb = nullptr;
    for (const Clip& c : d.b.doc.song().playlist)
      if (c.id == clip) cb = &c;
    expect(cb && cb->scribe.find(rel) != std::string::npos, "the collaborator has the clip's Scribe link, naming the shared analysis file");
    expect(arrived(d.b, rel), "the collaborator receives the clip's analysis file, verified");
  }
  // ---- K-470 K6: a Scribe switched to chords and parts
  {
    Duo d(47, "scribe_files_poly");
    settle(d.net, {&d.a, &d.b}, d.clock);
    scribe_poly::Opts po;
    po.seed = 9700, po.kind = scribe_poly::Kind::Keys, po.seconds = 3, po.sr = 24000;
    const scribe_poly::Piece pc = scribe_poly::make(po);
    const std::string wav = tmpDir("scribe_files_src3") + "/chords.wav";
    {
      AudioBuffer buf(1, pc.x.size());
      std::copy(pc.x.begin(), pc.x.end(), buf.data.begin());
      writeWavFile(wav, buf, 24000, 16);
    }
    const ObjectId ch = d.a.doc.addChannel("Keys", "gl.scribe");
    d.a.doc.editChannel(ch, "sample", [&](Channel& c) { c.plugin.data = wav; });
    d.a.s->frame(d.net.now);
    const std::string local = d.a.doc.song().channel(ch)->plugin.data;
    std::string melRel, polyRel;
    const sc::Model mel = analysedModel(local, d.a.folder, &melRel);
    d.a.doc.editChannel(ch, "notes", [&](Channel& c) { c.plugin.model = jsonCompact(sc::toJson(mel)); });
    // the switch: one model op, one undo step for the one who made it
    sc::Model sw = mel;
    const size_t before = d.a.doc.history().position();
    expect(lk::ops::setAnalyseMode(sw, true), "the switch changes the model");
    d.a.doc.editChannel(ch, "scribe: analyse as chords and parts", [&](Channel& c) { c.plugin.model = jsonCompact(sc::toJson(sw)); });
    expect(d.a.doc.history().position() == before + 1, "the switch is one undo step");
    // the switching peer analyses and shares the polyphonic file (what its link does)
    const sc::Model poly = polyModel(local, d.a.folder, &polyRel);
    d.a.doc.editChannel(ch, "notes", [&](Channel& c) { c.plugin.model = jsonCompact(sc::toJson(poly)); });
    for (int i = 0; i < 1500 && !arrived(d.b, polyRel); ++i) run(d.net, {&d.a, &d.b}, d.clock, 0.02);
    for (int i = 0; i < 50; ++i) run(d.net, {&d.a, &d.b}, d.clock, 0.02);
    const Channel* cb = d.b.doc.song().channel(ch);
    sc::Model mb;
    Json j;
    const bool parsed = cb && jsonParse(cb->plugin.model, j) && sc::fromJson(j, mb);
    expect(parsed && mb.ana.mode == "polyphonic" && mb.ana.file == polyRel, "the collaborator has the chords-and-parts model, naming its file");
    expect(parsed && mb.notes.size() == poly.notes.size() && overlapping(mb), "with the same overlapping notes");
    expect(arrived(d.b, polyRel), "the collaborator receives the polyphonic analysis file, verified");
  }
  const int rc = finish();
  if (rc == 0) {  // (passing output is not kept)
    std::error_code ec;
    for (const char* n : {"scribe_files_clip_a", "scribe_files_clip_b", "scribe_files_plugin_a", "scribe_files_plugin_b", "scribe_files_src", "scribe_files_src2",
                          "scribe_files_poly_a", "scribe_files_poly_b", "scribe_files_src3"})
      std::filesystem::remove_all(std::filesystem::current_path() / "collab_test_tmp" / n, ec);
    std::filesystem::remove(std::filesystem::current_path() / "collab_test_tmp", ec);  // (only when empty)
  }
  return rc;
}
