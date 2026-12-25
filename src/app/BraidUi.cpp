// Gridline - K-405 Braid: the Device chain's graph view (option B, "Board"). See BraidUi.h.
#include "core/BraidPlace.h"
#include "core/A11y.h"
#include "app/MixerMeters.h"
#include "host/CrossFormat.h"
#include "host/HostedPlugins.h"
#include "PluginIcons.h"
#include "OnOffPair.h"
#include "BraidUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/I18n.h"
#include "../core/LayoutPreset.h"
#include "../core/Params.h"
#include "../core/PluginInfo.h"
#include "../core/Presets.h"
#include "../engine/Effects.h"
#include "../engine/Program.h"
#include "../packs/modulation/braid.h"
#include "../packs/modulation/junction.h"
#include "A11yKeys.h"
#include "A11yTree.h"
#include "App.h"
#include "DeviceViews.h"
#include "HostedUi.h"
#include "imgui_hooks/ImGuiItemHook.h"
#include "Keys.h"
#include "LayoutPresets.h"
#include "PluginFavsUi.h"
#include "PluginUI.h"
#include "TrackerLook.h"
#include "Theme.h"
#include "Widgets.h"
#include "../core/ClampSafe.h"

namespace gl::braidui {
namespace {

namespace md = packs::modulation;
namespace br = gl::braid;
using theme::pal;

// Board geometry at 100 % zoom (logical px; a 200 % display scales the framebuffer).
constexpr float kCellW = 176;                  // grid column
constexpr float kCardW = 148;                  // a card's width
constexpr float kCardH0 = 60, kRowGap = 26;    // a card's height at rest, the gap between rows
// A card's height and the grid row (Fit makes cards taller when the board has height to spare, up
// to 1.6x; every card of a board shares them, so rows stay on one grid).
float kCardH = kCardH0, kCellH = kCardH0 + kRowGap;
constexpr float kSmallW = 76;                  // Notes / Out
constexpr float kHead = 22;                    // card header
constexpr float kPictureKept = 20;             // a closed card's picture keeps this height under a longer name, or is left out
constexpr float kBarH = 34;                    // toolbar
constexpr float kStatusH = 30;                 // status line
constexpr float kColW = 264;                   // right column
constexpr int kFrontPage = br::kFrontShown;    // knobs shown at once

enum class Preview { Decay, Response, Transfer, Drive, Wave, Saw, Steps, Level };
Preview previewKind(const br::Dev& d);
const char* previewName(Preview k);
void drawPreview(ImDrawList* dl, Preview k, ImVec2 w0, ImVec2 w1, ImU32 ink, float hgt);

struct View {
  ObjectId ch = kNoId, tr = kNoId;
  uint64_t rev = ~0ull;
  br::Board b;
  std::vector<int> outs;  // per device: output ports drawn
  int latency = 0;        // the track's latency (frames)
  bool aligned = true;
  std::string sel, open, openSeen;
  std::map<ImGuiID, std::string> cardOf;  // the drawn cards' buttons: which card has the keyboard focus
  std::string follow;                     // the card the keyboard focus came to: brought into view
  ImGuiID keyFocus = 0;                   // the control the keyboard focus was brought into view for
  float colH = 0;                         // the right column's content as last drawn; taller than the board: it scrolls
  std::string refocus;                    // a card moved by a key: the focus goes with it
  bool showMod = false, showSc = false, panel = false, hadKnobs = false;
  int per = 1000, span = 1;
  bool openNarrow = false;  // the opened card takes the whole line, its knobs under its picture
  float openW = 0, openH = 0;
  braidplace::Wrap wrap;    // the board as last drawn (the arrow keys move a card on it)
  std::string show;         // a card to bring into view
  int dragLine = -1;        // the line the pointer was on in the last frame of a drag
  float zoom = 1.0f, tall = 1.0f;
  ImVec2 pan{0, 0};
  bool fitAsk = true;
  // Card drag (moves a card to another cell).
  std::string drag;
  ImVec2 dragAt{0, 0};
  bool dragging = false;
  std::string dragSay;  // what the drop would do, as shown at the outline (dev "state")
  bool dragCan = false;
  std::vector<std::pair<std::string, bool>> openButtons;  // the opened card's buttons as drawn: hint, all of it in sight (dev "cardbuttons")
  std::string seamKey, seamWhy;  // K-509: the dragged card's seam answer, asked once per drag and side
  // Wire drag from an output port.
  std::string wireFrom;
  int wirePort = 0;
  bool wireMod = false;
  // Menus and the picker.
  std::string menuKey;
  int menuCable = -1;
  std::string addAfter;
  int addCable = -1;
  bool addLayer = false;
  bool addOpen = false;
  ImVec2 addAt0{}, addAt1{};  // what the add list opens beside: its button, or the place of the click
  std::string paramFrom, paramTo;
  int paramFromPort = 0;
  bool paramOpen = false;
  int frontPage = 0;
  char presetName[64] = {};
  bool saveOpen = false;
  // Figures for the status line.
  int drawnEditors = 0, resting = 0;
  std::string status;  // the bar's small text as last drawn (the dev report)
  std::map<std::string, uint64_t> restSeen;  // key -> rest counter seen last frame
  std::map<std::string, bool> restNow;
  struct Plugin { std::string name, vendor, id; };  // (id: only when the song keeps no name)
  std::map<std::string, Plugin> plugin;             // key -> an installed plugin's own name and maker, for its card when it is missing
  uint64_t classes = 0;                             // the set of installed plugins `plugin` was read with
  std::map<std::string, std::string> previewOf;  // key -> what its card's preview drew (dev "state")
  double restAt = 0;
};
View& view() {
  static View v;
  return v;
}

const char* settingKey() {
  switch (layoutui::active()) {
    case layout::Preset::Tracker: return "ui.braid.tracker";
    default: return "ui.braid.studio";
  }
}
bool trackerLook() { return layoutui::active() == layout::Preset::Tracker; }

const PluginInfo* infoOf(const std::string& t) { return t.empty() ? nullptr : findPlugin(t); }

std::string fit(ImFont* f, float fs, const std::string& s, float w) {
  if (f->CalcTextSizeA(fs, 1e9f, 0, s.c_str()).x <= w) return s;
  std::string t = s;
  while (!t.empty() && f->CalcTextSizeA(fs, 1e9f, 0, (t + "\xE2\x80\xA6").c_str()).x > w) i18n::dropLastChar(t);
  return t + "\xE2\x80\xA6";
}

// The name of a card as shown: the two ends of the chain in the user's language, a device by its own name.
std::string nameOf(const br::Dev& d) {
  return d.kind == br::DevKind::Notes || d.kind == br::DevKind::Out ? std::string(i18n::tr(d.name.c_str())) : d.name;
}
// A closed card's name: on one line, or broken between words into as many as the card has room for (the picture gives way
// to them). Only a word wider than the card is shortened, or the last line of a name longer than the whole card.
struct CardName {
  std::vector<std::string> lines;
  bool cut = false;  // shortened: the hint has it whole
};
CardName cardName(ImFont* f, float fs, const std::string& s, float w, int most) {
  CardName n;
  auto wide = [&](const std::string& t) { return f->CalcTextSizeA(fs, 1e9f, 0, t.c_str()).x > w; };
  std::string rest = s;
  while (!rest.empty()) {
    size_t at = rest.size();
    const bool last = static_cast<int>(n.lines.size()) + 1 >= most;
    while (!last && at > 0 && wide(rest.substr(0, at))) {
      const size_t sp = rest.rfind(' ', at - 1);
      if (sp == std::string::npos || sp == 0) break;
      at = sp;
    }
    const std::string line = rest.substr(0, at);
    n.lines.push_back(fit(f, fs, line, w));
    n.cut |= n.lines.back() != line;
    rest = at < rest.size() ? rest.substr(at + 1) : std::string();
  }
  if (n.lines.empty()) n.lines.emplace_back();
  return n;
}

// The plugin a card stands for (nullptr for Notes / Out).
const PluginState* hostOf(const Song& s, const br::Board& b, const br::Dev& d) {  // (for a device in a Junction: the Junction)
  if (d.kind == br::DevKind::Notes || d.kind == br::DevKind::Out) return nullptr;
  if (d.track) {
    const MixerTrack* t = s.mixerTrack(b.track);
    if (!t || d.slot < 0 || d.slot >= static_cast<int>(t->slots.size())) return nullptr;
    return &t->slots[static_cast<size_t>(d.slot)].plugin;
  }
  const Channel* c = s.channel(b.channel);
  return c ? &c->plugin : nullptr;
}
PluginTarget targetOf(const br::Board& b, const br::Dev& d) {
  PluginTarget t{d.track ? b.track : b.channel, d.track ? d.slot : -1};
  t.node = d.node;
  return t;
}
// (K-688: not a copy; a device in a Junction as last read for the open song, so asking in every frame costs nothing)
const PluginState* stateOf(App& a, const br::Board& b, const br::Dev& d) {
  const PluginState* host = hostOf(a.doc.song(), b, d);
  return host && d.island() ? targetOf(b, d).state(a.doc) : host;
}
// Every control of a device, in its window: an installed plugin's own window, a Junction's editor,
// else the effect editor (track slots) or the channel's settings (the instrument). The open card's
// second button and the card menu's "All settings" (K-491) both do this.
const char* allSettingsLabel(const br::Dev& d) {
  return isHostedType(d.type) ? i18n::N_("Show its window") : d.island() ? i18n::N_("Open its Junction") : i18n::N_("All settings");
}
void openAllSettings(App& a, const br::Board& b, const br::Dev& d) {
  if (isHostedType(d.type)) openHostedEditor(a, targetOf(b, d));
  else if (d.track) a.fxEditor = {b.track, d.slot}, a.focusWindow = "###fxeditor";
  else a.settingsChannel = b.channel, a.focusWindow = "###channelsettings";
}

int nOutputs(const br::Dev& d, const br::Board& b, int idx) {
  int n = 1;
  if (const PluginInfo* p = infoOf(d.type)) {
    if (d.kind == br::DevKind::Modulator) n = std::max(1, static_cast<int>(p->outputs.size()));
    else n = 1 + std::min(static_cast<int>(p->sendParams.size()), kMaxSendOutputs);
  }
  int used = 1;
  for (const br::Cable& c : b.cables)
    if (c.from == idx) used = std::max(used, c.fromPort + 1);
  return std::min(std::max(used, 1), std::max(n, used));
}

void refresh(App& a, View& v, ObjectId ch, ObjectId tr) {
  if (v.ch != ch || v.tr != tr) {
    v.sel.clear(), v.open.clear();
    v.fitAsk = true;
    v.frontPage = 0;
  }
  if (v.ch == ch && v.tr == tr && v.rev == a.doc.revision() && v.classes == host::hostedClassesGeneration()) return;
  v.ch = ch, v.tr = tr, v.rev = a.doc.revision(), v.classes = host::hostedClassesGeneration();
  const Song& s = a.doc.song();
  v.b = br::derive(s, ch, tr);
  // Installed plugins' own names and makers, once per change. One this computer does not have goes by the name the song
  // keeps, not by its id or its channel.
  v.plugin.clear();
  const PluginState* read = nullptr;  // (a Junction is read once for all its devices)
  md::JGraph inside;
  for (br::Dev& d : v.b.devs) {
    if (!isHostedType(d.type)) continue;
    const PluginState* ps = hostOf(s, v.b, d);
    if (ps && d.island()) {
      if (read != ps) inside = md::junctionOf(*ps), read = ps;
      const md::JNode* n = inside.node(d.node);
      ps = n ? &n->plugin : nullptr;
    }
    if (!ps) continue;
    View::Plugin& p = v.plugin[d.key];
    const host::ident::Identity id = host::xformat::savedIdentity(*ps);
    p.name = host::xformat::storedName(*ps), p.vendor = id.vendor;
    if (id.name.empty()) p.id = d.type;
    if (infoOf(d.type) || (d.island() && d.name != d.type)) continue;  // (a device in a Junction keeps the name it was given)
    d.name = !p.name.empty() ? p.name : std::string(i18n::tr("Unknown plugin"));
  }
  const bool knobs = !br::frontKnobs(s, ch, tr).empty();
  if (knobs != v.hadKnobs) v.panel = v.hadKnobs = knobs, v.fitAsk = true;
  v.outs.assign(v.b.devs.size(), 1);
  for (size_t i = 0; i < v.b.devs.size(); ++i) v.outs[i] = nOutputs(v.b.devs[i], v.b, static_cast<int>(i));
  if (!v.sel.empty() && v.b.find(v.sel) < 0) v.sel.clear();
  if (!v.open.empty() && v.b.find(v.open) < 0) v.open.clear();
  // The track's latency (as the mixer's PDC sees it) and whether every island lines its paths up.
  v.latency = 0;
  v.aligned = true;
  if (const MixerTrack* t = s.mixerTrack(tr)) {
    for (const EffectSlot& es : t->slots) {
      if (es.plugin.empty() || !es.enabled) continue;
      v.latency += effectLatency(es.plugin, 44100.0);
    }
  }
}

// ------------------------------------------------------------------ geometry
struct Geo {
  float z = 1;
  braidplace::Wrap w;
};
constexpr float kOpenW = 474, kOpenH = 174, kBandGap = 22;  // an opened card side by side; the gap between two lines
constexpr float kCableSide = 22;  // from the cards to the edges when cables run beside them
constexpr float kOpenPicH = 100, kOpenRowH = 64, kOpenCellMin = 72;  // stacked: its picture, a row of knobs, the least width of one
float cardW(const br::Dev& d, float z) { return (d.kind == br::DevKind::Notes || d.kind == br::DevKind::Out ? kSmallW : kCardW) * z; }
bool isOpen(const View& v, const br::Dev& d) { return !v.open.empty() && v.open == d.key; }
ImRect cardRect(const View& v, const Geo& g, const br::Dev& d) {
  const int place = g.w.placeOf(d.col);
  ImVec2 p(g.w.x(place), g.w.y(place, d.row));
  if (isOpen(v, d)) return ImRect(p, ImVec2(p.x + v.openW, p.y + v.openH));
  return ImRect(p, ImVec2(p.x + cardW(d, g.z), p.y + kCardH * g.z));
}
// The columns a moved card may take: after Notes, up to the place after the last other device (before Out).
void range(const br::Board& b, const std::string& key, int& lo, int& hi) {
  lo = 0, hi = 0;
  for (const br::Dev& o : b.devs) {
    if (o.kind == br::DevKind::Notes) lo = std::max(lo, o.col + 1);
    else if (o.kind != br::DevKind::Out && o.key != key) hi = std::max(hi, o.col + 1);
  }
  hi = std::max(lo, hi);
}
braidplace::Place landing(const View& v, const Geo& g, const br::Dev& d, ImVec2 mouse) {
  int lo = 0, hi = 0;
  range(v.b, d.key, lo, hi);
  return braidplace::placeAt(g.w, mouse.x, mouse.y, lo, hi, v.b.cols - 1, v.dragLine);
}
// The user's question of 12-22: a plain track effect dropped on another one's place takes that place in the
// row, so the sound's order changes too. false: such a drop is refused like any other on a taken place.
constexpr bool kDropReorders = true;
// The effect whose place a drop at (col, row) would take: its slot, or the last effect's for the place of
// Out; -1: the drop does not change the order.
int orderSlot(const br::Board& b, const br::Dev& d, int col, int row) {
  if (!kDropReorders || !d.track || d.island() || d.slot < 0 || br::crossesSeam(b, d.key, col)) return -1;
  int last = -1;
  for (const br::Dev& o : b.devs)
    if (o.track && !o.island() && o.slot >= 0) last = std::max(last, o.slot);
  for (const br::Dev& o : b.devs) {
    if (o.key == d.key || o.col != col || o.row != row) continue;
    const int to = o.kind == br::DevKind::Out ? last : o.track && !o.island() ? o.slot : -1;
    return to == d.slot ? -1 : to;
  }
  return -1;
}
// "Reverb goes after Tracer": where a move to the slot `to` puts the device, on the board and for a screen reader.
std::string orderText(const br::Board& b, const br::Dev& d, int to) {
  const br::Dev* before = nullptr;
  for (const br::Dev& o : b.devs)
    if (o.track && !o.island() && o.slot >= 0 && o.key != d.key && (to > d.slot ? o.slot <= to : o.slot < to) && (!before || o.slot > before->slot)) before = &o;
  char t[256];
  if (before) std::snprintf(t, sizeof t, i18n::tr("%s goes after %s"), nameOf(d).c_str(), nameOf(*before).c_str());
  else std::snprintf(t, sizeof t, i18n::tr("%s goes first"), nameOf(d).c_str());
  return t;
}
ImVec2 inPort(const ImRect& r, int port, float z) {
  if (port == 1) return ImVec2(r.Min.x, r.Max.y - 9 * z);  // sidechain: low on the left edge
  return ImVec2(r.Min.x, std::round(r.Min.y + (kHead + (kCardH - kHead) * 0.5f) * z));
}
ImVec2 outPort(const ImRect& r, int port, int n, float z) {
  if (n <= 1) return ImVec2(r.Max.x, std::round(r.Min.y + (kHead + (kCardH - kHead) * 0.5f) * z));
  const float top = r.Min.y + kHead * z, h = r.Max.y - top;
  return ImVec2(r.Max.x, top + h * static_cast<float>(port + 1) / static_cast<float>(n + 1));
}

// Square routing: across, down or up at the gap before the target, across. A cable going back
// (feedback) runs below both cards.
int route(ImVec2 p, ImVec2 q, float gap, float below, ImVec2* pts) {
  if (q.x >= p.x + 4) {
    const float mx = std::round(std::max(p.x + 6, q.x - gap * 0.5f));
    pts[0] = p, pts[1] = ImVec2(mx, p.y), pts[2] = ImVec2(mx, q.y), pts[3] = q;
    return 4;
  }
  const float x1 = p.x + gap * 0.5f, x2 = q.x - gap * 0.5f;
  pts[0] = p, pts[1] = ImVec2(x1, p.y), pts[2] = ImVec2(x1, below), pts[3] = ImVec2(x2, below), pts[4] = ImVec2(x2, q.y), pts[5] = q;
  return 6;
}
void polyline(ImDrawList* dl, const ImVec2* pts, int n, ImU32 col, float th, bool dashed) {
  if (!dashed) {
    if (n == 4 && std::abs(pts[0].y - pts[3].y) < 0.6f) dl->AddLine(pts[0], pts[3], col, th);
    else {
      dl->PathLineTo(pts[0]);
      for (int k = 1; k + 1 < n; ++k) {
        const ImVec2 a = pts[k - 1], b = pts[k], c = pts[k + 1];
        const float la = std::hypot(b.x - a.x, b.y - a.y), lc = std::hypot(c.x - b.x, c.y - b.y);
        if (la < 0.5f || lc < 0.5f) continue;
        const float q = std::min({5.0f, la * 0.5f, lc * 0.5f});
        dl->PathLineTo(ImVec2(b.x + (a.x - b.x) * q / la, b.y + (a.y - b.y) * q / la));
        dl->PathBezierQuadraticCurveTo(b, ImVec2(b.x + (c.x - b.x) * q / lc, b.y + (c.y - b.y) * q / lc));
      }
      dl->PathLineTo(pts[n - 1]);
      dl->PathStroke(col, 0, th);
    }
    return;
  }
  const float on = 5, off = 4;
  float carry = 0;
  for (int k = 0; k + 1 < n; ++k) {
    const ImVec2 a = pts[k], b = pts[k + 1];
    const float len = std::hypot(b.x - a.x, b.y - a.y);
    if (len <= 0) continue;
    for (float t = -carry; t < len; t += on + off) {
      const float t0 = std::max(0.0f, t), t1 = std::min(len, t + on);
      if (t1 > t0)
        dl->AddLine(ImVec2(a.x + (b.x - a.x) * t0 / len, a.y + (b.y - a.y) * t0 / len), ImVec2(a.x + (b.x - a.x) * t1 / len, a.y + (b.y - a.y) * t1 / len), col, th);
      carry = len - t;
    }
    carry = std::fmod(on + off - std::fmod(len + carry, on + off), on + off);
  }
}
float distToPolyline(ImVec2 m, const ImVec2* pts, int n) {
  float best = 1e9f;
  for (int k = 0; k + 1 < n; ++k) {
    const ImVec2 a = pts[k], b = pts[k + 1];
    const float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? ((m.x - a.x) * dx + (m.y - a.y) * dy) / l2 : 0;
    t = std::clamp(t, 0.0f, 1.0f);
    best = std::min(best, std::hypot(m.x - (a.x + dx * t), m.y - (a.y + dy * t)));
  }
  return best;
}

// ------------------------------------------------------------------ colours
struct Look {
  ImU32 board, zoneText, seam, card, cardHov, cardLine, cardSel, head, text, dim, faint, well, cable, cableLit, mod, side;
  float radius;
};
Look look() {
  const auto& P = pal();
  Look k;
  const bool tr = trackerLook();
  k.board = theme::mix(P.surface900, P.surface950, 0.35f);
  k.zoneText = P.textDim;
  k.seam = theme::withAlpha(P.textFaint, 0.55f);
  k.card = theme::mix(P.surface800, P.surface700, 0.55f);
  k.cardHov = theme::mix(P.surface700, P.surface600, 0.35f);
  k.cardLine = theme::mix(P.line, P.lineStrong, 0.35f);
  k.cardSel = P.hot;
  k.head = theme::mix(P.surface700, P.surface800, 0.2f);
  k.text = P.text, k.dim = P.textDim, k.faint = P.textFaint;
  k.well = P.well;
  k.cable = theme::mix(P.lineStrong, P.textFaint, 0.45f);
  k.cableLit = P.hot;
  k.mod = theme::litRole(theme::role::kGraph);
  k.side = theme::litRole(theme::role::kMute);
  k.radius = tr ? 0.0f : 4.0f;  // the Tracker's square, bevelled boxes
  return k;
}

// ------------------------------------------------------------------ edits (with their messages)
// The model's refusals (packs/modulation/braid_model_dsp.cpp), listed here so the translation
// template picks them up; says() shows them translated.
[[maybe_unused]] constexpr const char* kWhys[] = {
    i18n::N_("A modulator stays on its own side: wire it to a device there."),
    i18n::N_("A routed device can't go into a branch."),
    i18n::N_("Add knobs to the Front panel first."),
    i18n::N_("An automated device can't go into a branch: remove its automation first."),
    i18n::N_("An automated device would have to move: remove its automation first."),
    i18n::N_("An automated or routed device can't go into a branch: remove its automation first."),
    i18n::N_("Cables cross between the channel and its mixer track only at the track's input."),
    i18n::N_("Cables run from outputs to inputs."),
    i18n::N_("Instruments stay on the channel side."),
    i18n::N_("It branches: it stays one Junction."),
    i18n::N_("It has a sidechain or extra output cable: remove that cable first."),
    i18n::N_("It is on the Front panel already."),
    i18n::N_("It is wired to a modulator: remove that cable first."),
    i18n::N_("Layers belong to a channel."),
    i18n::N_("No channel here."),
    i18n::N_("No channel."),
    i18n::N_("No mix here."),
    i18n::N_("No mixer track."),
    i18n::N_("No such cable."),
    i18n::N_("No such knob."),
    i18n::N_("No such slots."),
    i18n::N_("No such snapshot."),
    i18n::N_("Not a Junction."),
    i18n::N_("Note effects go before the instrument."),
    i18n::N_("Notes stay on the channel side."),
    i18n::N_("Nothing to wrap."),
    i18n::N_("Other channels share this mixer track: give this channel its own track first."),
    i18n::N_("Pick a channel modulator and a track device."),
    i18n::N_("Pick a device first."),
    i18n::N_("Pick an instrument to layer."),
    i18n::N_("Pick two different devices."),
    i18n::N_("Split an effect."),
    i18n::N_("That cable is part of the plain row."),
    i18n::N_("That card can't be moved there."),
    i18n::N_("That card can't be removed."),
    i18n::N_("That card has no bypass."),
    i18n::N_("That device has no such parameter."),
    i18n::N_("That device is automated or routed: it can't join a branch."),
    i18n::N_("That device is automated or routed: it stays in the plain row."),
    i18n::N_("That device is gone."),
    i18n::N_("That device's knobs are automated: it stays where it is."),
    i18n::N_("That modulator is gone."),
    i18n::N_("That place is taken."),
    i18n::N_("The Band Splitter is missing."),
    i18n::N_("The chain is full."),
    i18n::N_("The channel always feeds its mixer track."),
    i18n::N_("The channel is gone."),
    i18n::N_("The Front panel is full (16 knobs)."),
    i18n::N_("The instrument can't be bypassed: mute the channel instead."),
    i18n::N_("The instrument is automated: remove its automation first."),
    i18n::N_("The mixer track is gone."),
    i18n::N_("There is no room for another device on this track."),
    i18n::N_("This Junction has no free parameter left."),
    i18n::N_("This Junction's knobs are automated: it stays one device."),
    i18n::N_("Too many Front panel knobs and macros in one place."),
    i18n::N_("Unknown plugin."),
};
void says(App& a, const br::Result& r) {
  if (!r.ok && !r.why.empty() && r.why != br::kWhyMoveModulator) a.notify(i18n::tr(r.why.c_str()), true);
}
void afterEdit(View& v, const br::Result& r) {
  if (r.ok && !r.key.empty()) v.sel = r.key;
  v.rev = ~0ull;  // re-derive next frame
}
// A channel modulator onto a track device: no; offer to move the modulator across (user pick).
void offerMove(App& a, const std::string& mod, const std::string& to, int param) {
  const ObjectId ch = view().ch, tr = view().tr;
  a.notifyAction(i18n::tr("A channel's modulator can't move an effect on a mixer track other channels share."),
                 {{i18n::N_("Move the modulator to the track"), [&a, ch, tr, mod, to, param] {
                    const br::Board b = br::derive(a.doc.song(), ch, tr);
                    const br::Result r = br::moveModulatorToTrack(a.doc, b, mod, to, param);
                    says(a, r);
                    afterEdit(view(), r);
                  }}});
}
void doConnect(App& a, View& v, const std::string& from, int fromPort, const std::string& to, int toPort, md::JKind kind) {
  const br::Result r = br::connect(a.doc, v.b, from, fromPort, to, toPort, kind);
  if (!r.ok && r.why == br::kWhyMoveModulator) {
    offerMove(a, from, to, toPort);
    return;
  }
  says(a, r);
  afterEdit(v, r);
}
void doAdd(App& a, View& v, const std::string& type) {
  br::Result r;
  const PluginInfo* p = infoOf(type);
  if (v.addLayer || (p && p->kind == PluginKind::Generator)) r = br::split(a.doc, v.b, "", br::Split::Layers, type);
  else r = br::addDevice(a.doc, v.b, type, v.addAfter, v.addCable);
  says(a, r);
  afterEdit(v, r);
  v.addLayer = false, v.addCable = -1;
}
void removeNow(App& a, View& v, const br::Board& b, const std::string& key) {
  const br::Result r = br::removeDevice(a.doc, b, key);
  says(a, r);
  if (r.ok) {
    if (v.sel == key) v.sel.clear();
    if (v.open == key) v.open.clear();
  }
  v.rev = ~0ull;
}
// K-491: every device goes from the board itself. Automation or MIDI controller links the user made
// elsewhere stay in the song: ask first, right here (Remove / Keep it).
// The model's questions, listed for the translation template.
[[maybe_unused]] constexpr const char* kRemoveAsks[] = {
    i18n::N_("This device has automation and MIDI controller links. They stay in the song and drive nothing."),
    i18n::N_("This device has automation. It stays in the song and drives nothing."),
    i18n::N_("This device has MIDI controller links. They stay in the song and drive nothing."),
};
void doRemove(App& a, View& v, const std::string& key) {
  const std::string ask = br::removeLeaves(a.doc.song(), v.b, key);
  if (ask.empty()) {
    removeNow(a, v, v.b, key);
    return;
  }
  const ObjectId ch = v.ch, tr = v.tr;
  a.notifyAction(i18n::tr(ask.c_str()), {{i18n::N_("Remove it"), [&a, ch, tr, key] {
                                            View& w = view();
                                            removeNow(a, w, br::derive(a.doc.song(), ch, tr), key);
                                          }},
                                         {i18n::N_("Keep it"), [] {}}});
}
void doBypass(App& a, View& v, const std::string& key, md::JMode want) {
  const int i = v.b.find(key);
  if (i < 0) return;
  const md::JMode cur = v.b.devs[static_cast<size_t>(i)].mode;
  const br::Result r = br::setMode(a.doc, v.b, key, cur == want ? md::JMode::On : want);
  says(a, r);
  afterEdit(v, r);
}
void doSplit(App& a, View& v, const std::string& key, br::Split how) {
  const br::Result r = br::split(a.doc, v.b, key, how);
  says(a, r);
  afterEdit(v, r);
}

// ------------------------------------------------------------------ presets (.glbraid)
std::string braidDir(App& a) { return presetRoot(a.configDir()) + "/braids"; }
std::vector<std::string> presetNames(App& a) {
  std::vector<std::string> v;
  std::error_code ec;
  for (const auto& e : std::filesystem::directory_iterator(braidDir(a), ec))
    if (e.path().extension() == ".glbraid") v.push_back(e.path().stem().string());
  std::sort(v.begin(), v.end());
  return v;
}
bool savePreset(App& a, const std::string& name) {
  if (name.empty()) return false;
  std::error_code ec;
  std::filesystem::create_directories(braidDir(a), ec);
  const br::Preset p = br::capture(a.doc.song(), view().ch, view().tr);
  std::ofstream f(braidDir(a) + "/" + name + ".glbraid", std::ios::binary);
  f << br::presetToText(p);
  const bool ok = static_cast<bool>(f);
  a.notify(ok ? std::string(i18n::tr("Braid saved: ")) + name : std::string(i18n::tr("The Braid could not be saved.")), !ok);
  return ok;
}
void loadPreset(App& a, const std::string& name) {
  std::ifstream f(braidDir(a) + "/" + name + ".glbraid", std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  br::Preset p;
  if (!br::presetFromText(ss.str(), p)) {
    a.notify(i18n::tr("That Braid preset could not be read."), true);
    return;
  }
  const ObjectId ch = view().ch, tr = view().tr;
  const std::vector<ObjectId> users = br::trackUsers(a.doc.song(), tr);
  const bool shared = ch != kNoId && users.size() > 1;
  auto apply = [&a, p](ObjectId c, ObjectId t) {
    const br::Result r = br::applyPreset(a.doc, c, t, p);
    says(a, r);
    view().rev = ~0ull;
  };
  if (!shared) {
    apply(ch, tr);
    return;
  }
  // User pick: on a shared track, offer this channel its own track first.
  a.notifyAction(i18n::tr("This mixer track is shared with other channels: loading the Braid changes their sound too."),
                 {{i18n::N_("Give this channel its own track"), [&a, ch, apply] {
                    a.doc.beginGroup("Own track and Braid preset");
                    const ObjectId own = br::ownTrack(a.doc, ch);
                    if (own != kNoId) apply(ch, own);
                    a.doc.endGroup();
                  }},
                  {i18n::N_("Load it on the shared track"), [ch, tr, apply] { apply(ch, tr); }}});
}

// ------------------------------------------------------------------ small widgets
// K-491 (dev "braid bars"): how each bar button was drawn last: lit (the toggle-on edge and underline),
// and its label's contrast on its face.
struct BarSeen {
  std::string label;
  bool lit;
  float contrast;
  bool glyphs;  // its font has every character of the label (K-631: the menu button showed a "?")
};
std::vector<BarSeen>& barsSeen() {
  static std::vector<BarSeen> v;
  return v;
}
bool hasGlyphs(ImFont* f, const char* text) {
  for (const char* c = text; *c;) {
    unsigned int cp = 0;
    c += std::max(1, ImTextCharFromUtf8(&cp, c, nullptr));
    if (!f->IsGlyphInFont(static_cast<ImWchar>(cp))) return false;
  }
  return true;
}
void noteBar(const char* label, bool lit, ImU32 text, ImU32 face, ImFont* font) {
  for (BarSeen& b : barsSeen())
    if (b.label == label) {
      b.lit = lit, b.contrast = theme::contrastRatio(text, face), b.glyphs = hasGlyphs(font, i18n::tr(label));
      return;
    }
  barsSeen().push_back({label, lit, theme::contrastRatio(text, face), hasGlyphs(font, i18n::tr(label))});
}
// K-491: what a bar button is. An Action never looks on; a toggle shows On / Off (off is a plain face with
// its label at full strength, not a disabled look); the Primary is the bar's main action (+ Add): its own
// calm face, never the toggle-on edge. The faces and label colours come from theme::buttonLook.
enum class Btn { Action, Off, On, Primary };
bool barButton(App& a, ImDrawList* dl, const char* id, const char* label, ImVec2 p, float w, float h, Btn kind, const char* hint, const char* count = nullptr) {
  const auto& P = pal();
  const bool lit = kind == Btn::On;
  if (trackerLook()) {  // the Tracker's bevel buttons (a count after the label, in its mono face): only a toggle lights
    std::string text = i18n::tr(label);
    if (count) text += std::string("  ") + count;
    const bool hit = trackerview::bevelButton(a, id, text.c_str(), p, ImVec2(p.x + w, p.y + h), lit, hint);
    if (label[0]) noteBar(label, lit, lit ? theme::readableOn(theme::contrastText(P.hot), P.hot) : P.text, lit ? P.hot : P.surface800, trackerview::monoFont(a));
    return hit;
  }
  ImGui::SetCursorScreenPos(p);
  const bool hit = ImGui::InvisibleButton(id, ImVec2(w, h));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const theme::ButtonKind bk = kind == Btn::Primary ? theme::ButtonKind::Primary : kind == Btn::Action ? theme::ButtonKind::Action : theme::ButtonKind::Toggle;
  const theme::ButtonLook lk = theme::buttonLook(P, bk, lit, hov, act);
  const float rad = theme::radius();
  const ImVec2 q(p.x + w, p.y + h);
  dl->AddRectFilled(p, q, lk.face, rad);
  dl->AddRect(p, q, lk.edge, rad, 0, lk.edgeW);
  const float fs = theme::kFontLabel + 1;
  const char* tr = i18n::tr(label);
  if (count) {
    dl->AddCircleFilled(ImVec2(p.x + 10, p.y + h * 0.5f), 3, lit ? P.hot : theme::readableOn(P.textFaint, lk.face, 3.0f));
    dl->AddText(a.fontRegular, fs, ImVec2(p.x + 18, theme::textTop(a.fontRegular, fs, p.y, h)), lk.text, tr);
    const float cw = a.fontMono->CalcTextSizeA(fs - 1, 1e9f, 0, count).x;
    dl->AddText(a.fontMono, fs - 1, ImVec2(q.x - 8 - cw, theme::textTop(a.fontMono, fs - 1, p.y, h)), theme::readableOn(P.textDim, lk.face), count);
  } else {
    const float tw = std::min(a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, tr).x, std::max(1.0f, w - 8));  // (cut with an ellipsis when narrower)
    theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(std::round(p.x + (w - tw) * 0.5f), theme::textTop(a.fontRegular, fs, p.y, h)), std::max(1.0f, w - 8),
                        lk.text, tr);
  }
  if (lk.underline) dl->AddLine(ImVec2(p.x + 8, q.y - 2), ImVec2(q.x - 8, q.y - 2), lk.edge, 2.0f);
  if (label[0]) noteBar(label, lk.underline, lk.text, lk.face, a.fontRegular);
  if (hint) ui::Hint(hint);
  return hit;
}
float labelW(App& a, const char* label, float pad) { return a.fontRegular->CalcTextSizeA(theme::kFontLabel + 1, 1e9f, 0, i18n::tr(label)).x + pad; }

// A knob over a parameter of a device inside a Junction (no parameter id of its own): drag, wheel,
// double click resets; right click: Add to Front panel, Reset. One undo step per drag.
void nodeKnob(App& a, View& v, const br::Dev& dv, const PluginState& st, int k, ImVec2 c, float r, float cellW) {
  const PluginInfo* info = infoOf(st.type);
  if (!info || k < 0 || static_cast<size_t>(k) >= info->params.size() || static_cast<size_t>(k) >= st.params.size()) return;
  const ParamDesc& d = info->params[static_cast<size_t>(k)];
  const auto& P = pal();
  ImGuiIO& io = ImGui::GetIO();
  ImGui::PushID(dv.key.c_str());
  ImGui::PushID(k);
  // cleanup-079: in the Tracker the knob is the Tracker's value bar (as on the Front panel): the name above, a
  // sunken bar filled to the value, the value in it; the other layouts keep the round knob.
  const bool tr = trackerLook();
  const float bw = cellW - 10, bh = 16;
  const ImVec2 b0(std::round(c.x - bw * 0.5f), std::round(c.y - 2)), b1(b0.x + bw, b0.y + bh);
  ImGui::SetCursorScreenPos(tr ? b0 : ImVec2(c.x - r, c.y - r));
  ImGui::InvisibleButton((d.name + "##nk").c_str(), tr ? ImVec2(bw, bh) : ImVec2(r * 2, r * 2));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  static double dragNorm = 0;
  double val = d.clamp(st.params[static_cast<size_t>(k)]);
  if (ImGui::IsItemActivated()) dragNorm = d.toNormalized(val);
  double nv = val;
  if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) nv = d.def;
  else if (act && io.MouseDelta.y != 0) {
    dragNorm = std::clamp(dragNorm - static_cast<double>(io.MouseDelta.y) / 160.0 * (io.KeyShift ? 0.1 : 1.0), 0.0, 1.0);
    nv = d.fromNormalized(dragNorm);
  } else if (hov && io.MouseWheel != 0) {
    nv = d.fromNormalized(std::clamp(d.toNormalized(val) + (io.MouseWheel > 0 ? 0.01 : -0.01), 0.0, 1.0));
  }
  const PluginTarget t = targetOf(v.b, dv);
  if (nv != val) {
    PluginState next = st;
    next.params[static_cast<size_t>(k)] = static_cast<float>(d.clamp(nv));
    setPluginState(a, t, next, "Edit device", 0x42524149ull ^ (t.key() << 8) ^ static_cast<uint64_t>(k));
    val = nv;
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  if (ImGui::BeginPopupContextItem("##nkm")) {
    ImGui::TextDisabled("%s", d.name.c_str());
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Add to Front panel"))) {
      const br::Result rr = br::addFrontKnob(a.doc, v.b, dv.key, k, d.name);
      says(a, rr);
      v.rev = ~0ull;
    }
    if (ImGui::MenuItem(i18n::tr("Reset"), nullptr, false, val != d.def)) {
      PluginState next = st;
      next.params[static_cast<size_t>(k)] = static_cast<float>(d.def);
      setPluginState(a, t, next, "Reset parameter");
    }
    ImGui::EndPopup();
  }
  if (hov) a.setHint(d.name + ": " + d.format(val) + i18n::tr("   (drag, Shift for fine, double click to reset, right click: Add to Front panel)"));
  ImGui::PopID();
  ImGui::PopID();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float tt = static_cast<float>(d.toNormalized(val));
  if (tr) {
    ImFont* mono = trackerview::monoFont(a);
    const float fs = theme::kFontLabel;
    const std::string label = fit(a.fontRegular, fs, d.name, bw);
    dl->AddText(a.fontRegular, fs, ImVec2(b0.x, b0.y - fs - 4), P.textDim, label.c_str());
    trackerview::bevelBox(dl, b0, b1, true);
    const bool bip = d.min < 0 && d.max > 0;
    const float from = bip ? (b0.x + b1.x) * 0.5f : b0.x + 2, to = b0.x + 2 + (bw - 4) * tt;
    dl->AddRectFilled(ImVec2(std::min(from, to), b0.y + 3), ImVec2(std::max(from, to), b1.y - 3), trackerview::valueInk());
    const std::string vs = d.format(val);
    const float vw = mono->CalcTextSizeA(fs, 1e9f, 0, vs.c_str()).x;
    dl->AddText(mono, fs, ImVec2(std::round(c.x - vw * 0.5f), theme::textTop(mono, fs, b0.y, bh)), P.text, vs.c_str());
    return;
  }
  const float a0 = 0.75f * IM_PI, a1 = 2.25f * IM_PI;
  dl->PathArcTo(c, r - 2, a0, a1, 28);
  dl->PathStroke(theme::mix(P.surface600, P.surface950, 0.3f), 0, 2.5f);
  dl->PathArcTo(c, r - 2, a0, a0 + (a1 - a0) * tt, 28);
  dl->PathStroke(P.hot, 0, 2.5f);
  dl->AddCircleFilled(c, r - 5, hov || act ? theme::mix(P.surface600, P.text, 0.08f) : P.surface600, 20);
  const float ang = a0 + (a1 - a0) * tt;
  dl->AddLine(ImVec2(c.x + std::cos(ang) * (r - 10), c.y + std::sin(ang) * (r - 10)), ImVec2(c.x + std::cos(ang) * (r - 6), c.y + std::sin(ang) * (r - 6)), P.text, 1.6f);
  const float fs = theme::kFontLabel;
  const std::string label = fit(a.fontRegular, fs, d.name, cellW - 4);
  const float lw = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, label.c_str()).x;
  dl->AddText(a.fontRegular, fs, ImVec2(std::round(c.x - lw * 0.5f), c.y + r + 2), P.textDim, label.c_str());
  const std::string vs = d.format(val);
  const float vw = a.fontMono->CalcTextSizeA(fs, 1e9f, 0, vs.c_str()).x;
  dl->AddText(a.fontMono, fs, ImVec2(std::round(c.x - vw * 0.5f), c.y + r + 2 + fs + 1), act ? P.text : P.textFaint, vs.c_str());
}

