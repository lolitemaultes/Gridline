// Gridline - K-482 H9: the help writers' tools (HelpDev.h). Developer runs only; reads the source tree's help/.
#include "HelpDev.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "App.h"
#include "GsfLive.h"
#include "HelpCard.h"
#include "HelpWindow.h"
#include "Theme.h"
#include "Widgets.h"
#include "core/GsfPath.h"
#include "core/GsfRegistry.h"
#include "core/HelpCoverage.h"

namespace gl::helpdev {
namespace fs = std::filesystem;
const char* const kEditorPage = "page:editor";
namespace help = gsf::help;

bool enabled() {
  static const bool on = [] {
    const char* e = std::getenv("GRIDLINE_DEV_HELP");
    return e && *e && std::strcmp(e, "0") != 0;
  }();
  return on;
}

std::string helpDir(const App& a) {
  std::error_code ec;
  if (const char* e = std::getenv("GRIDLINE_DEV_HELP_DIR"); e && *e)  // (tests: a copy, never the tree's own)
    return fs::is_regular_file(fs::path(e) / "live_paths.tsv", ec) ? std::string(e) : std::string();
  if (a.assetsDir.empty()) return {};
  const fs::path dir = fs::path(a.assetsDir).parent_path() / "help";
  return fs::is_regular_file(dir / "live_paths.tsv", ec) ? dir.string() : std::string();
}

namespace {

struct Editor {
  bool open = false;
  bool isNew = false;
  std::string id, file, saved;  // saved: the last "Saved to …" or error line
  char kind[24] = {}, type[48] = {}, title[160] = {}, summary[400] = {}, actions[200] = {}, statusLine[240] = {}, hint[200] = {}, keywords[300] = {},
       tags[200] = {}, related[400] = {}, fileBuf[200] = {}, body[8192] = {};
  int param = -1;
  std::string since, status, see, commands, issue;  // kept as read
};

struct State {
  bool loaded = false;
  std::string dir;
  help::TopicSet ts;  // the tree's topics, as the editor and the coverage read them
  help::Coverage cov;
  Editor ed;
  char filter[96] = {};
  bool gapsOnly = true;
  std::string open;  // the area whose gaps are listed
};
State& st() {
  static State s;
  return s;
}

void load(App& a) {
  State& s = st();
  s.dir = helpDir(a);
  s.loaded = true;
  s.cov = help::Coverage{};
  s.ts = help::TopicSet{};
  if (s.dir.empty()) return;
  help::TopicSet& ts = s.ts;
  ts.loadDir(s.dir);
  std::ifstream in(fs::path(s.dir) / "live_paths.tsv", std::ios::binary);
  std::stringstream buf;
  buf << in.rdbuf();
  std::vector<std::string> paths;
  for (const auto& e : gsf::registry()) paths.push_back(e.path);
  s.cov = help::coverage(ts, paths, help::readLivePaths(buf.str()));
}

// own, shared, type only, missing: the bar's four parts
ImU32 partColour(int part) {
  const auto& P = theme::pal();
  switch (part) {
    case 0: return P.accent;
    case 1: return theme::mix(P.accent, P.surface600, 0.45f);
    case 2: return theme::mix(P.textDim, P.surface600, 0.3f);
    default: return P.danger;
  }
}

void bar(ImDrawList* dl, ImVec2 p, float w, float h, const help::AreaCoverage& r) {
  const auto& P = theme::pal();
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), P.surface800, 2.0f);
  if (r.paths <= 0) return;
  const int parts[4] = {r.own, r.shared, r.typeOnly, r.missing};
  float x = p.x;
  for (int i = 0; i < 4; ++i) {
    const float pw = w * static_cast<float>(parts[i]) / static_cast<float>(r.paths);
    if (pw > 0.0f) dl->AddRectFilled(ImVec2(x, p.y), ImVec2(std::min(p.x + w, x + pw), p.y + h), partColour(i));
    x += pw;
  }
}

