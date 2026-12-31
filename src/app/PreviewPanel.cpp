#include "PreviewPanel.h"
#include "core/ClampSafe.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <map>
#include <vector>
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/BrowserIndex.h"
#include "../core/I18n.h"
#include "../core/RemoteFs.h"
#include "A11yKeys.h"
#include "A11yTree.h"
#include "App.h"
#include "BrowserUi.h"
#include "ExportUi.h"
#include "GsfLive.h"
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "Look.h"
#include "PreviewPlayer.h"
#include "Theme.h"
#include "TrackerLook.h"
#include "TrackerView.h"
#include "Widgets.h"

namespace gl::preview {
namespace {

using theme::pal;
using browse::Kind;
constexpr float kName = theme::kFontCaption + 1, kText = theme::kFontLabel;  // 13 and 11
constexpr float kNameLine = 16, kLine = 14, kCtl = 22, kGapY = 8, kGapX = 8, kField = 74;
constexpr const char* kQuant[4] = {"1/8", "1/4", "1/2", i18n::N_("1 bar")};
constexpr const char* kWaits[4] = {i18n::N_("Waits for the next 1/8"), i18n::N_("Waits for the next 1/4"), i18n::N_("Waits for the next 1/2"), i18n::N_("Waits for the bar")};
constexpr const char* kSpeed[3] = {"\xC3\x97" "1/2", "\xC3\x97" "1", "\xC3\x97" "2"};
constexpr const char* kDot = " \xC2\xB7 ";

bool tracker(const App& a) { return layoutui::active() == layout::Preset::Tracker && layoutui::shellBuilt(a, layout::Preset::Tracker); }

float widthOf(ImFont* f, float size, const std::string& t) { return f->CalcTextSizeA(size, FLT_MAX, 0, t.c_str()).x; }

// A name on as many lines as it needs: broken at spaces, else after _ - . and only then inside a word.
std::vector<std::string> wrap(ImFont* f, float size, const std::string& t, float w) {
  std::vector<std::string> out;
  std::string line;
  size_t good = 0;  // where the line may end (0: nowhere yet)
  for (size_t i = 0; i < t.size();) {
    size_t n = 1;
    while (i + n < t.size() && (static_cast<unsigned char>(t[i + n]) & 0xC0) == 0x80) ++n;
    const std::string c = t.substr(i, n);
    if (!line.empty() && widthOf(f, size, line + c) > w) {
      const size_t cut = c == " " ? line.size() : good > 0 ? good : line.size();
      std::string rest = line.substr(cut);
      out.push_back(line.substr(0, cut));
      while (!out.back().empty() && out.back().back() == ' ') out.back().pop_back();
      line = rest, good = 0;
      if (c == " ") {
        i += n;
        continue;
      }
    }
    line += c;
    i += n;
    if (c == " " || c == "_" || c == "-") good = line.size();
  }
  if (!line.empty() || out.empty()) out.push_back(line);
  return out;
}

// ---- what is shown ----

// The waveform of a sound that was heard, finer than the index keeps it.
struct Heard {
  const Sample* of = nullptr;
  double frames = 0, rate = 0;
  std::vector<float> peaks;
};
std::map<std::string, Heard>& heard() {
  static std::map<std::string, Heard> h;
  return h;
}

struct Model {
  PanelView v;
  std::string path, name;
  Kind kind = Kind::Other;
  browse::FileMeta meta;
  bool sound = false;       // it has a waveform and can be played
  bool plays = false;       // sounding or on its way
  bool sounding = false, waiting = false, loading = false, gone = false, inSong = false, server = false;
  std::vector<std::string> facts, more;
  Uses uses;
  double frames = 0, rate = 0;
  PreviewBeats beats;
  std::vector<float> peaks;
  float pos = -1;
  AudioEngine::PreviewQueue queue;
  const char* message = nullptr;
};

std::string bpmText(double bpm) {
  char b[24];
  std::snprintf(b, sizeof b, std::fabs(bpm - std::round(bpm)) < 0.05 ? "%.0f BPM" : "%.1f BPM", bpm);
  return b;
}

Model modelOf(App& a, const PanelView& v) {
  Model m;
  m.v = v;
  if (!v.shown) return m;
  m.path = pathOf(a, v.shown), m.name = nameOf(a, v.shown);
  if (!browserui::index().lookup(m.path, m.meta)) m.meta = browse::Index::describe(m.path, false);
  m.kind = m.meta.kind;
  m.server = remotefs::isRemote(m.path);
  m.sound = m.kind == Kind::Audio || v.shown.ofSong();
  m.inSong = v.shown.ofSong() && inSong(a);
  const Now n = now(a, true);
  m.plays = n.source == v.shown;
  m.loading = m.plays && n.loading;
  m.sounding = m.plays && !n.loading && a.engine.previewing();
  m.waiting = m.sounding && a.engine.previewPending();
  m.gone = !m.plays && missing(a, v.shown);
  if (v.shown.ofSong()) m.uses = usesOf(a, v.shown);

  // Its waveform: as heard, else as the index knows it.
  const std::string key = keyOf(v.shown) + (m.inSong ? "~" : "");
  if (m.sounding && m.sound)
    if (const Sample* s = a.engine.previewSamplePtr(); s && s->frames() > 0) {
      auto& all = heard();
      if (all.size() > 48 && !all.count(key)) all.clear();
      Heard& h = all[key];
      if (h.of != s || h.frames != static_cast<double>(s->frames()))
        h = Heard{s, static_cast<double>(s->frames()), static_cast<double>(s->sampleRate), browse::computePeaks(s->left, s->right, 1024)};
    }
  const Fine* fine = nullptr;
  if (const auto it = heard().find(key); it != heard().end()) {
    m.frames = it->second.frames, m.rate = it->second.rate, m.peaks = it->second.peaks;
  } else if (m.sound && !m.gone && !m.plays && (fine = describe(m.path, !m.meta.analysed)) != nullptr) {
    m.frames = fine->frames, m.rate = fine->rate, m.peaks = fine->peaks;
  } else {
    m.peaks = browse::decodePeaks(m.meta.peaks);
    m.rate = m.meta.rate > 0 ? m.meta.rate : 44100;
    m.frames = std::max(0.0, m.meta.seconds) * m.rate;
  }
  if (m.sounding) {
    m.queue = a.engine.previewQueue();
    if (!m.waiting) m.pos = a.engine.previewPosition();
  }
  // Its beats: as they are played, else as they would be.
  const double song = a.doc.song().tempo;
  if (m.queue.beats.beatFrames > 0) {
    m.beats = m.queue.beats;
  } else if (m.sound && m.frames > 0 && !m.gone) {
    if (m.inSong) {
      m.beats = previewBeats(m.frames, m.rate, song, song);
    } else {
      static std::map<std::string, browserui::SoundTempo> known;
      if (known.size() > 400) known.clear();
      const std::string k = m.path + (m.meta.analysed ? "+" : "-");
      auto it = known.find(k);
      if (it == known.end()) it = known.emplace(k, browserui::soundTempo(m.path, m.frames / m.rate)).first;
      if (it->second.repeats && it->second.bpm > 0) m.beats = previewBeats(m.frames, m.rate, it->second.bpm, song, it->second.beats);
    }
  }

  // Its facts: the first ones in the panel, all of them in the hint.
  auto& f = m.facts;
  auto& r = m.more;
  if (v.shown.ofSong()) {
    char b[96];
    std::snprintf(b, sizeof b, i18n::tr("Channel %d"), m.uses.channel);
    f.push_back(b);
    const long c = static_cast<long>(m.uses.clips.size());
    f.push_back(c > 0 ? i18n::plural(c, "in %d clip", "in %d clips") : std::string(i18n::tr("not used")));
  }
  auto& facts = v.shown.ofSong() ? r : f;
  if (m.server && !m.sounding && m.meta.seconds <= 0) facts.push_back(i18n::tr("On the server"));
  if (m.meta.seconds > 0) facts.push_back(browserui::secondsText(m.meta.seconds));
  if (m.meta.bpm > 0) facts.push_back(bpmText(m.meta.bpm));
  if (m.meta.key >= 0) facts.push_back(browse::keyName(m.meta.key, m.meta.minor));
  if (m.kind == Kind::DrumKit) browserui::kitFacts(m.path, m.name, facts);
  else if (m.kind != Kind::Audio) facts.push_back(browse::kindName(m.kind));
  if (m.meta.rate > 0) {
    char b[24];
    std::snprintf(b, sizeof b, "%.1f", m.meta.rate / 1000.0);
    std::string t = b;
    if (t.size() > 2 && t.substr(t.size() - 2) == ".0") t.resize(t.size() - 2);
    facts.push_back(t + " kHz");
  }
  if (m.meta.slices > 0) r.push_back(i18n::plural(static_cast<long>(m.meta.slices), "%d slice", "%d slices"));
  if (m.meta.channels > 0) r.push_back(i18n::tr(m.meta.channels == 1 ? i18n::N_("mono") : i18n::N_("stereo")));
  if (m.meta.size > 0) {
    char b[24];
    const double s = static_cast<double>(m.meta.size);
    std::snprintf(b, sizeof b, s >= 1048576.0 ? "%.1f MB" : "%.0f KB", s >= 1048576.0 ? s / 1048576.0 : s / 1024.0);
    r.push_back(b);
  }
  if (m.gone) m.message = i18n::N_("File not found");
  else if (m.loading && n.waited > 0.15) m.message = i18n::N_("Loading...");
  else if (!m.sound && m.kind != Kind::DrumKit) m.message = browse::kindName(m.kind);
  else if (m.sound && m.peaks.empty() && !m.loading) m.message = i18n::N_("Click to preview and analyse");
  return m;
}

bool playable(const Model& m) { return !m.gone && (m.sound || m.kind == Kind::Instrument); }
bool locatable(App& a, const Model& m) {
  if (!m.gone) return false;
  if (m.v.shown.ofSong()) return true;
  for (const Channel& c : a.doc.song().channels)
    if (c.plugin.data == m.path) return true;
  return false;
}
int changed() {
  return changedOptions(browserui::previewSync(), browserui::previewQuant(), browserui::previewPitchSt(), browserui::previewSpeedIdx());
}

// ---- where its parts go: no drawing here ----

struct Box {
  float x = 0, y = 0, w = 0, h = 0;
  explicit operator bool() const { return w > 0 && h > 0; }
};
struct Row {
  Box label, field;
};
struct Lay {
  bool wide = false;
  float height = 0;
  Box play, close, star, menu, wave, uses, fromLabel, back, song, options, dot, speaker, volume, percent, locate, tagField;
  Row sync, quant, pitch, speed;
  Box tags;
  std::vector<std::string> name, sub;
  float textX = 0, nameY = 0, subY = 0;
};

const char* fromText(const std::string& from) {
  if (from == "playlist") return i18n::N_("From the Playlist");
  return "";
}
float labelW(App& a, const char* english) { return std::ceil(widthOf(a.fontRegular, kText, i18n::tr(english))); }
float segW(App& a, const char* const* labels, int n, float least) {
  float w = least;
  for (int i = 0; i < n; ++i) w = std::max(w, labelW(a, labels[i]) + 14);
  return w;
}
constexpr const char* kSong[2] = {i18n::N_("In the song"), i18n::N_("Original")};
constexpr const char* kOnOff[2] = {i18n::N_("Off"), i18n::N_("On")};

// A name on two lines at most.
std::vector<std::string> twoLines(App& a, const std::string& name, float w) {
  std::vector<std::string> out = wrap(a.fontBold, kName, name, w);
  ImGui::PushFont(a.fontBold, kName);
  for (float most = 2 * w; out.size() > 2 && most > w; most -= w * 0.05f) out = wrap(a.fontBold, kName, theme::fitTextMiddle(name.c_str(), most), w);
  ImGui::PopFont();
  return out;
}

std::vector<std::string> subLines(App& a, const Model& m, float w, size_t most) {
  std::vector<std::string> out(1);
  size_t left = 0;
  for (const std::string& f : m.facts) {
    const std::string with = out.back().empty() ? f : out.back() + kDot + f;
    if (out.back().empty() || widthOf(a.fontRegular, kText, with) <= w) out.back() = with;
    else if (out.size() < most) out.push_back(f);
    else ++left;
  }
  if (out.back().empty()) out.back() = " ";
  (void)left;
  return out;
}

float pad(const App& a) { return tracker(a) ? 11.0f : 12.0f; }
float fieldW(App& a) { return std::max(46.0f, std::ceil(widthOf(a.fontMono, kText, i18n::tr("1 bar"))) + 14); }

// What the wide one needs: its controls in a row. "In the song" always has its place, so no sound changes the arrangement.
float wideMin(App& a) {
  const float seg = 2 * segW(a, kSong, 2, 60) + 4, onOff = 2 * segW(a, kOnOff, 2, 31) + 4, f = fieldW(a);
  float w = 2 * pad(a) + seg + onOff + 3 * f + 5 * 12 + 4 * 6;
  for (const char* l : {"Sync", "Start on next", "Pitch", "Speed"}) w += labelW(a, l);
  return w + 16 + 6 + 70 + 6 + 30;
}

Lay layoutOf(App& a, const Model& m, float w) {
  static std::map<std::string, bool> wides;
  Lay l;
  bool& wide = wides[m.v.from];
  l.wide = wide = wideFits(wide, w, wideMin(a));
  const float p = pad(a), right = w - p;
  const bool song = m.v.shown.ofSong();
  const Box none;
  if (l.wide) {
    float y = 7;
    l.play = {p, y, 28, 28};
    l.textX = p + 28 + 10;
    l.menu = {right - 16, y + 13, 18, 18};
    l.star = {right - 35, y + 13, 18, 18};
    if (!m.v.tags || !m.v.shown || song) l.star = none;
    // The name's column and the block's height are the window's and the language's, never the sound's: a click through the files moves
    // nothing. A name too long for two lines is shortened in its middle (the hint has all of it).
    const float two = labelW(a, "Back to selected") + 14 + labelW(a, "From the Playlist");
    const bool others = m.v.from == "browser";  // sounds started elsewhere show here
    const float tw = std::clamp(std::max({std::round(w * 0.28f), labelW(a, "Click a sound to hear it") + 1, others ? two : 0.0f}), 200.0f, 300.0f);
    l.name = twoLines(a, m.v.shown ? m.name : std::string(i18n::tr("Nothing selected")), tw);
    l.sub = subLines(a, m, tw, 1);
    if (!m.v.shown) l.sub = {i18n::tr("Click a sound to hear it")};
    l.nameY = y, l.subY = y + kNameLine * static_cast<float>(l.name.size());
    const float ty = l.subY + kLine;
    if (song) l.uses = {l.textX, l.subY, tw, kLine};
    if (!m.v.elsewhere.empty()) {
      l.fromLabel = {l.textX, ty, tw, kLine};
      const float bw = labelW(a, "Back to selected");
      if (m.v.selected) l.back = {l.textX + tw - bw, ty, bw, kLine};
    }
    const float waveX = l.textX + tw + 10;
    l.wave = {waveX, y, right - 35 - 8 - waveX, 44};
    if (locatable(a, m)) {
      const float bw = std::max(kField, labelW(a, "Locate...") + 20);
      l.locate = {l.wave.x + (l.wave.w - bw) * 0.5f, l.wave.y + 11, bw, kCtl};
    }
    y += std::max(44.0f, 2 * kNameLine + (others ? 2 : 1) * kLine) + kGapY;
    float x = p;
    if (song) l.song = {x, y, 2 * segW(a, kSong, 2, 60) + 4, kCtl}, x += l.song.w + 12;
    auto put = [&](Row& r, const char* label, float fw) {
      r.label = {x, y, labelW(a, label), kCtl};
      r.field = {x + r.label.w + 6, y, fw, kCtl};
      x = r.field.x + fw + 12;
    };
    put(l.sync, "Sync", 2 * segW(a, kOnOff, 2, 31) + 4);
    put(l.quant, "Start on next", fieldW(a));
    put(l.pitch, "Pitch", fieldW(a));
    put(l.speed, "Speed", fieldW(a));
    l.speaker = {x, y, 13, kCtl};
    l.percent = {right - 30, y, 30, kCtl};
    l.volume = {x + 19, y, right - 36 - (x + 19), kCtl};
    l.height = y + kCtl + kGapY;
    return l;
  }
  if (!m.v.shown) return l;
  float y = 7;
  l.play = {p, y, kCtl, kCtl};
  l.textX = p + kCtl + kGapX;
  const float iconsW = 35;
  l.name = wrap(a.fontBold, kName, m.name, right - 15 - 4 - l.textX);  // (up to the close mark's own place)
  l.nameY = y;
  if (m.v.closes) l.close = {right - 15, y - 1, 18, 18};
  y += kNameLine * static_cast<float>(l.name.size());
  l.sub = subLines(a, m, right - iconsW - kGapX - l.textX, 2);
  l.subY = y;
  if (song) l.uses = {l.textX, y, right - iconsW - kGapX - l.textX, kLine * static_cast<float>(l.sub.size())};
  l.menu = {right - 15, y - 2, 18, 18};
  l.star = song || !m.v.tags ? none : Box{right - 34, y - 2, 18, 18};
  y += kLine * static_cast<float>(l.sub.size()) + kGapY;
  l.wave = {p, y, right - p, m.kind == Kind::DrumKit ? 44.0f : 34.0f};
  y += l.wave.h + kGapY;
  if (!m.v.elsewhere.empty()) {
    const float bw = labelW(a, "Back to selected"), fw = labelW(a, fromText(m.v.elsewhere));
    const bool two = m.v.selected && fw + 10 + bw > right - p;  // (a long language: one under the other)
    l.fromLabel = {p, y, two ? right - p : right - p - bw - 10, kLine};
    if (two) y += kLine;
    if (m.v.selected) l.back = {right - bw, y, bw, kLine};
    y += kLine + kGapY;
  }
  if (song && !m.gone) l.song = {p, y, right - p, kCtl}, y += kCtl + kGapY;
  if (m.gone) {
    if (locatable(a, m)) {
      const float bw = std::max(kField, labelW(a, "Locate...") + 20);
      l.locate = {right - bw, y, bw, kCtl};
      y += kCtl + kGapY;
    }
  } else if (m.sound || m.kind == Kind::Instrument || m.kind == Kind::DrumKit) {
    const bool opts = m.sound;
    float x = p;
    if (opts) {
      const float ow = 16 + labelW(a, "Options");
      l.options = {p, y, ow + 9, kCtl};
      if (changed()) l.dot = {p + ow + 3, y, 5, kCtl};
      x = p + ow + 18;
    }
    l.speaker = {x, y, 13, kCtl};
    l.percent = {right - 30, y, 30, kCtl};
    l.volume = {x + 17, y, right - 36 - (x + 17), kCtl};
    y += kCtl + kGapY;
    if (opts && a.settings.getBool("preview.options")) {
      auto put = [&](Row& r, float fw) {
        r.label = {p, y, right - p - fw - kGapX, kCtl};
        r.field = {right - fw, y, fw, kCtl};
        y += kCtl + kGapY;
      };
      put(l.sync, std::max(kField, 2 * segW(a, kOnOff, 2, 35) + 4));
      put(l.quant, std::max(kField, fieldW(a)));
      put(l.pitch, kField);
      put(l.speed, kField);
    }
  }
  if (m.v.tags && !song) {
    const float fw = std::min(kField, std::max(kField, labelW(a, "+ tag") + 14));
    l.tagField = {right - fw, y, fw, kCtl};
    l.tags = {p, y, right - p - fw - kGapX, kCtl};
    y += kCtl + kGapY;
  }
  l.height = y;
  return l;
}

// ---- drawing ----

// The stop mark and the loading ring, the same on the button and in a list's row.
ImU32 playingInk() {
  const auto& P = pal();
  return theme::readableOnEach(P.hot, {P.surface900, P.surface800, P.surface700, P.surface600, P.well}, 3.0f);
}

struct Dev {
  std::string text, says, facts, rows;
  std::map<std::string, ImVec2> parts;
  bool playhead = false;
};
std::map<std::string, Dev>& dev() {
  static std::map<std::string, Dev> d;
  return d;
}

class Painter {
 public:
  Painter(App& a, const Model& m, const Lay& l, ImVec2 at, float w) : a(a), m(m), l(l), at(at), w(w), P(pal()), dl(ImGui::GetWindowDrawList()), trk(tracker(a)), d(dev()[m.v.from]) {
    d = {};
  }
  PanelResult run();

