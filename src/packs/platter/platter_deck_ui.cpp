// Gridline — "platter" pack: the waveform parts and the deck parts drawn at screen
// coordinates: the empty / analysing lane, the whole track (overview), the scrolling
// waveform, the phase meter, the CUE / PLAY buttons and the hot cue pads. The console
// (platter_console_ui.cpp) places them.
//
// Waveforms are coloured by band (low, mid, high), with the beat grid and bar numbers,
// the cue, hot cue flags, the loop and the slip ghost; both scroll under one centre
// playhead so the beat grids line up when the decks are in time. Drag a waveform to
// scratch, scroll to zoom, click a whole track to jump.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include "../../app/Look.h"
#include "../../app/A11yTree.h"
#include "../../app/PluginSkin.h"
#include "../../app/Theme.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../../core/Song.h"
#include "../../engine/AudioEngine.h"
#include "../../app/UrlImportUi.h"
#include "platter_ui.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::platter::pv {

namespace {

namespace fs = std::filesystem;
using theme::pal;

// Band colours of the waveforms (low, mid, high), tuned per theme.
ImU32 bandLo(float al) { return theme::isDark() ? theme::rgb(0x3E8EDE, al) : theme::rgb(0x2266B8, al); }
ImU32 bandMid(float al) { return theme::isDark() ? theme::rgb(0xF2A73B, al) : theme::rgb(0xC97A10, al); }
ImU32 bandHi(float al) { return theme::isDark() ? theme::rgb(0xF4F1EA, al) : theme::rgb(0x2A2C33, al); }

// Band peaks over [f0, f1) source frames (0..1).
void bandsAt(const Bands& b, double f0, double f1, float& lo, float& mid, float& hi) {
  lo = mid = hi = 0;
  const auto nb = static_cast<int64_t>(b.lo.size());
  if (nb == 0) return;
  int64_t b0 = static_cast<int64_t>(std::floor(f0 / kBandBlock));
  int64_t b1 = std::max(b0 + 1, static_cast<int64_t>(std::ceil(f1 / kBandBlock)));
  if (b1 <= 0 || b0 >= nb) return;
  b0 = std::max<int64_t>(0, b0), b1 = std::min(nb, b1);
  uint8_t l = 0, m = 0, h = 0;
  for (int64_t i = b0; i < b1; ++i) {
    const auto k = static_cast<size_t>(i);
    l = std::max(l, b.lo[k]), m = std::max(m, b.mid[k]), h = std::max(h, b.hi[k]);
  }
  lo = l / 255.0f, mid = m / 255.0f, hi = h / 255.0f;
}

// One column of a band waveform at x, centred on cy, half height hh.
void bandColumn(ImDrawList* dl, float x, float cy, float hh, float lo, float mid, float hi, float al) {
  // the lows are the body, the mids a core inside it, the highs the bright tips
  const float hl = std::max(0.5f, lo * hh), hm = mid * hh * 0.66f, hhi = hi * hh * 0.38f;
  dl->AddLine(ImVec2(x, cy - hl), ImVec2(x, cy + hl + 1), bandLo(al));
  if (hm > 0.5f) dl->AddLine(ImVec2(x, cy - hm), ImVec2(x, cy + hm + 1), bandMid(al * 0.9f));
  if (hhi > 0.5f) dl->AddLine(ImVec2(x, cy - hhi), ImVec2(x, cy + hhi + 1), bandHi(al * 0.75f));
}

}  // namespace

double srcRateOf(const DeckModel& m) { return m.srcRate > 0 ? m.srcRate : 44100.0; }

