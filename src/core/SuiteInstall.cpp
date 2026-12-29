// Gridline - Gridline Suite and Suite Mini plugins for other music programs (SuiteInstall.h).
#include "SuiteInstall.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include "GridlineVersion.h"
#include "I18n.h"
#include "Platform.h"
#include "PluginSuite.h"
#include "Settings.h"
#include "Singles.h"

namespace fs = std::filesystem;

namespace gl::suite {

namespace {

bool present(const fs::path& p) {
  std::error_code ec;
  return fs::exists(p, ec) || fs::is_symlink(p, ec);
}

#if defined(_WIN32)
fs::path envPath(const char* name) {
  const char* v = std::getenv(name);
  return v && *v ? fs::u8path(v) : fs::path();
}
#endif

std::string thisVersion(const std::string& v) { return v.empty() ? std::string(GRIDLINE_VERSION) : v; }

// The formats this computer's hosts load, and the folder each goes in.
std::vector<std::pair<std::string, std::string>> formatsAt(const Places& at) {
  std::vector<std::pair<std::string, std::string>> out = {{"vst3", at.vst3}, {"clap", at.clap}};
  if (!at.au.empty()) out.emplace_back("component", at.au);
  return out;
}
const std::vector<std::string>& systemFor(const Places& at, const std::string& fmt) {
  return fmt == "vst3" ? at.systemVst3 : fmt == "clap" ? at.systemClap : at.systemAu;
}

std::string fileOf(const Member& m) { return singles::fileName(m.name); }

// The older one-file copies of a suite in this user's folders: "<suite>.<ext>" in the plug-in folder
// (as an older Gridline copied it) or in the suite's folder (as an older all-plugins zip had it).
std::vector<fs::path> oldBundlesOf(const Suite& s, const Places& at) {
  std::vector<fs::path> out;
  for (const auto& [fmt, dir] : formatsAt(at)) {
    if (dir.empty()) continue;
    const std::string name = std::string(s.name) + "." + fmt;
    for (const fs::path& p : {fs::u8path(dir) / fs::u8path(name), fs::u8path(dir) / fs::u8path(s.name) / fs::u8path(name)})
      if (present(p)) out.push_back(p);
  }
  return out;
}

bool appendLine(const std::string& path, const std::string& line) {
  std::error_code ec;
  fs::create_directories(fs::u8path(path).parent_path(), ec);
  std::ofstream f(fs::u8path(path), std::ios::binary | std::ios::app);
  f << line << "\n";
  return static_cast<bool>(f);
}

// Renames a file, bundle or link to end in .gridline-old (-2, -3... while that name is taken), which hosts
// do not load; never deletes or overwrites anything.
bool moveAside(const fs::path& p, const Places& at, std::vector<std::string>& out, std::string* err) {
  const std::string base = p.u8string() + ".gridline-old";
  fs::path to = fs::u8path(base);
  for (int n = 2; present(to); ++n) to = fs::u8path(base + "-" + std::to_string(n));
  std::error_code ec;
  fs::rename(p, to, ec);
  if (ec) {
    if (err) *err = "cannot set aside " + p.u8string() + " (" + ec.message() + ")";
    return false;
  }
  appendLine(at.backups, to.u8string());
  out.push_back(to.u8string());
  return true;
}

// Undoes the last moveAside(p, ...): the file is back under its own name and off the lists. If it cannot
// be (its place is taken, no rights), it stays set aside and stays listed.
void putBack(const fs::path& p, const Places& at, std::vector<std::string>& out) {
  if (out.empty() || present(p)) return;
  std::error_code ec;
  fs::rename(fs::u8path(out.back()), p, ec);
  if (ec) return;
  std::string text, line;
  std::vector<std::string> kept;
  {
    std::ifstream f(fs::u8path(at.backups), std::ios::binary);
    while (std::getline(f, line)) kept.push_back(line);
  }
  if (!kept.empty() && kept.back() == out.back()) {
    kept.pop_back();
    for (const std::string& k : kept) text += k + "\n";
    std::ofstream(fs::u8path(at.backups), std::ios::binary | std::ios::trunc) << text;
  }
  out.pop_back();
}

// An older one-file copy, and a CLAP file's "-assets" folder.
bool setAside(const fs::path& p, const Places& at, std::vector<std::string>& out, std::string* err) {
  std::vector<fs::path> parts = {p};
  std::error_code ec;
  if (!fs::is_directory(p, ec) && p.extension() == ".clap") parts.push_back(p.parent_path() / fs::u8path(p.stem().u8string() + "-assets"));
  for (const fs::path& part : parts)
    if (present(part) && !moveAside(part, at, out, err)) return false;
  return true;
}

// Whether this Gridline still has the plugin of a receipt line: another version's may be gone from it.
bool stillHere(const Placed& x) {
  const Member* m = findMember(x.type);
  return m && m->suite == x.suite;
}

// Whether a receipt line names a place install() puts a file (download::placeIn): <this user's folder of its
// format>/<its suite's name>/<file>.<format>, or <Components>/Gridline <file>.component, with no ".." and no
// link leading out of that folder. A damaged line can name anything, another maker's plugin too.
bool placeIsOurs(const Placed& x, const Places& at) {
  const Suite* s = findSuite(x.suite);
  if (!s) return false;
  const fs::path p = fs::u8path(x.path);
  for (const fs::path& part : p)
    if (part == "..") return false;
  // (not the suite's own name: an older one-file copy, which is set aside, never deleted)
  if (p.stem().empty() || p.stem() == fs::u8path(s->name) || p.extension().u8string() != "." + x.format) return false;
  std::error_code ec;
  const fs::path parent = fs::weakly_canonical(p.parent_path(), ec);
  if (ec) return false;
  for (const auto& [fmt, dir] : formatsAt(at)) {
    if (dir.empty() || fmt != x.format) continue;
    // The plug-in folder itself may be reached another way (a linked home); the suite's folder in it may not.
    const fs::path folder = fs::weakly_canonical(fs::u8path(dir), ec);
    if (!ec && parent == folder / fs::u8path(s->name)) return true;  // (an Audio Unit there: an earlier Gridline's place)
    // Straight in Components, among other makers' files: only under the name Gridline gives this plugin (one that
    // this version no longer has: "Gridline ..."), never a suite's own name.
    if (ec || fmt != "component" || parent != folder) continue;
    const Member* m = findMember(x.type);
    const std::string name = p.filename().u8string();
    const bool suiteName = std::any_of(suites().begin(), suites().end(), [&](const Suite& o) { return p.stem() == fs::u8path(o.name); });
    if (m ? name == download::placeIn(s->name, fmt, fileOf(*m)) : name.rfind("Gridline ", 0) == 0 && !suiteName) return true;
  }
  return false;
}

// The file is, byte for byte, the one Gridline put there: its fingerprint is the receipt's.
bool provenOurs(const Placed& x, const Places& at) {
  return !x.fingerprint.empty() && placeIsOurs(x, at) && download::fingerprintOf(x.path) == x.fingerprint;
}

constexpr const char* kReceiptEnd = "# end ";  // the receipt's last line, with its number of plugins

void removeEmptySuiteFolders(const Places& at) {
  for (const Suite& s : suites())
    for (const auto& [fmt, dir] : formatsAt(at)) {
      std::error_code ec;
      const fs::path d = fs::u8path(dir) / fs::u8path(s.name);
      if (fs::is_directory(d, ec) && fs::is_empty(d, ec)) fs::remove(d, ec);
    }
}

}  // namespace

// ---------------------------------------------------------------- places

Places places() {
  Places p;
  const fs::path home = fs::u8path(platform::homeDir());
#if defined(__APPLE__)
  p.vst3 = (home / "Library" / "Audio" / "Plug-Ins" / "VST3").u8string();
  p.clap = (home / "Library" / "Audio" / "Plug-Ins" / "CLAP").u8string();
  p.au = (home / "Library" / "Audio" / "Plug-Ins" / "Components").u8string();
  p.systemVst3 = {"/Library/Audio/Plug-Ins/VST3"};
  p.systemClap = {"/Library/Audio/Plug-Ins/CLAP"};
  p.systemAu = {"/Library/Audio/Plug-Ins/Components"};
#elif defined(_WIN32)
  const fs::path local = envPath("LOCALAPPDATA");
  p.vst3 = (local / "Programs" / "Common" / "VST3").u8string();
  p.clap = (local / "Programs" / "Common" / "CLAP").u8string();
  for (const char* var : {"CommonProgramW6432", "CommonProgramFiles"})
    if (const fs::path common = envPath(var); !common.empty()) {
      p.systemVst3.push_back((common / "VST3").u8string());
      p.systemClap.push_back((common / "CLAP").u8string());
    }
#else
  p.vst3 = (home / ".vst3").u8string();
  p.clap = (home / ".clap").u8string();
  p.systemVst3 = {"/usr/lib/vst3", "/usr/local/lib/vst3", "/usr/lib64/vst3"};
  p.systemClap = {"/usr/lib/clap", "/usr/local/lib/clap", "/usr/lib64/clap"};
#endif
  if (const char* t = std::getenv("GRIDLINE_SUITE_SYSTEM_DIRS"); t && *t) {  // tests: a scratch system
    const fs::path r = fs::u8path(t);
    p.systemVst3 = {(r / "vst3").u8string()};
    p.systemClap = {(r / "clap").u8string()};
    p.systemAu = p.au.empty() ? std::vector<std::string>{} : std::vector<std::string>{(r / "components").u8string()};
  }
  const fs::path cfg = fs::u8path(Settings::defaultPath()).parent_path();
  p.receipt = (cfg / "suite-installed.txt").u8string();
  p.backups = (cfg / "suite-backups.txt").u8string();
  p.temp = (cfg / "suite-download").u8string();
  return p;
}

std::vector<std::pair<std::string, std::string>> userPluginFolders() {
  const Places p = places();
  std::vector<std::pair<std::string, std::string>> out = {{"VST3", p.vst3}, {"CLAP", p.clap}};
  if (!p.au.empty()) out.emplace_back("AU", p.au);
  return out;
}

// ---------------------------------------------------------------- the receipt

std::vector<Placed> readReceipt(const std::string& path, bool* damaged) {
  std::vector<Placed> out;
  bool bad = false, ended = false;
  std::ifstream f(fs::u8path(path), std::ios::binary);
  const bool there = static_cast<bool>(f);
  for (std::string line; std::getline(f, line);) {
    if (f.eof()) bad = true;  // (every line ends with a line break: this one was cut off)
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
    if (line.rfind(kReceiptEnd, 0) == 0) {
      ended = true;
      if (line != kReceiptEnd + std::to_string(out.size())) bad = true;
      continue;
    }
    if (line.empty() || line[0] == '#') continue;
    std::vector<std::string> c;
    std::stringstream ss(line);
    for (std::string part; std::getline(ss, part, '\t');) c.push_back(part);
    if (c.size() != 6 || std::any_of(c.begin(), c.end(), [](const std::string& x) { return x.empty(); })) {
      bad = true;
      continue;
    }
    out.push_back({c[0], c[1], c[2], c[3], c[4], c[5]});
  }
  if (damaged) *damaged = there && (bad || !ended);
  return out;
}

bool writeReceipt(const std::string& path, const std::vector<Placed>& items, std::string* err) {
  std::error_code ec;
  const fs::path p = fs::u8path(path);
  fs::create_directories(p.parent_path(), ec);
  const fs::path tmp = fs::u8path(path + ".new");  // written aside, then swapped in whole
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    f << "# Gridline: the plugin files it put in this user's plug-in folders (version, suite, plugin, format, path, fingerprint)\n";
    for (const Placed& x : items)
      f << x.version << '\t' << x.suite << '\t' << x.type << '\t' << x.format << '\t' << x.path << '\t' << (x.fingerprint.empty() ? "-" : x.fingerprint) << '\n';
    f << kReceiptEnd << items.size() << '\n';
    f.close();
    if (!f) {
      if (err) *err = "cannot write " + tmp.u8string();
      fs::remove(tmp, ec);
      return false;
    }
  }
  fs::rename(tmp, p, ec);
  if (ec) {
    if (err) *err = "cannot write " + path;
    return false;
  }
  return true;
}