 private:
  App& a;
  const Model& m;
  const Lay& l;
  ImVec2 at;
  float w;
  const theme::Palette& P;
  ImDrawList* dl;
  bool trk;
  Dev& d;
  PanelResult res;

  ImVec2 p0(const Box& b) const { return ImVec2(at.x + b.x, at.y + b.y); }
  ImVec2 p1(const Box& b) const { return ImVec2(at.x + b.x + b.w, at.y + b.y + b.h); }
  ImVec2 mid(const Box& b) const { return ImVec2(at.x + b.x + b.w * 0.5f, at.y + b.y + b.h * 0.5f); }
  ImU32 ground() const { return trk ? P.surface800 : P.surface900; }
  ImU32 lit(ImU32 on) const { return theme::readableOnEach(P.hot, {on}); }

  bool button(const char* id, const Box& b, const char* part, const char* name, const char* hint, const std::string& value = {}) {
    ImGui::SetCursorScreenPos(p0(b));
    const bool r = ImGui::InvisibleButton(id, ImVec2(b.w, b.h));
    if (r && trk) trackerview::keepKeysHere();
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr(name), value);
    if (hint) ui::Hint(hint);
    d.parts[part] = mid(b);
    return r;
  }
  void text(float x, float y, float h, const std::string& t, ImU32 col, ImFont* f = nullptr, float size = kText) {
    dl->AddText(f ? f : a.fontRegular, size, ImVec2(std::round(at.x + x), std::round(at.y + y + (h - size) * 0.5f)), col, t.c_str());
  }
  void face(const Box& b, bool hov, bool held, bool on = false) {
    if (trk) {
      trackerview::bevelBox(dl, p0(b), p1(b), held);
      if (hov && !held) dl->AddRectFilled(ImVec2(p0(b).x + 2, p0(b).y + 2), ImVec2(p1(b).x - 2, p1(b).y - 2), theme::withAlpha(P.surface600, 0.6f));
    } else if (look::styled()) {
      look::hookFace(dl, p0(b), p1(b), theme::radius(), (hov ? look::Hover : 0) | (held ? look::Active : 0), P.hot, true);
    } else {
      dl->AddRectFilled(p0(b), p1(b), held || hov ? P.surface600 : P.surface700, theme::radius());
    }
    (void)on;
  }
  void well(const Box& b, ImU32 fill) {
    if (trk) trackerview::bevelBox(dl, p0(b), p1(b), true);
    else if (look::styled()) look::hookInset(dl, p0(b), p1(b), theme::radius(), fill);
    else dl->AddRectFilled(p0(b), p1(b), fill, theme::radius());
    if (!trk && (!P.dark || P.high)) dl->AddRect(p0(b), p1(b), P.line, theme::radius());
  }
  // A value's field: a click, or a drag, changes it.
  bool field(const char* id, const Box& b, const char* part, const char* name, const std::string& value, bool enabled, const char* hint, bool dim) {
    ImGui::BeginDisabled(!enabled);
    const bool r = button(id, b, part, name, nullptr, value);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::Hint(hint);
    const bool hov = enabled && (ImGui::IsItemHovered() || ImGui::IsItemActive());
    well(b, P.field);
    if (hov && !trk) dl->AddRect(p0(b), p1(b), P.lineStrong, theme::radius());
    const float tw = widthOf(a.fontMono, kText, value);
    text(b.x + (b.w - tw) * 0.5f, b.y, b.h, value, rowInk(dim, P.field), a.fontMono);
    row(part, b, rowInk(dim, P.field));
    return r;
  }
  // A row that does nothing now: its name and its value both in the quiet text, as near to it as 4.5:1 on what is under them allows.
  ImU32 rowInk(bool dim, ImU32 under) const { return dim ? theme::readableOnEach(P.textDim, {under}) : P.text; }
  ImU32 namesGround() const { return trk ? P.surface700 : P.surface900; }
  void label(const Row& r, const char* english, bool dim = false) {
    text(r.label.x, r.label.y, kCtl, i18n::tr(english), rowInk(dim, namesGround()));
    row(english, {r.label.x, r.label.y, r.field.x - r.label.x, kCtl}, rowInk(dim, namesGround()));
  }
  // The panel's other quiet texts, on the panel itself.
  ImU32 quiet() const { return rowInk(true, namesGround()); }
  void quietText(const char* what, float x, float y, float h, const std::string& t, bool hot = false) {
    const ImU32 ink = hot ? P.text : quiet();
    text(x, y, h, t, ink);
    row(what, {x, y, widthOf(a.fontRegular, kText, t), h}, ink);
  }
  bool tagInput(const char* id, char* buf, size_t size) {
    const bool r = ImGui::InputTextWithHint(id, i18n::tr("+ tag"), buf, size, ImGuiInputTextFlags_EnterReturnsTrue) && buf[0];
    const ImVec2 q0 = ImGui::GetItemRectMin(), q1 = ImGui::GetItemRectMax();
    row("tag field", {q0.x - at.x, q0.y - at.y, q1.x - q0.x, q1.y - q0.y}, ImGui::GetColorU32(ImGuiCol_TextDisabled));
    return r;
  }
  void row(const char* what, const Box& b, ImU32 ink) {  // (dev: its box and its colour, for the contrast test)
    char t[160];
    std::snprintf(t, sizeof t, "\npreviewrow [%s] ink %02x%02x%02x%02x box %.0f %.0f %.0f %.0f", what, ink & 255, (ink >> 8) & 255, (ink >> 16) & 255, ink >> 24, static_cast<double>(p0(b).x), static_cast<double>(p0(b).y),
                  static_cast<double>(p1(b).x), static_cast<double>(p1(b).y));
    d.rows += t;
  }

