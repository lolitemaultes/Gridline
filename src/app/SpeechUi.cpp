// Gridline - K-107: the Speech dialog. See SpeechUi.h.
//
// K-487 phase 6: the voices in a list at the left, with New or Classic (the voice's engine) over them; at the right the text,
// the channel's name and the style, the knobs in Shape, Throat and Robot, and the last preview with its words. In a window too
// small for the list the voices are a menu and everything stands in one column. Knobs as elsewhere (right-click: reset, type a
// value). Enter previews, Cmd/Ctrl+Enter adds the channel, Escape closes. The last voice and its settings are remembered
// (setting speech.voice); a new channel starts with New and Narrator until then, also after a Gridline without New.
#include "SpeechUi.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/AudioBuffer.h"
#include "../core/I18n.h"
#include "../core/PluginInfo.h"
#include "../core/Speech.h"
#include "../core/WavWriter.h"
#include "../core/XmCompat.h"
#include "../engine/Sample.h"
#include "A11yTree.h"
#include "App.h"
#include "BrowserUi.h"
#include "ButtonFace.h"
#include "DialogLayout.h"
#include "GsfLive.h"
#include "../core/GsfTypes.h"
#include "Theme.h"
#include "Widgets.h"

namespace gl::speechui {

namespace fs = std::filesystem;

namespace {

constexpr int kRate = 44100;

bool wantOpen = false, loaded = false;
char text[2048] = "Hello, I am Gridline.";
char channelName[128] = "";
int voiceIx = 0;
int engine = 2;  // New (2) or Classic (1): kept when another voice is chosen
speech::Voice voice = speech::voices()[0];
float tuneRatio = 1;  // the ring's ratio while "Ring in tune" is off
// The last preview: its samples (the waveform), when it started and whether the settings changed since.
std::vector<float> lastRender;
std::vector<int64_t> lastStarts;  // K-313: where each word starts in it
std::vector<std::string> lastWords;  // and the words
speech::Style style = speech::Style::Natural;  // K-313: the pitch line (kept apart from the voice chips)
double previewStart = -1, previewSeconds = 0;
SamplePtr previewSound;  // K-612: what it plays (another preview may replace it)
bool renderStale = true;

// (dev) "speech fit": every text of the dialog drawn last frame, the width it needs and the width it has.
struct FitText {
  std::string text;
  float need = 0, have = 0;
};
std::vector<FitText> fitNow;
struct FitPanel {
  std::string title;
  float x0 = 0, x1 = 0;
  std::vector<float> knobs;  // their centres
};
std::vector<FitPanel> panelsNow;
// The play button's place and face as drawn, and the face of the button beside it.
struct FitFace {
  ImVec2 p0{}, p1{};
  ImU32 face = 0;
} playFace, resetFace;
FitFace drawnFace(const ui::FaceMark& m) {  // of the item just drawn: near its left edge, clear of the label
  const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
  return {a, b, ui::drawnAt(m, ImVec2(a.x + 4, std::round((a.y + b.y) * 0.5f)), theme::pal().surface900)};
}
void fits(const std::string& t, float need, float have) { fitNow.push_back({t, need, have}); }
void buttonFits(const char* label, float have) { fits(label, ImGui::CalcTextSize(label).x + theme::kS1 * 2, have); }

std::string channelNameNow() {
  std::string n = channelName;
  while (!n.empty() && std::isspace(static_cast<unsigned char>(n.back()))) n.pop_back();
  return n.empty() ? speech::nameFromText(text) : n;
}

speech::Voice voiceNow() {
  speech::Voice v = voice;
  v.style = style, v.engine = engine;
  return v;
}
void loadVoice(App& a) {
  if (loaded) return;
  loaded = true;
  speech::Voice v;
  bool has = false;
  // (remembered before there was New: a new channel starts with New and Narrator, as on a new computer)
  if (!speech::voiceFromLine(a.settings.getString("speech.voice"), v, &has) || !has) return;
  const auto& vs = speech::voices();
  voiceIx = 0;
  for (size_t k = 0; k < vs.size(); ++k)
    if (vs[k].name == v.name) voiceIx = static_cast<int>(k);
  v.name = vs[static_cast<size_t>(voiceIx)].name;
  voice = v, style = v.style, engine = v.engine;
  if (v.ringRatio > 0) tuneRatio = v.ringRatio;
}
void saveVoice(App& a) { a.settings.set("speech.voice", speech::voiceLine(voiceNow())); }

speech::Rendered renderNow() { return speech::renderWords(text, voiceNow(), kRate); }

// K-313: the file carries a cue point (a slice) at every word and, in its comment, the voice and
// the text, so the channel's sample keeps what it was made from.
std::string writeFile(App& a, const speech::Rendered& r) {
  if (r.samples.empty()) return "";
  const fs::path dir = browserui::contentDir(a, "Speech");
  std::error_code ec;
  fs::create_directories(dir, ec);
  std::string base = speech::nameFromText(text) + " (" + voice.name + ")";
  fs::path p = dir / (base + ".wav");
  for (int k = 2; fs::exists(p, ec) && k < 1000; ++k) p = dir / (base + " " + std::to_string(k) + ".wav");
  const std::vector<uint8_t> bytes = speech::wavWithWords(r, speech::parse(text, engine).words, kRate, "speech: " + speech::voiceLine(voiceNow()) + "\n" + text);
  std::ofstream out(p, std::ios::binary);
  out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  return out.good() ? p.string() : std::string();
}

bool previewPlaying(const App& a) { return previewStart >= 0 && a.now - previewStart < previewSeconds && a.engine.previewingSample(previewSound.get()); }

void stopPreview(App& a) {
  a.engine.stopPreviewOf(previewSound.get());
  previewStart = -1;
}

void preview(App& a) {
  speech::Rendered r = renderNow();
  lastRender = std::move(r.samples);
  lastStarts = std::move(r.wordStarts);
  lastWords.clear();
  for (const speech::Word& w : speech::parse(text, engine).words) {
    lastWords.push_back(w.text);
    std::replace(lastWords.back().begin(), lastWords.back().end(), '_', ' ');
  }
  renderStale = false;
  if (lastRender.empty()) return;
  auto s = std::make_shared<Sample>();
  s->path = "speech preview";
  s->sampleRate = kRate;
  s->left = lastRender;
  s->setMono();
  a.engine.preview(s);
  previewSound = s;
  previewStart = a.now;
  previewSeconds = s->seconds();
}

void addChannel(App& a) {
  stopPreview(a);
  // A song that cannot take the channel (Strict .xm limits) says why, before any file is written.
  std::string why;
  if (!xm::canAddChannel(a.doc.song(), &why) || !xm::canUseInstrument(a.doc.song(), "gl.sampler", &why)) {
    a.notify(why, true);
    return;
  }
  const std::string f = writeFile(a, renderNow());
  if (f.empty()) {
    a.notify(i18n::tr("Could not write the speech file"), true);
    return;
  }
  // The channel and its name are one undo step.
  a.doc.beginGroup("add speech channel");
  const ObjectId id = a.addInstrument("gl.sampler", f);
  if (id != kNoId) a.doc.editChannel(id, "name speech channel", [n = channelNameNow()](Channel& c) { c.name = n; });
  a.doc.endGroup();
  if (id == kNoId) {  // not added after all: no file left behind
    std::error_code ec;
    fs::remove(fs::path(f), ec);
    a.notify(i18n::tr("Could not add the speech channel"), true);
    return;
  }
  a.showNewInstrument(id);
  ImGui::CloseCurrentPopup();
}

// A section caption: the name in the label font, a hairline to the right as far as `width` (`right`: words at its end).
constexpr float kCapH = theme::kFontLabel + 5;
void caption(App& a, const char* name, float width, float height = kCapH, const char* right = nullptr) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const char* t = i18n::tr(name);
  const float fs = theme::kFontLabel, top = std::round(p.y + (height - fs) * 0.5f) - 1;
  const float tw = a.fontBold->CalcTextSizeA(fs, 1e9f, 0, t).x;
  dl->AddText(a.fontBold, fs, ImVec2(p.x, top), P.textDim, t);
  float end = p.x + width;
  if (right && right[0]) {
    end -= ImGui::GetFont()->CalcTextSizeA(fs, 1e9f, 0, right).x;
    end = std::floor(end) - 1;
    dl->AddText(ImGui::GetFont(), fs, ImVec2(end, top), P.textDim, right);
    end -= theme::kS2;
  }
  const float y = std::round(p.y + height * 0.5f) + 0.5f;
  if (end > p.x + tw + theme::kS2 * 2) dl->AddLine(ImVec2(p.x + tw + theme::kS2, y), ImVec2(end, y), P.line);
  ImGui::Dummy(ImVec2(width, height));
}
void gap(float h) { ImGui::Dummy(ImVec2(0, h)); }

// One choice of several: its face in a dark track, softly tinted with a lit name when it is the chosen one; also for a list's
// rows. True when it is clicked.
bool choice(const char* group, int k, const char* name, const char* of, ImVec2 a, ImVec2 b, bool on, bool centred, const char* tip) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::PushID(group);
  ImGui::PushID(k);
  ImGui::SetCursorScreenPos(a);
  const bool hit = ImGui::InvisibleButton("##choice", ImVec2(b.x - a.x, b.y - a.y), ImGuiButtonFlags_EnableNav);
  gsf::live::autoItem(group, {}, "#option:" + std::to_string(k));
  gsf::live::typeLast(gsf::types::kChoiceSegmented);
  a11ytree::node(a11y::Role::Radio, name, of);
  a11ytree::states(on ? a11y::state::Selected : 0);
  const bool hov = ImGui::IsItemHovered();
  const theme::FaceLook l = ui::face::segment(dl, a, b, std::max(1.0f, theme::radius() - 1), on, hov, ImGui::IsItemActive(), false, 0, "speech::choice");
  ui::FocusRing();
  if (tip) ui::Hint(tip), ui::Tooltip(tip);
  const ImVec2 ts = ImGui::CalcTextSize(name);
  const float x = centred ? std::round(a.x + (b.x - a.x - ts.x) * 0.5f) : a.x + theme::kS2;
  dl->AddText(ImVec2(x, std::round(a.y + (b.y - a.y - ts.y) * 0.5f)), on || centred || hov ? l.text : theme::readableOn(P.text, theme::trackFill(P)), name);
  fits(name, ts.x, centred ? b.x - a.x - 6 : b.x - x - theme::kS1);
  ImGui::PopID();
  ImGui::PopID();
  return hit && !on;
}

