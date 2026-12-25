// K-560: the Score's signs from a music font (app/ScoreGlyphs.h): where they stand and how large they are, the fallback for a
// sign the font lacks, and a file that is missing, cut short or no font. The font here is made by this test: a box per sign.
//   test_k560_musicfont [assets/fonts]
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "../src/app/ScoreGlyphs.h"
#include "../third_party/imgui/imgui.h"
#include "Check.h"

using namespace gl;
using scoreglyphs::Sign;

namespace {

// (Heads and stems meet by the font's own widths: a black or half head is 1.18 spaces wide, a whole one 1.69.)
static_assert(notation::kHeadHalf > 0.58f && notation::kHeadHalf < 0.61f && notation::kWholeHalf > 0.83f && notation::kWholeHalf < 0.86f, "the page's heads are the font's");
constexpr int kSigns = static_cast<int>(Sign::FlagDown) + 1, kEm = 1000, kSpace = kEm / 4;
using Bytes = std::vector<unsigned char>;
void u16(Bytes& b, int v) { b.push_back(static_cast<unsigned char>((v >> 8) & 255)); b.push_back(static_cast<unsigned char>(v & 255)); }
void u32(Bytes& b, unsigned v) { u16(b, static_cast<int>(v >> 16)); u16(b, static_cast<int>(v & 65535u)); }

struct Box { unsigned cp; int x0, y0, x1, y1; };  // font units, y up
Bytes makeFont(const std::vector<Box>& boxes) {
  const int n = static_cast<int>(boxes.size()) + 1;
  Bytes glyf, loca, hmtx, head, hhea, maxp, cmap;
  u32(loca, 0);
  u16(hmtx, 500); u16(hmtx, 0);
  u32(loca, 0);  // glyph 0: empty
  for (const Box& b : boxes) {
    u16(glyf, 1); u16(glyf, b.x0); u16(glyf, b.y0); u16(glyf, b.x1); u16(glyf, b.y1);
    u16(glyf, 3); u16(glyf, 0);
    for (int i = 0; i < 4; ++i) glyf.push_back(1);
    u16(glyf, b.x0); u16(glyf, 0); u16(glyf, b.x1 - b.x0); u16(glyf, 0);
    u16(glyf, b.y0); u16(glyf, b.y1 - b.y0); u16(glyf, 0); u16(glyf, b.y0 - b.y1);
    u32(loca, static_cast<unsigned>(glyf.size()));
    u16(hmtx, 500); u16(hmtx, b.x0);
  }
  u32(head, 0x00010000); u32(head, 0); u32(head, 0); u32(head, 0x5F0F3CF5); u16(head, 0); u16(head, kEm);
  for (int i = 0; i < 4; ++i) u32(head, 0);
  u16(head, -500); u16(head, -2000); u16(head, 2000); u16(head, 2000); u16(head, 0); u16(head, 8); u16(head, 2); u16(head, 1); u16(head, 0);
  u32(hhea, 0x00010000); u16(hhea, 2012); u16(hhea, -1988); u16(hhea, 0); u16(hhea, 500);
  for (int i = 0; i < 11; ++i) u16(hhea, 0);
  u16(hhea, 0); u16(hhea, n);
  hhea.resize(36);
  hhea[34] = 0; hhea[35] = static_cast<unsigned char>(n);
  u32(maxp, 0x00010000); u16(maxp, n);
  maxp.resize(32);
  u16(cmap, 0); u16(cmap, 1); u16(cmap, 3); u16(cmap, 10); u32(cmap, 12);  // one table of single code points (format 12)
  u16(cmap, 12); u16(cmap, 0); u32(cmap, static_cast<unsigned>(16 + 12 * boxes.size())); u32(cmap, 0); u32(cmap, static_cast<unsigned>(boxes.size()));
  for (size_t i = 0; i < boxes.size(); ++i) { u32(cmap, boxes[i].cp); u32(cmap, boxes[i].cp); u32(cmap, static_cast<unsigned>(i + 1)); }
  const std::vector<std::pair<const char*, const Bytes*>> tables = {{"cmap", &cmap}, {"glyf", &glyf}, {"head", &head}, {"hhea", &hhea}, {"hmtx", &hmtx}, {"loca", &loca}, {"maxp", &maxp}};
  Bytes out, body;
  u32(out, 0x00010000); u16(out, static_cast<int>(tables.size())); u16(out, 0); u16(out, 0); u16(out, 0);
  for (const auto& [tag, b] : tables) {
    out.insert(out.end(), tag, tag + 4);
    u32(out, 0); u32(out, static_cast<unsigned>(12 + 16 * tables.size() + body.size())); u32(out, static_cast<unsigned>(b->size()));
    body.insert(body.end(), b->begin(), b->end());
    while (body.size() % 4) body.push_back(0);
  }
  out.insert(out.end(), body.begin(), body.end());
  return out;
}

struct Seen { ImVec2 lo{1e9f, 1e9f}, hi{-1e9f, -1e9f}; int points = 0; };
template <class F> Seen seen(F&& draw) {
  ImDrawList dl(ImGui::GetDrawListSharedData());
  dl._ResetForNewFrame();
  dl.PushTexture(ImGui::GetIO().Fonts->TexRef);
  dl.PushClipRect(ImVec2(-4000, -4000), ImVec2(4000, 4000));
  draw(&dl);
  Seen s;
  for (const ImDrawVert& v : dl.VtxBuffer) {
    s.lo = ImVec2(std::min(s.lo.x, v.pos.x), std::min(s.lo.y, v.pos.y));
    s.hi = ImVec2(std::max(s.hi.x, v.pos.x), std::max(s.hi.y, v.pos.y));
    ++s.points;
  }
  return s;
}
Seen sign(Sign k, float sp) { return seen([&](ImDrawList* dl) { scoreglyphs::draw(dl, k, ImVec2(300, 200), sp, IM_COL32_WHITE); }); }
// One row of a sign as it reaches the screen, `up` staff spaces over its place: the ink of each device pixel, 0 to 255.
// Empty when the sign does not stand on whole device pixels.
std::vector<int> row(Sign k, float sp, float dpp, float up) {
  ImDrawList dl(ImGui::GetDrawListSharedData());
  dl._ResetForNewFrame();
  dl.PushTexture(ImGui::GetIO().Fonts->TexRef);
  dl.PushClipRect(ImVec2(-4000, -4000), ImVec2(4000, 4000));
  scoreglyphs::draw(&dl, k, ImVec2(300.3f, 200.4f), sp, IM_COL32_WHITE);
  std::vector<int> out;
  if (dl.VtxBuffer.Size != 4) return out;
  const ImDrawVert &a = dl.VtxBuffer[0], &b = dl.VtxBuffer[2];
  const ImTextureData* tex = ImGui::GetIO().Fonts->TexData;
  const float w = (b.uv.x - a.uv.x) * static_cast<float>(tex->Width), h = (b.uv.y - a.uv.y) * static_cast<float>(tex->Height);
  auto off = [](float v) { return std::fabs(v - std::round(v)) > 0.02f; };
  if (off(a.pos.x * dpp) || off(a.pos.y * dpp) || std::fabs((b.pos.x - a.pos.x) * dpp - w) > 0.02f || std::fabs((b.pos.y - a.pos.y) * dpp - h) > 0.02f) return out;
  const int y = static_cast<int>(std::floor((200.4f - up * sp - a.pos.y) * dpp)), x0 = static_cast<int>(std::lround(a.uv.x * static_cast<float>(tex->Width))), y0 = static_cast<int>(std::lround(a.uv.y * static_cast<float>(tex->Height)));
  for (int x = 0; x < static_cast<int>(std::lround(w)); ++x) {
    const unsigned char* px = static_cast<const unsigned char*>(const_cast<ImTextureData*>(tex)->GetPixelsAt(x0 + x, y0 + y));
    out.push_back(tex->BytesPerPixel == 4 ? px[3] : px[0]);
  }
  return out;
}
bool near(float a, float b, float by = 1.01f) { return std::abs(a - b) <= by; }  // (a pixel: the glyph's own edge)
void save(const std::string& path, const Bytes& b, size_t n) { std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(n)); }

}  // namespace

