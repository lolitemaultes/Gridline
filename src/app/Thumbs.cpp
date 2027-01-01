// Gridline — plugin editor thumbnails for the plugin picker. A child process
// (--make-thumbs, off-screen) opens every built-in instrument / effect on the
// default project, draws its editor once in a bare window at the top-left,
// reads those pixels back and stores a scaled PNG in <config>/thumbs/. The
// picker loads them lazily as textures.
#include <SDL.h>
#include "../core/ThreadName.h"
#include <SDL_opengl.h>
#include "GlEpoch.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cfloat>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>
#include <thread>
#include <vector>
#include "../core/Png.h"
#include "../host/PluginScan.h"
#include "App.h"
#include "BrowserUi.h"
#include "DisplayConfirm.h"
#include "CrowdCheck.h"
#include "ColourLog.h"
#include "LayoutAudit.h"
#include "LineInk.h"
#include "LookLint.h"
#include "LookMargins.h"
#include "PluginUI.h"
#include "Theme.h"
#include "ThemeSettings.h"
#include "ToggleLog.h"
#include "Viewports.h"
#include "Widgets.h"
#include "../core/Platform.h"
#include "../packs/modulation/modulation_ui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "imgui_hooks/ImGuiItemHook.h"
#include "../core/ClampSafe.h"

namespace gl::browserui {

namespace fs = std::filesystem;

namespace {

std::string readText(const char* path) {  // a whole small text file ("" when missing)
  std::string s;
  if (FILE* f = std::fopen(path, "rb")) {
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    std::fclose(f);
  }
  return s;
}

std::string safeName(const std::string& type) {
  std::string s;
  for (char c : type) s += std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_' ? c : '_';
  return s;
}

struct Tex {
  GLuint id = 0;
  ImVec2 size;
  bool tried = false;
};
std::map<std::string, Tex> textures;
std::atomic<uint64_t> texGeneration{0};
uint64_t seenGeneration = 0;

std::atomic<bool> runActive{false};

// ---- --make-thumbs mode ----
constexpr size_t kVariedMost = 8;  // K-539: pages of one editor that get a value pass
struct ThumbRun {
  bool on = false;
  std::vector<std::string> types;
  size_t idx = 0;
  int phase = 0;
  PluginTarget target;
  ObjectId channel = kNoId;
  ImVec2 pos, size;  // editor window rect (logical px)
  bool drawn = false;
  bool setup = false;  // the current plugin's channel / slot exists
  int written = 0;
  // Q-7 --layout-audit: every editor at three widths, issues to a TSV and contact sheets.
  std::string auditDir;
  int factor = 0;  // index into kAuditFactors
  audit::Report report;
  std::vector<png::Image> cells;
  std::string tsv;
  int editorsWithIssues = 0, issueCount = 0;
  // J-128 alignment findings (AlignCheck.h): alignment.tsv, per width.
  std::string alignTsv;
  int alignCount[3] = {0, 0, 0}, alignEditors = 0;
  // K-499 batch 4 (rest of #91): dials under the app's minimum knob (ui::KnobMinSize(), 22 px) at width x1, per
  // editor (small_dials.tsv). The shared knobs keep to the minimum, so these are the editors' own dials. A census
  // for the component library: nothing fails on it.
  std::string smallDialTsv = "type\tkind\tx\ty\tw\th\twhat\n";
  int smallDials = 0;
  std::vector<std::string> smallDialEditors;
  std::string ellipsisTsv;  // K-518 dev aid (GRIDLINE_AUDIT_ELLIPSIS): shortened text
  std::string headerEllipsisTsv;  // K-544 (coordinator 12-18): text a fit helper cut with "\u2026" in an editor's top band, width x1
  int headerEllipsis = 0;
  std::vector<std::string> headerEllipsisEditors;
  std::vector<align::Count> alignCounts;
  // J-92: parameter bindings (reads / bound controls per parameter) at width x1,
  // over the editor as drawn and with every choice / switch value in turn
  // (pages, modes).
  bool noteFx = false;
  audit::Bindings bind;
  std::string bindTsv;
  // --binding-crawl: after the three widths, every item of the editor is
  // clicked once (pages, tabs, selectors) while the bindings keep counting.
  bool crawl = false, crawling = false, crawled = false, collect = false;
  std::vector<ImVec2> clicks;
  std::vector<ImGuiID> clickIds;
  std::vector<uint8_t> clickRight;  // K-457: a right click (context menus) for the light audit
  size_t crawlIdx = 0;
  int crawlStep = 0;
  // K-457 --light-audit: every editor in Light, on its first page and after every click of the
  // crawl (pages, tabs, modes, drop-downs), checked for dark surfaces (lightcheck below).
  bool light = false;
  std::string lightTsv;
  std::map<std::string, std::vector<std::array<int, 4>>> lightAllow;  // type -> boxes x, y, w, h (true content: a picture of a record, ...)
  int lightEditors = 0, lightStates = 0, lightFailStates = 0;
  std::vector<std::string> lightFailTypes;
  bool lightTypeFailed = false;
  // K-457: a click that switched the app out of Light (a theme button inside an editor): named, counted as that
  // editor's failure, and Light is put back so the editors after it are still checked in Light.
  std::string themeFlips;
  int themeFlipCount = 0, lightReapplied = 0;
  int lightTypeStates = 0, lightTypePics = 0;
  std::string contrastTsv;  // K-457: text runs under 4.5:1 (under 3:1 fails)
  int contrastFailStates = 0, contrastLowRuns = 0;
  std::vector<std::string> contrastFailTypes;
  bool contrastTypeFailed = false;
  int contrastPics = 0;
  int lightDrawn = 0;  // K-490: frames the light audit had drawn (rasterized): a software OpenGL spends its time there
  // K-539 (user 12-15: "make sure that doesn't happen anywhere"): GRIDLINE_OVERLAP_CRAWL with --binding-crawl: text
  // over text, text cut by its clip rectangle and text a later fill paints over, on the first page AND in every
  // state the crawl opens (pages, tabs, modes, types). Each distinct finding once (overlap_crawl.tsv); anything not
  // in tests/overlap_allowlist.tsv (GRIDLINE_OVERLAP_ALLOW) fails the run.
  bool overlapCrawl = false;
  // K-536 (GRIDLINE_LOOK_LINT): the guideline check (LookLint.h) on each editor's first page and its header:
  // look_lint.tsv, and one "lookcount <type> <rule> <n>" line each.
  bool look = false;
  look::Input lookIn;
  std::string lookTsv = "type\trule\tat\tdetail\n", lookCounts;
  // words off the line of the control beside them (look::offLines), each once per editor, on the first page and, with the
  // overlap crawl, in every state it opens: look_lines.tsv
  std::string lookLineTsv = "type\toff_px\tat\ttext\tbeside\tstate\n";
  std::set<std::string> lookSeen;
  std::string marginTsv = "type\trule\thave_px\tneed_px\tat\titem\tbeside\tpart\tstate\n";  // K-619 (LookMargins.h): look_margins.tsv
  std::string overlapTsv = "type\tstate\trule\tat\ttext\tdetail\n";
  std::set<std::string> overlapSeen;
  std::set<std::string> overlapFailTypes;
  int overlapFindings = 0, overlapFails = 0, overlapStates = 0;
  // The crawl's guard (crawlSettle, crawlGuard): what a click set off outside the editor (crawl_windows.tsv).
  dispconf::Snapshot shown;             // the display settings before the editor's first click
  std::set<std::string> windowsBefore;  // the windows open before the editor's first click
  std::set<std::string> windowsSaid;    // the foreign ones already listed for this editor
  bool pressSeen = false;               // this click's press has reached the interface
  std::string guardTsv = "type\tclick\twhat\twindow\n";
  std::map<std::string, int> pagesLeft;  // type -> clicks that opened a page past kVariedMost (its controls were not varied)
  int guardForeign = 0, guardOwn = 0, guardPopup = 0, guardOutside = 0, guardPutBack = 0;
  int rebuilt = 0, rebuildWait = 0;     // editors set up again in mid-crawl (crawlRestore), and the frames it still takes to settle
  int settling = 0;                     // frames waited for the editor's size to settle
  float settledH = 0;
  size_t rebuiltFor = 0;                // the click (1..) it was last done for
  std::vector<align::Box> overlapNew;     // this state's new findings not allowed (editor px), for its picture
  std::map<std::string, int> overlapPics;  // pictures written per type (overlap_fail/)
  // K-544: buttons crowded on one row (gap above 0, under the group gap) or off their neighbour's centre line
  // (CrowdCheck.h), each distinct one once per editor, in every state the crawl opens (crowd_crawl.tsv). The test
  // compares the per-editor counts with tests/k544_crowd_baseline.tsv (shrink-only).
  std::string crowdTsv = "type\tstate\trule\toff_px\tat\tneighbour\twords\tneighbour_words\n";
  std::set<std::string> crowdSeen;
  std::map<std::string, std::array<int, 3>> crowdCounts;  // type -> crowd, centre, grid
  // K-539: lines through words (LineInk.h), with a chord sounding (an effect hears a synth's) and, page by page, every
  // continuous value at its ends too
  std::string lineTsv = "type\tstate\tkind\tword_at\thow\tline_at\tword\n";
  std::set<std::string> lineSeen;
  std::map<std::string, std::array<int, 3>> lineCounts;  // type -> curve, grid, frame
  std::vector<align::Box> lineNew;                       // this state's new ones (marked in its picture)
  std::map<std::string, int> linePics;
  double lineMs = 0;
  std::string unconfirmedTsv = "type\tstate\tword_at\tword\tnote\n";  // a fill's box touches the word, no other check agrees
  int unconfirmed = 0;
  ObjectId player = kNoId;  // the synth an effect hears
  struct Held {
    int k = 0;
    double v = 0;            // as it was
    int nth = 0, among = 1;  // its place among values of one name but for the number (band 1..7: spread, not all in one spot)
  };
  std::vector<Held> held;
  // K-539 value pass (after the crawl): every choice / switch parameter set to each of its values in turn (long lists
  // sampled), the editor checked two frames later, the value put back after the parameter's last one.
  struct Variant {
    int k = 0;
    double v = 0;
    bool restore = false;
    int ends = 0;  // 1: every continuous value at its most, 2: at its least, 3 and 4: by turns (-1: as they were)
  };
  std::vector<Variant> variants;
  bool varying = false;
  size_t varIdx = 0;
  int varStep = 0;
  std::vector<std::set<std::string>> seenPages;  // every page of the current editor the crawl reached (no cap)
  std::string pagesTsv = "type\tpages\tclicks\tstates\n";  // crawl_pages.tsv: type, pages reached, clicks made, states drawn
  int clicksMade = 0, clicksAstray = 0;  // every crawl's clicks, and those that did not land where they were aimed
  int statesBefore = 0;  // overlapStates when the current editor began
  std::vector<std::set<std::string>> variedPages;  // the text of each page a value pass ran on (first page + up to 7 the clicks open)
};
constexpr float kAuditFactors[3] = {1.0f, 1.5f, 2.0f};

// K-539: the overlap allowlist: type <TAB> rule <TAB> text (a substring of the run, "*" any) <TAB> why. A line without
// a reason is refused (it allows nothing and is reported).
struct OverlapAllow {
  std::string type, rule, text;
};
const std::vector<OverlapAllow>& overlapAllow() {
  static std::vector<OverlapAllow> v = [] {
    std::vector<OverlapAllow> out;
    const char* path = std::getenv("GRIDLINE_OVERLAP_ALLOW");
    if (!path) return out;
    FILE* f = std::fopen(path, "rb");
    if (!f) return out;
    char line[1024];
    while (std::fgets(line, sizeof line, f)) {
      std::string l = line;
      while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
      if (l.empty() || l[0] == '#') continue;
      std::vector<std::string> cells;
      size_t a = 0;
      for (size_t b; (b = l.find('\t', a)) != std::string::npos; a = b + 1) cells.push_back(l.substr(a, b - a));
      cells.push_back(l.substr(a));
      if (cells.size() < 4 || cells[3].empty()) {
        std::fprintf(stderr, "overlap allowlist: line without a reason refused: %s\n", l.c_str());
        continue;
      }
      out.push_back({cells[0], cells[1], cells[2]});
    }
    std::fclose(f);
    return out;
  }();
  return v;
}
bool overlapAllowed(const std::string& type, const std::string& rule, const std::string& text) {
  for (const OverlapAllow& a : overlapAllow())
    if ((a.type == "*" || a.type == type) && (a.rule == "*" || a.rule == rule) && (a.text == "*" || text.find(a.text) != std::string::npos)) return true;
  return false;
}
ThumbRun run;

// K-457: dark regions of a Light frame. A pixel is dark when its luma (Rec. 601) is under
// kDarkLuma, or when it is a neutral grey (channel spread under kGreySpread) under kGreyLuma: the
// Light theme's lowest surface role is about 0.8, so a grey slab below 0.7 is a dark-theme
// colour (a slate panel, a grey well), while a lit accent of the same luma is content. The frame is cut into kCell x kCell cells (logical px, framebuffer scale applied)
// and a cell is dark when at least 90 % of its pixels are. A region fails when it holds a block
// of 3 x 3 dark cells (24 x 24 px at 1x): a dark panel, well, display, knob body or switch, never
// a line of text, a glyph or a thin rule.
constexpr float kDarkLuma = 0.30f, kGreyLuma = 0.70f, kGreySpread = 0.15f;
constexpr int kCell = 8;
struct DarkRegion {
  int x0, y0, x1, y1;  // logical px in the image
};
std::vector<DarkRegion> darkRegions(const png::Image& img, float scale) {
  std::vector<DarkRegion> out;
  const int cell = std::max(1, static_cast<int>(static_cast<float>(kCell) * scale + 0.5f));
  const int cw = img.width / cell, ch = img.height / cell;
  if (cw < 3 || ch < 3) return out;
  std::vector<uint8_t> dark(static_cast<size_t>(cw) * static_cast<size_t>(ch), 0);
  for (int cy = 0; cy < ch; ++cy)
    for (int cx = 0; cx < cw; ++cx) {
      int n = 0;
      for (int y = cy * cell; y < (cy + 1) * cell; ++y)
        for (int x = cx * cell; x < (cx + 1) * cell; ++x) {
          const uint8_t* px = img.pixels.data() + (static_cast<size_t>(y) * static_cast<size_t>(img.width) + static_cast<size_t>(x)) * static_cast<size_t>(img.channels);
          const float l = (0.299f * px[0] + 0.587f * px[1] + 0.114f * px[2]) / 255.0f;
          const float spread = static_cast<float>(std::max({px[0], px[1], px[2]}) - std::min({px[0], px[1], px[2]})) / 255.0f;
          if (l < kDarkLuma || (l < kGreyLuma && spread < kGreySpread)) ++n;
        }
      dark[static_cast<size_t>(cy) * static_cast<size_t>(cw) + static_cast<size_t>(cx)] = n * 10 >= cell * cell * 9;
    }
  auto at = [&](int x, int y) { return dark[static_cast<size_t>(y) * static_cast<size_t>(cw) + static_cast<size_t>(x)] != 0; };
  std::vector<uint8_t> seen(dark.size(), 0);
  for (int y = 0; y + 2 < ch; ++y)
    for (int x = 0; x + 2 < cw; ++x) {
      bool block = true;
      for (int j = 0; j < 3 && block; ++j)
        for (int i = 0; i < 3 && block; ++i) block = at(x + i, y + j);
      if (!block || seen[static_cast<size_t>(y) * static_cast<size_t>(cw) + static_cast<size_t>(x)]) continue;
      // the connected dark cells around the block
      DarkRegion r{x, y, x, y};
      std::vector<std::pair<int, int>> st{{x, y}};
      seen[static_cast<size_t>(y) * static_cast<size_t>(cw) + static_cast<size_t>(x)] = 1;
      while (!st.empty()) {
        auto [px, py] = st.back();
        st.pop_back();
        r.x0 = std::min(r.x0, px), r.y0 = std::min(r.y0, py), r.x1 = std::max(r.x1, px), r.y1 = std::max(r.y1, py);
        const int nb[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (const auto& d : nb) {
          const int nx = px + d[0], ny = py + d[1];
          if (nx < 0 || ny < 0 || nx >= cw || ny >= ch || !at(nx, ny)) continue;
          uint8_t& sn = seen[static_cast<size_t>(ny) * static_cast<size_t>(cw) + static_cast<size_t>(nx)];
          if (!sn) sn = 1, st.push_back({nx, ny});
        }
      }
      const float k = static_cast<float>(cell) / scale;
      out.push_back(DarkRegion{static_cast<int>(static_cast<float>(r.x0) * k), static_cast<int>(static_cast<float>(r.y0) * k),
                               static_cast<int>(static_cast<float>(r.x1 + 1) * k), static_cast<int>(static_cast<float>(r.y1 + 1) * k)});
    }
  return out;
}
int auditRepeat = 1;  // K-155: GRIDLINE_AUDIT_REPEAT rounds of the editor list

}  // namespace

std::string thumbPath(App& a, const std::string& type) {
  return (fs::path(a.configDir()) / "thumbs" / (safeName(type) + ".png")).string();
}

ImTextureID pluginThumb(App& a, const std::string& type, ImVec2* size) {
  static uint64_t epoch = glepoch::current();
  if (epoch != glepoch::current()) {  // K-47: the driver reset took them
    epoch = glepoch::current();
    textures.clear();
  }
  if (texGeneration.load() != seenGeneration) {  // a thumbnail run finished: reload
    seenGeneration = texGeneration.load();
    for (auto& [t, x] : textures)
      if (!x.id) x.tried = false;
  }
  Tex& t = textures[type];
  if (!t.tried) {
    t.tried = true;
    png::Image img;
    if (png::readFile(thumbPath(a, type), img)) {
      std::vector<uint8_t> rgba(static_cast<size_t>(img.width) * static_cast<size_t>(img.height) * 4, 255);
      for (size_t i = 0, n = static_cast<size_t>(img.width) * static_cast<size_t>(img.height); i < n; ++i)
        for (size_t c = 0; c < static_cast<size_t>(img.channels) && c < 4; ++c) rgba[i * 4 + c] = img.pixels[i * static_cast<size_t>(img.channels) + c];
      GLint last = 0;
      glGetIntegerv(GL_TEXTURE_BINDING_2D, &last);
      glGenTextures(1, &t.id);
      glBindTexture(GL_TEXTURE_2D, t.id);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, img.width, img.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
      glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(last));
      t.size = ImVec2(static_cast<float>(img.width), static_cast<float>(img.height));
    }
  }
  if (size) *size = t.size;
  return t.id ? static_cast<ImTextureID>(t.id) : ImTextureID_Invalid;
}

void startThumbnailRun(App& a) {
  if (runActive.exchange(true)) return;
  const std::string exe = host::selfExecutablePath();
  const fs::path dir = fs::path(a.configDir()) / "thumbs";
  std::error_code ec;
  fs::create_directories(dir, ec);
  const std::string frame = (dir / ".frame.ppm").string();
  const std::vector<std::string> args = {exe, "--make-thumbs", "--size", "1400x1000", "--screenshot", frame, "--frames", "100000"};
  a.notify("Rendering plugin thumbnails in the background");
  std::thread([exe, args]() { gl::threads::setName("gl-thumbs");
    platform::Process p;
    if (p.start(exe, args)) p.wait();
    ++texGeneration;
    runActive = false;
  }).detach();
}

bool thumbnailRunActive() { return runActive.load(); }

// ------------------------------------------------------------ thumb mode

void beginThumbMode(App& a, const std::string& onlyType) {
  run = ThumbRun{};
  run.on = true;
  for (const auto& p : pluginCatalog())
    if (p.kind != PluginKind::NoteFx && (onlyType.empty() || p.type == onlyType)) run.types.push_back(p.type);
  std::error_code ec;
  fs::create_directories(fs::path(a.configDir()) / "thumbs", ec);
  a.showBrowser = a.showRack = a.showPiano = a.showPlaylist = a.showMixer = false;
}

namespace {
bool gStillAtlas = false;  // set by main with the audit's still clock
int gAtlasStep = 0;        // before the next frame: 1 clear the atlas, 2 rebuild it in a fixed order
// What the next frame's audit phase needs from the atlas (the editor's first frames: a clean atlas; its captured
// frames: one packed in a fixed order).
void atlasForPhase() {
  if (gStillAtlas && !run.auditDir.empty() && !run.crawling) gAtlasStep = run.phase == 1 ? 1 : run.phase == 3 ? 2 : 0;
}
}  // namespace

void setAuditStillAtlas(bool on) { gStillAtlas = on; }

void auditAtlasBeforeFrame() {
  const int step = gAtlasStep;
  gAtlasStep = 0;
  if (!step || !run.on) return;
  ImFontAtlas* atlas = ImGui::GetIO().Fonts;
  if (!atlas || !atlas->Builder) return;
  if (step == 1) {
    ImFontAtlasBuildClear(atlas);
    return;
  }
  struct Bake {
    int font;
    float size, density;
    std::vector<ImWchar> cps;
  };
  std::vector<Bake> bakes;
  for (int n = 0; n < atlas->Builder->BakedPool.Size; ++n) {
    const ImFontBaked& bk = atlas->Builder->BakedPool[n];
    if (bk.WantDestroy || !bk.OwnerFont) continue;
    int fi = -1;
    for (int k = 0; k < atlas->Fonts.Size; ++k)
      if (atlas->Fonts[k] == bk.OwnerFont) fi = k;
    if (fi < 0) continue;
    Bake b{fi, bk.Size, bk.RasterizerDensity, {}};
    for (ImWchar c = 0x20; c < 0x7F; ++c) b.cps.push_back(c);
    for (const ImFontGlyph& g : bk.Glyphs) b.cps.push_back(static_cast<ImWchar>(g.Codepoint));
    std::sort(b.cps.begin(), b.cps.end());
    b.cps.erase(std::unique(b.cps.begin(), b.cps.end()), b.cps.end());
    bakes.push_back(std::move(b));
  }
  std::sort(bakes.begin(), bakes.end(), [](const Bake& x, const Bake& y) {
    return x.font != y.font ? x.font < y.font : x.size != y.size ? x.size < y.size : x.density < y.density;
  });
  ImFontAtlasBuildClear(atlas);
  for (const Bake& b : bakes)
    if (ImFontBaked* nb = atlas->Fonts[b.font]->GetFontBaked(b.size, b.density))
      for (ImWchar c : b.cps) nb->FindGlyph(c);
  for (ImFont* f : atlas->Fonts) f->LastBaked = nullptr;
}

void beginAuditMode(App& a, const std::string& dir) {
  beginThumbMode(a);
  run.overlapCrawl = std::getenv("GRIDLINE_OVERLAP_CRAWL") != nullptr;  // K-539
  run.look = std::getenv("GRIDLINE_LOOK_LINT") != nullptr;              // K-536
  audit::setFaces(a.fontBold, a.fontMono, a.fontMonoBold);
  togglelog::collectSwitches(run.overlapCrawl);  // K-576
  for (const auto& p : pluginCatalog())  // J-92: note processors too (binding audit)
    if (p.kind == PluginKind::NoteFx) run.types.push_back(p.type);
  if (const char* only = std::getenv("GRIDLINE_AUDIT_ONLY")) {  // J-128 dev aid: audit only these types (comma separated)
    const std::string list = std::string(",") + only + ",";
    run.types.erase(std::remove_if(run.types.begin(), run.types.end(), [&](const std::string& t) { return list.find("," + t + ",") == std::string::npos; }),
                    run.types.end());
  }
  // K-539: one shard of the list ("i/n": every n-th type from the i-th), so a long crawl runs as n shorter ones
  if (const char* shard = std::getenv("GRIDLINE_AUDIT_SHARD")) {
    int i = 0, n = 1;
    if (std::sscanf(shard, "%d/%d", &i, &n) == 2 && n > 1 && i >= 0 && i < n) {
      std::vector<std::string> mine;
      for (size_t k = 0; k < run.types.size(); ++k)
        if (static_cast<int>(k % static_cast<size_t>(n)) == i) mine.push_back(run.types[k]);
      run.types = std::move(mine);
    }
  }
  // K-155: every editor opened and closed n times (memory.tsv shows whether each round costs more).
  if (const char* rep = std::getenv("GRIDLINE_AUDIT_REPEAT"); rep && std::atoi(rep) > 1) {
    const std::vector<std::string> once = run.types;
    auditRepeat = std::min(std::atoi(rep), 50);
    for (int k = 1; k < auditRepeat; ++k) run.types.insert(run.types.end(), once.begin(), once.end());
  }
  run.bindTsv = "type\tindex\tparam\treads\tcontrols\tstate_reads\toverlays\n";  // (K-476 M0: overlays)
  run.auditDir = dir;
  std::error_code ec;
  fs::create_directories(dir, ec);
  run.tsv = "type\twidth_factor\tissues\tcontrol\tframe\tgap_px\tside\n";
  run.alignTsv = "type\twidth_factor\trule\toff_px\tat\tdetail\n";
}

bool thumbMode() { return run.on; }

void setBindingCrawl(bool on) { run.crawl = on; }

void setLightAudit(const std::string& allowlist) {
  run.light = true;
  run.crawl = true;
  run.lightTsv = "type\tstate\tx\ty\tw\th\n";
  if (FILE* f = std::fopen(allowlist.c_str(), "rb")) {
    char line[512];
    while (std::fgets(line, sizeof line, f)) {
      std::string l(line);
      while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
      if (l.empty() || l[0] == '#') continue;
      char type[128] = {0};
      std::array<int, 4> b{};
      if (std::sscanf(l.c_str(), "%127s %d %d %d %d", type, &b[0], &b[1], &b[2], &b[3]) == 5) run.lightAllow[type].push_back(b);
    }
    std::fclose(f);
  }
}

namespace {
// Item hook (ImGuiItemHook.h): items of the editor window, collected on its first draw.
void onItem(ImGuiID id, ImVec2 a, ImVec2 b) {
  audit::item(id, a, b);  // J-128: alignment check (no-op unless a collection is open)
  if (!run.collect) return;
  ImGuiContext* g = ImGui::GetCurrentContext();
  ImGuiWindow* w = g ? g->CurrentWindow : nullptr;
  if (!w || !w->RootWindow || std::strcmp(w->RootWindow->Name, "##thumbgen") != 0 || id == w->ID) return;
  if (b.x - a.x < 3 || b.y - a.y < 3) return;
  if (std::find(run.clickIds.begin(), run.clickIds.end(), id) != run.clickIds.end()) return;
  if (run.light && run.clickIds.size() >= 600) return;  // K-457: a bound on very large editors
  if ((run.light || colourlog::path()) && audit::themeSwitchItem()) return;  // K-457: a theme switch's job is to leave Light: not pressed
  run.clickIds.push_back(id);
  run.clicks.push_back(ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f));
  run.clickRight.push_back(0);
  if (run.light && run.clickIds.size() <= 4) {  // K-457: the first items' context menus too (knob / preset menus)
    run.clicks.push_back(ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f));
    run.clickRight.push_back(1);
  }
}

