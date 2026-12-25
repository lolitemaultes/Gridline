// Gridline K-473: plugin health record and the auto-sandbox decision (PluginHealth.h).
#include "PluginHealth.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include "../core/I18n.h"
#include "../core/Json.h"
#include "../core/Log.h"
#include "../core/Project.h"
#include "GridlineVersion.h"
#include "HostedPlugins.h"
#include "PluginPrefs.h"

namespace fs = std::filesystem;

namespace gl::host::health {

namespace {

constexpr size_t kMaxEvents = 20;
constexpr int64_t kKeepSeconds = 90LL * 24 * 3600;
constexpr size_t kMaxProcessed = 200;
// A report older than this is history only: it is recorded, but moves or asks about nothing (the first
// start of a build with plugin safety finds every older report; the plugin may be fixed since).
constexpr int64_t kActSeconds = 14LL * 24 * 3600;

struct Store {
  std::mutex mu;
  std::string file;
  std::map<std::string, Record> records;
  std::vector<std::string> processed;  // report file names already read here
  std::map<std::string, int> session;  // crashes in its own process, this run
};
Store& store() {
  static auto* s = new Store;  // never destroyed
  return *s;
}

int64_t unixNow() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

Json jbool(bool b) {
  Json j;
  j.type = Json::Type::Bool;
  j.boolean = b;
  return j;
}

void save(const Store& s) {
  if (s.file.empty()) return;
  Json j = Json::makeObject();
  j.object["version"] = Json::makeNumber(1);
  Json plugins = Json::makeObject();
  for (const auto& [type, r] : s.records) {
    Json o = Json::makeObject();
    o.object["name"] = Json::makeString(r.name);
    Json ev = Json::makeArray();
    for (const Event& e : r.events) {
      Json x = Json::makeObject();
      x.object["time"] = Json::makeNumber(static_cast<double>(e.time));
      x.object["kind"] = Json::makeString(e.kind);
      if (!e.what.empty()) x.object["what"] = Json::makeString(e.what);
      x.object["report"] = Json::makeString(e.report);
      if (!e.pluginVersion.empty()) x.object["pluginVersion"] = Json::makeString(e.pluginVersion);
      x.object["gridline"] = Json::makeString(e.gridlineVersion);
      x.object["ownProcess"] = jbool(e.inOwnProcess);
      ev.array.push_back(std::move(x));
    }
    o.object["events"] = std::move(ev);
    if (r.movedSince) {
      Json m = Json::makeObject();
      m.object["since"] = Json::makeNumber(static_cast<double>(r.movedSince));
      m.object["version"] = Json::makeString(r.movedVersion);
      m.object["what"] = Json::makeString(r.movedWhat);
      if (!r.updateAsked.empty()) m.object["askedVersion"] = Json::makeString(r.updateAsked);
      o.object["moved"] = std::move(m);
    }
    plugins.object[type] = std::move(o);
  }
  j.object["plugins"] = std::move(plugins);
  Json done = Json::makeArray();
  for (const std::string& p : s.processed) done.array.push_back(Json::makeString(p));
  j.object["processed"] = std::move(done);
  std::error_code ec;
  fs::create_directories(fs::u8path(s.file).parent_path(), ec);
  writeFileAtomic(s.file, jsonStringify(j, 1));
}

void prune(Record& r, int64_t now) {
  r.events.erase(std::remove_if(r.events.begin(), r.events.end(), [&](const Event& e) { return now - e.time > kKeepSeconds; }), r.events.end());
  if (r.events.size() > kMaxEvents) r.events.erase(r.events.begin(), r.events.end() - static_cast<long>(kMaxEvents));
}

std::string readAll(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

bool isProgramModule(const std::string& m) {
  std::string l = m;
  std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return l == "gridline-app" || l == "gridline-app.exe" || l == "gridline" || l == "gridline.exe";
}

}  // namespace

// ---- the decision ----
bool ownWindowFromSandbox() {
#if defined(__APPLE__) || defined(__linux__)
  return true;
#else
  return false;
#endif
}

Action decide(Signal s, const Facts& f, AskWhy* why) {
  AskWhy w = AskWhy::None;
  Action a = Action::Nothing;
  if (s == Signal::None || f.builtIn || f.embedded || f.inOwnProcess || f.disabled) {
    a = Action::Nothing;
  } else if (f.freeze) {
    a = Action::Ask, w = AskWhy::Freeze;
  } else if (s == Signal::MultiModule) {
    a = Action::Ask, w = AskWhy::Shared;
  } else if (s == Signal::ModuleName) {
    a = Action::Ask, w = AskWhy::Unsure;
  } else if (f.ara) {
    a = Action::Ask, w = AskWhy::Ara;
  } else if (!f.ownWindowFromSandbox) {
    a = Action::Ask, w = AskWhy::NoOwnWindow;
  } else if (f.keepInside) {
    a = Action::Ask, w = AskWhy::KeptInside;
  } else {
    a = Action::Auto;
  }
  if (why) *why = w;
  return a;
}

// ---- the record ----
void load(const std::string& configDir) {
  Store& s = store();
  std::lock_guard<std::mutex> lk(s.mu);
  s.file = configDir.empty() ? std::string() : (fs::u8path(configDir) / "plugin-health.json").u8string();
  s.records.clear();
  s.processed.clear();
  if (s.file.empty()) return;
  Json j;
  if (!jsonParse(readAll(fs::u8path(s.file)), j) || !j.is(Json::Type::Object)) return;
  if (const Json* p = j.find("plugins"); p && p->is(Json::Type::Object))
    for (const auto& [type, o] : p->object) {
      if (!o.is(Json::Type::Object) || type.empty()) continue;
      Record r;
      r.name = o.text("name");
      if (const Json* ev = o.find("events"); ev && ev->is(Json::Type::Array))
        for (const Json& x : ev->array) {
          if (!x.is(Json::Type::Object)) continue;
          Event e;
          e.time = static_cast<int64_t>(x.num("time"));
          e.kind = x.text("kind");
          e.what = x.text("what");
          e.report = x.text("report");
          e.pluginVersion = x.text("pluginVersion");
          e.gridlineVersion = x.text("gridline");
          const Json* op = x.find("ownProcess");
          e.inOwnProcess = op && op->is(Json::Type::Bool) && op->boolean;
          r.events.push_back(e);
        }
      if (const Json* m = o.find("moved"); m && m->is(Json::Type::Object)) {
        r.movedSince = static_cast<int64_t>(m->num("since"));
        r.movedVersion = m->text("version");
        r.movedWhat = m->text("what");
        r.updateAsked = m->text("askedVersion");
      }
      s.records[type] = std::move(r);
    }
  if (const Json* d = j.find("processed"); d && d->is(Json::Type::Array))
    for (const Json& x : d->array)
      if (x.is(Json::Type::String)) s.processed.push_back(x.str);
}

Record record(const std::string& type) {
  Store& s = store();
  std::lock_guard<std::mutex> lk(s.mu);
  auto it = s.records.find(type);
  return it == s.records.end() ? Record{} : it->second;
}

std::map<std::string, Record> records() {
  Store& s = store();
  std::lock_guard<std::mutex> lk(s.mu);
  return s.records;
}

void addEvent(const std::string& type, const std::string& name, const Event& e) {
  if (type.empty()) return;
  Store& s = store();
  std::lock_guard<std::mutex> lk(s.mu);
  Record& r = s.records[type];
  if (!name.empty()) r.name = name;
  r.events.push_back(e);
  prune(r, unixNow());
  save(s);
}

void noteMoved(const std::string& type, const std::string& version, const std::string& what) {
  Store& s = store();
  std::lock_guard<std::mutex> lk(s.mu);
  Record& r = s.records[type];
  r.movedSince = unixNow();
  r.movedVersion = version;
  r.movedWhat = what;
  save(s);
}

void clearMoved(const std::string& type) {
  Store& s = store();
  std::lock_guard<std::mutex> lk(s.mu);
  auto it = s.records.find(type);
  if (it == s.records.end() || it->second.movedSince == 0) return;
  it->second.movedSince = 0;
  it->second.movedVersion.clear();
  it->second.movedWhat.clear();
  it->second.updateAsked.clear();
  save(s);
}

int sessionCrashes(const std::string& type) {
  Store& s = store();
  std::lock_guard<std::mutex> lk(s.mu);
  auto it = s.session.find(type);
  return it == s.session.end() ? 0 : it->second;
}

void noteSessionCrash(const std::string& type) {
  Store& s = store();
  std::lock_guard<std::mutex> lk(s.mu);
  ++s.session[type];
}

// ---- old reports: module file names ----
std::vector<std::string> typesForModuleName(const std::string& moduleName) {
  std::vector<std::string> out;
  if (moduleName.empty()) return out;
  for (const auto& c : hostedClasses()) {
    if (!c || c->bundle.empty()) continue;
    std::error_code ec;
    const fs::path b = fs::u8path(c->bundle);
    if (!b.is_absolute()) continue;
    bool match = false;
    if (fs::is_directory(b, ec)) {
      // macOS bundles (Contents/MacOS), VST3 bundles elsewhere (Contents/<arch>-linux|-win), LV2 folders.
      std::vector<fs::path> dirs = {b / "Contents" / "MacOS", b};
      for (fs::directory_iterator it(b / "Contents", ec), end; !ec && it != end; it.increment(ec))
        if (it->is_directory(ec)) dirs.push_back(it->path());
      for (const fs::path& d : dirs) {
        std::error_code e2;
        for (fs::directory_iterator it(d, e2), end; !e2 && it != end && !match; it.increment(e2))
          match = it->is_regular_file(e2) && it->path().filename().u8string() == moduleName;
        if (match) break;
      }
    } else {
      match = b.filename().u8string() == moduleName;
    }
    if (match) out.push_back(c->type);
  }
  return out;
}

const char* doingWords(crash::PluginCall what) {
  switch (what) {
    case crash::PluginCall::Load: return i18n::N_("loading");
    case crash::PluginCall::Process: return i18n::N_("processing audio");
    case crash::PluginCall::SetState: return i18n::N_("loading its settings");
    case crash::PluginCall::GetState: return i18n::N_("saving its settings");
    case crash::PluginCall::EditorOpen: return i18n::N_("opening its window");
    case crash::PluginCall::EditorIdle: return i18n::N_("drawing its window");
    case crash::PluginCall::Frame: return i18n::N_("updating its values");
    case crash::PluginCall::Param: return i18n::N_("showing a value");
    case crash::PluginCall::Program: return i18n::N_("changing its program");
    case crash::PluginCall::Preset: return i18n::N_("loading a preset");
    case crash::PluginCall::Close: return i18n::N_("closing");
    case crash::PluginCall::None: break;
  }
  return "";
}

std::string blameSentence(const std::string& text) {
  const crash::PluginBlame b = crash::readPluginBlame(text);
  std::string name = b.name;
  if (b.type.empty()) {
    if (b.moduleTypes.size() != 1) return {};  // none, or a file several plugins share
    const auto c = hostedClass(b.moduleTypes[0]);
    name = c ? c->name : b.moduleTypes[0];
  }
  if (name.empty()) name = b.type;
  char buf[512];
  const char* doing = doingWords(b.what);
  if (*doing) std::snprintf(buf, sizeof buf, i18n::tr("It happened inside the plugin %s, while %s."), name.c_str(), i18n::tr(doing));
  else std::snprintf(buf, sizeof buf, i18n::tr("It happened inside the plugin %s."), name.c_str());
  return buf;
}

// ---- at the start ----
Decision decideReport(const std::string& text, const std::string& kind, bool embedded) {
  Decision d;
  d.kind = kind;
  if (kind != "crash" && kind != "freeze") return d;
  const crash::PluginBlame b = crash::readPluginBlame(text);
  Signal sig = Signal::None;
  if (!b.type.empty()) {
    sig = Signal::Certain;
    d.types = {b.type};
    d.name = b.name;
    d.what = b.what;
  } else if (!b.moduleTypes.empty()) {
    sig = b.moduleTypes.size() == 1 ? Signal::SingleModule : Signal::MultiModule;
    d.types = b.moduleTypes;
  } else {
    // An older report: the first module of the stack that is a plugin's, unless Gridline's own comes first.
    std::istringstream in(text.substr(text.find("\nstack:\n") == std::string::npos ? text.size() : text.find("\nstack:\n") + 8));
    std::string line;
    while (std::getline(in, line)) {
      if (line.size() < 3 || line[0] != ' ') break;
      if (line.size() > 2 && line.back() == '?') continue;  // a frame found by scanning: not trusted
      std::istringstream ls(line);
      std::string num, frame;
      ls >> num >> frame;
      const std::string module = frame.substr(0, frame.find('+'));
      if (module == "unknown" || module.empty()) continue;
      if (isProgramModule(module)) break;
      const std::vector<std::string> types = typesForModuleName(module);
      if (types.empty()) continue;
      // A file name alone is weaker than the module tags newer reports carry: asked, never moved by itself.
      sig = Signal::ModuleName;
      d.types = types;
      break;
    }
  }
  if (d.types.empty()) return d;
  const std::shared_ptr<const HostedClass> cls = hostedClass(d.types[0]);
  if (d.name.empty()) d.name = cls ? cls->name : d.types[0];
  Facts f;
  f.embedded = embedded;
  f.freeze = kind == "freeze";
  f.ownWindowFromSandbox = ownWindowFromSandbox();
  const PluginPrefs prefs = pluginPrefs();
  for (const std::string& t : d.types) {
    const auto c = hostedClass(t);
    f.builtIn = f.builtIn || t.rfind("gl.", 0) == 0;
    f.inOwnProcess = f.inOwnProcess || (c && c->needsBridge32) || runsInSandbox(t);
    f.ara = f.ara || (c && c->ara) || (sig == Signal::Certain && b.ara);
    f.keepInside = f.keepInside || prefs.keepInside.count(t) > 0;
    f.disabled = f.disabled || prefs.disabled.count(t) > 0;
  }
  d.action = decide(sig, f, &d.why);
  return d;
}

void applyDecision(const Decision& d, const std::string& reportName) {
  for (const std::string& t : d.types) {
    const auto c = hostedClass(t);
    Event e;
    e.time = d.time ? d.time : unixNow();
    e.kind = d.kind;
    e.what = d.what == crash::PluginCall::None ? std::string() : crash::pluginCallWord(d.what);
    e.report = reportName;
    e.pluginVersion = c ? c->version : std::string();
    e.gridlineVersion = GRIDLINE_VERSION;
    e.inOwnProcess = false;
    addEvent(t, c ? c->name : (d.types.size() == 1 ? d.name : std::string()), e);
    if (d.action == Action::Auto) {
      setAutoSandbox(t, true);
      noteMoved(t, e.pluginVersion, e.what);
      logging::info("plugins", (c ? c->name : t) + " closed Gridline last time: it runs in its own process from now on");
    }
  }
}

std::vector<Decision> processReports(const std::string& configDir, bool embedded) {
  std::vector<Decision> out;
  if (embedded) return out;
  const fs::path dir = fs::u8path(crash::reportsDir(configDir));
  std::vector<fs::path> reports;
  std::error_code ec;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string n = it->path().filename().u8string();
    if (it->path().extension() == ".txt" && (n.rfind("crash-", 0) == 0 || n.rfind("freeze-", 0) == 0)) reports.push_back(it->path());
  }
  std::sort(reports.begin(), reports.end(), [](const fs::path& a, const fs::path& b) {
    std::error_code e1, e2;
    return fs::last_write_time(a, e1) < fs::last_write_time(b, e2);
  });
  std::set<std::string> seen;
  {
    Store& s = store();
    std::lock_guard<std::mutex> lk(s.mu);
    seen.insert(s.processed.begin(), s.processed.end());
  }
  const std::string ownPid = std::to_string(crash::ownPid());
  std::vector<std::string> fresh;
  for (const fs::path& p : reports) {
    const std::string name = p.filename().u8string();
    if (seen.count(name)) continue;
    // A freeze report of a Gridline still running is its own business (it may still come back).
    if (name.rfind("freeze-", 0) == 0) {
      const size_t dash = name.rfind('-'), dot = name.rfind('.');
      const std::string pid = dash != std::string::npos && dot > dash ? name.substr(dash + 1, dot - dash - 1) : std::string();
      if (pid == ownPid || crash::processAlive(std::strtoll(pid.c_str(), nullptr, 10))) continue;
    }
    fresh.push_back(name);
    const std::string text = readAll(p);
    Decision d = decideReport(text, name.rfind("freeze-", 0) == 0 ? "freeze" : "crash", embedded);
    if (d.types.empty()) continue;
    std::error_code e3;
    const auto t = fs::last_write_time(p, e3);
    if (!e3)
      d.time = std::chrono::duration_cast<std::chrono::seconds>(
                   (t - fs::file_time_type::clock::now() + std::chrono::system_clock::now()).time_since_epoch())
                   .count();
    if (d.time > 0 && unixNow() - d.time > kActSeconds) d.action = Action::Nothing, d.why = AskWhy::None;
    applyDecision(d, name);
    if (d.action != Action::Nothing) out.push_back(d);
  }
  if (!fresh.empty()) {
    Store& s = store();
    std::lock_guard<std::mutex> lk(s.mu);
    s.processed.insert(s.processed.end(), fresh.begin(), fresh.end());
    if (s.processed.size() > kMaxProcessed) s.processed.erase(s.processed.begin(), s.processed.end() - static_cast<long>(kMaxProcessed));
    save(s);
  }
  // Two reports about the same plugin: one notice.
  std::vector<Decision> merged;
  for (Decision& d : out) {
    auto same = std::find_if(merged.begin(), merged.end(), [&](const Decision& m) { return m.types == d.types; });
    if (same == merged.end()) merged.push_back(std::move(d));
    else if (d.action == Action::Auto || same->action != Action::Auto) *same = std::move(d);
  }
  return merged;
}

// ---- K-473 S6 ----
int noteSandboxCrash(const std::string& type, const std::string& name, const std::string& pluginVersion, const std::string& what) {
  if (type.empty() || type.compare(0, 3, "gl.") == 0) return 0;
  Event e;
  e.time = unixNow();
  e.kind = "sandbox-crash";
  e.what = what;
  e.pluginVersion = pluginVersion;
  e.gridlineVersion = GRIDLINE_VERSION;
  e.inOwnProcess = true;
  addEvent(type, name, e);
  noteSessionCrash(type);
  return sessionCrashes(type);
}

bool offerTurnOff(const std::string& type) { return type.compare(0, 3, "gl.") != 0 && sessionCrashes(type) >= kTurnOffAfter; }

bool offerTryInside(const Record& r, const std::string& installedVersion) {
  return r.movedSince != 0 && !r.movedVersion.empty() && !installedVersion.empty() && installedVersion != r.movedVersion && r.updateAsked != installedVersion;
}

void noteUpdateAsked(const std::string& type, const std::string& version) {
  Store& s = store();
  std::lock_guard<std::mutex> lk(s.mu);
  auto it = s.records.find(type);
  if (it == s.records.end()) return;
  it->second.updateAsked = version;
  save(s);
}

}  // namespace gl::host::health
