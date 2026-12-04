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
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cfloat>
#include <cmath>
#include <filesystem>
#include <map>
#include <thread>
#include <vector>
#include "../core/Png.h"
#include "../host/PluginScan.h"
#include "App.h"
#include "BrowserUi.h"
#include "LayoutAudit.h"
#include "PluginUI.h"
#include "Theme.h"
#include "../core/Platform.h"
#include "../packs/modulation/modulation_ui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "imgui_hooks/ImGuiItemHook.h"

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
  int lightTypeStates = 0, lightTypePics = 0;
  std::string contrastTsv;  // K-457: text runs under 4.5:1 (under 3:1 fails)
  int contrastFailStates = 0, contrastLowRuns = 0;
  std::vector<std::string> contrastFailTypes;
  bool contrastTypeFailed = false;
  int contrastPics = 0;
};
constexpr float kAuditFactors[3] = {1.0f, 1.5f, 2.0f};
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

void beginAuditMode(App& a, const std::string& dir) {
  beginThumbMode(a);
  for (const auto& p : pluginCatalog())  // J-92: note processors too (binding audit)
    if (p.kind == PluginKind::NoteFx) run.types.push_back(p.type);
  if (const char* only = std::getenv("GRIDLINE_AUDIT_ONLY")) {  // J-128 dev aid: audit only these types (comma separated)
    const std::string list = std::string(",") + only + ",";
    run.types.erase(std::remove_if(run.types.begin(), run.types.end(), [&](const std::string& t) { return list.find("," + t + ",") == std::string::npos; }),
                    run.types.end());
  }
  // K-155: every editor opened and closed n times (memory.tsv shows whether each round costs more).
  if (const char* rep = std::getenv("GRIDLINE_AUDIT_REPEAT"); rep && std::atoi(rep) > 1) {
    const std::vector<std::string> once = run.types;
    auditRepeat = std::min(std::atoi(rep), 50);
    for (int k = 1; k < auditRepeat; ++k) run.types.insert(run.types.end(), once.begin(), once.end());
  }
  run.bindTsv = "type\tindex\tparam\treads\tcontrols\tstate_reads\n";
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
  run.clickIds.push_back(id);
  run.clicks.push_back(ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f));
  run.clickRight.push_back(0);
  if (run.light && run.clickIds.size() <= 4) {  // K-457: the first items' context menus too (knob / preset menus)
    run.clicks.push_back(ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f));
    run.clickRight.push_back(1);
  }
}

// One step of the crawl per frame: press + release queued (ImGui trickles them
// over two frames), then two frames for the editor to show what the click opened.
void crawlStep(App& a) {
  ImGuiIO& io = ImGui::GetIO();
  if (run.crawlIdx >= run.clicks.size()) {
    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    run.crawled = true;
    return;
  }
  if (run.crawlStep == 0) {
    io.AddMousePosEvent(run.clicks[run.crawlIdx].x, run.clicks[run.crawlIdx].y);
    const ImGuiMouseButton btn = run.crawlIdx < run.clickRight.size() && run.clickRight[run.crawlIdx] ? ImGuiMouseButton_Right : ImGuiMouseButton_Left;
    io.AddMouseButtonEvent(btn, true);
    io.AddMouseButtonEvent(btn, false);
  }
  if (++run.crawlStep >= 4) {
    a.fileDialog.open = false;  // "Load…" buttons: no dialogs in an audit run
    run.crawlStep = 0;
    ++run.crawlIdx;
  }
}

// The editor of the run's current plugin.
void drawBody(App& a, float width) {
  if (run.noteFx) packs::modulation::drawChannelNoteFx(a, run.channel, width);
  else drawPluginBody(a, run.target, width);
}

ParamId runParam(int k) { return run.noteFx ? noteFxParam(run.channel, 0, k) : run.target.pid(k); }

void mergeBindings(const audit::Bindings& b) {
  for (const auto& [k, n] : b.reads) run.bind.reads[k] += n;
  for (const auto& [k, n] : b.controls) run.bind.controls[k] = std::max(run.bind.controls[k], n);
  for (const auto& [k, n] : b.stateReads) run.bind.stateReads[k] += n;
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
      if (d.kind == ParamKind::Continuous) continue;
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
    std::string name = info->params[k].name;
    for (char& ch : name)
      if (ch == '\t') ch = ' ';
    run.bindTsv += type + "\t" + std::to_string(k) + "\t" + name + "\t" + std::to_string(r == run.bind.reads.end() ? 0 : r->second) + "\t" +
                   std::to_string(c == run.bind.controls.end() ? 0 : c->second) + "\t" +
                   std::to_string(run.bind.stateReads.count(static_cast<int>(k)) ? run.bind.stateReads[static_cast<int>(k)] : 0) + "\n";
  }
  run.bind = audit::Bindings{};
}
}  // namespace