// K-536: words off the line of the control beside them, as drawn this frame (run.report).
void recordLines(const std::string& type, const std::string& state) {
  for (const look::OffLine& f : look::offLines(run.report.scene)) {
    char at[96], off[24];
    std::snprintf(at, sizeof at, "%.0f,%.0f %.0fx%.0f", static_cast<double>(f.at.x0 - run.pos.x), static_cast<double>(f.at.y0 - run.pos.y),
                  static_cast<double>(f.at.w()), static_cast<double>(f.at.h()));
    std::snprintf(off, sizeof off, "%+.1f", static_cast<double>(f.off));
    std::string line = type + "\t" + off + "\t" + at + "\t" + f.text + "\t" + f.beside;
    for (char& ch : line)
      if (ch == '\n') ch = ' ';
    if (run.lookSeen.insert(type + at).second) run.lookLineTsv += line + "\t" + state + "\n";
  }
  // K-619: margins, gaps and sizes against the proposed rules (look_margins.tsv)
  const align::Box ed{run.pos.x, run.pos.y, run.pos.x + run.size.x, run.pos.y + run.size.y};
  for (const look::Margin& m : look::margins(run.report.scene, ed, run.report.gridCells)) {
    char at[96], n[48];
    std::snprintf(at, sizeof at, "%.0f,%.0f %.0fx%.0f", static_cast<double>(m.at.x0 - run.pos.x), static_cast<double>(m.at.y0 - run.pos.y),
                  static_cast<double>(m.at.w()), static_cast<double>(m.at.h()));
    std::snprintf(n, sizeof n, "%.1f\t%.0f", static_cast<double>(m.have), static_cast<double>(m.need));
    std::string w = m.what + "\t" + m.beside + "\t" + m.part;
    for (char& ch : w)
      if (ch == '\n') ch = ' ';
    if (run.lookSeen.insert(type + m.rule + at).second) run.marginTsv += type + "\t" + m.rule + "\t" + n + "\t" + at + "\t" + w + "\t" + state + "\n";
  }
}

