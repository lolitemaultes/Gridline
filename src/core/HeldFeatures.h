// Gridline - features whose code is in the tree but that are held back from the release being cut.
// A held feature is offered nowhere a user can reach (plugin lists, menus, guide, MCP, scripting);
// projects that already use it keep its saved state untouched, so the release that offers it opens
// them again as they were.
#pragma once
#include <atomic>
#include <cstdlib>
#include <cstring>

namespace gl::held {

// Scribe (gl.scribe, packs/scribe and the audio clips' note edits): held back from 0.7.9, public in
// 0.8.0 (user 2026-12-08). Set to false to hold it back again.
inline constexpr bool kScribeReleased = true;

// The Score window (app/ScorePanel.h, K-560): View > Score, the command palette, the Tracker's page, a shortcut row, the
// piano roll's View menu. Set to false to hold it back again.
inline constexpr bool kScoreReleased = true;

// Voice (gl.voice, packs/voice; K-603): the instrument that sings the words on its notes. Held until its typing, its editor and
// its voices are complete. The words themselves (Note::word) are kept and saved whatever this says.
inline constexpr bool kVoiceReleased = false;

// The song's video (K-94: core/VideoTrack.h, the engine's part, the assistants' set_video and separate_video_audio, the
// Export audio window's line, the song's own timecode): held back until its window and its row in the Playlist are there. A
// project that has a video keeps it as it is; nothing plays or shows it. Set to true to release it.
inline constexpr bool kVideoReleased = false;

namespace detail {
inline std::atomic<int>& scribeDev() {
  static std::atomic<int> v{-1};  // -1: not read yet; 0 / 1
  return v;
}
inline std::atomic<int>& voiceDev() {
  static std::atomic<int> v{-1};
  return v;
}
inline std::atomic<int>& videoDev() {
  static std::atomic<int> v{-1};
  return v;
}
}  // namespace detail

// True when Scribe is offered: released, or a developer run with GRIDLINE_DEV_SCRIBE=1 in the
// environment (read at the first call), or a test that called offerScribeForDevelopment().
inline bool scribe() {
  if (kScribeReleased) return true;
  std::atomic<int>& d = detail::scribeDev();
  int v = d.load(std::memory_order_relaxed);
  if (v < 0) {
    const char* e = std::getenv("GRIDLINE_DEV_SCRIBE");
    v = e && *e && std::strcmp(e, "0") != 0 ? 1 : 0;
    int expected = -1;
    if (!d.compare_exchange_strong(expected, v, std::memory_order_relaxed)) v = expected;
  }
  return v == 1;
}

// True when the Score window is offered: released, or a developer run with GRIDLINE_DEV_SCORE=1 (0: held back, to test
// that; read once).
inline bool score() {
  static const bool offered = [] {
    const char* e = std::getenv("GRIDLINE_DEV_SCORE");
    return e && *e ? std::strcmp(e, "0") != 0 : kScoreReleased;
  }();
  return offered;
}

// True when the song's video is offered: released, or a developer run with GRIDLINE_DEV_VIDEO=1 (read at the first call), or
// a test that called offerVideoForDevelopment().
inline bool video() {
  if (kVideoReleased) return true;
  std::atomic<int>& d = detail::videoDev();
  int v = d.load(std::memory_order_relaxed);
  if (v < 0) {
    const char* e = std::getenv("GRIDLINE_DEV_VIDEO");
    v = e && *e && std::strcmp(e, "0") != 0 ? 1 : 0;
    int expected = -1;
    if (!d.compare_exchange_strong(expected, v, std::memory_order_relaxed)) v = expected;
  }
  return v == 1;
}

// Tests of the song's video: offer it in this process. Call first thing in main (the list of the assistants' tools is built once).
inline void offerVideoForDevelopment() { detail::videoDev().store(1, std::memory_order_relaxed); }

// Tests of Scribe's own engine and editor: offer it in this process. Call first thing in main,
// before anything reads the plugin catalogue (which is built once).
inline void offerScribeForDevelopment() { detail::scribeDev().store(1, std::memory_order_relaxed); }

// The same for Voice (GRIDLINE_DEV_VOICE=1).
inline bool voice() {
  if (kVoiceReleased) return true;
  std::atomic<int>& d = detail::voiceDev();
  int v = d.load(std::memory_order_relaxed);
  if (v < 0) {
    const char* e = std::getenv("GRIDLINE_DEV_VOICE");
    v = e && *e && std::strcmp(e, "0") != 0 ? 1 : 0;
    int expected = -1;
    if (!d.compare_exchange_strong(expected, v, std::memory_order_relaxed)) v = expected;
  }
  return v == 1;
}
inline void offerVoiceForDevelopment() { detail::voiceDev().store(1, std::memory_order_relaxed); }

}  // namespace gl::held
