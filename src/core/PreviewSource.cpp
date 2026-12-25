#include "PreviewSource.h"
#include <cmath>
#include <cstdlib>

namespace gl::preview {

std::string keyOf(const Source& s) {
  switch (s.kind) {
    case Source::Kind::File: return "file:" + s.path;
    case Source::Kind::Channel: return "channel:" + std::to_string(s.id);
    case Source::Kind::Clip: return "clip:" + std::to_string(s.id);
    case Source::Kind::None: break;
  }
  return "";
}

Source sourceOf(const std::string& key) {
  const size_t at = key.find(':');
  if (at == std::string::npos) return {};
  const std::string kind = key.substr(0, at), rest = key.substr(at + 1);
  if (kind == "file") return fileSource(rest);
  if (kind != "channel" && kind != "clip") return {};
  if (rest.empty() || rest.size() > 10 || rest.find_first_not_of("0123456789") != std::string::npos) return {};
  const unsigned long long id = std::strtoull(rest.c_str(), nullptr, 10);
  if (static_cast<unsigned long long>(static_cast<ObjectId>(id)) != id) return {};
  return kind == "channel" ? channelSource(static_cast<ObjectId>(id)) : clipSource(static_cast<ObjectId>(id));
}

int changedOptions(bool sync, int quant, float pitch, int speed) {
  return (sync ? kSyncChanged : 0) | (quant != 3 ? kStartChanged : 0) | (std::fabs(pitch) > 1e-4f ? kPitchChanged : 0) | (speed != 1 ? kSpeedChanged : 0);
}

}  // namespace gl::preview
