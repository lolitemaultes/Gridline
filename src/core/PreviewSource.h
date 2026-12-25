// Gridline - K-612: what a preview plays, by name: a file, the sound of a channel, or a clip of the song. The same thing in the
// panel, the lists, the commands and the scripts ("file:/drums/kick.wav", "channel:12", "clip:48"); and the numbers of the preview's
// panel that need no drawing (which of its two arrangements fits, what counts as changed). No I/O.
#pragma once
#include <string>
#include "Types.h"

namespace gl::preview {

struct Source {
  enum class Kind : uint8_t { None, File, Channel, Clip };
  Kind kind = Kind::None;
  std::string path;      // File ("<file>#patch=<bank>:<program>": one patch of a bank)
  ObjectId id = kNoId;   // Channel, Clip
  bool operator==(const Source& o) const { return kind == o.kind && path == o.path && id == o.id; }
  bool operator!=(const Source& o) const { return !(*this == o); }
  explicit operator bool() const { return kind != Kind::None; }
  bool ofSong() const { return kind == Kind::Channel || kind == Kind::Clip; }
};
inline Source fileSource(std::string path) {
  Source s;
  if (!path.empty()) s.kind = Source::Kind::File, s.path = std::move(path);
  return s;
}
inline Source channelSource(ObjectId id) {
  Source s;
  if (id != kNoId) s.kind = Source::Kind::Channel, s.id = id;
  return s;
}
inline Source clipSource(ObjectId id) {
  Source s;
  if (id != kNoId) s.kind = Source::Kind::Clip, s.id = id;
  return s;
}

std::string keyOf(const Source& s);         // "" for none
Source sourceOf(const std::string& key);    // none for anything that is not a key

// Which arrangement fits. `wideMin`: the width the wide one needs (its controls in the language in use, never the name's length).
// It comes only with some room to spare and goes as soon as it no longer fits, so a width at the border does not flicker.
inline constexpr float kWideSpare = 16.0f;
inline bool wideFits(bool wideNow, float width, float wideMin) { return width >= wideMin + (wideNow ? 0.0f : kWideSpare); }

// The options that are not at their standard, for the mark beside "Options" (0: no mark).
enum : int { kSyncChanged = 1, kStartChanged = 2, kPitchChanged = 4, kSpeedChanged = 8 };
int changedOptions(bool sync, int quant, float pitch, int speed);

}  // namespace gl::preview