// A choice of `n` in one joined row `width` px wide: each part as wide as its word, the rest of the room shared.
constexpr float kInset = 2;
bool choiceRow(const char* id, const char* of, const char* const* names, int n, int* index, float width, const char* const* tips) {
  float w[4] = {}, sum = 0;
  for (int k = 0; k < n; ++k) sum += w[k] = std::ceil(ImGui::CalcTextSize(i18n::tr(names[k])).x + theme::kS2 * 2);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float h = ImGui::GetFrameHeight();
  ui::face::track(ImGui::GetWindowDrawList(), p, ImVec2(p.x + width, p.y + h), theme::radius());
  float x = p.x + kInset, spare = width - kInset * 2 - sum;
  bool changed = false;
  for (int k = 0; k < n; ++k) {
    const float more = std::floor(spare / static_cast<float>(n - k)), to = x + w[k] + more;
    spare -= more;
    if (choice(id, k, i18n::tr(names[k]), i18n::tr(of), ImVec2(x, p.y + kInset), ImVec2(to, p.y + h - kInset), *index == k, true, i18n::tr(tips[k]))) *index = k, changed = true;
    x = to;
  }
  ImGui::SetCursorScreenPos(p);
  ImGui::Dummy(ImVec2(width, h));
  return changed;
}
float choiceNeeds(const char* const* names, int n) {
  float sum = kInset * 2;
  for (int k = 0; k < n; ++k) sum += std::ceil(ImGui::CalcTextSize(i18n::tr(names[k])).x + theme::kS2 * 2);
  return sum;
}

