// Gridline app: the default the next drag item of one parameter resets to (pui::nextDefault, K-563).
// The value belongs to that parameter only: a knob that is skipped (a parameter that does not exist, a dead
// knob) leaves nothing for the one drawn after it. Pure: tested in tests/packs/test_k563_nextdefault.cpp.
#pragma once
#include <optional>
#include "../core/Params.h"

namespace gl::pui {

class NextDefault {
 public:
  void set(ParamId pid, double value) { pid_ = pid, value_ = value; }
  // The value set for `pid`; whoever asks, nothing is left afterwards.
  std::optional<double> take(ParamId pid) {
    const std::optional<double> v = pid == pid_ ? value_ : std::nullopt;
    value_.reset();
    return v;
  }

 private:
  ParamId pid_;
  std::optional<double> value_;
};

}  // namespace gl::pui
