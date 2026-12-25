// Gridline — what the built-in editors put on the plugin header (pui::HeaderParts), as constant tables.
//
// K-484: a pack's editor registers its parts with a static object (pui::HeaderPartsReg). Such an object runs at
// start-up, so the linker keeps every editor it names: each single-plugin file held the built-in editors of twenty
// other plugins that way. The built-in editors name theirs in a table per file instead, reached only through
// packs::builtinHeaderParts (RegistryUi.cpp), which a file without the built-in group leaves out.
#pragma once
#include <cstddef>
#include <string>
#include "PluginUI.h"

namespace gl::pui {

struct HeaderPartsEntry {
  const char* type;
  HeaderPartsFn fn;
};

template <size_t N>
HeaderPartsFn findParts(const HeaderPartsEntry (&table)[N], const std::string& type) {
  for (const HeaderPartsEntry& e : table)
    if (type == e.type) return e.fn;
  return nullptr;
}

}  // namespace gl::pui

namespace gl::packs {
// The parts of a built-in editor; nullptr for the packs' types and for an editor that adds nothing.
pui::HeaderPartsFn builtinHeaderParts(const std::string& type);
}  // namespace gl::packs