// ---- the voices ----------------------------------------------------------------------------------------------------

bool robotVoice(const speech::Voice& v) { return v.robot > 0; }
void chooseVoice(int k) {
  const float ratio = voice.ringRatio;  // (Ring in tune is a switch of the window: it stays as it is)
  voiceIx = k, voice = speech::voices()[static_cast<size_t>(k)];
  voice.ringRatio = ratio;
  renderStale = true;
}
void engineRow(App& a, float width) {
  using i18n::N_;
  static const char* const names[] = {N_("New"), N_("Classic")};
  static const char* const tips[] = {N_("The clearer voice, with age, roughness and a ring in tune"), N_("Speech as it has always sounded")};
  int k = engine == 2 ? 0 : 1;
  if (choiceRow("speechengine", N_("Voice"), names, 2, &k, width, tips)) {
    engine = k == 0 ? 2 : 1, renderStale = true;
    saveVoice(a);
  }
}
constexpr float kRowH = 24, kHeadH = 21, kGroupGap = theme::kS2;
float listNeeds() { return theme::kS1 * 2 + kGroupGap + kHeadH * 2 + kRowH * static_cast<float>(speech::voices().size()); }
// The voices, people and robots, in a well of their own.
void voiceList(App& a, float width, float height) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p0 = ImGui::GetCursorScreenPos(), p1(p0.x + width, p0.y + height);
  const auto& vs = speech::voices();
  ui::face::track(dl, p0, p1, theme::radius());
  float y = p0.y + theme::kS1;
  for (const bool robots : {false, true}) {
    if (robots) y += kGroupGap;
    const char* head = robots ? i18n::tr("Robots") : i18n::tr("People");
    dl->AddText(ImGui::GetFont(), theme::kFontLabel, ImVec2(p0.x + theme::kS3, std::round(y + 6)), theme::readableOn(P.textFaint, theme::trackFill(P)), head);
    y += kHeadH;
    for (int k = 0; k < static_cast<int>(vs.size()); ++k) {
      if (robotVoice(vs[static_cast<size_t>(k)]) != robots) continue;
      const char* name = i18n::tr(vs[static_cast<size_t>(k)].name.c_str());
      if (choice("speechvoice", k, name, i18n::tr("Voice"), ImVec2(p0.x + theme::kS1, y), ImVec2(p1.x - theme::kS1, y + kRowH), k == voiceIx, false, nullptr)) {
        chooseVoice(k);
        saveVoice(a);
      }
      y += kRowH;
    }
  }
  ImGui::SetCursorScreenPos(p0);
  ImGui::Dummy(ImVec2(width, height));
}
void voiceMenu(App& a, float width) {
  const auto& vs = speech::voices();
  const char* now = i18n::tr(vs[static_cast<size_t>(voiceIx)].name.c_str());
  fits(now, ImGui::CalcTextSize(now).x + ImGui::GetStyle().FramePadding.x * 2 + 16, width);
  if (!ui::BeginCombo("##speechvoices", now, width)) return;
  for (const bool robots : {false, true}) {
    ImGui::SeparatorText(robots ? i18n::tr("Robots") : i18n::tr("People"));
    for (int k = 0; k < static_cast<int>(vs.size()); ++k)
      if (robotVoice(vs[static_cast<size_t>(k)]) == robots && ImGui::Selectable(i18n::tr(vs[static_cast<size_t>(k)].name.c_str()), k == voiceIx) && k != voiceIx) {
        chooseVoice(k);
        saveVoice(a);
      }
  }
  ImGui::EndCombo();
}

// ---- the text ------------------------------------------------------------------------------------------------------

// The text field, its long lines wrapped, with the pitch marks in colour (the accent when they are good, the danger colour when not).
void textField(const speech::Parsed& parsed, float width, float height) {
  const auto& P = theme::pal();
  ImGui::InputTextMultiline("##speechtext", text, sizeof text, ImVec2(width, height),
                            ImGuiInputTextFlags_CtrlEnterForNewLine | ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_WordWrap);
  if (ImGui::IsItemEdited()) renderStale = true;
  if (parsed.marks.empty() || !ImGui::IsItemVisible()) return;
  // The field draws its text in a window of its own: the marks go on top of it there, wrapped as it wraps.
  const ImGuiWindow* const outer = ImGui::GetCurrentWindow();
  if (outer->DC.ChildWindows.empty()) return;
  ImGuiWindow* const w = outer->DC.ChildWindows.back();
  const ImVec2 pad = ImGui::GetStyle().FramePadding;  // (the text starts this far inside)
  const float wrap = std::max(1.0f, width - pad.x - ImGui::GetStyle().ScrollbarSize);
  ImFont* const f = ImGui::GetFont();
  const float fs = ImGui::GetFontSize(), lineH = ImGui::GetTextLineHeight();
  const ImVec2 at(w->Pos.x + pad.x, w->Pos.y + pad.y - w->Scroll.y);
  const char *const begin = text, *const end = text + std::strlen(text);
  w->DrawList->PushClipRect(w->InnerRect.Min, w->InnerRect.Max, true);
  int line = 0;
  for (const char* s = begin; s < end; ++line) {
    const char* const e = ImFontCalcWordWrapPositionEx(f, fs, s, end, wrap, ImDrawTextFlags_WrapKeepBlanks);
    for (const speech::Mark& m : parsed.marks) {
      const char *const m0 = std::max(s, std::min(begin + m.begin, end)), *const m1 = std::min(e, std::min(begin + m.end, end));
      if (m0 >= m1) continue;
      const float x = at.x + ImGui::CalcTextSize(s, m0).x, y = at.y + static_cast<float>(line) * lineH, mw = ImGui::CalcTextSize(m0, m1).x;
      const ImU32 base = m.valid ? P.hot : P.danger, tint = theme::mix(P.field, base, 0.18f) | IM_COL32_A_MASK;
      w->DrawList->AddRectFilled(ImVec2(x, y), ImVec2(x + mw, y + lineH), tint, 2.0f);
      w->DrawList->AddText(ImVec2(x, y), theme::readableOn(base, tint), m0, m1);
    }
    s = *e == '\n' ? e + 1 : std::max(e, s + 1);
  }
  w->DrawList->PopClipRect();
}

