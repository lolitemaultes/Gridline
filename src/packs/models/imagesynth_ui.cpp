// Gridline — Image Synth editor (gl.imagesynth, approved Option A): the title band; Range (Low, High, Scale
// and the six switches) beside Play (Pixel, Start, Contrast, Attack, Release, Volume); the source switch with
// its pattern, file or brush tools, Copy to canvas and Voices; the picture as a spectrogram with its frequency
// axis (C4, key tracked) on the left and its time axis under it. In Canvas mode the picture is a 64 x 32
// drawing surface. Every colour comes from the theme (the picture keeps its own colours).
#include "app/GsfLive.h"
#include "../../app/A11yTree.h"
#include "../flc_kit.h"
#include <cstdlib>
#include <filesystem>
#include <map>
#include "../../engine/Dsp.h"
#include "models_widgets.h"
#include "../../core/Platform.h"
#include "../../core/SafeCast.h"
#include "../../core/I18n.h"
#include "../spacefx/k401fx_ui.h"
#include "../spacefx/hb2_row.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::models {

using namespace ui2;

namespace {

std::map<uint64_t, int>& brushes() {
  static std::map<uint64_t, int> m;
  return m;
}

std::vector<uint8_t> canvasOf(const std::string& data) {
  std::string hex = imageDataCanvas(data);
  return hex.empty() ? starterCanvas() : decodeCanvas(hex);
}

void setCanvas(App& a, const PluginTarget& t, const PluginState& st, const std::vector<uint8_t>& px, const char* label, uint64_t merge = 0) {
  PluginState ns = st;
  ns.data = makeImageData(imageDataPath(st.data), encodeCanvas(px));
  ns.params[ImSource] = SrcCanvas;
  if (!(ns == st)) setPluginState(a, t, ns, label, merge);
}

void openImageDialog(App& a, const PluginTarget& t) {
  a.fileDialog = {};
  a.fileDialog.open = true;
  a.fileDialog.title = "Load image";
  const char* h = gl::platform::homeEnv();
  a.fileDialog.dir = h ? h : ".";
  a.fileDialog.exts = {".bmp", ".ppm", ".pgm", ".tga"};
  PluginTarget tt = t;
  a.fileDialog.onOk = [&a, tt](const std::string& path) {
    const PluginState* cur = tt.state(a.doc.song());
    if (!cur) return;
    std::string err;
    if (!loadImageFile(path, &err) && err != kImageNotReadYet) {  // (a network drive's file: read in the background)
      a.setHint(keycaps::fill(i18n::N_("Could not load image: %s"), {err}));
      return;
    }
    PluginState ns = *cur;
    ns.data = makeImageData(path, imageDataCanvas(cur->data));
    ns.params[ImSource] = SrcFile;
    setPluginState(a, tt, ns, "load image");
  };
}

bool isImageFile(const std::string& p) {
  std::string e = std::filesystem::path(p).extension().string();
  for (auto& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return e == ".bmp" || e == ".ppm" || e == ".pgm" || e == ".tga";
}

// The picture in its well: the frequency of five rows (for C4 with key tracking) in a gutter on the left, the
// time across under it, the start line; in Canvas mode the 64 x 32 drawing surface (drag paints at the brush
// level, right-drag erases: one undo step per stroke). Image files dropped here load as the picture.
void imageView(App& a, const PluginTarget& t, const PluginState& st, const dusk::Canvas& cv, float x, float y, float w, float h) {
  const auto& C = cv.c;
  ImDrawList* dl = cv.dl;
  constexpr float kAxisW = 46.0f, kAxisH = 18.0f;
  dusk::well(cv, x, y, w, h);
  const ImVec2 p = cv.p(x + kAxisW, y + 8.0f), pe = cv.p(x + w - 10.0f, y + h - kAxisH - 4.0f);
  const ImVec2 sz(pe.x - p.x, pe.y - p.y);
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton("##image", sz, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const int src = ival(st, ImSource);
  ImagePtr im = imageFor(st);
  const int W = im->w, H = std::min(im->h, kImgMaxRows);
  const int cols = std::min(W, 256);
  const float cw = sz.x / static_cast<float>(cols), rh = sz.y / static_cast<float>(H);
  // Canvas cells are the theme's ink at the pixel's level; pictures keep their own colours (user content).
  const ImU32 ink = C.dark ? C.textHi : C.text;
  for (int yy = 0; yy < H; ++yy)
    for (int cx = 0; cx < cols; ++cx) {
      const int xx = cx * W / cols;
      const size_t i = static_cast<size_t>(yy * im->w + xx);
      const float r = im->r[i], g = im->g[i], b = im->b[i];
      if (r + g + b < 0.03f) continue;
      const ImU32 c = src == SrcCanvas ? theme::withAlpha(ink, std::min(1.0f, r))
                                       : IM_COL32(static_cast<int>(std::min(1.0f, r) * 255), static_cast<int>(std::min(1.0f, g) * 255),
                                                  static_cast<int>(std::min(1.0f, b) * 255), 255);
      dl->AddRectFilled(ImVec2(p.x + cx * cw, p.y + yy * rh), ImVec2(p.x + (cx + 1) * cw + 0.5f, p.y + (yy + 1) * rh + 0.5f), c);
    }
  if (src == SrcCanvas)
    for (int gx = 8; gx < kCanvasW; gx += 8) dl->AddLine(ImVec2(p.x + gx * cw, p.y), ImVec2(p.x + gx * cw, pe.y), C.gridSub, 1.0f);
  dl->AddRect(ImVec2(p.x - 1, p.y - 1), ImVec2(pe.x + 1, pe.y + 1), C.gridLine, cv.d(2.0f));
  // Axes: the frequency of five rows (C4, key tracked) and the time across.
  const double lo = val(st, ImLow, 110), hi = std::max(lo * 1.01, static_cast<double>(val(st, ImHigh, 7000)));
  const int scale = ival(st, ImScale);
  ImGui::PushFont(app().fontMono, cv.font(9.5f));
  for (int k = 0; k <= 4; ++k) {
    const int row = (H - 1) * k / 4;
    const double hz = imageRowHz(row, H, scale, lo, hi, 1.0);
    char b[16];
    if (hz >= 1000) std::snprintf(b, sizeof b, "%.1fk", hz / 1000);
    else std::snprintf(b, sizeof b, "%.0f", hz);
    const float ry = p.y + (row + 0.5f) * rh;
    const float tw = ui::TextSizeExact(b).x;
    dl->AddText(ImVec2(p.x - cv.d(9.0f) - tw, std::round(ry - cv.d(6.0f))), C.textDim, b);
    dl->AddLine(ImVec2(p.x - cv.d(5.0f), ry), ImVec2(p.x - 1, ry), C.gridLine, 1.0f);
  }
  const double pixel = val(st, ImPixel, 0.05f), total = pixel * W;
  for (int k = 0; k <= 4; ++k) {
    char b[16];
    std::snprintf(b, sizeof b, "%.2f s", total * k / 4);
    const float tw = ui::TextSizeExact(b).x;
    const float tx = p.x + sz.x * static_cast<float>(k) / 4.0f;
    const float lx = k == 0 ? tx : k == 4 ? tx - tw : tx - tw * 0.5f;
    dl->AddText(ImVec2(std::round(lx), pe.y + cv.d(4.0f)), C.textDim, b);
  }
  ImGui::PopFont();
  const float start = val(st, ImStart);
  if (start > 0) {
    const float sx = p.x + sz.x * start;
    dl->AddLine(ImVec2(sx, p.y), ImVec2(sx, pe.y), C.hot, cv.d(1.5f));
  }
  if (hov) {  // read-out under the pointer: the row's pitch and the column's time
    const ImVec2 m = ImGui::GetIO().MousePos;
    const int row = gl::clampSafe(static_cast<int>((m.y - p.y) / rh), 0, H - 1);
    const double at = std::clamp((m.x - p.x) / sz.x, 0.0f, 1.0f) * total;
    char b[64];
    std::snprintf(b, sizeof b, "%.0f Hz  \xC2\xB7  %.2f s", imageRowHz(row, H, scale, lo, hi, 1.0), at);
    a.setHint(std::string(b) + "   " +
              (src == SrcCanvas ? i18n::tr("Drag to paint at the brush level, right-drag to erase")
                                : i18n::tr("Each row is a sine (top = high), brightness is its level; red = left, green = right")));
  }
  // Canvas painting.
  if (src == SrcCanvas) {
    static int lx = -1, ly = -1;
    const ImVec2 m = ImGui::GetIO().MousePos;
    const int px = gl::toIntClamped((m.x - p.x) / cw, 0, kCanvasW - 1);  // no mouse: -FLT_MAX
    const int py = gl::toIntClamped((m.y - p.y) / rh, 0, kCanvasH - 1);
    if (act) {
      if (ImGui::IsItemActivated()) lx = -1;
      const int level = ImGui::IsMouseDown(ImGuiMouseButton_Right) ? 0 : brushes()[t.key()];
      auto pix = canvasOf(st.data);
      const int x0 = lx < 0 ? px : lx, y0 = ly < 0 ? py : ly;
      const int steps = std::max(std::abs(px - x0), std::abs(py - y0));
      for (int s = 0; s <= steps; ++s) {
        const int xx = steps ? x0 + (px - x0) * s / steps : px, yy = steps ? y0 + (py - y0) * s / steps : py;
        pix[static_cast<size_t>(yy * kCanvasW + xx)] = static_cast<uint8_t>(level);
      }
      lx = px;
      ly = py;
      setCanvas(a, t, st, pix, "paint canvas", 0x43414E5600000000ull ^ t.key());
    }
    if (ImGui::IsItemDeactivated()) {
      a.doc.endGesture();
      lx = ly = -1;
    }
  }
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_FILE")) {
      std::string path(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize));
      std::string why;
      if (isImageFile(path) && (loadImageFile(path, &why) || why == kImageNotReadYet)) {
        PluginState ns = st;
        ns.data = makeImageData(path, imageDataCanvas(st.data));
        ns.params[ImSource] = SrcFile;
        setPluginState(a, t, ns, "load image");
      }
    }
    ImGui::EndDragDropTarget();
  }
}
}  // namespace

