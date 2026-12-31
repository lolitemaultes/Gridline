// Gridline — FLP import: what a "Fruity Wrapper" instance becomes on this computer: the installed plugin, or the
// built-in stand-in for one that is missing (FlpWrapper.cpp parses the instance and decides the order).
//
// K-484: apart from FlpWrapper.cpp because the plugin formats, the scan and the Serum reader hang on it. A
// single-plugin file hosts nothing, so it names none of this (its wrapperHosting() is nullptr), except the plugins
// that are stand-ins themselves (wrapperStandIn(), cmake/GridlineSingles.cmake).
#include "FlpWrapper.h"
#include "../../host/CrossFormat.h"
#include <cctype>
#include <memory>
#include <set>
#include "../../host/HostedPlugins.h"
#include "../PluginStandIn.h"
#include "../../engine/Program.h"

namespace gl::flp {

namespace {

std::string fold(const std::string& s) {
  std::string o;
  for (char c : s)
    if (std::isalnum(static_cast<unsigned char>(c))) o += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return o;
}

}  // namespace

WrapperMatch matchWrapper(const WrapperInfo& w) {
  WrapperMatch m;
  const std::string saved = w.savedType();
  if (!saved.empty() && host::hostedClass(saved) && !standin::hidden(saved, w.name)) {
    m.type = saved;
    m.byId = true;
    m.stateKept = true;
    return m;
  }
  const char* own = w.format == WrapperInfo::Vst2 ? "vst2" : w.format == WrapperInfo::Vst3 ? "vst3" : "au";
  const std::string name = fold(w.name), vendor = fold(w.vendor);
  if (name.empty() && saved.empty()) return m;
  std::shared_ptr<const host::HostedClass> sameFormat;
  std::set<std::string> vendors;  // vendors of the name matches
  for (const auto& c : host::hostedClasses()) {
    if (name.empty() || c->format != own || c->instrument != w.instrument || fold(c->name) != name || standin::hidden(c->type, c->name)) continue;
    if (!vendor.empty() && !c->vendor.empty() && fold(c->vendor).find(vendor) == std::string::npos && vendor.find(fold(c->vendor)) == std::string::npos)
      continue;
    vendors.insert(fold(c->vendor));
    if (!sameFormat) sameFormat = c;
  }
  // No vendor saved and several vendors make a plugin of that name: no
  // guess (another company's plugin is not this plugin).
  if (sameFormat && !(vendor.empty() && vendors.size() > 1)) {
    m.type = sameFormat->type;
    m.stateKept = true;  // same format, different id (version): the state usually still loads
    return m;
  }
  // K-78: another format of the same plugin, found and converted as projects do.
  host::ident::Identity id;
  id.type = saved;
  id.name = w.name;
  id.vendor = w.vendor;
  id.instrument = w.instrument ? 1 : 0;
  const auto ranked = host::xformat::candidatesFor(id);
  const host::ident::Candidate* pick = host::ident::autoPick(ranked);
  if (!pick) return m;
  m.type = pick->cls->type;
  PluginState st;
  st.type = saved;
  st.data = w.data;
  host::xformat::Conversion cv;
  if (host::xformat::convert(st, id, *pick->cls, pick->confidence, cv)) {
    m.movedData = cv.state.data;
    m.ident = cv.state.ident;
  }
  return m;
}

namespace {

bool installed(Context& c, const WrapperInfo& w, const std::string& label, PluginMapping& m) {
  const WrapperMatch mt = matchWrapper(w);
  if (!mt.type.empty()) {
    m.glType = mt.type;
    m.state = defaultPluginState(mt.type);
    if (mt.stateKept) m.state.data = w.data;
    else m.state.data = mt.movedData;
    m.state.ident = mt.ident;
    m.exact = mt.stateKept && !w.data.empty();
    c.report.counts["hosted plugins: installed"]++;
    if (!mt.stateKept) {
      auto cls = host::hostedClass(mt.type);
      const std::string as = cls ? std::string(cls->formatLabel()) : std::string("another format");
      c.report.warn(mt.movedData.empty() ? label + ": opened the " + as + " version; its saved settings could not be carried over"
                                         : label + ": opened the " + as + " version; its saved settings were carried over");
    }
    // Automation of the wrapper's parameters (FL index → plugin parameter).
    if (auto cls = host::hostedClass(mt.type); cls && mt.stateKept) {
      std::vector<uint32_t> ids = w.paramIds;
      const bool byIndex = w.format != WrapperInfo::Vst3;  // VST2 / AU: FL index = parameter id
      auto index = [cls, ids, byIndex](int fl) -> int {
        if (fl < 0) return -1;
        uint32_t id = byIndex ? static_cast<uint32_t>(fl) : (static_cast<size_t>(fl) < ids.size() ? ids[static_cast<size_t>(fl)] : 0xFFFFFFFFu);
        for (size_t k = 0; k < cls->params.size(); ++k)
          if (cls->params[k].id == id) return static_cast<int>(k);
        return -1;
      };
      m.param = index;
      m.value = [cls, index](int fl, double v) {
        int k = index(fl);
        return k < 0 ? v : cls->fromNormalized(static_cast<size_t>(k), v);
      };
    }
    return true;
  }
  return false;
}

bool installedSerum(Context& c, const WrapperInfo& w, const std::string& label, PluginMapping& m) {
  // K-399: Reference-synth fallback rule: before falling back to Plasma, prefer an installed
  // Serum / Serum 2 in any format (VST3/AU/CLAP/VST2), and prefer installed Serum 2 for Serum 1
  // material when Serum 1 is missing. Fall back to Plasma ONLY when no suitable counterpart is installed.
  if (const standin::Family fam = standin::familyOf(w.savedType(), w.name, w.vendor);
      fam == standin::Family::Serum1 || fam == standin::Family::Serum2) {
    const standin::SerumResolution r = standin::resolveSerumReference(fam, w.savedType(), w.name, w.vendor);
    if (!r.usedPlasma && !r.type.empty()) {
      if (auto cls = host::hostedClass(r.type)) {
        PluginState saved;
        saved.type = w.savedType();
        saved.data = w.data;
        host::ident::Identity id;
        id.type = saved.type;
        id.name = w.name;
        id.vendor = w.vendor;
        id.instrument = 1;
        host::xformat::Conversion cv;
        if (host::xformat::convert(saved, id, *cls, host::ident::Confidence::High, cv)) {
          if (r.upgradedToSerum2) {
            cv.note.via = "upgrade";
            cv.note.how = "Serum -> Serum 2" + (cv.note.how.empty() ? std::string() : " (" + cv.note.how + ")");
          }
          Json ij;
          if (!cv.state.ident.empty() && jsonParse(cv.state.ident, ij) && ij.is(Json::Type::Object)) {
            ij.object["load"] = host::xformat::toJson(cv.note);
            cv.state.ident = jsonCompact(ij);
          }
          m.glType = r.type;
          m.state = cv.state;
          m.exact = false;
          c.report.counts["hosted plugins: installed"]++;
          c.report.warn(r.notice.empty() ? label + ": opened installed " + cls->name + " (" + cls->formatLabel() + ")" : r.notice);
          return true;
        }
      }
    }
  }
  return false;
}

bool unscanned(const std::string& type) {
  const host::MissingStatus ms = host::missingStatus(type);
  return ms == host::MissingStatus::NotScannedYet || ms == host::MissingStatus::Scanning;
}

void reportMissing(Context& c, const std::string& label, const std::string& type) {
  const host::MissingStatus ms = host::missingStatus(type);
  if (ms == host::MissingStatus::FormatDisabled) {
    c.report.counts["hosted plugins: format disabled (kept with their state)"]++;
    c.report.unmapped[label + " - format disabled (kept with its state)"]++;
  } else {
    c.report.counts["hosted plugins: missing (kept with their state)"]++;
    c.report.unmapped[label + " - not installed (kept with its state)"]++;
  }
}

}  // namespace

const WrapperHosting& hostedPluginsOfWrappers() {
  static constexpr WrapperHosting h = {installed, installedSerum, unscanned, reportMissing};
  return h;
}

bool standInForWrapped(Context& c, const WrapperInfo& w, const std::string& label, PluginMapping& m) {
  if (const standin::Family fam = standin::familyOf(w.savedType(), w.name, w.vendor); fam != standin::Family::None) {
    auto orig = std::make_shared<PluginState>();
    orig->type = w.savedType();
    orig->data = w.data;
    PluginState st;
    if (standin::makeStandIn(*orig, w.name, w.vendor, st)) {
      m.glType = st.type;
      m.state = st;
      m.exact = false;
      const WrapperHosting* hosting = wrapperHosting();
      const bool unscanned = !hosting || hosting->unscanned(w.savedType());  // (a file that hosts nothing never scans)
      c.report.counts[unscanned ? "hosted plugins: not scanned yet, opened with a built-in stand-in"
                                : "hosted plugins: missing, opened with a built-in stand-in"]++;
      const PluginInfo* si = findPlugin(st.type);
      const std::string by = fam == standin::Family::Kilohearts ? "Gridline Suite Mini " + (si ? si->name : st.type) : std::string(standin::standInName(fam));
      c.report.warn(label + (unscanned ? ": not scanned yet; " : ": not installed; ") + by +
                    " plays it (approximate), the plugin and its settings are kept");
      const std::vector<uint32_t> ids = w.paramIds;
      const bool byIndex = w.format != WrapperInfo::Vst3;
      auto link = [fam, orig, ids, byIndex](int fl, standin::ParamLink& l) {
        if (fl < 0) return false;
        const uint32_t id = byIndex ? static_cast<uint32_t>(fl) : (static_cast<size_t>(fl) < ids.size() ? ids[static_cast<size_t>(fl)] : 0xFFFFFFFFu);
        const int k = standin::paramIndexOfId(fam, orig->type, id);
        return k >= 0 && standin::paramLink(fam, *orig, k, l);
      };
      m.param = [link](int fl) {
        standin::ParamLink l;
        return link(fl, l) ? l.standin : -1;
      };
      const std::string type = st.type;
      m.value = [link, type](int fl, double v) {
        standin::ParamLink l;
        const PluginInfo* info = findPlugin(type);
        if (!info || !link(fl, l) || l.standin >= static_cast<int>(info->params.size())) return v;
        return info->params[static_cast<size_t>(l.standin)].fromNormalized(l.map(static_cast<float>(v)));
      };
      return true;
    }
  }
  return false;
}

}  // namespace gl::flp