// The line under the text: how to write pitch marks, or what is wrong with one; its room is the same for both, so the window
// keeps its height. At the right, how much of the text's room is used.
void hintLine(const speech::Parsed& parsed, float width) {
  const auto& P = theme::pal();
  const char* const how = i18n::tr("A number after a word raises or lowers it in semitones: high(3) low(-2). _ joins words.");
  char wrong[512] = "";
  for (const speech::Mark& m : parsed.marks)
    if (!m.valid) {
      std::string bad = std::string(text).substr(m.begin, m.end - m.begin);
      if (bad.size() > 16) {  // (whole characters)
        size_t n = 14;
        while (n > 0 && (static_cast<unsigned char>(bad[n]) & 0xC0) == 0x80) --n;
        bad = bad.substr(0, n) + "...";
      }
      std::snprintf(wrong, sizeof wrong, i18n::tr("%s is not a pitch mark (a number of semitones, -24 to 24); it is left out"), bad.c_str());
      break;
    }
  char widest[512], count[64];
  std::snprintf(widest, sizeof widest, i18n::tr("%s is not a pitch mark (a number of semitones, -24 to 24); it is left out"), "(0000000000000...");
  std::snprintf(count, sizeof count, i18n::tr("%d of %d"), static_cast<int>(std::strlen(text)), static_cast<int>(sizeof text) - 1);
  const float fs = theme::kFontCaption, cw = ImGui::GetFont()->CalcTextSizeA(fs, 1e9f, 0, count).x;
  const float room = width - cw - theme::kS3;
  ImFont* const f = ImGui::GetFont();
  const float h = std::max(f->CalcTextSizeA(fs, 1e9f, room, how).y, f->CalcTextSizeA(fs, 1e9f, room, widest).y);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImU32 bg = ImGui::GetColorU32(ImGuiCol_PopupBg) | IM_COL32_A_MASK;
  dl->AddText(f, fs, p, theme::readableOn(wrong[0] ? P.danger : P.textFaint, bg), wrong[0] ? wrong : how, nullptr, room);
  dl->AddText(f, fs, ImVec2(std::floor(p.x + width - cw) - 1, p.y), theme::readableOn(P.textFaint, bg), count);
  ImGui::Dummy(ImVec2(width, h));
  if (ui::HintHovered()) ui::Hint(i18n::tr("A comma pauses; a full stop or question mark ends a phrase. Enter previews, Ctrl+Enter adds the channel."));
}

// ---- the knobs -----------------------------------------------------------------------------------------------------

struct KnobDef {
  const char* id;
  float* v;
  ParamDesc d;
  double scale = 1;  // shown = stored * scale
  bool on = true;
};
struct KnobPanel {
  const char* title;
  std::vector<KnobDef> knobs;
};
constexpr float kKnobR = 17.0f, kPanelH = kKnobR * 2 + 4 + theme::kFontLabel * 2 + 4 + theme::kS2 * 2;

// The room a knob's name and its longest value need.
float knobNeeds(const KnobDef& k) {
  ImFont* f = ImGui::GetFont();
  float w = f->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, i18n::trParam(k.d.name)).x;
  for (double v : {k.d.min, k.d.max}) w = std::max(w, f->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, k.d.format(v).c_str()).x);
  return std::max(kKnobR * 2 + 4, std::ceil(w) + 4);
}
// Every knob of a panel gets the same room, so they stand evenly: an even number of whole pixels, so all have their middle
// on one, and what is left goes to both ends alike.
float evenCell(float w) { return std::floor(w * 0.5f) * 2; }
float cellNeeds(const KnobPanel& p) {
  float w = 0;
  for (const KnobDef& k : p.knobs) w = std::max(w, knobNeeds(k));
  return std::ceil(w * 0.5f) * 2;
}
float panelNeeds(const KnobPanel& p) { return theme::kS2 + cellNeeds(p) * static_cast<float>(p.knobs.size()); }

