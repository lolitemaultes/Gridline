// Gridline - K-475: an export and the files that are there already.
//   - the plan names exactly the files the export writes, in every kind of export (mix, several formats, MIDI, each kind
//     of split and all together, every arrangement, marker areas);
//   - told to keep what exists, it takes the next free number, one for all formats of a name, and replaces nothing but
//     the files it was told to; without that (command line) it replaces, as ever;
//   - a file that appears after the question is kept; one that vanished leaves its name free;
//   - names that differ only in upper and lower case are the same file where the disk says so; long names stay names.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include "../Check.h"
#include "../../src/core/Arrangements.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/ExportJob.h"
#include "../../src/engine/MarkerAreas.h"

namespace fs = std::filesystem;
using namespace gl;

namespace {

fs::path folder(const std::string& name) {
  const fs::path p = fs::temp_directory_path() / ("gl_k475_existing_" + name);
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  return p;
}

void put(const fs::path& p) {
  fs::create_directories(p.parent_path());
  std::ofstream(p) << "mine";
}
bool mine(const fs::path& p) {
  std::ifstream f(p);
  std::stringstream s;
  s << f.rdbuf();
  return s.str() == "mine";
}
std::string low(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
std::string names(const std::vector<std::string>& files, const fs::path& dir) {
  std::string s;
  for (const auto& f : files) s += (s.empty() ? "" : " | ") + fs::path(f).lexically_relative(dir).generic_string();
  return s;
}
void same(const std::vector<std::string>& got, const std::string& want, const fs::path& dir, const std::string& what) {
  const std::string g = names(got, dir);
  expect(g == want, (what + (g == want ? "" : ": " + g)).c_str());
}

// Two instruments on two inserts and two playlist tracks of one group, one bar.
Song song() {
  Song s = makeEmptySong();
  s.ppq = 96;
  s.channels.clear();
  s.patterns.clear();
  s.playlist.clear();
  for (int k = 0; k < 2; ++k) {
    Channel c;
    c.id = s.allocateId();
    c.name = k ? "Snare" : "Kick";
    c.plugin = defaultPluginState("gl.synth");
    c.mixerTrack = s.mixer[static_cast<size_t>(k) + 1].id;
    Pattern p;
    p.id = s.allocateId();
    p.name = "P";
    p.bars = 1;
    p.notes[c.id] = {Note(0, 48, 60 + k, 100)};
    Clip cl;
    cl.id = s.allocateId();
    cl.pattern = p.id;
    cl.track = k;
    s.mixer[static_cast<size_t>(k) + 1].name = s.tracks[static_cast<size_t>(k)].name = c.name;
    s.channels.push_back(c);
    s.patterns.push_back(p);
    s.playlist.push_back(cl);
  }
  s.tracks[0].groupSize = 1;
  return s;
}

ExportSettings settings(const fs::path& dir) {
  ExportSettings s;
  s.folder = dir.string();
  s.baseName = s.projectTitle = "Demo";
  s.formats = {ExportFormat::Wav};
  s.render.sampleRate = 44100;
  s.render.tail = TailMode::Cut;
  return s;
}

// The plan is what the export writes, with the same settings, whatever is there.
void agree(const Song& s, const ExportSettings& e, const std::string& what) {
  const std::vector<std::string> plan = plannedExportFiles(s, e);
  const ExportOutcome o = runExport(s, e);
  expect(o.errors.empty() && !plan.empty() && plan == o.files, (what + ": the plan is what is written (" + names(plan, e.folder) + " / " + names(o.files, e.folder) + ")").c_str());
}

void testPlan() {
  const Song s = song();
  for (int keep = 0; keep < 2; ++keep) {
    const std::string k = keep ? " (keeping)" : "";
    for (int kind = 0; kind < 6; ++kind) {
      const fs::path d = folder("plan" + std::to_string(kind) + std::to_string(keep));
      ExportSettings e = settings(d);
      e.keepExisting = keep;
      e.formats = {ExportFormat::Wav, ExportFormat::Flac};
      e.midi = true;
      e.splitMixer = kind == 1 || kind == 4;
      e.splitPlaylist = kind == 2 || kind == 4;
      e.splitPlaylistGroups = kind == 3 || kind == 4;
      if (kind == 5) e.splitMixer = true, e.stemsIncludeMaster = false, e.partPattern = "Same";
      const std::string what = "kind " + std::to_string(kind) + k;
      agree(s, e, what);
      agree(s, e, what + ", again over itself");
    }
  }
  Song two = s;
  addArrangement(two, "Second", true);
  for (int keep = 0; keep < 2; ++keep)
    for (int split = 0; split < 2; ++split) {
      ExportSettings e = settings(folder("arr" + std::to_string(keep) + std::to_string(split)));
      e.arrangement = -2;
      e.keepExisting = keep;
      e.splitMixer = split;
      agree(two, e, "every arrangement");
      agree(two, e, "every arrangement, again");
    }
  // Two arrangements of one name (in other letters): both are written, whatever is there and however it is told.
  Song twins = s;
  addArrangement(twins, "Mix", true);
  addArrangement(twins, "mix", true);
  addArrangement(twins, "Mix 2", true);
  for (int keep = 0; keep < 2; ++keep)
    for (int split = 0; split < 2; ++split) {
      ExportSettings e = settings(folder("twins" + std::to_string(keep) + std::to_string(split)));
      e.arrangement = -2;
      e.keepExisting = keep;
      e.splitMixer = split;
      for (int again = 0; again < 2; ++again) {
        agree(twins, e, "arrangements of one name");
        const ExportOutcome o = runExport(twins, e);
        std::set<std::string> once;
        for (const auto& f : o.files) once.insert(low(f));
        expect(once.size() == o.files.size() && o.files.size() == (split ? 12u : 4u), ("arrangements of one name: a file each (" + names(o.files, e.folder) + ")").c_str());
      }
    }
}

void testKeep() {
  const Song s = song();
  {
    const fs::path d = folder("keep");
    ExportSettings e = settings(d);
    e.formats = {ExportFormat::Wav, ExportFormat::Flac};
    e.midi = true;
    put(d / "Demo.flac");  // one of three: all three move on together
    e.keepExisting = true;
    same(runExport(s, e).files, "Demo 2.wav | Demo 2.flac | Demo 2.mid", d, "keep: one number for every format of a name");
    expect(mine(d / "Demo.flac") && !fs::exists(d / "Demo.wav"), "keep: the old file is as it was");
    same(runExport(s, e).files, "Demo 3.wav | Demo 3.flac | Demo 3.mid", d, "keep: the next free number");
  }
  {
    const fs::path d = folder("keep_mid");
    ExportSettings e = settings(d);
    e.formats.clear();
    e.midi = true;
    e.keepExisting = true;
    put(d / "Demo.mid");
    same(runExport(s, e).files, "Demo 2.mid", d, "keep: MIDI alone");
    expect(mine(d / "Demo.mid"), "keep: the old MIDI file is as it was");
  }
  {
    const fs::path d = folder("keep_split");
    ExportSettings e = settings(d);
    e.splitMixer = true;
    e.partPattern = "%T";
    e.keepExisting = true;
    put(d / "Snare.wav");
    same(runExport(s, e).files, "Demo.wav | Kick.wav | Snare 2.wav", d, "keep: of a split only the name that is taken moves on");
    expect(mine(d / "Snare.wav"), "keep: the old part is as it was");
  }
  {  // told to replace two of three: those, and no other
    const fs::path d = folder("replace");
    ExportSettings e = settings(d);
    e.splitMixer = true;
    e.partPattern = "%T";
    for (const char* n : {"Demo.wav", "Kick.wav", "Snare.wav"}) put(d / n);
    e.keepExisting = true;
    e.mayReplace = {(d / "Demo.wav").string(), (d / "Kick.wav").string()};
    same(runExport(s, e).files, "Demo.wav | Kick.wav | Snare 2.wav", d, "replace: only what was asked about");
    expect(!mine(d / "Demo.wav") && !mine(d / "Kick.wav") && mine(d / "Snare.wav"), "replace: a file nobody was asked about stays");
  }
  {  // as the command line does it
    const fs::path d = folder("over");
    put(d / "Demo.wav");
    same(runExport(s, settings(d)).files, "Demo.wav", d, "without the switch: as ever, replaced");
    expect(!mine(d / "Demo.wav"), "without the switch: the file is the new one");
  }
}

void testChangesMeanwhile() {
  const Song s = song();
  {  // appears while the mix is rendered, before it is written
    const fs::path d = folder("appears");
    ExportSettings e = settings(d);
    e.keepExisting = true;
    bool once = false;
    const ExportOutcome o = runExport(s, e, [&](double, const std::string&) {
      if (!once) once = true, put(d / "Demo.wav");
    });
    same(o.files, "Demo 2.wav", d, "a file that appears during the export is kept");
    expect(mine(d / "Demo.wav"), "a file that appears during the export is as it was");
  }
  {  // vanishes: its name is free again
    const fs::path d = folder("vanishes");
    ExportSettings e = settings(d);
    e.keepExisting = true;
    put(d / "Demo.wav");
    bool once = false;
    const ExportOutcome o = runExport(s, e, [&](double, const std::string&) {
      if (!once) once = true, fs::remove(d / "Demo.wav");
    });
    same(o.files, "Demo.wav", d, "a file that vanished leaves its name free");
  }
}

void testCaseAndLength() {
  const Song s = song();
  {  // a disk that takes DEMO.WAV and Demo.wav for one file
    const fs::path d = folder("case");
    put(d / "DEMO.WAV");
    put(d / "demo 2.wav");
    ExportSettings e = settings(d);
    e.keepExisting = true;
    e.onDisk = [d](const std::string& p) {
      std::error_code ec;
      for (const auto& f : fs::directory_iterator(d, ec))
        if (low(f.path().string()) == low(p)) return true;
      return false;
    };
    agree(s, e, "case");
    same(plannedExportFiles(s, e), "Demo 4.wav", d, "case: 1 and 2 are taken in other letters, 3 is the one just written");
    expect(mine(d / "DEMO.WAV") && mine(d / "demo 2.wav"), "case: both old files are as they were");
  }
  {  // 255 bytes is what a name can have: the number still fits, no letter is cut in half
    const fs::path d = folder("long");
    ExportSettings e = settings(d);
    e.keepExisting = true;
    e.baseName.clear();
    for (int i = 0; i < 125; ++i) e.baseName += "\xC3\xA9";  // 250 bytes + ".wav"
    const std::vector<std::string> first = runExport(s, e).files;
    const ExportOutcome o = runExport(s, e);
    expect(first.size() == 1 && o.errors.empty() && o.files.size() == 1 && o.files != first, "a very long name: the second file gets its number");
    if (o.files.size() == 1) {
      const std::string n = fs::path(o.files[0]).filename().string();
      expect(n.size() <= 255 && n.size() > 6 && n.compare(n.size() - 6, 6, " 2.wav") == 0 && (n.size() - 6) % 2 == 0, "a very long name: whole letters, then the number");
    }
  }
#if !defined(_WIN32)
  {  // a folder that cannot be made: an error, no wait
    ExportSettings e = settings("/dev/null/no");
    e.keepExisting = true;
    const std::vector<std::string> plan = plannedExportFiles(s, e);
    const ExportOutcome o = runExport(s, e);
    expect(plan.size() == 1 && o.files.empty() && !o.errors.empty(), "a folder that cannot be made: the export says so");
  }
#endif
}

void testAreas() {
  Song s = song();
  s.markers.push_back({});
  s.markers.back().pos = 0;
  s.markers.back().name = "A";
  s.markers.push_back({});
  s.markers.back().pos = 192;
  s.markers.back().name = "A";
  std::vector<MarkerArea> areas = markerAreas(s);
  if (areas.size() > 2) areas.resize(2);
  expect(areas.size() == 2, "areas: two");
  const std::vector<std::string> n = markerAreaFileNames(areas, "%M", "Demo");
  for (int keep = 0; keep < 2; ++keep)
    for (int split = 0; split < 2; ++split) {
      const fs::path d = folder("areas" + std::to_string(keep) + std::to_string(split));
      ExportSettings e = settings(d);
      e.keepExisting = keep;
      e.splitMixer = split;
      for (int again = 0; again < 2; ++again) {
        const std::vector<std::string> plan = plannedMarkerAreaFiles(s, e, areas, n);
        const ExportOutcome o = runMarkerAreaExport(s, e, areas, n);
        expect(o.errors.empty() && !plan.empty() && plan == o.files, ("areas: the plan is what is written (" + names(plan, d) + " / " + names(o.files, d) + ")").c_str());
        std::set<std::string> once(o.files.begin(), o.files.end());
        expect(once.size() == o.files.size(), "areas: no name twice");
      }
    }
  {  // "A 2" may be replaced, "A" is there unasked: the first area takes a number, and the second does not take that file
    const fs::path d = folder("areas_step");
    ExportSettings e = settings(d);
    e.keepExisting = true;
    put(d / "A.wav");
    e.mayReplace = {(d / "A 2.wav").string()};
    const ExportOutcome o = runMarkerAreaExport(s, e, areas, n);
    std::set<std::string> once(o.files.begin(), o.files.end());
    expect(once.size() == 2 && mine(d / "A.wav"), ("areas: a file of this export is never replaced by it (" + names(o.files, d) + ")").c_str());
  }
}

}  // namespace

int main() {
  testPlan();
  testKeep();
  testChangesMeanwhile();
  testCaseAndLength();
  testAreas();
  return finish();
}
