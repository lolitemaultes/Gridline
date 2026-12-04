// Gridline tests — K-399: Reference-synth fallback loading rule.
// Deterministic matrix tests with stand-in/mock plugin registries covering:
//   (Both S1+S2 installed, Only S1 installed, Only S2 installed, Neither installed)
//   × (S1 project ref, S2 project ref)
//   × (VST3, AU, CLAP, VST2)
// across project load (Project.cpp / xformat + standin), saved Plasma stand-in upgrade,
// FLP wrapper import, and .SerumPreset / .fxp preset resolution.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>
#include "../Check.h"
#include "../Hermetic.h"
#include "core/Json.h"
#include "core/PluginInfo.h"
#include "core/PluginStandIn.h"
#include "core/Project.h"
#include "core/Song.h"
#include "core/flp/Flp.h"
#include "core/flp/FlpExport.h"
#include "core/flp/FlpWrapper.h"
#include "host/Backend.h"
#include "host/CrossFormat.h"
#include "host/HostedPlugins.h"
#include "host/PluginPrefs.h"
#include "host/PluginScan.h"
#include "host/StateConvert.h"
#include "packs/plasma/plasma.h"

using namespace gl;
namespace fs = std::filesystem;
namespace pl = gl::packs::plasma;

namespace {

constexpr const char* kS1Vst2 = "vst2:58667358";
constexpr const char* kS1Au   = "au:aumu/XfsX/XFER";
constexpr const char* kS1Vst3 = "vst3:56535458667358736572756D00000000";
constexpr const char* kS1Clap = "clap:com.xferrecords.serum";

constexpr const char* kS2Vst3 = "vst3:56534558667350736572756D20320000";
constexpr const char* kS2Au   = "au:aumu/Xf2X/XFER";
constexpr const char* kS2Clap = "clap:com.xferrecords.serum2";

const std::vector<std::string> kAllMockTypes = {kS1Vst2, kS1Au, kS1Vst3, kS1Clap, kS2Vst3, kS2Au, kS2Clap};

void registerMock(const std::string& type, const std::string& name, const std::string& fmt) {
  host::ScanResult r;
  r.format = fmt;
  r.bundle = "/fake/" + fmt + "/" + name;
  r.ok = true;
  host::ScannedClass c;
  c.uid = type.substr(type.find(':') + 1);
  c.name = name;
  c.vendor = "Xfer Records";
  c.instrument = true;
  host::ScannedParam p;
  p.id = 0;
  p.title = "Master Vol";
  c.params.push_back(p);
  r.classes.push_back(c);
  host::registerScanResult(r);
}

std::vector<uint8_t> zlibStored(const std::vector<uint8_t>& data) {
  std::vector<uint8_t> z = {0x78, 0x01};
  size_t pos = 0;
  do {
    const size_t len = std::min<size_t>(data.size() - pos, 65535);
    z.push_back(pos + len >= data.size() ? 1 : 0);
    z.push_back(static_cast<uint8_t>(len));
    z.push_back(static_cast<uint8_t>(len >> 8));
    z.push_back(static_cast<uint8_t>(~len));
    z.push_back(static_cast<uint8_t>(~len >> 8));
    z.insert(z.end(), data.begin() + static_cast<std::ptrdiff_t>(pos), data.begin() + static_cast<std::ptrdiff_t>(pos + len));
    pos += len;
  } while (pos < data.size());
  uint32_t a = 1, b = 0;
  for (uint8_t v : data) a = (a + v) % 65521, b = (b + a) % 65521;
  const uint32_t ad = (b << 16) | a;
  for (int s = 24; s >= 0; s -= 8) z.push_back(static_cast<uint8_t>(ad >> s));
  return z;
}

std::vector<uint8_t> syntheticSerum1Fxp(const std::string& name) {
  std::vector<uint8_t> st(20704, 0);
  std::memcpy(st.data() + 0x4972, name.data(), std::min<size_t>(name.size(), 31));
  const auto chunk = zlibStored(st);
  std::vector<uint8_t> f = {'C', 'c', 'n', 'K', 0, 0, 0, 0, 'F', 'P', 'C', 'h', 0, 0, 0, 1, 'X', 'f', 's', 'X', 0, 0, 0, 1, 0, 0, 0, 1};
  f.resize(0x38, 0);
  std::memcpy(f.data() + 0x1C, name.data(), std::min<size_t>(name.size(), 27));
  const uint32_t n = static_cast<uint32_t>(chunk.size());
  for (int s = 24; s >= 0; s -= 8) f.push_back(static_cast<uint8_t>(n >> s));
  f.insert(f.end(), chunk.begin(), chunk.end());
  const uint32_t total = static_cast<uint32_t>(f.size() - 8);
  for (int k = 0; k < 4; ++k) f[4 + static_cast<size_t>(k)] = static_cast<uint8_t>(total >> (24 - 8 * k));
  return f;
}

std::vector<uint8_t> syntheticSerum2Bytes(const std::string& name) {
  std::vector<uint8_t> cbor;
  auto head = [&](int mt, uint64_t v) {
    if (v < 24) cbor.push_back(static_cast<uint8_t>(mt << 5 | v));
    else cbor.push_back(static_cast<uint8_t>(mt << 5 | 24)), cbor.push_back(static_cast<uint8_t>(v));
  };
  auto str = [&](const std::string& s) {
    head(3, s.size());
    cbor.insert(cbor.end(), s.begin(), s.end());
  };
  head(5, 1);
  str("Oscillator0");
  head(5, 1);
  str("plainParams");
  head(5, 1);
  str("kParamEnable");
  head(0, 1);
  std::vector<uint8_t> z = {0x28, 0xB5, 0x2F, 0xFD, 0xA0};
  const uint32_t n = static_cast<uint32_t>(cbor.size());
  for (int s = 0; s < 32; s += 8) z.push_back(static_cast<uint8_t>(n >> s));
  const uint32_t hdr = (n << 3) | 1u;
  z.push_back(static_cast<uint8_t>(hdr));
  z.push_back(static_cast<uint8_t>(hdr >> 8));
  z.push_back(static_cast<uint8_t>(hdr >> 16));
  z.insert(z.end(), cbor.begin(), cbor.end());
  const std::string meta = "{\"fileType\":\"SerumPreset\",\"presetName\":\"" + name + "\",\"product\":\"Serum2\",\"version\":1}";
  std::vector<uint8_t> out = {'X', 'f', 'e', 'r', 'J', 's', 'o', 'n', 0};
  const uint64_t ml = meta.size();
  for (int s = 0; s < 64; s += 8) out.push_back(static_cast<uint8_t>(ml >> s));
  out.insert(out.end(), meta.begin(), meta.end());
  for (int s = 0; s < 32; s += 8) out.push_back(static_cast<uint8_t>(n >> s));
  for (int s = 0; s < 32; s += 8) out.push_back(static_cast<uint8_t>(2u >> s));
  out.insert(out.end(), z.begin(), z.end());
  return out;
}

std::string stateDataFor(const std::string& type, bool isSerum2) {
  const auto bytes = isSerum2 ? syntheticSerum2Bytes("MatrixPatch") : syntheticSerum1Fxp("MatrixPatch");
  const std::string raw(bytes.begin(), bytes.end());
  if (type.rfind("vst3:", 0) == 0) return host::encodeState(raw, "");
  if (type.rfind("clap:", 0) == 0) return "clap1:" + host::base64Encode(raw);
  if (type.rfind("vst2:", 0) == 0) return "vst2c1:" + host::base64Encode(raw);
  if (type.rfind("au:", 0) == 0) {
    host::xstate::Core core;
    core.ok = true;
    core.bytes = raw;
    if (!isSerum2) core.vst2Id = 0x58667358u;
    return host::xstate::rewrap(core, type, isSerum2 ? "Serum 2" : "Serum");
  }
  return {};
}

Json projectWithPlugin(const std::string& type, bool isSerum2) {
  Song s;
  ensureMixer(s);
  Channel c;
  c.id = s.nextId++;
  c.name = isSerum2 ? "Serum 2" : "Serum";
  c.plugin.type = type;
  c.plugin.params = {0.7f};
  c.plugin.data = stateDataFor(type, isSerum2);
  s.channels.push_back(c);
  return songToJson(s);
}

std::string resolveProject(Json j, std::vector<std::string>& report, std::string* outOriginal = nullptr, std::string* outData = nullptr) {
  report.clear();
  host::xformat::resolveProjectJson(j, &report);
  standin::resolveProjectJson(j, &report);
  const Json& p = j.object["channels"].array[0].object["plugin"];
  if (outOriginal) {
    if (const Json* o = p.find("original")) *outOriginal = jsonCompact(*o);
    else outOriginal->clear();
  }
  if (outData) *outData = p.text("data");
  return p.text("type");
}

void installOnly(const std::vector<std::string>& active) {
  std::vector<std::string> hide;
  for (const auto& t : kAllMockTypes)
    if (std::find(active.begin(), active.end(), t) == active.end()) hide.push_back(t);
  standin::setHiddenPlugins(hide);
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k399_serum_fallback");
  host::pluginPrefs().preferredFormat = "vst3";

  registerMock(kS1Vst2, "Serum", "vst2");
  registerMock(kS1Au,   "Serum", "au");
  registerMock(kS1Vst3, "Serum", "vst3");
  registerMock(kS1Clap, "Serum", "clap");
  registerMock(kS2Vst3, "Serum 2", "vst3");
  registerMock(kS2Au,   "Serum 2", "au");
  registerMock(kS2Clap, "Serum 2", "clap");

  const std::vector<std::string> s1Refs = {kS1Vst3, kS1Au, kS1Clap, kS1Vst2};
  const std::vector<std::string> s2Refs = {kS2Vst3, kS2Au, kS2Clap};

  // =========================================================================
  // 1. Complete matrix: (Both, Only S1, Only S2, Neither) × (S1, S2) × (VST3/AU/CLAP/VST2)
  // =========================================================================

  // --- Scenario A: BOTH Serum 1 (all formats) and Serum 2 (all formats) installed ---
  installOnly(kAllMockTypes);
  for (const auto& ref : s1Refs) {
    std::vector<std::string> rep;
    const std::string got = resolveProject(projectWithPlugin(ref, false), rep);
    expect(got == ref, ("Both installed + S1 ref " + ref + " keeps exact installed S1").c_str());
    expect(got != pl::kType, "Both installed + S1 never swaps to Plasma");
  }
  for (const auto& ref : s2Refs) {
    std::vector<std::string> rep;
    const std::string got = resolveProject(projectWithPlugin(ref, true), rep);
    expect(got == ref, ("Both installed + S2 ref " + ref + " keeps exact installed S2").c_str());
    expect(got != pl::kType, "Both installed + S2 never swaps to Plasma");
  }

  // --- Scenario B: ONLY Serum 1 installed (each single format: VST3, AU, CLAP, VST2) ---
  for (const std::string& installedS1 : s1Refs) {
    installOnly({installedS1});
    // S1 refs in every format MUST load installed S1 (never Plasma!)
    for (const auto& ref : s1Refs) {
      std::vector<std::string> rep;
      std::string data;
      const std::string got = resolveProject(projectWithPlugin(ref, false), rep, nullptr, &data);
      expect(got == installedS1, ("Only S1(" + installedS1 + ") + S1 ref " + ref + " -> installed S1").c_str());
      expect(!data.empty(), ("Only S1(" + installedS1 + ") + S1 ref " + ref + " carries over state").c_str());
      if (ref != installedS1) expect(!rep.empty(), "Cross-format S1 produces clear user notice");
    }
    // S2 refs when ONLY S1 is installed: S1 cannot decode S2 XferJson -> falls back to Plasma keeping original S2 untouched!
    for (const auto& ref : s2Refs) {
      std::vector<std::string> rep;
      std::string origText;
      const Json proj = projectWithPlugin(ref, true);
      const std::string savedData = proj.object.at("channels").array[0].object.at("plugin").text("data");
      const std::string got = resolveProject(proj, rep, &origText);
      expect(got == pl::kType, ("Only S1(" + installedS1 + ") + S2 ref " + ref + " -> Plasma fallback").c_str());
      standin::Original o;
      expect(standin::fromText(origText, o) && o.type == ref && o.data == savedData,
             ("Only S1 + S2 ref " + ref + " preserves original S2 ref & untouched state").c_str());
      expect(!rep.empty() && rep.front().find("Plasma") != std::string::npos, "Clear notice explains Plasma fallback");
    }
  }

  // --- Scenario C: ONLY Serum 2 installed (each single format: VST3, AU, CLAP) ---
  for (const std::string& installedS2 : s2Refs) {
    installOnly({installedS2});
    // S1 refs MUST prefer installed Serum 2 over Plasma!
    for (const auto& ref : s1Refs) {
      std::vector<std::string> rep;
      std::string origText, data;
      const std::string got = resolveProject(projectWithPlugin(ref, false), rep, &origText, &data);
      expect(got == installedS2, ("Only S2(" + installedS2 + ") + S1 ref " + ref + " -> prefers installed S2 over Plasma").c_str());
      expect(got != pl::kType, "Only S2 + S1 ref NEVER swaps to Plasma");
      expect(!data.empty(), ("Only S2(" + installedS2 + ") + S1 ref " + ref + " carries over state").c_str());
      expect(!rep.empty() && rep.front().find("Serum 2") != std::string::npos, "S1 -> S2 upgrade emits clear notice");
    }
    // S2 refs in every format MUST load installed S2 (never Plasma!)
    for (const auto& ref : s2Refs) {
      std::vector<std::string> rep;
      std::string data;
      const std::string got = resolveProject(projectWithPlugin(ref, true), rep, nullptr, &data);
      expect(got == installedS2, ("Only S2(" + installedS2 + ") + S2 ref " + ref + " -> installed S2").c_str());
      expect(got != pl::kType, "Only S2 + S2 ref NEVER swaps to Plasma");
      expect(!data.empty(), ("Only S2(" + installedS2 + ") + S2 ref " + ref + " carries over state").c_str());
    }
  }

  // --- Scenario D: NEITHER Serum 1 nor Serum 2 installed ---
  installOnly({});
  for (const auto& ref : s1Refs) {
    std::vector<std::string> rep;
    std::string origText;
    const Json proj = projectWithPlugin(ref, false);
    const std::string savedData = proj.object.at("channels").array[0].object.at("plugin").text("data");
    const std::string got = resolveProject(proj, rep, &origText);
    expect(got == pl::kType, ("Neither installed + S1 ref " + ref + " -> Plasma stand-in").c_str());
    standin::Original o;
    expect(standin::fromText(origText, o) && o.type == ref && o.data == savedData,
           ("Neither installed + S1 ref " + ref + " keeps untouched original ref & state").c_str());
    expect(!rep.empty(), "Neither installed + S1 ref emits notice");
  }
  for (const auto& ref : s2Refs) {
    std::vector<std::string> rep;
    std::string origText;
    const Json proj = projectWithPlugin(ref, true);
    const std::string savedData = proj.object.at("channels").array[0].object.at("plugin").text("data");
    const std::string got = resolveProject(proj, rep, &origText);
    expect(got == pl::kType, ("Neither installed + S2 ref " + ref + " -> Plasma stand-in").c_str());
    standin::Original o;
    expect(standin::fromText(origText, o) && o.type == ref && o.data == savedData,
           ("Neither installed + S2 ref " + ref + " keeps untouched original ref & state").c_str());
    expect(!rep.empty(), "Neither installed + S2 ref emits notice");
  }

  // =========================================================================
  // 2. Saved Plasma stand-in upgrades automatically when S2 (or S1) is later installed
  // =========================================================================
  installOnly({});
  Json savedStandInS1 = projectWithPlugin(kS1Vst2, false);
  {
    std::vector<std::string> rep;
    host::xformat::resolveProjectJson(savedStandInS1, &rep);
    standin::resolveProjectJson(savedStandInS1, &rep);
    expect(savedStandInS1.object["channels"].array[0].object["plugin"].text("type") == pl::kType, "saved as Plasma stand-in when neither installed");
  }
  // Open that saved stand-in project on a machine with ONLY Serum 2 CLAP installed -> upgrades to Serum 2 CLAP!
  installOnly({kS2Clap});
  {
    std::vector<std::string> rep;
    const std::string got = resolveProject(savedStandInS1, rep);
    expect(got == kS2Clap, "saved Plasma stand-in for S1 upgrades to installed Serum 2 CLAP");
    expect(!rep.empty() && rep.front().find("Serum 2") != std::string::npos, "stand-in upgrade to S2 emits notice");
  }
  // Open that saved stand-in project on a machine with Serum 1 AU installed -> restores to Serum 1 AU!
  installOnly({kS1Au});
  {
    std::vector<std::string> rep;
    const std::string got = resolveProject(savedStandInS1, rep);
    expect(got == kS1Au, "saved Plasma stand-in for S1 restores to installed Serum 1 AU");
  }

  // =========================================================================
  // 3. Preset file resolution (.SerumPreset & Serum .fxp) obeys the exact K-399 rule
  // =========================================================================
  const fs::path tmp = fs::temp_directory_path() / "gl_test_k399_presets";
  std::error_code ec;
  fs::remove_all(tmp, ec);
  fs::create_directories(tmp, ec);
  const fs::path fxpPath = tmp / "Bass.fxp";
  const fs::path s2Path = tmp / "Lead.SerumPreset";
  {
    const auto b1 = syntheticSerum1Fxp("Bass");
    std::ofstream o1(fxpPath, std::ios::binary);
    o1.write(reinterpret_cast<const char*>(b1.data()), static_cast<std::streamsize>(b1.size()));
    const auto b2 = syntheticSerum2Bytes("Lead");
    std::ofstream o2(s2Path, std::ios::binary);
    o2.write(reinterpret_cast<const char*>(b2.data()), static_cast<std::streamsize>(b2.size()));
  }
  // Only Serum 2 AU installed: both .fxp and .SerumPreset load installed Serum 2 AU (never Plasma)
  installOnly({kS2Au});
  {
    PluginState ps;
    std::string note;
    expect(standin::resolveSerumPreset(fxpPath.u8string(), ps, &note) && ps.type == kS2Au && !ps.data.empty(),
           "resolveSerumPreset(.fxp) with only S2 AU loads S2 AU");
    expect(!note.empty(), "resolveSerumPreset(.fxp) -> S2 AU emits notice");
    expect(standin::resolveSerumPreset(s2Path.u8string(), ps, &note) && ps.type == kS2Au && !ps.data.empty(),
           "resolveSerumPreset(.SerumPreset) with only S2 AU loads S2 AU");
  }
  // Both S1 VST2 and S2 VST3 installed: .fxp loads S1 VST2, .SerumPreset loads S2 VST3
  installOnly({kS1Vst2, kS2Vst3});
  {
    PluginState ps;
    std::string note;
    expect(standin::resolveSerumPreset(fxpPath.u8string(), ps, &note) && ps.type == kS1Vst2,
           "resolveSerumPreset(.fxp) with both installed loads S1");
    expect(standin::resolveSerumPreset(s2Path.u8string(), ps, &note) && ps.type == kS2Vst3,
           "resolveSerumPreset(.SerumPreset) with both installed loads S2");
  }
  // Neither installed: both fall back to Plasma with clear notice
  installOnly({});
  {
    PluginState ps;
    std::string note;
    expect(standin::resolveSerumPreset(fxpPath.u8string(), ps, &note) && ps.type == pl::kType && !note.empty(),
           "resolveSerumPreset(.fxp) with neither installed falls back to Plasma with notice");
    expect(standin::resolveSerumPreset(s2Path.u8string(), ps, &note) && ps.type == pl::kType && !note.empty(),
           "resolveSerumPreset(.SerumPreset) with neither installed falls back to Plasma with notice");
  }

  // =========================================================================
  // 4. FLP wrapper import obeys K-399 (S1 in FLP -> installed S2 when S1 missing)
  // =========================================================================
  {
    installOnly({kS1Vst2});
    Song s;
    ensureMixer(s);
    Channel c;
    c.id = s.nextId++;
    c.name = "Serum";
    c.plugin.type = kS1Vst2;
    c.plugin.params = {0.7f};
    c.plugin.data = stateDataFor(kS1Vst2, false);
    s.channels.push_back(c);

    flp::Bytes flpBytes;
    flp::ExportReport expRep;
    flp::ExportOptions opt;
    opt.useOrigin = false;
    opt.renderInstruments = false;
    expect(flp::exportFlp(s, flpBytes, expRep, opt) && !flpBytes.empty(), "export FLP with Serum 1 VST2 wrapper");
    const fs::path flpPath = tmp / "serum1.flp";
    {
      std::ofstream out(flpPath, std::ios::binary);
      out.write(reinterpret_cast<const char*>(flpBytes.data()), static_cast<std::streamsize>(flpBytes.size()));
    }

    // Only Serum 2 VST3 installed -> FLP Serum 1 channel MUST load Serum 2 VST3 (NOT Plasma!)
    installOnly({kS2Vst3});
    {
      Song song;
      flp::Report rep;
      std::string err;
      expect(gl::importFlp(flpPath.u8string(), song, rep, &err), "FLP import succeeds with only S2 VST3 installed");
      expect(!song.channels.empty() && song.channels[0].plugin.type == kS2Vst3,
             "FLP Serum 1 wrapper loads installed Serum 2 VST3 instead of Plasma");
      expect(!rep.warnings.empty(), "FLP Serum 1 -> Serum 2 emits clear warning notice");
    }

    // Neither installed -> FLP Serum 1 channel falls back to Plasma keeping original S1 untouched
    installOnly({});
    {
      Song song;
      flp::Report rep;
      std::string err;
      expect(gl::importFlp(flpPath.u8string(), song, rep, &err), "FLP import succeeds with neither installed");
      expect(!song.channels.empty() && song.channels[0].plugin.type == pl::kType && standin::isStandIn(song.channels[0].plugin),
             "FLP Serum 1 wrapper falls back to Plasma stand-in when neither installed");
    }
  }

  // =========================================================================
  // 4. An upgrade keeps the original: a project opened with Serum missing and Serum 2 installed,
  //    then saved, opens Serum again (its own state) on a computer that has it, and Plasma (keeping
  //    the original) on one that has neither.
  // =========================================================================
  for (const auto& ref : s1Refs) {
    installOnly({kS2Vst3});
    Json proj = projectWithPlugin(ref, false);
    const std::string savedData = proj.object.at("channels").array[0].object.at("plugin").text("data");
    std::vector<std::string> rep;
    host::xformat::resolveProjectJson(proj, &rep);
    standin::resolveProjectJson(proj, &rep);
    expect(proj.object["channels"].array[0].object["plugin"].text("type") == kS2Vst3, ("upgrade: S1 ref " + ref + " opens installed Serum 2").c_str());
    Json saved;
    {
      standin::NoResolve keep;  // the save writes what is open
      Song song;
      expect(songFromJson(proj, song), "upgrade: the opened project reads back");
      saved = songToJson(song);
    }
    installOnly({ref});
    std::string data;
    const std::string back = resolveProject(saved, rep, nullptr, &data);
    expect(back == ref, ("upgrade: saved with Serum 2, reopened with Serum " + ref + " installed: Serum comes back").c_str());
    expect(data == savedData, ("upgrade: Serum " + ref + " gets its own saved state back, untouched").c_str());
    installOnly({});
    std::string origText;
    const std::string none = resolveProject(saved, rep, &origText);
    standin::Original o;
    expect(none == pl::kType && standin::fromText(origText, o) && o.type == ref && o.data == savedData,
           ("upgrade: saved with Serum 2, reopened with neither: Plasma keeps the Serum " + ref + " original").c_str());
  }

  standin::setHiddenPlugins({});
  fs::remove_all(tmp, ec);
  return finish();
}