  // The shared switch; in the Tracker with its square faces.
  bool switches(const char* id, const char* const* labels, int n, int* v, float each, float h, const char* const* hints) {
    if (!trk) return ui::Segmented(id, labels, n, v, each, h, hints);
    const ui::ControlStyleScope square(ui::ControlStyle::Tracker);
    return ui::Segmented(id, labels, n, v, each, h, hints);
  }
  void playButton();
  void head();
  void wave();
  void options();
  void volumeRow();
  void tagRow();
  void menus();
  void tagPopup();
};

void Painter::playButton() {
  const Box& b = l.play;
  if (m.gone) {
    ui::drawIcon(dl, ui::Icon::Warning, mid(b), std::round(b.h * 0.6f), lit(ground()));
    return;
  }
  const bool can = playable(m);
  ImGui::BeginDisabled(!can);
  const bool go = button("##pvplay", b, "play", m.plays ? i18n::N_("Stop") : i18n::N_("Play"),
                         m.loading ? i18n::N_("Loading: a click stops it") : m.plays ? i18n::N_("Stop the preview") : i18n::N_("Play this sound"), m.name);
  ImGui::EndDisabled();
  face(b, can && ImGui::IsItemHovered(), can && ImGui::IsItemActive());
  const ImU32 on = playingInk();
  if (m.loading) ui::Spinner(dl, mid(b), 5.5f, on);
  else ui::drawIcon(dl, m.plays ? ui::Icon::Stop : ui::Icon::Play, mid(b), l.wide ? 14.0f : 12.0f, m.plays ? on : theme::withAlpha(P.text, can ? 1.0f : 0.45f));
  if (go) toggle(a, m.v.shown, m.v.from);
}

void Painter::head() {
  // The name (whole) and the facts; a file is dragged by them into the song.
  const float tx = l.textX;
  float tw = 0;
  for (size_t i = 0; i < l.name.size(); ++i) {
    text(tx, l.nameY + kNameLine * static_cast<float>(i), kNameLine, l.name[i], P.text, a.fontBold, kName);
    tw = std::max(tw, widthOf(a.fontBold, kName, l.name[i]));
  }
  if (!m.v.shown) {
    quietText("facts", tx, l.subY, kLine, l.sub[0]);
    return;
  }
  ImGui::SetCursorScreenPos(ImVec2(at.x + tx, at.y + l.nameY));
  ImGui::InvisibleButton("##infotitle", ImVec2(std::max(24.0f, l.wide ? l.wave.x - 10 - tx : w - pad(a) - 15 - 4 - tx), kNameLine * static_cast<float>(l.name.size())));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Label, m.name);
  d.parts["name"] = ImVec2(at.x + tx + 20, at.y + l.nameY + 8);
  if (!m.path.empty() && !m.gone) browserui::fileDragSource(m.path);
  std::string drawn;
  for (const std::string& t : l.name) drawn += t;
  const std::string drag = i18n::tr("Drag into the playlist, channel rack, or a sampler");
  ui::Hint(drawn.find("\xE2\x80\xA6") != std::string::npos ? m.name + kDot + drag : drag);
  std::string all;
  for (const auto* v : {&m.facts, &m.more})
    for (const std::string& f : *v) all += (all.empty() ? "" : kDot) + f;
  bool hot = false;
  if (l.uses) {
    if (button("##pvuses", l.uses, "uses", i18n::N_("Where the song uses it"), nullptr, all) && !m.uses.clips.empty()) showNextUse(a, m.v.shown);
    hot = ImGui::IsItemHovered() && !m.uses.clips.empty();
    ui::Hint(m.uses.clips.empty() ? all : std::string(i18n::tr("Click: show where the song uses it, the next click the next place")) + kDot + all);
  } else {
    const float sw = l.wide ? l.wave.x - 10 - tx : w - pad(a) - 35 - kGapX - tx;
    ImGui::SetCursorScreenPos(ImVec2(at.x + tx, at.y + l.subY));
    ImGui::InvisibleButton("##pvfacts", ImVec2(std::max(8.0f, sw), kLine * static_cast<float>(l.sub.size())));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Label, all);
    ui::Hint(all);
  }
  for (size_t i = 0; i < l.sub.size(); ++i) {
    const float y = l.subY + kLine * static_cast<float>(i);
    quietText("facts", tx, y, kLine, l.sub[i], hot);
    if (l.uses && !m.uses.clips.empty()) {
      const float ux = std::round(at.x + tx), uy = std::round(at.y + y + kLine - 1);
      dl->AddRectFilled(ImVec2(ux, uy), ImVec2(ux + widthOf(a.fontRegular, kText, l.sub[i]), uy + 1), hot ? P.text : quiet());
    }
  }
  if (l.fromLabel) {
    quietText("from", l.fromLabel.x, l.fromLabel.y, kLine, i18n::tr(fromText(m.v.elsewhere)));
    if (l.back && button("##pvback", l.back, "back", i18n::N_("Back to selected"), i18n::N_("Shows the selected file again; the sound plays on"))) res.back = true;
    const bool h = l.back && ImGui::IsItemHovered();
    if (l.back) quietText("back", l.back.x, l.back.y, kLine, i18n::tr("Back to selected"), h);
    if (l.back) dl->AddRectFilled(ImVec2(p0(l.back).x, std::round(p1(l.back).y - 1)), ImVec2(p1(l.back).x, std::round(p1(l.back).y)), h ? P.text : quiet());
  }
  auto icon = [&](const char* id, const Box& b, const char* part, ui::Icon i, bool on, const char* name, const char* hint) {
    const bool r = button(id, b, part, name, hint);
    ui::drawIcon(dl, i, ImVec2(std::round(mid(b).x), std::round(mid(b).y)), 13, on ? lit(ground()) : ImGui::IsItemHovered() ? P.text : P.textDim);
    return r;
  };
  if (l.close && icon("##closeinfo", l.close, "close", ui::Icon::Close, false, i18n::N_("Close"), m.v.elsewhere.empty() ? "Close the file info" : i18n::N_("Back to the selected file"))) {
    if (m.v.elsewhere.empty()) res.close = true;
    else res.back = true;
  }
  if (l.star) {
    const bool st = browserui::starred(m.path);
    if (icon("##star", l.star, "star", st ? ui::Icon::StarFilled : ui::Icon::Star, st, i18n::N_("Star"), st ? "Starred (click to remove the star)" : "Star this file (Starred tab)"))
      browserui::flipStar(m.path);
    if (a11ytree::collecting() && st) a11ytree::states(a11y::state::Checked);
  }
  if (l.menu && icon("##pvmore", l.menu, "menu", ui::Icon::More, false, i18n::N_("More"), i18n::N_("What can be done with this file"))) ImGui::OpenPopup("##pvmenu");
}

