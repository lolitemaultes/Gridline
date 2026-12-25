// Gridline — command line: the Gridline Suite (J-131).
//   gridline suite-info [suite] [--json] [--excluded]      members and plugin ids
//   gridline suite-info <suite> --plist <out> --version N --factory F --name N --id ID --exe E --min M
//                [--members <gridline-members.txt>]       (build: the AU bundle's Info.plist; K-308: only the listed members)
//   gridline suite-info <suite> --member-list <out> <type>...  (K-308: write a bundle's member list)
//   gridline suite-info --manifest                         (K-484: src/packs/singles.manifest lines, both suites)
//   gridline suite-info --flp <singles.manifest>           (K-484: src/packs/singles.decoders)
//   gridline suite status [--json]                         the plugins Gridline put in this user's plug-in folders
//   gridline suite install --plugins LIST [--formats LIST] [--suite ID]
//                                                          (K-484) download those plugins from this version's release
//   gridline suite update                                  bring installed plugins to this version
//   gridline suite check-release FOLDER                    the plugin downloads of a release's files install (release job)
//   gridline suite remove [--plugins LIST] [--formats LIST] [--suite ID]   (no --plugins: every one)
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include "core/Json.h"
#include "core/PluginSuite.h"
#include "core/Singles.h"
#include "core/flp/FlpSingles.h"
#include "core/SuiteInstall.h"
#include "host/net/Http.h"
#include "packs/Packs.h"

int suiteReleaseCheck(const std::string& folder);  // SuiteReleaseCheck.cpp

