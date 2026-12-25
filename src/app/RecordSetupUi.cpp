// Gridline - K-524: record with no track ready asks to set one up. See RecordSetupUi.h.
#include "RecordSetupUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "../core/RecordSetup.h"
#include "../core/TrackModes.h"
#include "../engine/AudioRecord.h"
#include "App.h"
#include "AsioUi.h"
#include "AudioRecordUi.h"
#include "DialogLayout.h"
#include "Keys.h"
#include "SessionRecord.h"
#include "LayoutPresets.h"
#include "MenuParityUi.h"
#include "PadsView.h"
#include "RecordLook.h"
#include "RecordMoreUi.h"
#include "Theme.h"
#include "TrackerLook.h"
#include "Widgets.h"
#include "../core/ClampSafe.h"

namespace gl::recsetupui {

using i18n::tr;
using theme::pal;

namespace {

constexpr const char* kPopup = "##recsetup";
constexpr float kDialogW = 420.0f;   // the text column of the question

enum class Phase { Idle, Ask, Resume };
enum class Answer { None, SetUp, Without, Cancel };

struct State {
  int drawnLook = -1;              // how the question was last drawn (dev probe): 0 the form, 1 the Tracker's dialog
  Phase phase = Phase::Idle;
  bool stoppedStart = false;      // Record, then Play: the transport was stopped for the question
  double back = 0;                // where Play started it
  bool prevRecRolling = false;    // last frame: the record button on and the transport rolling
  bool prevPlaying = false;       // last frame: the transport playing
  double stoppedPos = 0;          // the position while stopped (last frame)
  double prevSeek = -1;           // the song position marker last frame
  double quietUntil = -1;         // a start before this time is not this person's own
  bool resumed = false;           // our own continuation: never asks
  int resumeFrames = 0;
  uint64_t declinedEpoch = ~0ull; // "Record without audio" answered for this project
  bool noticeShown = false;       // the no-input notice: once per session
  bool harness = false;           // --dev-input: off until "recsetup enable"
  bool enabled = true;
  int forceNoInput = -1;          // dev: 1 no input, 0 an input
  bool openReq = false;
  bool dontAsk = false;
  std::vector<recsetup::Target> targets;
  std::vector<std::string> targetLabels;
  int target = 0;
  std::vector<InputChoice> inputs;
  int input = 0;
  int asks = 0;
  int notices = 0;
  Answer last = Answer::None;
  double askedAt = 0;
};

State& st() {
  static State s;
  return s;
}

bool trackReady(const Song& s) {
  for (const auto& m : s.mixer)
    if (m.records()) return true;
  return false;
}

int deviceChannels(const App& a) { return a.audioInputDevice.empty() ? 0 : a.engine.inputChannels(); }

// An input is open, or the computer has one that opening the default device would give (GitHub #89).
bool hasInput(const App& a) {
  if (st().forceNoInput >= 0) return st().forceNoInput == 0;
  if (deviceChannels(a) > 0) return true;
  if (a.jack.active) return a.jack.inputs > 0;
  return asioui::inputsFromDriver(a) || !a.audioInputDevices.empty();
}

int selectedTrack(App& a) {
  return a.playlist.trackSel.empty() ? -1 : *a.playlist.trackSel.begin();
}

std::string targetLabel(const Song& s, const recsetup::Target& t, bool isDefault) {
  char b[256];
  if (t.newTrack) return tr("New audio track");
  if (t.newMixer) return tr("New mixer track");
  const int i = s.mixerIndex(t.mixer);
  const MixerTrack* m = s.mixerTrack(t.mixer);
  if (m && !m->name.empty()) {
    std::snprintf(b, sizeof b, tr("Insert %d: %s"), i, m->name.c_str());
    return b;
  }
  std::snprintf(b, sizeof b, isDefault ? tr("Insert %d (free)") : tr("Insert %d"), i);
  return b;
}

// The choices, gathered as the question opens.
void prepare(App& a) {
  State& S = st();
  const Song& s = a.doc.song();
  S.targets = recsetup::targets(s, false, selectedTrack(a));
  S.targetLabels.clear();
  const ObjectId free = recsetup::freeInsert(s);
  for (const auto& t : S.targets) S.targetLabels.push_back(targetLabel(s, t, !t.newMixer && !t.newTrack && t.mixer == free));
  S.target = 0;
  S.inputs = inputChoices(a);
  if (S.inputs.empty()) {  // no device open yet: the first input, as arming gives it (the default device opens)
    const recsetup::Input in = recsetup::defaultInput(deviceChannels(a));
    S.inputs.push_back({in.first, in.stereo, inputName(in.first, in.stereo), {}, false});
  }
  S.input = 0;
  // (inputChoices lists the pairs first: a one-channel device has none, so its first choice is In 1,
  // mono, as arming gives it.)
  S.dontAsk = false;
}

void close(App& a, Answer ans) {
  State& S = st();
  S.last = ans;
  if (S.dontAsk) a.settings.set("record.askArm", false);
  const bool resume = S.stoppedStart && ans != Answer::Cancel;
  if (ans == Answer::SetUp) {
    if (!S.targets.empty() && !S.inputs.empty()) {
      const recsetup::Target t = S.targets[static_cast<size_t>(gl::clampSafe(S.target, 0, static_cast<int>(S.targets.size()) - 1))];
      const InputChoice& c = S.inputs[static_cast<size_t>(gl::clampSafe(S.input, 0, static_cast<int>(S.inputs.size()) - 1))];
      recsetup::Result r;
      std::string why;
      if (recsetup::setUp(a.doc, t, recsetup::Input{c.first, c.stereo}, &r, &why)) {
        a.selMixer = r.mixer;
        const int mi = a.doc.song().mixerIndex(r.mixer);
        const MixerTrack* m = a.doc.song().mixerTrack(r.mixer);
        char b[256];
        std::snprintf(b, sizeof b, tr("%s armed, recording from %s"), m && !m->name.empty() ? m->name.c_str() : mixerTrackName(a.doc.song(), static_cast<size_t>(std::max(0, mi))).c_str(),
                      c.label.c_str());
        a.notify(b);
      } else {
        a.notify(why.empty() ? std::string(tr("The track could not be set up.")) : std::string(tr(why.c_str())), true);
      }
    }
  } else if (ans == Answer::Without) {
    S.declinedEpoch = a.doc.projectEpoch();
  }
  if (ans == Answer::Cancel) {
    a.recordArmed = false;  // the record button off; the transport stays where it is
    S.phase = Phase::Idle;
  } else if (resume) {
    a.recordArmed = true;
    S.phase = Phase::Resume;  // continues as Play would, once the input (opened by the arm) is ready
    S.resumeFrames = 2;
  } else {
    a.recordArmed = true;  // Play, then Record: recording starts now (as a quick punch-in)
    S.phase = Phase::Idle;
    S.resumed = true;
  }
  ImGui::CloseCurrentPopup();
}

}  // namespace

void markQuiet(App& a) { st().quietUntil = a.now + 0.5; }

bool asking() { return st().phase == Phase::Ask; }

bool waitingBlink(const App& a) { return st().phase == Phase::Ask && !st().stoppedStart && std::fmod(a.now, 1.0) < 0.55; }

void devHarness(bool on) {
  st().harness = on;
  st().enabled = !on;
}

void frame(App& a) {
  State& S = st();
  if (S.phase == Phase::Resume && --S.resumeFrames <= 0) {
    S.phase = Phase::Idle;
    S.resumed = true;
    a.recordArmed = true;
    if (!a.engine.playing()) menuparity::playPressed(a);  // as Play: count-in and pre-roll included
  }
  if (S.phase == Phase::Ask) {
    if (S.stoppedStart) {
      a.recordArmed = true;  // (Clips and Tracks turn Record off as the transport stops; it stays on while asking)
      if (a.engine.playing()) {  // started again behind the question: nothing records before the answer
        a.engine.stop();
        a.engine.setPosition(static_cast<Tick>(S.back), false);
      }
    } else {
      a.recordArmed = false;  // recording waits for the answer (playback goes on)
    }
  }
  const bool playing = a.engine.playing();
  const bool rolling = playing && a.engine.mode() != PlayMode::Live;
  const bool recRolling = a.recordArmed && rolling;
  if (recRolling && !S.prevRecRolling && S.phase == Phase::Idle) {
    recsetup::Facts f;
    f.recordOn = a.recordArmed;
    f.rolling = rolling;
    f.recAudio = a.recAudio;
    f.trackReady = trackReady(a.doc.song());
    f.hasInput = hasInput(a);
    f.askSetting = S.enabled && a.settings.getBool("record.askArm");
    f.declined = S.declinedEpoch == a.doc.projectEpoch();
    const bool padsLayer = livelook::sessionRecordAudio(a) || padsview::audioLayerRecording(a);
    const bool quickPunchRolling = recmore::quickPunch(a) && a.audioRecSession;
    f.quietStart = a.now <= S.quietUntil || padsLayer || quickPunchRolling || S.resumed;
    switch (recsetup::decide(f)) {
      case recsetup::Ask::Question:
        S.phase = Phase::Ask;
        S.openReq = true;
        S.asks++;
        S.askedAt = a.now;
        S.stoppedStart = !S.prevPlaying;
        if (S.stoppedStart) {
          // Back to where Play started it (a jump made with the start, as Clips' Arrangement record
          // makes, counts), before anything records.
          const bool jumped = a.engine.seekPosition() != S.prevSeek;
          S.back = jumped ? a.engine.seekPosition() : S.stoppedPos;
          a.engine.setRecording(false);
          a.engine.stop();
          a.engine.setPosition(static_cast<Tick>(std::llround(S.back)), jumped);
        } else {
          a.recordArmed = false;
        }
        prepare(a);
        break;
      case recsetup::Ask::NoInputNotice:
        if (!S.noticeShown) {
          S.noticeShown = true;
          S.notices++;
          a.notify(tr("No audio input found: connect one, or choose it in Settings > Audio"));
        }
        break;
      case recsetup::Ask::No: break;
    }
  }
  if (!recRolling) S.resumed = false;  // (a continuation is quiet until its recording ends)
  S.prevRecRolling = a.recordArmed && a.engine.playing() && a.engine.mode() != PlayMode::Live;
  S.prevPlaying = a.engine.playing();
  if (!S.prevPlaying) S.stoppedPos = a.engine.position();
  S.prevSeek = a.engine.seekPosition();
}

// The Tracker shows its questions as its classic dialog (as Dialogs.cpp's trackerDialogs).
bool trackerLook() { return layoutui::active() == layout::Preset::Tracker; }

// Studio, Clips and Smooth: the app's form controls (rounded fields, the shared buttons).
Answer formBody(App& a, State& S, bool& comboOpen) {
  const auto& P = pal();
  // The labels' column: the wider label (any language) and a gap; the lists end at the text's right edge.
  const float labelW = std::ceil(std::max(ImGui::CalcTextSize(tr("Track")).x, ImGui::CalcTextSize(tr("Input")).x)) + theme::kS3;
  const float fieldW = kDialogW - labelW;
  const reclook::FormScope form(fieldW);
  const float x0 = ImGui::GetCursorPosX();
  auto rowLabel = [&](const char* text) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(pal().textDim), "%s", text);
    ImGui::SameLine(x0 + labelW);
  };
  // The title, after a small record mark in the arm colour (as the record buttons light).
  {
    ImGui::PushFont(a.fontBold, theme::kFontTitle);
    const float lineH = ImGui::GetTextLineHeight();
    const float r = std::round(lineH * 0.22f);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p0.x + r, std::round(p0.y + lineH * 0.5f)), r, P.arm, 24);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 2 * r + theme::kS2);
    ImGui::TextUnformatted(tr("Record from your audio input?"));
    ImGui::PopFont();
  }
  ImGui::Dummy(ImVec2(kDialogW, theme::kS1));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + kDialogW);
  ImGui::TextColored(theme::vec(P.textDim), "%s",
                     S.stoppedStart ? tr("No mixer track is armed, so only notes and automation would record. Gridline can arm one for you.")
                                    : tr("No mixer track is armed, so only notes and automation would record. Playback goes on while you choose."));
  ImGui::PopTextWrapPos();
  ImGui::Dummy(ImVec2(kDialogW, theme::kS4 - ImGui::GetStyle().ItemSpacing.y));
  // Track
  rowLabel(tr("Track"));
  {
    const std::string cur = S.targetLabels.empty() ? std::string() : S.targetLabels[static_cast<size_t>(gl::clampSafe(S.target, 0, static_cast<int>(S.targetLabels.size()) - 1))];
    if (ui::BeginCombo("##rstrack", cur.c_str(), fieldW)) {
      comboOpen = true;
      for (int i = 0; i < static_cast<int>(S.targetLabels.size()); ++i) {
        ImGui::PushID(i);
        if (ImGui::Selectable(S.targetLabels[static_cast<size_t>(i)].c_str(), i == S.target)) S.target = i;
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    ui::Hint("The mixer track that records the input: the next free one, unless you pick another");
  }
  ImGui::Dummy(ImVec2(0, theme::kS2 - 2 * ImGui::GetStyle().ItemSpacing.y));
  // Input
  rowLabel(tr("Input"));
  {
    const std::string cur = S.inputs.empty() ? std::string() : inputChoiceMenuLabel(S.inputs[static_cast<size_t>(gl::clampSafe(S.input, 0, static_cast<int>(S.inputs.size()) - 1))]);
    if (ui::BeginCombo("##rsinput", cur.c_str(), fieldW)) {
      comboOpen = true;
      for (int i = 0; i < static_cast<int>(S.inputs.size()); ++i) {
        ImGui::PushID(i);
        if (ImGui::Selectable(inputChoiceMenuLabel(S.inputs[static_cast<size_t>(i)]).c_str(), i == S.input)) S.input = i;
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    ui::Hint(deviceChannels(a) > 0 ? "The input of the audio device that the track records"
                                   : "The input the track records: Gridline opens the computer's default input (Settings > Audio picks another)");
  }
  ImGui::Dummy(ImVec2(kDialogW, theme::kS4 - 2 * ImGui::GetStyle().ItemSpacing.y));
  ImGui::Checkbox(tr("Don't ask again"), &S.dontAsk);
  ui::Hint("Settings > Audio > Input & recording, and the Record window's Inputs page, turn the question back on");
  ImGui::SameLine(0, theme::kS2);
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::vec(P.textFaint), "%s", tr("(Settings > Audio)"));
  // A rule over the footer, as wide as the question, the same gap above and below it.
  ImGui::Dummy(ImVec2(kDialogW, theme::kS4 - 2 * ImGui::GetStyle().ItemSpacing.y));
  {
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float y = std::round(p0.y) + 0.5f;
    ImGui::GetWindowDrawList()->AddLine(ImVec2(p0.x, y), ImVec2(p0.x + kDialogW, y), P.line, 1.0f);
  }
  ImGui::Dummy(ImVec2(kDialogW, theme::kS4 - ImGui::GetStyle().ItemSpacing.y));
  // Buttons, right-aligned: Cancel, Record without audio, Set up and record.
  const char* lc = tr("Cancel");
  const char* lw = tr("Record without audio");
  const char* ls = tr("Set up and record");
  // Each label with the same calm margin (kS4 a side), never under the Record window footer's 96.
  auto footW = [](const char* t) { return std::max(reclook::footerButtonWidth(t), std::ceil(ImGui::CalcTextSize(t).x) + 2 * theme::kS4); };
  const float wc = footW(lc), ww = footW(lw), wsu = footW(ls);
  const float total = wc + ww + wsu + 2 * theme::kS2;
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, kDialogW - total));
  Answer ans = Answer::None;
  if (reclook::rlButton(a, lc, reclook::Kind::Normal, wc, "Leaves everything as it was: the record button off")) ans = Answer::Cancel;
  ImGui::SameLine(0, theme::kS2);
  if (reclook::rlButton(a, lw, reclook::Kind::Normal, ww, "Records notes and automation only; not asked again for this project")) ans = Answer::Without;
  ImGui::SameLine(0, theme::kS2);
  if (reclook::rlButton(a, ls, reclook::Kind::Primary, wsu, "Arms the track with the input (one undo step), then records")) ans = Answer::SetUp;
  return ans;
}

