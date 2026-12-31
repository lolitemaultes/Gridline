// Gridline - K-475 A6: the accessibility tree's model (see A11y.h).
#include "A11y.h"
#include <cctype>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace gl::a11y {

const char* roleName(Role r) {
  switch (r) {
    case Role::Unknown: return "unknown";
    case Role::App: return "app";
    case Role::Window: return "window";
    case Role::Pane: return "pane";
    case Role::MenuBar: return "menuBar";
    case Role::Menu: return "menu";
    case Role::MenuItem: return "menuItem";
    case Role::Group: return "group";
    case Role::Button: return "button";
    case Role::Toggle: return "toggle";
    case Role::Checkbox: return "checkbox";
    case Role::Radio: return "radio";
    case Role::ComboBox: return "comboBox";
    case Role::Slider: return "slider";
    case Role::TextField: return "textField";
    case Role::List: return "list";
    case Role::ListItem: return "listItem";
    case Role::TreeItem: return "treeItem";
    case Role::Grid: return "grid";
    case Role::GridCell: return "gridCell";
    case Role::Tab: return "tab";
    case Role::TabList: return "tabList";
    case Role::Label: return "label";
    case Role::Progress: return "progress";
    case Role::Status: return "status";
    case Role::Image: return "image";
  }
  return "unknown";
}

bool interactive(Role r) {
  switch (r) {
    case Role::App: case Role::Window: case Role::Pane: case Role::MenuBar: case Role::Group: case Role::List:
    case Role::TabList: case Role::Label: case Role::Progress: case Role::Status: case Role::Image:
      return false;
    default:
      return true;
  }
}

std::string stateText(uint16_t s) {
  static const struct {
    uint16_t bit;
    const char* word;
  } kWords[] = {{state::Focused, "focused"},   {state::Pressed, "pressed"},   {state::Checked, "checked"},
                {state::Selected, "selected"}, {state::Disabled, "disabled"}, {state::Expanded, "expanded"},
                {state::Collapsed, "collapsed"}, {state::Checkable, "checkable"}};
  std::string out;
  for (const auto& w : kWords)
    if (s & w.bit) out += (out.empty() ? "" : " ") + std::string(w.word);
  return out;
}

const char* nameFromText(NameFrom f) {
  switch (f) {
    case NameFrom::Explicit: return "widget";
    case NameFrom::Label: return "label";
    case NameFrom::Hint: return "hint";
    case NameFrom::Path: return "path";
    case NameFrom::None: break;
  }
  return "none";
}

int Tree::depth(int i) const {
  int d = 0;
  while (i >= 0 && i < static_cast<int>(nodes.size()) && nodes[static_cast<size_t>(i)].parent >= 0) {
    i = nodes[static_cast<size_t>(i)].parent;
    ++d;
  }
  return d;
}

namespace {
std::string trim(std::string s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}
}  // namespace

std::string labelText(const char* label) {
  if (!label) return {};
  const char* end = std::strstr(label, "##");
  return trim(end ? std::string(label, static_cast<size_t>(end - label)) : std::string(label));
}

std::string firstSentence(const std::string& hint) {
  size_t end = hint.size();
  for (size_t i = 0; i < hint.size(); ++i) {
    const char c = hint[i];
    if (c == '\n' || c == ';') {
      end = i;
      break;
    }
    // "Metronome (Ctrl+M)", "Search files · filters: ...": the name is before the aside
    if (i > 0 && hint[i - 1] == ' ' && (c == '(' || hint.compare(i, 2, "\xC2\xB7") == 0)) {
      end = i;
      break;
    }
    if (c == '.' && (i + 1 == hint.size() || hint[i + 1] == ' ')) {
      end = i;
      break;
    }
    // "Undo / right-click: redo": the name is the left click's
    if (hint.compare(i, 15, " / right-click:") == 0) {
      end = i;
      break;
    }
  }
  while (end > 1 && hint[end - 1] == '.') --end;  // "Blur..." opens the tool named Blur
  return trim(hint.substr(0, end));
}

