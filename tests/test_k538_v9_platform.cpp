// Gridline - K-472 V9: the never-lose-work paths on every system. The writes that keep versions, the list of stores
// next to projects and recorded takes go through one durable-file layer (platform::openFile, syncOpenFile, syncFile,
// syncFolder: macOS F_FULLFSYNC, POSIX fsync, Windows FlushFileBuffers and write-through renames). Its sync hook lets
// these tests see what is synced and make a sync report lost data, so the logic is tested here on every system:
//  - a project or version write whose sync loses data fails and leaves the old file;
//  - every folder a new store creates has its entry synced in its parent (a power cut cannot drop the store);
//  - the list of stores next to projects (sides.json) is written synced and checked: a failed write keeps the old list;
//  - a recording's spill goes only once its committed takes are on the disk (Windows synced nothing before);
//  - a store next to a project whose paths would pass Windows' classic 259-character limit is not used there when
//    long paths are off (the versions stay in the settings folder instead), counted in UTF-16 units as Windows does.
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Platform.h"
#include "core/Project.h"
#include "core/RecordSpill.h"
#include "core/Versions.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

std::string norm(const std::string& p) {
  std::string s = fs::u8path(p).lexically_normal().u8string();
  while (s.size() > 1 && (s.back() == '/' || s.back() == '\\')) s.pop_back();
  return s;
}

std::string readAll(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

void writeAll(const fs::path& p, const std::string& text) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out << text;
}

std::string repeat(const std::string& s, int n) {
  std::string out;
  for (int i = 0; i < n; ++i) out += s;
  return out;
}

}  // namespace

