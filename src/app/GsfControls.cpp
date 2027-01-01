// Gridline - GSF G1 (K-530): see GsfControls.h.
#include "GsfControls.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/GsfCommands.h"
#include "../core/GsfTypes.h"
#include "../core/I18n.h"
#include "App.h"
#include "ButtonFace.h"
#include "GsfLive.h"
#include "OnOffPair.h"
#include "Theme.h"
#include "Windows.h"
#include "LfoUi.h"
#include "Widgets.h"
#include "GsfCanvas.h"

namespace gl::gsf {

namespace {
// The parameter's menu on right-click over the last item (automation, Modulate, MIDI learn, links).
void paramMenu(const Binding& b) {
  if (!b.isParam()) return;
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##gsfparam");
  if (ImGui::BeginPopup("##gsfparam")) {
    knobContextMenu(app(), b.pid());
    ImGui::EndPopup();
  }
}
// K-476: the last item (a segment, a side, a switch) takes a dragged modulation source and shows the rectangle ring of
// its parameter's links along its foot (G6: every param-bound GSF control is a drop target).
void modTarget(const Binding& b) {
  if (!b.isParam()) return;
  lfoui::controlOverlay(app(), b.pid(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::IsItemActive());
}
// G6 review (12-18): one parameter, one drop target and one outline round the whole control (a segmented choice, an
// [Off | On] pair), so the control keeps its shape while a source is dragged. A hover-free item over the control:
// it takes no hover or click from the segments under it, only the drop.
void modTargetRect(const Binding& b, ImVec2 p0, ImVec2 p1) {
  if (!b.isParam()) return;
  const ImGuiID id = ImGui::GetID("##moddrop");
  if (!ImGui::ItemAdd(ImRect(p0, p1), id, nullptr, ImGuiItemFlags_NoNav)) return;
  a11ytree::nodeFor(id, a11y::Role::Group, {});  // (where a modulation source is dropped: no control of its own)
  lfoui::controlOverlay(app(), b.pid(), p0, p1, false);
}
std::string optionKey(const char* id, int k) { return std::string(id) + "[#option:" + std::to_string(k) + "]"; }
// The rectangle's item for a cursor-placed control: the cursor moves past it as an item of its size.
void advance(const Rect& r) {
  if (!r.advance) return;
  ImGui::SetCursorScreenPos(r.p0);
  ImGui::Dummy(ImVec2(r.w(), r.h()));
}
// G7: the frame's bound controls (boundControls()).
std::vector<BoundControl> gBound;
int gBoundFrame = -1;
void remember(const char* id, const Binding& b, const char* kind) {
  const std::string scope = live::current();
  if (scope.empty()) return;  // naming off: no path to answer by
  const int f = ImGui::GetFrameCount();
  if (f != gBoundFrame) gBound.clear(), gBoundFrame = f;
  std::string path = scope + "/" + id;
  for (const BoundControl& c : gBound)
    if (c.path == path) return;
  gBound.push_back({std::move(path), b, kind});
}
const char* choiceLabel(const ParamDesc& d, int i) {
  if (i >= 0 && i < static_cast<int>(d.choices.size())) return d.choices[static_cast<size_t>(i)].c_str();
  if (d.kind == ParamKind::Toggle) return i ? "On" : "Off";
  return "";
}
}  // namespace

const std::vector<BoundControl>& boundControls() {
  static const std::vector<BoundControl> kNone;
  if (!ImGui::GetCurrentContext() || gBoundFrame != ImGui::GetFrameCount()) return kNone;
  return gBound;
}

const BoundControl* findBound(const std::string& path) {
  for (const BoundControl& c : boundControls())
    if (c.path == path) return &c;
  return nullptr;
}

// ---- GSF G7: the controls on screen for the assistant bridge ----------------------------------------------------
namespace {
bool under(const std::string& path, const std::string& prefix) {
  if (prefix.empty()) return true;
  return path == prefix || (path.size() > prefix.size() && path.compare(0, prefix.size(), prefix) == 0 && path[prefix.size()] == '/');
}
std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
Json describeControl(const Song& s, const BoundControl& c) {
  Json j = Json::makeObject();
  j.object["path"] = Json::makeString(c.path);
  j.object["kind"] = Json::makeString(c.kind);
  const auto d = c.b.describe(s);
  if (!d) return j;
  j.object["name"] = Json::makeString(d->name);
  j.object["value"] = Json::makeNumber(c.b.get(s).value_or(d->def));
  j.object["text"] = Json::makeString(c.b.text(s));
  j.object["min"] = Json::makeNumber(d->kind == ParamKind::Choice && !d->choices.empty() ? 0.0 : d->min);
  j.object["max"] = Json::makeNumber(d->kind == ParamKind::Choice && !d->choices.empty() ? static_cast<double>(d->choices.size() - 1) : d->max);
  Json pj;
  pj.type = Json::Type::Bool;
  pj.boolean = c.b.isParam();
  j.object["project"] = pj;
  if (std::string(c.kind) == "choice") {
    Json o = Json::makeArray();
    for (int i = 0, n = c.b.count(s); i < n; ++i) o.array.push_back(Json::makeString(choiceLabel(*d, i)));
    j.object["options"] = o;
  }
  return j;
}
}  // namespace

Json mcpUi(App& a, const std::string& action, const Json& args, std::string& err) {
  live::request(600);  // the paths need naming: on for the next ~10 s of frames
  const std::vector<BoundControl>& all = boundControls();
  if (all.empty()) {
    err = "no GSF controls were named in Gridline's last frame (none on screen, or naming was off): naming is on now, call again";
    return Json();
  }
  const Song& s = a.doc.song();
  if (action == "list") {
    const std::string prefix = args.text("path");
    const size_t limit = static_cast<size_t>(std::clamp(args.num("limit", 100), 1.0, 1000.0));
    Json list = Json::makeArray();
    size_t total = 0;
    for (const BoundControl& c : all)
      if (under(c.path, prefix) && total++ < limit) list.array.push_back(describeControl(s, c));
    Json r = Json::makeObject();
    r.object["controls"] = list;
    r.object["total"] = Json::makeNumber(static_cast<double>(total));
    return r;
  }
  if (action != "set") {
    err = "unknown action " + action;
    return Json();
  }
  const std::string path = args.text("path");
  const BoundControl* c = findBound(path);
  if (!c) {
    err = "no control at " + path + " in Gridline's last frame (ui_controls lists them)";
    return Json();
  }
  if (std::string(c->kind) == "lamp") {
    err = path + " is a read-out (a state lamp): set what it shows instead";
    return Json();
  }
  if (const Json* p = args.find("proposing"); p && p->is(Json::Type::Bool) && p->boolean && !c->b.isParam()) {
    err = path + " changes the view, not the project: it is not proposed (ask the user to choose \"Allow changes\")";
    return Json();
  }
  const auto d = c->b.describe(s);
  if (!d) {
    err = path + " has no value now";
    return Json();
  }
  const Json* v = args.find("value");
  const std::string option = args.text("option");
  if (!option.empty()) {
    int pick = -1;
    for (int i = 0, n = c->b.count(s); i < n; ++i)
      if (lower(choiceLabel(*d, i)) == lower(option)) pick = i;
    if (pick < 0) {
      err = "\"" + option + "\" is not an option of " + path + " (ui_controls lists them)";
      return Json();
    }
    c->b.choose(a.doc, pick);
  } else if (v && v->is(Json::Type::Bool)) {
    c->b.set(a.doc, v->boolean ? d->max : d->min);
  } else if (v && v->is(Json::Type::Number)) {
    c->b.set(a.doc, v->number);
  } else {
    err = "give value (a number, or true / false) or option";
    return Json();
  }
  Json r = describeControl(a.doc.song(), *c);
  if (!c->b.isParam()) {
    Json t;
    t.type = Json::Type::Bool;
    t.boolean = true;
    r.object["view"] = t;
  }
  return r;
}

Rect Rect::cursor(ImVec2 size) {
  const ImVec2 p = ImGui::GetCursorScreenPos();
  return {p, ImVec2(p.x + size.x, p.y + size.y), true};
}

ImVec2 choiceSize(const Binding& b, const ChoiceSpec& s) {
  const auto d = b.describe(app().doc.song());
  const int n = b.count(app().doc.song());
  if (!d || n <= 0) return ImVec2(0, 0);
  const float pad = ImGui::GetStyle().FramePadding.x * 2;
  float total = 0;
  for (int i = 0; i < n; ++i) total += (s.segW > 0 ? s.segW : ImGui::CalcTextSize(i18n::tr(choiceLabel(*d, i))).x + pad) + (i ? 2.0f : 0.0f);
  return ImVec2(total, ImGui::GetFrameHeight());
}

Result choice(const char* id, const Binding& b, Rect r, const ChoiceSpec& s) {
  Result res;
  App& a = app();
  const auto d = b.describe(a.doc.song());
  const int n = b.count(a.doc.song());
  if (!d || n <= 0) return res;
  remember(id, b, "choice");
  const int cur = b.index(a.doc.song());
  ImGui::PushID(id);
  // K-542: one track holding the choices, each choice inset 2 px (none between them: the 2 px gaps); the chosen one
  // is the soft accent tint with its label in the accent.
  const ImGuiStyle& st = ImGui::GetStyle();
  const float h = r.h();
  std::vector<float> ws(static_cast<size_t>(n));
  if (s.fill) {
    const float w = (r.w() - static_cast<float>(n - 1) * 2.0f) / static_cast<float>(n);
    std::fill(ws.begin(), ws.end(), w);
  } else {
    for (int i = 0; i < n; ++i) ws[static_cast<size_t>(i)] = s.segW > 0 ? s.segW : ImGui::CalcTextSize(i18n::tr(choiceLabel(*d, i))).x + st.FramePadding.x * 2;
  }
  float total = 0;
  for (int i = 0; i < n; ++i) total += ws[static_cast<size_t>(i)] + (i ? 2.0f : 0.0f);
  const ImVec2 p0 = r.p0;
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (!s.inField) ui::face::track(dl, p0, ImVec2(p0.x + total, p0.y + h), theme::radius() + 1.0f);
  float x = p0.x;
  for (int i = 0; i < n; ++i) {
    const char* en = choiceLabel(*d, i);
    const char* lbl = i18n::tr(en);
    const float w = ws[static_cast<size_t>(i)];
    const ImVec2 q0(x, p0.y), q1(x + w, p0.y + h);
    // The 2 px between two choices belong half to each, so a click there chooses one of them.
    const float hx0 = q0.x - (i > 0 ? 1.0f : 0.0f), hx1 = q1.x + (i + 1 < n ? 1.0f : 0.0f);
    ImGui::SetCursorScreenPos(ImVec2(hx0, q0.y));
    ImGui::PushID(i);
    const bool hit = ImGui::InvisibleButton("##choice", ImVec2(std::max(1.0f, hx1 - hx0), std::max(1.0f, h)));
    if (s.byLabel) {
      live::autoItem(en);  // K-482 H1 (as the buttons it replaced were named)
      live::typeLast(types::kButtonPush);
    } else {
      live::item(optionKey(id, i).c_str(), b.pid());
      live::typeLast(types::kChoiceSegmented);
    }
    if (a11ytree::collecting()) {  // the option's text; the chosen one is selected (as ui::Segmented)
      a11ytree::node(a11y::Role::Radio, lbl);
      a11ytree::states(i == cur ? a11y::state::Selected : 0);
    }
    if (hit && i != cur && b.choose(a.doc, i)) res.changed = true;
    const bool on = i == cur, hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    if (hov) res.state |= Hover;
    if (held) res.state |= Active;
    const ImVec2 f0(q0.x + (i == 0 ? 2.0f : 0.0f), q0.y + 2.0f), f1(q1.x - (i + 1 == n ? 2.0f : 0.0f), q1.y - 2.0f);
    const theme::FaceLook l = ui::face::segment(dl, f0, f1, theme::radius(), on, hov, held, s.dimmed, 0, s.who);
    theme::centreText(dl, ImGui::GetFont(), ImGui::GetFontSize(), q0, q1, l.text, lbl);
    if (hov) a.setHint(d->name + ": " + en);
    paramMenu(b);
    ImGui::PopID();
    x = q1.x + 2.0f;
  }
  modTargetRect(b, p0, ImVec2(p0.x + total, p0.y + h));
  if (cur > 0 || (d->kind == ParamKind::Toggle && cur == 1)) res.state |= On;
  if (s.dimmed) res.state |= Disabled;
  ImGui::SetCursorScreenPos(p0);
  ImGui::Dummy(ImVec2(total, h));
  if (!r.advance) ImGui::SetCursorScreenPos(p0);
  ImGui::PopID();
  return res;
}

Result toggle(const char* id, const Binding& b, Rect r, const ToggleSpec& s) {
  Result res;
  App& a = app();
  const auto d = b.describe(a.doc.song());
  if (!d) return res;
  remember(id, b, "toggle");
  const bool on = b.on(a.doc.song());
  const std::string spoken = ui::onOffName(s.what ? s.what : d->name.c_str());
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::PushID(id);
  if (s.kind == ToggleSpec::Power) {
    const bool hit = ui::powerSwitch(dl, "power", r.p0, r.p1, on, spoken, s.who);
    live::item(id, b.pid());
    live::typeLast(types::kButtonToggle);
    if (ImGui::IsItemHovered()) res.state |= Hover, a.setHint(d->name + ": " + i18n::tr(on ? "On" : "Off"));
    paramMenu(b);
    modTarget(b);
    if (hit && b.flip(a.doc)) res.changed = true;
  } else {
    ui::OnOffStyle st;
    st.accent = s.accent;
    st.dimmed = s.dimmed;
    st.track = !s.inField;
    st.fontPx = ImGui::GetFontSize();
    const int pick = ui::onOffPair(dl, r.p0, r.p1, on, spoken, st,
                                   [&](int i) {
                                     live::item(optionKey(id, i).c_str(), b.pid());
                                     live::typeLast(types::kButtonToggle);
                                     if (ImGui::IsItemHovered()) res.state |= Hover, a.setHint(d->name + ": " + i18n::tr(on ? "On" : "Off"));
                                     paramMenu(b);
                                   },
                                   s.who);
    if (pick >= 0 && (pick == 1) != on && b.flip(a.doc)) res.changed = true;
    modTargetRect(b, r.p0, r.p1);
  }
  if (b.on(a.doc.song())) res.state |= On;
  if (s.dimmed) res.state |= Disabled;
  advance(r);
  ImGui::PopID();
  return res;
}

Result knob(const char* id, const Binding& b, Rect r, const KnobSpec& s) {
  Result res;
  App& a = app();
  const auto d = b.describe(a.doc.song());
  if (!d) return res;
  remember(id, b, "knob");
  const float radius = ui::KnobRadius(std::floor(std::min(r.w(), r.h()) * 0.5f));
  const ImVec2 c(std::round((r.p0.x + r.p1.x) * 0.5f), std::round((r.p0.y + r.p1.y) * 0.5f));
  ImGui::SetCursorScreenPos(ImVec2(c.x - radius, c.y - radius));
  if (b.isParam()) {
    res.changed = ui::ParamKnob(id, b.pid(), radius, s.label, s.bipolar);  // names itself (id, its parameter)
  } else {
    double v = b.get(a.doc.song()).value_or(d->def);
    ImGui::PushID(id);
    res.changed = ui::Knob("##knob", &v, *d, radius, s.label, s.bipolar);
    live::item(id);
    ImGui::PopID();
    if (res.changed) b.set(a.doc, v, true);
  }
  if (ImGui::IsItemHovered()) res.state |= Hover;
  if (ImGui::IsItemActive()) res.state |= Active;
  advance(r);
  return res;
}

void lamp(const char* id, const Binding& b, Rect r, ImU32 role) {  // k542-led-exempt: gsf::lamp definition
  App& a = app();
  const auto d = b.describe(a.doc.song());
  if (!d) return;
  remember(id, b, "lamp");
  const theme::Palette& P = theme::pal();
  const bool on = b.on(a.doc.song());
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 c((r.p0.x + r.p1.x) * 0.5f, (r.p0.y + r.p1.y) * 0.5f);
  const float rad = std::max(2.0f, std::min(r.w(), r.h()) * 0.5f - 0.5f);
  dl->AddCircleFilled(c, rad, on ? (role ? role : P.led) : P.surface950);  // k542-led-exempt: gsf::lamp definition
  dl->AddCircle(c, rad, on ? theme::mix(role ? role : P.led, P.ink, 0.25f) : P.line, 0, 1.0f);
  // named and hinted, never clickable (K-542: a lamp is never the switch)
  const ImGuiID imId = ImGui::GetID(id);
  ImGui::ItemSize(ImRect(r.p0, r.p1));
  if (ImGui::ItemAdd(ImRect(r.p0, r.p1), imId, nullptr, ImGuiItemFlags_NoNav)) {
    live::item(id, b.pid());
    if (ImGui::IsItemHovered()) a.setHint(d->name + ": " + i18n::tr(on ? "On" : "Off"));
  }
  if (!r.advance) ImGui::SetCursorScreenPos(r.p0);
}

}  // namespace gl::gsf

namespace gl::gsf {
namespace {
bool gDemo = false;
struct DemoRects {
  ImVec2 choice0, choice1, pair0, pair1, power0, power1, lamp0, lamp1;
  int choiceN = 0;
} gRects;
struct PadRects {  // GSF G4
  ImVec2 pad0, pad1, handle0, handle1;
} gPad;
struct KnobRects {  // GSF G6
  ImVec2 knob0, knob1;
} gKnob;
ParamId demoChoice(const App& a) {
  for (const Channel& c : a.doc.song().channels)
    for (int k = 0; k < 256; ++k)
      if (const auto d = describeParam(a.doc.song(), channelPluginParam(c.id, k)); d && d->kind == ParamKind::Choice && d->choices.size() >= 3 &&
                                                                                    !d->hidden)
        return channelPluginParam(c.id, k);
  return {};
}
}  // namespace

void devDemoCommand(App& a, const std::string& arg, int frame) {
  if (arg == "on" || arg == "off") {
    gDemo = arg == "on";
    // GSF G3: the window's command, two edits as one undo step (MCP: run_command gsf:gsfDemo/reset)
    if (gDemo)
      registerCommand({"gsfDemo/reset", "Reset the demo controls", "Mutes the master and picks the first choice",
                       [](Document& d) {
                         const ParamId cp = demoChoice(app());
                         if (cp.owner == kNoId) return false;
                         d.setParam(mixerParam(d.song().mixer[0].id, MixerParam::Mute), 1, false);
                         d.setParam(cp, 0, false);
                         return true;
                       },
                       nullptr});
    else
      unregisterCommands("gsfDemo");
    return;
  }
  const ParamId cp = demoChoice(a);
  const Binding ch = Binding::param(cp), mute = Binding::param(mixerParam(a.doc.song().mixer[0].id, MixerParam::Mute));
  std::printf("gsfdemo frame %d: shown %d choice %d of %d (%s) mute %d undo %zu\n", frame, gDemo ? 1 : 0, ch.index(a.doc.song()), ch.count(a.doc.song()),
              ch.text(a.doc.song()).c_str(), mute.on(a.doc.song()) ? 1 : 0, a.doc.history().position());
  const ObjectId m = a.doc.song().mixer[0].id;
  std::printf("gsfdemo frame %d: pad volume %.3f pan %.3f groups %zu\n", frame, *getParam(a.doc.song(), mixerParam(m, MixerParam::Volume)),
              *getParam(a.doc.song(), mixerParam(m, MixerParam::Pan)), a.doc.groupDepth());
  auto row = [&](const char* n, ImVec2 p0, ImVec2 p1) {
    std::printf("gsfdemo rect %s %.1f %.1f %.1f %.1f\n", n, static_cast<double>(p0.x), static_cast<double>(p0.y), static_cast<double>(p1.x),
                static_cast<double>(p1.y));
  };
  row("choice", gRects.choice0, gRects.choice1);
  row("pair", gRects.pair0, gRects.pair1);
  row("power", gRects.power0, gRects.power1);
  row("lamp", gRects.lamp0, gRects.lamp1);
  row("pad", gPad.pad0, gPad.pad1);
  row("handle", gPad.handle0, gPad.handle1);
  row("knob", gKnob.knob0, gKnob.knob1);
  std::fflush(stdout);
}

void devDemoDraw(App& a) {
  if (!gDemo) return;
  ImVec2 at(60, 120);  // (dev: GL_GSF_DEMO_AT="x,y" places it elsewhere, e.g. clear of a channel window for crops)
  if (const char* e = std::getenv("GL_GSF_DEMO_AT")) std::sscanf(e, "%f,%f", &at.x, &at.y);
  ImGui::SetNextWindowPos(at, ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(760, 150), ImGuiCond_Always);
  live::pushWindow("gsfDemo");
  if (ImGui::Begin((std::string(i18n::tr("GSF controls")) + "###gsfdemo").c_str(), nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
    const Binding ch = Binding::param(demoChoice(a)), mute = Binding::param(mixerParam(a.doc.song().mixer[0].id, MixerParam::Mute));
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const Rect rc = Rect::cursor(choiceSize(ch));
    choice("wave", ch, rc);
    gRects.choice0 = rc.p0, gRects.choice1 = ImVec2(rc.p0.x + choiceSize(ch).x, rc.p1.y);
    const Rect rp = Rect::at(o.x, o.y + 34, 96, 24);
    toggle("mute", mute, rp, ToggleSpec{ToggleSpec::OnOff, "Master mute", 0, false, "gsf::demo"});
    gRects.pair0 = rp.p0, gRects.pair1 = rp.p1;
    const Rect rw = Rect::at(o.x + 110, o.y + 34, 24, 24);
    toggle("power", mute, rw, ToggleSpec{ToggleSpec::Power, "Master mute", 0, false, "gsf::demo"});
    gRects.power0 = rw.p0, gRects.power1 = rw.p1;
    const Rect rl = Rect::at(o.x + 148, o.y + 40, 12, 12);
    lamp("muted", mute, rl);
    gRects.lamp0 = rl.p0, gRects.lamp1 = rl.p1;
    // GSF G4: a canvas: a drag sets the master's volume (x) and pan (y) as one undo step; the wheel nudges the pan;
    // its menu resets both (one step); the volume's handle is a named region.
    {
      const ObjectId m = a.doc.song().mixer[0].id;
      const ParamId vol = mixerParam(m, MixerParam::Volume), pan = mixerParam(m, MixerParam::Pan);
      const auto vd = describeParam(a.doc.song(), vol);
      Canvas cv("pad", Rect::at(o.x + 250, o.y + 34, 300, 40), "dev: the G4 canvas demo (drag, wheel, menu, handle)");
      cv.gesture(a.doc, "Drag the demo pad");
      const theme::Palette& P = theme::pal();
      ImDrawList* dl = cv.drawList();
      dl->AddRectFilled(cv.rect().p0, cv.rect().p1, P.well, 3.0f);
      const float vn = vd ? static_cast<float>(vd->toNormalized(*getParam(a.doc.song(), vol))) : 0.0f;
      const float hx = vn * cv.size().x;
      dl->AddRectFilled(cv.toScreen(ImVec2(hx - 3, 0)), cv.toScreen(ImVec2(hx + 3, cv.size().y)), P.hot, 2.0f);
      cv.hit("handle", ImVec2(hx - 6, 0), ImVec2(hx + 6, cv.size().y));
      gPad.handle0 = cv.toScreen(ImVec2(hx - 6, 0)), gPad.handle1 = cv.toScreen(ImVec2(hx + 6, cv.size().y));
      gPad.pad0 = cv.rect().p0, gPad.pad1 = cv.rect().p1;
      if (cv.active() && vd) {
        const ImVec2 lp = cv.mouse();
        a.doc.setParam(vol, vd->fromNormalized(std::clamp(lp.x / cv.size().x, 0.0f, 1.0f)), false);
        a.doc.setParam(pan, std::clamp(lp.y / cv.size().y * 2.0f - 1.0f, -1.0f, 1.0f), false);
      }
      if (const float w = cv.wheel(); w != 0.0f) a.doc.setParam(pan, *getParam(a.doc.song(), pan) + 0.05 * w, false);
      if (cv.beginMenu()) {
        if (ImGui::MenuItem(i18n::tr("Reset the pad"))) {
          UndoGroup g(a.doc, "Reset the demo pad");
          if (vd) a.doc.setParam(vol, vd->def, false);
          a.doc.setParam(pan, 0.0, false);
        }
        cv.endMenu();
      }
    }
    // GSF G6: a knob bound to the second insert's stereo separation (no link of its own in the K-476 fixture): K-476's ring and drop target
    {
      const ObjectId t2 = a.doc.song().mixer.size() > 2 ? a.doc.song().mixer[2].id : a.doc.song().mixer[0].id;
      const Rect rk = Rect::at(o.x + 190, o.y + 30, 44, 44);  // (left of the pad: clear of a channel window raised by a drag)
      knob("width", Binding::param(mixerParam(t2, MixerParam::StereoSep)), rk);
      gKnob.knob0 = rk.p0, gKnob.knob1 = rk.p1;
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + 80));
    ImGui::Dummy(ImVec2(1, 1));
  }
  ImGui::End();
  live::popWindow();
}

}  // namespace gl::gsf
