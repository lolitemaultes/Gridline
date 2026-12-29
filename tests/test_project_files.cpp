// Gridline — J-52: project files. File > Open routing (Gridline projects, FL
// Studio projects and zipped projects open as projects; MIDI and audio are
// imported), the open / save dialog types, and the FL Studio zipped loop
// package: archive layout, relative sample paths inside the .flp, and the
// round trip (package → unpack → open) against a plain FLP export. The FL
// demo-project checks run when FL Studio is installed and are skipped otherwise.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/AudioBuffer.h"
#include "core/BrowserIndex.h"
#include "core/DawProject.h"
#include "fixtures/TestSong.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/ProjectFiles.h"
#include "core/ProjectInterop.h"
#include "core/WavWriter.h"
#include "core/Zip.h"
#include "core/flp/Flp.h"
#include "core/flp/FlpExport.h"
#include "core/flp/FlpPackage.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

std::string scratch;

void expect(bool ok, const std::string& name) { expect(ok, name.c_str()); }

std::string writeTone(const std::string& path, int frames, float level) {
  fs::create_directories(fs::path(path).parent_path());
  AudioBuffer b(2, static_cast<size_t>(frames));
  for (int i = 0; i < frames; ++i) b.at(0, static_cast<size_t>(i)) = b.at(1, static_cast<size_t>(i)) = level * ((i / 50) % 2 ? 1.0f : -1.0f);
  writeWav(path, b, 44100, 16);
  return path;
}

bool has(const std::vector<std::string>& v, const std::string& x) { return std::find(v.begin(), v.end(), x) != v.end(); }

// ---------------------------------------------------------------- routing

void testRouting() {
  expect(openKindOf("/a/Song.gridline.json") == OpenKind::GridlineProject, "open: gridline project");
  expect(openKindOf("/a/Song.FLP") == OpenKind::FlProject, "open: flp (any case)");
  expect(openKindOf("/a/Pack.zip") == OpenKind::ZippedProject, "open: zip");
  expect(openKindOf("/a/x.mid") == OpenKind::Midi && openKindOf("/a/x.wav") == OpenKind::Audio, "open: midi / audio import");
  expect(opensAsProject("/a/Song.gridline.json") && opensAsProject("/a/Song.flp") && opensAsProject("/a/Pack.zip"),
         "projects, FL projects and zips open as projects");
  expect(!opensAsProject("/a/x.mid") && !opensAsProject("/a/x.wav"), "MIDI / audio are imports, not projects");

  // File > Open: all projects first, then one type per format.
  const auto& open = openFileTypes();
  expect(open.size() == 5, "open dialog: 5 types");
  expect(has(open[0].exts, ".gridline") && has(open[0].exts, ".gridlinez") && has(open[0].exts, ".json") && has(open[0].exts, ".flp") &&
             has(open[0].exts, ".zip") && has(open[0].exts, ".xm") && has(open[0].exts, ".mod"),
         "open: all projects lists gridline, gridlinez, json, flp, zip, xm, mod");
  expect(open[1].exts == std::vector<std::string>{".gridline", ".json"} && open[2].exts == std::vector<std::string>{".flp"} &&
             open[3].exts == std::vector<std::string>{".gridlinez", ".zip"} && open[4].exts == std::vector<std::string>{".xm", ".mod"},
         "open: per-type filters");
  // File > Import no longer offers projects.
  for (const auto* t : {&importMidiTypes(), &importAudioTypes()})
    for (const auto& ft : *t) expect(!has(ft.exts, ".flp") && !has(ft.exts, ".zip") && !has(ft.exts, ".json"), "import types hold no projects");
  // Browser / drag and drop: FL projects and zips open.
  using namespace browse;
  expect(kindOf("/a/Pack.zip") == Kind::Project, "browser: zip is a project");
  expect(dropAction(DropItem{Kind::Flp, "", PluginKind::Generator}, DropTarget::Workspace) == DropAction::OpenProject, "drop flp opens it");
  expect(dropAction(DropItem{Kind::Project, "", PluginKind::Generator}, DropTarget::Rack) == DropAction::OpenProject, "drop zip/project opens it");
  expect(std::string(dropActionLabel(DropAction::OpenProject)) == "Open project", "drop label");

  // Save as: Gridline, Gridline zipped (J-78), FL Studio project, FL Studio zipped loop package, then
  // (K-121) the two Gridline formats under their older names.
  const auto& save = saveFileTypes();
  expect(save.size() == 6 && save[0].exts[0] == ".gridline" && save[1].exts[0] == ".gridlinez" && save[2].exts[0] == ".flp" &&
             save[3].exts[0] == ".zip" && save[4].exts[0] == ".gridline.json" && save[5].exts[0] == ".gridline.zip",
         "save types");
  expect(saveFormatOf("/a/x.flp") == SaveFormat::Flp && saveFormatOf("/a/x.zip") == SaveFormat::FlZip &&
             saveFormatOf("/a/x.gridline") == SaveFormat::Gridline && saveFormatOf("/a/x.gridline.json") == SaveFormat::GridlineJson,
         "save format by name");
  expect(withSaveExtension("Song.flp", SaveFormat::Gridline) == "Song.gridline", "flp -> gridline name (never the .flp)");
  expect(withSaveExtension("Song.gridline.json", SaveFormat::Flp) == "Song.flp", "gridline -> flp name");
  expect(withSaveExtension("/d/Song.zip", SaveFormat::Flp) == "/d/Song.flp", "zip -> flp name");
  expect(withSaveExtension("My.Song", SaveFormat::FlZip) == "My.Song.zip", "dots kept");
  expect(withSaveExtension("Song", SaveFormat::Gridline) == "Song.gridline", "no extension");
  expect(projectStemOf("/d/Song.gridline.json") == "Song" && projectStemOf("/d/Song.flp") == "Song" && projectStemOf("Pack.zip") == "Pack",
         "project stems");
}

