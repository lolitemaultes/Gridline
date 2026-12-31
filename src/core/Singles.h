// Gridline — K-484: single-plugin files of Gridline Suite and Suite Mini. Every plugin is its own
// file per format (Plasma.clap, Plasma.vst3, Plasma.component) with the same identity as in the
// one-bundle suites (core/PluginSuite.h). src/packs/singles.manifest lists them, one line each:
//
//   <type> <suite id> <group> <file> <uses>
//
//   type   gl.<name>
//   group  the registry group whose code makes the plugin (a pack, or "builtin": src/engine and
//          the built-in editors of src/app); packs::groupOfType gives it at run time
//   file   the file name without extension: the words of the plugin's name ("Hi-hat" -> HiHat)
//   uses   the groups of the plugins it creates itself, comma separated ("all" = every group),
//          or "-" for none
//
// "#" starts a comment; blank lines are skipped.
#pragma once
#include <string>
#include <vector>

namespace gl::singles {

struct Line {
  std::string type, suite, group, file;
  std::vector<std::string> uses;
};

// Lines in order; `err` (when given) gets the first malformed line ("" when none).
std::vector<Line> parseManifest(const std::string& text, std::string* err = nullptr);
// A plugin's file name from its display name.
std::string fileName(const std::string& pluginName);

}  // namespace gl::singles