bool isCodeId(const std::string& label) {
  return !label.empty() && label.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos;
}

bool unnamed(const Node& n) { return n.name.empty() || (n.nameFrom == NameFrom::Label && n.labelHidden && isCodeId(n.name)); }

double stepWithin(double v, double step, double lo, double hi) {
  const double to = v + step;
  return to < lo || to > hi ? v : to;
}

std::string personName(const std::string& name, const std::string& nobody, const std::string& you) {
  const std::string& who = name.find_first_not_of(" \t") == std::string::npos ? nobody : name;
  return you.empty() ? who : who + " (" + you + ")";
}

std::string buttonName(const char* label, const char* hint) {
  const std::string l = labelText(label);
  int letters = 0;
  bool sign = false;
  for (size_t i = 0; i < l.size(); ++i) {
    const char ch = l[i];
    const unsigned char u = static_cast<unsigned char>(ch);
    if (u == 0xE2) {  // U+2000..2FFF: a star, an arrow, a bullet
      i += 2;
      continue;
    }
    letters += (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || u >= 0x80;  // any other script is words
    sign = sign || ch == '<' || ch == '>';
  }
  return hint && *hint && (sign || letters < 3) ? firstSentence(hint) : l;
}

void resolveName(Node& n, const std::string& explicitName, const std::string& label, const std::string& hint) {
  const std::string first = firstSentence(hint);
  if (!explicitName.empty()) {
    n.name = explicitName;
    n.nameFrom = NameFrom::Explicit;
  } else if (!label.empty() && !(isCodeId(label) && !first.empty())) {  // an invisible button's id is no name while it has a hint
    n.name = label;
    n.nameFrom = NameFrom::Label;
  } else if (!first.empty()) {
    n.name = first;
    n.nameFrom = NameFrom::Hint;
  } else {
    n.name.clear();
    n.nameFrom = NameFrom::None;
  }
  const std::string h = trim(hint);
  if (!h.empty() && h != n.name && !(n.nameFrom == NameFrom::Hint && (h == first || h == first + "."))) n.desc = h;
}

Role roleFromType(const char* t) {
  if (!t) return Role::Unknown;
  const std::string s(t);
  auto starts = [&](const char* p) { return s.rfind(p, 0) == 0; };
  if (starts("knob.") || starts("fader.") || s == "slider") return Role::Slider;
  if (s == "button.toggle") return Role::Toggle;
  if (s == "button.segmented" || s == "choice.segmented") return Role::Radio;
  if (starts("button.") || s == "pad") return Role::Button;
  if (s == "choice.dropdown") return Role::ComboBox;
  if (s == "choice.list") return Role::List;
  if (starts("field.")) return Role::TextField;
  if (starts("meter.")) return Role::Progress;
  if (starts("lamp.")) return Role::Status;
  if (starts("canvas.")) return Role::Grid;
  if (starts("pointEditor.") || s == "keyboard") return Role::Group;
  if (s == "row.list") return Role::ListItem;
  if (s == "row.tree") return Role::TreeItem;
  if (s == "row.menu" || s == "row.check") return Role::MenuItem;
  if (s == "row.submenu") return Role::Menu;
  return Role::Unknown;
}

Role roleFromStatus(const ItemStatus& s) {
  // in a popup or the menu bar, ImGui's menu rows (BeginMenu opens, MenuItem is always checkable); other
  // items there (a popup's buttons and fields) keep their own role
  if ((s.inMenuBar || s.inMenu) && s.openable) return Role::Menu;
  if ((s.inMenuBar || s.inMenu) && s.checkable) return Role::MenuItem;
  if (s.tab) return Role::Tab;
  if (s.checkable) return Role::Checkbox;
  if (s.openable) return Role::TreeItem;
  if (s.inputable) return Role::TextField;
  return Role::Button;
}

PathKind pathKind(const std::string& path) {
  std::string seg = path.substr(path.rfind('/') == std::string::npos ? 0 : path.rfind('/') + 1);
  if (const size_t k = seg.find('['); k != std::string::npos) seg.resize(k);
  if (const size_t k = seg.find('~'); k != std::string::npos) seg.resize(k);
  auto ends = [&](const char* suf) {
    const size_t n = std::strlen(suf);
    return seg.size() >= n && seg.compare(seg.size() - n, n, suf) == 0;
  };
  auto starts = [&](const char* pre) { return seg.rfind(pre, 0) == 0; };
  if (seg == "keyboard") return {Role::Group, "Keyboard"};
  const bool verb = starts("reset") || starts("next") || starts("previous") || starts("prev") || starts("flip") || starts("custom");
  if (seg == "graph" || ends("Graph")) return {Role::Image, "Graph"};
  if (seg == "scope" || ends("Scope")) return {Role::Image, "Scope"};
  if (ends("Spectrum") || seg == "spectrum") return {Role::Image, "Spectrum"};
  if (ends("History")) return {Role::Image, "History"};
  if (ends("Readout")) return {Role::Image, "Readout"};
  if (seg == "display" || ends("Display") || ends("View")) return {Role::Image, "Display"};
  if (verb) return {};
  if (seg == "curve" || ends("Curve")) return {Role::Image, "Curve"};
  if (seg == "wave" || seg == "waveform" || ends("Wave") || ends("wave") || ends("Waveform")) return {Role::Image, "Waveform"};
  return {};
}

std::string stableId(const std::string& window, const std::string& path, uint32_t imId) {
  if (!path.empty()) return path;
  char hex[16];
  std::snprintf(hex, sizeof hex, "%08x", static_cast<unsigned>(imId));
  return window + "/#" + hex;
}

void uniqueIds(Tree& t) {
  std::unordered_map<std::string, int> count;
  count.reserve(t.nodes.size());
  for (Node& n : t.nodes) {
    const int c = ++count[n.id];
    if (c > 1) n.id += "~" + std::to_string(c);
  }
}

Coverage coverage(const Tree& t) {
  Coverage c;
  c.nodes = static_cast<int>(t.nodes.size());
  for (const Node& n : t.nodes) {
    if (!interactive(n.role)) continue;
    ++c.interactive;
    if (n.name.empty()) ++c.unnamed;
    else ++c.named;
  }
  return c;
}

Tree filtered(const Tree& t, const Filter& f) {
  const size_t n = t.nodes.size();
  std::vector<char> keep(n, 0);
  // the window each node belongs to: its ancestor whose parent is the root (or itself)
  auto windowOf = [&](size_t i) -> const Node& {
    size_t cur = i;
    while (t.nodes[cur].parent >= 0 && t.nodes[static_cast<size_t>(t.nodes[cur].parent)].parent >= 0) cur = static_cast<size_t>(t.nodes[cur].parent);
    return t.nodes[cur];
  };
  size_t taken = 0;
  for (size_t i = 0; i < n; ++i) {
    const Node& nd = t.nodes[i];
    if (!f.window.empty() && (nd.parent < 0 || windowOf(i).id != f.window)) continue;
    const bool ctl = interactive(nd.role);
    if ((f.interactiveOnly || f.unnamedOnly) && !ctl) continue;
    if (f.unnamedOnly && !nd.name.empty()) continue;
    if (f.limit && taken >= f.limit) break;
    ++taken;
    for (int p = static_cast<int>(i); p >= 0 && !keep[static_cast<size_t>(p)]; p = t.nodes[static_cast<size_t>(p)].parent) keep[static_cast<size_t>(p)] = 1;
  }
  Tree out;
  std::vector<int> map(n, -1);
  for (size_t i = 0; i < n; ++i) {
    if (!keep[i]) continue;
    Node c = t.nodes[i];
    c.parent = c.parent >= 0 ? map[static_cast<size_t>(c.parent)] : -1;
    map[i] = out.add(std::move(c));
  }
  return out;
}

namespace {
std::string flat(const std::string& s) {
  std::string o = s;
  for (char& c : o)
    if (c == '\t' || c == '\n' || c == '\r') c = ' ';
  return o;
}
std::string num(float v) {
  char b[32];
  std::snprintf(b, sizeof b, "%.0f", static_cast<double>(v));
  return b;
}
}  // namespace

std::string toTsv(const Tree& t) {
  const Coverage c = coverage(t);
  std::string out = "# a11y nodes=" + std::to_string(c.nodes) + " interactive=" + std::to_string(c.interactive) +
                    " named=" + std::to_string(c.named) + " unnamed=" + std::to_string(c.unnamed) + "\n";
  for (size_t i = 0; i < t.nodes.size(); ++i) {
    const Node& n = t.nodes[i];
    out += std::to_string(t.depth(static_cast<int>(i))) + "\t" + flat(n.id) + "\t" + roleName(n.role) + "\t" + flat(n.name) + "\t" +
           flat(n.value) + "\t" + stateText(n.states) + "\t" + flat(n.desc) + "\t" + num(n.x0) + "," + num(n.y0) + "," + num(n.x1) +
           "," + num(n.y1) + "\n";
  }
  return out;
}

Json toJson(const Tree& t) {
  Json root = Json::makeObject();
  const Coverage c = coverage(t);
  Json cov = Json::makeObject();
  cov.object["nodes"] = Json::makeNumber(c.nodes);
  cov.object["interactive"] = Json::makeNumber(c.interactive);
  cov.object["named"] = Json::makeNumber(c.named);
  cov.object["unnamed"] = Json::makeNumber(c.unnamed);
  root.object["coverage"] = cov;
  Json arr = Json::makeArray();
  arr.array.reserve(t.nodes.size());
  for (const Node& n : t.nodes) {
    Json j = Json::makeObject();
    j.object["id"] = Json::makeString(n.id);
    j.object["role"] = Json::makeString(roleName(n.role));
    j.object["name"] = Json::makeString(n.name);
    if (!n.value.empty()) j.object["value"] = Json::makeString(n.value);
    if (!n.desc.empty()) j.object["description"] = Json::makeString(n.desc);
    if (!n.shortcut.empty()) j.object["shortcut"] = Json::makeString(n.shortcut);
    if (n.states) j.object["states"] = Json::makeString(stateText(n.states));
    if (n.nameFrom != NameFrom::None) j.object["nameFrom"] = Json::makeString(nameFromText(n.nameFrom));
    if (n.hasRange) {
      Json r = Json::makeObject();
      r.object["min"] = Json::makeNumber(n.min);
      r.object["max"] = Json::makeNumber(n.max);
      r.object["step"] = Json::makeNumber(n.step);
      j.object["range"] = r;
    }
    Json rect = Json::makeArray();
    for (float v : {n.x0, n.y0, n.x1, n.y1}) rect.array.push_back(Json::makeNumber(static_cast<double>(static_cast<int>(v))));
    j.object["rect"] = rect;
    j.object["parent"] = Json::makeNumber(n.parent);
    arr.array.push_back(std::move(j));
  }
  root.object["nodes"] = arr;
  return root;
}

bool Announcer::push(const std::string& text, double now, bool assertive, double repeatGap) {
  const std::string t = trim(text);
  if (t.empty()) return false;
  if (!q_.empty() && q_.back().text == t && now - q_.back().time < repeatGap) return false;
  Announcement a;
  a.seq = ++seq_;
  a.text = t;
  a.assertive = assertive;
  a.time = now;
  q_.push_back(std::move(a));
  while (q_.size() > cap_) q_.pop_front();
  return true;
}

std::vector<Announcement> Announcer::since(uint64_t seq) const {
  std::vector<Announcement> out;
  for (const Announcement& a : q_)
    if (a.seq > seq) out.push_back(a);
  return out;
}

Announcer& announcer() {
  static Announcer a(32);
  return a;
}

TransportSay transportChange(bool wasPlaying, bool wasRecording, bool playing, bool recording) {
  if (recording && !wasRecording) return TransportSay::Recording;
  if (!playing && wasPlaying) return TransportSay::Stopped;
  if (playing && (!wasPlaying || (wasRecording && !recording))) return TransportSay::Playing;
  return TransportSay::None;
}

}  // namespace gl::a11y
