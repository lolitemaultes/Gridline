// Gridline — "synths" pack, J-33 group "pixel": Pixel Tone editor
// (gl.pixeltone, Dusk Grid): the picture tools, the picture (red = left,
// green = right, blue = pitch bend), span / length / row limit knobs, scale
// selector and switches on one five-column grid.
// J-184: pictures from image files: "Load picture..." (file dialog), files
// dropped on the picture (from the desktop or the browser; the plugin window
// and a Pixel Tone channel row take them too, BrowserDrop.cpp), decoded on a
// worker thread and applied on the UI thread as one undo step; reverse /
// flip / invert / reset, the file name and sizes under the picture.
#include "app/A11yTree.h"  // K-475 A8c
#include "app/GsfLive.h"
#include <algorithm>
#include "../../core/ThreadName.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <thread>
#include <vector>
#include "../../../third_party/imgui/imgui_internal.h"
#include "../../app/BrowserUi.h"
#include "../../app/DevSignal.h"
#include "../../core/I18n.h"
#include "../../core/Platform.h"
#include "../../app/DuskRowsUi.h"
#include "../flc_kit.h"
#include "pixel.h"
#include "synths_widgets.h"

namespace gl::packs::synths {

using namespace ui2;
using namespace pixel;

std::string pixelToneDefaultData();  // pixel_info.cpp
bool loadPicture(App& a, const PluginTarget& t, const std::string& path);

namespace {

// ---- background picture loads (J-184)
struct LoadJob {
  PluginTarget t;
  std::string path;
  int maxRows = 23;
  uint64_t serial = 0;
  std::atomic<int> state{0};  // 0 decoding, 1 done, 2 failed
  Picture pic;
  std::string err;
};

std::vector<std::shared_ptr<LoadJob>>& jobs() {
  static std::vector<std::shared_ptr<LoadJob>> j;
  return j;
}

// The newest load per plugin (PluginTarget::key): only that one is applied.
std::map<uint64_t, uint64_t>& latestLoad() {
  static std::map<uint64_t, uint64_t> m;
  return m;
}

struct Status {
  std::string text;
  bool error = false;
  double until = 0;
};
std::map<uint64_t, Status>& statuses() {
  static std::map<uint64_t, Status> m;
  return m;
}

const LoadJob* pendingFor(const PluginTarget& t) {
  for (auto it = jobs().rbegin(); it != jobs().rend(); ++it)
    if ((*it)->t.owner == t.owner && (*it)->t.slot == t.slot) return it->get();
  return nullptr;
}

int maxRowsOf(const PluginState& st) {
  return std::clamp(static_cast<int>(std::lround(st.params.size() > PxMaxHeight ? st.params[PxMaxHeight] : 23.0f)), 3, kMaxRows);
}

void runJob(const std::shared_ptr<LoadJob>& j) {
  const bool ok = loadPictureFile(j->path, j->maxRows, j->pic, &j->err);
  j->state.store(ok ? 1 : 2, std::memory_order_release);
}

bool trace() {
  static const bool on = std::getenv("GRIDLINE_PIXEL_TRACE") != nullptr;
  return on;
}

// A picture edit (reverse / flip / invert) as one undo step.
void editPicture(App& a, const PluginTarget& t, const PluginState& st, void (*fn)(Picture&), const char* label) {
  Picture p;
  if (!parsePicture(st.data.empty() ? pixelToneDefaultData() : st.data, p) || p.w < 1 || p.h < 1) return;
  fn(p);
  PluginState ns = st;
  ns.data = formatPicture(p);
  if (!(ns == st)) setPluginState(a, t, ns, label);
}

std::string& lastDir() {
  static std::string d;
  return d;
}

void openPictureDialog(App& a, const PluginTarget& t) {
  a.fileDialog = {};
  a.fileDialog.open = true;
  a.fileDialog.title = i18n::tr("Load picture");
  const char* h = gl::platform::homeEnv();
  std::error_code ec;
  a.fileDialog.dir = !lastDir().empty() && std::filesystem::is_directory(std::filesystem::u8path(lastDir()), ec) ? lastDir() : (h ? h : ".");
  a.fileDialog.exts = pictureExtensions();
  const PluginTarget tt = t;
  a.fileDialog.onOk = [&a, tt](const std::string& path) {
    lastDir() = std::filesystem::u8path(path).parent_path().u8string();
    loadPicture(a, tt, path);
  };
}

}  // namespace

bool loadPicture(App& a, const PluginTarget& t, const std::string& path) {
  const PluginState* st = t.state(a.doc.song());
  if (!st || st->type != "gl.pixeltone" || path.empty()) return false;
  static uint64_t serial = 0;
  auto j = std::make_shared<LoadJob>();
  j->t = t, j->path = path, j->maxRows = maxRowsOf(*st), j->serial = ++serial;
  jobs().push_back(j);
  latestLoad()[t.key()] = j->serial;
  statuses().erase(t.key());
  try {
    std::thread([j] { gl::threads::setName("gl-pixel"); runJob(j); }).detach();
  } catch (...) {  // no thread available: decode here
    runJob(j);
  }
  return true;
}

void tickPictureLoads(App& a) {
  auto& v = jobs();
  for (size_t i = 0; i < v.size();) {
    const std::shared_ptr<LoadJob> j = v[i];
    const int state = j->state.load(std::memory_order_acquire);
    if (state == 0) {
      ++i;
      continue;
    }
    v.erase(v.begin() + static_cast<std::ptrdiff_t>(i));
    if (latestLoad()[j->t.key()] != j->serial) continue;  // a newer load for the same plugin replaces this one
    latestLoad().erase(j->t.key());
    devsig::reach("pixeltone-picture");  // scripted runs: "waitfor pixeltone-picture <s>"
    const std::string name = std::filesystem::u8path(j->path).filename().u8string();
    if (state == 2) {
      statuses()[j->t.key()] = {std::string(i18n::tr("Could not load ")) + name + ": " + j->err, true, a.now + 8};
      a.notify(std::string(i18n::tr("Could not load the picture ")) + name + ": " + j->err, true);
      if (trace()) std::printf("pixel-ui: load-failed %s (%s)\n", name.c_str(), j->err.c_str());
      continue;
    }
    const PluginState* st = j->t.state(a.doc.song());
    if (!st || st->type != "gl.pixeltone") continue;  // the plugin went away meanwhile
    PluginState ns = *st;
    ns.data = formatPicture(j->pic);
    setPluginState(a, j->t, ns, "load picture");
    statuses()[j->t.key()] = {std::string(i18n::tr("Loaded ")) + name, false, a.now + 4};
    if (trace()) std::printf("pixel-ui: loaded %s %dx%d from %dx%d\n", name.c_str(), j->pic.w, j->pic.h, j->pic.srcW, j->pic.srcH);
  }
  if (trace()) std::fflush(stdout);
}

// 636 x 448 design on one five-column grid (x 22 + 120 k, 112 wide): the title band; the picture tools (one
// button per column); the picture (rows are partials, columns are time: red = left level, green = right level,
// blue bends the pitch) with its source and size; then the span, column length and row limit knobs under the
// first three columns, the scale and the four switches under the last two, and what one column lasts.
void drawPixelToneEditor(App& a, const PluginTarget& t, float W) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  constexpr float kW = 636, kH = 448;
  ImGui::PushID("gl.pixeltone");
  const dusk::Canvas cv = dusk::begin(W, kW, kH);
  const auto& C = cv.c;
  const ImU32 col = duskx::familyColour("gl.pixeltone");
  const duskr::Grid g{22, 592, 8, 5};
  ImDrawList* dl = cv.dl;
  duskx::titleBand(a, cv, "gl.pixeltone", 0, 0, kW);
  std::string traceLine;
  auto traceRect = [&](const char* name, ImVec2 p, ImVec2 q) {
    if (!trace()) return;
    char b[96];
    std::snprintf(b, sizeof b, " %s=%.0f,%.0f,%.0f,%.0f", name, static_cast<double>(p.x), static_cast<double>(p.y), static_cast<double>(q.x),
                  static_cast<double>(q.y));
    traceLine += b;
  };

