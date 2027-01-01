// Gridline — editor layout audit collection (Q-7), see LayoutAudit.h.
#include "LayoutAudit.h"
#include "AlignAudit.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include <unordered_map>
#include "../../third_party/imgui/imgui_internal.h"
#include "EditorZoomUi.h"
#include "TypeInMenu.h"

namespace gl::audit {

namespace {
bool active = false;
Report cur;
uint8_t pendingKind = align::kOther;
bool pendingJoined = false;  // K-544 (nextJoined)
bool pendingCell = false;    // K-544 (nextGridCell)
bool pendingField = false;   // K-544 (nextField)
bool pendingThemeSwitch = false, lastThemeSwitch = false;  // K-457 (nextThemeSwitch)
std::vector<align::Box> hookItems;  // J-128: ImGui items seen while collecting
struct Overlay {  // K-539 (overlay)
  align::Box box;
  const ImDrawList* dl = nullptr;
  int vtxMark = 0;
  size_t controlMark = 0, hookMark = 0;
};
std::vector<Overlay> overlays;
inset::Rect R(ImVec2 a, ImVec2 b) { return inset::Rect{std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y)}; }
}  // namespace

bool on() { return active; }

void begin() {
  cur = Report{};
  hookItems.clear();
  overlays.clear();
  active = true;
}

void frame(ImVec2 p0, ImVec2 p1, const char* what) {
  if (!active) return;
  cur.frames.push_back(R(p0, p1));
  cur.frameWhat.emplace_back(what ? what : "");
}

void control(ImVec2 p0, ImVec2 p1, const char* what) {
  if (!active) return;
  cur.controls.push_back(R(p0, p1));
  cur.controlWhat.emplace_back(what ? what : "");
  cur.controlKind.push_back(pendingKind);
  pendingKind = align::kOther;
  inset::Rect clip{};
  if (ImGui::GetCurrentContext() && ImGui::GetCurrentWindowRead()) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    clip = R(dl->GetClipRectMin(), dl->GetClipRectMax());
  }
  cur.controlClip.push_back(clip);
}

void item(unsigned id, ImVec2 p0, ImVec2 p1) {
  lastThemeSwitch = pendingThemeSwitch, pendingThemeSwitch = false;  // (before the collection check: the crawl reads it)
  if (!active) return;
  if (pendingJoined) {  // K-544: kept before any filter below, so it never carries over to a later item
    pendingJoined = false;
    cur.joinedLeft.push_back(align::Box{p0.x, p0.y, p1.x, p1.y});
  }
  if (pendingCell) {
    pendingCell = false;
    cur.gridCells.push_back(align::Box{p0.x, p0.y, p1.x, p1.y});
  }
  if (pendingField) {
    pendingField = false;
    cur.fields.push_back(align::Box{p0.x, p0.y, p1.x, p1.y});
  }
  if (ImGui::FindWindowByID(static_cast<ImGuiID>(id))) return;  // a child window, not a control
  // K-539: an open drop-down / menu / tooltip lies over the editor by design: its items are not the editor's controls
  if (const ImGuiWindow* w = ImGui::GetCurrentWindowRead(); w && w->RootWindow && (w->RootWindow->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip))) return;
  // An item wholly outside what the window draws right now (a card panned out of Plasma's patch view) is neither seen nor
  // clickable: no neighbour of anything
  if (const ImGuiWindow* w = ImGui::GetCurrentWindowRead(); w && !w->ClipRect.Overlaps(ImRect(p0, p1))) return;
  // K-539: an item scrolled partly out of its child window counts only where it is visible (the rest lies under
  // the child's edge, not over what sits beyond it)
  if (const ImGuiWindow* w = ImGui::GetCurrentWindowRead(); w && (w->Flags & ImGuiWindowFlags_ChildWindow) && (w->ScrollMax.x > 0 || w->ScrollMax.y > 0)) {
    const ImRect& c = w->InnerClipRect;
    p0 = ImVec2(std::max(p0.x, c.Min.x), std::max(p0.y, c.Min.y)), p1 = ImVec2(std::min(p1.x, c.Max.x), std::min(p1.y, c.Max.y));
  }
  if (p1.x - p0.x < 3 || p1.y - p0.y < 3) return;
  hookItems.push_back(align::Box{p0.x, p0.y, p1.x, p1.y});
}

void overlay(ImVec2 p0, ImVec2 p1, const ImDrawList* dl) {
  if (active && dl) overlays.push_back(Overlay{align::Box{p0.x, p0.y, p1.x, p1.y}, dl, dl->VtxBuffer.Size, cur.controls.size(), hookItems.size()});
}

void scrollArea(ImVec2 p0, ImVec2 p1, bool pans) {
  if (active) (pans ? cur.panAreas : cur.scrollAreas).push_back(align::Box{p0.x, p0.y, p1.x, p1.y});
}

void group(ImVec2 p0, ImVec2 p1, const char* what) {
  if (!active) return;
  const inset::Rect r = R(p0, p1);
  cur.scene.frames.push_back(align::Frame{align::Box{r.x0, r.y0, r.x1, r.y1}, what ? what : ""});
}