// One step of the crawl per frame: press + release queued (ImGui trickles them
// over two frames), then two frames for the editor to show what the click opened.
// K-539: the overlap / clip / covered findings of the editor as drawn this frame (run.report), each distinct one once.
void recordOverlaps(const std::string& type, const std::string& state, bool ends = false) {
  if (!run.overlapCrawl) return;
  ++run.overlapStates;
  run.overlapNew.clear();
  auto add = [&](const char* rule, const align::Box& b, const std::string& text, const std::string& detail) {
    char at[96];
    std::snprintf(at, sizeof at, "%.0f,%.0f %.0fx%.0f", static_cast<double>(b.x0 - run.pos.x), static_cast<double>(b.y0 - run.pos.y),
                  static_cast<double>(b.w()), static_cast<double>(b.h()));
    std::string t = text, d = detail;
    for (std::string* x : {&t, &d})
      for (char& ch : *x)
        if (ch == '\t' || ch == '\n') ch = ' ';
    if (!run.overlapSeen.insert(type + "|" + rule + "|" + at + "|" + t).second) return;
    ++run.overlapFindings;
    const bool allowed = overlapAllowed(type, rule, t + " " + d);
    if (!allowed) ++run.overlapFails, run.overlapFailTypes.insert(type), run.overlapNew.push_back(align::Box{b.x0 - run.pos.x, b.y0 - run.pos.y, b.x1 - run.pos.x, b.y1 - run.pos.y});
    const std::string line = type + "\t" + state + "\t" + rule + (allowed ? " (allowed)" : "") + "\t" + at + "\t" + t + "\t" + d + "\n";
    run.overlapTsv += line;
    // (each finding also at once in overlap_crawl.partial.tsv: a run cut short still says what it found)
    if (FILE* f = std::fopen((fs::path(run.auditDir) / "overlap_crawl.partial.tsv").string().c_str(), "ab")) {
      std::fwrite(line.data(), 1, line.size(), f);
      std::fclose(f);
    }
  };
  // text in a zoomed canvas (a patch graph): the clip and text-over-text rules do not read its mapped runs reliably
  // (a title flagged cut that is whole); its titles are kept short by the canvas itself (ellipsis)
  auto zoomed = [&](const align::Box& b) {
    for (const align::Text& t : run.report.scene.texts)
      if (std::fabs(t.zs - 1.0f) > 1e-3f && ((std::fabs(t.r.x0 - b.x0) < 0.6f && std::fabs(t.r.y0 - b.y0) < 0.6f) || (std::fabs(t.ink.x0 - b.x0) < 0.6f && std::fabs(t.ink.y0 - b.y0) < 0.6f)))
        return true;
    return false;
  };
  // K-544: crowded buttons and centre lines (counted per editor; the test holds them to a shrink-only baseline)
  if (run.look) recordLines(type, state);
  run.crowdCounts.try_emplace(type, std::array<int, 3>{0, 0, 0});
  std::vector<crowd::Finding> crowdFs = crowd::check(run.report.scene.ctls, run.report.gridCells, run.report.joinedLeft, run.report.fields);
  for (const crowd::Finding& f : crowd::groupGaps(run.report.scene.ctls, run.report.scene.texts, run.report.marks)) crowdFs.push_back(f);
  for (const crowd::Finding& f : crowd::edges(run.report.scene.ctls)) crowdFs.push_back(f);  // (exact entries, not counted)
  // touching items outside one painted track (exact entries, not counted)
  for (const crowd::Finding& f : crowd::joined(run.report.scene.ctls, run.report.tracks, run.report.gridCells, run.report.joinedLeft)) crowdFs.push_back(f);
  // K-576: a setting's switch drawn in two places of one view (exact entries: the setting and the state it is first seen in)
  // (a piano's keys are cells of a grid: the same note in each octave is one instrument, not two switches)
  const auto isCell = [](const ImVec4& r) {
    for (const align::Box& c : run.report.gridCells)
      if (std::fabs(c.x0 - r.x) < 1 && std::fabs(c.y0 - r.y) < 1 && std::fabs(c.x1 - r.z) < 1 && std::fabs(c.y1 - r.w) < 1) return true;
    return false;
  };
  for (togglelog::Twice t : togglelog::twice()) {
    t.at.erase(std::remove_if(t.at.begin(), t.at.end(), isCell), t.at.end());
    if (t.at.size() < 2) continue;
    if (!run.crowdSeen.insert(type + "|twice|" + t.name).second) continue;
    std::string at;
    for (const ImVec4& r : t.at) at += (at.empty() ? "" : " and ") + crowd::at(align::Box{r.x, r.y, r.z, r.w}, run.pos.x, run.pos.y);
    run.crowdTsv += type + "\t" + state + ": " + at + "\ttwice\t0\t" + t.name + "\tswitch\n";
  }
  // Every value at its ends is a state for cut and covered words. Its longer or shorter values move the same controls by
  // some px, which would count each crowded pair a second time: K-544 counts in the states its lists were made from.
  if (ends) crowdFs.clear();
  for (const crowd::Finding& f : crowdFs) {
    const std::string a = crowd::at(f.a, run.pos.x, run.pos.y), b = crowd::at(f.b, run.pos.x, run.pos.y);
    if (!run.crowdSeen.insert(type + "|" + f.rule + "|" + a + "|" + b).second) continue;
    const std::string rule = f.rule;
    if (rule != "edge" && rule != "joined") ++run.crowdCounts[type][rule == "crowd" ? 0 : rule == "centre" ? 1 : 2];
    char off[24];
    std::snprintf(off, sizeof off, "%.1f", static_cast<double>(f.off));
    const auto words = [](const align::Box& box) {  // what the box says (the middle of a text inside it), for the reader
      std::string w;
      for (const align::Text& t : run.report.scene.texts) {
        const float mx = (t.ink.x0 + t.ink.x1) * 0.5f, my = (t.ink.y0 + t.ink.y1) * 0.5f;
        if (t.str != "?" && mx > box.x0 && mx < box.x1 && my > box.y0 && my < box.y1) w += (w.empty() ? "" : " ") + t.str;
      }
      for (char& ch : w)
        if (std::strchr("\t\n;[]", ch)) ch = ' ';  // (the test splits the row at tabs, as a list)
      return w;
    };
    run.crowdTsv += type + "\t" + state + "\t" + f.rule + "\t" + off + "\t" + a + "\t" + b + "\t" + words(f.a) + "\t" + words(f.b) + "\n";
  }
  for (const align::Finding& f : run.report.findings) {
    if (f.rule != "overlap" && f.rule != "clip") continue;
    // every value at its end: a graph's handles meet, as they may (their hit areas; the words are still read)
    if (run.varying && run.varIdx < run.variants.size() && run.variants[run.varIdx].ends > 0 && f.detail.rfind("item overlaps item", 0) == 0) continue;
    if (zoomed(f.a) || (f.b.w() > 0 && zoomed(f.b))) continue;
    bool panned = false;  // inside a panning canvas (see audit::scrollArea)
    for (const align::Box& s : run.report.panAreas)
      if (f.a.cx() >= s.x0 && f.a.cx() <= s.x1 && f.a.cy() >= s.y0 && f.a.cy() <= s.y1) panned = true;
    if (panned) continue;
    if (f.rule == "clip") {  // a visible cut: letters missing at a side, or a quarter of the line's height or more (a quad's padding is not a cut)
      bool visible = true;
      for (const align::Text& t : run.report.scene.texts)
        if (t.clipped && std::fabs(t.ink.x0 - f.a.x0) < 0.6f && std::fabs(t.ink.y0 - f.a.y0) < 0.6f && std::fabs(t.ink.x1 - f.a.x1) < 0.6f && t.str != "?") {
          visible = t.sideCut || t.vCut >= 0.25f * std::max(1.0f, t.size);
          break;
        }
      if (!visible) continue;
    }
    if (f.rule == "clip") {  // text cut at a scroll area's top or bottom edge is scrolled out of view (cut sideways it is cut off)
      bool scrolled = false;
      for (const align::Box& s : run.report.scrollAreas) {
        if (s.w() * s.h() >= 0.9f * run.size.x * run.size.y) continue;  // the editor's whole window: no scroll body
        if (f.a.x0 >= s.x0 - 0.5f && f.a.x1 <= s.x1 + 0.5f && (f.a.y0 < s.y0 + 0.5f || f.a.y1 > s.y1 - 0.5f)) scrolled = true;
      }
      if (scrolled) continue;
    }
    add(f.rule.c_str(), f.a, "", f.detail);
  }
  // text drawn over a dial (a note or badge on a knob; a readout inside the dial's own box is the knob's)
  for (const align::Text& t : run.report.scene.texts) {
    if (t.str == "?" || t.alpha < 0.05f) continue;
    for (const align::Ctl& c : run.report.scene.ctls) {
      if (!align::detail::isDial(c)) continue;
      const bool inside = t.ink.x0 >= c.r.x0 - 0.5f && t.ink.y0 >= c.r.y0 - 0.5f && t.ink.x1 <= c.r.x1 + 0.5f && t.ink.y1 <= c.r.y1 + 0.5f;
      const float ow = std::min(t.ink.x1, c.r.x1) - std::max(t.ink.x0, c.r.x0), oh = std::min(t.ink.y1, c.r.y1) - std::max(t.ink.y0, c.r.y0);
      if (inside || ow < 3.0f || oh < 3.0f) continue;
      char d[96];
      std::snprintf(d, sizeof d, "drawn over a knob (%.0f,%.0f %.0fx%.0f)", static_cast<double>(c.r.x0 - run.pos.x), static_cast<double>(c.r.y0 - run.pos.y),
                    static_cast<double>(c.r.w()), static_cast<double>(c.r.h()));
      add("over-knob", t.ink, t.str, d);
      break;
    }
  }
  // K-539: lines through the letters (LineInk.h), each word once per kind of line
  run.lineNew.clear();
  std::vector<align::Box> displays;
  for (const align::Frame& f : run.report.scene.frames)
    if (f.what == "display" || f.what == "graph" || f.what == "well") displays.push_back(f.r);
  const auto t0 = std::chrono::steady_clock::now();
  for (const align::Text& t : run.report.scene.texts) {
    if (t.str == "?" || t.alpha < 0.05f) continue;
    const std::vector<lineink::Hit> lines = zoomed(t.ink) ? std::vector<lineink::Hit>() : lineink::through(t, displays);
    // covered: letters hidden by a fill drawn after them are a finding of their own. A box that only touches the word's box
    // counts when a line through the letters, a cut or an overlap of the same word says so too; else it goes to
    // covered_unconfirmed.tsv (coordinator 12-23: such rows stay visible, but fail nothing).
    align::Box by;
    bool crowded = false;
    const int hidden = lineink::hidden(t);
    const bool touched = audit::coveredBy(t, &by, &crowded) && !crowded;
    if (hidden > 0 || touched) {
      char d[128];
      if (hidden > 0)
        std::snprintf(d, sizeof d, "%d %% of its letters hidden by a fill drawn after it", hidden);
      else
        std::snprintf(d, sizeof d, "covered by a fill drawn after it (box %.0f,%.0f %.0fx%.0f)", static_cast<double>(by.x0 - run.pos.x),
                      static_cast<double>(by.y0 - run.pos.y), static_cast<double>(by.w()), static_cast<double>(by.h()));
      const bool agrees = !lines.empty() || std::any_of(run.report.findings.begin(), run.report.findings.end(), [&](const align::Finding& f) {
        const auto same = [&](const align::Box& b) { return std::fabs(b.x0 - t.ink.x0) < 0.6f && std::fabs(b.y0 - t.ink.y0) < 0.6f && std::fabs(b.x1 - t.ink.x1) < 0.6f; };
        return (f.rule == "overlap" || f.rule == "clip") && (same(f.a) || (f.b.w() > 0 && same(f.b)));
      });
      if (lineink::covered(hidden, touched, agrees) == lineink::Covered::Finding) {
        add("covered", t.ink, t.str, d);
      } else if (run.overlapSeen.insert(type + "|unconfirmed|" + std::to_string(static_cast<int>(t.ink.x0 - run.pos.x)) + "," + std::to_string(static_cast<int>(t.ink.y0 - run.pos.y)) + "|" + t.str).second) {
        char at[96];
        std::snprintf(at, sizeof at, "\t%.0f,%.0f %.0fx%.0f\t", static_cast<double>(t.ink.x0 - run.pos.x), static_cast<double>(t.ink.y0 - run.pos.y),
                      static_cast<double>(t.ink.w()), static_cast<double>(t.ink.h()));
        run.unconfirmedTsv += type + "\t" + state + at + t.str + "\tcovered, not confirmed: " + d + "\n";
        ++run.unconfirmed;
      }
    }
    for (const lineink::Hit& h : lines) {
      static const char* kGroup[3] = {"curve", "grid", "frame"};
      if (!run.lineSeen.insert(type + "|" + kGroup[h.group] + "|" + t.str + "|" + std::to_string(static_cast<int>(t.ink.y0 - run.pos.y) / 8)).second) continue;
      char row[256];
      std::snprintf(row, sizeof row, "\t%s\t%.0f,%.0f %.0fx%.0f\t%d px, %.0f %%, %s\t%.0f,%.0f %.0fx%.0f\t", kGroup[h.group], static_cast<double>(t.ink.x0 - run.pos.x),
                    static_cast<double>(t.ink.y0 - run.pos.y), static_cast<double>(t.ink.w()), static_cast<double>(t.ink.h()), h.pixels, static_cast<double>(h.alpha * 100),
                    h.after ? "over the word" : "under the word", static_cast<double>(h.line.x0 - run.pos.x), static_cast<double>(h.line.y0 - run.pos.y),
                    static_cast<double>(h.line.w()), static_cast<double>(h.line.h()));
      run.lineTsv += type + "\t" + state + row + t.str + "\n";
      ++run.lineCounts[type][h.group];
      run.lineNew.push_back(t.ink);
    }
  }
  run.lineMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

ParamId runParam(int k);
// K-539: the editor's words this frame (a page's signature) and whether they differ from every page varied so far.
std::set<std::string> pageWords() {
  std::set<std::string> w;
  for (const align::Text& t : run.report.scene.texts)
    if (t.str != "?" && t.str.size() > 1 && std::none_of(t.str.begin(), t.str.end(), [](char ch) { return ch >= '0' && ch <= '9'; })) w.insert(t.str);
  return w;
}
bool newPage(const std::set<std::string>& w, const std::vector<std::set<std::string>>& pages) {
  if (w.size() < 4) return false;
  for (const auto& p : pages) {
    size_t both = 0;
    for (const std::string& x : w) both += p.count(x);
    const size_t either = w.size() + p.size() - both;  // shared words against all of both pages (the frame's header and footer are shared by every page)
    if (static_cast<double>(both) >= 0.6 * static_cast<double>(either)) return false;
  }
  return true;
}

// K-539: the value pass's list for the current editor (see ThumbRun::variants).
void buildVariants(App& a) {
  run.variants.clear(), run.varIdx = 0, run.varStep = 0;
  const PluginInfo* info = findPlugin(run.types[run.idx]);
  if (info) {
    // The candidates: each choice / switch with the values to try (long lists sampled). Repeated controls (names
    // that differ only by a number: unit 1..8, slot 1..64) are one family: its first two members are tried.
    struct Group {
      int k;
      double cur;
      std::vector<double> values;
    };
    std::vector<Group> groups;
    std::map<std::string, int> family;
    for (int k = 0; k < static_cast<int>(info->params.size()); ++k) {
      const ParamDesc& d = info->params[static_cast<size_t>(k)];
      if (d.hidden || (d.kind != ParamKind::Toggle && d.kind != ParamKind::Choice)) continue;
      std::string fam;
      for (char ch : d.name)
        if (ch < '0' || ch > '9') fam += ch;
      if (++family[fam] > 2) continue;
      const double cur = getParam(a.doc.song(), runParam(k)).value_or(d.def);
      const int n = d.kind == ParamKind::Toggle ? 2 : d.choices.empty() ? static_cast<int>(d.max) + 1 : static_cast<int>(d.choices.size());
      if (n < 2 || n > 4096) continue;
      const int step = n <= 16 ? 1 : (n + 7) / 8;  // long lists: about 8 values, the last one too
      Group g{k, cur, {}};
      for (int i = n - 1; i >= 0; --i)  // the far end of the list first (the first pass takes one value)
        if (static_cast<double>(i) != cur && (i % step == 0 || i == n - 1)) g.values.push_back(static_cast<double>(i));
      if (!g.values.empty()) groups.push_back(std::move(g));
    }
    // Every group once, then their other values, up to the budget; each run of values ends by putting it back.
    const size_t kMaxVariants = run.variedPages.size() <= 1 ? 600 : 250;  // the first page in full, the pages the clicks open in part
    size_t used = 0;
    for (int pass = 0; pass < 2; ++pass)
      for (const Group& g : groups) {
        const size_t from = pass == 0 ? 0 : 1, to = pass == 0 ? std::min<size_t>(1, g.values.size()) : g.values.size();
        if (from >= to || used >= kMaxVariants) continue;
        for (size_t i = from; i < to && used < kMaxVariants; ++i, ++used) run.variants.push_back({g.k, g.values[i], false});
        run.variants.push_back({g.k, g.cur, true});
      }
  }
  if (info && run.overlapCrawl) {  // the curves at their ends (K-539)
    run.held.clear();
    std::map<std::string, int> families;
    std::vector<std::string> fam;
    for (int k = 0; k < static_cast<int>(info->params.size()); ++k) {
      const ParamDesc& d = info->params[static_cast<size_t>(k)];
      if (d.kind != ParamKind::Continuous) continue;
      const auto cur = getParam(a.doc.song(), runParam(k));
      if (!cur) continue;
      std::string f;
      for (char ch : d.name)
        if (ch < '0' || ch > '9') f += ch;
      run.held.push_back({k, *cur, families[f]++, 1});
      fam.push_back(std::move(f));
    }
    for (size_t i = 0; i < run.held.size(); ++i) run.held[i].among = families[fam[i]];
    if (!run.held.empty())
      for (int e = 1; e <= 5; ++e) run.variants.push_back({0, 0, e == 5, e == 5 ? -1 : e});
  }
  run.varying = !run.variants.empty();
  if (run.varying) ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);  // no hover over the states it checks
}

void crawlStep(App& a) {
  ImGuiIO& io = ImGui::GetIO();
  if (run.crawlIdx >= run.clicks.size()) {
    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    run.crawled = true;
    return;
  }
  if (run.crawlStep == 0) {
    static const bool trace = std::getenv("GL_CRAWL_TRACE") != nullptr;  // dev: each click as it is made, with the frame
    if (trace)
      std::fprintf(stderr, "crawl click %zu @%d,%d frame %d\n", run.crawlIdx + 1, static_cast<int>(run.clicks[run.crawlIdx].x - run.pos.x),
                   static_cast<int>(run.clicks[run.crawlIdx].y - run.pos.y), ImGui::GetFrameCount());
    viewports::queuePointer(run.clicks[run.crawlIdx]);  // (K-539: a plain mouse event lands off by the window's place on the screen)
    const ImGuiMouseButton btn = run.crawlIdx < run.clickRight.size() && run.clickRight[run.crawlIdx] ? ImGuiMouseButton_Right : ImGuiMouseButton_Left;
    io.AddMouseButtonEvent(btn, true);
    io.AddMouseButtonEvent(btn, false);
  }
  // K-457: the light audit gives each click one more frame (its check at step 4): an editor that applies a switch at the
  // start of its next draw (Plasma's theme button, requestThemeSwitch) is seen at the click that pressed it, not blamed
  // on the next one
  if (run.crawlStep == 1) {  // the press is this frame's: the pointer is where the crawl aimed, or the click tells nothing
    const ImVec2 to = run.clicks[run.crawlIdx];
    ++run.clicksMade;
    if (std::fabs(io.MousePos.x - to.x) > 1.0f || std::fabs(io.MousePos.y - to.y) > 1.0f) {
      if (++run.clicksAstray <= 3)
        std::fprintf(stderr, "crawl click astray: %s click %zu aimed at %.0f,%.0f, landed at %.0f,%.0f\n", run.types[run.idx].c_str(), run.crawlIdx + 1, static_cast<double>(to.x), static_cast<double>(to.y),
                     static_cast<double>(io.MousePos.x), static_cast<double>(io.MousePos.y));
    }
  }
  if (++run.crawlStep >= (run.light ? 5 : 4)) {
    a.fileDialog.open = false;  // "Load…" buttons: no dialogs in an audit run
    run.crawlStep = 0;
    ++run.crawlIdx;
  }
}