std::string counts(const help::AreaCoverage& r) {
  char b[160];
  std::snprintf(b, sizeof b, "%d paths: %d own, %d shared, %d type only, %d missing", r.paths, r.own, r.shared, r.typeOnly, r.missing);
  return b;
}

bool contains(const std::string& text, const char* needle) {
  if (!*needle) return true;
  std::string a = text, b = needle;
  std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  std::transform(b.begin(), b.end(), b.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return a.find(b) != std::string::npos;
}

}  // namespace

std::string describeCoverage() {
  const State& s = st();
  if (!s.loaded || s.dir.empty()) return "coverage not loaded";
  const help::AreaCoverage& t = s.cov.total;
  char b[200];
  std::snprintf(b, sizeof b, "coverage paths %d own %d template %d type only %d missing %d areas %zu gaps %zu", t.paths, t.own, t.shared, t.typeOnly,
                t.missing, s.cov.areas.size(), s.cov.gaps.size());
  return b;
}

void coveragePage(App& a) {
  State& s = st();
  if (!s.loaded) load(a);
  const auto& P = theme::pal();
  ImGui::PushFont(a.fontBold, theme::kFontTitle);
  ImGui::TextUnformatted("Help coverage");
  ImGui::PopFont();
  if (s.dir.empty()) {
    ImGui::TextWrapped("The app is not running from a source tree: help/live_paths.tsv beside assets/ was not found.");
    return;
  }
  ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.textDim));
  ImGui::TextWrapped("How every named path finds its help, per area (the numbers of check_help --coverage). Developer runs only.");
  ImGui::PopStyleColor();
  ImGui::Dummy(ImVec2(0, theme::kS1));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  {  // the whole tree
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    bar(dl, p, w, 10.0f, s.cov.total);
    ImGui::Dummy(ImVec2(w, 10.0f));
    ImGui::TextUnformatted(counts(s.cov.total).c_str());
    gsf::live::item("total");
  }
  {  // the key
    const char* names[4] = {"own topic", "shared topic", "type only", "missing"};
    for (int i = 0; i < 4; ++i) {
      if (i) ImGui::SameLine(0, theme::kS3);
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const float fh = ImGui::GetFontSize();
      dl->AddRectFilled(ImVec2(p.x, p.y + fh * 0.25f), ImVec2(p.x + fh * 0.5f, p.y + fh * 0.75f), partColour(i), 2.0f);
      ImGui::Dummy(ImVec2(fh * 0.5f + 4.0f, fh));
      ImGui::SameLine(0, 0);
      ImGui::TextUnformatted(names[i]);
    }
  }
  ImGui::Dummy(ImVec2(0, theme::kS1));
  ImGui::SetNextItemWidth(std::min(260.0f, ImGui::GetContentRegionAvail().x * 0.5f));
  ImGui::InputTextWithHint("##covfilter", "Filter areas or paths", s.filter, sizeof s.filter);
  gsf::live::item("filter");
  ImGui::SameLine(0, theme::kS2);
  if (ui::TextButton(s.gapsOnly ? "Areas with gaps" : "Every area", s.gapsOnly)) s.gapsOnly = !s.gapsOnly;
  gsf::live::item("gapsOnly");
  ImGui::SameLine(0, theme::kS2);
  if (ui::TextButton("Refresh")) load(a);
  gsf::live::item("refresh");
  ImGui::Dummy(ImVec2(0, theme::kS1));
  // the areas, the most missing first
  std::vector<const help::AreaCoverage*> rows;
  for (const help::AreaCoverage& r : s.cov.areas) {
    if (s.gapsOnly && r.typeOnly + r.missing == 0) continue;
    bool match = contains(r.area, s.filter);
    if (!match)
      for (const help::Gap& g : s.cov.gaps)
        if (g.area == r.area && contains(g.path, s.filter)) {
          match = true;
          break;
        }
    if (match) rows.push_back(&r);
  }
  std::stable_sort(rows.begin(), rows.end(), [](const help::AreaCoverage* x, const help::AreaCoverage* y) {
    return x->typeOnly + x->missing > y->typeOnly + y->missing;
  });
  const float rowH = 22.0f;
  for (const help::AreaCoverage* r : rows) {
    ImGui::PushID(r->area.c_str());
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool click = ImGui::InvisibleButton("##area", ImVec2(w, rowH));
    gsf::live::item("area");
    if (ImGui::IsItemHovered()) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + rowH), P.surface800, 4.0f), ui::Hint(counts(*r));
    if (click) s.open = s.open == r->area ? std::string() : r->area;
    const float nameW = std::min(260.0f, w * 0.45f), barW = std::max(40.0f, w - nameW - 70.0f);
    theme::textEllipsis(dl, a.fontMono, theme::kFontCaption, ImVec2(p.x + 4, theme::textTop(a.fontMono, theme::kFontCaption, p.y, rowH)), nameW - 8, P.text,
                        r->area.c_str());
    bar(dl, ImVec2(p.x + nameW, p.y + rowH * 0.5f - 4.0f), barW, 8.0f, *r);
    char gaps[32];
    std::snprintf(gaps, sizeof gaps, "%d / %d", r->typeOnly + r->missing, r->paths);
    dl->AddText(a.fontMono, theme::kFontCaption, ImVec2(p.x + nameW + barW + 8, theme::textTop(a.fontMono, theme::kFontCaption, p.y, rowH)), P.textDim, gaps);
    if (s.open == r->area) {  // its gaps, one path a line
      for (const help::Gap& g : s.cov.gaps) {
        if (g.area != r->area || !contains(g.path, s.filter)) continue;
        ImGui::Indent(theme::kS3);
        ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(g.how == help::Covered::Missing ? P.text : P.textDim));
        // (a developer tool's row: a status word and a GSF path, not interface text to translate)
        const std::string row = std::string(g.how == help::Covered::Missing ? "missing    " : "type only  ") + g.path + "##" + g.path;
        if (ImGui::Selectable(row.c_str()))
          openEditor(a, g.path), helpwindow::open(kEditorPage);  // write its topic
        gsf::live::item("gap");
        ImGui::PopStyleColor();
        ImGui::Unindent(theme::kS3);
      }
    }
    ImGui::PopID();
  }
}

