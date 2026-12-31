// Gridline — K-102: the melody generator's phrase card (see MelodyUi.h).
#include "MelodyUi.h"
#include "HarmonyUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../../third_party/imgui/imgui.h"
#include "../core/Harmony.h"
#include "../core/I18n.h"
#include "../core/Melody.h"
#include "../core/SongTools.h"
#include "../core/StepNotes.h"
#include "App.h"
#include "Theme.h"
#include "Widgets.h"

namespace gl::melodyui {

namespace {

struct Card {
  bool open = false;
  ObjectId pat = kNoId, chan = kNoId;
  melody::Settings set;
  melody::Settings madeFor;  // the settings the idea was made with
  uint64_t madeRev = 0;      // the document revision it was made at
  bool replace = true;       // Keep replaces the channel's notes in the stretch (off: adds)
  std::vector<Note> idea;
  melody::Context cx;
  bool focus = false;
} C;

const melody::Settings kDefaults{};

std::string noteName(int p) {
  static const char* const n[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  char b[12];
  std::snprintf(b, sizeof b, "%s%d", n[((p % 12) + 12) % 12], p / 12 - 1);
  return b;
}

// The stretch: the pattern's length where it sits in the song; the lane's chords over it (pattern time).
// at: harmonyui::patternOrigin; keyAt: patternAt (K-477 H0)
melody::Context contextFor(const Song& s, const Pattern& p, Tick at, Tick keyAt) {
  melody::Context cx;
  cx.start = 0;
  cx.end = std::max<Tick>(s.patternBarTicks(p), s.patternLength(p));
  cx.ppq = s.ppq;
  cx.beat = std::max<Tick>(1, s.patternBeatTicks(p));
  cx.bar = std::max<Tick>(cx.beat, s.patternBarTicks(p));
  const ops::KeyAt k = ops::keyAt(s, keyAt);
  cx.keyRoot = k.found() ? k.root : 0;
  cx.keyScale = k.found() ? std::max(1, k.scale) : 1;
  for (const harmony::Span& sp : harmony::resolvedChords(s.harmony)) {
    const Tick a0 = sp.start - at, a1 = sp.end - at;
    if (a1 <= cx.start || a0 >= cx.end) continue;
    melody::ChordSpan c;
    c.start = std::max(cx.start, a0);
    c.end = std::min(cx.end, a1);
    c.root = sp.chord->spell.root;
    const auto pcs = harmony::pitchClasses(sp.chord->spell);
    for (size_t i = 0; i < 12; ++i) c.tones[i] = pcs[i];
    c.third = pcs[static_cast<size_t>((c.root + 4) % 12)] ? (c.root + 4) % 12 : pcs[static_cast<size_t>((c.root + 3) % 12)] ? (c.root + 3) % 12 : -1;
    cx.chords.push_back(c);
  }
  return cx;
}

void remake(App& a) {
  const Song& s = a.doc.song();
  const Pattern* p = s.pattern(C.pat);
  if (!p) return;
  if (!C.idea.empty() && C.madeFor == C.set && C.madeRev == a.doc.revision()) return;
  C.cx = contextFor(s, *p, harmonyui::patternOrigin(a, p->id), harmonyui::patternAt(a, p->id));
  C.idea = melody::generate(C.cx, C.set);
  C.madeFor = C.set;
  C.madeRev = a.doc.revision();
}

void keep(App& a) {
  const Song& s = a.doc.song();
  const Pattern* p = s.pattern(C.pat);
  if (!p || C.idea.empty()) return;
  std::vector<Note> notes = stepnotes::view(s, *p, C.chan);
  if (C.replace)
    notes.erase(std::remove_if(notes.begin(), notes.end(), [&](const Note& n) { return n.start >= C.cx.start && n.start < C.cx.end; }), notes.end());
  notes.insert(notes.end(), C.idea.begin(), C.idea.end());
  std::stable_sort(notes.begin(), notes.end(), [](const Note& x, const Note& y) { return x.start != y.start ? x.start < y.start : x.pitch < y.pitch; });
  stepnotes::write(a.doc, C.pat, C.chan, std::move(notes), "keep the melody");
  a.syncEngine();
  C.open = false;
  C.idea.clear();
}

// One labelled row on the card's grid: the label column, then the control in the rest.
constexpr float kLabelW = 92;
void rowLabel(const char* label) {
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::vec(theme::pal().textDim), "%s", i18n::tr(label));
  ImGui::SameLine(kLabelW);
}

// A 0..1 slider shown as a percentage; right-click: reset, or the common steps.
void percentRow(const char* label, const char* id, double* v, double def, const char* hint) {
  rowLabel(label);
  float f = static_cast<float>(*v * 100.0);
  ImGui::SetNextItemWidth(-1);
  if (ImGui::SliderFloat(id, &f, 0.0f, 100.0f, "%.0f %%")) *v = std::clamp(static_cast<double>(f) / 100.0, 0.0, 1.0);
  ui::Hint(hint);
  if (ImGui::BeginPopupContextItem()) {
    if (ImGui::MenuItem(i18n::tr("Reset"))) *v = def;
    ImGui::Separator();
    for (int k : {0, 25, 50, 75, 100}) {
      char b[16];
      std::snprintf(b, sizeof b, "%d %%", k);
      if (ImGui::MenuItem(b, nullptr, std::lround(*v * 100) == k)) *v = k / 100.0;
    }
    ImGui::EndPopup();
  }
}

// One of n as a segmented row; right-click lists them (and Reset).
template <class E>
void choiceRow(const char* label, const char* id, E* v, E def, const char* const* names, int n, const char* hint) {
  rowLabel(label);
  int i = static_cast<int>(*v);
  const float w = std::floor((ImGui::GetContentRegionAvail().x - static_cast<float>(n - 1) * 2.0f) / static_cast<float>(n));
  if (ui::Segmented(id, names, n, &i, w)) *v = static_cast<E>(i);
  ui::Hint(hint);
  if (ImGui::BeginPopupContextItem(id)) {
    if (ImGui::MenuItem(i18n::tr("Reset"))) *v = def;
    ImGui::Separator();
    for (int k = 0; k < n; ++k)
      if (ImGui::MenuItem(i18n::tr(names[k]), nullptr, static_cast<int>(*v) == k)) *v = static_cast<E>(k);
    ImGui::EndPopup();
  }
}

// The strip: the chords of the stretch over a little roll of the idea (as ghosts until Keep).
void strip(App& a, float h) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x;
  const ImVec2 p1(p0.x + w, p0.y + h);
  ImGui::Dummy(ImVec2(w, h));
  dl->AddRectFilled(p0, p1, P.surface900, 3.0f);
  dl->AddRect(p0, p1, P.line, 3.0f);
  const float chordH = 16;
  const Tick len = std::max<Tick>(1, C.cx.end - C.cx.start);
  auto xOf = [&](Tick t) { return p0.x + 4 + (w - 8) * static_cast<float>(t - C.cx.start) / static_cast<float>(len); };
  for (const melody::ChordSpan& c : C.cx.chords) {
    const float x0 = std::round(xOf(c.start)) + 1, x1 = std::round(xOf(c.end)) - 1;
    if (x1 - x0 < 4) continue;
    dl->AddRectFilled(ImVec2(x0, p0.y + 3), ImVec2(x1, p0.y + chordH), P.surface700, 2.0f);
    // the chord's symbol: the lane's chord at that place
    const Tick at = harmonyui::patternOrigin(a, C.pat) + c.start;
    if (const HarmonyChord* hc = harmony::chordAt(a.doc.song().harmony, at)) {
      const std::string sym = hc->symbol();
      ImGui::PushClipRect(ImVec2(x0, p0.y), ImVec2(x1, p0.y + chordH + 1), true);
      dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(x0 + 4, theme::textTop(a.fontRegular, theme::kFontLabel, p0.y + 3, chordH - 3)), P.text, sym.c_str());
      ImGui::PopClipRect();
    }
  }
  if (C.idea.empty()) {
    const char* t = i18n::tr("No notes: widen the range or raise Density");
    dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(p0.x + 8, p0.y + chordH + 8), P.textFaint, t);
    return;
  }
  const float r0 = p0.y + chordH + 4, r1 = p1.y - 4;
  const int lo = C.set.low, hi = std::max(C.set.low + 1, C.set.high);
  const float rowH = std::max(1.0f, (r1 - r0) / static_cast<float>(hi - lo + 1));
  const ImU32 fill = theme::litRole(theme::role::kSelect, 0.45f), rim = theme::litRole(theme::role::kSelect, 0.95f);
  for (const Note& n : C.idea) {
    const float y = std::round(r1 - static_cast<float>(n.pitch - lo + 1) * rowH);
    const ImVec2 a0(std::round(xOf(n.start)), y), a1(std::max(a0.x + 2, std::round(xOf(n.start + n.length)) - 1), y + std::max(2.0f, std::round(rowH)));
    dl->AddRectFilled(a0, a1, fill, 1.0f);
    dl->AddRect(a0, a1, rim, 1.0f);
  }
}

}  // namespace

