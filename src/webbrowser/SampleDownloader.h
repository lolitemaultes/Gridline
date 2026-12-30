// Gridline: one download at a time of the browser's current page into the
// samples folder, through Gridline's Import from URL engine (yt-dlp and
// ffmpeg, where they are found and kept current for that feature). Ported
// from BrowserVST3's SampleDownloader.
#pragma once

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

namespace gl::urlimport {
struct Job;
}

namespace gl::web {

class SampleDownloader {
 public:
  SampleDownloader();
  ~SampleDownloader();
  SampleDownloader(const SampleDownloader&) = delete;
  SampleDownloader& operator=(const SampleDownloader&) = delete;

  // Starts downloading `url` into `folder`; the WAV is named after `titleHint`
  // (or the page's own title). One job at a time (a second start cancels the
  // first). Safe on the UI thread: the work runs in Import from URL's worker.
  void start(const std::string& url, const std::filesystem::path& folder, const std::string& titleHint);
  void cancel();

  bool busy() const;
  double progress() const;      // 0..1, < 0 when unknown
  std::string status() const;    // one line: what it is doing, or how it ended
  // True once after the job ended (finished or failed): the panel then rescans.
  bool takeFinished();

  // The file written by the last finished job ("" when it failed).
  const std::string& result() const { return result_; }
  const std::string& error() const { return error_; }

  // Per frame: a finished job's WAV is analysed, named and moved into the folder.
  void poll();

 private:
  std::shared_ptr<urlimport::Job> job_;
  std::thread analysisThread_;
  std::atomic<bool> analysisDone_{false};
  bool postStarted_ = false;
  std::string finalPath_;
  std::filesystem::path folder_;
  std::string titleHint_;
  std::string workDir_;
  std::string url_;
  std::string result_;
  std::string error_;
  std::string status_;
  bool finished_ = false;
};

}  // namespace gl::web
