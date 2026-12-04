// Gridline — Reverb and Delay editors on the reference panels' grids
// (reverb 530 × 160, delay 747 × 217 panel units), drawn with per-plugin
// rack skins. Positions are panel units scaled to the window width.
#include <map>
#include "../core/I18n.h"
#include "../engine/Dsp.h"
#include "../engine/GraphModels.h"
#include "../engine/LiveGraph.h"
#include "../engine/ReverbRoomViz.h"
#include "DuskGridUi.h"
#include "PluginEditorsCommon.h"
#include "PluginSkin.h"
#include "TypeInMenu.h"
#include "../packs/models/b21_ui.h"
#include "../packs/spacefx/k401fx_ui.h"

namespace gl {

using theme::pal;
using namespace pp;

namespace {

using namespace ed;

// ======================================================================= Reverb
// Room visual and decay view (Q-5). The reference's left box shows a
// wireframe prism "room"; here every control has its own cue, computed in
// roomviz (engine/ReverbRoomViz.h) from the active network's view and eased
// there, so this code only strokes prepared geometry: anti-aliased vectors,
// one line-weight scale per box, far edges dimmer and thinner, a soft glow
// under the cores. Both boxes share one palette from the reverb skin's roles.
struct RoomInk {
  ImU32 bgTop, bgBot, bgMid, frame, line, lineWarm, glow, spark, grid, text;
};
// Round 21: the ink from the plugin's family colour and the theme's well, so the picture sits in the
// editor's cards (the panel skin is gone).
RoomInk roomInkOf(ImU32 fill) {
  RoomInk c;
  const theme::Palette& P = theme::pal();
  if (skin::lightFaces()) {  // K-457: a light recessed display with the plugin's colour as ink
    const ImU32 ink = skin::light::accent(fill, 4.5f);
    c.bgTop = theme::mix(P.field, fill, 0.06f);
    c.bgBot = theme::mix(P.field, fill, 0.14f);
    c.bgMid = theme::mix(c.bgTop, c.bgBot, 0.5f);
    c.frame = P.line;
    c.line = ink;
    c.lineWarm = skin::light::accent(fill);
    c.glow = theme::withAlpha(ink, 0.5f);
    c.spark = ink;
    c.grid = theme::mix(c.bgMid, ink, 0.15f);
    c.text = P.textDim;
    return c;
  }
  c.bgTop = theme::mix(P.well, fill, 0.10f);
  c.bgBot = theme::mix(P.well, P.surface950, 0.5f);
  c.bgMid = theme::mix(c.bgTop, c.bgBot, 0.5f);
  c.frame = P.line;
  c.line = skin::lighten(fill, 0.55f);       // lit edges
  c.lineWarm = skin::darken(fill, 0.15f);    // damped highs sink into the plugin's colour
  c.glow = skin::lighten(fill, 0.25f);
  c.spark = skin::lighten(fill, 0.6f);
  c.grid = theme::mix(c.bgMid, c.line, 0.13f);
  c.text = theme::mix(c.bgMid, c.line, 0.62f);
  return c;
}

// Per editor instance: the eased look and the geometry built from it.
struct RoomAnim {
  roomviz::Ease ease;
  roomviz::Look target, built;
  roomviz::Geometry geo;
  roomviz::Decay decay;
  uint64_t viewKey = 0;
  ImVec4 box{0, 0, 0, 0};
  bool haveTarget = false, haveGeo = false;
};

// Advances the easing and rebuilds geometry only when the look or the box moved.
void updateRoom(RoomAnim& r, const graphmodel::ReverbView& rv, uint64_t viewKey, ImVec2 s0, ImVec2 s1) {
  if (!r.haveTarget || viewKey != r.viewKey) r.target = roomviz::lookFor(rv), r.viewKey = viewKey, r.haveTarget = true;
  r.ease.step(r.target, std::clamp(static_cast<double>(ImGui::GetIO().DeltaTime), 0.0, 0.1));
  const ImVec4 box(s0.x, s0.y, s1.x, s1.y);
  const bool boxMoved = box.x != r.box.x || box.y != r.box.y || box.z != r.box.z || box.w != r.box.w;
  if (!r.haveGeo || boxMoved || r.ease.cur.v != r.built.v) {
    roomviz::build(r.ease.cur, s0.x, s0.y, s1.x, s1.y, r.geo);
    roomviz::buildDecay(r.ease.cur, r.decay);
    r.built = r.ease.cur, r.box = box, r.haveGeo = true;
  }
}

void boxBackground(ImDrawList* dl, ImVec2 p0, ImVec2 p1, const RoomInk& c) {
  dl->AddRectFilledMultiColor(p0, p1, c.bgTop, c.bgTop, c.bgBot, c.bgBot);
}
void boxFrame(ImDrawList* dl, ImVec2 p0, ImVec2 p1, const RoomInk& c) {
  dl->AddRect(ImVec2(p0.x - 0.5f, p0.y - 0.5f), ImVec2(p1.x + 0.5f, p1.y + 0.5f), c.frame, 0, 0, 1.0f);
}
ImVec2 iv(const roomviz::Pt& p) { return ImVec2(p.x, p.y); }

// Thick anti-aliased polyline with per-vertex colour and width: one mesh with
// mitred joins and a 1 px fringe, so joints have no notches and translucent
// strokes never blend twice where segments meet. n <= 64.
void strokeShaded(ImDrawList* dl, const ImVec2* p, const ImU32* col, const float* wid, int n, bool closed) {
  constexpr int kMax = 64;
  if (n < 2 || n > kMax) return;
  const int segs = closed ? n : n - 1;
  const float aa = dl->_FringeScale;
  ImVec2 sn[kMax];  // segment normals
  bool ok[kMax];
  for (int s = 0; s < segs; ++s) {
    const ImVec2 a = p[s], b = p[(s + 1) % n];
    const float dx = b.x - a.x, dy = b.y - a.y, len = std::sqrt(dx * dx + dy * dy);
    ok[s] = len > 1e-4f;
    sn[s] = ok[s] ? ImVec2(dy / len, -dx / len) : ImVec2(0, 0);
  }
  for (int pass = 0; pass < 2; ++pass)  // zero-length segments (side-count morph) borrow a neighbour's normal
    for (int s = 0; s < segs; ++s)
      if (!ok[s]) {
        const int q = (s + segs - 1) % segs, r = (s + 1) % segs;
        if (ok[q]) sn[s] = sn[q], ok[s] = true;
        else if (ok[r]) sn[s] = sn[r], ok[s] = true;
      }
  const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
  dl->PrimReserve(segs * 18, n * 4);
  const unsigned int base = dl->_VtxCurrentIdx;  // after the reserve (it may start a new vertex offset)
  for (int i = 0; i < n; ++i) {
    ImVec2 m;
    if (!closed && i == 0) m = sn[0];
    else if (!closed && i == n - 1) m = sn[segs - 1];
    else {
      const ImVec2 n0 = sn[(i + segs - 1) % segs], n1 = sn[i % segs];
      m = ImVec2((n0.x + n1.x) * 0.5f, (n0.y + n1.y) * 0.5f);
      const float d2 = m.x * m.x + m.y * m.y;
      const float inv = d2 > 1e-6f ? std::min(1.0f / d2, 4.0f) : 1.0f;  // mitre, at most 2x
      m = ImVec2(m.x * inv, m.y * inv);
    }
    const float w = std::max(0.0f, wid[i]);
    const float h = std::max(0.0f, (w - aa) * 0.5f);
    ImU32 c = col[i];
    if (w < aa) c = theme::withAlpha(c, w / aa);  // hairlines fade instead of thinning below a pixel
    const ImU32 c0 = c & ~IM_COL32_A_MASK;
    dl->PrimWriteVtx(ImVec2(p[i].x + m.x * (h + aa), p[i].y + m.y * (h + aa)), uv, c0);
    dl->PrimWriteVtx(ImVec2(p[i].x + m.x * h, p[i].y + m.y * h), uv, c);
    dl->PrimWriteVtx(ImVec2(p[i].x - m.x * h, p[i].y - m.y * h), uv, c);
    dl->PrimWriteVtx(ImVec2(p[i].x - m.x * (h + aa), p[i].y - m.y * (h + aa)), uv, c0);
  }
  for (int s = 0; s < segs; ++s) {
    const unsigned int i0 = base + static_cast<unsigned int>(s * 4), i1 = base + static_cast<unsigned int>(((s + 1) % n) * 4);
    for (unsigned int k = 0; k < 3; ++k) {
      dl->PrimWriteIdx(static_cast<ImDrawIdx>(i0 + k)), dl->PrimWriteIdx(static_cast<ImDrawIdx>(i0 + k + 1)), dl->PrimWriteIdx(static_cast<ImDrawIdx>(i1 + k + 1));
      dl->PrimWriteIdx(static_cast<ImDrawIdx>(i0 + k)), dl->PrimWriteIdx(static_cast<ImDrawIdx>(i1 + k + 1)), dl->PrimWriteIdx(static_cast<ImDrawIdx>(i1 + k));
    }
  }
}

void roomVisual(ImDrawList* dl, ImVec2 p0, ImVec2 p1, const RoomAnim& r, const RoomInk& c) {
  using namespace roomviz;
  const Geometry& g = r.geo;
  const Look& l = r.built;
  boxBackground(dl, p0, p1, c);
  dl->PushClipRect(p0, p1, true);
  const float u = std::clamp(g.unit * 0.9f, 1.0f, 4.0f);
  const float wet = std::clamp(l[kWet], 0.f, 1.f), bright = std::clamp(l[kBright], 0.f, 1.f), bass = std::clamp(l[kBass], 0.f, 1.f);
  // Floor: soft shadow under the room, then the decay ripples (level = the
  // tail's level at each ripple's time), then the reflection sparks.
  {
    ImVec2 pts[kRipplePts];
    for (int i = 0; i < kRipplePts; ++i) pts[i] = iv(g.shadow[static_cast<size_t>(i)]);
    dl->AddConvexPolyFilled(pts, kRipplePts, skin::lightFaces() ? theme::withAlpha(c.glow, 0.14f) : theme::withAlpha(skin::darken(c.bgBot, 0.5f), 0.55f));
    for (int k = kRipples - 1; k >= 0; --k) {
      const float lv = g.rippleLevel[static_cast<size_t>(k)];
      for (int i = 0; i < kRipplePts; ++i) pts[i] = iv(g.ripple[static_cast<size_t>(k)][static_cast<size_t>(i)]);
      dl->AddPolyline(pts, kRipplePts, theme::mix(c.bgMid, c.glow, 0.10f + 0.72f * lv), ImDrawFlags_Closed, u * (0.65f + 0.35f * lv));
    }
  }
  for (int e = 0; e < kMaxTaps; ++e) {
    const float lv = g.sparkLevel[static_cast<size_t>(e)];
    if (lv < 0.01f) continue;
    const ImVec2 q = iv(g.spark[static_cast<size_t>(e)]);
    dl->AddCircleFilled(q, u * (1.8f + 1.6f * lv), theme::withAlpha(c.spark, 0.22f * lv), 16);
    dl->AddCircleFilled(q, u * (0.55f + 0.75f * lv), theme::mix(c.bgMid, c.spark, 0.35f + 0.65f * lv), 12);
  }
  // Room: faint top cap, then glow and cores. Rings are single meshes shaded
  // per vertex by depth (no notches at the joints, no double blending); the
  // uprights behind the rings go first, the ones in front last.
  {
    ImVec2 cap[kMaxSides];
    for (int i = 0; i < g.capCount; ++i) cap[i] = iv(g.cap[static_cast<size_t>(i)]);
    dl->AddConvexPolyFilled(cap, g.capCount, theme::withAlpha(c.glow, (0.03f + 0.08f * wet) * (0.4f + 0.6f * bright)));
  }
  const ImU32 topCol = theme::mix(c.lineWarm, c.line, bright);
  // Many sides: thinner uprights so a near-cylinder reads as a surface, not a hatch.
  const float upW = 1.0f - 0.35f * std::clamp((l[kSides] - 3.f) / 25.f, 0.f, 1.f);
  const float kindW[3] = {0.7f + 0.45f * bright, 0.75f + 0.6f * bass, upW};
  const ImU32 kindCol[3] = {topCol, c.line, theme::mix(topCol, c.line, 0.5f)};
  auto width = [&](int kind, float depth) { return u * (1.25f - 0.6f * depth) * kindW[kind]; };
  auto core = [&](int kind, float depth, float alpha) { return theme::withAlpha(theme::mix(c.bgMid, kindCol[kind], 0.97f - 0.7f * depth), alpha); };
  auto glowA = [&](float depth, int pass) { return (1.0f - 0.8f * depth) * (pass == 0 ? 0.06f + 0.16f * wet : 0.09f + 0.24f * wet); };
  ImVec2 pts[kMaxSides];
  ImU32 cols[kMaxSides];
  float wids[kMaxSides];
  auto ring = [&](const std::array<Pt, kMaxSides>& r, int kind, int pass) {  // pass 0/1 glow, 2 core
    for (int i = 0; i < g.capCount; ++i) {
      const Pt& q = r[static_cast<size_t>(i)];
      pts[i] = iv(q);
      wids[i] = width(kind, q.depth) * (pass == 0 ? 4.6f : pass == 1 ? 2.4f : 1.0f);
      cols[i] = pass == 2 ? core(kind, q.depth, 1.f) : theme::withAlpha(c.glow, glowA(q.depth, pass));
    }
    strokeShaded(dl, pts, cols, wids, g.capCount, true);
  };
  auto upright = [&](const Seg& s, int pass) {
    const ImVec2 e[2] = {iv(s.a), iv(s.b)};
    const float w2[2] = {width(2, s.a.depth) * (pass == 0 ? 4.6f : pass == 1 ? 2.4f : 1.0f), width(2, s.b.depth) * (pass == 0 ? 4.6f : pass == 1 ? 2.4f : 1.0f)};
    // core: shaded from the base ring's colour to the top ring's
    const ImU32 c2[2] = {pass == 2 ? theme::withAlpha(theme::mix(c.bgMid, c.line, 0.97f - 0.7f * s.a.depth), s.alpha)
                                   : theme::withAlpha(c.glow, glowA(s.a.depth, pass) * s.alpha),
                         pass == 2 ? theme::withAlpha(theme::mix(c.bgMid, topCol, 0.97f - 0.7f * s.b.depth), s.alpha)
                                   : theme::withAlpha(c.glow, glowA(s.b.depth, pass) * s.alpha)};
    strokeShaded(dl, e, c2, w2, 2, false);
  };
  for (int pass = 0; pass < 3; ++pass) {
    for (int i = 0; i < g.segCount; ++i) {  // far uprights (segs are sorted far to near)
      const Seg& s = g.segs[static_cast<size_t>(i)];
      if (s.kind == 2 && s.a.depth + s.b.depth > 1.0f) upright(s, pass);
    }
    ring(g.base, 1, pass);
    ring(g.cap, 0, pass);
    for (int i = 0; i < g.segCount; ++i) {
      const Seg& s = g.segs[static_cast<size_t>(i)];
      if (s.kind == 2 && s.a.depth + s.b.depth <= 1.0f) upright(s, pass);
    }
  }
  dl->PopClipRect();
  boxFrame(dl, p0, p1, c);
  const float fz = std::clamp(l[kFreeze], 0.f, 1.f);
  if (fz > 0.01f) {
    const float fs = std::clamp((p1.y - p0.y) * 0.075f, 9.0f, 12.0f);
    monoText(dl, ImVec2(p0.x + 5, p1.y - fs - 4), theme::withAlpha(c.spark, fz), "HOLD", fs);
  }
}

void decayVisual(ImDrawList* dl, ImVec2 p0, ImVec2 p1, const RoomAnim& r, const graphmodel::ReverbView& rv, const RoomInk& c) {
  using namespace roomviz;
  const Decay& d = r.decay;
  const Look& l = r.built;
  boxBackground(dl, p0, p1, c);
  dl->PushClipRect(p0, p1, true);
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float u = std::clamp(r.geo.unit * 0.9f, 1.0f, 4.0f);
  const float lx = p0.x + std::round(w * 0.035f), rx = p1.x - std::round(w * 0.035f);
  const float top = p0.y + std::round(h * 0.24f), base = p1.y - std::round(h * 0.14f);
  const float span = std::max(0.05f, d.span);
  auto X = [&](double sec) { return lx + static_cast<float>(std::clamp(sec / span, 0.0, 1.0)) * (rx - lx); };
  auto Y = [&](float lv) { return base - std::clamp(lv, 0.f, 1.f) * (base - top); };
  auto px = [](float v) { return std::floor(v) + 0.5f; };  // 1 px grid lines on pixel centres
  // Grid: time steps (at most ~6 lines), -20 / -40 dB, the -60 dB floor.
  static const float steps[] = {0.05f, 0.1f, 0.25f, 0.5f, 1.f, 2.f, 5.f, 10.f};
  float st = 10.f;
  for (float s : steps)
    if (span / s <= 6.f) {
      st = s;
      break;
    }
  for (int i = 1; i * st < span; ++i) dl->AddLine(ImVec2(px(X(i * st)), top - 2), ImVec2(px(X(i * st)), base), c.grid, 1.0f);
  for (int db = 1; db <= 2; ++db) dl->AddLine(ImVec2(lx, px(Y(db / 3.f))), ImVec2(rx, px(Y(db / 3.f))), c.grid, 1.0f);
  // Pre-delay: the tail has not started yet.
  if (d.pre > 0) dl->AddRectFilled(ImVec2(X(0), top - 2), ImVec2(X(d.pre), base), theme::withAlpha(c.glow, 0.07f));
  // Mid-band envelope as one convex fill (dB lines: straight, then the floor).
  const float wet = std::clamp(l[kWet], 0.f, 1.f), bright = std::clamp(l[kBright], 0.f, 1.f);
  ImVec2 pts[kDecayPts + 3];
  int n = 0;
  pts[n++] = ImVec2(X(d.pre), base);
  pts[n++] = ImVec2(X(d.pre), Y(1));
  for (int i = 0; i <= kDecayPts; ++i) {
    const double t = static_cast<double>(span) * i / kDecayPts;
    if (t > d.pre) pts[n++] = ImVec2(X(t), Y(d.mid[static_cast<size_t>(i)]));
  }
  pts[n++] = ImVec2(rx, base);
  dl->AddConvexPolyFilled(pts, n, theme::withAlpha(c.glow, 0.13f + 0.12f * wet));
  dl->AddLine(ImVec2(lx, px(base)), ImVec2(rx, px(base)), theme::mix(c.bgMid, c.line, 0.25f), 1.0f);
  // Band envelopes: below the crossover (base ring colour), 6 kHz (top ring colour), mid on top.
  auto band = [&](const std::array<float, kDecayPts + 1>& v, ImU32 col, float thick) {
    ImVec2 q[kDecayPts + 2];
    int m = 0;
    q[m++] = ImVec2(X(d.pre), Y(1));
    for (int i = 0; i <= kDecayPts; ++i) {
      const double t = static_cast<double>(span) * i / kDecayPts;
      if (t > d.pre) q[m++] = ImVec2(X(t), Y(v[static_cast<size_t>(i)]));
    }
    dl->AddPolyline(q, m, col, 0, thick);
  };
  band(d.lo, theme::mix(c.bgMid, c.line, 0.45f), u * 0.8f);
  band(d.hi, theme::mix(c.bgMid, theme::mix(c.lineWarm, c.line, bright), 0.75f), u * 0.8f);
  band(d.mid, c.line, u * 1.1f);
  // Direct sound and the reflections where the engine taps them (same sparks as the floor).
  dl->AddLine(ImVec2(X(0), base), ImVec2(X(0), top - 2), theme::mix(c.bgMid, c.line, 0.8f), u);
  for (int e = 0; e < kMaxTaps; ++e) {
    const float lv = std::clamp(l[kErLvl0 + e], 0.f, 1.f);
    if (lv < 0.01f) continue;
    const float x = X(l[kErSec0 + e]), y = Y(lv * 0.9f);
    dl->AddLine(ImVec2(x, base), ImVec2(x, y), theme::mix(c.bgMid, c.spark, 0.3f + 0.5f * lv), std::max(1.0f, u * 0.7f));
    dl->AddCircleFilled(ImVec2(x, y), u * (0.6f + 0.5f * lv), theme::mix(c.bgMid, c.spark, 0.4f + 0.6f * lv), 10);
  }
  dl->PopClipRect();
  boxFrame(dl, p0, p1, c);
  // Read-outs: pre-delay (left), the network's T60 (right).
  const float fs = std::clamp(h * 0.17f, 9.0f, 12.0f);
  char buf[32];
  if (rv.freeze) std::snprintf(buf, sizeof buf, "T60 hold");
  else if (rv.rt60 < 10) std::snprintf(buf, sizeof buf, "T60 %.2f s", rv.rt60);
  else std::snprintf(buf, sizeof buf, "T60 %.1f s", rv.rt60);
  ImGui::PushFont(app().fontMono, fs);
  const float tw = ImGui::CalcTextSize(buf).x;
  ImGui::PopFont();
  const float ty = p0.y + std::max(2.0f, (top - p0.y - fs) * 0.5f - 1);
  monoText(dl, ImVec2(p1.x - tw - 5, ty), c.text, buf, fs);
  if (rv.preSec >= 0.0005) {
    std::snprintf(buf, sizeof buf, "PRE %.0f ms", rv.preSec * 1000);
    monoText(dl, ImVec2(p0.x + 5, ty), c.text, buf, fs);
  }
}

// The room picture and its decay graph are one control (round 21): dragging up / down sets the room size,
// left / right the decay time and the wheel the high damping, each the parameter the state's model plays
// (roomviz::graphParams; the full model has its own), through the shared dusk::graphPad. Shift is finer, a
// double-click resets the three, one
// undo step per drag and per burst of wheel steps; automation recording and collaboration see every change
// (Document::setParam). While hovered, the three values show as chips over the picture and in the hint.
void roomPad(App& a, const PluginTarget& t, const PluginState& st, ImVec2 r0, ImVec2 r1, ImVec2 d1, const RoomInk& ink, float scale) {
  const bool full = static_cast<int>(std::lround(val(st, RvbModel))) == 2;
  const roomviz::GraphParams gp = roomviz::graphParams(full);
  const Song& s = a.doc.song();
  auto txt = [&](int prm) {
    const auto d = describeParam(s, t.pid(prm));
    return d ? d->format(getParam(s, t.pid(prm)).value_or(d->def)) : std::string();
  };
  // The shared graph pad (dusk::graphPad): drags never jump; its double-click resets size and decay, and the
  // damping is reset with them here (the same pointer gesture, so one undo step).
  dusk::graphPad(a, t, "room##rvbpad", r0, d1, gp.horizontal, gp.vertical, gp.wheel, false, [&] {
    return std::string(i18n::tr("Size")) + " " + txt(gp.vertical) + "  \xC2\xB7  " + i18n::tr("Decay") + " " + txt(gp.horizontal) + "  \xC2\xB7  " +
           i18n::tr("Damping") + " " + txt(gp.wheel) + "   (" + i18n::tr("up / down: size, left / right: decay, wheel: damping") + ")";
  });
  const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
  // Its own right-click menu: the three parameters it moves, each with Reset and Type a value.
  if (ImGui::BeginPopupContextItem("##rvbpadmenu")) {
    const int prms[3] = {gp.vertical, gp.horizontal, gp.wheel};
    for (int i = 0; i < 3; ++i) {
      const ParamId pid = t.pid(prms[i]);
      const auto d = describeParam(s, pid);
      if (!d) continue;
      ImGui::PushID(i);
      if (i) ImGui::Separator();
      ImGui::TextDisabled("%s", d->name.c_str());
      double v = getParam(s, pid).value_or(d->def);
      ui::ParamResetMenuItem(pid, *d, v);
      typein::menuItems(a, {pid});
      ImGui::PopID();
    }
    ImGui::EndPopup();
  }
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    if (const auto d = describeParam(s, t.pid(gp.wheel)))
      if (getParam(s, t.pid(gp.wheel)).value_or(d->def) != d->def) a.doc.setParam(t.pid(gp.wheel), d->def, true);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float fs = 10.0f * scale;
  auto chip = [&](ImVec2 at, const std::string& s0, bool right) {
    ImGui::PushFont(app().fontMono, fs);
    const ImVec2 ts = ImGui::CalcTextSize(s0.c_str());
    ImGui::PopFont();
    const ImVec2 q(right ? at.x - ts.x : at.x, at.y);
    dl->AddRectFilled(ImVec2(q.x - 4 * scale, q.y - 2 * scale), ImVec2(q.x + ts.x + 4 * scale, q.y + ts.y + 2 * scale), theme::withAlpha(ink.bgBot, 0.85f),
                      3 * scale);
    monoText(dl, q, hot ? ink.spark : ink.text, s0.c_str(), fs);
  };
  const float lh = fs + 8.0f * scale;
  chip(ImVec2(r1.x - 8 * scale, r1.y - lh), std::string(i18n::tr("Size")) + " " + txt(gp.vertical), true);
  if (hot) {
    chip(ImVec2(r0.x + 8 * scale, r1.y - lh), std::string(i18n::tr("Damping")) + " " + txt(gp.wheel), false);
    chip(ImVec2(r1.x - 8 * scale, r1.y - 2 * lh), std::string(i18n::tr("Decay")) + " " + txt(gp.horizontal), true);
    dl->AddRect(r0, d1, theme::withAlpha(ink.spark, ImGui::IsMouseDown(ImGuiMouseButton_Left) ? 0.9f : 0.55f), 0, 0, 1.0f);
  }
}

}  // namespace

// Reverb (gl.reverb), 928 x 338 design, round 21 Option A: the title band; Room (the model switch Hall / Plate /
// Full, the room picture over the decay graph: one control for size, decay and damping), Input (Mid / Mid + side,
// High cut, Low cut), Space (Pre-delay with Tempo, Size, Depth, Diffusion, Speed), Decay (Bass, Decay,
// Crossover, Damping, Color and Freeze; the full model shows its version in Freeze's place) and Levels (Dry,
// Early, Wet faders over Separation). Every control binds the legacy or the full model's own parameter as
// before, so every saved project and preset loads and plays unchanged. Grid: 14 px margin, 10 px between cards,
// three knob rows 78 px apart in every card, 76 px cells.
void editorReverbRef(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  namespace lg = dusk::lg;
  constexpr float kW = 928, kH = 338, kM = 14, kG = 10, kCell = 76, kIn = 12, kKnob = 36;
  constexpr const char* kType = "gl.reverb";
  ImGui::PushID(kType);
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  lg::traceCanvas(cv);
  const ImU32 fam = k401fx::familyColour(kType);
  const ImU32 inCol = theme::litRole(theme::role::kSnap), spaceCol = theme::litRole(theme::role::kSlice);
  const ImU32 decCol = theme::litRole(theme::role::kDraw), lvlCol = theme::litRole(theme::role::kPlay);
  k401fx::titleBand(a, cv, kType, kW);
  const bool full = static_cast<int>(std::lround(val(st, RvbModel))) == 2;
  auto P = [full](int legacy, int fl) { return full ? fl : legacy; };
  const double sr = a.engine.sampleRate(), tempo = a.doc.song().tempo;

  constexpr float y0 = 48, ch = kH - kM - y0, r1 = y0 + 40, r2 = r1 + 78, r3 = r2 + 78;
  constexpr float xRoom = kM, wRoom = 210, xIn = xRoom + wRoom + kG, wIn = kCell + 2 * kIn, xSp = xIn + wIn + kG, wSp = 2 * kCell + 2 * kIn;
  constexpr float xDe = xSp + wSp + kG, wDe = wSp, xLv = xDe + wDe + kG, wLv = kW - kM - xLv;
  auto cx = [&](float x, int i) { return x + kIn + kCell * (static_cast<float>(i) + 0.5f); };
  auto knob = [&](int prm, float x, float y, const char* label, ImU32 col, const std::function<std::string(double)>& f = {}, bool dead = false) {
    lg::knob(a, t, cv, prm, x, y, kKnob, label, kCell, col, f, dead);
  };

  // ---- Room: the model switch, the room picture over the decay graph (one control)
  {
    lg::card(cv, "room", xRoom, y0, wRoom, ch, "Room", fam);
    static const char* md[3] = {"Hall", "Plate", "Full"};
    lg::seg(a, t, cv, RvbModel, xRoom + 74, y0 + 6, wRoom - 74 - kIn, 22, md, 3, false, fam, false, "model", lg::kFCap);
    const uint64_t inputs = livegraph::Hasher().floats(st.params).d(sr).d(tempo).value();
    const graphmodel::ReverbView& rv = livegraph::memo<graphmodel::ReverbView>(t.key(), 0x52563030).get(
        inputs, [&](graphmodel::ReverbView& o) { o = graphmodel::reverbView(st, sr, tempo); });
    const ImVec2 rr0 = cv.p(xRoom + kIn, y0 + 38), rr1 = cv.p(xRoom + wRoom - kIn, y0 + 38 + 156);
    const ImVec2 dd0 = cv.p(xRoom + kIn, y0 + 38 + 156 + 6), dd1 = cv.p(xRoom + wRoom - kIn, y0 + ch - kIn);
    RoomAnim& ra = livegraph::memo<RoomAnim>(t.key(), 0x52563032).value;
    const float rw = rr1.x - rr0.x, rh = rr1.y - rr0.y;
    updateRoom(ra, rv, inputs, ImVec2(rr0.x + rw * 0.05f, rr0.y + rh * 0.08f), ImVec2(rr1.x - rw * 0.05f, rr1.y - rh * 0.05f));
    const RoomInk ink = roomInkOf(fam);
    roomVisual(cv.dl, rr0, rr1, ra, ink);
    decayVisual(cv.dl, dd0, dd1, ra, rv, ink);
    roomPad(a, t, st, rr0, rr1, dd1, ink, cv.s);
  }

  // ---- Input: Mid / Mid + side, High cut, Low cut
  {
    lg::card(cv, "input", xIn, y0, wIn, ch, "Input", inCol);
    static const char* io[2] = {"Mid", "Mid + side"};
    k401fx::choiceList(a, t, cv, RvbInputMode, xIn + kIn, r1 + 2, kCell, 30, 6, io);
    knob(P(RvbHighCut, RvbFHighCut), cx(xIn, 0), r2, "High cut", inCol);
    knob(P(RvbLowCut, RvbFLowCut), cx(xIn, 0), r3, "Low cut", inCol);
  }

  // ---- Space: Pre-delay and Tempo, Size, Depth, Diffusion, Speed
  {
    lg::card(cv, "space", xSp, y0, wSp, ch, "Space", spaceCol);
    const bool sync = bval(st, RvbPreSync);
    auto preFmt = [full](double v) -> std::string {
      const int ticks = full ? static_cast<int>(std::lround(v)) : static_cast<int>(std::lround(v * 0.384));
      char b[16];
      std::snprintf(b, sizeof b, "%d:%02d", ticks / 48, ticks % 48);
      return b;
    };
    if (sync) knob(P(RvbPreDelay, RvbFPredelay), cx(xSp, 0), r1, "Pre-delay", spaceCol, preFmt);
    else knob(P(RvbPreDelay, RvbFPredelay), cx(xSp, 0), r1, "Pre-delay", spaceCol);
    packs::models::b21::toggleCell(a, t, cv, RvbPreSync, cx(xSp, 1), r1, kCell, "Tempo", spaceCol, "Steps : ticks", kKnob);
    knob(P(RvbSize, RvbFRoom), cx(xSp, 0), r2, "Size", spaceCol);
    knob(P(RvbModDepth, RvbFModDepth), cx(xSp, 1), r2, "Depth", spaceCol);
    knob(P(RvbDiffusion, RvbFDiffusion), cx(xSp, 0), r3, "Diffusion", spaceCol);
    knob(P(RvbModRate, RvbFModSpeed), cx(xSp, 1), r3, "Speed", spaceCol);
  }

  // ---- Decay: Bass, Decay, Crossover, Damping, Color, Freeze (Full: the model's version)
  {
    lg::card(cv, "decay", xDe, y0, wDe, ch, "Decay", decCol);
    knob(P(RvbBassMult, RvbFBass), cx(xDe, 0), r1, "Bass", decCol);
    knob(P(RvbDecayTime, RvbFDecay), cx(xDe, 1), r1, "Decay", decCol);
    knob(P(RvbCrossover, RvbFCross), cx(xDe, 0), r2, "Crossover", decCol);
    knob(P(RvbDampHz, RvbFDamp), cx(xDe, 1), r2, "Damping", decCol);
    knob(RvbColor, cx(xDe, 0), r3, "Color", decCol, {}, full);
    if (full) {
      static const char* vr[2] = {"Version 1", "Version 2"};
      k401fx::choiceList(a, t, cv, RvbFRev, cx(xDe, 1) - (kCell - 6) * 0.5f, r3 + 2, kCell - 6, 24, 6, vr);
    } else {
      static const char* fz[3] = {"Off", "Freeze", "Sustain"};
      k401fx::choiceList(a, t, cv, RvbFreeze, cx(xDe, 1) - (kCell - 6) * 0.5f, r3 - 4, kCell - 6, 20, 4, fz);
    }
  }

  // ---- Levels: Dry, Early, Wet over Separation
  {
    lg::card(cv, "levels", xLv, y0, wLv, ch, "Levels", lvlCol);
    const int lv[3] = {P(RvbDry, RvbFDry), P(RvbEarly, RvbFEr), P(RvbWet, RvbFWet)};
    static const char* ln[3] = {"Dry", "Early", "Wet"};
    const float fw = (wLv - 2 * kIn) / 3.0f;
    for (int i = 0; i < 3; ++i) lg::levelFader(a, t, cv, lv[i], xLv + kIn + fw * static_cast<float>(i), r1 - 4, fw, r3 - 8 - (r1 - 4), ln[i], lvlCol);
    lg::knob(a, t, cv, P(RvbWidth, RvbFSep), xLv + wLv * 0.5f, r3, kKnob, "Separation", wLv - 2 * kIn, lvlCol);
  }

  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl
