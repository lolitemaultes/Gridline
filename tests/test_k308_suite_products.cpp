// Gridline tests — K-308 / K-309: Gridline Suite & Gridline Suite Mini Product Integrity.
// Verifies across EVERY Suite and Suite Mini plugin:
//   * Consistent product metadata (brand, category, version, vendor == "Gridline")
//   * 100% unique VST3 TUIDs, CLAP IDs, AU 4-char subtypes, and display names across
//     the entire Gridline Suite + Gridline Suite Mini catalog (zero collisions)
//   * Zero third-party DAW or plugin branding in names, categories, IDs, or factory presets
//   * Every single Suite & Suite Mini plugin instantiates cleanly, processes audio without
//     NaN/Inf, saves/restores state round-trip cleanly, and validates all factory presets
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Json.h"
#include "core/PluginInfo.h"
#include "core/PluginSuite.h"
#include "core/Project.h"
#include "core/SuiteState.h"
#include "engine/Effects.h"
#include "engine/Generators.h"
#include "packs/Packs.h"

using namespace gl;

namespace {

constexpr double kSr = 48000.0;
constexpr int kBlock = 256;

std::string toLower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool containsForbiddenBranding(const std::string& raw, std::string& hitOut) {
  static const char* const kForbidden[] = {
      "image-line", "fl studio", "fruity",     "kilohearts", "xfer",       "serum",
      "nicky romero", "kickstart", "cableguys", "ableton",    "steinberg",  "cubase",
      "logic pro",  "pro tools", "fabfilter",  "native instruments", "waves audio",
  };
  const std::string low = toLower(raw);
  for (const char* term : kForbidden) {
    if (low.find(term) != std::string::npos) {
      hitOut = term;
      return true;
    }
  }
  return false;
}

bool allFinite(const std::vector<float>& buf) {
  return std::all_of(buf.begin(), buf.end(), [](float x) { return std::isfinite(x); });
}

void testSuiteMetadataAndUniqueness() {
  const auto& allSuites = suite::suites();
  expect(allSuites.size() == 2, "exactly 2 suites registered (Gridline Suite & Gridline Suite Mini)");

  const suite::Suite* mainSuite = suite::findSuite("gridline");
  const suite::Suite* miniSuite = suite::findSuite("mini");
  expect(mainSuite != nullptr && std::string(mainSuite->name) == "Gridline Suite" && std::string(mainSuite->vendor) == "Gridline",
         "Gridline Suite metadata (name, vendor)");
  expect(miniSuite != nullptr && std::string(miniSuite->name) == "Gridline Suite Mini" && std::string(miniSuite->vendor) == "Gridline",
         "Gridline Suite Mini metadata (name, vendor)");

  const auto& mainMembers = suite::members("gridline");
  const auto& miniMembers = suite::members("mini");
  expect(mainMembers.size() >= 100, "Gridline Suite registers all eligible native plugins");
  expect(miniMembers.size() == 35, "Gridline Suite Mini registers all 35 single-effects");

  std::set<std::string> vst3Uids;
  std::set<std::string> clapIds;
  std::set<uint32_t> auSubtypes;
  std::set<std::string> auPairs;
  std::set<std::string> names;
  std::set<std::string> types;

  int metaOk = 0;
  int total = 0;
  std::vector<std::string> brandViolations;
  std::vector<std::string> idCollisions;

  for (const suite::Suite& su : allSuites) {
    for (const suite::Member& m : suite::members(su.id)) {
      ++total;
      const bool validMeta = m.info != nullptr && m.vendor == "Gridline" && m.brand == su.name && !m.category.empty() &&
                             !m.version.empty() && !m.vst3Category.empty() && !m.clapFeatures.empty() && !m.auTag.empty();
      if (validMeta) ++metaOk;

      // Global collision checks across BOTH suites combined
      const std::string vst3Key = suite::vst3UidText(m.vst3Uid);
      const std::string auPair = suite::fourcc(m.auType) + "/" + suite::fourcc(m.auSubtype);
      if (!types.insert(m.type).second) idCollisions.push_back("duplicate type: " + m.type);
      if (!vst3Uids.insert(vst3Key).second) idCollisions.push_back("duplicate VST3 UID: " + m.type + " " + vst3Key);
      if (!clapIds.insert(m.clapId).second) idCollisions.push_back("duplicate CLAP ID: " + m.type + " " + m.clapId);
      if (!auSubtypes.insert(m.auSubtype).second)
        idCollisions.push_back("duplicate AU 4-char subtype: " + m.type + " " + suite::fourcc(m.auSubtype));
      if (!auPairs.insert(auPair).second) idCollisions.push_back("duplicate AU type/subtype: " + m.type + " " + auPair);
      if (!names.insert(m.name).second) idCollisions.push_back("duplicate display name: " + m.type + " " + m.name);

      // No collision with workstation plugins (Gridline / Gridline FX)
      if (m.clapId == "org.gridline.gridline" || m.clapId == "org.gridline.gridline-fx" || m.auSubtype == 0x4772496Eu ||
          m.auSubtype == 0x47724678u) {
        idCollisions.push_back("collides with workstation plugin: " + m.type);
      }

      // Zero third-party branding checks
      std::string hit;
      if (containsForbiddenBranding(m.name, hit)) brandViolations.push_back(m.type + " name '" + m.name + "' -> " + hit);
      if (containsForbiddenBranding(m.category, hit)) brandViolations.push_back(m.type + " category '" + m.category + "' -> " + hit);
      if (containsForbiddenBranding(m.clapId, hit)) brandViolations.push_back(m.type + " clapId '" + m.clapId + "' -> " + hit);
      for (const auto& pr : m.info->presets) {
        if (containsForbiddenBranding(pr.name, hit))
          brandViolations.push_back(m.type + " preset '" + pr.name + "' -> " + hit);
      }
    }
  }

  for (const auto& c : idCollisions) std::printf("# ID collision: %s\n", c.c_str());
  for (const auto& b : brandViolations) std::printf("# Branding violation: %s\n", b.c_str());
  std::printf("# K-308/K-309 audit: Gridline Suite = %zu, Gridline Suite Mini = %zu, Total = %d\n", mainMembers.size(), miniMembers.size(),
              total);

  expect(metaOk == total, "every Suite & Suite Mini plugin has consistent brand, vendor='Gridline', category, and version");
  expect(idCollisions.empty(), "100% unique VST3 TUIDs, CLAP IDs, AU 4-char subtypes, and names across Suite + Suite Mini");
  expect(brandViolations.empty(), "zero third-party DAW/plugin branding in Suite + Suite Mini names, categories, IDs, and presets");

  // Verify AU Info.plist generation & member list round-trip
  const std::string mainPlist = suite::auComponentsPlist("gridline", 0x00000708u, "GridlineSuiteAUFactory");
  const std::string miniPlist = suite::auComponentsPlist("mini", 0x00000708u, "GridlineSuiteAUFactory");
  expect(mainPlist.find("<key>AudioComponents</key>") == 0 && mainPlist.find("GrLn") != std::string::npos,
         "Gridline Suite AU plist generates valid AudioComponents");
  expect(miniPlist.find("<key>AudioComponents</key>") == 0 && miniPlist.find("Gridline: Trim") != std::string::npos,
         "Gridline Suite Mini AU plist generates valid AudioComponents");

  const std::string ml = suite::memberListText("mini", {"gl.minitrim", "gl.minivault"});
  const auto subset = suite::listedMembers("mini", ml);
  expect(subset.size() == 2, "memberListText / listedMembers selects exact plugin subset");
}

void testEveryPluginAudioStateAndPresets() {
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120.0;
  ctx.ppq = 96;

  int total = 0;
  int instOk = 0;
  int finiteOk = 0;
  int stateOk = 0;
  int presetsOk = 0;
  std::vector<std::string> problems;

  for (const suite::Suite& su : suite::suites()) {
    for (const suite::Member& m : suite::members(su.id)) {
      ++total;
      const PluginInfo& info = *m.info;

      // 1. Preset validation
      bool pValid = true;
      for (const auto& pr : info.presets) {
        if (pr.name.empty()) pValid = false;
        for (const auto& [idx, val] : pr.values) {
          if (idx < 0 || static_cast<size_t>(idx) >= info.params.size() || !std::isfinite(val)) pValid = false;
        }
      }
      // Every Suite Mini plugin must ship factory presets; check all presets are valid
      if (su.id == std::string("mini") && info.presets.empty()) pValid = false;
      if (pValid) ++presetsOk;
      else problems.push_back(m.type + ": invalid or missing factory presets");

      // 2. State save/restore round-trip (Gridline JSON + SuiteState envelope)
      PluginState st = defaultPluginState(m.type);
      if (!info.params.empty()) {
        for (size_t k = 0; k < info.params.size(); ++k) {
          if (info.params[k].kind == ParamKind::Continuous) {
            st.params[k] = static_cast<float>(info.params[k].min + 0.35 * (info.params[k].max - info.params[k].min));
            break;
          }
        }
      }
      const PluginState rtJson = pluginStateFromJson(pluginStateToJson(st));
      const std::string suiteTxt = suitestate::stateText(st, false);
      PluginState rtSuite;
      const bool suiteParsed = suitestate::parse(suiteTxt, rtSuite);
      bool paramsMatch = rtJson.type == st.type && rtJson.params.size() == st.params.size() && suiteParsed &&
                         rtSuite.type == st.type && rtSuite.params.size() == st.params.size();
      for (size_t k = 0; paramsMatch && k < st.params.size(); ++k) {
        if (std::fabs(rtJson.params[k] - st.params[k]) > 1e-4f || std::fabs(rtSuite.params[k] - st.params[k]) > 1e-4f) {
          paramsMatch = false;
        }
      }
      if (paramsMatch) ++stateOk;
      else problems.push_back(m.type + ": state save/restore mismatch");

      // 3. Instantiation + audio processing (zero NaN/Inf)
      ChannelAux aux;
      packs::prepareAux(st, aux);
      std::vector<float> L(kBlock * 4, 0.0f), R(kBlock * 4, 0.0f);
      if (m.instrument) {
        auto gen = createGenerator(m.type);
        if (!gen) {
          problems.push_back(m.type + ": createGenerator returned nullptr");
          continue;
        }
        ++instOk;
        gen->noteOn(1, 60, 0.9f, 0);
        for (int b = 0; b < 4; ++b) {
          if (b == 2) gen->noteOff(1, 0);
          gen->process(st, aux, ctx, L.data() + b * kBlock, R.data() + b * kBlock, kBlock);
        }
      } else {
        auto fx = createEffect(m.type);
        if (!fx) {
          problems.push_back(m.type + ": createEffect returned nullptr");
          continue;
        }
        ++instOk;
        fx->reset();
        for (size_t i = 0; i < L.size(); ++i) {
          L[i] = 0.4f * std::sin(static_cast<float>(i) * 0.04f);
          R[i] = 0.4f * std::sin(static_cast<float>(i) * 0.043f);
        }
        for (int b = 0; b < 4; ++b) {
          fx->processAux(st, aux, ctx, L.data() + b * kBlock, R.data() + b * kBlock, kBlock);
        }
      }

      if (allFinite(L) && allFinite(R)) ++finiteOk;
      else problems.push_back(m.type + ": produced NaN/Inf samples");
    }
  }

  for (const auto& p : problems) std::printf("# Plugin problem: %s\n", p.c_str());
  expect(instOk == total, "every Suite & Suite Mini plugin instantiates cleanly");
  expect(finiteOk == total, "every Suite & Suite Mini plugin processes audio with zero NaN/Inf");
  expect(stateOk == total, "every Suite & Suite Mini plugin saves and restores state round-trip cleanly");
  expect(presetsOk == total, "every Suite & Suite Mini plugin has valid factory presets");
}

}  // namespace

int main() {
  testSuiteMetadataAndUniqueness();
  testEveryPluginAudioStateAndPresets();
  return finish();
}