namespace {

std::string arg(int argc, char** argv, const char* name, const char* def = "") {
  for (int i = 2; i + 1 < argc; ++i)
    if (std::strcmp(argv[i], name) == 0) return argv[i + 1];
  return def;
}
bool flag(int argc, char** argv, const char* name) {
  for (int i = 2; i < argc; ++i)
    if (std::strcmp(argv[i], name) == 0) return true;
  return false;
}

std::string plistEscape(const std::string& s) {
  std::string o;
  for (char c : s) o += c == '&' ? std::string("&amp;") : c == '<' ? std::string("&lt;") : std::string(1, c);
  return o;
}

int writePlist(const std::string& suiteId, int argc, char** argv) {
  const std::string out = arg(argc, argv, "--plist");
  const std::string name = arg(argc, argv, "--name", "Gridline Suite");
  const std::string id = arg(argc, argv, "--id", "org.gridline.GridlineSuite.component");
  const std::string exe = arg(argc, argv, "--exe", name.c_str());
  const std::string ver = arg(argc, argv, "--version", "0.0.0");
  const std::string minOs = arg(argc, argv, "--min", "11.0");
  const std::string factory = arg(argc, argv, "--factory", "GridlineSuiteAUFactory");
  const uint32_t auVer = static_cast<uint32_t>(std::strtoul(arg(argc, argv, "--au-version", "0").c_str(), nullptr, 10));
  std::string p = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
                  "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n<plist version=\"1.0\"><dict>\n";
  auto kv = [&](const char* k, const std::string& v) { p += std::string("<key>") + k + "</key><string>" + plistEscape(v) + "</string>\n"; };
  kv("CFBundleDevelopmentRegion", "English");
  kv("CFBundleName", name);
  kv("CFBundleDisplayName", name);
  kv("CFBundleExecutable", exe);
  kv("CFBundleIdentifier", id);
  kv("CFBundleIconFile", "Gridline");
  kv("CFBundleInfoDictionaryVersion", "6.0");
  kv("CFBundlePackageType", "BNDL");
  kv("CFBundleSignature", "????");
  kv("CFBundleShortVersionString", ver);
  kv("CFBundleVersion", ver);
  kv("LSMinimumSystemVersion", minOs);
  p += "<key>NSHighResolutionCapable</key><true/>\n";
  std::string memberList;  // K-308: --members <gridline-members.txt>: only the bundle's members
  if (const std::string ml = arg(argc, argv, "--members"); !ml.empty()) {
    std::ifstream in(ml, std::ios::binary);
    if (!in) {
      std::fprintf(stderr, "cannot read %s\n", ml.c_str());
      return 1;
    }
    memberList.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  p += gl::suite::auComponentsPlist(suiteId, auVer, factory, memberList);
  p += "</dict></plist>\n";
  std::ofstream f(out, std::ios::binary);
  f << p;
  return f.good() ? 0 : 1;
}

void printInstall(const gl::suite::InstallStatus& st, bool json) {
  if (json) {
    gl::Json j = gl::Json::makeObject();
    j.object["suite"] = gl::Json::makeString(st.suite);
    j.object["state"] = gl::Json::makeString(gl::suite::stateName(st.state));
    gl::Json b = gl::Json::makeArray();
    for (const auto& x : st.placed) {
      gl::Json o = gl::Json::makeObject();
      o.object["type"] = gl::Json::makeString(x.type);
      o.object["format"] = gl::Json::makeString(x.format);
      o.object["version"] = gl::Json::makeString(x.version);
      o.object["path"] = gl::Json::makeString(x.path);
      b.array.push_back(std::move(o));
    }
    j.object["installed"] = std::move(b);
    gl::Json sys = gl::Json::makeArray(), old = gl::Json::makeArray();
    for (const auto& x : st.system) sys.array.push_back(gl::Json::makeString(x));
    for (const auto& x : st.oldBundles) old.array.push_back(gl::Json::makeString(x));
    j.object["system"] = std::move(sys);
    j.object["older"] = std::move(old);
    std::printf("%s\n", gl::jsonStringify(j, 1).c_str());
    return;
  }
  std::printf("%s: %s\n", st.name.c_str(), gl::suite::stateName(st.state));
  for (const auto& x : st.placed) std::printf("  %-9s %-6s %s  %s\n", x.version.c_str(), x.format.c_str(), x.type.c_str(), x.path.c_str());
  if (st.missing) std::printf("  %d deleted by hand (install again to bring back)\n", st.missing);
  for (const auto& x : st.system) std::printf("  for all users: %s\n", x.c_str());
  for (const auto& x : st.oldBundles) std::printf("  older one-file copy: %s\n", x.c_str());
}

std::vector<std::string> splitList(const std::string& s) {
  std::vector<std::string> out;
  size_t a = 0;
  while (a <= s.size()) {
    size_t b = s.find(',', a);
    if (b == std::string::npos) b = s.size();
    std::string w = s.substr(a, b - a);
    while (!w.empty() && w.front() == ' ') w.erase(0, 1);
    while (!w.empty() && w.back() == ' ') w.pop_back();
    if (!w.empty()) out.push_back(w);
    a = b + 1;
  }
  return out;
}

std::string lowered(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// --plugins (names, types, file names, all, instruments, effects) x --formats (default: every format
// this computer's hosts load) for --suite (default: the suite each plugin is in).
bool choicesFrom(int argc, char** argv, std::vector<gl::suite::Choice>& out, std::string& err) {
  const std::string suiteArg = arg(argc, argv, "--suite");
  std::vector<std::string> fmts = splitList(lowered(arg(argc, argv, "--formats")));
  std::vector<std::string> here;
  for (const auto& [f, dir] : gl::suite::userPluginFolders()) here.push_back(f == "AU" ? "component" : lowered(f));
  if (fmts.empty()) fmts = here;
  for (std::string& f : fmts) {
    if (f == "au") f = "component";
    if (std::find(here.begin(), here.end(), f) == here.end()) {
      err = "no format " + f + " here (" + std::to_string(here.size()) + " formats: vst3, clap" + (here.size() > 2 ? ", au" : "") + ")";
      return false;
    }
  }
  std::vector<const gl::suite::Member*> picked;
  for (const std::string& w : splitList(arg(argc, argv, "--plugins"))) {
    const std::string lw = lowered(w);
    bool found = false;
    for (const gl::suite::Suite& su : gl::suite::suites()) {
      if (!suiteArg.empty() && suiteArg != su.id) continue;
      for (const gl::suite::Member& m : gl::suite::members(su.id)) {
        const bool group = lw == "all" || (lw == "instruments" && m.instrument) || (lw == "effects" && !m.instrument);
        if (group || lowered(m.type) == lw || lowered(m.name) == lw || lowered(gl::singles::fileName(m.name)) == lw) {
          if (std::find(picked.begin(), picked.end(), &m) == picked.end()) picked.push_back(&m);
          found = true;
        }
      }
    }
    if (!found) {
      err = "no plugin called \"" + w + "\" (see gridline suite-info)";
      return false;
    }
  }
  for (const gl::suite::Member* m : picked)
    for (const std::string& f : fmts) out.push_back({m->suite, m->type, f});
  return true;
}

void printOutcome(const gl::suite::Outcome& o) {
  for (const auto& p : o.installed) std::printf("installed %s\n", p.c_str());
  for (const auto& p : o.removed) std::printf("removed %s\n", p.c_str());
  for (const auto& p : o.setAside) std::printf("set aside %s\n", p.c_str());
  for (const auto& p : o.kept) std::printf("left alone (not the file Gridline put there) %s\n", p.c_str());
  if (o.bytes) std::printf("downloaded %.1f MB\n", static_cast<double>(o.bytes) / 1e6);
  if (!o.ok) std::fprintf(stderr, "error: %s\n", o.error.c_str());
}

}  // namespace

int suiteCliMain(int argc, char** argv) {
  const std::string cmd = argv[1];
  if (cmd == "suite-info") {
    std::string suiteId = argc >= 3 && argv[2][0] != '-' ? argv[2] : "gridline";
    if (!gl::suite::findSuite(suiteId)) {
      std::fprintf(stderr, "unknown suite %s\n", suiteId.c_str());
      return 2;
    }
    if (!arg(argc, argv, "--plist").empty()) return writePlist(suiteId, argc, argv);
    if (const std::string out = arg(argc, argv, "--member-list"); !out.empty()) {  // K-308
      std::vector<std::string> types;
      for (int i = 3; i < argc; ++i)
        if (std::strncmp(argv[i], "gl.", 3) == 0) types.push_back(argv[i]);
      std::ofstream os(out, std::ios::binary);
      os << gl::suite::memberListText(suiteId, types);
      return os ? 0 : 1;
    }
    if (const std::string mf = arg(argc, argv, "--flp"); !mf.empty()) {  // K-484: src/packs/singles.decoders from the manifest
      std::ifstream in(mf, std::ios::binary);
      const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      std::vector<std::pair<std::string, bool>> types;
      for (const auto& l : gl::singles::parseManifest(text))
        types.emplace_back(l.type, std::find(l.uses.begin(), l.uses.end(), "all") != l.uses.end());
      std::fputs(gl::flp::singlesFlpText(types).c_str(), stdout);
      return types.empty() ? 1 : 0;
    }
    if (flag(argc, argv, "--manifest")) {  // K-484: src/packs/singles.manifest lines (uses "-": the manifest keeps its own)
      for (const auto& s : gl::suite::suites())
        for (const auto& m : gl::suite::members(s.id))
          std::printf("%-18s %-9s %-12s %-24s -\n", m.type.c_str(), s.id, gl::packs::groupOfType(m.type).c_str(),
                      gl::singles::fileName(m.name).c_str());
      return 0;
    }
    if (flag(argc, argv, "--excluded")) {
      for (const auto& p : gl::pluginCatalog())
        if (const std::string r = gl::suite::exclusionReason(p); !r.empty()) std::printf("%-16s %-24s %s\n", p.type.c_str(), p.name.c_str(), r.c_str());
      return 0;
    }
    const bool json = flag(argc, argv, "--json");
    gl::Json all = gl::Json::makeArray();
    for (const auto& m : gl::suite::members(suiteId)) {
      if (!json) {
        std::printf("%-10s %-22s %-18s %-34s %s %s/%s %-20s %s%s\n", m.instrument ? "instrument" : "effect", m.name.c_str(), m.type.c_str(),
                    m.clapId.c_str(), gl::suite::vst3UidText(m.vst3Uid).c_str(), gl::suite::fourcc(m.auType).c_str(),
                    gl::suite::fourcc(m.auSubtype).c_str(), m.vst3Category.c_str(), m.sidechain ? "sidechain " : "",
                    m.midiInput ? "midi" : "");
        continue;
      }
      gl::Json o = gl::Json::makeObject();
      o.object["type"] = gl::Json::makeString(m.type);
      o.object["name"] = gl::Json::makeString(m.name);
      o.object["file"] = gl::Json::makeString(gl::singles::fileName(m.name));  // K-484: Plasma.clap, Plasma.vst3
      o.object["brand"] = gl::Json::makeString(m.brand);
      o.object["vendor"] = gl::Json::makeString(m.vendor);
      o.object["version"] = gl::Json::makeString(m.version);
      o.object["kind"] = gl::Json::makeString(m.instrument ? "instrument" : "effect");
      o.object["category"] = gl::Json::makeString(m.category);
      o.object["clap"] = gl::Json::makeString(m.clapId);
      o.object["vst3"] = gl::Json::makeString(gl::suite::vst3UidText(m.vst3Uid));
      o.object["au"] = gl::Json::makeString(gl::suite::fourcc(m.auType) + "/" + gl::suite::fourcc(m.auSubtype) + "/GrLn");
      o.object["vst3Category"] = gl::Json::makeString(m.vst3Category);
      o.object["params"] = gl::Json::makeNumber(static_cast<double>(m.info->params.size()));
      o.object["presets"] = gl::Json::makeNumber(static_cast<double>(m.info->presets.size()));
      gl::Json b;
      b.type = gl::Json::Type::Bool;
      b.boolean = m.sidechain;
      o.object["sidechain"] = b;
      all.array.push_back(std::move(o));
    }
    if (json) std::printf("%s\n", gl::jsonStringify(all, 1).c_str());
    return 0;
  }
  // gridline suite status|install|update|remove (K-484: single plugins, downloaded)
  const std::string what = argc >= 3 ? argv[2] : "status";
  if (what == "check-release" && argc >= 4) return suiteReleaseCheck(argv[3]);
  const bool json = flag(argc, argv, "--json");
  if (what != "status" && what != "install" && what != "update" && what != "remove") {
    std::fprintf(stderr, "usage: gridline suite status [--json] | install --plugins LIST [--formats LIST] [--suite ID] | update | "
                         "remove [--plugins LIST] [--formats LIST] [--suite ID]\n");
    return 2;
  }
  int rc = 0;
  if (what != "status") {
    gl::suite::Net net;
    net.fetch = gl::http::fetcher();
    net.range = gl::http::rangeFetcher();
    std::vector<gl::suite::Choice> picks;
    std::string err;
    if ((what == "install" || what == "remove") && !choicesFrom(argc, argv, picks, err)) {
      std::fprintf(stderr, "%s\n", err.c_str());
      return 2;
    }
    if (what == "install" && picks.empty()) {
      std::fprintf(stderr, "install: name the plugins with --plugins (names, all, instruments or effects)\n");
      return 2;
    }
    const gl::suite::Outcome o = what == "install" ? gl::suite::install(net, picks)
                                 : what == "update" ? gl::suite::update(net)
                                                    : gl::suite::remove(picks);
    printOutcome(o);
    rc = o.ok ? 0 : 1;
  }
  for (const gl::suite::Suite& su : gl::suite::suites()) printInstall(gl::suite::installStatus(su.id), json);
  return rc;
}
