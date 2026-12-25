// Gridline - Scribe analysis worker. See AnalysisWorker.h.
#include "AnalysisWorker.h"
#include <algorithm>
#include <deque>
#include <utility>
#include "../../core/SerialWorker.h"
#include "AnalysisFile.h"
#include "ScribeEngine.h"

namespace gl::pitch {

struct AnalysisWorker::Shared {
  mutable std::mutex mu;
  std::string dir;
  size_t keep = 8;
  std::vector<std::shared_ptr<AnalysisJob>> live;  // queued or running
  std::deque<std::pair<std::string, std::shared_ptr<const MelodicAnalysis>>> mem;  // newest at the back
  void remember(const std::string& key, std::shared_ptr<const MelodicAnalysis> a) {
    std::lock_guard<std::mutex> lk(mu);
    mem.erase(std::remove_if(mem.begin(), mem.end(), [&](const auto& e) { return e.first == key; }), mem.end());
    mem.emplace_back(key, std::move(a));
    while (mem.size() > keep) mem.pop_front();
  }
  void drop(const AnalysisJob* j) {
    std::lock_guard<std::mutex> lk(mu);
    live.erase(std::remove_if(live.begin(), live.end(), [&](const auto& e) { return e.get() == j; }), live.end());
  }
};

AnalysisWorker::AnalysisWorker(std::string cacheDir, size_t memoryEntries)
    : sh_(std::make_shared<Shared>()), computed_(std::make_shared<std::atomic<int>>(0)), worker_(std::make_unique<SerialWorker>()) {
  sh_->dir = std::move(cacheDir);
  sh_->keep = std::max<size_t>(1, memoryEntries);
}

AnalysisWorker::~AnalysisWorker() {
  cancelAll();
  worker_.reset();  // drains (the running job stops at its next cancel check)
}

std::string AnalysisWorker::cachePath(const std::string& key) const {
  if (sh_->dir.empty()) return {};
  const char last = sh_->dir.back();
  return sh_->dir + (last == '/' || last == '\\' ? "" : "/") + key + ".glpitch";
}

std::shared_ptr<const MelodicAnalysis> AnalysisWorker::cached(const std::string& sourceId, const MelodicSettings& s, uint32_t version) const {
  const std::string key = analysisKey(sourceId, s, analyserToRun(version, s.mode));
  std::lock_guard<std::mutex> lk(sh_->mu);
  for (const auto& e : sh_->mem)
    if (e.first == key) return e.second;
  return nullptr;
}

std::shared_ptr<AnalysisJob> AnalysisWorker::request(const std::string& sourceId, std::shared_ptr<const std::vector<float>> mono, double sampleRate,
                                                     const MelodicSettings& s, uint32_t version) {
  auto job = std::make_shared<AnalysisJob>();
  job->version_ = analyserToRun(version, s.mode);
  job->key_ = analysisKey(sourceId, s, job->version_);
  job->sourceId_ = sourceId;
  job->sampleRate_ = sampleRate;
  job->settings_ = s;
  {
    std::lock_guard<std::mutex> lk(sh_->mu);
    for (const auto& j : sh_->live)
      if (j->key_ == job->key_ && !j->cancel_.load()) return j;
    for (const auto& e : sh_->mem)
      if (e.first == job->key_) {
        job->result_ = e.second;
        job->progress_.store(1.f);
        job->state_.store(AnalysisJob::Done, std::memory_order_release);
        return job;
      }
    sh_->live.push_back(job);
  }
  job->mono_ = std::move(mono);
  const std::string path = cachePath(job->key_);
  std::shared_ptr<Shared> sh = sh_;
  std::shared_ptr<std::atomic<int>> computed = computed_;
  worker_->post([job, sh, computed, path] {
    if (job->cancel_.load()) {
      job->state_.store(AnalysisJob::Cancelled, std::memory_order_release);
      sh->drop(job.get());
      return;
    }
    job->state_.store(AnalysisJob::Running, std::memory_order_release);
    auto res = std::make_shared<MelodicAnalysis>();
    bool ok = false;
    if (!path.empty()) {
      AnalysisFileInfo info;
      if (readAnalysisFile(path, *res, &info) && info.analyserVersion == job->version_ && info.sourceId == job->sourceId_ &&
          res->mode == job->settings_.mode) {  // (K-470 K6: never a file of the other mode)
        ok = true;
        job->fromDisk_.store(true);
      }
    }
    if (!ok && job->mono_ && job->version_ != 0) {  // (0: an analyser newer than this build: it cannot be made here)
      ok = analyseVersion(job->version_, job->mono_->data(), static_cast<int64_t>(job->mono_->size()), job->sampleRate_, job->settings_, *res,
                                 [&](float f) { job->progress_.store(f, std::memory_order_relaxed); }, &job->cancel_);
      if (ok) {
        computed->fetch_add(1);
        if (!path.empty()) writeAnalysisFile(path, *res, job->sourceId_);
      }
    }
    job->mono_.reset();
    if (ok) {
      {
        std::lock_guard<std::mutex> lk(job->mu_);
        job->result_ = res;
      }
      sh->remember(job->key_, res);
      job->progress_.store(1.f);
      job->state_.store(AnalysisJob::Done, std::memory_order_release);
    } else {
      job->state_.store(job->cancel_.load() ? AnalysisJob::Cancelled : AnalysisJob::Failed, std::memory_order_release);
    }
    sh->drop(job.get());
  });
  return job;
}

void AnalysisWorker::cancelAll() {
  std::lock_guard<std::mutex> lk(sh_->mu);
  for (const auto& j : sh_->live) j->cancel();
}

bool AnalysisWorker::waitIdle(int ms) { return worker_->drain(ms); }

}  // namespace gl::pitch