  // ---- picture tools (J-184), y 44..88
  duskr::section(cv, 12, 44, 612, 44, "", col);
  {
    struct B {
      const char* id;
      const char* text;
      const char* hint;
    };
    static const B bs[] = {
        {"##load", i18n::N_("Load picture..."), i18n::N_("Load a picture: PNG, JPEG, BMP, GIF, TGA, PSD or HDR (or drop one on the picture)")},
        {"##rev", i18n::N_("Reverse"), i18n::N_("Play the picture right to left (mirror it)")},
        {"##flip", i18n::N_("Flip"), i18n::N_("Turn the picture upside down (high rows become low)")},
        {"##inv", C_("flip", "Invert"), i18n::N_("Colour negative: dark becomes loud, bright becomes quiet")},
        {"##reset", i18n::N_("Reset"), i18n::N_("Back to the built-in picture")},
    };
    static const char* const kPicSeg[5] = {"loadPicture", "reverse", "flip", "invert", "reset"};
    for (int k = 0; k < 5; ++k) {
      const B& b = bs[k];
      const bool hit = duskr::button(a, cv, b.id, g.left(k), 54, g.colW(), 24, i18n::tr(b.text), false, true, i18n::tr(b.hint));
      gsf::live::item(kPicSeg[k]);
      traceRect(b.id + 2, cv.p(g.left(k), 54), cv.p(g.left(k) + g.colW(), 78));
      if (!hit) continue;
      const std::string id = b.id;
      if (id == "##load") openPictureDialog(a, t);
      else if (id == "##rev") editPicture(a, t, st, flipColumns, "reverse picture");
      else if (id == "##flip") editPicture(a, t, st, flipRows, "flip picture");
      else if (id == "##inv") editPicture(a, t, st, invertColours, "invert picture");
      else if (id == "##reset" && !st.data.empty()) {
        PluginState ns = st;
        ns.data.clear();
        setPluginState(a, t, ns, "reset picture");
      }
    }
  }