// One knob, its name and its value under it, in a cell of `cell` px.
bool knobCell(const KnobDef& k, float cell) {
  const auto& P = theme::pal();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  double dv = static_cast<double>(*k.v) * k.scale;
  if (!k.on) ImGui::BeginDisabled();
  ImGui::SetCursorScreenPos(ImVec2(std::round(p.x + cell * 0.5f - kKnobR), p.y));
  const bool ch = ui::Knob(k.id, &dv, k.d, kKnobR, nullptr, false);
  if (ch) *k.v = static_cast<float>(dv / k.scale);
  if (!panelsNow.empty()) panelsNow.back().knobs.push_back((ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImFont* f = ImGui::GetFont();
  const std::string name = i18n::trParam(k.d.name), val = k.d.format(dv);
  float y = p.y + kKnobR * 2 + 4;
  for (const auto& [t, col] : {std::pair<const std::string*, ImU32>{&name, P.textDim}, {&val, P.text}}) {
    const float w = f->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, t->c_str()).x;
    dl->AddText(f, theme::kFontLabel, ImVec2(std::round(p.x + (cell - w) * 0.5f), y), ImGui::GetColorU32(col), t->c_str());
    fits(*t, w, cell);
    y += theme::kFontLabel + 3;
  }
  if (!k.on) ImGui::EndDisabled();
  return ch;
}

// A panel of knobs `width` px wide, its caption over it (with a button at the caption's right end when `button`).
bool knobPanel(App& a, const KnobPanel& p, float width, float capH, const std::function<float()>& button = {}) {
  const auto& P = theme::pal();
  const ImVec2 c0 = ImGui::GetCursorScreenPos();
  float used = 0;
  if (button) {
    used = button() + theme::kS2;
    ImGui::SetCursorScreenPos(c0);
  }
  caption(a, p.title, width - used, capH);
  const ImVec2 p0(c0.x, c0.y + capH + theme::kS1 + 2);
  ImGui::GetWindowDrawList()->AddRectFilled(p0, ImVec2(p0.x + width, p0.y + kPanelH), P.surface800, theme::radiusSm());
  panelsNow.push_back({p.title, p0.x, p0.x + width, {}});
  const float n = static_cast<float>(p.knobs.size()), cell = evenCell((width - theme::kS2) / n);
  float x = p0.x + std::floor((width - cell * n) * 0.5f);
  bool ch = false;
  for (const KnobDef& k : p.knobs) {
    ImGui::SetCursorScreenPos(ImVec2(x, p0.y + theme::kS2));
    ch |= knobCell(k, cell);
    x += cell;
  }
  ImGui::SetCursorScreenPos(c0);
  ImGui::Dummy(ImVec2(width, capH + theme::kS1 + 2 + kPanelH));
  return ch;
}

// ---- the last preview ----------------------------------------------------------------------------------------------

// The waveform, with the play position while it plays; every word stands under its place, as long as most of them have the
// room, else marks at the bottom show where the words begin. These are the slices the added sample gets.
void waveform(App& a, float width, float height) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p0 = ImGui::GetCursorScreenPos(), p1(p0.x + width, p0.y + height);
  dl->AddRectFilled(p0, p1, P.well, theme::radiusSm());
  if (lastRender.empty()) {
    const char* t = i18n::tr("Preview to see the speech here");
    const ImVec2 ts = ImGui::CalcTextSize(t);
    dl->AddText(ImVec2(std::round(p0.x + (width - ts.x) * 0.5f), std::round(p0.y + (height - ts.y) * 0.5f)), theme::readableOn(P.textFaint, P.well), t);
    ImGui::Dummy(ImVec2(width, height));
    return;
  }
  const size_t n = lastRender.size(), words = std::min(lastWords.size(), lastStarts.size());
  const float x0 = p0.x + 6, span = width - 12, wordY = p1.y - theme::kFontLabel - 6;
  auto xOf = [&](int64_t s) { return x0 + static_cast<float>(static_cast<double>(s) / static_cast<double>(n)) * span; };
  ImFont* f = ImGui::GetFont();
  auto room = [&](size_t k) {
    const float to = k + 1 < words ? xOf(lastStarts[k + 1]) : p1.x - 3;
    return xOf(lastStarts[k]) + 5 + f->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, lastWords[k].c_str()).x + 3 < to;
  };
  size_t have = 0;
  for (size_t k = 0; k < words; ++k) have += room(k);
  const bool named = words > 0 && have * 5 >= words * 3;
  float peak = 1e-6f;
  for (float s : lastRender) peak = std::max(peak, std::fabs(s));
  const float top = p0.y + 5, bottom = wordY - 3, mid = std::round((top + bottom) * 0.5f), half = (bottom - top) * 0.5f;
  const int cols = std::max(1, static_cast<int>(span));
  const ImU32 col = renderStale ? theme::mix(P.well, P.textFaint, 0.6f) | IM_COL32_A_MASK : P.hot;
  for (int x = 0; x < cols; ++x) {
    const size_t a0 = n * static_cast<size_t>(x) / static_cast<size_t>(cols), a1 = std::max(a0 + 1, n * static_cast<size_t>(x + 1) / static_cast<size_t>(cols));
    float lo = 0, hi = 0;
    for (size_t i = a0; i < a1 && i < n; ++i) lo = std::min(lo, lastRender[i]), hi = std::max(hi, lastRender[i]);
    const float y0 = mid - hi / peak * half, y1 = mid - lo / peak * half, cx = x0 + static_cast<float>(x) + 0.5f;
    dl->AddLine(ImVec2(cx, y0), ImVec2(cx, std::max(y1, y0 + 1)), col);
  }
  const ImU32 ink = theme::readableOn(P.textDim, P.well);
  float last = -1e9f;
  for (size_t k = 0; k < words; ++k) {
    const float x = std::round(xOf(lastStarts[k])) + 0.5f;
    if (named) {
      dl->AddLine(ImVec2(x, p0.y + 4), ImVec2(x, p1.y - 4), theme::withAlpha(ink, 0.55f));
      if (room(k)) dl->AddText(f, theme::kFontLabel, ImVec2(std::round(x + 4.5f), wordY), ink, lastWords[k].c_str());
    } else if (x - last >= 5) {
      dl->AddLine(ImVec2(x, p1.y - 12), ImVec2(x, p1.y - 3), theme::withAlpha(ink, 0.8f));
      last = x;
    }
  }
  if (previewPlaying(a)) {
    const float t = static_cast<float>((a.now - previewStart) / std::max(1e-3, previewSeconds));
    const float x = std::round(x0 + t * span) + 0.5f;
    dl->AddLine(ImVec2(x, p0.y + 2), ImVec2(x, p1.y - 2), P.playhead, 1.0f);
  }
  ImGui::Dummy(ImVec2(width, height));
}

bool wide = true;  // the voice list has its room (else one column)

}  // namespace

void open(App&) { wantOpen = true; }

namespace {
bool devPending = false, devPreview = false, devAdd = false;
int fitFrame = -1;
std::string devStyle, devText;
}  // namespace
void devSet(const std::string& st, const std::string& t, bool pv, bool add) {
  wantOpen = true;
  devPending = true, devStyle = st, devText = t, devPreview = pv, devAdd = add;
}

