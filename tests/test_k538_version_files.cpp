// Gridline - K-472 V6: a version lists the files its project refers to (path, size, modification time), written on
// the versions worker; audio is never copied into versions. A restore compares the list with the disk: a deleted
// sample is missing, a rewritten one changed. Older metas (no list) stay readable and say nothing.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include "Check.h"
#include "core/Platform.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/VersionKeeper.h"
#include "core/Versions.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

void writeBytes(const fs::path& p, size_t n, char c) {
  fs::create_directories(p.parent_path());
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out << std::string(n, c);
}

}  // namespace

int main() {
  const fs::path base = fs::temp_directory_path() / ("k538_version_files_" + std::to_string(static_cast<long>(platform::processId())));
  std::error_code ec;
  fs::remove_all(base, ec);
  const fs::path samples = base / "samples";
  const fs::path kick = samples / "kick.wav", snare = samples / "snare.wav", hat = samples / "hat.wav";
  writeBytes(kick, 4000, 'k');
  writeBytes(snare, 6000, 's');
  writeBytes(hat, 2000, 'h');

  // The project refers to three samples (each channel's sampler holds one).
  Song song = makeEmptySong();
  for (const fs::path& p : {kick, snare, hat}) {
    Channel c;
    c.id = song.allocateId();
    c.name = p.stem().u8string();
    c.plugin = defaultPluginState("gl.sampler");
    c.plugin.data = p.u8string();
    c.mixerTrack = song.masterId();
    song.channels.push_back(c);
  }

  // Kept through the worker, as the app keeps one.
  versions::Limits lim;
  lim.freeFloorBytes = 0;
  const std::string root = (base / "versions").u8string();
  std::vector<versions::Version> v;
  {
    versions::Keeper k(root, lim);
    versions::Manifest m;
    m.uid = "00112233aabbccdd";
    m.title = "Files";
    m.origin = "gridline";
    k.setProject(versions::storeDirFor(root, m.uid), m, "", "");
    versions::WriteRequest r;
    r.reason = versions::kManual;
    r.label = "kept by hand";
    k.post(song, r, 1'800'000'000);
    k.drain(5000);
    v = k.versions();
  }
  expect(v.size() == 1, "a version was kept");
  if (v.size() != 1) return finish();
  const versions::Version& x = v[0];
  expect(x.hasFiles && x.files.size() == 3, "its meta lists the three samples the project refers to");
  bool sizes = x.files.size() == 3;
  for (const versions::FileStamp& f : x.files) sizes = sizes && f.size > 0 && f.mtime != 0;
  expect(sizes, "each with its size and modification time");
  expect(x.size < 1'000'000 && x.size == static_cast<int64_t>(fs::file_size(fs::u8path(x.path), ec)), "no audio copied: the version is the project text only");
  {
    const versions::FileChanges c0 = versions::compareFiles(x.files);
    for (const auto& m : c0.missing) std::printf("# missing %s\n", m.c_str());
    for (const auto& m : c0.changed) std::printf("# changed %s\n", m.c_str());
    expect(c0.empty(), "nothing changed yet");
  }

  // K-772: the same with Windows' file times (counted from 1601: microseconds above 2^53, where a JSON number holds only
  // every second one), on every system: written into a version's meta and read back, nothing has changed; a file written
  // a millisecond later has.
  {
    constexpr int64_t kWin2026 = 13'411'000'000'000'000;
    std::vector<versions::FileStamp> disk;
    for (int64_t i = 0; i < 8; ++i) disk.push_back({(samples / ("w" + std::to_string(i) + ".wav")).u8string(), 1000 + i, kWin2026 + i});
    const versions::Store ws(versions::storeDirFor(root, "ffeeddccbbaa9988"));
    versions::WriteRequest in;
    in.text = "{}";
    in.files = disk;
    in.listFiles = true;
    expect(ws.write(in, 1'800'000'000, lim).ok, "a version with Windows' file times is written");
    const auto kept = ws.list();
    expect(kept.size() == 1 && kept[0].files.size() == disk.size(), "and listed with its eight files");
    if (kept.size() == 1 && kept[0].files.size() == disk.size()) {
      const versions::FileChanges w0 = versions::compareStamps(kept[0].files, disk);
      expect(w0.empty(), ("Windows' file times read back as unchanged (" + std::to_string(w0.changed.size()) + " of 8 changed)").c_str());
      std::vector<versions::FileStamp> later = disk;
      later[3].mtime += 1000;
      const versions::FileChanges w1 = versions::compareStamps(kept[0].files, later);
      expect(w1.changed.size() == 1 && w1.changed[0] == disk[3].path, "and one written a millisecond later as changed");
    }
  }

  // A sample deleted, another rewritten.
  fs::remove(snare, ec);
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  writeBytes(hat, 2500, 'H');
  const versions::FileChanges c = versions::compareFiles(x.files);
  expect(c.missing.size() == 1 && c.missing[0] == snare.u8string(), "the deleted sample is missing");
  expect(c.changed.size() == 1 && c.changed[0] == hat.u8string(), "the rewritten sample changed");

  // An older meta (no list) is read as unknown.
  const versions::Store st(versions::storeDirFor(root, "00112233aabbccdd"));
  const fs::path meta = fs::u8path(st.versionsDir()) / (x.id + ".meta.json");
  std::string text;
  {
    std::ifstream in(meta, std::ios::binary);
    text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  const size_t at = text.find("\"files\"");
  expect(at != std::string::npos, "the list is in the meta as \"files\"");
  if (at != std::string::npos) {
    const size_t end = text.find(']', at);
    text.erase(at, end + 1 - at);
    // (a comma left before or after the removed member)
    for (const char* pat : {",\n  ,", ",\n}", "{\n  ,"})
      for (size_t p = text.find(pat); p != std::string::npos; p = text.find(pat)) text.erase(p, 1);
    std::ofstream(meta, std::ios::binary | std::ios::trunc) << text;
    const auto older = st.list();
    expect(older.size() == 1 && !older[0].hasFiles && older[0].files.empty(), "an older meta without a list reads as no list (nothing to report)");
  }
  fs::remove_all(base, ec);
  return finish();
}
