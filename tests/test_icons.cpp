// Gridline — Q-13 tests: the SVG icon atlas. Every ui::Icon has an embedded
// SVG that parses and rasterises; the atlas packs them at the exact device
// size; drawing never rasterises an icon twice; a scale / density change
// clears the atlas and rasterises again at the new size; straight strokes land
// on whole pixels at 1x.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "../src/app/Widgets.h"
#include "../src/app/icons/IconAtlas.h"
#include "../src/app/icons/IconTexture.h"
#include "../src/app/icons/Wordmark.h"
#include "../third_party/imgui/imgui_internal.h"
#include "Check.h"

using namespace gl;

namespace {
int coverage(const std::vector<uint8_t>& a) {
  int n = 0;
  for (uint8_t v : a) n += v > 0;
  return n;
}
// Rows (of a px-wide bitmap) that are fully opaque across at least `run` texels.
int solidRows(const std::vector<uint8_t>& a, int px, int run) {
  int rows = 0;
  for (int y = 0; y < px; ++y) {
    int best = 0, cur = 0;
    for (int x = 0; x < px; ++x) {
      cur = a[static_cast<size_t>(y) * px + x] >= 250 ? cur + 1 : 0;
      best = std::max(best, cur);
    }
    rows += best >= run;
  }
  return rows;
}
}  // namespace