// The device's main parameters (as Row view's device row picks them).
std::vector<int> mainParams(App& a, const br::Board& b, const br::Dev& d, const PluginState& st) {
  std::vector<int> out;
  if (!d.island()) {
    for (const devview::Main& m : devview::mainParams(a, targetOf(b, d))) out.push_back(m.param);
  }
  const PluginInfo* info = infoOf(st.type);
  if (!info) return out;
  for (size_t k = 0; k < info->params.size() && out.size() < 8; ++k) {
    const std::string& n = info->params[k].name;
    if (info->params[k].kind != ParamKind::Continuous || n.find("legacy") != std::string::npos) continue;
    if (!info->params[k].listed() || n.empty() || n.find("(ref.)") != std::string::npos || n.find("Version") != std::string::npos ||
        n.find("Reserved") != std::string::npos)
      continue;
    if (std::find(out.begin(), out.end(), static_cast<int>(k)) == out.end()) out.push_back(static_cast<int>(k));
  }
  if (out.size() > 8) out.resize(8);
  return out;
}

// ------------------------------------------------------------------ resting (what the engine says)
bool restingNow(const View& v, const br::Dev& d) {
  auto it = v.restNow.find(d.key);
  return it != v.restNow.end() && it->second;
}
void readRest(App& a, View& v) {
  const double now = ImGui::GetTime();
  if (now - v.restAt < 1.0 / 30.0) return;  // previews at most 30 Hz
  v.restAt = now;
  v.restNow.clear();
  v.resting = 0;
  for (const br::Dev& d : v.b.devs) {
    bool rest = false;
    if (d.kind == br::DevKind::Notes || d.kind == br::DevKind::Out) continue;
    if (d.island()) {
      md::JRuntime* rt = nullptr;
      if (d.track) {
        if (auto e = a.builder.effectRuntime(v.b.track, d.slot); e && e->fx) rt = md::junctionRuntime(e->fx.get());
      } else if (auto c = a.builder.channelRuntime(v.b.channel); c && c->gen) {
        rt = md::junctionRuntime(c->gen.get());
      }
      if (rt) {
        md::JStats& s = rt->stats();
        for (int k = 0; k < md::JStats::kMax; ++k)
          if (s.id[static_cast<size_t>(k)].load(std::memory_order_relaxed) == d.node) rest = s.rest[static_cast<size_t>(k)].load(std::memory_order_relaxed) != 0;
      }
    } else if (d.track) {
      if (auto e = a.builder.effectRuntime(v.b.track, d.slot)) {
        const uint64_t n = e->restBlocks.load(std::memory_order_relaxed);
        rest = v.restSeen.count(d.key) && n > v.restSeen[d.key];
        v.restSeen[d.key] = n;
      }
    } else if (auto c = a.builder.channelRuntime(v.b.channel)) {
      rest = c->restingUi.load(std::memory_order_relaxed);
    }
    v.restNow[d.key] = rest;
    v.resting += rest ? 1 : 0;
  }
}

