// Gridline — K-482 H1 (GSF step 0): the one path grammar for every element, help topic and test.
//
//   window/part/…/control              segments camelCase, never labels, never translated
//   strip[#mixer:3]                     a repeated item, by stable id (kind:id; ids may nest: #mixer:3/fx:2)
//   strip[#mixer:*]                     a template: any id of that kind
//   plugin[gl.plasma]/params/filter1Freq  a keyed segment whose key is a type id (no '#')
//   plugin[gl.slicer]/params/slice{n}Pitch  a parameter template for numbered copies (pad{n}Layer{m}On: two numbers)
//   cmd:file.save · type:knob.bipolar · block:meterBank/peak   prefixed keys for things that are not elements
//   card[~toast:12]                     a transient key (CANON v3.5, B1): an item with no id of its own (a
//                                       notification, a note), keyed by what identifies it this session; valid
//                                       for live paths, F1 and scripted tests, never in anything saved
//
// Pure data: no ImGui, no app state. The registry (GsfRegistry.h) and the live reporting (app) build on it.
#pragma once
#include <string>
#include <vector>

namespace gl::gsf {

struct Segment {
  std::string name;  // camelCase ("strip", "pan", "filter1Freq", "slice{n}Pitch")
  std::string key;   // inside [...] without the brackets: "#mixer:3", "#mixer:*", "~toast:12", "gl.plasma"; empty when none
  bool operator==(const Segment& o) const { return name == o.name && key == o.key; }
};

struct Path {
  std::string prefix;  // "", "cmd", "type", "block"
  std::vector<Segment> segs;
  // prefix "cmd"/"type" keep their dotted rest whole in `rest` (cmd:file.save); segs empty then.
  std::string rest;
  bool operator==(const Path& o) const { return prefix == o.prefix && segs == o.segs && rest == o.rest; }
};

// Parses `text`; on failure returns false and sets *err (when given) to a one-line reason.
bool parse(const std::string& text, Path& out, std::string* err = nullptr);
std::string format(const Path& p);
// parse + every rule; the canonical form round-trips (format(parse(s)) == s).
bool valid(const std::string& text, std::string* err = nullptr);

// True when the path holds a transient key ([~kind:key]): fine on screen and in tests, refused in saved data.
bool transient(const std::string& path);
// valid() and not transient: may be stored (overrides, layouts, blocks, topic ids). A transient template
// ([~kind:*]) may be stored: it names every such item, not one.
bool savable(const std::string& path, std::string* err = nullptr);

// The template of a concrete path: every "#kind:id" / "~kind:key" key becomes "#kind:*" / "~kind:*".
std::string templateOf(const std::string& path);
// True when `path` is covered by `pattern` (equal, or `pattern` has '*' ids where `path` has ids).
bool matches(const std::string& pattern, const std::string& path);
// The parent path (drops the last segment; "" for a single segment or a prefixed key).
std::string parentOf(const std::string& path);

// camelCase segment from English words: "Filter 1 Freq" -> "filter1Freq", "Top bar (menus…)" -> "topBar".
// Text in parentheses is dropped; any character other than ASCII letters and digits splits words.
std::string camel(const std::string& words);

}  // namespace gl::gsf
