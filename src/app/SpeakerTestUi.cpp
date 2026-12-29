#include "SpeakerTestUi.h"
#include <cmath>
#include <cstdio>
#include <string>
#include "../../third_party/imgui/imgui.h"
#include "../core/I18n.h"
#include "App.h"
#include "Theme.h"
#include "Widgets.h"
#include "icons/IconTexture.h"

namespace gl::speakertestui {
namespace {

using Side = SpeakerTest::Side;

struct Choice {
  Side side;
  const char* id;
  const char* name;
  const char* hint;
};
const Choice kChoices[] = {
    {Side::Left, "left", i18n::N_("Left"), i18n::N_("Plays a test tone on the left speaker for a few seconds")},
    {Side::Right, "right", i18n::N_("Right"), i18n::N_("Plays a test tone on the right speaker for a few seconds")},
    {Side::Both, "both", i18n::N_("Both"), i18n::N_("Plays a test tone on both speakers for a few seconds")},
};
constexpr float kIcon = 16.0f, kIconInk = 11.0f, kPairStep = 12.0f, kGap = 6.0f;
ImVec2 gAt[3];

bool button(const Choice& c, bool on, ImVec2* centre) {
  const auto& P = theme::pal();
  const float iconW = kIconInk + (c.side == Side::Both ? kPairStep : 0.0f);
  const float space = ImGui::CalcTextSize("                ").x / 16.0f, padX = ImGui::GetStyle().FramePadding.x;
  const float spaces = std::ceil((iconW + kGap) / space), spare = spaces * space - iconW - kGap;
  // The leading spaces keep the icon's room, so the name is drawn by the button itself in every style.
  const std::string label = std::string(static_cast<size_t>(spaces), ' ') + i18n::tr(c.name) + "##speaker" + c.id;
  const float width = ImGui::CalcTextSize(label.c_str(), nullptr, true).x + 2 * padX - spare;
  const bool clicked = ui::TextButton(label.c_str(), on, width, on ? i18n::N_("Stops the test tone") : c.hint);
  const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
  const ImU32 col = on ? P.hot : ImGui::GetColorU32(ImGuiCol_Text);
  const float x = lo.x + padX + spare * 0.5f, y = (lo.y + hi.y) * 0.5f;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (on) {
    ui::drawIcon(dl, ui::Icon::Stop, ImVec2(x + iconW * 0.5f, y), 10.0f, col);
  } else {
    icons::draw(dl, "track-speaker", ImVec2(x + kIconInk * 0.5f, y), kIcon, col);
    if (c.side == Side::Both) icons::draw(dl, "track-speaker", ImVec2(x + kIconInk * 0.5f + kPairStep, y), kIcon, col);
  }
  *centre = ImVec2((lo.x + hi.x) * 0.5f, y);
  return clicked;
}

}  // namespace

void row(App& a) {
  if (a.embedded) return;  // the host owns the output there
  a.speakerTestShown = ImGui::GetFrameCount();
  ui::FormLabelFit(i18n::tr("Test speakers"), 168.0f, theme::pal().textDim);
  const Side playing = a.speakerTest.playing();
  for (int i = 0; i < 3; ++i) {
    const Choice& c = kChoices[i];
    if (i) ImGui::SameLine(0, theme::kS1);
    if (!button(c, playing == c.side, &gAt[i])) continue;
    a.speakerTest.start(playing == c.side ? Side::Off : c.side);
    a.speakerTestUntil = a.now + SpeakerTest::kSeconds + 1.0;
  }
}

void tick(App& a) {
  if (a.speakerTest.playing() == Side::Off) return;
  if (a.speakerTestShown != ImGui::GetFrameCount() || a.now > a.speakerTestUntil) a.speakerTest.stop();
}

void devCommand(App& a, int frame) {
  const Side playing = a.speakerTest.playing();
  const char* name = "off";
  for (const Choice& c : kChoices)
    if (c.side == playing) name = c.id;
  std::printf("speaker test frame %d: playing %s left %.0f,%.0f right %.0f,%.0f both %.0f,%.0f\n", frame, name, gAt[0].x, gAt[0].y, gAt[1].x, gAt[1].y,
              gAt[2].x, gAt[2].y);
  std::fflush(stdout);
}

}  // namespace gl::speakertestui