void nextKind(uint8_t kind) {
  if (active) pendingKind = kind;
}

void nextJoined() {
  if (active) pendingJoined = true;
  alignaudit::nextJoined();
}

void nextGridCell() {
  if (active) pendingCell = true;
  alignaudit::nextGridCell();
}

void nextField() {
  if (active) pendingField = true;
  alignaudit::nextField();
}

void mark(float x0, float y0, float x1, float y1) {
  if (active) cur.marks.push_back(align::Box{x0, y0, x1, y1});
}

void nextThemeSwitch() { pendingThemeSwitch = true; }
bool themeSwitchItem() { return lastThemeSwitch; }

void legend(ImVec2 p0, ImVec2 p1) {
  if (active) cur.legends.push_back(align::Box{p0.x, p0.y, p1.x, p1.y});
}

void track(ImVec2 p0, ImVec2 p1) {
  if (active) cur.tracks.push_back(align::Box{std::min(p0.x, p1.x), std::min(p0.y, p1.y), std::max(p0.x, p1.x), std::max(p0.y, p1.y)});
  alignaudit::track(p0, p1);
}

void lastItem(const char* what) {
  if (!active) return;
  control(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), what);
}

Report end(float min) {
  active = false;
  pendingKind = align::kOther;
  pendingJoined = pendingCell = pendingField = false;
  Report r = std::move(cur);
  cur = Report{};
  // K-539: what lies under an overlay sheet, drawn or registered before it, is hidden there on purpose
  auto under = [](const Overlay& o, float x0, float y0, float x1, float y1) {  // (any part under the sheet: the sheet's edge cuts it there on purpose)
    return x0 < o.box.x1 && x1 > o.box.x0 && y0 < o.box.y1 && y1 > o.box.y0;
  };
  for (const Overlay& o : overlays) {
    size_t k = 0;
    for (size_t i = 0; i < r.controls.size(); ++i) {
      const inset::Rect& c = r.controls[i];
      if (i < o.controlMark && under(o, c.x0, c.y0, c.x1, c.y1)) continue;
      r.controls[k] = r.controls[i], r.controlWhat[k] = r.controlWhat[i];
      if (i < r.controlKind.size()) r.controlKind[k] = r.controlKind[i];
      if (i < r.controlClip.size()) r.controlClip[k] = r.controlClip[i];
      ++k;
    }
    const size_t removed = r.controls.size() - k;
    r.controls.resize(k), r.controlWhat.resize(k);
    r.controlKind.resize(std::min(r.controlKind.size(), k)), r.controlClip.resize(std::min(r.controlClip.size(), k));
    for (Overlay& later : overlays)  // (everything removed lay before this overlay, so before every later one)
      if (later.controlMark > o.controlMark) later.controlMark -= removed;
    std::vector<align::Box> items;
    for (size_t i = 0; i < hookItems.size(); ++i)
      if (!(i < o.hookMark && under(o, hookItems[i].x0, hookItems[i].y0, hookItems[i].x1, hookItems[i].y1))) items.push_back(hookItems[i]);
    for (Overlay& later : overlays)
      if (later.hookMark > o.hookMark) later.hookMark -= hookItems.size() - items.size();
    hookItems = std::move(items);
    r.scene.texts.erase(std::remove_if(r.scene.texts.begin(), r.scene.texts.end(),
                                       [&](const align::Text& t) {
                                         return t.list == o.dl && t.vEnd >= 0 && t.vEnd < o.vtxMark && under(o, t.ink.x0, t.ink.y0, t.ink.x1, t.ink.y1);
                                       }),
                        r.scene.texts.end());
  }
  overlays.clear();
  r.issues = inset::check(r.frames, r.controls, min);
  const std::vector<align::Text> texts = std::move(r.scene.texts);
  const std::vector<align::Frame> groups = std::move(r.scene.frames);
  r.scene = sceneOf(r);
  r.scene.texts = texts;
  r.scene.frames.insert(r.scene.frames.end(), groups.begin(), groups.end());
  for (const align::Box& b : hookItems) {  // items no helper registered
    bool known = false;
    for (const align::Ctl& c : r.scene.ctls)
      if (std::fabs(c.r.x0 - b.x0) < 0.6f && std::fabs(c.r.y0 - b.y0) < 0.6f && std::fabs(c.r.x1 - b.x1) < 0.6f && std::fabs(c.r.y1 - b.y1) < 0.6f) {
        known = true;
        break;
      }
    if (!known) r.scene.ctls.push_back(align::Ctl{b, align::Box{}, align::kButton, "item"});
  }
  hookItems.clear();
  r.findings = align::check(r.scene);
  return r;
}

// ------------------------------------------------------------ J-128 text runs

