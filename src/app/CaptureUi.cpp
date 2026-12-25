// Gridline — K-479: Capture what I just played, in the app (see CaptureUi.h).
#include "CaptureUi.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <future>
#include "../core/I18n.h"
#include "../core/Mcp.h"
#include "../core/PlayedLog.h"
#include "../core/TrackerGrid.h"
#include "App.h"
#include "Keys.h"
#include "Widgets.h"
#include "../../third_party/imgui/imgui.h"
#include "LayoutPresets.h"
#include "Midi.h"
#include "TrackerView.h"
#include "TransportShared.h"

namespace gl::capture {

namespace {

constexpr size_t kWorkerEvents = 50000;  // R16: more than this is worked out on a worker
constexpr size_t kGuessHere = 400;        // K-573: a preview of more events than this is worked out on a worker
constexpr double kPlayPause = 0.4;        // K-573: ... and only once nothing new was played for this long (s)

uint32_t gFloor = PlayedLog::kNoSeq;  // the mark when the history holds no capture step (a project opened since)
uint32_t gLastUpTo = PlayedLog::kNoSeq;
size_t gLastHistory = 0;
played::CaptureResult gLast;

struct Work {
  std::future<played::Prepared> prepared;
  played::CaptureContext ctx;
  played::CaptureOptions opt;
  bool on = false;
};
Work gWork;

played::CaptureContext contextOf(App& a) {
  played::CaptureContext c;
  const Song& s = a.doc.song();
  c.tracker = layoutui::active() == layout::Preset::Tracker;
  c.pattern = a.curPattern;
  c.fallbackChannel = a.selChannel;
  if (c.tracker) {
    c.trackerRow = trackerview::cursorRow();
    if (const Pattern* p = s.pattern(a.curPattern)) c.rowTicks = trk::gridOf(s, *p).rowTicks;
  }
  Tick ra = 0, rb = 0;  // the range the song loops over (and punches at, with Punch on), as a recording takes it
  if (arrangement::recordRange(a, ra, rb)) {
    c.loopStart = ra;
    c.loopEnd = rb;
    if (a.recPunch) c.punchIn = ra, c.punchOut = rb;
  }
  c.now = MidiManager::clockNow();
  c.tempoHash = played::tempoHash(s);
  c.capturedUpTo = capturedUpTo(a);
  // P6: the recordings in effect (a recording running now: its steps so far)
  if (a.recorder.active()) played::noteRecording(a.doc, a.recNoteFrom, a.recNoteT0, c.now);
  c.recordings = played::recordingsInEffect(a.doc);
  return c;
}

int finish(App& a, const played::Prepared& p, const played::CaptureContext& ctx, const played::CaptureOptions& opt, bool proposed = false) {
  using W = played::CaptureResult::Where;
  gLast = played::apply(a.doc, p, ctx, opt);
  const played::CaptureResult& r = gLast;
  if (proposed) return r.where == W::Already || r.where == W::Nothing ? 0 : std::max(0, r.notes);  // K-483: only an assistant's proposal
  if (r.where == W::Already) {
    a.notify(i18n::tr("Already captured. Undo to capture it differently"));
    return 0;
  }
  if (r.where == W::Nothing || r.notes <= 0) {
    a.notify(i18n::tr("Nothing to capture: play some notes first"));
    return 0;
  }
  if (r.where != W::SongTake && r.pattern != kNoId && r.pattern != a.curPattern && a.doc.song().pattern(r.pattern)) a.selectPattern(r.pattern);
  const Pattern* pat = a.doc.song().pattern(r.pattern);
  std::string text = i18n::plural(r.notes, "%d note captured into %s", "%d notes captured into %s", pat ? pat->name : std::string());
  if (r.clips.size() > 1) {  // P6: song mode, several channels: a take each
    char b[96];
    std::snprintf(b, sizeof b, "%s", i18n::pluralf(r.notes, "%d note captured into %s, one per channel", "%d notes captured into %s, one per channel", r.notes,
                                                   i18n::plural(static_cast<long>(r.clips.size()), "%d take", "%d takes").c_str()).c_str());
    text = b;
  }
  std::string detail;
  bool unmarked = false;
  for (const PlayedNote& n : p.notes) unmarked = unmarked || !n.marked;
  if (r.fellBack) detail = i18n::tr("Placed from the start: the pattern or the tempo changed since they were played.");
  else if (unmarked) detail = i18n::tr("Some were played while a project opened: they went to the selected channel.");
  if (r.tempoSet) {  // P4
    char b[96];
    std::snprintf(b, sizeof b, i18n::tr("Tempo set to %.0f BPM from your playing."), a.doc.song().tempo);
    detail = b + (detail.empty() ? std::string() : " " + detail);
  } else if (r.guess.ok && !r.guess.songTempo) {
    char b[96];
    std::snprintf(b, sizeof b, i18n::tr("Played at about %.0f BPM."), r.guess.bpm);
    detail = b + (detail.empty() ? std::string() : " " + detail);
  }
  if (r.unusedPerNote > 0) {
    if (!detail.empty()) detail += " ";
    detail += i18n::plural(r.unusedPerNote, "%d per-note control not used.", "%d per-note controls not used.");
  }
  a.notify(text, false, detail);
  return r.notes;
}

}  // namespace

uint32_t capturedUpTo(const App& a) { return played::capturedUpTo(a.doc, gFloor); }

int run(App& a, const played::CaptureOptions& opt) {
  if (!a.playedLog) return 0;
  if (a.projectLoadBlocking()) {
    a.notify(i18n::tr("Capture waits until the project has opened"));
    return 0;
  }
  if (gWork.on) {
    a.notify(i18n::tr("Still getting what you played ready"));
    return 0;
  }
  played::CaptureContext ctx = contextOf(a);
  ctx.includeRecorded = opt.includeRecorded;
  played::Snapshot snap;
  {
    auto lk = a.lockPlayed();
    snap = played::snapshot(*a.playedLog, ctx.now);
  }
  if (snap.events.size() > kWorkerEvents) {  // R16: worked out on a worker; the edit comes in frame()
    gWork.ctx = ctx;
    gWork.opt = opt;
    gWork.on = true;
    gWork.prepared = std::async(std::launch::async, [s = std::move(snap), ctx, opt] { return played::prepare(s, ctx, opt); });
    a.notify(i18n::tr("Getting what you played ready..."));
    return 0;
  }
  return finish(a, played::prepare(snap, ctx, opt), ctx, opt);
}

void frame(App& a) {
  // A project opened (its history cleared): what was captured stays captured.
  const size_t hist = a.doc.history().size();
  if (hist == 0 && gLastHistory > 0) gFloor = gLastUpTo;
  gLastHistory = hist;
  gLastUpTo = capturedUpTo(a);
  if (gWork.on && gWork.prepared.valid() && gWork.prepared.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    gWork.on = false;
    const played::Prepared p = gWork.prepared.get();
    played::CaptureContext ctx = gWork.ctx;
    ctx.pattern = a.doc.song().pattern(ctx.pattern) ? ctx.pattern : a.curPattern;  // (the project may have changed meanwhile)
    finish(a, p, ctx, gWork.opt);
  }
}

void followSettings(App& a) {
  if (!a.playedLog) return;
  PlayedLog& log = *a.playedLog;
  const bool on = a.settings.getBool("capture.enabled"), expr = a.settings.getBool("capture.keepExpression");
  const double keep = played::keepMinutesOf(a.settings) * 60.0;
  if (on == log.enabled && expr == log.keepExpression && std::fabs(keep - log.keepSeconds) <= 1e-9) return;
  auto lk = a.lockPlayed();  // (changed under the drivers' lock)
  played::applySettings(log, a.settings);
}

bool hasNew(App& a) {
  if (!a.playedLog) return false;
  const double now = MidiManager::clockNow();
  const uint32_t up = capturedUpTo(a);
  auto lk = a.lockPlayed();
  return played::newerThan(a.playedLog->newestNoteSeq(), up) && a.playedLog->anyFresh(up, now);
}

int keptNotes(App& a) {
  if (!a.playedLog) return 0;
  const double now = MidiManager::clockNow();
  const uint32_t up = capturedUpTo(a);
  auto lk = a.lockPlayed();
  return static_cast<int>(a.playedLog->freshNotes(up, now));
}

const played::CaptureResult& last() { return gLast; }

namespace {

// What a capture with these options would take now (for the tooltip and the popover's rows), worked out again only
// when something new was played, a capture was made or undone, or the options changed.
struct Preview {
  bool ready = false;
  uint32_t newest = PlayedLog::kNoSeq, upTo = PlayedLog::kNoSeq;
  int what = -1, bars = 0;
  uint16_t port = 0;
  uint64_t rev = 0;
  int notes = 0;
  bool already = false;
  bool playing = false;  // heard while the transport played
  bool looped = false;   // ... and looping (pattern mode, or a song loop)
  std::vector<std::pair<uint16_t, std::string>> inputs;  // the inputs that played them
  played::TempoGuess guess;  // played while stopped
  bool incl = false;         // P6: the options' includeRecorded
  int undoneRecorded = 0;    // P6: kept notes a recording took that was undone (the popover's "Undone recordings" row)
};
Preview gPreview;
int gGuesses = 0;  // K-573: previews worked out since the app started (dev: "capture guesses")
played::CaptureOptions gPop;  // the popover's options (this session)
int gWhat = 0;                // 0 the last phrase, 1..3 the last 4, 8, 16 bars, 4 everything kept

struct Guessing {  // K-573: the one being worked out on a worker
  std::future<Preview> result;
  bool on = false;
};
Guessing gGuessing;
uint32_t gHeard = PlayedLog::kNoSeq;  // the newest note as last looked at, and when it changed (ImGui's clock)
double gHeardAt = -1e9;

// Everything a preview needs, taken on the interface thread; worked out on any.
Preview workOut(Preview v, const played::Snapshot& snap, const played::CaptureContext& ctx, const played::CaptureOptions& o, double songTempo) {
  for (const PlayedNote& n : played::notesOf(snap.events, snap.marks, ctx.fallbackChannel, snap.now))
    if (n.at.recording && !played::recordedInEffect(n, ctx)) ++v.undoneRecorded;
  played::CaptureOptions all = o;
  all.onlyPort = 0;  // (the inputs row lists every input that played)
  const played::Prepared p = played::prepare(snap, ctx, all);
  v.already = p.already;
  std::vector<PlayedNote> mine;
  for (const PlayedNote& n : p.notes) {
    if (std::none_of(v.inputs.begin(), v.inputs.end(), [&](const auto& x) { return x.first == n.port; }))
      v.inputs.push_back({n.port, n.port < snap.ports.size() ? snap.ports[n.port] : std::string()});
    if (o.onlyPort && n.port != o.onlyPort) continue;
    mine.push_back(n);
    if (n.marked && n.at.mode != PlayedMark::Stopped) {
      v.playing = true;
      v.looped = v.looped || n.at.mode == PlayedMark::Pattern || ctx.loopEnd > ctx.loopStart;
    }
  }
  v.notes = static_cast<int>(mine.size());
  if (!v.playing && !mine.empty()) v.guess = played::guessTempo(played::onsetsOf(mine), songTempo);
  return v;
}
void show(Preview v) {
  for (auto& in : v.inputs)
    if (in.second.empty()) in.second = i18n::tr("Gridline's keys");
  v.ready = true;
  gPreview = std::move(v);
}

// The preview of these options as last worked out. K-573: while someone plays it stays as it was; once
// nothing new came for a moment it is worked out again, a long log on a worker, so neither the playing nor
// the pictures wait for it. `now`: worked out before this returns (an assistant asked for the state).
const Preview& preview(App& a, const played::CaptureOptions& o, bool now = false) {
  if (!a.playedLog) return gPreview;
  if (gGuessing.on && (now || gGuessing.result.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
    gGuessing.on = false;
    show(gGuessing.result.get());
  }
  Preview want;
  {
    auto lk = a.lockPlayed();
    want.newest = a.playedLog->newestNoteSeq();
  }
  const double t = ImGui::GetTime();
  if (want.newest != gHeard) gHeard = want.newest, gHeardAt = t;
  want.upTo = capturedUpTo(a), want.what = static_cast<int>(o.what), want.bars = o.bars, want.port = o.onlyPort, want.rev = a.doc.revision();
  want.incl = o.includeRecorded;
  auto sameAsked = [&](const Preview& v) {
    return v.ready && v.upTo == want.upTo && v.what == want.what && v.bars == want.bars && v.port == want.port && v.incl == want.incl;
  };
  if (sameAsked(gPreview) && gPreview.newest == want.newest && gPreview.rev == want.rev) return gPreview;
  if (gPreview.upTo != want.upTo) gPreview = Preview{};  // captured, or that undone: what it said is over
  // (the pause is for what is shown already: the first look, or other options, are answered at once)
  if (!now && (gGuessing.on || (sameAsked(gPreview) && t - gHeardAt < kPlayPause))) return gPreview;
  ++gGuesses;
  played::CaptureContext ctx = contextOf(a);
  ctx.includeRecorded = o.includeRecorded;
  played::Snapshot snap;
  {
    auto lk = a.lockPlayed();
    snap = played::snapshot(*a.playedLog, ctx.now);
  }
  const double tempo = a.doc.song().tempo;
  if (now || snap.events.size() <= kGuessHere) {
    show(workOut(want, snap, ctx, o, tempo));
  } else {
    gGuessing.on = true;
    gGuessing.result = std::async(std::launch::async, [want, s = std::move(snap), ctx, o, tempo] { return workOut(want, s, ctx, o, tempo); });
  }
  return gPreview;
}

}  // namespace

std::string buttonHint(App& a, bool detail) {
  const Preview v = detail ? preview(a, played::CaptureOptions{}) : Preview{};
  std::string t = i18n::tr("Capture what you just played");
  if (v.notes > 0) {
    t += " (" + i18n::plural(v.notes, "%d note", "%d notes");
    if (v.guess.ok) t += ", " + std::string(i18n::tr("about")) + " " + std::to_string(static_cast<int>(std::lround(v.guess.bpm))) + " BPM";
    t += ")";
  } else if (v.already) {
    t += " (" + std::string(i18n::tr("already captured")) + ")";
  }
  if (const char* k = keys::label("transport.capture")) t += std::string(" \xC2\xB7 ") + k;
  t += std::string(" \xC2\xB7 ") + i18n::tr("right-click: options");
  return t;
}

namespace {
// P5c: the popover as one grid. Each row's label and its control's rectangle (window px), for "capture layout".
struct LayoutRow {
  std::string name;
  float labelX = 0, x0 = 0, x1 = 0, y0 = 0, y1 = 0;
};
std::vector<LayoutRow> gLayout;
float gLayoutPad[4] = {0, 0, 0, 0};  // the outer padding as drawn: left, top, right, bottom
float gLayoutWin[4] = {0, 0, 0, 0};  // the popover window: x, y, w, h (screen px)
}  // namespace

void popover(App& a) {
  using namespace played;
  // P5c: one grid. A label column of fixed width, then one control column; every row the frame height on one pitch;
  // every control starts on the column's left edge, either at its own natural width (segments, switches) or filling
  // the column (the tempo field with "Use" at the right edge). Sections under small headings; one footer bar:
  // Forget (left) and Capture (right). The outer padding is the window's on all four sides.
  gLayout.clear();
  const ImGuiStyle& st = ImGui::GetStyle();
  const float sp = st.ItemSpacing.x, fpx = st.FramePadding.x, h = ImGui::GetFrameHeight();
  const float x0 = st.WindowPadding.x;
  const char* L_take = i18n::tr("Take");
  const char* L_from = i18n::tr("From");
  const char* L_passes = i18n::tr("Passes");
  const char* L_tempo = i18n::tr("Tempo");
  const char* L_starts = i18n::tr("Starts on beat");
  const char* L_quant = i18n::tr("Quantise starts");
  const char* L_punch = i18n::tr("Punch range only");
  const char* L_undone = i18n::tr("Undone recordings");
  const char* L_listen = i18n::tr("Listen to what I play");
  const char* L_keep = i18n::tr("Keep for (min)");
  float labelW = 0;
  for (const char* l : {L_take, L_from, L_passes, L_undone, L_tempo, L_starts, L_quant, L_punch, L_listen, L_keep}) labelW = std::max(labelW, ImGui::CalcTextSize(l).x);
  const float xC = std::ceil(x0 + labelW + sp * 2);  // the control column's left edge
  auto natural = [&](const char* const* l, int n) {  // as ui::Segmented sizes itself: equal segments, the longest label's
    float s = 0;
    for (int i = 0; i < n; ++i) s = std::max(s, ImGui::CalcTextSize(l[i]).x + fpx * 2);
    return s * static_cast<float>(n) + 4;
  };
  const char* what[] = {i18n::tr("Phrase"), i18n::tr("4 bars"), i18n::tr("8 bars"), i18n::tr("16 bars"), i18n::tr("All kept")};
  const char* passes[] = {i18n::tr("Last"), i18n::tr("Merged"), i18n::tr("Takes")};
  const char* beats[] = {"1", "2", "3", "4"};
  const char* keep[] = {"2", "5", "10", "20", "30", "60"};
  const char* offOn[] = {i18n::tr("Off"), i18n::tr("On")};
  // The column: as wide as the widest row needs.
  float colW = std::max({natural(what, 5), natural(passes, 3), natural(keep, 6), natural(offOn, 2)});
  {
    const Preview& v0 = preview(a, gPop);
    if (v0.inputs.size() > 1) {
      std::vector<const char*> l{i18n::tr("All")};
      for (const auto& in : v0.inputs) l.push_back(in.second.c_str());
      colW = std::max(colW, natural(l.data(), static_cast<int>(l.size())));
    }
  }
  const float xR = xC + colW;  // the column's right edge (the footer's Capture ends here too)
  auto label = [&](const char* l, const char* hint = nullptr) {
    ImGui::SetCursorPosX(x0);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(l);  // (the text colour: AA in both themes)
    if (hint && ImGui::IsItemHovered()) ui::Hint(hint);
    ImGui::SameLine(xC);
  };
  auto note = [&](const char* name, float lx) {  // the control just drawn (the row's span: lx .. the last item's right)
    const ImVec2 wp = ImGui::GetWindowPos();
    gLayout.push_back({name, x0, lx - wp.x, ImGui::GetItemRectMax().x - wp.x, ImGui::GetItemRectMin().y - wp.y, ImGui::GetItemRectMax().y - wp.y});
  };
  auto rowStart = [&]() { return ImGui::GetCursorScreenPos().x; };
  auto heading = [&](const char* caption) {
    {  // the caption on the label column's edge, a rule from it to the column's right edge (ImGui's SeparatorText
       // starts a popup's heading past a menu's check-mark gutter)
      ImGui::Dummy(ImVec2(0.0f, st.ItemSpacing.y));  // (a section's gap: one spacing more above its heading)
      ImGui::SetCursorPosX(x0);
      if (a.fontBold) ImGui::PushFont(a.fontBold, 0.0f);
      ImGui::TextUnformatted(caption);  // (bold: above the rows' labels)
      if (a.fontBold) ImGui::PopFont();
      const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
      const float y = std::round((r0.y + r1.y) * 0.5f) + 0.5f;
      ImGui::GetWindowDrawList()->AddLine(ImVec2(r1.x + sp, y), ImVec2(ImGui::GetWindowPos().x + xR, y), ImGui::GetColorU32(ImGuiCol_Separator));
      const ImVec2 wp = ImGui::GetWindowPos();
      std::string hn = std::string("heading:") + caption;
      std::replace(hn.begin(), hn.end(), ' ', '_');  // (one word in "capture layout")
      gLayout.push_back({hn, x0, r0.x - wp.x, xR, r0.y - wp.y, r1.y - wp.y});
    }
  };
  auto offOnRow = [&](const char* id, const char* lbl, bool* v, const char* hint) {
    label(lbl, hint);
    int k = *v ? 1 : 0;
    const float lx = rowStart();
    const bool changed = ui::Segmented(id, offOn, 2, &k, 0, h);
    note(id + 5, lx);  // ("##capquant": "quant")
    if (changed) *v = k == 1;
    return changed;
  };

  const ImVec2 winPos = ImGui::GetWindowPos();
  const float top = ImGui::GetCursorScreenPos().y - winPos.y;
  ImGui::SetCursorPosX(x0);
  if (a.fontBold) ImGui::PushFont(a.fontBold, 0.0f);
  ImGui::TextUnformatted(i18n::tr("Capture what I just played"));
  if (a.fontBold) ImGui::PopFont();

  // ---- What to capture ----
  heading(i18n::tr("What to capture"));
  const std::string allHint = std::string(i18n::tr("Everything kept")) + " (" + i18n::plural(keepMinutesOf(a.settings), "%d minute", "%d minutes") + ")";
  const char* whatHints[] = {i18n::tr("The last phrase: back from the newest note while the pauses stay under 4 seconds"),
                             i18n::tr("The last 4 bars"), i18n::tr("The last 8 bars"), i18n::tr("The last 16 bars"), allHint.c_str()};
  label(L_take);
  {
    const float lx = rowStart();
    ui::Segmented("##capwhat", what, 5, &gWhat, 0, h, whatHints);
    note("take", lx);
  }
  gPop.what = gWhat == 0 ? What::Phrase : gWhat == 4 ? What::All : What::Bars;
  gPop.bars = gWhat == 1 ? 4 : gWhat == 2 ? 8 : 16;
  const Preview& v = preview(a, gPop);
  if (v.inputs.size() > 1) {  // several inputs: from which
    std::vector<std::string> names{i18n::tr("All")};
    for (const auto& in : v.inputs) names.push_back(in.second);
    std::vector<const char*> labels;
    for (const std::string& s : names) labels.push_back(s.c_str());
    int pick = 0;
    for (size_t i = 0; i < v.inputs.size(); ++i)
      if (v.inputs[i].first == gPop.onlyPort) pick = static_cast<int>(i) + 1;
    label(L_from);
    const float lx = rowStart();
    if (ui::Segmented("##capfrom", labels.data(), static_cast<int>(labels.size()), &pick, 0, h)) gPop.onlyPort = pick == 0 ? 0 : v.inputs[static_cast<size_t>(pick) - 1].first;
    note("from", lx);
  } else {
    gPop.onlyPort = 0;
  }
  if (v.looped) {  // played over a loop: which passes
    const char* passHints[] = {i18n::tr("The last pass (and the one playing now, when it has notes)"), i18n::tr("All passes merged"), i18n::tr("Each pass as a take")};
    int pk = static_cast<int>(gPop.passes);
    label(L_passes);
    const float lx = rowStart();
    if (ui::Segmented("##cappasses", passes, 3, &pk, 0, h, passHints)) gPop.passes = static_cast<Passes>(pk);
    note("passes", lx);
  }

  if (v.undoneRecorded > 0) {  // P6 (Q7): notes a recording took are never captured while that recording stands; undone, on asking
    char hint[160];
    std::snprintf(hint, sizeof hint, "%s", i18n::plural(v.undoneRecorded, "Also take the %d note of a recording you undid", "Also take the %d notes of a recording you undid").c_str());
    offOnRow("##capundone", L_undone, &gPop.includeRecorded, hint);
  }

  // ---- Placement ----
  heading(i18n::tr("Placement"));
  if (v.guess.ok) {  // played while stopped: the tempo it was played at, and the beat it starts on
    char b[64];
    std::snprintf(b, sizeof b, i18n::tr("about %.0f BPM"), v.guess.bpm);
    label(L_tempo);
    const float lx = rowStart();
    const char* useL = i18n::tr("Use");
    const float useW = std::ceil(ImGui::CalcTextSize(useL).x + fpx * 4);
    ImGui::SetNextItemWidth(colW - useW - sp);
    ImGui::InputText("##captempo", b, sizeof b, ImGuiInputTextFlags_ReadOnly);
    ImGui::SameLine(xR - useW);
    const bool canUse = !v.guess.songTempo && std::fabs(v.guess.bpm - a.doc.song().tempo) >= 0.5;
    char u[64];
    std::snprintf(u, sizeof u, i18n::tr("Use %.0f BPM for the song"), v.guess.bpm);
    if (!canUse) ImGui::BeginDisabled();
    if (ui::TextButton(useL, false, useW, canUse ? u : i18n::tr("The song is at this tempo"))) useTempo(a.doc, v.guess.bpm);
    if (!canUse) ImGui::EndDisabled();
    note("tempo", lx);
    int sb = std::clamp(gPop.startsOnBeat, 1, 4) - 1;
    label(L_starts);
    const float lx2 = rowStart();
    if (ui::Segmented("##capstarts", beats, 4, &sb, 0, h)) gPop.startsOnBeat = sb + 1;
    note("starts", lx2);
  }
  offOnRow("##capquant", L_quant, &gPop.quantize, i18n::tr("Note starts snap to the piano roll's snap"));
  {
    Tick ra = 0, rb = 0;
    if (v.playing && a.recPunch && arrangement::recordRange(a, ra, rb))
      offOnRow("##cappunch", L_punch, &gPop.punchOnly, i18n::tr("Only the notes inside the punch range"));
  }

  // ---- Listening ----
  heading(i18n::tr("Listening"));
  {
    bool on = a.settings.getBool("capture.enabled");
    if (offOnRow("##caplisten", L_listen, &on, i18n::tr("Everything you play is kept a while, never saved or sent"))) a.settings.set("capture.enabled", on);
  }
  {
    std::string held;
    if (a.playedLog) {
      auto lk = a.lockPlayed();
      if (a.playedLog->shorterThanKeep(MidiManager::clockNow())) {
        char b[96];
        std::snprintf(b, sizeof b, i18n::tr("At this rate the log holds about %.0f minutes."),
                      std::max(1.0, (MidiManager::clockNow() - a.playedLog->oldest()) / 60.0));
        held = b;
      }
    }
    int ki = 2;
    for (int i = 0; i < 6; ++i)
      if (kKeepChoices[i] == keepMinutesOf(a.settings)) ki = i;
    label(L_keep, held.empty() ? i18n::tr("How long what you play is kept, in minutes") : held.c_str());
    const float lx = rowStart();
    if (ui::Segmented("##capkeep", keep, 6, &ki, 0, h)) a.settings.set("capture.keepMinutes", kKeepChoices[ki]);
    note("keep", lx);
  }

  // ---- The footer: Forget (left), Capture (right) ----
  ImGui::Separator();
  gPop.grid = std::max<Tick>(1, a.piano.effGrid > 0 ? a.piano.effGrid : snapTicks(a.doc.song(), a.piano.snap));
  {
    ImGui::SetCursorPosX(x0);
    const float lx = rowStart();
    if (ui::DangerButton(i18n::tr("Forget what I played"), false, 0, i18n::tr("Empties the log of what you played")) && a.playedLog) {
      auto lk = a.lockPlayed();
      a.playedLog->clear();
    }
    const char* capL = i18n::tr("Capture");
    const float bw = std::ceil(std::max(ImGui::CalcTextSize(capL).x + fpx * 4, h * 3));
    ImGui::SameLine(xR - bw);
    if (ui::PrimaryButton(capL, bw, nullptr, !a.projectLoadBlocking())) {
      run(a, gPop);
      ImGui::CloseCurrentPopup();
    }
    note("footer", lx);
  }
  const ImVec2 ws = ImGui::GetWindowSize();
  const float bottom = ImGui::GetCursorScreenPos().y - st.ItemSpacing.y - winPos.y;
  gLayoutPad[0] = x0, gLayoutPad[1] = top, gLayoutPad[2] = ws.x - xR, gLayoutPad[3] = ws.y - bottom;
  gLayoutWin[0] = winPos.x, gLayoutWin[1] = winPos.y, gLayoutWin[2] = ws.x, gLayoutWin[3] = ws.y;
}

namespace {
const char* whereName(played::CaptureResult::Where w) {
  using W = played::CaptureResult::Where;
  switch (w) {
    case W::Already: return "already captured";
    case W::Pattern: return "the pattern it was played over";
    case W::SongTake: return "song takes";
    case W::NewPattern: return "a new pattern";
    case W::CurrentPattern: return "the current pattern";
    default: return "nothing";
  }
}
}  // namespace

Json mcpCall(App& a, const std::string& action, const Json& args, std::string& err) {
  using mcp::jbool;
  using mcp::jnum;
  using mcp::jobj;
  using mcp::jstr;
  if (!a.playedLog) {
    err = "Gridline is not listening to MIDI input here";
    return Json();
  }
  if (action == "capture") {
    if (a.projectLoadBlocking()) {
      err = "Capture waits until the project has opened";
      return Json();
    }
    played::CaptureOptions o;
    const std::string take = args.text("take");
    if (take == "all") o.what = played::What::All;
    else if (take == "bars") {
      const int b = static_cast<int>(args.num("bars", 4));
      if (b != 4 && b != 8 && b != 16) {
        err = "bars is 4, 8 or 16";
        return Json();
      }
      o.what = played::What::Bars, o.bars = b;
    }
    if (const Json* q = args.find("quantise_starts"); q && q->is(Json::Type::Bool) && q->boolean) {
      o.quantize = true;
      o.grid = std::max<Tick>(1, a.piano.effGrid > 0 ? a.piano.effGrid : snapTicks(a.doc.song(), a.piano.snap));
    }
    if (const Json* u = args.find("include_undone"); u && u->is(Json::Type::Bool)) o.includeRecorded = u->boolean;
    // (worked out here, whatever the size: an assistant's call waits for its answer)
    played::CaptureContext ctx = contextOf(a);
    ctx.includeRecorded = o.includeRecorded;
    played::Snapshot snap;
    {
      auto lk = a.lockPlayed();
      snap = played::snapshot(*a.playedLog, ctx.now);
    }
    const Json* prop = args.find("proposing");
    const int n = finish(a, played::prepare(snap, ctx, o), ctx, o, prop && prop->is(Json::Type::Bool) && prop->boolean);
    const played::CaptureResult& r = gLast;
    const Pattern* pat = a.doc.song().pattern(r.pattern);
    Json j = jobj({{"notes", jnum(n)}, {"placed", jstr(whereName(r.where))}, {"takes", jnum(static_cast<double>(r.clips.size()))},
                   {"controls", jnum(r.controls)}, {"heardWhilePlaying", jbool(r.timed)}});
    if (pat && n > 0) j.object["pattern"] = jstr(pat->name);
    if (r.guess.ok) j.object["playedAtBpm"] = jnum(std::round(r.guess.bpm * 10.0) / 10.0);
    if (r.tempoSet) j.object["tempoSet"] = jbool(true);
    if (n == 0) j.object["message"] = jstr(r.where == played::CaptureResult::Where::Already ? "already captured: undo to capture it differently" : "nothing to capture: play some notes first");
    return j;
  }
  if (action == "state") {
    if (const Json* l = args.find("listen"); l && l->is(Json::Type::Bool)) a.settings.set("capture.enabled", l->boolean);
    if (const Json* k = args.find("keep_minutes"); k && k->is(Json::Type::Number)) {
      const int m = static_cast<int>(k->number);
      if (std::find(std::begin(played::kKeepChoices), std::end(played::kKeepChoices), m) == std::end(played::kKeepChoices)) {
        err = "keep_minutes is 2, 5, 10, 20, 30 or 60";
        return Json();
      }
      a.settings.set("capture.keepMinutes", m);
    }
    const Preview& v = preview(a, played::CaptureOptions{}, true);
    // Everything kept (all inputs): the time range, the channels and inputs (names only)
    const played::CaptureContext ctx = contextOf(a);
    played::Snapshot snap;
    {
      auto lk = a.lockPlayed();
      snap = played::snapshot(*a.playedLog, ctx.now);
    }
    played::CaptureOptions all;
    all.what = played::What::All;
    const played::Prepared p = played::prepare(snap, ctx, all);
    double from = 0, to = 0;
    Json channels = Json::makeArray(), inputs = Json::makeArray();
    std::vector<ObjectId> seenCh;
    std::vector<uint16_t> seenIn;
    for (const PlayedNote& n : p.notes) {
      from = from == 0 ? n.on : std::min(from, n.on);
      to = std::max(to, n.off);
      if (std::find(seenCh.begin(), seenCh.end(), n.channel) == seenCh.end()) {
        seenCh.push_back(n.channel);
        const Channel* c = a.doc.song().channel(n.channel);
        channels.array.push_back(jstr(c ? c->name : std::string("(removed)")));
      }
      if (std::find(seenIn.begin(), seenIn.end(), n.port) == seenIn.end()) {
        seenIn.push_back(n.port);
        inputs.array.push_back(jstr(n.port < snap.ports.size() && !snap.ports[n.port].empty() ? snap.ports[n.port] : std::string("Gridline's keys")));
      }
    }
    Json j = jobj({{"listening", jbool(a.settings.getBool("capture.enabled"))},
                   {"keepMinutes", jnum(played::keepMinutesOf(a.settings))},
                   {"newNotes", jnum(v.notes)},
                   {"keptNotes", jnum(static_cast<double>(p.notes.size()))},
                   {"somethingNew", jbool(hasNew(a))},
                   {"channels", channels},
                   {"inputs", inputs},
                   {"heardWhilePlaying", jbool(v.playing)},
                   {"undoneRecordingNotes", jnum(v.undoneRecorded)}});
    if (!p.notes.empty()) {
      j.object["firstSecondsAgo"] = jnum(std::round((ctx.now - from) * 10.0) / 10.0);
      j.object["lastSecondsAgo"] = jnum(std::round(std::max(0.0, ctx.now - to) * 10.0) / 10.0);
    }
    if (v.guess.ok) j.object["playedAtBpm"] = jnum(std::round(v.guess.bpm * 10.0) / 10.0);
    return j;
  }
  if (action == "use_tempo") {
    if (!gLast.guess.ok) {
      err = "No tempo to use: capture notes played while the transport stood still first (capture_played)";
      return Json();
    }
    played::useTempo(a.doc, gLast.guess.bpm);
    return jobj({{"tempo", jnum(a.doc.song().tempo)}});
  }
  if (action == "forget") {
    {
      auto lk = a.lockPlayed();
      a.playedLog->clear();
    }
    return jobj({{"forgotten", jbool(true)}});
  }
  err = "unknown capture action " + action;
  return Json();
}

bool devCommand(App& a, const std::vector<std::string>& args, int frame) {
  if (!args.empty() && args[0] == "layout") {  // P5c: the popover's grid as last drawn
    std::printf("capture layout frame %d: pad %.0f %.0f %.0f %.0f win %.0f %.0f %.0f %.0f\n", frame, gLayoutPad[0], gLayoutPad[1], gLayoutPad[2],
                gLayoutPad[3], gLayoutWin[0], gLayoutWin[1], gLayoutWin[2], gLayoutWin[3]);
    for (const LayoutRow& r : gLayout) std::printf("capture row %s label %.0f x %.0f..%.0f y %.0f..%.0f\n", r.name.c_str(), r.labelX, r.x0, r.x1, r.y0, r.y1);
    std::fflush(stdout);
    return true;
  }
  if (args.size() > 1 && args[0] == "feed") {  // K-573: n notes (a 16th apart at 120 BPM) played into the log, the last ending now
    const int n = std::max(1, std::atoi(args[1].c_str()));
    const double now = MidiManager::clockNow();
    auto lk = a.lockPlayed();
    if (a.playedLog)
      for (int i = n; i-- > 0;) {
        a.playedLog->append(now - i * 0.125 - 0.1, 0, 0x90, static_cast<uint8_t>(48 + i % 24), 100);
        a.playedLog->append(now - i * 0.125, 0, 0x80, static_cast<uint8_t>(48 + i % 24), 0);
      }
    return true;
  }
  if (!args.empty() && args[0] == "settle") {  // K-573: waits for the preview a worker is on
    if (gGuessing.on) gGuessing.result.wait();
    return true;
  }
  if (!args.empty() && args[0] == "guesses") {
    std::printf("capture guesses frame %d: %d\n", frame, gGuesses);
    std::fflush(stdout);
    return true;
  }
  if (!args.empty() && args[0] == "state") {
    const uint32_t up = capturedUpTo(a);
    uint32_t newest = PlayedLog::kNoSeq;
    if (a.playedLog) {
      auto lk = a.lockPlayed();
      newest = a.playedLog->newestNoteSeq();
    }
    auto seq = [](uint32_t s) { return s == PlayedLog::kNoSeq ? std::string("none") : std::to_string(s); };
    int alive = 0;  // P6b: the last capture's take clips still in the song (undo takes them all)
    for (ObjectId c : gLast.clips) alive += a.doc.song().clip(c) ? 1 : 0;
    std::printf("capture frame %d: upto %s newest %s new %d kept %d working %d takes-alive %d\n", frame, seq(up).c_str(), seq(newest).c_str(),
                hasNew(a) ? 1 : 0, keptNotes(a), gWork.on ? 1 : 0, alive);
    std::fflush(stdout);
    return true;
  }
  played::CaptureOptions o;
  for (size_t i = 0; i < args.size(); ++i) {
    const std::string& w = args[i];
    if (w == "phrase") o.what = played::What::Phrase;
    else if (w == "all") o.what = played::What::All;
    else if (w == "bars" && i + 1 < args.size()) o.what = played::What::Bars, o.bars = std::max(1, std::atoi(args[++i].c_str()));
    else if (w == "merged") o.passes = played::Passes::Merged;
    else if (w == "takes") o.passes = played::Passes::Takes;
    else if (w == "quantize") {
      o.quantize = true;
      o.grid = std::max<Tick>(1, a.piano.effGrid > 0 ? a.piano.effGrid : snapTicks(a.doc.song(), a.piano.snap));
    } else if (w == "punch") o.punchOnly = true;
    else if (w == "noguess") o.guessTempo = false;
    else if (w == "recorded") o.includeRecorded = true;  // P6: also an undone recording's notes
    else if (w == "starts" && i + 1 < args.size()) o.startsOnBeat = std::max(1, std::atoi(args[++i].c_str()));
    else if (w == "usetempo") {  // capture usetempo: Use <the last guess> BPM for the song
      if (gLast.guess.ok) played::useTempo(a.doc, gLast.guess.bpm);
      std::printf("capture frame %d: tempo %.2f undo \"%s\"\n", frame, a.doc.song().tempo, a.doc.history().undoLabel().c_str());
      std::fflush(stdout);
      return true;
    }
  }
  const int n = run(a, o);
  std::printf("capture frame %d: notes %d where %d timed %d fellback %d pattern %d guess %.1f tempo-set %d tempo %.2f controls %d clips %d undo \"%s\"\n",
              frame, n, static_cast<int>(gLast.where), gLast.timed ? 1 : 0, gLast.fellBack ? 1 : 0, a.doc.song().patternIndex(a.curPattern),
              gLast.guess.ok ? gLast.guess.bpm : 0.0, gLast.tempoSet ? 1 : 0, a.doc.song().tempo, gLast.controls, static_cast<int>(gLast.clips.size()),
              a.doc.history().undoLabel().c_str());
  for (ObjectId c : gLast.clips)  // P6b: each take: its clip's track, bar and pattern
    if (const Clip* cl = a.doc.song().clip(c)) {
      const Pattern* tp = a.doc.song().pattern(cl->pattern);
      std::printf("capture take frame %d: track %d start %lld pattern \"%s\"\n", frame, cl->track, static_cast<long long>(cl->start), tp ? tp->name.c_str() : "");
    }
  std::fflush(stdout);
  return true;
}

}  // namespace gl::capture
