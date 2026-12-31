// Gridline - GSF G2 (K-530): the plugin family theme roles. The C++ table (Theme.cpp familyRole), the wordmark
// generator's table (tools/wordmarks/plugins.py FAMILIES) and every built-in plugin's tile agree: each family has the
// colour of the tool role it names; each plugin listed in the generator's table is, by its embedded wordmark, of the
// family listed there (theme::familyOf); the accent is the role on dark faces and the standard deepening on light.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <regex>
#include <sstream>
#include <string>
#include "Check.h"
#include "../third_party/imgui/imgui.h"
#include "app/Theme.h"
#include "app/ThemeFamily.h"

using namespace gl;

namespace {
std::string readFile(const char* p) {
  std::ifstream f(p);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}
void expectS(bool ok, const std::string& name) { expect(ok, name.c_str()); }
}  // namespace

int main() {
  ImGui::CreateContext();
  // 1. the C++ table: ids unique, each colour its role's, colour -> family round trip
  const std::map<std::string, uint32_t> roles = {{"kStamp", theme::role::kStamp}, {"kSlice", theme::role::kSlice}, {"kGraph", theme::role::kGraph},
                                                 {"kMenu", theme::role::kMenu},   {"kMute", theme::role::kMute},   {"kSnap", theme::role::kSnap},
                                                 {"kPlay", theme::role::kPlay}};
  for (int i = 1; i < theme::kFamilies; ++i) {
    const theme::Family f = static_cast<theme::Family>(i);
    const theme::FamilyRole& r = theme::familyRole(f);
    expectS(r.family == f, std::string("row ") + std::to_string(i) + " is its family");
    const auto it = roles.find(r.role);
    expectS(it != roles.end() && it->second == r.rrggbb, std::string(r.id) + ": its colour is its tool role's (" + r.role + ")");
    expectS(theme::familyFromColour(r.rrggbb) == f, std::string(r.id) + ": its colour names it");
  }
  expect(theme::familyFromColour(0x123456) == theme::Family::None, "a colour of no family names none");
  expect(std::string(theme::familyRole(theme::Family::Tone).id) == "tone" && theme::familyRole(theme::Family::Tone).rrggbb == 0xFF53A9,
         "Tone is the pink tile (Furrow's family)");

  // 2. the generator's table: the same ids, colours and roles
  const std::string py = readFile("tools/wordmarks/plugins.py");
  expect(!py.empty(), "tools/wordmarks/plugins.py is read (run from the source dir)");
  const std::regex famRow(R"('(\w+)': \('(k\w+)', 0x([0-9A-Fa-f]{6}), ')");
  int pyFamilies = 0;
  const size_t famStart = py.find("FAMILIES = {"), famEnd = py.find("}", famStart);
  const std::string famBlock = famStart == std::string::npos ? std::string() : py.substr(famStart, famEnd - famStart);
  for (auto m = std::sregex_iterator(famBlock.begin(), famBlock.end(), famRow); m != std::sregex_iterator(); ++m) {
    ++pyFamilies;
    const std::string id = (*m)[1], role = (*m)[2];
    const uint32_t col = static_cast<uint32_t>(std::stoul((*m)[3], nullptr, 16));
    const theme::Family f = theme::familyFromColour(col);
    expectS(f != theme::Family::None && id == theme::familyRole(f).id && role == theme::familyRole(f).role,
           "generator family " + id + " (" + role + ") matches the theme's");
  }
  expectS(pyFamilies == theme::kFamilies - 1, "the generator has the theme's seven families (" + std::to_string(pyFamilies) + ")");

  // 3. every plugin row of the generator: its embedded wordmark reads as its family
  const std::regex plugRow(R"('(gl\.\w+)': \('(\w+)', ')");
  const size_t pStart = py.find("\nP = {"), pEnd = py.find("\n}", pStart);
  const std::string pBlock = pStart == std::string::npos ? std::string() : py.substr(pStart, pEnd - pStart);
  int plugins = 0, wrong = 0;
  for (auto m = std::sregex_iterator(pBlock.begin(), pBlock.end(), plugRow); m != std::sregex_iterator(); ++m) {
    ++plugins;
    const std::string type = (*m)[1], fam = (*m)[2];
    const theme::Family got = theme::familyOf(type);
    if (fam != theme::familyRole(got).id) {
      ++wrong;
      std::printf("  %s: table says %s, its wordmark reads %s\n", type.c_str(), fam.c_str(), theme::familyRole(got).id);
    }
  }
  expectS(plugins >= 150, "the generator's plugin table is read (" + std::to_string(plugins) + " rows)");
  expectS(wrong == 0, "every listed plugin's wordmark is of its family (" + std::to_string(wrong) + " not)");
  expect(theme::familyOf("gl.eq") == theme::Family::Tone && theme::familyOf("gl.comp") == theme::Family::Dynamics &&
             theme::familyOf("gl.synth") == theme::Family::Synth,
         "EQ is Tone, Compressor Dynamics, the subtractive synth Synth");
  // K-598: the Gridline Suite Mini takes the same families (it had colours of its own)
  const std::regex miniRow(R"('(gl\.mini\w+)': \('[^']*', '(\w+)', ')");
  int minis = 0, noFamily = 0;
  for (auto m = std::sregex_iterator(py.begin(), py.end(), miniRow); m != std::sregex_iterator(); ++m) ++minis, noFamily += theme::familyOf((*m)[1]) == theme::Family::None;
  expectS(minis >= 35 && noFamily == 0, "every Suite Mini plugin is of one of the seven families (" + std::to_string(minis) + " plugins, " + std::to_string(noFamily) + " not)");
  expect(theme::familyOf("gl.minipress") == theme::Family::Dynamics && theme::familyOf("gl.minibands") == theme::Family::Tone &&
             theme::familyOf("gl.miniecho") == theme::Family::Space,
         "Suite Mini: Press is Dynamics, Bands Tone, Echo Space");
  expect(theme::familyOf("gl.no-such-plugin") == theme::Family::None, "a type with no wordmark has no family");

  // 4. the accent: the role on dark faces, the standard deepening (lit) on light ones, alpha kept
  theme::pushPalette(theme::makePalette(true, theme::Tweaks{}));
  expect(theme::familyAccent(theme::Family::Tone) == theme::rgb(0xFF53A9), "dark: the Tone accent is its role");
  expect(theme::familyAccent(std::string("gl.eq")) == theme::familyAccent(theme::Family::Tone), "dark: by type as by family");
  theme::popPalette();
  theme::pushPalette(theme::makePalette(false, theme::Tweaks{}));
  expect(theme::familyAccent(theme::Family::Tone) == theme::lit(theme::rgb(0xFF53A9)) &&
             theme::familyAccent(theme::Family::Tone) != theme::rgb(0xFF53A9),
         "light: the Tone accent is deepened (lit)");
  expect(((theme::familyAccent(theme::Family::Space, 0.5f) >> IM_COL32_A_SHIFT) & 0xFF) == 128, "the alpha asked for is kept");
  expect(theme::familyAccent(theme::Family::None) == theme::pal().hot, "no family: the palette's hot accent");
  theme::popPalette();

  // 5. K-598: the second colour of each family, in Dark and Light
  for (const bool dark : {true, false}) {
    theme::pushPalette(theme::makePalette(dark, theme::Tweaks{}));
    const theme::Palette& p = theme::pal();
    const ImU32 faces[] = {p.well, p.field, p.surface950, p.surface900, p.surface800, p.surface700};
    for (int i = 1; i < theme::kFamilies; ++i) {
      const theme::Family f = static_cast<theme::Family>(i);
      const ImU32 a = theme::familyAccent(f), b = theme::familyPartner(f);
      float onA = 99, onB = 99;
      for (ImU32 c : faces) onA = std::min(onA, theme::contrastRatio(a, c | IM_COL32_A_MASK)), onB = std::min(onB, theme::contrastRatio(b, c | IM_COL32_A_MASK));
      const float step = theme::contrastRatio(a, b);
      float ha, sa, va, hb, sb, vb;
      const ImVec4 ca = theme::vec(a), cb = theme::vec(b);
      ImGui::ColorConvertRGBtoHSV(ca.x, ca.y, ca.z, ha, sa, va);
      ImGui::ColorConvertRGBtoHSV(cb.x, cb.y, cb.z, hb, sb, vb);
      const float turn = std::fabs(ha - hb), hue = 360.0f * std::min(turn, 1.0f - turn);
      const std::string name = std::string(dark ? "dark " : "light ") + theme::familyRole(f).id;
      std::printf("# %s: accent %02X%02X%02X %.1f, partner %02X%02X%02X %.1f on the worst face; %.2f apart, %.0f degrees\n", name.c_str(), a & 0xFF, (a >> 8) & 0xFF,
                  (a >> 16) & 0xFF, static_cast<double>(onA), b & 0xFF, (b >> 8) & 0xFF, (b >> 16) & 0xFF, static_cast<double>(onB), static_cast<double>(step), static_cast<double>(hue));
      expectS(onB >= 3.0f, name + ": the second colour is 3:1 on every field and card");
      expectS(step >= 1.35f, name + ": it is a step lighter or darker than the accent");
      expectS(hue >= 60.0f && sb >= 0.25f, name + ": it is another hue");
    }
    expect(((theme::familyPartner(theme::Family::Space, 0.5f) >> IM_COL32_A_SHIFT) & 0xFF) == 128, "the second colour keeps the alpha asked for");
    theme::popPalette();
  }
  ImGui::DestroyContext();
  return finish();
}
