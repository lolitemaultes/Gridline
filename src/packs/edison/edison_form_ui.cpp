// Gridline — "edison" pack: the editor form. c080 (option A, "stage and inspector"):
// a top row (transport, the nine menus, the name), the stage card (the tool strip and the
// view switch, the waveform editor, snap / time / cursor / length / zoom) and the inspector
// column (Record, Format, Levels, Playback), drawn with the Dusk Grid kit on theme roles.
// Every glyph and label is Gridline's own.
#include "app/GsfLive.h"
#include "../../core/Motion.h"  // K-475 A1
#include <algorithm>
#include "../../app/Keys.h"
#include "../../app/SilenceUi.h"
#include "../../app/UndoUi.h"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include "../../core/PluginBrand.h"
#include "../../core/I18n.h"
#include "../../app/Theme.h"
#include "../../app/Widgets.h"
#include "../../app/Windows.h"
#include "../../../third_party/imgui/imgui_internal.h"
#include "../../app/DuskFree.h"
#include "../../engine/Dsp.h"
#include "edison_dock.h"
#include "edison_style.h"
#include "../../app/UrlImportUi.h"
#include "edison_ui.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::edison {

namespace fs = std::filesystem;


namespace {
// K-253: Trim silence at the ends / Remove silence on the whole file, with the shared settings
// (engine/Silence.h; one undo step each, the selection and the cursor follow the trim).
void silenceEdit(App& a, Session& s, bool remove) {
  const silence::Options o = silenceui::options(a);
  if (remove) {
    runEdit(a, s, "Remove silence", [o](const Content& c) { return silence::removeSilence(c, o); });
    return;
  }
  const silence::Span k = silence::trimSpan(s.cur().a(), o);
  if (k.len() <= 0 || (k.a == 0 && k.b == s.cur().frames())) {
    a.notify(k.len() <= 0 ? "The audio is all silence" : "No silence at the ends");
    return;
  }
  runEdit(a, s, "Trim silence at the ends", [o](const Content& c) { return silence::trimEnds(c, o); }, EditMap::crop({k.a, k.b}));
}
}  // namespace

namespace {

using sty::Btn;
using dusk::Canvas;
namespace df = gl::duskfree;

// ------------------------------------------------------------------ the tool strip (19 tools, six groups)
struct ToolDef {
  const char* id;
  ui::Icon icon;
  const char* hint;
  int group;  // 0 edit, 1 mark, 2 file, 3 shape, 4 process, 5 out
};
const ToolDef kTools[] = {
    {"t_undo", ui::Icon::Undo, "Undo / right-click: redo (Ctrl+Z / Ctrl+Y)", 0},
    {"t_redo", ui::Icon::Redo, "Redo", 0},
    {"t_copy", ui::Icon::Clone, "Copy selection / right-click: paste", 0},
    {"t_loop", ui::Icon::EdisonLoopSet, "Set loop points from the selection / right-click: crossfade the loop seam", 1},
    {"t_marker", ui::Icon::Flag, "Add marker at the cursor, or a region from the selection (M) / right-click: remove the nearest marker", 1},
    {"t_trim", ui::Icon::Trim, "Trim silence at the ends / right-click: noise gate...", 1},
    {"t_slice", ui::Icon::SliceWave, "Detect beats and place slice markers / right-click: slicing options...", 1},
    {"t_save", ui::Icon::Save, "Save as WAV... / right-click: save as FLAC...", 2},
    {"t_fadein", ui::Icon::FadeIn, "Fade in the selection / right-click: declick in (5 ms)", 3},
    {"t_fadeout", ui::Icon::FadeOut, "Fade out the selection / right-click: declick out (5 ms)", 3},
    {"t_norm", ui::Icon::Normalize, "Normalize to 0 dB / right-click: normalize each region", 3},
    {"t_reverb", ui::Icon::ReverbTail, "Convolution reverb...", 4},
    {"t_blur", ui::Icon::Blur, "Blur...", 4},
    {"t_eq", ui::Icon::EqCurve, "Equalize (drawn curve)...", 4},
    {"t_env", ui::Icon::EnvelopePoints, "Amplitude envelope (drawn)...", 4},
    {"t_stretch", ui::Icon::Stretch, "Time stretch / pitch shift... / right-click: tune to note...", 4},
    {"t_denoise", ui::Icon::Denoise, "Clean up (denoise)... / right-click: take the noise profile from the selection", 4},
    {"t_send", ui::Icon::SendOut, "Send to the playlist as an audio clip / right-click: send to a new sampler channel", 5},
    {"t_drag", ui::Icon::GripDots,
     "Drag the audio out: onto a playlist track (an audio clip where you drop it), the channel rack or a sampler. "
     "With a selection, only the selection goes",
     5},
};
constexpr int kToolN = static_cast<int>(sizeof kTools / sizeof kTools[0]);
enum ToolIdx { TUndo, TRedo, TCopy, TLoop, TMarker, TTrim, TSlice, TSave, TFadeIn, TFadeOut, TNorm, TReverb, TBlur, TEq, TEnv, TStretch, TDenoise, TSend, TDrag };

bool toolLit(const Session& s, int i) {
  if (i == TLoop) return s.cur().hasLoop();
  if (i == TDenoise) return s.noise.valid();
  if (i == TDrag) return !s.dragOut.empty();
  return false;
}
bool toolEnabled(const Session& s, int i) {
  if (s.job.active()) return false;
  if (i == TUndo) return canUndo(s) || canRedo(s);
  if (i == TRedo) return canRedo(s);
  return s.frames() > 0;
}
// A tool's action: `left` a click, `r` a right click (the same actions the strip always had).
void toolDo(App& a, Session& s, int i, bool left, bool r) {
  const Range tr = target(s);
  const Curve fc = static_cast<Curve>(s.fadeCurve);
  switch (i) {
    case TUndo:
      if (left) undo(a, s);
      if (r) redo(a, s);
      break;
    case TRedo:
      if (left) redo(a, s);
      break;
    case TCopy:
      if (left) copyToClipboard(s.cur(), tr);
      if (r && clipboard().frames() > 0) {
        Audio clip = clipboard();
        Range sel = s.sel;
        int64_t at = s.cursor;
        runEdit(a, s, "Paste", [clip, sel, at](const Content& c) { return sel.empty() ? insertAudio(c, at, clip) : replaceRange(c, sel, clip); },
                EditMap::paste(sel.empty() ? Range{at, at} : sel, clipboardTrail()));
      }
      break;
    case TLoop:
      if (left) applyNow(a, s, s.sel.empty() ? "Clear loop" : "Set loop", setLoop(s.cur(), s.sel));
      if (r && s.cur().hasLoop()) {
        Range lp{s.cur().loopStart, s.cur().loopEnd};
        runEdit(a, s, "Crossfade loop", [lp](const Content& c) { return crossfadeLoop(c, lp, static_cast<int64_t>(c.rate() * 0.03)); });
      }
      break;
    case TMarker:
      if (left) addMarkerAtCursor(a, s);
      if (r && !s.cur().markers.empty()) {
        size_t best = 0;
        for (size_t k = 1; k < s.cur().markers.size(); ++k)
          if (std::llabs(s.cur().markers[k].pos - s.cursor) < std::llabs(s.cur().markers[best].pos - s.cursor)) best = k;
        applyNow(a, s, "Remove marker", removeMarker(s.cur(), best));
      }
      break;
    case TTrim:
      if (left) silenceEdit(a, s, false);
      if (r) openTool(s, Tool::Gate);
      break;
    case TSlice:
      if (left) detectSlices(a, s, 0.5);
      if (r) openTool(s, Tool::Slice);
      break;
    case TSave:
      if (left) saveAs(a, s, FileFormat::Wav);
      if (r) saveAs(a, s, FileFormat::Flac);
      break;
    case TFadeIn:
      if (left) runEdit(a, s, "Fade in", [tr, fc](const Content& c) { return fadeIn(c, tr, fc); });
      if (r)
        runEdit(a, s, "Declick in",
                [tr](const Content& c) { return fadeIn(c, {tr.a, std::min(tr.b, tr.a + static_cast<int64_t>(c.rate() * 0.005))}, Curve::SCurve); });
      break;
    case TFadeOut:
      if (left) runEdit(a, s, "Fade out", [tr, fc](const Content& c) { return fadeOut(c, tr, fc); });
      if (r)
        runEdit(a, s, "Declick out",
                [tr](const Content& c) { return fadeOut(c, {std::max(tr.a, tr.b - static_cast<int64_t>(c.rate() * 0.005)), tr.b}, Curve::SCurve); });
      break;
    case TNorm:
      if (left) runEdit(a, s, "Normalize", [tr](const Content& c) { return normalize(c, tr, 0); });
      if (r)
        runEdit(a, s, "Normalize regions", [](const Content& c) {
          Content n = c;
          for (const auto& g : c.regions) n = normalize(n, {g.start, g.end}, 0);
          return n;
        });
      break;
    case TReverb:
      if (left) openTool(s, Tool::Reverb);
      break;
    case TBlur:
      if (left) openTool(s, Tool::Blur);
      break;
    case TEq:
      if (left) openTool(s, Tool::Equalize);
      break;
    case TEnv:
      if (left) openTool(s, Tool::Envelope);
      break;
    case TStretch:
      if (left) openTool(s, Tool::Stretch);
      if (r) openTool(s, Tool::Tune);
      break;
    case TDenoise:
      if (left) openTool(s, Tool::Denoise);
      if (r) {
        s.noise = acquireNoise(s.cur().a(), target(s));
        say(s, s.noise.valid() ? "Noise profile taken from the selection" : "Select at least 50 ms of noise first");
      }
      break;
    case TSend:
      if (left) sendToPlaylist(a, s);
      if (r) sendToSampler(a, s, false);
      break;
    default: break;
  }
}

// Where each tool sits: from x0, wrapping a group that would cross x1 onto the next row (a group
// wider than a whole row wraps by button). Returns the rows; `lastEnd`: the right edge of the last row.
int placeTools(float x0, float x1, float y0, float w, float cg, float gg, float rowStep, ImVec2* at, float& lastEnd) {
  int rows = 1;
  float x = x0, y = y0;
  for (int i = 0; i < kToolN; ++i) {
    if (i > 0 && kTools[i].group != kTools[i - 1].group) {
      int n = 0;
      while (i + n < kToolN && kTools[i + n].group == kTools[i].group) ++n;
      const float gw = static_cast<float>(n) * w + static_cast<float>(n - 1) * cg;
      x += gg - cg;
      if (x + gw > x1 + 0.5f && gw <= x1 - x0) x = x0, y += rowStep, ++rows;
    }
    if (x > x0 && x + w > x1 + 0.5f) x = x0, y += rowStep, ++rows;
    at[i] = ImVec2(x, y);
    x += w + cg;
  }
  lastEnd = x - cg;
  return rows;
}

std::string fileName(App& a, const Session& s) {
  std::string name;
  if (s.slot) {
    name = s.committed.empty() || s.committed[0] == '\x01' ? std::string(i18n::tr("(empty)")) : fs::path(s.committed).stem().string();
    const size_t dash = name.rfind('-');
    if (dash != std::string::npos && name.size() - dash == 13) name.resize(dash);  // drop the version hash
  } else if (!s.file.empty()) {
    name = fs::path(s.file).filename().string();
  } else {
    name = a.doc.song().channel(s.channel) ? a.doc.song().channel(s.channel)->name : std::string("?");
  }
  return name;
}

std::string dbText(double v, const char* unit = "dB") {
  char t[32];
  if (v < -150) std::snprintf(t, sizeof t, "-inf");
  else std::snprintf(t, sizeof t, "%.1f %s", v, unit);
  return t;
}

struct LevelKV {
  const char* k;
  std::string v;
};
// The five read-outs: of the selection (or the whole file); while a take records, its peak.
void levelRows(Session& s, LevelKV (&kv)[5]) {
  kv[0] = {i18n::N_("Peak"), "-"};
  kv[1] = {i18n::N_("RMS"), "-"};
  kv[2] = {i18n::N_("Loudness"), "-"};
  kv[3] = {i18n::N_("True peak"), "-"};
  kv[4] = {i18n::N_("Pitch"), "-"};
  if (s.fit.active) {  // K-145: the take so far
    float lo = 0, hi = 0, l1 = 0, h1 = 0;
    const int top = s.live.levels() - 1;
    if (top >= 0 && s.live.buckets(top) > 0) {
      s.live.bucket(0, top, 0, lo, hi);
      s.live.bucket(1, top, 0, l1, h1);
    }
    const double pk = std::max(std::max(std::fabs(lo), std::fabs(hi)), std::max(std::fabs(l1), std::fabs(h1)));
    kv[0].v = pk > 0 ? dbText(dsp::gainToDb(pk)) : std::string("-inf");
    return;
  }
  if (s.frames() == 0) return;
  kv[0].v = dbText(s.levels.peakDb);
  kv[1].v = dbText(s.levels.rmsDb);
  kv[2].v = dbText(s.levels.lufs, "LUFS");
  kv[3].v = dbText(s.levels.truePeakDb);
  if (s.pitch.hz > 0 && s.pitch.confidence > 0.5)
    kv[4].v = noteName(s.pitch.note) + (s.pitch.cents >= 0 ? " +" : " ") + std::to_string(static_cast<int>(std::lround(s.pitch.cents))) + " c";
}

// Design metrics of the stage-and-inspector form (design px; the canvas scales them).
constexpr float kM = 12;          // outer margin
constexpr float kGap = 12;        // between the stage and the inspector, and between stacked blocks
constexpr float kTop = 10, kTopH = 28;
constexpr float kTrW = 30, kTrGap = 4, kMenuW = 56;
constexpr float kIn = 8;          // the stage card's inner margin
constexpr float kCtl = 26, kCg = 3, kGg = 10;  // stage controls: size, gap in a group, between groups
constexpr float kSegW = 148, kFieldGap = 6;
constexpr float kInspW = 240, kCardGap = 8, kPitch = 30, kFh = 24;
constexpr float kMinWave = 160;   // the lanes' least height in the stacked form
inline float cardH(int rows) { return 34 + static_cast<float>(rows) * kPitch; }

}  // namespace