std::string clock(double seconds) {
  char b[24];
  const int t = static_cast<int>(std::floor(std::max(0.0, seconds) * 10 + 1e-6));
  std::snprintf(b, sizeof b, "%d:%02d.%d", t / 600, t / 10 % 60, t % 10);
  return b;
}
const char* jumpText(int quant) {
  static const char* const k[4] = {i18n::N_("Jumps on the next 1/8"), i18n::N_("Jumps on the next 1/4"), i18n::N_("Jumps on the next 1/2"), i18n::N_("Jumps on the next bar")};
  return k[std::clamp(quant, 0, 3)];
}

void Painter::wave() {
  const Box& b = l.wave;
  if (!b) return;
  const ImVec2 q0 = p0(b), q1 = p1(b);
  const float r = trk ? 0.0f : theme::radius();
  well(b, P.well);
  d.parts["wave"] = mid(b);
  if (m.kind == Kind::DrumKit && !m.gone) return browserui::kitPads(a, dl, q0, q1, m.path);
  const auto say = [&](const char* t) { theme::centreText(dl, a.fontRegular, kText, ImVec2(q0.x + 6, q0.y), ImVec2(q1.x - 6, q1.y), P.textDim, t), row((std::string("message ") + t).c_str(), b, P.textDim); };
  if (l.locate && l.wide) {
    // (the button stands in the middle of the well)
  } else if (m.message) {
    say(i18n::tr(m.message));
  }
  const bool drawn = m.sound && !m.gone && !m.message && !m.peaks.empty();
  const float ww = std::max(1.0f, b.w);
  const float inset = trk ? 1.0f : 0.0f;
  dl->PushClipRect(ImVec2(q0.x + inset, q0.y + inset), ImVec2(q1.x - inset, q1.y - inset), true);
  auto xOf = [&](double frame) { return q0.x + static_cast<float>(std::clamp(m.frames > 0 ? frame / m.frames : 0.0, 0.0, 1.0)) * ww; };
  const bool eighths = browserui::previewQuant() == 0;
  if (drawn && m.pos >= 0)  // what has played: behind the waveform, so that has one colour
    dl->AddRectFilled(q0, ImVec2(std::round(q0.x + std::clamp(m.pos, 0.0f, 1.0f) * ww), q1.y), theme::withAlpha(P.hot, 0.14f), r);
  if (drawn) {
    // The beats, faint and behind the waveform; every fourth when they would stand too close.
    if (m.beats.beatFrames > 0) {
      const float step = static_cast<float>(m.beats.beatFrames / m.frames) * ww;
      const int each = step >= 6 ? 1 : step * 4 >= 6 ? 4 : 0;
      for (int k = each; each && k * m.beats.beatFrames < m.frames - 1; k += each) {
        const float x = std::round(xOf(k * m.beats.beatFrames));
        dl->AddRectFilled(ImVec2(x, q0.y), ImVec2(x + 1, q1.y), theme::withAlpha(P.lineStrong, k % 4 == 0 ? 0.9f : 0.5f));
      }
    }
    const float cy = std::round((q0.y + q1.y) * 0.5f), hh = b.h * 0.5f - 2;
    // One pixel of sound, one of gap, on whole pixels: placed in between, some would look paler than others.
    const float px = 1.0f / std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.x), x0 = std::round(q0.x / px) * px;
    const int bars = std::max(1, static_cast<int>(ww / 2));
    const ImU32 wc = theme::readableOnEach(theme::rgb(theme::role::kPaint, 1.0f), {P.well, theme::mix(P.well, P.hot, 0.14f)}, 3.0f);
    const trackerview::Aliased hard(trk ? dl : nullptr);
    for (int i = 0; i < bars; ++i) {
      const size_t f = static_cast<size_t>(i) * m.peaks.size() / static_cast<size_t>(bars), t = std::max(f + 1, static_cast<size_t>(i + 1) * m.peaks.size() / static_cast<size_t>(bars));
      float v = 0;
      for (size_t k = f; k < t && k < m.peaks.size(); ++k) v = std::max(v, m.peaks[k]);
      const float h = std::max(px, std::round(std::min(1.0f, v) * hh / px) * px), x = x0 + 2.0f * static_cast<float>(i);
      dl->AddRectFilled(ImVec2(x, cy - h), ImVec2(x + 1, cy + h), wc);
    }
  }
  if (m.pos >= 0 && drawn) {
    const float x = std::round(q0.x + std::clamp(m.pos, 0.0f, 1.0f) * ww);
    dl->AddRectFilled(ImVec2(x - 0.5f, q0.y), ImVec2(x + 1, q1.y), P.hot);
  }
  d.says.clear();
  if (m.waiting) {  // it has its start to come
    const char* t = i18n::tr(kWaits[std::clamp(browserui::previewQuant(), 0, 3)]);
    const float tw = widthOf(a.fontRegular, kText, t);
    d.says = t;
    dl->AddRectFilled(ImVec2(q1.x - tw - 12, q0.y + 3), ImVec2(q1.x - 4, q0.y + 17), theme::withAlpha(P.surface950, P.dark ? 0.85f : 0.9f), trk ? 0.0f : 3.0f);
    dl->AddText(a.fontRegular, kText, ImVec2(std::round(q1.x - tw - 8), q0.y + 4), P.text, t);
    row("waits", {b.x + b.w - tw - 12, b.y + 3, tw + 8, 14}, P.text);
  }
  // Pointer and keys.
  ImGui::SetCursorScreenPos(q0);
  ImGui::InvisibleButton("##wave", ImVec2(ww, b.h), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const ImGuiID id = ImGui::GetItemID();
  const bool hov = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
  if (!m.sound || m.gone) {
    dl->PopClipRect();
    if (!m.gone && !m.path.empty()) browserui::fileDragSource(m.path), ui::Hint("Drag into the project");
    return;
  }
  const bool inTime = m.sounding && m.queue.beats.beatFrames > 0 && a.engine.playing();  // a jump waits for the line
  const ImGuiIO& io = ImGui::GetIO();
  const double at01 = std::clamp((static_cast<double>(io.MousePos.x) - q0.x) / ww, 0.0, 0.9999);
  const double frame = at01 * m.frames;
  const auto lands = [&](double f, bool exact) { return inTime ? previewSnap(m.beats, f, eighths, exact) : f; };
  static ImGuiID held = 0, keysOn = 0;
  static bool jumped = false, exactKey = false;
  static float lastX = 0;
  static double keyFrame = 0;
  const bool onMark = m.queue.queued && std::fabs(xOf(m.queue.pos) - io.MousePos.x) <= 5.0f;
  const bool down = hov && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right));
  if (down) {
    held = id, lastX = io.MousePos.x, jumped = false;
    if (inTime && onMark) a.engine.cancelPreviewJump(), jumped = true;  // a click on the mark takes the jump back
    else if (!inTime) jump(a, m.v.shown, m.v.from, frame, m.frames > 0 ? m.frames : 1.0, io.KeyShift), jumped = true;
  } else if (held == id && active) {
    if (std::fabs(io.MousePos.x - lastX) >= 2.0f) {
      lastX = io.MousePos.x;
      if (inTime) jumped = false;  // (the line moves along, the jump is queued on release)
      else jump(a, m.v.shown, m.v.from, frame, m.frames > 0 ? m.frames : 1.0, true);
    }
  } else if (held == id) {
    held = 0;
    if (!jumped && inTime) jump(a, m.v.shown, m.v.from, frame, m.frames, io.KeyShift);
  }
  // With the keys: Left / Right by a beat, Shift by a tenth of it, Home / End, Enter goes there.
  a11ykeys::noteKnob(id);  // (the arrows are its own, they do not go on to the next control)
  const bool focus = a11ykeys::focusedItem() == id && id != 0;
  if (focus) {
    const double one = m.beats.beatFrames > 0 ? m.beats.beatFrames * (eighths ? 0.5 : 1.0) : m.frames / 100;
    if (keysOn != id) keysOn = id, exactKey = false, keyFrame = m.pos >= 0 ? lands(m.pos * m.frames, false) : 0;
    const auto hit = [&](ImGuiKey k) {
      ImGui::SetKeyOwner(k, id);
      return ImGui::IsKeyPressed(k, ImGuiInputFlags_Repeat, id);
    };
    const int dir = (hit(ImGuiKey_RightArrow) || hit(ImGuiKey_UpArrow) ? 1 : 0) - (hit(ImGuiKey_LeftArrow) || hit(ImGuiKey_DownArrow) ? 1 : 0);
    if (dir) {
      exactKey = exactKey || io.KeyShift || m.beats.beatFrames <= 0;
      keyFrame = io.KeyShift || m.beats.beatFrames <= 0 ? keyFrame + dir * (io.KeyShift ? one * 0.1 : one)
                                                       : (dir > 0 ? std::floor(keyFrame / one + 1e-6) + 1 : std::ceil(keyFrame / one - 1e-6) - 1) * one;
      if (!io.KeyShift && m.beats.beatFrames > 0) exactKey = false;
    }
    if (const int page = (hit(ImGuiKey_PageUp) ? 1 : 0) - (hit(ImGuiKey_PageDown) ? 1 : 0)) keyFrame += page * 4 * (m.beats.beatFrames > 0 ? m.beats.beatFrames : m.frames / 40);
    if (hit(ImGuiKey_Home)) keyFrame = 0;
    if (hit(ImGuiKey_End)) keyFrame = m.beats.beatFrames > 0 ? std::floor((m.frames - 1) / one) * one : m.frames * 0.9999;
    keyFrame = clampSafe(keyFrame, 0.0, m.frames * 0.9999);
    if (hit(ImGuiKey_Enter) || hit(ImGuiKey_KeypadEnter)) {
      if (m.queue.queued && std::fabs(m.queue.pos - keyFrame) < 2) a.engine.cancelPreviewJump();
      else jump(a, m.v.shown, m.v.from, keyFrame, m.frames, true);
    }
  } else if (keysOn == id) {
    keysOn = 0;
  }
  if (const auto req = a11ykeys::takeRemote(id); req.kind != a11ykeys::Remote::None && m.frames > 0) {
    const double one = m.beats.beatFrames > 0 ? m.beats.beatFrames * (eighths ? 0.5 : 1.0) : m.frames / 100, from = m.queue.queued ? m.queue.pos : m.pos >= 0 ? m.pos * m.frames : 0;
    double to = req.kind == a11ykeys::Remote::SetValue ? req.value * m.rate : req.kind == a11ykeys::Remote::Increment ? from + one : from - one;
    if (req.kind != a11ykeys::Remote::Press) jump(a, m.v.shown, m.v.from, clampSafe(lands(to, false), 0.0, m.frames * 0.9999), m.frames, true);
  }
  // Where it would land: a dashed line under the pointer or the keys.
  const auto dashed = [&](float x, ImU32 col) {
    for (float y = q0.y + 1; y < q1.y; y += 4) dl->AddRectFilled(ImVec2(x, y), ImVec2(x + 1, std::min(q1.y, y + 2)), col);
  };
  if (drawn && m.frames > 0 && (hov || active || focus)) {
    const double f = hov || active ? lands(frame, io.KeyShift) : keyFrame;
    dashed(std::round(xOf(f)), P.text);
  }
  // The queued jump: a flag at its place, whose line fills from below until it comes.
  if (m.queue.queued && drawn) {
    const float x = std::round(xOf(m.queue.pos)), left = x + 13 > q1.x ? -1.0f : 1.0f;
    dl->AddRectFilled(ImVec2(x, q0.y), ImVec2(x + 2, q1.y), P.text);
    const float top = q1.y - static_cast<float>(std::clamp(m.queue.fill, 0.0, 1.0)) * b.h;
    dl->AddRectFilled(ImVec2(x - 1, top), ImVec2(x + 3, q1.y), P.hot);
    const float fx = left > 0 ? x : x + 2;
    dl->AddRectFilled(ImVec2(std::min(fx, fx + left * 13), q0.y), ImVec2(std::max(fx, fx + left * 13), q0.y + 13), P.text);
    ui::drawIcon(dl, ui::Icon::Flag, ImVec2(fx + left * 6.5f, q0.y + 6.5f), 10, theme::contrastText(P.text));
    d.parts["mark"] = ImVec2(x, mid(b).y);
  }
  dl->PopClipRect();
  if (focus) dl->AddRect(ImVec2(q0.x - 1, q0.y - 1), ImVec2(q1.x + 1, q1.y + 1), P.focus, r, 0, 1.5f);
  const int quant = browserui::previewQuant();
  if (m.queue.queued) ui::Hint(std::string(i18n::tr(jumpText(quant))) + kDot + i18n::tr("click the mark or press Esc to take it back"));
  else if (inTime) ui::Hint(std::string(i18n::tr(jumpText(quant))) + kDot + i18n::tr("Shift: this very point"));
  else ui::Hint("Click or right-click to play from here \xC2\xB7 drag to scrub");
  if (a11ytree::collecting()) {
    const double here = focus ? keyFrame : m.pos >= 0 ? m.pos * m.frames : 0;
    char name[400], v[200];
    std::snprintf(name, sizeof name, i18n::tr("Waveform of %s"), m.name.c_str());
    std::snprintf(v, sizeof v, i18n::tr("%s of %s"), clock(here / std::max(1.0, m.rate)).c_str(), clock(m.frames / std::max(1.0, m.rate)).c_str());
    std::string value = v;
    const auto beat = [&](double f) {
      char t[64];
      std::snprintf(t, sizeof t, i18n::tr("beat %d"), static_cast<int>(std::floor(f / m.beats.beatFrames + 0.01)) + 1);
      return std::string(t);
    };
    if (m.beats.beatFrames > 0) value += ", " + beat(here);
    if (m.queue.queued) value += std::string(", ") + i18n::tr("queued") + ": " + beat(m.queue.pos) + ", " + i18n::tr(jumpText(quant));
    a11ytree::node(a11y::Role::Slider, name, value);
    a11ytree::range(0, m.frames / std::max(1.0, m.rate), 0, here / std::max(1.0, m.rate));
    a11ytree::adjustable();
  }
}

