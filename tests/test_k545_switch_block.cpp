// Gridline - K-545: switches under each other in one block keep one pair width, one split and one name size
// (dusk::OnOffBlock). They stand right from the first frame they are drawn on: the second frame is the same, also after
// the block's names or size change. A switch outside the block, at the same place across, is drawn as if there was none.
// Headless Dear ImGui (no window, no renderer): the drawing is read back from the draw list.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "Check.h"
#include "../third_party/imgui/imgui_internal.h"
#include "app/DuskGridUi.h"

using namespace gl;

// What the drawing asks of the app: its fonts (none loaded here: ImGui's own is used) its accessibility tree and its audits (off).
namespace gl {
App& app() {
  alignas(App) static unsigned char none[sizeof(App)] = {};
  return *reinterpret_cast<App*>(none);
}
namespace a11ytree {
bool collecting() { return false; }
void node(a11y::Role, const std::string&, const std::string&) {}
void states(uint16_t) {}
}  // namespace a11ytree
namespace audit {
void nextJoined() {}
void track(ImVec2, ImVec2) {}
}  // namespace audit
namespace gsf::live {
void autoItem(const char*, ParamId, const std::string&) {}
}  // namespace gsf::live
}  // namespace gl

namespace {
using Verts = std::vector<ImDrawVert>;

struct Row {
  const char* name;
  float x, y;
};

// As the editor zoom draws a plugin editor at 200 %: laid out at 100 %, its glyphs made at twice the size.
float glyphDensity = 1.0f;
void useDensity() {
  ImGui::SetFontRasterizerDensity(glyphDensity);
  ImGui::GetFont()->CurrentRasterizerDensity = glyphDensity;
}

// One frame with these switches (`w` wide), the names in `block` declared as one block: each switch's vertices.
std::vector<Verts> frame(const std::vector<Row>& rows, const std::vector<const char*>& block, float w, float scale = 1.0f, const dusk::OnOffOpts& opts = {}) {
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(ImVec2(900, 600));
  ImGui::Begin("w", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
  useDensity();
  dusk::Canvas cv;
  cv.dl = ImGui::GetWindowDrawList(), cv.s = scale, cv.c = dusk::colors();
  cv.c.text = cv.c.textHi = IM_COL32_WHITE;  // (no theme is loaded here: the names would be drawn in no colour)
  std::vector<Verts> out;
  {
    dusk::OnOffBlock column(10, w);
    for (const char* n : block) column.add(n);
    for (const Row& r : rows) {
      bool in = false;
      for (const char* n : block) in = in || !std::strcmp(n, r.name);
      if (!in) continue;
      const int v0 = cv.dl->VtxBuffer.Size;
      dusk::onOffDraw(cv, r.name, r.x, r.y, w, 22, r.name, false, opts);
      out.emplace_back(cv.dl->VtxBuffer.Data + v0, cv.dl->VtxBuffer.Data + cv.dl->VtxBuffer.Size);
    }
  }
  for (const Row& r : rows) {  // the others: after the block
    bool in = false;
    for (const char* n : block) in = in || !std::strcmp(n, r.name);
    if (in) continue;
    const int v0 = cv.dl->VtxBuffer.Size;
    dusk::onOffDraw(cv, r.name, r.x, r.y, w, 22, r.name, false, opts);
    out.emplace_back(cv.dl->VtxBuffer.Data + v0, cv.dl->VtxBuffer.Data + cv.dl->VtxBuffer.Size);
  }
  ImGui::End();
  ImGui::Render();
  return out;
}

bool same(const Verts& a, const Verts& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (a[i].pos.x != b[i].pos.x || a[i].pos.y != b[i].pos.y) return false;
  return true;
}
bool same(const std::vector<Verts>& a, const std::vector<Verts>& b) {
  bool ok = a.size() == b.size();
  for (size_t i = 0; ok && i < a.size(); ++i) ok = same(a[i], b[i]);
  return ok;
}
}  // namespace

int main() {
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(1000, 700);
  io.DeltaTime = 1.0f / 60.0f;
  io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  expect(io.Fonts->AddFontFromFileTTF("assets/fonts/Inter-Regular.ttf", 16.0f) != nullptr, "the interface font is there");

  dusk::Canvas cv;
  cv.s = 1.0f;
  ImGui::NewFrame();
  // a width where the long name takes from its pair and the short one alone would not
  const char* longName = "Oversample";
  const char* shortName = "Add";
  float w = 0;
  for (float t = 60; t < 260 && w == 0; t += 1) {
    float pw = 0, k = 1, pw2 = 0, k2 = 1;
    if (dusk::onOffFit(cv, t, dusk::onOffNameW(cv, longName, dusk::OnOffOpts().fontPt), dusk::OnOffOpts().fontPt, pw, k) &&
        !dusk::onOffFit(cv, t, dusk::onOffNameW(cv, shortName, dusk::OnOffOpts().fontPt), dusk::OnOffOpts().fontPt, pw2, k2) && pw < pw2)
      w = t;
  }
  ImGui::EndFrame();
  expect(w > 0, "there is a width where only the long name takes from its pair");

  const std::vector<Row> rows = {{shortName, 10, 20}, {longName, 10, 50}, {"Far", 10, 300}};
  for (int i = 0; i < 2; ++i) frame({}, {}, w);  // the window itself settles
  const auto one = frame(rows, {shortName, longName}, w);
  const auto two = frame(rows, {shortName, longName}, w);
  expect(same(one, two), "the first two frames after opening are the same");

  const auto alone = frame({{shortName, 10, 20}, {longName, 10, 50}, {"Far", 10, 300}}, {}, w);
  expect(!same(one[0], alone[0]), "in the block, the short name's switch follows the long one");
  expect(same(one[1], alone[1]), "the long one is drawn as it is alone");
  expect(same(one[2], alone[2]), "a switch far below, outside the block, is not changed by it");

  // another size and other names: right from the first frame again
  const auto big1 = frame(rows, {shortName, longName}, w, 1.5f), big2 = frame(rows, {shortName, longName}, w, 1.5f);
  expect(same(big1, big2), "resized: the first two frames are the same");
  const std::vector<Row> page = {{shortName, 10, 20}, {"Mix", 10, 50}};
  const auto p1 = frame(page, {shortName, "Mix"}, w), p2 = frame(page, {shortName, "Mix"}, w);
  expect(same(p1, p2), "another page: the first two frames are the same");
  expect(same(p1[0], alone[0]), "another page: nothing is left of the page before");
  // a name set smaller stands on the baseline of its Off and On (measured on the capital O, both drawn in one font)
  int smaller = 0, off = 0;
  dusk::OnOffOpts body;
  body.fontPt = 11.5f;
  for (const auto& [density, scale] : {std::pair(1.0f, 1.0f), std::pair(1.0f, 1.25f), std::pair(1.0f, 1.5f), std::pair(2.0f, 1.0f), std::pair(2.0f, 1.25f)})
    for (float t = 60; t < 200; t += 1) {
      cv.s = scale;
      glyphDensity = density;
      float pw = 0, k = 1;
      ImGui::NewFrame();
      useDensity();
      const float need = dusk::onOffNameW(cv, longName, body.fontPt);
      const bool takes = dusk::onOffFit(cv, t, need, body.fontPt, pw, k);
      ImGui::EndFrame();
      if (!takes) continue;
      const Verts v = frame({{longName, 10, 50}}, {longName}, t, scale, body)[0];
      const float bottom = v[2].pos.y, high = v[2].pos.y - v[0].pos.y;  // the name's first letter: the first glyph drawn
      float pairBottom = -1;
      for (size_t i = 4; i + 3 < v.size() && pairBottom < 0; ++i) {  // Off's: a glyph as high (or a little higher), in the pair
        const float h2 = v[i + 2].pos.y - v[i].pos.y, w2 = v[i + 2].pos.x - v[i].pos.x;
        if (v[i].pos.x > 10 * scale + (t - pw) * scale && v[i].uv.x < v[i + 2].uv.x && v[i].uv.y < v[i + 2].uv.y && h2 >= high - 0.5f && h2 <= high * 1.25f + 1.0f && w2 > 2)
          pairBottom = v[i + 2].pos.y;
      }
      ++smaller;
      if (std::fabs(pairBottom - bottom) > 0.6f) {
        ++off, std::printf("# at %.2f x %.0f, %.0f wide, name at %.2f: the name's O ends at %.1f, Off's at %.1f\n", static_cast<double>(scale), static_cast<double>(density), static_cast<double>(t), static_cast<double>(k),
                                static_cast<double>(bottom), static_cast<double>(pairBottom));
      }
    }
  std::printf("# %d smaller names measured, %d off the baseline\n", smaller, off);
  expect(smaller > 8 && off == 0, "a smaller name stands on the baseline of its Off and On");
  ImGui::DestroyContext();
  return finish();
}
