// Gridline - K-603: "voice" pack: Voice (gl.voice), the instrument that sings the words on its notes. Held (core/HeldFeatures.h).
#pragma once
#include "../../core/SingWords.h"

namespace gl::packs::voice {

inline constexpr const char* kType = singing::kVoiceType;

// How it moves from note to note. Alive is where a new Voice starts.
enum Style { Alive, Straight, Machine, StyleCount };
inline constexpr Style kStartStyle = Alive;

enum Param : int {
  PStyle, PSize, PBreath, PStrength, PRough, PSlide, PVibrato, PVibratoRate, PVibratoAfter, PNatural, PBreaths, PStart, PRing, PPhrase, PVoices, PLevel, PCount
};
inline constexpr int kMaxVoices = 8;

}  // namespace gl::packs::voice