void Painter::options() {
  const int ch = changed();
  std::string what;
  if (ch & kSyncChanged) what += std::string(i18n::tr("Sync")) + " " + i18n::tr("On");
  if (ch & kStartChanged) what += (what.empty() ? "" : ", ") + std::string(i18n::tr("Start on next")) + " " + i18n::tr(kQuant[std::clamp(browserui::previewQuant(), 0, 3)]);
  char st[24];
  const int semis = static_cast<int>(std::lround(browserui::previewPitchSt()));
  std::snprintf(st, sizeof st, semis > 0 ? "+%d st" : "%d st", semis);
  if (ch & kPitchChanged) what += (what.empty() ? "" : ", ") + std::string(i18n::tr("Pitch")) + " " + st;
  if (ch & kSpeedChanged) what += (what.empty() ? "" : ", ") + std::string(i18n::tr("Speed")) + " " + kSpeed[std::clamp(browserui::previewSpeedIdx(), 0, 2)];
  if (l.options) {
    const bool open = a.settings.getBool("preview.options");
    if (button("##pvoptions", l.options, "options", i18n::N_("Options"), nullptr, ch ? std::string(i18n::tr("Changed")) + ": " + what : std::string()))
      a.settings.set("preview.options", !open);
    if (a11ytree::collecting()) a11ytree::states(open ? a11y::state::Expanded : a11y::state::Collapsed);
    ui::Hint(ch ? std::string(i18n::tr("Changed")) + ": " + what : std::string(i18n::tr("Sync, start, pitch and speed of the preview")));
    const bool h = ImGui::IsItemHovered();
    ui::drawIcon(dl, open ? ui::Icon::ChevronDown : ui::Icon::Chevron, ImVec2(p0(l.options).x + 4, mid(l.options).y), 11, h ? P.text : P.textDim);
    text(l.options.x + 14, l.options.y, kCtl, i18n::tr("Options"), P.text);
    if (l.dot) dl->AddCircleFilled(ImVec2(p0(l.dot).x + 2.5f, mid(l.dot).y), 2.5f, theme::readableOnEach(P.hot, {ground()}, 3.0f), 12);
  }
  int& q = browserui::previewQuant();
  float& pitch = browserui::previewPitchSt();
  int& sp = browserui::previewSpeedIdx();
  if (browserui::menuOpen("##pvquantpop")) {
    browserui::menuHeading("Start on next");
    for (int k = 0; k < 4; ++k)
      if (ImGui::MenuItem(i18n::tr(kQuant[k]), nullptr, q == k)) q = k, browserui::syncPreviewControls(a);
    browserui::menuClose();
  }
  if (browserui::menuOpen("##pvpitchctx")) {
    if (ImGui::MenuItem(i18n::tr("Reset pitch (0 st)"), nullptr, false, semis != 0)) pitch = 0, browserui::syncPreviewControls(a);
    bool& carry = browserui::previewCarryPitch();
    if (ImGui::MenuItem(i18n::tr("Carry pitch when dragging into project"), nullptr, carry)) carry = !carry;
    browserui::menuClose();
  }
  if (browserui::menuOpen("##pvspeedpop")) {
    browserui::menuHeading("Speed");
    for (int k = 0; k < 3; ++k)
      if (ImGui::MenuItem(kSpeed[k], nullptr, sp == k)) sp = k, browserui::syncPreviewControls(a);
    browserui::menuClose();
  }
  if (!l.sync.field) return;
  const bool own = !m.inSong;
  auto seg = [&](const char* id, const Box& b, const char* part, const char* const* labels, int* v, const char* const* hints) {
    ImGui::SetCursorScreenPos(p0(b));
    ImGui::PushFont(a.fontRegular, kText);
    const bool r = switches(id, labels, 2, v, (b.w - 4) * 0.5f, b.h, hints);
    ImGui::PopFont();
    d.parts[std::string(part) + "0"] = ImVec2(p0(b).x + b.w * 0.25f, mid(b).y), d.parts[std::string(part) + "1"] = ImVec2(p0(b).x + b.w * 0.75f, mid(b).y);
    return r;
  };
  static const char* const kSyncHints[2] = {i18n::N_("The sound plays at its own tempo, at once"), i18n::N_("Tempo sync: previews (and audio clips dropped on the playlist) follow the song tempo when the file's tempo is known")};
  label(l.sync, "Sync");
  int on = browserui::previewSync() ? 1 : 0;
  const auto again = [&] {  // what plays takes it up at once
    if (m.plays) play(a, m.v.shown, m.v.from, on || m.pos < 0 ? -1.0 : static_cast<double>(m.pos));
  };
  if (seg("##pvsync", l.sync.field, "sync", kOnOff, &on, kSyncHints)) browserui::previewSync() = on == 1, again();
  // K-554: dim when it does nothing for this sound, and the hint says why.
  const browserui::PreviewStart start = browserui::previewStart(a, m.path);
  const char* const startHint = start == browserui::PreviewStart::SyncOff   ? i18n::N_("Start on next: Sync is off, so the preview starts at once")
                                : start == browserui::PreviewStart::NoTempo ? i18n::N_("Start on next: this file has no tempo, so its preview starts at once")
                                : start == browserui::PreviewStart::Stopped ? i18n::N_("Start on next: while the song plays, the preview waits for this step of the song. The song is stopped, so it starts at once")
                                                                            : i18n::N_("Where a synced preview starts and jumps while the song plays (click to choose)");
  const bool atOnce = start == browserui::PreviewStart::SyncOff || start == browserui::PreviewStart::NoTempo;
  label(l.quant, "Start on next", atOnce);
  if (field("##pvquant", l.quant.field, "quant", i18n::N_("Start on next"), i18n::tr(kQuant[std::clamp(q, 0, 3)]), true, startHint, atOnce))
    ImGui::OpenPopup("##pvquantpop");
  const char* songs = i18n::N_("The song's own pitch and length are heard; Original plays the file and can change them");
  label(l.pitch, "Pitch", !own);
  field("##pvpitch", l.pitch.field, "pitch", i18n::N_("Pitch"), own ? st : "0 st", own,
        own ? i18n::N_("Preview pitch in semitones \xC2\xB7 drag up or down, double-click: back to 0, right-click: carry it into the song") : songs, !own);
  if (own) {
    const ImGuiID id = ImGui::GetItemID();
    static float y0 = 0, v0 = 0;
    auto set = [&](float v) {
      v = std::clamp(std::round(v), -12.0f, 12.0f);
      if (v != pitch) pitch = v, browserui::syncPreviewControls(a);
    };
    if (ImGui::IsItemActivated()) y0 = ImGui::GetIO().MousePos.y, v0 = pitch;
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) set(v0 + (y0 - ImGui::GetIO().MousePos.y) / 6);
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) set(0), v0 = 0;
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##pvpitchctx");
    a11ykeys::noteKnob(id);
    double n = 0;
    bool done = false;
    if (a11ykeys::stepKeys(id, (pitch + 12) / 24.0, 1 / 24.0, 0.5, &n, &done)) set(static_cast<float>(n * 24 - 12));
    if (const auto rq = a11ykeys::takeRemote(id); rq.kind != a11ykeys::Remote::None && rq.kind != a11ykeys::Remote::Press)
      set(rq.kind == a11ykeys::Remote::SetValue ? static_cast<float>(rq.value) : pitch + (rq.kind == a11ykeys::Remote::Increment ? 1.0f : -1.0f));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Slider, i18n::tr("Pitch"), st), a11ytree::range(-12, 12, 1, static_cast<double>(pitch)), a11ytree::adjustable();
  }
  label(l.speed, "Speed", !own);
  if (field("##pvspeed", l.speed.field, "speed", i18n::N_("Speed"), kSpeed[own ? std::clamp(sp, 0, 2) : 1], own, own ? i18n::N_("Speed: every preview plays at half, normal or double speed and keeps its pitch (click to choose)") : songs, !own))
    ImGui::OpenPopup("##pvspeedpop");
}