// ---- the topic editor ----
namespace {

void put(char* buf, size_t cap, const std::string& v) {
  std::snprintf(buf, cap, "%s", v.c_str());
}
std::string joinList(const std::vector<std::string>& v) {
  std::string out;
  for (size_t i = 0; i < v.size(); ++i) out += (i ? ", " : "") + v[i];
  return out;
}
std::vector<std::string> splitList(const std::string& v) {  // "a, b[x, y]/c" -> {"a", "b[x, y]/c"}
  std::vector<std::string> out;
  std::string cur;
  int depth = 0;
  for (char c : v) {
    if (c == '[') ++depth;
    if (c == ']') --depth;
    if (c == ',' && depth == 0) {
      while (!cur.empty() && cur.front() == ' ') cur.erase(cur.begin());
      while (!cur.empty() && cur.back() == ' ') cur.pop_back();
      if (!cur.empty()) out.push_back(cur);
      cur.clear();
    } else {
      cur += c;
    }
  }
  while (!cur.empty() && cur.front() == ' ') cur.erase(cur.begin());
  while (!cur.empty() && cur.back() == ' ') cur.pop_back();
  if (!cur.empty()) out.push_back(cur);
  return out;
}

// the topic the fields hold
help::Topic edited() {
  const Editor& e = st().ed;
  help::Topic t;
  t.id = e.id, t.kind = e.kind, t.type = e.type, t.title = e.title, t.summary = e.summary, t.actions = e.actions, t.statusLine = e.statusLine;
  t.hint = e.hint, t.keywords = splitList(e.keywords), t.tags = splitList(e.tags), t.related = splitList(e.related), t.body = e.body;
  t.param = e.param, t.since = e.since, t.status = e.status, t.issue = e.issue, t.see = splitList(e.see), t.commands = splitList(e.commands);
  while (!t.body.empty() && (t.body.back() == '\n' || t.body.back() == ' ')) t.body.pop_back();
  return t;
}

// where a new topic is written: beside the topic with the longest common id prefix, else help/windows/<area>.gsfhelp
std::string fileFor(const help::TopicSet& ts, const std::string& id) {
  size_t best = 0;
  std::string file;
  for (const std::string& other : ts.ids()) {
    size_t n = 0;
    while (n < id.size() && n < other.size() && id[n] == other[n]) ++n;
    if (n > best) best = n, file = ts.find(other)->file;
  }
  if (best >= 4) return file;
  std::string area = id.substr(0, id.find_first_of("/[:"));
  return "windows/" + (area.empty() ? std::string("misc") : area) + ".gsfhelp";
}

std::string guessKind(const std::string& id) {
  if (id.rfind("cmd:", 0) == 0) return "command";
  if (id.rfind("type:", 0) == 0) return "type";
  if (id.rfind("plugin[", 0) == 0 && id.find("/params/") != std::string::npos) return "pluginParam";
  if (id.find("/menu") != std::string::npos) return "menuRow";
  return id.find('/') == std::string::npos ? "window" : "control";
}

}  // namespace