// 840 x 528 design on one grid (cards 12 px from the edges, 8 px apart; the Range | Play split at x 452 / 460
// is shared by the source row under it): the title band; Range (Low, High, Scale and the six switches) and Play
// (Pixel, Start, Contrast, Attack, Release, Volume) on one knob baseline; the source switch with the pattern,
// file or brush tools, Copy to canvas and Voices; the picture with its frequency and time axes.
void drawImageSynth(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  constexpr float kW = 840, kH = 528;
  constexpr float kSplit = 452;  // the Range card's right edge; Play starts at kSplit + 8
  ImGui::PushID("gl.imagesynth");
  hb2::trace(t, "gl.imagesynth", false);  // B2 dev check: no band controls of its own
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  dusk::lg::traceCanvas(cv);
  const auto& C = cv.c;
  const ImU32 col = k401fx::familyColour("gl.imagesynth");
  const int src = ival(st, ImSource);
  k401fx::titleBand(a, cv, "gl.imagesynth", kW);

  // ---- Range and Play (y 44..156): every knob, field and the middle switch row on one centre line (y 109)
  constexpr float cy = 44, ch = 112, kKnobY = 94;
  {
    static const char* const kScales[3] = {"log scale", "linear scale", "harmonic scale"};
    k401fx::section(cv, 12, cy, kSplit - 12, ch, "RANGE", col, kScales[std::clamp(ival(st, ImScale), 0, 2)]);
    k401fx::knob(a, t, cv, ImLow, 52, kKnobY, "Low", col, 64, k401fx::hz);
    k401fx::knob(a, t, cv, ImHigh, 118, kKnobY, "High", col, 64, k401fx::hz);
    k401fx::comboCell(a, t, cv, ImScale, 206, kKnobY, 100, "Scale");
    struct Sw {
      int param;
      const char* label;
    };
    static const Sw kSw[6] = {{ImUseBlue, "Use blue"}, {ImLoop, "Loop"}, {ImReverse, "Reverse"},
                              {ImGrainy, "Grainy"},    {ImWiden, "Widen"}, {ImKeyTrack, "Key track"}};
    for (int i = 0; i < 6; ++i) {
      const float x = i < 3 ? 268.0f : 360.0f;
      const float y = 72.0f + 26.0f * static_cast<float>(i % 3);
      dusk::togglePill(a, t, cv, kSw[i].param, x, y, 84, 22, kSw[i].label, false, col);  // K-542: worded switch faces (names were cut beside pairs)
    }
  }
  {
    const float x = kSplit + 8, w = kW - 12 - x;
    k401fx::section(cv, x, cy, w, ch, "PLAY", col);
    auto secs = [](double v) {
      char b[16];
      if (v < 1.0) std::snprintf(b, sizeof b, "%.0f ms", v * 1000.0);
      else std::snprintf(b, sizeof b, "%.2f s", v);
      return std::string(b);
    };
    auto two = [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%.2f", v);
      return std::string(b);
    };
    const k401fx::KnobDef ks[6] = {{ImPixel, "Pixel", secs},   {ImStart, C_("start position", "Start"), k401fx::pct},     {ImGamma, "Contrast", two},
                                   {ImAttack, "Attack", secs}, {ImRelease, "Release", secs}, {ImVolume, "Volume", k401fx::pct}};
    for (int i = 0; i < 6; ++i) k401fx::knob(a, t, cv, ks[i].param, k401fx::cellX(x + 4, w - 8, i, 6), kKnobY, ks[i].label, col, 58, ks[i].fmt);
  }

  // ---- source row (y 164..190): source switch and its tools under Range; Copy to canvas and Voices under Play
  constexpr float ry = 164, rh = 26;
  {
    static const char* const kSrc[3] = {"Pattern", "File", "Canvas"};
    dusk::segSwitch(a, t, cv, ImSource, 12, ry, 220, rh, kSrc, 3, 11.0f);
  }
  if (src == SrcPattern) {
    k401fx::combo(a, t, cv, ImPattern, 240, ry, kSplit - 240, rh);
  } else if (src == SrcFile) {
    if (dusk::button(cv, "##open", 240, ry, 64, rh, "Open...", false, i18n::tr("Load a picture (BMP, PPM / PGM, TGA), or drop one on the picture")))
      openImageDialog(a, t);
    const std::string path = imageDataPath(st.data);
    std::string why;
    const bool bad = !path.empty() && !loadImageFile(path, &why);
    const bool waiting = bad && why == kImageNotReadYet;
    std::string nm = path.empty() ? i18n::tr("drop a picture on the view") : std::filesystem::path(path).filename().string();
    if (waiting) nm = i18n::tr("reading the file");
    else if (bad) nm = i18n::tr("cannot read this file");
    ImGui::PushFont(app().fontMono, cv.font(10.0f));
    const std::string shown = theme::fitTextMiddle(nm.c_str(), cv.d(kSplit - 312 - 16));
    ImGui::PopFont();
    dusk::lg::field(cv, "##file", 312, ry, kSplit - 312, rh, shown.c_str(), false, bad && !waiting ? C.danger : C.textDim, nullptr, 10.0f);
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Status, i18n::tr("Picture file"), nm);  // K-475
  } else {
    int& brush = brushes()[t.key()];
    if (brush <= 0) brush = 15;
    static const std::pair<const char*, int> kLevels[3] = {{"Soft", 5}, {"Mid", 10}, {"Full", 15}};
    const float bw = (kSplit - 240 - 16) / 3.0f;
    for (int i = 0; i < 3; ++i) {
      ImGui::PushID(i);
      if (dusk::button(cv, "##brush", 240 + (bw + 8) * static_cast<float>(i), ry, bw, rh, kLevels[i].first, brush == kLevels[i].second,
                       i18n::tr("Brush level for painting (right-drag erases)"), 11.0f))
        brush = kLevels[i].second;
      ImGui::PopID();
    }
    if (dusk::button(cv, "##clear", kSplit + 8, ry, 86, rh, "Clear", false, i18n::tr("Clear the canvas"), 11.0f))
      setCanvas(a, t, st, std::vector<uint8_t>(static_cast<size_t>(kCanvasW * kCanvasH), 0), "clear canvas");
    if (dusk::button(cv, "##sketch", kSplit + 102, ry, 86, rh, "Sketch", false, i18n::tr("Back to the starting sketch"), 11.0f)) {
      PluginState ns = st;
      ns.data = makeImageData(imageDataPath(st.data), "");
      setPluginState(a, t, ns, "reset canvas");
    }
  }
  const bool copyShown = src != SrcCanvas; const bool copyHit = copyShown && dusk::button(cv, "##copy", kSplit + 8, ry, 180, rh, "Copy to canvas", false, i18n::tr("Copies the current picture into the canvas so you can paint over it"), 11.0f); if (copyShown) gsf::live::item("copyToCanvas");
  if (copyShown && a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Copy to canvas"));  // K-475 A8c
  if (copyHit) {  // trace the picture into the editable canvas
    ImagePtr im = imageFor(st);
    std::vector<uint8_t> px(static_cast<size_t>(kCanvasW * kCanvasH), 0);
    for (int y = 0; y < kCanvasH; ++y)
      for (int x = 0; x < kCanvasW; ++x) {
        float m = 0;
        for (int yy = y * im->h / kCanvasH; yy < std::max(y * im->h / kCanvasH + 1, (y + 1) * im->h / kCanvasH); ++yy)
          for (int xx = x * im->w / kCanvasW; xx < std::max(x * im->w / kCanvasW + 1, (x + 1) * im->w / kCanvasW); ++xx) {
            size_t i = static_cast<size_t>(yy * im->w + xx);
            m = std::max(m, std::max(im->r[i], std::max(im->g[i], im->b[i])));
          }
        px[static_cast<size_t>(y * kCanvasW + x)] = static_cast<uint8_t>(std::lround(std::min(1.0f, m) * 15));
      }
    setCanvas(a, t, st, px, "copy picture to canvas");
  }
  dusk::lg::valueBar(a, t, cv, ImVoices, kSplit + 196, ry, kW - 12 - (kSplit + 196), rh, "Voices", col,
                     [](double v) { return std::to_string(static_cast<int>(std::lround(v))); });

  // ---- the picture (y 198..516)
  imageView(a, t, st, cv, 12, 198, kW - 24, kH - 12 - 198);
  dusk::end(cv);
  ImGui::PopID();
}
}  // namespace gl::packs::models
