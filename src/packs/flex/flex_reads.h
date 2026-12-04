// Gridline - "flex" pack: which preset-player controls the stand-in engine plays. The stand-in keeps all 45
// controls exactly (an FL export reopens with them), but each Gridline engine reads only some of them
// (core/FlexStandin.cpp, applyControls, fxSettings, outputGain, pitchOffset). The editor greys the others so
// a control never looks as if it changed the stand-in's sound when it does not. tests/packs/test_k401_batch14
// checks this table against the engines, control by control.
#pragma once
#include "../../core/FlexStandin.h"

namespace gl::packs::flexpack {

inline bool controlPlays(int cat, int k) {
  using namespace gl::flex;
  switch (k) {  // kept for the original preset only: no engine reads these
    case VolH: case FltH: case PostReso: case PostType: case DlyType: case DlyMod: case DlyColor: case RevMod: case RevModSpeed: case BandMix:
    case LimType:
      return false;
    default: break;
  }
  const bool fltEnv = k == FltA || k == FltD || k == FltS || k == FltR || k == EnvAmt;
  switch (engineOf(cat)) {
    case EAnalog: return true;
    case EKeys: return !(fltEnv || k == VolA || k == VolS || k == Macro3);
    case EFm: return !(fltEnv || k == Macro6);
    case EDrums:
      return !(fltEnv || k == VolA || k == VolS || k == VolR || k == Macro3 || k == Macro5 || k == Macro6 || k == Reso || k == POctave);
    case EPlucker:
      return !(fltEnv || k == VolA || k == VolS || k == Macro2 || k == Macro3 || k == Macro5 || k == Macro6 || k == Macro7 || k == Reso);
    default: return true;
  }
}

}  // namespace gl::packs::flexpack
