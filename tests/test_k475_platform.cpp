// Gridline tests: K-475 A7, the accessibility tree as a platform adapter takes it (core/A11yPlatform.h).
//  * ids: 64-bit, never 0, the root always 1, the same stable id gives the same id in every run;
//    two nodes whose hashes collide still get different ids, in tree order;
//  * children: each node lists its children's ids in tree order; window pixels from the origin and scale;
//  * updates: the first frame sends everything; an unchanged frame sends nothing; a changed name sends that
//    node; a new child sends it and its parent; a removed child sends the parent (and comes back whole);
//  * moving values: at most 4 a second for a node without focus, at once for the focused one;
//  * announcements: one live node each (polite, assertive for errors), under the status node, the same
//    words twice give two nodes; reset() sends the next frame whole;
//  * A7b actions: focus and scroll for drawn controls, click for pressable ones, steps and values for Gridline's own
//    knobs and faders only; nothing for a disabled control, a menu row without an ImGui id or plain text;
//  * A7d detached windows: each OS window's share of the tree (its windows and what is under them), its own root,
//    the main window keeping what no adapter of its own takes (popups, the announcements); one focus per share.
#include <set>
#include <string>
#include "Check.h"
#include "core/A11y.h"
#include "core/A11yPlatform.h"

using namespace gl;
using a11y::Node;
using a11y::Role;
using a11y::Tree;
namespace P = a11y::platform;

