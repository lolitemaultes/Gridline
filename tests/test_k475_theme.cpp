// Gridline tests: K-475 A3, the high-contrast theme.
//  * high-dark and high-light: every text role at least 7:1 (WCAG AAA) on every surface, every line and
//    state role at least 3:1, step on against step off 3:1, selection never carried by alpha below 0.5;
//  * a focus colour that no other role uses, 3:1 on every surface;
//  * lit role colours (tool glyphs) 3:1 on every surface in high contrast;
//  * the theme setting: "high-dark" / "high-light" round-trip, flipping keeps high contrast, the old
//    values and the empty default read as before; the colour tweaks never reach the high palettes;
//  * the desktop's high-contrast request is offered once, never in automated runs;
//  * Dark and Light: a report of their weakest pairs, not a gate.
//  * A2 colour vision (app/ColourVisionPalette.h): Off changes nothing; "Red and green apart" keeps every state pair
//    (on / error, a meter's safe / hot / over, playing / armed) at least 20 delta E apart as protan and deutan colour
//    vision sees them (core/ColourVision), in Dark and Light; a remapped role keeps its contrast on the panels (3:1, or
//    the stock role's when that is lower) and every other role is untouched. The stock palette, and the red-green one,
//    keep every pair as far apart for tritan colour vision (the guard that stands in for a "Blue and yellow apart"
//    choice: no remap is needed while it holds).
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>
#include "Check.h"
#include "app/ColourVisionPalette.h"
#include "app/MeterScale.h"
#include "app/Theme.h"
#include "app/ThemeSettings.h"
#include "core/A11y.h"
#include "core/ColourVision.h"
#include "core/Settings.h"

using namespace gl;