// ------------------------------------------------------------- packaging

// Paths normalised (the same file compares equal however it was spelled).
std::string canon(const std::string& p) {
  std::error_code ec;
  const fs::path c = fs::weakly_canonical(p, ec);
  return (ec ? fs::path(p).lexically_normal() : c).generic_string();
}
void normalisePaths(Song& s) {
  forEachFileRef(s, [](std::string& p) {
    if (!p.empty() && (p[0] == '/' || fs::path(p).is_absolute())) p = canon(p);
  });
}

// Package `song` → unpack → import; compared with a plain FLP export of the
// same song re-imported. Returns the number of differences.
size_t packageRoundTrip(const Song& song, const std::string& tag, const flp::PackageOptions& opt, flp::PackageReport& rep, bool* allResolve) {
  const std::string dir = scratch + "/" + tag;
  fs::create_directories(dir);
  const std::string zip = dir + "/" + tag + ".zip";
  std::string err;
  if (!flp::exportFlpZip(song, zip, tag, opt, rep, &err)) {
    expect(false, tag + ": package written (" + err + ")");
    return 9999;
  }
  // Layout: <tag>.flp first, every file beside it (no folders), unique names.
  std::vector<ZipEntry> entries;
  expect(readZipDirectory(zip, entries), tag + ": zip readable");
  expect(!entries.empty() && entries[0].name == tag + ".flp", tag + ": the project is the first entry, at the root");
  std::set<std::string> names;
  for (const auto& e : entries) {
    expect(e.name.find('/') == std::string::npos, tag + ": flat layout (" + e.name + ")");
    names.insert(e.name);
  }
  expect(names.size() == entries.size() && entries.size() == rep.files.size() + 1, tag + ": every file once");
  // Sample paths inside the .flp: relative names of archive entries.
  std::vector<uint8_t> bytes;
  readZipEntry(zip, entries[0], bytes);
  flp::File f;
  expect(flp::readBytes(bytes, f, nullptr), tag + ": packed flp parses");
  int rel = 0, abs = 0;
  for (const auto& e : f.events)
    if (e.id == 196) {
      const std::string t = e.text();
      if (names.count(t)) ++rel;
      else if (!t.empty() && (t[0] == '/' || t.find(':') != std::string::npos) && t.rfind("%FLStudio", 0) != 0) ++abs;
    }
  expect(rel == rep.rewritten, tag + ": rewritten paths are archive names");
  if (opt.includeFactorySamples) expect(abs == 0, tag + ": no absolute sample paths left");

  // Unpack and open (what File > Open does with a zip).
  std::string proj;
  const std::string unpack = dir + "/" + tag;
  expect(unpackZippedProject(zip, unpack, proj, &err) && fs::path(proj).filename() == tag + ".flp", tag + ": unpacks to its .flp");
  Song opened;
  flp::Report r1;
  expect(importFlp(proj, opened, r1, &err, opt.flp.factoryData), tag + ": packed project opens");
  // Every packed file resolves (references that never named a file, e.g. a
  // plugin's "none", stay as they were).
  if (allResolve) {
    *allResolve = true;
    for (const auto& m : missingFiles(opened))
      if (fs::path(m).is_absolute()) *allResolve = false, std::printf("  %s: missing after unpacking: %s\n", tag.c_str(), m.c_str());
  }
  // The same song through a plain FLP export.
  flp::Bytes plain;
  flp::ExportReport prep;
  flp::exportFlp(song, plain, prep, opt.flp);
  Song direct;
  flp::Report r2;
  importFlpBytes(plain, direct, r2, &err, opt.flp.factoryData, opt.flp.projectDir);
  // Files that came from the archive point back at their sources.
  std::map<std::string, std::string> back;
  for (const auto& [src, entry] : rep.files) back[canon(unpack + "/" + entry)] = canon(src);
  normalisePaths(opened);
  normalisePaths(direct);
  relinkFiles(opened, back);
  const auto diffs = flp::compareSongs(direct, opened);
  for (size_t i = 0; i < diffs.size() && i < 8; ++i) std::printf("  %s: %s\n", tag.c_str(), diffs[i].c_str());
  expect(r1.counts == r2.counts, tag + ": same import counts as the plain export");
  return diffs.size();
}