// ------------------------------------------------------------------ empty / analysing lane
void drawEmptyLane(App& a, const PluginTarget& t, Ed& e, int d, ImVec2 p0, ImVec2 p1) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  skin::insetField(dl, p0, p1, P.well, theme::kRadiusBase);
  dl->AddRect(p0, p1, P.line, theme::kRadiusBase);
  const DeckUi& u = e.d[static_cast<size_t>(d)];
  const float cy = (p0.y + p1.y) * 0.5f;
  // deck tag
  const ImVec2 b0(p0.x + 8, cy - 11), b1(p0.x + 30, cy + 11);
  dl->AddRectFilled(b0, b1, deckColor(d, 0.18f), theme::kRadiusBase);
  dl->AddRect(b0, b1, deckColor(d, 0.6f), theme::kRadiusBase);
  textC(dl, a.fontBold, theme::kFontCaption, ImVec2((b0.x + b1.x) * 0.5f, cy), deckColor(d), d == 0 ? "A" : "B");
  const float x = p0.x + 44;
  const bool analysing = !u.path.empty() && u.job && u.job->state == 0;
  const bool failed = !u.path.empty() && u.job && u.job->state == 2;
  if (analysing) {
    const float p = std::clamp(u.job->progress.load(), 0.0f, 1.0f);
    theme::textEllipsis(dl, a.fontBold, theme::kFontBody, ImVec2(x, cy - 18), p1.x - x - 20, P.text, fs::path(u.path).filename().string().c_str());
    dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2(x, cy + 1), P.textDim, p < 0.5f ? i18n::tr("Listening for the beats") : i18n::tr("Laying the beat grid"));
    const float bw = std::min(260.0f, p1.x - x - 200);
    const ImVec2 q0(x + 190, cy + 6), q1(x + 190 + bw, cy + 10);
    dl->AddRectFilled(q0, q1, P.surface900, 2);
    dl->AddRectFilled(q0, ImVec2(q0.x + bw * p, q1.y), deckColor(d), 2);
    return;
  }
  const char* title = failed ? i18n::tr("This file cannot be read") : d == 0 ? i18n::tr("Drop a track on deck A") : i18n::tr("Drop a track on deck B");
  dl->AddText(a.fontBold, theme::kFontBody, ImVec2(x, cy - 18), P.text, title);
  dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2(x, cy + 1), P.textDim,
              failed ? i18n::tr("Try another file: WAV, AIFF, FLAC, MP3 or OGG.")
                     : i18n::tr("Its tempo and beats are found and it plays in time. The padlock lets it run free."));
  char id[16];
  std::snprintf(id, sizeof id, "##pload%d", d);
  // K-544 / Q-16 (B3): each button as wide as its words need (fr "Importer depuis une URL..." was covered), right-aligned
  // 12 px from the edge and 8 px apart
  const float wLoad = buttonNeed(i18n::N_("Load a track..."), static_cast<int>(ui::Icon::Open), 28, 138);
  const float wUrl = buttonNeed(i18n::N_("Import from URL..."), static_cast<int>(ui::Icon::Download), 28, 138);
  if (button(id, ImVec2(p1.x - 12 - wLoad, cy - 14), ImVec2(wLoad, 28), i18n::N_("Load a track..."), false, nullptr, static_cast<int>(ui::Icon::Open)))
    openLoadDialog(a, t, d);
  if (ImGui::BeginPopupContextItem(id)) {
    if (ImGui::MenuItem(i18n::tr("Import from URL..."))) urlimportui::openForPlugin(a, t, d);
    ImGui::EndPopup();
  }
  std::snprintf(id, sizeof id, "##purl%d", d);
  if (button(id, ImVec2(p1.x - 12 - wLoad - 8 - wUrl, cy - 14), ImVec2(wUrl, 28), i18n::N_("Import from URL..."), false, nullptr, static_cast<int>(ui::Icon::Download)))
    urlimportui::openForPlugin(a, t, d);
}