namespace {
align::Box B(const inset::Rect& r) { return align::Box{r.x0, r.y0, r.x1, r.y1}; }
// Registered controls that only hold text (their text is read back from the draw lists).
bool textHolder(const std::string& w) {
  return w == "label" || w == "text" || w == "header" || w == "pill" || w == "value" || w == "lcd" || w == "name";
}

struct GlyphRef {
  const ImFontGlyph* g = nullptr;
  float ascent = 0, size = 0;  // baked font units
  uint8_t face = 0;            // K-536 (align::Text::face)
};
uint64_t uvKey(float u, float v) {
  uint32_t a, b;
  std::memcpy(&a, &u, 4);
  std::memcpy(&b, &v, 4);
  return (static_cast<uint64_t>(a) << 32) | b;
}

void appendUtf8(std::string& s, unsigned c) {
  char buf[5] = {};
  ImTextCharToUtf8(buf, c);
  s += buf;
}

void scanList(const ImDrawList* dl, const std::unordered_map<uint64_t, GlyphRef>& glyphs, const ImTextureData* atlasTex, std::vector<align::Text>& out) {
  if (!dl || dl->VtxBuffer.Size < 4) return;
  // Each command's vertex range and clip rectangle (commands follow vertex order).
  struct Range {
    unsigned v0, v1;
    ImVec4 clip;
    bool atlas;
  };
  std::vector<Range> ranges;
  for (const ImDrawCmd& c : dl->CmdBuffer) {
    if (c.ElemCount == 0 || c.UserCallback) continue;
    unsigned lo = 0xFFFFFFFFu, hi = 0;
    for (unsigned k = 0; k < c.ElemCount; ++k) {
      const unsigned v = dl->IdxBuffer[static_cast<int>(c.IdxOffset + k)] + c.VtxOffset;
      lo = std::min(lo, v), hi = std::max(hi, v);
    }
    ranges.push_back(Range{lo, hi, c.ClipRect, atlasTex && c.TexRef._TexData == atlasTex});
  }
  auto rangeOf = [&](unsigned v) -> const Range* {
    for (const Range& r : ranges)
      if (v >= r.v0 && v <= r.v1) return &r;
    return nullptr;
  };
  const ImDrawVert* V = dl->VtxBuffer.Data;
  const int n = dl->VtxBuffer.Size;
  align::Text run;
  bool open = false;
  float penEnd = 0, top = 0;
  auto flush = [&]() {
    if (open) out.push_back(run);
    open = false;
  };
  for (int i = 0; i + 3 < n;) {
    const ImDrawVert &a = V[i], &b = V[i + 1], &c = V[i + 2], &d = V[i + 3];
    const bool quad = a.uv.y == b.uv.y && b.uv.x == c.uv.x && c.uv.y == d.uv.y && d.uv.x == a.uv.x && a.uv.x != b.uv.x && a.uv.y != d.uv.y &&
                      a.pos.y == b.pos.y && b.pos.x == c.pos.x && c.pos.y == d.pos.y && d.pos.x == a.pos.x;
    if (!quad) {
      ++i;
      continue;
    }
    const Range* rg = rangeOf(static_cast<unsigned>(i));
    if (!rg || !rg->atlas) {
      ++i;
      continue;
    }
    auto it = glyphs.find(uvKey(a.uv.x, a.uv.y));
    const bool exact = it != glyphs.end() && it->second.g->U1 == c.uv.x && it->second.g->V1 == c.uv.y;
    if (!exact) {
      // A glyph cut by the fine clip (CPU side): its quad ends on the clip rectangle.
      const ImVec4& cr = rg->clip;
      const bool onEdge = std::fabs(a.pos.x - cr.x) < 0.01f || std::fabs(c.pos.x - cr.z) < 0.01f || std::fabs(a.pos.y - cr.y) < 0.01f ||
                          std::fabs(c.pos.y - cr.w) < 0.01f;
      if (onEdge && c.pos.x - a.pos.x < 40 && c.pos.y - a.pos.y < 40) {
        // J-128: a sliver trimmed off the top or bottom of a full-height glyph
        // (an accent or the quad's padding at a region's edge) is not visible.
        const bool sideCut = std::fabs(a.pos.x - cr.x) < 0.01f || std::fabs(c.pos.x - cr.z) < 0.01f;
        const bool sliver = open && !sideCut && c.pos.y - a.pos.y > 0.6f * run.size;
        if (open) {
          if (!sliver) run.clipped = true;
          if (sideCut) run.sideCut = true;
          else run.vCut = std::max(run.vCut, std::max(cr.y - a.pos.y, c.pos.y - cr.w) + (c.pos.y - a.pos.y));  // (the cut part is gone: count the quad's height)
        } else {
          align::Text t;
          t.r = t.ink = align::Box{a.pos.x, a.pos.y, c.pos.x, c.pos.y};
          t.baseline = c.pos.y, t.size = c.pos.y - a.pos.y, t.clipped = true, t.str = "?", t.sideCut = sideCut;
          out.push_back(t);
        }
        i += 4;
        continue;
      }
      ++i;
      continue;
    }
    const ImFontGlyph& g = *it->second.g;
    const float gh = g.Y1 - g.Y0, gw = g.X1 - g.X0;
    const float scale = gh > 0 ? (c.pos.y - a.pos.y) / gh : gw > 0 ? (c.pos.x - a.pos.x) / gw : 1.0f;
    const float pen = a.pos.x - g.X0 * scale;
    const float lineTop = a.pos.y - g.Y0 * scale;
    const bool cont = open && std::fabs(lineTop - top) < 0.5f && pen >= penEnd - 1.0f && pen - penEnd < 0.75f * run.size;
    if (!cont) {
      flush();
      run = align::Text{};
      open = true;
      top = lineTop;
      run.r = align::Box{pen, lineTop, pen, lineTop};
      run.ink = align::Box{a.pos.x, a.pos.y, c.pos.x, c.pos.y};
      run.baseline = lineTop + it->second.ascent * scale;
      run.size = it->second.size * scale;
      run.alpha = static_cast<float>((a.col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
      run.rgb = ((a.col >> IM_COL32_R_SHIFT & 0xFFu) << 16) | ((a.col >> IM_COL32_G_SHIFT & 0xFFu) << 8) | (a.col >> IM_COL32_B_SHIFT & 0xFFu);
      run.face = it->second.face;
    }
    penEnd = pen + g.AdvanceX * scale;
    run.r.x1 = std::max(run.r.x1, penEnd);
    run.ink.x0 = std::min(run.ink.x0, a.pos.x), run.ink.y0 = std::min(run.ink.y0, a.pos.y);
    run.ink.x1 = std::max(run.ink.x1, c.pos.x), run.ink.y1 = std::max(run.ink.y1, c.pos.y);
    appendUtf8(run.str, g.Codepoint);
    run.list = dl, run.vEnd = i + 3;
    if (run.vBeg < 0) run.vBeg = i;
    // GPU clip: any part outside the command's clip rectangle is cut.
    const ImVec4& cr = rg->clip;
    if (a.pos.x < cr.x - 0.5f || a.pos.y < cr.y - 0.5f || c.pos.x > cr.z + 0.5f || c.pos.y > cr.w + 0.5f) run.clipped = true;  // >= 1 px at 200 %
    if (a.pos.x < cr.x - 0.5f || c.pos.x > cr.z + 0.5f) run.sideCut = true;                                                     // K-539
    run.vCut = std::max(run.vCut, std::max(cr.y - a.pos.y, c.pos.y - cr.w));
    // (the part of the run the clip lets through; an empty box when none is)
    const align::Box in{std::max(a.pos.x, cr.x), std::max(a.pos.y, cr.y), std::min(c.pos.x, cr.z), std::min(c.pos.y, cr.w)};
    if (in.x1 > in.x0 && in.y1 > in.y0) {
      if (run.shown.x1 <= run.shown.x0) run.shown = in;
      else run.shown = align::Box{std::min(run.shown.x0, in.x0), std::min(run.shown.y0, in.y0), std::max(run.shown.x1, in.x1), std::max(run.shown.y1, in.y1)};
    }
    run.hasShown = true;
    i += 4;
  }
  flush();
}
}  // namespace

namespace {
const ImFont* faceBold = nullptr;
std::vector<const ImFont*> faceMono;
uint8_t faceOf(const ImFont* f) {  // K-536
  if (std::find(faceMono.begin(), faceMono.end(), f) != faceMono.end()) return 2;
  return f && f == faceBold ? 1 : 0;
}
std::vector<align::Box>& ticked() {
  static std::vector<align::Box> v;
  return v;
}
}  // namespace
void setFaces(const ImFont* bold, const ImFont* mono, const ImFont* monoBold) { faceBold = bold, faceMono = {mono, monoBold}; }
void knobTicks(ImVec2 c, float r) {
  if (on()) ticked().push_back(align::Box{c.x - r, c.y - r, c.x + r, c.y + r});
}
std::vector<align::Box> takeKnobTicks() { return std::exchange(ticked(), {}); }

std::vector<align::Box> colourInk(ImGuiWindow* root, const std::vector<align::Box>& frames, const std::vector<align::Text>& texts) {
  std::vector<align::Box> out(frames.size(), align::Box{1e9f, 1e9f, -1e9f, -1e9f});
  ImGuiContext* g = ImGui::GetCurrentContext();
  if (!g || !root) return out;
  for (ImGuiWindow* w : g->Windows) {
    if (w->LastFrameActive != g->FrameCount || w->Hidden) continue;
    bool inside = false;
    for (const ImGuiWindow* p = w; p && !inside; p = (p->Flags & ImGuiWindowFlags_ChildWindow) ? p->ParentWindow : nullptr) inside = p == root;
    if (!inside) continue;
    const ImDrawList* dl = w->DrawList;
    for (const ImDrawCmd& cmd : dl->CmdBuffer) {
      if (cmd.UserCallback) continue;
      for (unsigned k = 0; k + 2 < cmd.ElemCount; k += 3) {
        align::Box t{1e9f, 1e9f, -1e9f, -1e9f};
        bool lit = false;
        for (unsigned q = 0; q < 3; ++q) {
          const ImDrawVert& v = dl->VtxBuffer[static_cast<int>(dl->IdxBuffer[static_cast<int>(cmd.IdxOffset + k + q)] + cmd.VtxOffset)];
          const int cr = static_cast<int>(v.col >> IM_COL32_R_SHIFT & 0xFFu), cg = static_cast<int>(v.col >> IM_COL32_G_SHIFT & 0xFFu), cb = static_cast<int>(v.col >> IM_COL32_B_SHIFT & 0xFFu);
          lit = lit || ((v.col >> IM_COL32_A_SHIFT & 0xFFu) >= 90 && std::max({cr, cg, cb}) - std::min({cr, cg, cb}) > 60);
          t.x0 = std::min(t.x0, v.pos.x), t.y0 = std::min(t.y0, v.pos.y), t.x1 = std::max(t.x1, v.pos.x), t.y1 = std::max(t.y1, v.pos.y);
        }
        if (!lit) continue;
        t.x0 = std::max(t.x0, cmd.ClipRect.x), t.y0 = std::max(t.y0, cmd.ClipRect.y), t.x1 = std::min(t.x1, cmd.ClipRect.z), t.y1 = std::min(t.y1, cmd.ClipRect.w);
        if (t.x1 <= t.x0 || t.y1 <= t.y0) continue;
        if (std::any_of(texts.begin(), texts.end(), [&](const align::Text& x) { return x.ink.holds(t, 1.0f); })) continue;
        for (size_t i = 0; i < frames.size(); ++i) {
          const align::Box& f = frames[i];
          if (!f.contains((t.x0 + t.x1) * 0.5f, (t.y0 + t.y1) * 0.5f)) continue;
          align::Box& o = out[i];
          o.x0 = std::min(o.x0, std::max(t.x0, f.x0)), o.y0 = std::min(o.y0, std::max(t.y0, f.y0));
          o.x1 = std::max(o.x1, std::min(t.x1, f.x1)), o.y1 = std::max(o.y1, std::min(t.y1, f.y1));
        }
      }
    }
  }
  for (align::Box& b : out)
    if (b.x1 <= b.x0) b = align::Box{};
  return out;
}

std::vector<align::Text> textRuns(ImGuiWindow* root) {
  std::vector<align::Text> out;
  ImGuiContext* g = ImGui::GetCurrentContext();
  if (!g || !root) return out;
  ImFontAtlas* atlas = ImGui::GetIO().Fonts;
  if (!atlas || !atlas->Builder) return out;
  // uv -> glyph of every baked size (the atlas holds each glyph once).
  std::unordered_map<uint64_t, GlyphRef> glyphs;
  ImFontAtlasBuilder* bd = atlas->Builder;
  for (int k = 0; k < bd->BakedPool.Size; ++k) {
    const ImFontBaked& bk = bd->BakedPool[k];
    for (const ImFontGlyph& gl : bk.Glyphs) {
      if (!gl.Visible) continue;
      glyphs[uvKey(gl.U0, gl.V0)] = GlyphRef{&gl, bk.Ascent, bk.Size, faceOf(bk.OwnerFont)};
    }
  }
  const ImTextureData* tex = atlas->TexData;
  for (ImGuiWindow* w : g->Windows) {
    if (w->LastFrameActive != g->FrameCount || w->Hidden) continue;
    // `root` and the child windows inside it (K-147: an editor may be drawn in a child region).
    bool inside = false;
    for (const ImGuiWindow* p = w; p && !inside; p = (p->Flags & ImGuiWindowFlags_ChildWindow) ? p->ParentWindow : nullptr) inside = p == root;
    if (!inside) continue;
    const size_t first = out.size();
    scanList(w->DrawList, glyphs, tex, out);
    // K-404: child windows inside an active edzoomui scaled region have not been scaled yet when
    // alignaudit runs; map their text runs into final screen coordinates so adjacent scaled devices
    // are audited where they actually appear.
    ImVec2 zOrigin{0, 0}, zClip0{0, 0}, zClip1{0, 0};
    float zScale = 1.0f;
    const bool zScaled = edzoomui::pendingWindowTransform(w, zOrigin, zScale, zClip0, zClip1);
    if (zScaled) {
      auto mapX = [&](float x) { return zOrigin.x + (x - zOrigin.x) * zScale; };
      auto mapY = [&](float y) { return zOrigin.y + (y - zOrigin.y) * zScale; };
      for (size_t i = first; i < out.size(); ++i) {
        align::Text& t = out[i];
        t.r = align::Box{mapX(t.r.x0), mapY(t.r.y0), mapX(t.r.x1), mapY(t.r.y1)};
        t.ink = align::Box{mapX(t.ink.x0), mapY(t.ink.y0), mapX(t.ink.x1), mapY(t.ink.y1)};
        t.shown = align::Box{mapX(t.shown.x0), mapY(t.shown.y0), mapX(t.shown.x1), mapY(t.shown.y1)};
        t.baseline = mapY(t.baseline);
        t.size *= zScale;
        t.zox = zOrigin.x, t.zoy = zOrigin.y, t.zs = zScale;
        if (t.ink.x1 <= zClip0.x || t.ink.x0 >= zClip1.x || t.ink.y1 <= zClip0.y || t.ink.y0 >= zClip1.y) t.clipped = false;
      }
    }
    // A scrolling region cuts the text at its scrolled edge on purpose: only the
    // other edges count.
    const ImRect cr = zScaled ? ImRect(zClip0, zClip1) : w->InnerClipRect;
    for (size_t i = first; i < out.size(); ++i) {
      align::Text& t = out[i];
      if (!t.clipped) continue;
      const bool atY = t.ink.y0 < cr.Min.y + 0.5f || t.ink.y1 > cr.Max.y - 0.5f;
      const bool atX = t.ink.x0 < cr.Min.x + 0.5f || t.ink.x1 > cr.Max.x - 0.5f;
      if ((w->ScrollMax.y > 0 && atY && !atX) || (w->ScrollMax.x > 0 && atX && !atY) || (zScaled && (atX || atY))) t.clipped = false;
    }
  }
  for (align::Text& t : out)
    if (t.str != "?") t.r.y1 = t.r.y0 + t.size;
  // K-112B (R11-05): a drop shadow is not a second text: a translucent copy of a run (the same
  // string at the same size) lying at most 1.5 px from an opaque copy of it, which is drawn over
  // it, is the copy's shadow. Any other text over text still counts.
  std::vector<char> shadow(out.size(), 0);
  for (size_t i = 0; i < out.size(); ++i) {
    const align::Text& t = out[i];
    if (t.alpha > 0.6f || t.str == "?") continue;
    for (size_t j = 0; j < out.size() && !shadow[i]; ++j) {
      const align::Text& u = out[j];
      if (j == i || u.alpha < t.alpha + 0.3f || u.str != t.str || std::fabs(u.size - t.size) > 0.5f) continue;
      if (std::fabs(u.r.x0 - t.r.x0) <= 1.5f && std::fabs(u.r.y0 - t.r.y0) <= 1.5f) shadow[i] = 1;
    }
  }
  size_t k = 0;
  for (size_t i = 0; i < out.size(); ++i) {
    if (shadow[i]) continue;
    if (k != i) out[k] = std::move(out[i]);  // (never a self-move: it empties the string)
    ++k;
  }
  out.resize(k);
  return out;
}

namespace {
// The opaque solid fills of a draw list as whole shapes (each a contiguous vertex block: a rectangle,
// a rounded rectangle, a convex polygon), with the last vertex index that drew them.
struct Fill {
  align::Box box;
  int vLast = 0;
  float area = 0;  // the opaque triangles' area (an outline's is a sliver of its box)
  bool ring = false;  // an outline (a box's edge drawn as a stroke): its edges, not its inside, count
};
// drawAt[v]: where vertex v is first drawn in the list's index order (channels merged by a splitter draw in
// index order, not vertex order).
std::vector<Fill> fillsOf(const ImDrawList* dl, std::vector<int>* drawAtOut) {
  static const ImDrawList* cached = nullptr;
  static int cachedFrame = -1, cachedSize = -1;
  static std::vector<Fill> fills;
  static std::vector<int> drawAt;
  const int frame = ImGui::GetFrameCount();
  if (dl == cached && frame == cachedFrame && dl->VtxBuffer.Size == cachedSize) {
    if (drawAtOut) *drawAtOut = drawAt;
    return fills;
  }
  cached = dl, cachedFrame = frame, cachedSize = dl->VtxBuffer.Size;
  fills.clear();
  drawAt.assign(static_cast<size_t>(dl->VtxBuffer.Size), -1);
  for (const ImDrawCmd& cmd : dl->CmdBuffer) {
    if (cmd.UserCallback) continue;
    for (unsigned k = 0; k < cmd.ElemCount; ++k) {
      const unsigned v = dl->IdxBuffer[static_cast<int>(cmd.IdxOffset + k)] + cmd.VtxOffset;
      if (v < drawAt.size() && drawAt[v] < 0) drawAt[v] = static_cast<int>(cmd.IdxOffset + k);
    }
  }
  if (drawAtOut) *drawAtOut = drawAt;
  if (!dl->_Data) return fills;
  const ImVec2 white = dl->_Data->TexUvWhitePixel;
  const ImDrawVert* V = dl->VtxBuffer.Data;
  for (const ImDrawCmd& cmd : dl->CmdBuffer) {
    if (cmd.ElemCount == 0 || cmd.UserCallback) continue;
    Fill cur;
    bool open = false, solid = true;
    unsigned lo = 0, hi = 0;
    auto close = [&]() {
      const float bw = cur.box.x1 - cur.box.x0, bh = cur.box.y1 - cur.box.y0;
      // an outline: a stroke round a box at least 8 px each way, its triangles a thin share of the box
      cur.ring = open && solid && bw >= 8.0f && bh >= 8.0f && cur.area < 0.6f * bw * bh && cur.area <= 3.5f * 2.0f * (bw + bh);
      if (open && solid && bw >= 1.0f && bh >= 1.0f && (cur.ring || cur.area >= 0.6f * bw * bh)) {
        cur.box.x0 = std::max(cur.box.x0, cmd.ClipRect.x), cur.box.y0 = std::max(cur.box.y0, cmd.ClipRect.y);
        cur.box.x1 = std::min(cur.box.x1, cmd.ClipRect.z), cur.box.y1 = std::min(cur.box.y1, cmd.ClipRect.w);
        if (cur.box.x1 > cur.box.x0 && cur.box.y1 > cur.box.y0) fills.push_back(cur);
      }
      open = false, solid = true;
    };
    for (unsigned k = 0; k + 2 < cmd.ElemCount; k += 3) {
      unsigned id[3];
      for (int q = 0; q < 3; ++q) id[q] = dl->IdxBuffer[static_cast<int>(cmd.IdxOffset + k + static_cast<unsigned>(q))] + cmd.VtxOffset;
      const unsigned mn = std::min({id[0], id[1], id[2]}), mx = std::max({id[0], id[1], id[2]});
      if (!open || mn > hi) {  // a new shape starts past the last one's vertices
        close();
        open = true, lo = mn, hi = mx;
        cur = Fill{align::Box{1e9f, 1e9f, -1e9f, -1e9f}, 0};
      }
      hi = std::max(hi, mx);
      (void)lo;
      cur.vLast = static_cast<int>(cmd.IdxOffset + k + 2);  // (its place in the draw order)
      {
        const ImDrawVert &p0 = V[id[0]], &p1 = V[id[1]], &p2 = V[id[2]];
        const bool opaque = ((p0.col >> IM_COL32_A_SHIFT) & 0xFF) >= 230 && ((p1.col >> IM_COL32_A_SHIFT) & 0xFF) >= 230 && ((p2.col >> IM_COL32_A_SHIFT) & 0xFF) >= 230;
        if (opaque) cur.area += 0.5f * std::fabs((p1.pos.x - p0.pos.x) * (p2.pos.y - p0.pos.y) - (p2.pos.x - p0.pos.x) * (p1.pos.y - p0.pos.y));
      }
      for (unsigned v : id) {
        const ImDrawVert& d = V[v];
        if (d.uv.x != white.x || d.uv.y != white.y) solid = false;
        if (((d.col >> IM_COL32_A_SHIFT) & 0xFF) < 230) continue;  // anti-aliasing fringe, or a tint
        cur.box.x0 = std::min(cur.box.x0, d.pos.x), cur.box.y0 = std::min(cur.box.y0, d.pos.y);
        cur.box.x1 = std::max(cur.box.x1, d.pos.x), cur.box.y1 = std::max(cur.box.y1, d.pos.y);
      }
    }
    close();
  }
  return fills;
}
}  // namespace

bool coveredBy(const align::Text& t, align::Box* by, bool* crowdedOnly) {
  const ImDrawList* dl = static_cast<const ImDrawList*>(t.list);
  if (crowdedOnly) *crowdedOnly = false;
  if (!dl || t.vEnd < 0) return false;
  const float inkH = t.ink.y1 - t.ink.y0;
  std::vector<int> drawAt;
  const std::vector<Fill> fills = fillsOf(dl, &drawAt);
  const int textAt = t.vEnd < static_cast<int>(drawAt.size()) ? drawAt[static_cast<size_t>(t.vEnd)] : -1;
  auto mapped = [&](const Fill& f) {  // (in the run's screen space: a scaled editor's fills mapped as its text was)
    return align::Box{t.zox + (f.box.x0 - t.zox) * t.zs, t.zoy + (f.box.y0 - t.zoy) * t.zs, t.zox + (f.box.x1 - t.zox) * t.zs,
                      t.zoy + (f.box.y1 - t.zoy) * t.zs};
  };
  auto holdsInk = [&](const align::Box& b) {
    return b.x0 <= t.ink.x0 + 0.5f && b.y0 <= t.ink.y0 + 0.5f && b.x1 >= t.ink.x1 - 0.5f && b.y1 >= t.ink.y1 - 0.5f;
  };
  // the last opaque ground under the words drawn before them: whatever was drawn before it is hidden there
  // (a cable or a curve under a module's body or a tag's backing cannot run through the words)
  int groundAt = -1;
  for (const Fill& f : fills)
    if (!f.ring && f.vLast <= textAt && f.vLast > groundAt && holdsInk(mapped(f))) groundAt = f.vLast;
  for (const Fill& f : fills) {
    if (f.vLast < groundAt) continue;
    const align::Box b = mapped(f);
    const bool after = f.vLast > textAt;
    if (f.ring) {  // an outline: one of its edges running through the words (a value on a card's border)
      const float m = 1.5f;
      const bool xs = std::min(b.x1, t.ink.x1) - std::max(b.x0, t.ink.x0) >= 2.0f, ys = std::min(b.y1, t.ink.y1) - std::max(b.y0, t.ink.y0) >= 2.0f;
      const bool hEdge = xs && ((b.y0 > t.ink.y0 + m && b.y0 < t.ink.y1 - m) || (b.y1 > t.ink.y0 + m && b.y1 < t.ink.y1 - m));
      const bool vEdge = ys && ((b.x0 > t.ink.x0 + m && b.x0 < t.ink.x1 - m) || (b.x1 > t.ink.x0 + m && b.x1 < t.ink.x1 - m));
      if (hEdge || vEdge) {
        if (by) *by = b;
        return true;
      }
      continue;
    }
    if (holdsInk(b) && !after) continue;  // the text's own ground
    const float ow = std::min(b.x1, t.ink.x1) - std::max(b.x0, t.ink.x0), oh = std::min(b.y1, t.ink.y1) - std::max(b.y0, t.ink.y0);
    // covered: painted over the ink (after it), or the words run across a box's edge (a field
    // under the end of its label); crowded: a box beside the words closer than 3 px
    // (a box drawn before the words counts only when they run across its side: a field under the end of a
    // label; words a little taller than their row spill over a row line, which reads fine)
    const bool besideIt = b.y0 <= t.ink.y0 + 1.0f && b.y1 >= t.ink.y1 - 1.0f;
    const bool covered = ow >= 2.0f && oh >= 1.0f && (after || besideIt);
    const bool crowded = !covered && oh >= 0.5f * inkH && ((b.x0 >= t.ink.x1 - 2.0f && b.x0 - t.ink.x1 < 3.0f) || (b.x1 <= t.ink.x0 + 2.0f && t.ink.x0 - b.x1 < 3.0f));
    if (covered || crowded) {
      if (by) *by = b;
      if (crowdedOnly) *crowdedOnly = !covered;
      return true;
    }
  }
  return false;
}

void collectText(ImGuiWindow* root) {
  if (!active) return;
  std::vector<align::Text> t = textRuns(root);
  cur.scene.texts.insert(cur.scene.texts.end(), t.begin(), t.end());
}

align::Scene sceneOf(const Report& r) {
  align::Scene s;
  for (size_t i = 0; i < r.frames.size(); ++i) s.frames.push_back(align::Frame{B(r.frames[i]), r.frameWhat[i]});
  for (size_t i = 0; i < r.controls.size(); ++i) {
    if (r.controlWhat[i] == "pill" || r.controlWhat[i] == "header") s.captions.push_back(B(r.controls[i]));
    if (textHolder(r.controlWhat[i])) continue;
    align::Ctl c;
    c.r = B(r.controls[i]);
    c.clip = i < r.controlClip.size() ? B(r.controlClip[i]) : align::Box{};
    c.kind = i < r.controlKind.size() ? r.controlKind[i] : uint8_t{align::kOther};
    c.what = r.controlWhat[i];
    s.ctls.push_back(c);
  }
  return s;
}

namespace {
bool binding = false;
Bindings bind;
void onRead(ParamId pid) { ++bind.reads[pid.packed()]; }
}  // namespace

void bindBegin() {
  bind = Bindings{};
  binding = true;
  setParamReadHook(&onRead);
}

void bindTouch(const ParamId& pid) {
  if (binding) ++bind.reads[pid.packed()];
  typein::touch(pid);  // K-311: the parameters each control asks for (one branch when off)
}

void stateRead(int k) {
  if (binding) ++bind.stateReads[k];
}

namespace {
// K-476 M0 (R15): GRIDLINE_DEV_MODCOVER=<file>: every bound control and modulation overlay of the whole
// app, all run long (not only the editors the binding audit opens), written at exit.
struct Cover {
  int controls = 0, overlays = 0;
  std::string where;  // the first window it was drawn in
};
const char* modCoverPath() {
  static const char* p = std::getenv("GRIDLINE_DEV_MODCOVER");
  return p && *p ? p : nullptr;
}
std::unordered_map<uint64_t, Cover>& cover() {
  static std::unordered_map<uint64_t, Cover> m;
  return m;
}
Cover& coverOf(ParamId pid) {
  Cover& c = cover()[pid.packed()];
  if (c.where.empty())
    if (const ImGuiWindow* w = ImGui::GetCurrentContext() ? ImGui::GetCurrentWindowRead() : nullptr) c.where = w->Name;
  return c;
}
}  // namespace

void bindControl(ParamId pid) {
  if (binding) ++bind.controls[pid.packed()];
  if (modCoverPath()) ++coverOf(pid).controls;
}

void bindOverlay(ParamId pid) {
  if (binding) ++bind.overlays[pid.packed()];
  if (modCoverPath()) ++coverOf(pid).overlays;
}

void modCoverWrite(const Song& song) {
  const char* path = modCoverPath();
  if (!path) return;
  FILE* f = std::fopen(path, "wb");
  if (!f) return;
  std::fprintf(f, "owner\tindex\tparam\tcontrols\toverlays\twindow\n");
  std::vector<std::pair<uint64_t, Cover>> rows(cover().begin(), cover().end());
  std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  for (const auto& [key, c] : rows) {
    const ParamId pid = ParamId::unpack(key);
    std::string name = paramDisplayName(song, pid), where = c.where;
    for (std::string* t : {&name, &where})
      for (char& ch : *t)
        if (ch == '\t' || ch == '\n') ch = ' ';
    std::fprintf(f, "%llu\t%u\t%s\t%d\t%d\t%s\n", static_cast<unsigned long long>(pid.owner), pid.index, name.c_str(), c.controls, c.overlays,
                 where.c_str());
  }
  std::fclose(f);
}

Bindings bindEnd() {
  setParamReadHook(nullptr);
  binding = false;
  Bindings b = std::move(bind);
  bind = Bindings{};
  return b;
}

}  // namespace gl::audit