// ------------------------------------------------------------------ the form
void drawForm(App& a, Session& s, float width, float maxHeight) { drawFormLayout(a, s, dock::floatingLayout(width, maxHeight)); }

// K-15: pinned into the main layout, laid out for the dock's space (edison_dock.h).
void drawFormDocked(App& a, Session& s, ImVec2 avail) { drawFormLayout(a, s, dock::layoutFor(avail.x, avail.y)); }

// c080 (option A, "stage and inspector"): one top row (transport, the nine menus, the name);
// the stage card (the tool strip with the view switch, the waveform, then snap, time, cursor,
// length and zoom); the inspector column (Record, Format, Levels, Playback). A narrow dock
// stacks the same blocks: the inspector's cards go under the stage.
void drawFormLayout(App& a, Session& s, const dock::Layout& Lo) {
  static const skin::Skin kSkinRaw = [] {
    skin::Skin k = skin::Skin::fl(col::Panel, col::WaveBg, col::BtnLo, col::Wave, col::Btn, col::Text);
    k.lcdBg = C(col::Lcd);
    k.lcdText = C(col::LcdText);
    k.select = C(col::SelEdge);
    k.textDim = C(col::TextDim);
    return k;
  }();
  const skin::Skin kSkin = gl::skin::themed(kSkinRaw);  // K-457: themed at use
  skin::Scope scope(kSkin);
  sty::Metrics M;
  M.s = Lo.scale;
  ImGui::PushID(static_cast<int>(s.key & 0x7FFFFFFF));

  // ---- the canvas: Lo.formW x (head + wave + pad) px, in design units of Lo.scale
  Canvas cv;
  cv.dl = ImGui::GetWindowDrawList();
  const ImVec2 cur = ImGui::GetCursorScreenPos();
  cv.o = ImVec2(std::round(cur.x), std::round(cur.y));
  cv.s = Lo.scale;
  cv.c = dusk::colors();
  const float Hpx = Lo.headH + Lo.waveH + Lo.pad;
  const float DW = Lo.formW / cv.s, DH = Hpx / cv.s;
  const bool stacked = Lo.compact;
  const float L = kM, R = DW - kM;

  const bool hasAudio = s.frames() > 0;
  const bool busy = s.job.active();
  auto note = [&](const char* g, const char* n, float x, float y, float w, float h) { sty::note(g, n, cv.p(x, y), cv.p(x + w, y + h)); };

  // ---- vertical plan
  const float iwStage = stacked ? R - L - 2 * kIn : R - kInspW - kGap - L - 2 * kIn;  // the stage's inner width
  ImVec2 toolAt[kToolN];
  float toolEnd = 0;
  const int toolRows = placeTools(0, iwStage, 0, kCtl, kCg, kGg, kCtl + kCg + 2, toolAt, toolEnd);
  // The view cluster (spectral brush, apply | Wave / Spectrum), and in the narrowest stage the zoom too.
  const bool zoomUp = iwStage < 520;
  const float zoomW = 4 * kCtl + 3 * kCg;
  const float viewW = 2 * kCtl + kCg + kGg + kSegW + (zoomUp ? kGg + zoomW : 0);
  const bool viewOwnRow = toolEnd + kGg + viewW > iwStage + 0.5f;
  const int headRows = toolRows + (viewOwnRow ? 1 : 0);
  const float headBlock = static_cast<float>(headRows) * kCtl + static_cast<float>(headRows - 1) * (kCg + 2);
  const bool barOneRow = iwStage >= 760;
  const float barBlock = barOneRow ? kCtl : 2 * kCtl + kFieldGap;
  const int perRow = stacked && (R - L) / 9.0f < 44.0f ? 5 : 9;
  const float menuRowsH = stacked ? (perRow == 9 ? kTopH : 2 * kTopH) : 0;
  const float stageY = stacked ? kTop + kTopH + 8 + menuRowsH + 8 : kTop + kTopH + 8;
  // K-545 (de "Follow song" / "Auto-scroll" cut): the Playback card's two switches share a row only when each name
  // fits beside its Off | On pair in half the card (onOffDraw's own rule: the pair may shrink to its compact width);
  // otherwise every control takes a full row (4 rows), so all the pairs end on the card's right edge (coordinator 12-18:
  // one column of pairs per card, not full-width rows above a half-width one).
  auto playRowsFor = [&](float w) -> int {
    const float hw = std::floor((w - 20 - kFieldGap) * 0.5f), pt = dusk::OnOffOpts{}.fontPt;
    ImGui::PushFont(nullptr, cv.font(pt));
    float nw = 0;
    for (const char* l : {i18n::N_("Follow song"), i18n::N_("Auto-scroll"), i18n::N_("Scrub")})
      nw = std::max(nw, ui::TextSizeExact(i18n::tr(l)).x / std::max(0.01f, cv.d(1.0f)));
    const float tw = std::max(ui::TextSizeExact(i18n::tr("Off")).x, ui::TextSizeExact(i18n::tr("On")).x) / std::max(0.01f, cv.d(1.0f));
    ImGui::PopFont();
    const float pair = std::min(dusk::onOffPairW(cv, pt), 2.0f * (tw + 10.0f) + 6.0f);
    return nw + 8.0f + pair <= hw ? 2 : 4;  // 4: Follow song, Auto-scroll, Scrub and Level each on a full row
  };
  const int playRows = playRowsFor(kInspW);
  // Inspector: roomy (Record 4 rows, Levels 5) when the column has the height, else tight (3 and 3).
  const float roomyH = cardH(4) + cardH(2) + cardH(5) + cardH(playRows) + 3 * kCardGap;
  const float tightH = cardH(3) + cardH(2) + cardH(3) + cardH(playRows) + 3 * kCardGap;
  const bool twoCol = stacked && R - L >= 600;
  float stageH, formH, inspY = stageY;
  bool roomy = true, recRoomy = true;
  if (!stacked) {
    // The spare height opens Levels to a row each first (60), then Record (30); the rest goes to Playback.
    const float spare = DH - 10 - stageY - tightH;
    roomy = spare >= cardH(5) - cardH(3);
    recRoomy = spare >= roomyH - tightH;
    stageH = std::max(DH - 10 - stageY, roomy ? (recRoomy ? roomyH : roomyH - kPitch) : tightH);
    formH = stageY + stageH + 10;
  } else {
    roomy = recRoomy = false;
    const float inspH = twoCol ? cardH(3) + kCardGap + cardH(2) : tightH;
    const float fixedStage = 2 * kIn + headBlock + 8 + 8 + barBlock;
    const float waveRoom = DH - 10 - stageY - kGap - inspH - fixedStage;
    stageH = fixedStage + std::max(kMinWave, waveRoom);
    inspY = stageY + stageH + kGap;
    formH = inspY + inspH + 10;
  }
  formH = std::max(formH, DH);

  // ---- the stage's background
  cv.dl->AddRectFilled(cv.p(0, 0), cv.p(DW, formH), cv.c.stageBg);

  // ---- top row: transport | menus | name (| editor size)
  {
    const bool playing = isPlaying(a, s), looping = loopOn(a, s);
    float x = L;
    auto tr = [&](const char* id, ui::Icon icon, bool lit, bool en, const char* hint, ImU32 litCol = 0) {
      const bool c = df::iconBtn(cv, id, x, kTop, kTrW, kTopH, icon, lit, en, hint, nullptr, litCol);
      note("top.transport", id + 3, x, kTop, kTrW, kTopH);
      x += kTrW + kTrGap;
      return c;
    };
    if (tr("tr_loop", ui::Icon::EdisonLoop, looping, true, "Loop playback (L)")) setLoop(a, s, !looping);
    if (tr("tr_play", playing ? ui::Icon::Pause : ui::Icon::Play, playing, hasAudio || playing, "Play / pause the selection or from the cursor (Space)"))
      playing ? stopPlay(a, s) : play(a, s);
    if (tr("tr_stop", ui::Icon::Stop, false, true, "Stop (cursor returns)")) stopPlay(a, s);
    if (tr("tr_rec", ui::Icon::Record, s.rec.armed() || s.rec.recording(), s.slot,
           s.slot ? "Record from the slot input (R)" : "Recording needs the editor in a mixer slot", cv.c.danger))
      toggleRecord(a, s);
    const float trEnd = x - kTrGap;
    sty::Metrics MM;
    MM.s = cv.s;
    float nameX = trEnd + 16;
    if (!stacked) {
      const float used = drawMenus(a, s, cv.p(trEnd + 16, kTop), cv.d(kMenuW), cv.d(kTopH), MM, 9, cv.c.text);
      nameX = trEnd + 16 + std::max(9 * kMenuW, used / cv.s) + 16;  // the name after the row, however wide its words
    } else {
      const float cw = std::floor((R - L) / static_cast<float>(perRow));
      drawMenus(a, s, cv.p(L, kTop + kTopH + 8), cv.d(cw), cv.d(kTopH), MM, perRow, cv.c.text);
      nameX = trEnd + kGap;
    }
    // The name (recording / armed / a tool's message take its place), then the editor size.
    std::string cap = i18n::tr("Name"), txt = fileName(a, s);
    ImU32 col = hasAudio ? cv.c.textHi : cv.c.textDim;
    if (s.slot && s.rec.recording()) {
      cap = i18n::tr("Recording");
      txt = timeText(a, s, s.rec.recordedFrames());
      col = cv.c.danger;
    } else if (s.slot && s.rec.armed()) {
      static const char* kWait[] = {"starting", "waiting for signal", "waiting for signal", "waiting for playback"};
      cap = i18n::tr("Armed");
      txt = i18n::tr(kWait[std::clamp(s.rec.config().mode, 0, 3)]);
      col = cv.c.danger;
    } else if (!s.status.empty() && ImGui::GetTime() < s.statusUntil) {
      cap.clear();
      txt = s.status;
      col = cv.c.hot;
    }
    const float scW = 78;
    const bool sizeField = !stacked && R - nameX >= 300;
    const float nameR = sizeField ? R - scW - kFieldGap : R;
    df::field(cv, nullptr, nameX, kTop, nameR - nameX, kTopH, cap.c_str(), txt.c_str(), col);
    note("top.name", "name", nameX, kTop, nameR - nameX, kTopH);
    if (sizeField) {  // K-421: the editor's size (also in View > Editor size)
      char scBuf[16];
      std::snprintf(scBuf, sizeof scBuf, "%.0f%%", static_cast<double>(uiScale(a) * 100.0f));
      if (df::field(cv, "##loupescale", R - scW, kTop, scW, kTopH, nullptr, scBuf, 0, true, true,
                    "Editor size / scale (remembered across sessions; window also resizes freely)"))
        ImGui::OpenPopup("##loupescalepop");
      note("top.size", "scale", R - scW, kTop, scW, kTopH);
      ImGui::SetNextWindowPos(cv.p(R - scW, kTop + kTopH + 2));
      if (ImGui::BeginPopup("##loupescalepop")) {
        const float cs = uiScale(a);
        for (float z : dock::kScaleSteps) {
          char zb[16];
          std::snprintf(zb, sizeof zb, "%.0f%%", static_cast<double>(z * 100.0f));
          if (ImGui::MenuItem(zb, nullptr, std::fabs(cs - z) < 0.01f)) setUiScale(a, z, true);
        }
        ImGui::Separator();
        if (ImGui::MenuItem(i18n::tr("Reset window size"))) resetWindowSize(a);
        ImGui::EndPopup();
      }
    }
  }

  // ---- the stage card
  const float sx = L, sw = iwStage + 2 * kIn, sy = stageY;
  dusk::card(cv, sx, sy, sw, stageH);
  const float ix = sx + kIn, iy = sy + kIn;
  {
    // The tool strip (wrapped by group), then the view cluster at the right of its last row.
    if (!ImGui::GetDragDropPayload()) s.dragOut.clear();
    for (int i = 0; i < kToolN; ++i) {
      const float tx = ix + toolAt[i].x, ty = iy + toolAt[i].y;
      bool r = false;
      const bool c = df::iconBtn(cv, kTools[i].id, tx, ty, kCtl, kCtl, kTools[i].icon, toolLit(s, i), toolEnabled(s, i), kTools[i].hint, &r, 0, 14.0f);
      gsf::live::autoItem(kTools[i].id);  // K-482 H1: tools/<tool> (aliases)
      note("stage.tools", kTools[i].id, tx, ty, kCtl, kCtl);
      if (i == TDrag) {  // K-17: the drag handle: the selection (or the whole edit) onto the playlist, the rack or a sampler
        if (ImGui::IsItemActivated()) s.dragOutUsed = false;
        if (ImGui::IsItemDeactivated() && !s.dragOutUsed && hasAudio)  // a click without a drag
          say(s, "Drag this handle onto the playlist, the channel rack or a sampler");
        devNoteRect("loupedrag");  // dev: an "sdlat" target
        if (hasAudio && !busy) dragOutSource(a, s);
        continue;
      }
      if (c || r) toolDo(a, s, i, c, r);
    }
    const float vy = iy + (viewOwnRow ? static_cast<float>(toolRows) * (kCtl + kCg + 2) : static_cast<float>(toolRows - 1) * (kCtl + kCg + 2));
    float vx = ix + iwStage - viewW;
    if (df::iconBtn(cv, "v_brush", vx, vy, kCtl, kCtl, ui::Icon::Paint, s.spectral && s.brushMode, s.spectral,
                    "Spectral brush: paint time / frequency areas, then apply a gain to them (B)", nullptr, 0, 13.0f))
      s.brushMode = !s.brushMode;
    gsf::live::autoItem("v_brush");  // K-482 H1: spectralBrush
    note("stage.view", "brush", vx, vy, kCtl, kCtl);
    if (df::iconBtn(cv, "v_apply", vx + kCtl + kCg, vy, kCtl, kCtl, ui::Icon::Check, false, s.spectral && !s.brush.empty(),
                    "Apply a gain to the painted areas...", nullptr, 0, 13.0f))
      openTool(s, Tool::Spectral);
    gsf::live::autoItem("v_apply");  // K-482 H1: applyBrush
    note("stage.view", "apply", vx + kCtl + kCg, vy, kCtl, kCtl);
    vx += 2 * kCtl + kCg + kGg;
    {
      const char* labels[] = {i18n::tr("Wave"), i18n::tr("Spectrum")};
      const char* hints[] = {"Waveform view (W)", "Spectrogram view (W)"};
      const int v = df::seg(cv, "##view", vx, vy, kSegW, kCtl, labels, 2, s.spectral ? 1 : 0, true, hints, 10.0f);
      if (v >= 0) s.spectral = v == 1;
      note("stage.view", "view", vx, vy, kSegW, kCtl);
      vx += kSegW + kGg;
    }
    // Zoom buttons: the stage's bottom row, or by the view switch in a narrow stage.
    auto zoom = [&](float zx, float zy) {
      const bool en = hasAudio && !s.fit.active;
      struct Z {
        const char* id;
        ui::Icon icon;
        const char* hint;
      };
      const Z z[4] = {{"z_out", ui::Icon::Minus, "Zoom out (-)"},
                      {"z_in", ui::Icon::Plus, "Zoom in (+)"},
                      {"z_sel", ui::Icon::Zoom, "Zoom to the selection"},
                      {"z_all", ui::Icon::StretchMode, "Show everything (0)"}};
      for (int k = 0; k < 4; ++k) {
        const float bx = zx + static_cast<float>(k) * (kCtl + kCg);
        if (df::iconBtn(cv, z[k].id, bx, zy, kCtl, kCtl, z[k].icon, false, en && (k != 2 || !s.sel.empty()), z[k].hint, nullptr, 0, 13.0f)) {
          if (k == 0) zoomBy(s, 2.0, s.viewStart + s.viewLen * 0.5);
          if (k == 1) zoomBy(s, 0.5, s.viewStart + s.viewLen * 0.5);
          if (k == 2) zoomTo(s, s.sel);
          if (k == 3) zoomAll(s);
        }
        gsf::live::autoItem(z[k].id);  // K-482 H1: zoomOut, zoomIn, zoomToSelection, zoomAll
        note("stage.zoom", z[k].id, bx, zy, kCtl, kCtl);
      }
    };
    if (zoomUp) zoom(vx, vy);

    // The waveform editor (ruler, lanes, overview) between the head and the bottom rows.
    const float wy = iy + headBlock + 8, by = sy + stageH - kIn - barBlock;
    const ImVec2 w0 = cv.p(ix, wy), w1 = cv.p(ix + iwStage, by - 8);
    drawWaveArea(a, s, ImVec2(std::round(w0.x), std::round(w0.y)), ImVec2(std::round(w1.x), std::round(w1.y)), M, false);

    // Bottom rows: snap, time | cursor, length | zoom (two rows in a narrower stage).
    static const char* kSnap[] = {"No snap", "Zero crossings", "Markers", "Beats"};
    const std::string posTxt = !hasAudio ? std::string("-") : s.sel.empty() ? timeText(a, s, s.cursor) : timeText(a, s, s.sel.a) + " - " + timeText(a, s, s.sel.b);
    const std::string lenTxt = !hasAudio ? std::string("-") : timeText(a, s, s.sel.empty() ? s.frames() : s.sel.len());
    float snapX = ix, snapW = 156, timeX = ix + 156 + kFieldGap, timeW = 112, posX, posW, lenX, lenW = 160, y2 = by;
    if (barOneRow) {
      const float zx = ix + iwStage - zoomW;
      zoom(zx, by);
      posX = timeX + timeW + kGg;
      lenX = zx - kGg - lenW;
      posW = lenX - kFieldGap - posX;
    } else {
      if (zoomUp) {
        snapW = timeW = std::floor((iwStage - kFieldGap) * 0.5f);
        timeX = ix + snapW + kFieldGap;
      } else {
        zoom(ix + iwStage - zoomW, by);
      }
      y2 = by + kCtl + kFieldGap;
      posX = ix;
      posW = lenW = std::floor((iwStage - kFieldGap) * 0.5f);
      lenX = ix + iwStage - lenW;
    }
    const bool snapfHit = df::field(cv, "##snapf", snapX, by, snapW, kCtl, i18n::tr("Snap"), i18n::tr(kSnap[std::clamp(s.snap, 0, 3)]), 0, true, true,  "Snap: off / zero crossings / markers / beats (Shift+Alt while dragging: no snap)"); gsf::live::item("snap"); if (snapfHit)
      ImGui::OpenPopup("##snap");
    note("stage.bar", "snap", snapX, by, snapW, kCtl);
    ImGui::SetNextWindowPos(cv.p(snapX, by + kCtl + 2));
    if (ImGui::BeginPopup("##snap")) {
      for (int k = 0; k < 4; ++k)
        if (ImGui::MenuItem(i18n::tr(kSnap[k]), nullptr, s.snap == k)) s.snap = k;
      ImGui::EndPopup();
    }
    const bool timefmtfHit = df::field(cv, "##timefmtf", timeX, by, timeW, kCtl, i18n::tr(C_("time format", "Time")), s.barsTime ? i18n::tr("Bar:beat") : i18n::tr("Min:sec"), 0, true, true,  "Time display: minutes and seconds, or bars and beats at the song tempo"); gsf::live::item("timeFormat"); if (timefmtfHit)
      ImGui::OpenPopup("##timefmt");
    note("stage.bar", "time", timeX, by, timeW, kCtl);
    ImGui::SetNextWindowPos(cv.p(timeX, by + kCtl + 2));
    if (ImGui::BeginPopup("##timefmt")) {
      if (ImGui::MenuItem(i18n::tr("Min:sec"), nullptr, !s.barsTime)) s.barsTime = false;
      if (ImGui::MenuItem(i18n::tr("Bar:beat"), nullptr, s.barsTime)) s.barsTime = true;
      ImGui::EndPopup();
    }
    df::field(cv, nullptr, posX, y2, posW, kCtl, s.sel.empty() ? i18n::tr("Cursor") : i18n::tr("Selection"), posTxt.c_str(), hasAudio ? cv.c.hot : cv.c.textFaint);
    note("stage.bar", "pos", posX, y2, posW, kCtl);
    df::field(cv, nullptr, lenX, y2, lenW, kCtl, s.sel.empty() ? i18n::tr("Length") : i18n::tr("Sel length"), lenTxt.c_str(), hasAudio ? cv.c.hot : cv.c.textFaint);
    note("stage.bar", "len", lenX, y2, lenW, kCtl);

    // Busy: a plate over the lanes with the edit's name and its running time.
    if (busy) {
      ImDrawList* dl = cv.dl;
      ImFont* fb = a.fontBold ? a.fontBold : ImGui::GetFont();
      auto P = [&M](float v) { return M.px(v); };
      char b[96];
      const float done = s.job.progress ? std::clamp(s.job.progress->done.load(), 0.0f, 1.0f) : -1.0f;  // an edit that tells how far it is
      if (done >= 0)
        std::snprintf(b, sizeof b, "%s...  %.0f%%  %.1f s", s.job.label.c_str(), static_cast<double>(done) * 100.0, ImGui::GetTime() - s.job.started);
      else
        std::snprintf(b, sizeof b, "%s...  %.1f s", s.job.label.c_str(), ImGui::GetTime() - s.job.started);
      const float fs = M.font(13);
      const ImVec2 ts = fb->CalcTextSizeA(fs, FLT_MAX, 0, b);
      // 0.7.8: the plate is as wide as the widest the text gets (100%, every digit an 8), so it
      // keeps its size while the percent and the time count up.
      char secs[32];
      std::snprintf(secs, sizeof secs, "%.1f", ImGui::GetTime() - s.job.started);
      for (char* ch = secs; *ch; ++ch)
        if (*ch >= '0' && *ch <= '9') *ch = '8';
      char wb[96];
      if (done >= 0) std::snprintf(wb, sizeof wb, "%s...  100%%  %s s", s.job.label.c_str(), secs);
      else std::snprintf(wb, sizeof wb, "%s...  %s s", s.job.label.c_str(), secs);
      const float wideW = std::max(ts.x, fb->CalcTextSizeA(fs, FLT_MAX, 0, wb).x);
      const ImVec2 c(std::round((w0.x + w1.x) * 0.5f), std::round(w0.y + (w1.y - w0.y) * 0.45f));
      const float pw = std::round(wideW * 0.5f + P(20)), ph = std::round(P(18));
      const ImVec2 q0(c.x - pw, c.y - ph), q1(c.x + pw, c.y + ph);
      dl->AddRectFilled(ImVec2(q0.x + 2, q0.y + 3), ImVec2(q1.x + 2, q1.y + 3), IM_COL32(0, 0, 0, 70), sty::kRadius + 1);
      skin::raisedFace(dl, q0, q1, C(col::Panel), sty::kRadius + 1);
      // indeterminate bar under the text
      const float bw = q1.x - q0.x - P(16), t = motion::sweep(ImGui::GetTime(), 0.8, 0.35f);  // K-475 A1
      const float bx0 = q0.x + P(8), bby = q1.y - P(6);
      dl->AddRectFilled(ImVec2(bx0, bby), ImVec2(bx0 + bw, bby + 2), C(col::BtnLo), 1);
      if (done >= 0)
        dl->AddRectFilled(ImVec2(bx0, bby), ImVec2(bx0 + bw * done, bby + 2), C(col::Lit), 1);
      else
        dl->AddRectFilled(ImVec2(bx0 + bw * std::max(0.f, t - 0.25f), bby), ImVec2(bx0 + bw * std::min(1.f, t + 0.05f), bby + 2), C(col::Lit), 1);
      // (from the left of where the widest text would start: the words stay put while the numbers count)
      sty::textAt(dl, fb, fs, std::round(c.x - wideW * 0.5f), c.y - P(2), C(col::Text), b, 0);
    }
  }

  // ---- the inspector: Record, Format, Levels, Playback (cards of 30 px rows, fields 24 high)
  {
    auto half = [](float w) { return std::floor((w - kFieldGap) * 0.5f); };
    auto slotCombo = [&](int k, float x, float y, float w, const char* lab) {
      if (s.slot) {
        dusk::comboField(a, s.target, cv, k, x, y, w, kFh, lab);
        return;
      }
      const PluginInfo* info = findPlugin(kType);
      const ParamDesc& d = info->params[static_cast<size_t>(k)];
      const int v = gl::clampSafe(static_cast<int>(d.def), 0, static_cast<int>(d.choices.size()) - 1);
      df::field(cv, nullptr, x, y, w, kFh, lab, d.choices[static_cast<size_t>(v)].c_str(), cv.c.textFaint);
    };
    auto slotToggle = [&](const char* id, int k, float x, float y, float w, const char* lab, const char* hint, ImU32 led = 0) {
      const bool on = param(a, s, k, 0) >= 0.5;
      const bool toggleHit = df::toggle(cv, id, x, y, w, kFh, lab, on, s.slot, hint, led);  // named inside (K-482 H1: name, Off, On)
      if (toggleHit && s.slot) setParam(a, s, k, on ? 0 : 1);
    };
    // Each card from (x, y), w wide; returns its height. `tight`: the shorter arrangement.
    // `meters`: the IN / OUT strip under the switches (a tall column shows them in a card of their own).
    auto recordCard = [&](float x, float y, float w, bool tight, float h = 0, bool meters = true) {
      const char* st = s.rec.recording() ? i18n::tr("recording") : s.rec.armed() ? i18n::tr("armed") : s.slot ? i18n::tr("ready") : i18n::tr("no slot");
      const float ch = std::max(h, cardH((tight ? 3 : 4) - (meters ? 0 : 1)));
      df::titledCard(cv, x, y, w, ch, i18n::tr("Record"), st);
      const float px = x + 10, pw = w - 20, hw = half(pw);
      float ry = y + 30;
      if (tight) {
        slotCombo(EdRecMode, px, ry, hw, i18n::tr(C_("begin", "Start")));
        slotCombo(EdRecMax, px + pw - hw, ry, hw, i18n::tr("Length"));
        ry += kPitch;
      } else {
        slotCombo(EdRecMode, px, ry, pw, i18n::tr(C_("begin", "Start")));
        ry += kPitch;
        slotCombo(EdRecMax, px, ry, pw, i18n::tr("Max length"));
        ry += kPitch;
      }
      note("insp.record", "mode", px, y + 30, tight ? hw : pw, kFh);
      slotToggle("##append", EdAppend, px, ry, hw, i18n::tr("Append"), "Append recordings after the existing audio (else a take replaces it)");
      slotToggle("##mute", EdMuteInput, px + pw - hw, ry, hw, i18n::tr("Mute input"), "Mute input (the slot outputs only the editor's playback)", cv.c.danger);
      note("insp.record", "append", px, ry, hw, kFh);
      note("insp.record", "mute", px + pw - hw, ry, hw, kFh);
      ry += kPitch;
      if (!meters) return ch;
      df::caps(cv, px, ry, "IN");
      df::hMeter(cv, px + 30, ry + 1, pw - 30, 8, s.inMeter);
      df::caps(cv, px, ry + 13, "OUT");
      df::hMeter(cv, px + 30, ry + 14, pw - 30, 8, s.outMeter);
      if (ImGui::IsMouseHoveringRect(cv.p(px, ry), cv.p(px + pw, ry + 22))) a.setHint(i18n::tr("Input and output level"));
      return ch;
    };
    auto formatCard = [&](float x, float y, float w, float h = 0) {
      const float ch = std::max(h, cardH(2));
      df::titledCard(cv, x, y, w, ch, i18n::tr("Format"), nullptr);
      const float px = x + 10, pw = w - 20, hw = half(pw), ry = y + 30;
      char b[48];
      std::snprintf(b, sizeof b, "%.0f Hz", s.rate());
      df::field(cv, nullptr, px, ry, hw, kFh, i18n::tr("Rate"), b);
      df::field(cv, "##bits", px + pw - hw, ry, hw, kFh, i18n::tr("Bits"), "32 float", 0, false, false, "Edits are kept as 32-bit float; exports are 24-bit");
      gsf::live::item("bitDepth");
      const bool mono = s.cur().a().channels == 1;
      const bool en = hasAudio && !busy;
      if (df::field(cv, "##chans", px, ry + kPitch, hw, kFh, i18n::tr("Channels"), mono ? i18n::tr("Mono") : i18n::tr("Stereo"), 0, en, false,
                    mono ? "Mono: click to make stereo" : "Stereo: click to mix to mono") &&
          en)
        runEdit(a, s, mono ? "To stereo" : "To mono", [mono](const Content& c) { return mono ? toStereo(c) : toMono(c); });
      note("insp.format", "chans", px, ry + kPitch, hw, kFh);
      std::snprintf(b, sizeof b, "%.0f BPM", a.doc.song().tempo);
      df::field(cv, nullptr, px + pw - hw, ry + kPitch, hw, kFh, i18n::tr("Tempo"), b);
      return ch;
    };
    auto levelsCard = [&](float x, float y, float w, bool tight, float h = 0) {
      updateLevels(s);
      LevelKV kv[5];
      levelRows(s, kv);
      const float ch = std::max(h, cardH(tight ? 3 : 5));
      df::titledCard(cv, x, y, w, ch, i18n::tr("Levels"), s.fit.active ? i18n::tr("take") : s.sel.empty() ? i18n::tr("whole file") : i18n::tr("selection"));
      const float px = x + 10, pw = w - 20, hw = half(pw), ry = y + 30;
      for (int k = 0; k < 5; ++k) {
        float fx = px, fy = ry + static_cast<float>(k) * kPitch, fw = pw;
        if (tight) {
          fy = ry + static_cast<float>(k / 2) * kPitch;
          fx = k == 4 || k % 2 == 0 ? px : px + pw - hw;
          fw = k == 4 ? pw : hw;
        }
        df::field(cv, nullptr, fx, fy, fw, kFh, i18n::tr(kv[k].k), kv[k].v.c_str());
      }
      if (ImGui::IsMouseHoveringRect(cv.p(x, y), cv.p(x + w, y + ch)))
        a.setHint(i18n::tr("Levels of the selection (or the whole file): peak, RMS, integrated loudness, true peak, detected pitch"));
      return ch;
    };
    auto playbackCard = [&](float x, float y, float w, float h = 0) {
      const int rows = playRowsFor(w);
      const float ch = std::max(h, cardH(rows));
      df::titledCard(cv, x, y, w, ch, i18n::tr("Playback"), nullptr);
      note("insp.card", "playback", x, y, w, ch);
      const float px = x + 10, pw = w - 20, hw = half(pw), ry0 = y + 30;
      const bool own = rows == 4;  // every control on a full row of its own (the names do not fit side by side)
      const float fw = own ? pw : hw, ax = own ? px : px + pw - hw, ay = own ? ry0 + kPitch : ry0;
      dusk::OnOffBlock column(px, fw, {"Follow song", "Scrub"});  // K-545: one pair width down the column
      if (own) column.add("Auto-scroll");
      const float sy = own ? ry0 + 2 * kPitch : ry0 + kPitch, lx = own ? px : px + pw - hw, ly = own ? ry0 + 3 * kPitch : sy;
      slotToggle("##follow", EdFollowHost, px, ry0, fw, i18n::tr("Follow song"), "Follow transport: playback starts and stops with the song");
      note("insp.playback", "follow", px, ry0, fw, kFh);
      if (df::toggle(cv, "##autoscroll", ax, ay, fw, kFh, i18n::tr("Auto-scroll"), autoScroll(a), true,
                     "Auto-scroll: the view follows the play position"))
        setAutoScroll(a, !autoScroll(a));
      note("insp.playback", "autoscroll", ax, ay, fw, kFh);
      const bool scrubHit = df::toggle(cv, "##scrub", px, sy, fw, kFh, i18n::tr("Scrub"), s.scrubMode, true, "Scrub: drag in the waveform to hear it at the speed you move (or hold Alt, or drag along the ruler). " "The play position stays where you let go"); gsf::live::item("scrub"); if (scrubHit)
        s.scrubMode = !s.scrubMode;
      note("insp.playback", "scrub", px, sy, fw, kFh);
      if (s.slot)
        df::paramBar(a, s.target, cv, EdOutGain, lx, ly, fw, kFh, i18n::tr("Level"));
      else
        df::field(cv, nullptr, lx, ly, fw, kFh, i18n::tr("Level"), "0.0 dB", cv.c.textFaint);
      note("insp.playback", "level", lx, ly, fw, kFh);
      return ch;
    };
    if (!stacked) {
      const float qx = R - kInspW;
      float y = inspY;
      // A tall column: the input and output meters get a card of their own that takes the height
      // left (no empty card bottom); otherwise the last card meets the stage's bottom edge.
      const float natural = cardH(recRoomy ? 4 : 3) + cardH(2) + cardH(roomy ? 5 : 3) + cardH(playRows) + 3 * kCardGap;
      const float left = sy + stageH - inspY - natural + kPitch;  // (+ the Record card's meter row)
      const bool meterCard = left >= kCardGap + 34 + 3 * kPitch;
      y += recordCard(qx, y, kInspW, !recRoomy, 0, !meterCard) + kCardGap;
      y += formatCard(qx, y, kInspW) + kCardGap;
      y += levelsCard(qx, y, kInspW, !roomy) + kCardGap;
      if (!meterCard) {
        // the last card meets the stage's bottom edge when the rest is under half a row; a larger rest (four full
        // Playback rows in a long language) stays at the column's end, the card sized to its rows (no empty band)
        const float rest = sy + stageH - y;
        playbackCard(qx, y, kInspW, rest - cardH(playRows) < kPitch * 0.5f ? rest : 0.0f);
      } else {
        y += playbackCard(qx, y, kInspW) + kCardGap;
        const float mh = sy + stageH - y;
        df::titledCard(cv, qx, y, kInspW, mh, i18n::tr("Meters"), i18n::tr("in / out"));
        const float px = qx + 10, pw = kInspW - 20, top = y + 30, bot = y + mh - 10 - 16, bw = std::floor((pw - kFieldGap) * 0.5f);
        const float idb = s.inMeter > 1e-6f ? 20.f * std::log10(s.inMeter) : -90.f, odb = s.outMeter > 1e-6f ? 20.f * std::log10(s.outMeter) : -90.f;
        dusk::meterBar(cv, px, top, bw, bot - top, idb);
        dusk::meterBar(cv, px + pw - bw, top, bw, bot - top, odb);
        df::label(cv, px, bot + 2, bw, 14, "IN", cv.c.textFaint, 9.0f, 1, app().fontMonoBold);
        df::label(cv, px + pw - bw, bot + 2, bw, 14, "OUT", cv.c.textFaint, 9.0f, 1, app().fontMonoBold);
        note("insp.meters", "meters", px, top, pw, bot - top);
        if (ImGui::IsMouseHoveringRect(cv.p(px, top), cv.p(px + pw, bot))) a.setHint(i18n::tr("Input and output level"));
      }
    } else if (twoCol) {
      const float cw = std::floor((R - L - kGap) * 0.5f), x2 = R - cw;
      float y = inspY;
      recordCard(L, y, cw, true);
      levelsCard(x2, y, cw, true);
      y += cardH(3) + kCardGap;
      formatCard(L, y, cw);
      playbackCard(x2, y, cw);
    } else {
      float y = inspY;
      y += recordCard(L, y, R - L, true) + kCardGap;
      y += formatCard(L, y, R - L) + kCardGap;
      y += levelsCard(L, y, R - L, true) + kCardGap;
      playbackCard(L, y, R - L);
    }
  }

  drawToolDialogs(a, s);
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) handleKeys(a, s);
  // The form's room (taller than the space given only when the inspector or the stacked blocks need it).
  ImGui::SetCursorScreenPos(cv.o);
  ImGui::Dummy(ImVec2(Lo.formW, std::max(Hpx, std::round(formH * cv.s))));
  sty::frameEnd();
  // While the audio is dragged out of a floating Loupe, the window turns see-through and lets
  // the pointer through: the playlist, the channel rack or a sampler under it takes the drop
  // (Loupe's window covers most of them otherwise, and a drop on its own waveform did nothing).
  if (!s.dragOut.empty() && ImGui::GetDragDropPayload() && !inPanel(s)) {
    ImGuiWindow* w = ImGui::GetCurrentWindow()->RootWindow;
    w->Flags |= ImGuiWindowFlags_NoMouseInputs;  // the next frame's hovering skips it
    for (ImDrawVert& v : w->DrawList->VtxBuffer) {
      const ImU32 al = (v.col >> IM_COL32_A_SHIFT) & 0xFF;
      v.col = (v.col & ~IM_COL32_A_MASK) | (static_cast<ImU32>(al * 0.14f) << IM_COL32_A_SHIFT);
    }
  }
  ImGui::PopID();
}