int main() {
  std::error_code ec;
  const fs::path base = fs::temp_directory_path() / ("gl_k538_v9_" + std::to_string(static_cast<long>(platform::processId())));
  fs::remove_all(base, ec);
  fs::create_directories(base, ec);

  // ---- the durable-file layer itself ----
  {
    const fs::path f = base / fs::u8path(u8"take \u00e9\u00e8 \u266b.txt");
    std::FILE* out = platform::openFile(f.u8string(), "wb");
    expect(out != nullptr, "openFile opens a file by a UTF-8 name with letters outside ASCII");
    if (out) {
      std::fputs("abc", out);
      std::fflush(out);
      expect(platform::syncOpenFile(out), "syncOpenFile syncs an open file");
      std::fclose(out);
    }
    expect(readAll(f) == "abc", "the file holds what was written");
    expect(platform::syncFile(f.u8string()), "syncFile syncs a file by its path");
    expect(!platform::syncFile((base / "missing.txt").u8string()), "syncFile is false for a file that is not there");
    expect(!platform::syncOpenFile(nullptr), "syncOpenFile is false without a file");

    platform::setSyncHookForTests([](const std::string&, bool) { return EIO; });
    errno = 0;
    const bool lost = platform::syncFile(f.u8string());
    expect(!lost && errno == EIO, "a sync the system reports as lost data (EIO) is false, errno EIO");
    platform::setSyncHookForTests([](const std::string&, bool) { return EINVAL; });
    expect(platform::syncFile(f.u8string()), "a drive that cannot sync (EINVAL) counts as synced");
    platform::setSyncHookForTests(nullptr);
  }

  // ---- a project write whose sync loses data fails and keeps the old file ----
  {
    const fs::path p = base / "song.gridline";
    std::string err;
    expect(writeFileSynced(p.u8string(), "old", &err), "a synced write");
    platform::setSyncHookForTests([](const std::string& path, bool folder) { return !folder && path.empty() ? ENOSPC : 0; });
    err.clear();
    const bool ok = writeFileSynced(p.u8string(), "new", &err);
    platform::setSyncHookForTests(nullptr);
    expect(!ok && !err.empty(), ("a write whose sync loses data (ENOSPC) fails, with a reason (" + err + ")").c_str());
    expect(readAll(p) == "old", "and the old file stays");
    std::set<std::string> folders;
    platform::setSyncHookForTests([&folders](const std::string& path, bool folder) {
      if (folder) folders.insert(norm(path));
      return 0;
    });
    expect(writeFileSynced(p.u8string(), "new", &err), "the write without the fault");
    platform::setSyncHookForTests(nullptr);
    expect(folders.count(norm(base.u8string())) == 1, "the renamed file's folder is synced");
  }

  // ---- every folder a new store creates is synced in its parent ----
  {
    const fs::path storeDir = base / "deep" / "er" / "store";
    std::set<std::string> folders;
    platform::setSyncHookForTests([&folders](const std::string& path, bool folder) {
      if (folder) folders.insert(norm(path));
      return 0;
    });
    versions::Store st(storeDir.u8string());
    versions::WriteRequest r;
    r.text = projectToText(Song{});
    r.reason = versions::kManual;
    r.title = "Platform";
    versions::Limits l;
    l.freeFloorBytes = 0;
    const versions::WriteResult w = st.write(r, 1'800'000'000, l);
    platform::setSyncHookForTests(nullptr);
    expect(w.ok, ("a version in a new store (" + w.error + ")").c_str());
    std::vector<fs::path> made = {base / "deep", base / "deep" / "er", storeDir, storeDir / "v"};
    if (fs::is_directory(storeDir / "blobs", ec)) made.push_back(storeDir / "blobs");
    std::string missing;
    for (const fs::path& d : made)
      if (folders.count(norm(d.parent_path().u8string())) == 0) missing += " " + d.parent_path().u8string();
    expect(missing.empty(), ("each new folder's entry is synced in its parent (not synced:" + missing + ")").c_str());
  }

  // ---- the list of stores next to projects is written synced; a failed write keeps the old list ----
  {
    const fs::path root = base / "root";
    const std::string one = (base / "projects" / "One Versions").u8string();
    const std::string two = (base / "projects" / "Two Versions").u8string();
    std::string err;
    expect(versions::recordSideStore(root.u8string(), one, &err), "a store next to a project is recorded");
    setWriteFaultForTests(ENOSPC, 1, 1);
    err.clear();
    const bool ok = versions::recordSideStore(root.u8string(), two, &err);
    setWriteFaultForTests(0, 0, 0);
    const std::string list = readAll(root / "sides.json");
    expect(!ok && !err.empty(), ("a list write the disk refuses fails, with a reason (" + err + ")").c_str());
    expect(list.find("One Versions") != std::string::npos && list.find("Two Versions") == std::string::npos,
           "and the old list stays whole");
    expect(versions::recordSideStore(root.u8string(), two, &err), "the next write records it");
    const std::vector<std::string> folders = versions::versionFolders(root.u8string());
    (void)folders;
    expect(readAll(root / "sides.json").find("Two Versions") != std::string::npos, "and the list holds both");
  }

  // ---- a recording's spill goes only once its takes are on the disk ----
  {
    const fs::path a = base / "take a.wav", b = base / "take b.wav";
    writeAll(a, "RIFFa");
    writeAll(b, "RIFFb");
    std::string why;
    expect(recspill::committedOnDisk({a.u8string(), b.u8string()}, &why), "two committed takes are on the disk");
    const std::string bPath = b.u8string();
    platform::setSyncHookForTests([bPath](const std::string& path, bool) { return path == bPath ? EIO : 0; });
    why.clear();
    const bool lost = recspill::committedOnDisk({a.u8string(), b.u8string()}, &why);
    platform::setSyncHookForTests(nullptr);
    expect(!lost && why.find("take b.wav") != std::string::npos, ("a take the disk lost keeps the spill, naming it (" + why + ")").c_str());
    why.clear();
    expect(!recspill::committedOnDisk({(base / "gone.wav").u8string()}, &why) && !why.empty(),
           ("a take that is not there keeps the spill (" + why + ")").c_str());
    platform::setSyncHookForTests([](const std::string&, bool) { return EINVAL; });
    expect(recspill::committedOnDisk({a.u8string()}, &why), "a drive that cannot sync counts as on the disk");
    platform::setSyncHookForTests(nullptr);
  }

  // ---- a store next to a project fits Windows' classic path limit ----
  {
    const size_t room = platform::kWindowsMaxPath - 1 - versions::kStorePathTail;  // the longest folder that fits
    const std::string fits = "C:\\" + std::string(room - 3, 'a');
    const std::string tooLong = fits + "b";
    expect(versions::storeDirFits("C:\\Users\\me\\Music\\Song Versions", true), "a short folder fits");
    expect(versions::storeDirFits(fits, true), ("a folder of exactly the room left fits (" + std::to_string(room) + ")").c_str());
    expect(!versions::storeDirFits(tooLong, true), "one character more does not, with classic paths");
    expect(versions::storeDirFits(tooLong, false), "with long paths on, it does");
    // Windows counts UTF-16 units: an e-acute is 2 bytes in UTF-8 but one unit; a note outside the BMP is 4 bytes, two units.
    const std::string accents = "C:\\" + repeat("\xc3\xa9", static_cast<int>(room - 3));
    expect(accents.size() > room && versions::storeDirFits(accents, true), "letters are counted as Windows counts them");
    const std::string notes = "C:\\" + repeat("\xf0\x9d\x84\x9e", static_cast<int>((room - 3) / 2) + 1);
    expect(!versions::storeDirFits(notes, true), "a character outside the BMP counts twice");
  }

  fs::remove_all(base, ec);
  return finish();
}