void Painter::volumeRow() {
  if (!l.volume) return;
  const Box& b = l.volume;
  ImGui::SetCursorScreenPos(p0(b));
  ImGui::InvisibleButton("##pvvolume", ImVec2(b.w, b.h));
  const ImGuiID id = ImGui::GetItemID();
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  d.parts["volume"] = mid(b);
  ui::drawIcon(dl, ui::Icon::SpeakerSmall, mid(l.speaker), 13, P.textDim);
  double v = volume(a);
  const float x0 = p0(b).x + 3, x1 = p1(b).x - 3, cy = std::round(mid(b).y);
  if (act) setVolume(a, (static_cast<double>(ImGui::GetIO().MousePos.x) - x0) / std::max(1.0f, x1 - x0));
  if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) setVolume(a, 1);
  a11ykeys::noteKnob(id);
  double n = 0;
  bool done = false;
  if (a11ykeys::stepKeys(id, v, 0.05, 1.0, &n, &done)) setVolume(a, n);
  if (const auto rq = a11ykeys::takeRemote(id); rq.kind != a11ykeys::Remote::None && rq.kind != a11ykeys::Remote::Press)
    setVolume(a, rq.kind == a11ykeys::Remote::SetValue ? rq.value / 100 : v + (rq.kind == a11ykeys::Remote::Increment ? 0.05 : -0.05));
  v = volume(a);
  char t[12];
  std::snprintf(t, sizeof t, "%.0f%%", v * 100);
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Slider, i18n::tr("Preview volume"), t), a11ytree::range(0, 100, 5, v * 100), a11ytree::adjustable();
  ui::Hint("Volume of every preview \xC2\xB7 double-click: 100%");
  const float q = std::round(x0 + static_cast<float>(v) * (x1 - x0)), r = trk ? 0.0f : 2.0f;
  dl->AddRectFilled(ImVec2(x0, cy - 2), ImVec2(x1, cy + 2), P.dark ? P.field : P.lineStrong, r);
  if (q > x0 + 1) dl->AddRectFilled(ImVec2(x0, cy - 2), ImVec2(q, cy + 2), P.hot, r);
  dl->AddRectFilled(ImVec2(q - 3, cy - 6), ImVec2(q + 3, cy + 6), hov || act ? P.text : theme::mix(P.text, ground(), 0.12f), trk ? 0.0f : 3.0f);
  const float tw = widthOf(a.fontMono, kText, t);
  text(l.percent.x + l.percent.w - tw, l.percent.y, kCtl, t, P.text, a.fontMono);
}