  // ---- picture, y 96..294
  static thread_local std::string cacheKey;
  static thread_local Picture pic;
  const std::string& data = st.data.empty() ? pixelToneDefaultData() : st.data;
  if (data != cacheKey) {
    cacheKey = data;
    if (!parsePicture(data, pic)) pic = Picture{};
  }
  char dims[32];
  std::snprintf(dims, sizeof dims, "%d x %d", pic.w, pic.h);
  duskr::section(cv, 12, 96, 612, 198, "PICTURE", col, dims, col);
  const auto wellRect = dusk::well(cv, 22, 122, 592, 144);
  const ImVec2 p0 = wellRect.first, p1 = wellRect.second;
  traceRect("well", p0, p1);
  if (pic.w > 0 && pic.h > 0) {
    // At most one cell per screen pixel row and two per column (nearest pixel); the cells are the
    // picture's own colours (black cells are silent and left out).
    const int cols = std::max(1, std::min({pic.w, 302, static_cast<int>((p1.x - p0.x) * 0.5f)}));
    const int rows = std::max(1, std::min(pic.h, static_cast<int>(p1.y - p0.y)));
    const float cw = (p1.x - p0.x) / static_cast<float>(cols), rh = (p1.y - p0.y) / static_cast<float>(rows);
    for (int x = 0; x < cols; ++x) {
      const int sx = x * pic.w / cols;
      for (int y = 0; y < rows; ++y) {
        const int sy = y * pic.h / rows;
        const uint8_t* px = &pic.rgb[(static_cast<size_t>(sy) * static_cast<size_t>(pic.w) + static_cast<size_t>(sx)) * 3];
        if (px[0] == 0 && px[1] == 0 && px[2] == 0) continue;
        dl->AddRectFilled(ImVec2(p0.x + cw * x, p0.y + rh * y), ImVec2(p0.x + cw * (x + 1), p0.y + rh * (y + 1)),
                          IM_COL32(px[0], px[1], px[2], 255));
      }
    }
  }
  // Drops on the picture (desktop files and browser items): the plan of the
  // plugin window target (a picture loads; anything else says why not).
  bool dropHover = false;
  auto banner = [&](const char* msg, float pt) {
    ImGui::PushFont(a.fontBold, cv.font(pt));
    const ImVec2 ts = ImGui::CalcTextSize(msg);
    const ImVec2 c0((p0.x + p1.x - ts.x) * 0.5f, (p0.y + p1.y - ts.y) * 0.5f);
    dl->AddRectFilled(ImVec2(c0.x - cv.d(10), c0.y - cv.d(6)), ImVec2(c0.x + ts.x + cv.d(10), c0.y + ts.y + cv.d(6)),
                      theme::withAlpha(C.stageBg, 0.92f), cv.d(4));
    dl->AddRect(ImVec2(c0.x - cv.d(10), c0.y - cv.d(6)), ImVec2(c0.x + ts.x + cv.d(10), c0.y + ts.y + cv.d(6)), C.cardBorder, cv.d(4));
    dl->AddText(ImVec2(std::round(c0.x), std::round(c0.y)), C.text, msg);
    ImGui::PopFont();
  };
  {
    const ImGuiPayload* pl = ImGui::GetDragDropPayload();
    const bool fileDrag = pl && (pl->IsDataType("GL_FILE") || pl->IsDataType("GL_ITEM") || pl->IsDataType("GL_FILES"));
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##picture", ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Picture"), dims);  // K-475 A8c: its size as the value
    gsf::live::item("picture");
    if (ImGui::IsItemHovered() && !fileDrag)
      a.setHint(i18n::tr("Rows are sine partials (top = high), columns are time: red = left level, green = right level, blue bends the pitch. Drop a picture here to load it"));
    // (a custom target over the picture: smaller than the plugin window's, so it wins the drop)
    if (fileDrag && ImGui::BeginDragDropTargetCustom(ImRect(p0, p1), ImGui::GetID("##picturedrop"))) {
      browserui::DropPlace place;
      place.owner = t.owner;
      place.pluginSlot = t.slot;
      browserui::DropFeedback fb;
      fb.highlight = false;
      browserui::acceptFileDrop(a, browse::DropTarget::PluginWindow, place, &fb);
      ImGui::EndDragDropTarget();
      dropHover = fb.hovering;
    }
    if (dropHover) {
      dl->AddRectFilled(p0, p1, theme::withAlpha(col, 0.16f), cv.d(3));
      dl->AddRect(p0, p1, col, cv.d(3), 0, 2.0f);
      banner(i18n::tr("Drop to load this picture"), 13);
    } else if (fileDrag) {
      dl->AddRect(p0, p1, theme::withAlpha(col, 0.55f), cv.d(3), 0, 1.0f);
    }
  }
  const LoadJob* pending = pendingFor(t);
  if (pending) banner(i18n::tr("Loading picture..."), 12);