// ---------------------------------------------------------------- state

const char* stateName(InstallState s) {
  switch (s) {
    case InstallState::NotInstalled: return "not installed";
    case InstallState::Outdated: return "installed, another version";
    case InstallState::Installed: return "installed";
    case InstallState::SystemInstalled: return "installed for all users";
  }
  return "";
}

InstallStatus installStatus(const std::string& suiteId, const Places& at, const std::string& version) {
  InstallStatus st;
  st.suite = suiteId;
  const Suite* s = findSuite(suiteId);
  if (!s) return st;
  st.name = s->name;
  const std::string v = thisVersion(version);
  bool other = false;
  for (const Placed& x : readReceipt(at.receipt, &st.receiptDamaged)) {
    if (x.suite != suiteId || !placeIsOurs(x, at)) continue;
    if (!present(fs::u8path(x.path))) {  // deleted by hand: removed. (Its line stays: a folder on a drive that is away comes back.)
      ++st.missing;
      continue;
    }
    st.placed.push_back(x);
    if (x.version != v && stillHere(x)) other = true;  // (one this version no longer has stays as it is)
  }
  std::set<std::string> files;
  for (const Member& m : members(suiteId)) files.insert(fileOf(m));
  // Files no list knows: there is no receipt, or an install made a whole one again after a damaged one
  // whose lines could not all be read.
  std::error_code rec;
  if (!fs::exists(fs::u8path(at.receipt), rec) || (!st.receiptDamaged && fs::exists(fs::u8path(at.receipt + ".damaged"), rec))) {
    std::set<std::string> listed;
    for (const Placed& x : st.placed) listed.insert(fs::u8path(x.path).filename().u8string());
    for (const auto& [fmt, dir] : formatsAt(at))
      for (const std::string& f : files)
        if (const fs::path p = fs::u8path(dir) / fs::u8path(download::placeIn(s->name, fmt, f));
            !dir.empty() && !listed.count(p.filename().u8string()) && present(p))
          st.unlisted.push_back(p.u8string());
  }
  for (const auto& [fmt, dir] : formatsAt(at)) {
    (void)dir;
    for (const std::string& sys : systemFor(at, fmt)) {
      const fs::path one = fs::u8path(sys) / fs::u8path(std::string(s->name) + "." + fmt);  // an older package's one-file suite
      if (present(one)) st.system.push_back(one.u8string());
      std::error_code ec;
      const fs::path folder = fs::u8path(sys) / fs::u8path(s->name);
      if (fs::is_directory(folder, ec))
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
          if (it->path().extension().u8string() == "." + fmt && files.count(it->path().stem().u8string()))
            st.system.push_back(it->path().u8string());
      if (fmt == "component")  // (straight in Components)
        for (const std::string& f : files)
          if (const fs::path p = fs::u8path(sys) / fs::u8path(download::placeIn(s->name, fmt, f)); present(p)) st.system.push_back(p.u8string());
    }
  }
  for (const fs::path& p : oldBundlesOf(*s, at)) st.oldBundles.push_back(p.u8string());
  if (!st.placed.empty())
    st.state = other ? InstallState::Outdated : InstallState::Installed;
  else if (!st.system.empty())
    st.state = InstallState::SystemInstalled;
  else
    st.state = InstallState::NotInstalled;
  return st;
}