// ------------------------------------------------------------------ menus (reference: options menu groups)
// K-544 / Q-16 (B1): each word's cell is its width plus one even share of the row's room (at least one em), as the
// Slicer's menu row (K-491): fixed 56 px cells let longer translations ("Werkzeuge", "Sélectionner") run into the next
// word. Returns the widest row's width (screen px), so what follows the row moves with it.
float drawMenus(App& a, Session& s, ImVec2 tl, float cellW, float h, const sty::Metrics& M, int perRow, ImU32 textCol) {
  static const char* kMenus[] = {i18n::N_("File"), i18n::N_("Format"), i18n::N_("Edit"), i18n::N_("Tools"), i18n::N_("Regions"),
                                 i18n::N_("View"), i18n::N_("Snap"), i18n::N_("Select"), i18n::N_("Zoom")};
  ImFont* fr = a.fontRegular ? a.fontRegular : ImGui::GetFont();
  const bool busy = s.job.active();
  const bool has = s.frames() > 0;
  perRow = std::max(1, perRow);
  float cx[9], cw[9], widest = 0;
  {
    const float fs = M.font(sty::kFontMenu);
    float tw[9];
    for (int i = 0; i < 9; ++i) tw[i] = fr->CalcTextSizeA(fs, 1e9f, 0, i18n::tr(kMenus[i])).x;
    for (int r0 = 0; r0 < 9; r0 += perRow) {
      const int n = std::min(perRow, 9 - r0);
      float sum = 0;
      for (int i = r0; i < r0 + n; ++i) sum += tw[i];
      const float share = std::max(fs, (cellW * static_cast<float>(perRow) - sum) / static_cast<float>(n));  // >= one em
      float x = tl.x;
      for (int i = r0; i < r0 + n; ++i) cx[i] = x, cw[i] = std::floor(tw[i] + share), x += cw[i];
      widest = std::max(widest, x - tl.x);
    }
  }
  for (int i = 0; i < 9; ++i) {
    const ImVec2 p0(cx[i], tl.y + static_cast<float>(i / perRow) * h), p1(p0.x + cw[i], p0.y + h);
    char id[16], pid[24];
    std::snprintf(id, sizeof id, "##menu%d", i);
    std::snprintf(pid, sizeof pid, "edmenu%d", i);
    Btn b;
    b.flat = true;
    b.lit = ImGui::IsPopupOpen(pid);
    b.text = textCol;
    const bool menuHit = sty::textButton(id, p0, p1, i18n::tr(kMenus[i]), fr, M.font(sty::kFontMenu), b); gsf::live::item(("menus/menu[#menu:" + std::to_string(i + 1) + "]").c_str()); if (menuHit || (s.devMenu == i && ImGui::GetFrameCount() > 20)) {
      ImGui::OpenPopup(pid);
      s.devMenu = -1;
    }
    sty::note("row2.menus", kMenus[i], p0, p1);
    ImGui::SetNextWindowPos(ImVec2(p0.x, p1.y + 2));
    if (!ImGui::BeginPopup(pid)) continue;
    const Range tr = target(s);
    switch (i) {
      case 0:  // File
        if (ImGui::MenuItem(i18n::tr("Load audio file..."), nullptr, false, !busy)) openFile(a, s);
        if (ImGui::MenuItem(i18n::tr("Import from URL..."), nullptr, false, !busy)) {
          // by its key: the window may close while the link is read and imported
          const uint64_t key = s.key;
          urlimportui::openFor(a, urlimportui::Target{"Loupe", [key](App& app, const std::string& path, const std::string&) {
            loadIntoSession(app, key, path);
          }, false});
        }
        ImGui::Separator();
        if (ImGui::MenuItem(i18n::tr("Save as WAV..."), nullptr, false, has)) saveAs(a, s, FileFormat::Wav);
        if (ImGui::MenuItem(i18n::tr("Save as FLAC..."), nullptr, false, has)) saveAs(a, s, FileFormat::Flac);
        if (ImGui::MenuItem(i18n::tr("Export selection..."), nullptr, false, has)) exportSelection(a, s);
        ImGui::Separator();
        if (ImGui::MenuItem(i18n::tr("Send to playlist as audio clip"), nullptr, false, has && !busy)) sendToPlaylist(a, s);
        if (ImGui::MenuItem(i18n::tr("Send to new sampler channel"), nullptr, false, has && !busy)) sendToSampler(a, s, false);
        if (ImGui::MenuItem(i18n::tr("Send to new slicer channel (markers = slices)"), nullptr, false, has && !busy)) sendToSampler(a, s, true);
        ImGui::Separator();
        if (ImGui::MenuItem(i18n::tr("Split stems..."), nullptr, false, has && !busy)) splitStems(a, s);  // J-191
        break;
      case 1:  // Format
        if (ImGui::MenuItem(i18n::tr("Mix to mono"), nullptr, s.cur().a().channels == 1, has && !busy)) runEdit(a, s, "To mono", [](const Content& c) { return toMono(c); });
        if (ImGui::MenuItem(i18n::tr("Make stereo"), nullptr, false, has && !busy && s.cur().a().channels == 1))
          runEdit(a, s, "To stereo", [](const Content& c) { return toStereo(c); });
        if (ImGui::MenuItem(i18n::tr("Swap channels"), nullptr, false, has && !busy)) runEdit(a, s, "Swap channels", [](const Content& c) { return swapChannels(c); });
        if (ImGui::BeginMenu(i18n::tr("Sample rate"), has && !busy)) {
          for (int rate : {22050, 32000, 44100, 48000, 88200, 96000}) {
            char b[32];
            std::snprintf(b, sizeof b, "%d Hz", rate);
            if (ImGui::MenuItem(b, nullptr, std::lround(s.rate()) == rate)) {
              s.rsRate = rate;
              openTool(s, Tool::Resample);
            }
          }
          ImGui::EndMenu();
        }
        break;
      case 2:  // Edit
        if (ImGui::MenuItem(i18n::tr("Undo"), keys::label("edit.undo"), false, canUndo(s) && !busy)) undo(a, s);
        if (ImGui::MenuItem(i18n::tr("Redo"), keys::label("edit.redo"), false, canRedo(s) && !busy)) redo(a, s);
        if (ImGui::BeginMenu(i18n::tr("History"), s.hist.canUndo())) {
          auto l = s.hist.labels();
          for (size_t k = l.size(); k-- > 0;) ImGui::MenuItem(l[k].c_str(), nullptr, false, false);
          ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem(i18n::tr(C_("clipboard", "Cut")), "Ctrl+X", false, has && !s.sel.empty() && !busy)) {
          copyToClipboard(s.cur(), s.sel);
          Range r = s.sel;
          runEdit(a, s, "Cut", [r](const Content& c) { return deleteRange(c, r); }, EditMap::replace(r));
        }
        if (ImGui::MenuItem(i18n::tr("Copy"), "Ctrl+C", false, has)) copyToClipboard(s.cur(), tr);
        if (ImGui::MenuItem(i18n::tr("Paste"), "Ctrl+V", false, clipboard().frames() > 0 && !busy)) {
          Audio clip = clipboard();
          Range sel = s.sel;
          int64_t at = s.cursor;
          runEdit(a, s, "Paste", [clip, sel, at](const Content& c) { return sel.empty() ? insertAudio(c, at, clip) : replaceRange(c, sel, clip); },
                EditMap::paste(sel.empty() ? Range{at, at} : sel, clipboardTrail()));
        }
        if (ImGui::MenuItem(i18n::tr("Delete"), "Del", false, has && !s.sel.empty() && !busy)) {
          Range r = s.sel;
          runEdit(a, s, "Delete", [r](const Content& c) { return deleteRange(c, r); }, EditMap::replace(r));
        }
        if (ImGui::MenuItem(i18n::tr("Silence selection"), nullptr, false, has && !s.sel.empty() && !busy)) {
          Range r = s.sel;
          runEdit(a, s, "Silence", [r](const Content& c) { return silenceRange(c, r); }, EditMap::insertSilence(r));
        }
        if (ImGui::MenuItem(i18n::tr("Insert silence..."), nullptr, false, !busy)) openTool(s, Tool::Silence);
        ImGui::Separator();
        if (ImGui::MenuItem(i18n::tr("Trim to selection"), "Ctrl+T", false, has && !s.sel.empty() && !busy)) {
          Range r = s.sel;
          runEdit(a, s, "Trim to selection", [r](const Content& c) { return cropTo(c, r); }, EditMap::crop(r));
        }
        // K-253: the two silence tools side by side (the playlist's and the instruments' engine and settings).
        if (ImGui::MenuItem(i18n::tr("Trim silence at the ends"), nullptr, false, has && !busy)) silenceEdit(a, s, false);
        if (ImGui::MenuItem(i18n::tr("Remove silence"), nullptr, false, has && !busy)) silenceEdit(a, s, true);
        if (ImGui::BeginMenu(i18n::tr("Silence settings"), !busy)) {
          silenceui::settingsRows(a, false);
          ImGui::EndMenu();
        }
        break;
      case 3:  // Tools
        if (ImGui::BeginMenu(i18n::tr("Scripts"), !busy)) {  // J-57: Lua audio scripts (SC-05)
          audioScriptMenuItems(a, s);
          ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::BeginMenu(i18n::tr("Amplitude"), has && !busy)) {
          if (ImGui::MenuItem(i18n::tr("Normalize..."))) openTool(s, Tool::Normalize);
          if (ImGui::MenuItem(i18n::tr("Amplify..."))) openTool(s, Tool::Amplify);
          if (ImGui::MenuItem(i18n::tr("Fade in"))) runEdit(a, s, "Fade in", [tr, k = static_cast<Curve>(s.fadeCurve)](const Content& c) { return fadeIn(c, tr, k); });
          if (ImGui::MenuItem(i18n::tr("Fade out"))) runEdit(a, s, "Fade out", [tr, k = static_cast<Curve>(s.fadeCurve)](const Content& c) { return fadeOut(c, tr, k); });
          if (ImGui::BeginMenu(i18n::tr("Fade curve"))) {
            for (int k = 0; k < static_cast<int>(Curve::Count); ++k)
              if (ImGui::MenuItem(i18n::tr(curveName(static_cast<Curve>(k))), nullptr, s.fadeCurve == k)) s.fadeCurve = k;
            ImGui::EndMenu();
          }
          if (ImGui::MenuItem(i18n::tr("Amplitude envelope..."))) openTool(s, Tool::Envelope);
          ImGui::Separator();
          if (ImGui::MenuItem(i18n::tr("Reverse"))) runEdit(a, s, "Reverse", [tr](const Content& c) { return reverse(c, tr); }, EditMap::reverse(tr));
          if (ImGui::MenuItem(i18n::tr("Invert polarity"))) runEdit(a, s, "Invert", [tr](const Content& c) { return invert(c, tr); });
          if (ImGui::MenuItem(i18n::tr("Remove DC offset"))) runEdit(a, s, "Remove DC", [tr](const Content& c) { return removeDc(c, tr); });
          if (ImGui::MenuItem(i18n::tr("Noise gate..."))) openTool(s, Tool::Gate);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(i18n::tr("Repair"), has && !busy)) {
          if (ImGui::MenuItem(i18n::tr("Take noise profile from selection"), nullptr, s.noise.valid())) {
            s.noise = acquireNoise(s.cur().a(), tr);
            say(s, s.noise.valid() ? "Noise profile taken" : "Select at least 50 ms of noise first");
          }
          if (ImGui::MenuItem(i18n::tr("Clean up (denoise)..."))) openTool(s, Tool::Denoise);
          if (ImGui::MenuItem(i18n::tr("Declick..."))) openTool(s, Tool::Declick);
          if (ImGui::MenuItem(i18n::tr("Declip..."))) openTool(s, Tool::Declip);
          if (ImGui::MenuItem(i18n::tr("Deverb (reduce room reverb)..."))) openTool(s, Tool::Deverb);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(i18n::tr("Time and pitch"), has && !busy)) {
          if (ImGui::MenuItem(i18n::tr("Time stretch / pitch shift..."))) openTool(s, Tool::Stretch);
          if (ImGui::MenuItem(i18n::tr("Tune to note..."))) openTool(s, Tool::Tune);
          if (ImGui::MenuItem(i18n::tr("Resample..."))) openTool(s, Tool::Resample);
          if (ImGui::MenuItem(i18n::tr("Drum loop stretch..."))) openTool(s, Tool::DrumStretch);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(i18n::tr("Effects"), has && !busy)) {
          if (ImGui::MenuItem(i18n::tr("Equalize..."))) openTool(s, Tool::Equalize);
          if (ImGui::MenuItem(i18n::tr("Convolution reverb..."))) openTool(s, Tool::Reverb);
          if (ImGui::MenuItem(i18n::tr("Blur..."))) openTool(s, Tool::Blur);
          if (ImGui::MenuItem(i18n::tr("Apply spectral brush..."), nullptr, false, !s.brush.empty())) openTool(s, Tool::Spectral);
          ImGui::EndMenu();
        }
        break;
      case 4:  // Regions
        if (ImGui::MenuItem(i18n::tr("Add marker / region"), "M", false, has)) addMarkerAtCursor(a, s);
        if (ImGui::MenuItem(i18n::tr("Set loop from selection"), nullptr, false, has && !s.sel.empty())) applyNow(a, s, "Set loop", setLoop(s.cur(), s.sel));
        if (ImGui::MenuItem(i18n::tr("Clear loop points"), nullptr, false, s.cur().hasLoop())) applyNow(a, s, "Clear loop", setLoop(s.cur(), {}));
        ImGui::Separator();
        if (ImGui::MenuItem(i18n::tr("Detect beats (slice markers)..."), nullptr, false, has && !busy)) openTool(s, Tool::Slice);
        if (ImGui::MenuItem(i18n::tr("Snap markers to zero crossings"), nullptr, false, !s.cur().markers.empty() && !busy))
          applyNow(a, s, "Snap markers", snapMarkersToZero(s.cur(), static_cast<int64_t>(s.rate() * 0.01)));
        if (ImGui::MenuItem(i18n::tr("Remove all markers"), nullptr, false, !s.cur().markers.empty())) applyNow(a, s, "Remove markers", clearMarkers(s.cur()));
        if (!s.cur().markers.empty() || !s.cur().regions.empty()) {
          ImGui::Separator();
          for (size_t k = 0; k < s.cur().markers.size() && k < 40; ++k) {
            const auto& m = s.cur().markers[k];
            std::string l = m.name + "  " + timeText(a, s, m.pos) + "##m" + std::to_string(k);
            if (ImGui::MenuItem(l.c_str())) s.cursor = m.pos, s.sel = {};
          }
          for (size_t k = 0; k < s.cur().regions.size() && k < 40; ++k) {
            const auto& g = s.cur().regions[k];
            std::string l = "[" + g.name + "]  " + timeText(a, s, g.start) + "##r" + std::to_string(k);
            if (ImGui::MenuItem(l.c_str())) s.sel = {g.start, g.end};
          }
        }
        break;
      case 5:  // View
        if (ImGui::MenuItem(i18n::tr("Waveform"), keys::label("wave.spectrum"), !s.spectral)) s.spectral = false;
        if (ImGui::MenuItem(i18n::tr("Spectrogram"), keys::label("wave.spectrum"), s.spectral)) s.spectral = true;
        if (ImGui::MenuItem(i18n::tr("Spectral brush"), "B", s.brushMode, s.spectral)) s.brushMode = !s.brushMode;
        if (ImGui::BeginMenu(i18n::tr("Spectrogram range"))) {
          for (int db : {60, 80, 100, 120}) {
            char l[32];
            std::snprintf(l, sizeof l, i18n::tr("%d dB"), db);
            if (ImGui::MenuItem(l, nullptr, specRange(a) == db)) setSpecRange(a, db);
          }
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(i18n::tr("Spectrogram resolution"))) {
          static const char* kRes[] = {i18n::N_("Sharper in time"), i18n::N_("Balanced"), i18n::N_("Sharper in frequency")};
          for (int r = 0; r < 3; ++r)
            if (ImGui::MenuItem(i18n::tr(kRes[r]), nullptr, specResolution(a) == r)) setSpecResolution(a, r);
          ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem(i18n::tr("Time as min:sec"), nullptr, !s.barsTime)) s.barsTime = false;
        if (ImGui::MenuItem(i18n::tr("Time as bar:beat (song tempo)"), nullptr, s.barsTime)) s.barsTime = true;
        if (ImGui::MenuItem(i18n::tr("Auto-scroll"), nullptr, autoScroll(a))) setAutoScroll(a, !autoScroll(a));
        ImGui::Separator();
        drawSizeMenu(a);       // K-421: Loupe editor size / scale (remembered across sessions)
        dockMenuItems(a, s);  // K-15: pin into the main layout / back into a window of its own
        break;
      case 6:  // Snap
        if (ImGui::MenuItem(i18n::tr("No snap"), nullptr, s.snap == 0)) s.snap = 0;
        if (ImGui::MenuItem(i18n::tr("Zero crossings"), nullptr, s.snap == 1)) s.snap = 1;
        if (ImGui::MenuItem(i18n::tr("Markers"), nullptr, s.snap == 2)) s.snap = 2;
        if (ImGui::MenuItem(i18n::tr("Beats (song tempo)"), nullptr, s.snap == 3)) s.snap = 3;
        break;
      case 7:  // Select
        if (ImGui::MenuItem(i18n::tr("All"), "Ctrl+A", false, has)) s.sel = {0, s.frames()};
        if (ImGui::MenuItem(i18n::tr("None"), nullptr, false, !s.sel.empty())) s.sel = {};
        if (ImGui::MenuItem(i18n::tr("Between markers around the cursor"), nullptr, false, has)) {
          int64_t lo = 0, hi = s.frames();
          for (const auto& m : s.cur().markers) {
            if (m.pos <= s.cursor) lo = std::max(lo, m.pos);
            if (m.pos > s.cursor) hi = std::min(hi, m.pos);
          }
          s.sel = {lo, hi};
        }
        if (ImGui::MenuItem(i18n::tr("Loop"), nullptr, false, s.cur().hasLoop())) s.sel = {s.cur().loopStart, s.cur().loopEnd};
        break;
      case 8:  // Zoom
        if (ImGui::MenuItem(i18n::tr("Zoom in"), "+")) zoomBy(s, 0.5, s.viewStart + s.viewLen * 0.5);
        if (ImGui::MenuItem(i18n::tr("Zoom out"), "-")) zoomBy(s, 2.0, s.viewStart + s.viewLen * 0.5);
        if (ImGui::MenuItem(i18n::tr("Zoom to selection"), nullptr, false, !s.sel.empty())) zoomTo(s, s.sel);
        if (ImGui::MenuItem(i18n::tr("Show all"), "0")) zoomAll(s);
        break;
      default: break;
    }
    ImGui::EndPopup();
  }
  return widest;
}