namespace {

struct Role {
  const char* name;
  ImU32 col;
};

std::vector<Role> surfaces(const theme::Palette& p) {
  return {{"surface950", p.surface950}, {"surface900", p.surface900}, {"surface800", p.surface800},
          {"surface700", p.surface700}, {"surface600", p.surface600}, {"well", p.well},
          {"field", p.field},           {"chrome", p.chrome},         {"popup", theme::popupBg(p)}};
}
std::vector<Role> texts(const theme::Palette& p) { return {{"text", p.text}, {"textDim", p.textDim}, {"textFaint", p.textFaint}}; }
std::vector<Role> marks(const theme::Palette& p) {
  return {{"line", p.line},           {"lineStrong", p.lineStrong}, {"accent", p.accent},       {"hot", p.hot},
          {"focus", p.focus},         {"led", p.led},               {"danger", p.danger},       {"playhead", p.playhead},
          {"meterLow", p.meterLow},   {"meterMid", p.meterMid},     {"meterHigh", p.meterHigh}, {"stepOn", p.stepOn},
          {"knobFill", p.knobFill},   {"solo", p.solo},             {"muteLamp", p.muteLamp},   {"arm", p.arm},
          {"launch", p.launch},       {"monitor", p.monitor},       {"loopStrip", p.loopStrip}, {"gridBar", p.gridBar}};
}

float worst(const std::vector<Role>& fg, const std::vector<Role>& bg, std::string* which) {
  float w = 100;
  for (const Role& f : fg)
    for (const Role& b : bg) {
      const float r = theme::contrastRatio(f.col | IM_COL32_A_MASK, b.col | IM_COL32_A_MASK);
      if (r < w) w = r, *which = std::string(f.name) + " on " + b.name;
    }
  return w;
}

void highPalettes() {
  for (bool dark : {true, false}) {
    const theme::Palette p = theme::makePalette(dark, theme::Tweaks{}, true);
    const char* v = dark ? "high-dark" : "high-light";
    char n[160];
    std::string which;
    expect(p.high && p.dark == dark, (std::string(v) + ": a high palette of the right variant").c_str());
    const float t = worst(texts(p), surfaces(p), &which);
    std::snprintf(n, sizeof n, "%s: every text role 7:1 on every surface (worst %.2f, %s)", v, static_cast<double>(t), which.c_str());
    expect(t >= 7.0f, n);
    const float m = worst(marks(p), surfaces(p), &which);
    std::snprintf(n, sizeof n, "%s: every line and state role 3:1 on every surface (worst %.2f, %s)", v, static_cast<double>(m), which.c_str());
    expect(m >= 3.0f, n);
    std::snprintf(n, sizeof n, "%s: step on against step off 3:1", v);
    expect(theme::contrastRatio(p.stepOn, p.stepOff) >= 3.0f && theme::contrastRatio(p.stepOn, p.stepOffAlt) >= 3.0f, n);
    std::snprintf(n, sizeof n, "%s: selection alpha at least 0.5", v);
    expect(((p.selection >> IM_COL32_A_SHIFT) & 0xFF) >= 127, n);
    bool unique = true;
    for (const Role& r : marks(p))
      if (std::string(r.name) != "focus" && (r.col | IM_COL32_A_MASK) == (p.focus | IM_COL32_A_MASK)) unique = false;
    std::snprintf(n, sizeof n, "%s: the focus colour is used by no other role", v);
    expect(unique, n);
    std::snprintf(n, sizeof n, "%s: popups, fields and keys stay readable (text 7:1 on keyWhite inverse)", v);
    expect(theme::contrastRatio(p.keyWhite, p.keyBlack) >= 7.0f, n);
    // the tweaks never reach a high palette
    theme::Tweaks tw;
    tw.accent = 0x202020, tw.contrast = -1, tw.brightness = 1, tw.hue = 0.5f, tw.saturation = 1;
    const theme::Palette q = theme::makePalette(dark, tw, true);
    std::snprintf(n, sizeof n, "%s: colour tweaks are not applied", v);
    expect(q.accent == p.accent && q.text == p.text && q.surface900 == p.surface900, n);
  }
  // lit roles (tool glyphs) on every surface once high contrast is applied
  for (bool dark : {true, false}) {
    theme::setHighContrastQuiet(true);
    theme::apply(dark);
    const theme::Palette& p = theme::pal();
    std::vector<Role> lits;
    for (uint32_t c : {theme::role::kDraw, theme::role::kPaint, theme::role::kDelete, theme::role::kMute, theme::role::kSlip,
                       theme::role::kSlice, theme::role::kSelect, theme::role::kPlay, theme::role::kSnap, theme::role::kStamp,
                       theme::role::kLoop, theme::role::kGraph, theme::role::kMenu, theme::role::kWarp})
      lits.push_back({"tool", theme::litRole(c)});
    std::string which;
    const float w = worst(lits, {{"surface600", p.surface600}, {"surface900", p.surface900}, {"chrome", p.chrome}}, &which);
    char n[160];
    std::snprintf(n, sizeof n, "%s: lit tool colours 3:1 on the faces (worst %.2f)", dark ? "high-dark" : "high-light", static_cast<double>(w));
    expect(w >= 3.0f && p.high, n);
  }
  theme::setHighContrastQuiet(false);
  theme::apply(true);
  expect(!theme::pal().high, "Dark: not high");
  for (bool dark : {true, false}) {  // Dark and Light: the focus outline reads 3:1 on every face (the accent is unchanged)
    const theme::Palette p = theme::makePalette(dark, theme::Tweaks{});
    const theme::Palette stock = theme::makePalette(dark, theme::Tweaks{}, false);
    std::string which;
    const float f = worst({{"focus", p.focus}}, {{"field", p.field}, {"well", p.well}, {"surface950", p.surface950}, {"surface900", p.surface900},
                                                  {"surface800", p.surface800}, {"surface700", p.surface700}, {"surface600", p.surface600}}, &which);
    char n[160];
    std::snprintf(n, sizeof n, "%s: the focus outline reads 3:1 on every face (worst %.2f, %s)", dark ? "Dark" : "Light", static_cast<double>(f), which.c_str());
    expect(f >= 3.0f && p.accent == stock.accent, n);
  }
}

// The contrast table for the handoff note (K-475 A3): text, lit glyphs and LEDs against their fields and faces in
// each theme, with the WCAG target each one is held to (text 4.5:1, glyphs and lamps 3:1; high contrast text 7:1).
void table() {
  struct T {
    const char* name;
    bool dark, high;
  };
  for (const T& t : {T{"Dark", true, false}, T{"Light", false, false}, T{"High contrast, dark", true, true}, T{"High contrast, light", false, true}}) {
    theme::setHighContrastQuiet(t.high);
    theme::apply(t.dark);
    const theme::Palette& p = theme::pal();
    const std::vector<Role> fg = {{"text", p.text}, {"textDim", p.textDim}, {"textFaint", p.textFaint},
                                  {"lit glyph (hot)", theme::lit(p.hot)}, {"LED", theme::lit(p.led)}, {"focus", p.focus}};
    const std::vector<Role> bg = {{"field", p.field}, {"surface900", p.surface900}, {"surface800", p.surface800}, {"well", p.well}};
    std::printf("# table %s | role | field | surface900 | surface800 | well\n", t.name);
    for (const Role& f : fg) {
      std::printf("# table %s | %s", t.name, f.name);
      for (const Role& b : bg) std::printf(" | %.2f", static_cast<double>(theme::contrastRatio(f.col | IM_COL32_A_MASK, b.col | IM_COL32_A_MASK)));
      std::printf("\n");
    }
  }
  theme::setHighContrastQuiet(false);
  theme::apply(true);
}

// K-477 H2 review: the chord-tone rows. The wash is decoration (reported); the mark at each chord's left edge is
// held to 3:1 on every row background, in all four themes.
void chordTones() {
  struct T {
    const char* name;
    bool dark, high;
  };
  for (const T& t : {T{"Dark", true, false}, T{"Light", false, false}, T{"High contrast, dark", true, true}, T{"High contrast, light", false, true}}) {
    const theme::Palette p = theme::makePalette(t.dark, theme::Tweaks{}, t.high);
    ImU32 faces[3] = {};
    const ImU32 mark = theme::chordToneMark(p, faces);
    float worstMark = 100;
    for (ImU32 f : faces) worstMark = std::min(worstMark, theme::contrastRatio(mark | IM_COL32_A_MASK, f));
    char n[160];
    std::snprintf(n, sizeof n, "%s: the chord-tone mark reads 3:1 on every row background (worst %.2f)", t.name, static_cast<double>(worstMark));
    expect(worstMark >= 3.0f, n);
    std::printf("# table %s | chord-tone wash (decoration) | %.2f | root %.2f | mark | %.2f\n", t.name,
                static_cast<double>(theme::contrastRatio(theme::chordToneWash(p, false), faces[0])),
                static_cast<double>(theme::contrastRatio(theme::chordToneWash(p, true), faces[0])), static_cast<double>(worstMark));
  }
}

void report() {
  for (bool dark : {true, false}) {
    const theme::Palette p = theme::makePalette(dark, theme::Tweaks{});
    std::string a, b;
    const float t = worst(texts(p), surfaces(p), &a), m = worst(marks(p), surfaces(p), &b);
    std::printf("# report %s: weakest text %.2f (%s), weakest mark %.2f (%s)\n", dark ? "Dark" : "Light", static_cast<double>(t),
                a.c_str(), static_cast<double>(m), b.c_str());
  }
}

void modes() {
  Settings s;
  using M = theme::Mode;
  for (M m : {M::Dark, M::Light, M::System, M::HighDark, M::HighLight}) {
    theme::modeToSettings(m, s);
    expect(theme::modeFromSettings(s) == m, ("mode round-trip: " + s.getString("theme.mode")).c_str());
  }
  theme::modeToSettings(M::HighDark, s);
  expect(s.getString("theme.mode") == "high-dark" && s.getBool("ui.darkTheme"), "high-dark is stored by name, dark in ui.darkTheme");
  theme::modeToSettings(M::HighLight, s);
  expect(s.getString("theme.mode") == "high-light" && !s.getBool("ui.darkTheme"), "high-light is stored by name, light in ui.darkTheme");
  expect(theme::flipped(M::HighDark, true) == M::HighLight && theme::flipped(M::HighLight, false) == M::HighDark,
         "flipping a high-contrast theme keeps it high contrast");
  expect(theme::flipped(M::Dark, true) == M::Light && theme::flipped(M::Light, false) == M::Dark && theme::flipped(M::System, true) == M::Light,
         "flipping Dark and Light as before");
  Settings d;
  expect(d.getString("theme.mode").empty() && theme::modeFromSettings(d) == M::Dark, "default: Dark, as before (no high contrast)");
  expect(!theme::isHigh(M::Dark) && !theme::isHigh(M::System) && theme::isHigh(M::HighLight), "isHigh");
}

void offer() {
  expect(a11y::shouldOfferHighContrast(true, false, false, false), "offer: the system asks, never offered, not high yet");
  expect(!a11y::shouldOfferHighContrast(false, false, false, false), "offer: not when the system does not ask");
  expect(!a11y::shouldOfferHighContrast(true, true, false, false), "offer: not when the theme is already high contrast");
  expect(!a11y::shouldOfferHighContrast(true, false, true, false), "offer: once only");
  expect(!a11y::shouldOfferHighContrast(true, false, false, true), "offer: never in automated runs");
  Settings s;
  expect(!s.getBool("a11y.highContrastOffered"), "offer: a11y.highContrastOffered defaults to false");
}

// A3b: the Master meter's dB scale. The tick ends 3 px before its label (it touched it: "+6" read as "-6"), and a
// level above 0 dB carries its sign.
void meterScale() {
  const meterscale::Geometry g = meterscale::geometry(100.0f);
  expect(g.tickX1 > g.tickX0 && g.tickX0 > 100.0f, "A3b: the tick sits right of the meter");
  expect(g.labelX - g.tickX1 >= 3.0f, "A3b: 3 px between a tick and its label at 100%");
  const meterscale::Geometry g2 = meterscale::geometry(100.0f, 2.0f);
  expect(g2.labelX - g2.tickX1 >= 6.0f, "A3b: the gap scales (6 px at 200%)");
  char b[16];
  meterscale::label(b, sizeof b, 6);
  expect(std::string(b) == "+6", "A3b: +6 dB is labelled \"+6\"");
  meterscale::label(b, sizeof b, 0);
  expect(std::string(b) == "0", "A3b: 0 dB is \"0\"");
  meterscale::label(b, sizeof b, -12);
  expect(std::string(b) == "-12", "A3b: -12 dB is \"-12\"");
}

}  // namespace