StartupAction startupAction(const std::vector<InstallStatus>& suites, const std::string& pref) {
  bool outdated = false, any = false, old = false;
  for (const InstallStatus& st : suites) {
    outdated = outdated || st.state == InstallState::Outdated;
    any = any || st.state != InstallState::NotInstalled;
    old = old || !st.oldBundles.empty();
  }
  if (outdated) return StartupAction::Update;  // what was installed follows this version, whatever the answer
  if (any) return StartupAction::None;
  // Nothing installed: ask once ("yes" from an older Gridline that copied every plugin asks again when
  // its one-file copies are there); never download what was not ticked.
  if (pref.empty() || pref == "ask" || (old && pref != "no")) return StartupAction::Ask;
  return StartupAction::None;
}

// ---------------------------------------------------------------- installing

bool findRelease(const update::Fetcher& fetch, const std::string& version, update::Release& out, std::string* err) {
  std::string base = update::releasesUrl(false);
  const std::string latest = "/releases/latest";
  if (base.size() > latest.size() && base.compare(base.size() - latest.size(), latest.size(), latest) == 0) base.resize(base.size() - latest.size());
  const update::HttpResult r = fetch(base + "/releases/tags/v" + version);
  if (r.status == 404) {
    if (err) *err = "Gridline " + version + " has no release to download the plugins from";
    return false;
  }
  if (r.status != 200) {
    if (err) *err = r.offline ? "could not reach GitHub" : "could not read the release of Gridline " + version;
    return false;
  }
  std::vector<update::Release> list;
  if (!update::parseReleases(r.body, list) || list.empty()) {
    if (err) *err = "the release of Gridline " + version + " is not readable";
    return false;
  }
  out = list.front();
  return true;
}

