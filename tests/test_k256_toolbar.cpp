// Gridline - the control bar model of each layout (core/Toolbar.h): the defaults are the bars as they
// were, JSON round trips, unknown and repeated parts dropped, reordering inside a section, the narrow
// window order, pins (pinnable ids, no repeats, the palette's list), Smooth's older switches migrated.
// K-499 (#93 item 6): the extra parts (spaces, a flexible space, the chord readout), added, repeated, moved,
// removed, Studio's output meter's level number, saved and read back, in the four layouts.
#include <map>
#include <string>
#include "Check.h"
#include "core/Toolbar.h"

using namespace gl;
using layout::Preset;
namespace tb = toolbar;

namespace {

std::string ids(const tb::Bar& b) {
  std::string s;
  for (const tb::Part& p : b.parts) s += (s.empty() ? "" : ",") + p.id + (p.shown ? "" : "-");
  return s;
}

std::string join(const std::vector<std::string>& v) {
  std::string s;
  for (const std::string& x : v) s += (s.empty() ? "" : ",") + x;
  return s;
}

}  // namespace

int main() {
  // ---- defaults: the bars of before ----
  expect(ids(tb::defaults(Preset::Studio)) == "menus,transport,capture,pins,tempo,position,pattern,master,monitor,windows",
         "Studio: menus, transport, capture, pins, tempo, position, pattern | master, monitor, windows");
  expect(ids(tb::defaults(Preset::Tracker)) == "pins", "Tracker: only the pinned commands (in the header's buttons)");
  {
    // Studio's narrow window order: monitor, master, (pins,) window buttons, position, pattern, menus, tempo.
    std::string order;
    for (const auto& g : tb::leaveOrder(Preset::Studio, tb::defaults(Preset::Studio))) order += (order.empty() ? "" : ";") + join(g);
    expect(order == "monitor;master;capture,pins,windows;position;pattern;menus;tempo", "Studio: the groups leave a narrow window in the order of before (K-479: Capture with the pins)");
  }
  // ---- JSON ----
  {
    for (Preset p : {Preset::Studio, Preset::Tracker})
      expect(tb::toJson(p, tb::Model{tb::defaults(p), {}}).empty(), "the defaults with no pins save as nothing");
    tb::Model m;
    m.bar = tb::defaults(Preset::Studio);
    tb::setShown(m.bar, "monitor", false);
    tb::setAlways(m.bar, "windows", true);
    tb::step(Preset::Studio, m.bar, "pattern", -1);
    tb::pin(m.pins, tb::Pin{"cmd:edit.undo", "Undo", true, tb::Where::Bar});
    tb::pin(m.pins, tb::Pin{"menu:Tools/Quantize", "Quantize", false, tb::Where::Both});
    const std::string text = tb::toJson(Preset::Studio, m);
    const tb::Model back = tb::fromJson(Preset::Studio, text);
    expect(back == m, "a changed bar and its pins round-trip");
    expect(tb::toJson(Preset::Studio, back) == text, "the text is stable");
    expect(ids(back.bar) == "menus,transport,capture,pins,tempo,pattern,position,master,monitor-,windows", "the order, the off part and the move are kept");
    expect(tb::find(back.bar, "windows")->always, "always shown is kept");
    expect(back.pins[0].icon && back.pins[0].where == tb::Where::Bar && back.pins[1].where == tb::Where::Both, "a pin's look and place are kept");
    expect(tb::fromJson(Preset::Studio, "{broken").bar == tb::defaults(Preset::Studio), "broken text gives the defaults");
    expect(tb::fromJson(Preset::Studio, "[]").pins.empty(), "text that is not an object gives the defaults");
  }
  // ---- unknown, repeated and missing parts ----
  {
    const tb::Bar b = tb::barFromJson(Preset::Studio,
                                      R"([{"id":"windows","on":true},{"id":"gone","on":true},{"id":"menus","on":false},{"id":"windows","on":false},{"id":"tempo"}])");
    expect(ids(b) == "menus-,transport,capture,pins,tempo,position,pattern,master,monitor,windows", "unknown and repeated parts drop, missing ones come back in place");
    const tb::Bar c = tb::barFromJson(Preset::Studio, R"([{"id":"pattern"},{"id":"menus"},{"id":"master"}])");
    expect(ids(c) == "pattern,menus,transport,capture,pins,tempo,position,master,monitor,windows", "missing parts go after their default neighbour");
    const tb::Bar d = tb::barFromJson(Preset::Studio, R"([{"id":"windows"},{"id":"menus"}])");
    expect(tb::sectionParts(Preset::Studio, d, "right").size() == 3 && d.parts.front().id == "menus", "a part stays in its own section");
  }
  // ---- moving ----
  {
    tb::Bar b = tb::defaults(Preset::Studio);
    expect(!tb::step(Preset::Studio, b, "menus", -1), "the first part of a section cannot move earlier");
    expect(tb::step(Preset::Studio, b, "menus", 1) && b.parts[0].id == "transport", "a part moves one place later");
    expect(!tb::step(Preset::Studio, b, "pattern", 1), "the last part of the left side does not cross into the right side");
    expect(tb::moveTo(Preset::Studio, b, "windows", 0) && tb::sectionParts(Preset::Studio, b, "right")[0]->id == "windows", "moveTo places a part in its section");
    tb::Bar s = tb::defaults(Preset::Studio);  // (K-534: was Logic, whose bar has been Studio's since D5)
    expect(tb::setShown(s, "master", false) && !tb::shown(s, "master") && !tb::setShown(s, "master", false), "switching a part off (once)");
  }
  // ---- drag and drop: a part lands where the insertion line showed ----
  {
    tb::Bar b = tb::defaults(Preset::Studio);  // left: menus transport pins tempo position pattern
    expect(tb::moveBeside(Preset::Studio, b, "menus", "position", false) && ids(b) == "transport,capture,pins,tempo,menus,position,pattern,master,monitor,windows",
           "dragged down: right before the part under the line");
    expect(tb::moveBeside(Preset::Studio, b, "menus", "transport", true) && ids(b) == "transport,menus,capture,pins,tempo,position,pattern,master,monitor,windows",
           "dragged up: right after the part above the line (a hidden part after it stays after it)");
    expect(tb::moveBeside(Preset::Studio, b, "menus", "pattern", true) && ids(b) == "transport,capture,pins,tempo,position,pattern,menus,master,monitor,windows",
           "dropped after the last part of its group");
    expect(tb::moveBeside(Preset::Studio, b, "pattern", "", false) && ids(b) == "transport,capture,pins,tempo,position,menus,pattern,master,monitor,windows",
           "no part under the line: the end of its group");
    expect(tb::moveBeside(Preset::Studio, b, "pattern", "transport", false) && ids(b) == "pattern,transport,capture,pins,tempo,position,menus,master,monitor,windows",
           "dropped before the first part");
    expect(!tb::moveBeside(Preset::Studio, b, "pattern", "pattern", true) && !tb::moveBeside(Preset::Studio, b, "pattern", "transport", false) &&
               !tb::moveBeside(Preset::Studio, b, "transport", "pattern", true),
           "a drop where it already is changes nothing");
    expect(tb::moveBeside(Preset::Studio, b, "master", "menus", true) && ids(b) == "pattern,transport,capture,pins,tempo,position,menus,monitor,windows,master",
           "a part never leaves its group: an anchor in another group puts it at its group's end");
  }
  // ---- pins ----
  {
    expect(tb::pinnable("cmd:edit.undo") && tb::pinnable("menu:Tools/Quantize"), "commands and menu items can be pinned");
    expect(!tb::pinnable("") && !tb::pinnable("cmd:") && !tb::pinnable("set:3/Audio") && !tb::pinnable("win:chan:4") && !tb::pinnable("win:fx:2:1") && !tb::pinnable("plug:gl.trio") && tb::pinnable("win:Mixer"),
           "a row with no id, a setting, a channel or effect window or a plugin cannot be pinned (a window can)");
    std::vector<tb::Pin> pins;
    expect(tb::pin(pins, tb::Pin{"cmd:edit.undo", "Undo"}), "pin a command");
    expect(!tb::pin(pins, tb::Pin{"cmd:edit.undo", "Undo"}), "a command is pinned once");
    expect(!tb::pin(pins, tb::Pin{"", "Nothing"}), "a pinned command with no id is refused");
    expect(tb::pin(pins, tb::Pin{"menu:Tools/Quantize", "Quantize", false, tb::Where::Bar}, 0) && pins[0].command == "menu:Tools/Quantize", "pin at a place");
    expect(tb::pin(pins, tb::Pin{"cmd:view.mixer", "Mixer", false, tb::Where::Palette}), "a palette-only pin");
    expect(join(tb::paletteFirst(pins)) == "cmd:edit.undo,cmd:view.mixer", "the palette lists the pins shown there, in order");
    expect(tb::movePin(pins, 2, 0) && pins[0].command == "cmd:view.mixer", "pins reorder");
    expect(tb::unpin(pins, "cmd:edit.undo") && !tb::pinned(pins, "cmd:edit.undo") && !tb::unpin(pins, "cmd:edit.undo"), "unpin");
    for (int i = 0; i < 40; ++i) tb::pin(pins, tb::Pin{"cmd:x" + std::to_string(i), ""});
    expect(static_cast<int>(pins.size()) == tb::kMaxPins, "the pin list is capped");
    tb::cleanPins(pins, [](const std::string& c) { return c != "cmd:view.mixer"; });
    expect(!tb::pinned(pins, "cmd:view.mixer") && static_cast<int>(pins.size()) == tb::kMaxPins - 1, "a pin whose command is gone is skipped");
    const auto back = tb::pinsFromJson(R"([{"command":"cmd:a.b"},{"command":"cmd:a.b"},{"command":"set:1/x"},{"command":"menu:File/Save","where":"palette"}])");
    expect(back.size() == 2 && back[1].where == tb::Where::Palette, "pins read from text: repeated and unpinnable ones dropped");
  }
  expect(tb::settingsKey(Preset::Tracker) == "layout.tracker.toolbar", "settings key per layout");
  // ---- 0.7.8: parts moved from one side of the bar to another ----
  {
    auto side = [](const tb::Bar& b, Preset p, const char* sec) {
      std::string s;
      for (const tb::Part* x : tb::sectionParts(p, b, sec)) s += (s.empty() ? "" : ",") + x->id;
      return s;
    };
    tb::Bar b = tb::defaults(Preset::Studio);
    expect(tb::canMoveInto(Preset::Studio, "transport", "right") && tb::canMoveInto(Preset::Studio, "windows", "left") &&
               !tb::canMoveInto(Preset::Studio, "transport", "middle") && !tb::canMoveInto(Preset::Studio, "nope", "right"),
           "Studio: a part may stand on either side (and nowhere else)");
    expect(tb::moveInto(Preset::Studio, b, "pattern", "right", "monitor", false), "a left part dropped on the right side");
    expect(side(b, Preset::Studio, "left") == "menus,transport,capture,pins,tempo,position" && side(b, Preset::Studio, "right") == "master,pattern,monitor,windows",
           ("it lands right before the part under the line, on that side (" + side(b, Preset::Studio, "right") + ")").c_str());
    expect(tb::sectionOf(Preset::Studio, b, "pattern") == "right" && tb::find(b, "pattern")->section == "right", "the part records its side");
    expect(tb::moveInto(Preset::Studio, b, "windows", "left", "menus", false) && side(b, Preset::Studio, "left") == "windows,menus,transport,capture,pins,tempo,position",
           "a right part dropped before the first part of the left side");
    expect(tb::moveInto(Preset::Studio, b, "master", "left", "", false) && side(b, Preset::Studio, "left") == "windows,menus,transport,capture,pins,tempo,position,master",
           "no anchor: the end of the other side");
    expect(tb::moveBeside(Preset::Studio, b, "pattern", "monitor", true) && side(b, Preset::Studio, "right") == "monitor,pattern",
           "a moved part then reorders inside its new side");
    expect(tb::step(Preset::Studio, b, "master", -1) && side(b, Preset::Studio, "left") == "windows,menus,transport,capture,pins,tempo,master,position",
           "the up / down steps work inside its new side");
    // Saved and read back: the order and the sides; a part back on its own side names none.
    const tb::Model m{b, {}};
    const std::string text = tb::toJson(Preset::Studio, m);
    expect(text.find("\"section\":\"right\"") != std::string::npos && text.find("\"section\":\"left\"") != std::string::npos, "the saved bar names the sides");
    const tb::Model back = tb::fromJson(Preset::Studio, text);
    expect(back == m && side(back.bar, Preset::Studio, "right") == "monitor,pattern", "a bar with moved parts round-trips");
    tb::Bar c = back.bar;
    expect(tb::moveInto(Preset::Studio, c, "pattern", "left", "position", true) && tb::find(c, "pattern")->section.empty(), "moved back home: no side named");
    // Every part on one side: the other is empty, and a part can go back onto it.
    tb::Bar e = tb::defaults(Preset::Studio);
    for (const char* id : {"master", "monitor", "windows"}) expect(tb::moveInto(Preset::Studio, e, id, "left", "", false), (std::string("all to the left: ") + id).c_str());
    expect(side(e, Preset::Studio, "right").empty() && side(e, Preset::Studio, "left") == "menus,transport,capture,pins,tempo,position,pattern,master,monitor,windows",
           "the right side can be left empty");
    expect(tb::moveInto(Preset::Studio, e, "menus", "right", "", false) && side(e, Preset::Studio, "right") == "menus", "a part dropped on an empty side");
    const tb::Bar e2 = tb::barFromJson(Preset::Studio, tb::barJson(e));
    expect(e2 == e, "an empty side round-trips");
    // Old saved bars (no sides) load as before; a side that is not allowed, or unknown, is ignored.
    const tb::Bar old = tb::barFromJson(Preset::Studio, R"([{"id":"pattern"},{"id":"menus"},{"id":"master"}])");
    expect(ids(old) == "pattern,menus,transport,capture,pins,tempo,position,master,monitor,windows" && tb::find(old, "pattern")->section.empty(), "an older bar loads unchanged");
    const tb::Bar bad = tb::barFromJson(Preset::Studio, R"([{"id":"windows","section":"middle"},{"id":"menus","section":"left"}])");
    expect(bad == tb::defaults(Preset::Studio), ("an unknown side, or its own side named, gives its own side (" + ids(bad) + ")").c_str());
    // Reset: the defaults (no sides).
    expect(tb::defaults(Preset::Studio) == tb::barFromJson(Preset::Studio, ""), "Reset gives the bar as designed");
    // The Tracker: no free sides; its parts keep their groups.
    tb::Bar t = tb::defaults(Preset::Tracker);
    expect(!tb::moveInto(Preset::Tracker, t, "pins", "header", "", false), "Tracker: nothing moves");
  }
  // ---- K-499: extra parts a person adds ----
  {
    auto kinds = [](Preset p, const tb::Bar& b) {
      std::string s;
      for (const tb::PartInfo* i : tb::addable(p, b)) s += (s.empty() ? "" : ",") + std::string(i->id);
      return s;
    };
    auto side = [](const tb::Bar& b, Preset p, const char* sec) {
      std::string s;
      for (const tb::Part* x : tb::sectionParts(p, b, sec)) s += (s.empty() ? "" : ",") + x->id + (x->shown ? "" : "-");
      return s;
    };
    // None is on a bar as designed; each layout offers them.
    expect(kinds(Preset::Studio, tb::defaults(Preset::Studio)) == "space,flex,chord", "Studio: space, flexible space, chord (its output is the monitor)");
    expect(kinds(Preset::Tracker, tb::defaults(Preset::Tracker)) == "space,flex,chord", "Tracker: space, flexible space, chord (its menu row keeps its own meter)");
    expect(tb::part(Preset::Studio, tb::outputPart(Preset::Studio)) && tb::part(Preset::Studio, "monitor")->number == 0, "Studio: its output meter has a level number, off");
    expect(std::string(tb::outputPart(Preset::Tracker)).empty() && !tb::part(Preset::Tracker, tb::kOutput), "Tracker: no output part");
    for (Preset p : {Preset::Studio, Preset::Tracker}) {
      expect(!tb::find(tb::defaults(p), tb::kChord) && !tb::find(tb::defaults(p), tb::kSpace) && !tb::find(tb::defaults(p), tb::kFlex), "the chord readout and the spaces are off by default");
    }
    expect(!tb::find(tb::defaults(Preset::Studio), "monitor")->number, "Studio: the monitor shows no level number by default");
    // Spaces repeat; the others stand once.
    tb::Bar b = tb::defaults(Preset::Studio);
    expect(tb::add(Preset::Studio, b, tb::kSpace) == "space", "a space added");
    expect(tb::add(Preset::Studio, b, tb::kSpace) == "space:2" && tb::add(Preset::Studio, b, tb::kSpace) == "space:3", "more spaces: their own ids");
    expect(tb::add(Preset::Studio, b, tb::kFlex) == "flex" && tb::add(Preset::Studio, b, tb::kFlex).empty(), "one flexible space");
    expect(tb::add(Preset::Studio, b, tb::kChord) == "chord" && tb::add(Preset::Studio, b, tb::kChord).empty(), "one chord readout");
    expect(tb::add(Preset::Studio, b, "monitor").empty() && tb::add(Preset::Studio, b, "nope").empty() && tb::add(Preset::Studio, b, "space:5").empty(),
           "a designed part, an unknown one or a copy's id cannot be added");
    expect(side(b, Preset::Studio, "left") == "menus,transport,capture,pins,tempo,position,pattern,space,space:2,space:3,flex,chord", "added at the end of their side");
    expect(kinds(Preset::Studio, b) == "space", "only a space can still be added");
    for (int i = 0; i < 10; ++i) tb::add(Preset::Studio, b, tb::kSpace);
    int spaces = 0;
    for (const tb::Part& x : b.parts) spaces += tb::baseId(x.id) == tb::kSpace ? 1 : 0;
    expect(spaces == tb::kMaxCopies && kinds(Preset::Studio, b).empty(), "spaces are capped");
    expect(tb::baseId("space:7") == "space" && tb::baseId("space") == "space" && tb::baseId("a:b") == "a:b" && tb::baseId("x:") == "x:", "a copy's kind");
    // Moved, to the other side too, and beside a part.
    tb::Bar c = tb::defaults(Preset::Studio);
    tb::add(Preset::Studio, c, tb::kSpace);
    const std::string s2 = tb::add(Preset::Studio, c, tb::kSpace, "right", "windows", false);
    expect(s2 == "space:2" && side(c, Preset::Studio, "right") == "master,monitor,space:2,windows", "a space added right before a part on the other side");
    expect(tb::find(c, "space:2")->section == "right", "it records its side");
    expect(tb::moveBeside(Preset::Studio, c, "space", "transport", true) && side(c, Preset::Studio, "left") == "menus,transport,space,capture,pins,tempo,position,pattern",
           "a space moves like any part");
    expect(tb::add(Preset::Studio, c, tb::kFlex, "left", "tempo", false) == "flex" &&
               side(c, Preset::Studio, "left") == "menus,transport,space,capture,pins,flex,tempo,position,pattern",
           "a flexible space dropped between two parts");
    // Removed (a designed part is not: it is switched off).
    expect(tb::remove(Preset::Studio, c, "space") && !tb::find(c, "space") && tb::find(c, "space:2"), "one space removed, the other stays");
    expect(!tb::remove(Preset::Studio, c, "tempo") && !tb::remove(Preset::Studio, c, "space"), "a designed part, or one not there, is not removed");
    expect(tb::add(Preset::Studio, c, tb::kSpace) == "space", "the free id is taken again");
    // The output meter's level number.
    tb::Bar o = tb::defaults(Preset::Studio);
    expect(tb::setNumber(Preset::Studio, o, "monitor", true) && tb::find(o, "monitor")->number && !tb::setNumber(Preset::Studio, o, "monitor", true), "Studio: the number on");
    expect(!tb::setNumber(Preset::Studio, o, "tempo", true), "a part with no level has no number");
    // Saved per person and read back.
    {
      tb::Model m{c, {}};
      tb::setNumber(Preset::Studio, m.bar, "monitor", true);
      tb::add(Preset::Studio, m.bar, tb::kChord);
      const std::string text = tb::toJson(Preset::Studio, m);
      const tb::Model back = tb::fromJson(Preset::Studio, text);
      expect(back == m, "spaces, the flexible space, the chord readout and the number round-trip");
      expect(tb::toJson(Preset::Studio, back) == text, "the text is stable");
      expect(text.find("\"number\":true") != std::string::npos && text.find("\"space:2\"") != std::string::npos, "the number and the copies are named in the text");
      const tb::Bar older = tb::barFromJson(Preset::Studio, R"([{"id":"menus"},{"id":"tempo","number":true}])");
      expect(older == tb::defaults(Preset::Studio), "an older bar gets no extra parts, and a number only where there is a level");
      const tb::Bar junk = tb::barFromJson(Preset::Studio, R"([{"id":"space:1"},{"id":"space:99"},{"id":"flex:2"},{"id":"space:2"},{"id":"space:2"}])");
      expect(side(junk, Preset::Studio, "left") == "menus,transport,capture,pins,tempo,position,pattern,space:2", "only good copies of a repeatable part are kept, once");
    }
    // Studio and the Tracker: each extra part goes in, saves and comes back.
    for (Preset p : {Preset::Studio, Preset::Tracker}) {
      tb::Model m{tb::defaults(p), {}};
      std::string got;
      for (const char* k : {tb::kSpace, tb::kSpace, tb::kFlex, tb::kChord, tb::kOutput}) {
        if (std::string(k) == tb::kOutput) {  // (no such part to add: Studio's is on its bar, the others have none)
          expect(tb::add(p, m.bar, k).empty(), (std::string(layout::id(p)) + ": no output part to add").c_str());
          continue;
        }
        const std::string id = tb::add(p, m.bar, k);
        expect(!id.empty(), (std::string(layout::id(p)) + ": " + k + " added").c_str());
        got += id + ",";
      }
      if (p == Preset::Studio) tb::setNumber(p, m.bar, "monitor", true);
      const tb::Model back = tb::fromJson(p, tb::toJson(p, m));
      expect(back == m, (std::string(layout::id(p)) + ": the added parts round-trip (" + got + ")").c_str());
      expect(tb::shown(back.bar, tb::kChord) && tb::shown(back.bar, "space:2") && tb::shown(back.bar, tb::kFlex) && (p != Preset::Studio || tb::find(back.bar, "monitor")->number),
             (std::string(layout::id(p)) + ": the added parts are shown").c_str());
    }
    // The Tracker: on its menu row.
    tb::Bar t = tb::defaults(Preset::Tracker);
    tb::add(Preset::Tracker, t, tb::kChord);
    expect(side(t, Preset::Tracker, "menurow") == "chord" && side(t, Preset::Tracker, "header") == "pins", "Tracker: on its menu row");
    // A narrow window: the chord readout leaves with the first group; spaces never leave.
    tb::Bar n = tb::defaults(Preset::Studio);
    tb::add(Preset::Studio, n, tb::kChord);
    tb::add(Preset::Studio, n, tb::kSpace);
    std::string order;
    for (const auto& g : tb::leaveOrder(Preset::Studio, n)) order += (order.empty() ? "" : ";") + join(g);
    expect(order == "chord;monitor;master;capture,pins,windows;position;pattern;menus;tempo", "Studio: the chord readout leaves a narrow window first");
  }
  return finish();
}
