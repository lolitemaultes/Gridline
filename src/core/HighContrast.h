// Gridline - K-475 A3: the high-contrast theme's role colours (0xRRGGBB), dark and light variants. Data only;
// app/Theme.cpp builds the palette from it (theme::makePalette(dark, tweaks, true)) and test_k475_theme checks
// every text role 7:1 and every line and state role 3:1 on every surface.
#pragma once
#include <cstdint>

namespace gl::highcontrast {

inline constexpr uint32_t kPaper = 0xFFFFFF, kInk = 0x000000;

struct Roles {
  uint32_t surface950;
  uint32_t surface900;
  uint32_t surface800;
  uint32_t surface700;
  uint32_t surface600;
  uint32_t line;
  uint32_t lineStrong;
  uint32_t text;
  uint32_t textDim;
  uint32_t textFaint;
  uint32_t accent;
  uint32_t hot;
  uint32_t focus;
  uint32_t led;
  uint32_t danger;
  uint32_t playhead;
  uint32_t meterLow;
  uint32_t meterMid;
  uint32_t stepOff;
  uint32_t stepOffAlt;
  uint32_t stepOn;
  uint32_t gridBar;
  uint32_t gridBeat;
  uint32_t gridStep;
  uint32_t well;
  uint32_t field;
  uint32_t knobFill;
  uint32_t keyWhite;
  uint32_t keyBlack;
};

// Near-black faces, white text, a cyan focus colour kept for focus alone.
inline constexpr Roles kDark{0x000000, 0x0B0B0B, 0x161616, 0x222222, 0x2E2E2E, 0xA0A0A0, 0xFFFFFF, 0xFFFFFF, 0xEBEBEB, 0xD0D0D0, 0xFFA94D, 0xFFD24D, 0x00E5FF, 0x66FF66, 0xFF6E6E, 0x7CFF4F, 0x66FF66, 0xFFE14D, 0x2A2A2A, 0x3A2A30, 0xFFFFFF, 0x8C8C8C, 0x5C5C5C, 0x303030, 0x050505, 0x000000, 0xFFFFFF, 0xF0F0F0, 0x000000};
// White faces, black text, a blue focus colour kept for focus alone.
inline constexpr Roles kLight{0xE0E0E0, 0xF2F2F2, 0xFFFFFF, 0xE6E6E6, 0xD9D9D9, 0x5C5C5C, 0x000000, 0x000000, 0x1A1A1A, 0x3A3A3A, 0xB04A00, 0x8A5A00, 0x0050D0, 0x007A1F, 0xC0001A, 0x6A00C0, 0x007A1F, 0x7A6000, 0xFFFFFF, 0xF2E6EA, 0x000000, 0x4D4D4D, 0x8C8C8C, 0xD0D0D0, 0xFFFFFF, 0xFFFFFF, 0x000000, 0xFFFFFF, 0x000000};

}  // namespace gl::highcontrast