// A text field being typed in keeps its own copy: it reads the new text.
static void devReloadField() {
  ImGuiContext& g = *ImGui::GetCurrentContext();
  if (g.ActiveId != 0 && g.InputTextState.ID == g.ActiveId) g.InputTextState.ReloadUserBufAndMoveToEnd();
}
void devClear() {
  text[0] = 0;
  devReloadField();
  renderStale = true;
}
void devPick(int eng, int voiceNo) {
  engine = eng == 1 ? 1 : 2;
  const auto& vs = speech::voices();
  if (voiceNo >= 0 && voiceNo < static_cast<int>(vs.size())) chooseVoice(voiceNo);
  renderStale = true;
}
void devState(int frame) {
  std::printf("speechstate frame %d: engine %d column %d %s\n", frame, engine, wide ? 0 : 1, speech::voiceLine(voiceNow()).c_str());
  std::fflush(stdout);
}
void devFit(int frame) {
  const bool shown = fitFrame >= ImGui::GetFrameCount() - 1;
  int cut = 0;
  for (const FitText& f : fitNow) cut += f.need > f.have + 0.5f;
  std::printf("speechfit frame %d: shown %d texts %zu cut %d text %zu bytes\n", frame, shown ? 1 : 0, shown ? fitNow.size() : 0, shown ? cut : 0, std::strlen(text));
  if (shown)
    for (const FitText& f : fitNow)
      if (f.need > f.have + 0.5f) std::printf("  cut \"%s\" needs %.0f has %.0f\n", f.text.c_str(), static_cast<double>(f.need), static_cast<double>(f.have));
  if (shown)
    for (const FitPanel& p : panelsNow) {  // the room before the first knob's middle, from knob to knob, and after the last
      std::printf("speechknobs frame %d %s:", frame, p.title.c_str());
      float at = p.x0;
      for (float x : p.knobs) std::printf(" %.1f", static_cast<double>(x - at)), at = x;
      std::printf(" %.1f\n", static_cast<double>(p.x1 - at));
    }
  if (shown)
    std::printf("speechplay frame %d: at %.1f,%.1f size %.1fx%.1f face %08x beside it %08x %.1f high\n", frame, static_cast<double>(playFace.p0.x), static_cast<double>(playFace.p0.y),
                static_cast<double>(playFace.p1.x - playFace.p0.x), static_cast<double>(playFace.p1.y - playFace.p0.y), playFace.face, resetFace.face,
                static_cast<double>(resetFace.p1.y - resetFace.p0.y));
  std::fflush(stdout);
}

