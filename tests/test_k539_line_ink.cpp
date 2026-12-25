// Gridline (K-539): the overlap crawl's line check. A line planted through a word's letters is found, whatever draws it (a
// wave, a grid line, a frame, a dashed line, a dot); one a pixel beside the letters is not, nor one under a plate the word
// stands on, nor the space over a small letter. Headless: no GL context.
#include <cmath>
#include <functional>
#include "../third_party/imgui/imgui.h"
#include "../third_party/imgui/imgui_internal.h"
#include "../src/app/LineInk.h"
#include "Check.h"

using namespace gl;

namespace {
const align::Box kDisplay{80, 80, 400, 200};
struct Word {
  ImVec2 at{100, 100};
  align::Box ink;  // its letters' quads
};

int hiddenPart = 0;  // of the last word of hits()

// The groups found for "xanon" at 100,100 with `under` drawn before it and `over` after it.
std::vector<lineink::Hit> hits(const std::function<void(ImDrawList*, const Word&)>& under, const std::function<void(ImDrawList*, const Word&)>& over,
                               const char* word = "xanon") {
  static Word w;
  std::vector<lineink::Hit> out;
  hiddenPart = 0;
  for (int pass = 0; pass < 2; ++pass) {  // (the first pass measures the word)
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(600, 400));
    ImGui::Begin("w", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (pass && under) under(dl, w);
    align::Text t;
    t.list = dl, t.vBeg = dl->VtxBuffer.Size;
    dl->AddText(w.at, IM_COL32(230, 230, 230, 255), word);
    t.vEnd = dl->VtxBuffer.Size - 1;
    t.size = ImGui::GetFontSize();
    // the letters' pixels in the picture: the quads carry a pixel of padding
    w.ink = align::Box{1e9f, 1e9f, -1e9f, -1e9f};
    const ImTextureData* tex = ImGui::GetIO().Fonts->TexData;
    for (int i = t.vBeg; i + 3 <= t.vEnd; i += 4) {
      const ImDrawVert &a = dl->VtxBuffer[i], &c = dl->VtxBuffer[i + 2];
      const int gx = static_cast<int>(std::lround(a.uv.x * static_cast<float>(tex->Width))), gy = static_cast<int>(std::lround(a.uv.y * static_cast<float>(tex->Height)));
      for (int y = 0; y < static_cast<int>(c.pos.y - a.pos.y); ++y)
        for (int x = 0; x < static_cast<int>(c.pos.x - a.pos.x); ++x)
          if (tex->Pixels[(gx + x + (gy + y) * tex->Width) * tex->BytesPerPixel + tex->BytesPerPixel - 1] >= 128)
            w.ink = align::Box{std::min(w.ink.x0, a.pos.x + static_cast<float>(x)), std::min(w.ink.y0, a.pos.y + static_cast<float>(y)),
                               std::max(w.ink.x1, a.pos.x + static_cast<float>(x + 1)), std::max(w.ink.y1, a.pos.y + static_cast<float>(y + 1))};
    }
    if (pass && over) over(dl, w);
    if (pass) out = lineink::through(t, {kDisplay}), hiddenPart = lineink::hidden(t);
    ImGui::End();
    ImGui::Render();
  }
  return out;
}
bool only(const std::vector<lineink::Hit>& h, lineink::Group g) { return h.size() == 1 && h[0].group == g; }

void wave(ImDrawList* dl, float midY, float amp, float thick) {
  ImVec2 p[160];
  for (int i = 0; i < 160; ++i) p[i] = ImVec2(90.0f + 1.8f * static_cast<float>(i), midY + amp * std::sin(static_cast<float>(i) * 0.4f));
  dl->AddPolyline(p, 160, IM_COL32(255, 180, 60, 255), 0, thick);
}
const ImU32 kGrey = IM_COL32(120, 128, 134, 255);
}  // namespace