// ------------------------------------------------------------------ the toolbar
// Opens the add list beside b0..b1; without a button (a menu, the board) beside the pointer.
void openAdd(View& v, std::string after, int cable, bool layer, ImVec2 b0, ImVec2 b1) {
  v.addAfter = std::move(after), v.addCable = cable, v.addLayer = layer;
  v.addAt0 = b0, v.addAt1 = b1, v.addOpen = true;
}
void openAdd(View& v, std::string after, int cable, bool layer) { openAdd(v, std::move(after), cable, layer, ImGui::GetMousePos(), ImGui::GetMousePos()); }
theme::FaceLook flat(bool on, bool hov, bool act) {
  theme::FaceLook l = theme::switchLook(pal(), on, hov, act);
  if (!on) l.edge = pal().dark ? l.edge : theme::readableOnEach(pal().lineStrong, {pal().surface900, pal().surface800}, 3.0f);
  return l;
}
constexpr float kBtn = 22.0f;
void toolbar(App& a, View& v, ImDrawList* dl, ImVec2 p0, float w) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + kBarH), theme::mix(P.surface800, P.surface900, 0.45f));
  dl->AddLine(ImVec2(p0.x, p0.y + kBarH - 1), ImVec2(p0.x + w, p0.y + kBarH - 1), P.line);
  const float cy = p0.y + kBarH * 0.5f, by = std::round(cy - kBtn * 0.5f), fl = theme::kFontLabel, fs = theme::kFontCaption;
  const Channel* c = s.channel(v.ch);
  const int ti = s.mixerIndex(v.tr);
  const std::string chName = c ? (c->name.empty() ? std::string(i18n::tr("Channel")) : c->name) : std::string();
  const std::string trName = ti == 0 ? std::string(i18n::tr("Master")) : ti > 0 ? mixerTrackName(s, static_cast<size_t>(ti)) : std::string();
  float rx = p0.x + w - 8 - kBtn;
  ImGui::SetCursorScreenPos(ImVec2(rx, by));
  if (ui::IconButton("##brd_menu", ui::Icon::More, false, kBtn, "Braid menu")) ImGui::OpenPopup("##brdmenu");
  imhook::noteDevLabel("Braid menu", ImVec2(rx, by), ImVec2(rx + kBtn, by + kBtn));
  ImGui::SetNextWindowPos(ImVec2(rx + kBtn, by + kBtn + 4.0f), ImGuiCond_Appearing, ImVec2(1, 0));
  if (ImGui::BeginPopup("##brdmenu")) {
    if (ImGui::MenuItem(i18n::tr("Arrange the cards"))) { br::tidy(a.doc, v.b); v.rev = ~0ull; v.fitAsk = true; }
    if (ImGui::MenuItem(i18n::tr("Show the whole board"), "F")) v.fitAsk = true;
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Front panel"), nullptr, v.panel)) v.panel = !v.panel, v.fitAsk = true;
    if (ImGui::MenuItem(i18n::tr("All modulation cables"), nullptr, v.showMod)) v.showMod = !v.showMod;
    if (ImGui::MenuItem(i18n::tr("All sidechain cables"), nullptr, v.showSc)) v.showSc = !v.showSc;
    ImGui::Separator();
    if (!v.b.alsoFedBy.empty() && v.ch != kNoId) {
      if (ImGui::MenuItem(i18n::tr("Give this channel its own mixer track"))) {
        if (br::ownTrack(a.doc, v.ch) == kNoId) a.notify(i18n::tr("There is no room for another mixer track."), true);
        v.rev = ~0ull;
      }
      ImGui::Separator();
    }
    if (ImGui::MenuItem(i18n::tr("Save as Braid preset..."))) v.saveOpen = true;
    if (ImGui::BeginMenu(i18n::tr("Load Braid preset"))) {
      const std::vector<std::string> names = presetNames(a);
      if (names.empty()) ImGui::TextDisabled("%s", i18n::tr("No Braid presets yet"));
      for (const std::string& n : names)
        if (ImGui::MenuItem(n.c_str())) loadPreset(a, n);
      ImGui::EndMenu();
    }
    ImGui::EndPopup();
  }
  const bool words = w >= 400.0f;
  const char* t = i18n::tr("Add effect");
  const float bw = words ? std::ceil(a.fontRegular->CalcTextSizeA(fl, 1e9f, 0, t).x) + 34.0f : kBtn;
  rx -= bw + 4.0f;
  ImGui::SetCursorScreenPos(ImVec2(rx, by));
  if (ImGui::InvisibleButton("Add effect##brd", ImVec2(bw, kBtn))) openAdd(v, v.sel, -1, false, ImVec2(rx, by), ImVec2(rx + bw, by + kBtn));
  ui::Hint("Add an effect to this chain");
  const theme::FaceLook lk = flat(false, ImGui::IsItemHovered(), ImGui::IsItemActive());
  dl->AddRectFilled(ImVec2(rx, by), ImVec2(rx + bw, by + kBtn), lk.face, theme::radiusSm());
  dl->AddRect(ImVec2(rx, by), ImVec2(rx + bw, by + kBtn), lk.edge, theme::radiusSm());
  ui::drawIcon(dl, ui::Icon::Plus, ImVec2(rx + (words ? 14.0f : kBtn * 0.5f), cy), 11.0f, lk.text);
  if (words) dl->AddText(a.fontRegular, fl, ImVec2(rx + 25.0f, theme::textTop(a.fontRegular, fl, by, kBtn)), lk.text, t);
  noteBar("Add effect", false, lk.text, lk.face, a.fontRegular);
  // Cable kinds: a switch each, only when the chain has such cables.
  int nMod = 0, nSide = static_cast<int>(v.b.sidechainFrom.size());
  for (const br::Cable& cb : v.b.cables) nMod += cb.kind == md::JKind::Param, nSide += cb.kind != md::JKind::Param && cb.toPort == 1;
  auto tog = [&](const char* id, const char* label, bool& on, const char* hint) {
    const std::string text = i18n::tr(label);
    const float tw = std::ceil(a.fontRegular->CalcTextSizeA(fl, 1e9f, 0, text.c_str()).x) + 20.0f;
    if (rx - tw - 4 < p0.x + 300) return;
    rx -= tw + 4;
    ImGui::SetCursorScreenPos(ImVec2(rx, by));
    if (ImGui::InvisibleButton(id, ImVec2(tw, kBtn))) on = !on, v.fitAsk = true;
    const theme::FaceLook l2 = flat(on, ImGui::IsItemHovered(), ImGui::IsItemActive());
    dl->AddRectFilled(ImVec2(rx, by), ImVec2(rx + tw, by + kBtn), l2.face, theme::radiusSm());
    dl->AddRect(ImVec2(rx, by), ImVec2(rx + tw, by + kBtn), l2.edge, theme::radiusSm());
    dl->AddText(a.fontRegular, fl, ImVec2(rx + 10, theme::textTop(a.fontRegular, fl, by, kBtn)), l2.text, text.c_str());
    noteBar(label, on, l2.text, l2.face, a.fontRegular);
    ui::Hint(hint);
  };
  tog("Front panel##brd", "Front panel", v.panel, "Show or hide the knobs you picked for this chain");
  if (nSide) tog("Sidechain##brd", "Sidechain", v.showSc, "Show every sidechain cable");
  if (nMod) tog("Modulation##brd", "Modulation", v.showMod, "Show every modulation cable");
  float lx = p0.x + 8.0f;
  if (rx - lx > switchWidth() + 50.0f) lx += drawSwitch(a, dl, ImVec2(lx, by), kBtn) + 12.0f;
  dl->AddRectFilled(ImVec2(lx, cy - 7.0f), ImVec2(lx + 3.0f, cy + 7.0f), c ? theme::rgb(c->color) : P.textDim, 1.5f);
  lx += 9.0f;
  std::string name = trName, sub;
  if (c) {
    if (!name.empty() && name != chName) sub = std::string(i18n::tr("to")) + " " + name + "  \xC2\xB7  ";
    name = chName;
  }
  const float nameW = a.fontBold->CalcTextSizeA(fs, 1e9f, 0, name.c_str()).x;
  dl->AddText(a.fontBold, fs, ImVec2(lx, theme::textTop(a.fontBold, fs, p0.y, kBarH)), P.text, fit(a.fontBold, fs, name, std::max(16.0f, rx - lx - 8.0f)).c_str());
  lx += nameW + 10.0f;
  long fxn = 0;
  for (const br::Dev& d : v.b.devs) fxn += d.kind == br::DevKind::Effect;
  sub += fxn == 0 ? std::string(i18n::tr("no effects")) : i18n::plural(fxn, "%d effect", "%d effects");
  v.status = sub;
  if (a.fontRegular->CalcTextSizeA(fl, 1e9f, 0, sub.c_str()).x <= rx - lx - 10.0f)
    dl->AddText(a.fontRegular, fl, ImVec2(lx, theme::textTop(a.fontRegular, fl, p0.y, kBarH)), P.textDim, sub.c_str());
}

