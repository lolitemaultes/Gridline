// Gridline — K-396: comprehensive native plugin presets audit + preset format import/export tests.
// Set GL_DUMP_PRESET_AUDIT=<file> to emit the full catalog audit table.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "../Check.h"
#include "../Hermetic.h"
#include "../../src/core/Json.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/Presets.h"
#include "../../src/core/flp/FlpPresets.h"
#include "../../src/host/Backend.h"
#include "../../src/host/HostedPlugins.h"
#include "../../src/host/PresetFormats.h"
#include "../../src/host/StateConvert.h"
#include "../../src/packs/plasma/plasma.h"

using namespace gl;
namespace fs = std::filesystem;
namespace pf = gl::host::presets;

namespace {

const char* kindLabel(PluginKind k) {
  switch (k) {
    case PluginKind::Generator: return "Instrument";
    case PluginKind::Effect: return "Effect";
    case PluginKind::NoteFx: return "Note FX";
  }
  return "?";
}

// Synthetic binary plist (bplist00) containing type/subtype/manufacturer ints + name + jucePluginState.
std::string makeBinaryAuPreset(int32_t type, int32_t subtype, int32_t mfr, const std::string& name, const std::string& payload) {
  std::string out = "bplist00";
  std::vector<uint64_t> offs;
  auto pushInt = [&](int32_t v) {
    offs.push_back(out.size());
    out += static_cast<char>(0x12);  // 4-byte big-endian int
    const uint32_t u = static_cast<uint32_t>(v);
    for (int s = 24; s >= 0; s -= 8) out += static_cast<char>((u >> s) & 0xFF);
  };
  auto pushBytes = [&](uint8_t tag, const std::string& s) {
    offs.push_back(out.size());
    if (s.size() < 15) {
      out += static_cast<char>((tag << 4) | static_cast<uint8_t>(s.size()));
    } else {
      out += static_cast<char>((tag << 4) | 0x0F);
      out += static_cast<char>(0x11);  // 2-byte length
      out += static_cast<char>((s.size() >> 8) & 0xFF);
      out += static_cast<char>(s.size() & 0xFF);
    }
    out += s;
  };
  // Object 0: dict with 5 entries
  offs.push_back(out.size());
  out += static_cast<char>(0xD5);  // dict, 5 pairs
  for (uint8_t k = 1; k <= 5; ++k) out += static_cast<char>(k);   // keys: 1..5
  for (uint8_t v = 6; v <= 10; ++v) out += static_cast<char>(v);  // vals: 6..10
  // Keys 1..5
  pushBytes(0x5, "type");
  pushBytes(0x5, "subtype");
  pushBytes(0x5, "manufacturer");
  pushBytes(0x5, "name");
  pushBytes(0x5, "jucePluginState");
  // Values 6..10
  pushInt(type);
  pushInt(subtype);
  pushInt(mfr);
  pushBytes(0x5, name);
  pushBytes(0x4, payload);

  const uint64_t tableOff = out.size();
  for (uint64_t o : offs) {
    out += static_cast<char>((o >> 8) & 0xFF);
    out += static_cast<char>(o & 0xFF);
  }
  // 32-byte trailer
  out.append(6, '\0');
  out += static_cast<char>(2);  // offset int size = 2
  out += static_cast<char>(1);  // object ref size = 1
  auto putBe64 = [&](uint64_t v) {
    for (int s = 56; s >= 0; s -= 8) out += static_cast<char>((v >> s) & 0xFF);
  };
  putBe64(offs.size());
  putBe64(0);  // top object
  putBe64(tableOff);
  return out;
}

uint32_t cc(const char (&s)[5]) {
  return (static_cast<uint32_t>(static_cast<unsigned char>(s[0])) << 24) |
         (static_cast<uint32_t>(static_cast<unsigned char>(s[1])) << 16) |
         (static_cast<uint32_t>(static_cast<unsigned char>(s[2])) << 8) |
         static_cast<uint32_t>(static_cast<unsigned char>(s[3]));
}

}  // namespace