// The Tracker: its classic dialog (Dialogs.cpp's question boxes): a raised bevel frame round a sunken
// well, the title in the bold face at the interface size, each choice a sunken field with the value in
// the monospaced face and the band's arrow buttons, a check row, an etched rule and bevel buttons (the
// default one lit). Same choices, keys, actions and wording as the form.
Answer trackerBody(App& a, State& S) {
  namespace tv = trackerview;
  const auto& P = pal();
  tv::dialogFrame();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float fs = ImGui::GetFontSize();
  const float rowH = std::round(fs + 8);
  ImGui::PushFont(a.fontBold, fs);
  ImGui::TextUnformatted(tr("Record from your audio input?"));
  ImGui::PopFont();
  ImGui::Dummy(ImVec2(kDialogW, theme::kS1));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + kDialogW);
  ImGui::TextColored(theme::vec(P.textDim), "%s",
                     S.stoppedStart ? tr("No mixer track is armed, so only notes and automation would record. Gridline can arm one for you.")
                                    : tr("No mixer track is armed, so only notes and automation would record. Playback goes on while you choose."));
  ImGui::PopTextWrapPos();
  ImGui::Dummy(ImVec2(kDialogW, theme::kS3));
  // A choice: the label, a sunken field (a click or the wheel steps on), the up and down arrows.
  const float labelW = tv::labelColumn(a, {"Track", "Input"}, theme::kS3);
  ImFont* mono = tv::monoFont(a);
  auto choiceRow = [&](const char* id, const char* label, const std::string& value, int* idx, int n, const char* hint) {
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::PushID(id);
    dl->AddText(a.fontRegular, fs, ImVec2(p0.x, std::round(p0.y + (rowH - fs) * 0.5f)), P.textDim, tr(label));
    const float aw = std::round(rowH * 1.1f);
    const float x2 = p0.x + kDialogW - aw, x1 = x2 - aw;
    const ImVec2 f0(p0.x + labelW, p0.y), f1(x1 - tv::space::kGap, p0.y + rowH);
    tv::bevelBox(dl, f0, f1, true);
    ImGui::SetCursorScreenPos(f0);
    int step = 0;
    if (ImGui::InvisibleButton("##field", ImVec2(f1.x - f0.x, rowH))) step = 1;
    if (ImGui::IsItemHovered() && ImGui::GetIO().MouseWheel != 0) step = ImGui::GetIO().MouseWheel > 0 ? -1 : 1;
    const float pad = tv::space::kPad + 2;
    tv::watchLabel("value", value.c_str(), mono->CalcTextSizeA(fs, FLT_MAX, 0, value.c_str()).x, f1.x - f0.x - 2 * pad);
    theme::textEllipsis(dl, mono, fs, ImVec2(f0.x + pad, std::round(p0.y + (rowH - fs) * 0.5f)), f1.x - f0.x - 2 * pad, tv::valueInk(), value.c_str());
    ui::Hint(hint);
    if (tv::arrowButton(a, "##up", ImVec2(x1, p0.y), ImVec2(x1 + aw, p0.y + rowH), true, hint)) step = -1;
    if (tv::arrowButton(a, "##dn", ImVec2(x2, p0.y), ImVec2(x2 + aw, p0.y + rowH), false, hint)) step = 1;
    if (step != 0 && n > 0) *idx = ((*idx + step) % n + n) % n;
    ImGui::PopID();
    ImGui::SetCursorScreenPos(p0);
    ImGui::Dummy(ImVec2(kDialogW, rowH));
  };
  const int nt = static_cast<int>(S.targetLabels.size()), ni = static_cast<int>(S.inputs.size());
  choiceRow("##rstrack", "Track", nt > 0 ? S.targetLabels[static_cast<size_t>(gl::clampSafe(S.target, 0, nt - 1))] : std::string(), &S.target, nt,
            "The mixer track that records the input: the next free one, unless you pick another");
  ImGui::Dummy(ImVec2(0, tv::space::kGroup - 2 * ImGui::GetStyle().ItemSpacing.y));
  choiceRow("##rsinput", "Input", ni > 0 ? inputChoiceMenuLabel(S.inputs[static_cast<size_t>(gl::clampSafe(S.input, 0, ni - 1))]) : std::string(), &S.input, ni,
            deviceChannels(a) > 0 ? "The input of the audio device that the track records"
                                  : "The input the track records: Gridline opens the computer's default input (Settings > Audio picks another)");
  ImGui::Dummy(ImVec2(0, theme::kS2));
  {  // Don't ask again, then where the switch lives
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const char* lab = "Don't ask again";
    const float cw = std::ceil(a.fontRegular->CalcTextSizeA(fs, FLT_MAX, 0, tr(lab)).x + std::max(8.0f, std::round(fs * 0.8f)) + 3 + 6 + 8 + tv::space::kPad);
    if (tv::checkRow(a, "##rsdontask", lab, p, ImVec2(p.x + cw, p.y + rowH), S.dontAsk,
                     "Settings > Audio > Input & recording, and the Record window's Inputs page, turn the question back on"))
      S.dontAsk = !S.dontAsk;
    {  // (its English label for the item hooks: the dev "atitem" finds it by name)
      ImGuiContext& g = *ImGui::GetCurrentContext();
      IMGUI_TEST_ENGINE_ITEM_INFO(g.LastItemData.ID, lab, g.LastItemData.StatusFlags);
    }
    dl->AddText(a.fontRegular, fs, ImVec2(p.x + cw + tv::space::kGroup, std::round(p.y + (rowH - fs) * 0.5f)), P.textFaint, tr("(Settings > Audio)"));
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(kDialogW, rowH));
  }
  ImGui::Dummy(ImVec2(0, theme::kS2));
  {  // an etched rule over the buttons
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float y = std::round(p.y);
    tv::bevelBox(dl, ImVec2(p.x, y), ImVec2(p.x + kDialogW, y + 2), true);
    ImGui::Dummy(ImVec2(kDialogW, 2));
  }
  ImGui::Dummy(ImVec2(0, theme::kS2));
  const char* lc = "Cancel";
  const char* lw = "Record without audio";
  const char* ls = "Set up and record";
  auto footW = [&](const char* t) { return std::max(96.0f, std::ceil(a.fontRegular->CalcTextSizeA(fs, FLT_MAX, 0, tr(t)).x) + 2 * theme::kS4); };
  const float wc = footW(lc), ww = footW(lw), wsu = footW(ls);
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, kDialogW - (wc + ww + wsu + 2 * theme::kS2)));
  Answer ans = Answer::None;
  if (tv::dialogButton(a, lc, wc, false, "Leaves everything as it was: the record button off")) ans = Answer::Cancel;
  ImGui::SameLine(0, theme::kS2);
  if (tv::dialogButton(a, lw, ww, false, "Records notes and automation only; not asked again for this project")) ans = Answer::Without;
  ImGui::SameLine(0, theme::kS2);
  if (tv::dialogButton(a, ls, wsu, true, "Arms the track with the input (one undo step), then records")) ans = Answer::SetUp;
  return ans;
}

