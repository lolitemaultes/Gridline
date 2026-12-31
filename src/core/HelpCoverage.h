// Gridline - K-482 H9 (HELP_PLAN 5.7): help coverage, the numbers of the developer Coverage view. Every path the
// app names (the static registry and the live templates of help/live_paths.tsv) is counted in its area (its window,
// or "cmd" for commands) by how its help is found: its own topic (the exact id), a shared topic (its template, a
// numbered {n} topic, or for a window's plugin control its plugin's parameter topic), only its control type's
// topic, or nothing. The same rules and numbers as tools/help/check_help.py --coverage (a test compares them).
#pragma once
#include <string>
#include <vector>

#include "core/GsfHelp.h"

namespace gl::gsf::help {

// One row of help/live_paths.tsv: a template the running app named, its kind ("item", "container", …) and the
// control type its library widget tagged it with ("" when none).
struct LivePath {
  std::string tmpl, kind, type;
};
std::vector<LivePath> readLivePaths(const std::string& tsvText);

enum class Covered { Own, Template, TypeOnly, Missing };

struct AreaCoverage {
  std::string area;
  int paths = 0, own = 0, shared = 0, typeOnly = 0, missing = 0;
};

struct Gap {
  std::string path, area;
  Covered how = Covered::Missing;  // TypeOnly or Missing
};

struct Coverage {
  std::vector<AreaCoverage> areas;  // sorted by area
  std::vector<Gap> gaps;            // sorted by path
  AreaCoverage total;               // area "" : the sums
};

// The area a path is counted in: its first segment ("mixer/strips/…" -> "mixer"); "cmd:file.save" -> "cmd".
std::string areaOf(const std::string& path);

// `registryPaths`: every static registry path (gsf::registry()); `live`: the live templates (containers are not
// counted, as check_help).
Coverage coverage(const TopicSet& topics, const std::vector<std::string>& registryPaths, const std::vector<LivePath>& live);

// A header, then one TSV line per area: "area\tpaths\town\ttemplate\ttype only\tmissing" (as check_help --coverage).
std::string coverageTsv(const Coverage& c);

}  // namespace gl::gsf::help