int main() {
  const std::string tmp = gl::test::hermeticTestEnv("k396_presets_audit");
  const std::string root = (fs::u8path(tmp) / "presets").u8string();
  std::error_code ec;
  fs::create_directories(fs::u8path(root), ec);

  const auto& cat = pluginCatalog();
  expect(!cat.empty(), "pluginCatalog is non-empty");

  std::ofstream dump;
  const char* dumpPath = std::getenv("GL_DUMP_PRESET_AUDIT");
  if (dumpPath && *dumpPath) {
    dump.open(dumpPath, std::ios::trunc);
    dump << "# Gridline Native Plugin Presets Audit (Live Catalog)\n\n";
    dump << "| Type | Name | Category | Kind | Hidden | Params | Factory Presets | Own Bar | Sample | Round-Trip |\n";
    dump << "|---|---|---|---|---|---:|---:|---|---|---|\n";
  }

  int zeroFactory = 0, oneFactory = 0, roundTripFails = 0, badValues = 0;
  for (const PluginInfo& info : cat) {
    size_t factoryCount = info.presets.size();
    if (info.type == packs::plasma::kType) factoryCount += packs::plasma::factoryDataPresets().size();

    // Check every factory preset produces finite, normalized values.
    bool presetsOk = true;
    for (size_t i = 0; i < info.presets.size(); ++i) {
      PluginState st = presetState(info, i);
      if (st.type != info.type || st.params.size() != info.params.size()) presetsOk = false;
      for (float v : st.params)
        if (!std::isfinite(v)) presetsOk = false;
    }
    if (!presetsOk) ++badValues;

    // Round-trip savePreset -> loadPreset with modified params, data, ins, warp.
    PluginState st = info.presets.empty() ? defaultPluginState(info.type) : presetState(info, 0);
    if (!info.params.empty()) {
      const ParamDesc& d = info.params[0];
      st.params[0] = static_cast<float>(d.clamp(d.fromNormalized(0.73)));
    }
    if (st.data.empty()) st.data = "audit-data-payload";
    st.ins = "audit-ins-payload";
    const bool saved = savePreset(root, st, "Audit/RoundTrip", "K-396 audit");
    const auto listed = listPresets(root, info.type);
    PluginState loaded;
    const bool okLoad = saved && !listed.empty() && loadPreset(listed.back().file, info.type, loaded);
    bool exact = okLoad && loaded.type == st.type && loaded.params.size() == st.params.size() && loaded.data == st.data && loaded.ins == st.ins;
    if (exact) {
      for (size_t k = 0; k < st.params.size(); ++k)
        if (std::fabs(loaded.params[k] - st.params[k]) > 1e-4f) exact = false;
    }
    if (!exact) ++roundTripFails;

    if (!info.hidden) {
      if (factoryCount == 0) {
        ++zeroFactory;
        std::printf("ZERO_FACTORY: %s (%s, %s, %s, params=%zu)\n", info.type.c_str(), info.name.c_str(), info.category.c_str(),
                    kindLabel(info.kind), info.params.size());
      } else if (factoryCount == 1) {
        ++oneFactory;
        std::printf("ONE_FACTORY: %s (%s, %s, %s, params=%zu)\n", info.type.c_str(), info.name.c_str(), info.category.c_str(),
                    kindLabel(info.kind), info.params.size());
      }
    }
    if (dump) {
      dump << "| `" << info.type << "` | " << info.name << " | " << info.category << " | " << kindLabel(info.kind) << " | "
           << (info.hidden ? "yes" : "no") << " | " << info.params.size() << " | " << factoryCount << " | "
           << (info.ownPresetBar ? "yes" : "no") << " | " << (info.usesSample ? "yes" : "no") << " | " << (exact ? "ok" : "FAIL") << " |\n";
    }
  }
  std::printf("# Catalog summary: %zu plugins total, %d visible with 0 presets, %d visible with 1 preset, %d round-trip fails, %d bad values\n",
              cat.size(), zeroFactory, oneFactory, roundTripFails, badValues);

  expect(badValues == 0, "all factory presets produce finite, valid normalized parameters");
  expect(roundTripFails == 0, "all native plugins round-trip savePreset -> listPresets -> loadPreset");
  expect(zeroFactory == 0, "every non-hidden native plugin has factory presets");

  // ---- PresetFormats: .fxp (chunk + param), .fxb (chunk + param), .vstpreset, .aupreset (XML + binary), .clap-preset
  {
    const std::string fmtDir = (fs::u8path(tmp) / "formats").u8string();
    fs::create_directories(fs::u8path(fmtDir), ec);

    // 1. VST3 .vstpreset round-trip
    PluginState v3;
    v3.type = "vst3:0123456789ABCDEF0123456789ABCDEF";
    v3.data = host::encodeState("COMPONENT_BYTES_1234", "CONTROLLER_BYTES_56");
    const std::string v3File = (fs::u8path(fmtDir) / "Lead.vstpreset").u8string();
    std::string err;
    expect(pf::exportToFile(v3, v3File, "Warm Lead", &err), "export .vstpreset");
    pf::Decoded dv3;
    expect(pf::decodeFile(v3File, dv3) && dv3.format == pf::Format::VstPreset && dv3.pluginType == v3.type && dv3.stateData == v3.data,
           "decode .vstpreset restores class id, component and controller state");
    PluginState impV3;
    expect(pf::importForPlugin(v3File, v3.type, impV3, nullptr, &err) && impV3.data == v3.data, "importForPlugin .vstpreset exact");

    // 2. VST2 .fxp (chunk) & .fxb (chunk) round-trip
    PluginState v2c;
    v2c.type = "vst2:54535432";
    v2c.data = "vst2c1:" + host::base64Encode("VST2_CHUNK_DATA_XYZ");
    const std::string fxpFile = (fs::u8path(fmtDir) / "Patch.fxp").u8string();
    const std::string fxbFile = (fs::u8path(fmtDir) / "Bank.fxb").u8string();
    expect(pf::exportToFile(v2c, fxpFile, "My Chunk", &err), "export chunk .fxp");
    expect(pf::exportToFile(v2c, fxbFile, "My Bank", &err), "export chunk .fxb");
    pf::Decoded dfxp, dfxb;
    expect(pf::decodeFile(fxpFile, dfxp) && dfxp.format == pf::Format::Fxp && dfxp.pluginType == v2c.type && dfxp.name == "My Chunk" &&
               dfxp.stateData == v2c.data,
           "decode chunk .fxp round-trips");
    expect(pf::decodeFile(fxbFile, dfxb) && dfxb.format == pf::Format::Fxb && dfxb.pluginType == v2c.type && dfxb.stateData == v2c.data,
           "decode chunk .fxb round-trips");

    // 3. VST2 .fxp (param-list FxCk) & .fxb (param-list FxBk) round-trip
    PluginState v2p;
    v2p.type = "vst2:54535433";
    {
      std::string raw(4, '\xFF');
      const float vals[4] = {0.1f, 0.25f, 0.5f, 0.9f};
      raw.append(reinterpret_cast<const char*>(vals), sizeof vals);
      v2p.data = "vst2p1:" + host::base64Encode(raw);
    }
    const std::string fxpPFile = (fs::u8path(fmtDir) / "Params.fxp").u8string();
    const std::string fxbPFile = (fs::u8path(fmtDir) / "ParamsBank.fxb").u8string();
    expect(pf::exportToFile(v2p, fxpPFile, "Param Patch", &err), "export param-list .fxp (FxCk)");
    expect(pf::exportToFile(v2p, fxbPFile, "Param Bank", &err), "export param-list .fxb (FxBk)");
    pf::Decoded dp1, dp2;
    expect(pf::decodeFile(fxpPFile, dp1) && dp1.format == pf::Format::Fxp && dp1.params.size() == 4 && std::fabs(dp1.params[2] - 0.5f) < 1e-6f,
           "decode param-list .fxp (FxCk) restores params");
    expect(pf::decodeFile(fxbPFile, dp2) && dp2.format == pf::Format::Fxb && dp2.programCount == 1 && dp2.params.size() == 4 &&
               std::fabs(dp2.params[3] - 0.9f) < 1e-6f,
           "decode param-list .fxb (FxBk) restores program params");

    // 4. AU .aupreset (XML + binary bplist00) round-trip
    PluginState au;
    au.type = "au:aumu/Test/GRID";
    const std::string xmlPlist = host::xstate::auClassInfoXml(cc("aumu"), cc("Test"), cc("GRID"), "Glass Pad", "AU_JUCE_STATE_PAYLOAD");
    au.data = "au1:" + host::base64Encode(xmlPlist);
    const std::string auFile = (fs::u8path(fmtDir) / "GlassPad.aupreset").u8string();
    expect(pf::exportToFile(au, auFile, "Glass Pad", &err), "export XML .aupreset");
    pf::Decoded dau;
    expect(pf::decodeFile(auFile, dau) && dau.format == pf::Format::AuPreset && dau.pluginType == au.type && dau.name == "Glass Pad" &&
               dau.stateData == au.data,
           "decode XML .aupreset round-trips");
    const std::string binPlist = makeBinaryAuPreset(static_cast<int32_t>(cc("aufx")), static_cast<int32_t>(cc("Comp")),
                                                    static_cast<int32_t>(cc("GRID")), "Bin Comp", "BIN_PAYLOAD");
    pf::Decoded dauBin;
    expect(pf::decodeBytes(binPlist, "BinComp.aupreset", dauBin) && dauBin.format == pf::Format::AuPreset &&
               dauBin.pluginType == "au:aufx/Comp/GRID" && dauBin.name == "Bin Comp",
           "decode binary bplist00 .aupreset");

    // 5. CLAP .clap-preset round-trip
    PluginState cl;
    cl.type = "clap:com.example.synth";
    cl.data = "clap1:" + host::base64Encode("CLAP_RAW_STATE_99");
    const std::string clFile = (fs::u8path(fmtDir) / "Air.clap-preset").u8string();
    expect(pf::exportToFile(cl, clFile, "Air Pad", &err), "export .clap-preset");
    pf::Decoded dcl;
    expect(pf::decodeFile(clFile, dcl) && dcl.format == pf::Format::ClapPreset && dcl.pluginType == cl.type && dcl.name == "Air Pad" &&
               dcl.stateData == cl.data,
           "decode .clap-preset round-trips");

    // 6. Cross-format import: .aupreset (JUCE state) -> VST3 & CLAP
    PluginState crossV3, crossClap;
    expect(pf::importForPlugin(auFile, "vst3:ABCDEF019182FAEB4752494454657374", crossV3, nullptr, &err) &&
               crossV3.data.compare(0, 7, "vst3s1:") == 0,
           "cross-format import: .aupreset -> VST3");
    expect(pf::importForPlugin(auFile, "clap:com.grid.test", crossClap, nullptr, &err) &&
               crossClap.data.compare(0, 6, "clap1:") == 0,
           "cross-format import: .aupreset -> CLAP");

    // 7. Malformed / truncated / garbage inputs must fail cleanly without crashing
    const std::vector<std::pair<std::string, std::string>> badInputs = {
        {"empty.vstpreset", ""},
        {"short.vstpreset", "VST3\x01\x00\x00\x00"},
        {"badcid.vstpreset", std::string("VST3\x01\x00\x00\x00", 8) + std::string(32, 'Z') + std::string(8, '\0')},
        {"badlist.vstpreset", std::string("VST3\x01\x00\x00\x00", 8) + std::string(32, '0') + std::string("\xFF\xFF\xFF\x7F\x00\x00\x00\x00", 8)},
        {"trunc.fxp", std::string("CcnK\x00\x00\x00\x20" "FPCh\x00\x00\x00\x01TEST", 20)},
        {"hugechunk.fxp", std::string("CcnK\x00\x00\x00\x50" "FPCh\x00\x00\x00\x01TEST\x00\x00\x00\x01\x00\x00\x00\x01", 28) + std::string(28, 'A') + std::string("\x7F\xFF\xFF\xFF", 4)},
        {"badbank.fxb", std::string("CcnK\x00\x00\x00\x10" "FxBk\x00\x00\x00\x02TEST\x00\x00\x00\x01\x00\x00\x00\x05", 28)},
        {"badxml.aupreset", "<plist><dict><key>type</key><integer>notanint</integer></dict></plist>"},
        {"badbin.aupreset", "bplist00truncated"},
        {"badjson.clap-preset", "{not valid json"},
        {"nostate.clap-preset", "{\"format\":\"gridline-clap-preset\",\"clapId\":\"x\"}"},
        {"garbage.fxp", "not a preset at all"},
    };
    bool allBadRejected = true;
    for (const auto& [fn, bytes] : badInputs) {
      pf::Decoded d;
      if (pf::decodeBytes(bytes, fn, d)) allBadRejected = false;
    }
    expect(allBadRejected, "all malformed / truncated preset inputs are cleanly rejected");
  }

  return finish();
}