void tidy(const Places& at) {
  std::error_code ec;
  const auto look = [&](const fs::path& dir, const std::string& replacedStart) {
    std::vector<fs::path> replaced, fresh;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
      const std::string name = it->path().filename().u8string();
      if (name.rfind(download::kNewPrefix, 0) == 0) fresh.push_back(it->path());
      else if (it->path().extension().u8string() == download::kOldSuffix && name.rfind(replacedStart, 0) == 0) replaced.push_back(it->path());
    }
    for (const fs::path& p : replaced) download::settleReplaced(p.u8string());
    for (const fs::path& p : fresh)
      if (const auto made = fs::last_write_time(p, ec); !ec && fs::file_time_type::clock::now() - made > std::chrono::hours(1)) fs::remove_all(p, ec);
  };
  for (const auto& [fmt, dir] : formatsAt(at)) {
    if (dir.empty()) continue;
    for (const Suite& s : suites()) look(fs::u8path(dir) / fs::u8path(s.name), std::string());
    if (fmt == "component") look(fs::u8path(dir), "Gridline ");  // (among other makers' files)
  }
}

Outcome install(const Net& net, const std::vector<Choice>& picks, const Places& at, const download::Options& opt, const std::string& version) {
  Outcome o;
  if (picks.empty()) {
    o.ok = true;
    return o;
  }
  const std::string v = thisVersion(version);
  // What to fetch, by its suite's own names.
  std::vector<download::Pick> want;
  std::set<std::string> suitesInvolved;
  for (const Choice& c : picks) {
    const Suite* s = findSuite(c.suite);
    const Member* m = findMember(c.type);
    if (!s || !m || m->suite != c.suite) {
      o.error = "Gridline has no plugin " + c.type + " in " + c.suite;
      return o;
    }
    download::Pick p;
    p.product = download::productOf(c.suite);
    p.suiteName = s->name;
    p.type = c.type;
    p.name = m->name;
    p.file = fileOf(*m);
    p.format = c.format;
    want.push_back(p);
    suitesInvolved.insert(c.suite);
  }
  update::Release rel;
  if (!findRelease(net.fetch, v, rel, &o.error)) return o;
  const download::ListResult list = download::fetchList(net.fetch, rel, net.keys);
  if (!list.ok) {
    o.error = list.error;
    return o;
  }
  download::Folders to;
  to.vst3 = at.vst3;
  to.clap = at.clap;
  to.au = at.au;
  to.temp = at.temp;
  // The receipt: written before anything is placed (one that cannot be written stops the install here),
  // then again after each plugin, so an install that stops part-way has every plugin in place on it. A
  // new line replaces an earlier one of the same plugin and format.
  bool damaged = false;
  std::vector<Placed> rec = readReceipt(at.receipt, &damaged);
  if (damaged) {  // (what can still be read is kept; the damaged one stays beside it)
    std::error_code ec;
    std::string kept = at.receipt + ".damaged";
    for (int n = 2; present(fs::u8path(kept)); ++n) kept = at.receipt + ".damaged-" + std::to_string(n);
    fs::copy_file(fs::u8path(at.receipt), fs::u8path(kept), ec);
  }
  if (!writeReceipt(at.receipt, rec, &o.error)) return o;
  tidy(at);
  download::Options with = opt;
  // Only Gridline's own file is replaced; anything else in that place is set aside first.
  std::string movedFrom;  // the place the last file was set aside from
  with.placing = [&](size_t i, const std::string& path, std::string* err) {
    if (!present(fs::u8path(path))) return true;
    for (const Placed& x : rec)
      if (x.suite == picks[i].suite && x.type == want[i].type && x.format == want[i].format && fs::u8path(x.path) == fs::u8path(path) && provenOurs(x, at)) return true;
    if (!moveAside(fs::u8path(path), at, o.setAside, err)) return false;
    movedFrom = path;
    return true;
  };
  with.notPlaced = [&](size_t, const std::string& path) {
    if (movedFrom == path) putBack(fs::u8path(path), at, o.setAside);
  };
  if (opt.placing) with.placing = [ours = with.placing, theirs = opt.placing](size_t i, const std::string& path, std::string* err) {
    return ours(i, path, err) && theirs(i, path, err);
  };
  with.placed = [&](size_t i, const std::string& path, const std::string& fingerprint, std::string* err) {
    const std::string& sid = picks[i].suite;
    // One that had another place (Audio Units): the new one is there, so the old one goes, if it is Gridline's own.
    for (const Placed& x : rec)
      if (std::error_code ec; x.suite == sid && x.type == want[i].type && x.format == want[i].format && fs::u8path(x.path) != fs::u8path(path) && provenOurs(x, at))
        fs::remove_all(fs::u8path(x.path), ec);
    rec.erase(std::remove_if(rec.begin(), rec.end(), [&](const Placed& x) { return x.suite == sid && x.type == want[i].type && x.format == want[i].format; }),
              rec.end());
    rec.push_back({v, sid, want[i].type, want[i].format, path, fingerprint});
    return writeReceipt(at.receipt, rec, err);
  };
  const download::Result r = download::install(list.archives, want, download::machineFor(update::currentTarget()), to, net.range, with);
  o.bytes = r.downloaded;
  o.installed = r.installed;
  if (!r.ok) {
    o.error = r.error;
    return o;
  }
  // The older one-file copies of these suites would show every plugin twice: set aside, never deleted.
  for (const std::string& id : suitesInvolved)
    if (const Suite* s = findSuite(id))
      for (const fs::path& p : oldBundlesOf(*s, at))
        if (!setAside(p, at, o.setAside, &o.error)) return o;
  o.ok = true;
  return o;
}