void colourVision() {
  struct Pair {
    const char* name;
    ImU32 theme::Palette::*a;
    ImU32 theme::Palette::*b;
  };
  const Pair pairs[] = {
      {"on / error (led, danger)", &theme::Palette::led, &theme::Palette::danger},
      {"meter safe / over (meterLow, meterHigh)", &theme::Palette::meterLow, &theme::Palette::meterHigh},
      {"meter safe / hot (meterLow, meterMid)", &theme::Palette::meterLow, &theme::Palette::meterMid},
      {"meter hot / over (meterMid, meterHigh)", &theme::Palette::meterMid, &theme::Palette::meterHigh},
      {"playing / armed (launch, arm)", &theme::Palette::launch, &theme::Palette::arm},
  };
  ImU32 theme::Palette::*const stateRoles[] = {&theme::Palette::led, &theme::Palette::danger, &theme::Palette::meterLow,
                                               &theme::Palette::meterMid, &theme::Palette::meterHigh, &theme::Palette::launch,
                                               &theme::Palette::arm};
  using cvision::Mode;
  using cvd::Kind;
  for (bool dark : {true, false}) {
    const theme::Palette base = theme::makePalette(dark, theme::Tweaks{});
    const char* th = dark ? "Dark" : "Light";
    {
      theme::Palette off = base;
      cvision::apply(off, Mode::Off, dark);
      expect(std::memcmp(&off, &base, sizeof base) == 0, (std::string("A2: Off changes nothing (") + th + ")").c_str());
    }
    for (const theme::Palette* pal : {&base, static_cast<const theme::Palette*>(nullptr)}) {  // tritan guard: stock, then red-green
      theme::Palette p = base;
      if (!pal) cvision::apply(p, Mode::RedGreen, dark);
      for (const Pair& pr : pairs) {
        const float now = cvd::deltaEFor(cvd::fromU32(p.*pr.a), cvd::fromU32(p.*pr.b), Kind::Tritan);
        expect(now >= 20.0f, (std::string("A2: ") + (pal ? "the stock palette" : "Red and green apart") + " (" + th + "): " + pr.name +
                              " apart for tritan (" + std::to_string(now) + "; no blue-yellow remap needed while this holds)").c_str());
      }
    }
    for (Mode m : {Mode::RedGreen}) {
      theme::Palette p = base;
      cvision::apply(p, m, dark);
      const std::vector<Kind> kinds{Kind::Protan, Kind::Deutan};
      const char* mn = "Red and green apart";
      for (const Pair& pr : pairs)
        for (Kind k : kinds) {
          const float stock = cvd::deltaEFor(cvd::fromU32(base.*pr.a), cvd::fromU32(base.*pr.b), k);
          const float now = cvd::deltaEFor(cvd::fromU32(p.*pr.a), cvd::fromU32(p.*pr.b), k);
          expect(now >= 20.0f, (std::string("A2: ") + mn + " (" + th + "): " + pr.name + " apart for " + cvd::kindName(k) + " (" +
                                std::to_string(stock) + " stock, " + std::to_string(now) + " now)").c_str());
        }
      for (ImU32 theme::Palette::*role : stateRoles) {
        const float stock = theme::contrastRatio(base.*role | IM_COL32_A_MASK, base.surface900 | IM_COL32_A_MASK);
        const float now = theme::contrastRatio(p.*role | IM_COL32_A_MASK, p.surface900 | IM_COL32_A_MASK);
        expect(now >= std::min(3.0f, stock) - 0.01f, (std::string("A2: ") + mn + " (" + th + "): a remapped role keeps its contrast on the panel (" +
                                                       std::to_string(stock) + " stock, " + std::to_string(now) + " now)").c_str());
      }
      theme::Palette rest = p;  // every other role untouched: put the state roles back and compare the whole palette
      for (ImU32 theme::Palette::*role : stateRoles) rest.*role = base.*role;
      expect(std::memcmp(&rest, &base, sizeof base) == 0, (std::string("A2: ") + mn + " (" + th + ") changes only the state roles").c_str());
    }
  }
}