// ------------------------------------------------------------------ the picker
void picker(App& a, View& v) {
  if (v.addOpen) {
    ImGui::OpenPopup("##braidadd");
    v.addOpen = false;
  }
  if (!favui::beginRowPopup("##braidadd", v.addLayer ? PluginKind::Generator : PluginKind::Effect, v.addAt0, v.addAt1)) return;
  auto pick = [&](const std::string& type) {
    doAdd(a, v, type);
    ImGui::CloseCurrentPopup();
  };
  const bool layer = v.addLayer;
  const PluginKind kind = layer ? PluginKind::Generator : PluginKind::Effect;
  if (favui::addList(kind, pick)) {
    if (!layer && v.ch != kNoId) {
      if (ui::TextButton(i18n::tr("Add an instrument as a layer..."), false, 240, "Layers: the same notes play another instrument too")) v.addLayer = true;
    }
  }
  favui::endRowPopup();
}

// The parameter list for a modulation cable's target.
void paramPicker(App& a, View& v) {
  if (v.paramOpen) {
    ImGui::OpenPopup("##braidparam");
    v.paramOpen = false;
  }
  if (!ImGui::BeginPopup("##braidparam")) return;
  const int ti = v.b.find(v.paramTo);
  const PluginState* st = ti >= 0 ? stateOf(a, v.b, v.b.devs[static_cast<size_t>(ti)]) : nullptr;
  const PluginInfo* info = st ? infoOf(st->type) : nullptr;
  if (!info) {
    ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return;
  }
  ImGui::TextDisabled("%s", i18n::tr("Modulate which parameter?"));
  ImGui::Separator();
  ImGui::BeginChild("##brdparamlist", ImVec2(240, std::min(320.0f, 22.0f * static_cast<float>(info->params.size()) + 8)));
  for (size_t k = 0; k < info->params.size(); ++k) {
    const std::string& n = info->params[k].name;
    if (!info->params[k].listed() || n.empty() || n.find("(ref.)") != std::string::npos) continue;  // K-535: hidden slots
    ImGui::PushID(static_cast<int>(k));
    if (ImGui::Selectable(n.c_str())) {
      doConnect(a, v, v.paramFrom, v.paramFromPort, v.paramTo, static_cast<int>(k), md::JKind::Param);
      ImGui::CloseCurrentPopup();
    }
    ImGui::PopID();
  }
  ImGui::EndChild();
  ImGui::EndPopup();
}

// ------------------------------------------------------------------ a card
void cardMenu(App& a, View& v) {
  if (!ImGui::BeginPopup("##brdcard")) return;
  const int i = v.b.find(v.menuKey);
  if (i < 0) {
    ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return;
  }
  const br::Dev d = v.b.devs[static_cast<size_t>(i)];
  ImGui::TextDisabled("%s", nameOf(d).c_str());
  ImGui::Separator();
  const bool device = d.kind != br::DevKind::Notes && d.kind != br::DevKind::Out;
  if (device && ImGui::MenuItem(isOpen(v, d) ? i18n::tr("Close on the board") : i18n::tr("Open on the board"), "Space")) v.open = isOpen(v, d) ? "" : d.key;
  // K-491: every control of the device in one step, named as the open card's button names it.
  if (device && ImGui::MenuItem(i18n::tr(allSettingsLabel(d)))) openAllSettings(a, v.b, d);
  if (device && (d.track || d.island()) && d.kind != br::DevKind::Instrument && ImGui::MenuItem(i18n::tr("Bypass"), "B", d.mode == md::JMode::Bypass))
    doBypass(a, v, d.key, md::JMode::Bypass);
  if (device && d.island() && ImGui::MenuItem(i18n::tr("Mute"), "M", d.mode == md::JMode::Mute)) doBypass(a, v, d.key, md::JMode::Mute);
  if (device && d.kind == br::DevKind::Effect) {
    if (ImGui::BeginMenu(i18n::tr("Split"))) {
      if (ImGui::MenuItem(i18n::tr("Copy (a parallel path with a dry lane)"))) doSplit(a, v, d.key, br::Split::Copy);
      if (ImGui::MenuItem(i18n::tr("Bands: 2"))) doSplit(a, v, d.key, br::Split::Bands2);
      if (ImGui::MenuItem(i18n::tr("Bands: 3"))) doSplit(a, v, d.key, br::Split::Bands3);
      ImGui::EndMenu();
    }
    float mix = d.mix;
    ImGui::SetNextItemWidth(218);  // K-570 g: the track keeps its old length beside the number
    if (ImGui::SliderFloat(i18n::tr("Mix"), &mix, 0.0f, 1.0f, "%.2f")) {
      const br::Result r = br::setMix(a.doc, v.b, d.key, mix, 0x4D495842ull ^ std::hash<std::string>{}(d.key));
      says(a, r);
      v.rev = ~0ull;
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) a.doc.endGesture();
  }
  if (v.ch != kNoId && (d.kind == br::DevKind::Instrument || d.kind == br::DevKind::Notes) && ImGui::MenuItem(i18n::tr("Add a layer..."))) {
    openAdd(v, v.addAfter, v.addCable, true);
  }
  if (device && ImGui::MenuItem(i18n::tr("Add a device after it..."))) {
    openAdd(v, d.key, -1, false);
  }
  if (device && (d.island() || d.track) && ImGui::MenuItem(i18n::tr("Remove"), "Del")) doRemove(a, v, d.key);
  ImGui::EndPopup();
}

void cableMenu(App& a, View& v) {
  if (!ImGui::BeginPopup("##brdcable")) return;
  if (v.menuCable < 0 || v.menuCable >= static_cast<int>(v.b.cables.size())) {
    ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return;
  }
  const br::Cable c = v.b.cables[static_cast<size_t>(v.menuCable)];
  if (c.kind != md::JKind::Param && ImGui::MenuItem(i18n::tr("Insert a device here..."))) {
    openAdd(v, {}, v.menuCable, false);
  }
  if (ImGui::MenuItem(i18n::tr("Remove this cable"))) {
    const br::Result r = br::disconnect(a.doc, v.b, v.menuCable);
    says(a, r);
    v.rev = ~0ull;
  }
  ImGui::EndPopup();
}

int openKnobColumns(float w) { return std::clamp(static_cast<int>(w / kOpenCellMin), 2, 4); }
// The height an opened card needs when its knobs stand under its picture, `w` wide.
float openStackedH(App& a, const View& v, float w) {
  const int i = v.b.find(v.open);
  if (i < 0) return kOpenH;
  const br::Dev& d = v.b.devs[static_cast<size_t>(i)];
  const PluginState* st = stateOf(a, v.b, d);
  const bool hosted = isHostedType(d.type);
  const int n = st && !hosted ? std::min(8, static_cast<int>(mainParams(a, v.b, d, *st).size())) : 0, across = openKnobColumns(w - 16);
  const float picture = !hosted && devview::width(a, targetOf(v.b, d)) > 0 ? kOpenPicH + 8 : 0;
  return 38 + picture + static_cast<float>((n + across - 1) / across) * kOpenRowH + 8;
}
// The body of an open card: its picture, main knobs, and its buttons.
void openBody(App& a, View& v, const br::Dev& d, const ImRect& r, float) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const PluginState* st = stateOf(a, v.b, d);
  if (!st) return;
  ++v.drawnEditors;
  const PluginTarget t = targetOf(v.b, d);
  const float cy = r.Min.y + 15;
  const float nameW = r.Max.x - 56 - (r.Min.x + 75);
  auto btn = [&](const char* id, ui::Icon ic, float x, const char* hint) {
    const ImVec2 p(x, std::round(cy - 11)), q(p.x + kBtn, p.y + kBtn);
    ImGui::SetCursorScreenPos(p);
    const bool hit = ui::IconButton(id, ic, false, kBtn, hint);
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, d.name + ": " + i18n::tr(hint));
    imhook::noteDevLabel(hint, p, q);
    const ImRect& c = ImGui::GetCurrentWindow()->ClipRect;
    v.openButtons.push_back({hint, r.Contains(ImRect(p, q)) && c.Contains(ImRect(p, q))});
    return hit;
  };
  v.openButtons.clear();
  dl->AddRectFilled(ImVec2(r.Min.x + 1, r.Min.y + 1), ImVec2(r.Max.x - 1, r.Min.y + 30), P.surface700, 3, ImDrawFlags_RoundCornersTop);
  if (btn("##brdclose", ui::Icon::ChevronDown, r.Min.x + 4, "Close this card")) v.open.clear();
  const ImVec2 q(r.Min.x + 28, std::round(cy - 9));
  ui::powerFace(dl, q, ImVec2(q.x + 18, q.y + 18), d.mode == md::JMode::On, false, false, "braid::power");
  ui::drawPluginIcon(dl, d.type, ImVec2(r.Min.x + 61, cy), 16, ui::PluginIconSurface::Menu);
  dl->AddText(a.fontBold, theme::kFontCaption, ImVec2(r.Min.x + 75, theme::textTop(a.fontBold, theme::kFontCaption, r.Min.y, 30)), P.text, fit(a.fontBold, theme::kFontCaption, d.name, nameW).c_str());
  if (btn("##brdmore", ui::Icon::More, r.Max.x - 26, "Device menu")) v.menuKey = d.key, ImGui::OpenPopup("##brdcard");
  if (btn("##brdwin", ui::Icon::WindowPopout, r.Max.x - 48, "Every control of the device, in its window")) openAllSettings(a, v.b, d);
  const ImVec2 b0(r.Min.x + 8, r.Min.y + 38), b1(r.Max.x - 8, r.Max.y - 8);
  float px = b0.x, py = b0.y;
  const ImVec2 pic = v.openNarrow ? ImVec2(b1.x - b0.x, kOpenPicH) : ImVec2(b1.y - b0.y, b1.y - b0.y);
  if (!isHostedType(d.type) && devview::width(a, t) > 0) {
    if (d.island()) ImGui::PushItemFlag(ImGuiItemFlags_Disabled, true);
    ImGui::PushClipRect(b0, ImVec2(b0.x + pic.x, b0.y + pic.y), true);
    devview::draw(a, t, b0, ImVec2(b0.x + pic.x, b0.y + pic.y));
    if (d.island()) ImGui::PopItemFlag();
    ImGui::PopClipRect();
    if (v.openNarrow) py = b0.y + pic.y + 8;
    else px = b0.x + pic.x + 8;
  }
  const std::vector<int> ks = isHostedType(d.type) ? std::vector<int>{} : mainParams(a, v.b, d, *st);
  const PluginInfo* info = infoOf(st->type);
  const int across = v.openNarrow ? openKnobColumns(b1.x - b0.x) : 4;
  const float cell = std::floor((b1.x - px) / static_cast<float>(across));
  const pui::CardLook look;
  for (size_t i = 0; i < ks.size() && i < 8; ++i) {
    const float kx = px + static_cast<float>(static_cast<int>(i) % across) * cell, ky = py + static_cast<float>(static_cast<int>(i) / across) * kOpenRowH + 2;
    if (d.island()) nodeKnob(a, v, d, *st, ks[i], ImVec2(kx + cell * 0.5f, ky + 14), 12, cell);
    else {
      std::string label = info->params[static_cast<size_t>(ks[i])].name;
      if (const size_t par = label.find(" ("); par != std::string::npos && par > 0) label.resize(par);
      pui::knobAt(a, t, ks[i], ImVec2(kx, ky), fit(a.fontRegular, theme::kFontCaption, label, cell - 6).c_str(), pui::KnobSmall, cell);
    }
  }
}