int main() {
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;  // headless: textures are never uploaded
  io.DisplaySize = ImVec2(800, 600);
  io.DeltaTime = 1.0f / 60.0f;
  auto mid = [](const Word& w) { return std::floor(w.ink.cy()) + 0.5f; };

  expect(hits(nullptr, nullptr).empty(), "a word alone: nothing found");
  for (float thick : {1.0f, 1.4f, 2.0f, 3.0f}) {
    const std::string t = " (" + std::to_string(thick).substr(0, 3) + " px)";
    expect(only(hits(nullptr, [&](ImDrawList* dl, const Word& w) { wave(dl, mid(w), 12, thick); }), lineink::kCurve), ("a wave over the word" + t).c_str());
    expect(only(hits([&](ImDrawList* dl, const Word& w) { wave(dl, mid(w), 12, thick); }, nullptr), lineink::kCurve), ("a wave under the word" + t).c_str());
    // a level and an upright line: through the letters, and one pixel of air beside them
    const float half = thick * 0.5f;
    expect(only(hits(nullptr, [&](ImDrawList* dl, const Word& w) { dl->AddLine(ImVec2(84, mid(w)), ImVec2(390, mid(w)), kGrey, thick); }), lineink::kGrid),
           ("a grid line through the word" + t).c_str());
    expect(hits(nullptr, [&](ImDrawList* dl, const Word& w) { dl->AddLine(ImVec2(84, w.ink.y1 + 1 + half), ImVec2(390, w.ink.y1 + 1 + half), kGrey, thick); }).empty(),
           ("a line one pixel under the word" + t).c_str());
    expect(hits(nullptr, [&](ImDrawList* dl, const Word& w) { dl->AddLine(ImVec2(84, w.ink.y0 - 1 - half), ImVec2(390, w.ink.y0 - 1 - half), kGrey, thick); }).empty(),
           ("a line one pixel over the word" + t).c_str());
    expect(hits(nullptr, [&](ImDrawList* dl, const Word& w) { dl->AddLine(ImVec2(w.ink.x1 + 1 + half, 84), ImVec2(w.ink.x1 + 1 + half, 190), kGrey, thick); }).empty(),
           ("an upright line one pixel after the word" + t).c_str());
  }
  expect(only(hits(nullptr, [&](ImDrawList* dl, const Word& w) { dl->AddRectFilled(ImVec2(84, mid(w) - 0.5f), ImVec2(390, mid(w) + 0.5f), kGrey); }), lineink::kGrid),
         "a grid line drawn as a one pixel box");
  expect(only(hits([&](ImDrawList* dl, const Word& w) { for (float x = 84; x < 390; x += 5) dl->AddLine(ImVec2(x, mid(w)), ImVec2(x + 2, mid(w)), kGrey, 1.0f); }, nullptr), lineink::kGrid),
         "a dashed grid line");
  expect(only(hits(nullptr, [&](ImDrawList* dl, const Word& w) { dl->AddRect(ImVec2(60, mid(w)), ImVec2(420, 260), kGrey, 4.0f, 0, 1.0f); }), lineink::kFrame), "a frame's edge through the word");
  expect(only(hits(nullptr, [&](ImDrawList* dl, const Word& w) { dl->AddCircleFilled(ImVec2(w.ink.x0 + 4, mid(w)), 3.5f, IM_COL32(255, 180, 60, 255)); }), lineink::kCurve), "a handle on the word");
  expect(hits(nullptr, [&](ImDrawList* dl, const Word& w) { dl->AddRect(ImVec2(w.ink.x0 - 6, w.ink.y0 - 6), ImVec2(w.ink.x1 + 6, w.ink.y1 + 6), kGrey, 4.0f, 0, 1.0f); }).empty(), "a frame round the word");
  // a plate under the word hides the line behind it
  expect(hits([&](ImDrawList* dl, const Word& w) {
           wave(dl, mid(w), 12, 1.4f);
           dl->AddRectFilled(ImVec2(w.ink.x0 - 4, w.ink.y0 - 4), ImVec2(w.ink.x1 + 4, w.ink.y1 + 4), IM_COL32(30, 34, 38, 255), 3.0f);
         }, nullptr).empty(),
         "a wave behind the word's plate");
  auto plated = [&](int alpha) {
    return hits([&](ImDrawList* dl, const Word& w) {
      wave(dl, mid(w), 12, 1.4f);
      dl->AddRectFilled(ImVec2(w.ink.x0 - 4, w.ink.y0 - 4), ImVec2(w.ink.x1 + 4, w.ink.y1 + 4), IM_COL32(30, 34, 38, alpha), 3.0f);
    }, nullptr);
  };
  expect(plated(215).empty(), "a wave behind a plate that lets a sixth through");
  expect(only(plated(90), lineink::kCurve), "a wave behind a plate that lets most of it through");
  expect(hits(nullptr, [&](ImDrawList* dl, const Word& w) { dl->AddLine(ImVec2(w.ink.x0, w.ink.y0 - 2), ImVec2(w.ink.x0, w.ink.y1 + 3), kGrey, 1.0f); }).empty(), "a caret before a hint");
  expect(only(hits(nullptr, [&](ImDrawList* dl, const Word& w) { dl->AddLine(ImVec2(w.ink.x0 + 1, 84), ImVec2(w.ink.x0 + 1, 190), kGrey, 1.0f); }), lineink::kGrid), "a tall line at the word's start");
  expect(hits(nullptr, [&](ImDrawList* dl, const Word& w) { dl->AddCircleFilled(ImVec2(w.ink.x1 + 3, mid(w)), 5.0f, IM_COL32(255, 180, 60, 56)); }).empty(), "a handle's glow at the word");
  expect(only(hits([&](ImDrawList* dl, const Word& w) {
                dl->AddRectFilled(ImVec2(80, 80), ImVec2(400, 200), IM_COL32(30, 34, 38, 255), 4.0f);
                wave(dl, mid(w), 12, 1.4f);
              }, nullptr), lineink::kCurve),
         "a wave between the display's ground and the word");
  expect(hits([&](ImDrawList* dl, const Word& w) {
           wave(dl, mid(w), 1, 2.0f);
           dl->AddCircleFilled(ImVec2(w.ink.cx(), mid(w)), 7.0f, IM_COL32(150, 90, 220, 255));
         }, nullptr, "4").empty(),
         "a curve behind a numbered round handle");
  expect(only(hits(nullptr, [&](ImDrawList* dl, const Word& w) { dl->AddLine(ImVec2(w.ink.cx() - 9, mid(w) + 9), ImVec2(w.ink.cx() + 9, mid(w) - 9), kGrey, 1.4f); }, "M"), lineink::kCurve),
         "a slanted stroke through a letter");
  // no line: a filled area behind the word, and one made of thin columns
  expect(hits([&](ImDrawList* dl, const Word& w) { dl->AddRectFilled(ImVec2(84, w.ink.y0 - 9), ImVec2(120, w.ink.y1 + 9), kGrey, 2.0f); }, nullptr).empty(), "a value bar behind the word");
  expect(hits([&](ImDrawList* dl, const Word& w) { for (float x = 84; x < 300; x += 2) dl->AddRectFilled(ImVec2(x, w.ink.y0 - 9), ImVec2(x + 2, w.ink.y1 + 9), kGrey); }, nullptr).empty(),
         "a shaded area of thin columns");
  // the space over the small letters of "lxxxx": over the x's, not the l
  expect(hits(nullptr, [&](ImDrawList* dl, const Word& w) { dl->AddLine(ImVec2(w.ink.x0 + 8, w.ink.y0 + 1.5f), ImVec2(390, w.ink.y0 + 1.5f), kGrey, 1.0f); }, "lxxxx").empty(),
         "a line in the space over small letters");
  // a word hidden by a plain fill, with no line anywhere: a finding of its own
  const ImU32 kPlate = IM_COL32(48, 55, 59, 255);
  auto verdict = [&](const std::function<void(ImDrawList*, const Word&)>& under, const std::function<void(ImDrawList*, const Word&)>& over, bool touches, const char* word = "xanon") {
    const bool line = !hits(under, over, word).empty();
    return lineink::covered(hiddenPart, touches, line);
  };
  auto plate = [&](float x0, float x1, ImU32 col) { return [=](ImDrawList* dl, const Word& w) { dl->AddRectFilled(ImVec2(w.ink.x0 + x0, w.ink.y0 - 4), ImVec2(w.ink.x1 + x1, w.ink.y1 + 4), col, 3.0f); }; };
  using lineink::Covered;
  expect(hits(nullptr, plate(-4, 4, kPlate)).empty(), "a fill over the whole word is no line");
  expect(hiddenPart == 100, "a fill over the whole word hides all of it");
  expect(verdict(nullptr, plate(-4, 4, kPlate), true) == Covered::Finding, "a word hidden by a plain fill is a finding");
  expect(verdict(nullptr, plate(14, 4, kPlate), true) == Covered::Finding, "a word half hidden by a plain fill is a finding");
  expect(verdict(nullptr, [&](ImDrawList* dl, const Word& w) { for (float x = 84; x < 300; x += 2) dl->AddRectFilled(ImVec2(x, w.ink.y0 - 9), ImVec2(x + 2, w.ink.y1 + 9), kPlate); }, true) == Covered::Finding,
         "a word hidden by a picture of thin columns is a finding");
  expect(verdict(nullptr, [](ImDrawList* dl, const Word& w) { dl->AddImage(static_cast<ImTextureID>(77), ImVec2(w.ink.x0 - 4, w.ink.y0 - 4), ImVec2(w.ink.x1 + 4, w.ink.y1 + 4)); }, true) == Covered::Finding,
         "a word hidden by an image is a finding");
  // a pill or a ground under its own number is none, nor a tint over the word, nor a fill beside the letters
  expect(verdict(plate(-8, 8, kPlate), nullptr, true, "42") == Covered::Unconfirmed, "a pill under its own number");
  expect(verdict(plate(-2, 2, kPlate), nullptr, true) == Covered::Unconfirmed, "a small ground under its own word");
  expect(verdict(nullptr, plate(-4, 4, IM_COL32(48, 55, 59, 90)), true) == Covered::Unconfirmed, "a tint over the word");
  expect(verdict(nullptr, [&](ImDrawList* dl, const Word& w) { dl->AddRectFilled(ImVec2(w.ink.x1 + 1, 90), ImVec2(w.ink.x1 + 40, 130), kPlate); }, true) == Covered::Unconfirmed, "a fill beside the letters");
  expect(verdict(nullptr, [&](ImDrawList* dl, const Word& w) { wave(dl, mid(w), 12, 1.4f); }, true) == Covered::Finding, "a box that touches the word, and a line through it");
  expect(verdict(nullptr, nullptr, false) == Covered::No, "a word alone is not covered");
  ImGui::DestroyContext();
  return finish();
}
