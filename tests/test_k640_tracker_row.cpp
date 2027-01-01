// Gridline - K-640: the current row of the Tracker's lists stands clear of its well in Light too (it was 1.03:1, all but
// the well's own grey), its text stays readable, and Dark keeps its row. Every list takes the row from TrackerRow.h.
#include <cstdio>
#include <fstream>
#include <string>
#include "Check.h"
#include "../third_party/imgui/imgui.h"
#include "app/Theme.h"
#include "app/TrackerRow.h"

using namespace gl;

namespace {
ImU32 over(ImU32 top, ImU32 base) {
  const float a = static_cast<float>((top >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
  ImU32 out = IM_COL32_A_MASK;
  for (int s : {IM_COL32_R_SHIFT, IM_COL32_G_SHIFT, IM_COL32_B_SHIFT}) {
    const float v = static_cast<float>((top >> s) & 0xFF) * a + static_cast<float>((base >> s) & 0xFF) * (1.0f - a);
    out |= static_cast<ImU32>(v + 0.5f) << s;
  }
  return out;
}
void check(const char* name) {
  const theme::Palette& p = theme::pal();
  const ImU32 row = over(trackerview::rowSelected(p), p.surface950);
  char b[160];
  const auto line = [&](const char* what, float have, float need) {
    std::snprintf(b, sizeof b, "%s: %s %.2f:1 (needs %.2f)", name, what, static_cast<double>(have), static_cast<double>(need));
    expect(have >= need, b);
  };
  line("the current row against its well", theme::contrastRatio(row, p.surface950), 1.2f);
  const float need = p.dark ? 3.0f : 4.5f;  // Dark's row is a raised grey, unchanged here: gsf_g2b_contrast's rule for those
  line("text on it", theme::contrastRatio(p.text, row), need);
  line("dim text on it", theme::contrastRatio(p.textDim, row), need);
}
int count(const std::string& path, const std::string& what) {
  std::ifstream f(path);
  int n = f ? 0 : -1;
  for (std::string l; std::getline(f, l);)
    if (l.find(what) != std::string::npos) ++n;
  return n;
}
}  // namespace

int main(int argc, char** argv) {
  ImGui::CreateContext();
  for (const bool dark : {true, false}) {
    theme::apply(dark);
    check(dark ? "Dark" : "Light");
  }
  theme::apply(true);
  expect(trackerview::rowSelected(theme::pal()) == theme::withAlpha(theme::pal().surface600, 0.95f), "Dark keeps its row");
  if (argc > 1) {
    const std::string src = std::string(argv[1]) + "/src/app/";
    for (const char* f : {"Browser.cpp", "FileDialogUi.cpp", "CollabUiTracker.inc", "TrackerFrame.cpp", "TrackerPages.cpp", "StageRoomsUi.cpp"}) {
      const int n = count(src + f, "surface600, 0.95f") + count(src + f, "surface600, 0.9f") + count(src + f, "surface600, 0.7") + count(src + f, "surface600, i == ");
      expect(n == 0, (std::string(f) + ": no list paints its own current row (" + std::to_string(n) + ")").c_str());
    }
  }
  ImGui::DestroyContext();
  return finish();
}
