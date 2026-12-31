// Gridline — K-478 L1: the browser index keeps the library's facts. A version 4 cache (written here the
// way K-218's Gridline writes it) still loads, keeps every tempo, key, tag and star, and gets its facts in
// the background (stage B) without touching them; the version 5 cache stays readable by a version 4
// reader; the likeness vectors live in browser-likeness.bin, and a damaged one is rebuilt; an unsure
// audio type gives way to a clear kind word in the name. Every file is generated under the test's own
// temporary folder.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "../Check.h"
#include "../Hermetic.h"
#include "core/BrowserIndex.h"
#include "core/Json.h"
#include "core/WavWriter.h"
#include "k478_corpus.h"

using namespace gl;
using browse::FileMeta;
namespace fs = std::filesystem;

namespace {

fs::path dir() { return fs::temp_directory_path() / "k478_index"; }

// The path as the index keeps and writes it: with '/' on Windows too, in version 4 as well.
std::string wav(const std::string& rel, const k478::Item& it) {
  AudioBuffer b(it.R.empty() ? 1 : 2, it.L.size());
  for (size_t i = 0; i < it.L.size(); ++i) {
    b.at(0, i) = it.L[i];
    if (!it.R.empty()) b.at(1, i) = it.R[i];
  }
  const fs::path p = dir() / "lib" / rel;
  fs::create_directories(p.parent_path());
  writeWav(p.string(), b, static_cast<int>(k478::kSr), 16);
  return p.generic_string();
}

// The path the way the system spells it (Windows: with a backslash).
std::string native(const std::string& p) { return fs::path(p).make_preferred().string(); }

std::string readAll(const std::string& f) {
  std::ifstream in(f, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}
void writeAll(const std::string& f, const std::string& s) {
  std::ofstream out(f, std::ios::binary | std::ios::trunc);
  out << s;
}

// A version 4 reader, frozen as K-218's Gridline had it: the format name, a version of 4 or more, and
// the entries' size, mtime, tempo, key and sound. Returns the entries it keeps.
int frozenV4Read(const std::string& file, double& bpmOf, const std::string& path) {
  Json j;
  if (!jsonParse(readAll(file), j) || j.text("format") != "gridline-browser-index") return -1;
  if (j.num("version") < 4) return 0;
  const Json* f = j.find("files");
  if (!f || !f->is(Json::Type::Object)) return 0;
  int n = 0;
  for (const auto& [p, e] : f->object) {
    if (e.num("s") <= 0) continue;
    if (p == path) bpmOf = e.num("bpm");
    ++n;
  }
  return n;
}

void testV4Upgrade() {
  fs::remove_all(dir());
  const std::string kick = wav("drums/kick_hard.wav", k478::kick(2));
  const std::string clap = wav("drums/thing_a.wav", k478::clap(1));
  const std::string loop = wav("loops/groove_128bpm.wav", k478::drumLoop(2));  // plays at 120: its name says 128
  const std::string bass = wav("bass/low_one.wav", k478::bass(3));
  const std::vector<std::string> files = {kick, clap, loop, bass};

  // 1. What a version 4 Gridline knew: one pass of today's index without a cache, written out with the
  // version 4 keys only (the facts left out), plus a user tag and a star.
  std::vector<FileMeta> v4;
  {
    browse::Index ix0;
    ix0.setRoots({{(dir() / "lib").string(), true}});
    ix0.start();
    ix0.waitIdle();
    for (const auto& f : files) {
      FileMeta m;
      expect(ix0.lookup(f, m), "setup: file indexed");
      v4.push_back(m);
    }
  }
  const std::string cache = (dir() / "config" / "browser-index.json").string();
  fs::create_directories(dir() / "config");
  {
    Json root = Json::makeObject(), fl = Json::makeObject(), tags = Json::makeObject();
    root.object["format"] = Json::makeString("gridline-browser-index");
    root.object["version"] = Json::makeNumber(4);
    for (const FileMeta& m : v4) {
      Json e = Json::makeObject();
      e.object["s"] = Json::makeNumber(static_cast<double>(m.size));
      e.object["m"] = Json::makeNumber(static_cast<double>(m.mtime));
      e.object["sec"] = Json::makeNumber(m.seconds);
      e.object["rate"] = Json::makeNumber(m.rate);
      e.object["ch"] = Json::makeNumber(m.channels);
      if (m.bpm > 0) e.object["bpm"] = Json::makeNumber(m.bpm);
      if (m.path == loop) e.object["key"] = Json::makeNumber(9 + 12);  // A minor, from a loop file's own tags
      e.object["peaks"] = Json::makeString(m.peaks);
      if (!m.sound.empty()) e.object["snd"] = Json::makeString(m.sound);
      fl.object[m.path] = std::move(e);
    }
    Json t = Json::makeArray();
    t.array.push_back(Json::makeString("mine"));
    t.array.push_back(Json::makeString("starred"));
    tags.object[kick] = std::move(t);
    root.object["files"] = std::move(fl);
    root.object["tags"] = std::move(tags);
    writeAll(cache, jsonStringify(root, 0));
  }
  expect(v4[2].bpm == 128, "setup: the loop's name gives its tempo");

  // 2. Today's index loads it: every entry kept, no facts yet.
  browse::Index ix;
  ix.setCacheFile(cache);
  expect(ix.load(), "v4 cache loads");
  FileMeta m;
  expect(ix.lookup(kick, m) && m.analysed && m.factsVersion == 0 && m.type.empty(), "v4 entry kept, facts not yet known");
  expect(m.tags.size() == 2 && m.tags[1] == "starred", "v4: user tag and star kept");
  expect(ix.lookup(native(kick), m) && m.tags.size() == 2 && ix.tagsOf(native(kick)).size() == 2, "v4: found under the system's own spelling too, tag and star with it");
  expect(ix.lookup(loop, m) && m.bpm == 128 && m.key == 9 && m.minor, "v4: the loop's tempo and key kept");

  // 3. A pass: nothing changed on disk, so stage A has nothing to do; stage B fills the facts.
  ix.setRoots({{(dir() / "lib").string(), true}});
  ix.start();
  ix.waitIdle();
  expect(ix.factsPending() == 0, "stage B: queue drained");
  expect(ix.lookup(kick, m) && m.factsVersion == sound::kFactsVersion && m.type == "kick" && m.shot == sound::Shot::OneShot && m.hasLike,
         "stage B: kick has its facts");
  expect(m.tags.size() == 2, "stage B: tags untouched");
  expect(ix.lookup(clap, m) && m.type == "clap", "stage B: a clap K-218 could not name is a clap");
  expect(ix.lookup(loop, m) && m.bpm == 128 && m.key == 9 && m.minor && m.shot == sound::Shot::Loop, "stage B: name tempo and file key not overwritten");
  expect(ix.lookup(bass, m) && m.type == "bass" && m.root == k478::bass(3).root, "stage B: bass and its root");
  expect(!ix.search(browse::parseQuery("sound:clap")).empty(), "search: sound: finds the finer type");

  // 4. Saved as version 5, with the likeness file; a version 4 reader still reads every entry.
  expect(ix.save(), "v5 saved");
  Json j;
  expect(jsonParse(readAll(cache), j) && j.num("version") == 5, "cache is version 5");
  const Json* fe = j.find("files");
  const Json* ke = fe ? fe->find(kick) : nullptr;
  expect(ke && ke->num("fv") == sound::kFactsVersion && ke->text("ty") == "kick", "v5 entry carries its facts");
  double bpmSeen = 0;
  expect(frozenV4Read(cache, bpmSeen, loop) == 4 && bpmSeen == 128, "frozen v4 reader: v5 cache readable, every entry kept");
  const std::string like = ix.likenessFile();
  const std::string bin = readAll(like);
  expect(bin.size() == 16 + 4 * 48 && bin.compare(0, 6, "GLLIKE") == 0, "likeness file: header and 4 records of 48 bytes");

  // 5. A reload gives the same facts and vectors.
  FileMeta before;
  ix.lookup(kick, before);
  {
    browse::Index ix2;
    ix2.setCacheFile(cache);
    ix2.load();
    FileMeta after;
    expect(ix2.lookup(kick, after) && after.hasLike && after.like == before.like && after.type == before.type && after.root == before.root &&
               std::fabs(after.lufs - before.lufs) < 0.06f,
           "reload: facts and likeness vector restored");
  }

  // 6. A damaged likeness file: ignored on load, rebuilt by the next pass.
  {
    std::string bad = bin;
    bad.resize(bad.size() - 7);
    writeAll(like, bad);
    browse::Index ix3;
    ix3.setCacheFile(cache);
    ix3.load();
    FileMeta x;
    expect(ix3.lookup(kick, x) && !x.hasLike && x.factsVersion == sound::kFactsVersion, "damaged likeness file: vectors dropped, facts kept");
    ix3.setRoots({{(dir() / "lib").string(), true}});
    ix3.start();
    ix3.waitIdle();
    expect(ix3.lookup(kick, x) && x.hasLike && x.like == before.like, "damaged likeness file: rebuilt by the next pass");
    expect(readAll(like).size() == 16 + 4 * 48, "damaged likeness file: written whole again");
    // A foreign file in its place is ignored too.
    writeAll(like, std::string("GLLIKE\0\0", 8) + std::string(8, '\x7f'));
    browse::Index ix4;
    ix4.setCacheFile(cache);
    expect(ix4.load() && ix4.lookup(kick, x) && !x.hasLike, "foreign likeness header: ignored");
  }

  // 7. The snapshot: every audio entry, without the index's lock.
  auto snap = ix.snapshot();
  expect(snap && snap->files.size() == 4 && snap->generation == ix.generation(), "snapshot: every audio entry, current generation");
  bool allLike = true;
  for (const auto& e : snap->files) allLike = allLike && e.hasLike && !e.type.empty();
  expect(allLike, "snapshot: types and likeness vectors");
  expect(ix.snapshot().get() == snap.get(), "snapshot: reused while nothing changed");
}

// New files get their facts in stage A's single decode.
void testNewFiles() {
  fs::remove_all(dir());
  const std::string pad = wav("pads/soft.wav", k478::pad(1));
  browse::Index ix;
  ix.setCacheFile((dir() / "config" / "browser-index.json").string());
  ix.setRoots({{(dir() / "lib").string(), true}});
  ix.start();
  ix.waitIdle();
  FileMeta m;
  expect(ix.lookup(pad, m) && m.factsVersion == sound::kFactsVersion && m.type == "pad" && m.pcMask != 0 && m.tone >= 0, "new file: facts in the first pass");
}

// The name decides only when the audio is unsure.
void testNameOverride() {
  std::vector<float> noise(22050);
  k478::Noise n(7);
  for (size_t i = 0; i < noise.size(); ++i) noise[i] = 0.5f * n.next() * static_cast<float>(1.0 - static_cast<double>(i) / noise.size());
  FileMeta m;
  m.path = "/x/library/snare_07.wav";
  m.sound = "fx";
  browse::Index::applyFacts(m, noise, noise, 44100);
  expect(m.type == "snare" && m.typeConf >= sound::kUnsure, "unsure audio, clear name: the name's kind");
  FileMeta u;
  u.path = "/x/library/thing_07.wav";
  u.sound = "fx";
  browse::Index::applyFacts(u, noise, noise, 44100);
  expect(u.type == "fx" && u.typeConf < sound::kUnsure, "unsure audio, no kind in the name: marked unsure");
  FileMeta c;
  c.path = "/x/library/snare_08.wav";
  const auto kickItem = k478::kick(1);
  c.sound = "kick";
  browse::Index::applyFacts(c, kickItem.L, kickItem.L, 44100);
  expect(c.type == "kick", "sure audio: the name does not override it");
  // A short hat K-218 cannot read: unsure, so a clear name decides; with no kind in the name it stays an unsure hat.
  std::vector<float> tick(3528);
  for (size_t i = 0; i < tick.size(); ++i) tick[i] = 0.6f * n.next() * static_cast<float>(std::exp(-static_cast<double>(i) / 44100.0 * 50.0));
  FileMeta s;
  s.path = "/x/library/Hats/closed_02.wav";
  browse::Index::applyFacts(s, tick, tick, 44100);
  expect(s.type == "hat", ("short sound, clear folder name: the name's kind: " + s.type).c_str());
  FileMeta s2;
  s2.path = "/x/library/thing_03.wav";
  browse::Index::applyFacts(s2, tick, tick, 44100);
  expect(s2.type == "hat" && s2.typeConf < sound::kUnsure, ("short sound, an unknown word: an unsure hat: " + s2.type).c_str());
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k478_index");
  testV4Upgrade();
  testNewFiles();
  testNameOverride();
  fs::remove_all(dir());
  return finish();
}
