// Gridline - "samplers" pack: Folio (gl.waveprogram) program edits from its editor. The program switches
// (play mode, quality, automatic glide, the drives and buses, the program LFOs' wave and sync) live in the
// plugin data (the WP1 text of dwave.h), not in parameters. An edit reads the program, changes it and writes
// it back; every field it does not touch is written back as it was read (the codec is lossless).
#pragma once
#include <string>
#include "dwave.h"

namespace gl::packs::samplers::dw {

// Applies `fn` to the program in `data` (an empty or unreadable text is an empty program: the engine then
// plays its built-in tone). Returns true when the text changed (it is then replaced).
template <class Fn>
bool editProgram(std::string& data, Fn&& fn) {
  DwProgram p;
  if (!parseProgram(data, p)) p = DwProgram{};
  const std::string before = formatProgram(p);
  fn(p);
  std::string next = formatProgram(p);
  if (next == before) return false;  // nothing changed: the text stays exactly as it was
  data = std::move(next);
  return true;
}

}  // namespace gl::packs::samplers::dw