int main(int argc, char** argv) {
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  io.DisplaySize = ImVec2(800, 600);
  io.IniFilename = nullptr;
  io.Fonts->AddFontDefault();
  const std::string dir = std::filesystem::temp_directory_path().string() + "/gridline_k560_musicfont_";
  auto frame = [&] { ImGui::NewFrame(); };

  frame();
  Seen before[kSigns];
  for (int i = 0; i < kSigns; ++i) before[i] = sign(static_cast<Sign>(i), 10.0f);
  ImGui::EndFrame();
  expect(scoreglyphs::standIn(), "no font: stand-ins");
  for (const Seen& s : before) expect(s.points > 0, "every stand-in draws something");

  std::vector<Box> boxes;
  for (int i = 0; i < kSigns; ++i)
    if (static_cast<Sign>(i) != Sign::Natural) boxes.push_back({scoreglyphs::codePoint(static_cast<Sign>(i)), 40, -kSpace, 40 + 2 * kSpace, kSpace * 3});
  boxes.push_back({0xE242, 0, -kSpace, kSpace, 0});  // two flags up as one sign; three are not there
  std::sort(boxes.begin(), boxes.end(), [](const Box& a, const Box& b) { return a.cp < b.cp; });  // (the table is searched)
  const Bytes font = makeFont(boxes);
  save(dir + "short.otf", font, font.size() / 2);
  save(dir + "text.otf", Bytes{'n', 'o', 't', ' ', 'a', ' ', 'f', 'o', 'n', 't', ' ', 'a', 't', ' ', 'a', 'l', 'l'}, 17);
  expect(!scoreglyphs::loadFont(dir + "missing.otf") && !scoreglyphs::loadFont(dir + "short.otf") && !scoreglyphs::loadFont(dir + "text.otf"), "missing, cut short or no font: refused");
  expect(scoreglyphs::standIn(), "and the stand-ins stay");
  save(dir + "ok.otf", font, font.size());
  expect(scoreglyphs::loadFont(dir + "ok.otf") && !scoreglyphs::standIn(), "a music font loads");

  frame();
  for (float sp : {7.0f, 10.0f, 23.5f})
    for (int i = 0; i < kSigns; ++i) {
      const Sign k = static_cast<Sign>(i);
      const std::string what = "sign " + std::to_string(i) + " at " + std::to_string(sp);
      const Seen s = sign(k, sp);
      if (k == Sign::Natural) {
        if (sp == 10.0f) expect(!scoreglyphs::fromFont(k) && s.points == before[i].points && near(s.lo.x, before[i].lo.x, 0.01f) && near(s.hi.y, before[i].hi.y, 0.01f), "a sign the font lacks: the stand-in, as before");
        continue;
      }
      const bool flag = k == Sign::FlagUp || k == Sign::FlagDown;
      const float left = flag ? 300.0f + 0.16f * sp : 300.0f - sp, base = 200.0f - (k == Sign::RestWhole ? sp : 0.0f);
      expect(scoreglyphs::fromFont(k) && s.points == 4, (what + ": from the font").c_str());
      expect(near(s.lo.x, left) && near(s.hi.x, left + 2 * sp), (what + ": across").c_str());
      expect(near(s.lo.x, std::round(s.lo.x), 0.01f) && near(s.lo.y, std::round(s.lo.y), 0.01f), (what + ": on whole pixels, so it is sharp").c_str());
      expect(near(s.lo.y, base - 3 * sp) && near(s.hi.y, base + sp), (what + ": up and down").c_str());
    }
  const auto flags = [&](int n) { return seen([&](ImDrawList* dl) { scoreglyphs::flags(dl, true, n, ImVec2(300, 200), 10.0f, IM_COL32_WHITE); }).points; };
  expect(flags(0) == 0 && flags(1) == 4 && flags(2) == 4, "two flags are the font's one sign");
  expect(flags(3) == 12, "a flag count the font lacks: its single flags, one below the other");
  ImGui::EndFrame();

  // The music font itself, once it is here: it has every sign.
  if (const std::string real = argc > 1 ? std::string(argv[1]) + "/Bravura.otf" : std::string(); !real.empty() && std::filesystem::exists(real)) {
    expect(scoreglyphs::loadFont(real), "Bravura loads");
    for (int i = 0; i < kSigns; ++i) expect(scoreglyphs::fromFont(static_cast<Sign>(i)), ("Bravura has sign " + std::to_string(i)).c_str());
    // The uprights of a sharp, natural and flat on whole pixels: dark or nothing, no grey beside them, all equally wide.
    for (const float dpp : {1.0f, 1.25f, 1.5f, 2.0f}) {
      io.DisplayFramebufferScale = ImVec2(dpp, dpp);
      ImGui::NewFrame();
      ImGui::Begin("signs");  // (signs are baked for the screen of the window they are in)
      for (const float sp : {5.0f, 6.67f, 8.0f, 9.6f, 11.52f, 16.0f}) {
        struct Row { Sign sign; float up; size_t uprights; };
        for (const Row& r : {Row{Sign::Sharp, 1.03f, 2}, Row{Sign::Natural, 1.0f, 1}, Row{Sign::Natural, 0.02f, 2}, Row{Sign::Flat, 1.2f, 1}}) {
          if ((r.up < 0.5f && sp * dpp < 16.0f) || sp * dpp < 6.0f) continue;  // (a row clear of the crossbars is lower than a pixel)
          const std::vector<int> px = row(r.sign, sp, dpp, r.up);
          std::vector<int> widths;
          int grey = 0;
          std::string shown;
          for (size_t i = 0; i < px.size(); ++i) {
            shown += " " + std::to_string(px[i]);
            grey += px[i] > 24 && px[i] < 231;
            if (px[i] < 231) continue;
            if (i && px[i - 1] >= 231) ++widths.back(); else widths.push_back(1);
          }
          const bool ok = grey == 0 && widths.size() == r.uprights && std::equal(widths.begin() + (widths.empty() ? 0 : 1), widths.end(), widths.begin());
          if (!ok) std::printf("#   ink:%s\n", shown.c_str());
          expect(ok, ("the uprights of sign " + std::to_string(static_cast<int>(r.sign)) + " are sharp at " + std::to_string(sp) + " and " + std::to_string(dpp) + " pixels").c_str());
        }
      }
      ImGui::End();
      ImGui::EndFrame();
    }
    io.DisplayFramebufferScale = ImVec2(1, 1);
  }
  // Another window of the program with an atlas of its own (two Gridline plugins open): each has its own font or none.
  ImGuiContext* first = ImGui::GetCurrentContext();
  ImGuiContext* second = ImGui::CreateContext();
  ImGui::SetCurrentContext(second);
  ImGui::GetIO().Fonts->AddFontDefault();
  expect(scoreglyphs::standIn(), "a second atlas has no font of the first");
  expect(scoreglyphs::loadFont(dir + "ok.otf") && !scoreglyphs::standIn(), "and loads its own");
  ImGui::DestroyContext(second);
  ImGui::SetCurrentContext(first);
  expect(!scoreglyphs::standIn(), "the first keeps its font when the second closes");
  for (const char* f : {"short.otf", "text.otf", "ok.otf"}) std::filesystem::remove(dir + f);
  ImGui::DestroyContext();
  return finish();
}