void drawCard(App& a, View& v, const Look& k, ImDrawList* dl, const br::Dev& d, const ImRect& r, float z, bool dim, bool hovered) {
  const auto& P = pal();
  const bool selected = v.sel == d.key;
  const bool open = isOpen(v, d);
  const float alpha = dim ? 0.45f : 1.0f;
  const float rad = k.radius * z;
  ImU32 fill = !open && hovered && !selected ? k.cardHov : k.card;
  if (d.mode == md::JMode::Bypass || d.mode == md::JMode::Mute) fill = theme::mix(fill, k.board, 0.4f);
  if (trackerLook()) {  // the Tracker's raised bevel box; picked: the hot edge inside it
    trackerview::bevelBox(dl, r.Min, r.Max);
    if (dim || d.mode != md::JMode::On) dl->AddRectFilled(r.Min, r.Max, theme::withAlpha(P.surface950, dim ? 0.45f : 0.3f));
    if (selected || open) dl->AddRect(ImVec2(r.Min.x + 1, r.Min.y + 1), ImVec2(r.Max.x - 1, r.Max.y - 1), k.cardSel, 0, 0, 1.0f);
  } else {
    dl->AddRectFilled(ImVec2(r.Min.x + 1, r.Min.y + 2), ImVec2(r.Max.x + 1, r.Max.y + 2), theme::withAlpha(P.surface950, 0.35f * alpha), rad);
    dl->AddRectFilled(r.Min, r.Max, theme::withAlpha(fill, alpha), rad);
    dl->AddRect(r.Min, r.Max, theme::withAlpha(selected || open ? k.cardSel : k.cardLine, alpha), rad, 0, selected || open ? 1.5f : 1.0f);
  }
  if (open) return;
  // Header: icon, name, a word on the right only when it is off.
  const float fs = std::max(theme::kFontLabel, theme::kFontCaption * z), fl = theme::kFontLabel;
  const float hy = r.Min.y;
  float hh = kHead * z;
  const bool ends = d.kind == br::DevKind::Notes || d.kind == br::DevKind::Out;
  if (ends) {
    const float cx = std::round((r.Min.x + r.Max.x) * 0.5f);
    const std::string nm = fit(a.fontRegular, fl, nameOf(d), r.GetWidth() - 8);
    dl->AddText(a.fontRegular, fl, ImVec2(std::round(cx - a.fontRegular->CalcTextSizeA(fl, 1e9f, 0, nm.c_str()).x * 0.5f), theme::textTop(a.fontRegular, fl, hy + 1, hh)), k.dim, nm.c_str());
    const float my = (hy + hh + r.Max.y) * 0.5f;
    if (d.kind == br::DevKind::Out) {
const mixmeters::Reading m = v.tr != kNoId ? mixmeters::get(a, v.tr) : mixmeters::Reading{};
      ImGui::SetCursorScreenPos(ImVec2(cx - 6, hy + hh + 4));
      ui::Meter(ImGui::GetID("##brdlevel"), m.peakL, m.peakR, ImVec2(12, r.Max.y - 8 - (hy + hh + 4)));
    } else ui::drawIcon(dl, v.ch != kNoId ? ui::Icon::Keyboard : ui::Icon::InputJack, ImVec2(cx, my), 20 * z, k.dim);
    return;
  }
  // (not known here: missing, without asking for its instance, which reads the whole Junction it is in)
  const bool lost = isHostedType(d.type) && (!infoOf(d.type) || (!hostedInstanceFor(a, targetOf(v.b, d)) && !hostedLoading(a, targetOf(v.b, d))));
  float x = r.Min.x + 7 * z;
  if (lost) ui::drawIcon(dl, ui::Icon::Plug, ImVec2(std::round(x + 7), std::round(hy + hh * 0.5f + 1)), 13, k.dim);
  else ui::drawPluginIcon(dl, d.type, ImVec2(std::round(x + 7), std::round(hy + hh * 0.5f + 1)), 14, ui::PluginIconSurface::Menu);
  x += 20;
  std::string note = d.mode == md::JMode::Bypass ? i18n::tr("off") : d.mode == md::JMode::Mute ? i18n::tr("muted") : "";
  if (note.empty() && d.mix < 0.999f && d.kind == br::DevKind::Effect) note = std::to_string(static_cast<int>(std::lround(d.mix * 100))) + " %";
  const float nw = note.empty() ? 0 : a.fontRegular->CalcTextSizeA(fl, 1e9f, 0, note.c_str()).x + 6;
  if (nw > 0) dl->AddText(a.fontRegular, fl, ImVec2(r.Max.x - 2 - nw, theme::textTop(a.fontRegular, fl, hy + 1, hh)), k.dim, note.c_str());
  const std::string& shown = d.name;
  const ImU32 nameInk = d.mode == md::JMode::On ? k.text : k.dim;
  const float line2 = fs + 2.0f;
  const CardName nm = cardName(a.fontBold, fs, shown, r.Max.x - x - nw - 6, 1 + std::max(0, static_cast<int>((r.GetHeight() - hh - 3.0f) / line2)));
  for (size_t q = 0; q < nm.lines.size(); ++q)
    dl->AddText(a.fontBold, fs, ImVec2(x, theme::textTop(a.fontBold, fs, hy + 1, hh) + line2 * static_cast<float>(q)), nameInk, nm.lines[q].c_str());
  const float nameH = line2 * static_cast<float>(nm.lines.size() - 1);
  const auto known = lost ? v.plugin.find(d.key) : v.plugin.end();
  if (hovered && lost) a.setHint(shown + ": " + i18n::tr("Not on this computer") + (known != v.plugin.end() && !known->second.id.empty() ? "  (" + known->second.id + ")" : std::string()));  // (the words below may have no room)
  else if (hovered && nm.cut) a.setHint(shown);
  // A longer name leaves the picture out when too little of it would stay.
  if (!lost && nameH > 0 && r.GetHeight() - hh - nameH - 9 * z < kPictureKept) {
    v.previewOf[d.key] = "none";
    return;
  }
  hh += nameH;
  if (lost) {
    float y = hy + hh + 4;
    bool room = true;  // (a line with no room is left out with all below it: the plug and the hint say it)
    auto line = [&](const std::string& t, ImU32 ink) {
      if (t.empty() || !room) return;
      room = !(y + fl + 3 > r.Max.y || a.fontRegular->CalcTextSizeA(fl, 1e9f, 0, t.c_str()).x > r.GetWidth() - 16);
      if (!room) return;
      dl->AddText(a.fontRegular, fl, ImVec2(r.Min.x + 8, y), ink, t.c_str());
      y += fl + 5;
    };
    line(i18n::tr("Not on this computer"), k.dim);
    if (known != v.plugin.end()) {
      if (known->second.name != shown) line(known->second.name, k.text);
      line(known->second.vendor, k.dim);
    }
    return;
  }
  // Preview well.
  const ImVec2 w0(r.Min.x + 8 * z, hy + hh + 2 * z), w1(r.Max.x - 8 * z, r.Max.y - 7 * z);
  if (w1.y - w0.y < 8) return;
  if (trackerLook()) trackerview::bevelBox(dl, w0, w1, true);
  else dl->AddRectFilled(w0, w1, theme::withAlpha(k.well, alpha), 3 * z);
  const trackerview::Aliased hard(trackerLook() ? dl : nullptr);  // the Tracker's hard-edged glyphs
  const ImU32 ink = theme::withAlpha(d.kind == br::DevKind::Instrument ? theme::litRole(theme::role::kPlay)
                                     : d.kind == br::DevKind::Modulator ? theme::litRole(theme::role::kGraph)
                                                                         : theme::mix(k.dim, P.hot, 0.25f),
                                     alpha * (restingNow(v, d) ? 0.4f : 0.9f));
  const float cy = (w0.y + w1.y) * 0.5f, hgt = (w1.y - w0.y) * 0.32f;
  if (d.kind == br::DevKind::Notes) {  // a few keys
    const int keys = 7;
    const float kw = (w1.x - w0.x - 8) / keys;
    for (int q = 0; q < keys; ++q) dl->AddRectFilled(ImVec2(w0.x + 4 + q * kw + 1, w0.y + 3), ImVec2(w0.x + 4 + (q + 1) * kw - 1, w1.y - 3), theme::withAlpha(P.keyWhite, alpha));
    for (int q : {0, 1, 3, 4, 5})
      dl->AddRectFilled(ImVec2(w0.x + 4 + (q + 0.65f) * kw, w0.y + 3), ImVec2(w0.x + 4 + (q + 1.35f) * kw, cy + 1), theme::withAlpha(P.keyBlack, alpha));
    return;
  }
  if (d.kind == br::DevKind::Out) {
    const float bw = 5 * z;
    for (int q = 0; q < 2; ++q) {
      const float bx = (w0.x + w1.x) * 0.5f + (q ? 2 : -2 - bw);
      dl->AddRectFilled(ImVec2(bx, w0.y + 4), ImVec2(bx + bw, w1.y - 4), theme::withAlpha(P.surface600, alpha), 1);
      dl->AddRectFilled(ImVec2(bx, cy - 2), ImVec2(bx + bw, w1.y - 4), theme::withAlpha(P.meterLow, alpha), 1);
    }
    return;
  }
  // A plain built-in with a compact view draws it (no input: the card takes the clicks), at any
  // zoom and whether picked or not: each card always shows its own device.
  const PluginTarget t = targetOf(v.b, d);
  if (!isHostedType(d.type) && devview::width(a, t) > 0 && w1.x - w0.x > 24) {
    devview::drawStill(a, t, ImVec2(w0.x + 1, w0.y + 1), ImVec2(w1.x - 1, w1.y - 1));
    if (d.mode != md::JMode::On) dl->AddRectFilled(w0, w1, theme::withAlpha(k.card, 0.6f));
    v.previewOf[d.key] = "view";
    return;
  }
  // Otherwise (a device inside a Junction, a hosted plugin) a quiet glyph of its kind: a decay for
  // delays and reverbs, a response for filters and EQs, a transfer curve for dynamics and drive.
  const Preview pk = previewKind(d);
  v.previewOf[d.key] = previewName(pk);
  drawPreview(dl, pk, w0, w1, ink, hgt);
}

// ------------------------------------------------------------------ previews
Preview previewKind(const br::Dev& d) {
  if (d.kind == br::DevKind::Modulator) return Preview::Wave;
  if (d.kind == br::DevKind::Instrument) return Preview::Saw;
  if (d.kind == br::DevKind::NoteFx) return Preview::Steps;
  std::string cat;
  if (const PluginInfo* p = infoOf(d.type)) cat = p->category;
  std::string t = d.type;
  for (char& ch : cat) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  if (cat.find("reverb") != std::string::npos || cat.find("delay") != std::string::npos || t.find("verb") != std::string::npos ||
      t.find("delay") != std::string::npos || t.find("echo") != std::string::npos)
    return Preview::Decay;
  if (cat.find("filter") != std::string::npos || cat.find("eq") != std::string::npos || t.find("eq") != std::string::npos || t.find("filter") != std::string::npos)
    return Preview::Response;
  if (cat.find("dynamic") != std::string::npos || t.find("comp") != std::string::npos || t.find("limit") != std::string::npos || t.find("gate") != std::string::npos)
    return Preview::Transfer;
  if (cat.find("distort") != std::string::npos || t.find("dist") != std::string::npos || t.find("clip") != std::string::npos || t.find("shap") != std::string::npos)
    return Preview::Drive;
  if (cat.find("modulation") != std::string::npos || t.find("chorus") != std::string::npos || t.find("flang") != std::string::npos || t.find("phas") != std::string::npos)
    return Preview::Wave;
  return Preview::Level;
}
const char* previewName(Preview k) {
  switch (k) {
    case Preview::Decay: return "decay";
    case Preview::Response: return "response";
    case Preview::Transfer: return "transfer";
    case Preview::Drive: return "drive";
    case Preview::Wave: return "wave";
    case Preview::Saw: return "saw";
    case Preview::Steps: return "steps";
    default: return "level";
  }
}
void drawPreview(ImDrawList* dl, Preview k, ImVec2 w0, ImVec2 w1, ImU32 ink, float hgt) {
  constexpr int n = 32;
  ImVec2 pts[n];
  const float cy = (w0.y + w1.y) * 0.5f;
  for (int q = 0; q < n; ++q) {
    const float u = static_cast<float>(q) / (n - 1);
    float y = 0;
    switch (k) {
      case Preview::Decay: y = (u < 0.06f ? u / 0.06f : std::exp(-(u - 0.06f) * 5.0f)) * 2.0f - 1.0f; break;
      case Preview::Response: y = 0.55f * std::tanh((u - 0.18f) * 14.0f) - 0.45f * std::tanh((u - 0.82f) * 14.0f) - 0.4f; break;
      case Preview::Transfer: y = u < 0.55f ? 2.0f * u - 1.0f : 0.1f + (u - 0.55f) * 0.5f; break;
      case Preview::Drive: y = std::tanh(4.0f * (u - 0.5f)); break;
      case Preview::Wave: y = std::sin(u * 6.2832f * 1.5f); break;
      case Preview::Saw: y = 1.0f - 2.0f * std::fmod(u * 3.0f, 1.0f); break;
      case Preview::Steps: y = std::floor(u * 6.0f) / 3.0f - 1.0f; break;
      default: y = 0.0f; break;
    }
    pts[q] = ImVec2(w0.x + 6 + u * (w1.x - w0.x - 12), cy - y * hgt);
  }
  dl->AddPolyline(pts, n, ink, 0, 1.4f);
}

// ------------------------------------------------------------------ the right column
void panelTitle(App& a, ImDrawList* dl, ImVec2 p, const char* text) {
  if (trackerLook()) trackerview::boxTitle(a, ImVec2(p.x - 2, p.y - 2), text);
  else dl->AddText(a.fontBold, theme::kFontCaption, p, pal().text, text);
}
void panelBox(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, const char* title) {
  const auto& P = pal();
  if (trackerLook()) {
    trackerview::bevelBox(dl, p0, p1);
  } else {
    dl->AddRectFilled(p0, p1, theme::mix(P.surface800, P.surface700, 0.4f), 6);
    dl->AddRect(p0, p1, P.line, 6);
  }
  if (title) panelTitle(a, dl, ImVec2(p0.x + 12, p0.y + 9), title);
}

// The width of the column's panels: 8 px to the column's edge, or to its scroll bar.
float columnW(bool scrolls) { return kColW - 8 - (scrolls ? ImGui::GetStyle().ScrollbarSize : 0.0f); }

void frontPanel(App& a, View& v, ImDrawList* dl, ImVec2 p0, float w, float& y) {
  const auto& P = pal();
  const std::vector<br::ShownKnob> ks = br::frontKnobs(a.doc.song(), v.ch, v.tr);
  const int nk = std::min(kFrontPage, static_cast<int>(ks.size()) - v.frontPage * kFrontPage);
  // Three knobs in a row, two when a name needs the room (measured with the scroll bar there, so the bar changes nothing).
  const float third = (columnW(true) - 24) / 3.0f - 6;
  int cols = 3;
  for (const br::ShownKnob& s : ks)
    if (a.fontRegular->CalcTextSizeA(theme::kFontCaption, 1e9f, 0, s.name.c_str()).x > third) cols = 2;
  const float h = ks.empty() ? 84.0f : 40.0f + static_cast<float>((std::max(nk, 1) + cols - 1) / cols) * 70.0f + 36.0f;
  const ImVec2 q(p0.x + w, y + h);
  panelBox(a, dl, ImVec2(p0.x, y), q, i18n::tr("Front panel"));
  char cnt[32];
  std::snprintf(cnt, sizeof cnt, i18n::tr("%zu of %d"), ks.size(), br::kFrontMax);
  const float cw = a.fontMono->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, cnt).x;
  if (static_cast<int>(ks.size()) > kFrontPage) dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(q.x - 12 - cw, y + 11), P.textDim, cnt);
  const int pages = std::max(1, (static_cast<int>(ks.size()) + kFrontPage - 1) / kFrontPage);
  v.frontPage = gl::clampSafe(v.frontPage, 0, pages - 1);
  if (pages > 1) {
    const float bx = q.x - 12 - cw - 8 - 22, by = y + 5;  // 22 px faces, 8 px between them
    const bool prev = barButton(a, dl, "Earlier knobs##brdfp", "", ImVec2(bx - 30, by), 22, 22, Btn::Action, i18n::N_("Earlier knobs"));
    const bool next = barButton(a, dl, "More knobs##brdfp", "", ImVec2(bx, by), 22, 22, Btn::Action, i18n::N_("More knobs"));
    ui::drawIconBox(dl, ui::Icon::ChevronLeft, ImVec2(bx - 19, by + 11), 12, v.frontPage > 0 ? P.text : P.textFaint);
    ui::drawIconBox(dl, ui::Icon::Chevron, ImVec2(bx + 11, by + 11), 12, v.frontPage < pages - 1 ? P.text : P.textFaint);
    v.frontPage = gl::clampSafe(v.frontPage + (next ? 1 : 0) - (prev ? 1 : 0), 0, pages - 1);
  }
  const float cell = (w - 24) / static_cast<float>(cols);
  const pui::CardLook look;  // the name, then its value, as on the cards
  if (ks.empty()) {
    const char* m1 = i18n::tr("Knobs you want at hand. Right-click any knob and choose \"Add to Front panel\".");
    dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(p0.x + 12, y + 34), P.textDim, m1, nullptr, w - 24);
  }
  for (int i = 0; i < kFrontPage; ++i) {
    const int idx = v.frontPage * kFrontPage + i;
    const ImVec2 c(p0.x + 12 + cell * (static_cast<float>(i % cols) + 0.5f), y + 52 + static_cast<float>(i / cols) * 70);
    if (idx >= static_cast<int>(ks.size())) {  // a free place: a faint ring, calm (filled from any knob's menu)
      if (!ks.empty() && trackerLook() && i / cols <= (nk - 1) / cols)
        dl->AddRect(ImVec2(std::round(c.x - (cell - 10) * 0.5f), std::round(c.y - 2)), ImVec2(std::round(c.x + (cell - 10) * 0.5f), std::round(c.y + 14)),
                    theme::withAlpha(P.textFaint, 0.3f));
      continue;
    }
    ImGui::PushID(idx);
    ImGui::SetCursorScreenPos(ImVec2(c.x - cell * 0.5f, c.y - 12));
    pui::knobPid(a, ks[static_cast<size_t>(idx)].pid, fit(a.fontRegular, theme::kFontCaption, ks[static_cast<size_t>(idx)].name, cell - 6).c_str(), ui::kKnobMinRadius, cell);
    ImGui::PopID();
  }
  // Snapshots.
  const std::vector<std::string> snaps = br::snapshotNames(a.doc.song(), v.ch, v.tr);
  const float sy = y + h - 34, sw = (w - 24 - 2 * 6) / 3.0f;
  float sx = p0.x + 12;
  for (size_t i = 0; i < snaps.size() && i < 2; ++i) {
    ImGui::PushID(static_cast<int>(i));
    if (barButton(a, dl, (snaps[i] + "##brdsnap").c_str(), snaps[i].c_str(), ImVec2(sx, sy), sw, 24, Btn::Action, i18n::N_("Recall these Front panel values"))) {
      const br::Result rr = br::recallSnapshot(a.doc, v.ch, v.tr, static_cast<int>(i));
      says(a, rr);
    }
    ImGui::PopID();
    sx += sw + 6;
  }
  if (!ks.empty() && barButton(a, dl, "+ Store##brdsnap", "", ImVec2(sx, sy), sw, 24, Btn::Action, i18n::N_("Store the Front panel's values as a snapshot"))) {
    char nm[24];
    std::snprintf(nm, sizeof nm, "%s %zu", i18n::tr("Snap"), snaps.size() + 1);
    const br::Result rr = br::storeSnapshot(a.doc, v.ch, v.tr, snaps.empty() ? i18n::tr("Dry") : snaps.size() == 1 ? i18n::tr("Wide") : nm);
    says(a, rr);
  }
  if (!ks.empty()) {  // the plus and the word as one group in the button's middle
    const float fs = theme::kFontLabel + 1, room = sw - 8 - 16;
    const std::string word = fit(a.fontRegular, fs, i18n::tr("Store"), room);
    const float ww = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, word.c_str()).x, x0 = std::round(sx + (sw - 16 - ww) * 0.5f);
    ui::drawIconBox(dl, ui::Icon::Plus, ImVec2(x0 + 6, sy + 12), 12, P.text);
    dl->AddText(a.fontRegular, fs, ImVec2(x0 + 16, theme::textTop(a.fontRegular, fs, sy, 24)), P.text, word.c_str());
  }
  y += h + 8;
}