// The display settings a click in an editor can change. They are the same before every click: a change is put back in
// the frame that made it, before "Keep this theme?" (a modal window of the main window) can open and take the clicks
// after it. Not in the light audit: a theme switch is that audit's finding (lightKept).
const std::vector<dispconf::Key>& shownKeys() {
  static const std::vector<dispconf::Key> k = [] {
    std::vector<dispconf::Key> v = dispconf::themeKeys();
    v.push_back({"ui.scale", 'n'}), v.push_back({"ui.scaleAuto", 'b'}), v.push_back({"general.language", 's'});
    return v;
  }();
  return k;
}
void guardRow(const char* what, const std::string& window) {
  run.guardTsv += run.types[run.idx] + "\t" + std::to_string(run.crawlIdx + 1) + "\t" + what + "\t" + window + "\n";
}
void crawlSettle(App& a) {
  if (run.light) return;
  dispconf::Confirm& cf = dispconf::confirm();
  const std::string id = cf.pending() && cf.current() ? cf.current()->id : std::string();
  if (cf.pending()) cf.revert();
  const bool moved = dispconf::take(a.settings, shownKeys()) != run.shown;
  if (moved) dispconf::restore(a.settings, run.shown), theme::applyFromSettings(a.settings);
  if (!moved && id.empty()) return;
  ++run.guardPutBack;
  guardRow("put back", id.empty() ? "a display setting" : id);
}

// Whether a window is the editor or one the editor opened: its drop-downs, menus and pop-ups, and the plain windows it
// draws from inside its own (Notes' insert menu). A window the app draws beside the editor is not.
bool editorOwns(const ImGuiWindow* w) {
  const ImGuiWindow* ed = ImGui::FindWindowByName("##thumbgen");
  if (!w || !ed) return false;
  if (w->RootWindow == ed || w->RootWindowPopupTree == ed->RootWindowPopupTree) return true;
  for (int depth = 0; w && depth < 32; ++depth, w = w->ParentWindowInBeginStack)
    if (w->RootWindow == ed) return true;
  return false;
}
std::set<std::string> openWindows() {
  std::set<std::string> v;
  for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
    if (w->WasActive && w == w->RootWindow && !(w->Flags & ImGuiWindowFlags_Tooltip)) v.insert(w->Name);
  return v;
}
// The pop-up or modal window open that is not the editor's. Asked before the editor is drawn: the app opens a dialog
// it waits on again at the start of every frame, and the editor, brought to the front, closes it in the same frame.
const ImGuiWindow* foreignPopup() {
  for (const ImGuiPopupData& pd : ImGui::GetCurrentContext()->OpenPopupStack)
    if (pd.Window && !editorOwns(pd.Window)) return pd.Window;
  return nullptr;
}
void sayOpened(const ImGuiWindow* w) {
  if (run.windowsSaid.insert(w->Name).second)
    guardRow((w->Flags & ImGuiWindowFlags_Modal) ? "opened modal" : (w->Flags & ImGuiWindowFlags_Popup) ? "opened pop-up" : "opened window", w->Name);
}
// Before a click's frame is drawn: whether the press reached the editor. A click taken by a window that is not the
// editor's, or that met no window, tested nothing (counted once a click; the test fails on any).
void crawlPress() {
  const ImGuiContext& g = *ImGui::GetCurrentContext();
  if (run.crawlStep == 0) run.pressSeen = false;
  const ImGuiWindow* over = foreignPopup();
  if (over) sayOpened(over);
  if (run.pressSeen || (!g.IO.MouseClicked[0] && !g.IO.MouseClicked[1])) return;
  run.pressSeen = true;
  if (over) {  // (open already as the press arrives: a dialog this click itself opens comes a frame later and is no loss)
    ++run.guardForeign, guardRow("taken by", over->Name);
    return;
  }
  const ImGuiWindow* hov = g.HoveredWindow;
  if (editorOwns(hov)) {
    if (g.OpenPopupStack.Size > 0 && hov->RootWindow == ImGui::FindWindowByName("##thumbgen")) ++run.guardPopup;  // (closes the editor's own pop-up)
    return;
  }
  const ImGuiWindow* modal = ImGui::GetTopMostPopupModal();
  if (modal) ++run.guardOwn, guardRow("taken by the editor's own modal window", modal->Name);
  else if (hov) ++run.guardForeign, guardRow("taken by", hov->RootWindow->Name);
  else ++run.guardOutside, guardRow("outside every window", "-");
}
// After a click has settled: a window it opened that is not the editor's.
void crawlGuard() {
  if (!run.pressSeen) ++run.guardOutside, guardRow("the press never arrived", "-");
  for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
    if (w->WasActive && w == w->RootWindow && !(w->Flags & (ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_Popup)) && !editorOwns(w) && !run.windowsBefore.count(w->Name))
      sayOpened(w);
}

// The editor of the run's current plugin.
void drawBody(App& a, float width) {
  if (run.noteFx) packs::modulation::drawChannelNoteFx(a, run.channel, width);  // (the card, its editor at 600 px)
  else drawPluginBody(a, run.target, width);
}

ParamId runParam(int k) { return run.noteFx ? noteFxParam(run.channel, 0, k) : run.target.pid(k); }

void mergeBindings(const audit::Bindings& b) {
  for (const auto& [k, n] : b.reads) run.bind.reads[k] += n;
  for (const auto& [k, n] : b.controls) run.bind.controls[k] = std::max(run.bind.controls[k], n);
  for (const auto& [k, n] : b.stateReads) run.bind.stateReads[k] += n;
  for (const auto& [k, n] : b.overlays) run.bind.overlays[k] = std::max(run.bind.overlays[k], n);  // K-476 M0
}

// K-155: a point in a draw list to roll back to. The variants below only count parameter reads;
// what they draw is thrown away, so their vertices never pile up. Commands, vertices and indices
// are only ever appended, except the last command or two (merged, popped when empty): those are
// kept as they were and put back.
struct DrawMark {
  int vtx = 0, idx = 0, cmd = 0;
  ImDrawCmd tail[2];
  int tailCount = 0;
  ImDrawCmdHeader header{};
};
DrawMark markOf(const ImDrawList* dl) {
  DrawMark m;
  m.vtx = dl->VtxBuffer.Size, m.idx = dl->IdxBuffer.Size, m.cmd = dl->CmdBuffer.Size;
  m.tailCount = std::min(2, m.cmd);
  for (int i = 0; i < m.tailCount; ++i) m.tail[i] = dl->CmdBuffer[m.cmd - m.tailCount + i];
  m.header = dl->_CmdHeader;
  return m;
}
void rollBack(ImDrawList* dl, const DrawMark& m) {
  if (dl->VtxBuffer.Size < m.vtx || dl->IdxBuffer.Size < m.idx || m.cmd == 0) return;  // not what was marked: leave it
  dl->VtxBuffer.resize(m.vtx);
  dl->IdxBuffer.resize(m.idx);
  dl->CmdBuffer.resize(m.cmd);
  for (int i = 0; i < m.tailCount; ++i) dl->CmdBuffer[m.cmd - m.tailCount + i] = m.tail[i];
  dl->_CmdHeader = m.header;
  dl->_VtxWritePtr = dl->VtxBuffer.Data + m.vtx;
  dl->_IdxWritePtr = dl->IdxBuffer.Data + m.idx;
  dl->_VtxCurrentIdx = static_cast<unsigned int>(m.vtx) - dl->CmdBuffer.back().VtxOffset;
}

// J-92: the editor once more for every value of each choice / switch
// parameter (pages, modes, sections shown on demand), unseen.
// K-155: all in one child window (not a window per variant, each keeping its draw buffers: 11 GB
// over the audit), its drawing rolled back after each variant.
// K-302: inside the main window, at its right edge, for the one frame it is drawn (the capture
// comes two frames later, when it is gone; nothing of it is drawn, see rollBack). Placed beyond the
// main window it was a window of its own where detached windows exist: a system window with its
// GL surface made and dropped for every editor (on macOS 1 MB more each time); where they do not
// (native Wayland) it stood outside the main window, its controls clipped.
void drawVariants(App& a, const PluginInfo& info, float width) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowViewport(vp->ID);
  ImGui::SetNextWindowPos(ImVec2(std::max(vp->Pos.x, vp->Pos.x + vp->Size.x - (width + 16)), vp->Pos.y));
  ImGui::SetNextWindowSize(ImVec2(width + 16, vp->Size.y));
  if (ImGui::Begin("##bindvariants", nullptr,
                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                       ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground)) {
    int drawn = 0;
    ImGui::BeginChild("##v", ImVec2(width + 8, vp->Size.y), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (size_t k = 0; k < info.params.size() && drawn < 1500; ++k) {
      const ParamDesc& d = info.params[k];
      if (d.hidden || d.kind == ParamKind::Continuous) continue;
      const ParamId pid = runParam(static_cast<int>(k));
      const auto cur = getParam(a.doc.song(), pid);
      if (!cur) continue;
      const int count = d.kind == ParamKind::Toggle ? 2 : static_cast<int>(std::min<size_t>(d.choices.size(), 16));
      for (int v = 0; v < count; ++v) {
        if (v == static_cast<int>(*cur + 0.5)) continue;
        a.doc.setParam(pid, v, false);
        ImGui::PushID(static_cast<int>(k * 64 + static_cast<size_t>(v)));
        ImGui::SetCursorPos(ImVec2(0, 0));
        const DrawMark mark = markOf(dl);
        audit::bindBegin();
        drawBody(a, width);
        mergeBindings(audit::bindEnd());
        rollBack(dl, mark);
        ImGui::PopID();
        ++drawn;
      }
      a.doc.setParam(pid, *cur, false);
    }
    ImGui::EndChild();
  }
  ImGui::End();
}

void writeBindings(const std::string& type) {
  const PluginInfo* info = findPlugin(type);
  if (!info) return;
  for (size_t k = 0; k < info->params.size(); ++k) {
    const uint64_t key = runParam(static_cast<int>(k)).packed();
    const auto r = run.bind.reads.find(key);
    const auto c = run.bind.controls.find(key);
    const auto o = run.bind.overlays.find(key);
    std::string name = info->params[k].name;
    for (char& ch : name)
      if (ch == '\t') ch = ' ';
    run.bindTsv += type + "\t" + std::to_string(k) + "\t" + name + "\t" + std::to_string(r == run.bind.reads.end() ? 0 : r->second) + "\t" +
                   std::to_string(c == run.bind.controls.end() ? 0 : c->second) + "\t" +
                   std::to_string(run.bind.stateReads.count(static_cast<int>(k)) ? run.bind.stateReads[static_cast<int>(k)] : 0) + "\t" +
                   std::to_string(o == run.bind.overlays.end() ? 0 : o->second) + "\n";
  }
  run.bind = audit::Bindings{};
}
// The run's current plugin as it is added from the menu, in the project and as the editor's target.
bool setupEditor(App& a, const PluginInfo& info) {
  const std::string& type = info.type;
  run.setup = false;
  a.settingsChannel = kNoId;
  a.fxEditor = {kNoId, -1};
  run.noteFx = info.kind == PluginKind::NoteFx;
  if (run.noteFx) {
    run.channel = a.addInstrument("gl.synth");
    run.target = PluginTarget{run.channel, -1};
    a.settingsChannel = kNoId;
    run.setup = run.channel != kNoId && a.doc.addNoteFx(run.channel, type);
  } else if (info.kind == PluginKind::Generator) {
    run.channel = a.addInstrument(type);
    run.target = PluginTarget{run.channel, -1};
    a.settingsChannel = kNoId;
    run.setup = run.channel != kNoId;
  } else {
    const Song& s = a.doc.song();
    if (s.mixer.size() < 2) return false;
    a.doc.setSlotPlugin(s.mixer[1].id, 0, type);
    run.target = PluginTarget{s.mixer[1].id, 0};
    run.channel = kNoId;
    run.setup = true;
  }
  if (colourlog::allOn() && run.setup)  // K-598: everything on, so every section shows its colour
    for (size_t k = 0; k < info.params.size(); ++k) {
      const ParamDesc& d = info.params[k];
      const bool offFirst = d.kind != ParamKind::Continuous && d.kind != ParamKind::Toggle && d.choices.size() > 1 && std::strcmp(d.choices[0].c_str(), "Off") == 0;
      const std::string n = d.name;
      if (d.hidden || (d.kind != ParamKind::Toggle && !offFirst) || n.find("ypass") != std::string::npos || n.find("ute") != std::string::npos || n.find("olo") != std::string::npos) continue;
      if (const auto cur = getParam(a.doc.song(), runParam(static_cast<int>(k))); cur && *cur < 0.5) a.doc.setParam(runParam(static_cast<int>(k)), 1, false);
    }
  if (run.overlapCrawl && run.setup) {  // K-539: something to show in the scopes, spectra and meters
    run.player = run.channel;
    if (run.channel == kNoId && (run.player = a.addInstrument("gl.synth")) != kNoId) {
      a.settingsChannel = kNoId;
      a.doc.routeChannel(run.player, run.target.owner);
    }
  }
  a.syncEngine();
  return true;
}
void dropEditor(App& a) {
  if (run.player != kNoId) {
    for (int n : {45, 52, 60}) a.engine.noteOff(run.player, n);
    if (run.player != run.channel) a.doc.removeChannel(run.player);
    run.player = kNoId;
  }
  if (run.setup && run.channel != kNoId) a.doc.removeChannel(run.channel);
  else if (run.setup) a.doc.setSlotPlugin(run.target.owner, run.target.slot, "");
  run.setup = false;
  packs::modulation::closeCalibration();  // (it would stay open over the editors after this one)
  a.syncEngine();
}
// Before a click: an editor that an earlier one deleted (a card's bin), or folded so far that this click would fall outside
// it, is set up again, and the crawl goes on where it was.
bool crawlEditorLost(App& a) {
  const Song& s = a.doc.song();
  const std::string& type = run.types[run.idx];
  if (run.channel != kNoId) {
    const Channel* c = s.channel(run.channel);
    if (!c || (run.noteFx && std::none_of(c->noteFx.begin(), c->noteFx.end(), [&](const auto& f) { return f.type == type; }))) return true;
  } else {
    const MixerTrack* m = s.mixerTrack(run.target.owner);
    if (!m || m->slots.empty() || m->slots[0].plugin.type != type) return true;
  }
  if (run.crawlIdx >= run.clicks.size()) return false;
  const ImVec2 c = run.clicks[run.crawlIdx];
  return c.x < run.pos.x || c.y < run.pos.y || c.x >= run.pos.x + run.size.x || c.y >= run.pos.y + run.size.y;
}
void crawlRestore(App& a, const PluginInfo& info) {
  if (run.rebuildWait > 0 && --run.rebuildWait > 0) return;
  if (run.light || run.crawlStep != 0) return;
  // still growing or shrinking after the click before (its size follows its contents a few frames later): a frame more
  ImGuiWindow* ed = ImGui::FindWindowByName("##thumbgen");
  if (ed && run.settling < 12 && (std::fabs(ImGui::CalcWindowNextAutoFitSize(ed).y - ed->Size.y) > 0.5f || std::fabs(run.size.y - run.settledH) > 0.5f)) {
    ++run.settling, run.settledH = run.size.y, run.rebuildWait = 1;
    return;
  }
  run.settling = 0;
  if (run.rebuiltFor == run.crawlIdx + 1 || !crawlEditorLost(a)) return;
  run.rebuiltFor = run.crawlIdx + 1;
  ImGui::ClosePopupsOverWindow(ImGui::FindWindowByName("##thumbgen"), false);
  dropEditor(a);
  if (!setupEditor(a, info)) return;
  if (std::getenv("GL_CRAWL_TRACE")) std::fprintf(stderr, "crawl rebuild before click %zu, the editor was %.0f high\n", run.crawlIdx + 1, static_cast<double>(run.size.y));
  ++run.rebuilt, run.rebuildWait = 6;
}
}  // namespace