void openEditor(App& a, const std::string& idOrPath) {
  State& s = st();
  if (!s.loaded) load(a);
  Editor& e = s.ed;
  e = Editor{};
  e.open = true;
  const help::Topic* t = s.ts.find(idOrPath);
  if (!t) t = s.ts.own(idOrPath);
  if (t) {
    e.id = t->id, e.file = t->file;
    put(e.kind, sizeof e.kind, t->kind), put(e.type, sizeof e.type, t->type), put(e.title, sizeof e.title, t->title);
    put(e.summary, sizeof e.summary, t->summary), put(e.actions, sizeof e.actions, t->actions), put(e.statusLine, sizeof e.statusLine, t->statusLine);
    put(e.hint, sizeof e.hint, t->hint), put(e.keywords, sizeof e.keywords, joinList(t->keywords)), put(e.tags, sizeof e.tags, joinList(t->tags));
    put(e.related, sizeof e.related, joinList(t->related)), put(e.body, sizeof e.body, t->body);
    e.param = t->param, e.since = t->since, e.status = t->status, e.issue = t->issue, e.see = joinList(t->see), e.commands = joinList(t->commands);
  } else {  // a new topic for the path's template
    e.isNew = true;
    e.id = gsf::templateOf(idOrPath);
    e.file = fileFor(s.ts, e.id);
    e.status = "draft";
    put(e.kind, sizeof e.kind, guessKind(e.id));
    put(e.title, sizeof e.title, helpcard::text::nameOf(e.id));
  }
  put(e.fileBuf, sizeof e.fileBuf, e.file);
}

bool setField(const std::string& field, const std::string& value) {
  Editor& e = st().ed;
  if (!e.open) return false;
  struct F {
    const char* name;
    char* buf;
    size_t cap;
  } const fields[] = {{"kind", e.kind, sizeof e.kind},         {"type", e.type, sizeof e.type},           {"title", e.title, sizeof e.title},
                      {"summary", e.summary, sizeof e.summary}, {"actions", e.actions, sizeof e.actions}, {"statusline", e.statusLine, sizeof e.statusLine},
                      {"hint", e.hint, sizeof e.hint},         {"keywords", e.keywords, sizeof e.keywords}, {"tags", e.tags, sizeof e.tags},
                      {"related", e.related, sizeof e.related}, {"body", e.body, sizeof e.body},       {"file", e.fileBuf, sizeof e.fileBuf}};
  for (const F& f : fields)
    if (field == f.name) return put(f.buf, f.cap, value), true;
  return false;
}

