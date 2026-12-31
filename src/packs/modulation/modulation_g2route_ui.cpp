// Gridline: "modulation" pack: the routing editors of round 22 (G2, option B), on the family pieces of g2_ui.h:
//   Mixer Send (gl.send, 460 x 332): Path (this track splits to its own output and to the target picker, the levels
//     on the wires; the Track / Route numbering switch); Levels (Dry, Send, Pan and the engine's pan law).
//   Bus Send / Bus Return (gl.bussend / gl.busreturn, 440 wide): Bus (eight coloured switches); Path (this track ->
//     bus -> its returns, or the sends -> bus -> this track: mirror images); Levels (two knobs and their dB).
// Drawing only: the parameters, their ids, ranges and defaults are unchanged (Mixer Send's new-instance target is
// set in modulation_info.cpp).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../../core/I18n.h"
#include "../../core/PluginParams.h"
#include "g2_ui.h"
#include "modulation.h"
#include "modulation_dsp.h"
#include "modulation_editors.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::modulation {

using namespace g2ui;
namespace lg = dusk::lg;
namespace b21 = gl::packs::models::b21;

namespace {

std::string trackLabel(const Song& s, int i) {
  if (i < 0 || static_cast<size_t>(i) >= s.mixer.size()) return i18n::tr("None");
  return fmt("%.0f", static_cast<double>(i)) + " \xC2\xB7 " + mixerTrackName(s, static_cast<size_t>(i));
}
ImU32 trackColour(const Song& s, int i) {
  if (i < 0 || static_cast<size_t>(i) >= s.mixer.size()) return dusk::colors().textFaint;
  return theme::content(s.mixer[static_cast<size_t>(i)].color);
}

// The target in the other numbering: a mixer track becomes its route number on this track (none when it is not one
// of this track's routes); a route number becomes the mixer track it reaches.
int convertTarget(const Song& s, int self, int target, bool toRoute) {
  if (self < 0) return -1;
  if (!toRoute) return target >= 1 ? flRouteOutput(s, self, target) : -1;
  if (target < 0) return -1;
  const std::vector<int> outs = flRouteOutputs(s, self);
  for (size_t n = 1; n < outs.size(); ++n)
    if (outs[n] == target) return static_cast<int>(n);
  return -1;
}

}  // namespace

