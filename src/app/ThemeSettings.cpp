// Gridline - theme choice in the settings (see ThemeSettings.h).
#include "ThemeSettings.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "../core/Settings.h"

#if defined(_WIN32)
#include <windows.h>
#endif

namespace gl::theme {

namespace {
#if !defined(_WIN32)
// Output of a short shell query, lower case ("" when it fails).
std::string query(const char* cmd) {
  std::string out;
  if (FILE* f = popen(cmd, "r")) {
    char buf[256];
    while (std::fgets(buf, sizeof buf, f)) out += buf;
    pclose(f);
  }
  for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}
#endif
[[maybe_unused]] bool has(const std::string& s, const char* needle) { return s.find(needle) != std::string::npos; }
}  // namespace

std::string colourText(uint32_t rgb) {
  if (rgb == Tweaks::kKeep) return {};
  char b[16];
  std::snprintf(b, sizeof b, "#%06X", rgb & 0xFFFFFFu);
  return b;
}

uint32_t parseColour(const std::string& text) {
  std::string t = text;
  if (!t.empty() && t[0] == '#') t = t.substr(1);
  if (t.size() != 6) return Tweaks::kKeep;
  for (char c : t)
    if (!std::isxdigit(static_cast<unsigned char>(c))) return Tweaks::kKeep;
  return static_cast<uint32_t>(std::strtoul(t.c_str(), nullptr, 16));
}

Mode modeFromSettings(const Settings& s) {
  const std::string m = s.getString("theme.mode");
  if (m == "system") return Mode::System;
  if (m == "light") return Mode::Light;
  if (m == "dark") return Mode::Dark;
  if (m == "high-dark") return Mode::HighDark;  // K-475 A3
  if (m == "high-light") return Mode::HighLight;
  return s.getBool("ui.darkTheme") ? Mode::Dark : Mode::Light;
}

void modeToSettings(Mode m, Settings& s) {
  s.set("theme.mode", m == Mode::System      ? "system"
                      : m == Mode::Light     ? "light"
                      : m == Mode::HighDark  ? "high-dark"
                      : m == Mode::HighLight ? "high-light"
                                             : "dark");
  if (m != Mode::System) s.set("ui.darkTheme", m == Mode::Dark || m == Mode::HighDark);
}

Tweaks tweaksFromSettings(const Settings& s) {
  auto unit = [](double v) { return std::isfinite(v) ? static_cast<float>(std::clamp(v, -1.0, 1.0)) : 0.0f; };
  Tweaks t;
  t.accent = parseColour(s.getString("theme.accent"));
  t.hot = parseColour(s.getString("theme.hot"));
  t.led = parseColour(s.getString("theme.led"));
  t.playhead = parseColour(s.getString("theme.playhead"));
  t.contrast = unit(s.getNumber("theme.contrast"));
  t.brightness = unit(s.getNumber("theme.brightness"));
  t.whiteText = s.getBool("theme.whiteText");
  t.hue = unit(s.getNumber("theme.hue"));  // K-104
  t.saturation = unit(s.getNumber("theme.saturation"));
  t.stepEven = parseColour(s.getString("theme.stepEven"));
  t.stepOdd = parseColour(s.getString("theme.stepOdd"));
  return t;
}

void tweaksToSettings(const Tweaks& t, Settings& s) {
  s.set("theme.accent", colourText(t.accent));
  s.set("theme.hot", colourText(t.hot));
  s.set("theme.led", colourText(t.led));
  s.set("theme.playhead", colourText(t.playhead));
  s.set("theme.contrast", static_cast<double>(t.contrast));
  s.set("theme.brightness", static_cast<double>(t.brightness));
  s.set("theme.whiteText", t.whiteText);
  s.set("theme.hue", static_cast<double>(t.hue));  // K-104
  s.set("theme.saturation", static_cast<double>(t.saturation));
  s.set("theme.stepEven", colourText(t.stepEven));
  s.set("theme.stepOdd", colourText(t.stepOdd));
}

ui::ControlStyle controlStyleFromSettings(const Settings& s) { return ui::controlStyleFromText(s.getString("theme.controls")); }

void controlStyleToSettings(ui::ControlStyle c, Settings& s) { s.set("theme.controls", ui::controlStyleName(c)); }

void resetThemeSettings(Settings& s) { tweaksToSettings(Tweaks{}, s); }

bool systemPrefersHighContrast() {
  if (const char* e = std::getenv("GRIDLINE_HIGH_CONTRAST"); e && *e) return e[0] == '1' || e[0] == 'y' || e[0] == 't';
#if defined(_WIN32)
  // Settings > Accessibility > Contrast themes.
  HIGHCONTRASTW hc{};
  hc.cbSize = sizeof hc;
  return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
#elif defined(__APPLE__)
  // System Settings > Accessibility > Display > Increase contrast.
  return has(query("defaults read com.apple.universalaccess increaseContrast 2>/dev/null"), "1");
#else
  // GNOME Settings > Accessibility > High contrast.
  return has(query("gsettings get org.gnome.desktop.a11y.interface high-contrast 2>/dev/null"), "true");
#endif
}

bool systemPrefersDark() {
#if defined(_WIN32)
  // Settings > Personalisation > Colours > "Choose your app mode" (absent before Windows 10 1809: light).
  DWORD light = 1, size = sizeof light;
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
                   RRF_RT_REG_DWORD, nullptr, &light, &size) != ERROR_SUCCESS)
    return false;
  return light == 0;
#elif defined(__APPLE__)
  // Light mode has no AppleInterfaceStyle key at all.
  return has(query("defaults read -g AppleInterfaceStyle 2>/dev/null"), "dark");
#else
  if (const char* g = std::getenv("GTK_THEME"); g && *g) {
    std::string t = g;
    for (auto& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (has(t, "dark")) return true;
    if (has(t, "light")) return false;
  }
  // K-395: Freedesktop XDG Desktop Portal (Hyprland, Sway, KDE, GNOME): 1 = prefer-dark, 2 = prefer-light, 0 = none.
  const std::string portal = query(
      "gdbus call --session --timeout 1 --dest org.freedesktop.portal.Desktop --object-path /org/freedesktop/portal/desktop "
      "--method org.freedesktop.portal.Settings.Read org.freedesktop.appearance color-scheme 2>/dev/null");
  if (has(portal, "uint32 1")) return true;
  if (has(portal, "uint32 2")) return false;
  const std::string scheme = query("gsettings get org.gnome.desktop.interface color-scheme 2>/dev/null");
  if (has(scheme, "prefer-dark")) return true;
  if (has(scheme, "prefer-light")) return false;
  const std::string gtk = query("gsettings get org.gnome.desktop.interface gtk-theme 2>/dev/null");
  return gtk.empty() || has(gtk, "dark");
#endif
}

void applyFromSettings(const Settings& s, bool requerySystem) {
  static int systemDark = -1;  // cached desktop answer (-1 = not asked yet)
  const Mode m = modeFromSettings(s);
  if (m == Mode::System && (requerySystem || systemDark < 0)) systemDark = systemPrefersDark() ? 1 : 0;
  const bool dark = m == Mode::System ? systemDark != 0 : m == Mode::Dark || m == Mode::HighDark;
  const Tweaks t = tweaksFromSettings(s);
  setHighContrastQuiet(isHigh(m));  // K-475 A3: applied once, below, with the mode and tweaks
  ui::setControlStyle(controlStyleFromSettings(s));  // before the colours: the buttons' line depends on it (K-628)
  applyWithTweaks(dark, t);
}

}  // namespace gl::theme