// A settings file that names the dropped "Blue and yellow apart" choice loads whole and quietly, and shows the stock palette.
static void droppedChoice() {
  const std::filesystem::path f = std::filesystem::temp_directory_path() / ("k475_dropped_choice_" + std::to_string(std::random_device{}()) + ".json");
  for (const char* saved : {"\"blueYellow\"", "\"Blue and yellow apart\"", "2"}) {
    { std::ofstream(f) << "{\"version\": 1, \"values\": {\"a11y.colourVision\": " << saved << ", \"theme.mode\": \"light\"}}"; }
    Settings s;
    std::string err;
    const std::string n = std::string("dropped palette choice ") + saved;
    expect(s.load(f.string(), &err) && err.empty() && !s.damaged() && !s.newer() && s.damagedCopy().empty(), (n + ": the file loads with no message").c_str());
    expect(s.getString("theme.mode") == "light", (n + ": the other settings are kept").c_str());
    const Json* v = s.value("a11y.colourVision");
    const cvision::Mode m = cvision::modeFromName(v && v->is(Json::Type::String) ? v->str : std::string());
    expect(m == cvision::Mode::Off, (n + ": reads as Off").c_str());
    for (const bool dark : {true, false}) {
      theme::Palette p = theme::makePalette(dark, theme::Tweaks{});
      const theme::Palette stock = p;
      cvision::apply(p, m, dark);
      expect(std::memcmp(&p, &stock, sizeof p) == 0, (n + (dark ? ": stock palette (Dark)" : ": stock palette (Light)")).c_str());
    }
  }
  expect(cvision::modeFromName("redGreen") == cvision::Mode::RedGreen, "the palette choice that is offered is read by its name");
  std::error_code ec;
  std::filesystem::remove(f, ec);
}

int main() {
  colourVision();
  droppedChoice();
  meterScale();
  offer();
  highPalettes();
  report();
  table();
  chordTones();
  modes();
  return finish();
}
