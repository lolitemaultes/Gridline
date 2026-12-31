// Gridline — K-486 / coordinator 12-18: the browser's "Project audio" node shows only when the project's Audio folder
// holds a file it lists as audio. Scribe's analysis files (Audio/<sha256>.glpitch, shared with collaborators) made the
// folder, and with it an empty-looking node, appear after an analysis (k486_scribe_sweep_app's rest frames differed).
//   PA-1 a project folder whose Audio folder holds only x.glpitch: no node;
//   PA-2 plus a hidden .y.wav (and a hidden folder with audio in it): still none;
//   PA-3 plus a .wav: the node; PA-4 audio only in a subfolder: the node; PA-5 no Audio folder: none.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include "Check.h"
#include "../src/core/BrowserIndex.h"

namespace fs = std::filesystem;

namespace {
void touch(const fs::path& p) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << "x";
}
}  // namespace

int main() {
  const fs::path root = fs::temp_directory_path() / ("gl_k486_project_audio_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  std::error_code ec;
  fs::remove_all(root, ec);
  const fs::path audio = root / "Audio";
  using gl::browse::hasListedAudio;
  expect(!hasListedAudio(audio.string()), "PA-5 no Audio folder: no Project audio node");
  touch(audio / "0455262483515a5ed40b629c0f149d2f7f812ea2429448b59f6fb62d06ad7efa.glpitch");
  expect(!hasListedAudio(audio.string()), "PA-1 an Audio folder with only Scribe's analysis file (.glpitch): no Project audio node");
  touch(audio / ".y.wav");
  touch(audio / ".cache" / "z.wav");
  expect(!hasListedAudio(audio.string()), "PA-2 hidden audio (a .y.wav, a .cache folder) does not count");
  touch(audio / "Recordings" / "take 1.wav");
  expect(hasListedAudio(audio.string()), "PA-4 audio in a subfolder: the node");
  fs::remove_all(audio / "Recordings", ec);
  touch(audio / "x.wav");
  expect(hasListedAudio(audio.string()), "PA-3 an audio file beside the analysis file: the node");
  fs::remove_all(root, ec);
  return finish();
}