void draw(App& a) {
  if (wantOpen) {
    loadVoice(a);
    if (!ImGui::IsPopupOpen("###speech")) ImGui::OpenPopup("###speech");  // (open already: it stays where it is)
    wantOpen = false;
  }
  if (devPending) {
    devPending = false;
    if (!devStyle.empty()) style = speech::styleFromId(devStyle);
    if (!devText.empty()) std::snprintf(text, sizeof text, "%s", devText.c_str()), devReloadField();
    renderStale = true;
    if (devPreview) preview(a);
  }
  // The list needs its width beside the rest, and its height; a smaller window gets one column.
  constexpr float kListW = 184, kRightW = 676;
  const ImVec2 pad = ImGui::GetStyle().WindowPadding, area = ui::DialogArea();
  const float bar = ImGui::GetStyle().ScrollbarSize;
  const float title = ImGui::GetFrameHeight();
  wide = area.x >= kListW + theme::kS4 + kRightW + bar + pad.x * 2 && area.y >= title + pad.y * 2 + kCapH + theme::kS1 + ImGui::GetFrameHeight() + theme::kS2 + listNeeds();
  const float lines = area.y >= (wide ? 470.0f : 560.0f) ? 5.0f : 3.0f;  // of text: fewer in a low window, so more of the rest shows
  const float W = wide ? kRightW : std::max(200.0f, std::min(kRightW, area.x - pad.x * 2 - bar));
  ui::PlaceNextDialog(ImVec2(0, 0));
  bool keep = true;
  if (!ImGui::BeginPopupModal((std::string(i18n::tr("Speech")) + "###speech").c_str(), &keep, ImGuiWindowFlags_AlwaysAutoResize)) {
    if (previewStart >= 0) previewStart = -1;
    return;
  }
  fitNow.clear(), panelsNow.clear();
  fitFrame = ImGui::GetFrameCount();
  const auto& P = theme::pal();
  const ImGuiIO& io = ImGui::GetIO();
  const bool any = text[0] != 0;
  const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);  // no type-in box on top
  const bool enter = focused && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
  const bool modEnter = enter && (io.KeyCtrl || io.KeySuper);
  using i18n::N_;

  const ImVec2 origin = ImGui::GetCursorScreenPos();
  if (wide) ImGui::SetCursorScreenPos(ImVec2(origin.x + kListW + theme::kS4, origin.y));
  ImGui::BeginGroup();
  // What the row of buttons needs; a window too narrow for it has the reset above, in the body.
  const float play = ImGui::GetFrameHeight(), padX = ImGui::GetStyle().FramePadding.x * 2 + theme::kS2;
  auto button = [&](const char* t, float least) { return std::max(least, std::ceil(ImGui::CalcTextSize(i18n::tr(t)).x + padX)); };
  const float closeW = button("Close", W < 420 ? 0 : 104), addW = button("Add channel", W < 420 ? 0 : 112), resetW = button("Reset to voice defaults", 0);
  const bool resetBelow = play + theme::kS2 * 3 + resetW + closeW + addW <= W;
  auto resetButton = [&] {
    buttonFits(i18n::tr("Reset to voice defaults"), resetW);
    const ui::FaceMark mark = ui::markFace(ImGui::GetWindowDrawList());
    const bool hit = ui::TextButton(i18n::tr("Reset to voice defaults"), false, resetW, "The chosen voice's own settings");
    resetFace = drawnFace(mark);
    if (hit) {
      voice.ringRatio = 0, tuneRatio = 1;
      chooseVoice(voiceIx);
      saveVoice(a);
    }
  };

  // K-487: everything above the buttons scrolls when there is no room for it, so Close and Add channel stay whole.
  ui::BeginDialogBody("##speechbody");
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(theme::kS2, 0));
  if (!wide) {
    caption(a, "Voice", W);
    gap(theme::kS1);
    static const char* const names[] = {N_("New"), N_("Classic")};
    const float ew = std::max(140.0f, choiceNeeds(names, 2));
    const ImVec2 at = ImGui::GetCursorScreenPos();
    engineRow(a, ew);
    ImGui::SetCursorScreenPos(ImVec2(at.x + ew + theme::kS2, at.y));
    voiceMenu(a, W - ew - theme::kS2);
    gap(theme::kS2 + 2);
  }

  // Text
  caption(a, "Text", W);
  gap(theme::kS1);
  if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
  ImGui::PushStyleColor(ImGuiCol_FrameBg, P.field);
  // Enter previews and Ctrl/Cmd+Enter adds the channel (handled below for the whole dialog), so
  // neither may leave a new line in the text: the field takes Enter as "done", and the line a
  // modified Enter inserts is taken back.
  static std::string before;
  if (modEnter) before = text;
  textField(speech::parse(text, engine), W, std::round(ImGui::GetTextLineHeight() * lines + ImGui::GetStyle().FramePadding.y * 2));
  if (modEnter) std::snprintf(text, sizeof text, "%s", before.c_str());
  gap(theme::kS1);
  hintLine(speech::parse(text, engine), W);
  gap(theme::kS2);

  // The channel's name and, beside it when there is room, the style: the voice's own line, every word on one note
  // (melodies with pitch marks), or random
  {
    static const char* const names[] = {N_("Natural"), N_("Sing (one note)"), N_("Random")};
    static const char* const tips[] = {N_("The voice's own rise and fall, with the pitch marks added"),
                                       N_("Every word on the voice's pitch plus its mark: write a melody with the marks"),
                                       N_("Each word a few semitones up or down")};
    const char *const nl = i18n::tr("Channel name"), *const sl = i18n::tr("Style");
    const float nw = std::ceil(ImGui::CalcTextSize(nl).x) + theme::kS2, sw = std::ceil(ImGui::CalcTextSize(sl).x) + theme::kS2, cw = choiceNeeds(names, 3);
    const bool one = nw + 160 + theme::kS3 + sw + cw <= W;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float rowH = ImGui::GetFrameHeight();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textDim), "%s", nl);
    const bool under = !one && W - nw < 120;
    ImGui::SetCursorScreenPos(under ? ImVec2(at.x, at.y + rowH) : ImVec2(at.x + nw, at.y));
    ImGui::SetNextItemWidth(one ? W - nw - theme::kS3 - sw - cw : under ? W : W - nw);
    ImGui::InputTextWithHint("##speechname", speech::nameFromText(text).c_str(), channelName, sizeof channelName);
    ImVec2 st(at.x + W - cw - sw, at.y);
    if (!one) st = ImVec2(at.x, at.y + rowH * (under ? 2.0f : 1.0f) + theme::kS2);
    ImGui::SetCursorScreenPos(st);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textDim), "%s", sl);
    const bool below = !one && W - sw < cw;
    ImGui::SetCursorScreenPos(below ? ImVec2(st.x, st.y + rowH) : ImVec2(st.x + sw, st.y));
    int k = static_cast<int>(style);
    if (choiceRow("speechstyle", N_("Style"), names, 3, &k, one ? cw : below ? W : W - sw, tips)) {
      style = static_cast<speech::Style>(k), renderStale = true;
      saveVoice(a);
    }
    ImGui::SetCursorScreenPos(at);
    ImGui::Dummy(ImVec2(W, st.y - at.y + rowH * (below ? 2.0f : 1.0f)));
  }
  ImGui::PopStyleColor();
  gap(theme::kS2 + 2);

  // The knobs: the voice's defaults are the knobs' defaults (double-click, right-click Reset)
  const speech::Voice& base = speech::voices()[static_cast<size_t>(voiceIx)];
  const bool isNew = engine == 2, tuned = isNew && voice.ringRatio > 0;
  using PK = ParamKind;
  using PS = ParamScale;
  KnobPanel shape{N_("Shape"),
                  {{"##pitch", &voice.pitch, {"Pitch", "Hz", 50, 400, base.pitch, PK::Continuous, PS::Log, {}}},
                   {"##speed", &voice.speed, {"Speed", "times", 0.5, 2.0, base.speed, PK::Continuous, PS::Linear, {}}},
                   {"##into", &voice.intonation, {"Intonation", "%", 0, 1, base.intonation, PK::Continuous, PS::Linear, {}}},
                   {"##size", &voice.formant, {"Voice size", "times", 0.75, 1.35, base.formant, PK::Continuous, PS::Linear, {}}}}};
  KnobPanel throat{N_("Throat"),
                   {{"##breath", &voice.breath, {"Breath", "%", 0, 1, base.breath, PK::Continuous, PS::Linear, {}}},
                    {"##vib", &voice.vibrato, {"Vibrato", "ct", 0, 100, base.vibrato * 100.0, PK::Continuous, PS::Linear, {}}, 100},  // cents on the knob, semitones in the voice
                    {"##age", &voice.age, {"Age", "%", 0, 1, base.age, PK::Continuous, PS::Linear, {}}, 1, isNew},
                    {"##rough", &voice.rough, {"Roughness", "%", 0, 1, base.rough, PK::Continuous, PS::Linear, {}}, 1, isNew}}};
  KnobPanel robot{N_("Robot"), {{"##robot", &voice.robot, {"Robot", "%", 0, 1, base.robot, PK::Continuous, PS::Linear, {}}}}};
  if (tuned) robot.knobs.push_back({"##ringratio", &voice.ringRatio, {"Ring", "times", 0.25, 4, 1, PK::Continuous, PS::Log, {}}});
  else robot.knobs.push_back({"##ring", &voice.ring, {"Ring", "Hz", 10, 400, base.ring, PK::Continuous, PS::Log, {}}});
  const float tuneW = std::ceil(ImGui::CalcTextSize(i18n::tr("Ring in tune")).x) + theme::kS2 * 2;
  // The switch over the robot's knobs: at the right end of the caption, whose room it gives back.
  float robotW = 0;
  auto tune = [&]() -> float {
    const ImVec2 c = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(c.x + robotW - tuneW, c.y));
    if (!isNew) ImGui::BeginDisabled();
    buttonFits(i18n::tr("Ring in tune"), tuneW);
    if (ui::TextButton(i18n::tr("Ring in tune"), tuned, tuneW, "The ring follows the pitch, so a robot sings in tune")) {
      if (tuned) tuneRatio = voice.ringRatio, voice.ringRatio = 0;
      else voice.ringRatio = tuneRatio;
      renderStale = true;
      saveVoice(a);
    }
    if (!isNew) ImGui::EndDisabled();
    return tuneW;
  };
  const float capH = ImGui::GetFrameHeight();
  const float ns = panelNeeds(shape), nt = panelNeeds(throat);
  const float nr = std::max(panelNeeds(robot), a.fontBold->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, i18n::tr("Robot")).x + theme::kS3 + tuneW);
  bool changed = false;
  const ImVec2 k0 = ImGui::GetCursorScreenPos();
  if (const float spare = W - ns - nt - nr - theme::kS3 * 2; spare >= 0) {  // three in a row, the spare room shared by their knobs
    // All ten knobs get the same room where that is enough for each; else every panel shares out its own.
    const float per = spare / 10, one = (W - theme::kS3 * 2 - theme::kS2 * 3) / 10;
    const bool alike = one >= std::max({cellNeeds(shape), cellNeeds(throat), cellNeeds(robot)}) && one * 2 + theme::kS2 >= nr;
    const float ws = evenCell(alike ? one * 4 + theme::kS2 : ns + per * 4), wt = evenCell(alike ? one * 4 + theme::kS2 : nt + per * 4);
    changed |= knobPanel(a, shape, ws, capH);
    ImGui::SetCursorScreenPos(ImVec2(k0.x + ws + theme::kS3, k0.y));
    changed |= knobPanel(a, throat, wt, capH);
    ImGui::SetCursorScreenPos(ImVec2(k0.x + ws + wt + theme::kS3 * 2, k0.y));
    robotW = W - ws - wt - theme::kS3 * 2;
    changed |= knobPanel(a, robot, robotW, capH, tune);
  } else {
    if (const float two = W - ns - nt - theme::kS3; two >= 0) {
      const float ws = evenCell(ns + two * 0.5f);
      changed |= knobPanel(a, shape, ws, kCapH);
      ImGui::SetCursorScreenPos(ImVec2(k0.x + ws + theme::kS3, k0.y));
      changed |= knobPanel(a, throat, W - ws - theme::kS3, kCapH);
    } else {
      changed |= knobPanel(a, shape, W, kCapH);
      gap(theme::kS2);
      changed |= knobPanel(a, throat, W, kCapH);
    }
    gap(theme::kS2);
    robotW = W;
    changed |= knobPanel(a, robot, W, capH, tune);
  }
  if (changed) renderStale = true;
  if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && renderStale) saveVoice(a);
  gap(theme::kS2 + 2);

  // The last preview
  char len[32] = "";
  if (!lastRender.empty()) std::snprintf(len, sizeof len, "%.2f s", static_cast<double>(lastRender.size()) / kRate);
  caption(a, "Preview", W, kCapH, len);
  gap(theme::kS1);
  waveform(a, W, 78);
  if (!resetBelow) {
    gap(theme::kS2);
    resetButton();
  }
  ImGui::PopStyleVar();
  ui::EndDialogBody();

  // Actions: play / stop and reset on the left, Close and Add channel on the right
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(theme::kS2, 0));
  gap(theme::kS3);
  const ImVec2 f0 = ImGui::GetCursorScreenPos();
  if (!any) ImGui::BeginDisabled();
  const bool playing = previewPlaying(a);
  const ui::FaceMark mark = ui::markFace(ImGui::GetWindowDrawList());
  const bool playHit = ui::TextButton("##speechplay", playing, play, playing ? "Stop the preview" : "Preview (Enter)");  // the face of the buttons beside it, lit while it plays
  playFace = drawnFace(mark);
  if (playing) a11ytree::states(a11y::state::Pressed);
  {
    const ImVec2 mid(std::round((playFace.p0.x + playFace.p1.x) * 0.5f), std::round((playFace.p0.y + playFace.p1.y) * 0.5f));
    const auto& P = theme::pal();
    const ImU32 ink = playing ? ui::inkOnDrawn(mark, playFace.p0, playFace.p1, P.hot, P.surface900, 3.0f) : P.text;
    ui::drawIcon(ImGui::GetWindowDrawList(), playing ? ui::Icon::Stop : ui::Icon::Play, mid, std::round(play * 0.56f), ImGui::GetColorU32(ink));
  }
  if (playHit) {
    if (playing) stopPreview(a);
    else preview(a);
  }
  if (!any) ImGui::EndDisabled();
  if (resetBelow) {
    ImGui::SetCursorScreenPos(ImVec2(f0.x + play + theme::kS2, f0.y));
    resetButton();
  }
  fits("the row of buttons", play + theme::kS2 * 2 + closeW + addW + (resetBelow ? resetW + theme::kS2 : 0), W);
  buttonFits(i18n::tr("Close"), closeW), buttonFits(i18n::tr("Add channel"), addW);
  ImGui::SetCursorScreenPos(ImVec2(f0.x + W - closeW - addW - theme::kS2, f0.y));
  if (ui::TextButton(i18n::tr("Close"), false, closeW)) {
    stopPreview(a);
    ImGui::CloseCurrentPopup();
  }
  ImGui::SetCursorScreenPos(ImVec2(f0.x + W - addW, f0.y));
  const bool add = ui::PrimaryButton(i18n::tr("Add channel"), addW, "Adds a sampler channel playing the speech (Ctrl+Enter)", any);
  ImGui::PopStyleVar();
  ImGui::EndGroup();
  if (wide) {  // the voices, as high as all of it
    const float h = ImGui::GetItemRectSize().y;
    ImGui::SetCursorScreenPos(origin);
    ImGui::BeginGroup();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(theme::kS2, 0));
    caption(a, "Voice", kListW);
    gap(theme::kS1);
    engineRow(a, kListW);
    gap(theme::kS2);
    voiceList(a, kListW, std::max(listNeeds(), origin.y + h - ImGui::GetCursorScreenPos().y));
    ImGui::PopStyleVar();
    ImGui::EndGroup();
  }

  const bool devAddNow = devAdd;
  devAdd = false;
  if (any && (add || modEnter || devAddNow)) {
    saveVoice(a);
    addChannel(a);
  } else if (any && enter) {
    preview(a);
  } else if (focused && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    stopPreview(a);
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

bool devPlaying(const App& a) { return previewPlaying(a); }

}  // namespace gl::speechui