Outcome update(const Net& net, const Places& at, const download::Options& opt, const std::string& version) {
  const std::string v = thisVersion(version);
  std::vector<Choice> picks;
  for (const Placed& x : readReceipt(at.receipt))
    if (x.version != v && stillHere(x) && present(fs::u8path(x.path))) picks.push_back({x.suite, x.type, x.format});
  return install(net, picks, at, opt, v);
}

Outcome remove(const std::vector<Choice>& which, const Places& at) {
  Outcome o;
  std::error_code ec;
  bool damaged = false;
  const std::vector<Placed> all = readReceipt(at.receipt, &damaged);
  // Without a whole receipt nothing proves which files are Gridline's: none is deleted.
  if (damaged) {
    o.error = kReceiptDamaged;
    return o;
  }
  if (!fs::exists(fs::u8path(at.receipt), ec)) {
    o.error = kReceiptMissing;
    return o;
  }
  std::vector<Placed> keep;
  for (const Placed& x : all) {
    const bool chosen = which.empty() || std::any_of(which.begin(), which.end(), [&](const Choice& c) {
                          return c.suite == x.suite && c.type == x.type && c.format == x.format;
                        });
    if (!chosen) {
      keep.push_back(x);
      continue;
    }
    const fs::path p = fs::u8path(x.path);
    if (!present(p)) continue;  // deleted by hand: only its line goes
    if (!provenOurs(x, at)) {
      o.kept.push_back(x.path);  // (its line goes too: Gridline no longer counts it as its own)
      continue;
    }
    fs::remove_all(p, ec);
    if (ec) {
      o.error = "cannot remove " + x.path + " (" + ec.message() + ")";
      keep.push_back(x);
      continue;
    }
    o.removed.push_back(x.path);
  }
  removeEmptySuiteFolders(at);
  std::string err;
  if (!writeReceipt(at.receipt, keep, &err) && o.error.empty()) o.error = err;
  o.ok = o.error.empty();
  return o;
}