// ------------------------------------------------------------------ whole track
void drawOverview(App& a, const PluginTarget& t, Ed& e, int d, ImVec2 p0, ImVec2 p1, const LiveView& lv) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const DeckUi& u = e.d[static_cast<size_t>(d)];
  const DeckModel& m = e.m.deck[static_cast<size_t>(d)];
  skin::insetField(dl, p0, p1, P.well, theme::kRadiusBase);
  const float lx = p0.x + 28;  // deck tag on the left
  const ImVec2 b0(p0.x + 3, p0.y + 3), b1(p0.x + 23, p1.y - 3);
  dl->AddRectFilled(b0, b1, deckColor(d, 0.2f), theme::kRadiusBase);
  textC(dl, a.fontBold, theme::kFontLabel, ImVec2((b0.x + b1.x) * 0.5f, (b0.y + b1.y) * 0.5f), deckColor(d), d == 0 ? "A" : "B");
  const float w = p1.x - lx - 64, h = p1.y - p0.y, cy = (p0.y + p1.y) * 0.5f;
  const double total = static_cast<double>(u.job->peaks.frames);
  const double fpp = total / std::max(1.0f, w);
  const float playX = lx + static_cast<float>(lv.pos / fpp);
  const bool bands = u.bands && u.bands->ready.load(std::memory_order_acquire);
  for (float x = 0; x < w; x += 1) {
    const bool played = lx + x < playX;
    const float al = played ? 0.38f : 0.95f;
    if (bands) {
      float lo, mid, hi;
      bandsAt(*u.bands, x * fpp, (x + 1) * fpp, lo, mid, hi);
      bandColumn(dl, lx + x + 0.5f, cy, h * 0.5f - 2, lo, mid, hi, al);
    }
  }
  auto xOf = [&](double f) { return lx + static_cast<float>(f / fpp); };
  if (lv.loopIn >= 0 && lv.loopOut > lv.loopIn)
    dl->AddRectFilled(ImVec2(xOf(lv.loopIn), p0.y + 1), ImVec2(std::max(xOf(lv.loopOut), xOf(lv.loopIn) + 2), p1.y - 1),
                      theme::withAlpha(hot(), lv.loopOn ? 0.30f : 0.12f));
  for (int k = 0; k < kHotCues; ++k)
    if (lv.hot[static_cast<size_t>(k)] >= 0) {
      const float x = std::round(xOf(lv.hot[static_cast<size_t>(k)]));
      dl->AddRectFilled(ImVec2(x - 1, p0.y + 1), ImVec2(x + 1, p0.y + 7), hotColor(k));
    }
  {
    const float x = std::round(xOf(lv.cue));
    dl->AddTriangleFilled(ImVec2(x - 4, p1.y - 1), ImVec2(x + 4, p1.y - 1), ImVec2(x, p1.y - 6), cueColor());
  }
  dl->AddLine(ImVec2(playX, p0.y + 1), ImVec2(playX, p1.y - 1), P.playhead, 2);
  // click / drag: jump there
  ImGui::SetCursorScreenPos(ImVec2(lx, p0.y));
  char id[16];
  std::snprintf(id, sizeof id, "##pover%d", d);
  ImGui::InvisibleButton(id, ImVec2(w, h));
  if (ImGui::IsItemHovered()) ui::Tooltip(i18n::tr("The whole track: click to jump"));
  if (ImGui::IsItemActive() && (ImGui::IsItemActivated() || ImGui::IsMouseDragging(0, 2))) {
    const double f = gl::clampSafe((ImGui::GetIO().MousePos.x - lx) * fpp, 0.0, total);
    send(a, t, d, CmdSeek, 0, f);
  }
  // time left at the deck's tempo (a scratch or a throw does not change it)
  const double rate = lv.tempo > 0 && bpmOf(m) > 0 ? lv.tempo / bpmOf(m) : 1.0;
  const double left = std::max(0.0, total - lv.pos) / srcRateOf(m) / std::max(0.05, rate);
  const std::string tl = fmtTime(-left);
  textR(dl, a.fontMono, theme::kFontLabel, ImVec2(p1.x - 8, cy - 7), P.textDim, tl.c_str());
}

