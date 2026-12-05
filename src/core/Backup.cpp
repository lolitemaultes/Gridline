#include "Backup.h"
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include "Project.h"
#include "RemoteFs.h"
#include "SafeFs.h"

namespace gl {

namespace fs = std::filesystem;

namespace {
std::string stemOf(const std::string& projectPath) {
  if (projectPath.empty()) return "Untitled";
  std::string name = fs::u8path(projectPath).filename().u8string();
  for (const char* ext : {".gridline.json", ".json", ".gridline", ".glproj"}) {
    std::string e(ext);
    if (name.size() > e.size() && name.compare(name.size() - e.size(), e.size(), e) == 0)
      return name.substr(0, name.size() - e.size());
  }
  return fs::u8path(projectPath).stem().u8string();
}

const char* kBackupTag = " (backup ";
constexpr size_t kStampLen = 19;  // "YYYY-MM-DD HH-MM-SS"

// The part of a backup's name after "<stem> (backup ": "<stamp>)" (written before backups had a key)
// or "<stamp> #<key>)", then the extension. Returns the key ("" for the older names), false when
// the name is not a backup's.
bool parseTail(const std::string& tail, std::string& key) {
  if (tail.size() < kStampLen + 1) return false;
  const std::string rest = tail.substr(kStampLen);
  key.clear();
  if (rest[0] == ')') return true;
  if (rest.size() < 3 || rest[0] != ' ' || rest[1] != '#') return false;
  const size_t close = rest.find(')', 2);
  if (close == std::string::npos) return false;
  key = rest.substr(2, close - 2);
  return !key.empty();
}
}  // namespace

std::string BackupManager::keyOf(const std::string& projectPath) {
  if (projectPath.empty()) return "";
  // The folder as the system resolves it, and the name without its extension (a project renamed
  // from ".gridline.json" to ".gridline" keeps its backups).
  std::error_code ec;
  fs::path dir = fs::u8path(projectPath).parent_path();
  fs::path canon = fs::weakly_canonical(dir.empty() ? fs::path(".") : dir, ec);
  if (ec) canon = fs::absolute(dir, ec);
  std::string id = canon.generic_u8string() + "/" + stemOf(projectPath);
#if defined(_WIN32)
  for (char& c : id)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');  // the same file, however it is spelled
#endif
  uint64_t h = 1469598103934665603ull;  // FNV-1a
  for (unsigned char c : id) {
    h ^= c;
    h *= 1099511628211ull;
  }
  char hex[17];
  std::snprintf(hex, sizeof hex, "%08x", static_cast<unsigned>((h >> 32) ^ (h & 0xffffffffull)));
  return hex;
}

int64_t BackupManager::retryDelaySeconds(int failures) {
  static const int64_t kDelays[] = {5, 30, 2 * 60, 10 * 60};
  if (failures <= 0) return 0;
  return kDelays[std::min(failures, 4) - 1];
}

int64_t BackupPolicy::intervalSeconds() const {
  switch (frequency) {
    case BackupFrequency::Never: return -1;
    case BackupFrequency::Rarely: return 15 * 60;
    case BackupFrequency::Occasionally: return 10 * 60;
    case BackupFrequency::Regularly:
    case BackupFrequency::Frequently: return 5 * 60;
    case BackupFrequency::VeryFrequently: return 60;
  }
  return -1;
}

std::string BackupManager::folderFor(const std::string& projectPath) const {
  // K-42: backups stay on this computer for a project on a web or network drive.
  if (policy_.inProjectFolder && !projectPath.empty() && !remotefs::isRemote(projectPath))
    return (fs::u8path(projectPath).parent_path() / "Backup").u8string();
  return policy_.globalFolder;
}

bool BackupManager::due(int64_t nowSec) const {
  int64_t iv = policy_.intervalSeconds();
  if (iv < 0) return false;
  // K-472 V0: a backup that failed is tried again later each time, not every few seconds.
  if (failures_ > 0) return nowSec - lastFailure_ >= retryDelaySeconds(failures_);
  return lastBackup_ < 0 || nowSec - lastBackup_ >= iv;
}

std::vector<std::string> BackupManager::list(const std::string& projectPath) const {
  std::vector<std::string> out;
  std::error_code ec;
  fs::path dir = fs::u8path(folderFor(projectPath));
  if (dir.empty() || !fs::is_directory(dir, ec)) return out;
  const std::string prefix = stemOf(projectPath) + kBackupTag;
  const std::string own = keyOf(projectPath);
  std::vector<std::pair<std::string, std::string>> found;  // (stamp, path)
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    std::string n = e.path().filename().u8string();
    std::string key;
    if (n.compare(0, prefix.size(), prefix) != 0 || !parseTail(n.substr(prefix.size()), key)) continue;
    // K-472 V0: another project's backups (same name, another folder) are not this project's.
    if (!key.empty() && key != own) continue;
    if (safefs::isFileAt(e.path())) found.emplace_back(n.substr(prefix.size(), kStampLen) + (key.empty() ? "0" : "1"), e.path().u8string());
  }
  std::sort(found.begin(), found.end());  // by time (an older name first at the same second)
  for (auto& f : found) out.push_back(std::move(f.second));
  return out;
}

std::string BackupManager::write(const Song& song, const std::string& projectPath, int64_t nowSec,
                                 std::string* err) {
  fs::path dir = fs::u8path(folderFor(projectPath));
  if (dir.empty()) {
    if (err) *err = "no backup folder configured";
    ++failures_;
    lastFailure_ = nowSec;
    return "";
  }
  std::error_code ec;
  fs::create_directories(dir, ec);
  std::time_t t = static_cast<std::time_t>(nowSec);
  std::tm tm{};
#if defined(_WIN32)
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char stamp[32];
  std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H-%M-%S", &tm);
  const std::string key = keyOf(projectPath);
  fs::path file = dir / fs::u8path(stemOf(projectPath) + kBackupTag + stamp + (key.empty() ? "" : " #" + key) + ").gridline");  // K-121: the new name
  if (!saveProject(file.u8string(), song, err)) {
    ++failures_;
    lastFailure_ = nowSec;
    return "";
  }
  lastBackup_ = nowSec;
  failures_ = 0;
  // Pruned: only the backups this manager names for this project (older unkeyed ones of a saved
  // project may belong to a same-named project elsewhere, so they are kept).
  auto all = list(projectPath);
  if (!key.empty())
    all.erase(std::remove_if(all.begin(), all.end(), [&](const std::string& f) {
                return fs::u8path(f).filename().u8string().find(" #" + key + ")") == std::string::npos;
              }),
              all.end());
  for (size_t i = 0; i + static_cast<size_t>(std::max(policy_.maxCount, 1)) < all.size(); ++i)
    fs::remove(fs::u8path(all[i]), ec);
  return file.u8string();
}

}  // namespace gl
