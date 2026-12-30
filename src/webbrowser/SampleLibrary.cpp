#include "SampleLibrary.h"

#include "core/Json.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace gl::web {
namespace {

std::string lowerExtension(const fs::path& file) {
  std::string ext = file.extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return ext;
}

bool readJsonFile(const fs::path& file, Json& out) {
  std::ifstream input(file, std::ios::binary);
  if (!input) return false;
  std::ostringstream text;
  text << input.rdbuf();
  return jsonParse(text.str(), out);
}

}  // namespace

bool SampleLibrary::isSupportedAudio(const fs::path& file) {
  static const char* const extensions[] = {".wav", ".aiff", ".aif", ".mp3", ".flac", ".m4a", ".ogg", ".opus"};
  const std::string ext = lowerExtension(file);
  for (const char* supported : extensions)
    if (ext == supported) return true;
  return false;
}

fs::path SampleLibrary::sidecarFor(const fs::path& audioFile) {
  return fs::path(audioFile.string() + ".web.json");
}

bool SampleLibrary::readSidecar(const fs::path& audioFile, SampleEntry& entry) {
  Json json;
  bool any = false;

  if (readJsonFile(sidecarFor(audioFile), json) && json.is(Json::Type::Object)) {
    entry.title = json.text("title");
    entry.artist = json.text("artist");
    entry.keyName = json.text("key");
    entry.sourceUrl = json.text("source");
    entry.bpm = json.num("bpm", 0.0);
    entry.analysed = json.num("analysed", 0) != 0;
    entry.analysisVersion = static_cast<int>(json.num("analysisVersion", 0));
    entry.hasSidecar = true;
    any = true;
  }

  // The metadata of a file imported from a URL (Gridline writes it beside the audio).
  if (readJsonFile(fs::path(audioFile.string() + ".source.json"), json) && json.is(Json::Type::Object)) {
    if (entry.title.empty()) entry.title = json.text("title");
    if (entry.artist.empty()) entry.artist = json.text("uploader");
    if (entry.sourceUrl.empty()) entry.sourceUrl = json.text("url");
    any = true;
  }

  if (entry.title.empty()) entry.title = audioFile.stem().string();
  return any;
}

bool SampleLibrary::writeSidecar(const SampleEntry& entry) {
  std::error_code ec;
  if (!fs::is_regular_file(entry.file, ec)) return false;

  Json json = Json::makeObject();
  json.object["title"] = Json::makeString(entry.title);
  json.object["artist"] = Json::makeString(entry.artist);
  json.object["key"] = Json::makeString(entry.keyName);
  json.object["bpm"] = Json::makeNumber(entry.bpm);
  json.object["source"] = Json::makeString(entry.sourceUrl);
  json.object["analysed"] = Json::makeNumber(entry.analysed ? 1 : 0);
  json.object["analysisVersion"] = Json::makeNumber(entry.analysisVersion);

  std::ofstream out(sidecarFor(entry.file), std::ios::binary | std::ios::trunc);
  if (!out) return false;
  out << jsonStringify(json) << "\n";
  return out.good();
}

void SampleLibrary::setFolders(const std::vector<fs::path>& folders) {
  {
    std::lock_guard<std::mutex> guard(mutex_);
    folders_ = folders;
  }
  refresh();
}

std::vector<fs::path> SampleLibrary::getFolders() const {
  std::lock_guard<std::mutex> guard(mutex_);
  return folders_;
}

void SampleLibrary::refresh() {
  std::vector<fs::path> folders;
  {
    std::lock_guard<std::mutex> guard(mutex_);
    folders = folders_;
  }

  std::vector<SampleEntry> scanned;
  for (const auto& folder : folders) {
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) continue;

    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
      std::error_code fileEc;
      if (!it->is_regular_file(fileEc) || !isSupportedAudio(it->path())) continue;

      SampleEntry entry;
      entry.file = it->path();
      entry.rootFolder = folder;
      if (!readSidecar(entry.file, entry)) entry.title = entry.file.stem().string();
      scanned.push_back(std::move(entry));
    }
  }

  std::sort(scanned.begin(), scanned.end(), [](const SampleEntry& a, const SampleEntry& b) {
    if (a.rootFolder != b.rootFolder) return a.rootFolder.string() < b.rootFolder.string();
    std::error_code ecA, ecB;
    return fs::last_write_time(a.file, ecA) > fs::last_write_time(b.file, ecB);
  });

  std::lock_guard<std::mutex> guard(mutex_);
  entries_ = std::move(scanned);
}

std::vector<SampleEntry> SampleLibrary::getEntries() const {
  std::lock_guard<std::mutex> guard(mutex_);
  return entries_;
}

}  // namespace gl::web
