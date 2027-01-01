// Gridline — K-560: the flat and sharp signs in the interface fonts (app/TextSigns.h): there, narrow, and nothing else changed.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include "Check.h"
#include "app/TextSigns.h"

namespace {
std::vector<unsigned char> read(const std::string& path) {
  std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
float wide(ImFont* f, float size, const char* text) { return f->CalcTextSizeA(size, 1e9f, 0, text).x; }
bool has(ImFont* f, float size, ImWchar c) { return f->GetFontBaked(size)->FindGlyphNoFallback(c) != nullptr; }
}  // namespace

int main(int argc, char** argv) {
  const std::string fonts = argc > 1 ? argv[1] : "assets/fonts";
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  io.DisplaySize = ImVec2(800, 600);
  io.IniFilename = nullptr;
  for (const auto& [file, size] : {std::pair<const char*, float>{"Inter-Regular.ttf", 14.0f}, {"Inter-SemiBold.ttf", 14.0f}, {"Inter-Bold.ttf", 20.0f}}) {
    const std::string name = file;
    ImFont* plain = io.Fonts->AddFontFromFileTTF((fonts + "/" + name).c_str(), size);
    ImFont* with = io.Fonts->AddFontFromFileTTF((fonts + "/" + name).c_str(), size);
    if (!plain || !with) { expect(false, (name + ": opens").c_str()); continue; }
    const std::vector<unsigned char> mono = read(fonts + (name.find("Bold") != std::string::npos ? "/JetBrainsMono-Bold.ttf" : "/JetBrainsMono-Regular.ttf"));
    const bool added = gl::textsigns::add(*io.Fonts, mono, size);
    ImGui::NewFrame();
    expect(!has(plain, size, 0x266D) && !has(plain, size, 0x266F), (name + ": has no signs of its own").c_str());
    expect(added, (name + ": takes them").c_str());
    expect(has(with, size, 0x266D) && has(with, size, 0x266F), (name + ": then has both").c_str());
    expect(!has(with, size, 0x266E) && !has(with, size, 0x2500), (name + ": and nothing else of that font").c_str());
    for (const float at : {size, size * 2}) {
      const float flat = wide(with, at, "\xE2\x99\xAD"), sharp = wide(with, at, "\xE2\x99\xAF");
      expect(flat > at * 0.2f && flat <= at * 0.5f && sharp > at * 0.2f && sharp <= at * 0.5f, (name + ": as narrow as a letter").c_str());
      expect(wide(with, at, "F#m7 Bb") == wide(plain, at, "F#m7 Bb"), (name + ": other text is as wide as before").c_str());
    }
    ImGui::EndFrame();
  }
  expect(!gl::textsigns::add(*io.Fonts, {}, 14.0f), "no font file: refused, the text stays as it was");
  ImGui::DestroyContext();
  return finish();
}