// ------------------------------------------------------------------ keys
void handleKeys(App& a, Session& s) {
  ImGuiIO& io = ImGui::GetIO();
  if (io.WantTextInput || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) return;
  // Ctrl+Alt chords are the app's (the Tracker's screen keys: Ctrl+Alt+X back to the main screen,
  // K-106 R5-02); the editor has none, so it leaves them unclaimed.
  if ((io.KeyCtrl || io.KeySuper) && io.KeyAlt) return;
  const bool ctrl = io.KeyCtrl || io.KeySuper;
  auto key = [](ImGuiKey k) {
    if (!ImGui::IsKeyPressed(k, false)) return false;
    ImGui::SetKeyOwner(k, ImGuiKeyOwner_Any, ImGuiInputFlags_LockThisFrame);  // the editor consumes it
    return true;
  };
  const bool busy = s.job.active();
  if (key(ImGuiKey_Space)) isPlaying(a, s) ? stopPlay(a, s) : play(a, s);
  // K-141: the Undo / Redo shortcuts (as bound) move this editor's own history while it has a
  // step to move; with none, they reach the project's history.
  if (canUndo(s) && undoui::editorPressed(-1)) undo(a, s);
  if (canRedo(s) && undoui::editorPressed(1)) redo(a, s);
  if (ctrl && key(ImGuiKey_A)) s.sel = {0, s.frames()};
  if (ctrl && key(ImGuiKey_C)) copyToClipboard(s.cur(), target(s));
  if (!busy && ctrl && key(ImGuiKey_X) && !s.sel.empty()) {
    copyToClipboard(s.cur(), s.sel);
    Range r = s.sel;
    runEdit(a, s, "Cut", [r](const Content& c) { return deleteRange(c, r); }, EditMap::replace(r));
  }
  if (!busy && ctrl && key(ImGuiKey_V) && clipboard().frames() > 0) {
    Audio clip = clipboard();
    Range sel = s.sel;
    int64_t at = s.cursor;
    runEdit(a, s, "Paste", [clip, sel, at](const Content& c) { return sel.empty() ? insertAudio(c, at, clip) : replaceRange(c, sel, clip); },
                EditMap::paste(sel.empty() ? Range{at, at} : sel, clipboardTrail()));
  }
  if (!busy && ctrl && key(ImGuiKey_T) && !s.sel.empty()) {
    Range r = s.sel;
    runEdit(a, s, "Trim to selection", [r](const Content& c) { return cropTo(c, r); }, EditMap::crop(r));
  }
  if (!busy && (key(ImGuiKey_Delete) || key(ImGuiKey_Backspace)) && !s.sel.empty()) {
    Range r = s.sel;
    runEdit(a, s, "Delete", [r](const Content& c) { return deleteRange(c, r); }, EditMap::replace(r));
  }
  if (!ctrl && key(ImGuiKey_M) && s.frames() > 0) addMarkerAtCursor(a, s);
  if (!ctrl && key(ImGuiKey_L)) setLoop(a, s, !loopOn(a, s));
  if (!ctrl && key(ImGuiKey_R)) toggleRecord(a, s);
  if (keys::pressed("wave.spectrum")) s.spectral = !s.spectral;  // K-248: Shift+W (plain W is warp mode, as in every waveform view)
  if (keys::pressed("wave.warpMode")) s.warpOn = !s.warpOn;  // K-248: W in Studio, Alt+W in the other layouts
  if (!ctrl && key(ImGuiKey_B) && s.spectral) s.brushMode = !s.brushMode;
  if (key(ImGuiKey_Equal) || key(ImGuiKey_KeypadAdd)) zoomBy(s, 0.5, s.viewStart + s.viewLen * 0.5);
  if (key(ImGuiKey_Minus) || key(ImGuiKey_KeypadSubtract)) zoomBy(s, 2.0, s.viewStart + s.viewLen * 0.5);
  if (key(ImGuiKey_0) || key(ImGuiKey_Keypad0)) zoomAll(s);
  if (key(ImGuiKey_Home)) s.cursor = 0, s.viewStart = 0;
  if (key(ImGuiKey_End)) s.cursor = s.frames();
  if ((!s.sel.empty() || !s.brush.empty()) && key(ImGuiKey_Escape)) {  // K-124: with nothing to clear, Esc goes on to the playlist
    s.sel = {}, s.brush.clear();
    ::gl::keys::claimEscape();
  }
}

}  // namespace gl::packs::edison
