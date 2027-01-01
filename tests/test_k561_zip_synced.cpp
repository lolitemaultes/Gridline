// Gridline - K-561: an archive (a project's .zip among them) is forced to the disk before it takes the target's place,
// as projects are: a write whose sync loses data fails with a reason and leaves the old file; the folder is synced too.
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Platform.h"
#include "core/Zip.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {
std::string readAll(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool zipWith(const fs::path& p, const std::string& text, std::string* err) {
  ZipWriter z;
  return z.open(p.u8string(), err) && z.add("song.gridline", std::vector<uint8_t>(text.begin(), text.end())) && z.close(err);
}
}  // namespace

int main() {
  std::error_code ec;
  const fs::path base = fs::temp_directory_path() / ("gl_k561_zip_" + std::to_string(static_cast<long>(platform::processId())));
  fs::remove_all(base, ec);
  fs::create_directories(base, ec);
  const fs::path p = base / "song.zip";
  std::string err;
  expect(zipWith(p, "old", &err), "an archive is written");
  const std::string before = readAll(p);

  int files = 0;
  platform::setSyncHookForTests([&files](const std::string&, bool folder) {
    files += folder ? 0 : 1;
    return folder ? 0 : ENOSPC;
  });
  err.clear();
  const bool ok = zipWith(p, "new", &err);
  platform::setSyncHookForTests(nullptr);
  expect(files == 1, "the archive's bytes are forced to the disk, once");
  expect(!ok && !err.empty(), ("an archive whose sync loses data (ENOSPC) fails, with a reason (" + err + ")").c_str());
  expect(readAll(p) == before, "and the old archive stays as it was");
  size_t left = 0;
  for (const auto& e : fs::directory_iterator(base, ec)) left += e.path().filename() == "song.zip" ? 0 : 1;
  expect(left == 0, "no temporary file is left");

  bool synced = false, folderAfter = false;
  platform::setSyncHookForTests([&](const std::string& path, bool folder) {
    if (!folder) synced = readAll(p) == before;  // before it takes the target's place
    else folderAfter = fs::equivalent(fs::u8path(path), base, ec) && readAll(p) != before;
    return 0;
  });
  expect(zipWith(p, "new", &err), "the write without the fault");
  platform::setSyncHookForTests(nullptr);
  expect(synced, "the sync comes before the archive takes the old one's place");
  expect(folderAfter, "the folder is synced after it");
  fs::remove_all(base, ec);
  return finish();
}
