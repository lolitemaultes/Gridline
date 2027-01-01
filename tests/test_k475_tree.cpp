// Gridline tests: K-475 A6, the accessibility tree's model (core/A11y.h).
//  * labels as read (the text before ##, the text before ###), first sentences of hints;
//  * names from the three sources in order of trust, the hint as description;
//  * roles from the help types and from ImGui's item status;
//  * stable ids (help path, else window and ImGui id) kept apart when repeated;
//  * coverage counts only controls; unnamed controls stay in the tree;
//  * the filter keeps ancestors; the dump and the JSON carry the same nodes.
#include <string>
#include "Check.h"
#include "core/A11y.h"

using namespace gl;
using a11y::Node;
using a11y::Role;
using a11y::Tree;

namespace {

void labels() {
  expect(a11y::labelText("Play##transport") == "Play", "A6: the label is the text before ##");
  expect(a11y::labelText("Save as...###menuSave") == "Save as...", "A6: the label is the text before ###");
  expect(a11y::labelText("##vol").empty(), "A6: an id-only label is no name");
  expect(a11y::labelText(nullptr).empty(), "A6: no label");
  expect(a11y::labelText("  Mute  ") == "Mute", "A6: labels are trimmed");
  expect(a11y::firstSentence("Mutes the track. Ctrl-click: solo it") == "Mutes the track", "A6: a hint's first sentence");
  expect(a11y::firstSentence("Swing amount; drag to change") == "Swing amount", "A6: up to a semicolon");
  expect(a11y::firstSentence("Opens the mixer.") == "Opens the mixer", "A6: no full stop at the end");
  expect(a11y::firstSentence("Line one\nline two") == "Line one", "A6: up to a line break");
  expect(a11y::firstSentence("Version 1.5 of it") == "Version 1.5 of it", "A6: a dot inside a number is no sentence end");
  expect(a11y::firstSentence("Metronome (Ctrl+M)") == "Metronome", "A6: an aside in brackets is no part of the name");
  expect(a11y::firstSentence("Search files \xC2\xB7 filters: type:audio") == "Search files", "A6: nor one after a middle dot");
  expect(a11y::firstSentence("(Ctrl+M)") == "(Ctrl+M)", "A6: a hint that is all aside stays");
}

void names() {
  Node n;
  a11y::resolveName(n, "Volume", "Vol", "Sets the channel volume. Right-click: menu");
  expect(n.name == "Volume" && n.nameFrom == a11y::NameFrom::Explicit, "A6: the widget's own name comes first");
  expect(n.desc == "Sets the channel volume. Right-click: menu", "A6: the hint is the description");
  Node l;
  a11y::resolveName(l, "", "Mute", "Mutes the track");
  expect(l.name == "Mute" && l.nameFrom == a11y::NameFrom::Label, "A6: then the label");
  Node h;
  a11y::resolveName(h, "", "", "Opens the mixer. Shortcut F9");
  expect(h.name == "Opens the mixer" && h.nameFrom == a11y::NameFrom::Hint, "A6: then the hint's first sentence");
  expect(h.desc == "Opens the mixer. Shortcut F9", "A6: a hint that says more stays the description");
  Node s;
  a11y::resolveName(s, "", "", "Opens the mixer");
  expect(s.desc.empty(), "A6: a hint that only gave the name is no description");
  // an invisible button's id comes as its label: the hint names it, a shown label in lower case without one stays
  Node c;
  a11y::resolveName(c, "", "t_undo", "Undo / right-click: redo (Ctrl+Z / Ctrl+Y)");
  expect(c.name == "Undo" && c.nameFrom == a11y::NameFrom::Hint, "A8: a code id is no name where a hint says what it does");
  Node b;
  a11y::resolveName(b, "", "t_blur", "Blur...");
  expect(b.name == "Blur", "A8: an ellipsis is no part of the name");
  Node f;
  a11y::resolveName(f, "", "home", "");
  expect(f.name == "home" && a11y::isCodeId("home"), "A8: with no hint the label stays (a folder's name); the ratchet tells it");
  expect(!a11y::isCodeId("Undo") && !a11y::isCodeId("save as") && !a11y::isCodeId(""), "A8: shown labels are no ids");
  // the walks' count: a code id counts as no name only where nobody sees it (an invisible button)
  a11y::resolveName(f, "", "4096", "");
  expect(!a11y::unnamed(f), "K-475: a shown \"4096\" is a name");
  f.labelHidden = true;
  expect(a11y::unnamed(f), "K-475: the same as an invisible button's id is none");
  expect(a11y::unnamed(Node{}) && !a11y::unnamed(c), "K-475: no name at all counts, a hint's name does not");
  // a push button: its word, or the hint where the label is a sign or an abbreviation
  expect(a11y::buttonName("Reset", "Back to a flat map") == "Reset", "A8g: a button is called what it shows");
  expect(a11y::buttonName("II", "Pause the monitor") == "Pause the monitor", "A8g: a sign is called what it does");
  expect(a11y::buttonName("< Move", "Move this module one slot to the left") == "Move this module one slot to the left", "A8g: an arrow too");
  expect(a11y::buttonName("\xE2\x98\x85", "Star this patch") == "Star this patch", "A8g: a star too");
  expect(a11y::buttonName("A/B", nullptr) == "A/B", "A8g: with no hint the label stays");
  expect(a11y::buttonName("\xE5\x86\x8D", "Hint") == "\xE5\x86\x8D", "A8g: one character of another script is a word");
  expect(a11y::stepWithin(130.25, 1, 10, 522) == 131.25 && a11y::stepWithin(521, 1, 10, 522) == 522, "a reader's tempo step moves whole BPM");
  expect(a11y::stepWithin(521.5, 1, 10, 522) == 521.5 && a11y::stepWithin(10.5, -1, 10, 522) == 10.5, "at the range's ends it keeps the decimals (no step)");
  expect(a11y::personName("Alex", "(no name)", "") == "Alex" && a11y::personName("Sam", "(no name)", "you") == "Sam (you)", "a collaborator's button reads their name");
  expect(a11y::personName("", "(no name)", "") == "(no name)" && a11y::personName(" ", "(no name)", "you") == "(no name) (you)", "one without a name says so (the button was blank)");
  Node u;
  a11y::resolveName(u, "", "", "");
  expect(u.name.empty() && u.nameFrom == a11y::NameFrom::None, "A6: no source: unnamed");
}

void roles() {
  expect(a11y::roleFromType("knob.bipolar") == Role::Slider, "A6: a knob is a slider");
  expect(a11y::roleFromType("fader.volume") == Role::Slider, "A6: a fader is a slider");
  expect(a11y::roleFromType("button.toggle") == Role::Toggle, "A6: a toggle button");
  expect(a11y::roleFromType("choice.segmented") == Role::Radio, "A6: a segmented choice is a radio");
  expect(a11y::roleFromType("choice.dropdown") == Role::ComboBox, "A6: a dropdown");
  expect(a11y::roleFromType("field.search") == Role::TextField, "A6: a search field");
  expect(a11y::roleFromType("canvas.pianoRoll") == Role::Grid, "A6: an editor canvas is a grid");
  expect(a11y::roleFromType("meter.peak") == Role::Progress, "A6: a meter");
  expect(a11y::roleFromType("row.menu") == Role::MenuItem, "A6: a menu row");
  expect(a11y::roleFromType("row.submenu") == Role::Menu, "A6: a submenu row");
  expect(a11y::roleFromType(nullptr) == Role::Unknown && a11y::roleFromType("nope") == Role::Unknown, "A6: no type");
  a11y::ItemStatus st;
  expect(a11y::roleFromStatus(st) == Role::Button, "A6: a plain item is a button");
  st.checkable = true;
  expect(a11y::roleFromStatus(st) == Role::Checkbox, "A6: a checkable item");
  st.inMenu = true;
  expect(a11y::roleFromStatus(st) == Role::MenuItem, "A6: a checkable menu row is a menu item");
  a11y::ItemStatus m;
  m.inMenuBar = true;
  m.openable = true;
  expect(a11y::roleFromStatus(m) == Role::Menu, "A6: the menu bar's menus");
  a11y::ItemStatus t;
  t.tab = true;
  expect(a11y::roleFromStatus(t) == Role::Tab, "A6: a tab");
  a11y::ItemStatus i;
  i.inputable = true;
  expect(a11y::roleFromStatus(i) == Role::TextField, "A6: an item you type into");
  expect(std::string(a11y::roleName(Role::Slider)) == "slider" && std::string(a11y::roleName(Role::MenuItem)) == "menuItem",
         "A6: role names");
  expect(a11y::interactive(Role::Button) && a11y::interactive(Role::Grid) && !a11y::interactive(Role::Window) &&
             !a11y::interactive(Role::Label) && !a11y::interactive(Role::Progress),
         "A6: controls are interactive, containers and meters are not");
  expect(a11y::stateText(a11y::state::Focused | a11y::state::Checked) == "focused checked", "A6: states in words");
}

void ids() {
  expect(a11y::stableId("Mixer", "mixer/strip[#mixer:3]/pan", 0x1234) == "mixer/strip[#mixer:3]/pan", "A6: the help path is the id");
  expect(a11y::stableId("Mixer", "", 0x3fa2c01b) == "Mixer/#3fa2c01b", "A6: else the window and ImGui id");
  Tree t;
  Node a;
  a.id = "Rack/#00000001";
  t.add(a);
  t.add(a);
  Node b;
  b.id = "Rack/#00000002";
  t.add(b);
  a11y::uniqueIds(t);
  expect(t.nodes[0].id == "Rack/#00000001" && t.nodes[1].id == "Rack/#00000001~2" && t.nodes[2].id == "Rack/#00000002",
         "A6: a repeated id is keyed apart, the first keeps it");
}

Tree sample() {
  Tree t;
  Node app;
  app.id = "app";
  app.role = Role::App;
  app.name = "Gridline";
  const int root = t.add(app);
  Node w;
  w.id = "Mixer";
  w.role = Role::Pane;
  w.name = "Mixer";
  w.parent = root;
  const int mix = t.add(w);
  Node k;
  k.id = "mixer/pan";
  k.role = Role::Slider;
  k.name = "Pan";
  k.value = "12% right";
  k.hasRange = true;
  k.min = -100;
  k.max = 100;
  k.step = 1;
  k.states = a11y::state::Focused;
  k.parent = mix;
  k.x0 = 10, k.y0 = 20, k.x1 = 30, k.y1 = 40;
  t.add(k);
  Node u;
  u.id = "Mixer/#00000abc";
  u.role = Role::Button;
  u.parent = mix;
  t.add(u);
  Node lab;
  lab.id = "Mixer/#00000abd";
  lab.role = Role::Label;
  lab.name = "Insert 1";
  lab.parent = mix;
  t.add(lab);
  Node w2;
  w2.id = "Browser";
  w2.role = Role::Pane;
  w2.name = "Browser";
  w2.parent = root;
  const int br = t.add(w2);
  Node f;
  f.id = "browser/search";
  f.role = Role::TextField;
  f.name = "Search";
  f.desc = "Search\tthe library\nby name";
  f.parent = br;
  t.add(f);
  return t;
}

void coverageAndFilter() {
  const Tree t = sample();
  const a11y::Coverage c = a11y::coverage(t);
  expect(c.nodes == 7 && c.interactive == 3 && c.named == 2 && c.unnamed == 1, "A6: coverage counts controls, named and unnamed");
  expect(t.depth(2) == 2 && t.depth(0) == 0, "A6: depth");
  a11y::Filter f;
  f.window = "Browser";
  const Tree b = a11y::filtered(t, f);
  expect(b.nodes.size() == 3 && b.nodes[1].id == "Browser" && b.nodes[2].parent == 1 && b.nodes[1].parent == 0,
         "A6: a window's nodes with their ancestors, parents re-indexed");
  a11y::Filter un;
  un.unnamedOnly = true;
  const Tree u = a11y::filtered(t, un);
  expect(u.nodes.size() == 3 && u.nodes[2].id == "Mixer/#00000abc", "A6: only the unnamed controls (and their ancestors)");
  a11y::Filter lim;
  lim.interactiveOnly = true;
  lim.limit = 1;
  const Tree l = a11y::filtered(t, lim);
  int controls = 0;
  for (const Node& n : l.nodes) controls += a11y::interactive(n.role) ? 1 : 0;
  expect(controls == 1, "A6: the limit counts the nodes asked for");
}

void dumps() {
  const Tree t = sample();
  const std::string tsv = a11y::toTsv(t);
  expect(tsv.rfind("# a11y nodes=7 interactive=3 named=2 unnamed=1\n", 0) == 0, "A6: the dump's header");
  expect(tsv.find("2\tmixer/pan\tslider\tPan\t12% right\tfocused\t\t10,20,30,40\n") != std::string::npos, "A6: a node's line");
  expect(tsv.find("Search the library by name") != std::string::npos, "A6: tabs and line breaks become spaces");
  const Json j = a11y::toJson(t);
  const Json* nodes = j.find("nodes");
  expect(nodes && nodes->array.size() == 7, "A6: the JSON has the same nodes");
  const Json& pan = nodes->array[2];
  expect(pan.text("id") == "mixer/pan" && pan.text("role") == "slider" && pan.text("value") == "12% right" && pan.num("parent") == 1,
         "A6: a node's fields");
  const Json* range = pan.find("range");
  expect(range && range->num("min") == -100 && range->num("max") == 100 && range->num("step") == 1, "A6: the range");
  const Json* cov = j.find("coverage");
  expect(cov && cov->num("unnamed") == 1 && cov->num("interactive") == 3, "A6: the JSON's coverage");
}

void pathKinds() {
  // A8b: an element nothing names, known by its help path's last segment
  auto kind = [](const char* p) { return a11y::pathKind(p); };
  expect(kind("plugin[gl.synth]/filterGraph").role == Role::Image && std::string(kind("x/filterGraph").word) == "Graph",
         "A8b: a ...Graph is an image named Graph");
  expect(std::string(kind("x/transferCurve").word) == "Curve" && kind("x/transferCurve").role == Role::Image, "A8b: a ...Curve is a curve image");
  expect(std::string(kind("x/envelopeView").word) == "Display", "A8b: a ...View is a display");
  expect(std::string(kind("x/phaseScope").word) == "Scope" && std::string(kind("x/scope").word) == "Scope", "A8b: scopes");
  expect(std::string(kind("x/gainHistory").word) == "History" && std::string(kind("x/timeReadout").word) == "Readout", "A8b: histories, readouts");
  expect(std::string(kind("x/bandSpectrum").word) == "Spectrum" && std::string(kind("x/zoneWave").word) == "Waveform", "A8b: spectra, waveforms");
  expect(std::string(kind("x/graph~2").word) == "Graph" && std::string(kind("x/display[#k:1]").word) == "Display", "A8b: repeats and keys are ignored");
  expect(kind("x/resetCurve").role == Role::Unknown && kind("x/nextCurve").role == Role::Unknown && kind("x/flipCurve").role == Role::Unknown &&
             kind("x/previousCurve").role == Role::Unknown && kind("x/customWave").role == Role::Unknown,
         "A8b: a verb before Curve or Wave is a button, no image");
  expect(kind("x/keyboard").role == Role::Group && std::string(kind("x/keyboard").word) == "Keyboard", "A8b: a keyboard is a group named Keyboard");
  expect(kind("x/volume").role == Role::Unknown && kind("").role == Role::Unknown, "A8b: anything else: nothing");
  expect(!a11y::interactive(Role::Image) && std::string(a11y::roleName(Role::Image)) == "image", "A8b: an image is no control");
}

void announcements() {
  // A9: the live region's queue
  a11y::Announcer an(3);
  expect(an.push("Playing", 1.0) && an.lastSeq() == 1 && an.last() && an.last()->text == "Playing", "A9: an announcement is queued");
  expect(!an.push("Playing", 1.5), "A9: the same words again within a second are dropped");
  expect(an.push("Playing", 2.6), "A9: after a second they are said again");
  expect(!an.push("", 3.0) && !an.push("   ", 3.0), "A9: nothing to say: nothing queued");
  an.push("Saved", 3.0, true);
  an.push("Stopped", 3.1);
  const auto all = an.since(0);
  expect(all.size() == 3 && all.front().text == "Playing" && all.back().text == "Stopped", "A9: the queue keeps the newest (capacity)");
  const auto newer = an.since(all[1].seq);
  expect(newer.size() == 1 && newer[0].text == "Stopped", "A9: since(seq) gives what came after");
  expect(all[1].assertive && !all[2].assertive, "A9: an error or warning interrupts (assertive), the rest waits (polite)");
  using T = a11y::TransportSay;
  expect(a11y::transportChange(false, false, true, false) == T::Playing, "A9: play starts");
  expect(a11y::transportChange(true, false, true, true) == T::Recording && a11y::transportChange(false, false, true, true) == T::Recording,
         "A9: recording starts");
  expect(a11y::transportChange(true, true, false, false) == T::Stopped && a11y::transportChange(true, false, false, false) == T::Stopped,
         "A9: stopped");
  expect(a11y::transportChange(true, true, true, false) == T::Playing, "A9: recording ends, play goes on");
  expect(a11y::transportChange(true, false, true, false) == T::None && a11y::transportChange(false, false, false, false) == T::None,
         "A9: no change: nothing");
}

}  // namespace

int main() {
  labels();
  names();
  roles();
  ids();
  coverageAndFilter();
  dumps();
  pathKinds();
  announcements();
  return finish();
}
