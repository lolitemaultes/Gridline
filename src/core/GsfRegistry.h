// Gridline — K-482 H1 (GSF step 0): the static path registry. Everything that has a name before the app
// draws anything: windows and bars (the homes table), commands (the keymap), built-in plugins and their
// parameters (the plugin catalog), settings (the settings store). Elements drawn at run time (controls,
// menu rows, repeated items) are reported live by the app and checked against this registry's windows.
//
// Data and ids only: nothing here changes what is drawn. Help topics (H3) and GSF overrides key on these
// paths; tests address elements by them.
#pragma once
#include <string>
#include <vector>

namespace gl::gsf {

enum class EntryKind { Window, Bar, Command, Plugin, Param, Setting, Count };
const char* kindName(EntryKind k);  // "window", "bar", …

struct Entry {
  EntryKind kind;
  std::string path;      // the exact path ("mixer", "cmd:file.save", "plugin[gl.plasma]/params/filter1Freq")
  std::string tmpl;      // a shared template when one applies ("plugin[gl.slicer]/params/slice{n}Pitch"), else empty
  std::string source;    // the id it comes from: homes item "B5", keymap id, plugin type, param index, store key
  std::string label;     // English label from the source (for dumps and the audit, never part of a path)
  int index = -1;        // parameter index (Param) — the id automation and projects store
};

// The registry, built once from the core tables (stable order: kind, then source order).
const std::vector<Entry>& registry();
const Entry* find(const std::string& path);
// Entries whose path or template equals `key`, for a help topic key or a test (templates return every copy).
std::vector<const Entry*> lookup(const std::string& key);

// The parameter's path for a plugin type and index ("" when the type or index is unknown).
std::string paramPath(const std::string& pluginType, int index);
// The window path for a homes-table stable window name ("Mixer" -> "mixer"; "" when unknown).
std::string windowPath(const std::string& stableName);

// Dumps the registry, one entry per line: kind \t path \t template \t source \t label. Golden-friendly.
std::string dumpTsv();

}  // namespace gl::gsf