void open(App& a) {
  const Song& s = a.doc.song();
  // the pattern and channel shown; else the song's first (a new Clips set has none selected yet)
  ObjectId pat = s.pattern(a.curPattern) ? a.curPattern : (!s.patterns.empty() ? s.patterns.front().id : kNoId);
  ObjectId chan = s.channel(a.selChannel) ? a.selChannel : (!s.channels.empty() ? s.channels.front().id : kNoId);
  if (pat == kNoId || chan == kNoId) {
    a.notify("Add an instrument and a pattern first", true);
    return;
  }
  C.open = true;
  C.focus = true;
  C.pat = pat;
  C.chan = chan;
  C.idea.clear();
}

void close() {
  C.open = false;
  C.idea.clear();
}

bool isOpen() { return C.open; }

const std::vector<Note>* ghosts(ObjectId pattern, ObjectId channel) {
  return C.open && pattern == C.pat && channel == C.chan && !C.idea.empty() ? &C.idea : nullptr;
}

void drawWindow(App& a) {
  if (!C.open) return;
  const Song& s = a.doc.song();
  const Pattern* pt = s.pattern(C.pat);
  const Channel* ch = s.channel(C.chan);
  if (!pt || !ch) {
    close();
    return;
  }
  remake(a);
  ImGui::SetNextWindowSize(ImVec2(440, 0), ImGuiCond_Always);
  if (C.focus) {
    ImGui::SetNextWindowFocus();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    C.focus = false;
  }
  bool open = true;
  const std::string title = std::string(i18n::tr("Melody")) + "  \xC2\xB7  " + ch->name + "  \xC2\xB7  " + pt->name + "###melodycard";
  if (!ImGui::Begin(title.c_str(), &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings)) {
    ImGui::End();
    if (!open) close();
    return;
  }
  ui::KeepWindowInViewport();
  strip(a, 96);
  ImGui::Dummy(ImVec2(0, 4));
  melody::Settings& st = C.set;
  {  // Range: the low and the high note, each a combo
    rowLabel("Range");
    const float cw = std::floor((ImGui::GetContentRegionAvail().x - 6) * 0.5f);
    const std::string lo = noteName(st.low), hi = noteName(st.high);
    if (ui::BeginCombo("##mlo", lo.c_str(), cw)) {
      for (int p = 24; p <= 108; ++p)
        if (p < st.high - 4 && ImGui::Selectable(noteName(p).c_str(), st.low == p)) st.low = p;
      ImGui::EndCombo();
    }
    ui::Hint("The lowest note of the melody");
    ImGui::SameLine(0, 6);
    if (ui::BeginCombo("##mhi", hi.c_str(), cw)) {
      for (int p = 28; p <= 120; ++p)
        if (p > st.low + 4 && ImGui::Selectable(noteName(p).c_str(), st.high == p)) st.high = p;
      ImGui::EndCombo();
    }
    ui::Hint("The highest note of the melody");
    if (ImGui::BeginPopupContextItem("##mrange")) {
      if (ImGui::MenuItem(i18n::tr("Reset"))) st.low = kDefaults.low, st.high = kDefaults.high;
      if (ImGui::MenuItem(i18n::tr("Low (C3 to C5)"))) st.low = 48, st.high = 72;
      if (ImGui::MenuItem(i18n::tr("Middle (C4 to C6)"))) st.low = 60, st.high = 84;
      if (ImGui::MenuItem(i18n::tr("High (C5 to C7)"))) st.low = 72, st.high = 96;
      ImGui::EndPopup();
    }
  }
  static const char* const rhythms[] = {"Straight", "Swing", "Syncopated", "Dotted", "Triplet"};
  choiceRow("Rhythm", "##mrhythm", &st.rhythm, kDefaults.rhythm, rhythms, 5, "The rhythm family the notes are made of");
  percentRow("Density", "##mdensity", &st.density, kDefaults.density, "How many notes: one a bar at 0 %, sixteenths at 100 %");
  static const char* const lengths[] = {"Short", "Mixed", "Long"};
  choiceRow("Length", "##mlength", &st.length, kDefaults.length, lengths, 3, "How long the notes ring against their step");
  static const char* const contours[] = {"Arch", "Rise", "Fall", "Wave", "Free"};
  choiceRow("Contour", "##mcontour", &st.contour, kDefaults.contour, contours, 5, "The shape the melody follows within its range");
  {
    static const char* const phrases[] = {"1 bar", "2 bars", "4 bars", "8 bars"};
    int ph = st.phraseBars <= 1 ? 0 : st.phraseBars <= 2 ? 1 : st.phraseBars <= 4 ? 2 : 3;
    rowLabel("Phrase");
    const float w = std::floor((ImGui::GetContentRegionAvail().x - 6) / 4.0f);
    if (ui::Segmented("##mphrase", phrases, 4, &ph, w)) st.phraseBars = 1 << ph;
    ui::Hint("How long a phrase runs before it breathes (ends on a held note and a rest)");
    if (ImGui::BeginPopupContextItem("##mphrase")) {
      if (ImGui::MenuItem(i18n::tr("Reset"))) st.phraseBars = kDefaults.phraseBars;
      ImGui::EndPopup();
    }
  }
  percentRow("Chord tones", "##mtones", &st.chordTones, kDefaults.chordTones, "How many notes on the beat are tones of the chord under them");
  percentRow("Leaps", "##mleaps", &st.leaps, kDefaults.leaps, "How freely the melody jumps (low: mostly steps)");
  percentRow("Repeat", "##mrepeat", &st.repeat, kDefaults.repeat, "How often later phrases echo the first phrase's motif");
  ImGui::Dummy(ImVec2(0, 4));
  ImGui::Separator();
  ImGui::Dummy(ImVec2(0, 2));
  if (ui::TextButton("New idea", false, 92, "Another melody with the same settings")) st.seed = st.seed * 1664525u + 1013904223u;
  if (ImGui::BeginPopupContextItem("##mseed")) {
    char b[48];
    std::snprintf(b, sizeof b, i18n::tr("Idea %u"), st.seed);
    ImGui::TextDisabled("%s", b);
    if (ImGui::MenuItem(i18n::tr("Back to the first idea"))) st.seed = 1;
    ImGui::EndPopup();
  }
  ImGui::SameLine(0, theme::kS2);
  ImGui::Checkbox(i18n::tr("Replace notes"), &C.replace);
  ui::Hint("Keep replaces the channel's notes in the pattern (off: the melody is added to them)");
  const float bw = 80;
  ImGui::SameLine(ImGui::GetContentRegionMax().x - bw * 2 - theme::kS2);
  if (ui::TextButton("Discard", false, bw, "Close without writing anything")) close();
  ImGui::SameLine(0, theme::kS2);
  if (ui::PrimaryButton("Keep", bw, "Write this melody into the pattern (one undo step)", !C.idea.empty())) keep(a);
  ImGui::End();
  if (!open) close();
}

void devCommand(App& a, const std::vector<std::string>& args, int frame) {
  const std::string sub = args.empty() ? "state" : args[0];
  if (sub == "open") open(a);
  else if (sub == "keep") {
    remake(a);
    keep(a);
  } else if (sub == "discard") close();
  else if (sub == "seed" && args.size() > 1) C.set.seed = static_cast<uint32_t>(std::strtoul(args[1].c_str(), nullptr, 10));
  else if (sub == "density" && args.size() > 1) C.set.density = std::strtod(args[1].c_str(), nullptr);
  if (C.open) remake(a);
  const Pattern* p = a.doc.song().pattern(C.pat);
  const size_t have = p ? stepnotes::view(a.doc.song(), *p, C.chan).size() : 0;
  std::printf("melody frame %d: open %d notes %zu chords %zu seed %u density %.2f pattern notes %zu undo %zu\n", frame, C.open ? 1 : 0, C.idea.size(),
              C.cx.chords.size(), C.set.seed, C.set.density, have, a.doc.history().position());
  std::fflush(stdout);
}

}  // namespace gl::melodyui
