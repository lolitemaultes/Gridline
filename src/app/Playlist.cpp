// Gridline — playlist: pattern, audio and automation clips arranged on tracks
// (song mode), song markers in the ruler.
#include "ButtonFace.h"
#include "../core/ClampSafe.h"  // K-475 A5: the keyboard cell (Q-16)
#include "ClipLockUi.h"
#include "A11yTree.h"  // K-475 A6
#include <algorithm>
#include <array>
#include <filesystem>
#include <cmath>
#include <cctype>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include "HelpCard.h"
#include "A11yKeys.h"  // K-475 A5
#include "../core/A11yGrid.h"
#include "GsfLive.h"
#include "LoopNotch.h"
#include "CollabUi.h"
#include "CollabChatUi.h"
#include "CursorAnchor.h"
#include "TrackpadGestureUi.h"
#include "../core/I18n.h"
#include "Keys.h"
#include "ExportUi.h"
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"  // GetActiveID (K-112: the audio clip name field)
#include "../core/Arrangements.h"
#include "../core/Automation.h"
#include "../core/MarkerChips.h"
#include "../core/ClipGain.h"
#include "../core/ClipMultiEdit.h"
#include "../core/ClipRate.h"
#include "ClipHeaderHit.h"
#include "ClipEditor.h"
#include "../core/ClipWindow.h"
#include "LayoutStyleUi.h"
#include "ClipMultiUi.h"
#include "ClipRenderUi.h"
#include "../core/Fades.h"
#include "../core/ClipPlayback.h"
#include "../core/TrackIconSet.h"
#include "../core/TrackModel.h"
#include "../core/TrackModes.h"
#include "../core/TrackOrder.h"
#include "../core/MenuOps.h"
#include "../core/MenuOpsExtra.h"
#include "../core/MenuParity.h"
#include "../core/Params.h"
#include "../core/PluginInfo.h"
#include "../core/PluginParams.h"
#include "../core/SmoothSnap.h"
#include "../engine/ClipGestures.h"
#include "../engine/ClipOps.h"
#include "../engine/ClipSource.h"
#include "../engine/PlaylistTools.h"
#include "../engine/Sample.h"
#include "FreezeUi.h"
#include "MixerMeters.h"
#include "App.h"
#include "ScrollBarUi.h"
#include "SnapMenu.h"
#include "StageView.h"
#include "SmoothScrollUi.h"
#include "../core/Grouping.h"
#include "J31Ui.h"
#include "DragOut.h"
#include "ExternalDragUi.h"
#include "ClipGridView.h"
#include "TransportShared.h"
#include "LiveTakes.h"
#include "PlaylistWarp.h"
#include "PixelGrid.h"
#include "../core/NoteTools.h"
#include "AudioRecordUi.h"
#include "AutomationEditor.h"
#include "../packs/PacksUi.h"
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "TrackMemo.h"
#include "Theme.h"
#include "TrackerPages.h"
#include "Widgets.h"
#include "Windows.h"
#include "BrowserUi.h"
#include "TrackIcons.h"
#include "TrackModeUi.h"
#include "ChopUi.h"
#include "ContextMenus.h"
#include "../engine/Chop.h"
#include "../engine/TakeLanes.h"
#include "../engine/Dsp.h"
#include "../core/ClipLoop.h"
#include "../core/ClipSources.h"
#include "../core/PatternAutoOps.h"
#include "../core/PatternAutomation.h"
#include "PatternAutoUi.h"
#include "RecordRowsUi.h"
#include "CompVersionsUi.h"
#include "MeterUi.h"
#include "HarmonyUi.h"
#include "../core/Meter.h"
#include "../core/TrackPlus.h"
#include "TrackPlusUi.h"
#include "DragLog.h"
#include "../packs/scribe/scribe_ui.h"
#include "NoteRefs.h"
#include "../core/ClampSafe.h"
#include "../core/KeyCaps.h"

namespace gl {

using theme::pal;

namespace {
// A clip's title face: bold, as Studio's (c080-clips-arr: Clips' arrangement too; it was regular there).
ImFont* clipTitleFont(App& a) {
  ImFont* f = a.fontBold;
  return f ? f : ImGui::GetFont();
}
}  // namespace

namespace {

// K-24: the vertical zoom: the base track height's range, one Alt+wheel
// notch's factor, and the scroller thumbs' shortest lengths (their ends are
// zoom handles).
constexpr float kTrackHMin = 24.0f, kTrackHMax = 120.0f;
constexpr double kRowZoomStep = 1.1;
constexpr float kThumbMinV = 18.0f, kThumbMinH = 24.0f;

struct ClipGesture {
  enum Kind { None, Move, Resize, Trim, Select, Paint, Erase, Scrub, TimeSel, AutoPoint, AutoTension, Mute, Slip, Play, Zoom, SliceLine, MarkerDrag, Warp, Marquee } kind = None;
  Tick insertMarker = -1;  // N47-08: Clips: a click in a clip's body put the insert marker here
  bool bodyPress = false;   // hunt-clips-1119: Clips: a Move pressed on a clip's body (a click alone: the insert marker)
  bool altTime = false;     // hunt-clips-1119: Clips: a time selection Alt+dragged in a clip's body (Alt does not free the snap)
  // J-85: a marker dragged in the ruler (moved on release; a click jumps to it),
  // and a right-click in the ruler that did not drag (opens the ruler menu).
  int marker = -1;
  Tick markerTo = 0;
  bool rulerMenu = false;
  // R02-12: the Tracks layout's cycle area in the ruler: -1 none, 0 a new one dragged out, 1 the
  // area moved, 2 / 3 its left / right edge dragged. cycleA / cycleB: the area at the start.
  int cycleMode = -1;
  Tick cycleA = 0, cycleB = 0;
  int muteTo = -1;     // mute tool: state given to every touched clip
  bool soloHeld = false;  // R05-17: the Solo tool: the track's strip soloed while held (its group is dropped on release)
  Tick slipBase = 0;   // slip tool: the clip's offset at the start
  // Paint: clips of `paintSrc` laid back to back from `paintAnchor`.
  Tick paintAnchor = 0, paintLen = 0;
  ClipKind paintKind = ClipKind::Pattern;
  ObjectId paintId = kNoId;
  ImVec2 start;
  // K-520: a selection rectangle's fixed corner in the song (fractional tick, px down the tracks from
  // their top): it stays on the same spot while the view scrolls under a drag past an edge.
  double selTick = 0;
  float selY = 0;
  Tick startTick = 0;
  int startTrack = 0;
  std::vector<Clip> base;
  ObjectId anchor = kNoId;
  uint64_t key = 0;
  bool moved = false;
  Tick lastScrub = -1;  // last position sent while scrubbing (only send changes)
  // Automation point editing.
  ObjectId autoId = kNoId;
  int point = -1;
  float baseTension = 0;
  bool grouped = false;
  // Q-3: the selection before the gesture (a cancelled drag restores it);
  // cancelled: the drag was cancelled, the button is still held.
  std::set<ObjectId> selBefore;
  bool cancelled = false;
  bool copyPending = false;  // Q-3: Shift+drag — copies are made when the pointer first moves
  bool placed = false;       // the click just placed this clip: it follows the pointer at once
  bool copied = false;       // the dragged clips are copies
  bool loopZone = false;     // PL-1118: Smooth: the press was on the loop zone of a region's right edge
  bool autoLoops = false;    // K-114: the loop drag gave automation curves a loop length
  std::vector<ObjectId> autoLooped;  // K-140: those curves (back at the cut point, they lose it again)
  bool unique = false;       // Q-3: the copies were made unique (Shift+V)
  pltools::EraseSweep sweep;  // J-79: delete sweep: only the topmost clip at each point
};
ClipGesture cg;
Tick rulerMenuAt = 0;

// K-114: the key that makes an edge drag loop the clip (Ctrl; Cmd on macOS,
// where Ctrl+click is the right-click).
#ifdef __APPLE__
const char* const kLoopKey = "Cmd";
#else
const char* const kLoopKey = "Ctrl";
#endif

// K-140: during a loop-key edge drag the edge's cut point (where it was when the
// drag started) is a snap target: within a few pixels of the pointer, or nearer
// than the grid line it would snap to, the edge lands exactly on it (the clip is
// then exactly as it was).
Tick snapToCutPoint(Tick pointer, Tick snapped, Tick cut, float pxPerTick) {
  const Tick far = std::llabs(pointer - cut);
  const float magnet = std::max(6.0f, ImGui::GetFontSize() * 0.6f);
  if (static_cast<float>(far) * pxPerTick <= magnet || far <= std::llabs(pointer - snapped)) return cut;
  return snapped;
}

// K-140: whether a loop-key drag of a clip's right (or left) edge loops it: its
// content is there (a pattern, audio that has loaded, a curve with points), and
// a left edge can move out (the clip loops already, or does not start the song).
bool edgeCanLoop(const Song& s, const Clip& c, bool right, const TempoMap& tm) {
  if (c.kind == ClipKind::Pattern && !s.pattern(c.pattern)) return false;
  if (c.kind == ClipKind::Automation) {
    const AutomationClip* ac = s.automation(c.source);
    if (!ac || ac->points.empty()) return false;
  }
  if (c.kind == ClipKind::Audio) {
    const Channel* ch = s.channel(c.source);
    if (!ch || !sampleCache().request(ch->plugin.data) || audioClipNaturalLength(s, c) <= 0) return false;
    if (c.loop && audioLoopLength(s, c, tm) <= 0) return false;
  }
  return right || c.loop || c.start > 0;
}
// K-140: during a loop-key edge drag, whether the anchor clip loops now: it did
// already, or its edge is out past the cut point. Before the pointer moves, as
// over the edge.
bool edgeDragLoops(const Song& s, const std::vector<Clip>& base, ObjectId anchor, bool right, bool moved, const TempoMap& tm) {
  const Clip* b = nullptr;
  for (const Clip& c : base)
    if (c.id == anchor) b = &c;
  const Clip* now = s.clip(anchor);
  if (!b || !now) return false;
  if (!moved) return edgeCanLoop(s, *b, right, tm);
  if (!now->loop) return false;
  if (b->loop) return true;
  return right ? now->start + s.clipLength(*now) > b->start + s.clipLength(*b) : now->start < b->start;
}
// K-140: the loop badge at the pointer: a round accent tag below and right of
// the pointer, clear of the resize cursor's arrows, with the loop arrows large
// enough to read (they blurred into a ring at 8 px). Whole-pixel geometry at
// every UI scale; the accent fill reads on the dark and the light grid alike.
ImVec2 drawLoopBadge(ImDrawList* fg, ImVec2 m, const theme::Palette& P) {
  const float fs = ImGui::GetFontSize();
  const float R = std::round(std::max(9.0f, fs * 0.72f));  // badge radius (10 px at the default size)
  const ImVec2 at(std::round(m.x + fs * 0.85f + R), std::round(m.y + fs * 0.6f + R));  // on a pixel corner: the glyph box lands on whole pixels
  fg->AddCircleFilled(ImVec2(at.x, at.y + 1.0f), R + 1.0f, IM_COL32(0, 0, 0, P.dark ? 90 : 50), 40);  // soft drop shadow
  fg->AddCircleFilled(at, R, P.hot, 40);
  fg->AddCircle(at, R - 0.5f, theme::withAlpha(theme::contrastText(P.hot), 0.25f), 40, 1.0f);
  ui::drawIconGlyph(fg, ui::Icon::LoopArrows, at, std::round(R * 0.7f), 1.5f, theme::contrastText(P.hot));
  return at;
}

// K-114: the clips an edge drag works from this frame: as they were when it
// started, or with the loop key held, the selected ones looping (automation
// curves without a loop length get one, once per drag, in its undo step).
// K-140: `loop` is false while the edge is at or inside its cut point (where the
// drag started): the clips are plain there, as they were, with no loop length
// left on their curves.
std::vector<Clip> loopDragBase(App& a, const std::vector<Clip>& base, const std::set<ObjectId>& sel, bool loop, const TempoMap& tm) {
  if (!loop) {
    if (cg.autoLoops && !cg.autoLooped.empty())
      a.doc.editSong("loop automation", [&](Song& x) {
        for (ObjectId id : cg.autoLooped)
          if (AutomationClip* ac = x.automation(id)) ac->loop = 0;
      });
    cg.autoLoops = false;
    cg.autoLooped.clear();
    return base;
  }
  if (!cg.autoLoops) {
    cg.autoLoops = true;
    std::vector<ObjectId> before;
    for (const AutomationClip& ac : a.doc.song().automations)
      if (ac.loop <= 0) before.push_back(ac.id);
    bool need = false;
    for (const Clip& c : base)
      if (sel.count(c.id) && c.kind == ClipKind::Automation)
        if (const AutomationClip* ac = a.doc.song().automation(c.source); ac && ac->loop <= 0) need = true;
    if (need) a.doc.editSong("loop automation", [&](Song& x) { prepareAutomationLoops(x, base, sel); });
    for (ObjectId id : before)
      if (const AutomationClip* ac = a.doc.song().automation(id); ac && ac->loop > 0) cg.autoLooped.push_back(id);
  }
  std::vector<Clip> out = base;
  const Song& s = a.doc.song();
  for (Clip& c : out)
    if (sel.count(c.id)) c = withClipLoop(s, tm, c, true);
  return out;
}

// K-114: the status bar while the right edge is dragged.
std::string resizeHint(const Song& s, const std::vector<Clip>& from, const std::vector<Clip>& after, ObjectId anchor, Tick d, bool loopKey) {
  const Clip* f = nullptr;
  const Clip* t = nullptr;
  for (const Clip& c : from)
    if (c.id == anchor) f = &c;
  for (const Clip& c : after)
    if (c.id == anchor) t = &c;
  if (!f || !t) return {};
  if (loopKey && !f->loop && d <= 0)  // K-140: at or inside the cut point the clip is plain
    return d == 0 ? std::string(i18n::tr("At the cut point: the clip is as it was, it does not loop (drag further out to loop it)"))
                  : std::string(i18n::tr("Shorter than the cut point: the clip does not loop (drag past it to loop)"));
  if (loopKey && !f->loop) return i18n::tr("Looping from the cut point: the part the clip showed repeats as far as you drag  (back to the cut point: no loop)");
  if (loopKey) return keycaps::fill(i18n::N_("Looping: the content repeats as far as you drag  (release %s to extend instead)"), {kLoopKey});
  if (f->loop && !t->loop) return i18n::tr("Back to its own length: the clip stops looping (drag further out to keep the loop)");
  if (f->loop) return i18n::tr("The clip loops: dragging adds or removes repeats (back to its own length, it stops looping)");
  if (t->kind == ClipKind::Audio && d > 0 && s.clipLength(*t) < s.clipLength(*f) + d)
    return keycaps::fill(i18n::N_("The audio ends here: hold %s to loop it"), {kLoopKey});
  return keycaps::fill(i18n::N_("Extending  (hold %s to loop instead)"), {kLoopKey});
}

// K-114: the status bar over a clip's edge (Draw tool).
std::string loopEdgeHint(const Clip& c, bool right, bool loopKey, bool stretch) {
  if (!right)
    return loopKey ? std::string(i18n::tr("(drag out: loop the part the clip shows, the edge sets where the loop starts · back to the cut point: no loop)"))
                   : keycaps::fill(i18n::N_("(drag: trim the start · %s+drag: loop the clip and set where its loop starts)"), {kLoopKey});
  if (loopKey) return keycaps::fill(i18n::N_("(drag out: loop the part the clip shows as far as you drag · back to the cut point: no loop · release %s to extend instead)"), {kLoopKey});
  if (c.loop) return std::string(i18n::tr("(drag: more or fewer repeats, the clip loops · back to its own length, it stops looping)"));
  const char* plain = c.kind == ClipKind::Audio ? (stretch ? i18n::N_("(drag: stretch the audio · %s+drag: loop instead)") : i18n::N_("(drag: extend, up to the end of the audio · %s+drag: loop instead)"))
                      : c.kind == ClipKind::Automation ? i18n::N_("(drag: extend, the last value holds · %s+drag: loop instead)")
                                                       : i18n::N_("(drag: extend, empty past the pattern's end · %s+drag: loop instead)");
  return keycaps::fill(plain, {kLoopKey});
}  // J-85: position of the ruler menu (snapped)
uint64_t clipGestureCounter = 1;

// J-37: smooth snapping. Drawn geometry of clips under a snapped drag:
// start tick, end tick, track (fractional while gliding between rows) and
// content position (offset in ticks; audio clips: source start in seconds).
// The document keeps the exact snapped values; only the drawing eases.
smooth::Tracker<4> clipAnim;
// PL-13: the slice tool's cut line(s) glide between grid lines the same way
// (key 1: the hover / start line, key 2: the far end of a region cut).
smooth::Tracker<1> sliceAnim;
smooth::Tracker<4>::Vec clipAnimValues(const Clip& c, Tick len) {
  return {static_cast<double>(c.start), static_cast<double>(c.start + len), static_cast<double>(c.track),
          c.kind == ClipKind::Audio && !c.loop ? c.audioStart : static_cast<double>(c.offset)};  // (K-114: a loop's start glides)
}
// J-79: stretch mode resizes audio clips by time-stretching them with the
// pitch kept: channels of the dragged audio clips that resample (pitch
// follows speed) switch to their pitch-keeping stretch (part of the drag's
// undo step).
void keepPitchWhenStretching(App& a, const std::vector<Clip>& base, const std::set<ObjectId>& sel) {
  const std::set<ObjectId> chans = pltools::resamplingChannels(a.doc.song(), base, sel);
  if (chans.empty()) return;
  a.doc.editSong("stretch keeps the pitch", [&](Song& x) { pltools::keepPitch(x, chans); });
  a.setHint(i18n::tr("Stretching keeps the pitch: the clip's channel now time-stretches"));
}

// J-79: the audio clip editing toggles are global settings (FL keeps its
// toolbar switches between projects): loaded once, written when any path
// (corner cells, shortcuts, menus) changes them.
void syncEditToggles(App& a) {
  static bool loaded = false;
  static bool last[4] = {false, true, false, false};
  PlaylistState& st = a.playlist;
  static const char* const kKeys[4] = {"playlist.stretchResize", "playlist.showFades", "playlist.zeroCross", "playlist.sliceSnapTransients"};
  bool* vals[4] = {&st.stretchResize, &st.showFades, &st.zeroCross, &st.sliceSnapTransients};
  for (int i = 0; i < 4; ++i) {
    if (!loaded) *vals[i] = a.settings.getBool(kKeys[i]);
    else if (*vals[i] != last[i]) a.settings.set(kKeys[i], *vals[i]);
    last[i] = *vals[i];
  }
  // J-173: what pattern clips show (notes and automation / notes / automation)
  static int lastPreview = 0;
  if (!loaded) st.patternPreview = std::clamp(static_cast<int>(a.settings.getNumber("playlist.patternPreview")), 0, 2);
  else if (st.patternPreview != lastPreview) a.settings.set("playlist.patternPreview", st.patternPreview);
  lastPreview = st.patternPreview;
  loaded = true;
}

bool gestureAnimates(ClipGesture::Kind k) {
  return k == ClipGesture::Move || k == ClipGesture::Resize || k == ClipGesture::Trim || k == ClipGesture::Slip || k == ClipGesture::Paint;
}

// J-118: an audio clip's fades along x as drawn (each fade's span in screen
// px, the curve of fadePath below).
struct FadeGeom {
  float inXa = 0, inXb = 0, outXa = 0, outXb = 0;
  EdgeFade in, out;
  // Level (0..1) at x from the edges that crossfade with another clip (other
  // edges and the rest of the clip: 1), the curve the clip plays.
  float xfGain(float x) const {
    double g = 1.0;
    if (in.crossfade && in.len > 0 && inXb - inXa > 0.5f && x < inXb)
      g *= fadeGain(std::clamp(static_cast<double>((x - inXa) / (inXb - inXa)), 0.0, 1.0), in.shape, in.tension);
    if (out.crossfade && out.len > 0 && outXb - outXa > 0.5f && x > outXa)
      g *= fadeGain(std::clamp(static_cast<double>((outXb - x) / (outXb - outXa)), 0.0, 1.0), out.shape, out.tension);
    return static_cast<float>(std::clamp(g, 0.0, 1.0));
  }
};

// Clip rectangles drawn this frame, in drawing (stacking) order (J-37 / J-38).
struct DrawnClip {
  int track = 0;
  float x0 = 0, x1 = 0, y0 = 0, y1 = 0, body = 0;  // body: top of the body (below the title bar)
  size_t ci = 0;                                  // playlist index
  ImU32 rim = 0;
  bool sel = false;
  // J-118: what a crossfade partner lying on this clip needs to redraw its
  // part of the overlap (the clip as drawn, its colours and fades).
  Clip clip;
  float clipX0 = 0;  // x of the clip start (waveform origin)
  ImU32 bodyCol = 0, headCol = 0, ink = 0;
  FadeGeom fade;
  bool audio = false, glide = false;
  int xfBelow = -1;  // index (drawn list) of the clip this one crossfades on, blended (-1: none)
  // K-26: what a clip lying on this one needs to show it through its body
  // (its length and pattern loop as drawn).
  Tick len = 0, loop = 0, loopFrom = 0;  // (K-140: a cut clip's own loop starts at loopFrom)
};

// Notes (pitch-scaled) from every channel, then steps as ticks at the bottom,
// drawn pass by pass: the clip shows pattern ticks [offset, offset + clipLen),
// and a looping pattern (loop > 0, Q-1) repeats them. Returns the content end
// (clip ticks) of a pattern that does not loop and ends inside the clip, else -1.
Tick drawClipPreview(ImDrawList* dl, const Song& s, const Pattern& p, ImVec2 a, ImVec2 b, Tick clipLen, Tick offset, Tick loop, Tick loopFrom,
                     ImU32 col, float visX0, float visX1, bool notes = true) {
  const Tick patLen = std::max<Tick>(1, s.patternContentLength(p));
  const float w = b.x - a.x;
  if (w < 6 || clipLen <= 0) return -1;
  int lo = 127, hi = 0;
  for (const auto& [ch, ns] : p.notes)
    for (const auto& n : ns) lo = std::min(lo, n.pitch), hi = std::max(hi, n.pitch);
  const float h = b.y - a.y;
  const float span = static_cast<float>(std::max(hi - lo, 8));
  auto xAt = [&](Tick t) { return a.x + w * static_cast<float>(t) / static_cast<float>(clipLen); };  // clip ticks
  const Tick stepT = s.ticksPerStep(p);
  for (const ClipPass& ps : loopPasses(offset, clipLen, loop, loopFrom)) {
    if (!notes) break;  // J-173: automation only (the content end still counts)
    if (xAt(ps.at) > visX1) break;                                          // later passes start right of the view
    if (xAt(ps.at + ps.len) < visX0) continue;                              // this one ends left of it
    const Tick c0 = ps.content, c1 = ps.content + ps.len;                   // content shown by the pass
    auto xc = [&](Tick t) { return xAt(ps.at + (t - c0)); };
    for (const auto& [ch, ns] : p.notes)
      for (const auto& n : ns) {
        if (n.start >= c1 || n.start + n.length <= c0) continue;
        const float x0 = xc(std::max(n.start, c0)), x1 = xc(std::min(c1, n.start + n.length));
        if (std::max(x0 + 1.5f, x1) < visX0 || x0 > visX1) continue;  // outside the view
        const float y = a.y + 2 + (h - 6) * (1.0f - (n.pitch - lo) / span);
        dl->AddRectFilled(ImVec2(x0, y), ImVec2(std::max(x0 + 1.5f, x1), y + 2), col);
      }
    if (stepT > 0) {
      int rowIdx = 0;
      for (const auto& [ch, row] : p.steps) {
        for (size_t k = 0; k < row.size(); ++k) {
          if (!row[k]) continue;
          const Tick t = static_cast<Tick>(k) * stepT;
          if (t >= c1) break;
          if (t < c0) continue;
          const float x = xc(t);
          if (x > visX1) break;
          if (x + 2 < visX0) continue;
          const float y = b.y - 3 - (rowIdx % 4) * 3.0f;
          dl->AddRectFilled(ImVec2(x, y - 2), ImVec2(x + 2, y), col);
        }
        ++rowIdx;
      }
    }
  }
  if (loop <= 0 && offset + clipLen > patLen) return std::max<Tick>(0, patLen - offset);
  return -1;
}

// J-173: the automation clips a pattern holds, drawn over its playlist clip's
// body as they play there (the clip's passes: offset, trim, loop repeats),
// one value per pixel column. Values are in the clip's own range (0..1 of its
// height), like playlist automation clips. `mouse` / `hitR`: the curve passing
// nearest the pointer within hitR px is returned in `hit` (-1: none); `sample`
// gets a point on each drawn curve (dev geometry).
struct PatCurveHit {
  int hit = -1;
  std::vector<std::pair<int, ImVec2>> sample;  // (clip index, point on its curve)
};
// K-112c (Live): a clip's content drawn dark on its full-colour body.

ImU32 patternCurveColor(const AutomationClip& c, size_t k, ImU32 body) {
  return theme::mix(theme::rgb(patautoui::curveRgb(c, k)), theme::contrastText(body), 0.22f);
}
void drawPatternCurves(ImDrawList* dl, const Pattern& p, ImVec2 a, ImVec2 b, Tick clipLen, Tick offset, Tick loop, Tick loopFrom, ImU32 body, float visX0,
                       float visX1, ImVec2 mouse, bool mouseIn, float hitR, PatCurveHit* out) {
  const float w = b.x - a.x, h = b.y - a.y;
  if (p.automation.empty() || w < 4 || h < 4 || clipLen <= 0) return;
  const std::vector<ClipPass> passes = loopPasses(offset, clipLen, loop, loopFrom);
  const float x0 = std::floor(std::max(a.x, visX0)), x1 = std::min(b.x, visX1);
  if (x1 <= x0 || passes.empty()) return;
  const float sx = std::round((x0 + x1) * 0.5f);
  const ImU32 shadow = IM_COL32(0, 0, 0, 90);
  float best = hitR;
  static std::vector<ImVec2> pts;
  for (size_t k = 0; k < p.automation.size(); ++k) {
    const AutomationClip& ac = p.automation[k];
    if (ac.points.empty() || ac.owner == kNoId) continue;
    const ImU32 col = patternCurveColor(ac, k, body);
    size_t pi = 0;
    pts.clear();
    auto flush = [&]() {
      if (pts.size() >= 2) {
        dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), shadow, ImDrawFlags_None, 3.0f);
        dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), col, ImDrawFlags_None, 1.5f);
      }
      pts.clear();
    };
    for (float x = x0; x <= x1; x += 1.0f) {
      const double t = static_cast<double>(x - a.x) / static_cast<double>(w) * static_cast<double>(clipLen);  // clip ticks
      size_t q = pi;
      while (q + 1 < passes.size() && t >= static_cast<double>(passes[q + 1].at)) ++q;
      if (q != pi) {  // a new pass: the curve restarts (a loop point)
        flush();
        pi = q;
      }
      const ClipPass& ps = passes[pi];
      const double content = static_cast<double>(ps.content) + (t - static_cast<double>(ps.at));
      const double v = std::clamp(automationValue(ac, content), 0.0, 1.0);
      const float y = b.y - 1.0f - static_cast<float>(v) * (h - 2.0f);
      pts.emplace_back(x + 0.5f, y);
      if (out && mouseIn && std::fabs(mouse.x - (x + 0.5f)) <= 0.5f && std::fabs(mouse.y - y) < best) best = std::fabs(mouse.y - y), out->hit = static_cast<int>(k);
      if (out && x == sx) out->sample.push_back({static_cast<int>(k), ImVec2(x + 0.5f, y)});
    }
    flush();
  }
}

// ---- audio clip waveforms: min/max per block of frames, cached per sample ----
// (J-217: LiveTakes.h samplePeaks: a PeakSummary per sample; a take just
// recorded keeps the summary it was drawn with while recording.)

// Source seconds an audio clip plays at song tick t (display approximation of
// the engine's mapping: resample / stretch / tempo sync).
// The mapping's per-clip constants are computed once (the waveform evaluates
// it for every pixel column).
struct AudioMap {
  const TempoMap& tm;
  double audioStart = 0, start = 0, startSec = 0, syncScale = 0, speed = 1;
  bool sync = false;
  AudioMap(const Song& s, const Channel& ch, const Clip& c, const TempoMap& map, double from) : tm(map) {
    const ClipRate r = clipRate(ch, c);  // J-164: the engine's mapping (pitch never moves the waveform)
    audioStart = from;  // K-85: where its audio starts (inside the channel's start / end handles)
    start = static_cast<double>(c.start);
    sync = c.syncBpm > 0;
    if (sync) {
      syncScale = 60.0 / (c.syncBpm * s.ppq) / r.timeFactor;
      return;
    }
    speed = r.speed;
    startSec = tm.secondsAt(start);
  }
  // K-85: through the clip's warp markers (ClipSource.h clipWarp; empty: none).
  std::vector<WarpPoint> warp;
  double warpBase = 0;
  void setWarp(std::vector<WarpPoint> w) {
    warp = std::move(w);
    warpBase = warp.empty() ? 0.0 : warpTimeAt(warp, audioStart);
  }
  double at(double t) const {
    const double p = sync ? (t - start) * syncScale : (tm.secondsAt(t) - startSec) * speed;
    return warp.empty() ? audioStart + p : warpSourceAt(warp, warpBase + p);
  }
};

// Dev checks (the clip editor's "clipeditor geom"): the pixel columns the waveform drew, as runs
// [x0, x1), while recording is on.
namespace {
bool gWaveRunsOn = false;
std::vector<std::pair<float, float>> gWaveRuns;
void noteWaveColumn(float x) {
  if (!gWaveRunsOn) return;
  if (!gWaveRuns.empty() && std::fabs(gWaveRuns.back().second - x) < 0.5f) gWaveRuns.back().second = x + 1.0f;
  else gWaveRuns.emplace_back(x, x + 1.0f);
}
// The clip window's waveform drawn taller than the playlist's (its sample's peak fills the height):
// the scale the next waveforms are drawn at (1: the playlist's own).
float gWaveScale = 1.0f;
}  // namespace

// J-118: with `xf`, each column's opacity follows the clip's crossfade level
// there (a waveform fading out under, or into, its crossfade partner).
// J-217: drawn from a summary of `frames` frames at `rate` (a decoded sample,
// a committed take whose file is still decoding, or a take still recording).
void drawWaveformFrom(ImDrawList* dl, const Song& s, const Channel& ch, const Clip& c, const TempoMap& tm, ImVec2 a, ImVec2 b, float clipX0,
                      float pxPerTick, float visX0, float visX1, ImU32 col, const FadeGeom* xf, const PeakSummary& pk, size_t frames, double rate,
                      const ClipSource* src) {
  if (frames < 2 || pk.bins() == 0 || rate <= 0) return;
  theme::devNote("wave", col);  // K-177 dev: the waveform colour (from the theme's clip ink)
  const bool rev = clipPlaysReversed(ch, c);
  const double seconds = static_cast<double>(frames) / rate;
  // K-85: the window inside the channel's start / end handles (the sound its sample page makes).
  double srcStart = std::max(0.0, c.audioStart), srcEnd = c.audioEnd > c.audioStart ? std::min(c.audioEnd, seconds) : seconds;
  if (src && !clipWindow(*src, rev, c, srcStart, srcEnd)) return;
  const float mid = (a.y + b.y) * 0.5f, half = (b.y - a.y) * 0.5f;
  const float x0 = std::max(a.x, visX0), x1 = std::min(b.x, visX1);
  AudioMap map(s, ch, c, tm, srcStart);
  if (src) map.setWarp(clipWarp(*src, rev, c));
  const double bin = static_cast<double>(pk.binFrames());
  for (float x = std::floor(x0); x < x1; x += 1.0f) {
    double t0 = static_cast<double>(c.start) + (x - clipX0) / pxPerTick, t1 = t0 + 1.0 / pxPerTick;
    double s0 = map.at(t0), s1 = map.at(t1);
    if (s0 >= srcEnd) break;
    s1 = std::min(s1, srcEnd);
    double f0 = s0 * rate, f1 = s1 * rate;
    if (rev) {
      double last = static_cast<double>(frames);
      std::swap(f0, f1);
      f0 = last - f0, f1 = last - f1;
    }
    long b0 = static_cast<long>(std::floor(std::min(f0, f1) / bin)), b1 = static_cast<long>(std::ceil(std::max(f0, f1) / bin));
    b0 = gl::clampSafe<long>(b0, 0, static_cast<long>(pk.bins()) - 1);
    b1 = gl::clampSafe<long>(std::max(b1, b0 + 1), 1, static_cast<long>(pk.bins()));
    float lo = 0, hi = 0;
    pk.range(static_cast<size_t>(b0), static_cast<size_t>(b1), lo, hi);
    const float g = c.gain * gWaveScale;  // J-79: the waveform follows the clip's gain (louder clips draw taller, clipped at the body)
    const ImU32 cc = xf ? theme::withAlpha(col, 0.1f + 0.9f * xf->xfGain(x + 0.5f)) : col;
    noteWaveColumn(x);
    dl->AddLine(ImVec2(x + 0.5f, mid - std::clamp(hi * g, -1.f, 1.f) * half), ImVec2(x + 0.5f, mid - std::clamp(lo * g, -1.f, 1.f) * half + 1), cc);
  }
}

void drawWaveform(ImDrawList* dl, const Song& s, const Channel& ch, const Clip& c, const TempoMap& tm, ImVec2 a, ImVec2 b, float clipX0,
                  float pxPerTick, float visX0, float visX1, ImU32 col, const FadeGeom* xf = nullptr) {
  // J-30: never waits for a decode (drawn once ready). K-85: the sound the channel's sample page makes.
  // K-84: with the clip's Scribe take (its note edits) once that is rendered.
  const ClipSource src = clipSourceIfReady(ch, c);
  const SamplePtr& smp = src.sample;
  if (smp && smp->frames() >= 2) {
    drawWaveformFrom(dl, s, ch, c, tm, a, b, clipX0, pxPerTick, visX0, visX1, col, xf, livetake::samplePeaks(smp), smp->frames(), smp->sampleRate,
                     &src);
  } else if (!smp) {
    // J-217: a take just recorded draws from its live summary until its file has decoded.
    if (const livetake::Handoff* h = livetake::pending(ch.plugin.data))
      drawWaveformFrom(dl, s, ch, c, tm, a, b, clipX0, pxPerTick, visX0, visX1, col, xf, h->peaks, static_cast<size_t>(h->frames), h->sampleRate,
                       nullptr);
  }
}

// K-114: an audio clip's waveform; a looping clip pass by pass (each pass
// from its loop's start; drawn once its audio has decoded).
void drawClipWave(ImDrawList* dl, const Song& s, const Channel& ch, const Clip& c, const TempoMap& tm, ImVec2 a, ImVec2 b, float clipX0,
                  float pxPerTick, float visX0, float visX1, ImU32 col, const FadeGeom* xf = nullptr) {
  if (!c.loop || !sampleCache().request(ch.plugin.data)) {
    drawWaveform(dl, s, ch, c, tm, a, b, clipX0, pxPerTick, visX0, visX1, col, xf);
    return;
  }
  for (const Clip& p : audioLoopPasses(s, c, tm)) {
    const float px0 = clipX0 + static_cast<float>(p.start - c.start) * pxPerTick, px1 = px0 + static_cast<float>(p.length) * pxPerTick;
    if (px0 > visX1) break;
    if (px1 < visX0) continue;
    drawWaveform(dl, s, ch, p, tm, a, b, px0, pxPerTick, std::max(visX0, px0), std::min(visX1, px1), col, xf);
  }
}

// K-114: the curve as a placement shows it (a placement that does not loop holds its last value).
// K-140: a cut clip that loops repeats its own part (AutoGeom's window), not the curve's loop.
const AutomationClip& shownCurve(const AutomationClip& ac, const Clip& c, AutomationClip& scratch) {
  if ((c.loop && c.loopLength <= 0) || ac.loop <= 0) return ac;
  scratch = ac;
  scratch.loop = 0;
  return scratch;
}

// Automation curve geometry inside a clip body.
struct AutoGeom {
  ImVec2 a, b;  // body rect
  float clipX0 = 0, pxPerTick = 1;
  Tick start = 0, offset = 0, len = 0;
  // K-140: a cut clip that loops repeats content [wFrom, wFrom + wLen) (wLen 0: none).
  Tick wFrom = 0, wLen = 0;
  float x(Tick content) const { return clipX0 + static_cast<float>(content - offset) * pxPerTick; }
  float y(double v) const { return b.y - static_cast<float>(v) * (b.y - a.y); }
  double valueAtY(float yy) const { return std::clamp(static_cast<double>((b.y - yy) / std::max(1.0f, b.y - a.y)), 0.0, 1.0); }
  bool visible(Tick content) const { return content >= offset && content <= offset + len && (wLen <= 0 || content <= wFrom + wLen); }
  double content(double rel) const {  // content shown `rel` ticks into the clip
    double t = static_cast<double>(offset) + rel;
    const double e = static_cast<double>(wFrom + wLen);
    if (wLen > 0 && t >= e) t = static_cast<double>(wFrom) + std::fmod(t - static_cast<double>(wFrom), static_cast<double>(wLen));
    return t;
  }
};
// K-538: a clip box's top and bottom (K-276: snapped, 1 px in) and its body under the title bar, where an
// automation clip's curve is drawn: one rule for the drawing and the point gestures, so a dragged point
// stays under the pointer (the gestures once used a box of their own, 2-3 px off).
struct ClipBox {
  float top, bot, headH;
  float bodyTop() const { return top + headH + 2.0f; }
  float bodyBot() const { return bot - 3.0f; }
};
ClipBox clipBox(float y, float th, float dpp) {
  const pixelgrid::Span sy = pixelgrid::block(y, y + th, dpp);
  return ClipBox{sy.x0, sy.x1, std::min(15.0f, (sy.x1 - sy.x0) * 0.45f)};
}
// K-140: the geometry's loop window for a placement.
AutoGeom withOwnLoop(AutoGeom g, const Clip& c) {
  if (c.loop && c.loopLength > 0) g.wFrom = c.loopStart, g.wLen = c.loopLength;
  return g;
}

void drawAutomation(ImDrawList* dl, const AutomationClip& ac, const AutoGeom& g, float visX0, float visX1, ImU32 line, ImU32 fill,
                    bool handles, int hotPoint, int hotHandle, ImU32 hot) {
  float x0 = std::max(g.a.x, visX0), x1 = std::min(g.b.x, visX1);
  if (x1 <= x0) return;
  // One value per pixel column; the fill is one triangle strip and the curve
  // one polyline (J-25: was two line primitives per column).
  static std::vector<ImVec2> pts;
  pts.clear();
  for (float x = std::floor(x0); x <= x1; x += 1.0f) {
    const double content = g.content((x - g.clipX0) / g.pxPerTick);
    pts.emplace_back(x, g.y(automationValue(ac, content)));
  }
  const int n = static_cast<int>(pts.size());
  if (n >= 2 && (fill & IM_COL32_A_MASK)) {
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(6 * (n - 1), 2 * n);
    const ImDrawIdx base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
    for (int i = 0; i < n; ++i) {
      dl->PrimWriteVtx(ImVec2(pts[static_cast<size_t>(i)].x + 0.5f, pts[static_cast<size_t>(i)].y), uv, fill);
      dl->PrimWriteVtx(ImVec2(pts[static_cast<size_t>(i)].x + 0.5f, g.b.y), uv, fill);
    }
    for (int i = 0; i + 1 < n; ++i) {
      const ImDrawIdx k = static_cast<ImDrawIdx>(base + 2 * i);
      dl->PrimWriteIdx(k);
      dl->PrimWriteIdx(static_cast<ImDrawIdx>(k + 1));
      dl->PrimWriteIdx(static_cast<ImDrawIdx>(k + 2));
      dl->PrimWriteIdx(static_cast<ImDrawIdx>(k + 1));
      dl->PrimWriteIdx(static_cast<ImDrawIdx>(k + 3));
      dl->PrimWriteIdx(static_cast<ImDrawIdx>(k + 2));
    }
  }
  if (n >= 2) dl->AddPolyline(pts.data(), n, line, ImDrawFlags_None, 1.5f);
  if (!handles) return;
  const auto& p = ac.points;
  for (size_t i = 0; i < p.size(); ++i) {
    if (!g.visible(p[i].pos)) continue;
    ImVec2 c(g.x(p[i].pos), g.y(p[i].value));
    bool hp = static_cast<int>(i) == hotPoint;
    dl->AddCircleFilled(c, hp ? 4.5f : 3.5f, hp ? hot : line);
    if (i == 0) continue;
    Tick mid = (p[i - 1].pos + p[i].pos) / 2;
    if (!g.visible(mid) || p[i].shape == AutoShape::Hold || g.x(p[i].pos) - g.x(p[i - 1].pos) < 14) continue;
    ImVec2 m(g.x(mid), g.y(automationValue(ac, static_cast<double>(mid))));
    dl->AddCircle(m, static_cast<int>(i) == hotHandle ? 4.0f : 3.0f, static_cast<int>(i) == hotHandle ? hot : line, 12, 1.2f);
  }
}

// Hit test: point index or tension handle (segment ending at point i).
void hitAutomation(const AutomationClip& ac, const AutoGeom& g, ImVec2 m, int& point, int& handle) {
  point = handle = -1;
  float best = 7.0f * 7.0f;
  const auto& p = ac.points;
  for (size_t i = 0; i < p.size(); ++i) {
    if (!g.visible(p[i].pos)) continue;
    float dx = m.x - g.x(p[i].pos), dy = m.y - g.y(p[i].value);
    if (dx * dx + dy * dy < best) best = dx * dx + dy * dy, point = static_cast<int>(i);
  }
  if (point >= 0) return;
  for (size_t i = 1; i < p.size(); ++i) {
    Tick mid = (p[i - 1].pos + p[i].pos) / 2;
    if (!g.visible(mid) || p[i].shape == AutoShape::Hold || g.x(p[i].pos) - g.x(p[i - 1].pos) < 14) continue;
    float dx = m.x - g.x(mid), dy = m.y - g.y(automationValue(ac, static_cast<double>(mid)));
    if (dx * dx + dy * dy < best) best = dx * dx + dy * dy, handle = static_cast<int>(i);
  }
}

// The ink on a clip's title bar. High contrast: black or white, whichever reads better on the bar as it shows (the see-through
// colour over the grid's ground), and never see-through itself.
ImU32 headInk(ImU32 head, float headA, float alpha = 1.0f) {
  const auto& P = theme::pal();
  if (!P.high) return alpha < 1.0f ? theme::withAlpha(theme::contrastText(head), alpha) : theme::contrastText(head);
  return theme::primaryFaceText(theme::mix(P.well, head, headA));
}

std::string clipName(const Song& s, const Clip& c) {
  if (c.kind == ClipKind::Audio) {
    const Channel* ch = s.channel(c.source);
    return ch ? ch->name : "Audio";
  }
  if (c.kind == ClipKind::Automation) {
    const AutomationClip* a = s.automation(c.source);
    return a ? a->name : "Automation";
  }
  const Pattern* p = s.pattern(c.pattern);
  return p ? p->name : "?";
}

bool clipValid(const Song& s, const Clip& c) {
  if (c.kind == ClipKind::Audio) return s.channel(c.source) != nullptr;
  if (c.kind == ClipKind::Automation) return s.automation(c.source) != nullptr;
  return s.pattern(c.pattern) != nullptr;
}

// Per-clip data the canvas needs every frame (validity, length, colour, name),
// rebuilt only when the document changes: Song::clipLength / lookups by id are
// linear scans (pattern length walks every note), far too slow for thousands
// of clips per frame (J-25).
struct ClipCache {
  uint64_t rev = ~0ull;
  const Clip* data = nullptr;
  size_t count = 0;
  std::vector<Tick> len;
  std::vector<Tick> loop;  // Q-1 / K-114: loop length of a looping pattern or automation clip's content (0 = does not loop)
  std::vector<Tick> loopFrom;  // K-140: where that loop starts in the content (a cut clip's own loop)
  std::vector<uint8_t> valid;
  std::vector<Rgb> color;
  std::vector<const std::string*> name;
  Tick songLen = 0;
  // J-38: stacking and fades. Clips draw by track, then start (a later clip
  // lies on top of the one it overlaps); `cover` is the clip lying directly on
  // top of each clip (-1 = none), `fades` the resolved audio fades.
  std::vector<uint32_t> order;
  std::vector<int32_t> cover;
  // R14-04: where the clips lying on top of each clip (the cover and every clip stacked on with it)
  // end: a title moved past the cover goes past them all (it showed between two takes as a stray "o").
  std::vector<Tick> coverEnd;
  // R11-10: per clip, how many clips lie wholly under its start (the same track and start: their
  // names hidden by it), so Smooth can say so on the one on top.
  std::vector<uint16_t> under;
  std::vector<ClipFades> fades;
};
const ClipCache& clipCache(const App& a) {
  static ClipCache cc;
  const Song& s = a.doc.song();
  if (cc.rev == a.doc.revision() && cc.data == s.playlist.data() && cc.count == s.playlist.size()) return cc;
  cc.rev = a.doc.revision();
  cc.data = s.playlist.data();
  cc.count = s.playlist.size();
  std::unordered_map<ObjectId, size_t> pat, chan, aut;
  pat.reserve(s.patterns.size());
  for (size_t i = 0; i < s.patterns.size(); ++i) pat.emplace(s.patterns[i].id, i);
  for (size_t i = 0; i < s.channels.size(); ++i) chan.emplace(s.channels[i].id, i);
  for (size_t i = 0; i < s.automations.size(); ++i) aut.emplace(s.automations[i].id, i);
  std::vector<Tick> patLen(s.patterns.size(), -1);
  static const std::string kAudio = "Audio", kAuto = "Automation", kUnknown = "?";
  cc.len.assign(cc.count, 0);
  cc.loop.assign(cc.count, 0);
  cc.loopFrom.assign(cc.count, 0);
  cc.valid.assign(cc.count, 0);
  cc.color.assign(cc.count, 0x7A8696);
  cc.name.assign(cc.count, &kUnknown);
  cc.songLen = 0;
  for (size_t i = 0; i < cc.count; ++i) {
    const Clip& c = s.playlist[i];
    if (c.kind == ClipKind::Audio) {
      auto it = chan.find(c.source);
      cc.valid[i] = it != chan.end();
      if (cc.valid[i]) cc.color[i] = s.channels[it->second].color, cc.name[i] = &s.channels[it->second].name;
      else cc.name[i] = &kAudio;
      cc.len[i] = s.clipLength(c);
    } else if (c.kind == ClipKind::Automation) {
      auto it = aut.find(c.source);
      cc.valid[i] = it != aut.end();
      if (cc.valid[i]) cc.color[i] = s.automations[it->second].color, cc.name[i] = &s.automations[it->second].name;
      else cc.name[i] = &kAuto;
      if (cc.valid[i] && c.loop && s.automations[it->second].loop > 0) cc.loop[i] = s.automations[it->second].loop;  // K-114
      if (cc.valid[i] && c.loop && c.loopLength > 0) cc.loop[i] = c.loopLength, cc.loopFrom[i] = c.loopStart;  // K-140
      cc.len[i] = s.clipLength(c);
    } else {
      auto it = pat.find(c.pattern);
      cc.valid[i] = it != pat.end();
      if (cc.valid[i]) {
        const Pattern& pp = s.patterns[it->second];
        cc.color[i] = pp.color, cc.name[i] = &pp.name;
        Tick& pl = patLen[it->second];
        if (pl < 0) pl = s.patternContentLength(pp);
        cc.len[i] = c.length > 0 ? c.length : pl;
        if (c.loop) cc.loop[i] = std::max<Tick>(1, pl);  // K-114: per clip
        if (c.loop && c.loopLength > 0) cc.loop[i] = c.loopLength, cc.loopFrom[i] = c.loopStart;  // K-140: a cut clip's own loop
      } else {
        cc.len[i] = c.length > 0 ? c.length : 0;
      }
    }
    cc.songLen = std::max(cc.songLen, c.start + cc.len[i]);
  }
  // J-38: stacking order and the clip covering each clip.
  cc.order.resize(cc.count);
  for (size_t i = 0; i < cc.count; ++i) cc.order[i] = static_cast<uint32_t>(i);
  std::sort(cc.order.begin(), cc.order.end(), [&](uint32_t x, uint32_t y) {
    const Clip &p = s.playlist[x], &q = s.playlist[y];
    // R04-02: a Tracks-layout lane's curve (an automation clip on a track with a lane) lies under the
    // track's clips in every layout, so it never hides them or takes their clicks.
    const bool pl = trackmodel::laneSetClip(s, p), ql = trackmodel::laneSetClip(s, q);
    return p.track != q.track ? p.track < q.track : pl != ql ? pl : p.start != q.start ? p.start < q.start : x < y;
  });
  cc.cover.assign(cc.count, -1);
  for (size_t k = 0; k + 1 < cc.count; ++k) {
    const uint32_t i = cc.order[k], j = cc.order[k + 1];
    const Clip &p = s.playlist[i], &q = s.playlist[j];
    if (cc.valid[i] && cc.valid[j] && p.track == q.track && q.start < p.start + cc.len[i]) cc.cover[i] = static_cast<int32_t>(j);
  }
  cc.coverEnd.assign(cc.count, 0);
  for (size_t k = 0; k + 1 < cc.count; ++k) {
    const uint32_t i = cc.order[k];
    if (cc.cover[i] < 0) {
      continue;
    }
    const uint32_t j = static_cast<uint32_t>(cc.cover[i]);
    Tick reach = s.playlist[j].start + cc.len[j];
    for (size_t m = k + 2; m < cc.count; ++m) {
      const uint32_t q = cc.order[m];
      if (!cc.valid[q] || s.playlist[q].track != s.playlist[i].track || s.playlist[q].start >= reach) {
        break;
      }
      reach = std::max(reach, s.playlist[q].start + cc.len[q]);
    }
    cc.coverEnd[i] = reach;
  }
  cc.under.assign(cc.count, 0);
  for (size_t k = 0; k + 1 < cc.count; ++k) {
    const uint32_t i = cc.order[k], j = cc.order[k + 1];
    const Clip &p = s.playlist[i], &q = s.playlist[j];
    if (cc.valid[i] && cc.valid[j] && p.track == q.track && p.start == q.start && !trackmodel::laneSetClip(s, p) && !trackmodel::laneSetClip(s, q)) {
      // R14-04: the other takes of a take folder are its lanes, not regions hidden under it (no "+2")
      const bool sameFolder = p.takeGroup != kNoId && p.takeGroup == q.takeGroup;
      cc.under[j] = static_cast<uint16_t>(std::min<int>(cc.under[i] + (sameFolder ? 0 : 1), 999));
    }
  }
  TempoMap tm;
  tm.build(s);
  cc.fades = resolveAllFades(s, tm);
  return cc;
}

// The rows every clip kind has (mute, meter, loop): true when an edit replaced the song.
static bool clipOwnRows(App& a, ObjectId id) {
  const Song& s = a.doc.song();
  const Clip* c = s.clip(id);
  if (!c) return true;
  const cliplockui::Rows lock(a, id);  // K-581
  if (ImGui::MenuItem(regionWord("Mute clip"), nullptr, c->muted)) {
    a.doc.editClip(id, "mute clip", [](Clip& x) { x.muted = !x.muted; });
    return true;
  }
  meterui::clipMeterItems(a, id);  // K-179: a pattern clip in a section of another meter
  {  // K-114: the clip's loop (every selected clip with it, when it is selected)
    std::set<ObjectId> sel = a.playlist.selected;
    if (!sel.count(id)) sel = {id};
    if (ImGui::MenuItem(i18n::tr("Loop"), nullptr, c->loop)) {
      const bool on = !c->loop;
      if (!cliplock::pick(a.doc, sel)) return true;
      a.doc.editSong(on ? "loop clip" : "stop looping clip", [&](Song& x) {
        setClipsLoop(x, sel, on);
      });
      return true;  // the edit replaced the song: `s` and `c` point into the old one
    }
    ui::Hint(c->kind == ClipKind::Audio ? "Longer than its audio, the clip repeats it (else it stops at the end of the audio)"
             : c->kind == ClipKind::Automation ? "Longer than its curve, the clip repeats it (else the last value holds)"
                                               : "Longer than its pattern, the clip repeats it (else the rest stays empty)");
    // Q-1: a pattern clip's loop start (K-114: its loop is the clip's own, above); other clips' while they loop.
    if ((c->kind == ClipKind::Pattern || c->loop) && ImGui::MenuItem(i18n::tr("Reset loop start"), nullptr, false, c->offset != 0)) {
      a.doc.editClip(id, "reset loop start", [](Clip& x) { x.offset = 0; });
      return true;
    }
  }
  return false;
}

// K-112b3: a pattern clip's Playback submenu: how this clip plays its pattern.
static void clipPlaybackMenu(App& a, ObjectId id) {
  const Song& s = a.doc.song();
  const Clip* c = s.clip(id);
  if (!c) return;
  const cliplockui::Rows lock(a, id);  // K-581
  if (c->kind == ClipKind::Pattern && ImGui::BeginMenu(i18n::tr("Playback"), !lock.locked())) {  // K-112b3: how this clip plays its pattern
    auto drag = [&](const char* wid, const char* label, int v, int lo, int hi, const char* fmt, uint64_t key, auto set) {
      ImGui::SetNextItemWidth(170);
      if (ImGui::DragInt(wid, &v, 0.25f, lo, hi, fmt, ImGuiSliderFlags_AlwaysClamp)) a.doc.editClip(id, label, [v, set](Clip& k) { set(k, v); }, key);
      if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    };
    drag("##ptrans", "clip transpose", c->playTranspose, -48, 48, i18n::tr("Transpose %+d st"), 0x112B0321, [](Clip& k, int v) { k.playTranspose = v; });
    drag("##pvel", "clip velocity", c->playVelocity, -127, 127, i18n::tr("Velocity %+d"), 0x112B0322, [](Clip& k, int v) { k.playVelocity = v; });
    const int q = static_cast<int>(std::max<Tick>(1, s.ppq));
    drag("##pdelay", "clip delay", static_cast<int>(c->playDelay), -q * 4, q * 4, i18n::pluralForm(c->playDelay, "Delay %+d tick", "Delay %+d ticks"), 0x112B0323, [](Clip& k, int v) { k.playDelay = v; });
    if (ImGui::BeginMenu(i18n::tr("Quantize"))) {
      const Tick qs[] = {0, q, q / 2, q / 4, q / 8, q / 3, q / 6};
      const char* qn[] = {i18n::N_("Off"), "1/4", "1/8", "1/16", "1/32", "1/8 T", "1/16 T"};
      for (int i = 0; i < 7; ++i)
        if (ImGui::MenuItem(i18n::tr(qn[i]), nullptr, c->playQuantize == qs[i])) {
          const Tick to = qs[i];
          a.doc.editClip(id, "clip playback quantise", [to](Clip& k) { k.playQuantize = to; });
        }
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem(i18n::tr("Reset"), nullptr, false, clipplay::active(*c)))
      a.doc.editClip(id, "reset clip playback", [](Clip& k) { k.playTranspose = 0, k.playVelocity = 0, k.playDelay = 0, k.playQuantize = 0; });
    ImGui::EndMenu();
    ui::Hint("How this clip plays its pattern: transpose, velocity, delay and quantise (the pattern stays as written)");
  }
}

// A pattern clip's automation: the pattern's own automation clips, by the parameter each drives,
// in a submenu (J-173).
static void patternClipRows(App& a, ObjectId id) {
  const Song& s = a.doc.song();
  const Clip* c = s.clip(id);
  if (!c) return;
  if (const Pattern* p = s.pattern(c->pattern)) {
    const ObjectId pid = p->id;
    if (ImGui::BeginMenu(regionWord("Automation in this pattern"), !p->automation.empty())) {  // J-173
      ParamId pick{kNoId, 0};
      for (const auto& pa : p->automation) {
        const std::string l = patternAutoName(s, pa) + "##pa" + std::to_string(pa.owner) + "_" + std::to_string(pa.index);
        if (ImGui::MenuItem(l.c_str())) pick = ParamId{pa.owner, pa.index};
      }
      ImGui::EndMenu();
      if (pick.owner != kNoId) openPatternAutomation(a, pid, pick);
    }
  }
}

// K-456: a clip's title row (its name), the same for every clip kind: a heading where the layout's
// menus have them (Smooth splits its menus by lines only, so no title there).
static void clipMenuTitle(const std::string& name) {
  if (layoutui::menuTitles()) ImGui::SeparatorText(name.empty() ? " " : name.c_str());
}

// K-456: the last rows of every clip menu: the clip's mixer tracks on the Stage, then Delete (each
// selected clip with it, one undo step). A grid slot's menu has its own Delete and no Stage rows.
static bool clipMenuTail(App& a, ObjectId id) {
  if (gClipMenuFromSlot) return false;
  stageui::playlistClipItems(a, id);  // Show on Stage, Move to Stage room (StagePickUi.cpp)
  ImGui::Separator();
  std::set<ObjectId> sel = a.playlist.selected;
  if (!sel.count(id)) sel = {id};
  const cliplockui::Rows lock(a, id);  // K-581
  const bool del = ImGui::MenuItem(i18n::tr("Delete"), keys::label("playlist.delete"));
  devRackItem("clipmenu-delete");  // scripted runs click it (dev-input "menu click clipmenu-delete")
  if (!del) return false;
  a.doc.beginGroup("delete clips");
  ops::removeClips(a.doc, sel);
  a.doc.endGroup();
  a.playlist.selected.clear();
  return true;
}

// K-456: an audio clip's gain, pan (K-414), pitch and fades as value fields, in their own submenu (they were
// inline in the clip menu). J-142: with the clip in a multi-selection each field moves every
// selected audio clip by the same amount. True when an edit replaced the song.
static bool audioClipLevelFields(App& a, ObjectId id) {
  const Clip* c = a.doc.song().clip(id);
  if (!c || c->kind != ClipKind::Audio) return false;
  const uint64_t rev = a.doc.revision();
  static uint64_t key = 0x41430000;
  // J-79: FL's clip gain range (-96 .. +36 dB, the bottom is silence), same value as the volume line.
  float gainDb = static_cast<float>(std::max(clipgain::kMinDb, clipgain::toDb(c->gain)));
  float panPct = c->pan * 100.0f;
  float cents = c->pitch;
  float fi = static_cast<float>(c->fadeIn * 1000.0), fo = static_cast<float>(c->fadeOut * 1000.0);
  using clipmulti::Param;
  const float w = 160.0f;
  ImGui::SetNextItemWidth(w);
  if (!clipui::multiDrag(a, id, Param::GainDb, i18n::tr("Gain"), gainDb, 0.1f, static_cast<float>(clipgain::kMinDb),
                         static_cast<float>(clipgain::kMaxDb), "%.1f dB", 1.0, "clip gain", key) &&
      ImGui::DragFloat(i18n::tr("Gain"), &gainDb, 0.1f, static_cast<float>(clipgain::kMinDb), static_cast<float>(clipgain::kMaxDb), "%.1f dB"))
    a.doc.editClip(id, "clip gain", [&](Clip& x) { x.gain = clipgain::fromDb(gainDb <= clipgain::kMinDb ? clipgain::kMinDb - 0.1 : gainDb); }, key);
  ImGui::SetNextItemWidth(w);  // K-414: the clip's pan
  if (!clipui::multiDrag(a, id, Param::Pan, i18n::tr("Pan"), panPct, 1.0f, -100.0f, 100.0f, "%.0f%%", 100.0, "clip pan", key + 4) &&
      ImGui::DragFloat(i18n::tr("Pan"), &panPct, 1.0f, -100.0f, 100.0f, "%.0f%%"))
    a.doc.editClip(id, "clip pan", [&](Clip& x) { x.pan = std::clamp(panPct / 100.0f, -1.0f, 1.0f); }, key + 4);
  ImGui::SetNextItemWidth(w);
  if (!clipui::multiDrag(a, id, Param::Pitch, i18n::tr("Pitch"), cents, 1.0f, -2400.0f, 2400.0f, "%.0f ct", 1.0, "clip pitch", key + 1) &&
      ImGui::DragFloat(i18n::tr("Pitch"), &cents, 1.0f, -2400.0f, 2400.0f, "%.0f ct"))
    a.doc.editClip(id, "clip pitch", [&](Clip& x) { x.pitch = cents; }, key + 1);
  ImGui::SetNextItemWidth(w);
  if (!clipui::multiDrag(a, id, Param::FadeIn, i18n::tr("Fade in"), fi, 1.0f, 0.0f, 60000.0f, "%.0f ms", 1000.0, "clip fade in", key + 2) &&
      ImGui::DragFloat(i18n::tr("Fade in"), &fi, 1.0f, 0.0f, 60000.0f, "%.0f ms"))
    a.doc.editClip(id, "clip fade in", [&](Clip& x) { x.fadeIn = std::max(0.0f, fi) / 1000.0, x.fadeInManual = true; }, key + 2);
  ImGui::SetNextItemWidth(w);
  if (!clipui::multiDrag(a, id, Param::FadeOut, i18n::tr("Fade out"), fo, 1.0f, 0.0f, 60000.0f, "%.0f ms", 1000.0, "clip fade out", key + 3) &&
      ImGui::DragFloat(i18n::tr("Fade out"), &fo, 1.0f, 0.0f, 60000.0f, "%.0f ms"))
    a.doc.editClip(id, "clip fade out", [&](Clip& x) { x.fadeOut = std::max(0.0f, fo) / 1000.0, x.fadeOutManual = true; }, key + 3);
  return a.doc.revision() != rev && !a.doc.song().clip(id);
}

static bool audioClipLevelMenu(App& a, ObjectId id) {
  const Clip* c = a.doc.song().clip(id);
  if (!c || c->kind != ClipKind::Audio) return false;
  const cliplockui::Rows lock(a, id);  // K-581
  const bool open = ImGui::BeginMenu(i18n::tr("Gain, pan, pitch and fades"), !lock.locked());
  devRackItem("clipmenu levels");  // scripted screenshots open it
  ui::Hint("The clip's gain, pan, pitch and fade lengths (the Audio clip window has them too)");
  if (!open) return false;
  const bool gone = audioClipLevelFields(a, id);
  ImGui::EndMenu();
  return gone;
}

// K-456: an audio clip's menu (Studio, Smooth, Tracker): open it, the clip's switches, its settings
// in submenus (no value fields at the top level), its audio tools, render, the Stage, Delete.
static void audioArrangementMenu(App& a, ObjectId id) {
  const Song& s = a.doc.song();
  const Clip* c = s.clip(id);
  if (!c) return;
  clipMenuTitle(clipName(s, *c));
  if (ImGui::MenuItem(i18n::tr("Edit clip..."))) clipeditor::open(a, id, clipwin::entryTab(clipwin::Entry::EditClip));  // the Audio clip window
  ui::Hint("The Audio clip window: every setting of the clip and its sample, its waveform, warp markers and audio edits (also a double-click)");
  // K-252: Send to Loupe (J-7; R01-12: the Smooth layout edits audio in its lower pane).
  if (cliprenderui::sendToLoupeItem(a, id)) return;
  if (packs::scribe::clipMenuItems(a, id)) return;  // K-84: Edit notes, Note edits
  c = a.doc.song().clip(id);
  if (!c) return;
  if (ImGui::MenuItem(i18n::tr("Channel settings"))) a.settingsChannel = c->source;
  ImGui::Separator();
  if (clipOwnRows(a, id)) return;  // mute, loop, reset loop start
  c = a.doc.song().clip(id);
  if (!c) return;
  {
    const cliplockui::Rows lock(a, id);  // K-581
    if (ImGui::MenuItem(i18n::tr("Reverse"), nullptr, c->reverse)) {
      a.doc.editClip(id, "reverse clip", [&a](Clip& x) { toggleClipReverse(a.doc.song(), x); });  // K-85: keeps its audio
      return;
    }
  }
  ImGui::Separator();
  if (const Channel* ch = s.channel(c->source); ch && ImGui::BeginMenu(i18n::tr("Rename..."))) {  // J-28: the clip's title (its channel's name)
    static char buf[512];  // R02-20: long names are kept (a 128-byte field cut them without a word)
    if (ImGui::IsWindowAppearing()) std::snprintf(buf, sizeof buf, "%s", ch->name.c_str());
    ImGui::SetNextItemWidth(180);
    const ObjectId cid = ch->id;
    const bool done = ImGui::InputText("##rn", buf, sizeof buf, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::EndMenu();
    if (done) {
      a.doc.renameChannel(cid, buf);
      ImGui::CloseCurrentPopup();
      return;
    }
  }
  const bool levelGone = audioClipLevelMenu(a, id);
  a.doc.endGesture();  // (as before: a field's drag is one undo step by its key)
  if (levelGone) return;
  c = a.doc.song().clip(id);
  if (!c) return;
  {  // K-158: the clip's audio tools in one submenu (J-193 tempo follow, J-28 operations)
    const uint64_t rev = a.doc.revision();
    const cliplockui::Rows lock(a, id);  // K-581
    const bool openAudio = ImGui::BeginMenu(i18n::tr("Audio"), !lock.locked());
    devRackItem("clipmenu audio");  // K-158: scripted screenshots open it
    if (openAudio) {
      // J-193: on, the clip keeps its bars when the tempo changes (a stretch turns it on); off, it keeps its audio and seconds.
      if (ImGui::MenuItem(i18n::tr("Follow the project tempo"), nullptr, c->syncBpm > 0)) {
        const bool on = !(c->syncBpm > 0);
        a.doc.editSong("follow tempo", [&](Song& x) { setClipFollowsTempo(x, id, on); });
      }
      if (a.doc.revision() == rev) audioClipTempoItems(a, id);  // J-8: fit to tempo, normalize
      if (a.doc.revision() == rev) {
        ImGui::Separator();
        std::set<ObjectId> sel = a.playlist.selected;
        if (!sel.count(id)) sel = {id};
        if (ImGui::MenuItem(i18n::tr("Make unique as sample"))) {
          if (ObjectId nch = ops::makeAudioClipUnique(a.doc, id)) a.settingsChannel = nch;
        }
        if (ImGui::MenuItem(i18n::tr("Pitch a semitone up"))) ops::pitchAudioClips(a.doc, sel, 100.0f);
        if (ImGui::MenuItem(i18n::tr("Pitch a semitone down"))) ops::pitchAudioClips(a.doc, sel, -100.0f);
      }
      ImGui::EndMenu();
    }
    if (a.doc.revision() != rev) return;  // the edit replaced the song: `s` and `c` point into the old one
  }
  {  // K-85: warp markers (transients, audio quantize, clear)
    const uint64_t rev = a.doc.revision();
    TempoMap wtm;
    wtm.build(s);
    plwarp::clipMenu(a, id, wtm, timeline::snapGrid(s, a.playlist.snap, a.playlist.pxPerTick, false));
    if (a.doc.revision() != rev) return;
  }
  {  // J-8: takes, time stretch, stems, chop, silence, audio tools; then render and bounce
    const uint64_t rev = a.doc.revision();
    audioClipMenu(a, id, false);
    if (a.doc.revision() != rev || !a.doc.song().clip(id)) return;
  }
  collabchat::sendToChatMenuItem(a, makeClipAttachment(a.doc.song(), id));  // K-86: in a shared session
  clipMenuTail(a, id);
}

// K-456: an automation clip's menu: open it, the clip's switches, its curve, selection, the
// pattern it can move into, the Stage, Delete. What it drives is in the Edit row's hint (the
// title is the clip's name), so no parameter is listed in the menu.
static void automationArrangementMenu(App& a, ObjectId id) {
  const Song& s = a.doc.song();
  const Clip* c = s.clip(id);
  if (!c) return;
  const AutomationClip* ac = s.automation(c->source);
  clipMenuTitle(clipName(s, *c));
  if (ac) {
    if (ImGui::MenuItem(i18n::tr("Edit automation..."))) openAutomationEditor(a, ac->id, id);
    if (ImGui::IsItemHovered()) {
      const std::string target = ac->owner == kNoId ? std::string(i18n::tr("nothing yet")) : paramShownName(s, {ac->owner, ac->index});
      ui::Hint((std::string(i18n::tr("Opens the curve in the automation editor. It drives:")) + " " + target).c_str());
    }
  }
  ImGui::Separator();
  if (clipOwnRows(a, id)) return;  // mute, loop, reset loop start
  if (ac) {
    const ObjectId aid = ac->id;
    ImGui::Separator();
    {
    const cliplockui::Rows lock(a, id);  // K-581
    if (ImGui::BeginMenu(i18n::tr("Curve of every segment"), !lock.locked())) {
      for (int k = 0; k < static_cast<int>(AutoShape::Count); ++k)
        if (ImGui::MenuItem(i18n::tr(autoShapeName(static_cast<AutoShape>(k))))) {
          a.doc.editSong("automation curve", [aid, k](Song& x) {
            if (AutomationClip* q = x.automation(aid))
              for (auto& p : q->points) p.shape = static_cast<AutoShape>(k);
          });
        }
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem(i18n::tr("Reset tensions"))) {
      a.doc.editSong("reset tensions", [aid](Song& x) {
        if (AutomationClip* q = x.automation(aid))
          for (auto& p : q->points) p.tension = 0;
      });
      return;
    }
    }
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Select all clips of this automation"))) {
      a.playlist.selected.clear();
      for (const auto& k : a.doc.song().playlist)
        if (k.kind == ClipKind::Automation && k.source == aid) a.playlist.selected.insert(k.id);
    }
    const cliplockui::Rows lock(a, id);  // K-581
    if (ImGui::MenuItem(i18n::tr("Merge selected automation clips"), nullptr, false, a.playlist.selected.size() >= 2)) {  // J-28 (op: J-27)
      ObjectId nc = ops::mergeAutomationClips(a.doc, a.playlist.selected);
      if (nc) a.playlist.selected = {nc};
      else a.notify("Merging needs two automation clips of the same parameter");
      return;  // the clip under the menu may be gone
    }
    // J-173: the clip into the current pattern (what this placement plays).
    if (const Pattern* cp = a.doc.song().pattern(a.curPattern)) {
      ImGui::Separator();
      const std::string mv = std::string(i18n::tr("Move into pattern")) + " \"" + cp->name + "\"";
      const std::string cpy = std::string(i18n::tr("Copy into pattern")) + " \"" + cp->name + "\"";
      const ObjectId pid = cp->id;
      int act = 0;
      if (ImGui::MenuItem(mv.c_str())) act = 1;
      ui::Hint("The pattern holds the automation from now on: it plays wherever the pattern plays and shows on its clips");
      if (ImGui::MenuItem(cpy.c_str())) act = 2;
      if (act) {
        const patauto::MoveResult r = patauto::placementIntoPattern(a.doc, id, pid, act == 2);
        if (r != patauto::MoveResult::Done) a.notify(patauto::moveResultText(r), true);
        else a.notify(act == 1 ? "Automation moved into the pattern" : "Automation copied into the pattern");
        return;  // the clip under the menu may be gone
      }
    }
  }
  collabchat::sendToChatMenuItem(a, makeClipAttachment(a.doc.song(), id));  // K-86: in a shared session
  clipMenuTail(a, id);
}

// Right-click menu of a clip (and the drop-down of its title glyph). K-456: one shape for every
// clip kind and layout: the clip's name, how to open it, its switches (mute, loop), its settings
// and tools in submenus, render, the Stage, Delete last. Value fields and parameter pickers are
// never at the top level.
void arrangementClipMenu(App& a, ObjectId id) {
  const Song& s = a.doc.song();
  const Clip* c = s.clip(id);
  if (!c) return;
  if (c->kind == ClipKind::Audio) return audioArrangementMenu(a, id);
  if (c->kind == ClipKind::Automation) return automationArrangementMenu(a, id);
  // Studio and Tracker: the pattern clip menu, the clip's own rows after Edit pattern, the Stage
  // before Delete.
  clipContextMenu(
      a, id,
      [&a, id] {
        const uint64_t rev = a.doc.revision();
        patternClipRows(a, id);  // the pattern's automation
        ImGui::Separator();
        if (clipOwnRows(a, id) || a.doc.revision() != rev) return true;  // mute, meter, loop, reset loop start
        clipPlaybackMenu(a, id);
        return a.doc.revision() != rev || !a.doc.song().clip(id);
      },
      [&a, id] { stageui::playlistClipItems(a, id); });
}

PlaylistGeometry devGeom;  // J-118 dev check

// ---- current clip source (J-28) ----
using browserui::ClipSrcPayload;

bool isAudioSource(const Channel& ch) { return ops::isAudioClipSource(ch); }

// K-278: the channel the piano roll shows for a pattern clip: the selected channel when it has
// notes in the pattern, else the clip track's linked instrument, else the first channel with
// notes there (kNoId: the pattern has no notes).
ObjectId patternNoteChannel(const App& a, const Song& s, const Clip& c) {
  const Pattern* p = c.kind == ClipKind::Pattern ? s.pattern(c.pattern) : nullptr;
  if (!p) return kNoId;
  auto has = [&](ObjectId ch) {
    const auto it = p->notes.find(ch);
    return it != p->notes.end() && !it->second.empty();
  };
  if (has(a.selChannel)) return a.selChannel;
  if (const Channel* lc = trackmodes::linkedChannel(s, c.track); lc && has(lc->id)) return lc->id;
  for (const auto& [cid, ns] : p->notes)
    if (!ns.empty()) return cid;
  return kNoId;
}


// K-235: audition from the clip sources list (setting playlist.pickerAudition).
namespace pickeraudition {
struct State {
  bool on = false;
  ClipKind kind = ClipKind::Pattern;
  bool transport = false;  // a pattern: the transport was started for it
  PlayMode mode = PlayMode::Pattern;
  double seek = 0;
};
State& state() {
  static State s;
  return s;
}
void stop(App& a) {
  State& au = state();
  if (!au.on) return;
  if (au.kind == ClipKind::Audio) a.stopPreviewFrom("playlist");
  else if (au.transport) {
    a.engine.stop();
    a.engine.setPattern(a.curPattern);
    if (a.engine.mode() != au.mode) a.engine.setMode(au.mode);
    if (au.seek > 0) a.engine.setPosition(static_cast<Tick>(std::llround(au.seek)), true);
  }
  au = {};
}
// The switch itself, shown in the picker's menus (a source's menu and the tab band's).
void toggleItem(App& a) {
  const bool on = a.settings.getBool("playlist.pickerAudition");
  if (ImGui::MenuItem(i18n::tr("Play sources while pressed"), nullptr, on)) a.settings.set("playlist.pickerAudition", !on);
  ui::Hint(i18n::tr("Pressing a pattern or audio source in this list plays it until the button is let go"));
}
void start(App& a, ClipKind kind, ObjectId id) {
  stop(a);
  if (!a.settings.getBool("playlist.pickerAudition")) return;
  const Song& s = a.doc.song();
  State& au = state();
  if (kind == ClipKind::Audio) {
    const Channel* ch = s.channel(id);
    if (!ch || !isAudioSource(*ch)) return;
    a.previewSample(ch->plugin.data, "playlist", id);
    au.on = true, au.kind = kind;
  } else if (kind == ClipKind::Pattern && s.pattern(id) && !a.engine.playing()) {
    au.on = true, au.kind = kind, au.transport = true, au.mode = a.engine.mode(), au.seek = a.engine.seekPosition();
    if (a.engine.mode() != PlayMode::Pattern) {
      a.engine.setMode(PlayMode::Pattern);
      a.rackReveal.quietSwitch(PlayMode::Pattern);  // the rack coming up would take the press and cover the playlist
    }
    a.engine.setPattern(id);
    a.engine.setPosition(0, false);
    a.engine.play();
  }
}
}  // namespace pickeraudition


pltools::Source currentSource(App& a) {
  const PlaylistState& st = a.playlist;
  if (st.srcKind != ClipKind::Pattern) {
    pltools::Source s{st.srcKind, st.srcId};
    if (pltools::sourceValid(a.doc.song(), s)) return s;
  }
  return {ClipKind::Pattern, a.curPattern};
}

void setSource(App& a, const pltools::Source& src) {
  a.playlist.srcKind = src.kind;
  a.playlist.srcId = src.id;
  a.playlist.brushId = kNoId;  // J-118: a source picked by itself places its natural clip
  if (src.kind == ClipKind::Pattern) a.selectPattern(src.id);
  if (src.kind == ClipKind::Audio) a.selectChannel(src.id);
}

// J-118: clicking a clip makes it the brush: draw / paint place copies of it.
void setSourceFromClip(App& a, const Clip& c) {
  setSource(a, pltools::sourceOf(c));
  a.playlist.brushId = c.id;
  a.playlist.brush = c;
}

// The brush for `src` (the clicked clip as it is now, else as it was when
// clicked), nullptr when draw / paint place the source's natural clip.
const Clip* currentBrush(App& a, const pltools::Source& src) {
  PlaylistState& st = a.playlist;
  if (st.brushId == kNoId) return nullptr;
  if (const Clip* live = a.doc.song().clip(st.brushId); live && pltools::sourceOf(*live) == pltools::sourceOf(st.brush)) st.brush = *live;
  return pltools::sourceOf(st.brush) == src ? &st.brush : nullptr;
}

void openSource(App& a, const pltools::Source& src) {
  if (src.kind == ClipKind::Pattern) {
    a.selectPattern(src.id);
    a.showRack = true;
    a.focusWindow = "Channel rack";
  } else if (src.kind == ClipKind::Audio) {
    a.settingsChannel = src.id;
  } else {
    openAutomationEditor(a, src.id);
  }
}

std::string sourceName(const Song& s, const pltools::Source& src) {
  if (src.kind == ClipKind::Audio) return s.channel(src.id) ? s.channel(src.id)->name : "Audio";
  if (src.kind == ClipKind::Automation) return s.automation(src.id) ? s.automation(src.id)->name : "Automation";
  return s.pattern(src.id) ? s.pattern(src.id)->name : "(none)";
}

// Pattern: step bars; audio: a wave; automation: a ramp with points. Each fitted by its ink into
// the same `size` px square, centred, so the three read as one set whatever their SVG geometry.
void drawKindGlyph(ImDrawList* dl, ClipKind kind, ImVec2 c, float size, ImU32 col) {
  const ui::Icon icon = kind == ClipKind::Audio ? ui::Icon::Wave : kind == ClipKind::Automation ? ui::Icon::ClipAutomation : ui::Icon::ClipPattern;
  const float h = size * 0.5f;
  ui::drawIconFit(dl, icon, ImVec2(c.x - h, c.y - h), ImVec2(c.x + h, c.y + h), col);
}

// Breadcrumb menu: every clip source by kind.
void sourceMenu(App& a) {
  const Song& s = a.doc.song();
  const pltools::Source cur = currentSource(a);
  ImGui::SeparatorText(i18n::tr("Patterns"));
  for (const auto& p : s.patterns) {
    ImGui::PushID(static_cast<int>(p.id));
    if (ImGui::MenuItem(p.name.c_str(), nullptr, cur == pltools::Source{ClipKind::Pattern, p.id})) setSource(a, {ClipKind::Pattern, p.id});
    ImGui::PopID();
  }
  bool any = false;
  for (const auto& ch : s.channels) {
    if (!isAudioSource(ch)) continue;
    if (!any) ImGui::SeparatorText(i18n::tr("Audio"));
    any = true;
    ImGui::PushID(static_cast<int>(ch.id));
    if (ImGui::MenuItem(ch.name.c_str(), nullptr, cur == pltools::Source{ClipKind::Audio, ch.id})) setSource(a, {ClipKind::Audio, ch.id});
    ImGui::PopID();
  }
  if (!s.automations.empty()) ImGui::SeparatorText(i18n::tr("Automation"));
  for (const auto& ac : s.automations) {
    ImGui::PushID(static_cast<int>(ac.id));
    if (ImGui::MenuItem(ac.name.c_str(), nullptr, cur == pltools::Source{ClipKind::Automation, ac.id})) setSource(a, {ClipKind::Automation, ac.id});
    ImGui::PopID();
  }
}

// J-82: the picker's selection when it holds `id` (several rows), else just `id`.
std::vector<ObjectId> pickerTargets(const App& a, ObjectId id) {
  const auto& sel = a.playlist.pickerSel;
  if (sel.size() > 1 && sel.count(id)) return std::vector<ObjectId>(sel.begin(), sel.end());
  return {id};
}

ClipKind pickerKind(int tab) { return tab == 1 ? ClipKind::Audio : tab == 2 ? ClipKind::Automation : ClipKind::Pattern; }

// K-645: text in the picker's search field (spaces only: none).
bool pickerSearching(const PlaylistState& st) { return std::string_view(st.pickerFind).find_first_not_of(' ') != std::string_view::npos; }

// The ids of the picker tab's rows, in list order (K-645: while searching, the ones that match).
std::vector<ObjectId> pickerRows(const App& a, int tab) {
  const Song& s = a.doc.song();
  std::vector<ObjectId> out;
  if (tab == 0) {
    for (const auto& p : s.patterns) out.push_back(p.id);
  } else if (tab == 1) {
    for (const auto& ch : s.channels)
      if (isAudioSource(ch)) out.push_back(ch.id);
  } else {
    for (const auto& ac : s.automations) out.push_back(ac.id);
  }
  if (pickerSearching(a.playlist)) {
    const std::string find = a.playlist.pickerFind;
    out.erase(std::remove_if(out.begin(), out.end(), [&](ObjectId id) { return !ops::clipSourceMatches(s, pickerKind(tab), id, find); }), out.end());
  }
  return out;
}

// The sources a drag of `src` carries, in list order: the picker's selection when it holds `src`, else just `src`.
std::vector<pltools::Source> draggedSources(const App& a, const pltools::Source& src) {
  std::vector<pltools::Source> out;
  if (pickerKind(a.playlist.pickerTab) == src.kind && pickerTargets(a, src.id).size() > 1)
    for (const ObjectId id : pickerRows(a, a.playlist.pickerTab))
      if (a.playlist.pickerSel.count(id)) out.push_back({src.kind, id});
  if (out.empty()) out.push_back(src);
  return out;
}

// Delete items shared by the three source menus: the row (or the selection
// holding it), selecting / deleting the unused sources of the kind.
void deleteSourceItems(App& a, ClipKind kind, ObjectId id) {
  if (kind != ClipKind::Pattern) {  // patterns: the pattern menu's own Delete (same request)
    const auto targets = pickerTargets(a, id);
    char label[96];
    if (targets.size() > 1)
      std::snprintf(label, sizeof label, "%s", i18n::plural(static_cast<long>(targets.size()), "Delete %d selected...", "Delete %d selected...").c_str());
    else
      std::snprintf(label, sizeof label, "%s", i18n::tr("Delete..."));
    if (ImGui::MenuItem(label, keys::label("playlist.delete")))  // next frame: the picker draws this in its source loop
      a.later([&a, kind, targets] { requestDeleteSources(a, kind, targets); });
    ui::Hint(kind == ClipKind::Audio ? "Removes the audio clip channel and every clip of it from the project (the sample file stays on disk)"
                                     : "Removes the automation clip and every placement of it from the playlist");
  }
  auto unused = ops::unusedClipSources(a.doc.song(), kind);
  if (a.playlist.pickerOpen && pickerKind(a.playlist.pickerTab) == kind && pickerSearching(a.playlist)) {  // K-645: only rows the search shows
    const auto shown = pickerRows(a, a.playlist.pickerTab);
    unused.erase(std::remove_if(unused.begin(), unused.end(), [&](ObjectId id) { return std::find(shown.begin(), shown.end(), id) == shown.end(); }), unused.end());
  }
  const char* selUnused = kind == ClipKind::Audio        ? i18n::N_("Select unused audio clips")
                          : kind == ClipKind::Automation ? i18n::N_("Select unused automation clips")
                                                         : i18n::N_("Select unused patterns");
  if (ImGui::MenuItem(i18n::tr(selUnused), nullptr, false, !unused.empty())) {
    a.playlist.pickerSel = std::set<ObjectId>(unused.begin(), unused.end());
    a.playlist.pickerFocus = true;
  }
  if (kind == ClipKind::Pattern) return;  // patterns: the project keeps one
  const char* delUnused = kind == ClipKind::Audio ? i18n::N_("Delete unused audio clips") : i18n::N_("Delete unused automation clips");
  if (ImGui::MenuItem(i18n::tr(delUnused), nullptr, false, !unused.empty())) a.later([&a, kind, unused] { requestDeleteSources(a, kind, unused); });
  ui::Hint("Sources no clip in any arrangement uses (audio: channels that play no pattern either)");
}

}  // namespace

const PlaylistGeometry& playlistGeometry() { return devGeom; }
ZoomSliderGeometry& zoomSliderGeometry(int which) {
  static ZoomSliderGeometry g[2];
  return g[which == 1 ? 1 : 0];
}
void notePatternMenuClone(float x, float y) { devGeom.cloneX = x, devGeom.cloneY = y; }

// J-82: deleting clip sources (picker menus, Delete in the picker). Sources
// the arrangement uses ask first; unused ones go at once. One undo step.
void requestDeleteSources(App& a, ClipKind kind, std::vector<ObjectId> ids) {
  const Song& s = a.doc.song();
  ids.erase(std::remove_if(ids.begin(), ids.end(),
                           [&](ObjectId id) {
                             return kind == ClipKind::Pattern ? !s.pattern(id) : kind == ClipKind::Audio ? !s.channel(id) : !s.automation(id);
                           }),
            ids.end());
  if (ids.empty()) return;
  if (kind == ClipKind::Pattern && ids.size() >= s.patterns.size()) {
    a.notify("The project keeps at least one pattern");
    return;
  }
  int clips = 0;
  bool playsNotes = false;
  for (ObjectId id : ids) {
    clips += ops::clipSourceUses(s, kind, id);
    if (kind == ClipKind::Audio) playsNotes = playsNotes || ops::channelHasPatternData(s, id);
  }
  const std::string name = sourceName(s, {kind, ids[0]});
  auto run = [&a, kind, ids, name]() {
    const int n = ops::deleteClipSources(a.doc, kind, ids);
    PlaylistState& st = a.playlist;
    for (auto it = st.selected.begin(); it != st.selected.end();) it = a.doc.song().clip(*it) ? std::next(it) : st.selected.erase(it);
    st.pickerSel.clear();
    if (n == 1) a.notify("Deleted " + name);
    else if (n > 1) a.notify("Deleted clip sources: " + std::to_string(n));
  };
  if (clips == 0 && !playsNotes) {
    run();
    return;
  }
  const int count = static_cast<int>(ids.size());
  char title[256];
  if (count == 1 && clips == 1)
    std::snprintf(title, sizeof title, i18n::tr("Delete '%s' and its clip?"), name.c_str());
  else if (count == 1 && clips > 1)
    std::snprintf(title, sizeof title, "%s", i18n::plural(clips, "Delete '%s' and its %d clip?", "Delete '%s' and its %d clips?", name).c_str());
  else if (count == 1)
    std::snprintf(title, sizeof title, i18n::tr("Delete '%s'?"), name.c_str());
  else
    std::snprintf(title, sizeof title, "%s",
                  i18n::plural(count, "Delete %d clip source and its %s?", "Delete %d clip sources and their %s?", i18n::plural(clips, "%d clip", "%d clips")).c_str());
  a.confirm.title = title;
  if (kind == ClipKind::Audio)
    a.confirm.subtitle = playsNotes ? i18n::tr("Its notes and steps in patterns go too. The sample file stays on disk.")
                                    : i18n::tr("The channel leaves the channel rack. The sample file stays on disk.");
  else
    a.confirm.subtitle = i18n::tr("Every clip of it leaves the playlist, in every arrangement.");
  a.confirm.okLabel = i18n::N_("Delete");
  a.confirm.action = run;
  a.confirm.open = true;
}

void audioSourceMenu(App& a, ObjectId id) {
  if (!a.doc.song().channel(id)) return;
  if (ImGui::MenuItem(i18n::tr("Channel settings"))) a.settingsChannel = id;
  if (ImGui::MenuItem(i18n::tr("Select its clips"))) {
    a.playlist.selected.clear();
    for (const auto& k : a.doc.song().playlist)
      if (k.kind == ClipKind::Audio && k.source == id) a.playlist.selected.insert(k.id);
  }
  ImGui::Separator();
  deleteSourceItems(a, ClipKind::Audio, id);
}

void automationSourceMenu(App& a, ObjectId id) {
  if (!a.doc.song().automation(id)) return;
  if (ImGui::MenuItem(i18n::tr("Edit automation..."))) openAutomationEditor(a, id, kNoId);
  if (ImGui::MenuItem(i18n::tr("Select its clips"))) {
    a.playlist.selected.clear();
    for (const auto& k : a.doc.song().playlist)
      if (k.kind == ClipKind::Automation && k.source == id) a.playlist.selected.insert(k.id);
  }
  ImGui::Separator();
  deleteSourceItems(a, ClipKind::Automation, id);
}

void patternSourceMenu(App& a, ObjectId id) {
  patternContextMenu(a, id);
  ImGui::Separator();
  deleteSourceItems(a, ClipKind::Pattern, id);
}

// GitHub #46: the tracks a header gesture moves (Windows.h).
std::vector<int> playlistTrackSelection(App& a, int track) {
  const std::set<int>& sel = a.playlist.trackSel;
  if (sel.count(track)) return std::vector<int>(sel.begin(), sel.end());
  return {track};
}

bool stepPlaylistSelection(App& a, const std::vector<int>& tracks, int dir) {
  std::vector<int> now;
  if (!trackorder::stepPlaylistTracks(a.doc, tracks, dir, &now)) return false;
  a.playlist.trackSel = std::set<int>(now.begin(), now.end());
  return true;
}

namespace {
int gDevLane = -1;  // K-112b: a lane asked for by the dev command
ObjectId gRegionRename = kNoId;  // R07-01: the region the Text tool renames in place
ImVec2 gRegionRenameAt;
float gRegionRenameW = 160;
std::string gRegionRenameText;
}
void devShowAutomationLane(int track) { gDevLane = track; }

namespace { bool gLaneToggle = false; }
namespace {
// R01-18: while Cmd is held the Tracks layout's tracks area works with its Command-click tool
// (PlaylistState::cmdTool); the tool chosen in the menu comes back when Cmd is let go.
bool gCmdSwap = false;
Tool gCmdSaved = Tool::Select;
}  // namespace
namespace {
// R05-17: the Automation Select tool's points (of one automation clip), and the range being dragged.
ObjectId gAutoSelClip = kNoId;
std::set<int> gAutoSelPts;
int gAutoSelTrack = -1;
bool gAutoSelDragging = false;
}  // namespace
namespace {
// K-112B: the automation modes, as the reference's track header lists them.
const char* const kAutoModeNames[5] = {i18n::N_("Off"), i18n::N_("Read"), i18n::N_("Touch"), i18n::N_("Latch"), i18n::N_("Write")};
const char* const kAutoModeHints[5] = {
    i18n::N_("Off: the track's automation does not play (it is kept)"),
    i18n::N_("Read: the automation plays; moving a control writes nothing"),
    i18n::N_("Touch: while playing, moving a control writes its values; let go and the curve plays on as it was"),
    i18n::N_("Latch: while playing, the first move starts writing, and the last value goes on until playback stops"),
    i18n::N_("Write: from the start of playback the control's value replaces the curve, until playback stops")};
}  // namespace
namespace {
bool gDevRowsAsked = false;
}  // namespace
void devPlaylistRowsAsk() { gDevRowsAsked = true; }
namespace {
bool gDevClipRects = false;                                      // K-477 H0 (dev): keep clip rectangles once asked
std::map<ObjectId, std::pair<ImVec2, ImVec2>> gDevClipRectMap;  // (dev runs only)
}  // namespace
bool devPlaylistClipRect(ObjectId clip, ImVec2& p0, ImVec2& p1) {
  gDevClipRects = true;
  const auto it = gDevClipRectMap.find(clip);
  if (it == gDevClipRectMap.end()) return false;
  p0 = it->second.first, p1 = it->second.second;
  return true;
}
namespace { std::string gDevMenu; }
void devMenuOpen(const std::string& id) { gDevMenu = id; }
// K-112b: the Tracks layout's rows had their own height; the others keep 46. c080 (Smooth redesign A):
// calmer 44 px rows, with room around the header's controls and for the regions' name band.
float playlistDefaultTrackHeight(bool tracksLayout) { return tracksLayout ? 44.0f : 46.0f; }
bool devMenuTake(const char* id) {
  if (gDevMenu.empty() || gDevMenu != id) return false;
  gDevMenu.clear();
  return true;
}

static bool gEmptyShown = false;
bool playlistEmptyShown() { return gEmptyShown; }

void drawPlaylist(App& a) {
  ImVec4 clipsArrDrop(0, 0, 0, 0);  // K-406: where Clips' arrangement switcher goes (x, y, width, height), drawn last
  // C44-01: a selection never names a clip that is gone (an undone duplicate's id is handed out again
  // by the next new clip, which then started out selected).
  for (auto it = a.playlist.selected.begin(); it != a.playlist.selected.end();) it = a.doc.song().clip(*it) ? std::next(it) : a.playlist.selected.erase(it);
  // K-141: a drag whose window closed or hid before the button came up keeps its undo step open
  // (and undo waiting): close it once the button is up.
  if (cg.grouped && !ImGui::IsAnyMouseDown() && !ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
    a.doc.endGroup();
    a.doc.endGesture();
    cg = ClipGesture{};
  }
  if (!a.showPlaylist) return;
  if (!ui::BeginDockWindow("Playlist", &a.showPlaylist, ImVec2(1000, 480))) {
    ui::EndDockWindow();
    return;
  }
  if (trackerpages::active(a)) {  // K-106: the Tracker's Song page (the same clips, its own look)
    trackerpages::song(a);
    ui::EndDockWindow();
    return;
  }
  const auto& P = pal();
  const Song& s = a.doc.song();
  PlaylistState& st = a.playlist;
  syncEditToggles(a);  // J-79: stretch / fade handles / zero crossings persist globally
  ImGuiIO& io = ImGui::GetIO();
  if (gCmdSwap) {  // R01-18: the Command-click tool, switched in between gestures (a drag keeps its tool)
    st.tool = gCmdSaved;
    gCmdSwap = false;
  }
  st.mqA = st.mqB = 0;
  // R09-01: where a clip may go: PL-08's track modes.
  auto clipAllowed = [&](ClipKind k, int tr) { return trackmodes::clipAllowed(s, k, tr); };
  auto clipRefused = [&](int) { return i18n::tr("Instrument tracks take pattern clips only"); };
  // What a new lane shows (R02-02): what the track's own automation clips drive, else the volume
  // of the sound the track plays (its channel, a free track's regions' sound), else its mixer
  // track's. Never the master: a lane on one track must not fade the whole mix.
  auto laneDefault = [&](int tr) -> std::optional<ParamId> {
    std::optional<ParamId> pick;
    for (const Clip& c : s.playlist)
      if (!pick && c.track == tr && c.kind == ClipKind::Automation)
        if (const AutomationClip* ac = s.automation(c.source)) pick = ParamId{ac->owner, ac->index};
    if (!pick) {
      // R04-03: the fader the inspector's channel strip shows: the track's mixer track (its own, else
      // its instrument's), the reference's track Volume; the instrument's own volume when it plays
      // straight into the master.
      // R05-13: a kit on several mixer tracks gets their bus (trackStrip), not its first sound's.
      const Channel* lc = trackmemo::sound(a, tr);
      const MixerTrack* mt = trackmemo::strip(a, tr);
      if (mt) pick = mixerParam(mt->id, MixerParam::Volume);
      else if (lc) pick = channelParam(lc->id, ChannelParam::Volume);
    }
    return pick;
  };
  // R10 CPU: a track's default lane parameter, worked out once per document revision:
  // it walked every region for each shown lane each frame.
  auto laneDefaultOnce = [&](int tr) -> std::optional<ParamId> {
    static std::vector<std::optional<ParamId>> memo;
    static std::vector<char> done;
    static uint64_t rev = ~0ull;
    static const Song* song = nullptr;
    if (rev != a.doc.revision() || song != &s || memo.size() != s.tracks.size()) {
      rev = a.doc.revision(), song = &s;
      memo.assign(s.tracks.size(), std::nullopt), done.assign(s.tracks.size(), 0);
    }
    if (tr < 0 || tr >= static_cast<int>(memo.size())) return laneDefault(tr);
    if (!done[static_cast<size_t>(tr)]) memo[static_cast<size_t>(tr)] = laneDefault(tr), done[static_cast<size_t>(tr)] = 1;
    return memo[static_cast<size_t>(tr)];
  };
  std::map<int, ParamId> autoLanes;  // playlist track -> the parameter its lane shows (this frame)
  for (int i = 0; i < static_cast<int>(s.tracks.size()); ++i) {
    const PlaylistTrack& t = s.tracks[static_cast<size_t>(i)];
    if (!t.laneShown) continue;
    // R05-01: a track whose parameter nobody chose shows its default (worked out each frame), so
    // showing automation writes nothing into the track: its automation regions stay regions.
    if (t.laneSet && describeParam(s, ParamId{t.laneOwner, t.laneIndex})) autoLanes[i] = ParamId{t.laneOwner, t.laneIndex};
    else if (const auto d = laneDefaultOnce(i)) autoLanes[i] = *d;
  }
  // Show or hide a track's lane. R04-10: showing and hiding is a view change (saved with the
  // project, never an undo step and never "changed"); choosing another parameter is an edit.
  auto setLane = [&](int tr, bool show, std::optional<ParamId> pid, bool quietNoSound = false) {
    if (tr < 0 || tr >= static_cast<int>(s.tracks.size())) return;
    const PlaylistTrack& t = s.tracks[static_cast<size_t>(tr)];
    const bool viewOnly = !pid;
    if (show && !pid) {
      if (t.laneSet && describeParam(s, ParamId{t.laneOwner, t.laneIndex})) pid = ParamId{t.laneOwner, t.laneIndex};
      else pid = laneDefault(tr);
    }
    if (show && !pid) {
      if (!quietNoSound) a.setHint(i18n::tr("This track plays no sound yet, so it has nothing to automate"));
      return;
    }
    auto apply = [&](PlaylistTrack& x) {
      x.laneShown = show;
      // R05-01: only a parameter the person chose makes the track's automation its own (laneSet);
      // A and the header's Show automation are views and leave it as it was.
      if (pid && !viewOnly) x.laneSet = true, x.laneOwner = pid->owner, x.laneIndex = pid->index;
    };
    if (viewOnly) {
      if (t.laneShown == show) return;
      a.doc.patchSong([&](Song& x) { apply(x.tracks[static_cast<size_t>(tr)]); });
    } else {
      a.doc.editPlaylistTrack(tr, "automation parameter", apply);
    }
  };
  if (gLaneToggle) {  // R02-15
    gLaneToggle = false;
  }
  if (gDevLane >= 0 && gDevLane < static_cast<int>(s.tracks.size())) {
    setLane(gDevLane, true, std::nullopt);
    gDevLane = -1;
  }
  const float winW = ImGui::GetContentRegionAvail().x;
  // Tempo map for audio clip drawing (rebuilt when the song changes).
  static TempoMap tempoMap;
  static uint64_t tempoRev = ~0ull;
  if (tempoRev != a.doc.revision()) {
    tempoMap.build(s);
    tempoRev = a.doc.revision();
  }

  // ---------------- toolbar (FL order: options, snap, tools, breadcrumb) ----------------
  ui::BeginToolbar("##pltb");
  std::optional<gsf::live::Scope> gsfPlTb;  // K-482 H1: playlist/toolbar/…
  gsfPlTb.emplace("toolbar");
  {
    const float fh = ImGui::GetFrameHeight();
    menuButton("plmenu", "Playlist options: edit, select, snap, view, picker panel, tracks", [&a]() { playlistOptionsMenu(a); });
    ImGui::SameLine(0, 4);
    // Magnet: the snap menu (right-click toggles snapping off / back on).
    if (ui::ToolButton("snapicon", ui::Icon::ToolSnap, st.snap != Snap::None, fh, i18n::N_("Snap"),
                       i18n::N_("click for the grid menu, right-click turns snapping off / on (Alt while dragging bypasses it)"), nullptr,
                       theme::rgb(theme::role::kSnap)))
      ImGui::OpenPopup("##snapmenu");
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
      if (st.snap != Snap::None) st.lastSnap = st.snap, st.snap = Snap::None;
      else st.snap = st.lastSnap == Snap::None ? Snap::Line : st.lastSnap;
    }
    if (ImGui::BeginPopup("##snapmenu")) {
      ImGui::TextDisabled("%s", i18n::tr("Snap to"));
      if (adaptiveSnap(st.snap) && st.effGrid > 0)
        ImGui::TextDisabled("%s", (std::string(i18n::tr("Now")) + ": " + snapmenu::gridText(timeline::gridName(s, static_cast<Tick>(st.effGrid)))).c_str());
      if (snapmenu::items(st.snap, false, true) && st.snap != Snap::None) st.lastSnap = st.snap;
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Snap to transients"), "Ctrl+Alt", &st.sliceSnapTransients)) {}
      ui::Hint("Slice tool: snap the cut line to the nearest transient on audio clips (hold Ctrl+Alt to toggle temporarily)");
      ImGui::EndPopup();
    }
    ImGui::SameLine(0, 4);
    // Q-12: one tool family, tooltips "Name (key): what it does" from the keymap.
    struct T { ui::Icon icon; Tool tool; const char* name; const char* desc; const char* key; uint32_t role; };
    const T tools[] = {
        {ui::Icon::ToolDraw, Tool::Draw, i18n::N_("Draw"), i18n::N_("click places the current clip source, drag moves, drag an edge to resize / trim, Shift+drag copies, right-click deletes"), "playlist.toolDraw", theme::role::kDraw},
        {ui::Icon::ToolPaint, Tool::Paint, i18n::N_("Paint"), i18n::N_("paint clips while dragging: the current source, one after another"), "playlist.toolPaint", theme::role::kPaint},
        {ui::Icon::ToolDelete, Tool::Erase, i18n::N_("Delete"), i18n::N_("click or drag over clips to delete them"), "playlist.toolDelete", theme::role::kDelete},
        {ui::Icon::ToolMute, Tool::Mute, i18n::N_("Mute"), i18n::N_("click or drag over clips to mute / unmute them"), "playlist.toolMute", theme::role::kMute},
        {ui::Icon::ToolSlip, Tool::Slip, i18n::N_("Slip"), i18n::N_("drag inside a clip to move its content without moving the clip"), "playlist.toolSlip", theme::role::kSlip},
        {ui::Icon::Stretch, Tool::Warp, i18n::N_("Warp"), i18n::N_("click an audio clip to add a warp marker, drag a marker to stretch the audio around it (Alt: off the grid, Shift: slide the audio under it), double-click or right-click removes it"), "playlist.toolWarp", theme::role::kWarp},
        {ui::Icon::ToolSlice, Tool::Slice, i18n::N_("Slice"), i18n::N_("click a clip to cut it, drag up / down to cut every clip the line crosses, drag sideways to cut out a region (Shift: all tracks, Ctrl+Alt: snap to transients)"), "playlist.toolSlice", theme::role::kSlice},
        {ui::Icon::ToolSelect, Tool::Select, i18n::N_("Select"), i18n::N_("drag a box (Ctrl+drag selects with any tool, Shift adds)"), "playlist.toolSelect", theme::role::kSelect},
        {ui::Icon::ToolZoom, Tool::Zoom, i18n::N_("Zoom"), i18n::N_("drag a range to fill the view, click zooms in, right-click zooms out"), "playlist.toolZoom", theme::role::kZoom},
        {ui::Icon::ToolPlay, Tool::Play, i18n::N_("Playback"), i18n::N_("hold to play from the pointer, drag to scrub"), "playlist.toolPlay", theme::role::kPlay},
        // R01-18: the Tracks layout's Fade and Marquee tools (its tool menu only).
        {ui::Icon::FadeIn, Tool::Fade, i18n::N_("Fade"), i18n::N_("drag from inside an audio region over its start or end: a fade in or out that long; Alt+click removes the fade"), "playlist.toolFade", theme::role::kWarp},
        {ui::Icon::Select, Tool::Marquee, i18n::N_("Marquee"), i18n::N_("drag across regions and tracks to mark a range: Delete removes it, a Pointer click inside cuts it out as regions of its own, a click elsewhere clears it"), "playlist.toolMarquee", theme::role::kSelect},
        // R05-17: the rest of the Tracks layout's tool menu.
        {ui::Icon::ListBullets, Tool::Text, i18n::N_("Text"), i18n::N_("click a region to rename it"), "playlist.toolText", theme::role::kSelect},
        {ui::Icon::CirclesMerged, Tool::Glue, C_("join regions", "Join"), i18n::N_("click one of the selected regions: they join into one region"), "playlist.toolGlue", theme::role::kSlice},
        {ui::Icon::Headphones, Tool::Solo, i18n::N_("Solo"), i18n::N_("hold on a region: it plays from there with its track soloed, drag to scrub; let go and it stops"), "playlist.toolSolo", theme::role::kPlay},
        {ui::Icon::EnvelopePoints, Tool::AutoSelect, i18n::N_("Automation Select"), i18n::N_("drag in a track's automation to select its points: Delete removes them, a drag on a selected point moves them all"), "playlist.toolAutoSelect", theme::role::kSelect},
        {ui::Icon::CurveSmooth, Tool::AutoCurve, i18n::N_("Automation Curve"), i18n::N_("drag a line between two automation points up or down to bend it"), "playlist.toolAutoCurve", theme::role::kDraw}};
    auto toolName = [&](const T& t) -> const char* {
      return t.name;
    };
    auto toolDesc = [&](const T& t) -> const char* {
      return t.desc;
    };
    std::vector<const T*> shownTools;
    for (const auto& t : tools)
      if (t.tool != Tool::Fade && t.tool != Tool::Marquee && t.tool < Tool::Text) shownTools.push_back(&t);
    const Tool leftTool = gCmdSwap ? gCmdSaved : st.tool;  // the toolbar shows the chosen tools, not Cmd's swap
    for (const T* tp : shownTools) {
      const T& t = *tp;
      if (ui::ToolButton(t.key, t.icon, leftTool == t.tool, fh, toolName(t), toolDesc(t), t.key, theme::rgb(t.role))) st.tool = t.tool;
      if (leftTool == t.tool) ui::noteActiveTool("playlist", static_cast<int>(t.tool), toolName(t), t.key);
      ImGui::SameLine(0, 2);
    }
    // K-4: auto scrolling (the view follows the song position), this window's own switch
    ui::ToolbarDivider();
    const bool follow = a.settings.getBool("ui.autoScroll");
    if (ui::IconButton("##plfollow", ui::Icon::ScrollTo, follow, fh,
                       follow ? "Auto scrolling is on: the playlist follows the song position while it plays (click to keep the view still)"
                              : "Auto scrolling is off: the view stays where you put it while the song plays (click to follow the song position)",
                       theme::rgb(theme::role::kView)))
      a.settings.set("ui.autoScroll", !follow);
    ImGui::SameLine(0, 2);
    // Breadcrumb: Playlist > arrangement > current clip source (each opens its menu).
    ImGui::SameLine(0, theme::kS3);
    const pltools::Source src = currentSource(a);
    const std::string arrName = arrangementName(s, s.arrangements.empty() ? 0 : s.currentArrangement);
    const std::string srcName = pltools::sourceValid(s, src) ? sourceName(s, src) : std::string("(none)");
    auto crumb = [&](const char* id, const std::string& text, bool clickable, ImU32 col, const char* hint,
                     const char* devRect = nullptr, const char* ctxId = nullptr, const std::function<void()>& ctxMenu = {}) {
      const float room = ImGui::GetContentRegionAvail().x;
      const float tw = std::min(a.fontRegular->CalcTextSizeA(theme::kFontBody, 1e9f, 0, text.c_str()).x, 220.0f);
      if (room < tw + 24) return false;
      ImVec2 p = ImGui::GetCursorScreenPos();
      bool pressed = clickable ? ImGui::InvisibleButton(id, ImVec2(tw + 4, fh)) : (ImGui::Dummy(ImVec2(tw + 4, fh)), false);
      if (clickable) gsf::live::autoItem(id);
      if (devRect) devNoteRect(devRect);
      const bool hov = clickable && ImGui::IsItemHovered();
      ImDrawList* tdl = ImGui::GetWindowDrawList();
      if (hov) tdl->AddRectFilled(p, ImVec2(p.x + tw + 4, p.y + fh), theme::withAlpha(P.paper, 0.06f), theme::radiusSm());
      theme::textEllipsis(tdl, a.fontRegular, theme::kFontBody, ImVec2(p.x + 2, std::round(p.y + (fh - theme::kFontBody) * 0.5f)), tw + 1,
                          hov ? P.text : col, text.c_str());
      if (hint) ui::Hint(hint);
      if (ctxId && ctxMenu && ImGui::BeginPopupContextItem(ctxId)) {
        ctxMenu();
        ImGui::EndPopup();
      }
      ImGui::SameLine(0, 0);
      // Separator chevron.
      ImVec2 q = ImGui::GetCursorScreenPos();
      ImGui::Dummy(ImVec2(14, fh));
      ui::drawIconFit(tdl, ui::Icon::Right, ImVec2(q.x + 5, q.y + fh * 0.5f - 4), ImVec2(q.x + 9, q.y + fh * 0.5f + 4), P.textFaint);
      ImGui::SameLine(0, 0);
      return pressed;
    };
    crumb("##crPl", "Playlist", false, P.textDim, nullptr);
    if (crumb("##crArr", arrName, true, P.text, "Arrangement: switch, add, duplicate, rename or delete arrangements")) ImGui::OpenPopup("##arrmenu");
    if (ImGui::BeginPopup("##arrmenu")) {
      arrangementMenu(a);
      ImGui::EndPopup();
    }
    const bool srcIsPattern = src.kind == ClipKind::Pattern && pltools::sourceValid(s, src);
    const ObjectId srcPatId = srcIsPattern ? src.id : kNoId;
    if (crumb("##crSrc", srcName, true, pltools::sourceValid(s, src) ? P.text : P.textFaint,
              srcIsPattern
                  ? i18n::N_("Current clip source: click to choose, right-click: rename & options")
                  : i18n::N_("Current clip source: what clicks with draw / paint place (pick one here or in the picker panel)"),
              "plsrc", srcIsPattern ? "##srcctx" : nullptr,
              srcIsPattern ? std::function<void()>([&a, srcPatId] { patternContextMenu(a, srcPatId); }) : std::function<void()>{}))
      ImGui::OpenPopup("##srcmenu");
    if (ImGui::BeginPopup("##srcmenu")) {
      sourceMenu(a);
      ImGui::EndPopup();
    }
    ImGui::Dummy(ImVec2(0, 0));
  }
  ui::EndToolbar();
  gsfPlTb.reset();

  // ---------------- clip source picker (patterns / audio / automation) ----------------
  const bool showPicker = st.pickerOpen && winW >= 560;
  if (showPicker) {
    const float pickerW = std::clamp(winW * 0.14f, 124.0f, 172.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS1, theme::kS1));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(theme::kS2, 2));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::vec(P.surface900));
    ImGui::BeginChild("##picker", ImVec2(pickerW, 0), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);  // (K-645: the list in it scrolls)
    ImGui::PopStyleColor();
    {  // three filter tabs (J-38): one segmented control in the ruler band, so
       // the list starts level with the first track and the corner's divider runs on
      ImDrawList* pdl = ImGui::GetWindowDrawList();
      const float bandH = 14.0f + 26.0f + meterui::laneHeight(a.doc.song()) + harmonyui::laneHeight(a, a.doc.song()) - theme::kS1;  // the ruler band (rulerH below) minus the child padding
      const ImVec2 q0 = ImGui::GetCursorScreenPos();
      const float w = ImGui::GetContentRegionAvail().x, th = 22.0f, ty = std::round(q0.y + (bandH - th) * 0.5f) - 1;
      const float tw = std::floor((w - 4) / 3.0f);
      // K-628: the joined switch's own track and lit cell, with the layout's corners
      const float trackR = std::min(theme::radius(), ImGui::GetStyle().FrameRounding) > 0.0f ? theme::radius() : 0.0f, cellR = std::max(0.0f, trackR - 1);
      ui::face::track(pdl, ImVec2(q0.x, ty), ImVec2(q0.x + w, ty + th), trackR);
      static const char* const tabHints[] = {"Pattern clip sources", "Audio clip sources (sample channels)", "Automation clip sources"};
      static const ClipKind tabKinds[] = {ClipKind::Pattern, ClipKind::Audio, ClipKind::Automation};
      bool openOpts = false;
      for (int k = 0; k < 3; ++k) {
        ImGui::PushID(k);
        const ImVec2 c0(q0.x + 2 + static_cast<float>(k) * tw, ty + 2), c1(c0.x + tw, ty + th - 2);
        devGeom.tabX[k] = (c0.x + c1.x) * 0.5f, devGeom.tabY = (c0.y + c1.y) * 0.5f;
        ImGui::SetCursorScreenPos(c0);
        const bool tabHit = ImGui::InvisibleButton("##tab", ImVec2(tw, th - 4));
        gsf::live::item(("picker/tab[#option:" + std::to_string(k) + "]").c_str());  // K-482 H1
        if (tabHit) st.pickerTab = k;
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) openOpts = true;  // K-235: the list's options
        const bool hov = ImGui::IsItemHovered(), on = st.pickerTab == k;
        ui::Hint(tabHints[k]);
        if (hov) ImGui::SetTooltip("%s", tabHints[k]);
        const theme::FaceLook look = ui::face::segment(pdl, c0, ImVec2(k == 2 ? q0.x + w - 2 : c1.x, c1.y), cellR, on, hov, ImGui::IsItemActive(), false, 0, "playlist.pickerTab");
        drawKindGlyph(pdl, tabKinds[k], ImVec2(std::round((c0.x + c1.x) * 0.5f), std::round((c0.y + c1.y) * 0.5f)), 12, look.text);
        ImGui::PopID();
      }
      if (openOpts) ImGui::OpenPopup("##pickopts");
      if (ImGui::BeginPopup("##pickopts")) {
        pickeraudition::toggleItem(a);
        ImGui::EndPopup();
      }
      // The corner's bottom rule continues under the tabs.
      pdl->AddLine(ImVec2(q0.x - theme::kS1, q0.y + bandH - 1), ImVec2(q0.x + w + theme::kS1, q0.y + bandH - 1), P.dark ? P.ink : P.lineStrong);
      ImGui::SetCursorScreenPos(q0);
      ImGui::Dummy(ImVec2(w, bandH - ImGui::GetStyle().ItemSpacing.y));
    }
    const float rowH = 22.0f;
    // K-645: the search field stays above the list, which scrolls under it; one text for the three tabs.
    {
      const ImVec2 q0 = ImGui::GetCursorScreenPos();
      const float w = ImGui::GetContentRegionAvail().x;
      const float padY = std::max(0.0f, std::floor((rowH - ImGui::GetFontSize()) * 0.5f));
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(24.0f, padY));
      ImGui::SetNextItemWidth(w);
      static bool refocus = false;  // after the clear button: typing goes on in the empty field
      if (refocus) ImGui::SetKeyboardFocusHere(), refocus = false;
      ImGui::SetNextItemAllowOverlap();  // the clear button on the field's right end takes its clicks
      const bool enter = ImGui::InputTextWithHint("##pickfind", i18n::tr("Search"), st.pickerFind, sizeof st.pickerFind,
                                                  ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_EscapeClearsAll);
      gsf::live::item("picker/search");
      const ImGuiID findId = ImGui::GetItemID();
      const float fieldH = ImGui::GetItemRectSize().y;
      ImGui::PopStyleVar();
      ui::FocusRing();
      ui::Hint("Shows the patterns, audio clips or automation whose name has these words \xC2\xB7 Enter: use the first one \xC2\xB7 Esc: clear");
      devGeom.findX = q0.x + w * 0.5f, devGeom.findY = q0.y + fieldH * 0.5f, devGeom.findClearX = 0;
      ui::drawIcon(ImGui::GetWindowDrawList(), ui::Icon::Search, ImVec2(q0.x + 13, std::round(q0.y + fieldH * 0.5f)), 12, P.textFaint);
      if (enter && pickerSearching(st)) {
        if (const auto found = pickerRows(a, st.pickerTab); !found.empty()) {
          setSource(a, {pickerKind(st.pickerTab), found.front()});
          st.pickerSel = {found.front()};
          st.pickerFocus = true;
        }
      }
      if (st.pickerFind[0]) {
        const ImVec2 back = ImGui::GetCursorScreenPos();
        const float cs = 18.0f;
        ImGui::SetCursorScreenPos(ImVec2(q0.x + w - cs - 2, std::round(q0.y + (fieldH - cs) * 0.5f)));
        const bool clear = ui::IconButton("##pickclear", ui::Icon::Close, false, cs, "Clear search");
        gsf::live::item("picker/clearSearch");
        devGeom.findClearX = q0.x + w - cs * 0.5f - 2;
        if (clear) {
          st.pickerFind[0] = 0;
          if (ImGui::GetActiveID() == findId) ImGui::ClearActiveID();  // an active field would write its own copy back
          refocus = true;
        }
        ImGui::SetCursorScreenPos(back);
      }
      ImGui::Dummy(ImVec2(0, 0));
      const ImVec2 l0(q0.x - theme::kS1, q0.y + fieldH + theme::kS1);
      const float bottom = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y;
      ImGui::SetCursorScreenPos(l0);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS1, 0));
      ImGui::BeginChild("##picklist", ImVec2(w + 2 * theme::kS1, std::max(1.0f, bottom - l0.y)), ImGuiChildFlags_AlwaysUseWindowPadding);
      ImGui::PopStyleVar();
    }
    // Rows: a mini clip (colour strip + name) like the clips they place.
    // J-82: the selection belongs to one tab.
    static int selTab = -1;
    if (selTab != st.pickerTab) st.pickerSel.clear(), selTab = st.pickerTab;
    static ObjectId anchor = kNoId;  // Shift+click range start
    const std::vector<ObjectId> rows = pickerRows(a, st.pickerTab);
    const bool searching = pickerSearching(st);
    const std::set<ObjectId> found(rows.begin(), rows.end());
    if (searching)  // K-645: a row the search hides is not selected (Delete takes only what is seen)
      for (auto it = st.pickerSel.begin(); it != st.pickerSel.end();) it = found.count(*it) ? std::next(it) : st.pickerSel.erase(it);
    devGeom.rows.clear();
    for (int k = 0; k < 3; ++k) devGeom.elseX[k] = devGeom.elseY[k] = 0;
    bool plusPinned = false;  // the "+" footer drawn over the rows (below)
    // `name` is a copy: a row's menu may make a whole-song edit that replaces the list it came from.
    auto pickerRow = [&](const pltools::Source& ps, const std::string name, Rgb color, const char* hint, const std::function<void()>& menu) {
      ImVec2 q = ImGui::GetCursorScreenPos();
      const bool sel = currentSource(a) == ps || st.pickerSel.count(ps.id) > 0;
      float w = ImGui::GetContentRegionAvail().x;
      devGeom.rows.push_back({static_cast<unsigned>(ps.id), q.x + w * 0.5f, q.y + rowH * 0.5f});
      // K-535: under the pinned "+" footer (submitted first, it owns the pointer) a row is not hovered: no
      // highlight, status line, menu or double-click of its own there.
      if (plusPinned) ImGui::SetNextItemAllowOverlap();
      const bool rowHit = ImGui::InvisibleButton("##pp", ImVec2(w, rowH));
      gsf::live::item(("picker/row[#source:" + std::to_string(ps.id) + "]").c_str());  // K-482 H1: a pattern, audio or automation source
      if (rowHit) {
        st.pickerFocus = true;
        if (io.KeyShift && anchor != kNoId) {  // range from the anchor
          auto i0 = std::find(rows.begin(), rows.end(), anchor), i1 = std::find(rows.begin(), rows.end(), ps.id);
          if (i0 != rows.end() && i1 != rows.end()) {
            if (i0 > i1) std::swap(i0, i1);
            st.pickerSel = std::set<ObjectId>(i0, i1 + 1);
          }
        } else if (io.KeyCtrl || io.KeySuper) {  // add / remove one row
          const pltools::Source cur = currentSource(a);
          if (st.pickerSel.empty() && cur.kind == ps.kind) st.pickerSel.insert(cur.id);
          if (!st.pickerSel.erase(ps.id)) st.pickerSel.insert(ps.id);
          anchor = ps.id;
        } else {
          st.pickerSel = {ps.id};
          anchor = ps.id;
          setSource(a, ps);
        }
      }
      if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        st.pickerFocus = true;
        if (!st.pickerSel.count(ps.id)) st.pickerSel = {ps.id}, anchor = ps.id;
      }
      // K-235: pressing a row auditions its source until the button is let go (or another row
      // is pressed): an audio source plays its sample, a pattern plays from its start while the
      // transport is stopped (the transport's mode and position come back after).
      if (ImGui::IsItemActivated() && !io.KeyShift && !io.KeyCtrl && !io.KeySuper) pickeraudition::start(a, ps.kind, ps.id);
      if (ImGui::IsItemDeactivated()) pickeraudition::stop(a);
      const bool hov = ImGui::IsItemHovered();

      if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) openSource(a, ps);
      if (ImGui::BeginDragDropSource()) {
        const ClipSrcPayload pl{static_cast<int>(ps.kind), ps.id};
        ImGui::SetDragDropPayload("GL_CLIPSRC", &pl, sizeof pl);
        const long n = static_cast<long>(draggedSources(a, ps).size());
        const std::string label = n < 2                          ? name
                                  : ps.kind == ClipKind::Pattern ? i18n::plural(n, "%d pattern", "%d patterns")
                                  : ps.kind == ClipKind::Audio   ? i18n::plural(n, "%d audio clip", "%d audio clips")
                                                                 : i18n::plural(n, "%d automation clip", "%d automation clips");
        ui::DragPreview(ps.kind == ClipKind::Audio ? ui::Icon::Wave : ui::Icon::Pattern, label.c_str(), theme::content(color));
        ImGui::EndDragDropSource();
      }
      if (ImGui::BeginPopupContextItem("##pmenu")) {
        menu();
        if (ps.kind != ClipKind::Automation) ImGui::Separator(), pickeraudition::toggleItem(a);  // K-235
        ImGui::EndPopup();
      }
      ImDrawList* pdl = ImGui::GetWindowDrawList();
      const ImU32 pc = theme::rgb(color);
      pdl->AddRectFilled(q, ImVec2(q.x + w, q.y + rowH), sel ? theme::mix(P.surface700, pc, 0.18f) : hov ? P.surface700 : theme::withAlpha(P.surface800, 0.55f),
                         theme::radiusSm());
      pdl->AddRectFilled(q, ImVec2(q.x + 4, q.y + rowH), pc, theme::radiusSm(), ImDrawFlags_RoundCornersLeft);
      if (sel) pdl->AddRect(q, ImVec2(q.x + w, q.y + rowH), theme::withAlpha(P.hot, 0.55f), theme::radiusSm());
      if (ps.kind == ClipKind::Pattern) {
        if (ImU32 fc = 0; const float fl = collabui::hasFlash(a) ? collabui::flash(a, collabchat::patternFlashKey(ps.id), &fc) : 0.0f) {
          pdl->AddRectFilled(q, ImVec2(q.x + w, q.y + rowH), theme::withAlpha(fc, 0.24f * fl), theme::radiusSm());
          pdl->AddRect(q, ImVec2(q.x + w, q.y + rowH), theme::withAlpha(fc, 0.90f * fl), theme::radiusSm(), 0, 2.0f);
        }
      }
      theme::textEllipsis(pdl, a.fontRegular, theme::kFontCaption + 1, ImVec2(q.x + 12, std::round(q.y + (rowH - 13) * 0.5f) - 1), w - 18,
                          sel && P.dark ? P.paper : P.text, name.c_str());
      ui::Hint(hint);
    };
    int shown = 0;
    // J-208: on the pattern tab a centred "+" follows the last pattern and makes a new one,
    // as the New pattern command does. When the rows run past the panel it stays on the
    // panel's bottom edge (submitted first there, so it takes the pointer over the rows).
    devGeom.plusX = devGeom.plusY = 0;
    const float plusS = rowH - 2;
    auto plusButton = [&](ImVec2 at, bool pinned) {
      const float w = ImGui::GetContentRegionAvail().x;
      ImDrawList* pdl = ImGui::GetWindowDrawList();
      const ImVec2 back = ImGui::GetCursorScreenPos();
      if (pinned) {  // a footer band in the panel's colour, so the rows pass under it
        pdl->AddRectFilled(ImVec2(at.x - theme::kS1, at.y - 3), ImVec2(at.x + w + theme::kS1, at.y + plusS + theme::kS1), P.surface900);
        pdl->AddLine(ImVec2(at.x, at.y - 3), ImVec2(at.x + w, at.y - 3), theme::withAlpha(P.line, 0.8f));
      }
      const ImVec2 c(std::round(at.x + w * 0.5f), std::round(at.y + plusS * 0.5f));
      devGeom.plusX = c.x, devGeom.plusY = c.y;
      ImGui::SetCursorScreenPos(ImVec2(c.x - plusS * 0.5f, at.y));
      const bool newPat = ui::IconButton("##newpat", ui::Icon::Plus, false, plusS, "New pattern: adds one after the last and selects it");
      gsf::live::item("picker/newPattern");
      if (pinned) a11ykeys::afterRows(ImGui::GetItemID());  // K-475
      if (newPat) {
        const ObjectId id = a.doc.addPattern(ops::nextPatternName(a.doc.song()));
        if (id) {
          st.pickerFind[0] = 0;  // K-645: the new pattern is seen
          setSource(a, {ClipKind::Pattern, id});
          st.pickerSel = {id};
          anchor = id;
          st.pickerFocus = true;
        }
      }
      if (pinned) {  // the band's sides take the clicks too (no row under them)
        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y - 3));
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton("##newpatband", ImVec2(w, plusS + 3));
        gsf::live::item("picker/newPatternBand");
        a11ytree::mouseOnly();  // K-475
      }
      if (pinned) ImGui::SetCursorScreenPos(back);
    };
    if (st.pickerTab == 0 && !rows.empty()) {
      const float sp = ImGui::GetStyle().ItemSpacing.y;
      const float top = ImGui::GetCursorScreenPos().y;
      const float end = top + static_cast<float>(rows.size()) * (rowH + sp) + 2;
      const float bottom = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y - ImGui::GetStyle().WindowPadding.y;
      if (end + plusS > bottom) {
        plusPinned = true;
        ImDrawList* pdl = ImGui::GetWindowDrawList();
        pdl->ChannelsSplit(2);  // the footer is drawn over the rows that follow
        pdl->ChannelsSetCurrent(1);
        plusButton(ImVec2(ImGui::GetCursorScreenPos().x, std::max(top, bottom - plusS)), true);
        pdl->ChannelsSetCurrent(0);
      }
    }
    const uint64_t pickRev = a.doc.revision();
    if (st.pickerTab == 0) {
      for (size_t i = 0, n = s.patterns.size(); i < n && a.doc.revision() == pickRev; ++i) {  // a menu's edit: the rest next frame
        const auto& p = s.patterns[i];
        if (searching && !found.count(p.id)) continue;
        ImGui::PushID(static_cast<int>(p.id));
        const ObjectId pid = p.id;
        pickerRow({ClipKind::Pattern, p.id}, p.name, p.color, "Click: current source \xC2\xB7 Ctrl / Shift+click: select several \xC2\xB7 drag into the playlist \xC2\xB7 double-click: edit \xC2\xB7 right-click: menu",
                  [&a, pid]() { patternSourceMenu(a, pid); });
        ImGui::PopID();
        ++shown;
      }
    } else if (st.pickerTab == 1) {
      for (size_t i = 0, n = s.channels.size(); i < n && a.doc.revision() == pickRev; ++i) {  // a menu's edit: the rest next frame
        const auto& ch = s.channels[i];
        if (!isAudioSource(ch) || (searching && !found.count(ch.id))) continue;
        ImGui::PushID(static_cast<int>(ch.id));
        const ObjectId cid = ch.id;
        pickerRow({ClipKind::Audio, ch.id}, ch.name, ch.color,
                  "Click: current source \xC2\xB7 Ctrl / Shift+click: select several \xC2\xB7 drag into the playlist \xC2\xB7 double-click: channel settings \xC2\xB7 right-click: menu",
                  [&a, cid]() { audioSourceMenu(a, cid); });
        ImGui::PopID();
        ++shown;
      }
    } else {
      for (size_t i = 0, n = s.automations.size(); i < n && a.doc.revision() == pickRev; ++i) {  // a menu's edit: the rest next frame
        const auto& ac = s.automations[i];
        if (searching && !found.count(ac.id)) continue;
        ImGui::PushID(static_cast<int>(ac.id));
        const ObjectId aid = ac.id;
        pickerRow({ClipKind::Automation, ac.id}, ac.name, ac.color,
                  "Click: current source \xC2\xB7 Ctrl / Shift+click: select several \xC2\xB7 drag into the playlist \xC2\xB7 double-click: edit \xC2\xB7 right-click: menu",
                  [&a, aid]() { automationSourceMenu(a, aid); });
        ImGui::PopID();
        ++shown;
      }
    }
    if (shown == 0 && searching) {  // K-645: and where it is found instead
      ImGui::Dummy(ImVec2(0, 4));
      ImGui::PushTextWrapPos(0);
      ImGui::TextColored(theme::vec(P.textFaint), "%s",
                         i18n::tr(st.pickerTab == 1 ? i18n::N_("No audio clip matches") : st.pickerTab == 2 ? i18n::N_("No automation matches") : i18n::N_("No pattern matches")));
      ImGui::PopTextWrapPos();
      ImGui::Dummy(ImVec2(0, 2));
      static const char* const names[] = {i18n::N_("Patterns"), i18n::N_("Audio clips"), i18n::N_("Automation")};
      for (int k = 0; k < 3; ++k) {
        const size_t n = k == st.pickerTab ? 0 : pickerRows(a, k).size();
        if (!n) continue;
        ImGui::PushID(k);
        const std::string label = std::string(i18n::tr(names[k])) + " (" + std::to_string(n) + ")##matchesIn";
        const bool go = ui::TextButton(label.c_str(), false, ImGui::GetContentRegionAvail().x, "Shows what matches in this list");
        gsf::live::item(("picker/matchesIn[#option:" + std::to_string(k) + "]").c_str());
        devGeom.elseX[k] = (ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f, devGeom.elseY[k] = (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f;
        if (go) st.pickerTab = k;
        ImGui::PopID();
        ImGui::Dummy(ImVec2(0, 2));
      }
    } else if (shown == 0) {
      ImGui::Dummy(ImVec2(0, 4));
      ImGui::PushTextWrapPos(0);
      ImGui::TextColored(theme::vec(P.textFaint), "%s",
                         st.pickerTab == 1 ? "No audio yet: drop samples from the browser onto the playlist"
                                           : st.pickerTab == 2 ? "No automation yet: right-click a control \xE2\x86\x92 Create automation clip"
                                                               : "No patterns");
      ImGui::PopTextWrapPos();
    }
    if (st.pickerTab == 0) {
      if (plusPinned) {
        ImGui::GetWindowDrawList()->ChannelsMerge();
        ImGui::Dummy(ImVec2(0, plusS + 4));  // scrolled to the end, the last row sits above the "+"
      } else {
        ImGui::Dummy(ImVec2(0, 2));
        plusButton(ImGui::GetCursorScreenPos(), false);
      }
    }
    ImGui::EndChild();  // K-645: the list
    const bool pickerHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByPopup);
    ImGui::EndChild();
    // J-97: browser items dropped on the picker become clip sources, as on the
    // rack's free area: samples / presets / instruments a new channel, MIDI a pattern.
    if (ImGui::BeginDragDropTarget()) {
      browserui::acceptFileDrop(a, browse::DropTarget::Rack, {});
      browserui::acceptPluginDrop(a, browse::DropTarget::Rack, {});
      ImGui::EndDragDropTarget();
    }
    ImGui::PopStyleVar(2);
    // J-82: a click anywhere else in the playlist takes the focus from the picker.
    if (!pickerHovered && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
        (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)))
      st.pickerFocus = false;
    // Divider between picker and arrangement.
    ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
    ImGui::GetWindowDrawList()->AddLine(ImVec2(r1.x, r0.y), ImVec2(r1.x, r1.y), P.line);
    ImGui::SameLine(0, 1);
  }

  // ---------------- arrangement canvas ----------------
  ImVec2 origin = ImGui::GetCursorScreenPos();
  ImVec2 avail = ImGui::GetContentRegionAvail();
  avail.x = std::max(avail.x, 120.0f);
  avail.y = std::max(avail.y, 100.0f);
  ImGui::InvisibleButton("##arr", avail, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  gsf::live::item("arrangement");  // K-482 H1: the canvas (its clips, tracks and ruler are drawn: virtual items, next)
  const ImGuiID arrId = ImGui::GetItemID();
  const ImRect arrRect(origin, ImVec2(origin.x + avail.x, origin.y + avail.y));
  const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  // Left to right: a slim vertical scroller, the track headers, the grid. Above
  // the headers: two rows of view buttons (FL's header corner); above the grid:
  // a slim horizontal scroller, then the ruler.
  const float vbarW = 10.0f, hbarH = 14.0f;
  const float headW = vbarW + (st.wideHeaders ? std::clamp(avail.x * 0.2f, 150.0f, 230.0f) : std::clamp(avail.x * 0.13f, 96.0f, 150.0f));
  // K-179: a thin meter lane on top of the ruler while the song has meter changes.
  const float laneH = meterui::laneHeight(s);
  // K-102: the song's chord lane under the ruler, shown once the song has a chord.
  const float chordH = harmonyui::laneHeight(a, s);
  const float rulerH = hbarH + 26.0f + laneH + chordH;
  const float rLaneY = origin.y + hbarH;  // meter lane top
  const float rY = rLaneY + laneH;        // ruler top (bar numbers, markers)
  const float fullX1 = origin.x + avail.x;
  const ImVec2 gMin(origin.x + headW, origin.y + rulerH), gMax(fullX1, origin.y + avail.y);
  const float rFoot = gMin.y - chordH;  // K-102: the ruler's foot (the chord lane runs from here to the grid)
  const float headX0 = origin.x + vbarW;  // the header column
  const float headX1 = gMin.x;
  const float vbarX0 = origin.x;            // the vertical scroller
  const float rowX0 = std::min(headX0, gMin.x), rowX1 = std::max(headX1, gMax.x);  // a whole track row, header and lane
  const int nTracks = static_cast<int>(s.tracks.size());
  // Per-track heights (relative to the zoomable track height): prefix offsets.
  // Tracks inside a folded group take no room.
  std::vector<char> folded(static_cast<size_t>(nTracks), 0);
  std::vector<int> groupDepth(static_cast<size_t>(nTracks), 0);
  for (int i = 0; i < nTracks; ++i) {
    const PlaylistTrack& t = s.tracks[static_cast<size_t>(i)];
    for (int k = 1; k <= t.groupSize && i + k < nTracks; ++k) {
      if (t.folded || folded[static_cast<size_t>(i)]) folded[static_cast<size_t>(i + k)] = 1;
      groupDepth[static_cast<size_t>(i + k)] = groupDepth[static_cast<size_t>(i)] + 1;
    }
  }
  auto rowScale = [&](int i) {
    return std::clamp(s.tracks[static_cast<size_t>(i)].height, 0.25f, 4.0f);
  };
  // K-123: take lanes under a track that shows them (one per take).
  std::vector<int> takeLaneN(static_cast<size_t>(nTracks), 0);
  for (int i = 0; i < nTracks; ++i)
    if (!folded[static_cast<size_t>(i)] && s.tracks[static_cast<size_t>(i)].takeLanes) takeLaneN[static_cast<size_t>(i)] = takes::laneCount(s, i);
  auto takeLaneH = [&](float h) { return std::round(std::clamp(h * 0.62f, 22.0f, 56.0f)); };
  auto layoutRows = [&](float h, std::vector<float>& ty) {
    ty.assign(static_cast<size_t>(nTracks) + 1, 0.0f);
    for (int i = 0; i < nTracks; ++i)
      ty[static_cast<size_t>(i) + 1] = ty[static_cast<size_t>(i)] +
          (folded[static_cast<size_t>(i)] ? 0.0f : std::round(h * rowScale(i))) +
          static_cast<float>(takeLaneN[static_cast<size_t>(i)]) * takeLaneH(h);
  };
  // Scroller drags (thumbs and, K-24, their ends: zoom), kept across frames.
  // 1 / 2: the vertical / horizontal thumb; 3 / 4: the vertical thumb's top /
  // bottom end; 5 / 6: the horizontal thumb's left / right end.
  static int barDrag = 0;
  static float barGrab = 0;     // pointer offset into the thumb (or from the grabbed end)
  static float barFixed = 0;    // ends: the screen position of the end that stays put
  static float barLen0 = 1;     // ends: the thumb's length at the grab
  static double barZ0 = 1;      // ends: the zoom at the grab (track height / px per tick)
  static smoothzoom::RowAnchor barRow;          // vertical ends: the content point held at the opposite edge
  static double barTick = 0;                    // horizontal ends: the tick held at the opposite edge
  static float barEdgePx = 0;                   //   and its offset from the grid's left
  const float gridH0 = gMax.y - gMin.y;
  // K-410: consume trackpad gestures for the playlist canvas once per frame.
  float pinchMag = 0.0f;
  ImVec2 pinchPos{};
  const bool hasPinch = gestureui::consumePinch(hovered, origin.x, origin.y, origin.x + avail.x, origin.y + avail.y, pinchMag, pinchPos);
  const bool pinchVert = hasPinch && io.KeyAlt && !io.KeyCtrl;
  const bool pinchHoriz = hasPinch && !pinchVert;
  ImVec2 smartPos{};
  const bool hasSmartZoom = gestureui::consumeSmartZoom(hovered, origin.x, origin.y, origin.x + avail.x, origin.y + avail.y, smartPos);
  float panDx = 0.0f, panDy = 0.0f;
  const bool hasPan2D = gestureui::consumePan2D(hovered, origin.x, origin.y, origin.x + avail.x, origin.y + avail.y, panDx, panDy);
  smoothzoom::Params zp;
  zp.smooth = scrollui::smoothZoom();
  // ---- K-24: vertical zoom (the track height), anchored ----
  // Alt+wheel keeps the track under the pointer and the point inside it still
  // (gliding like J-188's horizontal zoom; a trackpad's fractional Alt+scroll
  // 1:1); dragging an end of the vertical scroller holds the opposite edge;
  // a height written from outside (View menu) glides with the top row held.
  // The rows are laid out at the drawn height and the scroll follows the
  // anchor exactly (mixed heights, folded groups, automation lanes alike).
  // K-112b: until the person sets a height, each layout starts at its own default (the Tracks
  // layout's rows are lower, as its references draw them); applied when the layout changes.
  const bool heightSet = a.settings.getBool("ui.playlistTrackHeightSet");
  const float layoutH = playlistDefaultTrackHeight(false);
  {
    static int appliedFor = -1;
    if (!heightSet && appliedFor != 0) st.trackHeight = layoutH;
    appliedFor = 0;
  }
  {
    smoothzoom::RowGlide& vg = st.rowGlide;
    std::vector<float> ty;
    auto anchorAt = [&](float h, float px) {
      layoutRows(h, ty);
      return smoothzoom::rowAnchorAt(ty.data(), nTracks, h, static_cast<double>(px + st.scrollY), px);
    };
    const float held = st.trackHeight;
    const float drawn = vg.outside(held) ? vg.output() : held;
    if (vg.outside(held)) {
      vg.zoomTo(drawn, std::clamp(held, kTrackHMin, kTrackHMax), anchorAt(drawn, 0.0f), true, zp);
    } else if (vg.active() && st.scrollY != vg.scrollOut) {
      vg.setAnchor(anchorAt(drawn, static_cast<float>(vg.anchor().px)));  // scrolled from outside mid-glide: the glide moves along
    }
    // A plain scroll arriving mid-glide: the zoom is there at once and the scroll goes on from it.
    if (hasPan2D || (hovered && ((io.MouseWheel != 0 && !io.KeyCtrl && !io.KeyAlt) || io.MouseWheelH != 0 || ImGui::IsMouseDragging(ImGuiMouseButton_Middle))))
      vg.finish();
    if (hovered && io.MouseWheel != 0 && io.KeyAlt && !io.KeyCtrl) {
      const double to = std::clamp(vg.target(drawn) * std::pow(kRowZoomStep, static_cast<double>(io.MouseWheel)), static_cast<double>(kTrackHMin),
                                   static_cast<double>(kTrackHMax));
      const float py = gl::clampSafe(io.MousePos.y - gMin.y, 0.0f, gridH0);
      vg.zoomTo(drawn, to, anchorAt(drawn, py), smoothscroll::isNotch(io.MouseWheel), zp);
    }
    if (pinchVert) {
      const double to = std::clamp(vg.target(drawn) * gesture::pinchFactor(pinchMag), static_cast<double>(kTrackHMin), static_cast<double>(kTrackHMax));
      const float py = gl::clampSafe(pinchPos.y - gMin.y, 0.0f, gridH0);
      vg.zoomTo(drawn, to, anchorAt(drawn, py), false, zp);
    }
    if ((barDrag == 3 || barDrag == 4) && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      const float end = io.MousePos.y - barGrab;
      const float len = gl::clampSafe(barDrag == 4 ? end - barFixed : barFixed - end, kThumbMinV, std::max(kThumbMinV, gridH0));
      const double to = std::clamp(barZ0 * barLen0 / len, static_cast<double>(kTrackHMin), static_cast<double>(kTrackHMax));
      if (std::fabs(to - vg.target(drawn)) > 1e-4) vg.zoomTo(drawn, to, barRow, false, zp);
    }
    st.trackHeight = static_cast<float>(vg.step(drawn, io.DeltaTime, zp));
    // Remembered with the view (undo-free, like scrolling) once it settles.
    if (!vg.active() && barDrag != 3 && barDrag != 4) {
      if (!heightSet) {  // a height other than the layout's own is the person's from now on
        if (std::fabs(st.trackHeight - layoutH) > 1e-3) a.settings.set("ui.playlistTrackHeightSet", true);
      } else if (std::fabs(a.settings.getNumber("ui.playlistTrackHeight") - static_cast<double>(st.trackHeight)) > 1e-3) {
        a.settings.set("ui.playlistTrackHeight", static_cast<double>(st.trackHeight));
      }
    }
  }
  const float trackH = st.trackHeight;
  std::vector<float> trackY;
  layoutRows(trackH, trackY);
  const float totalH = trackY.back();
  // J-67: the range is enforced here for outside writes; the view's own drawn
  // position (a glide, an elastic overscroll) is left to scrollui::step below.
  const float maxScrollY = std::max(0.0f, totalH - (gMax.y - gMin.y)), maxScrollX = 1e9f;
  if (st.rowGlide.anchored()) {  // K-24: the anchored point back under the pointer (the range's edges hold)
    const smoothzoom::RowAnchor& an = st.rowGlide.anchor();
    st.scrollY = gl::clampSafe(static_cast<float>(smoothzoom::rowAnchorPos(trackY.data(), nTracks, trackH, an) - an.px), 0.0f, maxScrollY);
    st.rowGlide.scrollOut = st.scrollY;
  }
  scrollui::clampOuter(st.axY, st.scrollY, 0.0f, maxScrollY);
  // K-112c (C44-20): in Clips the arrangement starts where the live area (the clip grid's storage) ends.
  const Tick viewO = livelook::arrangementOrigin(a);
  {  // K-489: when the arrangement's start moves (a clip grid made, undone or removed), the view moves with it, so the
     // same bars of the song stay in view
    static Tick lastViewO = -1;
    if (lastViewO >= 0 && viewO != lastViewO) st.scrollX = std::max(0.0f, st.scrollX + static_cast<float>(viewO - lastViewO) * st.pxPerTick);
    lastViewO = viewO;
  }
  scrollui::clampOuter(st.axX, st.scrollX, static_cast<float>(viewO) * st.pxPerTick, maxScrollX);
  auto xOf = [&](Tick t) { return gMin.x + static_cast<float>(t) * st.pxPerTick - st.scrollX; };
  auto yOf = [&](int tr) { return gMin.y + trackY[static_cast<size_t>(gl::clampSafe(tr, 0, nTracks))] - st.scrollY; };
  // K-123: the take lanes' height under a track (after its automation lane), and one lane's.
  const float laneTH = takeLaneH(trackH);
  auto takesOf = [&](int tr) { return tr >= 0 && tr < nTracks ? static_cast<float>(takeLaneN[static_cast<size_t>(tr)]) * laneTH : 0.0f; };
  auto hOf = [&](int tr) {
    tr = gl::clampSafe(tr, 0, std::max(0, nTracks - 1));
    // K-123: less the take lanes; R08-10: less the open folder's header row
    return nTracks ? trackY[static_cast<size_t>(tr) + 1] - trackY[static_cast<size_t>(tr)] - takesOf(tr) : trackH;
  };
  devGeom.x0 = gMin.x - st.scrollX, devGeom.pxPerTick = st.pxPerTick, devGeom.valid = true;
  devGeom.trackTop.clear(), devGeom.trackH.clear(), devGeom.clips.clear(), devGeom.curves.clear(), devGeom.divots.clear();
  devGeom.dropTrack = -1;
  devGeom.renaming = -1;
  devGeom.dragBefore = -1;
  devGeom.headX0 = headX0, devGeom.headX1 = headX1;
  for (int i = 0; i < nTracks; ++i) devGeom.trackTop.push_back(yOf(i)), devGeom.trackH.push_back(hOf(i));
  auto tickAt = [&](float x) { return timeline::tickAtPx(x - gMin.x + st.scrollX, st.pxPerTick); };
  auto trackAt = [&](float y) {
    float yy = y - gMin.y + st.scrollY;
    auto it = std::upper_bound(trackY.begin(), trackY.end(), yy);
    int tr = gl::clampSafe(static_cast<int>(it - trackY.begin()) - 1, 0, std::max(0, nTracks - 1));
    return tr;
  };
  // ---- zoom: Ctrl+wheel at the pointer, PgUp/PgDn, Home = fit, toolbar buttons ----
  // J-188: the code below works on the logical zoom and scroll (where the
  // zooms end up, composing exactly as they always did); zoomEnd turns them
  // into this frame's drawn view, gliding with the point under the pointer
  // (or the anchor) held in place.
  scrollui::zoomBegin(st.zoomGlide, st.pxPerTick, st.scrollX);
  const float gridW = gMax.x - gMin.x;
  // K-519: the zoom goes out as far as the whole song (from the arrangement's start) with room past its
  // end; short songs keep the usual 1.5 px a beat. Kept for the toolbar's slider, drawn before this.
  const double farZ = timeline::songFarZoom(s, std::max<Tick>(0, clipCache(a).songLen - viewO), gridW);
  st.farZoom = farZ;
  const float playX = static_cast<float>(a.engine.position()) * st.pxPerTick - st.scrollX;
  const float keyAnchor = hovered && io.MousePos.x >= gMin.x ? io.MousePos.x - gMin.x
                          : (playX >= 0 && playX <= gridW ? playX : gridW * 0.5f);
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !io.WantTextInput) {
    if (keys::pressed("playlist.zoomIn")) st.zoomRequest *= 1.5f;
    if (keys::pressed("playlist.zoomOut")) st.zoomRequest /= 1.5f;
    if (keys::pressed("playlist.zoomFit")) st.fitRequest = true;
  }
  if (st.fitRequest) {
    Tick len = std::max<Tick>(clipCache(a).songLen - viewO, 4 * s.barTicks());
    st.pxPerTick = static_cast<float>(timeline::fitZoom(s, len + s.barTicks(), gridW, farZ));
    st.scrollX = static_cast<float>(viewO) * st.pxPerTick;
    st.fitRequest = false;
  }
  if (st.quickZoom > 0) {  // J-28: quick zooms (FL Zoom menu): 4 / 16 / 64 bars across the view
    const Tick bars = st.quickZoom == 1 ? 4 : st.quickZoom == 2 ? 16 : 64;
    const float playTick = static_cast<float>(a.engine.position());
    const Tick from = std::max<Tick>(0, static_cast<Tick>(playTick));  // K-193: bars of the meter map from the song position
    st.pxPerTick = static_cast<float>(timeline::fitZoom(s, std::max<Tick>(1, MeterMap(s).addBars(from, bars) - from), gridW));
    st.scrollX = std::max(0.0f, playTick * st.pxPerTick - gridW * 0.25f);
    st.quickZoom = 0;
  }
  if (st.zoomSelRequest) {  // zoom on the time selection, else on the selected clips
    std::pair<Tick, Tick> r{st.selStart, st.selEnd};
    if (r.second <= r.first) r = ops::clipsTimeRange(s, st.selected);
    if (r.second > r.first) {
      st.pxPerTick = static_cast<float>(timeline::fitZoom(s, r.second - r.first, gridW, farZ));
      st.scrollX = static_cast<float>(r.first) * st.pxPerTick;
    }
    st.zoomSelRequest = false;
  }
  if (st.zoomRequest != 1.0f) {
    timeline::zoomAt(s, st.pxPerTick, st.scrollX, st.zoomRequest, keyAnchor, farZ);
    st.zoomRequest = 1.0f;
  }
  // 0.7.8: the time zoom slider's drag: the zoom it shows, the song position held where it was at the
  // press (the middle of the view when it is out of sight), from the press's tick (never compounding).
  if (st.zoomSliderSet > 0) {
    const int fr = ImGui::GetFrameCount();
    if (st.zoomSliderFrame != fr - 1) {
      st.zoomSliderPx = playX >= 0 && playX <= gridW ? playX : gridW * 0.5f;
      st.zoomSliderTick = (static_cast<double>(st.zoomSliderPx) + static_cast<double>(st.scrollX)) / static_cast<double>(st.pxPerTick);
    }
    st.zoomSliderFrame = fr;
    const double z = timeline::clampZoom(s, st.zoomSliderSet, farZ);
    st.pxPerTick = static_cast<float>(z);
    st.scrollX = static_cast<float>(std::max(0.0, st.zoomSliderTick * z - static_cast<double>(st.zoomSliderPx)));
    st.zoomSliderSet = 0;
  }
  // K-24: over the track headers the zoom holds the grid's left edge (not a point left of it).
  const bool wheelZoom = hovered && io.MouseWheel != 0 && io.KeyCtrl;
  if (wheelZoom)
    timeline::zoomAt(s, st.pxPerTick, st.scrollX, std::pow(1.2, static_cast<double>(io.MouseWheel)), gl::clampSafe(io.MousePos.x - gMin.x, 0.0f, gridW), farZ);
  // K-410: trackpad pinch-to-zoom (1:1 anchored at pointer) and smart-zoom toggle (glided).
  if (pinchHoriz) {
    timeline::zoomAt(s, st.pxPerTick, st.scrollX, gesture::pinchFactor(pinchMag), gl::clampSafe(pinchPos.x - gMin.x, 0.0f, gridW), farZ);
  }
  if (hasSmartZoom) {
    const Tick len = std::max<Tick>(clipCache(a).songLen - viewO, 4 * s.barTicks());
    const float fitZ = static_cast<float>(timeline::fitZoom(s, len + s.barTicks(), gridW, farZ));
    const float minSx = static_cast<float>(viewO) * fitZ;
    // (No lower scroll bound here: one taken at the current zoom is wrong once the zoom changes; the
    // arrangement-start clamp below runs with the final zoom.)
    st.smartZoom.farPxPerTick = farZ;
    st.smartZoom.toggle(s, st.pxPerTick, st.scrollX, gl::clampSafe(smartPos.x - gMin.x, 0.0f, gridW), fitZ, minSx);
  }
  // K-24: an end of the horizontal scroller dragged: the thumb's length sets the zoom, the opposite edge's tick stays put (1:1).
  bool barZoom = false;
  if ((barDrag == 5 || barDrag == 6) && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    const float end = io.MousePos.x - barGrab;
    const float len = gl::clampSafe(barDrag == 6 ? end - barFixed : barFixed - end, kThumbMinH, std::max(kThumbMinH, gridW));
    const double z = timeline::clampZoom(s, barZ0 * barLen0 / len, farZ);
    st.pxPerTick = static_cast<float>(z);
    st.scrollX = static_cast<float>(std::max(0.0, barTick * z - barEdgePx));
    barZoom = true;
  }
  // K-24: a zoom this frame (or one set after the last frame was drawn, as the zoom tool's) is the person's: remembered
  // once it settles, below. The song's own range (the clamp) alone never writes it.
  static float zoomDrawn = -1.0f;  // the time zoom at the end of the last frame
  static bool zoomTouched = false;
  if (zoomDrawn >= 0.0f && st.pxPerTick != zoomDrawn) zoomTouched = true;
  st.pxPerTick = static_cast<float>(timeline::clampZoom(s, st.pxPerTick, farZ));
  // Auto scrolling: page along with the song position while the song plays
  // (not while the user drags or scrolls the view).
  if (a.engine.playing() && a.engine.mode() == PlayMode::Song && a.settings.getBool("ui.autoScroll") && !ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
      !ImGui::IsMouseDown(ImGuiMouseButton_Middle))
    st.scrollX = ops::followScroll(st.scrollX, static_cast<float>(a.engine.position()) * st.pxPerTick, gridW);

  // The engine loops playback inside the time selection: livelook::transportFrame.
  // A trackpad's Ctrl+scroll follows the fingers 1:1; wheel notches and every other zoom glide.
  // 0.7.8: the zoom slider's drag (and wheel over it) is there at once: a glide behind a fine drag felt springy.
  scrollui::zoomEnd(st.zoomGlide, st.pxPerTick, st.scrollX,
                    (wheelZoom && !smoothscroll::isNotch(io.MouseWheel)) || pinchHoriz || barZoom || st.zoomSliderFrame == ImGui::GetFrameCount());
  zoomDrawn = st.pxPerTick;
  if (zoomTouched && !st.zoomGlide.active() && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {  // K-24: remembered with the view, undo-free
    zoomTouched = false;
    if (std::fabs(a.settings.getNumber("ui.playlistZoom") - static_cast<double>(st.pxPerTick)) > 1e-7) a.settings.set("ui.playlistZoom", static_cast<double>(st.pxPerTick));
  }
  if (draglog::on() && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || st.zoomGlide.active()))  // 0.7.8: the drawn time zoom, each frame of a drag or glide
    draglog::note("plzoom px %.7f scroll %.3f keyanchor %.2f tick %.4f target %.7f glide %d", static_cast<double>(st.pxPerTick),
                  static_cast<double>(st.scrollX), static_cast<double>(st.zoomSliderFrame == ImGui::GetFrameCount() ? st.zoomSliderPx : keyAnchor),
                  (static_cast<double>(st.zoomSliderFrame == ImGui::GetFrameCount() ? st.zoomSliderPx : keyAnchor) + static_cast<double>(st.scrollX)) /
                      static_cast<double>(st.pxPerTick),
                  st.zoomGlide.active() ? st.zoomGlide.targetZoom() : static_cast<double>(st.pxPerTick), st.zoomGlide.active() ? 1 : 0);
  if (viewO > 0) st.scrollX = std::max(st.scrollX, static_cast<float>(viewO) * st.pxPerTick);  // C44-20: never left of the arrangement's start
  // ---- snapping: the visible grid (Line/Cell) or a fixed size; Alt inverts ----
  Tick visGrid = timeline::visibleGrid(s, st.pxPerTick);
  // hunt-clips-1119: Alt there selects time inside a clip in Clips; that selection keeps to the grid.
  SnapGrid snapG = timeline::snapGrid(s, st.snap, st.pxPerTick, io.KeyAlt && !(cg.kind == ClipGesture::TimeSel && cg.altTime));
  st.effGrid = timeline::snapGrid(s, st.snap, st.pxPerTick, false);
  livelook::editGrid(a, 0, st.snap, st.pxPerTick, visGrid, snapG, st.effGrid);  // grid2-1118: Clips' Cmd+1 .. 5
  const MeterMap mm(s);  // K-179: song time follows the meter changes
  {  // K-475 A5: the keyboard cursor (track x bar) while the arrangement has keyboard focus: arrows move it,
     // Enter places the current pattern there, Delete removes the clip there, Ctrl/Cmd+Left/Right moves it a bar
     // (Ctrl/Cmd+Up/Down a track); Space still plays. Each change is one ordinary undo step.
    static a11y::ClipCell kbCell;
    auto trackLocked = [&](int tr) { return tr >= 0 && tr < nTracks && s.tracks[static_cast<size_t>(tr)].locked; };
    const a11ykeys::GridInput kb = a11ykeys::gridKeys(arrId, arrRect.Min, arrRect.Max, true);
    a11ytree::nodeAt(arrId, arrRect.Min, arrRect.Max, a11y::Role::Grid, i18n::tr("Arrangement"));  // K-475 A6
    if (kb.focused && nTracks > 0) {
      const int bars = static_cast<int>(std::max<int64_t>(1, mm.barIndex(std::max<Tick>(1, s.lengthTicks())) + 8));
      kbCell.track = gl::clampSafe(kbCell.track, 0, nTracks - 1), kbCell.bar = gl::clampSafe(kbCell.bar, 0, bars - 1);
      auto clipAt = [&](const a11y::ClipCell& c) -> const Clip* {
        const Tick t = mm.barStart(c.bar);
        for (const Clip& cl : s.playlist)
          if (cl.track == c.track && t >= cl.start && t < cl.start + std::max<Tick>(1, s.clipLength(cl))) return &cl;
        return nullptr;
      };
      if (kb.has) {
        using K = a11y::GridKey;
        const Clip* under = clipAt(kbCell);
        if (kb.key == K::Enter) {
          if (under) st.selected = {under->id};
          else if (a.curPattern != kNoId && !trackLocked(kbCell.track))
            if (const ObjectId id = a.doc.addClip(a.curPattern, kbCell.track, mm.barStart(kbCell.bar))) st.selected = {id};
        } else if (kb.key == K::Delete) {
          if (under && !trackLocked(under->track)) a.doc.removeClip(under->id), st.selected.clear();
        } else if (kb.key == K::MoveLeft || kb.key == K::MoveRight || kb.key == K::MoveUp || kb.key == K::MoveDown) {
          if (under && !trackLocked(under->track)) {
            const int dt = kb.key == K::MoveUp ? -1 : kb.key == K::MoveDown ? 1 : 0, db = kb.key == K::MoveLeft ? -1 : kb.key == K::MoveRight ? 1 : 0;
            const int tr = gl::clampSafe(under->track + dt, 0, nTracks - 1);
            const Tick st0 = std::max<Tick>(0, mm.addBars(under->start, db));
            const ObjectId id = under->id;
            if (!trackLocked(tr) && a.doc.moveClip(id, tr, st0)) kbCell.track = tr, kbCell.bar = static_cast<int>(mm.barIndex(st0)), st.selected = {id};
          }
        } else {
          a11y::playlistMove(kbCell, kb.key, nTracks, bars);
        }
        // keep the cell in view
        const float cx0 = xOf(mm.barStart(kbCell.bar)), cx1 = xOf(mm.barStart(kbCell.bar + 1)), cy0 = yOf(kbCell.track), cy1 = cy0 + hOf(kbCell.track);
        if (cx0 < gMin.x) st.scrollX -= gMin.x - cx0;
        else if (cx1 > gMax.x) st.scrollX += cx1 - gMax.x;
        if (cy0 < gMin.y) st.scrollY -= gMin.y - cy0;
        else if (cy1 > gMax.y) st.scrollY += cy1 - gMax.y;
      }
      const Clip* now = clipAt(kbCell);
      kbCell.id = now ? static_cast<uint32_t>(now->id) : 0u;
      a11ykeys::setGridSummary(a11y::describeClip(kbCell, now ? clipName(s, *now) : std::string()));
      ImDrawList* fg = ImGui::GetForegroundDrawList(ImGui::GetWindowViewport());
      fg->PushClipRect(gMin, gMax, true);
      fg->AddRect(ImVec2(xOf(mm.barStart(kbCell.bar)), yOf(kbCell.track)), ImVec2(xOf(mm.barStart(kbCell.bar + 1)), yOf(kbCell.track) + hOf(kbCell.track)),
                  pal().focus, 0, 0, std::max(2.0f, std::round(2.0f * ImGui::GetFontSize() / theme::kFontBody)));
      fg->PopClipRect();
    }
  }
  auto snapPos = [&](Tick t) { return timeline::snapTick(mm, t, snapG, st.snap); };

  // J-67: wheel / trackpad input goes through the smooth scroller: notches
  // glide a whole track (or 80 px) and land on it, trackpad deltas stay 1:1,
  // the edges stretch a little and spring back instead of jumping.
  float wheelX = 0, wheelY = 0;
  bool notchX = false, notchY = false;
  if (hasPan2D) {
    wheelX += panDx;
    wheelY += panDy;
    notchX = notchY = false;
  } else {
    if (hovered && io.MouseWheel != 0) {
      if (io.KeyCtrl) {
        // zoomed above (J-188)
      } else if (io.KeyAlt) {
        // the track height, zoomed above (K-24)
      } else if (io.KeyShift) {
        wheelX -= io.MouseWheel * 80;
        notchX = smoothscroll::isNotch(io.MouseWheel);
      } else {
        wheelY -= io.MouseWheel * trackH;
        notchY = smoothscroll::isNotch(io.MouseWheel);
      }
    }
    if (hovered && io.MouseWheelH != 0) {
      wheelX -= io.MouseWheelH * 80;
      notchX = smoothscroll::isNotch(io.MouseWheelH);
    }
  }
  if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
    wheelX -= io.MouseDelta.x;
    wheelY -= io.MouseDelta.y;
    notchX = notchY = false;
  }
  scrollui::step(st.axX, st.scrollX, wheelX, notchX, 0.0f, maxScrollX);
  scrollui::step(st.axY, st.scrollY, wheelY, notchY, 0.0f, maxScrollY);
  devGeom.x0 = gMin.x - st.scrollX, devGeom.pxPerTick = st.pxPerTick;  // J-188: as drawn this frame (zoom and scroll settled)
  if (canchor::collecting()) {  // J-111d: collaborators' pointers in song time and tracks
    const float pxT = std::max(1e-6f, st.pxPerTick);
    canchor::publish(canchor::PlaylistRuler, 0, 0, ImVec2(gMin.x - st.scrollX, origin.y), ImVec2(pxT, rulerH), ImVec2(gMin.x, origin.y),
                     ImVec2(gMax.x, gMin.y));
    for (int tr = trackAt(gMin.y); tr < nTracks && yOf(tr) < gMax.y; ++tr) {
      const float y = yOf(tr), h = hOf(tr);
      if (h < 1) continue;  // folded into its group
      const uint32_t k = static_cast<uint32_t>(tr);
      canchor::publish(canchor::PlaylistTrack, k, 0, ImVec2(gMin.x - st.scrollX, y), ImVec2(pxT, h), ImVec2(gMin.x, std::max(y, gMin.y)),
                       ImVec2(gMax.x, std::min(y + h, gMax.y)));
      const float hx0 = origin.x, hx1 = gMin.x;
      canchor::publish(canchor::PlaylistHeader, k, 0, ImVec2(hx0, y), ImVec2(headW, h), ImVec2(hx0, std::max(y, gMin.y)),
                       ImVec2(hx1, std::min(y + h, gMax.y)));
    }
  }

  // Background & grid: alternate bar shading, then track separators and bar/beat lines.
  // K-276: every time edge (clip, grid line, bar shading) is snapped once to a device pixel
  // (PixelGrid.h), so touching clips show one gap at every zoom and interface scale and meet the lines.
  const float dpp = pixelgrid::frameScale();
  auto snapX = [&](Tick t) { return pixelgrid::edge(xOf(t), dpp); };
  auto vline = [&](float x, float y0, float y1, ImU32 c) {  // a grid line: one crisp device column (or more) at x's edge
    const pixelgrid::Span l = pixelgrid::line(x, dpp);
    dl->AddRectFilled(ImVec2(l.x0, y0), ImVec2(l.x1, y1), c);
  };
  dl->PushClipRect(gMin, gMax, true);
  const ImU32 well = P.well;
  const ImU32 lineBar = P.gridBar, lineBeat = P.gridBeat;
  dl->AddRectFilled(gMin, gMax, well);
  const Tick barT = std::max<Tick>(1, s.barTicks()), beatT = std::max<Tick>(1, s.beatTicks());
  // Alternate bar shading (every other bar a step lighter), like the reference grid. K-179: real
  // bars of the meter map (each section's own bar length).
  if (mm.constant()) {
    for (Tick t = snapDown(std::max<Tick>(0, tickAt(gMin.x)), barT); xOf(t) < gMax.x; t += barT)
      if ((t / barT) % 2 == 1) dl->AddRectFilled(ImVec2(snapX(t), gMin.y), ImVec2(snapX(t + barT), gMax.y), theme::withAlpha(P.paper, P.dark ? 0.035f : 0.018f));
  } else {
    for (int64_t b = mm.barIndex(std::max<Tick>(0, tickAt(gMin.x))); xOf(mm.barStart(b)) < gMax.x; ++b)
      if (b % 2 == 1)
        dl->AddRectFilled(ImVec2(snapX(mm.barStart(b)), gMin.y), ImVec2(snapX(mm.barStart(b + 1)), gMax.y), theme::withAlpha(P.paper, P.dark ? 0.035f : 0.018f));
  }
  for (int tr = trackAt(gMin.y); tr < nTracks && yOf(tr) < gMax.y; ++tr) {  // track separators, on the rows' snapped edges
    const pixelgrid::Span l = pixelgrid::line(yOf(tr) + hOf(tr), dpp);
    dl->AddRectFilled(ImVec2(gMin.x, l.x0), ImVec2(gMax.x, l.x1), P.gridBar);
  }
  {
    // Lines at the visible grid: bars strongest, then beats, then finer subdivisions.
    const ImU32 fine = theme::withAlpha(lineBeat, 0.45f);
    // GitHub #58: a fixed snap finer than a beat (triplets, dotted values, tuplets) draws its own
    // lines below the beat, so what clips snap to can be seen.
    const bool ownLines = timeline::drawsSnapLines(mm, st.snap, st.pxPerTick);
    const Tick lineGrid = ownLines ? std::max(visGrid, beatT) : visGrid;
    if (mm.constant()) {
      for (Tick t = snapDown(std::max<Tick>(0, tickAt(gMin.x)), lineGrid); xOf(t) < gMax.x; t += lineGrid) {
        ImU32 c = t % barT == 0 ? lineBar : t % beatT == 0 ? lineBeat : fine;
        vline(xOf(t), gMin.y, gMax.y, c);
      }
    } else {  // K-179: lines of the meter map; compound groups (the 4th eighth in 6/8) between bar and beat
      const ImU32 group = theme::mix(lineBeat, lineBar, 0.45f);
      timeline::forEachLine(mm, std::max<Tick>(0, tickAt(gMin.x)), tickAt(gMax.x) + 1, lineGrid, [&](Tick t, int k) {
        const ImU32 c = k == timeline::kLineBar ? lineBar : k == timeline::kLineGroup ? group : k == timeline::kLineBeat ? lineBeat : fine;
        vline(xOf(t), gMin.y, gMax.y, c);
      });
    }
    if (ownLines)
      timeline::forEachLine(mm, std::max<Tick>(0, tickAt(gMin.x)), tickAt(gMax.x) + 1, snapSize(mm, st.snap), [&](Tick t, int k) {
        if (k == timeline::kLineFine) vline(xOf(t), gMin.y, gMax.y, fine);
      });
  }
  // Markers: faint full-height lines (labels in the ruler).
  for (const auto& mk : s.markers) {
    float x = std::round(xOf(mk.pos));
    if (x >= gMin.x && x <= gMax.x) dl->AddLine(ImVec2(x, gMin.y), ImVec2(x, gMax.y), theme::withAlpha(P.textDim, 0.35f));
  }
  // Live area: clips before its end are launched by hand (live mode).
  const bool liveMode = a.engine.mode() == PlayMode::Live;
  if (viewO == 0 && s.live.areaEnd > 0 && xOf(0) < gMax.x) {  // (in Clips the live area is the clip grid, not shown here)
    float lx1 = std::min(gMax.x, xOf(s.live.areaEnd));
    dl->AddRectFilled(ImVec2(std::max(gMin.x, xOf(0)), gMin.y), ImVec2(lx1, gMax.y), theme::withAlpha(P.paper, liveMode ? 0.05f : 0.03f));
    if (lx1 < gMax.x) dl->AddLine(ImVec2(std::round(lx1), gMin.y), ImVec2(std::round(lx1), gMax.y), P.lineStrong, 2.0f);
  }
  // Time selection: tinted band across the tracks. J-67: its edges glide
  // between grid lines while dragged (smooth motion, like clip moves).
  const bool selGlide = cg.kind == ClipGesture::TimeSel && snapG > 1;
  const float selX0 = gMin.x + static_cast<float>(scrollui::glide(0x504C53454C41ull, static_cast<double>(st.selStart), selGlide, 0.5)) * st.pxPerTick - st.scrollX;
  const float selX1 = gMin.x + static_cast<float>(scrollui::glide(0x504C53454C42ull, static_cast<double>(st.selEnd), selGlide, 0.5)) * st.pxPerTick - st.scrollX;
  if (st.selEnd > st.selStart)
    dl->AddRectFilled(ImVec2(std::max(gMin.x, selX0), gMin.y), ImVec2(std::min(gMax.x, selX1), gMax.y), theme::withAlpha(P.accent, 0.07f));
  // Song end shading.
  const ClipCache& ccache = clipCache(a);
  const Tick songLen = ccache.songLen;
  if (songLen > 0 && xOf(songLen) < gMax.x)
    dl->AddRectFilled(ImVec2(std::max(gMin.x, xOf(songLen)), gMin.y), gMax, theme::withAlpha(P.surface950, 0.35f));
  // Clips.
  ObjectId hoverClip = kNoId, hoverMenuGlyph = kNoId;
  ParamId hoverCurve{kNoId, 0};  // J-173: the pattern automation curve under the pointer on hoverClip
  clipheader::Zone hoverZone = clipheader::Zone::None;  // J-142: where on hoverClip the pointer is
  bool hoverEdge = false, hoverLeftEdge = false, hoverBody = false;
  // Audio clip fade handles (J-8; J-38: tension handles, crossfade partners):
  // 1 = fade-in length, 2 = fade-out length, 3 = fade-in tension, 4 = fade-out tension.
  static ObjectId fadeDragClip = kNoId;
  static int fadeDragKind = 0;
  static Tick fadeToolT0 = -1;  // R07-04: the Fade tool's press (the fade is the span dragged over), -1: a handle drag
  static float fadeDragT0 = 0, fadeDragY0 = 0;
  static ObjectId fadeDragMirror = kNoId;  // tension: the crossfade partner whose opposite edge mirrors it
  ObjectId fadeHoverClip = kNoId;
  int fadeHoverKind = 0;
  ObjectId fadeHoverMirror = kNoId;
  // J-79: the volume line of an audio clip (shown with the fade handles): a
  // bar at the bottom middle, dragged up / down for the clip's gain in dB.
  struct GainLine {
    ObjectId clip = kNoId;
    float x0 = 0, x1 = 0;    // the clip (the faint line runs across it)
    float hx0 = 0, hx1 = 0;  // the handle (bottom middle of the visible part)
    float y = 0;
    bool hotClip = false;    // K-414: clip itself hovered or being dragged
  };
  static std::vector<GainLine> gainLines;
  gainLines.clear();
  static ObjectId gainDragClip = kNoId;
  static float gainDragY0 = 0;
  static clipgain::Drag gainDrag;
  // The waveform of a clip whose gain just changed glides to its new height (J-67).
  static ObjectId gainGlideClip = kNoId;
  static double gainGlideDb = 0;
  if (gainGlideClip != kNoId) {
    const Clip* gc = s.clip(gainGlideClip);
    const double target = gc ? std::max(clipgain::kMinDb - 0.1, clipgain::toDb(gc->gain)) : 0.0;
    gainGlideDb = scrollui::smoothSnap() ? smooth::approach(gainGlideDb, target, io.DeltaTime, smooth::kBarTau) : target;
    if (!gc || (std::fabs(gainGlideDb - target) < 0.01 && gainDragClip != gainGlideClip)) gainGlideClip = kNoId;
  }
  int hoverPoint = -1, hoverHandle = -1;
  // Automation clip being edited: drawn from the live document (edits apply as they happen).
  // J-37: clips under a snapped drag glide between grid cells (drawing only);
  // free dragging (snap off, Alt, free grid at max zoom) follows the pointer.
  const double animNow = ImGui::GetTime();
  const bool animSnap = scrollui::smoothSnap() && snapG > 1;
  const double animEpsTick = 0.25 / std::max(1e-6, static_cast<double>(st.pxPerTick));  // a quarter pixel
  auto xOfD = [&](double t) { return gMin.x + static_cast<float>(t * static_cast<double>(st.pxPerTick)) - st.scrollX; };
  static std::vector<DrawnClip> drawn;
  drawn.clear();
  // J-38: the empty grid redrawn under a clip where it lies over another clip
  // (the clip beneath stops showing through; the grid lines stay).
  auto gridPatch = [&](float x0, float x1, float y0, float y1) {
    x0 = std::max(x0, gMin.x), x1 = std::min(x1, gMax.x), y0 = std::max(y0, gMin.y), y1 = std::min(y1, gMax.y);
    if (x1 - x0 < 0.5f || y1 - y0 < 0.5f) return;
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), well);
    const ImU32 fine = theme::withAlpha(lineBeat, 0.45f);
    if (!mm.constant()) {  // K-193: the meter map's bars and lines, as the grid behind
      for (int64_t b = mm.barIndex(std::max<Tick>(0, tickAt(x0))); xOf(mm.barStart(b)) < x1; ++b)
        if (b % 2 == 1)
          dl->AddRectFilled(ImVec2(std::max(x0, snapX(mm.barStart(b))), y0), ImVec2(std::min(x1, snapX(mm.barStart(b + 1))), y1),
                            theme::withAlpha(P.paper, P.dark ? 0.035f : 0.018f));
      const ImU32 group = theme::mix(lineBeat, lineBar, 0.45f);
      timeline::forEachLine(mm, std::max<Tick>(0, tickAt(x0)), tickAt(x1) + 1, visGrid, [&](Tick t, int k) {
        const ImU32 c = k == timeline::kLineBar ? lineBar : k == timeline::kLineGroup ? group : k == timeline::kLineBeat ? lineBeat : fine;
        if (snapX(t) >= x0) vline(xOf(t), y0, y1, c);
      });
      return;
    }
    for (Tick t = snapDown(std::max<Tick>(0, tickAt(x0)), barT); xOf(t) < x1; t += barT)
      if ((t / barT) % 2 == 1)
        dl->AddRectFilled(ImVec2(std::max(x0, snapX(t)), y0), ImVec2(std::min(x1, snapX(t + barT)), y1), theme::withAlpha(P.paper, P.dark ? 0.035f : 0.018f));
    for (Tick t = snapDown(std::max<Tick>(0, tickAt(x0)), visGrid); xOf(t) < x1; t += visGrid)
      if (snapX(t) >= x0) vline(xOf(t), y0, y1, t % barT == 0 ? lineBar : t % beatT == 0 ? lineBeat : fine);
  };
  // J-38: a fade curve over [xa, xb]: full level at yt, silence at yb. Fade-ins
  // rise left to right, fade-outs fall. `pts` receives kFadePts points.
  constexpr int kFadePts = 25;
  auto fadePath = [&](float xa, float xb, float yt, float yb, const EdgeFade& e, bool in, ImVec2* pts) {
    for (int k = 0; k < kFadePts; ++k) {
      const float f = static_cast<float>(k) / static_cast<float>(kFadePts - 1);
      const double g = fadeGain(in ? f : 1.0 - f, e.shape, e.tension);
      pts[k] = ImVec2(xa + (xb - xa) * f, yb - (yb - yt) * static_cast<float>(g));
    }
  };
  // J-118: the faint fade curves of a blended crossfade (in the clip's content colour).
  auto xfCurve = [&](ImU32 ink) { return theme::withAlpha(P.dark ? theme::mix(ink, P.paper, 0.35f) : theme::mix(ink, P.ink, 0.25f), 0.55f); };
  static const ClipFades kNoFades{};
  // Shade above the curve (the part the fade removes), then the curve itself.
  // PL-1118: the shade is one triangle strip with shared vertices and no
  // anti-aliased fringe: one quad per segment (each with its own soft edge)
  // doubled the alpha along every seam, a grid of stripes across the fade.
  // The curve, drawn anti-aliased on top, gives the shade its smooth edge.
  auto drawFade = [&](const ImVec2* pts, float yt, ImU32 shade, ImU32 line, float thick) {
    if ((shade & IM_COL32_A_MASK) != 0) {
      const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
      dl->PrimReserve(6 * (kFadePts - 1), 2 * kFadePts);
      const ImDrawIdx base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
      for (int k = 0; k < kFadePts; ++k) {
        dl->PrimWriteVtx(ImVec2(pts[k].x, yt), uv, shade);
        dl->PrimWriteVtx(ImVec2(pts[k].x, std::max(pts[k].y, yt)), uv, shade);
      }
      for (int k = 0; k + 1 < kFadePts; ++k) {
        const ImDrawIdx i = static_cast<ImDrawIdx>(base + 2 * k);
        dl->PrimWriteIdx(i);
        dl->PrimWriteIdx(static_cast<ImDrawIdx>(i + 1));
        dl->PrimWriteIdx(static_cast<ImDrawIdx>(i + 2));
        dl->PrimWriteIdx(static_cast<ImDrawIdx>(i + 1));
        dl->PrimWriteIdx(static_cast<ImDrawIdx>(i + 3));
        dl->PrimWriteIdx(static_cast<ImDrawIdx>(i + 2));
      }
    }
    dl->AddPolyline(pts, kFadePts, line, ImDrawFlags_None, thick);
  };
  // Fade handles of the hovered clip (and of the crossfade partner under it).
  struct FadeHandle {
    ObjectId clip;
    int kind;
    ImVec2 pos;
    ObjectId mirror;
  };
  std::vector<FadeHandle> fadeHandles;
  // K-26: the parts of clips beneath that show through the clip being drawn
  // (drawn list index, visible x span, depth: 0 the layer right under it,
  // 1 a layer further down), and the spans already given to a layer.
  struct Ghost {
    size_t k;
    float x0, x1;
    int depth;
  };
  static std::vector<Ghost> ghosts;
  static std::vector<std::pair<float, float>> ghostCover;
  // K-26: a clip beneath, seen through the body of the clip lying on it over
  // [x0, x1]: its content in its own ink (notes and steps, waveform,
  // automation curve), dimmed by depth. No wash of its colour: the grid
  // lines seen through the top clip keep one brightness, overlap or not.
  // Drawn on the top clip's body, under the top clip's own content and title.
  auto drawGhost = [&](const DrawnClip& p, float x0, float x1, int depth, float bodyY0, float bodyY1, float dim) {
    const float y0 = std::max({bodyY0, p.body, gMin.y}), y1 = std::min({bodyY1, p.y1, gMax.y});
    if (x1 - x0 < 0.5f || y1 - y0 < 2.0f) return;
    const float k = (depth == 0 ? 1.0f : 0.5f) * dim;
    const float inkA = (P.dark ? 0.50f : 0.46f) * k;
    const ImU32 ghostInk = theme::withAlpha(p.ink, inkA);
    dl->PushClipRect(ImVec2(x0, y0), ImVec2(x1, y1), true);
    const ImVec2 pb0(p.x0 + 3, p.body + 2), pb1(p.x1 - 3, p.y1 - 3);
    const Clip& c = p.clip;
    if (c.kind == ClipKind::Pattern) {
      if (const Pattern* pat = s.pattern(c.pattern))
        if (st.patternPreview != 2 || pat->automation.empty())
          drawClipPreview(dl, s, *pat, pb0, pb1, p.len, c.offset, p.loop, p.loopFrom, ghostInk, x0, x1, true);
    } else if (c.kind == ClipKind::Audio) {
      if (pb1.y - pb0.y > 4)
        if (const Channel* pch = s.channel(c.source)) drawClipWave(dl, s, *pch, c, tempoMap, pb0, pb1, p.clipX0, st.pxPerTick, x0, x1, ghostInk);
    } else if (c.kind == ClipKind::Automation && pb1.y - pb0.y > 6) {
      if (const AutomationClip* ac = s.automation(c.source)) {
        const AutoGeom g = withOwnLoop(AutoGeom{pb0, pb1, p.clipX0, st.pxPerTick, c.start, c.offset, p.len}, c);
        AutomationClip scratch;
        drawAutomation(dl, shownCurve(*ac, c, scratch), g, x0, x1, ghostInk, theme::withAlpha(p.ink, 0.06f * k), false, -1, -1, ghostInk);
      }
    }
    dl->PopClipRect();
    // (Its edges: the J-38 dashed outline drawn after every clip.)
  };
  // K-123: takes recorded as lanes (a take group on one track): the track's row shows the comp only,
  // the muted takes show in the lanes. A group spread over tracks (the earlier layout) draws as before.
  std::map<ObjectId, int> takeGroupTrack;  // group -> its track (-1: spread)
  for (const Clip& c : s.playlist)
    if (c.takeGroup != kNoId) {
      auto [it, fresh] = takeGroupTrack.emplace(c.takeGroup, c.track);
      if (!fresh && it->second != c.track) it->second = -1;
    }
  auto hiddenTake = [&](const Clip& c) {
    if (c.takeGroup == kNoId || !c.muted) return false;
    const auto it = takeGroupTrack.find(c.takeGroup);
    return it != takeGroupTrack.end() && it->second >= 0;
  };
  auto drawClip = [&](size_t ci) {
    if (!ccache.valid[ci]) return;
    const Clip& lc = s.playlist[ci];  // logical clip (what the document holds)
    if (hiddenTake(lc)) return;
    if (viewO > 0 && lc.start < viewO) return;  // N48-06: a slot clip (a long one's tail too) is the grid's, never the arrangement's
    Tick len = ccache.len[ci];
    float x0 = xOf(lc.start), x1 = xOf(lc.start + len), y = yOf(lc.track), th = hOf(lc.track);
    Clip animClip;
    const Clip* cp = &lc;
    const bool gliding = !clipAnim.empty() && clipAnim.contains(lc.id);
    if (gliding) {
      const double secPerTick = 60.0 / (std::max(1.0, tempoMap.bpmAt(static_cast<double>(lc.start))) * std::max(1, s.ppq));
      const smooth::Tracker<4>::Vec eps{animEpsTick, animEpsTick, 0.01, lc.kind == ClipKind::Audio && !lc.loop ? animEpsTick * secPerTick : animEpsTick};
      const auto v = clipAnim.follow(lc.id, clipAnimValues(lc, len), animNow, animSnap, eps);
      animClip = lc;
      animClip.start = static_cast<Tick>(std::llround(v[0]));
      len = std::max<Tick>(1, static_cast<Tick>(std::llround(v[1])) - animClip.start);
      if (lc.kind == ClipKind::Audio && !lc.loop) animClip.audioStart = v[3];
      else animClip.offset = static_cast<Tick>(std::llround(v[3]));
      x0 = xOfD(v[0]), x1 = std::max(x0 + 1.0f, xOfD(v[1]));
      const int tr0 = gl::clampSafe(static_cast<int>(std::floor(v[2])), 0, std::max(0, nTracks - 1));
      const int tr1 = std::min(tr0 + 1, std::max(0, nTracks - 1));
      const float f = std::clamp(static_cast<float>(v[2] - tr0), 0.0f, 1.0f);
      y = yOf(tr0) + (yOf(tr1) - yOf(tr0)) * f;
      th = hOf(tr0) + (hOf(tr1) - hOf(tr0)) * f;
      cp = &animClip;
    }
    const Clip& c = *cp;  // drawn clip
    if (x1 < gMin.x || x0 > gMax.x || y + th < gMin.y || y > gMax.y || th < 1) return;
    bool sel = st.selected.count(c.id) > 0;
    const bool livePlaying = liveMode && a.engine.liveActive(c.track) == c.id;
    const bool liveWaiting = liveMode && a.engine.liveQueued(c.track) == c.id;
    bool muted = c.muted || (c.track < nTracks && s.tracks[static_cast<size_t>(c.track)].muted);
    ImU32 base = theme::rgb(ccache.color[ci]);
    // Clip: translucent colour body (J-37: see-through, so the grid shows), a
    // more opaque title bar with the name, a crisp rim; selected clips get a lit
    // rim. Over the empty grid the composite matches the J-13 palette (body ~58 %
    // towards the well, title bar ~8 %).
    const float bodyA = muted ? 0.60f : 0.74f, headA = muted ? 0.80f : 0.90f;
    const ImU32 headSolid = theme::mix(base, P.well, muted ? 0.56f : 0.0f);  // title text contrast
    const ImU32 body = theme::withAlpha(theme::mix(base, P.well, muted ? 0.75f : 0.43f), bodyA);
    const ImU32 head = theme::withAlpha(headSolid, headA);
    const ImU32 rim = sel ? P.hot : theme::mix(base, P.ink, muted ? 0.7f : 0.45f);
    const float clipR = theme::radiusSm();
    // K-276: the clip box from the snapped time edges, 1 px in on every side (PixelGrid.h): touching
    // clips are always the same distance apart, and a tiny clip keeps one pixel without covering the next.
    const pixelgrid::Span spanX = pixelgrid::block(x0, x1, dpp, 1.0f, 1.0f),
                          spanY = pixelgrid::block(y, y + th, dpp);
    ImVec2 a0(spanX.x0, spanY.x0), a1(spanX.x1, spanY.x1);
    const float headH = clipBox(y, th, dpp).headH;
    // J-38: fades as they play (automatic crossfades included).
    const ClipFades& fd = c.kind == ClipKind::Audio && ci < ccache.fades.size() ? ccache.fades[ci] : kNoFades;
    const double sec0 = tempoMap.secondsAt(static_cast<double>(c.start));
    const double dur = tempoMap.secondsAt(static_cast<double>(c.start + len)) - sec0;
    auto xAtSec = [&](double sec) { return xOfD(tempoMap.tickAtSeconds(sec0 + sec)); };
    FadeGeom fg;
    fg.in = fd.in, fg.out = fd.out;
    fg.inXa = a0.x, fg.inXb = std::min(xAtSec(fd.in.len), a1.x);
    fg.outXa = std::max(xAtSec(dur - fd.out.len), a0.x), fg.outXb = a1.x;
    // J-118: a crossfade with the clip beneath (its partner, ending inside
    // this clip): the overlap shows both clips blended by their fade levels,
    // one joined cell.
    int xfBelow = -1;
    if (c.kind == ClipKind::Audio && fd.in.crossfade && fd.in.partner != kNoId && !gliding) {
      int budget = 64;
      for (size_t k = drawn.size(); k-- > 0 && budget-- > 0;) {
        const DrawnClip& p = drawn[k];
        if (p.track != lc.track || p.clip.id != fd.in.partner) continue;
        if (p.audio && !p.glide && p.fade.out.crossfade && p.fade.out.partner == c.id && p.x0 < a0.x && p.x1 > a0.x && p.x1 < a1.x &&
            std::fabs(p.y0 - a0.y) < 0.5f && std::fabs(p.y1 - a1.y) < 0.5f)
          xfBelow = static_cast<int>(k);
        break;
      }
    }
    // J-38: stacking. Where this clip lies over clips drawn before it on the
    // track, the grid is redrawn under it (the two bodies never mix into a
    // muddle of colours). K-26: the clip beneath still shows through, dimmed,
    // as a ghost layer drawn on this clip's body (below); no shadow falls on
    // it (a dark band at the edge read as a smear and hid the see-through
    // look): this clip's own rim is the edge.
    ghosts.clear();
    ghostCover.clear();
    {
      int budget = 64;
      for (size_t k = drawn.size(); k-- > 0 && budget-- > 0;) {
        const DrawnClip& p = drawn[k];
        if (p.track != lc.track || p.x1 <= a0.x || p.x0 >= a1.x) continue;
        const float ox0 = std::max(p.x0, a0.x), ox1 = std::min(p.x1, a1.x), oy0 = std::max(p.y0, a0.y), oy1 = std::min(p.y1, a1.y);
        if (oy1 - oy0 < 1.0f) continue;
        if (static_cast<int>(k) == xfBelow) {  // J-118: cleared to the grid (its rim too), redrawn blended below
          gridPatch(ox0, ox1 + 1.0f, a0.y, a1.y);
          continue;
        }
        gridPatch(ox0, ox1, a0.y, a1.y);
        // K-26: the visible part of the overlap, split into what this clip
        // covers directly (the nearest layer) and what a clip already found
        // above it covers too (a deeper, dimmer layer). Clips are visited top
        // down, so `ghostCover` holds the spans of the layers above.
        {
          const float vx0 = std::max(ox0, gMin.x), vx1 = std::min(ox1, gMax.x);
          if (vx1 - vx0 >= 1.0f && ghosts.size() < 24) {
            float x = vx0;
            for (const auto& [cx0, cx1] : ghostCover) {  // sorted, disjoint
              if (cx1 <= x) continue;
              if (cx0 >= vx1) break;
              if (cx0 > x) ghosts.push_back({k, x, cx0, 0});
              ghosts.push_back({k, std::max(x, cx0), std::min(vx1, cx1), 1});
              x = std::min(vx1, cx1);
              if (x >= vx1) break;
            }
            if (x < vx1) ghosts.push_back({k, x, vx1, 0});
            // Merge [vx0, vx1] into the covered spans.
            float m0 = vx0, m1 = vx1;
            size_t w = 0;
            bool placed = false;
            std::array<std::pair<float, float>, 32> merged{};
            for (const auto& sp : ghostCover) {
              if (sp.second < m0) merged[w++] = sp;
              else if (sp.first > m1) {
                if (!placed) merged[w++] = {m0, m1}, placed = true;
                merged[w++] = sp;
              } else
                m0 = std::min(m0, sp.first), m1 = std::max(m1, sp.second);
              if (w + 1 >= merged.size()) break;
            }
            if (!placed) merged[w++] = {m0, m1};
            ghostCover.assign(merged.begin(), merged.begin() + static_cast<std::ptrdiff_t>(w));
          }
        }
      }
    }
    // Clip content (notes, waveform, curve): lighter than the colour on dark
    // slate, darker than it on the light variant's pastel bodies.
    const ImU32 ink = theme::clipInk(base, muted);  // K-177: follows the theme (white text pushes it)
    // J-118: this clip's share of a crossfade blend with `p` at x (by the levels playing there).
    auto xfWeight = [&](const DrawnClip& p, float x) {
      const float gp = p.fade.xfGain(x), gq = fg.xfGain(x);
      return gp + gq > 1e-4f ? gq / (gp + gq) : 0.5f;
    };
    // The crossfade's overlap cut into strips that small every blend reads smooth.
    auto xfStrips = [&](const DrawnClip& p, const std::function<void(float, float, float, float)>& fn) {
      const float vx0 = std::max(a0.x, gMin.x - 2), vx1 = std::min(p.x1, gMax.x + 2);
      const int n = std::clamp(static_cast<int>(std::ceil((vx1 - vx0) / 3.0f)), 1, 96);
      float wl = xfWeight(p, vx0);
      for (int k = 0; k < n && vx1 > vx0; ++k) {
        const float xa = vx0 + (vx1 - vx0) * static_cast<float>(k) / static_cast<float>(n);
        const float xb = vx0 + (vx1 - vx0) * static_cast<float>(k + 1) / static_cast<float>(n);
        const float wr = xfWeight(p, xb);
        fn(xa, xb, wl, wr);
        wl = wr;
      }
    };
    if (xfBelow < 0) {
      dl->AddRectFilled(ImVec2(a0.x, a0.y + headH), a1, body, clipR, ImDrawFlags_RoundCornersBottom);
      dl->AddRectFilled(a0, ImVec2(a1.x, a0.y + headH), head, clipR, ImDrawFlags_RoundCornersTop);
    } else {
      // J-118: crossfade. Past the overlap the clip is drawn as usual; across
      // it, body and title bar run on from the clip beneath as one cell, their
      // colour moving from its colour to this clip's as the levels cross. Both
      // waveforms show, each as loud as it plays (opacity follows its fade).
      const DrawnClip& p = drawn[static_cast<size_t>(xfBelow)];
      const float ox0 = a0.x, ox1 = p.x1;
      // (Cut at the overlap's end by the clip rectangle, so no anti-aliased
      // edge leaves a seam where the blend below meets it.)
      dl->PushClipRect(ImVec2(ox1, a0.y - 1), ImVec2(a1.x + 1, a1.y + 1), true);
      dl->AddRectFilled(ImVec2(ox1 - 4, a0.y + headH), a1, body, clipR, ImDrawFlags_RoundCornersBottomRight);
      dl->AddRectFilled(ImVec2(ox1 - 4, a0.y), ImVec2(a1.x, a0.y + headH), head, clipR, ImDrawFlags_RoundCornersTopRight);
      dl->PopClipRect();
      xfStrips(p, [&](float xa, float xb, float wl, float wr) {
        const ImU32 bl = theme::mix(p.bodyCol, body, wl), br = theme::mix(p.bodyCol, body, wr);
        const ImU32 hl = theme::mix(p.headCol, head, wl), hr = theme::mix(p.headCol, head, wr);
        dl->AddRectFilledMultiColor(ImVec2(xa, a0.y + headH), ImVec2(xb, a1.y), bl, br, br, bl);
        dl->AddRectFilledMultiColor(ImVec2(xa, a0.y), ImVec2(xb, a0.y + headH), hl, hr, hr, hl);
      });
      // The waveform beneath, fading out under this one.
      const ImVec2 pb0(p.x0 + 3, p.body + 2), pb1(p.x1 - 3, p.y1 - 3);
      if (pb1.y - pb0.y > 4)
        if (const Channel* pch = s.channel(p.clip.source)) {
          dl->PushClipRect(ImVec2(std::max(ox0, gMin.x), std::max(p.body, gMin.y)), ImVec2(std::min(ox1, gMax.x), std::min(a1.y, gMax.y)), true);
          drawWaveform(dl, s, *pch, p.clip, tempoMap, pb0, pb1, p.clipX0, st.pxPerTick, gMin.x, gMax.x, p.ink, &p.fade);
          dl->PopClipRect();
        }
    }
    // K-26: the clips beneath, seen through this clip's body (deepest first).
    // (A muted clip on top keeps its own dim content clear of them: a step fainter.)
    const float ghostDim = muted ? 0.7f : 1.0f;
    for (size_t g = ghosts.size(); g-- > 0;)
      if (ghosts[g].depth == 1) drawGhost(drawn[ghosts[g].k], ghosts[g].x0, ghosts[g].x1, 1, a0.y + headH + 1, a1.y - 1, ghostDim);
    for (size_t g = ghosts.size(); g-- > 0;)
      if (ghosts[g].depth == 0) drawGhost(drawn[ghosts[g].k], ghosts[g].x0, ghosts[g].x1, 0, a0.y + headH + 1, a1.y - 1, ghostDim);
    {
      DrawnClip dc;
      dc.track = lc.track, dc.x0 = a0.x, dc.x1 = a1.x, dc.y0 = a0.y, dc.y1 = a1.y, dc.body = a0.y + headH, dc.ci = ci, dc.rim = rim, dc.sel = sel;
      dc.clip = c, dc.clipX0 = x0, dc.bodyCol = body, dc.headCol = head, dc.ink = ink, dc.fade = fg;
      dc.audio = c.kind == ClipKind::Audio, dc.glide = gliding, dc.xfBelow = xfBelow;
      dc.len = len, dc.loop = c.kind == ClipKind::Pattern ? ccache.loop[ci] : 0, dc.loopFrom = c.kind == ClipKind::Pattern ? ccache.loopFrom[ci] : 0;
      drawn.push_back(dc);
    }
    // K-276: the rim stroked wholly inside the clip (a 2 px selected rim centred on the edge reached into the gap).
    const float rimW = sel ? 2.0f : 1.0f, rimIn = pixelgrid::strokeIn(rimW);
    dl->AddLine(ImVec2(a0.x + 1, a0.y + 0.5f), ImVec2(a1.x - 1, a0.y + 0.5f), theme::withAlpha(P.paper, muted ? 0.08f : 0.28f));
    dl->AddLine(ImVec2(a0.x, a0.y + headH), ImVec2(a1.x, a0.y + headH), theme::withAlpha(P.ink, 0.35f));
    if (xfBelow < 0) {
      dl->AddRect(ImVec2(a0.x + rimIn, a0.y + rimIn), ImVec2(a1.x - rimIn, a1.y - rimIn), rim, clipR, rimW, 0);
    } else {
      // J-118: the rim past the overlap; across it only its top and bottom
      // lines, blended like the cell (no edge inside it). A selected clip
      // still shows where it starts or ends.
      const DrawnClip& p = drawn[static_cast<size_t>(xfBelow)];
      dl->PushClipRect(ImVec2(p.x1, a0.y - 2), ImVec2(a1.x + 2, a1.y + 2), true);
      dl->AddRect(ImVec2(a0.x + rimIn, a0.y + rimIn), ImVec2(a1.x - rimIn, a1.y - rimIn), rim, clipR, rimW, 0);
      dl->PopClipRect();
      xfStrips(p, [&](float xa, float xb, float wl, float wr) {
        const ImU32 rl = theme::mix(p.rim, rim, wl), rr = theme::mix(p.rim, rim, wr);
        dl->AddRectFilledMultiColor(ImVec2(xa, a0.y), ImVec2(xb, a0.y + 1), rl, rr, rr, rl);
        dl->AddRectFilledMultiColor(ImVec2(xa, a1.y - 1), ImVec2(xb, a1.y), rl, rr, rr, rl);
      });
      auto extent = [&](float edge) {
        dl->AddLine(ImVec2(a0.x, a0.y + 1), ImVec2(p.x1, a0.y + 1), P.hot, 2.0f);
        dl->AddLine(ImVec2(a0.x, a1.y - 1), ImVec2(p.x1, a1.y - 1), P.hot, 2.0f);
        dl->AddLine(ImVec2(edge, a0.y), ImVec2(edge, a1.y), theme::withAlpha(P.hot, 0.8f), 1.5f);
      };
      if (sel) extent(a0.x + 0.75f);
      if (p.sel) extent(p.x1 - 0.75f);
    }
    if (ImU32 fc = 0; const float fl = collabui::flash(a, "playlist/#" + std::to_string(c.id), &fc))  // J-111: a collaborator's change
      dl->AddRect(ImVec2(a0.x + 1.25f, a0.y + 1.25f), ImVec2(a1.x - 1.25f, a1.y - 1.25f), theme::withAlpha(fc, fl), clipR, 2.5f, 0);
    // J-137: the outlines lie inside the clip (a clip on bar 1 touches the grid's clip edge, which cut them).
    if (livePlaying) dl->AddRect(ImVec2(a0.x + 1, a0.y + 1), ImVec2(a1.x - 1, a1.y - 1), P.accent, clipR, 2.0f, 0);
    if (liveWaiting)
      dl->AddRect(ImVec2(a0.x + 1, a0.y + 1), ImVec2(a1.x - 1, a1.y - 1),
                  theme::withAlpha(P.accent, 0.35f + 0.65f * (0.5f + 0.5f * std::sin(static_cast<float>(a.now) * 8.0f))), clipR, 2.0f, 0);
    dl->PushClipRect(ImVec2(std::max(a0.x, gMin.x), std::max(a0.y, gMin.y)), ImVec2(std::min(a1.x, gMax.x), std::min(a1.y, gMax.y)), true);
    const std::string mutedName = c.muted ? *ccache.name[ci] + "  (muted)" : std::string();
    const char* title = c.muted ? mutedName.c_str() : ccache.name[ci]->c_str();
    // J-38: the title stays in the part of the clip that shows. A clip lying on
    // top cuts it short (ellipsis before the top clip's edge); when that leaves
    // no room, the title moves past the top clip's end.
    float titleL = std::max(a0.x, gMin.x), titleR = a1.x;
    bool titleGlyph = true;
    // Q-1: a clip that repeats its content shows a loop glyph at the right of
    // its title bar (the title makes room for it). K-114: every clip kind.
    Tick loopLen = c.kind == ClipKind::Audio ? 0 : ccache.loop[ci];
    const Tick loopFrom = c.kind == ClipKind::Audio ? 0 : ccache.loopFrom[ci];  // K-140
    if (c.kind == ClipKind::Audio && c.loop)
      if (const Channel* lch = s.channel(c.source); lch && sampleCache().request(lch->plugin.data)) loopLen = audioLoopLength(s, c, tempoMap);
    const bool repeats = loopRepeatsWithin(c.offset, len, loopLen, loopFrom);
    const bool loopGlyph = repeats && headH >= 9 && a1.x - std::max(a0.x, gMin.x) > 30;
    if (loopGlyph) titleR -= 17;
    // K-414: an audio clip's changed gain / pan, at the right end of its name strip (never over the
    // waveform or the fades): "-6.0 dB", "L30%", or both.
    std::string gainTxt;
    float gainX0 = 0, gainX1 = 0;
    if (c.kind == ClipKind::Audio && headH >= 9 && (std::fabs(c.gain - 1.0f) > 0.005f || std::fabs(c.pan) > 0.005f)) {
      if (std::fabs(c.gain - 1.0f) > 0.005f) gainTxt = clipgain::label(c.gain);
      if (std::fabs(c.pan) > 0.005f) {
        char pb[24];
        std::snprintf(pb, sizeof pb, "%c%d%%", c.pan < 0 ? 'L' : 'R', static_cast<int>(std::lround(std::fabs(c.pan) * 100.0f)));
        if (!gainTxt.empty()) gainTxt += " \xC2\xB7 ";
        gainTxt += pb;
      }
      const float gw = std::ceil(a.fontMono->CalcTextSizeA(std::min(theme::kFontLabel - 1.0f, headH - 2), FLT_MAX, 0.0f, gainTxt.c_str()).x) + 6;
      if (titleR - titleL > gw + 30) {
        gainX1 = std::min(titleR, a1.x) - 3, gainX0 = gainX1 - gw;
        titleR = gainX0 - 3;
      }
    }
    if (!gliding && ccache.cover[ci] >= 0) {
      const size_t cv = static_cast<size_t>(ccache.cover[ci]);
      if (!(clipAnim.contains(s.playlist[cv].id))) {
        const float coverX0 = xOf(s.playlist[cv].start), coverX1 = xOf(std::max(s.playlist[cv].start + ccache.len[cv], ccache.coverEnd[ci]));
        titleR = std::min(titleR, coverX0 - 2);
        if (titleR - titleL < 44 && a1.x - std::max(coverX1, gMin.x) > 52) titleL = std::max(coverX1, gMin.x) + 4, titleR = a1.x, titleGlyph = false;
      }
    }
    // Title bar: menu glyph (click: clip menu, like FL's clip icon), then the name.
    const float tx0 = titleL;
    const bool glyph = titleGlyph && titleR - tx0 > 34 && headH >= 9;
    // J-142: the title strip's hit geometry, exactly as drawn: the menu arrow
    // and the name box (its text plus a little padding). A right-click there
    // opens the clip menu; anywhere else on the strip it deletes, like the body.
    const bool nameShown = titleR - tx0 > 12;
    const float nameSize = std::min(theme::kFontCaption, headH - 2);
    const ImVec2 namePos(tx0 + (glyph ? 15 : 6), a0.y + std::max(0.0f, (headH - theme::kFontCaption) * 0.5f));
    const float nameMaxW = titleR - tx0 - (glyph ? 19 : 10);
    clipheader::Geom hg;
    hg.x0 = a0.x, hg.y0 = a0.y, hg.x1 = a1.x, hg.y1 = a1.y, hg.headH = headH;
    if (glyph) hg.setMenu(tx0 + 7);
    if (nameShown && nameMaxW > 0) {
      ImFont* nf = clipTitleFont(a);
      hg.setName(namePos.x, nf->CalcTextSizeA(nameSize, FLT_MAX, 0.0f, title).x, nameMaxW);
    }
    devGeom.clips.push_back({static_cast<unsigned>(c.id), hg});
    const clipheader::Zone zone = hovered && io.MousePos.y >= gMin.y ? clipheader::hit(hg, io.MousePos.x, io.MousePos.y) : clipheader::Zone::None;
    if (glyph) {
      const float gx = tx0 + 7, gy = a0.y + headH * 0.5f;
      const bool hotGlyph = zone == clipheader::Zone::Menu;
      if (hotGlyph) hoverMenuGlyph = c.id;
      ui::drawIconFit(dl, ui::Icon::Down, ImVec2(gx - 3.5f, gy - 2), ImVec2(gx + 3.5f, gy + 2.5f),
                      hotGlyph ? P.hot : headInk(headSolid, headA, 0.8f));
    }
    if (zone == clipheader::Zone::Name && hg.hasName)  // the name box under the pointer (its hit area)
      dl->AddRectFilled(ImVec2(hg.nameX0, a0.y + 1.5f), ImVec2(hg.nameX1, a0.y + headH - 0.5f), P.high ? theme::withAlpha(theme::primaryFaceText(headInk(headSolid, headA)), 0.16f) : headInk(headSolid, headA, 0.16f),
                        theme::radiusSm());
    auto drawName = [&]() {
      if (nameShown)
        theme::textEllipsis(dl, clipTitleFont(a), nameSize, namePos, nameMaxW, headInk(headSolid, headA), title);
    };
    drawName();
    if (gainX1 > gainX0) {
      const float gfs = std::min(theme::kFontLabel - 1.0f, headH - 2);
      dl->AddText(a.fontMono, gfs, ImVec2(std::round(gainX0 + 3), std::round(a0.y + (headH - gfs) * 0.5f)),
                  headInk(headSolid, headA, 0.85f), gainTxt.c_str());
    }
    if (nameShown && c.kind == ClipKind::Pattern && headH >= 9) {
      // K-179: the pattern's own meter when it differs from the section the clip starts in (K-236: in a
      // song of one meter too, so a 3/4 or 7/8 pattern in a 4/4 song says so on its clips).
      if (const Pattern* bp = s.pattern(c.pattern)) {
        const MeterSeg& g = mm.segAt(c.start);
        const int bn = s.patternMeterNum(*bp), bd = s.patternMeterDen(*bp);
        if (bn != g.num || bd != g.den) {
          char badge[16];
          std::snprintf(badge, sizeof badge, "%d/%d", bn, bd);
          ImFont* nf = clipTitleFont(a);
          const float nw = std::min(nameMaxW, nf->CalcTextSizeA(nameSize, FLT_MAX, 0.0f, title).x);
          const float bw = a.fontMono->CalcTextSizeA(nameSize, FLT_MAX, 0.0f, badge).x;
          const float bx = namePos.x + nw + 6;
          if (bx + bw + 4 < titleR) {
            dl->AddText(a.fontMono, nameSize, ImVec2(bx, namePos.y), headInk(headSolid, headA, 0.6f), badge);
          }
        }
      }
    }
    if (nameShown && c.kind == ClipKind::Pattern && clipplay::active(c) && headH >= 9) {
      // K-112b3: the clip's playback settings (transpose, velocity, delay, quantise) after its name, in every layout.
      const std::string tg = clipplay::tag(c);
      ImFont* nf = clipTitleFont(a);
      const float nw = std::min(nameMaxW, nf->CalcTextSizeA(nameSize, FLT_MAX, 0.0f, title).x);
      const float tx = namePos.x + nw + 6;
      if (titleR - tx > 24) {
        theme::textEllipsis(dl, a.fontRegular, nameSize, ImVec2(tx, namePos.y), titleR - tx - 4, headInk(headSolid, headA, 0.7f),
                            tg.c_str());
      }
    }
    const ClipBox box = clipBox(y, th, dpp);
    const ImVec2 b0(a0.x + 3.0f, box.bodyTop()), b1(a1.x - 3.0f, box.bodyBot());
    const ImU32 mark = P.dark ? P.paper : theme::mix(base, P.ink, 0.6f);
    bool inside = hovered && io.MousePos.x >= a0.x && io.MousePos.x < a1.x && io.MousePos.y >= a0.y && io.MousePos.y < a1.y && io.MousePos.y >= gMin.y;
    ParamId curveHit{kNoId, 0};  // J-173
    // K-140: large enough to read as loop arrows (at 4 px it read as a ring), on whole pixels. One per
    // region, at its end.
    auto drawLoopGlyph = [&]() {
      ui::drawIconGlyph(dl, ui::Icon::LoopArrows, ImVec2(std::round(std::min(a1.x, gMax.x) - 10), std::round(a0.y + headH * 0.5f)),
                        std::round(std::min(6.0f, headH * 0.42f)), 1.3f, headInk(headSolid, headA, 0.85f));
    };
    if (loopGlyph) {
      drawLoopGlyph();
    }
    // loop2-1118: x of a clip tick, on the time axis itself (as the grid lines and the ruler map it):
    // passes, loop points and notes were laid across the clip's inset box, a pixel or more off the
    // grid towards its ends (the preview 3 px in at each end), so repeats missed their bar lines.
    auto clipTickX = [&](Tick t) { return gliding ? x0 + st.pxPerTick * static_cast<float>(t) : xOf(lc.start + t); };
    const float timeX0 = clipTickX(0), timeX1 = clipTickX(len);
    if (c.kind == ClipKind::Pattern) {
      const Pattern& pat = *s.pattern(c.pattern);
      const int pv = st.patternPreview;  // J-173: 0 notes and automation, 1 notes, 2 automation
      // loop2-1118: notes and curves on the time axis (cut to the body's inset), so each pass's
      // content starts on its loop point.
      const ImVec2 t0(timeX0, b0.y), t1(timeX1, b1.y);
      dl->PushClipRect(ImVec2(b0.x, a0.y), ImVec2(b1.x, a1.y), true);
      const Tick contentEnd = drawClipPreview(dl, s, pat, t0, t1, len, c.offset, loopLen, loopFrom, ink, gMin.x, gMax.x, pv != 2 || pat.automation.empty());
      if (pv != 1 && !pat.automation.empty() && b1.y - b0.y >= (pv == 2 ? 4.0f : 7.0f)) {
        PatCurveHit ph;
        const bool inBody = inside && io.MousePos.y > a0.y + headH;
        drawPatternCurves(dl, pat, t0, t1, len, c.offset, loopLen, loopFrom, theme::mix(base, P.well, 0.43f), gMin.x, gMax.x, io.MousePos, inBody, 5.0f, &ph);
        if (ph.hit >= 0) curveHit = ParamId{pat.automation[static_cast<size_t>(ph.hit)].owner, pat.automation[static_cast<size_t>(ph.hit)].index};
        for (const auto& [k, pt] : ph.sample)
          devGeom.curves.push_back({static_cast<unsigned>(c.id), static_cast<unsigned>(pat.automation[static_cast<size_t>(k)].owner),
                                    pat.automation[static_cast<size_t>(k)].index, pt.x, pt.y});
      }
      dl->PopClipRect();
      if (!repeats && contentEnd >= 0 && contentEnd < len) {  // (loop points: drawn below, for every clip kind)
        // Q-1 / K-114: a clip that does not loop plays nothing past its pattern's
        // end: that part is shaded and its start marked with a dashed line.
        const float x = clipTickX(contentEnd);
        if (x < gMax.x) {
          dl->AddRectFilled(ImVec2(std::max(x, gMin.x), a0.y + headH), a1, theme::withAlpha(P.well, P.dark ? 0.45f : 0.30f));
          const ImU32 dash = theme::withAlpha(P.dark ? P.paper : P.ink, 0.35f);
          for (float yy = a0.y + headH + 1; yy < a1.y - 1; yy += 5) dl->AddLine(ImVec2(x + 0.5f, yy), ImVec2(x + 0.5f, std::min(yy + 2.5f, a1.y - 1)), dash);
        }
      }
    } else if (c.kind == ClipKind::Audio) {
      const ImVec2 wa(b0.x, b0.y), wb(b1.x, b1.y);
      if (b1.y - b0.y > 4) {
        const Clip& wv = plwarp::shown(s, c, tempoMap, animSnap, animEpsTick);  // K-85: a dragged marker glides as a dragged clip does
        if (c.id == gainGlideClip) {  // J-79: drawn at the gliding gain
          Clip wc = wv;
          wc.gain = clipgain::fromDb(gainGlideDb);
          drawClipWave(dl, s, *s.channel(c.source), wc, tempoMap, wa, wb, x0, st.pxPerTick, gMin.x, gMax.x, ink, xfBelow >= 0 ? &fg : nullptr);
        } else {
          drawClipWave(dl, s, *s.channel(c.source), wv, tempoMap, wa, wb, x0, st.pxPerTick, gMin.x, gMax.x, ink, xfBelow >= 0 ? &fg : nullptr);
        }
        plwarp::drawMarkers(dl, s, wv, tempoMap, b0, b1, x0, st.pxPerTick, gMin.x, gMax.x, st.tool == Tool::Warp, ink);  // K-85
      }
      // J-111: the audio file is still arriving from a collaborator: silent placeholder with progress
      if (float pr = 0; collabui::fileLoading(a, s.channel(c.source)->plugin.data, &pr))
        collabui::drawLoading(dl, ImVec2(a0.x + 1, a0.y + headH), ImVec2(a1.x - 1, a1.y - 1), pr, false);
      // J-38: fades as they play (automatic crossfades included), with their curve shape.
      const ImU32 shade = theme::withAlpha(P.ink, P.dark ? 0.30f : 0.16f);
      const ImU32 fline = P.dark ? theme::withAlpha(P.paper, 0.75f) : theme::mix(base, P.ink, 0.65f);
      ImVec2 pts[kFadePts];
      if (fd.in.len > 0 && b1.y - b0.y > 3) {
        fadePath(a0.x, std::min(xAtSec(fd.in.len), a1.x), b0.y, b1.y, fd.in, true, pts);
        if (xfBelow >= 0)  // J-118: a blended crossfade needs no shade: a faint curve
          dl->AddPolyline(pts, kFadePts, xfCurve(ink), ImDrawFlags_None, 1.25f);
        else
          drawFade(pts, b0.y, shade, fline, fd.in.crossfade ? 1.6f : 1.2f);
      }
      if (fd.out.len > 0 && b1.y - b0.y > 3) {
        fadePath(std::max(xAtSec(dur - fd.out.len), a0.x), a1.x, b0.y, b1.y, fd.out, false, pts);
        drawFade(pts, b0.y, shade, fline, fd.out.crossfade ? 1.6f : 1.2f);
      }
      // (the gain handle shows on the clip under the pointer or being dragged, as the fade handles do:
      // a clip at rest shows a changed gain or pan only in its name strip)
      if (st.showFades && (inside || gainDragClip == c.id) && (gainDragClip == kNoId || gainDragClip == c.id) && b1.y - b0.y > 8.0f &&
          a1.x - a0.x > 24) {
        const float vx0 = std::max(a0.x, gMin.x), vx1 = std::min(a1.x, gMax.x);
        if (vx1 - vx0 >= 20.0f) {
          const float hw = std::clamp((vx1 - vx0) * 0.28f, 14.0f, 44.0f), cx = std::round((vx0 + vx1) * 0.5f);
          gainLines.push_back({c.id, a0.x, a1.x, cx - hw * 0.5f, cx + hw * 0.5f, std::round(a1.y - 4.0f) + 0.5f, inside || gainDragClip == c.id});
        }
      }
      // Fade handles (drawn after every clip, see below): this clip's own, and
      // the fade-out of the clip it lies on (its crossfade partner).
      if (st.showFades && (inside || fadeDragClip == c.id || gainDragClip == c.id) && (gainDragClip == kNoId || gainDragClip == c.id) &&
          b1.y - b0.y > 8.0f && a1.x - a0.x > 24) {
        fadeHandles.clear();
        const float hin = std::max(a0.x + 4, std::min(xAtSec(fd.in.len), a1.x - 8));
        const float hout = std::min(a1.x - 4, std::max(xAtSec(dur - fd.out.len), a0.x + 8));
        // A tied crossfade (both sides follow the overlap): one tension handle steers both.
        auto tiedTo = [&](const EdgeFade& e, bool in) -> ObjectId {
          if (!e.crossfade) return kNoId;
          const int pi = s.clipIndex(e.partner);
          if (pi < 0 || static_cast<size_t>(pi) >= ccache.fades.size()) return kNoId;
          const EdgeFade& o = in ? ccache.fades[static_cast<size_t>(pi)].out : ccache.fades[static_cast<size_t>(pi)].in;
          return o.len > 0 && std::fabs(o.len - e.len) < 1e-6 ? e.partner : kNoId;
        };
        const float hy = b0.y;
        fadeHandles.push_back({c.id, 1, ImVec2(hin, hy), kNoId});
        fadeHandles.push_back({c.id, 2, ImVec2(hout, hy), kNoId});
        if (fd.in.len > 0 && hin - a0.x > 14) {
          fadePath(a0.x, std::min(xAtSec(fd.in.len), a1.x), b0.y, b1.y, fd.in, true, pts);
          fadeHandles.push_back({c.id, 3, pts[kFadePts / 2], tiedTo(fd.in, true)});
        }
        if (fd.out.len > 0 && a1.x - hout > 14) {
          fadePath(std::max(xAtSec(dur - fd.out.len), a0.x), a1.x, b0.y, b1.y, fd.out, false, pts);
          fadeHandles.push_back({c.id, 4, pts[kFadePts / 2], tiedTo(fd.out, false)});
        }
        // The clip beneath (crossfading into this one): its fade-out length at the bottom.
        if (fd.in.crossfade) {
          const int pi = s.clipIndex(fd.in.partner);
          if (pi >= 0 && static_cast<size_t>(pi) < ccache.fades.size() && ccache.fades[static_cast<size_t>(pi)].out.crossfade) {
            const Clip& pc = s.playlist[static_cast<size_t>(pi)];
            const double pEnd = tempoMap.secondsAt(static_cast<double>(pc.start + ccache.len[static_cast<size_t>(pi)]));
            const float px = xOfD(tempoMap.tickAtSeconds(pEnd - ccache.fades[static_cast<size_t>(pi)].out.len));
            if (px > a0.x - 2 && px < a1.x) fadeHandles.push_back({pc.id, 2, ImVec2(std::max(a0.x + 4, px), b1.y), kNoId});
          }
        }
      }
    } else if (c.kind == ClipKind::Automation && b1.y - b0.y > 6) {
      AutomationClip shownScratch;
      const AutomationClip& ac = shownCurve(*s.automation(c.source), c, shownScratch);
      const AutoGeom g = withOwnLoop(AutoGeom{b0, b1, x0, st.pxPerTick, c.start, c.offset, len}, c);
      int hp = -1, hh = -1;
      if (inside && io.MousePos.y > a0.y + headH) hitAutomation(ac, g, io.MousePos, hp, hh);
      if (cg.kind == ClipGesture::AutoPoint && cg.anchor == c.id) hp = cg.point;
      if (cg.kind == ClipGesture::AutoTension && cg.anchor == c.id) hh = cg.point;
      drawAutomation(dl, ac, g, gMin.x, gMax.x, ink, theme::withAlpha(base, muted ? 0.08f : 0.18f), inside || sel, hp, hh, mark);
      if (inside) hoverPoint = hp, hoverHandle = hh;
      {  // K-538 (--dev-input "sdlpt / pts / ptat pl.auto.<clip id>"): the curve's points where they are drawn
        pui::DevPoints dp;
        dp.x0 = g.x(c.offset), dp.x1 = g.x(c.offset + len), dp.y0 = b0.y, dp.y1 = b1.y;
        dp.span = static_cast<double>(std::max<Tick>(1, len));
        for (const AutoPoint& q : ac.points) {
          dp.pts.push_back({static_cast<double>(q.pos - c.offset), static_cast<double>(q.value), static_cast<double>(q.tension)});
          dp.at.emplace_back(g.x(q.pos), g.y(q.value));
        }
        dp.drag = cg.kind == ClipGesture::AutoPoint && cg.anchor == c.id ? cg.point : -1;
        dp.hot = hp;
        pui::devPointsSet("pl.auto." + std::to_string(c.id), dp);
      }
    }
    if (repeats) {  // K-114: the loop points of every looping clip kind
      // K-11: each loop point is a small V cut into the clip's top and bottom
      // edges (grid colour behind, so the clip reads as notched), joined by a
      // faint hairline through the body; repeats are not dimmed. Narrow passes
      // (zoomed far out) show none of it.
      const loopnotch::Geom ng = loopnotch::geom(st.pxPerTick * static_cast<float>(loopLen), a1.y - a0.y);
      if (ng.show) {
        // K-26: the hairline is a faint seam in the grid's colour (as the notches
        // are cut to it), one crisp pixel: a light line read as a stray, brighter
        // grid line next to the real ones seen through the body.
        const ImU32 hair = theme::withAlpha(P.well, P.dark ? 0.34f : 0.30f);
        const float yb0 = a0.y + headH, yb1 = a1.y, hw = ng.width * 0.5f;
        for (const ClipPass& ps : loopPasses(c.offset, len, loopLen, loopFrom)) {
          if (ps.index == 0) {
            continue;
          }
          // loop2-1118: on the loop point's own grid line (it was placed across the clip's inset box).
          const float x = std::round(clipTickX(ps.at));
          if (x - hw > gMax.x) {
            break;
          }
          if (x + hw < gMin.x || x - a0.x < ng.width || a1.x - x < ng.width) {
            continue;
          }
          // The grid behind (odd bars are a step lighter, as drawn above).
          const ImU32 bg = (tickAt(x) / barT) % 2 == 1 ? theme::mix(well, P.paper, P.dark ? 0.035f : 0.018f) : well;
          dl->AddLine(ImVec2(x, yb0 + 1), ImVec2(x, yb1 - ng.depth), hair, 1.0f);  // (AddLine centres on pixel x)
          // Slightly past the edge (the clip rectangle cuts it), so no anti-aliased
          // seam is left along the rim; the tip lands on the hairline's pixel centre.
          dl->AddTriangleFilled(ImVec2(x + 0.5f - hw, a0.y - 1), ImVec2(x + 0.5f + hw, a0.y - 1), ImVec2(x + 0.5f, a0.y + ng.depth), bg);
          dl->AddTriangleFilled(ImVec2(x + 0.5f - hw, a1.y + 1), ImVec2(x + 0.5f, a1.y - ng.depth), ImVec2(x + 0.5f + hw, a1.y + 1), bg);
        }
      }
    }
    dl->PopClipRect();
    if (gDevClipRects) gDevClipRectMap[c.id] = {a0, a1};  // K-477 H0 (dev): atclip
    if (inside) {
      hoverClip = c.id;
      hoverCurve = curveHit;  // J-173: a pattern automation curve under the pointer (owner kNoId: none)
      hoverZone = zone;  // J-142 (the top clip owns the pointer: a covered clip's arrow does not open)
      hoverMenuGlyph = zone == clipheader::Zone::Menu ? c.id : kNoId;
      float edge = std::min(8.0f, (a1.x - a0.x) * 0.3f);
      hoverEdge = io.MousePos.x > a1.x - edge;
      hoverLeftEdge = !hoverEdge && io.MousePos.x < a0.x + edge;
      hoverBody = io.MousePos.y > a0.y + headH;
      if (c.kind != ClipKind::Automation) hoverPoint = hoverHandle = -1;
      if (c.kind != ClipKind::Audio && fadeDragClip == kNoId) fadeHandles.clear();  // the top clip owns the pointer
    }
  };
  // Stacking (J-38): by track, then start (a later clip lies on the one it
  // overlaps); clips under a drag (gliding) draw last, on top of everything.
  const bool anyAnim = !clipAnim.empty();
  // K-276: the gap between two clips that touch in time is one plain fill (the well), drawn before
  // the clips: no bar line, beat line or bar shading shows in it, so every such gap looks the same
  // (a bar line in one gap and none in the next read as uneven spacing). Off-grid gaps match too.
  {
    uint32_t prev = UINT32_MAX;
    for (uint32_t ci : ccache.order) {
      if (prev != UINT32_MAX && ccache.valid[prev] && ccache.valid[ci]) {
        const Clip& p = s.playlist[prev];
        const Clip& c = s.playlist[ci];
        if (p.track == c.track && p.start + ccache.len[prev] == c.start && c.track < nTracks && !hiddenTake(p) && !hiddenTake(c) &&
            !(anyAnim && (clipAnim.contains(p.id) || clipAnim.contains(c.id)))) {
          const float x = xOf(c.start), y = yOf(c.track), th = hOf(c.track);
          const pixelgrid::Span gapL = pixelgrid::block(xOf(p.start), x, dpp, 1.0f, 1.0f), gapR = pixelgrid::block(x, xOf(c.start + ccache.len[ci]), dpp, 1.0f, 1.0f);
          const pixelgrid::Span gapY = pixelgrid::block(y, y + th, dpp);
          if (gapR.x0 > gapL.x1 && gapL.x1 < gMax.x && gapR.x0 > gMin.x && th >= 1 && y + th > gMin.y && y < gMax.y) {
            dl->AddRectFilled(ImVec2(gapL.x1, gapY.x0), ImVec2(gapR.x0, gapY.x1), well);
          }
        }
      }
      prev = ci;
    }
  }
  for (uint32_t ci : ccache.order)
    if (!anyAnim || !clipAnim.contains(s.playlist[ci].id)) drawClip(ci);
  if (anyAnim)
    for (uint32_t ci : ccache.order)
      if (clipAnim.contains(s.playlist[ci].id)) drawClip(ci);
  clipAnim.prune(animNow, gestureAnimates(cg.kind));
  // J-217: takes still recording, each drawn as the clip it will become (the
  // same track, start, colours, title and waveform as the committed clip), its
  // right edge at the newest recorded frame, with a record-red rim, a lit edge
  // at the record head and a pulsing dot in the title bar.
  {
    static const Channel liveCh = [] {
      Channel c;
      c.plugin = defaultPluginState("gl.sampler");  // as commitTakes() makes the take's channel
      return c;
    }();
    dl->PushClipRect(gMin, gMax, true);
    for (livetake::View& v : livetake::views()) {
      v.drawn = false;
      const int tr = v.place.track;
      if (tr < 0 || tr >= nTracks) continue;
      if (v.place.lane && v.place.muted) continue;  // K-123: an earlier pass goes to the lanes; the row shows the one recording
      const float x0 = xOf(v.span.start), x1 = xOf(v.span.start + v.span.length), y = yOf(tr), th = hOf(tr);
      if (x1 < gMin.x || x0 > gMax.x || y + th < gMin.y || y > gMax.y || th < 1) continue;
      const bool muted = v.place.muted || s.tracks[static_cast<size_t>(tr)].muted;
      const ImU32 base = theme::rgb(v.place.color);
      const float bodyA = muted ? 0.60f : 0.74f, headA = muted ? 0.80f : 0.90f;
      const ImU32 headSolid = theme::mix(base, P.well, muted ? 0.56f : 0.0f);
      const ImU32 body = theme::withAlpha(theme::mix(base, P.well, muted ? 0.75f : 0.43f), bodyA);
      const ImU32 head = theme::withAlpha(headSolid, headA);
      const pixelgrid::Span spanX = pixelgrid::block(x0, x1, dpp), spanY = pixelgrid::block(y, y + th, dpp);  // K-276: as clips
      const ImVec2 a0(spanX.x0, spanY.x0), a1(spanX.x1, spanY.x1);
      const float headH = std::min(15.0f, (a1.y - a0.y) * 0.45f);
      v.drawn = true, v.x0 = a0.x, v.x1 = a1.x, v.y0 = a0.y, v.y1 = a1.y;
      // Over clips already on the track the take lies on top (the grid beneath, as stacked clips draw).
      for (const DrawnClip& p : drawn)
        if (p.track == tr && p.x1 > a0.x && p.x0 < a1.x) gridPatch(std::max(p.x0, a0.x), std::min(p.x1, a1.x) + 1.0f, a0.y, a1.y);
      dl->AddRectFilled(ImVec2(a0.x, a0.y + headH), a1, body, theme::radiusSm(), ImDrawFlags_RoundCornersBottom);
      dl->AddRectFilled(a0, ImVec2(a1.x, a0.y + headH), head, theme::radiusSm(), ImDrawFlags_RoundCornersTop);
      dl->AddRectFilled(a0, ImVec2(a1.x, a0.y + headH), theme::withAlpha(P.danger, 0.16f), theme::radiusSm(), ImDrawFlags_RoundCornersTop);
      dl->AddLine(ImVec2(a0.x + 1, a0.y + 0.5f), ImVec2(a1.x - 1, a0.y + 0.5f), theme::withAlpha(P.paper, muted ? 0.08f : 0.28f));
      dl->AddLine(ImVec2(a0.x, a0.y + headH), ImVec2(a1.x, a0.y + headH), theme::withAlpha(P.ink, 0.35f));
      {
        const float in = pixelgrid::strokeIn(1.5f);  // K-276: inside the box
        dl->AddRect(ImVec2(a0.x + in, a0.y + in), ImVec2(a1.x - in, a1.y - in), theme::withAlpha(P.danger, 0.85f), theme::radiusSm(), 1.5f, 0);
      }
      dl->PushClipRect(ImVec2(std::max(a0.x, gMin.x), std::max(a0.y, gMin.y)), ImVec2(std::min(a1.x, gMax.x), std::min(a1.y, gMax.y)), true);
      // Title bar as the committed clip shows it (menu arrow, name), the record dot at its right.
      const std::string title = muted && v.place.muted ? v.place.name + "  (muted)" : v.place.name;
      const float tx0 = std::max(a0.x, gMin.x);
      const bool dot = headH >= 9 && a1.x - tx0 > 24;
      const float titleR = a1.x - (dot ? 14.0f : 0.0f);
      const bool glyph = titleR - tx0 > 34 && headH >= 9;
      if (glyph) {
        const float gx = tx0 + 7, gy = a0.y + headH * 0.5f;
        ui::drawIconFit(dl, ui::Icon::Down, ImVec2(gx - 3.5f, gy - 2), ImVec2(gx + 3.5f, gy + 2.5f), headInk(headSolid, headA, 0.8f));
      }
      if (titleR - tx0 > 12) {
        const float nameSize = std::min(theme::kFontCaption, headH - 2);
        const ImVec2 namePos(tx0 + (glyph ? 15 : 6), a0.y + std::max(0.0f, (headH - theme::kFontCaption) * 0.5f));
        theme::textEllipsis(dl, clipTitleFont(a), nameSize, namePos, titleR - tx0 - (glyph ? 19 : 10), headInk(headSolid, headA), title.c_str());
      }
      if (dot) {
        const float pulse = v.done ? 0.6f : 0.55f + 0.45f * static_cast<float>(std::fabs(std::sin(a.now * 4)));
        dl->AddCircleFilled(ImVec2(std::min(a1.x, gMax.x) - 8, a0.y + headH * 0.5f), std::min(3.5f, headH * 0.26f), theme::withAlpha(P.danger, pulse));
      }
      // The waveform, from the take's live summary, exactly as the committed clip draws it.
      const ImVec2 b0(a0.x + 3, a0.y + headH + 2), b1(a1.x - 3, a1.y - 3);
      if (b1.y - b0.y > 4) {
        Clip lc;
        lc.kind = ClipKind::Audio;
        lc.track = tr;
        lc.start = v.span.start;
        lc.length = v.span.length;
        const ImU32 ink = theme::clipInk(base, muted);  // K-177: follows the theme (white text pushes it)
        drawWaveformFrom(dl, s, liveCh, lc, tempoMap, b0, b1, x0, st.pxPerTick, gMin.x, gMax.x, ink, nullptr, *v.peaks,
                         static_cast<size_t>(v.fileFrames), v.sampleRate, nullptr);
      }
      dl->PopClipRect();
      // The record head: the take's newest frame.
      const double headSec = tempoMap.secondsAt(static_cast<double>(v.span.start)) + static_cast<double>(v.fileFrames) / v.sampleRate;
      const float hx = xOfD(tempoMap.tickAtSeconds(headSec));
      if (!v.done && hx >= a0.x && hx <= gMax.x) dl->AddLine(ImVec2(hx, a0.y), ImVec2(hx, a1.y), P.danger, 2.0f);
    }
    dl->PopClipRect();
  }
  // J-38: overlaps. The clip beneath keeps its end edge through the clip on
  // top (K-26: a crisp rim-coloured edge; a dashed lit outline of the shared
  // span while it is selected), so both extents read at a glance; an audio
  // crossfade shows both curves crossing (an X).
  if (drawn.size() > 1) {
    std::vector<size_t> byTrack(drawn.size());
    for (size_t k = 0; k < drawn.size(); ++k) byTrack[k] = k;
    std::stable_sort(byTrack.begin(), byTrack.end(), [](size_t p, size_t q) { return drawn[p].track != drawn[q].track ? drawn[p].track < drawn[q].track : drawn[p].x0 < drawn[q].x0; });
    auto dashH = [&](float xa, float xb, float yy, ImU32 col) {
      for (float x = xa; x < xb; x += 7.0f) dl->AddLine(ImVec2(x, yy), ImVec2(std::min(x + 4.0f, xb), yy), col, 1.0f);
    };
    auto dashV = [&](float xx, float ya, float yb, ImU32 col) {
      for (float yy = ya; yy < yb; yy += 6.0f) dl->AddLine(ImVec2(xx, yy), ImVec2(xx, std::min(yy + 3.0f, yb)), col, 1.0f);
    };
    dl->PushClipRect(gMin, gMax, true);
    int budget = 4096;  // pathological stacks: bounded work per frame
    for (size_t u = 0; u < byTrack.size() && budget > 0; ++u)
      for (size_t v = u + 1; v < byTrack.size() && budget > 0; ++v, --budget) {
        const size_t iu = byTrack[u], iv = byTrack[v];
        if (drawn[iv].track != drawn[iu].track || drawn[iv].x0 >= drawn[iu].x1) break;
        const DrawnClip& p = drawn[std::min(iu, iv)];  // drawn first: beneath
        const DrawnClip& q = drawn[std::max(iu, iv)];  // drawn later: on top
        const float ox0 = std::max(p.x0, q.x0), ox1 = std::min(p.x1, q.x1);
        if (ox1 - ox0 < 1.0f) continue;
        const Clip& pc = s.playlist[p.ci];
        if (q.xfBelow >= 0 && &drawn[static_cast<size_t>(q.xfBelow)] == &p) {
          // J-118: a blended crossfade: no outline of the clip beneath; its fade-out as a faint curve.
          const EdgeFade& e = ccache.fades[p.ci].out;
          const double pEnd = tempoMap.secondsAt(static_cast<double>(pc.start + ccache.len[p.ci]));
          const float xa = std::max(p.x0, xOfD(tempoMap.tickAtSeconds(pEnd - e.len)));
          if (p.x1 - xa > 2 && q.body < q.y1 - 6) {
            ImVec2 pts[kFadePts];
            fadePath(xa, p.x1, q.body + 2, std::min(p.y1, q.y1) - 3, e, false, pts);
            dl->AddPolyline(pts, kFadePts, xfCurve(p.ink), ImDrawFlags_None, 1.25f);
          }
          continue;
        }
        // K-26: the clip beneath shows through (its ghost), so its ends inside
        // the top clip are its own rim colour, one crisp pixel down the body:
        // the light dashes read as stray, brighter grid lines. A selected clip
        // beneath keeps its lit dashed outline (its whole extent at a glance).
        const float ey0 = std::max(p.body, q.body), ey1 = std::min(p.y1, q.y1) - 1;
        if (p.sel) {
          dashH(ox0, ox1, std::max(p.y0, q.y0) + 0.5f, P.hot);
          dashH(ox0, ox1, std::min(p.y1, q.y1) - 0.5f, P.hot);
          if (p.x1 > q.x0 + 1 && p.x1 < q.x1 - 1) dashV(p.x1 - 0.5f, std::max(p.y0, q.y0), std::min(p.y1, q.y1), P.hot);
          if (p.x0 > q.x0 + 1 && p.x0 < q.x1 - 1) dashV(p.x0 + 0.5f, std::max(p.y0, q.y0), std::min(p.y1, q.y1), P.hot);
        } else if (ey1 - ey0 > 2) {
          const ImU32 edge = theme::withAlpha(p.rim, 0.75f);
          if (p.x1 > q.x0 + 1 && p.x1 < q.x1 - 1) dl->AddLine(ImVec2(std::floor(p.x1) - 1, ey0), ImVec2(std::floor(p.x1) - 1, ey1), edge, 1.0f);
          if (p.x0 > q.x0 + 1 && p.x0 < q.x1 - 1) dl->AddLine(ImVec2(std::floor(p.x0), ey0), ImVec2(std::floor(p.x0), ey1), edge, 1.0f);
        }
        // Crossfade: the fade-out of the clip beneath, drawn over the clip on top.
        if (pc.kind == ClipKind::Audio && p.ci < ccache.fades.size() && ccache.fades[p.ci].out.len > 0 && q.body < q.y1 - 6 &&
            !clipAnim.contains(pc.id)) {
          const EdgeFade& e = ccache.fades[p.ci].out;
          const double pEnd = tempoMap.secondsAt(static_cast<double>(pc.start + ccache.len[p.ci]));
          const float xa = std::max(p.x0, xOfD(tempoMap.tickAtSeconds(pEnd - e.len)));
          if (p.x1 - xa > 2 && xa < q.x1) {
            ImVec2 pts[kFadePts];
            fadePath(xa, p.x1, q.body + 2, std::min(p.y1, q.y1) - 3, e, false, pts);
            const ImU32 col = P.dark ? theme::mix(theme::rgb(ccache.color[p.ci]), P.paper, 0.55f) : theme::mix(theme::rgb(ccache.color[p.ci]), P.ink, 0.55f);
            dl->AddPolyline(pts, kFadePts, theme::withAlpha(col, 0.95f), ImDrawFlags_None, 1.6f);
          }
        }
      }
    dl->PopClipRect();
  }
  // Fade handles on top of everything (J-38): squares set the length, rings the curve tension.
  if (!fadeHandles.empty() && hovered) {
    float best = 7.0f;
    for (const auto& h : fadeHandles) {
      const float d = std::max(std::fabs(io.MousePos.x - h.pos.x), std::fabs(io.MousePos.y - h.pos.y));
      if (fadeDragClip == kNoId && gainDragClip == kNoId && d < best) best = d, fadeHoverClip = h.clip, fadeHoverKind = h.kind, fadeHoverMirror = h.mirror;
    }
  }
  // J-79 / K-414: the gain handle of the clip under the pointer (or being dragged);
  // bright + dashed volume line + dB readout when the handle is hovered or dragged.
  ObjectId gainHoverClip = kNoId;
  for (const GainLine& gln : gainLines) {
    if (hovered && gainDragClip == kNoId && fadeDragClip == kNoId && fadeHoverClip == kNoId && io.MousePos.x >= gln.hx0 - 3 &&
        io.MousePos.x <= gln.hx1 + 3 && std::fabs(io.MousePos.y - gln.y) <= 4.5f)
      gainHoverClip = gln.clip;
  }
  for (const GainLine& gln : gainLines) {
    const bool dragging = gainDragClip == gln.clip, hot = dragging || gainHoverClip == gln.clip;
    const Clip* lc = s.clip(gln.clip);
    const bool changed = lc && std::fabs(lc->gain - 1.0f) > 0.005f;
    if (hot) {
      const float lx0 = std::max(gln.x0 + 3, gMin.x), lx1 = std::min(gln.x1 - 3, gMax.x);
      for (float x = lx0; x < lx1; x += 6.0f)  // dashed, so the waveform still reads through it
        dl->AddLine(ImVec2(x, gln.y), ImVec2(std::min(x + 3.0f, lx1), gln.y), theme::withAlpha(P.dark ? P.paper : P.ink, 0.45f), 1.0f);
    }
    const float alpha = hot ? 1.0f : (gln.hotClip || changed ? 0.85f : 0.55f);
    const ImU32 edge = theme::withAlpha(P.ink, 0.7f * alpha);
    const ImU32 fill = hot ? P.hot : changed ? theme::withAlpha(P.accent, 0.92f) : theme::withAlpha(P.paper, 0.85f * alpha);
    dl->AddRectFilled(ImVec2(gln.hx0 - 1, gln.y - 2.5f), ImVec2(gln.hx1 + 1, gln.y + 2.5f), edge, 2.0f);
    dl->AddRectFilled(ImVec2(gln.hx0, gln.y - 1.5f), ImVec2(gln.hx1, gln.y + 1.5f), fill, 1.5f);
    if (dragging && lc) {  // discreet readout above the handle
      const std::string txt = clipgain::label(lc->gain);
      const float fs = theme::kFontCaption;
      const ImVec2 ts = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, txt.c_str());
      const float cx = (gln.hx0 + gln.hx1) * 0.5f;
      const ImVec2 p0(std::round(cx - ts.x * 0.5f - 5), std::round(gln.y - 8 - ts.y - 4)), p1(p0.x + ts.x + 10, p0.y + ts.y + 4);
      dl->AddRectFilled(p0, p1, theme::withAlpha(P.dark ? P.surface950 : P.ink, 0.78f), 3.0f);
      dl->AddText(a.fontRegular, fs, ImVec2(p0.x + 5, p0.y + 2), P.dark ? P.text : P.paper, txt.c_str());
    }
  }
  for (const auto& h : fadeHandles) {
    const bool hot = (fadeDragClip == h.clip && fadeDragKind == h.kind) || (fadeHoverClip == h.clip && fadeHoverKind == h.kind);
    const ImU32 fill = hot ? P.hot : theme::withAlpha(P.paper, 0.85f), edge = theme::withAlpha(P.ink, 0.7f);
    if (h.kind <= 2) {
      dl->AddRectFilled(ImVec2(h.pos.x - 3.5f, h.pos.y - 3.5f), ImVec2(h.pos.x + 3.5f, h.pos.y + 3.5f), edge, 1.0f);
      dl->AddRectFilled(ImVec2(h.pos.x - 2.5f, h.pos.y - 2.5f), ImVec2(h.pos.x + 2.5f, h.pos.y + 2.5f), fill, 1.0f);
    } else {
      dl->AddCircleFilled(h.pos, 4.0f, edge, 12);
      dl->AddCircleFilled(h.pos, 3.0f, hot ? P.hot : P.well, 12);
      dl->AddCircle(h.pos, 3.0f, fill, 12, 1.2f);
    }
  }
  // Empty arrangement: muted mark (guide §08 C).
  // K-615: too narrow for its words (a small plugin window, a thin pane): left out rather than broken word by word.
  gEmptyShown = s.playlist.empty() && gMax.x - gMin.x >= 160 && livetake::views().empty();  // (J-217: not under a take being recorded)
  if (gEmptyShown)
    ui::EmptyState(dl, gMin, gMax, "Empty arrangement", "Click to place the selected pattern, or drag one in from the list");
  // K-123: take lanes. One lane per take under the track: every clip of the take, the parts in the
  // comp (playing) lit in the take's colour, the rest dimmed; a swipe in progress shows its range.
  struct TakeSwipe {
    int track = -1, take = -1;
    Tick from = 0, to = 0;
    float x0 = 0;
  };
  static TakeSwipe tswipe;
  auto takeLaneTop = [&](int tr) { return yOf(tr) + hOf(tr); };  // hOf: the row with its automation, less the take lanes
  for (int tr = trackAt(gMin.y); tr < nTracks && yOf(tr) < gMax.y; ++tr) {
    const int nl = takeLaneN[static_cast<size_t>(tr)];
    if (nl <= 0) continue;
    const float top = takeLaneTop(tr);
    for (int k = 0; k < nl; ++k) {
      const float ly0 = top + static_cast<float>(k) * laneTH, ly1 = ly0 + laneTH;
      if (ly1 < gMin.y || ly0 > gMax.y) continue;
      dl->AddRectFilled(ImVec2(gMin.x, ly0), ImVec2(gMax.x, ly1), theme::withAlpha(P.well, k % 2 ? 0.30f : 0.45f));
      dl->AddLine(ImVec2(gMin.x, ly1 - 0.5f), ImVec2(gMax.x, ly1 - 0.5f), theme::withAlpha(P.line, 0.6f));
      for (size_t ci = 0; ci < s.playlist.size() && ci < ccache.valid.size(); ++ci) {
        const Clip& c = s.playlist[ci];
        if (c.track != tr || c.takeGroup == kNoId || c.take != k || !ccache.valid[ci]) continue;
        const float cx0 = xOf(c.start), cx1 = xOf(c.start + ccache.len[ci]);
        if (cx1 < gMin.x || cx0 > gMax.x) continue;
        const ImU32 base = theme::rgb(ccache.color[ci]);
        const bool sel = st.selected.count(c.id) > 0;
        const pixelgrid::Span sx = pixelgrid::block(cx0, cx1, dpp), sy = pixelgrid::block(ly0, ly1, dpp, 1.0f, 1.0f);
        const ImVec2 b0(sx.x0, sy.x0), b1(sx.x1, sy.x1);
        dl->AddRectFilled(b0, b1, c.muted ? theme::withAlpha(theme::mix(base, P.well, 0.7f), 0.55f) : theme::withAlpha(base, 0.62f), 2.0f);
        if (const Channel* ch = s.channel(c.source); ch && c.kind == ClipKind::Audio && b1.y - b0.y > 6)
          drawClipWave(dl, s, *ch, c, tempoMap, ImVec2(b0.x, b0.y + 2), ImVec2(b1.x, b1.y - 2), cx0, st.pxPerTick, gMin.x, gMax.x,
                       c.muted ? theme::withAlpha(theme::clipInk(base, true), 0.55f) : theme::clipInk(base, false));
        dl->AddRect(b0, b1, sel ? P.hot : c.muted ? theme::withAlpha(base, 0.35f) : theme::mix(base, P.paper, 0.35f), 2.0f, 0, c.muted ? 1.0f : 1.5f);
      }
      if (tswipe.track == tr && tswipe.take == k && tswipe.to != tswipe.from) {  // the swipe's range
        const float sx0 = xOf(std::min(tswipe.from, tswipe.to)), sx1 = xOf(std::max(tswipe.from, tswipe.to));
        dl->AddRectFilled(ImVec2(sx0, ly0 + 1), ImVec2(sx1, ly1 - 1), theme::withAlpha(P.hot, 0.22f));
        dl->AddRect(ImVec2(sx0, ly0 + 1), ImVec2(sx1, ly1 - 1), theme::withAlpha(P.hot, 0.8f), 0, 0, 1.0f);
      }
    }
  }
  // Playhead.
  if (a.engine.mode() == PlayMode::Song) {
    float x = std::round(xOf(static_cast<Tick>(a.engine.position())));
    dl->AddLine(ImVec2(x, gMin.y), ImVec2(x, gMax.y), P.playhead, 1.5f);
  }
  if (cg.kind == ClipGesture::Select && active) {  // K-520: from its corner in the song to the pointer, held inside the grid
    const ImVec2 c0(xOfD(cg.selTick), gMin.y + cg.selY - st.scrollY);
    const ImVec2 c1(gl::clampSafe(io.MousePos.x, gMin.x, gMax.x), gl::clampSafe(io.MousePos.y, gMin.y, gMax.y));
    dl->PushClipRect(gMin, gMax, true);
    dl->AddRectFilled(c0, c1, theme::withAlpha(P.accent, 0.12f));
    dl->AddRect(c0, c1, P.accent, 0, 1.5f, 0);
    dl->PopClipRect();
  }
  if (cg.kind == ClipGesture::Zoom && active) {
    const ImU32 zc = theme::rgb(theme::role::kZoom);
    dl->AddRectFilled(ImVec2(cg.start.x, gMin.y), ImVec2(io.MousePos.x, gMax.y), theme::withAlpha(zc, 0.10f));
    dl->AddRect(ImVec2(cg.start.x, gMin.y), ImVec2(io.MousePos.x, gMax.y), zc, 0, 1.2f, 0);
  }
  // K-418: compute the slice cut tick (snapping to nearest Slicer transient on audio clips when active).
  auto sliceCutSnap = [&](float mouseX, ObjectId clipId) -> pltools::TransientSnap {
    const Tick rawTick = std::max<Tick>(0, tickAt(mouseX));
    const Tick gridTick = std::max<Tick>(0, timeline::snapTick(mm, rawTick, snapG, Snap::Line));
    if (pltools::transientSnapActive(st.sliceSnapTransients, io.KeyCtrl, io.KeyAlt) && clipId != kNoId) {
      if (const Clip* cc = s.clip(clipId); cc && cc->kind == ClipKind::Audio) {
        const double maxTicks = static_cast<double>(pltools::kTransientSnapPx) / std::max(1e-6f, st.pxPerTick);
        return pltools::snapCutToTransient(s, *cc, tempoMap, rawTick, maxTicks, gridTick);
      }
    }
    return pltools::TransientSnap{false, gridTick, -1};
  };
  // PL-13: slice line positions glide between grid lines (J-37 smooth snap).
  auto sliceX = [&](uint64_t key, Tick t) {
    const smooth::Tracker<1>::Vec target{static_cast<double>(t)};
    if (!sliceAnim.contains(key)) sliceAnim.seed(key, target, animNow);
    return std::round(xOfD(sliceAnim.follow(key, target, animNow, animSnap, {animEpsTick})[0]));
  };
  if (cg.kind == ClipGesture::SliceLine && active) {  // the cut line, over the tracks dragged across
    const float x = sliceX(1, cg.startTick);
    const int t0 = std::min(cg.startTrack, trackAt(io.MousePos.y)), t1 = std::max(cg.startTrack, trackAt(io.MousePos.y));
    const float y0 = io.KeyShift ? gMin.y : yOf(t0), y1 = io.KeyShift ? gMax.y : yOf(t1) + hOf(t1);
    const ImU32 sc = theme::rgb(theme::role::kSlice);
    const float dx = std::fabs(io.MousePos.x - cg.start.x), dy = std::fabs(io.MousePos.y - cg.start.y);
    if (dx > 6.0f && dx > dy) {  // horizontal drag: a region cut (both ends), the inside lit
      const pltools::TransientSnap ts2 = sliceCutSnap(io.MousePos.x, hoverClip != kNoId ? hoverClip : cg.anchor);
      const float x2 = sliceX(2, ts2.tick);
      dl->AddRectFilled(ImVec2(std::min(x, x2), y0), ImVec2(std::max(x, x2), y1), theme::withAlpha(sc, 0.16f));
      dl->AddLine(ImVec2(x2, y0), ImVec2(x2, y1), ts2.snapped ? theme::rgb(theme::role::kSnap) : sc, 2.0f);
      dl->AddTriangleFilled(ImVec2(x2 - 4, y0), ImVec2(x2 + 4, y0), ImVec2(x2, y0 + 5), ts2.snapped ? theme::rgb(theme::role::kSnap) : sc);
    }
    dl->AddLine(ImVec2(x, y0), ImVec2(x, y1), sc, 2.0f);
    dl->AddTriangleFilled(ImVec2(x - 4, y0), ImVec2(x + 4, y0), ImVec2(x, y0 + 5), sc);
  } else if (st.tool == Tool::Slice && hovered && io.MousePos.x >= gMin.x && io.MousePos.y >= gMin.y && hoverClip != kNoId) {
    const pltools::TransientSnap ts = sliceCutSnap(io.MousePos.x, hoverClip);
    const float x = sliceX(1, ts.tick);
    const Clip* sc = s.clip(hoverClip);
    float y0 = io.KeyShift ? gMin.y : yOf(sc->track), y1 = io.KeyShift ? gMax.y : yOf(sc->track) + hOf(sc->track);
    if (ts.snapped) {
      const ImU32 tc = theme::rgb(theme::role::kSnap);
      dl->AddLine(ImVec2(x, y0), ImVec2(x, y1), theme::withAlpha(tc, 0.35f), 4.0f);
      dl->AddLine(ImVec2(x, y0), ImVec2(x, y1), tc, 2.0f);
      // Diamond transient-snap marker at top and bottom of the clip (shown before the click).
      const float d = 4.5f;
      dl->AddQuadFilled(ImVec2(x, y0), ImVec2(x + d, y0 + d), ImVec2(x, y0 + 2 * d), ImVec2(x - d, y0 + d), tc);
      dl->AddCircleFilled(ImVec2(x, y1 - 3.5f), 3.0f, tc);
      a.setHint(i18n::tr("Slice: snapped to transient (click to cut; Ctrl+Alt toggles transient snap)"));
    } else {
      dl->AddLine(ImVec2(x, y0), ImVec2(x, y1), theme::rgb(theme::role::kSlice), 1.5f);
    }
  } else {
    sliceAnim.clear();
  }
  dl->PopClipRect();

  // Ruler: bar numbers, beat ticks, markers, song end marker, playhead cap.
  dl->AddRectFilled(origin, ImVec2(fullX1, gMin.y), P.dark ? P.field : P.surface950);
  dl->AddLine(ImVec2(origin.x, gMin.y - 1), ImVec2(fullX1, gMin.y - 1), P.dark ? P.ink : P.lineStrong);
  const float rulerBot = rFoot;
  dl->PushClipRect(ImVec2(gMin.x, rY), ImVec2(gMax.x, rFoot), true);
  int hoverMarker = -1;
  float cycX0 = 1e9f, cycX1 = -1e9f;  // R13-10: the lit cycle area across the bar numbers (their ink turns dark)
  {
    // Time selection in the ruler.
    if (st.selEnd > st.selStart) {
      const float sx0 = selX0, sx1 = selX1;
      dl->AddRectFilled(ImVec2(sx0, rY + 2), ImVec2(sx1, rulerBot - 1), theme::withAlpha(P.accent, 0.38f), 2);
      dl->AddLine(ImVec2(sx0, rY + 2), ImVec2(sx0, rulerBot - 1), P.accent, 1.5f);
      dl->AddLine(ImVec2(sx1, rY + 2), ImVec2(sx1, rulerBot - 1), P.accent, 1.5f);
    } else if (s.cycleOn && s.cycleEnd > s.cycleStart) {
      // K-314 (A-05): no time selection: the song's saved loop plays over and over here too, outlined
      // in the ruler (a double-click in the ruler turns it off).
      const float sx0 = xOf(s.cycleStart), sx1 = xOf(s.cycleEnd);
      dl->AddRectFilled(ImVec2(sx0, rY + 2), ImVec2(sx1, rulerBot - 1), theme::withAlpha(P.accent, 0.14f), 2);
      dl->AddRect(ImVec2(sx0, rY + 2), ImVec2(sx1, rulerBot - 1), theme::withAlpha(P.accent, 0.70f), 2);
    }
    // K-123: with the record button armed and punching at the selection, the pre-roll before
    // the punch in and the post-roll after the punch out, hatched in the ruler.
    Tick pa = 0, pb = 0;  // checkpoint 56: Clips punches at its loop brace
    if (livelook::recordRange(a, pa, pb) && a.recordArmed && a.recPunch && a.engine.mode() == PlayMode::Song) {
      const float punchX0 = xOf(pa), punchX1 = xOf(pb);
      const double beat = static_cast<double>(s.ppq);
      const double pre = a.settings.getBool("record.preRoll") ? beat * std::max(0.0, a.settings.getNumber("record.preRollBeats")) : 0.0;
      const double post = a.settings.getBool("record.postRoll") ? beat * std::max(0.0, a.settings.getNumber("record.postRollBeats")) : 0.0;
      const float hy0 = rY + 2, hy1 = rulerBot - 1;
      auto hatch = [&](float x0, float x1) {
        if (x1 - x0 < 1) return;
        const ImU32 fill = theme::withAlpha(P.danger, 0.10f), line = theme::withAlpha(P.danger, 0.45f);
        dl->AddRectFilled(ImVec2(x0, hy0), ImVec2(x1, hy1), fill);
        dl->PushClipRect(ImVec2(x0, hy0), ImVec2(x1, hy1), true);
        const float h = hy1 - hy0;
        for (float x = x0 - h; x < x1; x += 6) dl->AddLine(ImVec2(x, hy1), ImVec2(x + h, hy0), line);
        dl->PopClipRect();
      };
      if (pre > 0) hatch(std::max(gMin.x, punchX0 - static_cast<float>(pre) * st.pxPerTick), punchX0);
      if (post > 0) hatch(punchX1, punchX1 + static_cast<float>(post) * st.pxPerTick);
    }
    // Minor ticks on the visible grid; labels on a coarser grid that leaves room for text.
    const Tick labelGrid = timeline::visibleGrid(s, st.pxPerTick, 64.0);
    ImFont* const numF = theme::numFont(a);
    const float numS = theme::kFontLabel, numY = rY + 4;
    if (mm.constant()) {
      // C44-20: counted from the arrangement's start (Clips: the end of the live area).
      for (Tick t = viewO + snapDown(std::max<Tick>(0, tickAt(gMin.x) - viewO), visGrid); xOf(t) < gMax.x; t += visGrid) {
        float x = std::round(xOf(t));
        bool major = (t - viewO) % labelGrid == 0;
        float len = major ? 10.0f : (t - viewO) % beatT == 0 ? 6.0f : 3.0f;
        vline(xOf(t), rulerBot - len, rulerBot - 1, major ? P.lineStrong : P.line);  // K-276: on the grid line's pixel
        if (major) {
          std::string lbl = timeline::rulerLabel(s, t - viewO, labelGrid);
          const bool onCyc = x + 3 >= cycX0 && x + 4 < cycX1;  // R13-10: dark on the yellow
          dl->AddText(numF, numS, ImVec2(x + 4, numY), onCyc ? theme::rgb(0x1E1A10) : (t - viewO) % barT == 0 ? P.text : P.textFaint, lbl.c_str());
        }
      }
    } else {  // K-179: ticks and numbers of the meter map; a short bar's number is dim
      std::vector<Tick> majors;
      timeline::forEachLine(mm, std::max<Tick>(0, tickAt(gMin.x - 40)), tickAt(gMax.x) + 1, labelGrid, [&](Tick t, int) { majors.push_back(t); });
      timeline::forEachLine(mm, std::max<Tick>(0, tickAt(gMin.x)), tickAt(gMax.x) + 1, visGrid, [&](Tick t, int k) {
        const bool major = std::binary_search(majors.begin(), majors.end(), t);
        const float len = major ? 10.0f : k >= timeline::kLineBeat ? 6.0f : 3.0f;
        vline(xOf(t), rulerBot - len, rulerBot - 1, major ? P.lineStrong : P.line);
      });
      float lastRight = -1e9f;
      for (Tick t : majors) {
        const float x = std::round(xOf(t));
        if (x + 4 < lastRight) continue;  // bars of a short section crowd: skip numbers that would overlap
        const std::string lbl = timeline::rulerLabel(mm, t, labelGrid);
        const bool bar = timeline::lineStrength(mm, t) == timeline::kLineBar;
        const bool shortBar = bar && mm.shortBar(t);
        const bool onCyc = x + 3 >= cycX0 && x + 4 < cycX1;  // R13-10: dark on the yellow
        dl->AddText(numF, numS, ImVec2(x + 4, numY), onCyc ? theme::rgb(onCyc && shortBar ? 0x4A4230 : 0x1E1A10) : bar && !shortBar ? P.text : P.textFaint, lbl.c_str());
        lastRight = x + 4 + numF->CalcTextSizeA(numS, 1e9f, 0, lbl.c_str()).x + 6;
      }
    }
    const int loopMk = ops::songLoopMarker(s);  // J-85: the active song loop marker (lit glyph)
    // Markers: a flag with the name (time signature markers show the meter).
    // c080-hype-bugs: the chips are laid out together first (markerchips::layout): markers at the same
    // place sit side by side (sections before keys) and a name with no room before the next place is cut
    // with an ellipsis, the whole names in a tooltip. Before, a key marker and a section marker on the
    // same bar were drawn over each other ("Chorus r").
    static std::vector<markerchips::Item> chipItems;
    static std::vector<size_t> chipMarker;
    static std::vector<std::string> chipLabel;
    chipItems.clear(), chipMarker.clear(), chipLabel.clear();
    for (size_t i = 0; i < s.markers.size(); ++i) {
      const Marker& mk = s.markers[i];
      // K-179: a meter-only marker shows in the meter lane; one with a name or an action keeps its chip.
      if (mk.isMeter() && mk.name.empty() && mk.action == MarkerAction::None) continue;
      const bool dragged = cg.kind == ClipGesture::MarkerDrag && cg.marker == static_cast<int>(i) && cg.moved;
      float x = std::round(xOf(dragged ? cg.markerTo : mk.pos));
      if (x < gMin.x - 2000 || x > gMax.x) continue;
      const bool songLoop = mk.action == MarkerAction::SongLoop;
      std::string lbl = mk.name;
      if (lbl.empty()) lbl = "\xE2\x80\xA2";  // bullet for unnamed markers
      static const char* const acts[] = {"", i18n::N_("marker loop"), i18n::N_("skip"), i18n::N_("pause"), i18n::N_("stop"), ""};
      if (mk.action != MarkerAction::None && !songLoop) lbl += std::string("  \xC2\xB7 ") + i18n::tr(acts[static_cast<int>(mk.action)]);
      const float glyph = songLoop ? 14.0f : 0.0f;  // J-85: the loop glyph before the name
      const float tw = a.fontRegular->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, lbl.c_str()).x + glyph;
      markerchips::Item it;
      it.x = x;
      it.want = tw + 8;
      it.order = mk.isKey() ? 1 : 0;
      chipItems.push_back(it);
      chipMarker.push_back(i);
      chipLabel.push_back(std::move(lbl));
    }
    const std::vector<markerchips::Chip> chips = markerchips::layout(chipItems, 22.0f, 2.0f, 1e9f);
    int hoverGroup = -1;
    for (size_t ci = 0; ci < chips.size(); ++ci) {
      const markerchips::Chip& chip = chips[ci];
      if (!chip.shown || chip.x1 < gMin.x - 1) continue;
      const size_t i = chipMarker[ci];
      const Marker& mk = s.markers[i];
      const bool dragged = cg.kind == ClipGesture::MarkerDrag && cg.marker == static_cast<int>(i) && cg.moved;
      const float x = chip.x0;
      const bool songLoop = mk.action == MarkerAction::SongLoop;
      const std::string& lbl = chipLabel[ci];
      const float glyph = songLoop ? 14.0f : 0.0f;  // J-85: the loop glyph before the name
      ImVec2 f0(x, rY + 13), f1(chip.x1, rFoot - 2);
      bool hov = hovered && io.MousePos.x >= f0.x && io.MousePos.x < f1.x && io.MousePos.y >= rY && io.MousePos.y < rFoot;
      if (hov) hoverMarker = static_cast<int>(i), hoverGroup = chip.group;
      const bool live = songLoop && static_cast<int>(i) == loopMk;
      const ImU32 ink = live ? P.hot : mk.timeSigNum > 0 ? P.textDim : P.text;
      dl->AddRectFilled(f0, f1, hov || dragged ? P.surface600 : P.surface700, 2.0f, ImDrawFlags_RoundCornersRight);
      // J-139: the marker's tick is the chip's own left edge, only as tall as the chip, in a quiet
      // role colour (the loop marker keeps its lit colour, softer when it is not the active one).
      const ImU32 tick = songLoop ? theme::withAlpha(P.hot, live ? 0.85f : 0.45f)
                                  : theme::withAlpha(mk.timeSigNum > 0 ? P.textFaint : P.textDim, hov || dragged ? 0.8f : 0.55f);
      dl->AddRectFilled(ImVec2(x, f0.y), ImVec2(x + 2, f1.y), tick);
      if (songLoop) ui::drawIconBox(dl, ui::Icon::Loop, ImVec2(x + 4 + glyph * 0.5f, (f0.y + f1.y) * 0.5f), 12.0f, live ? P.hot : P.textDim);
      ImFont* mf = mk.timeSigNum > 0 ? a.fontMono : a.fontRegular;
      // c080-hype-bugs: the name within its chip (cut with an ellipsis when the chip is narrower than it)
      theme::textEllipsis(dl, mf, theme::kFontLabel,
                          ImVec2(x + 4 + glyph, f0.y),
                          std::max(1.0f, f1.x - x - 4 - glyph - 2.0f), live ? P.text : ink, lbl.c_str());
      if (ImU32 fc = 0; const float fl = collabui::hasFlash(a) ? collabui::flash(a, collabchat::markerFlashKey(mk.pos), &fc) : 0.0f) {
        dl->AddRectFilled(f0, f1, theme::withAlpha(fc, 0.30f * fl), 2.0f);
        dl->AddRect(f0, f1, theme::withAlpha(fc, 0.95f * fl), 2.0f, 0, 2.0f);
        dl->AddLine(ImVec2(x, f1.y), ImVec2(x, gMax.y), theme::withAlpha(fc, 0.65f * fl), 2.0f);
      }
    }
    if (hoverGroup >= 0 && cg.kind != ClipGesture::MarkerDrag) {  // c080-hype-bugs: a cut or crowded place names every marker there
      bool crowded = false;
      for (const markerchips::Chip& c : chips) crowded = crowded || (c.group == hoverGroup && (c.cut || !c.shown || c.groupSize > 1));
      if (crowded) {
        std::string tip;
        for (size_t ci = 0; ci < chips.size(); ++ci)
          if (chips[ci].group == hoverGroup) tip += (tip.empty() ? "" : "\n") + chipLabel[ci];
        ImGui::SetTooltip("%s", tip.c_str());
      }
    }
    if (viewO == 0 && s.live.areaEnd > 0) {
      float lx = std::round(xOf(s.live.areaEnd));
      if (lx > gMin.x - 60 && lx < gMax.x + 60) {
        dl->AddLine(ImVec2(lx, rY + 2), ImVec2(lx, rFoot - 1), P.lineStrong, 2.0f);
        dl->AddText(a.fontMono, theme::kFontLabel, ImVec2(lx - 34, rY + 13), liveMode ? P.text : P.textFaint, "LIVE");
      }
    }
    if (songLen > 0) {
      float xe = std::round(xOf(songLen));
      dl->AddTriangleFilled(ImVec2(xe - 5, rulerBot - 9), ImVec2(xe + 5, rulerBot - 9), ImVec2(xe, rulerBot - 2), P.textFaint);
    }
    if (a.engine.mode() == PlayMode::Song) {
      float x = std::round(xOf(static_cast<Tick>(a.engine.position())));
      dl->AddTriangleFilled(ImVec2(x - 5, rulerBot - 9), ImVec2(x + 5, rulerBot - 9), ImVec2(x, rulerBot - 1), P.playhead);
    }
  }
  dl->PopClipRect();
  // K-179: the meter lane (its own pointer handling, menu and editor; Delete there removes a change, not clips).
  const bool inMeterLane =
      laneH > 0 && meterui::lane(a, dl, mm, ImVec2(gMin.x, rLaneY), ImVec2(gMax.x, rY), gMin.x - st.scrollX, st.pxPerTick, hovered);
  // K-102: the chord lane (its own pointer, menus and keys; a click there leaves the clips alone).
  const bool inChordLane = chordH > 0 && harmonyui::lane(a, dl, ImVec2(gMin.x, rFoot), ImVec2(gMax.x, gMin.y), gMin.x - st.scrollX, st.pxPerTick,
                                                         hovered, static_cast<Tick>(snapG));
  if (inChordLane && harmonyui::tookClick()) st.selected.clear();

  // Track headers (FL layout): name top left, "..." handle bottom left (drag:
  // reorder, click: track menu), round switch bottom right (mute; right-click:
  // solo), colour strip, resize grip along the bottom edge.
  const float headBottom = gMax.y;
  // K-112c (pre-merge): Studio fills its header column inside the clip, as on main (unclipped, a
  // fractional grid edge lost the playhead's left pixel).
  dl->PushClipRect(ImVec2(headX0, gMin.y), ImVec2(headX1, headBottom), true);
  dl->AddRectFilled(ImVec2(headX0, gMin.y), ImVec2(headX1, gMax.y), P.dark ? P.field : P.surface950);
  dl->AddLine(ImVec2(gMin.x - 1, gMin.y), ImVec2(gMin.x - 1, gMax.y), P.dark ? P.ink : P.line);
  livelook::HeaderPart liveHeadPart = livelook::HeaderPart::None;  // K-112c: the Live header part under the pointer
  int liveHeadTrack = -1;
  int headResize = -1;  // track whose header's bottom edge is under the pointer
  int headHandle = -1;  // track whose "..." handle is under the pointer
  int headLed = -1;     // track whose mute switch is under the pointer
  int headChip = -1;    // K-358 R4: track whose comp chip is under the pointer
  ImVec2 headChipAnchor(0, 0);
  bool headLedSolo = false;  // Logic look: the pointer is on the S button (solo), not M
  int headArm = -1, headPan = -1;  // Logic look: the R button / the pan knob under the pointer
  int headMon = -1;                // R10-03: the I button (input monitoring) under the pointer
  int headPower = -1;              // Logic look: the power button (the track's plugins run or sleep)
  int headIcon_ = -1;              // R01-23: the track icon under the pointer (Logic look)
  static int iconMenuTrack = -1;
  static int panDrag = -1;         // Logic look: the track whose pan knob is being dragged
  static double panFrom = 0;  // R13-08: the value as it was (a double: a click alone writes nothing)
  static float panY = 0;
  int headVol = -1;                // Logic look: the volume slider under the pointer
  int laneHead = -1;               // K-112b (b4): the automation lane header (its parameter button) under the pointer
  static int laneMenu = -1;        // and the track whose parameter menu is open
  int laneModeHead = -1;           // K-112B: the lane header's automation mode button under the pointer
  int laneRowHead = -1;            // R03-05: the rest of the lane's header row under the pointer
  static int laneModeMenu = -1;    // and the track whose mode menu is open
  static int volDrag = -1;         // and the track whose slider is being dragged
  static double volFrom = 0;  // (normalized)
  static float volX = 0, volW = 1;
  static bool knobMoved = false;  // R13-08: the pointer has moved since the press on a header slider or knob
  int headName = -1;    // track whose name text is under the pointer (double-click renames)
  int headModeTrack = -1, headModeCtl = 0;  // PL-08: audio / instrument track control under the pointer
  static int inputTrack = -1;               // track whose input popup is open
  static int renaming = -1;
  static ObjectId menuClip = kNoId;
  static int lgBgTrack = -1;  // R01-01: the Tracks layout's background menu: where it opened
  static Tick lgBgTick = 0;
  // GitHub #46: a header pressed (its "..." handle or its body) and, once the pointer moves, dragged
  // with the selected headers to a new place: an insertion line shows where they land, Esc or a
  // right-click cancels, the release moves them (one undo step). A click on the handle opens the
  // track menu; a click on the body selects the track (Ctrl: adds or removes it, Shift: a range).
  struct HeadDrag {
    int track = -1;          // the header pressed (-1: none)
    bool handle = false;     // pressed on the "..." handle
    bool active = false;     // the pointer moved: dragging
    bool cancelled = false;  // Esc / right-click: nothing happens on release
    ImVec2 at;               // where it was pressed
    std::vector<int> tracks; // what moves (the selection, groups included at the drop)
    std::set<int> moving;    // ... with the groups they head (drawn lit)
    int before = -1;         // the insertion point (0 .. nTracks)
  };
  static HeadDrag hd;
  static int selAnchor = -1;  // Shift+click ranges start here
  static int takeMenuTrack = -1, takeMenuTake = -1;
  static int resizing = -1;  // the header whose height is being dragged
  for (const std::vector<int>& to : st.trackMoves) {  // K-94: tracks inserted or deleted meanwhile (a collaborator's edit)
    for (int* t : {&iconMenuTrack, &panDrag, &laneMenu, &laneModeMenu, &volDrag, &inputTrack, &renaming, &lgBgTrack, &hd.track, &selAnchor, &takeMenuTrack, &resizing})
      *t = trackorder::movedTrack(to, *t);
    std::set<int> moving;
    for (int t : hd.moving)
      if (const int n = trackorder::movedTrack(to, t); n >= 0) moving.insert(n);
    hd.moving = std::move(moving);
    for (int& t : hd.tracks) t = trackorder::movedTrack(to, t);
    hd.tracks.erase(std::remove(hd.tracks.begin(), hd.tracks.end(), -1), hd.tracks.end());
  }
  st.trackMoves.clear();
  for (auto it = st.trackSel.begin(); it != st.trackSel.end();) it = *it < nTracks ? std::next(it) : st.trackSel.erase(it);
  const int dragTrack = hd.active && !hd.cancelled ? hd.track : -1;
  if (gDevRowsAsked) {  // K-112c (dev): the rows as drawn, for the Clips views' track checks
    gDevRowsAsked = false;
    std::printf("plrows n %d\n", nTracks);
    for (int i = 0; i < nTracks; ++i)
      std::printf("plrow %d \"%s\" %.0f %.0f top %.0f h %.0f lane %.0f bus %d grid %.0f %.0f %.0f\n", i, playlistTrackName(s, static_cast<size_t>(i)).c_str(),
                  static_cast<double>(headX0 + 24), static_cast<double>((yOf(i) + yOf(i + 1)) * 0.5f), static_cast<double>(yOf(i)),
                  static_cast<double>(hOf(i)), 0.0, 0, static_cast<double>(gMin.x),
                  static_cast<double>(gMin.y), static_cast<double>(gMax.y));  // (R09-01: the row's top, height, lane, bus and the grid)
    // K-477 H0: where a song tick is drawn (x = grid left + tick * pxPerTick - scrollX)
    std::printf("plview pxPerTick %.6f scrollX %.2f gridLeft %.2f\n", static_cast<double>(st.pxPerTick), static_cast<double>(st.scrollX),
                static_cast<double>(gMin.x));
  }
  auto headLit = [&](int tr) { return hd.active && !hd.cancelled && hd.moving.count(tr) > 0; };
  // K-12: the track "+" (View > Track + button): on the hovered header, left of the mute switch on its line.
  int headPlus = -1;            // track whose "+" is under the pointer
  ImVec2 headPlusAnchor(0, 0);  // its menu's corner (under the button)
  // K-123: the take lanes' headers: "Take N", lit while some part of it is in the comp.
  int takeHeadTrack = -1, takeHeadTake = -1;  // the lane header under the pointer
  for (int tr = trackAt(gMin.y); tr < nTracks && yOf(tr) < gMax.y; ++tr) {
    const int nl = takeLaneN[static_cast<size_t>(tr)];
    if (nl <= 0) continue;
    const std::vector<char> inComp = takes::takesInComp(s, tr);
    for (int k = 0; k < nl; ++k) {
      ImU32 tc = P.hot;  // the take's own colour (its clips' channel)
      for (const Clip& c : s.playlist)
        if (c.track == tr && c.takeGroup != kNoId && c.take == k)
          if (const Channel* ch = s.channel(c.source)) {
            tc = theme::rgb(ch->color);
            break;
          }
      const float ly0 = takeLaneTop(tr) + static_cast<float>(k) * laneTH, ly1 = ly0 + laneTH;
      if (ly1 < gMin.y || ly0 > gMax.y) continue;
      const bool lit = static_cast<size_t>(k) < inComp.size() && inComp[static_cast<size_t>(k)];
      const bool hov = hovered && io.MousePos.x >= headX0 && io.MousePos.x < headX1 && io.MousePos.y >= ly0 && io.MousePos.y < ly1 && io.MousePos.y >= gMin.y;
      if (hov) takeHeadTrack = tr, takeHeadTake = k;
      const ImVec2 h0(headX0 + 2 + 10, ly0 + 1), h1(headX1 - 3, ly1 - 1);
      dl->AddRectFilled(h0, h1, hov ? P.surface700 : theme::mix(P.surface800, P.ink, 0.25f), theme::radiusSm());
      dl->AddRectFilled(h0, ImVec2(h0.x + 3, h1.y), lit ? tc : P.lineStrong, theme::radiusSm(), ImDrawFlags_RoundCornersLeft);
      const std::string label = recordrows::laneLabel(k, h1.x - h0.x);  // K-123: "Take 2", or "2" beside the controls
      const float fy = std::round((ly0 + ly1 - theme::kFontCaption) * 0.5f) - 1;
      const float labelX1 = recordrows::drawLaneHeader(a, dl, tr, k, h0, h1, hov);  // K-123: rating dots, solo
      theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption, ImVec2(h0.x + 10, fy), labelX1 - h0.x - 10, lit ? P.text : P.textDim, label.c_str());
      if (lit) dl->AddCircleFilled(ImVec2(h1.x - 10, (ly0 + ly1) * 0.5f), 3.0f, tc, 12);
    }
  }
  const bool plusOn = trackplusui::enabled(a);
  const int plusMenu = trackplusui::menuTrack();
  static std::vector<float> plusFade;  // per track hover fade of the "+"
  if (plusFade.size() != static_cast<size_t>(nTracks)) plusFade.assign(static_cast<size_t>(nTracks), 0.0f);
  trackplusui::DevGeom& tpg = trackplusui::devGeom();
  tpg.on = plusOn;
  tpg.track = -1;
  for (int tr = trackAt(gMin.y); tr < nTracks && yOf(tr) < gMax.y; ++tr) {
    float y = yOf(tr), th = hOf(tr);
    if (th < 1) continue;  // inside a folded group
    const PlaylistTrack& t = s.tracks[static_cast<size_t>(tr)];
    const float indent = 8.0f * static_cast<float>(std::min(groupDepth[static_cast<size_t>(tr)], 3));
    bool hovHead = hovered && io.MousePos.x >= headX0 && io.MousePos.x < headX1 && io.MousePos.y >= y && io.MousePos.y < y + th &&
                   io.MousePos.y >= gMin.y;
    ImVec2 h0(headX0 + 2, y + 1), h1(headX1 - 3, y + th - 1);
    const bool coloured = t.color != PlaylistTrack{}.color;
    const ImU32 tc = theme::content(t.color);
    const bool selHead = st.trackSel.count(tr) > 0;
    ImU32 face = theme::mix(hovHead || headLit(tr) || selHead ? P.surface700 : P.surface800, tc, t.muted ? 0.04f : coloured ? 0.16f : 0.06f);
    dl->AddRectFilled(h0, h1, theme::mix(face, P.ink, 0.35f), theme::radiusSm());
    dl->AddRectFilled(h0, ImVec2(h1.x, h1.y - 1), face, theme::radiusSm());
    dl->AddLine(ImVec2(h0.x + 6, h0.y + 0.5f), ImVec2(h1.x - 2, h0.y + 0.5f), theme::withAlpha(P.paper, P.dark ? 0.10f : 0.5f));
    if (coloured) dl->AddRectFilled(h0, ImVec2(h0.x + 4, h1.y), tc, theme::radiusSm(), ImDrawFlags_RoundCornersLeft);
    if (headLit(tr)) dl->AddRect(h0, h1, theme::withAlpha(P.hot, 0.7f), theme::radiusSm(), 1.5f, 0);
    else if (selHead) dl->AddRect(h0, h1, theme::withAlpha(P.hot, 0.45f), theme::radiusSm(), 1.0f, 0);
    bool nearEdge = hovered && io.MousePos.x >= headX0 && io.MousePos.x < headX1 && std::fabs(io.MousePos.y - (y + th)) < 3.0f &&
                    io.MousePos.y >= gMin.y;
    const bool roomy = th >= 30;  // two lines: name above, handle + switch below
    float nameY = roomy ? y + 4.0f : y + (th - theme::kFontCaption) * 0.5f - 1;
    float nameX = h0.x + 8 + indent;
    if (t.groupSize > 0) {  // group: fold arrow
      ImVec2 c(nameX + 4, nameY + 7);
      if (t.folded)
        ui::drawIconFit(dl, ui::Icon::Right, ImVec2(c.x - 3, c.y - 4), ImVec2(c.x + 3, c.y + 4), P.textDim);
      else
        ui::drawIconFit(dl, ui::Icon::Down, ImVec2(c.x - 4, c.y - 2), ImVec2(c.x + 4, c.y + 3), P.textDim);
      nameX += 12;
    }
    const float lineY = roomy ? h1.y - 8.0f : nameY + 7.0f;  // handle / switch line
    // Mute switch: lit in the track colour (the accent purple for uncoloured tracks).
    const ImVec2 ledC(h1.x - 10, lineY);
    const bool ledHot = hovHead && std::fabs(io.MousePos.x - ledC.x) < 8 && std::fabs(io.MousePos.y - ledC.y) < 8;
    if (ledHot) headLed = tr;
    const ImU32 ledCol = coloured ? theme::mix(tc, P.paper, 0.25f) : theme::rgb(theme::role::kStamp);
    dl->AddCircleFilled(ledC, 5.0f, theme::mix(P.ink, face, 0.3f));
    dl->AddCircle(ledC, 5.0f, ledHot ? P.hot : theme::withAlpha(ledCol, t.muted ? 0.45f : 0.9f), 16, 1.4f);
    if (!t.muted) dl->AddCircleFilled(ledC, 2.6f, ledCol);
    // "..." handle.
    const ImVec2 hc0(h0.x + 6 + indent, lineY - 5);
    // K-12: the "+" slot sits right of the mode controls (before the lock / live marks and the switch);
    // it is kept free on every header that offers it, so the controls never move when it fades in.
    const float slotX1 = h1.x - 20 - (t.locked ? 16.0f : 0.0f) - (liveMode ? 14.0f : 0.0f);
    const bool plusOffered = plusOn && trackplusui::offeredOn(s, tr) && slotX1 - trackplusui::kSlotW > hc0.x + 22;
    const ImVec2 plusC(std::round(slotX1 - trackplusui::kHalf - 2), lineY);
    float plusA = 0;
    bool plusHot = false;
    if (plusOffered) {
      float& f = plusFade[static_cast<size_t>(tr)];
      const float target = hovHead || plusMenu == tr || dragTrack == tr ? 1.0f : 0.0f;
      f += (target - f) * std::min(1.0f, io.DeltaTime * 16.0f);
      if (std::fabs(target - f) < 0.02f) f = target;
      plusA = f;
      plusHot = hovHead && std::fabs(io.MousePos.x - plusC.x) <= trackplusui::kHalf + 2 && std::fabs(io.MousePos.y - plusC.y) <= trackplusui::kHalf + 2;
      if (plusHot) {
        headPlus = tr;
        headPlusAnchor = ImVec2(plusC.x - trackplusui::kHalf, plusC.y + trackplusui::kHalf + 4);
        nearEdge = false;
      }
    }
    if (nearEdge) headResize = tr;
    const bool handleHot = hovHead && !ledHot && !plusHot && io.MousePos.x >= hc0.x - 2 && io.MousePos.x < hc0.x + 20 && std::fabs(io.MousePos.y - lineY) < 7;
    if (handleHot) headHandle = tr;
    if (roomy || th >= 22)
      ui::drawIconFit(dl, ui::Icon::More, ImVec2(hc0.x + 2.8f, lineY - 0.2f), ImVec2(hc0.x + 14.2f, lineY + 2.2f), handleHot || dragTrack == tr ? P.hot : P.textFaint);
    float nameRight = roomy ? h1.x - 6 : h1.x - 22;
    if (!roomy && plusA > 0.01f) nameRight = std::min(nameRight, plusC.x - trackplusui::kHalf - 4);  // one line: the name gives way
    float nameX0 = 0, iconX1 = 0;
    if (roomy || th >= 18) {
      float nx = roomy ? nameX : nameX + 18;
      // J-211: the track icon before the name, in a box that fits the track's
      // height (left out when the header is too narrow to keep some name).
      if (const float box = trackicons::boxFor(roomy ? 16.0f : th - 2.0f, 14.0f); t.icon > 0 && box > 0 && nameRight - nx >= box + 44) {
        trackicons::draw(dl, t.icon, ImVec2(std::round(nx + box * 0.5f), std::round(nameY + (theme::kFontCaption + 1) * 0.5f + 0.5f)), box,
                         t.muted ? P.textFaint : P.textDim);
        nx += box + 4;
      }
      nx += trackui::drawNameGlyph(a, dl, tr, ImVec2(nx, nameY));  // PL-08: audio / instrument track glyph
      if (freeze::Unit fu; freezeui::trackUnit(s, tr, fu) && freezeui::hasMarker(a, fu)) {  // K-87: its channel / track frozen or asleep
        freezeui::drawMarker(a, dl, fu, ImVec2(nx + 5, nameY + theme::kFontCaption * 0.5f + 1), 10);
        nx += 13;
      }
      iconX1 = nx;
      nameX0 = nx;
      const std::string shownName = playlistTrackName(s, static_cast<size_t>(tr));
      theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption + 1, ImVec2(nx, nameY), nameRight - nx, t.muted ? P.textFaint : P.text,
                          shownName.c_str());
      // The name's own box (the text as drawn, at least a short word wide) is where a double-click renames.
      const float textW = a.fontRegular->CalcTextSizeA(theme::kFontCaption + 1, FLT_MAX, 0.0f, shownName.c_str()).x;
      if (compui::chipWidth(a, tr) > 0) compui::noteHeader(tr, textW > nameRight - nx + 0.5f);  // K-358 R4 (dev: the name kept whole?)
      const float nameHitX1 = std::min(nameRight, nx + std::max(textW, 28.0f)) + 3;
      if (hovHead && !ledHot && !plusHot && !handleHot && io.MousePos.x >= nx - 3 && io.MousePos.x < nameHitX1 &&
          io.MousePos.y >= nameY - 3 && io.MousePos.y < nameY + theme::kFontCaption + 4)
        headName = tr;
    }
    {  // PL-08: input / monitoring / arm (audio tracks), channel (instrument tracks) between the handle and the switch
      const float cx1 = slotX1 - (plusOffered ? trackplusui::kSlotW : 0.0f);
      float cx0 = hc0.x + 18;
      // K-358 R4: the comp chip right after the handle (the name keeps the first line whole). The mode controls keep
      // their room at the right; where the version's name does not fit, the chip shows its number (the hint names it).
      if (roomy) {
        const float keep = compui::controlsRoom(a, tr), room = cx1 - keep - 4 - (cx0 + 2);
        const int form = compui::chipForm(a, tr, room);
        if (form > 0) {
          const float cw = compui::chipWidth(a, tr, form == 2);
          if (compui::drawChip(a, dl, tr, cx0 + 2, cx0 + 2 + cw, lineY - theme::kFontCaption * 0.5f, hovHead && !ledHot && !plusHot && !handleHot, form == 2))
            headChip = tr, headChipAnchor = ImVec2(cx0 + 2, lineY + theme::kFontCaption * 0.5f + 4);
          devNoteRectAt("compchip", cx0 + 4, lineY - 5, cx0 + cw, lineY + 5);
          cx0 += 2 + cw + 4;
        }
      }
      if (const int ctl = trackui::drawHeader(a, dl, tr, cx0, cx1, lineY, hovHead && !ledHot && !handleHot && !plusHot && headChip != tr, roomy)) {
        headModeTrack = tr;
        headModeCtl = ctl;
      }
      if (plusOffered) {
        trackplusui::drawButton(a, dl, tr, plusC, plusA, plusHot);
        if (plusA > 0.01f && (hovHead || plusMenu == tr)) {  // K-12 dev geometry: the "+" and its neighbours
          tpg.track = tr;
          tpg.x0 = plusC.x - trackplusui::kHalf, tpg.x1 = plusC.x + trackplusui::kHalf;
          tpg.y0 = plusC.y - trackplusui::kHalf, tpg.y1 = plusC.y + trackplusui::kHalf;
          const bool named = (roomy || th >= 18) && nameX0 > 0;
          tpg.nameX0 = named ? nameX0 : 0, tpg.nameX1 = named ? nameRight : 0;
          tpg.nameY0 = named ? nameY : 0, tpg.nameY1 = named ? nameY + theme::kFontCaption + 1 : 0;
          tpg.handleX0 = hc0.x - 2, tpg.handleX1 = hc0.x + 20;
          tpg.ledX0 = ledC.x - 6, tpg.ledX1 = ledC.x + 6;
          tpg.ctlX0 = hc0.x + 18, tpg.ctlX1 = cx1;
          tpg.iconX1 = iconX1;
        }
      }
    }
    if (liveMode && a.engine.liveActive(tr) != kNoId)  // live: a clip plays on this track
      ui::drawIconFit(dl, ui::Icon::Play, ImVec2(h1.x - 30, lineY - 4), ImVec2(h1.x - 24, lineY + 4), P.accent);
    if (t.locked) ui::drawIcon(dl, ui::Icon::Lock, ImVec2(h1.x - (liveMode ? 42 : 26), lineY), 11, P.textDim);
    if (nearEdge) {
      const float gx = (h0.x + h1.x) * 0.5f;
      for (int d = -2; d <= 2; ++d) dl->AddCircleFilled(ImVec2(gx + static_cast<float>(d) * 4.0f, h1.y - 1.5f), 1.0f, P.hot, 6);
    }
  }
  dl->PopClipRect();

  // Vertical scroller (left of the headers) and horizontal scroller (above the ruler).
  const float gridH = gMax.y - gMin.y;
  // C44-20: the scroller spans the arrangement from its start (in Clips, after the live area).
  const float oPx = static_cast<float>(viewO) * st.pxPerTick;
  const float contentW = std::max(static_cast<float>(std::max<Tick>(0, songLen - viewO) + 8 * std::max<Tick>(1, s.barTicks())) * st.pxPerTick, st.scrollX - oPx + gridW);
  const ImVec2 vb0 = ImVec2(vbarX0, gMin.y), vb1 = ImVec2(vbarX0 + vbarW - 2, gMax.y);
  const ImVec2 hb0 = ImVec2(gMin.x, origin.y + 1), hb1 = ImVec2(gMax.x, rLaneY - 1);
  const float vThumbH = std::max(kThumbMinV, (vb1.y - vb0.y) * std::min(1.0f, gridH / std::max(1.0f, totalH)));
  const float vThumbY = vb0.y + (totalH > gridH ? (vb1.y - vb0.y - vThumbH) * std::clamp(st.scrollY / (totalH - gridH), 0.0f, 1.0f) : 0.0f);  // J-67: overscroll keeps the thumb in its rail
  const float hThumbW = std::max(kThumbMinH, (hb1.x - hb0.x) * std::min(1.0f, gridW / std::max(1.0f, contentW)));
  const float hThumbX = hb0.x + (contentW > gridW ? (hb1.x - hb0.x - hThumbW) * std::clamp((st.scrollX - oPx) / (contentW - gridW), 0.0f, 1.0f) : 0.0f);
  const bool overV = hovered && io.MousePos.x >= vb0.x && io.MousePos.x < vb1.x + 2 && io.MousePos.y >= vb0.y && io.MousePos.y < vb1.y;
  const bool overH = hovered && io.MousePos.x >= hb0.x && io.MousePos.x < hb1.x && io.MousePos.y >= origin.y && io.MousePos.y < rLaneY;
  // K-24: the thumbs' ends are zoom handles (a third of a short thumb at most).
  const float vCap = std::min(7.0f, vThumbH / 3.0f), hCap = std::min(8.0f, hThumbW / 3.0f);
  int overEnd = 0;
  if (overV && io.MousePos.y >= vThumbY && io.MousePos.y < vThumbY + vCap) overEnd = 3;
  else if (overV && io.MousePos.y >= vThumbY + vThumbH - vCap && io.MousePos.y < vThumbY + vThumbH) overEnd = 4;
  else if (overH && io.MousePos.x >= hThumbX && io.MousePos.x < hThumbX + hCap) overEnd = 5;
  else if (overH && io.MousePos.x >= hThumbX + hThumbW - hCap && io.MousePos.x < hThumbX + hThumbW) overEnd = 6;
  const int litEnd = barDrag >= 3 ? barDrag : overEnd;
  const bool vBusy = barDrag == 1 || barDrag == 3 || barDrag == 4, hBusy = barDrag == 2 || barDrag == 5 || barDrag == 6;
  dl->AddRectFilled(ImVec2(vbarX0, gMin.y), ImVec2(vbarX0 + vbarW, gMax.y), P.dark ? P.well : P.surface950);
  if (vbarW > 0) dl->AddRectFilled(ImVec2(vb0.x + 2, vThumbY), ImVec2(vb1.x, vThumbY + vThumbH), scrollbarui::thumbFace(vBusy || overV), 3);
  dl->AddRectFilled(ImVec2(gMin.x, origin.y), ImVec2(gMax.x, rLaneY), P.dark ? P.well : P.surface950);
  if (hbarH > 0) dl->AddRectFilled(ImVec2(hThumbX, hb0.y + 2), ImVec2(hThumbX + hThumbW, hb1.y - 1), scrollbarui::thumbFace(hBusy || overH), 3);
  {  // K-24: end handles: a grip line at each end while the scroller is hovered, the end under the pointer (or dragged) lit
    const ImU32 grip = P.dark ? P.textFaint : P.textDim;
    if (overV || vBusy) {
      const float x0 = vb0.x + 3, x1 = vb1.x - 1;
      if (litEnd == 3) dl->AddRectFilled(ImVec2(vb0.x + 2, vThumbY), ImVec2(vb1.x, vThumbY + vCap), P.hot, 3, ImDrawFlags_RoundCornersTop);
      else dl->AddLine(ImVec2(x0, vThumbY + vCap - 0.5f), ImVec2(x1, vThumbY + vCap - 0.5f), grip, 1.0f);
      if (litEnd == 4) dl->AddRectFilled(ImVec2(vb0.x + 2, vThumbY + vThumbH - vCap), ImVec2(vb1.x, vThumbY + vThumbH), P.hot, 3, ImDrawFlags_RoundCornersBottom);
      else dl->AddLine(ImVec2(x0, vThumbY + vThumbH - vCap + 0.5f), ImVec2(x1, vThumbY + vThumbH - vCap + 0.5f), grip, 1.0f);
    }
    if (overH || hBusy) {
      const float y0 = hb0.y + 4, y1 = hb1.y - 3;
      if (litEnd == 5) dl->AddRectFilled(ImVec2(hThumbX, hb0.y + 2), ImVec2(hThumbX + hCap, hb1.y - 1), P.hot, 3, ImDrawFlags_RoundCornersLeft);
      else dl->AddLine(ImVec2(hThumbX + hCap - 0.5f, y0), ImVec2(hThumbX + hCap - 0.5f, y1), grip, 1.0f);
      if (litEnd == 6) dl->AddRectFilled(ImVec2(hThumbX + hThumbW - hCap, hb0.y + 2), ImVec2(hThumbX + hThumbW, hb1.y - 1), P.hot, 3, ImDrawFlags_RoundCornersRight);
      else dl->AddLine(ImVec2(hThumbX + hThumbW - hCap + 0.5f, y0), ImVec2(hThumbX + hThumbW - hCap + 0.5f, y1), grip, 1.0f);
    }
    if (litEnd >= 3) ImGui::SetMouseCursor(litEnd <= 4 ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_ResizeEW);
    // The hint at once (status bar), a tooltip after the hint delay.
    static double endSince = -1;
    static int endWas = 0;
    if (overEnd != endWas) endWas = overEnd, endSince = ImGui::GetTime();
    if (overEnd >= 3 && barDrag == 0) {
      const bool v = overEnd <= 4;
      a.setHint(v ? i18n::tr("Drag the end to zoom the track height (the other end stays put) \xC2\xB7 Alt+wheel: zoom at the pointer")
                  : i18n::tr("Drag the end to zoom the time (the other end stays put) \xC2\xB7 Ctrl+wheel: zoom at the pointer"));
      if (ImGui::GetTime() - endSince >= static_cast<double>(ImGui::GetStyle().HoverDelayNormal) && ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(v ? i18n::tr("Drag to zoom the track height") : i18n::tr("Drag to zoom the time"));
        ImGui::EndTooltip();
      }
    }
  }
  devGeom.vThumb0 = vThumbY, devGeom.vThumb1 = vThumbY + vThumbH, devGeom.hThumb0 = hThumbX, devGeom.hThumb1 = hThumbX + hThumbW;
  devGeom.vBarX = (vb0.x + 2 + vb1.x) * 0.5f, devGeom.hBarY = (hb0.y + hb1.y) * 0.5f;
  devGeom.scrollY = st.scrollY, devGeom.trackHeight = st.trackHeight, devGeom.gridX0 = gMin.x, devGeom.gridY0 = gMin.y, devGeom.gridY1 = gMax.y;
  if (hbarH > 0) {  // song overview in the horizontal scroller: clip extents as thin marks
    const float k = (hb1.x - hb0.x) / std::max(1.0f, contentW);
    for (size_t ci = 0; ci < s.playlist.size() && ci < ccache.count; ++ci) {  // cached lengths / colours (J-25)
      const Clip& c = s.playlist[ci];
      const float x0 = hb0.x + static_cast<float>(c.start) * st.pxPerTick * k, x1 = hb0.x + static_cast<float>(c.start + ccache.len[ci]) * st.pxPerTick * k;
      if (x0 > hb1.x || !ccache.valid[ci]) continue;
      dl->AddRectFilled(ImVec2(x0, hb1.y - 3), ImVec2(std::max(x0 + 1, std::min(x1, hb1.x)), hb1.y - 1), scrollbarui::markInk(theme::withAlpha(theme::rgb(ccache.color[ci]), 0.8f)));
    }
  }

  // Header corner (J-38 layout): the view buttons above the track headers as
  // equal flat cells like the toolbar's: audio editing (stretch, fades, zero
  // crossings) | tracks (add, clear the selection) | view (picker panel, header
  // width), groups split by a thin rule. One row in a wide header column, two
  // rows (view group right-aligned) in a narrow one. A lit (orange) glyph on
  // its soft tint (K-542, as the toolbar's) = on; hovering shows what a cell does.
  dl->AddRectFilled(ImVec2(origin.x, origin.y), ImVec2(gMin.x, gMin.y), P.dark ? P.field : P.surface950);
  dl->AddLine(ImVec2(origin.x, gMin.y - 1), ImVec2(gMin.x, gMin.y - 1), P.dark ? P.ink : P.lineStrong);
  if (chordH > 0) harmonyui::header(a, dl, ImVec2(headX0, rFoot), ImVec2(headX1, gMin.y), hovered);  // K-102
  struct CornerBtn {
    int id;
    ImVec2 c;
    bool on;
    const char* hint;
    bool shown;
    const char* name = nullptr;  // J-79: toggles: tooltip "Name (key): what it does" from the keymap
    const char* keyId = nullptr;
  };
  constexpr float bw = 20.0f, bh = 16.0f, groupGap = 9.0f;
  const float cr = std::floor(headX1 - 4), cl = std::ceil(headX0 + 4);  // usable span (K-647: whole pixels)
  const bool oneRow = cr - cl >= 7 * bw + 2 * groupGap;
  const float ry1 = oneRow ? std::round(rY + (rFoot - rY) * 0.5f) : origin.y + 11, ry2 = oneRow ? ry1 : origin.y + 29;  // (K-647: whole pixels, so the cells are sharp and the icons centred)
  const float x0 = cl + bw * 0.5f, xR = cr - bw * 0.5f;
  const float tx = oneRow ? x0 + 3 * bw + groupGap : x0;                // tracks group
  const bool roomR = oneRow || xR - bw * 0.5f >= x0 + 2.5f * bw + 6;  // two rows: the view cells fit beside the others
  const CornerBtn corner[] = {
      {0, ImVec2(x0, ry1), st.stretchResize,
       i18n::N_("resizing an audio clip time-stretches it (the pitch stays) instead of trimming it"), true,
       i18n::N_("Stretch"), "playlist.stretchResize"},
      {1, ImVec2(x0 + bw, ry1), st.showFades,
       i18n::N_("audio clips show their fade handles (squares: length, rings: curve) and the volume line (drag up / down for the clip's gain)"),
       true, i18n::N_("Fade and volume handles"), "playlist.fades"},
      {2, ImVec2(x0 + 2 * bw, ry1), st.zeroCross,
       i18n::N_("audio clip edges, slips and slices land on the nearest zero crossing (no clicks)"), true, i18n::N_("Zero crossings"),
       "playlist.zeroCross"},
      {3, ImVec2(oneRow ? xR - bw : xR, ry1), st.pickerOpen, keys::withKeys(i18n::N_("Clip source picker panel (%s)"), {keys::cmdKey("playlist.picker", "Alt+P")}), roomR},
      {4, ImVec2(tx, ry2), false, "Add tracks", true},
      {5, ImVec2(tx + bw, ry2), false,
       "Clear the selection (clips and time)", true},
      {6, ImVec2(xR, ry2), st.wideHeaders, "Track header width: narrow / wide", roomR}};
  {  // group rules
    const ImU32 rule = theme::withAlpha(P.dark ? P.paper : P.ink, 0.14f);
    auto vrule = [&](float gx, float cy) { dl->AddLine(ImVec2(std::round(gx) + 0.5f, cy - 6), ImVec2(std::round(gx) + 0.5f, cy + 6), rule); };
    if (oneRow) {
      vrule(x0 + 2.5f * bw + groupGap * 0.5f, ry1);
      if (roomR) vrule((tx + 1.5f * bw + xR - 1.5f * bw) * 0.5f, ry1);
    } else if (roomR) {
      vrule(xR - bw * 0.5f - 4, ry1);
      vrule(xR - bw * 0.5f - 4, ry2);
    }
  }
  int hoverCorner = -1;
  for (const auto& b : corner) {
    devGeom.cornerX[b.id] = b.shown ? b.c.x : 0, devGeom.cornerY[b.id] = b.shown ? b.c.y : 0, devGeom.cornerOn[b.id] = b.on;
    if (!b.shown) continue;
    const ImVec2 c0(b.c.x - bw * 0.5f, b.c.y - bh * 0.5f), c1(b.c.x + bw * 0.5f, b.c.y + bh * 0.5f);
    const bool hot = hovered && io.MousePos.x >= c0.x && io.MousePos.x < c1.x && io.MousePos.y >= c0.y - 1 && io.MousePos.y < c1.y + 1;
    if (hot) hoverCorner = b.id;
    const theme::FaceLook look = ui::face::segment(dl, c0, c1, std::min(3.0f, ImGui::GetStyle().FrameRounding), b.on, hot, false, false, 0, "playlist.corner");  // K-628: the one lit face
    const ImU32 col = look.text;
    const float x = b.c.x, y = b.c.y, half = P.high ? 5.0f : 6.0f;  // (high contrast: clear of the lit cell's 2 px ring)
    switch (b.id) {
      // J-79: the editing toggles in the J-76 icon family, each fitted by its ink into the same
      // 12 px square: clear of the 16 px cell's edges and one size across the three. K-647: the others are fitted too,
      // so every icon's middle is its cell's middle.
      case 0: case 1: case 2: {
        const ui::Icon icon = b.id == 0 ? ui::Icon::StretchMode : b.id == 1 ? ui::Icon::FadeHandles : ui::Icon::ZeroCross;
        ui::drawIconFit(dl, icon, ImVec2(x - half, y - half), ImVec2(x + half, y + half), col);
        break;
      }
      case 3: ui::drawIconFit(dl, st.pickerOpen ? ui::Icon::Left : ui::Icon::Right, ImVec2(x - 4, y - 4), ImVec2(x + 4, y + 4), col); break;
      case 4: ui::drawIconFit(dl, ui::Icon::Plus, ImVec2(x - 5, y - 5), ImVec2(x + 5, y + 5), col); break;
      case 5: ui::drawIconFit(dl, ui::Icon::Close, ImVec2(x - 4, y - 4), ImVec2(x + 4, y + 4), col); break;
      case 6: {  // double arrow
        ui::drawIconFit(dl, ui::Icon::StretchMode, ImVec2(x - half, y - half), ImVec2(x + half, y + half), col);
        break;
      }
      default: break;
    }
    if (hot) a.setHint(b.name ? ui::toolTip(b.name, b.hint, b.keyId) : std::string(i18n::tr(b.hint)));
  }
  if (hoverCorner >= 0) {
    const CornerBtn& hb = corner[hoverCorner];
    ImGui::SetTooltip("%s", hb.name ? ui::toolTip(hb.name, hb.hint, hb.keyId).c_str() : i18n::tr(hb.hint));
  }

  // ---------------- interaction ----------------
  const ImVec2 m = io.MousePos;
  const bool inGrid = m.x >= gMin.x && m.x < gMax.x && m.y >= gMin.y && m.y < gMax.y;
  const bool inRuler = m.y >= rY && m.y < rFoot && m.x >= gMin.x && m.x < gMax.x;
  const bool inHead = m.x >= headX0 && m.x < headX1 && m.y >= gMin.y;
  const Clip* hc = hoverClip != kNoId ? s.clip(hoverClip) : nullptr;
  const bool hoverAuto = hc && hc->kind == ClipKind::Automation && hoverBody;
  // Draw: Shift+drag a clip copies it.
  // R01-18: while Cmd gives the Command-click tool it has no meaning of its own in the grid.
  const bool ctlK = io.KeyCtrl && !gCmdSwap;
  const bool shiftDrag = io.KeyShift && !ctlK;
  const bool slipDrag = ctlK && io.KeyShift;                 // Draw: Ctrl+Shift+drag slips the content
  const Tool clipTool = st.tool;
  // K-114: Ctrl (Cmd on macOS) while dragging a clip's edge loops its content
  // (read live during the drag); a plain edge drag extends or trims it. An
  // edge grab wins over Ctrl+click select and Ctrl+Shift slip.
  // io.KeyCtrl is Cmd on macOS (ImGui swaps them): the physical Ctrl key
  // there turns a click into a right-click, so it must not count here.
  const bool onEdge = hc && (hoverEdge || hoverLeftEdge) && hoverZone != clipheader::Zone::Menu;
  const bool loopMod = ctlK;
  const bool loopEdgeGrab = clipTool == Tool::Draw && onEdge && loopMod &&
                            !(hc->track >= 0 && hc->track < nTracks && s.tracks[static_cast<size_t>(hc->track)].locked);
  if (hovered && inGrid) {
    if (hoverPoint >= 0 || hoverHandle >= 0)
      ImGui::SetMouseCursor(hoverHandle >= 0 ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_Hand);
    else if (hoverMenuGlyph != kNoId)
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    else if (hoverClip != kNoId && clipTool == Tool::Draw)
      ImGui::SetMouseCursor(hoverEdge || hoverLeftEdge ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeAll);
    else if (st.tool == Tool::Slip && hoverClip != kNoId)
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    else if (st.tool == Tool::Warp && hoverClip != kNoId && plwarp::hovered(hoverClip))  // K-85
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    // N47-07: in Clips' arrangement the bar the ruler shows (counted from the arrangement's start, after
    // the live area), not the stored one.
    const Tick whereT = std::max<Tick>(0, tickAt(m.x)), whereO = livelook::arrangementOrigin(a);  // K-489: wherever the grid is hidden
    const int whereTr = trackAt(m.y);
    std::string where = std::string(i18n::tr("Bar")) + " " +
                        std::to_string(whereT >= whereO ? mm.barIndex(whereT) - mm.barIndex(whereO) + 1 : mm.barIndex(whereT) + 1);
    where += " · " + playlistTrackName(s, static_cast<size_t>(whereTr));
    if (liveMode && hc && inLiveArea(s, *hc))
      a.setHint(keycaps::fill(i18n::N_("%s   (live: click to launch on the track's launch grid \xC2\xB7 right-click to stop the track)"), {where}));
    else if (hc && hc->kind == ClipKind::Pattern && hoverCurve.owner != kNoId && hoverBody) {  // J-173
      const Pattern* hp = s.pattern(hc->pattern);
      const AutomationClip* hcv = hp ? findPatternLane(*hp, hoverCurve.owner, hoverCurve.index) : nullptr;
      a.setHint(where + "   " + (hcv ? patternAutoName(s, *hcv) : std::string()) + "   " +
                i18n::tr("(automation in this pattern \xC2\xB7 double-click: edit it in the automation editor)"));
    } else if (hoverAuto)
      a.setHint(keycaps::fill(i18n::N_("%s   (drag a point · drag a ring: curve tension · double-click: add point · right-click a point: delete · double-click the title: editor)"), {where}));
    else if (hoverMenuGlyph != kNoId)
      a.setHint(keycaps::fill(i18n::N_("%s   (click: clip menu)"), {where}));
    else if (hc && hoverZone == clipheader::Zone::Name)  // J-142 (c080-clips-rdel: Clips as Studio)
      a.setHint(where + "   " + i18n::tr("(right-click the name: clip menu \xC2\xB7 right-click elsewhere on the clip: delete)"));
    else if (hc && clipTool == Tool::Draw && onEdge)  // K-114
      a.setHint(where + "   " + loopEdgeHint(*hc, hoverEdge, loopMod, st.stretchResize));
    else if (hc && clipTool == Tool::Draw)
      a.setHint(keycaps::fill(hc->kind == ClipKind::Audio ? (st.stretchResize ? i18n::N_("%s   (drag: move · edges: resize / trim (stretching) · %s+drag an edge: loop · Shift+drag: copy · Ctrl+Shift+drag: slip content · Esc / right-click while dragging: cancel · double-click: channel settings · right-click: delete)")
                                                                       : i18n::N_("%s   (drag: move · edges: resize / trim · %s+drag an edge: loop · Shift+drag: copy · Ctrl+Shift+drag: slip content · Esc / right-click while dragging: cancel · double-click: channel settings · right-click: delete)"))
                            : hc->kind == ClipKind::Automation ? i18n::N_("%s   (drag: move · edges: resize / trim · %s+drag an edge: loop · Shift+drag: copy · Ctrl+Shift+drag: slip content · Esc / right-click while dragging: cancel · double-click: edit · right-click: delete)")
                                                               : i18n::N_("%s   (drag: move · edges: resize / trim · %s+drag an edge: loop · Shift+drag: copy · Ctrl+Shift+drag: slip content · Esc / right-click while dragging: cancel · double-click: open · right-click: delete)"),
                            {where, kLoopKey}));  // c080-clips-rdel: Clips deletes on a right-click too (N46-07 opened the menu)
    else
      a.setHint(keycaps::fill(i18n::N_("%s   (wheel: scroll · Shift+wheel: horizontal · Ctrl+wheel: zoom · Alt+wheel: track height)"), {where}));
  } else if (hovered && inRuler) {
    ImGui::SetMouseCursor(hoverMarker >= 0 ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_ResizeEW);
    if (hoverMarker >= 0)
      a.setHint(keycaps::fill(i18n::N_("Marker \"%s\": click to jump here \xC2\xB7 right-click: rename, time signature, action, loop"), {s.markers[static_cast<size_t>(hoverMarker)].name}));
    else
      a.setHint("Click or drag to move the song position (snaps to the grid, Alt = free)  \xC2\xB7  Ctrl+drag or right-drag: "
                "time selection (loops playback)  \xC2\xB7  double-click: clear the selection");
  } else if (hovered && inHead) {
    const char* modeHint = trackui::headerHint(a, headModeCtl ? headModeTrack : trackAt(m.y), headModeCtl);
    if (liveHeadPart == livelook::HeaderPart::Io) {  // checkpoint 55: the In/Out column says its own
    } else if (liveHeadPart != livelook::HeaderPart::None && liveHeadPart != livelook::HeaderPart::Name) {  // K-112c
      a.setHint(livelook::headerHint(liveHeadPart));
      if (liveHeadPart == livelook::HeaderPart::Volume || liveHeadPart == livelook::HeaderPart::Pan) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    } else if (headPlus >= 0) {  // K-12
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      a.setHint(i18n::tr("Click: give the track an instrument, or a new pattern for its instrument (opened in the piano roll)"));
    } else if (headLed >= 0 && headLedSolo) a.setHint(i18n::tr("Click: solo the track (mute every other track) or end the solo"));
    else if (headLed >= 0) a.setHint("Click: mute / unmute the track \xC2\xB7 right-click: solo (mute every other track)");
    else if (headArm >= 0) a.setHint(i18n::tr("Click: arm the track for recording"));
    else if (headMon >= 0) a.setHint(i18n::tr("Click: monitor the track's input (hear what is played through it)"));
    else if (headPower >= 0) a.setHint(i18n::tr("Click: turn the track's plugins off to save processing, or back on"));
    else if (headVol >= 0 || volDrag >= 0) a.setHint(i18n::tr("Drag left / right: volume \xC2\xB7 double-click: reset"));
    else if (headPan >= 0 || panDrag >= 0) a.setHint(i18n::tr("Drag up / down: pan \xC2\xB7 double-click: centre"));
    else if (headHandle >= 0) a.setHint("Drag up / down to move the track \xC2\xB7 click: track menu");
    else if (*modeHint) a.setHint(modeHint);  // PL-08
    else if (headName >= 0) a.setHint(i18n::tr("Double-click the name to rename the track \xC2\xB7 right-click: track menu"));
    else if (const int ht = trackAt(m.y); ht >= 0 && ht < nTracks && trackmodes::modeOf(s, ht) == TrackMode::Instrument)
      a.setHint(i18n::tr("Double-click: show the track's instrument \xC2\xB7 double-click the name: rename \xC2\xB7 right-click: track menu"));
    else a.setHint(i18n::tr("Double-click the name to rename the track \xC2\xB7 right-click: track menu \xC2\xB7 drag the bottom edge to resize"));
  }

  // K-114 / K-140: the loop key over a clip's edge, or during an edge drag: a loop
  // badge by the pointer, so the drag's mode shows before and while it happens.
  // Only where a loop-key drag of that edge loops (edgeCanLoop), and in a drag
  // only while it loops (past the cut point, or a clip that already looped).
  bool loopBadge = false;
  if (loopMod && cg.kind == ClipGesture::None && hovered && inGrid && loopEdgeGrab && hoverPoint < 0 && hoverHandle < 0)
    loopBadge = edgeCanLoop(s, *hc, hoverEdge, tempoMap);
  if (loopMod && (cg.kind == ClipGesture::Resize || cg.kind == ClipGesture::Trim) && ImGui::IsMouseDown(ImGuiMouseButton_Left))
    loopBadge = edgeDragLoops(s, cg.base, cg.anchor, cg.kind == ClipGesture::Resize, cg.moved, tempoMap);
  devGeom.loopBadge = loopBadge;
  if (loopBadge) {
    const ImVec2 bc = drawLoopBadge(ImGui::GetForegroundDrawList(), m, P);
    devGeom.loopBadgeX = bc.x, devGeom.loopBadgeY = bc.y;
  }

  // Automation point edits: one undo step per gesture.
  auto editAuto = [&](ObjectId aid, const std::function<void(AutomationClip&)>& fn) {
    if (!cg.grouped) {
      a.doc.beginGroup("edit automation");
      cg.grouped = true;
    }
    a.doc.editSong("edit automation", [&](Song& x) {
      if (AutomationClip* q = x.automation(aid)) fn(*q);
    });
  };
  auto group = [&](const char* label) {  // the gesture's edits become one undo step
    if (!cg.grouped) {
      a.doc.beginGroup(label);
      cg.grouped = true;
    }
  };

  bool lClick = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
  bool rClick = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
  if (laneH > 0 && m.y >= rLaneY && m.y < rY && m.x >= gMin.x) lClick = rClick = false;  // K-179: the meter lane's own
  // K-123: take lanes. A press in a lane starts a swipe; on release the swiped range plays that take
  // (a click without a drag picks it for the comp section there). One undo step each. Right-click: the
  // lanes' menu. The lane headers: a click picks that take wherever it has audio.
  auto laneLocked = [&](int tr) { return tr >= 0 && tr < nTracks && s.tracks[static_cast<size_t>(tr)].locked; };
  {
    int lt = -1, lk = -1;
    if (const int tr = trackAt(m.y); inGrid && tr >= 0 && tr < nTracks) {
      const int nl = takeLaneN[static_cast<size_t>(tr)];
      const float top = takeLaneTop(tr);
      if (nl > 0 && m.y >= top && m.y < top + static_cast<float>(nl) * laneTH)
        lt = tr, lk = gl::clampSafe(static_cast<int>((m.y - top) / laneTH), 0, nl - 1);
    }
    if (tswipe.track >= 0) {
      if (tswipe.track < nTracks) tswipe.to = std::max<Tick>(0, snapPos(std::max<Tick>(0, tickAt(m.x))));
      if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const TakeSwipe w = tswipe;
        tswipe = TakeSwipe{};
        const bool drag = std::fabs(m.x - w.x0) >= 4.0f && w.to != w.from;
        if (w.track < nTracks) {
          bool changed = false;
          if (drag) {
            a.doc.editSong("comp takes", [&](Song& x) { changed = takes::compRange(x, w.track, w.take, std::min(w.from, w.to), std::max(w.from, w.to)); });
          } else {
            const Tick at = std::max<Tick>(0, tickAt(w.x0));
            a.doc.editSong("comp take", [&](Song& x) { changed = takes::compPick(x, w.track, w.take, at); });
          }
          if (!changed) a.notify("Take " + std::to_string(w.take + 1) + " has no audio there");  // count-ok: a take's number
        }
      }
      lClick = rClick = false;
    }
    if (lt >= 0) {
      if (hovered && tswipe.track < 0) a.setHint(keycaps::fill(i18n::N_("Take %s: drag across it to play this take there, click to pick it for that section \xC2\xB7 right-click: flatten, remove unused takes"), {std::to_string(lk + 1)}));
      if (lClick && !laneLocked(lt)) {
        tswipe.track = lt, tswipe.take = lk, tswipe.x0 = m.x;
        tswipe.from = tswipe.to = std::max<Tick>(0, snapPos(std::max<Tick>(0, tickAt(m.x))));
        lClick = false;
      } else if (rClick) {
        takeMenuTrack = lt, takeMenuTake = lk;
        ImGui::OpenPopup("##takelanes");
        rClick = false;
      } else if (lClick) {
        lClick = false;
      }
    }
  }
  if (takeHeadTrack >= 0) {
    a.setHint(keycaps::fill(i18n::N_("Take %s: click to play this take wherever it has audio \xC2\xB7 right-click: the lanes' menu"), {std::to_string(takeHeadTake + 1)}));
    if (lClick && recordrows::laneHeaderClick(a, takeHeadTrack, takeHeadTake)) {  // K-123: a rating dot, the solo mark
      lClick = false;
    } else if (lClick && !laneLocked(takeHeadTrack)) {
      const int tr = takeHeadTrack, k = takeHeadTake;
      a.doc.editSong("comp take", [&](Song& x) { takes::compRange(x, tr, k, 0, std::numeric_limits<Tick>::max() / 4); });
      lClick = false;
    } else if (rClick) {
      takeMenuTrack = takeHeadTrack, takeMenuTake = takeHeadTake;
      ImGui::OpenPopup("##takelanes");
      rClick = false;
    }
  }
  if (ImGui::BeginPopup("##takelanes")) {
    const int tr = takeMenuTrack;
    const std::vector<ObjectId> groups = tr >= 0 && tr < nTracks ? takes::groupsOn(s, tr) : std::vector<ObjectId>{};
    if (groups.empty()) ImGui::CloseCurrentPopup();
    recordrows::laneMenuItems(a, tr, takeMenuTake);  // K-123: rating, solo, audition
    compui::menuItems(a, tr);                        // K-358 R4: comp versions
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Flatten the comp"), nullptr, false, !groups.empty() && !laneLocked(tr)))
      compui::flatten(a, groups, recordedDir(a));  // K-358 R4: asks first when other comp versions would go
    ui::Hint("Renders the parts that play into one audio clip and removes the takes");
    compui::lockedHint(a, laneLocked(tr));  // K-574
    if (ImGui::MenuItem(i18n::tr("Remove unused takes"), nullptr, false, !groups.empty() && !laneLocked(tr))) {
      int n = 0;
      a.doc.editSong("remove unused takes", [&](Song& x) {
        for (ObjectId g : groups) n += takes::removeUnused(x, g);
      });
      if (n == 0) a.notify("Every take plays somewhere: nothing removed");
    }
    ui::Hint("Removes the parts of the takes that are not in the comp; what plays stays");
    compui::lockedHint(a, laneLocked(tr));
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Hide the take lanes"), nullptr, false, tr >= 0 && tr < nTracks))
      a.doc.editPlaylistTrack(tr, "hide take lanes", [](PlaylistTrack& t) { t.takeLanes = false; });
    ImGui::EndPopup();
  }
  {  // K-112b (b4): the automation lanes' own clicks: a point added (and dragged) or removed; the header's parameter menu
    // R08-02: the selected points belong to a lane on screen. Lanes hidden (A), the track folded or
    // the lane showing another parameter: the selection goes, so Delete never takes a point unseen.
    if (gAutoSelClip != kNoId) {
      gAutoSelPts.clear(), gAutoSelClip = kNoId, gAutoSelTrack = -1, gAutoSelDragging = false;
    }
    // R08-02: a click anywhere else in the tracks area deselects the points (as a click on empty space does).
    if (lClick && inGrid) gAutoSelPts.clear(), gAutoSelClip = kNoId, gAutoSelTrack = -1;
    if (laneRowHead >= 0 && rClick) {  // R03-05: the lane header row's right-click: the parameter menu
      laneMenu = laneRowHead;
      ImGui::OpenPopup("##lanepar");
      lClick = rClick = false;
    }
    if (laneModeHead >= 0 && (lClick || rClick)) {  // K-112B: the automation mode menu
      laneModeMenu = laneModeHead;
      ImGui::OpenPopup("##lanemode");
      lClick = rClick = false;
    }
    if (laneHead >= 0 && (lClick || rClick)) {  // R04-13: a right-click on the parameter too (it opened the track menu)
      laneMenu = laneHead;
      ImGui::OpenPopup("##lanepar");
      lClick = rClick = false;
    }
  }
  if (lClick && inGrid) st.trackSel.clear();  // GitHub #46: a click among the clips ends the header selection
  // c080: a clip moved onto a notes page goes back and becomes a reference there (as Q-3's cancel below).
  if (cg.kind == ClipGesture::Move && cg.moved && cg.anchor != kNoId && noteref::overPage(io.MousePos)) {
    const notetext::Ref ref = noteref::clipRef(a, cg.anchor);
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      noteref::hoverCarry(ref);
    } else {
      if (cg.grouped) a.doc.cancelGroup();
      st.selected = cg.selBefore;
      clipAnim.clear();
      cg = ClipGesture{};
      cg.cancelled = true;
      noteref::carry(ref);
    }
  }
  // An audio clip moved out of the playlist onto the channel rack goes back where it was and becomes
  // a drop on the rack (a Sampler channel with its sound): the selected audio clips go with it.
  // 0.8.0 (Scribe phase C): onto a Scribe's window too (its audio with the clip's trims goes into that Scribe).
  if (cg.kind == ClipGesture::Move && cg.moved && cg.anchor != kNoId && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
      (browserui::overRackArea(io.MousePos) || packs::scribe::windowAt(a, io.MousePos.x, io.MousePos.y) != kNoId)) {
    const Clip* ac = a.doc.song().clip(cg.anchor);
    if (ac && ac->kind == ClipKind::Audio) {
      // The clips moved (copies made by Shift go away again: the originals they were made from).
      std::vector<ObjectId> carry(cg.copied ? cg.selBefore.begin() : st.selected.begin(), cg.copied ? cg.selBefore.end() : st.selected.end());
      carry.push_back(cg.anchor);
      if (cg.grouped) a.doc.cancelGroup();
      st.selected = cg.selBefore;
      clipAnim.clear();
      cg = ClipGesture{};
      cg.cancelled = true;
      carry.erase(std::unique(carry.begin(), carry.end()), carry.end());
      browserui::carryClips(a, carry);  // (only the audio clips that still exist)
    }
  }
  // c080: a marker dragged from the ruler onto a notes page stays where it is and becomes a reference there.
  if (cg.kind == ClipGesture::MarkerDrag && cg.moved && cg.marker >= 0 && noteref::overPage(io.MousePos)) {
    const notetext::Ref ref = noteref::markerRef(a, cg.marker);
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      noteref::hoverCarry(ref);
    } else {
      cg = ClipGesture{};
      cg.cancelled = true;
      noteref::carry(ref);
    }
  }
  // K-559: audio clips moved over a plugin's own interface or another program can be let go there (as files); clips and view
  // are as before the move then. Until then the move goes on, so coming back over the playlist is as before.
  static ImVec2 moveView;
  if (cg.kind == ClipGesture::Move && !cg.moved) moveView = ImVec2(st.scrollX, st.scrollY);
  if (cg.kind == ClipGesture::Move && cg.moved && cg.anchor != kNoId) {
    if (dragout::clipsLetGo()) {
      if (cg.grouped) a.doc.cancelGroup();
      st.selected = cg.selBefore;
      st.scrollX = moveView.x, st.scrollY = moveView.y;  // (it scrolled on the way out)
      clipAnim.clear();
      cg = ClipGesture{};
      cg.cancelled = true;
    } else if (const Clip* ac = a.doc.song().clip(cg.anchor); ac && ac->kind == ClipKind::Audio) {
      std::vector<ObjectId> v{cg.anchor};
      for (const ObjectId id : st.selected)
        if (const Clip* c = a.doc.song().clip(id); id != cg.anchor && c && c->kind == ClipKind::Audio) v.push_back(id);
      dragout::offerClips(a, v);
    }
  }
  // Q-3: Esc or a right-click during a clip drag (move, Shift+drag copies,
  // resize, trim, slip) cancels it: the clips go back, the copies go away,
  // the selection is restored and nothing is recorded.
  if ((cg.kind == ClipGesture::Move || cg.kind == ClipGesture::Resize || cg.kind == ClipGesture::Trim || cg.kind == ClipGesture::Slip ||
       cg.kind == ClipGesture::Warp) &&
      ImGui::IsMouseDown(ImGuiMouseButton_Left) && (keys::pressedHeld("playlist.cancelDrag") || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
    if (cg.kind == ClipGesture::Warp) plwarp::end();
    if (cg.grouped) a.doc.cancelGroup();
    st.selected = cg.selBefore;
    if (dragout::outside()) st.scrollX = moveView.x, st.scrollY = moveView.y;  // K-559 (above)
    clipAnim.clear();
    cg = ClipGesture{};
    cg.cancelled = true;
    rClick = false;
    a.setHint(i18n::tr("Drag cancelled"));
  }
  {  // scrollers: drag the thumbs, click the rail to page
    if (barDrag != 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) barDrag = 0;
    if (lClick && overEnd >= 3) {  // K-24: an end grabbed: the opposite end's edge is held while the drag zooms
      barDrag = overEnd;
      if (overEnd == 3 || overEnd == 4) {
        const bool bottom = overEnd == 4;
        barGrab = m.y - (bottom ? vThumbY + vThumbH : vThumbY);
        barFixed = bottom ? vThumbY : vThumbY + vThumbH;
        barLen0 = vThumbH;
        barZ0 = trackH;
        const float px = bottom ? 0.0f : gridH;
        barRow = smoothzoom::rowAnchorAt(trackY.data(), nTracks, trackH, static_cast<double>(px + st.scrollY), px);
      } else {
        const bool right = overEnd == 6;
        barGrab = m.x - (right ? hThumbX + hThumbW : hThumbX);
        barFixed = right ? hThumbX : hThumbX + hThumbW;
        barLen0 = hThumbW;
        barZ0 = st.pxPerTick;
        barEdgePx = right ? 0.0f : gridW;
        barTick = (static_cast<double>(barEdgePx) + st.scrollX) / std::max(1e-9, static_cast<double>(st.pxPerTick));
      }
      lClick = false;
    }
    if (barDrag == 1 && totalH > gridH) {
      const float t = (m.y - barGrab - vb0.y) / std::max(1.0f, vb1.y - vb0.y - vThumbH);
      st.scrollY = std::clamp(t, 0.0f, 1.0f) * (totalH - gridH);
    } else if (barDrag == 2 && contentW > gridW) {
      const float t = (m.x - barGrab - hb0.x) / std::max(1.0f, hb1.x - hb0.x - hThumbW);
      st.scrollX = oPx + std::clamp(t, 0.0f, 1.0f) * (contentW - gridW);
    }
    if (lClick && overV) {
      if (m.y >= vThumbY && m.y < vThumbY + vThumbH) barDrag = 1, barGrab = m.y - vThumbY;
      else st.scrollY += (m.y < vThumbY ? -gridH : gridH) * 0.9f;
      lClick = false;
    } else if (lClick && overH) {
      if (m.x >= hThumbX && m.x < hThumbX + hThumbW) barDrag = 2, barGrab = m.x - hThumbX;
      else st.scrollX = std::max(oPx, st.scrollX + (m.x < hThumbX ? -gridW : gridW) * 0.9f);
      lClick = false;
    }
    if (barDrag != 0) lClick = false;
  }
  if ((lClick || rClick) && hoverCorner >= 0) {  // header corner buttons
    switch (hoverCorner) {
      case 0: st.stretchResize = !st.stretchResize; break;
      case 1: st.showFades = !st.showFades; break;
      case 2: st.zeroCross = !st.zeroCross; break;
      case 3: st.pickerOpen = !st.pickerOpen; break;
      case 4:
        ImGui::OpenPopup("##addtracks");
        break;
      case 5:
        st.selected.clear();
        st.selStart = st.selEnd = 0;
        break;
      case 6: st.wideHeaders = !st.wideHeaders; break;
      default: break;
    }
    lClick = rClick = false;
  }
  if ((lClick || rClick) && headChip >= 0) {  // K-358 R4: the comp chip opens the comp versions menu
    compui::openChipMenu(headChip, headChipAnchor);
    lClick = rClick = false;
  }
  if (lClick && headPlus >= 0) {  // K-12: the track "+" opens its menu (a new pattern goes to the song position in view, else the view's start)
    const Tick songPos = a.engine.mode() == PlayMode::Song ? static_cast<Tick>(a.engine.position()) : Tick(-1);
    trackplusui::open(a, headPlus, trackplus::placeTick(s, songPos, tickAt(gMin.x), tickAt(gMax.x)), headPlusAnchor);
    lClick = false;
  }
  {  // Track resize: drag the bottom edge of a track header (one undo step per drag).
    static float resizeY0 = 0, resizeH0 = 1;
    if (resizing >= 0 && resizing < nTracks) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
      if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const float nh = std::clamp(resizeH0 + (m.y - resizeY0) / std::max(1.0f, trackH), 0.25f, 4.0f);
        if (std::fabs(nh - s.tracks[static_cast<size_t>(resizing)].height) > 0.01f) {
          a.doc.editPlaylistTrack(resizing, "resize playlist track", [nh](PlaylistTrack& t) { t.height = nh; });
        }
      } else {
        a.doc.endGroup();
        resizing = -1;
      }
      lClick = false;
    } else if (headResize >= 0 && headLed < 0) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
      a.setHint("Drag to resize the track");
      if (lClick) {
        resizing = headResize;
        resizeY0 = m.y;
        resizeH0 = s.tracks[static_cast<size_t>(headResize)].height;
        a.doc.beginGroup("resize playlist track");
        lClick = false;
      }
    }
  }
  {  // GitHub #46: track reorder (see HeadDrag above).
    // Where a drop at screen y lands: before the track under the pointer, or after it from its middle
    // on (past the members of a folded group).
    auto dropBefore = [&](float y) {
      if (nTracks == 0 || y >= yOf(nTracks)) return nTracks;
      const int k = trackAt(y);
      int before = y >= yOf(k) + hOf(k) * 0.5f ? k + 1 : k;
      while (before < nTracks && hOf(before) < 1) ++before;
      return before;
    };
    if (hd.track >= 0) {
      if (hd.track >= nTracks) hd = HeadDrag{};
    }
    if (hd.track >= 0) {
      const bool down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
      if (down && !hd.active && !hd.cancelled && std::hypot(m.x - hd.at.x, m.y - hd.at.y) > 4.0f) {
        hd.active = true;
        hd.tracks = playlistTrackSelection(a, hd.track);
        hd.moving = trackorder::withGroups(s, hd.tracks);
      }
      if (down && hd.active && !hd.cancelled &&
          (keys::pressedHeld("playlist.cancelDrag") || ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
        hd.cancelled = true;
        rClick = false;
        a.setHint(i18n::tr("Move cancelled"));
      }
      if (hd.active && !hd.cancelled && noteref::overPage(m)) {  // c080: onto a notes page: a reference, no move
        if (down) {
          noteref::hoverCarry(noteref::trackRef(a, hd.track));
        } else {
          noteref::carry(noteref::trackRef(a, hd.track));
          hd.cancelled = true;
        }
      }
      if (down && hd.active && !hd.cancelled) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
        if (m.y < gMin.y + 14) st.scrollY = std::max(0.0f, st.scrollY - 6.0f);  // near an edge: the view follows
        else if (m.y > gMax.y - 14) st.scrollY += 6.0f;
        hd.before = dropBefore(gl::clampSafe(m.y, gMin.y, gMax.y - 1));
        devGeom.dragBefore = hd.before;
        const float ly = std::round(hd.before >= nTracks ? yOf(nTracks) : yOf(hd.before));
        ImDrawList* fg = ImGui::GetWindowDrawList();
        fg->PushClipRect(ImVec2(rowX0, gMin.y - 2), ImVec2(rowX1, gMax.y + 2), true);
        fg->AddRectFilled(ImVec2(rowX0 + 2, ly - 1.5f), ImVec2(rowX1, ly + 1.5f), P.hot, 1.0f);
        fg->AddTriangleFilled(ImVec2(headX0 + 2, ly - 5), ImVec2(headX0 + 8, ly), ImVec2(headX0 + 2, ly + 5), P.hot);
        fg->PopClipRect();
        const int count = static_cast<int>(hd.moving.size());
        a.setHint(count > 1 ? i18n::tr("Drop to move the tracks here \xC2\xB7 Esc: cancel") : i18n::tr("Drop to move the track here \xC2\xB7 Esc: cancel"));
      }
      if (!down) {
        if (hd.active && !hd.cancelled && hd.before >= 0) {
          std::vector<int> now;
          if (trackorder::movePlaylistTracks(a.doc, hd.tracks, hd.before, &now)) {
            st.trackSel = std::set<int>(now.begin(), now.end());
            if (!now.empty()) selAnchor = now.front();
          }
        } else if (!hd.active && !hd.cancelled && hd.handle) {
          renaming = hd.track;
          ImGui::OpenPopup("##trmenu");
        } else if (!hd.active && !hd.cancelled && !io.KeyCtrl && !io.KeySuper && !io.KeyShift) {
          st.trackSel = {hd.track};  // a plain click on one of several selected headers keeps just it
        }
        hd = HeadDrag{};
      }
      lClick = false;
    } else if (lClick && headHandle >= 0) {
      hd = HeadDrag{};
      hd.track = headHandle, hd.handle = true, hd.at = m;
      if (!st.trackSel.count(headHandle)) st.trackSel = {headHandle}, selAnchor = headHandle;
      lClick = false;
    }
  }
  {  // Logic look: the header's pan knob (drag up / down, double-click centres) and R (arm)
    auto panOf = [&](int tr) -> std::optional<ParamId> {
      if (tr < 0 || tr >= nTracks) return std::nullopt;
      if (const Channel* c = trackmodes::linkedChannel(s, tr)) return channelParam(c->id, ChannelParam::Pan);
      if (const MixerTrack* mt = trackmodes::linkedMixer(s, tr)) return mixerParam(mt->id, MixerParam::Pan);
      return std::nullopt;
    };
    if (inHead && headPan >= 0 && lClick) {
      if (const auto pid = panOf(headPan)) {
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
          if (const auto d = describeParam(s, *pid); d && getParam(s, *pid) != std::optional<double>(d->def)) a.doc.setParam(*pid, d->def, false);
        } else if (const auto v = getParam(s, *pid)) {
          panDrag = headPan, panFrom = *v, panY = m.y, knobMoved = false;
        }
      }
      lClick = false;
    }
    if (panDrag >= 0) {
      const auto pid = panOf(panDrag);
      if (!pid || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        panDrag = -1;
        a.doc.endGesture();
      } else if (const auto d = describeParam(s, *pid)) {
        const double span = d->max - d->min;
        // R13-08: a press that has not moved writes nothing (no undo step, the project stays unmodified).
        knobMoved = knobMoved || m.y != panY;
        const double v = d->clamp(panFrom + (panY - m.y) * (io.KeyShift ? 0.001 : 0.006) * span);
        if (const auto cur = getParam(s, *pid); knobMoved && cur && *cur != v) a.doc.setParam(*pid, v, true);
      }
    }
    auto volOf = [&](int tr) -> std::optional<ParamId> {
      if (tr < 0 || tr >= nTracks) return std::nullopt;
      if (const Channel* c = trackmodes::linkedChannel(s, tr)) return channelParam(c->id, ChannelParam::Volume);
      if (const MixerTrack* mt = trackmodes::linkedMixer(s, tr)) return mixerParam(mt->id, MixerParam::Volume);
      return std::nullopt;
    };
    if (inHead && headVol >= 0 && lClick) {
      if (const auto pid = volOf(headVol)) {
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
          if (const auto d = describeParam(s, *pid); d && getParam(s, *pid) != std::optional<double>(d->def)) a.doc.setParam(*pid, d->def, false);
        } else if (const auto v = getParam(s, *pid)) {
          if (const auto d = describeParam(s, *pid)) volDrag = headVol, volFrom = d->toNormalized(*v), volX = m.x, knobMoved = false;
        }
      }
      lClick = false;
    }
    if (volDrag >= 0) {
      const auto pid = volOf(volDrag);
      if (!pid || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        volDrag = -1;
        a.doc.endGesture();
      } else if (const auto d = describeParam(s, *pid)) {
        // R13-08: a click without a drag writes nothing (the normalized round trip moved 0.8 to
        // 0.79999995: an undo step and a modified project from a click).
        knobMoved = knobMoved || m.x != volX;
        const double n = std::clamp(volFrom + (m.x - volX) / std::max(volW, 20.0f) * (io.KeyShift ? 0.2 : 1.0), 0.0, 1.0);
        const double v = d->clamp(d->fromNormalized(n));
        if (const auto cur = getParam(s, *pid); knobMoved && cur && *cur != v) a.doc.setParam(*pid, v, true);
      }
    }
    if (inHead && headIcon_ >= 0 && lClick) {  // R01-23: the icon picker
      iconMenuTrack = headIcon_;
      ImGui::OpenPopup("##lgicon");
      lClick = false;
    }
    if (inHead && headPower >= 0 && lClick) {  // Logic look: the power button
      const Channel* pc = trackmodes::linkedChannel(s, headPower);
      const MixerTrack* pm = trackmodes::linkedMixer(s, headPower);
      if (!pc && !pm) pc = trackmodel::trackSound(s, headPower, nullptr);  // R09-06: the sound its regions play
      if (pc || pm) {
        const freeze::Unit u = pc ? freeze::channelUnit(pc->id) : freeze::mixerUnit(pm->id);
        const bool sleep = pc ? !pc->hibernate : !pm->hibernate;
        a.later([&a, u, sleep] { freezeui::setHibernate(a, {u}, sleep); });
      }
      lClick = false;
    }
    if (inHead && (headArm >= 0 || headMon >= 0) && lClick) {
      const int tr = headArm >= 0 ? headArm : headMon;
      const MixerTrack* mt = trackmodes::linkedMixer(s, tr);
      if (mt && s.tracks[static_cast<size_t>(tr)].mode == TrackMode::Audio) {  // an audio track: its strip's arm / monitoring
        if (headArm >= 0) a.later([&a, tr, on = !mt->armed] { trackmodes::setArmed(a.doc, tr, on); });
        else
          a.later([&a, tr, on = mt->monitor != static_cast<uint8_t>(InputMonitor::On)] {
            trackmodes::setMonitor(a.doc, tr, on ? InputMonitor::On : InputMonitor::Auto);
          });
      }
      lClick = false;
    }
    if (inHead && headLed >= 0 && headLedSolo && lClick) {  // R05-03: S solos the track's channel strip
      lClick = false;
      if (const MixerTrack* strip = trackmodel::trackStrip(s, headLed)) {
        const ObjectId id = strip->id;
        const bool to = !strip->solo;
        a.doc.editMixerTrack(id, to ? "solo track" : "unsolo track", [to](MixerTrack& m) { m.solo = to, m.soloAlone = false; });
      } else {
        a.setHint(i18n::tr("This track has no channel strip to solo yet"));
      }
    }
  }
  if (inHead && headModeCtl && lClick) {  // PL-08: arm / monitoring / input / instrument channel
    if (headModeCtl == 3) inputTrack = headModeTrack;
    trackui::headerClick(a, headModeTrack, headModeCtl);
    lClick = false;
  }
  if (inHead && liveHeadTrack >= 0 && (lClick || rClick) && livelook::clickHeader(a, liveHeadTrack, liveHeadPart, rClick && !lClick))
    lClick = rClick = false;  // K-112c: a Live header's activator, solo, arm, volume
  if (inHead && headLed >= 0 && (lClick || rClick)) {  // mute switch; right-click: solo
    if (lClick) {
      a.doc.editPlaylistTrack(headLed, "mute playlist track", [](PlaylistTrack& t) { t.muted = !t.muted; });
    } else {
      bool solo = !s.tracks[static_cast<size_t>(headLed)].muted;
      for (int k = 0; k < nTracks && solo; ++k) solo = k == headLed || s.tracks[static_cast<size_t>(k)].muted;
      const int keep = headLed;
      a.doc.editSong(solo ? "unsolo playlist track" : "solo playlist track", [keep, solo](Song& x) {
        for (size_t k = 0; k < x.tracks.size(); ++k) x.tracks[k].muted = solo ? false : static_cast<int>(k) != keep;
      });
    }
    lClick = rClick = false;
  }
  // Live mode: clicking a clip of the live area launches it (held = gate pads).
  static ObjectId liveHeld = kNoId;
  if (liveMode && lClick && inGrid && hc && inLiveArea(s, *hc)) {
    a.engine.launchClip(hc->id);
    liveHeld = hc->id;
    lClick = false;
  } else if (liveMode && rClick && inGrid && hc && inLiveArea(s, *hc)) {
    a.engine.stopLiveTrack(hc->track);
    rClick = false;
  }
  if (liveHeld != kNoId && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
    a.engine.releaseClip(liveHeld);
    liveHeld = kNoId;
  }
  // Group fold arrow in the track header.
  if (lClick && inHead) {
    int tr = trackAt(m.y);
    const PlaylistTrack& t = s.tracks[static_cast<size_t>(tr)];
    float ax = headX0 + 2 + 8 + 4 + 8.0f * static_cast<float>(std::min(groupDepth[static_cast<size_t>(tr)], 3));
    if (t.groupSize > 0 && m.x >= ax - 6 && m.x < ax + 8 && m.y < yOf(tr) + 20) {
      a.doc.editPlaylistTrack(tr, "fold track group", [](PlaylistTrack& x) { x.folded = !x.folded; });
      lClick = false;
    }
  }
  // GitHub #46: a press on a header's body selects it and may start a drag (see HeadDrag); a
  // double-click on the name still renames (the double-click handling below sees the click).
  if (lClick && inHead && hd.track < 0 && headResize < 0 && headLed < 0 && headPlus < 0 && !headModeCtl && m.y >= gMin.y && m.y < yOf(nTracks)) {
    const int tr = trackAt(m.y);
    if (io.KeyCtrl || io.KeySuper) {
      if (!st.trackSel.erase(tr)) st.trackSel.insert(tr);
      selAnchor = tr;
    } else if (io.KeyShift && selAnchor >= 0 && selAnchor < nTracks) {
      for (int k = std::min(selAnchor, tr); k <= std::max(selAnchor, tr); ++k)
        if (hOf(k) >= 1) st.trackSel.insert(k);
    } else if (!st.trackSel.count(tr)) {
      st.trackSel = {tr};
      selAnchor = tr;
    }
    hd = HeadDrag{};
    hd.track = tr, hd.at = m;
    if (io.KeyCtrl || io.KeySuper || io.KeyShift) hd.cancelled = true;  // a selection click, never a drag
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) hd = HeadDrag{};  // renames / shows the instrument below
  }
  // J-11: locked tracks keep their clips (only selection, play, zoom and menus work there).
  std::vector<char> lockedTracks(static_cast<size_t>(nTracks), 0);
  for (int k = 0; k < nTracks; ++k) lockedTracks[static_cast<size_t>(k)] = s.tracks[static_cast<size_t>(k)].locked ? 1 : 0;
  auto trackLocked = [&](int tr) { return tr >= 0 && tr < nTracks && lockedTracks[static_cast<size_t>(tr)]; };
  const bool editTool = clipTool != Tool::Select && st.tool != Tool::Play && st.tool != Tool::Zoom && st.tool != Tool::Marquee && !ctlK;
  if (inGrid && editTool && trackLocked(trackAt(m.y))) {
    if (hovered) a.setHint("This track is locked (track menu \xE2\x86\x92 Lock)");
    if (lClick && hoverMenuGlyph == kNoId) lClick = false;
    if (rClick && !(hc && clipheader::opensMenu(hoverZone))) rClick = false;  // only the clip menu opens there
  }
  // Fade handle drags (J-8; J-38: tension, crossfades): one undo step per drag.
  // Dragging a length stores the fade on the clip (it stops following the
  // overlap); dragging a ring bends the curve, mirrored onto the crossfade
  // partner so the pair keeps its level.
  static ObjectId fadeMenuClip = kNoId;
  static int fadeMenuIn = 1;
  // J-142: the selected clips a fade drag moves with the clip under the pointer
  // (captured at the press; a single clip when it is not part of a selection).
  static clipmulti::Snapshot fadeDragSnap;
  const uint64_t fadeKey = 0x46414445ull ^ (static_cast<uint64_t>(fadeDragClip) << 8);
  if (fadeDragClip != kNoId) {
    const Clip* fc = s.clip(fadeDragClip);
    const int fi = s.clipIndex(fadeDragClip);
    if (fc && fi >= 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      const ClipFades fd = static_cast<size_t>(fi) < ccache.fades.size() ? ccache.fades[static_cast<size_t>(fi)] : ClipFades{};
      const int kind = fadeDragKind;
      const ObjectId id = fadeDragClip, mirror = fadeDragMirror;
      char b[96];
      const clipmulti::Entry* anchor = fadeDragSnap.find(id);
      const size_t many = fadeDragSnap.clips.size();
      if (kind <= 2 && many > 1 && anchor) {
        // J-142: every selected clip's fade grows by the time this one's does
        // (from the pointer, before this clip's own limits), each clamped to
        // its own length.
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        const double sec0 = tempoMap.secondsAt(static_cast<double>(fc->start));
        const double dur = tempoMap.secondsAt(static_cast<double>(fc->start + s.clipLength(*fc))) - sec0;
        const double at = tempoMap.secondsAt(static_cast<double>(std::max<Tick>(0, tickAt(m.x)))) - sec0;
        const double raw = kind == 1 ? at : dur - at;
        clipmulti::offset(a.doc, kind == 1 ? "clip fade in" : "clip fade out", fadeDragSnap, raw - anchor->base, fadeKey);
        const Clip* now = s.clip(id);
        const double v = now ? (kind == 1 ? now->fadeIn : now->fadeOut) : 0.0;
        std::snprintf(b, sizeof b, "Fade %s: %.0f ms, %+.0f ms on %zu clips", kind == 1 ? "in" : "out", v * 1000.0,
                      (gl::clampSafe(raw, anchor->lo, anchor->hi) - anchor->base) * 1000.0, many);
      } else if (kind <= 2) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        const double sec0 = tempoMap.secondsAt(static_cast<double>(fc->start));
        const double dur = tempoMap.secondsAt(static_cast<double>(fc->start + s.clipLength(*fc))) - sec0;
        const double at = gl::clampSafe(tempoMap.secondsAt(static_cast<double>(std::max<Tick>(0, tickAt(m.x)))) - sec0, 0.0, dur);
        double v = clipgest::fadeLength(kind, at, dur, kind == 1 ? fd.out.len : fd.in.len);  // K-249: the clip editor's fade handles too
        if (fadeToolT0 >= 0) {  // R07-04: the Fade tool: as long as the span dragged over the region's start or end
          // R08-11: only the part of the drag inside the region counts (a drag past its edge adds nothing).
          const Tick r0 = fc->start, r1 = fc->start + s.clipLength(*fc);
          const double span = std::fabs(tempoMap.secondsAt(static_cast<double>(gl::clampSafe<Tick>(tickAt(m.x), r0, r1))) -
                                        tempoMap.secondsAt(static_cast<double>(gl::clampSafe<Tick>(fadeToolT0, r0, r1))));
          v = gl::clampSafe(span, 0.0, std::max(0.0, dur - (kind == 1 ? fd.out.len : fd.in.len)));
        }
        a.doc.editClip(id, kind == 1 ? "clip fade in" : "clip fade out", [kind, v](Clip& x) {
          if (kind == 1) x.fadeIn = v, x.fadeInManual = true;
          else x.fadeOut = v, x.fadeOutManual = true;
        }, fadeKey);
        std::snprintf(b, sizeof b, "Fade %s: %.0f ms (set by hand; right-click the handle: automatic, curve)", kind == 1 ? "in" : "out", v * 1000.0);
      } else if (many > 1 && anchor) {
        // J-142: every selected clip's curve bends by the same amount on the
        // handle's scale (each tied crossfade partner mirrors its clip).
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
        const double d = -static_cast<double>(m.y - fadeDragY0) / 70.0;
        clipmulti::offset(a.doc, "fade curve", fadeDragSnap, d, fadeKey, 0.03);
        std::snprintf(b, sizeof b, "Fade curve: %+.0f %% on %zu clips", d * 100.0, many);
      } else {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
        // J-43: drag up = louder (FL's positive tension); the handle moves on FL's
        // logarithmic tension scale, with a detent at the plain curve.
        const float uq = clipgest::fadeCurveUi(fadeDragT0, m.y - fadeDragY0);  // K-249: shared with the clip editor
        const float tq = clipgest::fadeCurve(fadeDragT0, m.y - fadeDragY0);
        a.doc.editClips("fade curve", [&](std::vector<Clip>& v) {
          for (Clip& x : v) {
            if (x.id == id) (kind == 3 ? x.fadeInTension : x.fadeOutTension) = tq;
            if (mirror != kNoId && x.id == mirror) (kind == 3 ? x.fadeOutTension : x.fadeInTension) = -tq;
          }
        }, fadeKey);
        std::snprintf(b, sizeof b, "Fade curve: %+.0f %%%s", uq * 100.0f, mirror != kNoId ? "  (crossfade: the other clip mirrors it)" : "");
      }
      a.setHint(b);
    } else {
      a.doc.endGesture();
      fadeDragClip = kNoId;
    }
    lClick = false;
  } else if (fadeHoverClip != kNoId) {
    ImGui::SetMouseCursor(fadeHoverKind <= 2 ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
    a.setHint(fadeHoverKind <= 2 ? "Drag: fade length (sets it by hand) \xC2\xB7 right-click: fade menu (automatic crossfade, curve shape)"
                                 : "Drag up / down: fade curve \xC2\xB7 double-click: plain curve \xC2\xB7 right-click: fade menu");
    if (lClick) {
      const Clip* hcf = s.clip(fadeHoverClip);
      if (fadeHoverKind >= 3 && hcf && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
          clipmulti::isMulti(s, st.selected, fadeHoverClip, clipmulti::Param::FadeInCurve)) {
        // J-142: a reset reaches every selected clip (and each tied partner).
        const clipmulti::Param fp = fadeHoverKind == 3 ? clipmulti::Param::FadeInCurve : clipmulti::Param::FadeOutCurve;
        clipmulti::setAll(a.doc, "plain fade curve", clipmulti::capture(s, clipui::targets(a, fadeHoverClip, fp), fp, fadeHoverClip), 0.0);
      } else if (fadeHoverKind >= 3 && hcf && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        const ObjectId id = fadeHoverClip, mirror = fadeHoverMirror;
        const int kind = fadeHoverKind;
        a.doc.editClips("plain fade curve", [&](std::vector<Clip>& v) {
          for (Clip& x : v) {
            if (x.id == id) (kind == 3 ? x.fadeInTension : x.fadeOutTension) = 0;
            if (mirror != kNoId && x.id == mirror) (kind == 3 ? x.fadeOutTension : x.fadeInTension) = 0;
          }
        });
      } else {
        fadeDragClip = fadeHoverClip;
        fadeDragKind = fadeHoverKind;
        fadeToolT0 = -1;
        fadeDragMirror = fadeHoverMirror;
        fadeDragY0 = m.y;
        fadeDragT0 = hcf ? fadeTensionToUi(fadeHoverKind == 3 ? hcf->fadeInTension : hcf->fadeOutTension) : 0.0f;
        const clipmulti::Param fp = fadeHoverKind == 1 ? clipmulti::Param::FadeIn
                                    : fadeHoverKind == 2 ? clipmulti::Param::FadeOut
                                    : fadeHoverKind == 3 ? clipmulti::Param::FadeInCurve
                                                         : clipmulti::Param::FadeOutCurve;
        fadeDragSnap = clipmulti::capture(s, clipui::targets(a, fadeHoverClip, fp), fp, fadeHoverClip);
      }
      lClick = false;
    }
    if (rClick) {
      fadeMenuClip = fadeHoverClip;
      fadeMenuIn = fadeHoverKind == 1 || fadeHoverKind == 3;
      ImGui::OpenPopup("##fademenu");
      rClick = false;
    }
  }
  // J-79: volume line drags. Up = louder, a fixed step in dB per pixel with a
  // short detent at 0 dB (Shift: fine, Alt: no detent), double-click resets
  // to 0 dB, right-click opens the volume menu. One undo step per drag.
  static ObjectId gainMenuClip = kNoId;
  static float gainClipboard = 1.0f;
  static float gainTypeDb = 0.0f;
  // J-142: the selected clips a volume drag moves with the clip under the pointer.
  static clipmulti::Snapshot gainDragSnap;
  const uint64_t gainKey = 0x4741494Eull ^ (static_cast<uint64_t>(gainDragClip) << 8);
  if (gainDragClip != kNoId) {
    const Clip* gc = s.clip(gainDragClip);
    if (gc && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
      const bool fine = io.KeyShift, free = io.KeyAlt;
      const double up = static_cast<double>(gainDragY0 - m.y);
      if (fine != gainDrag.fine || free != gainDrag.free)  // a modifier changed: continue from here at the new rate
        gainDrag.begin(std::max(clipgain::kMinDb - 0.1, clipgain::toDb(gc->gain)), fine, free, up);
      const float g = clipgain::fromDb(gainDrag.move(up));
      const clipmulti::Entry* anchor = gainDragSnap.find(gc->id);
      if (gainDragSnap.clips.size() > 1 && anchor) {
        // J-142: every selected clip moves by the same number of dB (from the
        // pointer, past this clip's own limits), each clamped at its own.
        const double d = gainDrag.dbUnbounded() - anchor->base;
        clipmulti::offset(a.doc, "clip volume", gainDragSnap, d, gainKey);
        char b[48];
        std::snprintf(b, sizeof b, "%+.1f dB", gl::clampSafe(anchor->base + d, anchor->lo, anchor->hi) - anchor->base);
        a.setHint(i18n::tr("Clip volume") + std::string(": ") + clipgain::label(g) + "   " + b + "   " +
                  i18n::tr("(every selected clip by the same amount)"));
      } else {
        if (g != gc->gain) {
          const ObjectId id = gc->id;
          a.doc.editClip(id, "clip volume", [g](Clip& x) { x.gain = g; }, gainKey);
        }
        a.setHint(i18n::tr("Clip volume") + std::string(": ") + clipgain::label(g) + "   " +
                  i18n::tr("(Shift: fine, Alt: no stop at 0 dB, double-click: 0 dB)"));
      }
    } else {
      a.doc.endGesture();
      gainDragClip = kNoId;
    }
    lClick = false;
  } else if (gainHoverClip != kNoId) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    if (const Clip* hc0 = s.clip(gainHoverClip))
      a.setHint(i18n::tr("Clip volume") + std::string(": ") + clipgain::label(hc0->gain) + "   " +
                i18n::tr("drag up / down \xC2\xB7 double-click: 0 dB \xC2\xB7 right-click: volume menu"));
    if (lClick) {
      const Clip* hcg = s.clip(gainHoverClip);
      const std::vector<ObjectId> gainTargets = clipui::targets(a, gainHoverClip, clipmulti::Param::GainDb);
      if (hcg && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {  // J-142: every selected clip back to 0 dB
        clipmulti::setAll(a.doc, "reset clip volume", clipmulti::capture(s, gainTargets, clipmulti::Param::GainDb, gainHoverClip), 0.0);
      } else if (hcg) {
        gainDragClip = gainHoverClip;
        gainDragY0 = m.y;
        gainDragSnap = clipmulti::capture(s, gainTargets, clipmulti::Param::GainDb, gainHoverClip);
        gainDrag.unbounded = gainDragSnap.clips.size() > 1;  // J-142: the others keep moving past this clip's limits
        gainDrag.begin(std::max(clipgain::kMinDb - 0.1, clipgain::toDb(hcg->gain)), io.KeyShift, io.KeyAlt);
        gainGlideClip = hcg->id;
        gainGlideDb = gainDrag.db();
      }
      lClick = false;
    }
    if (rClick) {
      gainMenuClip = gainHoverClip;
      ImGui::OpenPopup("##gainmenu");
      rClick = false;
    }
  }
  if (ImGui::BeginPopup("##gainmenu")) {
    const Clip* gc = s.clip(gainMenuClip);
    if (!gc) {
      ImGui::CloseCurrentPopup();
    } else {
      const ObjectId id = gc->id;
      // J-142: with the clip in a multi-selection, reset and paste set every
      // selected clip; a typed value is an offset (the clicked clip gets the
      // value, the others move by the same number of dB).
      const std::vector<ObjectId> gainTargets = clipui::targets(a, id, clipmulti::Param::GainDb);
      auto gainSnap = [&] { return clipmulti::capture(s, gainTargets, clipmulti::Param::GainDb, id); };
      ImGui::TextDisabled("%s %s", i18n::tr("Clip volume"), clipgain::label(gc->gain).c_str());
      if (gainTargets.size() > 1) ImGui::TextDisabled("%s", i18n::plural(static_cast<long>(gainTargets.size()), "%d selected clip", "%d selected clips").c_str());
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Reset to 0 dB"))) clipmulti::setAll(a.doc, "reset clip volume", gainSnap(), 0.0);
      if (ImGui::MenuItem(i18n::tr("Normalize"))) {
        a.doc.editSong("normalize clip", [id](Song& x) {
          if (normalizeClip(x, id) > 0)
            if (Clip* k = x.clip(id)) k->gain = clipgain::clampGain(k->gain);
        });
      }
      std::vector<ObjectId> selAudio;
      for (ObjectId sid : st.selected)
        if (const Clip* k = s.clip(sid); k && k->kind == ClipKind::Audio) selAudio.push_back(sid);
      if (ImGui::MenuItem(i18n::tr("Normalize the selection together"), nullptr, false, selAudio.size() > 1)) {
        // One gain for every selected audio clip: the loudest one peaks at 0 dBFS.
        a.doc.editSong("normalize clips together", [&](Song& x) {
          std::vector<std::pair<ObjectId, float>> before;
          float common = clipgain::kMaxGain;
          for (ObjectId sid : selAudio) {
            const Clip* k = x.clip(sid);
            if (!k) continue;
            before.push_back({sid, k->gain});
            if (const float g = normalizeClip(x, sid); g > 0) common = std::min(common, g);
          }
          for (const auto& [sid, g0] : before)
            if (Clip* k = x.clip(sid)) k->gain = common < clipgain::kMaxGain ? clipgain::clampGain(common) : g0;
        });
      }
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Copy value"))) gainClipboard = gc->gain;
      if (ImGui::MenuItem(i18n::tr("Paste value")))
        clipmulti::setAll(a.doc, "paste clip volume", gainSnap(), std::max(clipgain::kMinDb - 0.1, clipgain::toDb(gainClipboard)));
      if (ImGui::BeginMenu(i18n::tr("Type in value"))) {
        if (ImGui::IsWindowAppearing()) gainTypeDb = static_cast<float>(std::max(clipgain::kMinDb, clipgain::toDb(gc->gain)));
        ImGui::SetNextItemWidth(120);
        if (ImGui::InputFloat("dB##gaintype", &gainTypeDb, 0.5f, 3.0f, "%.1f", ImGuiInputTextFlags_EnterReturnsTrue)) {
          const double db = std::clamp(static_cast<double>(gainTypeDb), clipgain::kMinDb, clipgain::kMaxDb);
          const clipmulti::Snapshot snap = gainSnap();
          if (const clipmulti::Entry* e = snap.find(id))  // the typed value for this clip, the same difference for the others
            clipmulti::offset(a.doc, "clip volume", snap, (db <= clipgain::kMinDb ? clipgain::kMinDb - 0.1 : db) - e->base);
          ImGui::CloseCurrentPopup();
        }
        ImGui::EndMenu();
      }
    }
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##fademenu")) {
    const Clip* fc = s.clip(fadeMenuClip);
    const int fi = s.clipIndex(fadeMenuClip);
    if (!fc || fi < 0 || static_cast<size_t>(fi) >= ccache.fades.size()) {
      ImGui::CloseCurrentPopup();
    } else {
      const bool in = fadeMenuIn != 0;
      const EdgeFade e = in ? ccache.fades[static_cast<size_t>(fi)].in : ccache.fades[static_cast<size_t>(fi)].out;
      const ObjectId id = fc->id, partner = e.crossfade ? e.partner : kNoId;
      // The partner edge is tied when it fades over the same span (both follow the overlap).
      bool tied = false;
      if (partner != kNoId)
        if (const int pi = s.clipIndex(partner); pi >= 0 && static_cast<size_t>(pi) < ccache.fades.size()) {
          const EdgeFade& o = in ? ccache.fades[static_cast<size_t>(pi)].out : ccache.fades[static_cast<size_t>(pi)].in;
          tied = o.len > 0 && std::fabs(o.len - e.len) < 1e-6;
        }
      // J-142: with the clip in a multi-selection the menu sets that edge on
      // every selected audio clip (each tied partner follows its own clip).
      const std::vector<ObjectId> edgeClips = clipui::targets(a, id, in ? clipmulti::Param::FadeIn : clipmulti::Param::FadeOut);
      auto editEdge = [&](const char* label, const std::function<void(Clip&, bool /*in*/)>& fn, bool alsoPartner) {
        std::set<ObjectId> ids(edgeClips.begin(), edgeClips.end()), partners;
        ids.insert(id);
        if (alsoPartner)
          for (ObjectId k : ids) {
            const int ki = s.clipIndex(k);
            if (ki < 0 || static_cast<size_t>(ki) >= ccache.fades.size()) continue;
            const EdgeFade& ke = in ? ccache.fades[static_cast<size_t>(ki)].in : ccache.fades[static_cast<size_t>(ki)].out;
            if (!ke.crossfade || ke.partner == kNoId) continue;
            const int pi = s.clipIndex(ke.partner);
            if (pi < 0 || static_cast<size_t>(pi) >= ccache.fades.size()) continue;
            const EdgeFade& o = in ? ccache.fades[static_cast<size_t>(pi)].out : ccache.fades[static_cast<size_t>(pi)].in;
            if (o.len > 0 && std::fabs(o.len - ke.len) < 1e-6) partners.insert(ke.partner);
          }
        a.doc.editClips(label, [&](std::vector<Clip>& v) {
          for (Clip& x : v) {
            if (ids.count(x.id)) fn(x, in);
            if (partners.count(x.id)) fn(x, !in);
          }
        });
      };
      ImGui::TextDisabled("%s", in ? "Fade in" : "Fade out");
      if (e.crossfade && ImGui::MenuItem(i18n::tr("Automatic crossfade"), nullptr, e.automatic, s.autoCrossfades)) {
        if (e.automatic) {  // keep each clip's current length, set by hand from now on
          std::map<ObjectId, double> lens;
          for (size_t k = 0; k < s.playlist.size() && k < ccache.fades.size(); ++k)
            lens[s.playlist[k].id] = in ? ccache.fades[k].in.len : ccache.fades[k].out.len;
          editEdge("fade set by hand", [&lens](Clip& x, bool i) { (i ? x.fadeIn : x.fadeOut) = lens[x.id], (i ? x.fadeInManual : x.fadeOutManual) = true; }, false);
        }
        else
          editEdge("automatic crossfade", [](Clip& x, bool i) { (i ? x.fadeIn : x.fadeOut) = 0, (i ? x.fadeInManual : x.fadeOutManual) = false; }, false);
      }
      if (!e.crossfade || !s.autoCrossfades) ui::Hint(!e.crossfade ? "Overlap another audio clip on the track to crossfade with it" : "Automatic crossfades are off for this project (playlist menu)");
      if (ImGui::MenuItem(i18n::tr("No fade"), nullptr, e.len <= 0))
        editEdge("remove fade", [](Clip& x, bool i) { (i ? x.fadeIn : x.fadeOut) = 0, (i ? x.fadeInManual : x.fadeOutManual) = true; }, false);
      if (ImGui::MenuItem(i18n::tr("Reset")))
        editEdge("reset fade", [](Clip& x, bool i) {
          if (i) x.fadeIn = 0, x.fadeInManual = false, x.fadeInShape = 0, x.fadeInTension = 0;
          else x.fadeOut = 0, x.fadeOutManual = false, x.fadeOutShape = 0, x.fadeOutTension = 0;
        }, false);
      ui::Hint("Back to the defaults: automatic length (a crossfade where the clip overlaps another), smooth curve, no bend");
      ImGui::Separator();
      ImGui::TextDisabled("%s", tied ? "Crossfade curve (both clips)" : "Curve");
      const uint8_t cur = in ? fc->fadeInShape : fc->fadeOutShape;
      for (int k = 0; k < kFadeShapeCount; ++k) {
        std::string label = fadeShapeName(static_cast<FadeShape>(k));
        if (k == 0) label += "  (default)";
        if (ImGui::MenuItem(label.c_str(), nullptr, (cur == 1 ? 1 : 0) == k))
          editEdge("fade curve shape", [k](Clip& x, bool i) { (i ? x.fadeInShape : x.fadeOutShape) = static_cast<uint8_t>(k); }, tied);
      }
      if (ImGui::MenuItem(i18n::tr("Plain curve (no bend)"), nullptr, false, e.tension != 0.0f))
        editEdge("plain fade curve", [](Clip& x, bool i) { (i ? x.fadeInTension : x.fadeOutTension) = 0; }, tied);
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Automatic crossfades in this project"), nullptr, s.autoCrossfades))
        a.doc.editSong(s.autoCrossfades ? "automatic crossfades off" : "automatic crossfades on", [](Song& x) { x.autoCrossfades = !x.autoCrossfades; });
    }
    ImGui::EndPopup();
  }
  static int menuMarker = -1;
  if (devMenuTake("track") && nTracks > 0) {  // dev: the header menu of the first selected clip's track
    const Clip* c = st.selected.empty() ? nullptr : s.clip(*st.selected.begin());
    renaming = c ? c->track : 0;
    ImGui::OpenPopup("##trmenu");
  }
  if (devMenuTake("region") && !s.playlist.empty()) {  // dev: the first selected clip's menu
    menuClip = st.selected.empty() ? s.playlist[0].id : *st.selected.begin();
    ImGui::OpenPopup("##clipmenu");
  }
  if (inRuler && rClick && hoverMarker >= 0) {  // right-click a marker: its menu
    menuMarker = hoverMarker;
    ImGui::OpenPopup("##markmenu");
    rClick = false;
  }
  if (inGrid && (lClick || rClick) && hoverMenuGlyph != kNoId) {  // the clip's title glyph: clip menu
    menuClip = hoverMenuGlyph;
    ImGui::OpenPopup("##clipmenu");
    lClick = rClick = false;
  }
  const pltools::Source src = currentSource(a);
  if (lClick || rClick) {
    cg = ClipGesture{};
    cg.selBefore = st.selected;
    cg.start = m;
    cg.startTick = tickAt(m.x);
    cg.startTrack = trackAt(m.y);
    cg.base = s.playlist;
    cg.anchor = hoverClip;
    cg.key = 0x504C000000000000ull ^ (clipGestureCounter++ << 8);
    if (inRuler && lClick && hoverMarker >= 0) {
      // J-85: dragging a marker moves it (snapped; the song loop marker moves
      // the loop start); a click without dragging jumps to it (on release).
      cg.kind = ClipGesture::MarkerDrag;
      cg.marker = hoverMarker;
      cg.markerTo = s.markers[static_cast<size_t>(hoverMarker)].pos;
    } else if (inRuler && lClick && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      if (st.selEnd <= st.selStart && s.cycleOn) {  // K-314 (A-05): none: the song's loop turns off
        a.doc.patchSong([](Song& x) { x.cycleOn = false; });
      }
      st.selStart = st.selEnd = 0;  // double-click clears the time selection
    } else if (inRuler && (rClick || (lClick && io.KeyCtrl))) {
      cg.kind = ClipGesture::TimeSel;
      st.selTracks.clear();  // N48-05: a selection drawn in the ruler covers every track
      cg.rulerMenu = rClick;  // J-85: a right-click that does not drag opens the ruler menu
    } else if (inRuler && lClick) {
      if (a.engine.mode() != PlayMode::Song) a.engine.setMode(PlayMode::Song);  // J-49: no rewind when already in song mode
      cg.kind = ClipGesture::Scrub;  // the position follows the pointer until release
      cg.lastScrub = std::max<Tick>(0, timeline::snapTick(mm, std::max<Tick>(0, tickAt(m.x)), snapG, Snap::Line));
      j31::songJump(a, cg.lastScrub);  // J-31: a click while playing waits for the jump grid
    } else if (inHead) {
      int tr = trackAt(m.y);
      if (lClick && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        // A double-click on the name renames; elsewhere on an instrument track's header it shows the
        // instrument (as the "+" menu's Show the instrument does). The header's controls (the "+",
        // mute switch, handle, mode controls, fold arrow) took their clicks above and never get here.
        const Channel* inst = tr >= 0 && tr < nTracks && trackmodes::modeOf(s, tr) == TrackMode::Instrument ? trackmodes::linkedChannel(s, tr) : nullptr;
        if (headName == tr) {
          renaming = tr;
          ImGui::OpenPopup("##trname");
        } else if (inst) {
          a.selectChannel(inst->id);
          a.settingsChannel = inst->id;
        }
      } else if (rClick) {
        renaming = tr;
        ImGui::OpenPopup("##trmenu");
      }
    } else if (inGrid && hoverAuto && rClick && hoverPoint >= 0) {
      const AutomationClip* ac = s.automation(hc->source);
      if (ac && ac->points.size() > 1) {  // right-click a point: delete it
        int k = hoverPoint;
        ObjectId aid = ac->id;
        cg.anchor = kNoId;
        a.doc.editSong("delete automation point", [aid, k](Song& x) {
          AutomationClip* q = x.automation(aid);
          if (q && k >= 0 && static_cast<size_t>(k) < q->points.size()) q->points.erase(q->points.begin() + k);
        });
      }
    } else if (inGrid && rClick && hc && clipheader::opensMenu(hoverZone)) {
      // c080-clips-rdel (user): Clips works as Studio here: a right-click on the clip's name box opens its
      // menu (the menu arrow opens it on any click, above); anywhere else on the clip a right-click or a
      // right-drag deletes (below). (C44-01 had Clips open the menu on a right-click anywhere on a clip.)
      menuClip = hoverClip;  // J-142: right-click on the clip's name box: clip menu (the rest of the title strip deletes)
      ImGui::OpenPopup("##clipmenu");
    } else if (inGrid && rClick && st.tool == Tool::Zoom) {
      st.zoomRequest /= 1.5f;
    } else if (inGrid && rClick && st.tool == Tool::Warp && hc && plwarp::hovered(hc->id)) {
      plwarp::removeHovered(a, *hc);  // K-85: a right-click on a warp marker removes it
    } else if (inGrid && rClick) {
      cg.kind = ClipGesture::Erase;  // right-drag deletes with every editing tool (like FL; Clips too, c080-clips-rdel)
      group("delete clips");
    } else if (inGrid && lClick && !ctlK && st.tool == Tool::Mute) {
      cg.kind = ClipGesture::Mute;
      if (hc) cg.muteTo = hc->muted ? 0 : 1;
    } else if (inGrid && lClick && hc && !ctlK && st.tool == Tool::Warp) {  // K-85: warp markers
      if (hc->kind == ClipKind::Audio && !(hc->track >= 0 && hc->track < nTracks && s.tracks[static_cast<size_t>(hc->track)].locked)) {
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && plwarp::removeHovered(a, *hc)) {
        } else {
          group("warp audio");
          // A new marker snaps to a transient only within a few pixels of the pointer, at any zoom.
          const double snapTicks = 8.0 / std::max(1e-6f, st.pxPerTick);
          if (plwarp::begin(a, *hc, tempoMap, static_cast<double>(std::max<Tick>(0, tickAt(m.x))), io.KeyShift, cg.key, snapTicks)) {
            cg.kind = ClipGesture::Warp;
          } else {
            a.doc.cancelGroup();
            cg.grouped = false;
          }
        }
      }
    } else if (inGrid && lClick && hc && ((!ctlK && st.tool == Tool::Slip) || (clipTool == Tool::Draw && slipDrag && !loopEdgeGrab))) {
      cg.kind = ClipGesture::Slip;  // every clip kind (audio: its sample position)
    } else if (inGrid && lClick && (!ctlK || (io.KeyCtrl && io.KeyAlt)) && st.tool == Tool::Slice) {
      cg.kind = ClipGesture::SliceLine;  // cut on release: the clicked clip, or every clip the vertical line crossed
      cg.startTick = sliceCutSnap(m.x, hoverClip).tick;
    } else if (inGrid && lClick && !ctlK && st.tool == Tool::Play) {
      a.engine.setMode(PlayMode::Song);
      a.engine.setPosition(std::max<Tick>(0, timeline::snapTick(mm, std::max<Tick>(0, tickAt(m.x)), snapG, Snap::Line)));
      if (!a.engine.playing()) a.engine.play();
      cg.kind = ClipGesture::Play;
    } else if (inGrid && lClick && !ctlK && st.tool == Tool::Zoom) {
      cg.kind = ClipGesture::Zoom;
    } else if (inGrid && lClick && hoverAuto && clipTool == Tool::Draw && !ctlK && !io.KeyShift && (hoverPoint >= 0 || hoverHandle >= 0)) {
      const AutomationClip* ac = s.automation(hc->source);
      cg.autoId = ac->id;
      if (hoverPoint >= 0) {
        cg.kind = ClipGesture::AutoPoint;
        cg.point = hoverPoint;
      } else {
        cg.kind = ClipGesture::AutoTension;
        cg.point = hoverHandle;
        cg.baseTension = ac->points[static_cast<size_t>(hoverHandle)].tension;
      }
    } else if (inGrid && lClick && hoverAuto && clipTool == Tool::Draw && !ctlK && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      // Double-click on the curve: add a point there and keep dragging it.
      const AutomationClip* ac = s.automation(hc->source);
      const ClipBox box = clipBox(yOf(hc->track), hOf(hc->track), dpp);  // K-538: the body as drawn
      AutoGeom g{ImVec2(xOf(hc->start) + 4, box.bodyTop()), ImVec2(xOf(hc->start + s.clipLength(*hc)) - 4, box.bodyBot()),
                 xOf(hc->start), st.pxPerTick, hc->start, hc->offset, s.clipLength(*hc)};
      Tick pos = hc->offset + std::max<Tick>(0, snapPos(tickAt(m.x)) - hc->start);
      if (hc->loop && hc->loopLength > 0) pos = wrapClipOffset(s, *hc, pos);  // K-140: into the part it repeats
      AutoPoint np{pos, static_cast<float>(g.valueAtY(m.y)), 0.0f, AutoShape::Curve};
      ObjectId aid = ac->id;
      int idx = 0;
      cg.autoId = aid;
      editAuto(aid, [&](AutomationClip& q) { idx = insertAutoPoint(q, np); });
      cg.kind = ClipGesture::AutoPoint;
      cg.point = idx;
    } else if (inGrid && lClick) {
      if (hoverClip != kNoId && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        if (hc->kind == ClipKind::Pattern && hoverCurve.owner != kNoId) {
          openPatternAutomation(a, hc->pattern, hoverCurve);  // J-173: the curve's clip in the automation editor
        } else if (hc->kind == ClipKind::Audio) {
          // K-249: an audio clip opens in the audio clip editor in every layout (Studio: its window;
          // Clips: the clip band; Smooth: the lower pane; Tracker: the Audio page), or what the
          // setting "Double-click an audio clip opens" asks for.
          clipeditor::openFromDoubleClick(a, hc->id);
        } else if (hc->kind == ClipKind::Pattern) {
          // R01-11: a region with notes opens the piano roll in the lower pane (the reference's MIDI
          // region); a steps-only region (drums) opens the step sequencer (its pattern region).
          // K-278: the same in every layout: a double-click on a pattern clip opens the piano roll on it.
          a.selectPattern(hc->pattern);
          a.pianoFromClip = hc->id;  // K-477 H0 (A9): the editor reads the chords and key at this placement
          const Pattern* hp = s.pattern(hc->pattern);
          const ObjectId noteCh = patternNoteChannel(a, s, *hc);
          bool steps = false;
          if (hp)
            for (const auto& [cid, row] : hp->steps)
              for (const uint8_t stp : row) steps = steps || stp != 0;
          if (noteCh != kNoId || !steps) {
            if (noteCh != kNoId) a.selectChannel(noteCh);
            a.showPiano = true;
            a.piano.fitRequest = true;  // R02-18: it opens showing the whole region
            a.focusWindow = "Piano roll";
          } else {
            a.showRack = true;
            a.focusWindow = "Channel rack";
          }
        } else if (hc->kind == ClipKind::Automation) {
          openAutomationEditor(a, hc->source, hc->id);  // J-5: automation clip editor
        }
      } else if ((ctlK || clipTool == Tool::Select) && !loopEdgeGrab) {  // (K-114: Ctrl on an edge loops it)
        cg.kind = ClipGesture::Select;
        cg.selTick = (static_cast<double>(m.x - gMin.x) + static_cast<double>(st.scrollX)) / static_cast<double>(st.pxPerTick);
        cg.selY = m.y - gMin.y + st.scrollY;
        if (!io.KeyShift) {
          st.selected.clear();
        }
      } else if (st.tool == Tool::Erase) {
        cg.kind = ClipGesture::Erase;
        group("delete clips");
      } else if (st.tool == Tool::Paint) {
        if (hc) {  // painting starts from a clip: it becomes the source (J-118: and the brush)
          setSourceFromClip(a, *hc);
        }
        const pltools::Source ps = currentSource(a);
        if (pltools::sourceValid(s, ps)) {
          cg.kind = ClipGesture::Paint;
          cg.paintKind = ps.kind;
          cg.paintId = ps.id;
          cg.paintLen = pltools::brushLength(s, ps, currentBrush(a, ps));
          cg.paintAnchor = hc ? hc->start : std::max<Tick>(0, timeline::snapTick(mm, tickAt(m.x), snapG, Snap::Cell));
          group("paint clips");
        }
      } else if (hoverClip != kNoId) {
        if (!st.selected.count(hoverClip)) {
          if (!io.KeyShift || shiftDrag || loopEdgeGrab) st.selected.clear();
          st.selected.insert(hoverClip);
          st.selected = ops::expandClipGroups(s, st.selected);  // J-31: grouped clips are selected together
        }
        setSourceFromClip(a, *hc);  // clicking a clip makes it (its source, as it is: J-118) current
        // K-278: a click on a pattern clip switches the piano roll to it (the pattern above; its
        // channel with notes when the selected one has none there).
        if (hc->kind == ClipKind::Pattern)
          if (const ObjectId nc = patternNoteChannel(a, s, *hc); nc != kNoId && nc != a.selChannel) a.selectChannel(nc);
        cg.kind = hoverEdge ? ClipGesture::Resize : hoverLeftEdge ? ClipGesture::Trim : ClipGesture::Move;
        cg.loopZone = false;
        // Shift+drag: copies of the selection are dragged, the originals stay
        // (Q-3: made once the pointer actually moves, so a Shift+click adds
        // nothing).
        if (cg.kind == ClipGesture::Move && shiftDrag && !trackLocked(hc->track)) cg.copyPending = true;
      } else if (pltools::sourceValid(s, src) && !clipAllowed(pltools::makeClip(s, src, trackAt(m.y), 0).kind, trackAt(m.y))) {
        a.notify(clipRefused(trackAt(m.y)), true);  // PL-08, R09-01
      } else if (pltools::sourceValid(s, src)) {
        const Tick at = std::max<Tick>(0, timeline::snapTick(mm, tickAt(m.x), snapG, Snap::Cell));
        const int tr = trackAt(m.y);
        ObjectId id = kNoId;
        group("add clip");
        const Clip* brush = currentBrush(a, src);
        const Clip brushCopy = brush ? *brush : Clip{};
        a.doc.editSong("add clip", [&](Song& x) {
          Clip c = pltools::makeBrushClip(x, src, brush ? &brushCopy : nullptr, tr, at);
          c.id = x.allocateId();
          x.playlist.push_back(c);
          id = c.id;
        });
        if (id && a.doc.song().clip(id)) {  // (not on a locked track)
          st.selected = {id};
          cg.base = a.doc.song().playlist;
          cg.anchor = id;
          cg.startTick = at;
          cg.kind = ClipGesture::Move;
          cg.placed = true;
        }
      }
    }
  }

  if ((lClick || rClick) && gestureAnimates(cg.kind) && cg.kind != ClipGesture::Paint) {
    // J-37: the clips this drag changes start gliding from where they are drawn.
    // J-188: tracked whatever the setting (drawn where they are while it is off),
    // so switching smooth snapping on in the middle of a drag glides at once.
    const Song& ns = a.doc.song();
    const double now = ImGui::GetTime();
    for (const auto& c : ns.playlist)
      if (cg.kind == ClipGesture::Slip && !st.selected.count(cg.anchor) ? c.id == cg.anchor : st.selected.count(c.id) > 0) clipAnim.seed(c.id, clipAnimValues(c, ns.clipLength(c)), now);
  }
  if (draglog::on() && (cg.kind != ClipGesture::None || lClick || rClick || active))
    draglog::note("tracks area: gesture %d active %d hovered %d click %d moved %d anchor %llu at %lld/%d pointer %.1f %.1f selected %zu", static_cast<int>(cg.kind),
                  active ? 1 : 0, hovered ? 1 : 0, lClick ? 1 : 0, cg.moved ? 1 : 0, static_cast<unsigned long long>(cg.anchor),
                  static_cast<long long>(cg.startTick), cg.startTrack, static_cast<double>(m.x), static_cast<double>(m.y), st.selected.size());
  if (active && cg.kind == ClipGesture::Select && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) {
    // K-520: a selection rectangle dragged to or past an edge of the view (out of the window too) scrolls
    // the view that way, faster the further out, for as long as it is held there; the rectangle keeps its
    // corner in the song and grows with what scrolls in. (Timed, not per frame: the same speed at any rate.)
    const float edge = 24.0f, far = 240.0f;
    const float k = 0.35f * 60.0f * std::clamp(io.DeltaTime, 0.0f, 0.1f);
    const float minSx = static_cast<float>(viewO) * st.pxPerTick;
    const float maxSx = std::max(st.scrollX, static_cast<float>(std::max<Tick>(songLen, viewO) + 8 * std::max<Tick>(1, s.barTicks())) * st.pxPerTick - gridW);
    if (m.x > gMax.x - edge) st.scrollX = std::min(maxSx, st.scrollX + std::min(far, m.x - (gMax.x - edge)) * k);
    if (m.x < gMin.x + edge) st.scrollX = std::max(std::min(minSx, st.scrollX), st.scrollX - std::min(far, (gMin.x + edge) - m.x) * k);
    if (m.y > gMax.y - edge) st.scrollY = std::max(st.scrollY, std::min(maxScrollY, st.scrollY + std::min(far, m.y - (gMax.y - edge)) * k));
    if (m.y < gMin.y + edge) st.scrollY = std::max(std::min(0.0f, st.scrollY), st.scrollY - std::min(far, (gMin.y + edge) - m.y) * k);
  }
  if (active && cg.kind != ClipGesture::None) {
    // Dragging past the left/right edge scrolls the view (scrub, time selection, clips).
    if (!dragout::outside() && cg.kind != ClipGesture::Select && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) + ImGui::IsMouseDragging(ImGuiMouseButton_Right, 2.0f)) {
      const float edge = 24.0f;
      if (m.x > gMax.x - edge) st.scrollX += (m.x - (gMax.x - edge)) * 0.35f;
      if (m.x < gMin.x + edge) st.scrollX = std::max(static_cast<float>(viewO) * st.pxPerTick, st.scrollX - ((gMin.x + edge) - m.x) * 0.35f);
    }
    Tick curTick = std::max<Tick>(0, tickAt(gl::clampSafe(m.x, gMin.x, gMax.x)));
    int curTrack = trackAt(m.y);
    auto baseClip = [&]() -> const Clip* {
      for (const auto& c : cg.base)
        if (c.id == cg.anchor) return &c;
      return nullptr;
    };
    auto applyClips = [&](const char* label, const std::vector<Clip>& after) {
      a.doc.editClips(label, [&](std::vector<Clip>& cs) {
        if (cs.size() == after.size()) cs = after;
      }, cg.key);
    };
    // Q-3: Shift+V while dragging copies makes them unique (each pattern
    // clip copy gets its own copy of the pattern), like FL's drag + Shift+V.
    if (cg.kind == ClipGesture::Move && (cg.copied || cg.copyPending) && !cg.unique && keys::pressedHeld("playlist.uniqueCopy")) {
      if (cg.copyPending) {  // not moved yet: copy in place first
        cg.copyPending = false;
        group("copy clips");
        std::vector<ObjectId> copies;
        const std::set<ObjectId> selNow = st.selected;
        a.doc.editSong("copy clips", [&](Song& x) { copies = pltools::cloneClips(x, selNow); });
        size_t k = 0;
        for (const auto& c : cg.base)
          if (selNow.count(c.id)) {
            if (c.id == cg.anchor && k < copies.size()) cg.anchor = copies[k];
            ++k;
          }
        st.selected = std::set<ObjectId>(copies.begin(), copies.end());
        cg.base = a.doc.song().playlist;
        cg.copied = true;
      }
      int made = 0;
      for (ObjectId id : std::set<ObjectId>(st.selected))
        if (const Clip* c = a.doc.song().clip(id); c && c->kind == ClipKind::Pattern) made += ops::makeClipUnique(a.doc, id) != kNoId;
      for (Clip& b : cg.base)  // the drag goes on from the gesture's start positions, with the new patterns
        if (const Clip* c = a.doc.song().clip(b.id); c && st.selected.count(b.id)) b.pattern = c->pattern;
      cg.unique = true;
      a.notify(made ? i18n::tr("The copies are unique (new patterns)") : i18n::tr("No pattern clips to make unique"));
    }
    switch (cg.kind) {
      case ClipGesture::Scrub: {
        // Smooth: follows the pointer every frame, landing on the snap grid (Alt = free).
        Tick t = std::max<Tick>(0, timeline::snapTick(mm, curTick, snapG, Snap::Line));
        if (t != cg.lastScrub) {
          j31::songJump(a, t);  // J-31: immediate when stopped, quantized while playing
          cg.lastScrub = t;
        }
        break;
      }
      case ClipGesture::MarkerDrag: {
        if (!cg.moved && !ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) break;
        cg.moved = true;
        const Marker* mk = cg.marker >= 0 && cg.marker < static_cast<int>(s.markers.size()) ? &s.markers[static_cast<size_t>(cg.marker)] : nullptr;
        if (mk) cg.markerTo = std::max<Tick>(0, timeline::snapTick(mm, mk->pos + (curTick - cg.startTick), snapG, Snap::Line));
        break;
      }
      case ClipGesture::TimeSel: {
        if (cg.rulerMenu && !cg.moved && !ImGui::IsMouseDragging(ImGuiMouseButton_Right, 3.0f)) break;  // J-85: a click so far
        if (cg.cycleMode >= 0 && !cg.moved && !ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) break;  // R02-12: a click so far
        if (cg.cycleMode >= 1) {  // R02-12: the cycle area moved or resized (at least one grid step long)
          cg.moved = true;
          const Tick step = std::max<Tick>(1, snapG), len = cg.cycleB - cg.cycleA;
          const Tick at = std::max<Tick>(0, timeline::snapTick(mm, curTick, snapG, Snap::Line));
          if (cg.cycleMode == 1) {
            const Tick a0 = std::max<Tick>(0, timeline::snapTick(mm, cg.cycleA + (curTick - cg.startTick), snapG, Snap::Line));
            st.selStart = a0, st.selEnd = a0 + len;
          } else if (cg.cycleMode == 2) {
            st.selStart = std::min(at, cg.cycleB - step), st.selEnd = cg.cycleB;
          } else {
            st.selStart = cg.cycleA, st.selEnd = std::max(at, cg.cycleA + step);
          }
          break;
        }
        cg.moved = true;
        Tick t0 = std::max<Tick>(0, timeline::snapTick(mm, cg.startTick, snapG, Snap::Line));
        Tick t1 = std::max<Tick>(0, timeline::snapTick(mm, curTick, snapG, Snap::Line));
        st.selStart = std::min(t0, t1);
        st.selEnd = std::max(t0, t1);
        if (cg.insertMarker >= 0 && st.selEnd > st.selStart) {
          // N48-05: Clips: the selected time replaces the clip selection (Cmd+E and Cmd+D act on the time),
          // on the tracks from the press to the pointer.
          st.selected.clear();
          st.selTracks.clear();
          const int ta = gl::clampSafe(std::min(cg.startTrack, curTrack), 0, std::max(0, nTracks - 1));
          const int tb = gl::clampSafe(std::max(cg.startTrack, curTrack), 0, std::max(0, nTracks - 1));
          for (int t = ta; t <= tb; ++t) st.selTracks.insert(t);
        }
        break;
      }
      case ClipGesture::Move: {
        const Clip* an = baseClip();
        if (!an) break;
        if (!cg.moved && !cg.placed && !ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) break;  // a click moves nothing
        Tick earliest = an->start;
        for (const auto& c : cg.base)
          if (st.selected.count(c.id)) earliest = std::min(earliest, c.start);
        Tick dt = timeline::moveDistance(mm, curTick - cg.startTick, snapG, st.snap, earliest);
        if (viewO > 0 && earliest >= viewO) dt = std::max(dt, viewO - earliest);  // C44-20: arrangement clips stay out of the clip grid
        const int dtr = curTrack - cg.startTrack;
        if (dt == 0 && dtr == 0 && !cg.moved) break;
        if (cg.copyPending) {
          // Q-3: Shift+drag — the copies (every clip setting kept, grouped
          // clips in new groups, the same pattern) are what moves from here.
          cg.copyPending = false;
          group("copy clips");
          std::vector<ObjectId> copies;
          const std::set<ObjectId> selNow = st.selected;
          a.doc.editSong("copy clips", [&](Song& x) { copies = pltools::cloneClips(x, selNow); });
          size_t k = 0;
          ObjectId anchorCopy = kNoId;
          for (const auto& c : cg.base)
            if (selNow.count(c.id)) {
              if (c.id == cg.anchor && k < copies.size()) anchorCopy = copies[k];
              ++k;
            }
          st.selected = std::set<ObjectId>(copies.begin(), copies.end());
          cg.anchor = anchorCopy;
          cg.base = a.doc.song().playlist;
          cg.copied = true;
          for (const auto& c : cg.base)  // the copies glide from the originals' place (with smooth snapping on)
            if (st.selected.count(c.id)) clipAnim.seed(c.id, clipAnimValues(c, a.doc.song().clipLength(c)), ImGui::GetTime());
          an = baseClip();
          if (!an) break;
        }
        cg.moved = true;
        {
          // PL-08: instrument tracks take pattern clips only (R09-01: bus tracks none). drag-1119: a track that
          // does not take the clips (in Clips a MIDI clip over the audio tracks) leaves them on the nearest
          // rows toward the pointer that do, still following the pointer in time; the whole move stopped
          // there (the clip stuck on its row and in time: in a new Clips set, two MIDI tracks over two
          // audio tracks, a clip hardly moved).
          auto refusedAt = [&](const std::vector<Clip>& cs) {
            int r = -1;
            for (const auto& c : cs) {
              if (st.selected.count(c.id) && (!clipAllowed(c.kind, c.track))) {
                r = c.track;
              }
            }
            return r;
          };
          std::vector<Clip> moved = pltools::moveClips(cg.base, st.selected, dt, dtr, nTracks, lockedTracks);
          const int refused = refusedAt(moved);
          for (int d = dtr; refused >= 0 && d != 0;) {
            d += d > 0 ? -1 : 1;
            std::vector<Clip> near = pltools::moveClips(cg.base, st.selected, dt, d, nTracks, lockedTracks);
            if (refusedAt(near) < 0) {
              moved = std::move(near);
              break;
            }
          }
          if (refusedAt(moved) < 0) {
            group("move clips");
            applyClips("move clips", std::move(moved));
          }
          if (refused >= 0) {
            a.setHint(clipRefused(refused));
          }
        }
        break;
      }
      case ClipGesture::Resize: {
        const Clip* an = baseClip();
        if (!an) break;
        if (!cg.moved && !ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) break;  // a click on the edge changes nothing
        const Tick oldEnd = an->start + s.clipLength(*an);
        Tick end = std::max(timeline::snapTick(mm, curTick, snapG, Snap::Line), an->start + 1);
        if (loopMod) end = snapToCutPoint(tickAt(m.x), end, oldEnd, st.pxPerTick);  // K-140 (the pointer itself, not clamped to the view)
        const Tick d = end - oldEnd;
        if (d == 0 && !cg.moved) break;
        cg.moved = true;
        group("resize clips");
        // K-114: a plain drag extends (a clip that loops keeps looping); with the
        // loop key held the selected clips loop, in stretch mode too (they
        // loop instead of stretching). Read every frame, so pressing or
        // releasing it mid-drag switches between the two. K-140: they loop from
        // their cut point (the part they showed repeats) only once the edge is
        // past it; back at it or inside, they are as they were (plain).
        const std::vector<Clip> from = loopDragBase(a, cg.base, st.selected, loopMod && d > 0, tempoMap);
        const bool stretchNow = st.stretchResize && !loopMod;
        if (stretchNow) keepPitchWhenStretching(a, cg.base, st.selected);  // J-79
        std::vector<Clip> after = pltools::resizeEnds(a.doc.song(), from, st.selected, d, stretchNow, &tempoMap, st.zeroCross);
        // Back to its own length or shorter, a looping clip stops looping (live: dragged
        // out again in the same drag, it loops again, as it started from the drag's base).
        if (!loopMod) unloopWithinFirstPass(a.doc.song(), after, st.selected, tempoMap);
        a.setHint(resizeHint(a.doc.song(), from, after, an->id, d, loopMod));
        applyClips("resize clips", after);
        break;
      }
      case ClipGesture::Trim: {  // left edge: later start, content stays in place
        const Clip* an = baseClip();
        if (!an) break;
        if (!cg.moved && !ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) break;  // a click on the edge changes nothing
        Tick to = timeline::snapTick(mm, curTick, snapG, Snap::Line);
        if (loopMod) to = snapToCutPoint(tickAt(m.x), to, an->start, st.pxPerTick);  // K-140 (the pointer itself)
        const Tick d = to - an->start;
        if (d == 0 && !cg.moved) break;
        cg.moved = true;
        group("trim clips");
        // K-114: with the loop key the clips loop and the edge sets where the loop starts
        // (the content wraps, so the clip may grow to the left). K-140: once the edge is
        // out past the clip's cut point; back at it or inside, a clip that did not loop
        // is plain (trimmed as without the key).
        const bool loopNow = loopMod && d < 0;
        const std::vector<Clip> from = loopDragBase(a, cg.base, st.selected, loopNow, tempoMap);
        const bool stretchNow = st.stretchResize && !loopMod;
        if (stretchNow) keepPitchWhenStretching(a, cg.base, st.selected);  // J-79
        a.setHint(loopNow ? std::string(i18n::tr("Looping: the left edge sets where the loop starts (back to the cut point: no loop)"))
                  : loopMod ? std::string(i18n::tr("At or inside the cut point: the clip does not loop (drag further out to loop it)"))
                            : keycaps::fill(i18n::N_("Trimming  (%s: set the loop start instead)"), {kLoopKey}));
        applyClips("trim clips", pltools::trimStarts(a.doc.song(), tempoMap, from, st.selected, d, stretchNow, st.zeroCross));
        break;
      }
      case ClipGesture::AutoPoint: {
        const Clip* an = baseClip();
        const AutomationClip* ac = s.automation(cg.autoId);
        if (!an || !ac || cg.point < 0 || cg.point >= static_cast<int>(ac->points.size())) break;
        const Clip* live = s.clip(an->id);
        if (!live) break;
        Tick len = s.clipLength(*live);
        const ClipBox box = clipBox(yOf(live->track), hOf(live->track), dpp);  // K-538: the body as drawn
        AutoGeom g{ImVec2(0, box.bodyTop()), ImVec2(0, box.bodyBot()), xOf(live->start),
                   st.pxPerTick, live->start, live->offset, len};
        int k = cg.point;
        Tick lo = k > 0 ? ac->points[static_cast<size_t>(k) - 1].pos : 0;
        Tick hi = k + 1 < static_cast<int>(ac->points.size()) ? ac->points[static_cast<size_t>(k) + 1].pos : std::numeric_limits<Tick>::max() / 4;
        Tick raw = live->offset + snapPos(curTick) - live->start;
        if (live->loop && live->loopLength > 0) {
          // K-538: a clip that loops a window shows each point once, in the window: the pointer counts in the pass it
          // was pressed in (as a double-click there adds the point into the window), and the point stops at the
          // window's end (past it the point left the window, unseen and unplayed).
          const Tick press = live->offset + std::max<Tick>(0, snapPos(tickAt(cg.start.x)) - live->start);
          raw -= press - wrapClipOffset(s, *live, press);
          hi = std::min<Tick>(hi, live->loopStart + live->loopLength);
          lo = std::min(lo, hi);
        }
        Tick pos = gl::clampSafe(raw, lo, hi);
        if (k == 0 && ac->points.size() > 1) pos = std::min<Tick>(pos, ac->points[1].pos);
        float val = static_cast<float>(g.valueAtY(m.y));
        const AutoPoint& p = ac->points[static_cast<size_t>(k)];
        if (pos == p.pos && val == p.value) break;
        editAuto(cg.autoId, [&](AutomationClip& q) {
          q.points[static_cast<size_t>(k)].pos = pos;
          q.points[static_cast<size_t>(k)].value = val;
        });
        break;
      }
      case ClipGesture::AutoTension: {
        const AutomationClip* ac = s.automation(cg.autoId);
        int k = cg.point;
        if (!ac || k < 1 || k >= static_cast<int>(ac->points.size())) break;
        float rise = ac->points[static_cast<size_t>(k)].value >= ac->points[static_cast<size_t>(k) - 1].value ? 1.0f : -1.0f;
        float t = std::clamp(cg.baseTension + (m.y - cg.start.y) / 120.0f * rise, -1.0f, 1.0f);
        if (t == ac->points[static_cast<size_t>(k)].tension) break;
        editAuto(cg.autoId, [&](AutomationClip& q) { q.points[static_cast<size_t>(k)].tension = t; });
        break;
      }
      case ClipGesture::Select: {
        // K-520: the fixed corner where it is in the song now (the view may have scrolled under the drag), the
        // pointer's held inside the grid (past an edge the view scrolls instead: what comes in is taken).
        const ImVec2 c0(xOfD(cg.selTick), gMin.y + cg.selY - st.scrollY);
        const ImVec2 c1(gl::clampSafe(m.x, gMin.x, gMax.x), gl::clampSafe(m.y, gMin.y, gMax.y));
        ImVec2 lo(std::min(c0.x, c1.x), std::min(c0.y, c1.y)), hi(std::max(c0.x, c1.x), std::max(c0.y, c1.y));
        std::set<ObjectId> sel = io.KeyShift ? st.selected : std::set<ObjectId>{};
        for (const auto& c : s.playlist) {
          float x0 = xOf(c.start), x1 = xOf(c.start + s.clipLength(c)), y = yOf(c.track);
          if (hOf(c.track) >= 1 && x1 >= lo.x && x0 <= hi.x && y + hOf(c.track) >= lo.y && y <= hi.y) {
            sel.insert(c.id);
          }
        }
        st.selected = sel;
        break;
      }
      case ClipGesture::Paint: {
        const pltools::Source ps{cg.paintKind, cg.paintId};
        if (!pltools::sourceValid(s, ps) || cg.paintLen <= 0 || trackLocked(curTrack)) break;
        if (!clipAllowed(pltools::makeClip(s, ps, curTrack, 0).kind, curTrack)) break;  // PL-08, R09-01
        std::vector<Tick> todo;
        for (Tick t : pltools::paintSlots(cg.paintAnchor, curTick, cg.paintLen))
          if (!pltools::occupied(s, curTrack, t, cg.paintLen)) todo.push_back(t);
        if (todo.empty()) break;
        const Tick len = cg.paintLen;
        const Clip* brush = currentBrush(a, ps);
        const Clip brushCopy = brush ? *brush : Clip{};
        std::vector<Clip> painted;
        a.doc.editSong("paint clips", [&](Song& x) {
          for (Tick t : todo) {
            Clip c = pltools::makeBrushClip(x, ps, brush ? &brushCopy : nullptr, curTrack, t);
            if (c.kind != ClipKind::Pattern || len != x.clipLength(c)) c.length = len;
            c.id = x.allocateId();
            x.playlist.push_back(c);
            painted.push_back(c);
          }
        });
        if (scrollui::smoothSnap() && snapG > 1)  // J-37: painted clips grow in from their start
          for (const Clip& c : painted) clipAnim.seed(c.id, clipAnimValues(c, 0), ImGui::GetTime());
        break;
      }
      case ClipGesture::Erase: {
        // J-79: the clip drawn on top goes; the clip it uncovers stays while
        // the pointer is still where the deleted clip was.
        const Clip* hcE = hoverClip != kNoId ? s.clip(hoverClip) : nullptr;
        if (!hcE || trackLocked(hcE->track)) break;
        const ObjectId del = cg.sweep.pick(s, hcE->track, std::max<Tick>(0, tickAt(m.x)), hoverClip);
        if (del == kNoId) break;
        cg.sweep.add(s, *hcE);
        st.selected.erase(del);
        a.doc.removeClip(del);
        break;
      }
      case ClipGesture::Mute: {  // every touched clip gets the first clip's new state
        if (hoverClip == kNoId || trackLocked(s.clip(hoverClip)->track)) break;
        const Clip* c = s.clip(hoverClip);
        if (cg.muteTo < 0) cg.muteTo = c->muted ? 0 : 1;
        if (c->muted == (cg.muteTo == 1)) break;
        const bool to = cg.muteTo == 1;
        a.doc.editClip(hoverClip, to ? "mute clips" : "unmute clips", [to](Clip& k) { k.muted = to; }, cg.key);
        break;
      }
      case ClipGesture::Warp:  // K-85: the grabbed warp marker follows the pointer (on the grid unless Alt)
        plwarp::drag(a, tempoMap, curTick, snapG);
        break;
      case ClipGesture::Slip: {  // content moves inside the clip (every kind)
        const Clip* an = baseClip();
        if (!an || trackLocked(an->track)) break;
        const Tick d = timeline::snapTick(mm, curTick, snapG, Snap::Line) - timeline::snapTick(mm, cg.startTick, snapG, Snap::Line);
        if (st.selected.count(an->id) && st.selected.size() > 1) {  // J-187: a selected clip slips every selected clip with it
          std::vector<Clip> all = cg.base;
          for (Clip& c : all)
            if (st.selected.count(c.id) && !trackLocked(c.track)) c = pltools::slipClip(a.doc.song(), tempoMap, c, d, st.zeroCross);
          if (!(all == a.doc.song().playlist)) {
            group("slip clip content");
            applyClips("slip clip content", all);
            a.setHint(i18n::plural(static_cast<long>(st.selected.size()), "%d clip: content offset %s", "%d clips: content offset %s",
                                   timeline::rulerLabel(s, d, std::max<Tick>(1, s.ppq / 4))));
          }
          break;
        }
        const Clip after = pltools::slipClip(a.doc.song(), tempoMap, *an, d, st.zeroCross);
        if (const Clip* live = s.clip(an->id); live && !(after == *live)) {
          group("slip clip content");
          a.doc.editClip(an->id, "slip clip content", [&after](Clip& k) { k = after; }, cg.key);
          if (after.kind == ClipKind::Audio) {
            char b[64];
            std::snprintf(b, sizeof b, "Audio starts at %.3f s", after.audioStart);
            a.setHint(b);
          } else {
            a.setHint(keycaps::fill(i18n::N_("Content offset %s"), {timeline::rulerLabel(s, after.offset, std::max<Tick>(1, s.ppq / 4))}));
          }
        }
        break;
      }
      case ClipGesture::Play: {  // dragging moves the playback start
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4.0f)) {
          Tick t = std::max<Tick>(0, timeline::snapTick(mm, curTick, snapG, Snap::Line));
          if (t != cg.lastScrub) a.engine.setPosition(t), cg.lastScrub = t;
        }
        break;
      }
      case ClipGesture::Zoom: break;       // applied on release
      case ClipGesture::SliceLine: break;  // applied on release
      case ClipGesture::Marquee: {  // R01-18
        if (!cg.moved && !ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) break;
        cg.moved = true;
        const Tick e = std::max<Tick>(0, timeline::snapTick(mm, curTick, snapG, Snap::Line));
        st.mqA = std::min(cg.startTick, e), st.mqB = std::max(cg.startTick, e);
        st.mqT0 = gl::clampSafe(std::min(cg.startTrack, curTrack), 0, std::max(0, nTracks - 1));
        st.mqT1 = gl::clampSafe(std::max(cg.startTrack, curTrack), 0, std::max(0, nTracks - 1));
        break;
      }
      default: break;
    }
  }
  if (draglog::on() && cg.kind != ClipGesture::None && !active)
    draglog::note("tracks area: gesture %d not active, last item %08X (canvas %08X) deactivated %d, mouse down %d", static_cast<int>(cg.kind), ImGui::GetItemID(), arrId,
                  ImGui::IsItemDeactivated() ? 1 : 0, ImGui::IsMouseDown(ImGuiMouseButton_Left) ? 1 : 0);
  if (ImGui::IsItemDeactivated()) {
    if (cg.kind == ClipGesture::Play) a.engine.pause();  // the play tool plays while held
    if (cg.soloHeld && cg.grouped) {  // R05-17: the Solo tool's solo goes with the button, leaving no undo step
      a.doc.cancelGroup();
      cg.grouped = false;
    }
    if (cg.kind == ClipGesture::Zoom && ImGui::IsMousePosValid(&m)) {  // J-46: released outside the window: no zoom
      if (std::fabs(m.x - cg.start.x) < 4) {
        st.zoomRequest *= 1.5f;
      } else {
        Tick t0 = std::max<Tick>(0, tickAt(std::min(cg.start.x, m.x))), t1 = tickAt(std::max(cg.start.x, m.x));
        if (t1 > t0) {
          st.pxPerTick = static_cast<float>(timeline::clampZoom(s, gridW / static_cast<double>(t1 - t0), st.farZoom));
          st.scrollX = static_cast<float>(t0) * st.pxPerTick;
        }
      }
    }
    const bool regionCut = cg.kind == ClipGesture::SliceLine && std::fabs(m.x - cg.start.x) > 6.0f &&
                           std::fabs(m.x - cg.start.x) > std::fabs(m.y - cg.start.y);
    if (regionCut) {
      // PL-13: a horizontal drag cuts the clips at both ends of the dragged range
      // (Shift: on every track), selects the inside and makes it the time
      // selection, ready for Chop and stutter (Alt+C) or a time selection command.
      const Tick e = sliceCutSnap(m.x, hoverClip != kNoId ? hoverClip : cg.anchor).tick;
      const Tick r0 = std::min(cg.startTick, e), r1 = std::max(cg.startTick, e);
      const int t0 = io.KeyShift ? 0 : std::min(cg.startTrack, trackAt(m.y)), t1 = io.KeyShift ? nTracks - 1 : std::max(cg.startTrack, trackAt(m.y));
      std::set<int> trs;
      for (int t = t0; t <= t1; ++t)
        if (!trackLocked(t)) trs.insert(t);
      if (r1 > r0 && !trs.empty()) {
        std::set<ObjectId> inside;
        a.doc.editSong("slice clips", [&](Song& x) { inside = chop::isolateRange(x, r0, r1, trs); });
        st.selected = inside;
        st.selStart = r0, st.selEnd = r1;
      }
    } else if (cg.kind == ClipGesture::SliceLine) {
      // Shift: the whole column; otherwise the tracks the line was dragged over.
      const int t0 = io.KeyShift ? 0 : cg.startTrack, t1 = io.KeyShift ? nTracks - 1 : trackAt(m.y);
      std::vector<ObjectId> ids;
      for (ObjectId id : pltools::clipsAcross(s, cg.startTick, t0, t1))
        if (!trackLocked(s.clip(id)->track)) ids.push_back(id);
      if (!ids.empty()) {
        std::vector<ObjectId> right;
        const Tick at = cg.startTick;
        const bool zc = st.zeroCross;
        a.doc.editSong(ids.size() > 1 ? "slice clips" : "slice clip", [&](Song& x) {
          right = pltools::sliceClips(x, ids, at, zc);
        });
        st.selected = std::set<ObjectId>(right.begin(), right.end());
      }
    }
    // Q-3: FL checks the V key as a Shift+drag copy ends (drag + Shift+V): held
    // then, the copies become unique too.
    if (cg.kind == ClipGesture::Move && cg.copied && !cg.unique && keys::keyDown("playlist.uniqueCopy")) {
      int made = 0;
      for (ObjectId id : std::set<ObjectId>(st.selected))
        if (const Clip* c = a.doc.song().clip(id); c && c->kind == ClipKind::Pattern) made += ops::makeClipUnique(a.doc, id) != kNoId;
      if (made) a.notify(i18n::tr("The copies are unique (new patterns)"));
    }
    if (cg.kind == ClipGesture::Move && !cg.moved && cg.anchor != kNoId && !io.KeyShift)
      st.selected = ops::expandClipGroups(a.doc.song(), {cg.anchor});  // the clicked clip and its group (J-31)
    if (cg.kind == ClipGesture::Move && cg.bodyPress && !cg.moved && cg.insertMarker >= 0) {
      // hunt-clips-1119: a click in a clip's body that did not drag: the insert marker goes there and
      // the time selection goes (N47-08), the clicked clip's track the selected one.
      st.selStart = st.selEnd = 0;
      if (!io.KeyShift) {
        st.trackSel = {cg.startTrack};
      }
      if (a.engine.mode() == PlayMode::Pattern) {
        a.engine.setMode(PlayMode::Song);
      }
      a.engine.setPosition(cg.insertMarker);
    }
    if (cg.kind == ClipGesture::MarkerDrag && cg.marker >= 0 && cg.marker < static_cast<int>(s.markers.size())) {
      const Tick from = s.markers[static_cast<size_t>(cg.marker)].pos;
      if (cg.moved) {
        if (cg.markerTo != from) {
          const Tick to = cg.markerTo;
          ops::editMarker(a.doc, cg.marker, "move marker", [to](Marker& k) { k.pos = to; });
        }
      } else {
        if (a.engine.mode() != PlayMode::Song) a.engine.setMode(PlayMode::Song);  // J-49: no rewind when already in song mode
        j31::songJump(a, from);  // jump to the marker (J-31: quantized when the option is on)
      }
    }
    if (cg.kind == ClipGesture::TimeSel && cg.rulerMenu && !cg.moved) {
      // J-85: right-click in the ruler without dragging: the ruler menu at that position.
      rulerMenuAt = std::max<Tick>(0, timeline::snapTick(mm, cg.startTick, snapG, Snap::Line));
      ImGui::OpenPopup("##rulermenu");
    } else if (cg.kind == ClipGesture::TimeSel && cg.cycleMode >= 0) {  // R02-12
      const bool wasOn = s.cycleOn;  // (off: cycleA / cycleB are the grey area, which stays off)
      if (!cg.moved && cg.cycleMode == 0) {  // a click beside the area: the playhead goes there
        st.selStart = wasOn ? cg.cycleA : 0, st.selEnd = wasOn ? cg.cycleB : 0;
        if (a.engine.mode() != PlayMode::Song) a.engine.setMode(PlayMode::Song);
        j31::songJump(a, std::max<Tick>(0, timeline::snapTick(mm, std::max<Tick>(0, cg.startTick), snapG, Snap::Line)));
      } else if (!cg.moved) {  // a click on the area: Cycle off (the range is kept for the next C)
        toggleCycle(a);
      } else if (st.selEnd <= st.selStart) {
        st.selStart = wasOn ? cg.cycleA : 0, st.selEnd = wasOn ? cg.cycleB : 0;  // a drag that made nothing changes nothing
      }
    } else if (cg.kind == ClipGesture::TimeSel) {
      if (st.selEnd > st.selStart) {
        a.engine.setMode(PlayMode::Song);
        a.engine.setPosition(st.selStart);  // playback starts at the selection, like FL
      } else {
        st.selStart = st.selEnd = 0;
        if (cg.insertMarker >= 0) a.engine.setPosition(cg.insertMarker);  // N47-08: a click: the insert marker
      }
    }
    if (cg.kind == ClipGesture::Warp) plwarp::end();
    if (cg.grouped) a.doc.endGroup();
    a.doc.endGesture();
    cg = ClipGesture{};
  }

  // Drop a clip source from the picker (or a pattern from elsewhere).
  // K-297 (round 6): the whole arrangement takes the drops. The target was the last item drawn,
  // which in Clips is a control of the track headers drawn over the lanes: nothing dragged from
  // the browser (an instrument, a pattern) could be dropped on the lanes there.
  if (ImGui::BeginDragDropTargetCustom(arrRect, arrId)) {
    // Ghost clips where a drag will land, gliding from cell to cell like a clip drag.
    struct Ghost {
      Tick tick;
      int track;
      Tick length;
      ImU32 color;
      std::string name;
    };
    auto rowY = [&](int r) { return yOf(r) + static_cast<float>(std::max(0, r - nTracks)) * trackH; };  // new tracks go on under the last one
    auto drawGhosts = [&](const std::vector<Ghost>& ghosts) {
      const auto& P = pal();
      dl->PushClipRect(gMin, gMax, true);
      uint64_t key = 0x4A37354700000000ull;  // "J75G"
      for (const Ghost& g : ghosts) {
        const double gt = scrollui::glide(key++, static_cast<double>(g.tick), true, 0.5);
        const double gr = scrollui::glide(key++, static_cast<double>(g.track), true, 1e-3);
        const int r0 = static_cast<int>(std::floor(gr));
        const float fr = static_cast<float>(gr - r0);
        const float y0 = rowY(r0) + (rowY(r0 + 1) - rowY(r0)) * fr;
        const float h = r0 < nTracks ? hOf(r0) : trackH;
        const float x0 = gMin.x + static_cast<float>(gt) * st.pxPerTick - st.scrollX;
        const float x1 = x0 + std::max(6.0f, static_cast<float>(g.length) * st.pxPerTick);
        dl->AddRectFilled(ImVec2(x0, y0 + 1), ImVec2(x1, y0 + h - 1), theme::withAlpha(g.color, 0.28f), theme::radiusSm());
        dl->AddRect(ImVec2(x0, y0 + 1), ImVec2(x1, y0 + h - 1), theme::withAlpha(g.color, 0.95f), theme::radiusSm(), 1.5f, 0);
        if (!g.name.empty() && x1 - x0 > 24)
          theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption + 1, ImVec2(x0 + 5, y0 + 4), x1 - x0 - 10, P.text, g.name.c_str());
      }
      dl->PopClipRect();
    };
    auto sourceDrop = [&](const std::vector<pltools::Source>& src, const pltools::Source& held, bool delivered) {  // true: placed
      const int tr = trackAt(m.y);
      const Tick at = std::max<Tick>(0, timeline::snapTick(mm, tickAt(m.x), snapG, Snap::Cell));
      if (!pltools::sourceValid(s, held)) return false;
      if (trackLocked(tr)) {
        if (delivered) a.doc.refuseLocked(tr);
        return false;
      }
      if (!clipAllowed(held.kind, tr)) {
        if (delivered) a.notify(clipRefused(tr), true);  // PL-08, R09-01
        return false;
      }
      std::vector<char> hidden(static_cast<size_t>(nTracks), 0);
      for (int i = 0; i < nTracks; ++i) hidden[static_cast<size_t>(i)] = hOf(i) < 1;
      const std::vector<int> rows = pltools::dropTracks(s, held.kind, src.size(), tr, hidden);
      if (!delivered) {
        std::vector<Ghost> ghosts;
        for (size_t k = 0; k < rows.size(); ++k) {
          const Pattern* p = src[k].kind == ClipKind::Pattern ? s.pattern(src[k].id) : nullptr;
          const Channel* c = src[k].kind == ClipKind::Audio ? s.channel(src[k].id) : nullptr;
          const AutomationClip* u = src[k].kind == ClipKind::Automation ? s.automation(src[k].id) : nullptr;
          if (!p && !c && !u) continue;
          ghosts.push_back({at, rows[k], pltools::sourceLength(s, src[k]), theme::content(p ? p->color : c ? c->color : u->color), p ? p->name : c ? c->name : u->name});
        }
        drawGhosts(ghosts);
        return false;
      }
      if (rows.empty()) {
        a.notify(i18n::tr("Not enough tracks from here down for all of them: drop them higher up"), true);
        return false;
      }
      std::vector<ObjectId> ids;
      if (!a.doc.editSong(src.size() > 1 ? "add clips" : "add clip", [&](Song& x) { ids = pltools::dropSources(x, src, rows, at); })) return false;
      st.selected = std::set<ObjectId>(ids.begin(), ids.end());
      return true;
    };
    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_PATTERN", ImGuiDragDropFlags_AcceptBeforeDelivery)) {
      const pltools::Source held{ClipKind::Pattern, *static_cast<const ObjectId*>(pl->Data)};
      sourceDrop({held}, held, pl->IsDelivery());
    }
    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_CLIPSRC", ImGuiDragDropFlags_AcceptBeforeDelivery)) {
      const ClipSrcPayload ps = *static_cast<const ClipSrcPayload*>(pl->Data);
      const pltools::Source held{static_cast<ClipKind>(ps.kind), ps.id};
      if (sourceDrop(draggedSources(a, held), held, pl->IsDelivery())) setSource(a, held);
    }
    // Browser files (J-16): samples become audio clips at the drop point.
    browserui::DropPlace place;
    place.track = trackAt(m.y);
    place.tick = std::max<Tick>(0, timeline::snapTick(mm, tickAt(m.x), snapG, Snap::Cell));  // K-193: cells of the meter map
    browserui::acceptFileDrop(a, browse::DropTarget::Playlist, place);
    // J-75: ghost clips where the dropped files will land (sized to the audio when its length is known).
    if (const browserui::HoverPlan* hp = browserui::hoverPlan(browse::DropTarget::Playlist)) {
      std::vector<Ghost> ghosts;
      for (const xdrop::Step& sp : hp->plan.steps) {
        if (sp.action != browse::DropAction::AudioClip && sp.action != browse::DropAction::MidiPatternClip) continue;
        const bool audio = sp.action == browse::DropAction::AudioClip;
        ghosts.push_back({sp.tick, sp.track, sp.length, audio ? theme::rgb(theme::role::kPaint) : theme::rgb(theme::role::kDraw),
                          sp.item < hp->items.size() ? xdrop::displayName(hp->items[sp.item]) : std::string()});
      }
      drawGhosts(ghosts);
    }
    // J-208: a plugin dropped on a track (header or lane) is the track's: an instrument makes it an
    // instrument track (or replaces its instrument), an effect goes onto its mixer track. The track lights up.
    {
      browserui::DropFeedback fb;
      fb.highlight = false;
      browserui::DropPlace pplace = place;
      if (m.y < gMin.y || nTracks == 0) pplace.track = -1;  // the ruler: a new channel, as before
      const int dropTr = pplace.track;
      browserui::acceptPluginDrop(a, browse::DropTarget::Playlist, pplace, &fb);
      if (fb.hovering && dropTr >= 0 && dropTr < nTracks) {
        devGeom.dropTrack = dropTr;
        const float y0 = std::max(yOf(dropTr), gMin.y), y1 = std::min(yOf(dropTr) + hOf(dropTr), gMax.y);
        if (y1 > y0) {
          const ImU32 hot = theme::rgb(theme::role::kDraw);
          ImDrawList* fdl = ImGui::GetWindowDrawList();
          fdl->PushClipRect(ImVec2(rowX0, gMin.y), ImVec2(rowX1, gMax.y), true);
          fdl->AddRectFilled(ImVec2(rowX0, y0), ImVec2(rowX1, y1), theme::withAlpha(hot, 0.16f));
          fdl->AddRect(ImVec2(rowX0 + 1, y0 + 1), ImVec2(rowX1 - 1, y1 - 1), theme::withAlpha(hot, 0.95f), theme::radiusSm(), 2.0f, 0);
          fdl->PopClipRect();
        }
      }
    }
    ImGui::EndDragDropTarget();
  }

  // Add-tracks menu (header corner "+").
  if (ImGui::BeginPopup("##addtracks")) {
    const int n = nTracks;
    auto add = [&](int k) {
      a.doc.setPlaylistTrackCount(n + k);
    };
    if (ImGui::MenuItem(i18n::tr("Add 1 track"), nullptr, false, n < kMaxPlaylistTracks)) add(1);
    if (ImGui::MenuItem(i18n::tr("Add 8 tracks"), nullptr, false, n + 8 <= kMaxPlaylistTracks)) add(8);
    if (ImGui::MenuItem(i18n::tr("Add 32 tracks"), nullptr, false, n + 32 <= kMaxPlaylistTracks)) add(32);
    // PL-08: a new audio track (on the next free mixer track) or instrument track, on the first free playlist track.
    ImGui::SeparatorText(i18n::tr("Track with a mode"));
    const int free = trackmodes::freeTrack(s);
    if (ImGui::MenuItem(i18n::tr("New audio track"), nullptr, false, free >= 0)) {
      std::string why;
      if (!trackmodes::makeAudioTrack(a.doc, free, kNoId, &why)) a.notify(why, true);
    }
    if (ImGui::BeginMenu(i18n::tr("New instrument track"), free >= 0)) {
      for (const auto& info : pluginCatalog()) {
        if (info.kind != PluginKind::Generator || info.hidden) continue;
        if (ImGui::MenuItem(info.name.c_str())) {
          std::string why;
          const ObjectId ch = trackmodes::newInstrumentTrack(a.doc, free, info.type, &why);
          if (ch == kNoId) a.notify(why, true);
          else a.showNewInstrument(ch);  // K-125
        }
      }
      ImGui::EndMenu();
    }
    ImGui::EndPopup();
  }
  // R07-01: the Text tool's in-place region name.
  if (gRegionRename != kNoId) {
    const ImVec2 pad = ImGui::GetStyle().WindowPadding;
    ImGui::SetNextWindowPos(ImVec2(gRegionRenameAt.x - pad.x, gRegionRenameAt.y - pad.y));
  }
  if (ImGui::BeginPopup("##rgname")) {
    static char rbuf[128];
    if (ImGui::IsWindowAppearing()) {
      std::snprintf(rbuf, sizeof rbuf, "%s", gRegionRenameText.c_str());
      ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(gRegionRenameW);
    if (ImGui::InputText("##rn", rbuf, sizeof rbuf, ImGuiInputTextFlags_EnterReturnsTrue)) {
      std::string n = rbuf;
      const ObjectId id = gRegionRename;
      const int ci = s.clipIndex(id);
      const std::string base = ci >= 0 && static_cast<size_t>(ci) < ccache.name.size() ? *ccache.name[static_cast<size_t>(ci)] : std::string();
      if (n == base) n.clear();  // its pattern's or sound's name: no name of its own
      a.doc.editClip(id, "rename region", [&n](Clip& c) { c.name = n; });
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  } else {
    gRegionRename = kNoId;
  }
  // Track popups.
  float renameW = 180;
  if (ImGui::BeginPopup("##trname")) {
    devGeom.renaming = renaming;
    static char buf[128];
    if (ImGui::IsWindowAppearing()) {
      std::snprintf(buf, sizeof buf, "%s", renaming >= 0 && renaming < nTracks ? s.tracks[static_cast<size_t>(renaming)].name.c_str() : "");
      ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(renameW);
    if (ImGui::InputText("##n", buf, sizeof buf, ImGuiInputTextFlags_EnterReturnsTrue)) {
      std::string n = buf;
      // N52-06: the track's mixer track and instrument follow when they carried its old name (every layout).
      trackmodes::renameTrack(a.doc, renaming, n, [&](PlaylistTrack&) {});
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##trmenu")) {
    playlistTrackMenu(a, renaming);
    stageui::playlistTrackItems(a, renaming);  // Show on Stage, Move to Stage room (StagePickUi.cpp)
    if (renaming >= 0 && renaming < nTracks && takes::laneCount(s, renaming) > 0) {  // K-123
      ImGui::Separator();
      const bool shown = s.tracks[static_cast<size_t>(renaming)].takeLanes;
      if (ImGui::MenuItem(i18n::tr("Show take lanes"), nullptr, shown)) {
        const int tr = renaming;
        a.doc.editPlaylistTrack(tr, shown ? "hide take lanes" : "show take lanes", [shown](PlaylistTrack& t) { t.takeLanes = !shown; });
      }
    }
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##lanemode")) {  // K-112B: the track's automation mode
    if (laneModeMenu < 0 || laneModeMenu >= nTracks) {
      ImGui::CloseCurrentPopup();
    } else {
      const int cur = s.tracks[static_cast<size_t>(laneModeMenu)].autoMode;
      for (int k = 0; k < 5; ++k) {
        if (ImGui::MenuItem(i18n::tr(kAutoModeNames[k]), nullptr, cur == k) && cur != k) {
          const int tr = laneModeMenu;
          const uint8_t mode = static_cast<uint8_t>(k);
          // R05-01: a mode is a choice about the shown parameter: it becomes the track's own (laneSet)
          std::optional<ParamId> shownPid;
          if (const auto it = autoLanes.find(tr); it != autoLanes.end()) shownPid = it->second;
          a.doc.editSong("automation mode", [tr, mode, shownPid](Song& x) {
            if (tr < 0 || tr >= static_cast<int>(x.tracks.size())) return;
            PlaylistTrack& lt = x.tracks[static_cast<size_t>(tr)];
            lt.autoMode = mode;
            if (!lt.laneSet && shownPid) lt.laneSet = true, lt.laneOwner = shownPid->owner, lt.laneIndex = shownPid->index;
          });
        }
        if (ImGui::IsItemHovered()) ui::Hint(i18n::tr(kAutoModeHints[k]));
      }
    }
    ImGui::EndPopup();
  } else {
    laneModeMenu = -1;
  }
  if (ImGui::BeginPopup("##lanepar")) {  // K-112b (b4): what the lane shows
    const auto it = autoLanes.find(laneMenu);
    if (it == autoLanes.end()) {
      ImGui::CloseCurrentPopup();
    } else {
      const ParamId cur = it->second;
      const int laneTr = laneMenu;
      auto item = [&](const ParamId& pid, const char* label) {
        if (ImGui::MenuItem(label, nullptr, pid == cur) && pid != cur) setLane(laneTr, true, pid);
      };
      auto pluginItems = [&](const PluginInfo* info, const std::function<ParamId(int)>& pidOf) {
        if (!info) return;
        int shown = 0;
        for (int k = 0; k < static_cast<int>(info->params.size()) && shown < 64; ++k) {
          const std::string& nm = info->params[static_cast<size_t>(k)].name;
          if (info->params[static_cast<size_t>(k)].hidden || nm.find("(legacy)") != std::string::npos) continue;  // R06-14: kept for old projects, not offered
          ++shown;
          ImGui::PushID(k);
          item(pidOf(k), nm.c_str());
          ImGui::PopID();
        }
      };
      std::set<uint64_t> listed;
      for (const Clip& c : s.playlist)  // what automation clips on this track drive
        if (c.track == laneMenu && c.kind == ClipKind::Automation)
          if (const AutomationClip* ac = s.automation(c.source); ac && !(ParamId{ac->owner, ac->index} == cur) && listed.insert(ParamId{ac->owner, ac->index}.packed()).second) {
            ImGui::PushID(static_cast<int>(listed.size()));
            item(ParamId{ac->owner, ac->index}, paramShownName(s, ParamId{ac->owner, ac->index}).c_str());
            ImGui::PopID();
          }
      if (!listed.empty()) ImGui::Separator();
      if (const Channel* lc = trackmodel::trackSound(s, laneMenu, nullptr)) {  // R02-02: a free track: the sound it plays
        ImGui::PushID("ch");
        item(channelParam(lc->id, ChannelParam::Volume), i18n::tr("Instrument volume"));  // R04-03: the fader is "Volume" below
        item(channelParam(lc->id, ChannelParam::Pan), i18n::tr("Instrument pan"));
        item(channelParam(lc->id, ChannelParam::Transpose), i18n::tr("Transpose"));
        item(channelParam(lc->id, ChannelParam::Pitch), i18n::tr("Pitch"));
        if (const PluginInfo* info = findPlugin(lc->plugin.type); info && !info->params.empty() && ImGui::BeginMenu(info->name.c_str())) {
          pluginItems(info, [&](int k) { return channelPluginParam(lc->id, k); });
          ImGui::EndMenu();
        }
        ImGui::PopID();
      }
      const MixerTrack* mt = trackmodel::trackStrip(s, laneMenu);  // R05-13
      if (mt) {
        ImGui::PushID("mx");
        ImGui::Separator();
        ImGui::TextDisabled("%s", mixerTrackName(s, static_cast<size_t>(std::max(0, s.mixerIndex(mt->id)))).c_str());
        item(mixerParam(mt->id, MixerParam::Volume), i18n::tr("Volume"));  // R04-03: the channel strip's fader
        item(mixerParam(mt->id, MixerParam::Pan), i18n::tr("Pan"));
        item(mixerParam(mt->id, MixerParam::Mute), i18n::tr("Mute"));  // R05-15: the reference's Main group
        for (const Send& sd : mt->sends)  // and its send levels (the output route is not a send)
          if (!sd.sidechain && &sd != &mt->sends.front())
            if (const int di = s.mixerIndex(sd.to); di >= 0) {
              ImGui::PushID(static_cast<int>(sd.to));
              item(sendParam(mt->id, di), (std::string(i18n::tr("Send to")) + " " + busName(s, static_cast<size_t>(di))).c_str());
              ImGui::PopID();
            }
        for (int k = 0; k < static_cast<int>(mt->slots.size()); ++k) {
          const PluginInfo* info = findPlugin(mt->slots[static_cast<size_t>(k)].plugin.type);
          if (!info) continue;
          ImGui::PushID(k);
          if (ImGui::BeginMenu(info->name.c_str())) {
            item(slotMixParam(mt->id, k), i18n::tr("Mix"));
            ImGui::Separator();
            pluginItems(info, [&](int q) { return slotParam(mt->id, k, q); });
            ImGui::EndMenu();
          }
          ImGui::PopID();
        }
        ImGui::PopID();
      }
      ImGui::Separator();
      // R04-13: the track's automation commands, as the reference's Mix menu has them for the
      // selected track: the shown parameter's curve, or every curve of the track (one undo step;
      // automation data nothing else plays goes with its clips).
      auto dropAutomation = [&](bool onlyShown) {
        const int tr = laneTr;
        const ParamId only = cur;
        a.doc.editSong(onlyShown ? "delete visible automation" : "delete track automation", [&](Song& x) {
          std::set<ObjectId> gone;
          for (const Clip& c : x.playlist)
            if (c.track == tr && c.kind == ClipKind::Automation)
              if (const AutomationClip* ac = x.automation(c.source); ac && (!onlyShown || (ac->owner == only.owner && ac->index == only.index)))
                gone.insert(c.source);
          x.playlist.erase(std::remove_if(x.playlist.begin(), x.playlist.end(),
                                          [&](const Clip& c) { return c.track == tr && c.kind == ClipKind::Automation && gone.count(c.source); }),
                           x.playlist.end());
          for (const ObjectId id : gone)
            if (ops::clipSourceUses(x, ClipKind::Automation, id) == 0)
              x.automations.erase(std::remove_if(x.automations.begin(), x.automations.end(), [id](const AutomationClip& q) { return q.id == id; }),
                                  x.automations.end());
        });
      };
      bool anyShown = false, anyAll = false;
      for (const Clip& c : s.playlist)
        if (c.track == laneTr && c.kind == ClipKind::Automation)
          if (const AutomationClip* ac = s.automation(c.source)) anyAll = true, anyShown = anyShown || (ac->owner == cur.owner && ac->index == cur.index);
      if (ImGui::MenuItem(i18n::tr("Delete visible automation on this track"), nullptr, false, anyShown)) dropAutomation(true);
      if (ImGui::MenuItem(i18n::tr("Delete all automation on this track"), nullptr, false, anyAll)) dropAutomation(false);
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Hide automation"))) setLane(laneTr, false, std::nullopt);
    }
    ImGui::EndPopup();
  }
  trackplusui::menu(a);  // K-12
  compui::chipMenu(a);  // K-358 R4
  trackui::inputPopup(a, inputTrack);  // PL-08
  if (ImGui::BeginPopup("##clipmenu")) {
    helpcard::noteMenuOwnerPath("playlist/arrangement/clip[#clip:" + std::to_string(menuClip) + "]");  // K-482 H5 (a clip is drawn, not an item)
    arrangementClipMenu(a, menuClip);  // (its Stage rows too: Show on Stage, Move to Stage room)
    helpcard::menuRow(i18n::tr("Clip"));  // K-482 H5: last, "Help: Clip   F1"
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##lgicon")) {  // R01-23
    if (iconMenuTrack < 0 || iconMenuTrack >= nTracks || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {  // R03-04: Escape closes it
      ImGui::CloseCurrentPopup();
    } else {
      const int cur = s.tracks[static_cast<size_t>(iconMenuTrack)].icon;
      int ic = cur;
      if (trackicons::picker(cur, &ic)) {
        const int tr = iconMenuTrack;
        a.doc.editPlaylistTrack(tr, "change track icon", [ic](PlaylistTrack& x) { x.icon = ic, x.flIcon = trackicon::toFl(ic); });
        ImGui::CloseCurrentPopup();
      }
    }
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##lgbgmenu")) {  // R01-01 / R01-16: the Tracks layout's background menu (021)
    const bool onTrack = lgBgTrack >= 0 && lgBgTrack < nTracks;
    if (ImGui::MenuItem(i18n::tr("Create pattern region"), nullptr, false, onTrack && !trackLocked(lgBgTrack))) {
      const int tr = lgBgTrack;
      const Tick at = lgBgTick;
      a.doc.beginGroup("create pattern region");
      const ObjectId pid = a.doc.addPattern(ops::nextPatternName(a.doc.song()));
      ObjectId nid = kNoId;
      if (pid != kNoId)
        a.doc.editSong("add clip", [&](Song& x) {
          Clip c = pltools::makeClip(x, pltools::Source{ClipKind::Pattern, pid}, tr, at);
          c.id = x.allocateId();
          x.playlist.push_back(c);
          nid = c.id;
        });
      a.doc.endGroup();
      if (a.doc.song().clip(nid)) st.selected = {nid};
    }
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Select all"), keys::label("playlist.selectAll"))) {
      st.selected.clear();
      for (const Clip& c : s.playlist)
        if (livelook::arrangementClip(a, c)) st.selected.insert(c.id);  // N53-01
    }
    if (ImGui::MenuItem(i18n::tr("Select all on this track"), nullptr, false, onTrack)) {
      st.selected.clear();
      for (const Clip& c : s.playlist)
        if (c.track == lgBgTrack && livelook::arrangementClip(a, c)) st.selected.insert(c.id);
    }
    if (ImGui::MenuItem(i18n::tr("Select muted regions"))) {
      st.selected.clear();
      for (const Clip& c : s.playlist)
        if (c.muted && livelook::arrangementClip(a, c)) st.selected.insert(c.id);
    }
    if (ImGui::MenuItem(i18n::tr("Deselect all"), keys::label("playlist.deselect"), false, !st.selected.empty())) st.selected.clear();
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##markmenu")) {
    markerMenu(a, menuMarker);
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##rulermenu")) {
    rulerMenu(a, rulerMenuAt);  // J-85: add a loop marker / marker here
    ImGui::EndPopup();
  }

  // ---------------- shortcuts ----------------
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !io.WantTextInput && !harmonyui::handleKeys(a)) {
    if (keys::pressed("playlist.delete") && st.pickerFocus && st.pickerOpen && !st.pickerSel.empty()) {
      // J-82: Delete in the picker deletes the selected sources (asks when the arrangement uses them).
      requestDeleteSources(a, pickerKind(st.pickerTab), std::vector<ObjectId>(st.pickerSel.begin(), st.pickerSel.end()));
    } else if (keys::pressed("playlist.delete") && !st.selected.empty() && !inMeterLane) {
      a.doc.beginGroup("delete clips");
      for (ObjectId id : std::set<ObjectId>(st.selected))  // N53-01: never the clip grid's clips from here
        if (const Clip* c = s.clip(id); c && !trackLocked(c->track) && livelook::arrangementClip(a, *c)) a.doc.removeClip(id);
      a.doc.endGroup();
      st.selected.clear();
    }
    if (keys::pressed("playlist.selectAll")) {
      st.selected.clear();
      for (const auto& c : s.playlist)
        if (livelook::arrangementClip(a, c)) st.selected.insert(c.id);
    }
    if (keys::pressed("playlist.deselect")) st.selected.clear();
    // Copies keep every clip setting (kind, source, offsets, audio settings).
    auto duplicate = [&](const std::vector<Clip>& src, const char* label) {
      if (src.empty()) return;
      Tick lo = src[0].start, hi = 0;
      for (const auto& c : src) lo = std::min(lo, c.start), hi = std::max(hi, c.start + s.clipLength(c));
      Tick shift = snapNearest(hi - lo, std::max<Tick>(s.barTicks(), 1));
      if (shift <= 0) shift = s.barTicks();
      if (!mm.constant()) {  // K-193: whole bars of the meter map from where the clips start
        const Tick target = mm.nearestBar(hi - (lo - mm.barStartAt(lo)));
        shift = mm.addBars(lo, std::max<int64_t>(1, mm.barIndex(target) - mm.barIndex(lo))) - lo;
      }
      std::set<ObjectId> added;
      const bool made = a.doc.editSong(label, [&](Song& x) {
        std::vector<Clip> copies = src;
        pltools::regroupCopies(x, copies);  // Q-3: grouped copies form new groups
        for (Clip c : copies) {
          if (!clipValid(x, c)) continue;
          c.id = x.allocateId();
          c.start += shift;
          x.playlist.push_back(c);
          added.insert(c.id);
        }
      });
      if (made) st.selected = added;
    };
    if (keys::pressed("playlist.cut") && !st.selected.empty()) menus::editCut(a);  // R02-22
    if (keys::pressed("playlist.copy") && !st.selected.empty()) {
      st.clipboard.clear();
      for (const auto& c : s.playlist)
        if (st.selected.count(c.id)) st.clipboard.push_back(c);
      a.notify(copiedText(st.clipboard.size()));
    }
    if (keys::pressed("playlist.paste") && !st.clipboard.empty()) {
      duplicate(st.clipboard, "paste clips");
      st.clipboard.clear();
      for (const auto& c : a.doc.song().playlist)
        if (st.selected.count(c.id)) st.clipboard.push_back(c);
    }
    chopui::shortcuts(a);  // PL-13: chop window, slice at the grid, time selection edits
    if (keys::pressed("playlist.duplicate") && st.selected.empty() && st.selEnd > st.selStart) chopui::duplicateTime(a);
    else if (keys::pressed("playlist.duplicate") && !st.selected.empty()) {  // N50-01: one copy (the time copy selects its clips)
      std::vector<Clip> src;
      for (const auto& c : s.playlist)
        if (st.selected.count(c.id)) src.push_back(c);
      duplicate(src, "duplicate clips");
    }
    if (!a.typingKeyboard) {  // tool keys
      struct K { const char* cmd; Tool tool; };
      const K toolKeys[] = {{"playlist.toolDraw", Tool::Draw}, {"playlist.toolPaint", Tool::Paint}, {"playlist.toolDelete", Tool::Erase},
                            {"playlist.toolMute", Tool::Mute}, {"playlist.toolSlip", Tool::Slip},   {"playlist.toolSlice", Tool::Slice},
                            {"playlist.toolSelect", Tool::Select}, {"playlist.toolZoom", Tool::Zoom}, {"playlist.toolPlay", Tool::Play},
                            {"playlist.toolWarp", Tool::Warp}};
      for (const auto& k : toolKeys)
        if (keys::pressed(k.cmd)) st.tool = k.tool;
    }
    if (keys::pressed("playlist.marker")) {  // marker at the song position
      ops::addMarker(a.doc, static_cast<Tick>(a.engine.position()), ops::nextMarkerName(s));
    }
    // FL view toggles: Shift+M stretch on resize, Shift+F fade handles, Alt+P picker panel.
    if (keys::pressed("playlist.stretchResize")) {
      st.stretchResize = !st.stretchResize;
      a.notify(st.stretchResize ? "Resizing audio clips stretches them" : "Resizing audio clips trims them");
    }
    if (keys::pressed("playlist.fades")) {
      st.showFades = !st.showFades;
      a.notify(st.showFades ? "Fade and volume handles shown" : "Fade and volume handles hidden");
    }
    if (keys::pressed("playlist.zeroCross")) {  // J-79: Shift+X
      st.zeroCross = !st.zeroCross;
      a.notify(st.zeroCross ? "Audio clip edits land on zero crossings" : "Audio clip edits land exactly where dropped");
    }
    if (keys::pressed("playlist.picker")) st.pickerOpen = !st.pickerOpen;
    if (keys::pressed("playlist.meterChange")) meterui::addAndEdit(a, static_cast<Tick>(a.engine.position()));  // K-179
    if (keys::pressed("playlist.loopMarkers")) {  // Shift+T: place loop around the selection (FL), else (J-85) a loop marker at the song position
      if (st.selEnd > st.selStart)
        ops::placeLoop(a.doc, st.selStart, st.selEnd, 0);
      else
        addLoopMarker(a, static_cast<Tick>(a.engine.position()));
    }
    // Quick zooms (Shift+1..3) and zoom on selection (Shift+4).
    if (keys::pressed("playlist.quickZoom1")) st.quickZoom = 1;
    if (keys::pressed("playlist.quickZoom2")) st.quickZoom = 2;
    if (keys::pressed("playlist.quickZoom3")) st.quickZoom = 3;
    if (keys::pressed("playlist.zoomSelection")) st.zoomSelRequest = true;
    // M: mute / unmute the selected clips.
    if (keys::pressed("playlist.mute") && !st.selected.empty()) {
      ops::muteClips(a.doc, st.selected, 2);  // (as the menu's row: one name in the undo list)
    }
  }
  if (clipsArrDrop.z > 0) {  // K-406 (see above): Clips' arrangement switcher, after every use of the canvas item
    ImGui::SetCursorScreenPos(ImVec2(clipsArrDrop.x, clipsArrDrop.y));
    arrangementDropdown(a, "##clArrDrop", clipsArrDrop.z, clipsArrDrop.w, ArrangementStyle::Clips);
  }
  ui::EndDockWindow();
  chopui::draw(a);         // PL-13: chop and stutter window
}

void devArrangementClipMenu(App& a, ObjectId clip) { arrangementClipMenu(a, clip); }  // K-158: --menu arrclip
void devClipLevelFields(App& a, ObjectId clip) {  // K-456: --menu cliplevels (the audio clip menu's Gain, pan, pitch and fades)
  audioClipLevelFields(a, clip);
  a.doc.endGesture();
}

// K-249: the playlist's audio clip waveform for the audio clip editor (the same drawing, so the clip
// looks as it plays: warped, looped, at its gain).
void waveRunsRecord(bool on) {
  gWaveRunsOn = on;
  if (on) gWaveRuns.clear();
}
const std::vector<std::pair<float, float>>& waveRuns() { return gWaveRuns; }
void waveScale(float k) { gWaveScale = k > 0 ? k : 1.0f; }

void drawAudioClipWave(ImDrawList* dl, const Song& s, const Channel& ch, const Clip& c, const TempoMap& tm, ImVec2 a, ImVec2 b, float clipX0,
                       float pxPerTick, float visX0, float visX1, ImU32 col) {
  drawClipWave(dl, s, ch, c, tm, a, b, clipX0, pxPerTick, visX0, visX1, col);
}


}  // namespace gl