namespace {
// K-536: what the guideline check reads of the editor just drawn (call inside its window, after audit::end).
void lookBody(const audit::Report& rep) {
  look::Input& in = run.lookIn;
  in = look::Input{};
  const ImVec2 p = ImGui::GetWindowPos(), s = ImGui::GetWindowSize();
  in.editor = align::Box{p.x + 8, p.y + 8, p.x + s.x - 8, p.y + s.y - 8};
  const align::Scene& sc = rep.scene;
  in.tracks = rep.tracks, in.legends = rep.legends;
  in.cells = rep.gridCells;
  in.cells.insert(in.cells.end(), rep.joinedLeft.begin(), rep.joinedLeft.end());
  std::vector<align::Box> graphs;
  for (const align::Frame& f : sc.frames) {
    if (f.what == "section" || f.what == "panel") in.sections.push_back(f.r);
    else if ((f.what == "display" || f.what == "graph" || f.what == "well") && f.r.w() >= 60 && f.r.h() >= 40) graphs.push_back(f.r);
  }
  const std::vector<align::Box> ink = audit::colourInk(ImGui::GetCurrentWindow(), graphs, sc.texts);
  for (size_t i = 0; i < graphs.size(); ++i) in.graphs.push_back(look::Graph{graphs[i], ink[i]});
  for (const align::Ctl& c : sc.ctls) (c.kind == align::kKnob ? in.knobs : in.controls).push_back(c.r);
  in.ticked = audit::takeKnobTicks();
  for (const align::Text& t : sc.texts)
    if (t.alpha >= 0.05f) in.texts.push_back(look::Run{t.r, t.str, t.size, static_cast<look::Face>(t.face), t.rgb});
}
// The plugin's header, as its window shows it, in a window of its own under the editor.
void lookHeader(App& a, float width) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->Pos.x, vp->Pos.y + vp->Size.y - 90));
  ImGui::SetNextWindowSize(ImVec2(width + 16, 90));
  if (ImGui::Begin("##lookheader", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing)) {
    drawPluginHeader(a, run.target);
    if (const pui::HeaderLayout* L = pui::headerLayout(run.target)) {
      look::Header& h = run.lookIn.header;
      h.drawn = true, h.nameAsText = L->nameAsText, h.mixNamed = L->mixNamed;
      for (const auto& it : L->items) h.items.push_back(look::Item{it.first, align::Box{it.second.x, it.second.y, it.second.z, it.second.w}});
    }
  }
  ImGui::End();
}
void recordLook(const std::string& type) {
  if (!run.look) return;
  std::map<std::string, int> n;
  for (const look::Finding& f : look::check(run.lookIn)) {
    ++n[f.rule];
    char at[96];
    std::snprintf(at, sizeof at, "%.0f,%.0f %.0fx%.0f", static_cast<double>(f.at.x0 - run.pos.x), static_cast<double>(f.at.y0 - run.pos.y),
                  static_cast<double>(f.at.w()), static_cast<double>(f.at.h()));
    std::string d = f.detail;
    for (char& ch : d)
      if (ch == '\t' || ch == '\n') ch = ' ';
    run.lookTsv += type + "\t" + f.rule + "\t" + at + "\t" + d + "\n";
  }
  if (n.empty()) run.lookCounts += "lookcount " + type + " clean 0\n";
  for (const auto& [rule, k] : n) run.lookCounts += "lookcount " + type + " " + rule + " " + std::to_string(k) + "\n";
}
}  // namespace

void thumbDraw(App& a) {
  run.drawn = false;
  if (!run.on || run.idx >= run.types.size()) return;
  if ((run.light || colourlog::path()) && ImGui::GetFrameCount() < 120) return;  // K-457: the first frames of a run are not the theme's yet
  const std::string& type = run.types[run.idx];
  const PluginInfo* info = findPlugin(type);
  if (!info) return;
  if (run.crawling && !run.crawled && !run.varying) crawlRestore(a, *info);
  // (K-539: paused while a page's value pass runs or an editor set up again settles)
  const bool clicking = run.crawling && !run.crawled && !run.varying && run.rebuildWait == 0;
  if (clicking && run.crawlIdx == 0 && run.crawlStep == 0) run.shown = dispconf::take(a.settings, shownKeys()), run.windowsBefore = openWindows(), run.windowsSaid.clear();
  if (clicking) crawlPress();
  if (clicking) crawlStep(a);
  if (run.phase == 0) {
    if (run.light && theme::isDark()) theme::apply(false), ++run.lightReapplied;  // K-457: every editor starts in Light
    run.clicks.clear(), run.clickIds.clear(), run.clickRight.clear();
    if (!setupEditor(a, *info)) return;
  }
  if (run.overlapCrawl && run.setup && run.player != kNoId && run.phase >= 1 && ImGui::GetFrameCount() % 24 == 0) {  // a chord, struck again (many sounds die away)
    for (int n : {45, 52, 60}) a.engine.noteOff(run.player, n);
    for (int n : {45, 52, 60}) a.engine.noteOn(run.player, n, 1.0f);
  }
  const bool auditing = !run.auditDir.empty();
  // Q-16 dev aid: GRIDLINE_AUDIT_TINY=<fraction> draws each editor that much narrower (with GRIDLINE_AUDIT_ONE_WIDTH),
  // so computed clamp bounds cross; a build with a hardened standard library then traps on any std::clamp left with them.
  static const float tiny = [] {
    const char* e = std::getenv("GRIDLINE_AUDIT_TINY");
    return e ? std::clamp(static_cast<float>(std::atof(e)), 0.0f, 1.0f) : 0.0f;
  }();
  const float factor = auditing ? (tiny > 0 ? tiny : kAuditFactors[run.factor]) : 1.0f;
  const float width = (info->editorWidth > 0 ? info->editorWidth : (type == "gl.eq" ? 780.0f : info->kind == PluginKind::NoteFx ? 648.0f : 600.0f)) * factor;
  ImGuiViewport* vp = ImGui::GetMainViewport();
  if (!run.setup) return;
  ImGui::SetNextWindowPos(vp->Pos);
  ImGui::SetNextWindowSizeConstraints(ImVec2(width + 16, 0), ImVec2(width + 16, vp->Size.y));
  ImGui::SetNextWindowFocus();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 8));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
  if (ImGui::Begin("##thumbgen", nullptr,
                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking)) {
    if (auditing) {
      audit::begin();  // layout check
      if (run.factor == 0) audit::bindBegin();
      run.collect = run.crawl && ((!run.crawling && run.factor == 0 && run.phase == 1) || (run.light && run.crawling));  // K-457: and the pages the crawl opens
      imhook::setItemHook(&onItem);  // crawl clicks (run.collect) + J-128 alignment items
      colourlog::begin();
      drawBody(a, width);
      if (clicking) crawlSettle(a);
      imhook::setItemHook(nullptr), run.collect = false;
      audit::collectText(ImGui::GetCurrentWindow());  // J-128: text runs for the alignment check
      if (run.factor == 0) mergeBindings(audit::bindEnd());
      run.report = audit::end();
      if (run.look && run.factor == 0) lookBody(run.report);  // K-536
      if (!run.report.issues.empty() && !std::getenv("GRIDLINE_AUDIT_NOMARK")) {  // outline what is too close to its panel's edge (contact sheet)
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        for (const auto& is : run.report.issues) {
          const inset::Rect& f = run.report.frames[is.frame];
          const inset::Rect& c = run.report.controls[is.control];
          fg->AddRect(ImVec2(f.x0, f.y0), ImVec2(f.x1, f.y1), IM_COL32(255, 160, 0, 140), 0, 0, 1.0f);
          fg->AddRect(ImVec2(c.x0 - 1, c.y0 - 1), ImVec2(c.x1 + 1, c.y1 + 1), IM_COL32(255, 40, 40, 255), 0, 0, 2.0f);
        }
      }
      if (!run.report.findings.empty() && !std::getenv("GRIDLINE_AUDIT_NOMARK")) {  // J-128: alignment findings in magenta
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        for (const auto& f : run.report.findings) {
          fg->AddRect(ImVec2(f.a.x0 - 1, f.a.y0 - 1), ImVec2(f.a.x1 + 1, f.a.y1 + 1), IM_COL32(255, 0, 220, 230), 0, 0, 1.5f);
          if (f.b.w() > 0) fg->AddRect(ImVec2(f.b.x0 - 1, f.b.y0 - 1), ImVec2(f.b.x1 + 1, f.b.y1 + 1), IM_COL32(0, 220, 255, 200), 0, 0, 1.0f);
        }
      }
    } else {
      drawPluginBody(a, run.target, width);
    }
    run.pos = ImGui::GetWindowPos();
    run.size = ImGui::GetWindowSize();
    run.drawn = true;
  }
  ImGui::End();
  ImGui::PopStyleVar(2);
  if (clicking && run.crawlStep == 3) crawlGuard();
  if (auditing && run.look && run.factor == 0 && !run.noteFx) lookHeader(a, width);  // K-536
  if (auditing && run.factor == 0 && run.phase == 2) drawVariants(a, *info, width);
}

