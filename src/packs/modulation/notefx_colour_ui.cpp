// Gridline — "modulation" pack: Colour Router editor (gl.colormap), round 22 option B "Routing matrix", 600 x 604.
//   Target channels: the eight channels the outputs T1..T8 play on, with Group by in the card's header.
//   Groups to outputs: one row per group (as the engine groups notes: ColourRouter::process: note colour & 15,
//          velocity x 16, pitch class, octave) and one column per output (here, T1..T8, mute). Click a cell to
//          send that group there, drag down a column to send several (one undo step per stroke), the wheel on a
//          row steps its output, a double-click puts the row back here, right-click opens the row's menu.
#include <algorithm>
#include <cmath>
#include "modulation_ui.h"
#include "notefx_ui.h"

namespace gl::packs::modulation {

namespace {

constexpr float kH = 604.0f;
constexpr const char* kType = "gl.colormap";
constexpr int kOuts = 10;  // here, T1..T8, mute

std::string groupName(int src, int g) {
  switch (src) {
    case CsVelocity: return nfx::fmt("%.0f", g * 100.0 / 16.0) + nfx::fmt("-%.0f%%", (g + 1) * 100.0 / 16.0);
    case CsPitchClass: return g < 12 ? std::string(nfx::noteNameOf(g)) : std::string(i18n::tr("(unused)"));
    case CsOctave: return g <= 10 ? nfx::fmt(i18n::tr("Octave %.0f"), g - 1.0) : std::string(i18n::tr("(unused)"));
    default: return nfx::fmt(i18n::tr("Group %.0f"), g + 1.0);
  }
}

}  // namespace

void colourEditorB(EditTarget& e) {
  if (!e.st) return;
  App& a = *e.a;
  const PluginTarget t = nfx::target(e);
  const int src = std::clamp(e.ip(CmSource), 0, 3);
  const std::vector<ObjectId> targets = noteFxTargets(e.st->data);
  bool used[kOuts] = {};
  used[0] = used[9] = true;
  std::string outName[kOuts];
  outName[0] = i18n::tr("This channel");
  outName[9] = i18n::tr("Mute");
  for (int i = 1; i <= 8; ++i) {
    const ObjectId id = static_cast<size_t>(i - 1) < targets.size() ? targets[static_cast<size_t>(i - 1)] : kNoId;
    const Channel* c = id != kNoId && id != e.owner ? a.doc.song().channel(id) : nullptr;
    used[i] = c != nullptr;
    outName[i] = c ? c->name : nfx::fmt(i18n::tr("T%.0f (none)"), static_cast<double>(i));
  }
  ImGui::PushID(kType);
  dusk::Canvas cv = nfx::begin(e, kH);
  const ImU32 hot = cv.c.hot;
  nfx::titleBand(a, cv, kType, "sends note groups to other channels");
  const float x0 = nfx::kM, W = nfx::kIW, in = nfx::kPadIn;
  float y = nfx::kTop;

  // ---- Target channels
  {
    nfx::card(cv, "targets", x0, y, W, 104, "Target channels");
    static const char* const kSrc[4] = {"Colour", "Velocity", "Pitch class", "Octave"};
    lg::seg(a, t, cv, CmSource, x0 + W - in - 330, y + 6, 330, 22, kSrc, 4, false, hot, false, "groupby", lg::kFValue);
    const float cw = (W - 2 * in - 3 * 8) / 4.0f;
    for (int i = 0; i < 8; ++i) {
      const float x = x0 + in + (i % 4) * (cw + 8), yy = y + 36 + (i / 4) * 32;
      const std::string l = nfx::fmt("T%.0f", i + 1.0);
      ImGui::PushFont(app().fontMonoBold, cv.font(10.5f));
      cv.dl->AddText(ImVec2(cv.p(x, 0).x, theme::textTop(ImGui::GetFont(), cv.font(10.5f), cv.p(0, yy).y, cv.d(nfx::kCtl))), cv.c.textDim, l.c_str());
      ImGui::PopFont();
      nfx::targetField(e, cv, i, x + 24, yy, cw - 24, nfx::kCtl, "(none)", !used[i + 1]);
    }
  }

  // ---- Groups to outputs
  y += 104 + nfx::kG;
  {
    static const char* const kBy[4] = {"by note colour", "by velocity layer", "by pitch class", "by octave"};
    nfx::card(cv, "matrix", x0, y, W, 422, "Groups \xE2\x86\x92 outputs", kBy[src]);
    const float lw = 92, gx = x0 + in + lw, cw = (W - 2 * in - lw) / kOuts, rh = 22, gy = y + 56;
    for (int j = 0; j < kOuts; ++j) {
      const std::string nm = j == 0 ? std::string(i18n::tr("Here")) : j == 9 ? std::string(i18n::tr("Mute")) : nfx::fmt("T%.0f", static_cast<double>(j));
      ImGui::PushFont(app().fontBold, cv.font(10.0f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(10.0f), cv.p(gx + j * cw, y + 34), cv.p(gx + (j + 1) * cw, y + 50), used[j] ? cv.c.text : cv.c.textFaint,
                        nm.c_str());
      ImGui::PopFont();
    }
    int dest[kColorGroups];
    for (int g = 0; g < kColorGroups; ++g) dest[g] = std::clamp(e.ip(CmMap + g), 0, kOuts - 1);
    for (int g = 0; g < kColorGroups; ++g) {
      const float yy = gy + g * rh;
      if (g % 2 == 0) cv.dl->AddRectFilled(cv.p(x0 + 8, yy), cv.p(x0 + W - 8, yy + rh), theme::withAlpha(cv.c.text, 0.035f), cv.d(3.0f));
      const ImU32 sw = src == CsNoteColour ? nfx::groupColour(e, g) : theme::withAlpha(hot, 0.25f + 0.75f * g / 15.0f);
      const float mid = std::round(cv.p(0, yy + rh * 0.5f).y);  // the row's middle on a whole pixel: the square, the name and the dots
      cv.dl->AddRectFilled(ImVec2(cv.p(x0 + 14, 0).x, mid - cv.d(6.0f)), ImVec2(cv.p(x0 + 26, 0).x, mid + cv.d(6.0f)), sw, cv.d(3.0f));
      const std::string gn = groupName(src, g);
      cv.dl->PushClipRect(cv.p(x0 + 30, yy), cv.p(gx - 4, yy + rh), true);
      ImGui::PushFont(nullptr, cv.font(10.5f));
      cv.dl->AddText(ImVec2(cv.p(x0 + 32, 0).x, theme::textTop(ImGui::GetFont(), ImGui::GetFontSize(), mid - cv.d(11.0f), cv.d(22.0f))), cv.c.textDim, gn.c_str());
      ImGui::PopFont();
      cv.dl->PopClipRect();
      for (int j = 0; j < kOuts; ++j) {
        const ImVec2 c(cv.p(gx + (j + 0.5f) * cw, 0).x, mid);
        if (dest[g] == j) {
          const ImU32 col = j == 9 ? cv.c.danger : hot;
          if (cv.c.dark) cv.dl->AddCircleFilled(c, cv.d(7.0f), theme::withAlpha(col, 0.22f), 16);
          cv.dl->AddCircleFilled(c, cv.d(4.2f), col, 16);
        } else {
          cv.dl->AddCircleFilled(c, cv.d(2.2f), theme::withAlpha(cv.c.text, 0.22f), 10);
        }
      }
    }
    for (int j = 1; j < kOuts; ++j) cv.dl->AddLine(cv.p(gx + j * cw, gy), cv.p(gx + j * cw, gy + 16 * rh), cv.c.gridSub, 1.0f);
    lg::geo("graph", "matrix", gx, gy, cw * kOuts, 16 * rh);
    // the matrix as one item
    const ImVec2 m0 = cv.p(gx, gy), m1 = cv.p(gx + cw * kOuts, gy + 16 * rh);
    ImGui::SetCursorScreenPos(m0);
    ImGui::InvisibleButton("##matrix", ImVec2(m1.x - m0.x, m1.y - m0.y));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Groups \xE2\x86\x92 outputs"));  // K-475 A8c: the card's title
    const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    const ImGuiIO& io = ImGui::GetIO();
    const float mx = (io.MousePos.x - cv.o.x) / cv.s, my = (io.MousePos.y - cv.o.y) / cv.s;
    const int col = std::clamp(static_cast<int>(std::floor((mx - gx) / cw)), 0, kOuts - 1);
    const int row = std::clamp(static_cast<int>(std::floor((my - gy) / rh)), 0, kColorGroups - 1);
    static int strokeCol = 0;
    static uint64_t stroke = 0;  // one undo step per stroke (the rows it sets go in as one state edit)
    if (ImGui::IsItemActivated()) strokeCol = col, ++stroke;
    if (act && !ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && dest[row] != strokeCol) {
      if (const PluginState* cur = t.state(a.doc.song()); cur && static_cast<size_t>(CmMap + row) < cur->params.size()) {
        PluginState st = *cur;
        st.params[static_cast<size_t>(CmMap + row)] = static_cast<float>(strokeCol);
        setPluginState(a, t, st, "route groups", 0xC01A000000000000ull ^ (e.key * 31u) ^ stroke);
      }
    }
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      a.doc.endGesture();
      a.doc.setParam(t.pid(CmMap + row), 0.0, false);
    }
    if (hov && !act && io.MouseWheel != 0.0f) a.doc.setParam(t.pid(CmMap + row), std::clamp(dest[row] + (io.MouseWheel > 0 ? -1 : 1), 0, kOuts - 1), false);
    static int menuRow = 0;
    if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) menuRow = row;
    pui::paramMenuItem(a, t.pid(CmMap + menuRow));
    for (int g = 0; g < kColorGroups; ++g) pui::devItemHere(t.pid(CmMap + g), cv.p(gx, gy + g * rh), cv.p(gx + cw * kOuts, gy + (g + 1) * rh));
    if (hov || act) {
      const int c = act ? strokeCol : col;
      cv.dl->AddRect(cv.p(gx + c * cw + 1, gy + row * rh + 1), cv.p(gx + (c + 1) * cw - 1, gy + (row + 1) * rh - 1), theme::withAlpha(cv.c.text, 0.5f), cv.d(3.0f), 0, 1.0f);
      nfx::readout(a, groupName(src, row) + " \xE2\x86\x92 " + outName[c] + (dest[row] == c ? std::string(i18n::tr(" (now)")) : std::string()),
                   "click or drag down a column, scroll a row, double-click: here", m0, m1);
    }
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::modulation
