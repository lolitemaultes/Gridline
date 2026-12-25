// Gridline - K-472 V3: which hosted plugins' stored states are older than their last change, for the recovery
// (versions and the live copy's sidecar name them: "Plugins with older states: <name> (from 14:30)").
// A third-party plugin's state reaches the song about 0.4 s after the plugin reports a change; one slow to give
// its state is read only on Save. This tracks, per plugin (target key), since when its stored state is behind,
// and runs the slow plugins' timed capture rule: at most once per 60 s per plugin, only when the app is idle
// (no input for 2 s, transport stopped, its editor closed); a capture over 50 ms sends it back to save-only.
// Pure logic: app/HostedUi.cpp feeds it. The live copy itself never captures a state.
#pragma once
#include <cstdint>
#include <algorithm>
#include <map>
#include <utility>
#include <vector>

namespace gl {

class StateFreshness {
 public:
  static constexpr double kIdleEvery = 60.0, kIdleInput = 2.0, kIdleMaxMs = 50.0;
  // The plugin reported a change its stored state does not have yet (the first such time is kept).
  void changed(uint64_t key, int64_t nowUtc) { since_.emplace(key, nowUtc); }
  // Its state was read into the song: it is current again.
  void stored(uint64_t key) { since_.erase(key); }
  void forget(uint64_t key) {
    since_.erase(key);
    idle_.erase(key);
  }
  bool isStale(uint64_t key) const { return since_.count(key) != 0; }
  int64_t staleSince(uint64_t key) const {
    auto it = since_.find(key);
    return it == since_.end() ? 0 : it->second;
  }
  // (key, since) of every plugin behind, oldest first.
  std::vector<std::pair<uint64_t, int64_t>> stale() const;
  // A slow plugin's timed capture: due now? `idleFor`: seconds since the last input; the rest as named.
  bool idleCaptureDue(uint64_t key, double nowMono, double idleFor, bool playing, bool editorOpen) const;
  // The timed capture ran and took `tookMs`: over kIdleMaxMs it is not tried again (save-only).
  void idleCaptured(uint64_t key, double nowMono, double tookMs);
  bool saveOnly(uint64_t key) const {
    auto it = idle_.find(key);
    return it != idle_.end() && it->second.saveOnly;
  }

 private:
  struct Idle {
    double last = -1e18;
    bool saveOnly = false;
  };
  std::map<uint64_t, int64_t> since_;
  std::map<uint64_t, Idle> idle_;
};

inline std::vector<std::pair<uint64_t, int64_t>> StateFreshness::stale() const {
  std::vector<std::pair<uint64_t, int64_t>> v(since_.begin(), since_.end());
  std::stable_sort(v.begin(), v.end(), [](const auto& x, const auto& y) { return x.second < y.second; });
  return v;
}

inline bool StateFreshness::idleCaptureDue(uint64_t key, double nowMono, double idleFor, bool playing, bool editorOpen) const {
  if (!isStale(key) || playing || editorOpen || idleFor < kIdleInput) return false;
  auto it = idle_.find(key);
  if (it == idle_.end()) return true;
  return !it->second.saveOnly && nowMono - it->second.last >= kIdleEvery;
}

inline void StateFreshness::idleCaptured(uint64_t key, double nowMono, double tookMs) {
  Idle& i = idle_[key];
  i.last = nowMono;
  if (tookMs > kIdleMaxMs) i.saveOnly = true;
}

}  // namespace gl
