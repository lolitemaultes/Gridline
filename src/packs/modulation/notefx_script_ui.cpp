// Gridline — "modulation" pack: Note Script editor (gl.notescript), round 22 option B "Code with live preview",
// 600 x 760 inline, 900 x 640 in its own window (the code at the left, the preview and the knobs beside it).
//   Script: the code pane (codeedit: colours from the compiler's own tokens, line numbers, error dots and
//           squiggles, completion and signature help from the symbol table, templates), the Examples menu and
//           Apply live (a valid script applies 300 ms after typing stops; Ctrl+Enter applies at once; while
//           the text has errors the last valid script keeps running), and a status line;
//   Preview: what comes in and what goes out, as two rolls: the notes just played (the processor's preview
//           ring) or a test phrase run through the script with no audio (deterministic with a seed line);
//   Knobs:   the knobs the script names (knob lines: name, display range), Enabled.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include "../../app/App.h"
#include "../../app/CodeEdit.h"
#include "../../app/Keys.h"
#include "../../app/UndoUi.h"
#include "modulation_dsp.h"
#include "modulation_ui.h"
#include "notefx_ui.h"
#include "notescript.h"
#include "notescript_engine.h"

namespace gl::packs::modulation {

namespace {

constexpr const char* kType = "gl.notescript";
constexpr float kH = 760.0f, kWideW = 900.0f, kWideH = 640.0f;

struct ScriptUi {
  codeedit::State ed;
  bool init = false;
  std::string seen;      // the body the state had last frame
  bool dirty = false;    // the pane has text not applied yet
  double editT = -1;
  bool live = true;
  int mode = 1;          // preview: 0 played notes, 1 test phrase
  std::string progSrc;
  ns::Program prog;
  std::string phraseKey;
  std::vector<PhraseNote> phraseOut;
  uint32_t cursor = 0;
  std::vector<NoteScriptFx::PreviewEv> played;
  int overflow = 0;
  double overflowT = -1;
};

std::map<uint64_t, ScriptUi>& uis() {
  static std::map<uint64_t, ScriptUi> m;
  return m;
}

std::string shownBody(const PluginState& st) {
  const std::string b = noteFxBody(st.data);
  return b.empty() ? std::string(defaultNoteScript()) : b;
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

const std::vector<PhraseNote>& testPhrase() {
  static const std::vector<PhraseNote> v = {{0.0, 0.75, 60, 0.8f}, {1.0, 0.75, 64, 0.65f}, {2.0, 0.75, 67, 0.9f}, {3.0, 0.75, 72, 0.5f}};
  return v;
}

bool opensBlock(const std::string& line) {
  size_t f = line.find_first_not_of(" \t");
  if (f == std::string::npos || line[f] == '#') return false;
  const std::string t = line.substr(f);
  auto starts = [&](const char* w) {
    const size_t n = std::strlen(w);
    return t.compare(0, n, w) == 0 && (t.size() == n || t[n] == ' ');
  };
  return starts("on") || starts("every") || starts("if") || starts("else") || starts("repeat");
}

// The pane's host: colours, completion and templates from the compiler's own tables.
codeedit::Host hostFor(App& a, const ns::Program* prog) {
  codeedit::Host h;
  h.colour = [](const std::string& line, std::vector<codeedit::Span>& out) {
    const auto& P = theme::pal();
    for (const ns::LineTok& t : ns::colourLine(line)) {
      ImU32 c = 0;
      switch (t.kind) {
        case ns::TKeyword: c = theme::litRole(theme::role::kStamp); break;
        case ns::TOutput: c = P.hot; break;
        case ns::TFunction: c = theme::litRole(theme::role::kGraph); break;
        case ns::TNumber: c = theme::litRole(theme::role::kSnap); break;
        case ns::TNote: c = theme::litRole(theme::role::kStamp); break;
        case ns::TString: c = theme::litRole(theme::role::kSlip); break;
        case ns::TComment: c = P.textFaint; break;
        case ns::THeading: c = P.textDim; break;
        default: continue;
      }
      out.push_back({t.from, t.to - t.from, c});
    }
  };
  h.complete = [prog](const std::string& word) {
    std::vector<codeedit::Completion> v;
    const std::string w = lower(word);
    for (const ns::Symbol& s : ns::symbols()) {
      if (lower(s.name).compare(0, w.size(), w) != 0) continue;
      const bool fn = s.kind == ns::Symbol::Function;
      v.push_back({fn ? s.signature : s.name, fn ? s.name + "($)" : s.name, s.doc});
    }
    if (prog)
      for (size_t i = ns::SFixedCount; i < prog->names.size(); ++i) {
        const std::string& n = prog->names[i];
        if (n.empty() || n[0] == '_' || lower(n).compare(0, w.size(), w) != 0) continue;
        bool dup = false;
        for (const auto& c : v) dup = dup || c.insert == n;
        if (!dup) v.push_back({n, n, i18n::tr("a name of this script")});
      }
    std::stable_sort(v.begin(), v.end(), [](const codeedit::Completion& x, const codeedit::Completion& y) { return x.insert.size() < y.insert.size(); });
    if (v.size() > 24) v.resize(24);
    return v;
  };
  h.snippet = [](const std::string& word) -> std::string {
    if (word == "on") return "on note\n  $";
    if (word == "release") return "on release\n  $";
    if (word == "every") return "every 1/16\n  $";
    if (word == "repeat") return "repeat 3 as i\n  $";
    if (word == "if") return "if $\n  ";
    if (word == "add") return "add(pitch + $, vel)";
    if (word == "knob") return "knob a \"$\" 0..1 = 0.5";
    if (word == "scale") return "scale C major$";
    return "";
  };
  h.signature = [](const std::string& name, int arg) -> std::string {
    for (const ns::Symbol& s : ns::symbols())
      if (s.kind == ns::Symbol::Function && s.name == name) return s.signature + (arg > 0 ? "   (" + std::to_string(arg + 1) + ")" : "") + "   " + s.doc;
    return "";
  };
  h.opensBlock = opensBlock;
  h.undo = [&a](bool redo) { redo ? undoui::redo(a) : undoui::undo(a); };
  h.hint = [&a](const std::string& s) { a.setHint(s); };
  return h;
}

int errorCount(const ns::Program& p) {
  int n = 0;
  for (const auto& d : p.diags) n += !d.warning;
  return n;
}

void recompile(ScriptUi& u) {
  if (u.progSrc == u.ed.src && u.init) return;
  u.progSrc = u.ed.src;
  ns::compile(u.ed.src, u.prog);
  u.ed.marks.clear();
  for (const auto& d : u.prog.diags) u.ed.marks.push_back({d.line, d.col, d.len, d.message + (d.hint.empty() ? "" : " (" + d.hint + ")"), d.warning});
}

// Writes the pane's text into the processor (one undo step per typing burst).
void apply(App& a, const PluginTarget& t, const PluginState& cur, ScriptUi& u, const char* label, uint64_t merge) {
  PluginState st = cur;
  // a knob line that is new or changed starts its knob at the line's default (same undo step as the text)
  applyKnobDefaults(shownBody(cur), u.ed.src, st.params);
  st.data = makeNoteFxData(noteFxTargets(st.data), u.ed.src);
  setPluginState(a, t, st, label, merge);
  u.seen = noteFxBody(st.data).empty() ? std::string(defaultNoteScript()) : noteFxBody(st.data);
  u.dirty = false;
}

ScriptUi& sync(const EditTarget& e) {
  ScriptUi& u = uis()[e.key];
  const std::string body = shownBody(*e.st);
  if (!u.init) {
    u.ed.src = body;
    u.ed.caret = u.ed.anchor = 0;
    u.seen = body;
    recompile(u);
    u.init = true;
  } else if (body != u.seen) {  // an undo, a preset, a collaborator: the processor's text wins
    codeedit::setSource(u.ed, body);
    u.seen = body;
    u.dirty = false;
  }
  return u;
}

std::string knobLabel(const ns::Program& p, int k) {
  const ns::Knob& kn = p.knobs[static_cast<size_t>(k)];
  return kn.name.empty() ? std::string(1, static_cast<char>('a' + k)) : kn.name;
}
int knobParamOf(int k) { return k < 3 ? NsA + k : NsD + (k - 3); }

void rolls(const dusk::Canvas& cv, float x, float y, float w, float h, const std::vector<nfx::RollNote>& in, const std::vector<nfx::RollNote>& out,
           double span, double playhead) {
  int lo = 127, hi = 0;
  for (const auto* v : {&in, &out})
    for (const auto& n : *v) lo = std::min(lo, n.pitch), hi = std::max(hi, n.pitch);
  if (lo > hi) lo = 55, hi = 79;
  const int mid = (lo + hi) / 2;
  if (hi - lo < 17) lo = mid - 9, hi = mid + 9;
  lo = std::max(0, lo - 1), hi = std::min(127, hi + 1);
  const float lw = 34.0f, gap = 8.0f, rh = (h - gap) * 0.5f;
  nfx::caption(cv, x, y + rh * 0.5f - 6.0f, "In");
  nfx::caption(cv, x, y + rh + gap + rh * 0.5f - 6.0f, "Out");
  nfx::roll(cv, x + lw, y, w - lw, rh, lo, hi, span, in, playhead, 4, 0.25);
  nfx::roll(cv, x + lw, y + rh + gap, w - lw, rh, lo, hi, span, out, playhead, 4, 0.25);
  lg::geo("graph", "preview.in", x + lw, y, w - lw, rh);
  lg::geo("graph", "preview.out", x + lw, y + rh + gap, w - lw, rh);
}

}  // namespace

void scriptEditorB(EditTarget& e, bool wide) {
  if (!e.st) return;
  App& a = *e.a;
  const PluginTarget t = nfx::target(e);
  const PluginState st = *e.st;
  ScriptUi& u = sync(e);
  recompile(u);
  const ns::Program& prog = u.prog;
  const int errs = errorCount(prog);
  const bool enabled = e.p(NsEnable, 1) >= 0.5f;
  ImGui::PushID(kType);
  const float W = wide ? kWideW : nfx::kW, H = wide ? kWideH : kH;
  dusk::Canvas cv = nfx::begin(e, H, W);
  const bool applied = !u.dirty;
  const char* live = !enabled ? "off" : applied && errs == 0 ? "running" : errs ? "last valid script" : "not applied";
  nfx::titleBand(a, cv, kType, "rewrites each note with a few lines of code", i18n::tr(live), enabled && errs == 0 && applied);
  if (wide) cv.dl->AddLine(cv.p(nfx::kW - 1.0f, 40.0f), cv.p(W - 1.0f, 40.0f), cv.c.cardBorder, 1.0f);  // the band's hairline across the window

  // ---------------------------------------------------------------- Script
  const float x0 = nfx::kM, in = nfx::kPadIn;
  const float sw = wide ? 560.0f : nfx::kIW;
  // cleanup-079: inline, the script card gives 40 px to the preview (the default script is three lines; the pane
  // still holds 14); the knobs card is as tall as its knob rows and the preview takes what is left.
  const float sy = nfx::kTop, sh = wide ? H - nfx::kTop - nfx::kM : 312.0f;
  nfx::card(cv, "script", x0, sy, sw, sh, "Script");
  // Examples menu and Apply live, in the card's title row
  const float rowY = sy + 6.0f;
  if (lg::field(cv, "##examples", x0 + sw - in - 118.0f - 8.0f - 160.0f, rowY, 160.0f, nfx::kCtl - 4.0f, i18n::tr("Examples"), true, 0,
                "Insert an example script (it replaces the text; Undo brings yours back)", lg::kFValue))
    ImGui::OpenPopup("##nsexamples");
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##nsexamples");
  if (ImGui::BeginPopup("##nsexamples")) {
    for (const ns::Example& ex : ns::examples()) {
      if (ImGui::MenuItem(i18n::tr(ex.name), nullptr, false)) {
        codeedit::setSource(u.ed, ex.script);
        u.ed.caret = u.ed.anchor = 0;
        recompile(u);
        apply(a, t, st, u, "Insert an example script", 0);
      }
      if (ImGui::IsItemHovered()) a.setHint(i18n::tr(ex.what));
    }
    ImGui::EndPopup();
  }
  if (lg::button(cv, "##applylive", x0 + sw - in - 118.0f, rowY, 118.0f, nfx::kCtl - 4.0f, "Apply live", u.live,
                 "Apply live: a valid script runs 300 ms after you stop typing (Ctrl+Enter applies at once)"))
    u.live = !u.live;
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##nslive");
  if (ImGui::BeginPopup("##nslive")) {
    if (ImGui::MenuItem(i18n::tr("Apply live"), nullptr, u.live)) u.live = !u.live;
    if (ImGui::MenuItem(i18n::tr("Apply now"), keys::shownText("Ctrl+Enter"), false, u.dirty && errs == 0)) apply(a, t, st, u, "Edit the script", 0);
    if (ImGui::MenuItem(i18n::tr("Go back to the running script"), nullptr, false, u.dirty)) {
      codeedit::setSource(u.ed, shownBody(st));
      u.dirty = false;
    }
    ImGui::EndPopup();
  }
  lg::geo("btn", "applylive", x0 + sw - in - 118.0f, rowY, 118.0f, nfx::kCtl - 4.0f);
  // the code pane
  const float paneY = sy + lg::kTitleH, paneH = sh - lg::kTitleH - 34.0f;
  codeedit::Style cs;
  cs.k = cv.s;
  cs.mono = app().fontMono;
  cs.size = 12.0f;
  cs.lineH = 19.0f;
  const codeedit::Host host = hostFor(a, &prog);
  if (codeedit::pane("##code", u.ed, cv.p(x0 + in, paneY), cv.sz(sw - 2 * in, paneH), cs, host)) {
    u.dirty = u.ed.src != shownBody(st);
    u.editT = ImGui::GetTime();
    recompile(u);
  }
  lg::geo("graph", "code", x0 + in, paneY, sw - 2 * in, paneH);
  const int errsNow = errorCount(u.prog);
  if (u.dirty && errsNow == 0 && (u.ed.submit || (u.live && ImGui::GetTime() - u.editT >= 0.3)))
    apply(a, t, st, u, "Edit the script", 0x5C217E0000000000ull ^ e.key ^ u.ed.burst);
  else if (u.ed.submit && errsNow > 0)
    a.setHint(i18n::tr("The script has errors: the last valid script keeps running"));
  // status line
  {
    const float y = paneY + paneH + 8.0f;
    std::string msg;
    bool bad = false;
    if (errsNow > 0) {
      const ns::Diagnostic* d = nullptr;
      for (const auto& x : u.prog.diags)
        if (!x.warning) {
          d = &x;
          break;
        }
      msg = (errsNow == 1 ? std::string(i18n::tr("1 error")) : std::to_string(errsNow) + " " + i18n::tr("errors")) + "  \xC2\xB7  " + i18n::tr("line") + " " +
            std::to_string(d ? d->line : 0) + ": " + (d ? d->message : std::string());
      bad = true;
    } else {
      std::string blocks;
      const char* names[ns::EnCount] = {"on note", "on release", "every", "on start"};
      for (int b = 0; b < ns::EnCount; ++b)
        if (u.prog.entry[b] >= 0) blocks += (blocks.empty() ? "" : ", ") + std::string(names[b]);
      if (u.prog.legacy) blocks = i18n::tr("three formulas");
      int nk = 0;
      for (const auto& kn : u.prog.knobs) nk += kn.declared;
      msg = std::string(u.dirty ? i18n::tr("Valid, not applied yet") : i18n::tr("Compiled")) + "  \xC2\xB7  " + blocks;
      if (nk) msg += "  \xC2\xB7  " + std::to_string(nk) + " " + i18n::tr(nk == 1 ? "knob" : "knobs");
    }
    if (auto rt = a.builder.noteFxRuntime(e.owner, e.noteFx))
      if (auto* fx = dynamic_cast<NoteScriptFx*>(rt->fx.get())) {
        if (int ov = fx->overflow.exchange(0)) u.overflow = ov, u.overflowT = ImGui::GetTime();
      }
    if (u.overflow && ImGui::GetTime() - u.overflowT < 4.0 && !bad)
      msg = u.overflow == 2 ? i18n::tr("A note took too many steps: it was stopped there") : i18n::tr("Too many notes at once: some were left out");
    const ImVec2 led = cv.p(x0 + in + 5.0f, y + 9.0f);
    cv.dl->AddCircleFilled(led, cv.d(3.2f), bad ? theme::pal().danger : (u.dirty ? theme::pal().hot : cv.c.led), 12);
    char lc[48];
    std::snprintf(lc, sizeof lc, "%s %d, %s %d", i18n::tr("Ln"), codeedit::caretLine(u.ed), i18n::tr("Col"), codeedit::caretCol(u.ed));
    const float lcw = lg::textW(cv, app().fontMono, lg::kFValue, lc);
    cv.dl->PushClipRect(cv.p(x0 + in + 14.0f, y), cv.p(x0 + sw - in - lcw - 12.0f, y + 18.0f), true);
    lg::text(cv, app().fontMono, lg::kFValue, x0 + in + 14.0f, y + 2.0f, bad ? theme::pal().danger : cv.c.textDim, msg.c_str());
    cv.dl->PopClipRect();
    lg::textRight(cv, app().fontMono, lg::kFValue, x0 + sw - in, y + 2.0f, cv.c.textDim, lc);
  }

  // ---------------------------------------------------------------- Preview
  const float px = wide ? x0 + sw + nfx::kG : x0, pw = wide ? W - px - nfx::kM : nfx::kIW;
  // the knobs shown (the script's named ones, else a, b and c) and the rows they take: four to a row in the
  // narrow column of the pop-out, all on one row inline
  int shown[ns::kKnobs], nShown = 0;
  for (int k = 0; k < ns::kKnobs; ++k)
    if (prog.knobs[static_cast<size_t>(k)].declared) shown[nShown++] = k;
  if (nShown == 0)
    for (int k = 0; k < 3; ++k) shown[nShown++] = k;
  const int perRow = wide ? 4 : ns::kKnobs, knobRows = (nShown + perRow - 1) / perRow;
  constexpr float kKnobRowH = 78.0f;
  const float kh = lg::kTitleH + 2.0f + kKnobRowH * static_cast<float>(knobRows) + 10.0f;
  const float py = wide ? nfx::kTop : sy + sh + nfx::kG;
  const float ph = H - nfx::kM - kh - nfx::kG - py;
  nfx::card(cv, "preview", px, py, pw, ph, "Preview");
  {
    const float bw = 104.0f, by = py + 6.0f;
    if (lg::button(cv, "##played", px + pw - in - 2 * bw - 6.0f, by, bw, nfx::kCtl - 4.0f, "Played notes", u.mode == 0, "Show the notes just played through the script"))
      u.mode = 0;
    if (lg::button(cv, "##phrase", px + pw - in - bw, by, bw, nfx::kCtl - 4.0f, "Test phrase", u.mode == 1, "Run a four-note phrase through the script, with no sound"))
      u.mode = 1;
  }
  std::vector<nfx::RollNote> rin, rout;
  const ImU32 inCol = cv.c.textDim, outCol = cv.c.hot;
  double span = 4.0, playhead = -1;
  if (u.mode == 1) {
    // run the test phrase when the script or the knobs change (and the script compiles)
    std::string key = u.ed.src;
    for (float v : st.params) key += "|" + std::to_string(v);
    if (key != u.phraseKey && errsNow == 0) {
      u.phraseKey = key;
      auto aux = std::make_shared<NoteScriptAux>();
      ns::compile(u.ed.src, aux->prog);
      PluginState ps = st;
      ps.data = makeNoteFxData({}, u.ed.src);
      u.phraseOut = runPhrase(ps, aux, testPhrase(), 120.0, 5.0);
    }
    for (const auto& n : testPhrase()) rin.push_back({n.beat, n.len, static_cast<int>(std::lround(n.pitch)), n.vel, inCol});
    for (const auto& n : u.phraseOut) rout.push_back({n.beat, std::max(0.06, n.len), static_cast<int>(std::lround(n.pitch)), n.vel, outCol});
    span = 5.0;
  } else {
    if (auto rt = a.builder.noteFxRuntime(e.owner, e.noteFx))
      if (auto* fx = dynamic_cast<NoteScriptFx*>(rt->fx.get())) {
        NoteScriptFx::PreviewEv buf[NoteScriptFx::kRing];
        const int n = fx->readPreview(buf, NoteScriptFx::kRing, u.cursor);
        for (int i = 0; i < n; ++i) u.played.push_back(buf[i]);
        if (u.played.size() > 256) u.played.erase(u.played.begin(), u.played.end() - 256);
      }
    double last = 0;
    for (const auto& p : u.played) last = std::max(last, static_cast<double>(p.beat));
    const double from = std::floor(last / 4.0) * 4.0;
    for (const auto& p : u.played) {
      if (p.beat < from) continue;
      nfx::RollNote rn{p.beat - from, p.len > 0 ? p.len : 0.25, static_cast<int>(std::lround(p.pitch)), p.vel, p.kind ? outCol : inCol};
      (p.kind ? rout : rin).push_back(rn);
    }
    if (!u.played.empty()) playhead = last - from;
  }
  rolls(cv, px + in, py + lg::kTitleH, pw - 2 * in, ph - lg::kTitleH - in, rin, rout, span, playhead);
  if (u.mode == 0 && u.played.empty())
    lg::text(cv, app().fontRegular, lg::kFBody, px + in + 44.0f, py + lg::kTitleH + 8.0f, cv.c.textFaint, i18n::tr("Play some notes to see them here"));

  // ---------------------------------------------------------------- Knobs
  const float ky = py + ph + nfx::kG;
  nfx::card(cv, "knobs", px, ky, pw, kh, "Knobs");
  {
    // cleanup-079: Enabled in the card's title row (as Apply live in the script card's), the knobs on equal
    // cells across the card's whole width (a short row no longer leaves the middle of the card empty)
    const int n = nShown;
    const float tw = 118.0f;
    lg::toggle(a, t, cv, NsEnable, px + pw - in - tw, ky + 6.0f, tw, nfx::kCtl - 4.0f, "Enabled");
    const int cols = std::min(n, perRow);
    const float cell = std::min(140.0f, (pw - 2 * in) / static_cast<float>(std::max(1, cols)));
    const float diam = std::min(44.0f, cell - 22.0f);
    const float rowX = px + (pw - cell * static_cast<float>(cols)) * 0.5f;
    for (int i = 0; i < n; ++i) {
      const int k = shown[i];
      const ns::Knob kn = prog.knobs[static_cast<size_t>(k)];
      const std::string label = knobLabel(prog, k);
      auto fmtv = [kn](double v) {
        const double d = kn.lo + (kn.hi - kn.lo) * v;
        return nfx::fmt(std::fabs(kn.hi - kn.lo) >= 10 ? "%.1f" : "%.2f", d);
      };
      const int col = i % perRow, row = i / perRow;
      lg::knob(a, t, cv, knobParamOf(k), rowX + cell * (static_cast<float>(col) + 0.5f), ky + lg::kTitleH + 2.0f + kKnobRowH * static_cast<float>(row), diam,
               label.c_str(), std::min(cell, 96.0f), 0, fmtv);
    }
  }
  dusk::end(cv);
  ImGui::PopID();
}

// Dev (UI checks): "nscript <channel|settings> <fx> <verb> [text]" on the processor's open editor:
//   type <text>   types into the pane as keys would ("\n" = Enter); prints the completion rows
//   end           puts the caret at the end of the text
//   tab           presses Tab (accepts the completion row or expands a template)
//   set <text>    replaces the whole text (as typing would)
//   show          prints the pane: applied, errors, the first mark, the text
bool scriptDevCommand(App& a, const std::string& cmd, const std::vector<std::string>& args) {
  if (cmd != "nscript") return false;
  if (args.size() < 3) return true;
  ObjectId ch = kNoId;
  if (args[0] == "settings") ch = a.settingsChannel;
  else {
    const int ci = std::atoi(args[0].c_str());
    const auto& chans = a.doc.song().channels;
    if (ci >= 0 && ci < static_cast<int>(chans.size())) ch = chans[static_cast<size_t>(ci)].id;
  }
  const int fi = std::atoi(args[1].c_str());
  EditTarget e = noteFxTarget(a, ch, fi, nfx::kW);
  if (!e.st || e.st->type != kType) {
    std::printf("nscript none\n");
    return true;
  }
  ScriptUi& u = sync(e);
  std::string text;
  for (size_t i = 3; i < args.size(); ++i) text += (i > 3 ? " " : "") + args[i];
  std::string un;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == 'n') un += '\n', ++i;
    else if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == 's') un += ' ', ++i;
    else un += text[i];
  }
  const codeedit::Host host = hostFor(a, &u.prog);
  const std::string& verb = args[2];
  if (verb == "type") {
    u.ed.focused = true;
    codeedit::typeText(u.ed, un, host);
  } else if (verb == "tab") {
    codeedit::pressTab(u.ed, host, codeedit::Style{});
  } else if (verb == "end") {
    u.ed.caret = u.ed.anchor = static_cast<int>(u.ed.src.size());
  } else if (verb == "set") {
    u.ed.src = un;
    u.ed.caret = u.ed.anchor = static_cast<int>(un.size());
    u.ed.changed = true;
  }
  if (verb == "type" || verb == "tab" || verb == "set") {
    u.dirty = u.ed.src != shownBody(*e.st);
    u.editT = ImGui::GetTime();
    recompile(u);
  }
  std::string esc;
  for (char c : u.ed.src) esc += c == '\n' ? std::string("\\n") : std::string(1, c);
  std::printf("nscript comp %d %zu %s\n", u.ed.compOpen ? 1 : 0, u.ed.comps.size(), u.ed.comps.empty() ? "-" : u.ed.comps[0].insert.c_str());
  std::printf("nscript state applied %d errors %d marks %zu firstline %d\n", u.dirty ? 0 : 1, errorCount(u.prog), u.ed.marks.size(),
              u.ed.marks.empty() ? 0 : u.ed.marks[0].line);
  std::printf("nscript src %s\n", esc.c_str());
  std::printf("nscript body %s\n", [&] {
    std::string b;
    for (char c : shownBody(*e.st)) b += c == '\n' ? std::string("\\n") : std::string(1, c);
    return b;
  }().c_str());
  std::fflush(stdout);
  return true;
}

}  // namespace gl::packs::modulation