void figures(App& a, View& v, ImDrawList* dl, ImVec2 p0, float w, float& y) {
  const auto& P = pal();
  const int si = v.b.find(v.sel);
  if (si < 0) return;
  int nc = 0;
  for (const br::Cable& c : v.b.cables) nc += c.from == si || c.to == si;
  const float h = 40.0f + 24.0f * static_cast<float>(std::max(nc, 1));
  const ImVec2 q(p0.x + w, y + h);
  panelBox(a, dl, ImVec2(p0.x, y), q, nullptr);
  // The picked device's connections.
  const br::Dev& d = v.b.devs[static_cast<size_t>(si)];
  panelTitle(a, dl, ImVec2(p0.x + 12, y + 9), fit(a.fontBold, theme::kFontCaption, std::string(i18n::tr("Cables of")) + " " + nameOf(d), w - 24).c_str());
  float ry = y + 32;
  int shown = 0;
  for (size_t ci = 0; ci < v.b.cables.size() && ry + 20 < q.y; ++ci) {
    const br::Cable& c = v.b.cables[ci];
    if (c.from != si && c.to != si) continue;
    const br::Dev& o = v.b.devs[static_cast<size_t>(c.from == si ? c.to : c.from)];
    std::string line = std::string(i18n::tr(c.from == si ? "To" : "From")) + "  " + nameOf(o);
    if (c.kind == md::JKind::Param) line += std::string("  \xC2\xB7  ") + i18n::tr("modulation");
    else if (c.toPort == 1) line += std::string("  \xC2\xB7  ") + i18n::tr("sidechain");
    dl->AddText(a.fontRegular, theme::kFontLabel + 1, ImVec2(p0.x + 12, theme::textTop(a.fontRegular, theme::kFontLabel + 1, ry - 1, 22)), P.textDim, fit(a.fontRegular, theme::kFontLabel + 1, line, w - 56).c_str());
    ImGui::PushID(static_cast<int>(ci));
    if ((ImGui::SetCursorScreenPos(ImVec2(q.x - 30, ry - 1)), ui::IconButton("##brdcon", ui::Icon::Close, false, 22, "Remove this cable"))) {
      const br::Result r = br::disconnect(a.doc, v.b, static_cast<int>(ci));
      says(a, r);
      v.rev = ~0ull;
    }
    ImGui::PopID();
    ry += 24;
    ++shown;
  }
  if (!shown) dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(p0.x + 12, ry), P.textFaint, i18n::tr("No cables"));
  y += h + 8;
}

// The column beside the board: the Front panel, then the picked device's cables. Taller than the board, it scrolls by itself
// with a bar at its edge, 8 px from the panels; the board, the bar above and the status line stay where they are.
void rightColumn(App& a, View& v, ImVec2 p0, float h) {
  const bool scrolls = v.colH > h + 0.5f;
  ImGui::SetCursorScreenPos(p0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleColor(ImGuiCol_ChildBg, look().board);
  ImGui::BeginChild("##braidcolumn", ImVec2(kColW, h), ImGuiChildFlags_None, scrolls ? ImGuiWindowFlags_AlwaysVerticalScrollbar : ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
  const float w = columnW(scrolls);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 at = ImGui::GetCursorScreenPos();  // (moves with the scroll)
  float y = at.y + 8;
  frontPanel(a, v, dl, at, w, y);
  figures(a, v, dl, at, w, y);
  v.colH = y - at.y;
  ImGui::SetCursorScreenPos(at);
  ImGui::Dummy(ImVec2(w, v.colH));
  ImGui::EndChild();
}

// ------------------------------------------------------------------ moving a card
// Puts a card on a place (dropped there, or moved with the arrow keys), and says where it is now.
// The effect goes to another one's place in the row: one undo step with its automation and knobs.
void reorder(App& a, View& v, const br::Dev& d, int to) {
  const int from = d.slot;
  const std::string said = orderText(v.b, d, to);
  a.doc.beginGroup("move effect");
  const bool ok = a.doc.moveSlot(v.tr, from, to);
  const std::string key = "s" + std::to_string(to);
  if (ok) {  // it stands in the row again: a place given by hand is over
    br::Record r = br::trackRecord(a.doc.song(), v.tr);
    if (r.pos.erase(key)) {
      const std::string t = br::serializeRecord(r);
      a.doc.editMixerTrack(v.tr, "move effect", [&](MixerTrack& m) { m.braid = t; });
    }
  }
  a.doc.endGroup();
  if (!ok) return;
  if (v.open == d.key) v.open = key;
  else v.open.clear();
  v.sel = v.show = key;
  v.rev = ~0ull;
  a11y::announcer().push(said, a.now);
}
void moveTo(App& a, View& v, const br::Dev& d, const braidplace::Place& l) {
  if (l.col == d.col && l.row == d.row) return;
  if (const int to = orderSlot(v.b, d, l.col, l.row); to >= 0) {
    reorder(a, v, d, to);
    return;
  }
  // K-509: across the seam the device moves to that zone (or the card stays, saying why).
  const br::Result r = br::dropCard(a.doc, v.b, d.key, l.col, l.row);
  says(a, r);
  afterEdit(v, r);
  if (!r.ok) return;
  v.show = r.key;
  char at[96];
  std::snprintf(at, sizeof at, i18n::tr("line %d, place %d"), l.line + 1, l.place % std::max(1, v.wrap.per) + 1);
  a11y::announcer().push(nameOf(d) + ", " + at, a.now);
}

// ------------------------------------------------------------------ keys
void keys(App& a, View& v, bool boardHovered) {
  if (ImGui::GetIO().WantTextInput || ImGui::IsAnyItemActive()) return;
  if (!boardHovered && !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) return;
  // With the focus on the keyboard, the keys are the focused card's: it is the chosen one. On anything else (a button, a
  // knob of the open card, another pane) no key may touch a card.
  const bool byKeys = a11ykeys::controlFocus();
  const auto on = byKeys ? v.cardOf.find(a11ykeys::focusedItem()) : v.cardOf.end();
  if (on != v.cardOf.end() && v.sel != on->second) v.sel = v.follow = on->second;
  const int i = v.b.find(v.sel);
  const bool device = (!byKeys || on != v.cardOf.end()) && i >= 0 && v.b.devs[static_cast<size_t>(i)].kind != br::DevKind::Notes && v.b.devs[static_cast<size_t>(i)].kind != br::DevKind::Out;
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    if (!v.open.empty()) v.open.clear();
    else v.sel.clear();
  }
  if (ImGui::IsKeyPressed(ImGuiKey_F, false)) v.fitAsk = true;
  if (!device) return;
  const std::string key = v.sel;
  if (ImGui::GetIO().KeyAlt) {  // Alt + arrows: the card one place on, as a drag does
    const int dx = (ImGui::IsKeyPressed(ImGuiKey_RightArrow) ? 1 : 0) - (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) ? 1 : 0);
    const int dy = (ImGui::IsKeyPressed(ImGuiKey_DownArrow) ? 1 : 0) - (ImGui::IsKeyPressed(ImGuiKey_UpArrow) ? 1 : 0);
    if (dx || dy) {
      const br::Dev d = v.b.devs[static_cast<size_t>(i)];
      int lo = 0, hi = 0;
      range(v.b, key, lo, hi);
      moveTo(a, v, d, braidplace::step(v.wrap, d.col, d.row, dx, dy, lo, hi, v.b.cols - 1));
      if (byKeys) v.refocus = v.sel;
    }
    return;
  }
  if (!byKeys && ImGui::IsKeyPressed(ImGuiKey_Space, false)) v.open = v.open == key ? "" : key;
  if (ImGui::IsKeyPressed(ImGuiKey_B, false)) doBypass(a, v, key, md::JMode::Bypass);
  if (ImGui::IsKeyPressed(ImGuiKey_M, false)) doBypass(a, v, key, md::JMode::Mute);
  if (byKeys && v.sel != key) v.refocus = v.sel;  // (a muted device gets a junction round it, and another key: the focus stays on its card)
  if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
    const size_t at = static_cast<size_t>(i);
    const std::string next = at + 1 < v.b.devs.size() ? v.b.devs[at + 1].key : at > 0 ? v.b.devs[at - 1].key : std::string();
    doRemove(a, v, key);
    if (byKeys && v.sel != key) v.refocus = next;  // removed (not asked first): the focus stays on the board
  }
}