std::vector<std::string> editorChecks() {
  const help::Topic t = edited();
  std::vector<std::string> out = help::topicChecks(t, st().ts);
  help::TopicSet probe;  // the file's own rules (kinds, statuses, front matter)
  if (!probe.parseText(help::formatTopic(t), "edit"))
    for (const help::ParseError& pe : probe.errors()) out.push_back(pe.message);
  const std::string f = st().ed.fileBuf;
  if (f.empty() || f.find("..") != std::string::npos || f.size() < 9 || f.compare(f.size() - 8, 8, ".gsfhelp") != 0)
    out.push_back("The file must be a .gsfhelp path inside help/.");
  return out;
}

bool save(App& a, std::string* message) {
  State& s = st();
  Editor& e = s.ed;
  if (!e.open || s.dir.empty()) return false;
  const std::vector<std::string> checks = editorChecks();
  if (!checks.empty()) {
    e.saved = "Not saved: " + checks.front();
    if (message) *message = e.saved;
    return false;
  }
  const fs::path path = fs::path(s.dir) / std::string(e.fileBuf);
  std::string text;
  {
    std::ifstream in(path, std::ios::binary);
    std::stringstream buf;
    buf << in.rdbuf();
    text = buf.str();
  }
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  const std::string out = help::putTopic(text, e.id, help::formatTopicLike(edited(), help::topicBlock(text, e.id)));  // (an edit keeps its lines)
  {
    std::ofstream o(path, std::ios::binary | std::ios::trunc);
    o << out;
    if (!o) {
      e.saved = "Not saved: cannot write help/" + std::string(e.fileBuf);
      if (message) *message = e.saved;
      return false;
    }
  }
  const std::string id = e.id;
  load(a);                          // the coverage and the topics, from the files
  gsf::live::setTopics(s.ts);       // the card and the hints show it at once
  openEditor(a, id);
  s.ed.saved = "Saved to help/" + s.ed.file + " (run tools/help/help_build.py for assets/help/help.json)";
  if (message) *message = s.ed.saved;
  return true;
}

std::string describeEditor() {
  const Editor& e = st().ed;
  if (!e.open) return "editor closed";
  return "editor " + e.id + " | " + (e.isNew ? "new" : "existing") + " | " + e.fileBuf + " | checks " + std::to_string(editorChecks().size()) +
         (e.saved.empty() ? "" : " | " + e.saved);
}