// ------------------------------------------------------------------ Mixer Send
void sendEditorB(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const Song& s = a.doc.song();
  constexpr float kW = 460, kH = 332;
  ImGui::PushID("g2send");
  const Canvas cv = dusk::begin(width, kW, kH);
  lg::traceCanvas(cv);
  k401fx::titleBand(a, cv, "gl.send", kW);
  const int self = s.mixerIndex(t.owner);
  const bool routed = k401fx::pv(st, SnRoute) >= 0.5f;
  const int target = static_cast<int>(std::lround(k401fx::pv(st, SnTarget, -1)));
  const int dest = routed ? (self >= 0 ? flRouteOutput(s, self, target) : -1) : (target == self ? -1 : target);
  const bool hasDest = dest >= 0 && static_cast<size_t>(dest) < s.mixer.size();
  const double level = k401fx::pv(st, SnLevel, 1), pan = k401fx::pv(st, SnPan), dry = k401fx::pv(st, SnDry, 1);
  const float cw = kW - 2 * kM;
  // Path: this track, its own output (dry), the target (send and pan).
  {
    const float y = kTop, h = 150;
    card(cv, "path", kM, y, cw, h, "Path", "this track \xE2\x86\x92 its output and the target", trackColour(s, self));
    // The layout (g2::sendPathGeo): each cable label centred on its cable, under it, clear of every box.
    const std::string dryLbl = "dry " + pct(dry);
    const std::string sendLbl = hasDest ? "send " + pct(level) + " \xC2\xB7 " + panText(pan) : std::string("no target");
    const g2::SendPathGeo g = g2::sendPathGeo(kM, y, cw, pathTextW(cv, dryLbl), pathTextW(cv, sendLbl));
    const float nh = g2::kNodeH;
    node(cv, "this", g.self.x, g.self.y, g.self.w, nh, trackLabel(s, self), trackColour(s, self), true, false);
    b21::hintOver(a, cv, g.self.x, g.self.y, g.self.w, nh, "This track: the send takes a copy of its signal here");
    wire(cv, g.self.r(), g.selfY, g.dry.x, g.dryY, dry > 0 ? cv.c.textDim : theme::withAlpha(cv.c.textDim, 0.4f));
    pathText(cv, "dry", g.dryLabel, dryLbl, cv.c.textDim);
    node(cv, "dry", g.dry.x, g.dry.y, g.dry.w, nh, (self >= 0 ? mixerTrackName(s, static_cast<size_t>(self)) : std::string("This track")) + " " + i18n::tr("output"),
         trackColour(s, self), false, false);
    b21::hintOver(a, cv, g.dry.x, g.dry.y, g.dry.w, nh, "What stays on this track: the Dry level");
    wire(cv, g.self.r(), g.selfY, g.target.x, g.targetY, hasDest ? trackColour(s, dest) : theme::withAlpha(cv.c.textDim, 0.4f));
    pathText(cv, "send", g.sendLabel, sendLbl, cv.c.textDim);
    std::string tl = hasDest ? trackLabel(s, dest) : std::string(i18n::tr("None"));
    if (routed && hasDest) tl = fmt("Route %.0f", static_cast<double>(target)) + " \xC2\xB7 " + tl;
    if (node(cv, "target", g.target.x, g.target.y, g.target.w, nh, tl, trackColour(s, hasDest ? dest : -1), false, true,
             "The track that receives the copy (click to choose)"))
      ImGui::OpenPopup("##targets");
    {  // the target is a parameter too: right-click for its menu, scroll steps it
      const ParamId pid = t.pid(SnTarget);
      if (auto desc = describeParam(s, pid)) {
        pui::devItemHere(pid);
        pui::paramMenuItem(a, pid, *desc);
      }
    }
    if (ImGui::BeginPopup("##targets")) {
      if (ImGui::MenuItem(i18n::tr("None"), nullptr, target < 0 || (!routed && target == self)) && target != -1) a.doc.setParam(t.pid(SnTarget), -1.0, false);
      ImGui::Separator();
      if (routed) {
        const std::vector<int> outs = self >= 0 ? flRouteOutputs(s, self) : std::vector<int>{};
        for (size_t k = 1; k < outs.size(); ++k) {
          const std::string l = keycaps::fill(i18n::N_("Route %s"), {std::to_string(k)}) + "  " + trackLabel(s, outs[k]);
          if (ImGui::MenuItem(l.c_str(), nullptr, static_cast<int>(k) == target) && static_cast<int>(k) != target) a.doc.setParam(t.pid(SnTarget), static_cast<double>(k), false);
        }
        if (outs.size() <= 1) ImGui::TextDisabled("%s", i18n::tr("This track has no routes yet"));
      } else {
        for (size_t i = 0; i < s.mixer.size(); ++i) {
          if (static_cast<int>(i) == self) continue;
          if (ImGui::MenuItem(trackLabel(s, static_cast<int>(i)).c_str(), nullptr, static_cast<int>(i) == target) && static_cast<int>(i) != target)
            a.doc.setParam(t.pid(SnTarget), static_cast<double>(i), false);
        }
      }
      ImGui::EndPopup();
    }
    // Number targets by: Mixer track | Route of this track. Switching keeps the same destination when it can (one step).
    // K-542 (batch 5): one choice of two is one track (it was two lit buttons); its right cell shares the left edge and
    // width of the node column above it (the dry and target boxes)
    const float sy = y + h - kIn - kCtl, tx1 = kM + cw - kIn, tx0 = tx1 - 2.0f * (tx1 - g.dry.x);
    rowLabel(cv, kM + kIn, sy, kCtl, i18n::tr("Number targets by"), cv.c.textDim);
    static const char* modes[2] = {"Mixer track", "Route of this track"};
    static const char* hints[2] = {"The target is a mixer track number", "The target is the n-th route out of this track (it follows the routing)"};
    const ParamId rp = t.pid(SnRoute);
    auto rdesc = describeParam(s, rp);
    const ImVec2 ta = cv.p(tx0, sy), tb = cv.p(tx1, sy + kCtl);
    dusk::segTrack(cv, ta, tb);
    for (int m = 0; m < 2; ++m) {
      const float bx = m == 0 ? tx0 : g.dry.x, bw = m == 0 ? g.dry.x - tx0 : tx1 - g.dry.x;
      ImGui::PushID(m + 700);
      const ImVec2 p0 = cv.p(bx, sy), p1 = cv.p(bx + bw, sy + kCtl);
      ImGui::SetCursorScreenPos(p0);
      const bool hit = ImGui::InvisibleButton(modes[m], ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y)));
      a11ytree::node(a11y::Role::Radio, i18n::tr(modes[m]));  // K-475
      a11ytree::states(routed == (m == 1) ? a11y::state::Selected : 0);
      const bool hov = ImGui::IsItemHovered(), on = routed == (m == 1);
      if (hov) a.setHint(i18n::tr(hints[m]));
      {  // the faces drawn here (not segInTrack's even split): the right one starts exactly on the node column's left edge
        const ImVec2 f0(m == 0 ? ta.x + cv.d(2.0f) : cv.p(g.dry.x, 0).x, ta.y + cv.d(2.0f)),
            f1(m == 0 ? cv.p(g.dry.x, 0).x - cv.d(2.0f) : tb.x - cv.d(2.0f), tb.y - cv.d(2.0f));
        const theme::FaceLook l = ui::face::segment(cv.dl, f0, f1, cv.d(3.0f), on, hov, ImGui::IsItemActive(), false, colHot(), "send::numbering");
        lg::geo("face", modes[m], (f0.x - cv.p(0, 0).x) / cv.d(1.0f), sy + 2, (f1.x - f0.x) / cv.d(1.0f), kCtl - 4);
        ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(lg::kFBody));
        theme::centreText(cv.dl, ImGui::GetFont(), cv.font(lg::kFBody), f0, f1, l.text, i18n::tr(modes[m]));
        ImGui::PopFont();
      }
      lg::geo("btn", modes[m], bx, sy, bw, kCtl);
      if (hit && !on) {
        PluginState ns = st;
        ns.params[SnRoute] = static_cast<float>(m);
        ns.params[SnTarget] = static_cast<float>(convertTarget(s, self, target, m == 1));
        setPluginState(a, t, ns, "change target numbering", 0);
      }
      if (rdesc) {
        if (m == 0) pui::devItemHere(rp);
        pui::paramMenuItem(a, rp, *rdesc);
      }
      pui::nameParamItem(rp, m);  // K-482 H1: both cells of the numbering switch: params/targetNumbering[#option:m]
      ImGui::PopID();
    }
  }
  // Levels: Dry, Send, Pan and the pan law.
  {
    const float y = kTop + 160, h = 112;
    card(cv, "levels", kM, y, cw, h, "Levels", routed ? "route pan law" : "balance pan law", colHot());
    knob(a, t, cv, SnDry, kM + kIn + kP * 0.5f, y + kKy, "Dry", colHot(), [](double v) { return pct(v); });
    knob(a, t, cv, SnLevel, kM + kIn + kP * 1.5f, y + kKy, "Send", colHot(), [](double v) { return pct(v); });
    knob(a, t, cv, SnPan, kM + kIn + kP * 2.5f, y + kKy, "Pan", colPaint(), [](double v) { return panText(v); });
    const float gx = kM + kIn + 3 * kP + 8, gw = kM + cw - kIn - gx;
    const auto pw = dusk::well(cv, gx, y + 28, gw, h - 28 - kIn);
    wellGrid(cv, pw.first, pw.second, 4, 2);
    const ImVec2 q0(pw.first.x + cv.d(4), pw.first.y + cv.d(6)), q1(pw.second.x - cv.d(4), pw.second.y - cv.d(4));
    const ImU32 cL = colHot(), cR = theme::litRole(theme::role::kLfo[1]);
    auto curve = [&](int which, ImU32 col, bool dashed) {
      std::vector<ImVec2> pts;
      for (int i = 0; i <= 64; ++i) {
        const double p = -1.0 + 2.0 * i / 64.0;
        const g2::SendGains g = g2::sendGains(routed, p);
        const double v = which == 0 ? g.ll : which == 1 ? g.rr : which == 2 ? g.lr : g.rl;
        pts.push_back(ImVec2(q0.x + static_cast<float>(i / 64.0) * (q1.x - q0.x), q1.y - static_cast<float>(v) * (q1.y - q0.y)));
      }
      if (!dashed) cv.dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), col, 0, cv.d(1.8f));
      else
        for (size_t i = 0; i + 1 < pts.size(); i += 2) cv.dl->AddLine(pts[i], pts[i + 1], theme::withAlpha(col, 0.8f), cv.d(1.3f));
    };
    curve(0, cL, false);
    curve(1, cR, false);
    if (routed) curve(2, cL, true), curve(3, cR, true);
    const g2::SendGains g = g2::sendGains(routed, pan);
    const float xp = q0.x + static_cast<float>((pan + 1.0) * 0.5) * (q1.x - q0.x);
    cv.dl->AddLine(ImVec2(xp, pw.first.y + 2), ImVec2(xp, pw.second.y - 2), theme::withAlpha(cv.c.textHi, 0.5f), 1.0f);
    dusk::glowDot(cv.dl, ImVec2(xp, q1.y - static_cast<float>(g.ll) * (q1.y - q0.y)), cv.d(3.5f), cL, cv.c.dark);
    dusk::glowDot(cv.dl, ImVec2(xp, q1.y - static_cast<float>(g.rr) * (q1.y - q0.y)), cv.d(3.5f), cR, cv.c.dark);
    // K-539: each letter under the flat end of its own curve (in the bottom corners the other curve ran through it)
    k401fx::tag(cv, gx + 6, y + 39, "L", cL);
    k401fx::tag(cv, gx + gw - 6, y + 39, "R", cR, 1);
    if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(pw.first, pw.second)) {
      const double p = std::clamp(-1.0 + 2.0 * (ImGui::GetIO().MousePos.x - q0.x) / std::max(1.0f, q1.x - q0.x), -1.0, 1.0);
      const g2::SendGains h2 = g2::sendGains(routed, p);
      std::string r = panText(p) + ": " + fmt("left %.0f%%", h2.ll * 100.0) + fmt(", right %.0f%%", h2.rr * 100.0);
      if (routed) r += fmt(" (+%.0f%% folded across)", std::max(h2.lr, h2.rl) * 100.0);
      dusk::graphReadout(r, pw.first, pw.second);
      a.setHint(keycaps::fill(routed ? i18n::N_("%s   (the route pan law: the far side folds in at half weight, dashed; line: the Pan now)")
                                     : i18n::N_("%s   (the balance law: the far side fades, centre is unity; line: the Pan now)"),
                              {r}));
    }
  }
  dusk::end(cv);
  ImGui::PopID();
}