// ------------------------------------------------------------------ scrolling waveform
void drawWave(App& a, const PluginTarget& t, Ed& e, int d, ImVec2 p0, ImVec2 p1, const LiveView& lv) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  DeckUi& u = e.d[static_cast<size_t>(d)];
  const DeckModel& m = e.m.deck[static_cast<size_t>(d)];
  skin::insetField(dl, p0, p1, P.well, theme::kRadiusBase);
  const float w = p1.x - p0.x, h = p1.y - p0.y, cy = std::round((p0.y + p1.y) * 0.5f);
  const float cx = std::round(p0.x + w * 0.5f);
  const double sr = srcRateOf(m);
  const double fpp = e.zoomSeconds * sr / w;
  const double pos = lv.pos;
  auto xOf = [&](double f) { return cx + static_cast<float>((f - pos) / fpp); };
  dl->PushClipRect(ImVec2(p0.x + 1, p0.y + 1), ImVec2(p1.x - 1, p1.y - 1), true);
  // loop
  if (lv.loopIn >= 0 && lv.loopOut > lv.loopIn)
    dl->AddRectFilled(ImVec2(xOf(lv.loopIn), p0.y + 1), ImVec2(xOf(lv.loopOut), p1.y - 1), theme::withAlpha(hot(), lv.loopOn ? 0.16f : 0.06f));
  // beat grid (bars brighter, numbered)
  const int bpb = std::max(1, m.grid.beatsPerBar);
  const double b0 = std::ceil(beatAt(m, pos - (cx - p0.x) * fpp)), b1 = std::floor(beatAt(m, pos + (p1.x - cx) * fpp));
  for (double b = b0; b <= b1 && b - b0 < 400; b += 1) {
    const float x = std::round(xOf(frameAt(m, b)));
    const int rel = static_cast<int>(std::lround(b)) - m.grid.bar1;
    const bool bar = ((rel % bpb) + bpb) % bpb == 0;
    dl->AddLine(ImVec2(x + 0.5f, p0.y + 1), ImVec2(x + 0.5f, p1.y - 1), theme::withAlpha(P.text, bar ? 0.26f : 0.08f), 1);
    if (bar) {
      char nb[16];
      std::snprintf(nb, sizeof nb, "%d", rel / bpb + 1);
      dl->AddText(a.fontMono, theme::kFontLabel - 1, ImVec2(x + 4, p1.y - 14), theme::withAlpha(P.text, 0.40f), nb);
    }
  }
  // the waveform: three bands
  if (u.bands && u.bands->ready.load(std::memory_order_acquire)) {
    const Bands& bd = *u.bands;
    for (float x = p0.x + 1; x < p1.x - 1; x += 1) {
      const double f0 = pos + (x - cx) * fpp;
      if (f0 + fpp < 0 || f0 > static_cast<double>(bd.frames)) continue;
      float lo, mid, hi;
      bandsAt(bd, f0, f0 + fpp, lo, mid, hi);
      bandColumn(dl, x + 0.5f, cy, h * 0.5f - 7, lo, mid, hi, x < cx ? 0.55f : 1.0f);
    }
  }
  // cue + hot cue flags
  {
    const float x = std::round(xOf(lv.cue));
    dl->AddLine(ImVec2(x + 0.5f, p0.y + 1), ImVec2(x + 0.5f, p1.y - 1), theme::withAlpha(cueColor(), 0.8f), 1.5f);
    dl->AddTriangleFilled(ImVec2(x - 5, p0.y + 1), ImVec2(x + 6, p0.y + 1), ImVec2(x + 0.5f, p0.y + 8), cueColor());
  }
  for (int k = 0; k < kHotCues; ++k) {
    const double f = lv.hot[static_cast<size_t>(k)];
    if (f < 0) continue;
    const float x = std::round(xOf(f));
    const ImU32 hc = hotColor(k);
    dl->AddLine(ImVec2(x + 0.5f, p0.y + 1), ImVec2(x + 0.5f, p1.y - 1), theme::withAlpha(hc, 0.75f), 1.5f);
    dl->AddRectFilled(ImVec2(x, p0.y + 3), ImVec2(x + 14, p0.y + 16), hc, 2, ImDrawFlags_RoundCornersRight);
    char nb[4];
    std::snprintf(nb, sizeof nb, "%d", k + 1);
    textC(dl, a.fontBold, theme::kFontLabel, ImVec2(x + 7, p0.y + 9.5f), theme::contrastText(hc), nb);
  }
  if (lv.slipping && lv.slipPos >= 0) {
    const float x = std::round(xOf(lv.slipPos));
    for (float y = p0.y + 2; y < p1.y - 2; y += 6) dl->AddLine(ImVec2(x, y), ImVec2(x, y + 3), P.text, 1.5f);
  }
  dl->PopClipRect();
  // playhead (shared centre line)
  dl->AddLine(ImVec2(cx, p0.y + 1), ImVec2(cx, p1.y - 1), P.playhead, 2);
  // deck tag, BPM and the take that plays
  {
    char b[48];
    std::snprintf(b, sizeof b, "%.2f", lv.tempo > 0 ? lv.tempo : bpmOf(m));
    const ImVec2 q0(p0.x + 6, p0.y + 6), q1(p0.x + 26, p0.y + 24);
    dl->AddRectFilled(q0, q1, deckColor(d, 0.22f), theme::kRadiusBase);
    textC(dl, a.fontBold, theme::kFontLabel, ImVec2((q0.x + q1.x) * 0.5f, (q0.y + q1.y) * 0.5f), deckColor(d), d == 0 ? "A" : "B");
    const ImVec2 ts = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, b);
    dl->AddRectFilled(ImVec2(q1.x + 3, q0.y), ImVec2(q1.x + ts.x + 13, q1.y), theme::withAlpha(P.well, 0.8f), theme::kRadiusBase);
    dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(q1.x + 8, q0.y + 3), P.text, b);
  }
  // drag = the hand on the record; wheel = zoom
  ImGui::SetCursorScreenPos(p0);
  char id[16];
  std::snprintf(id, sizeof id, "##pwave%d", d);
  ImGui::InvisibleButton(id, ImVec2(w, h));
  const bool hv = ImGui::IsItemHovered();
  if (hv && !ImGui::IsItemActive()) ui::Tooltip(i18n::tr("Drag the waveform to scratch. Scroll to zoom both waveforms."));
  if (hv && ImGui::GetIO().MouseWheel != 0) e.zoomSeconds = std::clamp(e.zoomSeconds * std::pow(0.85, ImGui::GetIO().MouseWheel), 1.0, 32.0);
  if (ImGui::IsItemActivated()) {
    u.waveDrag = true;
    u.waveGrabX = ImGui::GetIO().MousePos.x;
    send(a, t, d, CmdHandDown, 0, 0, framePointer().delay, frameNs());
  }
  const bool ends = u.waveDrag && ImGui::IsItemDeactivated();
  if (u.waveDrag && (ImGui::IsItemActive() || ends) && !ImGui::IsItemActivated()) {
    // (every pointer place of the frame, the release's frame too)
    const FramePointer f = framePointer();
    for (int i = 0; i < f.n; ++i) send(a, t, d, CmdHandMove, 0, -(f.p[i].x - u.waveGrabX) * fpp / (sr * kSecondsPerRev), f.wait[i], f.now);
    if (ends) send(a, t, d, CmdHandUp, 0, 0, f.delay, frameNs());
  }
  if (ends) u.waveDrag = false;
  if (hv || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
}

