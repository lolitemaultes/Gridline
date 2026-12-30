#include "SampleDownloader.h"

#include "AudioFileAnalysis.h"
#include "MusicLabels.h"
#include "SampleLibrary.h"
#include "core/MediaTools.h"
#include "core/Platform.h"
#include "core/ThreadJoin.h"
#include "core/ThreadName.h"
#include "core/UrlImport.h"
#include "engine/Sample.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <thread>

namespace fs = std::filesystem;

namespace gl::web {
namespace {

std::string toolsError;

bool locateTools(urlimport::Tools& tools) {
  const mediatools::Tool yt = mediatools::unblock(mediatools::locateYtdlp(), mediatools::installDir());
  const mediatools::Tool ff = mediatools::unblock(mediatools::locateFfmpeg(), mediatools::installDir());
  if (!yt.found() || !ff.found()) {
    toolsError = "yt-dlp or FFmpeg is missing: set them up in Settings > Files > Import from URL";
    return false;
  }

  tools.ytdlp = yt.argv();
  const std::vector<std::string> js = mediatools::jsRuntimeArgs();
  tools.ytdlp.insert(tools.ytdlp.end(), js.begin(), js.end());
  tools.ffmpeg = ff.path;
  return true;
}

std::string uniqueWorkDir() {
  static std::atomic<int> counter{0};
  const fs::path dir = fs::temp_directory_path() / ("gridline-web-" + std::to_string(platform::processId()) + "-" +
                                                   std::to_string(counter.fetch_add(1) + 1));
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir, ec);
  return dir.string();
}

}  // namespace

SampleDownloader::SampleDownloader() = default;

SampleDownloader::~SampleDownloader() {
  cancel();
  threads::safeJoin(analysisThread_);
  if (!workDir_.empty()) {
    std::error_code ec;
    fs::remove_all(fs::u8path(workDir_), ec);
  }
}

void SampleDownloader::start(const std::string& url, const fs::path& folder, const std::string& titleHint) {
  cancel();
  threads::safeJoin(analysisThread_);
  result_.clear();
  error_.clear();
  finished_ = false;
  postStarted_ = false;
  analysisDone_.store(false, std::memory_order_release);

  if (url.empty()) {
    error_ = "Nothing to download: the page has no address yet";
    finished_ = true;
    return;
  }
  if (folder.empty()) {
    error_ = "Choose a samples folder first";
    finished_ = true;
    return;
  }

  urlimport::Tools tools;
  if (!locateTools(tools)) {
    error_ = toolsError;
    finished_ = true;
    return;
  }

  folder_ = folder;
  titleHint_ = titleHint;
  url_ = url;
  workDir_ = uniqueWorkDir();

  urlimport::Request request;
  request.item.url = url;
  request.item.title = titleHint;
  job_ = urlimport::startImport(tools, {request}, workDir_);
  status_ = "Starting the download...";
}

void SampleDownloader::cancel() {
  if (job_) job_->cancel.store(true);
}

bool SampleDownloader::busy() const { return job_ && !job_->done.load(); }

double SampleDownloader::progress() const {
  if (!job_) return -1.0;
  const double fraction = job_->fraction.load();
  switch (job_->get()) {
    case urlimport::Phase::Downloading:
      return fraction >= 0 ? 0.05 + 0.85 * fraction : -1.0;
    case urlimport::Phase::Converting:
      return 0.95;
    case urlimport::Phase::Done:
      return 1.0;
    default:
      return -1.0;
  }
}

std::string SampleDownloader::status() const {
  if (!status_.empty()) return status_;
  if (!job_) return {};
  switch (job_->get()) {
    case urlimport::Phase::Downloading:
      return "Downloading the page's audio...";
    case urlimport::Phase::Converting:
      return "Converting to WAV...";
    case urlimport::Phase::Done:
      return "Saved";
    case urlimport::Phase::Failed:
      return error_.empty() ? std::string("Download failed") : error_;
    default:
      return "Working...";
  }
}

void SampleDownloader::poll() {
  if (!job_ || finished_) return;

  if (!job_->done.load()) {
    status_.clear();
    return;
  }

  if (!postStarted_) {
    postStarted_ = true;

    std::string mediaPath;
    {
      std::lock_guard<std::mutex> lock(job_->mu);
      if (!job_->results.empty()) mediaPath = job_->results.front().wav;
    }

    if (job_->get() == urlimport::Phase::Failed || mediaPath.empty()) {
      std::lock_guard<std::mutex> lock(job_->mu);
      error_ = job_->lead.empty() ? job_->error : job_->lead;
      if (error_.empty()) error_ = "Download failed";
      status_ = error_;
      finished_ = true;
      return;
    }

    const fs::path wav = fs::u8path(mediaPath);
    // Some pages expose only a tiny placeholder asset: reject short files
    // instead of saving a one-second blob as a sample.
    const SamplePtr decoded = sampleCache().get(wav.string());
    if (!decoded || decoded->seconds() < 2.0) {
      std::error_code ec;
      fs::remove(wav, ec);
      error_ = "No downloadable audio on this page (streamed preview only)";
      status_ = error_;
      finished_ = true;
      return;
    }

    std::string title = titleHint_;
    if (title.empty()) title = wav.stem().string();
    finalPath_ = urlimport::uniquePath(folder_.string(), urlimport::safeFileName(title), ".wav");
    std::error_code ec;
    fs::rename(wav, fs::u8path(finalPath_), ec);
    if (ec) {
      fs::copy_file(wav, fs::u8path(finalPath_), fs::copy_options::overwrite_existing, ec);
      fs::remove(wav, ec);
    }
    if (ec) {
      error_ = "Could not save the sample into the folder";
      status_ = error_;
      finished_ = true;
      return;
    }

    status_ = "Analysing " + title + "...";
    analysisThread_ = std::thread([this] {
      threads::setName("gl-web-analyse");
      SampleEntry entry;
      entry.file = fs::u8path(finalPath_);
      SampleLibrary::readSidecar(entry.file, entry);
      entry.title = titleHint_.empty() ? entry.file.stem().string() : titleHint_;
      entry.sourceUrl = url_;

      const MusicAnalysisResult analysis = analyseAudioFile(finalPath_);
      if (analysis.bpm > 0.0) entry.bpm = analysis.bpm;
      if (analysis.keyRoot >= 0) entry.keyName = keyName(analysis);
      entry.analysed = true;
      entry.analysisVersion = 2;
      SampleLibrary::writeSidecar(entry);

      result_ = finalPath_;
      status_ = "Saved: " + entry.title;
      if (entry.bpm > 0.0) status_ += "  ·  " + bpmText(entry.bpm);
      if (!entry.keyName.empty()) status_ += "  ·  " + entry.keyName;
      analysisDone_.store(true, std::memory_order_release);
    });
    return;
  }

  if (analysisDone_.load(std::memory_order_acquire)) {
    threads::safeJoin(analysisThread_);
    finished_ = true;
  }
}

bool SampleDownloader::takeFinished() {
  if (!finished_) return false;
  if (analysisThread_.joinable() && !analysisDone_.load(std::memory_order_acquire)) return false;
  finished_ = false;
  job_.reset();
  if (!workDir_.empty()) {
    std::error_code ec;
    fs::remove_all(fs::u8path(workDir_), ec);
    workDir_.clear();
  }
  return true;
}

}  // namespace gl::web