void draw(App& a) {
  State& S = st();
  if (S.openReq) {
    S.openReq = false;
    ImGui::OpenPopup(kPopup);
  }
  if (S.phase != Phase::Ask) return;
  const bool trk = trackerLook();
  ui::PlaceNextDialog(ImVec2(kDialogW + 2 * theme::kS6, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS6, theme::kS6 - theme::kS1));
  if (trk) {  // the Tracker's classic dialog: square, its frame drawn by trackerview::dialogFrame
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  }
  const bool open = ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings);
  ImGui::PopStyleVar(trk ? 3 : 1);
  if (!open) {  // closed from outside (another modal took over): as Cancel
    if (!ImGui::IsPopupOpen(kPopup)) {
      S.last = Answer::Cancel;
      a.recordArmed = false;
      S.phase = Phase::Idle;
    }
    return;
  }
  bool comboOpen = false;  // (a click outside a list closes the list, not the question)
  S.drawnLook = trk ? 1 : 0;
  Answer ans = trk ? trackerBody(a, S) : formBody(a, S, comboOpen);
  if (ans == Answer::None && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) && !ImGui::IsAnyItemActive())
    ans = Answer::SetUp;
  if (ans == Answer::None && keys::escapePressed(false)) ans = Answer::Cancel;
  // A click outside the question: Cancel.
  const ImVec2 w0 = ImGui::GetWindowPos(), w1(w0.x + ImGui::GetWindowSize().x, w0.y + ImGui::GetWindowSize().y);
  if (ans == Answer::None && !comboOpen && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsMouseHoveringRect(w0, w1, false) &&
      a.now - S.askedAt > 0.2)
    ans = Answer::Cancel;
  if (ans != Answer::None) close(a, ans);
  ImGui::EndPopup();
}

