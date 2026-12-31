// Gridline - K-482 H9: help coverage (see HelpCoverage.h). Mirrors tools/help/check_help.py: targets, own_topic,
// the plugin-parameter coverage rule (#52) and the type-only split.
#include "core/HelpCoverage.h"

#include <map>
#include <set>
#include <sstream>

#include "core/GsfPath.h"

namespace gl::gsf::help {

std::vector<LivePath> readLivePaths(const std::string& tsvText) {
  std::vector<LivePath> out;
  std::istringstream in(tsvText);
  std::string line;
  for (int i = 0; std::getline(in, line); ++i) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    std::vector<std::string> cols;
    for (size_t at = 0;;) {
      const size_t tab = line.find('\t', at);
      cols.push_back(line.substr(at, tab == std::string::npos ? std::string::npos : tab - at));
      if (tab == std::string::npos) break;
      at = tab + 1;
    }
    if (i == 0 || cols.size() < 3) continue;  // (the header)
    out.push_back({cols[0], cols[2], cols.size() > 7 ? cols[7] : std::string()});
  }
  return out;
}

std::string areaOf(const std::string& path) {
  // the first segment, brackets kept whole ("fxEditor[#mixer:*/slot:*]/params/x" -> "fxEditor[#mixer:*/slot:*]")
  size_t end = 0;
  for (int depth = 0; end < path.size(); ++end) {
    if (path[end] == '[') ++depth;
    else if (path[end] == ']') --depth;
    else if (path[end] == '/' && depth == 0) break;
  }
  const std::string first = path.substr(0, end);
  if (first.find('[') == std::string::npos)
    if (const size_t colon = first.find(':'); colon != std::string::npos) return first.substr(0, colon);
  return first;
}

namespace {

// check_help's own_topic: the exact id, the path's template, or a numbered topic matching the path
const Topic* ownTopic(const TopicSet& ts, const std::string& path) {
  if (const Topic* t = ts.find(path)) return t;
  if (const Topic* t = ts.find(templateOf(path))) return t;
  for (const std::string& id : ts.ids())
    if (id.find("{n}") != std::string::npos && matchesNumbered(id, path)) return ts.find(id);
  return nullptr;
}

}  // namespace

Coverage coverage(const TopicSet& topics, const std::vector<std::string>& registryPaths, const std::vector<LivePath>& live) {
  const std::set<std::string> registered(registryPaths.begin(), registryPaths.end());
  std::set<std::string> pluginTypes;
  for (const std::string& p : registryPaths)
    if (p.rfind("plugin[", 0) == 0)
      if (const size_t e = p.find(']'); e != std::string::npos) pluginTypes.insert(p.substr(7, e - 7));
  std::map<std::string, std::string> types;  // live template -> control type
  std::set<std::string> targets = registered;
  for (const LivePath& l : live) {
    if (l.kind != "container") targets.insert(l.tmpl);
    if (!l.type.empty()) types[l.tmpl] = l.type;
  }
  // the numbered topics, once (ownTopic scans them per path)
  auto covered = [&](const std::string& p) {
    if (ownTopic(topics, p)) return true;
    if (p.rfind("plugin[", 0) == 0 || p.find("/params/") == std::string::npos) return false;
    for (const std::string& ty : pluginTypes) {  // #52: a window's plugin control, by its plugin's parameter topic
      std::string alias = pluginParamAlias(p, ty);
      const size_t key = alias.rfind('[');
      if (!alias.empty() && alias.back() == ']' && key != std::string::npos && key > alias.rfind('/')) alias.resize(key);
      if (registered.count(alias) && ownTopic(topics, alias)) return true;
    }
    return false;
  };
  std::map<std::string, AreaCoverage> rows;
  Coverage out;
  for (const std::string& p : targets) {
    const std::string area = areaOf(p);
    AreaCoverage& r = rows[area];
    r.area = area;
    ++r.paths;
    Covered how;
    if (topics.find(p)) how = Covered::Own;
    else if (covered(p)) how = Covered::Template;
    else if (auto ty = types.find(p); ty != types.end() && topics.find("type:" + ty->second)) how = Covered::TypeOnly;
    else how = Covered::Missing;
    switch (how) {
      case Covered::Own: ++r.own; break;
      case Covered::Template: ++r.shared; break;
      case Covered::TypeOnly: ++r.typeOnly; break;
      case Covered::Missing: ++r.missing; break;
    }
    if (how == Covered::TypeOnly || how == Covered::Missing) out.gaps.push_back({p, area, how});
  }
  for (auto& [area, r] : rows) {
    out.areas.push_back(r);
    out.total.paths += r.paths, out.total.own += r.own, out.total.shared += r.shared, out.total.typeOnly += r.typeOnly, out.total.missing += r.missing;
  }
  return out;
}

std::string coverageTsv(const Coverage& c) {
  std::string out = "area\tpaths\town\ttemplate\ttype only\tmissing\n";
  for (const AreaCoverage& r : c.areas)
    out += r.area + '\t' + std::to_string(r.paths) + '\t' + std::to_string(r.own) + '\t' + std::to_string(r.shared) + '\t' +
           std::to_string(r.typeOnly) + '\t' + std::to_string(r.missing) + '\n';
  return out;
}

}  // namespace gl::gsf::help