void testPackage() {
  // The test song plus samples from two folders, two of them named alike.
  Song s = makeTestSong();
  const std::string a = writeTone(scratch + "/src/a/kick.wav", 4000, 0.5f);
  const std::string b = writeTone(scratch + "/src/b/kick.wav", 3000, 0.25f);
  const std::string c = writeTone(scratch + "/src/b/Loop One.wav", 8000, 0.3f);
  for (const auto& [name, path] : std::vector<std::pair<std::string, std::string>>{{"Kick A", a}, {"Kick B", b}, {"Loop", c}}) {
    Channel ch;
    ch.id = s.allocateId();
    ch.name = name;
    ch.plugin = defaultPluginState("gl.sampler");
    ch.plugin.data = path;
    ch.mixerTrack = s.masterId();
    s.channels.push_back(ch);
    if (!s.patterns.empty()) s.patterns[0].notes[ch.id].push_back(Note(0, 24, 60, 100));
  }
  flp::PackageOptions opt;
  opt.flp.factoryData = flp::defaultFactoryData();
  // J-80: the demo's Gridline instruments are not rendered here (compared with
  // a plain in-memory export; renders in the package: test_flp_standin).
  opt.flp.renderInstruments = false;
  // Entry names: flat, unique (case-insensitive), never the project's own name.
  const auto entries = flp::packageEntries(s, "kick.flp", opt);
  std::set<std::string> lower;
  for (const auto& [src, n] : entries) {
    std::string l = n;
    for (char& ch : l) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    lower.insert(l);
  }
  expect(entries.size() == 3 && lower.size() == 3, "entries: three unique names");
  expect(lower.count("kick.wav") && lower.count("kick (2).wav") && lower.count("loop one.wav"), "entries: clash renamed 'kick (2).wav'");

  flp::PackageReport rep;
  bool resolve = false;
  const size_t d = packageRoundTrip(s, "demo", opt, rep, &resolve);
  expect(rep.files.size() == 3 && rep.rewritten == 3 && rep.missing.empty(), "demo: three samples packed, three paths relative");
  expect(resolve, "demo: every sample resolves after unpacking");
  expect(d == 0, "demo: packed song equals the plain FLP export (" + std::to_string(d) + " diffs)");

  // A missing sample is reported, not packed.
  Song m = s;
  m.channels.back().plugin.data = scratch + "/nowhere/gone.wav";
  flp::PackageReport mrep;
  std::string err;
  expect(flp::exportFlpZip(m, scratch + "/missing.zip", "missing", opt, mrep, &err) && mrep.missing.size() == 1 && mrep.files.size() == 2,
         "missing sample reported, the rest packed");

  // rewriteSamplePaths keeps an .flp byte for byte when nothing maps.
  flp::Bytes plain;
  flp::ExportReport prep;
  flp::exportFlp(s, plain, prep, opt.flp);
  flp::Bytes same = plain;
  expect(flp::rewriteSamplePaths(same, {}, opt.flp.factoryData, "") == 0 && same == plain, "no mapping: bytes unchanged");
  flp::Bytes notFlp = {1, 2, 3};
  expect(flp::rewriteSamplePaths(notFlp, {}, "", "") == -1, "not an flp: -1");

  // The Gridline zipped project still opens with its samples.
  CollectReport gz = exportZippedProject(s, scratch + "/gl.zip", "gl");
  std::string proj;
  Song back;
  expect(gz.error.empty() && unpackZippedProject(scratch + "/gl.zip", scratch + "/gl", proj, &err) && loadProject(proj, back, &err) &&
             missingFiles(back).empty(),
         "gridline zip: opens with its samples");
}