void settingsRow(App& a) {
  bool b = a.settings.getBool("record.askArm");
  if (ImGui::Checkbox(tr("Ask to set up a track when nothing is armed"), &b)) a.settings.set("record.askArm", b);
  ui::Hint("Record and Play with no mixer track armed asks whether to arm one with your audio input");
}

bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args, int frame) {
  if (cmd != "recsetup" || args.empty()) return false;
  State& S = st();
  const std::string& w = args[0];
  const std::string v = args.size() > 1 ? args[1] : std::string();
  if (w == "enable") {
    S.enabled = true;
  } else if (w == "disable") {
    S.enabled = false;
  } else if (w == "noinput") {
    S.forceNoInput = v == "on" ? 1 : v == "off" ? 0 : -1;
  } else if (w == "pick") {  // recsetup pick <track choice> [<input choice>]
    S.target = std::atoi(v.c_str());
    if (args.size() > 2) S.input = std::atoi(args[2].c_str());
  } else if (w == "disarm") {  // every mixer track disarmed, as the mixer's Disarm all (one undo step)
    a.doc.editSong("disarm tracks", [](Song& x) {
      for (auto& m : x.mixer) m.armed = false;
    });
  } else if (w == "mixer") {  // recsetup mixer <index>: one mixer track's name, arm and input
    const Song& s = a.doc.song();
    const auto i = static_cast<size_t>(std::max(0, std::atoi(v.c_str())));
    if (i < s.mixer.size())
      std::printf("recsetup mixer frame %d: %zu \"%s\" armed %d input %d\n", frame, i, s.mixer[i].name.c_str(), s.mixer[i].armed ? 1 : 0, s.mixer[i].input);
  } else if (w == "dontask") {
    S.dontAsk = v != "off";
  } else if (w == "state") {
    const Song& s = a.doc.song();
    static const char* const kAns[] = {"none", "setup", "without", "cancel"};
    std::printf("recsetup frame %d: asking %d stopped %d asks %d notices %d last %s playing %d record %d pos %.0f recording %d session %d askArm %d look %s undo \"%s\"",
                frame, asking() ? 1 : 0, S.phase == Phase::Ask && S.stoppedStart ? 1 : 0, S.asks, S.notices, kAns[static_cast<int>(S.last)],
                a.engine.playing() ? 1 : 0, a.recordArmed ? 1 : 0, a.engine.position(), a.engine.recordingOn() ? 1 : 0, a.audioRecSession ? 1 : 0,
                a.settings.getBool("record.askArm") ? 1 : 0, S.drawnLook < 0 ? "-" : S.drawnLook == 1 ? "tracker" : "form", a.doc.history().undoLabel().c_str());
    if (asking())
      std::printf(" choice [%s] input [%s]", S.targetLabels.empty() ? "" : S.targetLabels[static_cast<size_t>(S.target)].c_str(),
                  S.inputs.empty() ? "" : S.inputs[static_cast<size_t>(S.input)].label.c_str());
    std::printf("\n");
    for (size_t i = 1; i < s.mixer.size(); ++i)
      if (s.mixer[i].armed || s.mixer[i].input >= 0) {
        const int t = recordTrackFor(s, s.mixer[i].id);  // (where its take lands)
        std::printf("  armed %zu \"%s\" armed %d input %d stereo %d track %d\n", i, s.mixer[i].name.c_str(), s.mixer[i].armed ? 1 : 0, s.mixer[i].input,
                    s.mixer[i].inputStereo ? 1 : 0, t);
      }
  } else {
    return false;
  }
  std::fflush(stdout);
  return true;
}

}  // namespace gl::recsetupui
