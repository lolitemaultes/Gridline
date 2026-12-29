// Gridline - K-484: downloading single Gridline Suite plugins out of the release's zips
// (core/SuiteDownload.h), offline: zips made here, a fake server that answers byte ranges (or does
// not), the release's two lists made here.
//   - only the ticked plugins' bytes are fetched (every requested range is checked against the
//     other plugins' entries), each file is checked against the list, then moved into place;
//   - a server that ignores byte ranges, a file that does not match the list, a zip that lies
//     (names outside the plugin's folder, links, other compression, sizes, offsets, a damaged or
//     oversized directory) stop it, name the plugin, and leave nothing behind;
//   - a fuzz pass of damaged zips fails safely (run it under ASan/UBSan);
//   - the list is used only when SHA256SUMS (signed, when keys are given) vouches for it.
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <vector>
#if defined(__linux__)
#include <csignal>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include "Check.h"
#include "Hermetic.h"
#include "core/Json.h"
#include "core/Sha256.h"
#include "core/SuiteDownload.h"
#include "core/Update.h"
#include "core/UpdateVerify.h"
#include "core/Zip.h"
#include "core/Platform.h"
#include "host/net/Http.h"
#include "host/vst3/Vst3Module.h"
#if !defined(_WIN32)
#include "update_fake_server.h"
#endif

namespace fs = std::filesystem;
using namespace gl;
namespace dl = gl::suite::download;