// ------------------------------------------------------------------ the board
void board(App& a, View& v, ImVec2 p0, ImVec2 size) {
  const Look k = look();
  ImGui::SetCursorScreenPos(p0);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::BeginChild("##braidboard", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 c0 = ImGui::GetWindowPos(), c1(c0.x + size.x, c0.y + size.y);
  if (trackerLook()) trackerview::bevelBox(dl, c0, c1, true);  // the Tracker's sunken field
  else dl->AddRectFilled(c0, c1, k.board);
  ImGuiIO& io = ImGui::GetIO();
  const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  // Fit: the whole board in view (zoom 0.6 .. 1.25); a card opening or closing makes room again.
  static ImVec2 seenSize{0, 0};
  static int seenCols = 0, seenRows = 0;
  if (seenSize.x != size.x || seenSize.y != size.y || seenCols != v.b.cols || seenRows != v.b.rows) seenSize = size, seenCols = v.b.cols, seenRows = v.b.rows, v.fitAsk = true;
  if (v.open != v.openSeen) v.openSeen = v.open, v.show = v.open, v.fitAsk = true;
  if (v.fitAsk) {
    kCardH = kCardH0, kCellH = kCardH0 + kRowGap;
    bool done = false;
    // An opened card stands side by side from its full width on (and goes back to it 16 px later), else on a whole line.
    // Wrapped, a cable runs down beside the cards: it needs its own 8 px to both edges.
    const float usable = size.x - 2 * kCableSide;
    float lineW = size.x - 24;
    v.openNarrow = !v.open.empty() && usable < kOpenW + (v.openNarrow ? 16.0f : 0.0f);
    v.openH = v.open.empty() ? 0 : v.openNarrow ? openStackedH(a, v, usable) : kOpenH;
    braidplace::Wrap w;
    w.rows = std::max(1, v.b.rows);
    if (const int oi = v.b.find(v.open); oi >= 0) w.openCol = v.b.devs[static_cast<size_t>(oi)].col;
    auto plan = [&](float z, int bands) {
      v.per = std::max(1, static_cast<int>((lineW / z + 28.0f) / kCellW));
      v.span = v.open.empty() ? 1 : v.openNarrow ? v.per : std::min(v.per, static_cast<int>(std::ceil((kOpenW / z + 28.0f) / kCellW)));
      v.per = std::min(v.per, std::max(1, v.b.cols + v.span - 1));
      w.per = v.per, w.span = v.span;
      return w.lineOf(w.placeOf(std::max(0, v.b.cols - 1))) + 1 == bands;
    };
    const int rows = std::max(1, v.b.rows);
    float used = 0, under = 0;  // `under`: room for a cable that goes back below the cards
    for (const br::Cable& c : v.b.cables)
      if (c.from >= 0 && c.to >= 0 && c.kind == md::JKind::Audio) {
        const br::Dev &f = v.b.devs[static_cast<size_t>(c.from)], &t = v.b.devs[static_cast<size_t>(c.to)];
        if (t.col <= f.col && t.row <= f.row) under = 18;
      }
    for (int bands = 1; bands <= 40 && !done; ++bands) {
      lineW = bands > 1 ? usable : size.x - 24;
      for (float z = 1.0f; z >= 0.79f && !done; z -= 0.05f) {
        if (!plan(z, bands)) continue;
        const float openH = v.open.empty() ? 0 : std::max(0.0f, v.openH / z - kCardH0);
        used = static_cast<float>(bands * rows) * kCellH + static_cast<float>(bands - 1) * kBandGap - kRowGap + openH + under;
        const float room = size.y / z - 28 - 12;
        if (used > room && z > 0.81f) continue;
        v.zoom = z, done = true;
        v.tall = gl::clampSafe(std::floor(((room - used) / static_cast<float>(bands * rows) + kCardH0) / kCardH0 * 10.0f) / 10.0f, 1.0f, v.open.empty() ? 1.6f : 1.2f);
        used += static_cast<float>(bands * rows) * (std::round(kCardH0 * v.tall) - kCardH0);
      }
    }
    const bool oneLine = w.lineOf(w.placeOf(std::max(0, v.b.cols - 1))) == 0;  // then Out, a small card, is the right end
    const float usedW = (static_cast<float>(v.per) * kCellW - 28 - (oneLine ? kCardW - kSmallW : 0.0f)) * v.zoom;
    const float topPad = 28;
    v.openW = v.openNarrow ? usable : std::max(kOpenW, std::floor((static_cast<float>(v.span) * kCellW - 28.0f) * v.zoom));
    v.pan = ImVec2(v.openNarrow ? kCableSide : std::max(12.0f, std::round((size.x - usedW) * 0.5f)), std::max(topPad, std::round((size.y - used * v.zoom + topPad) * 0.5f)));
    v.fitAsk = false;
  }
  kCardH = std::round(kCardH0 * v.tall), kCellH = kCardH + kRowGap;
  const float z = v.zoom;
  Geo g;
  g.z = z;
  g.w.z = z, g.w.cellW = kCellW, g.w.cardW = kCardW, g.w.cellH = kCellH, g.w.cardH = kCardH, g.w.lineGap = kBandGap;
  g.w.per = std::max(1, v.per), g.w.rows = std::max(1, v.b.rows);
  if (const int oi = v.b.find(v.open); oi >= 0)
    g.w.openCol = v.b.devs[static_cast<size_t>(oi)].col, g.w.openRow = v.b.devs[static_cast<size_t>(oi)].row, g.w.span = v.span, g.w.openH = v.openH;
  auto place = [&] { g.w.ox = std::round(c0.x + v.pan.x), g.w.oy = std::round(c0.y + v.pan.y); };
  place();
  if (!v.follow.empty()) {  // (with the next card's edge, so Tab goes on to that card)
    if (const int fi = v.b.find(v.follow); fi >= 0) {
      const ImRect r = cardRect(v, g, v.b.devs[static_cast<size_t>(fi)]);
      auto into = [](float r0, float r1, float v0, float v1) {
        const float air = std::clamp(((v1 - v0) - (r1 - r0)) * 0.5f, 0.0f, 48.0f);
        return r0 - air < v0 ? v0 - (r0 - air) : r1 + air > v1 ? v1 - (r1 + air) : 0.0f;
      };
      v.pan.x += into(r.Min.x, r.Max.x, c0.x, c1.x);
      v.pan.y += into(r.Min.y, r.Max.y, c0.y, c1.y);
      place();
    }
    v.follow.clear();
  }
  // The keyboard focus came to a control of the open card, which can be taller than the board: that control into view.
  if (const ImGuiID focused = a11ykeys::controlFocus() ? a11ykeys::focusedItem() : 0; focused != v.keyFocus) {
    ImVec2 mn, mx;
    ImGuiID in = 0;
    if (!focused || v.cardOf.count(focused)) v.keyFocus = focused;
    else if (a11ykeys::focusedRect(&mn, &mx, &in)) {
      v.keyFocus = focused;
      if (in == ImGui::GetCurrentWindow()->ID) {
        if (mx.y > c1.y - 8) v.pan.y -= mx.y - (c1.y - 8);
        else if (mn.y < c0.y + 8) v.pan.y += c0.y + 8 - mn.y;
        place();
      }
    }
  }
  // A card just opened or moved comes into view; near the edge a dragged card scrolls the board.
  if (!v.show.empty()) {
    if (const int si = v.b.find(v.show); si >= 0) {
      const ImRect sr = cardRect(v, g, v.b.devs[static_cast<size_t>(si)]);
      const float air = sr.GetHeight() + 28 + 12 > size.y ? 8.0f : 28.0f;  // no room for the line above it: the card at the top edge
      if (sr.Max.y > c1.y - 12) v.pan.y -= sr.Max.y - (c1.y - 12);
      if (const float top = sr.Min.y - std::max(0.0f, sr.Max.y - (c1.y - 12)); top < c0.y + air) v.pan.y += c0.y + air - top;
      v.show.clear();
      place();
    }
  }
  if (v.dragging) {
    const float last = g.w.lineBottom(g.w.lineOf(g.w.placeOf(std::max(0, v.b.cols - 1)))), by = 400.0f * io.DeltaTime;
    if (io.MousePos.y > c1.y - 24 && last > c1.y - 12) v.pan.y -= std::min(by, last - (c1.y - 12));
    if (io.MousePos.y < c0.y + 24 && g.w.oy < c0.y + 28) v.pan.y += std::min(by, c0.y + 28 - g.w.oy);
    place();
  }
  v.wrap = g.w;
  // Pan with the middle button or Space-less drag on empty board; wheel zooms with Ctrl, scrolls otherwise.
  if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) v.pan = ImVec2(v.pan.x + io.MouseDelta.x, v.pan.y + io.MouseDelta.y);
  if (hovered && io.MouseWheel != 0 && !ImGui::IsAnyItemHovered()) {
    if (io.KeyCtrl || io.KeySuper) {
      const float nz = std::clamp(v.zoom * (io.MouseWheel > 0 ? 1.1f : 1.0f / 1.1f), 0.5f, 1.6f);
      const ImVec2 m = io.MousePos;
      v.pan.x = m.x - c0.x - (m.x - c0.x - v.pan.x) * nz / v.zoom;
      v.pan.y = m.y - c0.y - (m.y - c0.y - v.pan.y) * nz / v.zoom;
      v.zoom = nz;
    } else {
      v.pan.y += io.MouseWheel * 40.0f;
    }
  }
  if (hovered && io.MouseWheelH != 0) v.pan.x += io.MouseWheelH * 40.0f;
  // Zones: captions and the seam.
  std::vector<ImRect> rects(v.b.devs.size());
  for (size_t i = 0; i < v.b.devs.size(); ++i) rects[i] = cardRect(v, g, v.b.devs[i]);
  const Song& s = a.doc.song();
  const Channel* ch = s.channel(v.ch);
  const float capY = g.w.oy - 20;
  const float capFs = theme::kFontLabel;
  if (ch) dl->AddText(a.fontRegular, capFs, ImVec2(g.w.ox, capY), k.zoneText, i18n::tr("Channel"));
  if (v.tr != kNoId && v.b.seamCol > 0 && ch) {
    const int seam = g.w.placeOf(v.b.seamCol), band = g.w.lineOf(seam), col = seam % g.w.per;
    const float top = g.w.lineTop(band);
    const float sx = std::round(g.w.ox + (static_cast<float>(col) * kCellW - (kCellW - kCardW) * 0.5f) * z);
    const float end = g.w.lineTop(band) + (static_cast<float>(g.w.rows) * kCellH - kRowGap) * z + 6;
    if (col > 0) for (float y = top - 18; y < end; y += 7) dl->AddLine(ImVec2(sx, y), ImVec2(sx, std::min(y + 3, end)), k.seam);
    const int ti = s.mixerIndex(v.tr);
    const std::string cap = std::string(i18n::tr("Mixer track")) + "  \xC2\xB7  " + (ti == 0 ? std::string(i18n::tr("Master")) : mixerTrackName(s, static_cast<size_t>(ti)));
    dl->AddText(a.fontRegular, capFs, ImVec2(g.w.ox + static_cast<float>(col) * kCellW * z, top - 20), k.zoneText, cap.c_str());
  }
  if (!v.b.alsoFedBy.empty()) {
    std::string fed = i18n::tr("ALSO FED BY:");
    for (ObjectId id : v.b.alsoFedBy)
      if (const Channel* c = s.channel(id)) fed += " " + c->name;
    const float fw = a.fontMono->CalcTextSizeA(capFs, 1e9f, 0, fed.c_str()).x;
    dl->AddText(a.fontMono, capFs, ImVec2(c1.x - 14 - fw, capY), k.zoneText, fed.c_str());
  }
  // What the pointer is over.
  const ImVec2 m = io.MousePos;
  int hoverCard = -1;
  for (size_t i = 0; i < rects.size(); ++i)
    if (rects[i].Contains(m)) hoverCard = static_cast<int>(i);
  if (!hovered) hoverCard = -1;
  const int si = v.b.find(v.sel);
  // Cables (under the cards). Audio always; modulation and sidechain when shown or picked.
  const float gap = (kCellW - kCardW) * z;
  float boardBottom = c0.y;
  for (const ImRect& r : rects) boardBottom = std::max(boardBottom, r.Max.y);
  int hoverCable = -1;
  float hoverDist = 6.0f;
  std::vector<std::pair<int, std::vector<ImVec2>>> drawn;
  for (size_t ci = 0; ci < v.b.cables.size(); ++ci) {
    const br::Cable& c = v.b.cables[ci];
    if (c.from < 0 || c.to < 0) continue;
    const bool mine = si >= 0 && (c.from == si || c.to == si);
    const bool mod = c.kind == md::JKind::Param, side = c.kind == md::JKind::Audio && c.toPort == 1;
    if (mod && !v.showMod && !mine) continue;
    if (side && !v.showSc && !mine) continue;
    const ImRect& a0 = rects[static_cast<size_t>(c.from)];
    const ImRect& b0 = rects[static_cast<size_t>(c.to)];
    const ImVec2 p = outPort(a0, c.fromPort, v.outs[static_cast<size_t>(c.from)], z);
    const ImVec2 q = mod ? ImVec2(b0.Min.x + 14 * z, b0.Min.y) : inPort(b0, c.toPort, z);
    ImVec2 pts[6];
    int n = 0;
    if (mod) {  // modulation drops onto the card's top
      const float my = std::round(std::min(p.y, q.y - 10 * z));
      pts[0] = p, pts[1] = ImVec2(p.x + gap * 0.35f, p.y), pts[2] = ImVec2(p.x + gap * 0.35f, my), pts[3] = ImVec2(q.x, my), pts[4] = q;
      n = 5;
    } else {
      n = route(p, q, gap * 0.9f, q.x < p.x && q.y > p.y + kCardH * z ? std::round(b0.Min.y - (v.b.devs[static_cast<size_t>(c.to)].row > 0 ? kRowGap * 0.5f : 32.0f) * z) : boardBottom + 14 * z, pts);
      // A forward cable that would run through cards (a dry lane or a parallel path skipping
      // devices) goes round under them instead of hiding behind them.
      if (n == 4) {
        float lane = -1;
        for (size_t j = 0; j < rects.size(); ++j) {
          if (static_cast<int>(j) == c.from || static_cast<int>(j) == c.to) continue;
          const ImRect& o = rects[j];
          const bool acrossP = o.Min.y <= p.y && o.Max.y >= p.y && o.Max.x > pts[0].x && o.Min.x < pts[1].x;
          const bool acrossQ = o.Min.y <= q.y && o.Max.y >= q.y && o.Max.x > pts[2].x && o.Min.x < pts[3].x;
          if (acrossP || acrossQ) lane = std::max(lane, o.Max.y);
        }
        if (lane > 0) {
          const float x1 = std::round(p.x + gap * 0.5f), x2 = std::round(q.x - gap * 0.5f), y = std::round(lane + 10 * z);
          pts[0] = p, pts[1] = ImVec2(x1, p.y), pts[2] = ImVec2(x1, y), pts[3] = ImVec2(x2, y), pts[4] = ImVec2(x2, q.y), pts[5] = q;
          n = 6;
        }
      }
    }
    const float dist = hovered && hoverCard < 0 ? distToPolyline(m, pts, n) : 1e9f;
    if (dist < hoverDist) hoverDist = dist, hoverCable = static_cast<int>(ci);
    drawn.push_back({static_cast<int>(ci), std::vector<ImVec2>(pts, pts + n)});
  }
  for (const auto& [ci, pts] : drawn) {
    const br::Cable& c = v.b.cables[static_cast<size_t>(ci)];
    const bool mine = si >= 0 && (c.from == si || c.to == si);
    const bool mod = c.kind == md::JKind::Param, side = c.kind == md::JKind::Audio && c.toPort == 1;
    ImU32 col = mod ? k.mod : side ? k.side : c.kind == md::JKind::Notes ? theme::mix(k.cable, theme::litRole(theme::role::kPlay), 0.35f) : k.cable;
    if (mine && !mod && !side) col = k.cableLit;
    if (si >= 0 && !mine) col = theme::withAlpha(col, 0.6f);
    const bool hot = ci == hoverCable;
    polyline(dl, pts.data(), static_cast<int>(pts.size()), hot ? theme::mix(col, pal().text, 0.4f) : col, (hot ? 2.2f : mine ? 1.8f : 1.3f) * std::max(0.8f, z),
             mod || side || c.feedback);
    if (!mod) for (const ImVec2& e : {pts.front(), pts.back()}) dl->AddCircleFilled(e, 2.5f, col);
  }
  // Sidechain sources (other tracks): a quiet pill under the first card that reads it.
  if (!v.b.sidechainFrom.empty()) {
    int at = -1;
    for (const br::Cable& c : v.b.cables)
      if (c.kind == md::JKind::Audio && c.toPort == 1 && at < 0) at = c.to;
    if (at < 0)
      for (size_t i = 0; i < v.b.devs.size() && at < 0; ++i)
        if (v.b.devs[i].track && v.b.devs[i].kind == br::DevKind::Effect) at = static_cast<int>(i);
    if (at >= 0) {
      std::string t = std::string("\xE2\x86\x91 ") + i18n::tr("Sidechain:");
      for (const std::string& n : v.b.sidechainFrom) t += " " + n;
      const ImRect& r = rects[static_cast<size_t>(at)];
      const float fs = theme::kFontLabel, tw = a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, t.c_str()).x;
      const ImVec2 q0(std::round((r.Min.x + r.Max.x - tw) * 0.5f - 8), r.Max.y + 7 * z), q1(q0.x + tw + 16, q0.y + 18);
      dl->AddRectFilled(q0, q1, theme::withAlpha(k.board, 1.0f), 9);
      dl->AddRect(q0, q1, theme::withAlpha(k.side, 0.6f), 9);
      dl->AddText(a.fontRegular, fs, ImVec2(q0.x + 8, theme::textTop(a.fontRegular, fs, q0.y, 18)), k.dim, t.c_str());
    }
  }
  // Cards: an invisible button each (labelled by the device's name for tests and screen readers).
  v.drawnEditors = 0;
  v.cardOf.clear();
  if (!a11ykeys::controlFocus() || v.b.find(v.refocus) < 0) v.refocus.clear();
  std::string dropped;
  braidplace::Place droppedAt;
  if (!v.drag.empty() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) v.drag.clear(), v.dragging = false, v.dragLine = -1;  // Esc: it stays where it was
  for (size_t i = 0; i < v.b.devs.size(); ++i) {
    const br::Dev& d = v.b.devs[i];
    const ImRect& r = rects[i];
    if (r.Max.x < c0.x || r.Min.x > c1.x || r.Max.y < c0.y || r.Min.y > c1.y) continue;  // only cards in view are drawn
    const bool dim = false && si >= 0 && static_cast<int>(i) != si && [&] {
      for (const br::Cable& c : v.b.cables)
        if ((c.from == si && c.to == static_cast<int>(i)) || (c.to == si && c.from == static_cast<int>(i))) return false;
      return true;
    }();
    // Output ports: drag from one to wire (shown on hover or select only: calm at rest). Their
    // buttons go first, so the card under them does not take the pointer.
    const bool showPorts = (hovered && ImRect(r.Min, ImVec2(r.Max.x + 8, r.Max.y)).Contains(m)) || (v.sel == d.key && !a11ykeys::controlFocus()) || !v.wireFrom.empty();
    if (d.kind != br::DevKind::Out && showPorts) {
      const int n = v.outs[i];
      const float hit = std::max(12.0f, 14.0f * z);
      for (int pIdx = 0; pIdx < n; ++pIdx) {
        const ImVec2 pp = outPort(r, pIdx, n, z);
        ImGui::PushID(d.key.c_str());
        ImGui::PushID(pIdx);
        ImGui::SetCursorScreenPos(ImVec2(pp.x - hit * 0.5f, pp.y - hit * 0.5f));
        ImGui::InvisibleButton("##brdout", ImVec2(hit, hit));
        if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Drag onto another card to wire it (low on its left edge: its sidechain)"));
        if (ImGui::IsItemActivated()) v.wireFrom = d.key, v.wirePort = pIdx, v.wireMod = d.kind == br::DevKind::Modulator;
        ImGui::PopID();
        ImGui::PopID();
      }
    }
    ImGui::PushID(d.key.c_str());
    ImGui::SetCursorScreenPos(r.Min);
    a11ykeys::part(static_cast<int>(i) + 1, true);
    const bool pressed = ImGui::InvisibleButton((nameOf(d) + "###brdcard").c_str(), ImVec2(r.GetWidth(), isOpen(v, d) ? kHead * z : r.GetHeight()));
    v.cardOf[ImGui::GetItemID()] = d.key;
    if (!v.refocus.empty() && v.refocus == d.key && v.rev != ~0ull) {
      a11ykeys::focusRemote(ImGui::GetItemID(), ImGui::GetCurrentWindow()->ID, ImGui::GetCurrentWindow()->RootWindow->ID, ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
      v.refocus.clear();
    }
    // Space or Enter on the focused card opens and closes it (keys() has its Space for a card picked with the mouse)
    if (pressed && a11ykeys::controlFocus() && d.kind != br::DevKind::Notes && d.kind != br::DevKind::Out) v.open = isOpen(v, d) ? "" : d.key;
    const bool cardHov = ImGui::IsItemHovered();
    if (ImGui::IsItemActivated()) {
      v.sel = d.key;
      if (!a11ykeys::controlFocus()) v.drag = d.key, v.dragAt = io.MousePos, v.dragging = false;  // (a press by key drags nothing)
    }
    if (ImGui::IsItemActive() && v.drag == d.key && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 6.0f)) v.dragging = true;
    if (ImGui::IsItemDeactivated() && v.drag == d.key) {
      if (v.dragging) {
        dropped = d.key;
        droppedAt = landing(v, g, d, io.MousePos);
      }
      v.drag.clear(), v.dragging = false, v.dragLine = -1;
    }
    if (cardHov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && d.kind != br::DevKind::Notes && d.kind != br::DevKind::Out) v.open = isOpen(v, d) ? "" : d.key;
    ImGui::PopID();
    if (cardHov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      v.sel = d.key;
      v.menuKey = d.key;
      ImGui::OpenPopup("##brdcard");
    }
    drawCard(a, v, k, dl, d, r, z, dim, cardHov);
    if (isOpen(v, d)) {
      ImGui::PushID(d.key.c_str());
      openBody(a, v, d, r, z);
      ImGui::PopID();
    }
    a11ykeys::part(0);
    // Output ports (drawn over the card; their buttons came first so they take the pointer).
    if (d.kind != br::DevKind::Out && showPorts) {
      const int n = v.outs[i];
      for (int pIdx = 0; pIdx < n; ++pIdx) {
        const ImVec2 pp = outPort(r, pIdx, n, z);
        const bool modPort = d.kind == br::DevKind::Modulator;
        dl->AddCircleFilled(pp, 4.5f * z, modPort ? k.mod : k.cableLit);
        dl->AddCircle(pp, 4.5f * z, k.board, 0, 1.5f);
      }
    }
  }
  // The wire being dragged.
  if (!v.wireFrom.empty()) {
    const int fi = v.b.find(v.wireFrom);
    if (fi >= 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      const ImVec2 p = outPort(rects[static_cast<size_t>(fi)], v.wirePort, v.outs[static_cast<size_t>(fi)], z);
      ImVec2 pts[6];
      const int n = route(p, m, gap, std::max(p.y, m.y) + 20, pts);
      polyline(dl, pts, n, v.wireMod ? k.mod : k.cableLit, 1.8f, v.wireMod);
      if (hoverCard >= 0) dl->AddRect(rects[static_cast<size_t>(hoverCard)].Min, rects[static_cast<size_t>(hoverCard)].Max, k.cableLit, k.radius * z, 0, 2.0f);
    } else {
      if (fi >= 0 && hoverCard >= 0 && hoverCard != fi) {
        const br::Dev& to = v.b.devs[static_cast<size_t>(hoverCard)];
        if (v.wireMod) {
          v.paramFrom = v.wireFrom, v.paramFromPort = v.wirePort, v.paramTo = to.key, v.paramOpen = true;
        } else {
          const ImRect& r = rects[static_cast<size_t>(hoverCard)];
          const int port = m.y > r.Max.y - (r.GetHeight() * 0.3f) && m.x < r.Min.x + r.GetWidth() * 0.4f ? 1 : 0;  // low left: the sidechain
          doConnect(a, v, v.wireFrom, v.wirePort, to.key, port, md::JKind::Audio);
        }
      }
      v.wireFrom.clear();
    }
  }
  // A card being moved: its outline at the cell it would land in. Across the seam it says what the
  // drop does: the device moves to that zone, or (dim) why it can't and the card goes back.
  if (v.dragging) {
    const int di = v.b.find(v.drag);
    if (di >= 0) {
      const br::Dev& d = v.b.devs[static_cast<size_t>(di)];
      const braidplace::Place l = landing(v, g, d, io.MousePos);
      v.dragLine = l.turn ? l.line : g.w.lineOf(l.place);
      const int at = l.turn ? l.line * g.w.per + g.w.per - 1 : l.place;
      ImVec2 p(g.w.x(at), g.w.y(at, l.row)), q(p.x + cardW(d, z), p.y + kCardH * z);
      for (size_t j = 0; j < v.b.devs.size(); ++j)  // on another card: that card's own outline
        if (static_cast<int>(j) != di && v.b.devs[j].col == l.col && v.b.devs[j].row == l.row && !l.turn) p = rects[j].Min, q = rects[j].Max;
      std::string say;
      bool can = true;
      if (br::crossesSeam(v.b, d.key, l.col)) {
        if (v.seamKey != d.key + (d.track ? "<" : ">")) {  // asked once per drag and side
          v.seamKey = d.key + (d.track ? "<" : ">");
          v.seamWhy = br::seamRefusal(s, v.b, d.key);
        }
        can = v.seamWhy.empty();
        say = can ? i18n::tr(d.track ? "Move to the channel" : "Move to the mixer track") : i18n::tr(v.seamWhy.c_str());
      } else if (br::placeTaken(v.b, d.key, l.col, l.row)) {  // K-631: never one card on another: it takes that place, or goes back
        const int to = orderSlot(v.b, d, l.col, l.row);
        can = to >= 0;
        say = can ? orderText(v.b, d, to) : i18n::tr(br::kWhyPlaceTaken);
      }
      v.dragSay = say, v.dragCan = can;
      const ImU32 mark = can ? k.cableLit : k.faint;
      if (l.turn) dl->AddLine(ImVec2(q.x + 6, p.y), ImVec2(q.x + 6, q.y), mark, 2.0f);  // the next line's first place, where the pointer is
      else dl->AddRect(p, q, mark, k.radius * z, 0, 1.5f);
      if (!say.empty()) {
        const float fs = theme::kFontLabel, wrap = std::max(q.x - p.x, 220.0f * z);
        const ImVec2 at(p.x, q.y + 4 * z), ts = a.fontRegular->CalcTextSizeA(fs, 1e9f, wrap, say.c_str());
        dl->AddRectFilled(ImVec2(at.x - 4, at.y - 1), ImVec2(at.x + ts.x + 4, at.y + ts.y + 2), k.board, 3);  // no cable through the words
        dl->AddText(a.fontRegular, fs, at, can ? k.text : k.dim, say.c_str(), nullptr, wrap);
      }
    }
  } else {
    v.seamKey.clear();
  }
  if (const int di = v.b.find(dropped); di >= 0) {
    const br::Dev d = v.b.devs[static_cast<size_t>(di)];
    moveTo(a, v, d, droppedAt);
  }
  // Empty board: click clears the pick, double click adds, right click on a cable opens its menu.
  if (hovered && hoverCard < 0 && !ImGui::IsAnyItemHovered()) {
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hoverCable < 0) v.sel.clear();
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      openAdd(v, v.sel, hoverCable, false);
    }
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && hoverCable >= 0) {
      v.menuCable = hoverCable;
      ImGui::OpenPopup("##brdcable");
    }
    if (hoverCable >= 0) a.setHint(i18n::tr("A cable: right-click to insert a device on it or remove it; drop a plugin on it to insert it there"));
    else if (v.b.devs.size() <= 3) a.setHint(i18n::tr("Double-click the board to add a device"));
  }
  // A plugin dropped from the browser: onto a cable it goes there, elsewhere after the pick (or at the end).
  ImGui::SetCursorScreenPos(c0);
  ImGui::Dummy(size);
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_PLUGIN")) {
      const std::string type(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize));
      v.addAfter = hoverCard >= 0 ? v.b.devs[static_cast<size_t>(hoverCard)].key : v.sel;
      v.addCable = hoverCard >= 0 ? -1 : hoverCable;
      v.addLayer = false;
      doAdd(a, v, type);
    }
    ImGui::EndDragDropTarget();
  }
  cardMenu(a, v);
  cableMenu(a, v);
  keys(a, v, hovered);
  ImGui::EndChild();
}

}  // namespace