// ------------------------------------------------------------------ Bus Send / Bus Return
void busEditorB(App& a, const PluginTarget& t, float width, bool send) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const Song& s = a.doc.song();
  const int bus = std::clamp(static_cast<int>(std::lround(k401fx::pv(st, BsBus))), 0, g2::kBusCount - 1);
  const int self = s.mixerIndex(t.owner);
  // The partners: every return (for a send) or send (for a return) on the same bus, with its slot.
  struct Partner {
    int track;
    int slot;
  };
  std::vector<Partner> partners;
  for (size_t i = 0; i < s.mixer.size(); ++i)
    for (size_t k = 0; k < s.mixer[i].slots.size(); ++k) {
      const PluginState& ps = s.mixer[i].slots[k].plugin;
      if (ps.type != (send ? "gl.busreturn" : "gl.bussend") || ps.params.empty() || static_cast<int>(ps.params[0] + 0.5f) != bus) continue;
      partners.push_back({static_cast<int>(i), static_cast<int>(k)});
    }
  constexpr int kShown = 4;
  const int shown = std::min(kShown, static_cast<int>(partners.size()));
  const float pathH = g2::busPathHeight(shown);
  constexpr float kW = 440;
  const float kH = kTop + 68 + kG + pathH + kG + 112 + kM;
  ImGui::PushID(send ? "g2bussend" : "g2busreturn");
  const Canvas cv = dusk::begin(width, kW, kH);
  lg::traceCanvas(cv);
  k401fx::titleBand(a, cv, send ? "gl.bussend" : "gl.busreturn", kW);
  const float cw = kW - 2 * kM;
  const ImU32 bc = busColour(bus);
  const std::string busName = std::string(i18n::tr("Bus")) + fmt(" %.0f", bus + 1.0);
  card(cv, "bus", kM, kTop, cw, 68, "Bus", busName.c_str(), bc, bc);
  busSwitches(a, t, cv, BsBus, kM + kIn, kTop + 28, cw - 2 * kIn, 30);
  const double level = k401fx::pv(st, BsLevel, 1), dry = k401fx::pv(st, BsDry, 1);
  {
    const float y = kTop + 68 + kG;
    card(cv, "path", kM, y, cw, pathH, "Path", send ? "this track \xE2\x86\x92 bus \xE2\x86\x92 returns" : "sends \xE2\x86\x92 bus \xE2\x86\x92 this track", bc);
    // The layout (g2::busPathGeo): Bus Return is Bus Send mirrored; the level label sits centred over this track's
    // cable, clear of the node and the pill.
    const std::string lvl = (send ? "send " : "return ") + pct(level);
    const std::string ownNote = send ? "dry " + pct(dry) + " " + i18n::tr("stays here") : "+ " + std::string(i18n::tr("own signal")) + " " + pct(dry);
    const std::string more = static_cast<int>(partners.size()) > shown ? fmt("+%.0f more", static_cast<double>(partners.size() - static_cast<size_t>(shown))) : std::string();
    const std::string pNote = shown == 1 && more.empty()
                                  ? (send ? std::string(i18n::tr("picks it up")) + fmt(": slot %.0f", partners[0].slot + 1.0) : std::string(i18n::tr("sends from")) + fmt(" slot %.0f", partners[0].slot + 1.0))
                                  : std::string();
    const g2::BusPathGeo g = g2::busPathGeo(!send, kM, y, cw, shown, pathTextW(cv, lvl), pathTextW(cv, ownNote), pathTextW(cv, pNote), pathTextW(cv, more));
    const float nh = g2::kNodeH;
    busPill(cv, g.pill.x + g.pill.w * 0.5f, g.midY, bus);
    node(cv, "this", g.own.x, g.own.y, g.own.w, nh, trackLabel(s, self), trackColour(s, self), true, false);
    if (send) wire(cv, g.ownEdge, g.midY, g.pillEdge, g.midY, bc);
    else wire(cv, g.pillEdge, g.midY, g.ownEdge, g.midY, bc);
    pathText(cv, "level", g.label, lvl, cv.c.textDim);
    pathText(cv, "own note", g.ownNote, ownNote, cv.c.textDim);
    b21::hintOver(a, cv, g.own.x, g.own.y, g.own.w, nh,
                  send ? "This track: its signal goes onto the bus at the Send level" : "This track: the bus comes in here at the Return level");
    // the partners
    if (partners.empty()) {  // on the partners' side, between the edge and the pill
      const char* none = i18n::tr(send ? "No returns on this bus" : "No sends on this bus");
      const float room = g.pill.x - (kM + kIn) - g2::kClear;
      const float tw = std::min(room, lg::textW(cv, nullptr, lg::kFBody, none));
      const float tx = send ? kM + cw - kIn - tw : kM + kIn;
      lg::text(cv, nullptr, lg::kFBody, tx, g.midY - 7, cv.c.textFaint, none);
      lg::geo("label", "none", tx, g.midY - 7, tw, 14);
    }
    for (int i = 0; i < shown; ++i) {
      const Partner& p = partners[static_cast<size_t>(i)];
      const g2::Rect& r = g.partners[static_cast<size_t>(i)];
      const std::string id = fmt("partner%.0f", static_cast<double>(i));
      node(cv, id.c_str(), r.x, r.y, r.w, nh, trackLabel(s, p.track), trackColour(s, p.track), false, false);
      if (send) wire(cv, g.pill.r(), g.midY, r.x, r.y + nh * 0.5f, theme::withAlpha(bc, 0.8f));
      else wire(cv, r.r(), r.y + nh * 0.5f, g.pill.x, g.midY, theme::withAlpha(bc, 0.8f));
      b21::hintOver(a, cv, r.x, r.y, r.w, nh,
                    trackLabel(s, p.track) + ", " + fmt("slot %.0f", p.slot + 1.0) + (send ? ": a return on this bus" : ": a send on this bus"));
    }
    if (!more.empty()) pathText(cv, "more", g.more, more, cv.c.textDim);
    if (!pNote.empty()) pathText(cv, "partner note", g.partnerNote, pNote, cv.c.textDim);
  }
  {
    const float y = kTop + 68 + kG + pathH + kG, h = 112;
    card(cv, "levels", kM, y, cw, h, "Levels", nullptr, bc);
    knob(a, t, cv, BsDry, kM + kIn + kP * 0.5f, y + kKy, send ? "Dry" : "Own", colHot(), [](double v) { return pct(v); });
    knob(a, t, cv, BsLevel, kM + kIn + kP * 1.5f, y + kKy, send ? "Send" : "Return", bc, [](double v) { return pct(v); });
    const float fx = kM + kIn + 2 * kP + 10, fw = kM + cw - kIn - fx;
    const std::string busCap = (send ? std::string("To ") : std::string("From ")) + busName;
    outField(cv, fx, y + 32, fw, 28, busCap.c_str(), dbText(level), bc);
    outField(cv, fx, y + 66, fw, 28, send ? "Dry out" : "Own signal", dbText(dry), cv.c.textDim);
    b21::hintOver(a, cv, fx, y + 32, fw, 28, send ? "The level this track puts on the bus" : "The level the bus comes in at");
    b21::hintOver(a, cv, fx, y + 66, fw, 28, send ? "The level that stays on this track" : "This track's own signal under the bus");
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::modulation