// FL Studio's own demo projects (when installed): package with every
// sample (factory ones too, so the paths are rewritten), unpack, open.
void testFlDemos() {
  const std::string data = flp::defaultFactoryData();
  if (data.empty()) {
    std::printf("FL Studio not installed: demo-project package checks skipped\n");
    return;
  }
  const std::vector<std::string> demos = {
      "/Data/Demo projects/Demo songs/Bombs Away ft KARRA - I'm Awake.flp",
      "/Data/Demo projects/Product demos/nucleon - Fruity Delay 3.flp",
      "/Data/Demo projects/Performance mode/Drumloop Masher.flp",
  };
  int k = 0;
  for (const auto& rel : demos) {
    const std::string path = data + rel;
    if (!fs::exists(path)) continue;
    Song s;
    flp::Report r;
    std::string err;
    if (!importFlp(path, s, r, &err, data)) continue;
    flp::PackageOptions opt;
    opt.flp.factoryData = data;
    opt.includeFactorySamples = true;
    flp::PackageReport rep;
    bool resolve = false;
    const std::string tag = "fl" + std::to_string(++k);
    const size_t d = packageRoundTrip(s, tag, opt, rep, &resolve);
    std::printf("%s (%s): %zu files, %d paths relative, %zu diffs\n", tag.c_str(), fs::path(path).filename().string().c_str(), rep.files.size(),
                rep.rewritten, d);
    expect(resolve, tag + ": every sample resolves after unpacking");
    expect(d == 0, tag + ": packed song equals the plain FLP export");
  }
}

}  // namespace

// K-112B (checkpoint 47): the Project End marker is saved only when placed, and comes back.
void testProjectEnd() {
  Song s;
  const std::string plain = projectToText(s);
  expect(plain.find("projectEnd") == std::string::npos, "project end: not written when not placed");
  s.projectEnd = 384 * 12;
  const std::string text = projectToText(s);
  expect(text.find("\"projectEnd\"") != std::string::npos, "project end: written when placed");
  Song back;
  std::string err;
  expect(loadProjectText(text, scratch + "/pe.gridline", back, &err), "project end: loads");
  expect(back.projectEnd == 384 * 12, "project end: comes back");
  Song old;
  expect(loadProjectText(plain, scratch + "/pe0.gridline", old, &err) && old.projectEnd == 0 && projectToText(old) == plain,
         "project end: an older project loads and saves as before");
}

