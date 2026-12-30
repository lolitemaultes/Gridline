// Gridline: the Web Browser panel's sample folder: audio files with a JSON
// sidecar each (title, artist, BPM, key, source), scanned from one or more
// root folders. Ported from BrowserVST3's SampleLibrary with juce::File
// replaced by std::filesystem and juce::JSON by Gridline's Json.
#pragma once

#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace gl::web {

struct SampleEntry {
  std::filesystem::path file;
  std::filesystem::path rootFolder;
  std::string title;
  std::string artist;
  std::string keyName;
  std::string sourceUrl;
  double bpm = 0.0;
  int analysisVersion = 0;  // 2 = produced by the current analyzer
  bool analysed = false;   // the sidecar holds an analysis result
  bool hasSidecar = false;
};

class SampleLibrary {
 public:
  static bool isSupportedAudio(const std::filesystem::path& file);
  static std::filesystem::path sidecarFor(const std::filesystem::path& audioFile);

  static bool readSidecar(const std::filesystem::path& audioFile, SampleEntry& entry);
  static bool writeSidecar(const SampleEntry& entry);

  void setFolders(const std::vector<std::filesystem::path>& folders);
  std::vector<std::filesystem::path> getFolders() const;

  void refresh();
  std::vector<SampleEntry> getEntries() const;

 private:
  mutable std::mutex mutex_;
  std::vector<std::filesystem::path> folders_;
  std::vector<SampleEntry> entries_;
};

}  // namespace gl::web