void editorPage(App& a) {
  State& s = st();
  if (!s.loaded) load(a);
  Editor& e = s.ed;
  const auto& P = theme::pal();
  ImGui::PushFont(a.fontBold, theme::kFontTitle);
  ImGui::TextUnformatted("Topic editor");
  ImGui::PopFont();
  if (s.dir.empty()) {
    ImGui::TextWrapped("The app is not running from a source tree: help/ beside assets/ was not found.");
    return;
  }
  if (!e.open) {
    ImGui::TextWrapped("Open a topic with Edit on its page, or a gap on the Help coverage page.");
    return;
  }
  ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.textDim));
  ImGui::TextUnformatted((std::string(e.isNew ? "New topic " : "Topic ") + e.id).c_str());
  ImGui::PopStyleColor();
  const float full = ImGui::GetContentRegionAvail().x, leftW = std::floor((full - theme::kS4) * 0.55f);
  ImGui::BeginChild("##edfields", ImVec2(leftW, 0), ImGuiChildFlags_AutoResizeY);
  {
    gsf::live::Scope part("fields");
    auto line = [&](const char* label, const char* id, char* buf, size_t cap) {
      ImGui::TextUnformatted(label);
      ImGui::SetNextItemWidth(-1);
      ImGui::InputText(id, buf, cap);
      gsf::live::item(id + 2);
    };
    line("Title", "##title", e.title, sizeof e.title);
    char n[48];
    std::snprintf(n, sizeof n, "Summary (%d of 90)", static_cast<int>(std::strlen(e.summary)));
    line(n, "##summary", e.summary, sizeof e.summary);
    line("Actions (status line, after the summary)", "##actions", e.actions, sizeof e.actions);
    line("Kind", "##kind", e.kind, sizeof e.kind);
    line("Type (a control type, for type topics)", "##type", e.type, sizeof e.type);
    line("Keywords (comma separated)", "##keywords", e.keywords, sizeof e.keywords);
    line("Tags", "##tags", e.tags, sizeof e.tags);
    line("Related topic ids", "##related", e.related, sizeof e.related);
    line("Hint (\"runtime (why)\" when the code builds it)", "##hint", e.hint, sizeof e.hint);
    line("Status line format ({summary} {actions} {key})", "##statusline", e.statusLine, sizeof e.statusLine);
    ImGui::TextUnformatted("Body (blank line between paragraphs, [[id]] links, **bold**)");
    ImGui::InputTextMultiline("##body", e.body, sizeof e.body, ImVec2(-1, 180));
    gsf::live::item("body");
    line("File (inside help/)", "##file", e.fileBuf, sizeof e.fileBuf);
    const std::vector<std::string> checks = editorChecks();
    ImGui::Dummy(ImVec2(0, theme::kS1));
    if (ui::PrimaryButton("Save", 0.0f, nullptr, checks.empty())) save(a, nullptr);
    gsf::live::item("save");
    ImGui::SameLine(0, theme::kS2);
    if (ui::TextButton("Revert")) openEditor(a, e.id);
    gsf::live::item("revert");
    if (!e.saved.empty()) {
      ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(e.saved.rfind("Saved", 0) == 0 ? P.textDim : P.danger));
      ImGui::TextWrapped("%s", e.saved.c_str());
      ImGui::PopStyleColor();
    }
  }
  ImGui::EndChild();
  ImGui::SameLine(0, theme::kS4);
  ImGui::BeginChild("##edpreview", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY);
  {
    gsf::live::Scope part("preview");
    const help::Topic t = edited();
    const std::vector<std::string> checks = editorChecks();
    helpcard::text::caption(checks.empty() ? "CHECKS: NONE" : "CHECKS");
    for (const std::string& c : checks) {
      ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.danger));
      ImGui::TextWrapped("%s", c.c_str());
      ImGui::PopStyleColor();
    }
    helpcard::text::caption("THE CARD");
    const ImVec2 c0 = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->ChannelsSplit(2);
    ImGui::GetWindowDrawList()->ChannelsSetCurrent(1);
    const float wrapAt = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - theme::kS2;  // (a margin on the right too)
    ImGui::Indent(theme::kS2);
    ImGui::PushTextWrapPos(wrapAt);
    ImGui::Dummy(ImVec2(0, theme::kS1));
    ImGui::PushFont(a.fontBold, theme::kFontTitle);
    ImGui::TextWrapped("%s", t.title.c_str());
    ImGui::PopFont();
    if (!t.summary.empty()) ImGui::TextWrapped("%s", helpcard::text::keepUnits(t.summary).c_str());
    ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.textDim));
    helpcard::text::bodyText(s.ts, t, !t.summary.empty());
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, theme::kS1));
    ImGui::PopTextWrapPos();
    ImGui::Unindent(theme::kS2);
    ImGui::GetWindowDrawList()->ChannelsSetCurrent(0);
    ImGui::GetWindowDrawList()->AddRectFilled(c0, ImVec2(c0.x + ImGui::GetContentRegionAvail().x, ImGui::GetCursorScreenPos().y), theme::popupBg(P), 6.0f);
    ImGui::GetWindowDrawList()->ChannelsMerge();
    helpcard::text::caption("STATUS LINE");
    ImGui::TextWrapped("%s", gsf::live::statusLine(t).c_str());
    helpcard::text::caption("F1 SHOWS");
    std::string chain = t.title + " (this topic)";
    if (!t.type.empty())
      if (const help::Topic* ty = s.ts.find("type:" + t.type)) chain += ", then " + ty->title;
    ImGui::TextWrapped("%s", chain.c_str());
  }
  ImGui::EndChild();
}

}  // namespace gl::helpdev