namespace {

void expect(bool ok, const std::string& name) { expect(ok, name.c_str()); }

// ---- a zip builder with every field under the test's control (stored entries)
struct Ent {
  std::string name;
  std::string data;
  uint16_t method = 0;
  uint8_t madeBy = 3;
  uint32_t mode = 0100644;
  bool lieSize = false, liePacked = false, badOffset = false, hugeLocalName = false;
};
void le16(std::string& s, uint32_t v) {
  s += static_cast<char>(v & 0xFF);
  s += static_cast<char>((v >> 8) & 0xFF);
}
void le32(std::string& s, uint32_t v) {
  le16(s, v & 0xFFFF);
  le16(s, v >> 16);
}
struct Built {
  std::string bytes;
  std::map<std::string, std::pair<uint64_t, uint64_t>> spans;  // name -> [local header, end of data)
};
Built build(const std::vector<Ent>& ents, bool truncateDir = false, uint32_t lieDirSize = 0) {
  Built b;
  std::string cd;
  for (const Ent& e : ents) {
    const uint32_t crc = gl::crc32(reinterpret_cast<const uint8_t*>(e.data.data()), e.data.size());
    const uint64_t at = b.bytes.size();
    le32(b.bytes, 0x04034b50);
    le16(b.bytes, 20);
    le16(b.bytes, 0x800);
    le16(b.bytes, e.method);
    le32(b.bytes, 0);
    le32(b.bytes, crc);
    le32(b.bytes, static_cast<uint32_t>(e.data.size()));
    le32(b.bytes, static_cast<uint32_t>(e.data.size()));
    le16(b.bytes, e.hugeLocalName ? 0xFFFF : static_cast<uint32_t>(e.name.size()));
    le16(b.bytes, 0);
    b.bytes += e.name;
    b.bytes += e.data;
    b.spans[e.name] = {at, b.bytes.size()};
    le32(cd, 0x02014b50);
    le16(cd, (static_cast<uint32_t>(e.madeBy) << 8) | 20);
    le16(cd, 20);
    le16(cd, 0x800);
    le16(cd, e.method);
    le32(cd, 0);
    le32(cd, crc);
    le32(cd, e.liePacked ? 0x7FFFFFFF : static_cast<uint32_t>(e.data.size()));
    le32(cd, e.lieSize ? static_cast<uint32_t>(e.data.size() + 1) : static_cast<uint32_t>(e.data.size()));
    le16(cd, static_cast<uint32_t>(e.name.size()));
    le16(cd, 0);
    le16(cd, 0);
    le16(cd, 0);
    le16(cd, 0);
    le32(cd, e.mode << 16);
    le32(cd, e.badOffset ? 0x7FFFFFF0u : static_cast<uint32_t>(at));
    cd += e.name;
  }
  const uint64_t cdAt = b.bytes.size();
  b.bytes += truncateDir ? cd.substr(0, cd.size() / 2) : cd;
  le32(b.bytes, 0x06054b50);
  le16(b.bytes, 0);
  le16(b.bytes, 0);
  le16(b.bytes, static_cast<uint32_t>(ents.size()));
  le16(b.bytes, static_cast<uint32_t>(ents.size()));
  le32(b.bytes, lieDirSize ? lieDirSize : static_cast<uint32_t>(cd.size()));
  le32(b.bytes, static_cast<uint32_t>(cdAt));
  le16(b.bytes, 0);
  return b;
}

std::string blob(const std::string& tag, size_t n) {
  std::string s;
  std::mt19937 rng(static_cast<uint32_t>(std::hash<std::string>()(tag)));
  while (s.size() < n) s += static_cast<char>(rng() & 0xFF);
  return s;
}
std::string hex(const std::string& s) { return sha256Hex(s.data(), s.size()); }

// ---- a fake server
struct Server {
  std::map<std::string, std::string> files;  // url -> bytes
  bool honourRange = true;
  int shortBy = 0;  // send this many bytes less
  std::vector<std::pair<uint64_t, uint64_t>> asked;  // [from, to) per request
  uint64_t sent = 0;
  dl::RangeFetcher fetcher() {
    return [this](const std::string& url, uint64_t off, uint64_t len) {
      dl::RangeAnswer a;
      auto it = files.find(url);
      if (it == files.end()) {
        a.status = 404;
        return a;
      }
      const std::string& f = it->second;
      asked.push_back({off, off + len});
      if (!honourRange) {  // the whole file, as a server that ignores Range sends it
        a.status = 200;
        a.body.assign(f.begin(), f.end());
        sent += f.size();
        return a;
      }
      if (off >= f.size()) {
        a.status = 416;
        return a;
      }
      const uint64_t end = std::min<uint64_t>(f.size(), off + len) - static_cast<uint64_t>(shortBy);
      a.status = 206;
      a.first = off;
      a.total = f.size();
      a.body.assign(f.begin() + static_cast<std::ptrdiff_t>(off), f.begin() + static_cast<std::ptrdiff_t>(end));
      sent += a.body.size();
      return a;
    };
  }
  bool touched(uint64_t from, uint64_t to) const {
    for (const auto& r : asked)
      if (r.first < to && from < r.second) return true;
    return false;
  }
};

update::Release releaseWith(const std::vector<std::string>& names) {
  update::Release r;
  r.tag = "v0.8.0";
  for (const std::string& n : names) {
    update::Asset a;
    a.name = n;
    a.url = "https://example.invalid/" + n;
    r.assets.push_back(a);
  }
  return r;
}

std::string listJson(const std::vector<std::tuple<std::string, std::string, std::string, std::string, Built*, std::vector<Ent>*>>& zips) {
  Json root = Json::makeObject();
  Json files = Json::makeArray();
  for (const auto& [name, product, system, format, b, ents] : zips) {
    Json f = Json::makeObject();
    f.object["name"] = Json::makeString(name);
    f.object["product"] = Json::makeString(product);
    f.object["kind"] = Json::makeString("all");
    f.object["system"] = Json::makeString(system);
    if (!format.empty()) f.object["format"] = Json::makeString(format);
    f.object["size"] = Json::makeNumber(static_cast<double>(b->bytes.size()));
    Json mem = Json::makeArray();
    for (const Ent& e : *ents) {
      if (!e.name.empty() && e.name.back() == '/') continue;
      Json m = Json::makeObject();
      m.object["path"] = Json::makeString(e.name);
      m.object["size"] = Json::makeNumber(static_cast<double>(e.data.size()));
      m.object["sha256"] = Json::makeString(hex(e.data));
      mem.array.push_back(m);
    }
    f.object["members"] = mem;
    files.array.push_back(f);
  }
  root.object["files"] = files;
  return jsonStringify(root, 0);
}

std::string read(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

std::vector<std::string> tree(const fs::path& root) {
  std::vector<std::string> out;
  std::error_code ec;
  if (!fs::exists(root, ec)) return out;
  for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
    if (it->is_regular_file()) out.push_back(fs::relative(it->path(), root).generic_string());
  std::sort(out.begin(), out.end());
  return out;
}

const std::string S = "Gridline Suite", M = "Gridline Suite Mini";

dl::Pick pick(const std::string& product, const std::string& file, const std::string& fmt) {
  dl::Pick p;
  p.product = product;
  p.suiteName = product == "mini" ? M : S;
  p.type = "gl." + file;
  p.name = file;
  p.file = file;
  p.format = fmt;
  return p;
}

}  // namespace

int main() {
  const fs::path home = fs::u8path(test::hermeticTestEnv("k484-suite-download"));
  const dl::Machine linux64 = dl::machineFor(update::Target("linux", "x86_64"));
  expect(linux64.family == "linux" && linux64.label == "x86_64" && linux64.binDir == "x86_64-linux", "this computer: Linux x86_64");
  expect(dl::machineFor(update::Target("windows", "aarch64")).binDir == "arm64-win" && dl::machineFor(update::Target("freebsd", "x86_64")).label == "freebsd-x86_64",
         "Windows ARM and FreeBSD");
  for (const char* os : {"freebsd", "openbsd", "netbsd"})  // the Linux folder name, as the build writes it
    expect(dl::machineFor(update::Target(os, "x86_64")).binDir == "x86_64-linux", std::string("a VST3 bundle's folder on ") + os);
#if !defined(__APPLE__)
  expect(dl::machineFor(update::currentTarget()).binDir == vst3::bundleArchFolder(),
         "the downloader looks where this computer's host does: " + dl::machineFor(update::currentTarget()).binDir + ", " + vst3::bundleArchFolder());
#endif

  // The Suite's CLAP zip for Linux x86_64, and Suite Mini's one zip for Linux (both processors).
  std::vector<Ent> clap = {{S + "/", ""},
                           {S + "/README.txt", "readme"},
                           {S + "/CLAP/x86_64/" + S + "/HiHat.clap", blob("hihat", 300000), 0, 3, 0100755},
                           {S + "/CLAP/x86_64/" + S + "/Plasma.clap", blob("plasma", 500000), 0, 3, 0100755},
                           {S + "/CLAP/x86_64/" + S + "/Reverb.clap", blob("reverb", 400000), 0, 3, 0100755}};
  std::vector<Ent> mini = {{M + "/VST3/" + M + "/Trim.vst3/Contents/x86_64-linux/Trim.so", blob("trim-x86", 200000), 0, 3, 0100755},
                           {M + "/VST3/" + M + "/Trim.vst3/Contents/aarch64-linux/Trim.so", blob("trim-arm", 200000), 0, 3, 0100755},
                           {M + "/VST3/" + M + "/Trim.vst3/Contents/Resources/moduleinfo.json", "{}"},
                           {M + "/CLAP/x86_64/" + M + "/Trim.clap", blob("trim-clap", 150000), 0, 3, 0100755}};
  Built bc = build(clap), bm = build(mini);
  const std::string cname = "Gridline-Suite-0.8.0-linux-x86_64-clap.zip", mname = "Gridline-Suite-Mini-0.8.0-linux-all.zip";
  const std::string json = listJson({{cname, "suite", "linux-x86_64", "clap", &bc, &clap}, {mname, "mini", "linux", "", &bm, &mini}});
  update::Release rel = releaseWith({cname, mname, "Gridline-0.8.0-SHA256SUMS", "Gridline-0.8.0-downloads.json"});
  std::vector<dl::Archive> list;
  std::string err;
  expect(dl::parseList(json, rel, list, &err) && list.size() == 2, "the list reads: " + err);
  Server srv;
  srv.files[rel.assets[0].url] = bc.bytes;
  srv.files[rel.assets[1].url] = bm.bytes;
  dl::Folders to;
  to.vst3 = (home / "vst3").u8string();
  to.clap = (home / "clap").u8string();
  to.temp = (home / "tmp").u8string();

  // ---- only the ticked plugin's bytes
  dl::Result r = dl::install(list, {pick("suite", "Plasma", "clap")}, linux64, to, srv.fetcher());
  expect(r.ok, "Plasma (CLAP) installs: " + r.error);
  expect(tree(home / "clap") == std::vector<std::string>{S + "/Plasma.clap"}, "exactly one file");
  expect(read(home / "clap" / S / "Plasma.clap") == clap[3].data, "the file is the plugin's own, byte for byte");
  expect((fs::status(home / "clap" / S / "Plasma.clap").permissions() & fs::perms::owner_exec) != fs::perms::none, "it keeps its execute bit");
  const auto& hh = bc.spans[clap[2].name];
  const auto& rv = bc.spans[clap[4].name];
  expect(!srv.touched(hh.first, hh.second) && !srv.touched(rv.first, rv.second), "the other plugins' bytes are never asked for");
  expect(r.downloaded < clap[3].data.size() + 80000 && r.downloaded == srv.sent, "downloaded: Plasma and the directory, nothing more (" +
                                                                                       std::to_string(r.downloaded) + " bytes)");
  expect(tree(home / "tmp").empty(), "nothing left in the work folder");

  // ---- a bundle from a zip with both processors: this one's binary only
  srv.asked.clear();
  r = dl::install(list, {pick("mini", "Trim", "vst3")}, linux64, to, srv.fetcher());
  expect(r.ok && tree(home / "vst3") == std::vector<std::string>{M + "/Trim.vst3/Contents/Resources/moduleinfo.json",
                                                                  M + "/Trim.vst3/Contents/x86_64-linux/Trim.so"},
         "a VST3 bundle: this processor's binary and its resources: " + r.error);
  const auto& arm = bm.spans[mini[1].name];
  expect(!srv.touched(arm.first, arm.second), "the other processor's binary is never asked for");

  // ---- installing again replaces the older copy
  r = dl::install(list, {pick("suite", "Plasma", "clap"), pick("suite", "HiHat", "clap")}, linux64, to, srv.fetcher());
  expect(r.ok && tree(home / "clap") == std::vector<std::string>{S + "/HiHat.clap", S + "/Plasma.clap"} && r.installed.size() == 2,
         "a second install adds HiHat and replaces Plasma, nothing else left: " + r.error);

  // ---- a plugin larger than one request (K-484: Plasma, Reverb, Sampler and JunctionFX are): it comes in
  // several requests, each byte once, and the next plugin in the zip is never asked for
  {
    std::vector<Ent> big = {{S + "/CLAP/x86_64/" + S + "/Plasma.clap", blob("big-plasma", dl::kRangeChunk * 2 + 3500001), 0, 3, 0100755},
                                  {S + "/CLAP/x86_64/" + S + "/Reverb.clap", blob("big-reverb", 400000), 0, 3, 0100755}};
    Built bb = build(big);
    std::vector<dl::Archive> bl;
    expect(dl::parseList(listJson({{cname, "suite", "linux-x86_64", "clap", &bb, &big}}), rel, bl, &err), "the large plugin's list reads: " + err);
    Server s2;
    s2.files[rel.assets[0].url] = bb.bytes;
    dl::Folders tb = to;
    tb.clap = (home / "clap-big").u8string();
    r = dl::install(bl, {pick("suite", "Plasma", "clap")}, linux64, tb, s2.fetcher());
    expect(r.ok, "a plugin larger than one request installs: " + r.error);
    expect(read(home / "clap-big" / S / "Plasma.clap") == big[0].data, "it is the plugin's own file, byte for byte");
    expect(r.downloaded < big[0].data.size() + 80000 && r.downloaded == s2.sent, "each of its bytes is fetched once (" + std::to_string(r.downloaded) + " of " +
                                                                                      std::to_string(big[0].data.size()) + ")");
    const auto& next = bb.spans[big[1].name];
    expect(!s2.touched(next.first, next.second), "the plugin after it is never asked for");
  }

  // ---- macOS (K-798): a format's instruments and effects come in two zips; each plugin is taken from the
  // zip that holds it, whichever the list names first
  {
    const auto bundle = [](const std::string& f) { return S + "/VST3/" + S + "/" + f + ".vst3/Contents/MacOS/" + f; };
    std::vector<Ent> ins = {{bundle("Plasma"), blob("mac-plasma", 30000), 0, 3, 0100755}}, fx = {{bundle("Reverb"), blob("mac-reverb", 20000), 0, 3, 0100755}};
    Built bi = build(ins), bf = build(fx);
    const std::string in = "Gridline-Suite-0.8.0-macos-vst3-instruments.zip", fn = "Gridline-Suite-0.8.0-macos-vst3-effects.zip";
    update::Release rm = releaseWith({in, fn});
    std::vector<dl::Archive> ml;
    expect(dl::parseList(listJson({{fn, "suite", "macos", "vst3", &bf, &fx}, {in, "suite", "macos", "vst3", &bi, &ins}}), rm, ml, &err) && ml.size() == 2,
           "the two zips' list reads: " + err);
    Server s4;
    s4.files[rm.assets[0].url] = bi.bytes;
    s4.files[rm.assets[1].url] = bf.bytes;
    dl::Folders tm = to;
    tm.vst3 = (home / "vst3-mac").u8string();
    r = dl::install(ml, {pick("suite", "Plasma", "vst3"), pick("suite", "Reverb", "vst3")}, dl::machineFor(update::Target("macos", "aarch64")), tm, s4.fetcher());
    expect(r.ok && read(home / "vst3-mac" / S / "Plasma.vst3/Contents/MacOS/Plasma") == ins[0].data &&
               read(home / "vst3-mac" / S / "Reverb.vst3/Contents/MacOS/Reverb") == fx[0].data,
           "macOS: an instrument and an effect, each from its own zip: " + r.error);
    // An Audio Unit goes directly into Components: macOS does not look inside the folders there.
    std::vector<Ent> au = {{S + "/Components/" + S + "/Plasma.component/Contents/MacOS/Plasma", blob("mac-au", 20000), 0, 3, 0100755}};
    Built ba = build(au);
    const std::string an = "Gridline-Suite-0.8.0-macos-au-instruments.zip";
    update::Release ra = releaseWith({an});
    std::vector<dl::Archive> al;
    expect(dl::parseList(listJson({{an, "suite", "macos", "au", &ba, &au}}), ra, al, &err), "the Audio Units' list reads: " + err);
    Server s5;
    s5.files[ra.assets[0].url] = ba.bytes;
    tm.au = (home / "au-mac").u8string();
    r = dl::install(al, {pick("suite", "Plasma", "component")}, dl::machineFor(update::Target("macos", "aarch64")), tm, s5.fetcher());
    expect(r.ok && read(home / "au-mac" / "Gridline Plasma.component/Contents/MacOS/Plasma") == au[0].data && !fs::exists(home / "au-mac" / S),
           "macOS: an Audio Unit is Gridline Plasma.component in Components itself: " + r.error);
  }

  // ---- a whole suite's VST3 zip as the release tool writes it: an entry for every folder too, three
  // folders to each plugin's one file (K-484)
  {
    std::vector<Ent> all;
    for (int i = 0; i < 126; ++i) {
      const std::string f = i == 60 ? "Plasma" : "Plugin " + std::to_string(i), b = S + "/VST3/" + S + "/" + f + ".vst3";
      all.push_back({b + "/", ""});
      all.push_back({b + "/Contents/", ""});
      all.push_back({b + "/Contents/x86_64-linux/", ""});
      all.push_back({b + "/Contents/x86_64-linux/" + f + ".so", blob(f, 3000), 0, 3, 0100755});
    }
    Built ba = build(all);
    const std::string vname = "Gridline-Suite-0.8.0-linux-x86_64-vst3.zip";
    update::Release rv3 = releaseWith({vname});
    std::vector<dl::Archive> vl;
    expect(dl::parseList(listJson({{vname, "suite", "linux-x86_64", "vst3", &ba, &all}}), rv3, vl, &err), "the VST3 zip's list reads: " + err);
    Server s3;
    s3.files[rv3.assets[0].url] = ba.bytes;
    dl::Folders tv = to;
    tv.vst3 = (home / "vst3-all").u8string();
    r = dl::install(vl, {pick("suite", "Plasma", "vst3")}, linux64, tv, s3.fetcher());
    expect(r.ok && tree(home / "vst3-all") == std::vector<std::string>{S + "/Plasma.vst3/Contents/x86_64-linux/Plasma.so"},
           "one VST3 out of a whole suite's zip with its folder entries: " + r.error);
    // Still a limit: far more entries than the list has files and folders is refused.
    for (int i = 0; i < 600; ++i) all.push_back({S + "/more " + std::to_string(i) + "/", ""});
    Built bx = build(all);
    std::vector<dl::Archive> xl;
    expect(dl::parseList(listJson({{vname, "suite", "linux-x86_64", "vst3", &bx, &all}}), rv3, xl, &err), "the overfull zip's list reads: " + err);
    s3.files[rv3.assets[0].url] = bx.bytes;
    tv.vst3 = (home / "vst3-more").u8string();
    r = dl::install(xl, {pick("suite", "Plasma", "vst3")}, linux64, tv, s3.fetcher());
    expect(!r.ok && tree(home / "vst3-more").empty(), "a zip with hundreds of entries the list does not explain is refused: " + r.error);
  }

  // ---- the progress bar over two zips: never over its total, never back
  {
    dl::Folders tp = to;
    tp.clap = (home / "clap-bar").u8string();
    tp.vst3 = (home / "vst3-bar").u8string();
    dl::Options bar;
    double last = 0, back = 0;
    bool over = false;
    bar.progress = [&](const dl::Progress& p) {
      const double at = p.total > 0 ? static_cast<double>(p.done) / static_cast<double>(p.total) : 0;
      back = std::max(back, last - at);
      over = over || at > 1;
      last = at;
    };
    r = dl::install(list, {pick("suite", "Plasma", "clap"), pick("mini", "Trim", "vst3")}, linux64, tp, srv.fetcher(), bar);
    expect(r.ok && r.installed.size() == 2 && last > 0.95, "two zips in one go, the bar ends full: " + r.error);
    expect(!over && back <= 0, "the bar never goes back or over (back by " + std::to_string(back) + (over ? ", over its total)" : ")"));
  }

  // ---- a server that ignores byte ranges
  Server whole = srv;
  whole.honourRange = false;
  whole.sent = 0;
  dl::Folders to2 = to;
  to2.clap = (home / "clap2").u8string();
  r = dl::install(list, {pick("suite", "Reverb", "clap")}, linux64, to2, whole.fetcher());
  expect(!r.ok && r.error.find("whole file") != std::string::npos && tree(home / "clap2").empty(), "a server that ignores ranges stops it: " + r.error);
  Server shortSrv = srv;
  shortSrv.shortBy = 1;
  r = dl::install(list, {pick("suite", "Reverb", "clap")}, linux64, to2, shortSrv.fetcher());
  expect(!r.ok && tree(home / "clap2").empty(), "a short answer stops it: " + r.error);

  // ---- a file that does not match the list
  {
    std::vector<Ent> bad = clap;
    bad[4].data[1000] ^= 0x55;  // the zip's Reverb differs from the one the list vouches for
    Built bb = build(bad);
    Server s2;
    s2.files[rel.assets[0].url] = bb.bytes;
    s2.files[rel.assets[1].url] = bm.bytes;
    r = dl::install(list, {pick("suite", "Reverb", "clap")}, linux64, to2, s2.fetcher());
    expect(!r.ok && r.failed == "Reverb (CLAP)" && r.error.find("does not match") != std::string::npos, "a changed file is refused and named: " + r.error);
    expect(tree(home / "clap2").empty() && tree(home / "tmp").empty(), "nothing is left of it");
  }
  // ---- unknown plugin or format for this computer
  r = dl::install(list, {pick("suite", "Plasma", "vst3")}, linux64, to2, srv.fetcher());
  expect(!r.ok && r.error.find("no VST3 download of Plasma") != std::string::npos, "a format the release does not have here is named: " + r.error);
  r = dl::install(list, {pick("suite", "Missing", "clap")}, linux64, to2, srv.fetcher());
  expect(!r.ok && r.failed == "Missing (CLAP)", "a plugin the zip does not have is named");
  // ---- cancel
  std::atomic<bool> stop{true};
  dl::Options opt;
  opt.cancel = &stop;
  r = dl::install(list, {pick("suite", "Reverb", "clap")}, linux64, to2, srv.fetcher(), opt);
  expect(!r.ok && r.error == "cancelled" && tree(home / "clap2").empty(), "cancel stops it, nothing left");

  // ---- the connection lost, or Cancel pressed, just as a plugin's bytes are asked for: said as what it is
  {
    const uint64_t at = bc.spans[clap[4].name].first;
    const dl::RangeFetcher good = srv.fetcher();
    dl::Options live;
    std::atomic<bool> halt{false};
    live.cancel = &halt;
    const auto lost = [&](const std::string& url, uint64_t off, uint64_t len) {
      if (off != at) return good(url, off, len);
      dl::RangeAnswer a;
      a.offline = true;
      return a;
    };
    r = dl::install(list, {pick("suite", "Reverb", "clap")}, linux64, to2, lost);
    expect(!r.ok && r.failed == "Reverb (CLAP)" && r.error == "Reverb (CLAP): could not reach the server", "a lost connection is named: " + r.error);
    live.progress = [&](const dl::Progress& p) {
      if (p.total > 0 || p.done > 22) halt = true;  // while the directory comes in, before Reverb is asked for
    };
    r = dl::install(list, {pick("suite", "Reverb", "clap")}, linux64, to2, srv.fetcher(), live);
    expect(!r.ok && r.error == "cancelled" && r.failed.empty(), "Cancel before a plugin's bytes is a cancel, not a damaged file: " + r.error);
    expect(tree(home / "clap2").empty() && tree(home / "tmp").empty(), "and nothing is left");
  }

  // ---- K-838: the work folder on another disk than the plug-in folder (Gridline carried on a stick): a plugin is
  // copied, and a program ended in the middle of that never leaves half a plugin under a plugin's name
#if defined(__linux__)
  {
    struct stat here{}, there{};
    const fs::path other = fs::u8path("/dev/shm/gridline-k838-" + std::to_string(::getpid()));
    std::error_code oec;
    fs::create_directories(other, oec);
    if (oec || ::stat(other.c_str(), &there) != 0 || ::stat(home.c_str(), &here) != 0 || here.st_dev == there.st_dev) {
      std::printf("# no second file system here: a copy cut half-way is not checked\n");
    } else {
      const std::string vst = S + "/VST3/" + S + "/Plasma.vst3/Contents/";
      const auto entsOf = [&](const std::string& tag) {
        return std::vector<Ent>{{S + "/CLAP/x86_64/" + S + "/Plasma.clap", blob(tag + "clap", 900000), 0, 3, 0100755},
                                {vst + "Resources/moduleinfo.json", "{ \"" + tag + "\": 1 }"},
                                {vst + "x86_64-linux/Plasma.so", blob(tag + "so", 900000), 0, 3, 0100755}};
      };
      std::vector<Ent> v1 = entsOf("one"), v2 = entsOf("two");
      Built b1 = build(v1), b2 = build(v2);
      const std::string zip = "Gridline-Suite-0.8.0-linux-x86_64.zip";
      const update::Release relX = releaseWith({zip});
      std::vector<dl::Archive> l1, l2;
      expect(dl::parseList(listJson({{zip, "suite", "linux-x86_64", "", &b1, &v1}}), relX, l1, &err) &&
                 dl::parseList(listJson({{zip, "suite", "linux-x86_64", "", &b2, &v2}}), relX, l2, &err),
             "two versions' lists read: " + err);
      Server s1, s2;
      s1.files[relX.assets[0].url] = b1.bytes;
      s2.files[relX.assets[0].url] = b2.bytes;
      // The program ends while a plugin's file is written into its place: a limit on a file's size, set once everything
      // is downloaded and checked, ends the child in the middle of the copy.
      const auto cutCopy = [&](const std::vector<dl::Archive>& l, Server& from, const dl::Pick& what, const dl::Folders& in) {
        std::fflush(nullptr);
        const pid_t child = ::fork();
        if (child == 0) {
          dl::Options o;
          o.placing = [](size_t, const std::string&, std::string*) {
            const rlimit none{0, 0}, half{400000, 400000};
            ::setrlimit(RLIMIT_CORE, &none);
            ::signal(SIGXFSZ, SIG_DFL);
            ::setrlimit(RLIMIT_FSIZE, &half);
            return true;
          };
          (void)dl::install(l, {what}, linux64, in, from.fetcher(), o);
          ::_exit(0);
        }
        int st = 0;
        return child > 0 && ::waitpid(child, &st, 0) == child && WIFSIGNALED(st) && WTERMSIG(st) == SIGXFSZ;
      };
      // What a music program would load: every file or bundle with a plugin's ending, in any folder.
      const auto scanned = [](const fs::path& dir) {
        std::vector<std::string> out;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
          if (const std::string x = it->path().extension().string(); x == ".clap" || x == ".vst3" || x == ".component")
            out.push_back(it->path().lexically_relative(dir).generic_string());
        return out;
      };
      const auto anyOtherName = [](const fs::path& dir, const std::string& name) {
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
          if (it->path().filename() != name) return true;
        return false;
      };
      for (const std::string fmt : {"clap", "vst3"}) {
        dl::Folders in;
        in.clap = in.vst3 = (home / ("other-disk-" + fmt)).u8string();
        in.temp = (other / fmt).u8string();
        const dl::Pick what = pick("suite", "Plasma", fmt);
        const fs::path folder = fs::u8path(in.clap) / S, place = folder / ("Plasma." + fmt);
        const auto holds = [&](const std::vector<Ent>& v) {
          if (fmt == "clap") return read(place) == v[0].data;
          return read(place / "Contents" / "Resources" / "moduleinfo.json") == v[1].data && read(place / "Contents" / "x86_64-linux" / "Plasma.so") == v[2].data;
        };
        expect(cutCopy(l1, s1, what, in), fmt + ": the program ended while the plugin was copied");
        expect(scanned(fs::u8path(in.clap)).empty(), fmt + ": ... and no half plugin is there for a music program to load");
        dl::Result x = dl::install(l1, {what}, linux64, in, s1.fetcher());
        expect(x.ok && holds(v1), fmt + ": the next install puts it there whole: " + x.error);
        expect(!anyOtherName(folder, "Plasma." + fmt), fmt + ": ... and what was half copied is gone");
        const fs::path binary = fmt == "clap" ? place : place / "Contents" / "x86_64-linux" / "Plasma.so";
        expect((fs::status(binary).permissions() & fs::perms::owner_exec) != fs::perms::none, fmt + ": ... with its execute bit");
        expect(cutCopy(l2, s2, what, in), fmt + ": the program ended while a newer version was copied");
        expect(holds(v1), fmt + ": ... and the installed one is still there, whole");
        x = dl::install(l2, {what}, linux64, in, s2.fetcher());
        expect(x.ok && holds(v2) && !anyOtherName(folder, "Plasma." + fmt), fmt + ": the next install replaces it, nothing else stays: " + x.error);
      }
    }
    fs::remove_all(other, oec);
  }
#endif

  // ---- zips that lie
  auto hostile = [&](const std::string& what, std::vector<Ent> ents, bool truncate = false, uint32_t lieDir = 0) {
    Built hb = build(ents, truncate, lieDir);
    // The list vouches for the honest files (as the release's list would); the zip lies.
    std::vector<Ent> honest = clap;
    const std::string j = listJson({{cname, "suite", "linux-x86_64", "clap", &hb, &honest}});
    std::vector<dl::Archive> l;
    std::string e2;
    if (!dl::parseList(j, rel, l, &e2)) return std::string("list refused: ") + e2;
    Server s;
    s.files[rel.assets[0].url] = hb.bytes;
    const dl::Result hr = dl::install(l, {pick("suite", "Plasma", "clap")}, linux64, to2, s.fetcher());
    expect(!hr.ok && tree(home / "clap2").empty() && tree(home / "tmp").empty(), what + ": refused, nothing left (" + hr.error + ")");
    expect(s.sent < 2 * clap[3].data.size() + 200000, what + ": never more than the plugin's own bytes fetched");
    return hr.error;
  };
  {
    auto e = clap;
    e[3].mode = 0120777;  // a link
    hostile("a link", e);
    e = clap;
    e[3].method = 99;
    hostile("another compression", e);
    e = clap;
    e[3].lieSize = true;
    hostile("a size that lies", e);
    e = clap;
    e[3].liePacked = true;
    hostile("a packed size that lies", e);
    e = clap;
    e[3].badOffset = true;
    hostile("an offset past the end", e);
    e = clap;
    e[3].hugeLocalName = true;
    hostile("a local header that lies", e);
    hostile("a truncated directory", clap, true);
    hostile("an oversized directory", clap, false, 0x7FFFFFF0u);
    e = clap;
    e[3].name = S + "/CLAP/x86_64/" + S + "/../../../../evil/Plasma.clap";
    hostile("a name outside the plugin's folder", e);
  }
  {  // the list itself may not name a path outside its folder
    std::vector<Ent> e = clap;
    e[3].name = "../escape/Plasma.clap";
    Built hb = build(e);
    std::vector<dl::Archive> l;
    std::string e2;
    expect(!dl::parseList(listJson({{cname, "suite", "linux-x86_64", "clap", &hb, &e}}), rel, l, &e2), "a list with an unsafe path is refused");
  }

  // ---- fuzz: damaged zips fail safely (or, untouched where it matters, install the exact file)
  {
    std::mt19937 rng(484);
    int okRuns = 0, failedRuns = 0;
    for (int i = 0; i < 1500; ++i) {
      std::string z = bc.bytes;
      const int flips = 1 + static_cast<int>(rng() % 8);
      for (int k = 0; k < flips; ++k) {
        // mostly the directory and the headers, where a lie does harm
        const size_t at = (rng() % 4 == 0) ? rng() % z.size() : z.size() - 1 - (rng() % std::min<size_t>(z.size(), 2000));
        z[at] = static_cast<char>(rng() & 0xFF);
      }
      if (rng() % 10 == 0) z.resize(rng() % z.size());
      Server s;
      s.files[rel.assets[0].url] = z;
      dl::Folders tf = to2;
      tf.clap = (home / "fuzz").u8string();
      std::vector<dl::Archive> l = list;
      l[0].size = z.size();
      const dl::Result fr = dl::install(l, {pick("suite", "Plasma", "clap")}, linux64, tf, s.fetcher());
      if (fr.ok) {
        ++okRuns;
        if (read(home / "fuzz" / S / "Plasma.clap") != clap[3].data) expect(false, "fuzz: an install that succeeds has the exact file");
      } else {
        ++failedRuns;
        if (!tree(home / "fuzz").empty()) expect(false, "fuzz: a failure leaves nothing (run " + std::to_string(i) + ")");
      }
      std::error_code ec;
      fs::remove_all(home / "fuzz", ec);
    }
    expect(okRuns + failedRuns == 1500 && failedRuns > 0, "fuzz: 1500 damaged zips, " + std::to_string(failedRuns) + " refused, " + std::to_string(okRuns) +
                                                             " installed the exact file");
  }

  // ---- the list is used only when SHA256SUMS vouches for it (and its signature, with keys)
  {
    update::Release r2 = releaseWith({cname, "Gridline-0.8.0-SHA256SUMS", "Gridline-0.8.0-SHA256SUMS.minisig", "Gridline-0.8.0-downloads.json"});
    const std::string sums = hex(json) + "  Gridline-0.8.0-downloads.json\n";
    std::map<std::string, std::string> web = {{"https://example.invalid/Gridline-0.8.0-SHA256SUMS", sums},
                                              {"https://example.invalid/Gridline-0.8.0-downloads.json", json}};
    auto fetch = [&](const std::string& url) {
      update::HttpResult h;
      auto it = web.find(url);
      if (it != web.end()) {
        h.status = 200;
        h.body = it->second;
      } else {
        h.status = 404;
      }
      return h;
    };
    dl::ListResult lr = dl::fetchList(fetch, r2, {});
    expect(lr.ok && lr.archives.size() == 1, "the list checks out against SHA256SUMS: " + lr.error);
    web["https://example.invalid/Gridline-0.8.0-downloads.json"] = json + " ";
    lr = dl::fetchList(fetch, r2, {});
    expect(!lr.ok && lr.error.find("does not match") != std::string::npos, "a changed list is refused: " + lr.error);
    web["https://example.invalid/Gridline-0.8.0-downloads.json"] = json;
    std::array<uint8_t, 32> seed{};
    seed[0] = 7;
    update::MinisignKey key;
    key.pub = update::ed25519PublicKey(seed);
    key.keyId = {1, 2, 3, 4, 5, 6, 7, 8};
    lr = dl::fetchList(fetch, r2, {key});
    expect(!lr.ok && lr.error.find("signature") != std::string::npos, "with a release key, an unsigned list is refused");
    web["https://example.invalid/Gridline-0.8.0-SHA256SUMS.minisig"] =
        update::signMinisign(seed, key.keyId, sums, "timestamp:1\tfile:Gridline-0.8.0-SHA256SUMS", false);
    lr = dl::fetchList(fetch, r2, {key});
    expect(lr.ok, "with a release key, a signed list checks out: " + lr.error);
  }
#if !defined(_WIN32)
  // ---- the real byte-range requests (host/net/Http: curl here), against a local server
  {
    testsrv::Server web;
    gl::platform::setEnv("GRIDLINE_UPDATE_TEST_SERVER", web.base().c_str());
    testsrv::Route z;
    z.body = bc.bytes;
    web.set("/dl/" + cname, z);
    std::vector<dl::Archive> l = list;
    l[0].url = web.base() + "/dl/" + cname;
    dl::Folders tf = to;
    tf.clap = (home / "http").u8string();
    dl::Result hr = dl::install(l, {pick("suite", "Reverb", "clap")}, linux64, tf, http::rangeFetcher());
    expect(hr.ok && read(home / "http" / S / "Reverb.clap") == clap[4].data, "over HTTP: only Reverb, byte for byte: " + hr.error);
    bool ranged = !web.seen().empty();
    for (const testsrv::Seen& seenReq : web.seen()) ranged = ranged && seenReq.range.rfind("bytes=", 0) == 0;
    expect(ranged, "over HTTP: every request asks for a byte range");
    expect(hr.downloaded < clap[4].data.size() + 80000, "over HTTP: Reverb and the directory, nothing more (" + std::to_string(hr.downloaded) + ")");
    // A server that ignores Range: the answer is the whole file, and the download stops at once.
    z.ignoreRange = true;
    web.set("/dl/" + cname, z);
    tf.clap = (home / "http2").u8string();
    hr = dl::install(l, {pick("suite", "Plasma", "clap")}, linux64, tf, http::rangeFetcher());
    expect(!hr.ok && hr.error.find("whole file") != std::string::npos && tree(home / "http2").empty(),
           "over HTTP: a server that ignores ranges stops it, nothing installed: " + hr.error);
    // One that answers a closed range with the rest of the file: refused as well.
    z.ignoreRange = false;
    z.ignoreRangeEnd = true;
    web.set("/dl/" + cname, z);
    hr = dl::install(l, {pick("suite", "Plasma", "clap")}, linux64, tf, http::rangeFetcher());
    expect(!hr.ok && hr.error.find("more than the part") != std::string::npos && tree(home / "http2").empty(),
           "over HTTP: a server that sends more than the range is refused: " + hr.error);
    z.ignoreRangeEnd = false;
    z.ignoreRange = true;
    web.set("/dl/" + cname, z);
    const dl::RangeAnswer whole = http::getRange(l[0].url, 0, 1000);
    expect(whole.status == 200 && whole.body.empty(), "over HTTP: a 200 answer brings no bytes in");
    gl::platform::setEnv("GRIDLINE_UPDATE_TEST_SERVER", "");
  }
#endif
  return finish();
}