std::vector<std::string> autosOf(const Model& m) {
  std::vector<std::string> v = m.meta.fileTags;
  for (const std::string& t : browse::autoTags(m.path))
    if (std::find(v.begin(), v.end(), t) == v.end()) v.push_back(t);
  return v;
}
void addTag(const Model& m, const char* t) {
  std::vector<std::string> v = m.meta.tags;
  if (std::find(v.begin(), v.end(), t) == v.end()) v.push_back(t);
  browserui::index().setTags(m.path, v);
}

void Painter::tagRow() {
  if (!l.tagField) return;
  struct Chip {
    std::string text;
    int own;
    float w;
  };
  std::vector<Chip> chips;
  for (size_t i = 0; i < m.meta.tags.size(); ++i)
    if (m.meta.tags[i] != browserui::starTag()) chips.push_back({"#" + m.meta.tags[i], static_cast<int>(i), 0});
  for (const std::string& t : autosOf(m)) chips.push_back({"#" + t, -1, 0});
  for (Chip& c : chips) c.w = std::ceil(widthOf(a.fontRegular, kText, c.text)) + 16;
  // Whole tags only: what has no room is counted, and listed by a click.
  const float moreW = 30;
  size_t n = 0;
  float x = l.tags.x;
  for (; n < chips.size(); ++n) {
    const bool last = n + 1 == chips.size();
    if (x + chips[n].w + (last ? 0 : 4 + moreW) > l.tags.x + l.tags.w + 0.5f) break;
    x += chips[n].w + 4;
  }
  x = l.tags.x;
  int remove = -1;
  auto chip = [&](const Box& b, const std::string& t, bool own, bool hov) {
    if (trk) trackerview::bevelBox(dl, p0(b), p1(b), !own);
    else if (own) dl->AddRectFilled(p0(b), p1(b), theme::withAlpha(P.hot, 0.22f), b.h * 0.5f);
    if (hov) dl->AddRectFilled(p0(b), p1(b), theme::withAlpha(own ? P.danger : P.surface600, own ? 0.35f : 0.6f), trk ? 0.0f : b.h * 0.5f);
    if (!trk && !own) dl->AddRect(p0(b), p1(b), P.lineStrong, b.h * 0.5f);
    text(b.x + 8, b.y, b.h, t, own ? P.text : P.textDim);
    row("tag", b, own ? P.text : P.textDim);
  };
  for (size_t i = 0; i < n; ++i) {
    const Box b{x, l.tags.y + 1, chips[i].w, 20};
    ImGui::PushID(static_cast<int>(i));
    bool hov = false;
    if (chips[i].own >= 0) {
      if (button("##tag", b, "tag", i18n::N_("Remove this tag"), "Click to remove this tag", chips[i].text)) remove = chips[i].own;
      hov = ImGui::IsItemHovered();
    }
    ImGui::PopID();
    chip(b, chips[i].text, chips[i].own >= 0, hov);
    x += chips[i].w + 4;
  }
  if (n < chips.size()) {
    const std::string t = "+" + std::to_string(chips.size() - n);
    const Box b{x, l.tags.y + 1, std::ceil(widthOf(a.fontRegular, kText, t)) + 16, 20};
    std::string all;
    for (size_t i = n; i < chips.size(); ++i) all += (all.empty() ? "" : " ") + chips[i].text;
    if (button("##moretags", b, "moretags", i18n::N_("More tags"), nullptr, all)) ImGui::OpenPopup("##pvtags");
    ui::Hint(all);
    chip(b, t, false, ImGui::IsItemHovered());
  }
  if (remove >= 0) {
    auto t = m.meta.tags;
    t.erase(t.begin() + remove);
    browserui::index().setTags(m.path, t);
  }
  const Box& f = l.tagField;
  static char buf[48] = "";
  if (trk) trackerview::bevelBox(dl, p0(f), p1(f), true);
  ImGui::SetCursorScreenPos(p0(f));
  ImGui::PushFont(a.fontRegular, kText);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(7, (kCtl - ImGui::GetFontSize()) * 0.5f));
  ImGui::SetNextItemWidth(f.w);
  if (tagInput("##addtag", buf, sizeof buf)) addTag(m, buf), buf[0] = 0;
  ImGui::PopStyleVar();
  ImGui::PopFont();
  d.parts["tagfield"] = mid(f);
  ui::Hint("Add a tag (Enter) \xC2\xB7 search with tag:<name>");
}

