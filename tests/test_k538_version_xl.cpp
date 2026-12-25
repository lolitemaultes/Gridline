// Gridline - K-472 V6 step 5: a version of the XL benchmark song (about 300 MB of samples) holds the project text
// only. Its file list names every sample, and the version stays a small fraction of the audio it refers to.
// Behind the "perf" label: the fixture writes 300 MB, so the default run keeps the small fixture in
// k538_version_files.
#include <cstdio>
#include <filesystem>
#include <string>
#include "Check.h"
#include "core/Platform.h"
#include "core/Project.h"
#include "core/VersionKeeper.h"
#include "core/Versions.h"
#include "engine/BenchSongs.h"

using namespace gl;
namespace fs = std::filesystem;

int main() {
  const fs::path base = fs::temp_directory_path() / ("k538_version_xl_" + std::to_string(static_cast<long>(platform::processId())));
  std::error_code ec;
  fs::remove_all(base, ec);
  const fs::path samples = base / "samples";
  fs::create_directories(samples, ec);

  Song song;
  std::string err;
  const bool made = benchsongs::make("XL", song, &err, samples.u8string());
  expect(made, "the XL bench song was made");
  if (!made) {
    std::printf("# %s\n", err.c_str());
    return finish();
  }
  uintmax_t audio = 0;
  int audioFiles = 0;
  for (const auto& e : fs::recursive_directory_iterator(samples, ec)) {
    if (!e.is_regular_file()) continue;
    audio += e.file_size(ec);
    ++audioFiles;
  }
  std::printf("# audio %d files %.1f MB\n", audioFiles, static_cast<double>(audio) / 1e6);
  expect(audio > 200'000'000ull, "the fixture holds the XL song's samples (over 200 MB)");

  versions::Limits lim;
  lim.freeFloorBytes = 0;
  const std::string root = (base / "versions").u8string();
  std::vector<versions::Version> v;
  {
    versions::Keeper k(root, lim);
    versions::Manifest m;
    m.uid = "0123456789abcdef";
    m.title = "XL";
    m.origin = "gridline";
    k.setProject(versions::storeDirFor(root, m.uid), m, "", "");
    versions::WriteRequest r;
    r.reason = versions::kManual;
    r.label = "kept by hand";
    k.post(song, r, 1'800'000'000);
    k.drain(120000);
    v = k.versions();
  }
  expect(v.size() == 1, "a version was kept");
  if (v.size() != 1) return finish();
  const versions::Version& x = v[0];
  uintmax_t store = 0;
  for (const auto& e : fs::recursive_directory_iterator(fs::u8path(root), ec))
    if (e.is_regular_file()) store += e.file_size(ec);
  std::printf("# version %lld bytes, store %.1f MB, %zu files listed\n", static_cast<long long>(x.size),
              static_cast<double>(store) / 1e6, x.files.size());
  expect(x.hasFiles && static_cast<int>(x.files.size()) >= audioFiles, "its file list names every sample");
  bool stamped = true;
  for (const versions::FileStamp& f : x.files) stamped = stamped && f.size >= 0;
  expect(stamped, "every listed sample is on disk, with its size");
  // The XL song's own text is large (100 000 notes and a 16 MB blob kept from an imported file), so the check is
  // against that text: the version holds the text (its shared parts in blobs/), and the whole store holds nothing
  // beyond it and the metas.
  const uintmax_t text = projectToText(song).size();
  std::printf("# project text %.1f MB\n", static_cast<double>(text) / 1e6);
  expect(static_cast<uintmax_t>(x.textBytes()) <= text + 4096 && static_cast<uintmax_t>(x.textBytes()) + 4096 >= text,
         "the version is the project text");
  expect(store < text + 1'000'000 && store < audio / 2, "no audio copied: the store holds the text and the metas only");
  const versions::FileChanges c = versions::compareFiles(x.files);
  expect(c.missing.empty() && c.changed.empty(), "nothing missing or changed right after keeping");

  fs::remove_all(base, ec);
  return finish();
}