// ------------------------------------------------------------------ public
bool enabled(App& a) { return a.settings.getBool(settingKey()); }
void setEnabled(App& a, bool on) {
  a.settings.set(settingKey(), on);
  view().fitAsk = true;
}

float switchWidth() { return 2 * 52 + 4; }
float drawSwitch(App& a, ImDrawList*, ImVec2 p, float h) {
  static const char* const kNames[] = {C_("braid view", "Row"), i18n::N_("Braid")};
  static const char* const kHints[] = {i18n::N_("Row view: the devices side by side, as the mixer track holds them"),
                                       i18n::N_("Braid view: the same chain as a board of cards and cables")};
  int at = enabled(a) ? 1 : 0;
  ImGui::SetCursorScreenPos(p);
  ImGui::PushFont(a.fontRegular, theme::kFontCaption);
  if (ui::Segmented("##brdsw", kNames, 2, &at, 52, h, kHints)) setEnabled(a, at == 1);
  for (int i = 0; i < 2; ++i) imhook::noteDevLabel(i18n::tr(kNames[i]), ImVec2(p.x + 2 + 52.0f * static_cast<float>(i), p.y + 2), ImVec2(p.x + 54 + 52.0f * static_cast<float>(i), p.y + h - 2));
  ImGui::PopFont();
  return switchWidth();
}

void draw(App& a, ObjectId channel, ObjectId track) {
  View& v = view();
  refresh(a, v, channel, track);
  readRest(a, v);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
  const float w = std::max(200.0f, std::floor(av.x)), h = std::max(160.0f, std::floor(av.y));
  toolbar(a, v, dl, p0, w);
  const bool col = v.panel && w >= 640;
  const float boardW = col ? w - kColW : w;
  const ImVec2 bp(p0.x, p0.y + kBarH);
  const float bodyH = h - kBarH - kStatusH;
  board(a, v, bp, ImVec2(boardW, bodyH));
  if (col) {
    rightColumn(a, v, ImVec2(p0.x + boardW, bp.y), bodyH);
  }
  // Status line.
  const auto& P = pal();
  const float sy = p0.y + h - kStatusH;
  if (trackerLook()) {
    trackerview::bevelBox(dl, ImVec2(p0.x, sy), ImVec2(p0.x + w, sy + kStatusH));
  } else {
    dl->AddRectFilled(ImVec2(p0.x, sy), ImVec2(p0.x + w, sy + kStatusH), theme::mix(P.surface800, P.surface900, 0.45f));
    dl->AddLine(ImVec2(p0.x, sy), ImVec2(p0.x + w, sy), P.line);
  }
  const float fs = theme::kFontLabel;
  const int si = v.b.find(v.sel);
  std::string left = i18n::tr("Double-click the board to add a device. Drag from the right edge of a card to wire it.");
  if (!v.b.alsoFedBy.empty()) {
    left = i18n::tr("This mixer track also gets:");
    for (ObjectId id : v.b.alsoFedBy) if (const Channel* c = a.doc.song().channel(id)) left += " " + c->name;
  } else if (si >= 0) {
    const br::Dev& sd = v.b.devs[static_cast<size_t>(si)];
    left = nameOf(sd);
    if (sd.kind != br::DevKind::Notes && sd.kind != br::DevKind::Out)  // (the two ends have nothing to open or remove)
      left += std::string(":  ") + i18n::tr(v.open.empty() ? "Space opens it, B turns it off, Del removes it" : "Space closes it");
  }
  float sx = p0.x + w - 8;
  const float fw = labelW(a, "Fit", 20);
  sx -= fw;
  if (barButton(a, dl, "Fit##brd", i18n::N_("Fit"), ImVec2(sx, sy + 4), fw, 22, Btn::Action, i18n::N_("Show the whole board (F)"))) v.fitAsk = true;
  char buf[64];
  std::snprintf(buf, sizeof buf, "%d %%", static_cast<int>(std::lround(v.zoom * 100)));
  auto rtext = [&](const char* t) {
    sx -= a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, t).x + 10;
    dl->AddText(a.fontRegular, fs, ImVec2(std::round(sx), theme::textTop(a.fontRegular, fs, sy, kStatusH)), P.textDim, t);
  };
  rtext(buf);
  if (v.latency > 0) {
    std::snprintf(buf, sizeof buf, "%s %.1f ms", i18n::tr("Delay"), static_cast<double>(v.latency) * 1000.0 / 44100.0);
    sx -= 8;
    rtext(buf);
  }
  if (a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, left.c_str()).x <= sx - p0.x - 24)
    dl->AddText(a.fontRegular, fs, ImVec2(p0.x + 10, theme::textTop(a.fontRegular, fs, sy, kStatusH)), P.textDim, left.c_str());
  picker(a, v);
  paramPicker(a, v);
  if (v.saveOpen) {
    ImGui::OpenPopup("##brdsave");
    v.saveOpen = false;
  }
  if (ImGui::BeginPopup("##brdsave")) {
    ImGui::TextUnformatted(i18n::tr("Save this chain as a Braid preset"));
    ImGui::SetNextItemWidth(220);
    const bool enter = ImGui::InputText("##brdname", v.presetName, sizeof v.presetName, ImGuiInputTextFlags_EnterReturnsTrue);
    if (enter || ui::PrimaryButton("Save", 80)) {
      savePreset(a, v.presetName);
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  ImGui::SetCursorScreenPos(p0);  // the view takes exactly the room it was given (no scroll bars)
  ImGui::Dummy(ImVec2(w, h));
}

void editGraph(App& a, ObjectId track, int slot) {
  setEnabled(a, true);
  View& v = view();
  const Song& s = a.doc.song();
  ObjectId ch = kNoId;
  for (ObjectId u : br::trackUsers(s, track)) {
    ch = u;
    if (u == a.selChannel) break;
  }
  v.ch = ch, v.tr = track;
  v.rev = ~0ull;
  refresh(a, v, ch, track);
  for (const br::Dev& d : v.b.devs)
    if (slot >= 0 ? (d.track && d.slot == slot) : (!d.track && d.island())) {  // slot < 0: the channel's Junction
      v.sel = d.key;
      break;
    }
  if (ch != kNoId) a.selChannel = ch;
  a.selMixer = track;
  v.fitAsk = true;
}

bool frontPanelMenuItem(App& a, const ParamId& pid) {
  const Song& s = a.doc.song();
  std::string key;
  int param = -1;
  ObjectId ch = kNoId, tr = kNoId;
  if (const Channel* c = s.channel(pid.owner)) {
    if (pid.index < kChannelPluginBase || pid.index >= kNoteFxBase) return false;
    key = "ch", param = static_cast<int>(pid.index - kChannelPluginBase), ch = c->id;
    tr = c->mixerTrack != kNoId ? c->mixerTrack : s.masterId();
  } else if (s.mixerTrack(pid.owner)) {
    if (pid.index < kSlotBase) return false;
    const uint32_t rel = pid.index - kSlotBase;
    const int slot = static_cast<int>(rel / kSlotStride), k = static_cast<int>(rel % kSlotStride);
    if (k >= static_cast<int>(kSlotEnable) || slot >= kMaxEffectSlots) return false;
    key = "s" + std::to_string(slot), param = k, tr = pid.owner;
    const std::vector<ObjectId> users = br::trackUsers(s, tr);
    ch = std::find(users.begin(), users.end(), a.selChannel) != users.end() ? a.selChannel : users.empty() ? kNoId : users.front();
  } else {
    return false;
  }
  // Already there: offer to take it off.
  const std::vector<br::ShownKnob> ks = br::frontKnobs(s, ch, tr);
  for (size_t i = 0; i < ks.size(); ++i)
    if (ks[i].pid == pid) {
      if (ImGui::MenuItem(i18n::tr("Remove from Front panel"))) {
        const br::Result r = br::removeFrontKnob(a.doc, br::derive(s, ch, tr), static_cast<int>(i));
        says(a, r);
        view().rev = ~0ull;
      }
      return true;
    }
  if (ImGui::MenuItem(i18n::tr("Add to Front panel"), nullptr, false, static_cast<int>(ks.size()) < br::kFrontMax)) {
    const br::Result r = br::addFrontKnob(a.doc, br::derive(s, ch, tr), key, param);
    says(a, r);
    view().rev = ~0ull;
  }
  return true;
}

bool devCommand(App& a, const std::vector<std::string>& args) {
  if (args.empty() || args[0] != "braid") return false;
  View& v = view();
  auto arg = [&](size_t i) { return i < args.size() ? (args[i] == "sel" ? v.sel : args[i]) : std::string(); };  // "sel": the picked card
  const std::string cmd = arg(1);
  auto res = [&](const br::Result& r) {
    std::printf("braid: %s %s%s%s\n", cmd.c_str(), r.ok ? "ok" : "refused", r.why.empty() ? "" : ": ", r.why.c_str());
    afterEdit(v, r);
    std::fflush(stdout);
  };
  const br::Board b = br::derive(a.doc.song(), v.ch, v.tr);
  if (cmd == "mark") {
    std::printf("braid: mark %s\n", arg(2).c_str());
  } else if (cmd == "on" || cmd == "off") {
    setEnabled(a, cmd == "on");
  } else if (cmd == "state") {
    std::printf("braid: state view=%s channel=%u track=%u devices=%zu cables=%zu islands=%d plain=%d sel=%s open=%s zoom=%.2f tall=%.1f front=%zu resting=%d editors=%d fx=%d:%d hist=%zu last=\"%s\" status=\"%s\"\n",
                enabled(a) ? "braid" : "row", static_cast<unsigned>(v.ch), static_cast<unsigned>(v.tr), b.devs.size(), b.cables.size(), b.islands, b.plain,
                v.sel.c_str(), v.open.c_str(), static_cast<double>(v.zoom), static_cast<double>(v.tall), br::frontKnobs(a.doc.song(), v.ch, v.tr).size(), v.resting, v.drawnEditors,
                a.fxEditor.first == v.tr ? 1 : 0, a.fxEditor.second, a.doc.history().position(),
                a.doc.history().position() > 0 ? a.doc.history().labelAt(a.doc.history().position() - 1).c_str() : "", v.status.c_str());
    if (v.dragging) std::printf("braid: drag can=%d \"%s\"\n", v.dragCan ? 1 : 0, v.dragSay.c_str());
    for (const br::Dev& d : b.devs) {
      auto pv = v.previewOf.find(d.key);
      std::printf("braid: dev %s %s col=%d row=%d mode=%d preview=%s\n", d.key.c_str(), d.name.c_str(), d.col, d.row, static_cast<int>(d.mode),
                  pv == v.previewOf.end() ? "-" : pv->second.c_str());
    }
  } else if (cmd == "mains") {  // K-535: mains <key>: the knobs a card shows when open (its main parameters), in order
    for (const br::Dev& d : b.devs) {
      if (d.key != arg(2)) continue;
      const PluginState* st = stateOf(a, b, d);
      const PluginInfo* info = st ? infoOf(st->type) : nullptr;
      std::printf("braid: mains %s", d.key.c_str());
      if (st && info)
        for (int k : mainParams(a, b, d, *st))
          std::printf(" %d=\"%s\"", k, k >= 0 && k < static_cast<int>(info->params.size()) ? info->params[static_cast<size_t>(k)].name.c_str() : "?");
      std::printf("\n");
    }
  } else if (cmd == "select") {
    v.sel = arg(2);
  } else if (cmd == "open") {
    v.sel = v.open = arg(2);
  } else if (cmd == "add") {
    v.addAfter = arg(3), v.addCable = -1, v.addLayer = false;
    v.b = b;
    const PluginInfo* p = infoOf(arg(2));
    res(p && p->kind == PluginKind::Generator ? br::split(a.doc, b, "", br::Split::Layers, arg(2)) : br::addDevice(a.doc, b, arg(2), arg(3)));
  } else if (cmd == "wire") {
    const br::Result r = br::connect(a.doc, b, arg(2), std::atoi(arg(3).c_str()), arg(4), std::atoi(arg(5).c_str()), arg(6) == "param" ? md::JKind::Param : md::JKind::Audio);
    if (!r.ok && r.why == br::kWhyMoveModulator) offerMove(a, arg(2), arg(4), std::atoi(arg(5).c_str()));  // as the pointer's wire does
    res(r);
  } else if (cmd == "split") {
    const std::string how = arg(3);
    if (how == "layer") res(br::split(a.doc, b, "", br::Split::Layers, arg(4)));
    else res(br::split(a.doc, b, arg(2), how == "bands2" ? br::Split::Bands2 : how == "bands3" ? br::Split::Bands3 : br::Split::Copy));
  } else if (cmd == "tidy") {
    br::tidy(a.doc, b);
    v.rev = ~0ull;
  } else if (cmd == "fit") {
    v.fitAsk = true;
  } else if (cmd == "front") {
    res(br::addFrontKnob(a.doc, b, arg(2), std::atoi(arg(3).c_str())));
  } else if (cmd == "snapshot") {
    res(br::storeSnapshot(a.doc, v.ch, v.tr, arg(2)));
  } else if (cmd == "recall") {
    res(br::recallSnapshot(a.doc, v.ch, v.tr, std::atoi(arg(2).c_str())));
  } else if (cmd == "bypass") {
    const int i = b.find(arg(2));
    res(br::setMode(a.doc, b, arg(2), i >= 0 && b.devs[static_cast<size_t>(i)].mode == md::JMode::On ? md::JMode::Bypass : md::JMode::On));
  } else if (cmd == "drop") {  // K-509: a card dropped at a board cell (as the pointer's drag does)
    res(br::dropCard(a.doc, b, arg(2), std::atoi(arg(3).c_str()), std::atoi(arg(4).c_str())));
  } else if (cmd == "seam") {  // the seam's column and the board's zones as drawn
    std::printf("braid: seam col=%d\n", b.seamCol);
    for (const br::Dev& d : b.devs) std::printf("braid: zone %s %s col=%d\n", d.key.c_str(), d.track ? "track" : "channel", d.col);
  } else if (cmd == "remove") {
    res(br::removeDevice(a.doc, b, arg(2)));
  } else if (cmd == "show") {
    if (arg(2) == "mod") v.showMod = arg(3) != "off";
    else v.showSc = arg(3) != "off";
  } else if (cmd == "save") {
    savePreset(a, arg(2));
  } else if (cmd == "load") {
    loadPreset(a, arg(2));
  } else if (cmd == "bars") {  // K-491: the bar buttons as last drawn: lit or not, and their label's contrast
    for (const BarSeen& b : barsSeen())
      std::printf("braid: bar \"%s\" lit=%d contrast=%.2f%s\n", b.label.c_str(), b.lit ? 1 : 0, static_cast<double>(b.contrast), b.glyphs ? "" : " noglyph");
  } else if (cmd == "cardbuttons") {
    std::printf("braid: cardbuttons %zu\n", v.open.empty() ? size_t{0} : v.openButtons.size());
    if (!v.open.empty())
      for (const auto& [hint, seen] : v.openButtons) std::printf("braid: cardbutton \"%s\"%s\n", hint.c_str(), seen ? "" : " cut");
  } else if (cmd == "zoom") {
    v.zoom = std::clamp(static_cast<float>(std::atof(arg(2).c_str())), 0.5f, 1.6f);  // and the board from its top left
    v.pan = ImVec2(0, 0);
    v.tall = 1.0f;  // the resting card height (tests place the pointer by it)
    v.fitAsk = false;
  } else {
    return false;
  }
  std::fflush(stdout);
  return true;
}

}  // namespace gl::braidui