namespace {
int& auditIssues() {
  static int n = 0;
  return n;
}
constexpr int kCellW = 420, kCellMaxH = 360, kSheetCols = 4, kSheetRows = 6, kGap = 6;

// K-112c (pre-merge, dev only): with GRIDLINE_DEV_ATLAS set, the audit prints the font atlas's
// texture size and baked glyphs as each editor is captured (to compare runs in different layouts).
void devAtlasLine(const std::string& type) {
  static const bool on = std::getenv("GRIDLINE_DEV_ATLAS") != nullptr;
  if (!on) return;
  ImFontAtlas* at = ImGui::GetIO().Fonts;
  int baked = 0, glyphs = 0;
  if (at->Builder)
    for (int i = 0; i < at->Builder->BakedPool.Size; ++i) ++baked, glyphs += at->Builder->BakedPool[i].Glyphs.Size;
  std::printf("atlas %s: tex %dx%d, %d baked sizes, %d glyphs\n", type.c_str(), at->TexData ? at->TexData->Width : 0,
              at->TexData ? at->TexData->Height : 0, baked, glyphs);
  std::fflush(stdout);
}

// K-155: memory and the caches that could grow, after each editor of the audit has been drawn
// and closed (memory.tsv; with GRIDLINE_AUDIT_MEMLOG set, also a line per editor on stderr).
struct MemRow {
  std::string type;
  double mb = 0, heapMb = 0, sharedMb = 0;
  int atlasW = 0, atlasH = 0, baked = 0, glyphs = 0, windows = 0, textures = 0;
  size_t drawBytes = 0, undoSteps = 0, undoBytes = 0;
  size_t channels = 0;
};
std::vector<MemRow> memRows;
MemRow memNow(App& a, const std::string& type) {
  MemRow r;
  r.type = type;
  // K-302: memory the allocator keeps after it was freed (on Linux also what the software GL
  // driver and its threads freed) is no cost of an editor: given back first, it is not counted.
  // K-324: the driver's frames still being drawn are finished first: a software rasterizer holds
  // their vertex buffers and work lists until then (tens of MB that came and went with timing).
  glFinish();
  platform::releaseFreeMemory();
  r.mb = platform::currentMemoryMb();
  r.heapMb = platform::heapInUseMb();  // K-302
  r.sharedMb = platform::sharedMemoryMb();
  ImFontAtlas* at = ImGui::GetIO().Fonts;
  if (at->TexData) r.atlasW = at->TexData->Width, r.atlasH = at->TexData->Height;
  if (at->Builder)
    for (int i = 0; i < at->Builder->BakedPool.Size; ++i) ++r.baked, r.glyphs += at->Builder->BakedPool[i].Glyphs.Size;
  ImGuiContext* g = ImGui::GetCurrentContext();
  r.windows = g ? g->Windows.Size : 0;
  if (g)
    for (ImGuiWindow* w : g->Windows)
      if (w->DrawList)
        r.drawBytes += static_cast<size_t>(w->DrawList->VtxBuffer.Capacity) * sizeof(ImDrawVert) +
                       static_cast<size_t>(w->DrawList->IdxBuffer.Capacity) * sizeof(ImDrawIdx) +
                       static_cast<size_t>(w->DrawList->CmdBuffer.Capacity) * sizeof(ImDrawCmd);
  r.textures = ImGui::GetPlatformIO().Textures.Size;
  r.undoSteps = a.doc.history().size();
  r.undoBytes = a.doc.history().bytes();
  r.channels = a.doc.song().channels.size();
  return r;
}
void noteMemory(App& a, const std::string& type) {
  if (run.auditDir.empty()) return;
  memRows.push_back(memNow(a, type));
  static const bool log = std::getenv("GRIDLINE_AUDIT_MEMLOG") != nullptr;
  if (!log) return;
  const MemRow& r = memRows.back();
  std::fprintf(stderr, "audit memory %zu %s: %.1f MB (heap %.1f, shared %.1f), atlas %dx%d (%d sizes, %d glyphs), %d windows (draw lists %.1f MB), %d textures, undo %zu (%.1f MB)\n",
               memRows.size(), type.c_str(), r.mb, r.heapMb, r.sharedMb, r.atlasW, r.atlasH, r.baked, r.glyphs, r.windows, static_cast<double>(r.drawBytes) / 1048576.0,
               r.textures, r.undoSteps, static_cast<double>(r.undoBytes) / 1048576.0);
}

// The editor window's pixels (rows top to bottom).
bool grab(int fbW, int fbH, png::Image& img) {
  const ImVec2 sc = ImGui::GetIO().DisplayFramebufferScale;
  const int x0 = static_cast<int>(run.pos.x * sc.x), y0 = static_cast<int>(run.pos.y * sc.y);
  const int w = std::min(static_cast<int>(run.size.x * sc.x), fbW - x0), h = std::min(static_cast<int>(run.size.y * sc.y), fbH - y0);
  if (!run.drawn || w <= 8 || h <= 8) return false;
  img.width = w;
  img.height = h;
  img.channels = 3;
  img.pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
  std::vector<uint8_t> raw(img.pixels.size());
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(x0, fbH - y0 - h, w, h, GL_RGB, GL_UNSIGNED_BYTE, raw.data());
  for (int y = 0; y < h; ++y)
    std::copy_n(raw.data() + static_cast<size_t>(h - 1 - y) * static_cast<size_t>(w) * 3, static_cast<size_t>(w) * 3,
                img.pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 3);
  return true;
}

// K-598: the page as drawn now, in the colour log, and its picture (colour/<type>[-on]_<n>.png).
void recordColours(int fbW, int fbH, const std::string& type, const std::string& state) {
  if (!colourlog::path()) return;
  colourlog::page(type, state, run.pos, run.size, theme::isDark(), run.report);
  png::Image img;
  if (!grab(fbW, fbH, img)) return;
  std::error_code ec;
  fs::create_directories(fs::path(run.auditDir) / "colour", ec);
  png::writeFile((fs::path(run.auditDir) / "colour" / (safeName(type) + (colourlog::allOn() ? "-on_" : "_") + std::to_string(run.variedPages.size()) + ".png")).string(), img);
}

// K-539: the state's picture with its new findings outlined in magenta (overlap_fail/<type>_<n>.png, at most 6 a type).
// GRIDLINE_OVERLAP_SHOTS="<type>@<state>|...": those states' pictures as well, findings or not (overlap_shots/), for a
// before / after of the states a fix was for.
void overlapShot(int fbW, int fbH, const std::string& type, const std::string& state) {
  static const std::string want = [] {
    const char* e = std::getenv("GRIDLINE_OVERLAP_SHOTS");
    return e ? "|" + std::string(e) + "|" : std::string();
  }();
  if (want.empty() || (want.find("|" + type + "@" + state + "|") == std::string::npos && want.find("|" + type + "@*|") == std::string::npos)) return;  // ("type@*": every state)
  png::Image img;
  if (!grab(fbW, fbH, img)) return;
  std::error_code ec;
  fs::create_directories(fs::path(run.auditDir) / "overlap_shots", ec);
  static std::map<std::string, int> n;
  png::writeFile((fs::path(run.auditDir) / "overlap_shots" / (safeName(type) + "_" + std::to_string(++n[type]) + ".png")).string(), img);
  std::fprintf(stderr, "overlap shot: %s %s -> overlap_shots/%s_%d.png\n", type.c_str(), state.c_str(), safeName(type).c_str(), n[type]);
}

bool markedPicture(int fbW, int fbH, const std::vector<align::Box>& marks, const char* folder, const std::string& name) {
  png::Image img;
  if (!grab(fbW, fbH, img)) return false;
  const ImVec2 sc = ImGui::GetIO().DisplayFramebufferScale;
  auto px = [&](int x, int y) {
    if (x < 0 || y < 0 || x >= img.width || y >= img.height) return;
    uint8_t* p = img.pixels.data() + (static_cast<size_t>(y) * static_cast<size_t>(img.width) + static_cast<size_t>(x)) * 3;
    p[0] = 255, p[1] = 0, p[2] = 220;
  };
  for (const align::Box& b : marks) {
    const int x0 = static_cast<int>(b.x0 * sc.x) - 2, y0 = static_cast<int>(b.y0 * sc.y) - 2, x1 = static_cast<int>(b.x1 * sc.x) + 1, y1 = static_cast<int>(b.y1 * sc.y) + 1;
    for (int t = 0; t < 2; ++t) {
      for (int x = x0; x <= x1; ++x) px(x, y0 - t), px(x, y1 + t);
      for (int y = y0; y <= y1; ++y) px(x0 - t, y), px(x1 + t, y);
    }
  }
  std::error_code ec;
  fs::create_directories(fs::path(run.auditDir) / folder, ec);
  return png::writeFile((fs::path(run.auditDir) / folder / name).string(), img);
}

void overlapPicture(int fbW, int fbH, const std::string& type, const std::string& state) {
  overlapShot(fbW, fbH, type, state);
  if (!run.lineNew.empty() && run.linePics[type] < 8) {
    const std::string name = safeName(type) + "_" + std::to_string(run.linePics[type] + 1) + ".png";
    if (markedPicture(fbW, fbH, run.lineNew, "line_fail", name)) ++run.linePics[type], run.lineTsv += "#picture\t" + type + "\t" + state + "\tline_fail/" + name + "\n";
  }
  if (run.overlapNew.empty() || run.overlapPics[type] >= 6) return;
  const std::string name = safeName(type) + "_" + std::to_string(run.overlapPics[type] + 1) + ".png";
  if (markedPicture(fbW, fbH, run.overlapNew, "overlap_fail", name)) ++run.overlapPics[type], run.overlapTsv += "#picture\t" + type + "\t" + state + "\toverlap_fail/" + name + "\n";
}

// K-457: one state of the current editor in Light (its window and any popup it opened).
void grabRect(int fbW, int fbH, ImVec2 pos, ImVec2 size, png::Image& img) {
  const ImVec2 sc = ImGui::GetIO().DisplayFramebufferScale;
  const int x0 = std::max(0, static_cast<int>(pos.x * sc.x)), y0 = std::max(0, static_cast<int>(pos.y * sc.y));
  const int w = std::min(static_cast<int>(size.x * sc.x), fbW - x0), h = std::min(static_cast<int>(size.y * sc.y), fbH - y0);
  img.width = std::max(0, w), img.height = std::max(0, h), img.channels = 3;
  if (w <= 8 || h <= 8) return;
  img.pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
  std::vector<uint8_t> raw(img.pixels.size());
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(x0, fbH - y0 - h, w, h, GL_RGB, GL_UNSIGNED_BYTE, raw.data());
  for (int y = 0; y < h; ++y)
    std::copy_n(raw.data() + static_cast<size_t>(h - 1 - y) * static_cast<size_t>(w) * 3, static_cast<size_t>(w) * 3,
                img.pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 3);
}


// K-457: text contrast of a Light frame. Every glyph quad in this frame's draw data (font atlas
// texels, not the white pixel or the baked lines) inside the checked rectangle is measured against
// the pixels actually drawn behind it: the background is the median of 6 points just above and
// below the glyph box, the ink is the glyph colour blended over it. A glyph another window covers (no pixel
// of the box leans toward its ink) is skipped. Glyphs of one colour on one line join into a run;
// a run under kContrastFail fails, one under kContrastLow is reported (disabled text may sit
// between the two; normal captions should not).
constexpr float kContrastFail = 3.0f, kContrastLow = 4.5f;
struct TextRun {
  float x0, y0, x1, y1, ratio;
  ImU32 col;
  const char* owner;  // the draw list's window
};
float relLum(float r, float g, float b) {
  auto lin = [](float c) { return c <= 0.03928f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
  return 0.2126f * lin(r) + 0.7152f * lin(g) + 0.0722f * lin(b);
}
std::vector<TextRun> lowContrastRuns(const png::Image& img, ImVec2 origin, float scale, const ImGuiWindow* root) {
  std::vector<TextRun> runs;
  const ImDrawData* dd = ImGui::GetDrawData();
  ImFontAtlas* atlas = ImGui::GetIO().Fonts;
  if (!dd || !atlas || img.pixels.empty()) return runs;
  const ImVec2 white = atlas->TexUvWhitePixel;
  ImVec4 lines = atlas->TexUvLines[0];
  for (const ImVec4& l : atlas->TexUvLines)
    lines = ImVec4(std::min(lines.x, l.x), std::min(lines.y, l.y), std::max(lines.z, l.z), std::max(lines.w, l.w));
  const ImTextureID fontTex = atlas->TexRef.GetTexID();
  auto px = [&](int x, int y, float* o) {
    x = gl::clampSafe(x, 0, img.width - 1), y = gl::clampSafe(y, 0, img.height - 1);
    const uint8_t* p = img.pixels.data() + (static_cast<size_t>(y) * static_cast<size_t>(img.width) + static_cast<size_t>(x)) * 3;
    o[0] = p[0] / 255.0f, o[1] = p[1] / 255.0f, o[2] = p[2] / 255.0f;
  };
  const float W = static_cast<float>(img.width) / scale, H = static_cast<float>(img.height) / scale;
  std::vector<const ImDrawList*> lists;  // the checked window and its children only (other windows' text can lie under the rectangle)
  if (ImGuiContext* g = ImGui::GetCurrentContext())
    for (ImGuiWindow* w : g->Windows)
      if (w->Active && w->RootWindow == root) lists.push_back(w->DrawList);
  for (const ImDrawList* dl : lists) {
    for (const ImDrawCmd& cmd : dl->CmdBuffer) {
      if (cmd.UserCallback || cmd.TexRef.GetTexID() != fontTex) continue;
      for (unsigned i = cmd.IdxOffset; i + 5 < cmd.IdxOffset + cmd.ElemCount; i += 6) {
        const unsigned vb = cmd.VtxOffset;
        const ImDrawVert& a = dl->VtxBuffer[static_cast<int>(vb + dl->IdxBuffer[static_cast<int>(i)])];
        const ImDrawVert& c = dl->VtxBuffer[static_cast<int>(vb + dl->IdxBuffer[static_cast<int>(i + 2)])];
        if (a.col != c.col || (a.col >> IM_COL32_A_SHIFT) < 24) continue;
        const ImVec2 uv((a.uv.x + c.uv.x) * 0.5f, (a.uv.y + c.uv.y) * 0.5f);
        if (std::fabs(a.uv.x - c.uv.x) < 1e-7f || std::fabs(a.uv.y - c.uv.y) < 1e-7f) continue;  // a solid fill
        if (std::fabs(uv.x - white.x) < 1e-6f && std::fabs(uv.y - white.y) < 1e-6f) continue;
        if (uv.x >= lines.x && uv.x <= lines.z && uv.y >= lines.y && uv.y <= lines.w) continue;  // baked anti-aliased lines
        float x0 = std::max(std::min(a.pos.x, c.pos.x), cmd.ClipRect.x) - origin.x, y0 = std::max(std::min(a.pos.y, c.pos.y), cmd.ClipRect.y) - origin.y;
        float x1 = std::min(std::max(a.pos.x, c.pos.x), cmd.ClipRect.z) - origin.x, y1 = std::min(std::max(a.pos.y, c.pos.y), cmd.ClipRect.w) - origin.y;
        if (x1 - x0 < 2.0f || y1 - y0 < 4.0f || x0 < 0 || y0 < 0 || x1 > W || y1 > H) continue;
        // background: the median luma of 8 points just outside the box
        std::array<std::array<float, 3>, 6> bg{};  // above and below only: a neighbouring letter can touch the sides
        const float mx = (x0 + x1) * 0.5f;
        const float pts[6][2] = {{x0, y0 - 1.5f}, {mx, y0 - 1.5f}, {x1 - 0.5f, y0 - 1.5f}, {x0, y1 + 1.5f}, {mx, y1 + 1.5f}, {x1 - 0.5f, y1 + 1.5f}};
        for (int k = 0; k < 6; ++k) px(static_cast<int>(pts[k][0] * scale), static_cast<int>(pts[k][1] * scale), bg[static_cast<size_t>(k)].data());
        std::sort(bg.begin(), bg.end(), [](const auto& p, const auto& q) { return p[0] + p[1] + p[2] < q[0] + q[1] + q[2]; });
        const float* b = bg[3].data();
        const ImVec4 t = ImGui::ColorConvertU32ToFloat4(a.col);
        const float ink[3] = {t.x * t.w + b[0] * (1 - t.w), t.y * t.w + b[1] * (1 - t.w), t.z * t.w + b[2] * (1 - t.w)};
        const float lb = relLum(b[0], b[1], b[2]), li = relLum(ink[0], ink[1], ink[2]);
        const float ratio = (std::max(lb, li) + 0.05f) / (std::min(lb, li) + 0.05f);
        if (ratio >= kContrastLow) continue;
        // visible? some pixel of the box leans at least halfway from the background toward the ink
        const float d[3] = {ink[0] - b[0], ink[1] - b[1], ink[2] - b[2]};
        const float dd2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (dd2 > 0.0004f) {
          float best = 0;
          for (int y = static_cast<int>(y0 * scale); y < static_cast<int>(y1 * scale); ++y)
            for (int x = static_cast<int>(x0 * scale); x < static_cast<int>(x1 * scale); ++x) {
              float q[3];
              px(x, y, q);
              best = std::max(best, ((q[0] - b[0]) * d[0] + (q[1] - b[1]) * d[1] + (q[2] - b[2]) * d[2]) / dd2);
            }
          if (best < 0.5f) continue;
        }
        if (!runs.empty() && runs.back().col == a.col && std::fabs(runs.back().y0 - y0) < 3 && x0 - runs.back().x1 < 8 && x0 >= runs.back().x0 - 1) {
          TextRun& r = runs.back();
          r.x1 = std::max(r.x1, x1), r.y1 = std::max(r.y1, y1), r.ratio = std::min(r.ratio, ratio);
        } else {
          runs.push_back({x0, y0, x1, y1, ratio, a.col, dl->_OwnerName ? dl->_OwnerName : ""});
        }
      }
    }
  }
  return runs;
}

void lightCheck(int fbW, int fbH, const std::string& state) {
  if (!run.drawn || run.idx >= run.types.size()) return;
  const std::string& type = run.types[run.idx];
  const float scale = ImGui::GetIO().DisplayFramebufferScale.x > 0 ? ImGui::GetIO().DisplayFramebufferScale.x : 1.0f;
  std::vector<std::pair<ImVec2, ImVec2>> rects{{run.pos, run.size}};
  std::vector<const ImGuiWindow*> rectWins{ImGui::FindWindowByName("##thumbgen")};
  if (ImGuiContext* g = ImGui::GetCurrentContext())
    for (const ImGuiPopupData& pd : g->OpenPopupStack)
      if (pd.Window && pd.Window->WasActive) rects.push_back({pd.Window->Pos, pd.Window->Size}), rectWins.push_back(pd.Window->RootWindow);
  ++run.lightStates, ++run.lightTypeStates;
  bool failed = false, contrastFailed = false;
  png::Image contrastPic;
  for (size_t ri = 0; ri < rects.size(); ++ri) {
    png::Image img;
    grabRect(fbW, fbH, rects[ri].first, rects[ri].second, img);
    if (img.pixels.empty()) continue;
    for (const TextRun& r : lowContrastRuns(img, rects[ri].first, scale, rectWins[ri])) {  // K-457: text contrast
      if (r.x1 - r.x0 < 8) continue;  // a lone glyph (a bullet, an arrow) is not a caption
      char line[384];
      const bool fail = r.ratio < kContrastFail;
      std::snprintf(line, sizeof line, "%s\t%s%s\t%d\t%d\t%d\t%d\t%.2f\t%08X\t%s\t%.60s\n", type.c_str(), state.c_str(), ri ? " (popup)" : "", static_cast<int>(r.x0),
                    static_cast<int>(r.y0), static_cast<int>(r.x1 - r.x0), static_cast<int>(r.y1 - r.y0), static_cast<double>(r.ratio), r.col, fail ? "fail" : "low", r.owner);
      run.contrastTsv += line;
      if (fail) contrastFailed = true;
      else ++run.contrastLowRuns;
      if (run.contrastPics < 4 && (fail || r.ratio < kContrastLow)) {  // the first few states with weak text: a picture, the runs outlined
        if (contrastPic.pixels.empty()) contrastPic = img;
        const int X0 = static_cast<int>(r.x0 * scale) - 1, X1 = static_cast<int>(r.x1 * scale) + 1, Y0 = static_cast<int>(r.y0 * scale) - 1, Y1 = static_cast<int>(r.y1 * scale) + 1;
        for (int x = std::max(0, X0); x < std::min(contrastPic.width, X1); ++x)
          for (int y : {Y0, Y1})
            if (y >= 0 && y < contrastPic.height) {
              uint8_t* q = contrastPic.pixels.data() + (static_cast<size_t>(y) * static_cast<size_t>(contrastPic.width) + static_cast<size_t>(x)) * 3;
              q[0] = fail ? 255 : 0, q[1] = 0, q[2] = fail ? 220 : 255;
            }
      }
    }
    if (!contrastPic.pixels.empty() && ri == 0 && contrastFailed) {  // a failing state only
      ++run.contrastPics;
      std::error_code ec;
      fs::create_directories(fs::path(run.auditDir) / "light_contrast", ec);
      char name[160];
      std::snprintf(name, sizeof name, "%s_%03d.png", safeName(type).c_str(), run.lightTypeStates);
      png::writeFile((fs::path(run.auditDir) / "light_contrast" / name).string(), contrastPic);
      contrastPic = png::Image();
    }
    contrastPic = png::Image();
    for (const DarkRegion& r : darkRegions(img, scale)) {
      char line[256];
      std::snprintf(line, sizeof line, "%s\t%s%s\t%d\t%d\t%d\t%d\n", type.c_str(), state.c_str(), ri ? " (popup)" : "", r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0);
      bool allowed = false;  // inside a listed box of true content (6 px slack)
      if (auto it = run.lightAllow.find(type); it != run.lightAllow.end() && ri == 0)
        for (const auto& b : it->second)
          allowed = allowed || (r.x0 >= b[0] - 6 && r.y0 >= b[1] - 6 && r.x1 <= b[0] + b[2] + 6 && r.y1 <= b[1] + b[3] + 6);
      if (allowed) {
        run.lightTsv += std::string(line).insert(std::string(line).size() - 1, "\tallowed");
        continue;
      }
      run.lightTsv += line;
      if (!failed) {  // the first failing state of an editor: its picture, the region outlined
        failed = true;
        if (run.lightTypePics < 6) {  // the first few failing states of an editor
          ++run.lightTypePics;
          png::Image m = img;
          for (const DarkRegion& q : darkRegions(img, scale))
            for (int t = 0; t < 2; ++t)
              for (int x = static_cast<int>(static_cast<float>(q.x0) * scale); x < std::min(m.width, static_cast<int>(static_cast<float>(q.x1) * scale)); ++x)
                for (int y : {static_cast<int>(static_cast<float>(q.y0) * scale) + t, std::min(m.height - 1, static_cast<int>(static_cast<float>(q.y1) * scale)) - t}) {
                  if (y < 0 || y >= m.height) continue;
                  uint8_t* px = m.pixels.data() + (static_cast<size_t>(y) * static_cast<size_t>(m.width) + static_cast<size_t>(x)) * 3;
                  px[0] = 255, px[1] = 0, px[2] = 220;
                }
          std::error_code ec;
          fs::create_directories(fs::path(run.auditDir) / "light_fail", ec);
          char name[160];
          std::snprintf(name, sizeof name, "%s_%03d.png", safeName(type).c_str(), run.lightTypeStates);
          png::writeFile((fs::path(run.auditDir) / "light_fail" / name).string(), m);
        }
      }
    }
  }
  if (contrastFailed) {
    ++run.contrastFailStates;
    if (!run.contrastTypeFailed) run.contrastTypeFailed = true, run.contrastFailTypes.push_back(type);
  }
  if (failed) {
    ++run.lightFailStates;
    if (!run.lightTypeFailed) run.lightTypeFailed = true, run.lightFailTypes.push_back(type);
  }
}

// K-457: the audit is of Light; after every state it checks, the app must still be in Light. A click that switched
// it (Plasma's theme button, say) is that editor's failure, named by its click, and Light is put back at once. The
// switch opened "Keep this theme?" (confirmTheme): it is settled here, reverted now, so its countdown cannot revert
// the settings later in the crawl and switch the app out of Light a second time, counted against a later click.
void lightKept(const std::string& state) {
  if (!theme::isDark() || run.idx >= run.types.size()) return;
  const std::string& type = run.types[run.idx];
  ++run.themeFlipCount;
  run.themeFlips += " " + type + " (" + state + ")";
  run.lightTsv += type + "\t" + state + "\ttheme switched to Dark\n";
  if (!run.lightTypeFailed) run.lightTypeFailed = true, run.lightFailTypes.push_back(type);
  dispconf::confirm().revert();
  theme::apply(false);
}

// Contact sheets (kSheetCols x kSheetRows editors a page) and the TSV.
void finishAudit() {
  const fs::path dir(run.auditDir);
  const size_t perSheet = static_cast<size_t>(kSheetCols * kSheetRows);
  for (size_t first = 0, page = 1; first < run.cells.size(); first += perSheet, ++page) {
    const size_t n = std::min(perSheet, run.cells.size() - first);
    const int rows = static_cast<int>((n + kSheetCols - 1) / kSheetCols);
    png::Image sheet;
    sheet.channels = 3;
    sheet.width = kSheetCols * (kCellW + kGap) + kGap;
    sheet.height = rows * (kCellMaxH + kGap) + kGap;
    sheet.pixels.assign(static_cast<size_t>(sheet.width) * static_cast<size_t>(sheet.height) * 3, 24);
    for (size_t i = 0; i < n; ++i) {
      const png::Image& c = run.cells[first + i];
      const int cx = kGap + static_cast<int>(i % kSheetCols) * (kCellW + kGap), cy = kGap + static_cast<int>(i / kSheetCols) * (kCellMaxH + kGap);
      for (int y = 0; y < std::min(c.height, kCellMaxH); ++y)
        std::copy_n(c.pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(c.width) * 3, static_cast<size_t>(std::min(c.width, kCellW)) * 3,
                    sheet.pixels.data() + (static_cast<size_t>(cy + y) * static_cast<size_t>(sheet.width) + static_cast<size_t>(cx)) * 3);
    }
    char name[32];
    std::snprintf(name, sizeof name, "sheet_%02zu.png", page);
    png::writeFile((dir / name).string(), sheet);
  }
  if (run.look) {  // K-536
    if (FILE* f = std::fopen((dir / "look_lines.tsv").string().c_str(), "wb")) std::fputs(run.lookLineTsv.c_str(), f), std::fclose(f);
    if (FILE* f = std::fopen((dir / "look_margins.tsv").string().c_str(), "wb")) std::fputs(run.marginTsv.c_str(), f), std::fclose(f);
    if (FILE* f = std::fopen((dir / "look_lint.tsv").string().c_str(), "wb")) {
      std::fwrite(run.lookTsv.data(), 1, run.lookTsv.size(), f);
      std::fclose(f);
    }
    std::fprintf(stderr, "%slook lint: %zu editors\n", run.lookCounts.c_str(), run.types.size());
  }
  if (run.overlapCrawl) {  // K-539
    if (FILE* f = std::fopen((dir / "overlap_crawl.tsv").string().c_str(), "wb")) {
      std::fwrite(run.overlapTsv.data(), 1, run.overlapTsv.size(), f);
      std::fclose(f);
    }
    std::string list;
    for (const std::string& t : run.overlapFailTypes) list += " " + t;
    std::fprintf(stderr, "crawl clicks: %d made, %d astray\n", run.clicksMade, run.clicksAstray);
    std::fprintf(stderr, "overlap crawl: %zu editors, %d states; %d findings, %d not allowed in %zu editors:%s\n", run.types.size(), run.overlapStates,
                 run.overlapFindings, run.overlapFails, run.overlapFailTypes.size(), list.c_str());
    if (FILE* f = std::fopen((dir / "crawl_pages.tsv").string().c_str(), "wb")) {
      std::fwrite(run.pagesTsv.data(), 1, run.pagesTsv.size(), f);
      std::fclose(f);
    }
    if (FILE* f = std::fopen((dir / "crowd_crawl.tsv").string().c_str(), "wb")) {  // K-544
      std::fwrite(run.crowdTsv.data(), 1, run.crowdTsv.size(), f);
      std::fclose(f);
    }
    if (FILE* f = std::fopen((dir / "line_crawl.tsv").string().c_str(), "wb")) {
      std::fwrite(run.lineTsv.data(), 1, run.lineTsv.size(), f);
      std::fclose(f);
    }
    if (FILE* f = std::fopen((fs::path(run.auditDir) / "covered_unconfirmed.tsv").string().c_str(), "wb")) {
      std::fwrite(run.unconfirmedTsv.data(), 1, run.unconfirmedTsv.size(), f);
      std::fclose(f);
    }
    std::fprintf(stderr, "covered, not confirmed: %d words (covered_unconfirmed.tsv)\n", run.unconfirmed);
    int lines[3] = {};
    for (const auto& [t, c] : run.lineCounts) {
      std::fprintf(stderr, "linecount %s %d %d %d\n", t.c_str(), c[0], c[1], c[2]);
      for (int g = 0; g < 3; ++g) lines[g] += c[static_cast<size_t>(g)];
    }
    std::fprintf(stderr, "line check: %zu editors; %d words with a curve or handle through them, %d with a grid line, %d with a frame or divider (%.1f s)\n",
                 run.lineCounts.size(), lines[0], lines[1], lines[2], run.lineMs / 1000.0);
    if (FILE* f = std::fopen((dir / "crawl_windows.tsv").string().c_str(), "wb")) {
      std::fwrite(run.guardTsv.data(), 1, run.guardTsv.size(), f);
      std::fclose(f);
    }
    std::fprintf(stderr, "crawl guard: %d clicks taken by a window that is not the editor's, %d by an editor's own modal window, %d that met no window, %d closed an editor's pop-up; %d display changes put back\n",
                 run.guardForeign, run.guardOwn, run.guardOutside, run.guardPopup, run.guardPutBack);
    for (const auto& [t, n] : run.pagesLeft)
      std::fprintf(stderr, "crawl pages: %s stopped at %zu pages; %d later clicks opened one whose controls were not varied\n", t.c_str(), kVariedMost, n);
    if (run.rebuilt > 0) std::fprintf(stderr, "crawl rebuilt: %d editors set up again after a click removed or folded them\n", run.rebuilt);
    int crowdN = 0, centreN = 0, gridN = 0;
    for (const auto& [t, c] : run.crowdCounts) {
      std::fprintf(stderr, "crowdcount %s %d %d %d\n", t.c_str(), c[0], c[1], c[2]);
      crowdN += c[0], centreN += c[1], gridN += c[2];
    }
    std::fprintf(stderr, "crowd check: %zu editors; %d crowded, %d off centre, %d uneven field gaps\n", run.crowdCounts.size(), crowdN, centreN, gridN);
  }
  if (run.light) {  // K-457
    if (FILE* f = std::fopen((dir / "light_audit.tsv").string().c_str(), "wb")) {
      std::fwrite(run.lightTsv.data(), 1, run.lightTsv.size(), f);
      std::fclose(f);
    }
    std::string list;
    for (const std::string& t : run.lightFailTypes) list += " " + t;
    if (FILE* f = std::fopen((dir / "light_contrast.tsv").string().c_str(), "wb")) {
      std::fwrite(run.contrastTsv.data(), 1, run.contrastTsv.size(), f);
      std::fclose(f);
    }
    std::string clist;
    for (const std::string& t : run.contrastFailTypes) clist += " " + t;
    std::fprintf(stderr, "light contrast: %zu editors with text under 3:1 in %d states (%d runs between 3:1 and 4.5:1):%s\n", run.contrastFailTypes.size(),
                 run.contrastFailStates, run.contrastLowRuns, clist.c_str());
    std::fprintf(stderr, "light audit: %zu editors, %d states checked; %zu editors with dark regions in %d states:%s\n", run.types.size(), run.lightStates,
                 run.lightFailTypes.size(), run.lightFailStates, list.c_str());
    std::fprintf(stderr, "light audit theme: %d clicks switched the app out of Light; Light put back before %d editors:%s\n", run.themeFlipCount,
                 run.lightReapplied, run.themeFlips.c_str());
    // K-490: the drawing it took (a slow software OpenGL ran out of time drawing frames whose pixels nobody read)
    std::fprintf(stderr, "light audit frames: %d drawn for %d states (%.2f a state)\n", run.lightDrawn, run.lightStates,
                 run.lightStates > 0 ? static_cast<double>(run.lightDrawn) / run.lightStates : 0.0);
  }
  if (FILE* f = std::fopen((dir / "layout_audit.tsv").string().c_str(), "wb")) {
    std::fwrite(run.tsv.data(), 1, run.tsv.size(), f);
    std::fclose(f);
  }
  {  // K-547: every dropdown whose value did not fit the width it was drawn at, over every editor and state
    const std::string cf = ui::combofit::report();  // (only those that do not fit; combofit_all.tsv lists every one)
    const std::string cfAll = ui::combofit::report(true);
    if (FILE* f = std::fopen((dir / "combofit_all.tsv").string().c_str(), "wb")) {
      std::fwrite(cfAll.data(), 1, cfAll.size(), f);
      std::fclose(f);
    }
    if (FILE* f = std::fopen((dir / "combofit.tsv").string().c_str(), "wb")) {
      std::fwrite(cf.data(), 1, cf.size(), f);
      std::fclose(f);
    }
    std::fprintf(stderr, "combo fit: %d dropdowns whose value does not fit (combofit.tsv)\n", static_cast<int>(std::count(cf.begin(), cf.end(), '\n')));
  }
  if (FILE* f = std::fopen((dir / "alignment.tsv").string().c_str(), "wb")) {  // J-128
    std::fwrite(run.alignTsv.data(), 1, run.alignTsv.size(), f);
    std::fclose(f);
  }
  if (FILE* f = std::fopen((dir / "small_dials.tsv").string().c_str(), "wb")) {  // K-499 batch 4 (census only)
    std::fwrite(run.smallDialTsv.data(), 1, run.smallDialTsv.size(), f);
    std::fclose(f);
  }
  std::fprintf(stderr, "small dials (under %.0f px, width x1): %d in %zu editors (small_dials.tsv)\n", static_cast<double>(ui::KnobMinSize()),
               run.smallDials, run.smallDialEditors.size());
  if (FILE* f = std::fopen((dir / "header_ellipsis.tsv").string().c_str(), "wb")) {  // K-544
    std::fwrite(run.headerEllipsisTsv.data(), 1, run.headerEllipsisTsv.size(), f);
    std::fclose(f);
  }
  std::fprintf(stderr, "header ellipsis (width x1): %d in %zu editors (header_ellipsis.tsv)\n", run.headerEllipsis, run.headerEllipsisEditors.size());
  if (std::getenv("GRIDLINE_AUDIT_ELLIPSIS"))
    if (FILE* f = std::fopen((dir / "ellipsis.tsv").string().c_str(), "wb")) {  // K-518 dev aid
      std::fwrite(run.ellipsisTsv.data(), 1, run.ellipsisTsv.size(), f);
      std::fclose(f);
    }
  if (FILE* f = std::fopen((dir / "param_bindings.tsv").string().c_str(), "wb")) {  // J-92
    std::fwrite(run.bindTsv.data(), 1, run.bindTsv.size(), f);
    std::fclose(f);
  }
  if (FILE* f = std::fopen((dir / "memory.tsv").string().c_str(), "wb")) {  // K-155
    std::fprintf(f, "n\ttype\tmemory_mb\theap_mb\tshared_mb\tatlas\tbaked_sizes\tglyphs\twindows\tdraw_list_mb\ttextures\tundo_steps\tundo_mb\tchannels\n");
    for (size_t i = 0; i < memRows.size(); ++i) {
      const MemRow& r = memRows[i];
      std::fprintf(f, "%zu\t%s\t%.1f\t%.1f\t%.1f\t%dx%d\t%d\t%d\t%d\t%.2f\t%d\t%zu\t%.2f\t%zu\n", i + 1, r.type.c_str(), r.mb, r.heapMb, r.sharedMb, r.atlasW, r.atlasH, r.baked, r.glyphs,
                   r.windows, static_cast<double>(r.drawBytes) / 1048576.0, r.textures, r.undoSteps, static_cast<double>(r.undoBytes) / 1048576.0,
                   r.channels);
    }
    std::fclose(f);
  }
  if (FILE* f = std::fopen((dir / "alignment_counts.tsv").string().c_str(), "wb")) {  // J-128: a baseline candidate
    const std::string s = align::countsTsv(run.alignCounts);
    std::fwrite(s.data(), 1, s.size(), f);
    std::fclose(f);
  }
  auditIssues() = run.light ? static_cast<int>(run.lightFailTypes.size()) : run.overlapCrawl ? run.overlapFails : run.issueCount;  // K-539: the overlap crawl fails on its findings only  // K-457: the light audit fails on dark regions only
  std::fprintf(stderr, "layout audit: %zu editors, %d with issues at width x1, %d issues in all\n", run.types.size(), run.editorsWithIssues,
               run.issueCount);
  std::fprintf(stderr, "alignment audit: %d editors with findings at width x1; findings x1 %d, x1.5 %d, x2 %d\n", run.alignEditors, run.alignCount[0],
               run.alignCount[1], run.alignCount[2]);
  // K-155 memory gate. GRIDLINE_AUDIT_DRAW_MAX_MB: the windows' draw buffers stay under that
  // after every editor. With GRIDLINE_AUDIT_REPEAT (3 rounds or more), the rounds after the second
  // add no windows, no draw buffers and at most GRIDLINE_AUDIT_MEM_GROWTH_MB (default 48) of memory:
  // an editor opened and closed again costs nothing more.
  {
    int bad = 0;
    if (const char* lim = std::getenv("GRIDLINE_AUDIT_DRAW_MAX_MB"); lim && !memRows.empty()) {
      const double limit = std::atof(lim);
      double most = 0;
      std::string at;
      for (const MemRow& r : memRows)
        if (static_cast<double>(r.drawBytes) / 1048576.0 > most) most = static_cast<double>(r.drawBytes) / 1048576.0, at = r.type;
      std::fprintf(stderr, "memory gate: draw buffers at most %.1f MB (after %s), limit %.0f MB\n", most, at.c_str(), limit);
      if (most > limit) ++bad;
    }
    const size_t n = auditRepeat >= 3 ? memRows.size() / static_cast<size_t>(auditRepeat) : 0;
    if (n > 0 && memRows.size() == n * static_cast<size_t>(auditRepeat)) {
      const MemRow& a2 = memRows[2 * n - 1];
      const MemRow& z = memRows.back();
      const char* g = std::getenv("GRIDLINE_AUDIT_MEM_GROWTH_MB");
      const double growth = g ? std::atof(g) : 48.0;
      const double drawGrowth = (static_cast<double>(z.drawBytes) - static_cast<double>(a2.drawBytes)) / 1048576.0;
      std::fprintf(stderr, "memory gate: rounds 3-%d after round 2: memory %+.1f MB (limit %.0f), windows %+d, draw buffers %+.1f MB\n", auditRepeat,
                   z.mb - a2.mb, growth, z.windows - a2.windows, drawGrowth);
      // K-302: each round's end, the resident memory and the allocator's live bytes, so a CI log
      // tells growth of Gridline's own allocations from memory a driver or the allocator keeps.
      std::string ends = "memory gate: at the end of each round: memory";
      char v[48];
      for (int k = 1; k <= auditRepeat; ++k) std::snprintf(v, sizeof v, " %.1f", memRows[static_cast<size_t>(k) * n - 1].mb), ends += v;
      ends += " MB, heap";
      for (int k = 1; k <= auditRepeat; ++k) std::snprintf(v, sizeof v, " %.1f", memRows[static_cast<size_t>(k) * n - 1].heapMb), ends += v;
      ends += " MB, shared";
      for (int k = 1; k <= auditRepeat; ++k) std::snprintf(v, sizeof v, " %.1f", memRows[static_cast<size_t>(k) * n - 1].sharedMb), ends += v;
      std::fprintf(stderr, "%s MB\n", ends.c_str());
      if (z.mb - a2.mb > growth || z.windows > a2.windows || drawGrowth > 1.0) ++bad;
    }
    if (bad) {
      // K-324: the rows themselves, as CI keeps only the test's output (not memory.tsv).
      for (size_t i = 0; i < memRows.size(); ++i) {
        const MemRow& r = memRows[i];
        std::fprintf(stderr, "memory row %zu %s: memory %.1f MB, heap %.1f MB, atlas %dx%d (%d sizes), %d windows, %d textures, undo %zu\n", i + 1,
                     r.type.c_str(), r.mb, r.heapMb, r.atlasW, r.atlasH, r.baked, r.windows, r.textures, r.undoSteps);
      }
      std::fprintf(stderr, "memory regression: see memory.tsv\n");
    }
    auditIssues() += bad;
  }
  // J-128 regression gate: GRIDLINE_ALIGN_BASELINE / GRIDLINE_ALIGN_ALLOW (AlignCheck.h gate()).
  if (const char* base = std::getenv("GRIDLINE_ALIGN_BASELINE"); base && !fs::exists(fs::path(base))) {
    std::fprintf(stderr, "alignment gate: no baseline at %s (skipped)\n", base);
  } else if (base) {
    const char* allow = std::getenv("GRIDLINE_ALIGN_ALLOW");
    const auto bad = align::gate(run.alignCounts, readText(base), allow ? readText(allow) : std::string());
    for (const std::string& b : bad) std::fprintf(stderr, "alignment regression: %s\n", b.c_str());
    std::fprintf(stderr, "alignment gate: %zu regressions (see alignment.tsv)\n", bad.size());
    auditIssues() += static_cast<int>(bad.size());
  }
}
}  // namespace

namespace {
void teardown(App& a) {
  dropEditor(a);
  // K-155: windows the closed editor left (child regions inside its variants) give their draw
  // buffers back now, as ImGui does by itself only after a minute without use.
  if (ImGuiContext* g = ImGui::GetCurrentContext())
    for (ImGuiWindow* w : g->Windows)
      if (w->LastFrameActive < g->FrameCount - 1 && !w->MemoryCompacted) ImGui::GcCompactTransientWindowBuffers(w);
  noteMemory(a, run.types[run.idx]);
  run.phase = 0;
  ++run.idx, run.rebuiltFor = 0;
}
}  // namespace

void thumbNoteDrawn() {
  if (run.on && run.light) ++run.lightDrawn;  // K-490
}

// K-490: in the light audit's crawl a click takes four frames (the press, the release, two to show what it opened)
// and only the last is read (thumbCapture at crawlStep 3); the others are laid out and take their input, unrasterized
// (as --no-draw). What the audit finds is unchanged; on a software OpenGL it was most of the run's time.
bool thumbSkipDraw() { return run.on && (run.light || colourlog::path()) && run.crawling && !run.crawled && run.crawlStep != 3; }

bool thumbCapture(App& a, int fbW, int fbH) {
  if (!run.on) return true;
  if ((run.light || colourlog::path()) && ImGui::GetFrameCount() < 120) return true;  // K-457 (see thumbDraw)
  if (run.varying) {  // K-539 (see ThumbRun::variants)
    const ThumbRun::Variant& v = run.variants[run.varIdx];
    if (run.varStep == 0) {
      if (v.ends == 0) a.doc.setParam(runParam(v.k), v.v, false);
      else if (const PluginInfo* pi = findPlugin(run.types[run.idx]))
        for (size_t i = 0; i < run.held.size(); ++i) {
          const ThumbRun::Held& h = run.held[i];
          const ParamDesc& d = pi->params[static_cast<size_t>(h.k)];
          const float step = h.among > 1 ? 0.5f * static_cast<float>(h.nth) / static_cast<float>(h.among) : 0.0f;
          const int turn = h.among > 1 ? h.nth : static_cast<int>(i);
          const bool most = v.ends == 1 || (v.ends == 3 && turn % 2 == 0) || (v.ends == 4 && turn % 2 == 1);
          a.doc.setParam(runParam(h.k), v.ends < 0 ? h.v : d.fromNormalized(static_cast<double>(most ? 1.0f - step : step)), false);
        }
      a.syncEngine();
    }
    if (++run.varStep >= (v.restore ? 2 : 3)) {
      if (!v.restore) {
        const PluginInfo* info = findPlugin(run.types[run.idx]);
        const ParamDesc* d = info && v.k < static_cast<int>(info->params.size()) ? &info->params[static_cast<size_t>(v.k)] : nullptr;
        const std::string st = (run.variedPages.size() > 1 ? "page " + std::to_string(run.variedPages.size()) + ", value " : std::string("value ")) +
                               (v.ends == 1   ? "all at their most"
                                : v.ends == 2 ? "all at their least"
                                : v.ends > 2  ? "all at their ends by turns " + std::to_string(v.ends - 2)
                                              : (d ? d->name : std::to_string(v.k)) + " = " + (d ? d->format(v.v) : std::to_string(v.v)));
        recordOverlaps(run.types[run.idx], st, v.ends > 0);
        overlapPicture(fbW, fbH, run.types[run.idx], st);
      }
      run.varStep = 0;
      if (++run.varIdx >= run.variants.size()) {
        run.varying = false;
        if (run.crawling) {
          // a page's pass: the crawl goes on
        } else if (run.crawl && run.setup) {
          run.crawling = true, run.crawled = false, run.crawlIdx = 0, run.crawlStep = 0;  // then the clicks
        } else {
          writeBindings(run.types[run.idx]);
          teardown(a);
        }
      }
    }
    return true;
  }
  if (run.crawling && run.rebuildWait > 0) return true;
  if (run.crawling) {  // --binding-crawl (see crawlStep)
    if (!run.crawled) {
      if (run.overlapCrawl && run.crawlStep == 3) {  // K-539: every state the crawl opens
        const std::string st = "click " + std::to_string(run.crawlIdx + 1) + " @" + std::to_string(static_cast<int>(run.clicks[run.crawlIdx].x - run.pos.x)) + "," +
                               std::to_string(static_cast<int>(run.clicks[run.crawlIdx].y - run.pos.y));
        recordOverlaps(run.types[run.idx], st);
        overlapPicture(fbW, fbH, run.types[run.idx], st);
        if (std::set<std::string> seen = pageWords(); newPage(seen, run.seenPages)) run.seenPages.push_back(std::move(seen));
        {  // a page the clicks opened: its own value pass (the crawl waits)
          std::set<std::string> w = pageWords();
          if (!newPage(w, run.variedPages)) {
            // (seen before)
          } else if (run.variedPages.size() >= kVariedMost) {
            ++run.pagesLeft[run.types[run.idx]];  // said at the end: the limit is never silent
          } else {
            run.variedPages.push_back(std::move(w));
            buildVariants(a);
            if (run.varying) return true;
          }
        }
      }
      if (colourlog::path() && run.crawlStep == 3 && run.variedPages.size() < 24)  // K-598: every page the clicks open
        if (std::set<std::string> w = pageWords(); newPage(w, run.variedPages)) {
          run.variedPages.push_back(std::move(w));
          recordColours(fbW, fbH, run.types[run.idx], "click " + std::to_string(run.crawlIdx + 1));
        }
      if (run.light && run.crawlStep == 4) {  // K-457 (one frame after the press settles, see crawlStep)
        const std::string st = "click " + std::to_string(run.crawlIdx + 1) + (run.crawlIdx < run.clickRight.size() && run.clickRight[run.crawlIdx] ? " (right)" : "") + " @" +
                               std::to_string(static_cast<int>(run.clicks[run.crawlIdx].x - run.pos.x)) + "," + std::to_string(static_cast<int>(run.clicks[run.crawlIdx].y - run.pos.y));
        lightCheck(fbW, fbH, st);
        lightKept(st);
      }
      return true;
    }
    run.crawling = false;
    if (run.overlapCrawl) {
      const std::string row = run.types[run.idx] + "\t" + std::to_string(run.seenPages.size()) + "\t" + std::to_string(run.clicks.size()) + "\t" + std::to_string(run.overlapStates - run.statesBefore);
      run.pagesTsv += row + "\n";
      std::fprintf(stderr, "crawlpages %s %zu %zu%s\n", run.types[run.idx].c_str(), run.seenPages.size(), run.clicks.size(),
                   run.seenPages.size() > kVariedMost ? " (more pages than get a value pass)" : "");
    }
    writeBindings(run.types[run.idx]);
    teardown(a);
    return true;
  }
  if (run.idx >= run.types.size()) {
    if (!run.auditDir.empty()) finishAudit();
    else std::fprintf(stderr, "thumbnails: %d written\n", run.written);
    return false;
  }
  if (run.phase >= 4 && !run.auditDir.empty()) {
    const std::string& type = run.types[run.idx];
    const audit::Report& r = run.report;
    char line[512];
    for (const auto& is : r.issues) {
      static const char* side[4] = {"left", "top", "right", "bottom"};
      const inset::Rect& c = r.controls[is.control];
      const inset::Rect& f = r.frames[is.frame];
      std::snprintf(line, sizeof line, "%s\t%.1f\t%zu\t%s@%.0f,%.0f %.0fx%.0f\t%s@%.0f,%.0f %.0fx%.0f\t%.1f\t%s\n", type.c_str(),
                    static_cast<double>(kAuditFactors[run.factor]), r.issues.size(), r.controlWhat[is.control].c_str(),
                    static_cast<double>(c.x0 - run.pos.x), static_cast<double>(c.y0 - run.pos.y), static_cast<double>(c.w()), static_cast<double>(c.h()),
                    r.frameWhat[is.frame].c_str(), static_cast<double>(f.x0 - run.pos.x), static_cast<double>(f.y0 - run.pos.y),
                    static_cast<double>(f.w()), static_cast<double>(f.h()), static_cast<double>(is.gap), side[is.side]);
      run.tsv += line;
    }
    run.issueCount += static_cast<int>(r.issues.size());
    for (const auto& f : r.findings) {  // J-128
      char ab[96];
      std::snprintf(ab, sizeof ab, "%.1f,%.1f %.1fx%.1f", static_cast<double>(f.a.x0 - run.pos.x), static_cast<double>(f.a.y0 - run.pos.y),
                    static_cast<double>(f.a.w()), static_cast<double>(f.a.h()));
      char off[24];
      std::snprintf(off, sizeof off, "%.2f", static_cast<double>(f.off));
      run.alignTsv += type + "\t" + std::to_string(kAuditFactors[run.factor]).substr(0, 3) + "\t" + f.rule + "\t" + off + "\t" + ab + "\t" + f.detail + "\n";
    }
    align::tally(run.alignCounts, type, r.findings);  // the regression gate's counts (all widths)
    run.alignCount[run.factor] += static_cast<int>(r.findings.size());
    if (run.factor == 0 && !r.findings.empty()) ++run.alignEditors;
    if (run.factor == 0) {  // K-499 batch 4: the editor's own small dials
      int here = 0;
      for (const align::Ctl& c : r.scene.ctls) {
        // Tagged dials (kKnob), untagged square controls, and square ImGui items no helper registered (own-drawn
        // dials among small buttons: "item" rows need a look).
        const float cw = c.r.w(), ch = c.r.h();
        const bool square = cw >= 10 && std::fabs(cw - ch) <= 0.1f * std::max(cw, ch);
        const bool item = c.kind == align::kButton && square;
        if ((!align::detail::isDial(c) && !item) || std::min(cw, ch) >= ui::KnobMinSize() - 0.05f) continue;
        char dl[256];
        std::snprintf(dl, sizeof dl, "%s\t%s\t%.1f\t%.1f\t%.1f\t%.1f\t%s\n", type.c_str(), c.kind == align::kKnob ? "knob" : item ? "item" : "square",
                      static_cast<double>(c.r.x0 - run.pos.x), static_cast<double>(c.r.y0 - run.pos.y), static_cast<double>(c.r.w()),
                      static_cast<double>(c.r.h()), c.what.c_str());
        run.smallDialTsv += dl;
        ++here;
      }
      run.smallDials += here;
      if (here) run.smallDialEditors.push_back(type);
    }
    if (run.factor == 0 && !run.crawl) writeBindings(type);
    if (run.factor == 0) recordLook(type);  // K-536
    if (run.factor == 0 && run.look && !run.overlapCrawl) recordLines(type, "first page");
    if (run.factor == 0) recordOverlaps(type, "first page"), overlapPicture(fbW, fbH, type, "first page");  // K-539
    if (run.light && run.factor == 0) {  // K-457: the editor as it opens
      run.lightTypeFailed = false, run.contrastTypeFailed = false, run.contrastPics = 0, run.lightTypeStates = 0, run.lightTypePics = 0;
      ++run.lightEditors;
      lightCheck(fbW, fbH, "first page");
      lightKept("first page");
    }
    if (run.factor == 0) {  // K-544: a header word cut to fit ("\u2026" from the fit helpers) in the editor's top band (its
      // header-row items or its own title band, the first 40 px), as the editor opens at width x1: a finding
      int here = 0;
      for (const align::Text& tx : r.scene.texts) {
        if (tx.str.find("\xE2\x80\xA6") == std::string::npos || tx.r.y0 - run.pos.y >= 40.0f) continue;
        char el[512];
        std::snprintf(el, sizeof el, "%s\t%.1f,%.1f %.1fx%.1f\t%s\n", type.c_str(), static_cast<double>(tx.r.x0 - run.pos.x),
                      static_cast<double>(tx.r.y0 - run.pos.y), static_cast<double>(tx.r.w()), static_cast<double>(tx.r.h()), tx.str.c_str());
        run.headerEllipsisTsv += el;
        ++here;
      }
      run.headerEllipsis += here;
      if (here) run.headerEllipsisEditors.push_back(type);
    }
    if (std::getenv("GRIDLINE_AUDIT_ELLIPSIS")) {  // K-518 dev aid: text shortened with an ellipsis (a label cut to fit)
      for (const align::Text& tx : r.scene.texts)
        if (tx.str.find("\xE2\x80\xA6") != std::string::npos || tx.str.find("...") != std::string::npos) {
          char el[512];
          std::snprintf(el, sizeof el, "%s\t%.1f\t%.1f,%.1f %.1fx%.1f\t%s\n", type.c_str(), static_cast<double>(kAuditFactors[run.factor]),
                        static_cast<double>(tx.r.x0 - run.pos.x), static_cast<double>(tx.r.y0 - run.pos.y), static_cast<double>(tx.r.w()),
                        static_cast<double>(tx.r.h()), tx.str.c_str());
          run.ellipsisTsv += el;
        }
    }
    if (run.factor == 0) {
      if (!r.issues.empty()) ++run.editorsWithIssues;
      png::Image img;
      devAtlasLine(type);
      if (grab(fbW, fbH, img)) {
        run.cells.push_back(png::resize(img, kCellW, std::max(1, img.height * kCellW / img.width)));
        if (std::getenv("GRIDLINE_AUDIT_FULL") || std::getenv("GRIDLINE_AUDIT_FULL_ALL")) {  // J-128 dev aid: each editor at full size (review sheets)
          std::error_code ec;
          fs::create_directories(fs::path(run.auditDir) / "full", ec);
          png::writeFile((fs::path(run.auditDir) / "full" / (safeName(type) + ".png")).string(), img);
        }
      }
    }
    if (run.factor > 0 && std::getenv("GRIDLINE_AUDIT_FULL_ALL")) {  // K-518 dev aid: the wider widths too (review sheets)
      png::Image img;
      if (grab(fbW, fbH, img)) {
        std::error_code ec;
        fs::create_directories(fs::path(run.auditDir) / "full", ec);
        png::writeFile((fs::path(run.auditDir) / "full" / (safeName(type) + (run.factor == 1 ? "@1.5x" : "@2x") + ".png")).string(), img);
      }
    }
    // K-518 dev aid: GRIDLINE_AUDIT_ONE_WIDTH draws each editor at width x1 only (large UI scales).
    if (!run.light && !std::getenv("GRIDLINE_AUDIT_ONE_WIDTH") && ++run.factor < 3) {  // K-457: the light audit stays at width x1
      run.phase = 1;  // same plugin, next width
      atlasForPhase();
      return true;
    }
    run.factor = 0;
    if (run.overlapCrawl && run.setup) {  // K-539: the value pass on the editor as it opens, then the clicks
      run.variedPages.assign(1, pageWords());
      run.seenPages = run.variedPages, run.statesBefore = run.overlapStates;
      buildVariants(a);
      if (run.varying) return true;
    }
    if (colourlog::path() && run.setup) run.variedPages.assign(1, pageWords()), recordColours(fbW, fbH, type, "first page");  // K-598
    if (run.crawl && run.setup) {  // the widths are done: click through the editor (x1)
      run.crawling = true, run.crawled = false, run.crawlIdx = 0, run.crawlStep = 0;
      return true;
    }
    if (run.crawl) writeBindings(type);
    teardown(a);
    return true;
  }
  if (run.phase >= 4) {
    const ImVec2 sc = ImGui::GetIO().DisplayFramebufferScale;
    int x0 = static_cast<int>(run.pos.x * sc.x), y0 = static_cast<int>(run.pos.y * sc.y);
    int w = std::min(static_cast<int>(run.size.x * sc.x), fbW - x0), h = std::min(static_cast<int>(run.size.y * sc.y), fbH - y0);
    if (run.drawn && w > 8 && h > 8) {
      png::Image img;
      img.width = w;
      img.height = h;
      img.channels = 3;
      img.pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
      std::vector<uint8_t> raw(img.pixels.size());
      glPixelStorei(GL_PACK_ALIGNMENT, 1);
      glReadPixels(x0, fbH - y0 - h, w, h, GL_RGB, GL_UNSIGNED_BYTE, raw.data());
      for (int y = 0; y < h; ++y)
        std::copy_n(raw.data() + static_cast<size_t>(h - 1 - y) * static_cast<size_t>(w) * 3, static_cast<size_t>(w) * 3,
                    img.pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 3);
      // 320 px wide, aspect kept (tall editors are cut at 3:2).
      const int tw = 320;
      int th = std::max(1, h * tw / w);
      png::Image small = png::resize(img, tw, th);
      if (small.height > 260) {
        small.height = 260;
        small.pixels.resize(static_cast<size_t>(small.width) * static_cast<size_t>(small.height) * 3);
      }
      if (png::writeFile(thumbPath(a, run.types[run.idx]), small)) ++run.written;
    }
    // Tear down: remove the channel / clear the slot, next plugin.
    if (run.setup && run.channel != kNoId) a.doc.removeChannel(run.channel);
    else if (run.setup) a.doc.setSlotPlugin(run.target.owner, run.target.slot, "");
    run.setup = false;
    a.syncEngine();
    run.phase = 0;
    ++run.idx;
    return true;
  }
  ++run.phase;
  atlasForPhase();
  return true;
}

int auditIssueCount() { return auditIssues(); }

}  // namespace gl::browserui
