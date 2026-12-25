// Gridline - theme choice in the settings (J-55, Settings > Theme): dark,
// light or follow the system, plus the user's accent / role colours,
// contrast and brightness (theme::Tweaks). Keys:
//   theme.mode        "dark" | "light" | "system"  ("" = from ui.darkTheme, older settings)
//   theme.accent / theme.hot / theme.led / theme.playhead   "#RRGGBB" ("" = theme default)
//   theme.contrast / theme.brightness                       -1 .. 1 (brightness -1 = pitch black)
//   theme.whiteText   white text and glyphs on dark faces (K-177)
//   theme.hue / theme.saturation   -1 .. 1: the panels' tint (K-104)
//   theme.stepEven / theme.stepOdd "#RRGGBB": the step sequencer's off colours (K-104)
//   theme.controls    "slate" | "graphite" | "hairline" | "lumen" | "classic" (J-129; unknown = slate)
#pragma once
#include <cstdint>
#include <string>
#include "ControlStyle.h"
#include "Theme.h"

namespace gl {
class Settings;
}

namespace gl::theme {

// K-475 A3: HighDark / HighLight are the high-contrast theme's two variants ("high-dark", "high-light").
enum class Mode { Dark, Light, System, HighDark, HighLight };
inline bool isHigh(Mode m) { return m == Mode::HighDark || m == Mode::HighLight; }
// The same theme with its dark and light variants swapped (a high-contrast choice stays high contrast).
inline Mode flipped(Mode m, bool nowDark) {
  if (isHigh(m)) return m == Mode::HighDark ? Mode::HighLight : Mode::HighDark;
  return nowDark ? Mode::Light : Mode::Dark;
}

Mode modeFromSettings(const Settings& s);
void modeToSettings(Mode m, Settings& s);  // also keeps ui.darkTheme in step
Tweaks tweaksFromSettings(const Settings& s);
void tweaksToSettings(const Tweaks& t, Settings& s);
// Control style (J-129): how knobs, faders, buttons, meters and displays are drawn.
ui::ControlStyle controlStyleFromSettings(const Settings& s);
void controlStyleToSettings(ui::ControlStyle c, Settings& s);
// Removes every theme setting (mode stays dark / light as it was).
void resetThemeSettings(Settings& s);

// "#RRGGBB" <-> 0xRRGGBB (Tweaks::kKeep for "" or an invalid text).
std::string colourText(uint32_t rgb);
uint32_t parseColour(const std::string& text);

// What the desktop asks for: macOS appearance, GTK_THEME / GNOME colour scheme.
// Unknown = dark (Gridline's default look). Runs a short query: call on start,
// on changing the setting and when the window regains focus, not per frame.
bool systemPrefersDark();
// K-475 A3: the desktop asks for high contrast (Windows contrast themes, macOS Increase contrast, GNOME
// High contrast; GRIDLINE_HIGH_CONTRAST=0/1 overrides). A short query like systemPrefersDark.
bool systemPrefersHighContrast();
// Resolves the mode and applies palette + tweaks and the control style. The desktop is asked once
// and then only when requerySystem is set (mode chosen, window focused again).
void applyFromSettings(const Settings& s, bool requerySystem = false);

}  // namespace gl::theme