  // The picture's source and size (or the last load's outcome), under the picture.
  {
    char size[96];
    if (pic.srcW > 0 && pic.srcH > 0 && (pic.srcW != pic.w || pic.srcH != pic.h))
      std::snprintf(size, sizeof size, "%s %d x %d", i18n::tr("from"), pic.srcW, pic.srcH);
    else
      std::snprintf(size, sizeof size, "%s", i18n::tr("full size"));
    std::string left = pic.name.empty() ? std::string(i18n::tr("Built-in picture")) : pic.name;
    ImU32 leftCol = C.textDim;
    auto it = statuses().find(t.key());
    if (it != statuses().end() && it->second.until < a.now) statuses().erase(it), it = statuses().end();
    if (it != statuses().end() && it->second.error) left = it->second.text, leftCol = C.danger;
    ImGui::PushFont(a.fontMono, cv.font(9.5f));
    const float sizeW = ImGui::CalcTextSize(size).x;
    const float room = std::max(10.0f, cv.d(592) - sizeW - cv.d(16));
    const std::string fitted = theme::fitText(left.c_str(), room);
    dl->AddText(cv.p(22, 272), leftCol, fitted.c_str());
    dl->AddText(ImVec2(cv.p(614, 0).x - sizeW, cv.p(0, 272).y), C.textDim, size);
    ImGui::PopFont();
    if (trace()) {
      char b[160];
      std::snprintf(b, sizeof b, " pic=%dx%d src=%dx%d hover=%d loading=%d err=%d", pic.w, pic.h, pic.srcW, pic.srcH, dropHover ? 1 : 0, pending ? 1 : 0,
                    it != statuses().end() && it->second.error ? 1 : 0);
      traceLine += b;
      traceLine += " name=" + (pic.name.empty() ? std::string("-") : pic.name);
    }
  }

  // ---- sound, y 302..436: knobs under columns 1-3, scale and switches under columns 4-5
  duskr::section(cv, 12, 302, 612, 134, "", col);
  auto fmtInt = [](double v) { return std::to_string(static_cast<int>(std::lround(v))); };
  dusk::tintKnob(a, t, cv, PxRange, g.centre(0), 316, 40, "Frequency span", g.colW(), col, false, fmtInt);
  dusk::tintKnob(a, t, cv, PxLength, g.centre(1), 316, 40, "Column length", g.colW(), col, false, fmtInt);
  dusk::tintKnob(a, t, cv, PxMaxHeight, g.centre(2), 316, 40, "Max rows", g.colW(), col, false, fmtInt);
  static const char* scales[3] = {"Log", "Linear", "Harmonics"};
  dusk::segSwitch(a, t, cv, PxScale, g.left(3), 316, g.spanW(3, 4), 26, scales, 3);
  // K-542: worded switch faces ("Blue bends pitch" was cut beside its pair)
  dusk::togglePill(a, t, cv, PxUseBlue, g.left(3), 350, g.colW(), 24, "Blue bends pitch", false, col);
  dusk::togglePill(a, t, cv, PxGrainy, g.left(4), 350, g.colW(), 24, "Grainy", false, col);
  dusk::togglePill(a, t, cv, PxLoop, g.left(3), 382, g.colW(), 24, "Loop", false, col);
  dusk::togglePill(a, t, cv, PxWiden, g.left(4), 382, g.colW(), 24, "Widen", false, col);
  {
    char b[160];
    const int n = columnSamples44(ival(st, PxLength));
    std::snprintf(b, sizeof b, "%.1f ms per column  \xC2\xB7  %s", n / 44.1, i18n::tr("red = left level, green = right level, blue = pitch bend"));
    ImGui::PushFont(a.fontMono, cv.font(9.5f));
    dl->AddText(cv.p(22, 414), C.textDim, b);
    ImGui::PopFont();
  }
  if (trace()) {
    std::printf("pixel-ui:%s\n", traceLine.c_str());
    std::fflush(stdout);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::synths