Outcome change(const Net& net, const std::vector<Choice>& add, const std::vector<Choice>& drop, const Places& at, const download::Options& opt,
               const std::string& version) {
  Outcome o = install(net, add, at, opt, version);
  if (!o.ok || drop.empty()) return o;
  Outcome out = remove(drop, at);
  o.ok = out.ok;
  o.error = std::move(out.error);
  o.removed = std::move(out.removed);
  o.kept = std::move(out.kept);
  return o;
}

// ---- what the app's picker and Settings show

namespace pick {

std::vector<Row> rows() {
  std::vector<Row> out;
  for (const Suite& su : suites())
    for (const Member& m : members(su.id)) out.push_back({su.id, m.type, m.name, m.category, m.instrument});
  return out;
}

std::vector<Group> groups(const std::vector<Row>& rs) {
  std::vector<Group> out;
  for (const Suite& su : suites())
    for (int kind = 0; kind < 2; ++kind) {
      const bool instrument = kind == 0;
      const size_t first = out.size();
      for (size_t i = 0; i < rs.size(); ++i) {
        const Row& r = rs[i];
        if (r.suite != su.id || r.instrument != instrument) continue;
        auto g = std::find_if(out.begin() + static_cast<std::ptrdiff_t>(first), out.end(), [&](const Group& x) { return x.category == r.category; });
        if (g == out.end()) {
          out.push_back({su.id, instrument, r.category, {}});
          g = out.end() - 1;
        }
        g->rows.push_back(i);
      }
    }
  return out;
}

std::vector<std::string> formatsHere() {
  std::vector<std::string> out;
  for (const auto& [f, dir] : userPluginFolders()) out.push_back(f == "AU" ? "component" : f == "VST3" ? "vst3" : "clap");
  return out;
}

const char* formatTitle(const std::string& f) { return f == "vst3" ? "VST3" : f == "clap" ? "CLAP" : "Audio Unit"; }

std::string megabytes(uint64_t n) {
  char buf[32];
  std::snprintf(buf, sizeof buf, n >= 10000000 ? "%.0f MB" : "%.1f MB", static_cast<double>(n) / 1e6);
  return buf;
}

std::string countLine(int picked, int total, uint64_t bytes, bool sized) {
  // (the total decides the form: "4 of 1 plugin" never happens, "1 of 160 plugins" does)
  std::string line = i18n::pluralf(total, "%d of %d plugin", "%d of %d plugins", picked, total);
  if (sized && picked > 0) line += "  \xC2\xB7  " + megabytes(bytes);
  return line;
}

std::string statusText(const InstallStatus& st) {
  using i18n::tr;
  if (st.receiptDamaged) return tr("not known");  // (what is left of the list says nothing about the rest)
  if (st.state == InstallState::NotInstalled) return tr("none installed");
  if (st.state == InstallState::SystemInstalled) return tr("installed for all users (by an installer or a package)");
  std::set<std::string> types, fmts;
  for (const Placed& p : st.placed) {
    types.insert(p.type);
    fmts.insert(p.format);
  }
  std::string formats;
  for (const std::string& f : formatsHere())  // in the picker's order
    if (fmts.count(f)) formats += std::string(formats.empty() ? "" : ", ") + tr(formatTitle(f));
  char buf[200];
  const int total = static_cast<int>(members(st.suite).size());
  std::snprintf(buf, sizeof buf, "%s",
                i18n::pluralf(total, "%d of %d plugin installed (%s)", "%d of %d plugins installed (%s)", static_cast<int>(types.size()), total,
                              formats.c_str()).c_str());
  std::string out = buf;
  if (st.state == InstallState::Outdated) {
    std::snprintf(buf, sizeof buf, "%s", tr("from another Gridline version: Update brings them to this one"));
    out += std::string("  \xC2\xB7  ") + buf;
  }
  return out;
}

std::string leftText(const std::vector<InstallStatus>& suites, const Places& at, std::string* folder) {
  using i18n::tr;
  bool damaged = false, unlisted = false;
  std::string first;
  for (const InstallStatus& st : suites) {
    damaged = damaged || st.receiptDamaged;
    unlisted = unlisted || !st.unlisted.empty();
    if (first.empty() && !st.unlisted.empty()) first = fs::u8path(st.unlisted.front()).parent_path().u8string();
  }
  if (!damaged && !unlisted) return std::string();
  for (const Suite& s : gl::suite::suites())
    for (const auto& [fmt, dir] : formatsAt(at)) {
      std::error_code ec;
      const fs::path d = fs::u8path(dir) / fs::u8path(s.name);
      if (first.empty() && !dir.empty() && fs::is_directory(d, ec)) first = d.u8string();
      if (first.empty() && !dir.empty() && fmt == "component")  // (straight in Components)
        for (const Member& m : members(s.id))
          if (present(fs::u8path(dir) / fs::u8path(download::placeIn(s.name, fmt, fileOf(m))))) first = dir;
    }
  if (folder) *folder = first.empty() ? at.vst3 : first;
  if (damaged)
    return tr("Gridline's list of the plugins it installed is damaged. It cannot tell which files are its own, so it removes none. "
              "You can delete them yourself in the plugin folder.");
  if (std::error_code ec; fs::exists(fs::u8path(at.receipt), ec))
    return tr("Some plugins in the Gridline Suite folders are not on Gridline's list. Gridline leaves them alone; you can delete them there.");
  return tr("Gridline has no list of the plugins in the Gridline Suite folders. It leaves them alone; you can delete them there.");
}

std::string keptText(int n) {
  return i18n::plural(n, "%d file left alone: it is not the one Gridline put there", "%d files left alone: they are not the ones Gridline put there");
}

std::string asideText(const std::vector<std::string>& setAside, std::string* folder) {
  constexpr size_t kNamed = 3;
  std::string names;
  size_t n = 0;
  for (const std::string& path : setAside) {
    const fs::path p = fs::u8path(path);
    std::string name = p.filename().u8string();
    name.resize(std::min(name.size(), name.rfind(".gridline-old")));
    if (n == 0 && folder) *folder = p.parent_path().u8string();
    if (++n <= kNamed) names += (n > 1 ? ", " : "") + name;
  }
  if (n == 0) return std::string();
  if (n > kNamed) {
    const int more = static_cast<int>(n - kNamed);
    names += " " + i18n::plural(more, C_("one", "and %d more"), C_("many", "and %d more"));
  }
  return i18n::pluralf(static_cast<int>(n), "Gridline had not installed this file, so it kept it with .gridline-old added to the name: %s",
                       "Gridline had not installed these files, so it kept them with .gridline-old added to the name: %s", names.c_str());
}

std::string asideCount(int n) {
  return i18n::plural(n, "%d other file set aside: see Settings > Files", "%d other files set aside: see Settings > Files");
}

}  // namespace pick

}  // namespace gl::suite