namespace {

Tree sample() {
  Tree t;
  Node app;
  app.id = "app", app.role = Role::App, app.name = "Gridline", app.x1 = 1440, app.y1 = 900;
  const int root = t.add(app);
  Node live;
  live.id = "announcements", live.role = Role::Status, live.name = "Announcements", live.parent = root;
  t.add(live);
  Node pane;
  pane.id = "studio/transport", pane.role = Role::Pane, pane.name = "Transport", pane.parent = root;
  pane.x0 = 10, pane.y0 = 20, pane.x1 = 410, pane.y1 = 60;
  const int p = t.add(pane);
  Node play;
  play.id = "studio/transport/play", play.role = Role::Button, play.name = "Play", play.parent = p;
  play.x0 = 12, play.y0 = 22, play.x1 = 40, play.y1 = 50;
  t.add(play);
  Node tempo;
  tempo.id = "studio/transport/tempo", tempo.role = Role::Slider, tempo.name = "Tempo", tempo.value = "120.000", tempo.parent = p;
  tempo.hasRange = true, tempo.min = 10, tempo.max = 522, tempo.step = 0.001, tempo.now = 120, tempo.hasNow = true;
  t.add(tempo);
  return t;
}

const P::FlatNode* byIndex(const P::Frame& f, int i) {
  for (const P::FlatNode& n : f.nodes)
    if (n.index == i) return &n;
  return nullptr;
}

void ids() {
  expect(P::hashId("studio/transport/play") == P::hashId("studio/transport/play"), "A7: the same stable id, the same id");
  expect(P::hashId("studio/transport/play") != P::hashId("studio/transport/stop"), "A7: different stable ids, different ids");
  expect(P::hashId("") > 1, "A7: an id is never 0 or the root's 1");
  // FNV-1a 64 of "a": a fixed value (ids are the same on every system and in every run)
  expect(P::hashId("a") == 0xaf63dc4c8601ec8cull, "A7: the id is FNV-1a 64 of the stable id");

  P::Exporter e;
  const Tree t = sample();
  const P::Frame& f = e.build(t, {}, 0.0);
  expect(f.nodes.size() == t.nodes.size(), "A7: one flat node per tree node");
  expect(!f.nodes.empty() && f.nodes[0].id == 1 && f.nodes[0].index == 0, "A7: the root first, id 1");
  std::set<uint64_t> seen;
  for (const P::FlatNode& n : f.nodes) seen.insert(n.id);
  expect(seen.size() == f.nodes.size(), "A7: every id once");
  expect(byIndex(f, 3) && byIndex(f, 3)->id == P::hashId("studio/transport/play"), "A7: a node's id is its stable id's hash");

  Tree twin = sample();  // a stable id repeated (uniqueIds keeps them apart in the app; the export must too)
  twin.nodes[4].id = twin.nodes[3].id;
  const P::Frame& g = e.build(twin, {}, 0.0);
  const bool five = g.nodes.size() == 5;
  expect(five && g.nodes[3].id != g.nodes[4].id, "A7: two nodes on one hash get two ids");
  expect(five && g.nodes[3].id == P::hashId("studio/transport/play"), "A7: the first in tree order keeps the hash");
  P::Exporter e2;
  const P::Frame& h = e2.build(twin, {}, 0.0);
  expect(five && h.nodes.size() == 5 && h.nodes[4].id == g.nodes[4].id, "A7: the second gets the same id in every run");
}

void children() {
  P::Exporter e;
  const P::Frame& f = e.build(sample(), {}, 0.0, 10.0, 20.0, 2.0);
  const P::FlatNode* root = byIndex(f, 0);
  const P::FlatNode* pane = byIndex(f, 2);
  expect(root && root->children.size() == 2 && root->children[0] == P::hashId("announcements") &&
             root->children[1] == P::hashId("studio/transport"),
         "A7: the root lists its children in tree order");
  expect(pane && pane->children.size() == 2 && pane->children[0] == P::hashId("studio/transport/play") &&
             pane->children[1] == P::hashId("studio/transport/tempo"),
         "A7: the pane lists its two controls");
  const P::FlatNode* play = byIndex(f, 3);
  expect(play && play->x0 == 4 && play->y0 == 4 && play->x1 == 60 && play->y1 == 60,
         "A7: bounds in window pixels (from the window's origin, times its scale)");
  expect(f.focus == 1, "A7: no focused node: the focus is the root");
  Tree t = sample();
  t.nodes[3].states |= a11y::state::Focused;
  expect(e.build(t, {}, 0.0).focus == P::hashId("studio/transport/play"), "A7: the focused node is the focus");
  t.nodes[2].states |= a11y::state::Focused;  // the pane has focus too (the pane outline): the control in it is the focus
  expect(e.build(t, {}, 0.0).focus == P::hashId("studio/transport/play"), "A7: a focused control inside a focused pane is the focus");
}

void updates() {
  P::Exporter e;
  Tree t = sample();
  expect(e.build(t, {}, 0.0).changed == t.nodes.size(), "A7: the first frame sends every node");
  expect(e.build(t, {}, 0.1).changed == 0, "A7: an unchanged frame sends nothing");

  t.nodes[3].name = "Pause";
  const P::Frame& a = e.build(t, {}, 0.2);
  expect(a.changed == 1 && byIndex(a, 3) && byIndex(a, 3)->changed, "A7: a new name sends that node alone");

  Node rec;
  rec.id = "studio/transport/record", rec.role = Role::Toggle, rec.name = "Record", rec.parent = 2;
  t.add(rec);
  const P::Frame& b = e.build(t, {}, 0.3);
  expect(b.changed == 2 && byIndex(b, 2) && byIndex(b, 2)->changed && byIndex(b, 5) && byIndex(b, 5)->changed, "A7: a new control sends it and its parent");

  t.nodes.pop_back();
  const P::Frame& c = e.build(t, {}, 0.4);
  expect(c.changed == 1 && byIndex(c, 2) && byIndex(c, 2)->changed, "A7: a removed control sends its parent (the adapter drops it)");
  t.add(rec);
  const P::Frame& d = e.build(t, {}, 0.5);
  expect(d.changed == 2 && byIndex(d, 5) && byIndex(d, 5)->changed, "A7: a control that comes back is sent whole");

  t.nodes[2].x1 += 30;
  expect(e.build(t, {}, 0.6).changed == 1, "A7: a node that moved or grew is sent");

  e.reset();
  expect(e.build(t, {}, 0.7).changed == t.nodes.size(), "A7: after reset() the next frame is sent whole");
}

void pacing() {
  P::Exporter e;
  Tree t = sample();
  e.build(t, {}, 0.0);
  t.nodes[4].now = 121, t.nodes[4].value = "121.000";
  expect(e.build(t, {}, 0.1).changed == 0, "A7: a value that moves without focus waits (a quarter second)");
  t.nodes[4].now = 122, t.nodes[4].value = "122.000";
  expect(e.build(t, {}, 0.2).changed == 0, "A7: and still waits within the quarter second");
  const P::Frame& f = e.build(t, {}, 0.3);
  expect(f.changed == 1 && byIndex(f, 4) && byIndex(f, 4)->changed, "A7: then it is sent (at most 4 a second)");
  t.nodes[4].now = 123, t.nodes[4].value = "123.000";
  t.nodes[4].states |= a11y::state::Focused;  // a state change is shape: sent at once anyway
  e.build(t, {}, 0.31);
  t.nodes[4].now = 124, t.nodes[4].value = "124.000";
  const P::Frame& g = e.build(t, {}, 0.32);
  expect(g.changed == 1 && byIndex(g, 4) && byIndex(g, 4)->changed, "A7: the focused control's value is sent at once");
}

void announcements() {
  P::Exporter e;
  const Tree t = sample();
  std::vector<a11y::Announcement> said;
  a11y::Announcement a;
  a.seq = 7, a.text = "Playing";
  said.push_back(a);
  a.seq = 8, a.text = "Could not open the file", a.assertive = true;
  said.push_back(a);
  const P::Frame& f = e.build(t, said, 0.0);
  expect(f.nodes.size() == t.nodes.size() + 2, "A7: one live node per announcement");
  const P::FlatNode* host = byIndex(f, 1);
  expect(host && host->children.size() == 2, "A7: under the announcements node");
  const bool both = f.nodes.size() == t.nodes.size() + 2;
  const P::FlatNode none;
  const P::FlatNode& one = both ? f.nodes[t.nodes.size()] : none;
  const P::FlatNode& two = both ? f.nodes[t.nodes.size() + 1] : none;
  expect(both && one.index == -1 && one.text == "Playing" && one.live == P::Live::Polite, "A7: polite, with its words");
  expect(both && two.live == P::Live::Assertive, "A7: an error is assertive");
  expect(both && host && host->children.size() == 2 && host->children[0] == one.id && host->children[1] == two.id, "A7: in the order said");

  std::vector<a11y::Announcement> again = said;
  a.seq = 9, a.text = "Playing", a.assertive = false;
  again.erase(again.begin());
  again.push_back(a);
  const P::Frame& g = e.build(t, again, 0.1);
  size_t fresh = 0;
  for (const P::FlatNode& n : g.nodes) fresh += n.index == -1 && n.changed;
  expect(fresh == 1, "A7: the same words said again are a new node (said again)");
  expect(byIndex(g, 1) && byIndex(g, 1)->changed, "A7: the announcements node is sent with its new child list");

  a11y::Announcer q(32);
  for (int i = 0; i < 5; ++i) q.push("step " + std::to_string(i), i * 2.0);
  const auto kept = P::recentAnnouncements(q, 3);
  expect(kept.size() == 3 && kept.front().text == "step 2" && kept.back().text == "step 4", "A7: the last three are kept, oldest first");
}

void actions() {
  namespace A = P::action;
  auto node = [](Role r, uint32_t im, uint16_t st = 0) {
    Node n;
    n.role = r, n.imId = im, n.states = st;
    return n;
  };
  expect(P::actionsFor(node(Role::Button, 7)) == (A::Focus | A::Click | A::Scroll), "A7b: a button: focus, click, scroll");
  for (Role r : {Role::Toggle, Role::Checkbox, Role::Radio, Role::ComboBox, Role::Tab, Role::ListItem, Role::TreeItem, Role::MenuItem})
    expect((P::actionsFor(node(r, 7)) & A::Click) != 0, (std::string("A7b: pressable: ") + a11y::roleName(r)).c_str());
  Node knob = node(Role::Slider, 9);
  knob.hasRange = true, knob.hasNow = true, knob.min = 0, knob.max = 1, knob.now = 0.5;
  expect(P::actionsFor(knob) == (A::Focus | A::Scroll), "A7b: a slider that is not Gridline's own knob: focus only");
  knob.adjustable = true;
  expect(P::actionsFor(knob) == (A::Focus | A::Scroll | A::Step | A::SetValue), "A7b: a knob or fader: steps and values");
  expect((P::actionsFor(knob) & A::Click) == 0, "A7b: a knob is no button");
  knob.states |= a11y::state::Disabled;
  expect(P::actionsFor(knob) == 0, "A7b: a disabled control takes nothing");
  expect(P::actionsFor(node(Role::MenuItem, 0)) == 0, "A7b: a menu row with no ImGui id and no menu entry: none");
  Node row = node(Role::MenuItem, 0);
  row.menuRef = 3;
  expect(P::actionsFor(row) == A::Click, "sweep: a menu row read from the menu tree: pressed (its entry runs), nothing else");
  row.states |= a11y::state::Disabled;
  expect(P::actionsFor(row) == 0, "sweep: a disabled menu row: none");
  Node sub = node(Role::Menu, 0);
  sub.menuRef = 4;
  expect(P::actionsFor(sub) == 0, "sweep: a submenu read from the menu tree: none (its rows are pressed)");
  expect(P::actionsFor(node(Role::Label, 7)) == 0 && P::actionsFor(node(Role::Image, 7)) == 0 && P::actionsFor(node(Role::Pane, 7)) == 0,
         "A7b: text, images and panes take none");
  expect(P::actionsFor(node(Role::TextField, 7)) == (A::Focus | A::Scroll), "A7b: a text field: focus (typing is the keyboard's)");
  expect(P::actionsFor(node(Role::Grid, 7)) == (A::Focus | A::Click | A::Scroll),
         "sweep: a grid editor (notes, the arrangement): focus, and pressed: Enter at its keyboard cursor");
  P::Exporter e;
  Tree t = sample();
  t.nodes[3].imId = 42;
  const P::Frame& f = e.build(t, {}, 0.0);
  expect(byIndex(f, 3) && byIndex(f, 3)->imId == 42 && byIndex(f, 3)->actions == (A::Focus | A::Click | A::Scroll),
         "A7b: the export carries each node's ImGui id and actions");
}

void detached() {
  Tree t = sample();  // the app, announcements, the transport pane (main viewport 1)
  t.nodes[2].viewport = 1;
  Node mixer;
  mixer.id = "Mixer", mixer.role = Role::Pane, mixer.name = "Mixer", mixer.viewport = 7, mixer.parent = 0;
  mixer.x0 = 1600, mixer.y0 = 120, mixer.x1 = 2500, mixer.y1 = 500;
  const int m = t.add(mixer);
  Node fader;
  fader.id = "mixer/master/volume", fader.role = Role::Slider, fader.name = "Volume", fader.parent = m;
  fader.x0 = 1610, fader.y0 = 140, fader.x1 = 1630, fader.y1 = 300;
  fader.states = a11y::state::Focused;
  t.add(fader);
  Node popup;  // a menu in its own short-lived viewport (no adapter): the main window's
  popup.id = "##Popup_1", popup.role = Role::Menu, popup.name = "Menu", popup.viewport = 9, popup.parent = 0;
  t.add(popup);

  P::Part mainPart;
  mainPart.detached = {7};
  P::Exporter em;
  const P::Frame& fm = em.build(t, {}, 0.0, 0, 0, 1, mainPart);
  std::set<std::string> mainIds;
  for (const P::FlatNode& n : fm.nodes)
    if (n.index >= 0) mainIds.insert(t.nodes[static_cast<size_t>(n.index)].id);
  expect(mainIds.count("app") && mainIds.count("studio/transport/play") && mainIds.count("announcements") && mainIds.count("##Popup_1"),
         "A7d: the main window keeps its panes, the announcements and popups without their own window");
  expect(!mainIds.count("Mixer") && !mainIds.count("mixer/master/volume"), "A7d: a detached window and what is under it are not the main window's");
  expect(fm.focus == 1, "A7d: focus in a detached window: the main window's focus is its root");

  P::Part mixPart;
  mixPart.main = false, mixPart.viewport = 7, mixPart.rootId = "viewport/Mixer", mixPart.rootName = "Mixer";
  P::Exporter ed;
  const P::Frame& fd = ed.build(t, {}, 0.0, 1600, 100, 2, mixPart);
  std::set<std::string> dIds;
  for (const P::FlatNode& n : fd.nodes)
    if (n.index > 0) dIds.insert(t.nodes[static_cast<size_t>(n.index)].id);
  expect(dIds == std::set<std::string>{"Mixer", "mixer/master/volume"}, "A7d: the detached window's share: its pane and its controls, nothing else");
  expect(!fd.nodes.empty() && fd.nodes[0].id == P::hashId("viewport/Mixer") && fd.nodes[0].id != 1 && fd.nodes[0].text == "Mixer",
         "A7d: its own root (its id and name)");
  expect(!fd.nodes.empty() && fd.nodes[0].children.size() == 1 && fd.nodes[0].children[0] == P::hashId("Mixer"), "A7d: the root holds its pane");
  expect(fd.focus == P::hashId("mixer/master/volume"), "A7d: the focused control is the detached window's focus");
  const P::FlatNode* v = nullptr;
  for (const P::FlatNode& n : fd.nodes)
    if (n.id == P::hashId("mixer/master/volume")) v = &n;
  expect(v && v->x0 == 20 && v->y0 == 80, "A7d: bounds from the detached window's own origin and scale");
  std::set<uint64_t> both;
  bool unique = true;
  for (const P::FlatNode& n : fm.nodes) unique &= both.insert(n.id).second;
  for (const P::FlatNode& n : fd.nodes) unique &= both.insert(n.id).second;
  expect(unique, "A7d: no id in two windows' shares");
  t.nodes[static_cast<size_t>(m) + 1].states = 0;  // nothing focused in the detached window: its focus is its own root
  P::Exporter ed2;
  const P::Frame& fd2 = ed2.build(t, {}, 0.0, 1600, 100, 2, mixPart);
  expect(!fd2.nodes.empty() && fd2.focus == fd2.nodes[0].id, "A7d: nothing focused there: the focus is its own root (never the main window's)");
  P::Part nothingDetached;
  expect(em.build(t, {}, 0.1, 0, 0, 1, nothingDetached).nodes.size() == t.nodes.size(), "A7d: with nothing detached the main window has the whole tree");
}

}  // namespace

int main() {
  ids();
  children();
  updates();
  pacing();
  announcements();
  actions();
  detached();
  return finish();
}
