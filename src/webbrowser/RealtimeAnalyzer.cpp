#include "RealtimeAnalyzer.h"

#include "core/ThreadJoin.h"
#include "core/ThreadName.h"

#include <algorithm>
#include <chrono>
#include <vector>

namespace gl::web {

RealtimeAnalyzer::RealtimeAnalyzer(SharedAudio& ring) : consumer_(ring) {}

RealtimeAnalyzer::~RealtimeAnalyzer() { stop(); }

void RealtimeAnalyzer::start() {
  if (thread_.joinable()) return;
  running_.store(true, std::memory_order_release);
  thread_ = std::thread([this] {
    threads::setName("gl-web-analyze");
    run();
  });
}

void RealtimeAnalyzer::stop() {
  running_.store(false, std::memory_order_release);
  threads::safeJoin(thread_);
}

void RealtimeAnalyzer::setSampleRate(double sampleRate) noexcept {
  if (sampleRate > 0.0) sampleRate_.store(sampleRate, std::memory_order_release);
}

MusicAnalysisResult RealtimeAnalyzer::getLatest() const {
  std::lock_guard<std::mutex> guard(resultMutex_);
  return latest_;
}

void RealtimeAnalyzer::run() {
  std::vector<float> left(1024);
  std::vector<float> right(1024);
  std::vector<float> history;
  history.reserve(2'000'000);

  double currentRate = 0.0;
  auto lastAnalysis = std::chrono::steady_clock::now() - std::chrono::seconds(1);

  while (running_.load(std::memory_order_acquire)) {
    const double rate = sampleRate_.load(std::memory_order_acquire);
    if (rate != currentRate) {
      currentRate = rate;
      history.clear();
      consumer_.reset();
    }

    const int received = consumer_.pullAvailable(left.data(), right.data(), 1024);
    if (received <= 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      continue;
    }

    for (int i = 0; i < received; ++i) history.push_back(0.5f * (left[static_cast<std::size_t>(i)] + right[static_cast<std::size_t>(i)]));

    const auto maxHistory = static_cast<std::size_t>(std::max(1.0, currentRate * 8.0));
    if (history.size() > maxHistory + static_cast<std::size_t>(currentRate))
      history.erase(history.begin(), history.begin() + static_cast<std::ptrdiff_t>(history.size() - maxHistory));

    const auto now = std::chrono::steady_clock::now();
    if (history.size() >= static_cast<std::size_t>(currentRate * 2.0) && now - lastAnalysis >= std::chrono::milliseconds(700)) {
      auto result = analyseMusic(history.data(), static_cast<int>(history.size()), currentRate);
      {
        std::lock_guard<std::mutex> guard(resultMutex_);
        latest_ = result;
      }
      lastAnalysis = now;
    }
  }
}

}  // namespace gl::web
