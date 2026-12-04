// Gridline - c080: Tracer's echo picture. The editor shows what one hit becomes: a private gl.delay
// instance with the editor's current state, tempo and sample rate renders a single impulse, and the
// display draws that output (left above the line, right below), each echo's peak and the decay.
//
// Never on the audio thread: the editor calls update() on the UI thread. The live instance in the
// mixer is never touched (the picture has its own engine, made fresh for every state). Cost cap:
// at most `budget` samples are rendered per update() call (one frame), at most kMaxSeconds in all,
// and a render stops early once the picture has all it can show; until it finishes, the last finished
// picture stays shown. Pure engine code, no ImGui (tests/packs/test_tracer_editor.cpp).
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "PluginInfo.h"

namespace gl {
class Effect;
}

namespace gl::tracer {

// One finished picture.
struct EchoShape {
  bool valid = false;
  double sr = 48000, tempo = 140;
  double span = 1;     // seconds shown
  double tap = 0;      // the first echo (s); 0: none found
  double perEcho = 0;  // dB from the first echo to the second
  std::vector<float> l, r;  // |output| from the hit on (at least span * sr samples)
};

class EchoPicture {
 public:
  static constexpr double kMaxSeconds = 6.0;
  static constexpr size_t kDefaultBudget = 24576;  // samples per update() (about half a second at 48 kHz)

  EchoPicture();
  ~EchoPicture();
  EchoPicture(const EchoPicture&) = delete;
  EchoPicture& operator=(const EchoPicture&) = delete;

  // UI thread: renders up to `budget` more samples of the picture of `st` at `sr` and `tempo`,
  // starting over when any of them changed. Returns true when a new picture was finished.
  bool update(const PluginState& st, double sr, double tempo, size_t budget = kDefaultBudget);
  // The last finished picture (valid is false before the first one).
  const EchoShape& shown() const { return shown_; }
  // A render is under way (the shown picture is older than the state).
  bool busy() const { return busy_; }

  // Test hooks: samples rendered by every picture so far, and the thread that rendered last.
  static uint64_t renderedSamples();
  static std::thread::id lastRenderThread();

 private:
  void finish();
  uint64_t key_ = 0, doneKey_ = 0;
  bool busy_ = false;
  PluginState st_;
  double sr_ = 48000, tempo_ = 140;
  std::unique_ptr<Effect> fx_;
  size_t pos_ = 0, total_ = 0, stopAt_ = 0, quietSince_ = 0, heardAt_ = 0;
  bool heard_ = false;
  EchoShape work_, shown_;
};

// The summary of a picture for its card ("every 1/4 · -5.5 dB each"); `timeText` names the delay time.
std::string echoNote(const EchoShape& e, const std::string& timeText);

}  // namespace gl::tracer