// ------------------------------------------------------------------ phase meter
// Each deck's bar as cells (the beat it is on lit), and the offset between the decks.
void drawPhase(App& a, Ed& e, ImVec2 p0, ImVec2 p1, const LiveView* lv) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  caps(dl, a, ImVec2(p0.x + 2, p0.y + 2), P.textFaint, i18n::tr("PHASE"));
  const float x0 = p0.x + 56, x1 = p1.x - 96;
  const float rowH = (p1.y - p0.y - 2) * 0.5f;
  for (int d = 0; d < kDecks; ++d) {
    const DeckModel& m = e.m.deck[static_cast<size_t>(d)];
    const int bpb = std::max(1, m.grid.beatsPerBar);
    const float y0 = p0.y + d * (rowH + 2), y1 = y0 + rowH;
    const float cw = (x1 - x0) / bpb;
    const bool live = lv[d].loaded && deckReady(e, d);
    const double rel = lv[d].beat - m.grid.bar1;
    const int cur = live ? ((static_cast<int>(std::floor(rel)) % bpb) + bpb) % bpb : -1;
    for (int k = 0; k < bpb; ++k) {
      const ImVec2 q0(x0 + k * cw + 1, y0), q1(x0 + (k + 1) * cw - 1, y1);
      const bool lit = k == cur;
      dl->AddRectFilled(q0, q1, lit ? deckColor(d, lv[d].playing ? 0.95f : 0.55f) : theme::withAlpha(P.surface600, 0.55f), 1.5f);
    }
  }
  // the offset: B's phase against A's, in beats (0 = in time)
  if (deckReady(e, 0) && deckReady(e, 1) && lv[0].loaded && lv[1].loaded) {
    double off = (lv[1].beat - std::floor(lv[1].beat)) - (lv[0].beat - std::floor(lv[0].beat));
    if (off > 0.5) off -= 1;
    if (off < -0.5) off += 1;
    char b[32];
    std::snprintf(b, sizeof b, "%s%.2f", off >= 0 ? "+" : "", off);
    const bool inTime = std::fabs(off) < 0.02;
    textR(dl, a.fontMono, theme::kFontLabel, ImVec2(p1.x - 2, p0.y + 2), inTime ? P.led : P.textDim, b);
  }
}