int main() {
  {  // J-77: tool strip icons are sized like the top-bar toggles (metronome etc.)
    expect(icons::toggleIconBox(28.0f) == 16.0f, "top-bar toggle (28 px button): 16 px icon box");
    expect(icons::toolIconBox(24.0f) == 16.0f, "tool strip (24 px button): 16 px icon box");
    expect(icons::toolIconBox(24.0f) == icons::toggleIconBox(28.0f), "tool icons match the top-bar toggles");
    expect(icons::toolIconBox(24.0f) < 20.0f, "tool icons are smaller than before (20 px)");
    expect(icons::toolIconBox(32.0f) == 20.0f && icons::toolIconBox(36.0f) == 24.0f, "larger strips keep the proportion on standard sizes");
    expect((24.0f - icons::toolIconBox(24.0f)) * 0.5f == 4.0f, "4 px clear around the glyph in a 24 px button");
  }
  int n = 0;
  const icons::SvgSource* svgs = icons::embeddedSvgs(&n);
  expect(n >= 50, "the icon set is embedded");

  // ---- every referenced icon exists, and every vendored SVG is referenced ----
  {
    std::set<std::string> used;
    bool all = true;
    for (int i = 0; i < static_cast<int>(ui::Icon::Count); ++i) {
      const char* name = ui::iconSvgName(static_cast<ui::Icon>(i));
      if (!name || !icons::findSvg(name)) {
        std::printf("# missing SVG for icon %d (%s)\n", i, name ? name : "null");
        all = false;
      } else {
        used.insert(name);
      }
    }
    expect(all, "every ui::Icon maps to an embedded SVG");
    // The track icon set (core/TrackIconSet: mixer, playlist and channel icons) uses the track-* SVGs by name.
    for (int i = 0; i < n; ++i)
      if (std::string(svgs[i].name).rfind("track-", 0) == 0) used.insert(svgs[i].name);
    // K-450: the plugin icons (plugin-<id>.svg) are drawn by plugin type (app/PluginIcons.h).
    for (int i = 0; i < n; ++i)
      if (std::string(svgs[i].name).rfind("plugin-", 0) == 0) used.insert(svgs[i].name);
    // Icons drawn by name: GL_ICON_LABEL("<name>", ...) in a label (the Notes editor's toolbar and menus) and
    // a pack's own glyph constant (kGlyph = "<name>", Scribe's note canvas).
    {
      const std::regex named(R"re((?:GL_ICON_LABEL\(|Glyph = )"([a-z0-9-]+)")re");
      for (const auto& e : std::filesystem::recursive_directory_iterator("src")) {
        const std::string ext = e.path().extension().string();
        if (!e.is_regular_file() || (ext != ".cpp" && ext != ".h" && ext != ".inc")) continue;
        std::ifstream f(e.path());
        std::stringstream ss;
        ss << f.rdbuf();
        const std::string text = ss.str();
        for (std::sregex_iterator it(text.begin(), text.end(), named), end; it != end; ++it) used.insert((*it)[1].str());
      }
    }
    bool none = true;
    for (int i = 0; i < n; ++i)
      if (!used.count(svgs[i].name)) {
        std::printf("# unused SVG %s\n", svgs[i].name);
        none = false;
      }
    expect(none, "only the icons in use are vendored");
    // The source files are the ones embedded (assets/icons/ui/<stem>.svg).
    bool files = true;
    for (int i = 0; i < n; ++i) {
      std::ifstream f(std::string("assets/icons/ui/") + svgs[i].name + ".svg");
      std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
      files = files && text == svgs[i].svg;
    }
    expect(files, "embedded SVGs match assets/icons/ui");
    {  // K-600 (user 12-22): the Arpeggiator's seven directions are SVG files, none is drawn from lines and triangles
      std::ifstream f("src/packs/modulation/notefx_arp_ui.cpp");
      const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
      expect(!text.empty() && !std::regex_search(text, std::regex("->Add(Line|Triangle|Polyline|Circle|Rect)")), "Arpeggiator: no icon drawn in code");
      std::set<std::string> dirs;
      for (const char* k : {"arp-up", "arp-down", "arp-up-down", "arp-down-up", "arp-random", "arp-played", "arp-chord"})
        if (icons::findSvg(k)) dirs.insert(k);
      expect(dirs.size() == 7, "Arpeggiator: seven directions, seven SVG icons");
    }
    // Tool strip family: distinct glyphs (the playback tool is not the transport play).
    std::set<std::string> tools;
    for (ui::Icon t : {ui::Icon::ToolDraw, ui::Icon::ToolPaint, ui::Icon::ToolDelete, ui::Icon::ToolMute, ui::Icon::ToolSlip,
                       ui::Icon::ToolSlice, ui::Icon::ToolSelect, ui::Icon::ToolZoom, ui::Icon::ToolPlay, ui::Icon::ToolDetune,
                       ui::Icon::ToolSnap})
      tools.insert(ui::iconSvgName(t));
    expect(tools.size() == 11, "eleven distinct tool glyphs");
    expect(std::string(ui::iconSvgName(ui::Icon::ToolPlay)) != ui::iconSvgName(ui::Icon::Play), "playback tool differs from transport play");
    expect(std::string(ui::iconSvgName(ui::Icon::Eye)) != ui::iconSvgName(ui::Icon::EyeOff), "eye toggle: two states");
  }

  // ---- rasterisation: every SVG parses and draws inside its box ----
  {
    bool ok = true;
    for (int i = 0; i < n; ++i) {
      std::vector<uint8_t> a;
      for (int px : {16, 20, 24, 32, 48}) {
        const bool r = icons::rasterize(svgs[i].svg, px, icons::strokePx(static_cast<float>(px), 1.0f), a);
        const int cov = coverage(a);
        // K-450: a plugin icon is a tile filling its box (test_plugin_icons checks its pictogram shows).
        const bool tile = std::string(svgs[i].name).rfind("plugin-", 0) == 0;
        if (!r || a.size() != static_cast<size_t>(px * px) || cov < px || cov > (tile ? px * px : px * px * 9 / 10)) {
          std::printf("# %s at %d px: parsed %d, coverage %d\n", svgs[i].name, px, r, cov);
          ok = false;
        }
      }
    }
    expect(ok, "every SVG rasterises at 16 / 20 / 24 / 32 / 48 px");
    std::vector<uint8_t> a;
    expect(!icons::rasterize("<svg", 16, 1.5f, a) || coverage(a) == 0, "broken SVG text draws nothing");
    expect(icons::strokePx(16, 1) == 1.5f && icons::strokePx(24, 1) == 2.0f && icons::strokePx(16, 2) == 3.0f,
           "stroke: 1.5 px at 16, 2 px at 24, scaled with density");
  }

  // ---- K-3: every icon's ink lies inside its box (nothing cut off) ----
  // Ink bounds (each shape's exact geometry, stroked shapes widened by half the
  // stroke drawn at that size) against the 24-unit box at the smallest track
  // icon size (12), a common one (16) and the largest (64); then the bitmaps at
  // 16 and 64: no edge row or column is solid ink (a shape that runs past the
  // box shows there as a cut, fully covered border line).
  {
    bool inside = true, edges = true;
    for (int i = 0; i < n; ++i) {
      for (int px : {12, 16, 64}) {
        float bb[4] = {0, 0, 0, 0};
        const float strokeUnits = icons::strokePx(static_cast<float>(px), 1.0f) * 24.0f / static_cast<float>(px);
        if (!icons::inkBounds(svgs[i].svg, strokeUnits, bb)) continue;
        if (std::min(bb[0], bb[1]) < -0.01f || std::max(bb[2], bb[3]) > 24.01f) {
          std::printf("# %s at %d px: ink x %.2f..%.2f, y %.2f..%.2f leaves the 24-unit box\n", svgs[i].name, px, bb[0], bb[2], bb[1], bb[3]);
          inside = false;
        }
        if (px == 12) continue;
        std::vector<uint8_t> a;
        icons::rasterize(svgs[i].svg, px, icons::strokePx(static_cast<float>(px), 1.0f), a);
        if (a.size() != static_cast<size_t>(px * px)) continue;
        auto solidLine = [&](bool row, int k) {
          int run = 0, best = 0;
          for (int j = 0; j < px; ++j) {
            const uint8_t v = row ? a[static_cast<size_t>(k) * px + j] : a[static_cast<size_t>(j) * px + k];
            best = std::max(best, run = v >= 250 ? run + 1 : 0);
          }
          return best >= std::max(3, px / 5);
        };
        // K-450: a plugin icon is a tile that fills its box by design (its edges land on whole pixels).
        const bool tile = std::string(svgs[i].name).rfind("plugin-", 0) == 0;
        if (!tile && (solidLine(true, 0) || solidLine(true, px - 1) || solidLine(false, 0) || solidLine(false, px - 1))) {
          std::printf("# %s at %d px: solid ink along the box edge (cut off)\n", svgs[i].name, px);
          edges = false;
        }
      }
    }
    // GRIDLINE_ICON_SHEET=<file.pgm>: a contact sheet of every icon at 12 and 64 px (dark ink on
    // white, each box outlined in grey one texel outside it), to look over by eye.
    if (const char* sheet = std::getenv("GRIDLINE_ICON_SHEET")) {
      const int cols = 16, cell = 12 + 64 + 12, rows = (n + cols - 1) / cols, W = cols * cell, H = rows * 72;
      std::vector<uint8_t> img(static_cast<size_t>(W) * H, 255);
      for (int i = 0; i < n; ++i) {
        const int ox = (i % cols) * cell + 4, oy = (i / cols) * 72 + 4;
        int x0 = ox;
        for (int px : {12, 64}) {
          std::vector<uint8_t> a;
          icons::rasterize(svgs[i].svg, px, icons::strokePx(static_cast<float>(px), 1.0f), a);
          for (int k = -1; k <= px; ++k)
            for (int e : {-1, px}) {
              img[static_cast<size_t>(oy + e) * W + x0 + k] = 170;
              img[static_cast<size_t>(oy + k) * W + x0 + e] = 170;
            }
          for (int y = 0; y < px && a.size() == static_cast<size_t>(px * px); ++y)
            for (int x = 0; x < px; ++x) img[static_cast<size_t>(oy + y) * W + x0 + x] = static_cast<uint8_t>(255 - a[static_cast<size_t>(y) * px + x]);
          x0 += px + 4;
        }
      }
      if (FILE* f = std::fopen(sheet, "wb")) {
        std::fprintf(f, "P5\n%d %d\n255\n", W, H);
        std::fwrite(img.data(), 1, img.size(), f);
        std::fclose(f);
      }
    }
    expect(inside, "every icon's ink (stroke included) stays inside its 24-unit box at 12, 16 and 64 px");
    expect(edges, "no icon is cut by its box edge at 16 and 64 px");
    float bb[4] = {0, 0, 0, 0};
    expect(icons::inkBounds(icons::findSvg("track-snare"), 2.0f, bb) && bb[3] <= 21.0f && bb[1] >= 3.0f && bb[3] - 12.0f <= 12.0f - bb[1] + 0.5f,
           "snare drum: the shell's bottom curve sits inside the box, the drum centred (K-3)");
  }

  // ---- crisp straight strokes at 1x (grid fitting) ----
  {
    std::vector<uint8_t> a;
    icons::rasterize(icons::findSvg("menu"), 16, icons::strokePx(16, 1), a);
    expect(solidRows(a, 16, 10) == 3, "menu at 16 px: three solid bars");
    icons::rasterize(icons::findSvg("minus"), 24, icons::strokePx(24, 1), a);
    expect(solidRows(a, 24, 12) == 2, "minus at 24 px: a 2 px solid bar");
    icons::rasterize(icons::findSvg("slip"), 20, icons::strokePx(20, 1), a);
    int solidCols = 0;
    for (int x = 0; x < 20; ++x) {
      int run = 0, best = 0;
      for (int y = 0; y < 20; ++y) best = std::max(best, run = a[static_cast<size_t>(y) * 20 + x] >= 170 ? run + 1 : 0);
      solidCols += best >= 10;
    }
    expect(solidCols >= 2, "slip at 20 px: both clip edges are even, strong columns (grid fitted)");
  }

  // ---- the atlas: packing, sizes, scale changes ----
  {
    icons::Atlas at;
    bool ok = true;
    for (int i = 0; i < n; ++i)
      for (float s : {16.0f, 20.0f, 24.0f}) {
        const icons::Atlas::Rect* r = at.get(i, s);
        ok = ok && r && r->size == static_cast<int>(s) && r->x >= 1 && r->y >= 1 && r->x + r->size < icons::Atlas::kPage &&
             r->y + r->size < icons::Atlas::kPage;
      }
    expect(ok, "atlas builds: every icon at 16 / 20 / 24 px fits");
    expect(at.rasterCount() == n * 3 && at.entryCount() == n * 3, "one rasterisation per icon and size");
    for (int i = 0; i < n; ++i) at.get(i, 20.0f);
    expect(at.rasterCount() == n * 3, "a cached icon is never rasterised again");
    // No overlap between packed rects (pad included).
    std::vector<icons::Atlas::Rect> rs;
    for (int i = 0; i < n; ++i) rs.push_back(*at.get(i, 24.0f));
    bool disjoint = true;
    for (size_t i = 0; i < rs.size(); ++i)
      for (size_t j = i + 1; j < rs.size(); ++j)
        if (rs[i].page == rs[j].page && rs[i].x < rs[j].x + rs[j].size + 1 && rs[j].x < rs[i].x + rs[i].size + 1 &&
            rs[i].y < rs[j].y + rs[j].size + 1 && rs[j].y < rs[i].y + rs[i].size + 1)
          disjoint = false;
    expect(disjoint, "packed icons never overlap");
    const int before = at.rasterCount();
    expect(!at.setDensity(1.0f), "same density: atlas kept");
    expect(at.setDensity(1.5f) && at.entryCount() == 0 && at.resetCount() == 1, "density 1.5: atlas cleared");
    const icons::Atlas::Rect* r = at.get("pencil", 16.0f);
    expect(r && r->size == 24 && at.rasterCount() == before + 1, "16 px icon at 1.5x: rasterised again at 24 device px");
    at.setDensity(2.0f);
    r = at.get("pencil", 16.0f);
    expect(r && r->size == 32, "16 px icon at 2x: 32 device px");
    expect(at.get("no-such-icon", 16.0f) == nullptr, "unknown icon: nothing");
  }

  // ---- drawing through ImGui (headless): no per-frame rasterisation ----
  {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;  // headless: textures are never uploaded
    io.DisplaySize = ImVec2(800, 600);
    io.DeltaTime = 1.0f / 60.0f;
    auto frame = [&](float density) {
      io.DisplayFramebufferScale = ImVec2(density, density);
      ImGui::NewFrame();
      ImDrawList* dl = ImGui::GetForegroundDrawList();
      for (int i = 0; i < n; ++i)  // every embedded icon (ui::Icon and the track icon set)
        icons::draw(dl, svgs[i].name, ImVec2(20.0f + (i % 200) * 3.3f, 40.0f + (i / 200) * 24.0f), 20.0f,
                    IM_COL32_WHITE);
      ImGui::Render();
    };
    // The atlas installs the glyph hook (ImGui's own arrows, checks, crosses as
    // SVG icons); ImGui's implicit debug window would draw them from frame 2,
    // so this count covers icons::draw alone.
    icons::atlas();
    expect(ImGui::GetCurrentContext()->GlyphHook != nullptr, "the atlas installs ImGui's glyph hook");
    ImGui::GetCurrentContext()->GlyphHook = nullptr;
    frame(1.0f);
    icons::Atlas& at = icons::atlas();
    const int first = at.rasterCount();
    expect(first == n, "first frame: each icon rasterised once");
    for (int k = 0; k < 5; ++k) frame(1.0f);
    expect(at.rasterCount() == first, "later frames: no rasterisation");
    expect(icons::textureCount() >= 1 && ImGui::GetCurrentContext()->UserTextures.Size == icons::textureCount(),
           "atlas pages registered as ImGui textures");
    // Quads land on whole device pixels with texels mapped 1:1.
    bool snapped = true;
    for (const ImDrawVert& v : ImGui::GetDrawData()->CmdLists[0]->VtxBuffer)
      snapped = snapped && v.pos.x == std::round(v.pos.x) && v.pos.y == std::round(v.pos.y);
    expect(snapped, "1x: icon quads on whole pixels");
    frame(1.5f);
    expect(at.resetCount() == 1 && at.rasterCount() == first + n, "UI scale 1.5: every icon rasterised again, once");
    snapped = true;
    for (const ImDrawVert& v : ImGui::GetDrawData()->CmdLists[0]->VtxBuffer)
      snapped = snapped && std::fabs(v.pos.x * 1.5f - std::round(v.pos.x * 1.5f)) < 1e-3f &&
                std::fabs(v.pos.y * 1.5f - std::round(v.pos.y * 1.5f)) < 1e-3f;
    expect(snapped, "1.5x: icon quads on whole device pixels");
    frame(1.5f);
    frame(1.5f);
    expect(at.rasterCount() == first + n, "1.5x: later frames reuse the atlas");
    frame(2.0f);
    expect(at.resetCount() == 2 && at.rasterCount() == first + 2 * n, "2x: rasterised again for the new density");
    // The page textures hold white texels with the icon coverage in alpha (tinted by the vertex colour).
    ImTextureData* t = ImGui::GetCurrentContext()->UserTextures[0];
    bool white = true;
    int lit = 0;
    for (int i = 0; i < t->Width * t->Height; ++i) {
      const unsigned char* p = static_cast<unsigned char*>(t->GetPixels()) + i * 4;
      lit += p[3] > 0;
      white = white && (p[3] == 0 || (p[0] == 255 && p[1] == 255 && p[2] == 255));
    }
    expect(white && lit > 0, "page texture: white + alpha");
    // K-291: on a layout switch frame (deferring) a size not made yet is not rasterised (a few ms
    // each): the largest size made stands in, scaled, and serviceDeferred makes it afterwards.
    {
      const int before = at.rasterCount();
      icons::setDeferFits(true);
      io.DisplayFramebufferScale = ImVec2(2.0f, 2.0f);
      ImGui::NewFrame();
      ImDrawList* dl = ImGui::GetForegroundDrawList();
      const int vtx0 = dl->VtxBuffer.Size;
      icons::draw(dl, svgs[0].name, ImVec2(100, 100), 40.0f, IM_COL32_WHITE);  // made at 20 px only
      const int stoodIn = dl->VtxBuffer.Size - vtx0;
      ImGui::Render();
      icons::setDeferFits(false);
      expect(at.rasterCount() == before && icons::deferredCount() >= 1 && stoodIn > 0,
             "K-291: deferring, a new size is put off and the size already made stands in");
      int rounds = 0;
      while (icons::deferredCount() > 0 && rounds++ < 100) icons::serviceDeferred(50.0);
      expect(icons::deferredCount() == 0 && at.rasterCount() == before + 1 && at.find(at.indexOf(svgs[0].name), 40.0f) != nullptr,
             "K-291: serviceDeferred makes the put-off size once");
    }
    ImGui::DestroyContext();
  }

  // ---- a window that closes takes its icons and wordmarks with it (each plugin window has a context of its own) ----
  {
    static long long live = 0;  // bytes ImGui holds now
    ImGuiMemAllocFunc oldAlloc;
    ImGuiMemFreeFunc oldFree;
    void* oldUser;
    ImGui::GetAllocatorFunctions(&oldAlloc, &oldFree, &oldUser);
    ImGui::SetAllocatorFunctions(
        [](size_t size, void*) -> void* {
          auto* p = static_cast<size_t*>(std::malloc(size + 16));
          if (!p) return nullptr;
          *p = size;
          live += static_cast<long long>(size);
          return reinterpret_cast<char*>(p) + 16;
        },
        [](void* p, void*) {
          if (!p) return;
          auto* q = reinterpret_cast<size_t*>(static_cast<char*>(p) - 16);
          live -= static_cast<long long>(*q);
          std::free(q);
        });
    auto window = [&](bool draws, std::vector<ImGuiContext*>* keep) {
      ImGuiContext* c = ImGui::CreateContext();
      ImGui::SetCurrentContext(c);
      ImGuiIO& io = ImGui::GetIO();
      io.IniFilename = nullptr;
      io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
      io.DisplaySize = ImVec2(400, 300);
      io.DeltaTime = 1.0f / 60.0f;
      bool drew = true;
      for (float density : {1.0f, 2.0f}) {  // (a density change retires the wordmarks made before it)
        io.DisplayFramebufferScale = ImVec2(density, density);
        ImGui::NewFrame();
        if (draws) {
          icons::draw(ImGui::GetForegroundDrawList(), svgs[0].name, ImVec2(20, 20), 20.0f, IM_COL32_WHITE);
          drew = icons::wordmark::draw(ImGui::GetForegroundDrawList(), "suite", ImVec2(40, 20), 24.0f, {IM_COL32_WHITE, IM_COL32_WHITE, IM_COL32_WHITE}) && drew;
          drew = drew && icons::textureCount() >= 1 && icons::wordmark::cachedCount() == 1;
        }
        ImGui::Render();
      }
      if (keep) keep->push_back(c);
      else ImGui::DestroyContext(c);
      return drew;
    };
    window(false, nullptr);
    const long long before = live;
    window(false, nullptr);
    expect(live == before, "a window that drew nothing leaves nothing behind");
    std::vector<ImGuiContext*> open;
    bool drew = true;
    for (int i = 0; i < 5; ++i) drew = window(true, &open) && drew;
    expect(drew, "five open windows each draw icons and a wordmark of their own");
    ImGui::SetCurrentContext(open[4]);
    const long long all = live;
    ImGui::DestroyContext(open[0]);  // not the current one: the other four keep theirs
    ImGui::SetCurrentContext(open[4]);
    expect(icons::textureCount() >= 1 && icons::wordmark::cachedCount() == 1, "closing one window leaves another's icons and wordmarks");
    expect(all - live > 4LL * icons::Atlas::kPage * icons::Atlas::kPage, "a closed window's icon page is freed at once");
    for (int i = 1; i < 5; ++i) ImGui::DestroyContext(open[static_cast<size_t>(i)]);
    std::printf("# held after closing five windows: %lld bytes\n", live - before);
    expect(live == before, "closed windows leave no icon or wordmark textures behind");
    expect(window(true, nullptr) && live == before, "a new window draws them again, and leaves nothing either");
    ImGui::SetCurrentContext(nullptr);
    ImGui::SetAllocatorFunctions(oldAlloc, oldFree, oldUser);
  }
  return finish();
}
