// Gridline: the "hb2" dev check (--dev-input "<frame> hb2 dump"): what the B2 plugin header drew this frame for
// every open plugin of the song, for the header tests (tests/hb2_g4_app.cmake). One line per target:
//   hb2 <type> fold <n> strip <0|1> ownband <0|1> items <name x0 y0 x1 y1> ...
// `ownband` is 1 when the editor drew its own title band with its switches this frame (an editor converted to
// the header draws it only alone, as a device chain card).
#include <cstdio>
#include <string>
#include <vector>
#include "../../app/App.h"
#include "../synths/hdr_parts.h"
#include "modulation.h"

namespace gl::packs::modulation {

namespace {
void dumpTarget(App& a, const PluginTarget& t) {
  if (!pui::headerDrawn(t)) return;
  const PluginState* st = t.state(a.doc.song());
  const pui::HeaderLayout* L = pui::headerLayout(t);
  if (!st || !L) return;
  const auto& bands = hdr::ownBandFrames();
  const auto it = bands.find(st->type);
  const bool own = it != bands.end() && it->second == ImGui::GetFrameCount();
  std::printf("hb2 %s fold %d strip %d ownband %d row %.0f %.0f items", st->type.c_str(), L->fold, L->strip ? 1 : 0, own ? 1 : 0,
              static_cast<double>(L->rowY0), static_cast<double>(L->rowY1));
  for (const auto& [name, r] : L->items)
    std::printf(" %s %.0f %.0f %.0f %.0f", name.c_str(), static_cast<double>(r.x), static_cast<double>(r.y), static_cast<double>(r.z),
                static_cast<double>(r.w));
  std::printf("\n");
}
}  // namespace

bool hb2DevCommand(App& a, const std::string& cmd, const std::vector<std::string>& args) {
  if (cmd != "hb2") return false;
  if (!args.empty() && args[0] == "dump") {
    const Song& s = a.doc.song();
    for (const auto& c : s.channels) dumpTarget(a, PluginTarget{c.id, -1});
    for (const auto& m : s.mixer)
      for (int k = 0; k < static_cast<int>(m.slots.size()); ++k) dumpTarget(a, PluginTarget{m.id, k});
    std::printf("hb2 end\n");
    std::fflush(stdout);
  }
  return true;
}

}  // namespace gl::packs::modulation