// ------------------------------------------------------------------ transport buttons
void roundButton(App& a, const PluginTarget& t, int d, const char* id, ImVec2 c, float r, const char* label, int control, bool lit, ImU32 hue,
                 const char* hint) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(ImVec2(c.x - r, c.y - r));
  if (control == CtlPlay) traceRect(d == 0 ? "playA" : "playB", ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r));
  ImGui::InvisibleButton(id, ImVec2(2 * r, 2 * r));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, std::string(label) + ", " + (d == 0 ? i18n::tr("deck A") : i18n::tr("deck B"))), a11ytree::states(lit ? a11y::state::Pressed : 0);  // K-475
  const bool hv = ImGui::IsItemHovered(), ac = ImGui::IsItemActive();
  if (ImGui::IsItemActivated()) press(a, t, d, control, true);
  if (ImGui::IsItemDeactivated()) press(a, t, d, control, false);
  if (hv) ui::Tooltip(i18n::tr(hint));
  skin::gradientCircle(dl, ImVec2(c.x, c.y + 2), r + 1, theme::withAlpha(P.ink, 0.0f), theme::withAlpha(P.ink, 0.3f));
  skin::gradientCircle(dl, c, r, ac ? P.surface600 : (hv ? theme::mix(P.surface600, P.paper, 0.05f) : P.surface700), P.surface900);
  dl->AddCircle(c, r - 0.5f, lit ? hue : theme::withAlpha(hue, 0.45f), 48, lit ? 2.5f : 1.5f);
  if (lit) dl->AddCircle(c, r + 3, theme::withAlpha(hue, 0.22f), 48, 3);
  // the face: CUE in letters, PLAY as the play / pause glyph (the hardware's own markings)
  const ImU32 g = lit ? hue : P.text;
  if (control == CtlPlay) {
    const float s = r / 26.0f;
    dl->AddTriangleFilled(ImVec2(c.x - 10 * s, c.y - 8 * s), ImVec2(c.x - 10 * s, c.y + 8 * s), ImVec2(c.x + 1 * s, c.y), g);
    dl->AddRectFilled(ImVec2(c.x + 4 * s, c.y - 8 * s), ImVec2(c.x + 7 * s, c.y + 8 * s), g);
    dl->AddRectFilled(ImVec2(c.x + 10 * s, c.y - 8 * s), ImVec2(c.x + 13 * s, c.y + 8 * s), g);
  } else {
    textC(dl, a.fontBold, 15, c, g, label);
  }
}

// One cell of an n-column grid over [x0, x1] with `gap` between cells, at whole pixels: the
// cells meet both ends exactly (a gap may be a pixel wider or narrower).
void gridCell(float x0, float x1, int n, float gap, int k, float& c0, float& c1) {
  const float step = (x1 - x0 + gap) / static_cast<float>(n);
  c0 = std::round(x0 + step * static_cast<float>(k));
  c1 = std::round(x0 + step * static_cast<float>(k + 1) - gap);
}