void thumbDraw(App& a) {
  run.drawn = false;
  if (!run.on || run.idx >= run.types.size()) return;
  if (run.light && ImGui::GetFrameCount() < 120) return;  // K-457: the first frames of a run are not the theme's yet
  const std::string& type = run.types[run.idx];
  const PluginInfo* info = findPlugin(type);
  if (!info) return;
  if (run.crawling && !run.crawled) crawlStep(a);
  if (run.phase == 0) {
    run.clicks.clear(), run.clickIds.clear(), run.clickRight.clear();
    run.setup = false;
    a.settingsChannel = kNoId;
    a.fxEditor = {kNoId, -1};
    run.noteFx = info->kind == PluginKind::NoteFx;
    if (run.noteFx) {
      run.channel = a.addInstrument("gl.synth");
      run.target = PluginTarget{run.channel, -1};
      a.settingsChannel = kNoId;
      run.setup = run.channel != kNoId && a.doc.addNoteFx(run.channel, type);
    } else if (info->kind == PluginKind::Generator) {
      run.channel = a.addInstrument(type);
      run.target = PluginTarget{run.channel, -1};
      a.settingsChannel = kNoId;
      run.setup = run.channel != kNoId;
    } else {
      const Song& s = a.doc.song();
      if (s.mixer.size() < 2) return;
      a.doc.setSlotPlugin(s.mixer[1].id, 0, type);
      run.target = PluginTarget{s.mixer[1].id, 0};
      run.channel = kNoId;
      run.setup = true;
    }
    a.syncEngine();
  }
  const bool auditing = !run.auditDir.empty();
  const float factor = auditing ? kAuditFactors[run.factor] : 1.0f;
  const float width = (info->editorWidth > 0 ? info->editorWidth : (type == "gl.eq" ? 780.0f : 600.0f)) * factor;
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
      if (!run.noteFx) audit::begin();  // layout check: plugin editors only
      if (run.factor == 0) audit::bindBegin();
      run.collect = run.crawl && ((!run.crawling && run.factor == 0 && run.phase == 1) || (run.light && run.crawling));  // K-457: and the pages the crawl opens
      imhook::setItemHook(&onItem);  // crawl clicks (run.collect) + J-128 alignment items
      drawBody(a, width);
      imhook::setItemHook(nullptr), run.collect = false;
      if (!run.noteFx) audit::collectText(ImGui::GetCurrentWindow());  // J-128: text runs for the alignment check
      if (run.factor == 0) mergeBindings(audit::bindEnd());
      run.report = run.noteFx ? audit::Report{} : audit::end();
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
    x = std::clamp(x, 0, img.width - 1), y = std::clamp(y, 0, img.height - 1);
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
  }
  if (FILE* f = std::fopen((dir / "layout_audit.tsv").string().c_str(), "wb")) {
    std::fwrite(run.tsv.data(), 1, run.tsv.size(), f);
    std::fclose(f);
  }
  if (FILE* f = std::fopen((dir / "alignment.tsv").string().c_str(), "wb")) {  // J-128
    std::fwrite(run.alignTsv.data(), 1, run.alignTsv.size(), f);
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
  auditIssues() = run.light ? static_cast<int>(run.lightFailTypes.size()) : run.issueCount;  // K-457: the light audit fails on dark regions only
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
  if (run.setup && run.channel != kNoId) a.doc.removeChannel(run.channel);
  else if (run.setup) a.doc.setSlotPlugin(run.target.owner, run.target.slot, "");
  run.setup = false;
  a.syncEngine();
  // K-155: windows the closed editor left (child regions inside its variants) give their draw
  // buffers back now, as ImGui does by itself only after a minute without use.
  if (ImGuiContext* g = ImGui::GetCurrentContext())
    for (ImGuiWindow* w : g->Windows)
      if (w->LastFrameActive < g->FrameCount - 1 && !w->MemoryCompacted) ImGui::GcCompactTransientWindowBuffers(w);
  noteMemory(a, run.types[run.idx]);
  run.phase = 0;
  ++run.idx;
}
}  // namespace

bool thumbCapture(App& a, int fbW, int fbH) {
  if (!run.on) return true;
  if (run.light && ImGui::GetFrameCount() < 120) return true;  // K-457 (see thumbDraw)
  if (run.crawling) {  // --binding-crawl (see crawlStep)
    if (!run.crawled) {
      if (run.light && run.crawlStep == 3) lightCheck(fbW, fbH, "click " + std::to_string(run.crawlIdx + 1) + (run.crawlIdx < run.clickRight.size() && run.clickRight[run.crawlIdx] ? " (right)" : "") + " @" +
                     std::to_string(static_cast<int>(run.clicks[run.crawlIdx].x - run.pos.x)) + "," + std::to_string(static_cast<int>(run.clicks[run.crawlIdx].y - run.pos.y)));  // K-457
      return true;
    }
    run.crawling = false;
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
    if (run.factor == 0 && !run.crawl) writeBindings(type);
    if (run.light && run.factor == 0) {  // K-457: the editor as it opens
      run.lightTypeFailed = false, run.contrastTypeFailed = false, run.contrastPics = 0, run.lightTypeStates = 0, run.lightTypePics = 0;
      ++run.lightEditors;
      lightCheck(fbW, fbH, "first page");
    }
    if (run.factor == 0) {
      if (!r.issues.empty()) ++run.editorsWithIssues;
      png::Image img;
      devAtlasLine(type);
      if (grab(fbW, fbH, img)) {
        run.cells.push_back(png::resize(img, kCellW, std::max(1, img.height * kCellW / img.width)));
        if (std::getenv("GRIDLINE_AUDIT_FULL")) {  // J-128 dev aid: each editor at full size (review sheets)
          std::error_code ec;
          fs::create_directories(fs::path(run.auditDir) / "full", ec);
          png::writeFile((fs::path(run.auditDir) / "full" / (safeName(type) + ".png")).string(), img);
        }
      }
    }
    if (!run.light && ++run.factor < 3) {  // K-457: the light audit stays at width x1
      run.phase = 1;  // same plugin, next width
      return true;
    }
    run.factor = 0;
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
  return true;
}

int auditIssueCount() { return auditIssues(); }

}  // namespace gl::browserui