// K-112B (R08-07): the sound a track keeps once its regions are gone (Smooth). Written only when
// set, it round-trips through save and reopen; the other layouts carry it unchanged, so a switch,
// an edit elsewhere in the project, a save and a reopen keep it; an older project saves as before.
void testTrackSound() {
  Song s;
  s.tracks.resize(3);
  const ObjectId ch = s.allocateId();
  Channel c;
  c.id = ch;
  c.name = "Air Pad";
  s.channels.push_back(c);
  const std::string plain = projectToText(s);
  expect(plain.find("\"sound\"") == std::string::npos, "track sound: not written when unset");
  s.tracks[1].sound = ch;
  const std::string text = projectToText(s);
  expect(text.find("\"sound\"") != std::string::npos, "track sound: written when set");
  Song back;
  std::string err;
  expect(loadProjectText(text, scratch + "/ts.gridline", back, &err), "track sound: loads");
  expect(back.tracks.size() == 3 && back.tracks[1].sound == ch && back.tracks[0].sound == kNoId, "track sound: comes back on its track");
  back.tracks[2].name = "edited elsewhere";  // an edit in another layout leaves it alone
  Song again;
  expect(loadProjectText(projectToText(back), scratch + "/ts2.gridline", again, &err) && again.tracks[1].sound == ch,
         "track sound: kept through an edit, a save and a reopen");
  expect(again.tracks[1] == back.tracks[1] && !(again.tracks[1] == s.tracks[0]), "track sound: part of the track's equality (undo, collaboration)");
  Song old;
  expect(loadProjectText(plain, scratch + "/ts0.gridline", old, &err) && projectToText(old) == plain, "track sound: an older project saves as before");
}