// Every tag of the file: the wide panel has no row of them, the narrow one may have no room.
void Painter::tagPopup() {
  if (const Box& b = l.menu; l.wide && b) ImGui::SetNextWindowPos(ImVec2(p1(b).x, p1(b).y + 4), ImGuiCond_Appearing, ImVec2(1, 0));  // (under its button)
  if (!browserui::menuOpen("##pvtags")) return;
  browserui::menuHeading("Tags");
  // (what stands beside a tag is there to be read: the quiet text, not a disabled row's)
  const ImU32 under = ImGui::GetColorU32(ImGuiCol_PopupBg, 1.0f), quiet = theme::readableOnEach(P.textDim, {under});
  ImGui::PushStyleColor(ImGuiCol_TextDisabled, quiet);
  int remove = -1;
  for (size_t i = 0; i < m.meta.tags.size(); ++i) {
    if (m.meta.tags[i] == browserui::starTag()) continue;
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::MenuItem(("#" + m.meta.tags[i]).c_str(), i18n::tr("Remove"))) remove = static_cast<int>(i);
    ImGui::PopID();
  }
  ImGui::PushStyleColor(ImGuiCol_Text, quiet);
  ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, 1.0f);
  for (const std::string& t : autosOf(m)) {
    ImGui::MenuItem(("#" + t).c_str(), i18n::tr("From the file"), false, false);
    const ImVec2 q0 = ImGui::GetItemRectMin(), q1 = ImGui::GetItemRectMax();
    row("tag from the file", {q0.x - at.x, q0.y - at.y, q1.x - q0.x, q1.y - q0.y}, ImGui::GetColorU32(ImGuiCol_TextDisabled, ImGui::GetStyle().DisabledAlpha));
  }
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(2);
  if (remove >= 0) {
    auto t = m.meta.tags;
    t.erase(t.begin() + remove);
    browserui::index().setTags(m.path, t);
  }
  static char buf[48] = "";
  ImGui::SetNextItemWidth(-FLT_MIN);
  if (tagInput("##addtag2", buf, sizeof buf)) addTag(m, buf), buf[0] = 0;
  browserui::menuClose();
}

void Painter::menus() {
  bool tags = false;
  if (browserui::menuOpen("##pvmenu")) {
    if (m.v.closes || m.v.shown.ofSong()) {
      browserui::fileMenuItems(a, m.path, m.v.shown);
      if (m.v.shown.ofSong() && ImGui::MenuItem(i18n::tr("Show in Browser"))) browserui::showFile(a, m.path);
    }
    if (l.wide && m.v.tags && !m.v.shown.ofSong()) {
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Tags..."))) tags = true;
    }
    if (m.v.closes && m.v.elsewhere.empty() && ImGui::MenuItem(i18n::tr("Clear selection"))) res.close = true;
    browserui::menuClose();
  }
  if (tags) ImGui::OpenPopup("##pvtags");
  tagPopup();
}

PanelResult Painter::run() {
  ImGui::PushID("previewpanel");
  if (trk) {
    trackerview::bevelBox(dl, at, ImVec2(at.x + w, at.y + l.height));
  } else {
    dl->AddRectFilled(at, ImVec2(at.x + w, at.y + l.height), ground());
    dl->AddRectFilled(at, ImVec2(at.x + w, at.y + 1), P.line);
  }
  playButton();
  head();
  wave();
  if (l.song) {
    int k = inSong(a) ? 0 : 1;
    static const char* const hints[2] = {i18n::N_("As the song plays it: its cut, pitch, stretch and fades, without mixer effects"), i18n::N_("The file as it is")};
    ImGui::SetCursorScreenPos(p0(l.song));
    ImGui::PushFont(a.fontRegular, kText);
    if (switches("##pvsong", kSong, 2, &k, (l.song.w - 4) * 0.5f, l.song.h, hints)) setInSong(a, k == 0);
    ImGui::PopFont();
    d.parts["song0"] = ImVec2(p0(l.song).x + l.song.w * 0.25f, mid(l.song).y), d.parts["song1"] = ImVec2(p0(l.song).x + l.song.w * 0.75f, mid(l.song).y);
  }
  if (l.locate) {
    if (button("##pvlocate", l.locate, "locate", i18n::N_("Locate..."), i18n::N_("Find the missing files of this song"))) exportui::openMissingSamples(a);
    face(l.locate, ImGui::IsItemHovered(), ImGui::IsItemActive());
    text(l.locate.x + (l.locate.w - labelW(a, "Locate...")) * 0.5f, l.locate.y, kCtl, i18n::tr("Locate..."), P.text);
  }
  options();
  browserui::keepPreviewChoices(a);  // (also from the file dialog, with the Browser closed)
  volumeRow();
  tagRow();
  if (m.v.shown) menus();
  ImGui::PopID();
  d.playhead = m.sounding;
  d.facts.clear();
  for (const std::string& s : l.sub) d.facts += (d.facts.empty() ? "" : " | ") + s;
  char b[300];
  std::snprintf(b, sizeof b, "%s height %.0f width %.0f state %s pos %.4f queued %d at %.4f fill %.2f beats %.3f wave %.1f %.1f %.1f %.1f lines %zu switch %.1f %.1f says [%s] elsewhere [%s] shows [", l.wide ? "wide" : "narrow", static_cast<double>(l.height),
                static_cast<double>(w), !m.v.shown ? "none" : m.gone ? "missing" : m.loading ? "loading" : m.waiting ? "waiting" : m.plays ? "playing" : "idle", static_cast<double>(m.pos), m.queue.queued ? 1 : 0,
                m.frames > 0 ? m.queue.pos / m.frames : 0.0, m.queue.fill, m.beats.beatFrames > 0 ? m.frames / m.beats.beatFrames : 0.0, static_cast<double>(p0(l.wave).x), static_cast<double>(p0(l.wave).y),
                static_cast<double>(p1(l.wave).x), static_cast<double>(p1(l.wave).y), l.name.size(), static_cast<double>(l.sync.field ? p0(l.sync.field).x : 0), static_cast<double>(l.sync.field ? p0(l.sync.field).y : 0), d.says.c_str(), m.v.elsewhere.c_str());
  d.text = b + keyOf(m.v.shown) + "]" + d.rows;
  ImGui::SetCursorScreenPos(ImVec2(at.x, at.y));
  ImGui::Dummy(ImVec2(w, l.height));
  return res;
}

}  // namespace

float panelHeight(App& a, const PanelView& v, float width) { return layoutOf(a, modelOf(a, v), width).height; }

PanelResult drawPanel(App& a, const PanelView& v, ImVec2 at, float width) {
  const Model m = modelOf(a, v);
  const Lay l = layoutOf(a, m, width);
  if (l.height <= 0) {
    dev()[v.from] = {};
    return {};
  }
  if (v.from == "browser") return Painter(a, m, l, at, width).run();
  gsf::live::Scope window("openSound");  // (the window that opens sounds has no path of its own)
  return Painter(a, m, l, at, width).run();
}

bool rowMark(App& a, ImDrawList* dl, const Source& s, bool hovered, ImVec2 c, float size) {
  const auto& P = pal();
  const Now n = now(a, true);
  if (n && n.source == s) {
    const ImU32 col = playingInk();
    if (n.loading && n.waited > 0.15) ui::Spinner(dl, c, size * 0.42f, col);
    else ui::drawIcon(dl, ui::Icon::Stop, c, size, col);
    return true;
  }
  if (s.ofSong() && missing(a, s)) {
    ui::drawIcon(dl, ui::Icon::Warning, c, size, theme::readableOnEach(P.hot, {P.surface900, P.surface800, P.well}));
    return true;
  }
  if (!hovered) return false;
  ui::drawIcon(dl, ui::Icon::Play, c, size, P.text);
  return true;
}

std::string devPanel(const std::string& from) { return dev()[from].text; }
bool devPart(const std::string& from, const std::string& part, ImVec2& centre) {
  const auto& p = dev()[from].parts;
  const auto it = p.find(part);
  if (it == p.end()) return false;
  centre = it->second;
  return true;
}
std::string devFacts(const std::string& from) { return dev()[from].facts; }
bool devPlayhead(const std::string& from) { return dev()[from].playhead; }

}  // namespace gl::preview