// ------------------------------------------------------------------ hot cues
void drawPads(App& a, const PluginTarget& t, Ed& e, int d, ImVec2 p0, ImVec2 p1, const LiveView& lv, float gap) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  DeckUi& u = e.d[static_cast<size_t>(d)];
  const DeckModel& m = e.m.deck[static_cast<size_t>(d)];
  const float dt = ImGui::GetIO().DeltaTime;
  for (int k = 0; k < kHotCues; ++k) {
    // the pads sit on the deck's column grid (gridCell): the loop row under them uses the same cells
    ImVec2 q0, q1;
    gridCell(p0.x, p1.x, 4, gap, k % 4, q0.x, q1.x);
    gridCell(p0.y, p1.y, 2, gap, k / 4, q0.y, q1.y);
    const float pw = q1.x - q0.x, ph = q1.y - q0.y;
    const double f = lv.hot[static_cast<size_t>(k)];
    const bool set = f >= 0;
    char id[16];
    std::snprintf(id, sizeof id, "##phot%d%d", d, k);
    ImGui::SetCursorScreenPos(q0);
    ImGui::InvisibleButton(id, ImVec2(pw, ph), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, std::string(i18n::tr("Hot cue")) + " " + std::to_string(k + 1) + ", " + (d == 0 ? i18n::tr("deck A") : i18n::tr("deck B")), set ? i18n::tr("set") : i18n::tr("Empty"));  // K-475
    {
      char tn[16];
      std::snprintf(tn, sizeof tn, "hot%c%d", d == 0 ? 'A' : 'B', k + 1);
      traceRect(tn, q0, q1);
    }
    const bool hv = ImGui::IsItemHovered(), ac = ImGui::IsItemActive();
    // J-204: what a click does is decided when it goes down (Shift or the right button clears);
    // a pad that sent a press always sends its release, whatever Shift does meanwhile, and a
    // clearing click sends none (a release without its press, or a press without its release,
    // left the deck previewing)
    bool& held = u.padHeld[k];
    if (ImGui::IsItemActivated()) {
      const bool clear = ImGui::GetIO().KeyShift || ImGui::IsMouseClicked(ImGuiMouseButton_Right);
      u.padGlow[k] = 1.0;
      if (held) press(a, t, d, CtlHot1 + k, false), ++u.padUps;  // (never two presses in a row)
      held = false;
      if (clear) {
        if (set) press(a, t, d, CtlHotClear1 + k, true), press(a, t, d, CtlHotClear1 + k, false);
      } else {
        press(a, t, d, CtlHot1 + k, true), ++u.padDowns;
        held = true;
      }
    }
    if (held && !ImGui::IsItemActive()) {  // released (or the press was taken away: focus, a popup)
      press(a, t, d, CtlHot1 + k, false), ++u.padUps;
      held = false;
    }
    if (hv) ui::Tooltip(set ? i18n::tr("Jump to this hot cue (hold while stopped to preview). Shift+click or right-click clears it.") : i18n::tr("Set a hot cue here"));
    u.padGlow[k] = std::max(0.0, u.padGlow[k] - dt * 3.0);
    const ImU32 hc = hotColor(k);
    const int state = (hv ? look::Hover : 0) | (ac ? look::Active : 0) | (set ? look::On : 0);
    look::pad(dl, q0, q1, "", set ? std::max(0.5f, static_cast<float>(u.padGlow[k])) : std::max(0.06f, static_cast<float>(u.padGlow[k]) * 0.5f), state, hc);
    if (!set) dl->AddRectFilled(ImVec2(q0.x + 6, q1.y - 5), ImVec2(q1.x - 6, q1.y - 3), theme::withAlpha(hc, 0.45f), 1);
    char nb[4];
    std::snprintf(nb, sizeof nb, "%d", k + 1);
    const ImU32 fg = set ? theme::contrastText(theme::mix(P.surface700, hc, 0.7f)) : theme::withAlpha(hc, 0.95f);
    dl->AddText(a.fontBold, theme::kFontCaption, ImVec2(q0.x + 7, q0.y + 4), fg, nb);
    if (set && pw > 54) {
      const std::string tm = fmtTime(f / srcRateOf(m));
      textR(dl, a.fontMono, theme::kFontLabel, ImVec2(q1.x - 6, q1.y - 16), theme::withAlpha(fg, 0.85f), tm.c_str());
    }
  }
}

}  // namespace gl::packs::platter::pv