// A damaged (or made-up) archive whose directory claims sizes no file has: opening it fails with a message. The reader
// asked for that much memory at once, nobody caught it, and Gridline closed.
static void testClaimedSizes() {
  const std::string path = scratch + "/claims.dawproject";
  const std::string xml = "<Project version=\"1.0\"/>";
  {
    ZipWriter z;
    expect(z.open(path) && z.add("project.xml", std::vector<uint8_t>(xml.begin(), xml.end())) && z.close(), "claimed sizes: the archive is written");
  }
  std::vector<ZipEntry> entries;
  std::vector<uint8_t> bytes;
  expect(readZipDirectory(path, entries) && entries.size() == 1 && readZipEntry(path, entries[0], bytes) && std::string(bytes.begin(), bytes.end()) == xml,
         "claimed sizes: the archive as written opens");
  if (entries.size() != 1) return;
  const uint64_t claims[] = {uint64_t{1} << 40, uint64_t{1} << 62, ~uint64_t{0}};
  for (const uint64_t size : claims)
    for (const uint64_t packed : {size, size / 1032, entries[0].packed}) {
      ZipEntry e = entries[0];
      e.size = size, e.packed = packed;
      std::string err, thrown;
      bool ok = true;
      try {
        ok = readZipEntry(path, e, bytes, &err);
      } catch (const std::exception& x) {
        thrown = x.what();
      }
      expect(!ok && !err.empty() && thrown.empty(), "claimed sizes: " + std::to_string(size) + " bytes from " + std::to_string(packed) + ": refused" + (thrown.empty() ? "" : " (threw " + thrown + ")"));
      expect(bytes.capacity() < (size_t{1} << 28), "claimed sizes: no more memory than the file can fill");
    }
  // A good entry larger than what is reserved ahead (64 MB) still reads whole.
  {
    const std::string big = scratch + "/big.zip";
    std::vector<uint8_t> want((size_t{70} << 20) + 12345);
    for (size_t i = 0; i < want.size(); i += 4099) want[i] = static_cast<uint8_t>(i >> 12);
    std::vector<ZipEntry> list;
    std::vector<uint8_t> got;
    ZipWriter z;
    expect(z.open(big) && z.add("big.bin", want) && z.close() && readZipDirectory(big, list) && list.size() == 1, "claimed sizes: a large entry is written");
    std::string err;
    expect(list.size() == 1 && readZipEntry(big, list[0], got, &err) && got == want, "claimed sizes: a good large entry reads whole " + err);
    fs::remove(big);
  }
  // The same in the file's own directory (ZIP64 sizes), opened as a DAWproject.
  std::ifstream in(fs::u8path(path), std::ios::binary);
  std::string z((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  in.close();
  const size_t dir = z.find("PK\x01\x02"), end = z.find("PK\x05\x06");
  expect(dir != std::string::npos && end != std::string::npos, "claimed sizes: the directory is found");
  if (dir == std::string::npos || end == std::string::npos) return;
  std::string rec = z.substr(dir, end - dir), tail = z.substr(end);
  const auto put = [](std::string& s, size_t at, uint64_t v, int n) {
    for (int i = 0; i < n; ++i) s[at + static_cast<size_t>(i)] = static_cast<char>((v >> (8 * i)) & 0xFF);
  };
  std::string extra(20, '\0');
  put(extra, 0, 1, 2), put(extra, 2, 16, 2), put(extra, 4, uint64_t{1} << 62, 8), put(extra, 12, (uint64_t{1} << 62) / 1032, 8);
  put(rec, 20, 0xFFFFFFFFu, 4), put(rec, 24, 0xFFFFFFFFu, 4), put(rec, 30, extra.size(), 2);
  rec.insert(46 + std::string("project.xml").size(), extra);
  put(tail, 12, rec.size(), 4);
  std::ofstream(fs::u8path(path), std::ios::binary) << z.substr(0, dir) << rec << tail;
  Song out;
  std::string err, thrown;
  bool ok = true;
  try {
    ok = dawproject::importFile(path, scratch + "/claims-audio", out, nullptr, &err);
  } catch (const std::exception& x) {
    thrown = x.what();
  }
  expect(!ok && !err.empty() && thrown.empty(), "claimed sizes: the DAWproject is refused with a message (" + err + thrown + ")");
}

// K-808b: an archive that honestly expands to more than any project, preset or state holds. It filled the memory, with the window
// standing still, and closed Gridline when the memory ran out. The limits are on the size it states, which the reader keeps to.
static void testTooLarge() {
  const std::string path = scratch + "/large.dawproject";
  const std::string xml = "<Project version=\"1.0\"/>";
  const auto write = [&](const std::string& name, const std::string& text, uint64_t claim) {
    ZipWriter w;
    expect(w.open(path) && w.add(name, std::vector<uint8_t>(text.begin(), text.end())) && w.close(), "too large: the archive is written");
    std::ifstream in(fs::u8path(path), std::ios::binary);
    std::string z((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    const size_t dir = z.find("PK\x01\x02");
    for (size_t k = 0; k < 4 && dir != std::string::npos; ++k) z[dir + 24 + k] = static_cast<char>((claim >> (8 * k)) & 0xFF);
    std::ofstream(fs::u8path(path), std::ios::binary) << z;
  };
  std::vector<ZipEntry> entries;
  std::vector<uint8_t> bytes;
  std::string err;
  write("a.bin", xml, 3000000000u);
  bool read = readZipDirectory(path, entries) && entries.size() == 1 && readZipEntry(path, entries[0], bytes, &err);
  expect(!read && err.find("too large") != std::string::npos,
         "too large: 3 GB in memory is refused by its size (" + err + ")");
  Song out;
  err.clear();
  write("project.xml", xml, 300000000u);
  read = dawproject::importFile(path, scratch + "/large-audio", out, nullptr, &err);
  expect(!read && err.find("too large") != std::string::npos, "too large: a 300 MB project.xml is refused by its size (" + err + ")");
  write("project.xml", xml, xml.size());
  err.clear();
  dawproject::importFile(path, scratch + "/large-audio", out, nullptr, &err);
  expect(err.find("too large") == std::string::npos, "too large: a small one is not (" + err + ")");
}

int main() {
  scratch = test::hermeticTestEnv("projfiles") + "/work";
  fs::create_directories(scratch);
  testRouting();
  testPackage();
  testFlDemos();
  testProjectEnd();
  testTrackSound();
  testClaimedSizes();
  testTooLarge();
  return finish();
}
