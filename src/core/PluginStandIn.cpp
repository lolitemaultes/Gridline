// Gridline: stand-ins for missing Serum / Kickstart / Kilohearts instances (see PluginStandIn.h).
#include "PluginStandIn.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include "../host/CrossFormat.h"
#include "../host/HostedPlugins.h"
#include "../host/PluginGroups.h"
#include "../host/PluginIdentity.h"
#include "../host/PluginPrefs.h"
#include "../host/PresetFormats.h"
#include "../host/StateConvert.h"
#include "../packs/mini/mini_khs.h"
#include "../packs/plasma/plasma.h"
#include "../packs/tideline/tideline.h"
#include "I18n.h"
#include "Params.h"
#include "Project.h"
#include "Song.h"

namespace gl::standin {

namespace {

std::string fold(const std::string& s) {
  std::string o;
  for (unsigned char c : s)
    if (std::isalnum(c)) o += static_cast<char>(std::tolower(c));
  return o;
}

std::mutex& mu() {
  static std::mutex m;
  return m;
}
std::vector<std::string>& testHidden() {
  static std::vector<std::string> v;
  return v;
}

std::vector<std::string> hiddenEntries() {
  std::vector<std::string> out;
  if (const char* env = std::getenv("GRIDLINE_HIDE_PLUGINS")) {
    std::string cur;
    for (const char* p = env;; ++p) {
      if (*p == ',' || *p == 0) {
        if (!cur.empty()) out.push_back(cur);
        cur.clear();
        if (*p == 0) break;
      } else if (*p != ' ') {
        cur += *p;
      }
    }
  }
  std::lock_guard<std::mutex> lk(mu());
  out.insert(out.end(), testHidden().begin(), testHidden().end());
  return out;
}

thread_local int noResolve = 0;

bool isSerum(Family f) { return f == Family::Serum1 || f == Family::Serum2; }
bool isKick(Family f) { return f == Family::Kickstart1 || f == Family::Kickstart2; }

namespace khs = packs::mini::khs;

// "%s" placeholders filled in order (translated texts keep their own word order).
std::string fill(const std::string& text, const std::vector<std::string>& args) {
  std::string out;
  size_t a = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 1 < text.size() && text[i + 1] == 's' && a < args.size()) {
      out += args[a++];
      ++i;
    } else {
      out += text[i];
    }
  }
  return out;
}

// "Not installed: kHs Compressor, using Gridline Suite Mini Press" (where: the track, or "").
std::string khsLine(const std::string& plugin, const std::string& miniType, const std::string& where) {
  const PluginInfo* info = findPlugin(miniType);
  const std::string mini = info ? info->name : miniType;
  const std::string p = where.empty() ? plugin : plugin + " (" + where + ")";
  return fill(i18n::tr("Not installed: %s, using Gridline Suite Mini %s"), {p, mini});
}

Json parse(const std::string& text) {
  Json j;
  if (!jsonParse(text, j)) return Json{};
  return j;
}

// Automation reference of one item kind.
struct Ref {
  Json* item;
  std::string list;  // "automations", "links", "modLinks", "pattern:<id>"
};

// Every automation item of the project, by list.
std::vector<Ref> refs(Json& project) {
  std::vector<Ref> out;
  for (const char* key : {"automations", "links", "modLinks"})
    if (Json* a = project.object.count(key) ? &project.object[key] : nullptr; a && a->is(Json::Type::Array))
      for (auto& it : a->array)
        if (it.is(Json::Type::Object)) out.push_back({&it, key});
  if (auto pit = project.object.find("patterns"); pit != project.object.end() && pit->second.is(Json::Type::Array))
    for (auto& p : pit->second.array) {
      if (!p.is(Json::Type::Object)) continue;
      const std::string list = "pattern:" + std::to_string(static_cast<long long>(p.num("id", 0)));
      if (auto at = p.object.find("automation"); at != p.object.end() && at->second.is(Json::Type::Array))
        for (auto& it : at->second.array)
          if (it.is(Json::Type::Object)) out.push_back({&it, list});
    }
  return out;
}

Json* listOf(Json& project, const std::string& list) {
  if (list.compare(0, 8, "pattern:") == 0) {
    const double id = std::atof(list.c_str() + 8);
    auto pit = project.object.find("patterns");
    if (pit == project.object.end() || !pit->second.is(Json::Type::Array)) return nullptr;
    for (auto& p : pit->second.array)
      if (p.is(Json::Type::Object) && p.num("id", -1) == id) {
        Json& a = p.object["automation"];
        if (!a.is(Json::Type::Array)) a = Json::makeArray();
        return &a;
      }
    return nullptr;
  }
  Json& a = project.object[list];
  if (!a.is(Json::Type::Array)) a = Json::makeArray();
  return &a;
}

// One plugin of the project and the parameter index range it owns.
struct Slot {
  Json* plugin;
  double owner;
  uint32_t base, end;  // parameter indices [base, end) of the owner
  std::string name;    // channel name (report lines)
};

std::vector<Slot> slots(Json& project) {
  std::vector<Slot> out;
  if (auto c = project.object.find("channels"); c != project.object.end() && c->second.is(Json::Type::Array))
    for (auto& ch : c->second.array)
      if (ch.is(Json::Type::Object) && ch.object.count("plugin"))
        out.push_back({&ch.object["plugin"], ch.num("id", 0), kChannelPluginBase, kNoteFxBase, ch.text("name")});
  if (auto m = project.object.find("mixer"); m != project.object.end() && m->second.is(Json::Type::Array))
    for (auto& tr : m->second.array) {
      if (!tr.is(Json::Type::Object)) continue;
      auto s = tr.object.find("slots");
      if (s == tr.object.end() || !s->second.is(Json::Type::Array)) continue;
      for (size_t i = 0; i < s->second.array.size(); ++i) {
        Json& sl = s->second.array[i];
        if (!sl.is(Json::Type::Object) || !sl.object.count("plugin")) continue;
        const uint32_t base = kSlotBase + static_cast<uint32_t>(i) * kSlotStride;
        out.push_back({&sl.object["plugin"], tr.num("id", 0), base, base + kSlotEnable, tr.text("name")});
      }
    }
  return out;
}

bool targets(const Json& item, const Slot& s, int& k) {
  if (item.num("owner", -1) != s.owner) return false;
  const double idx = item.num("index", -1);
  if (idx < s.base || idx >= s.end) return false;
  k = static_cast<int>(idx - s.base);
  return true;
}

// Rewrites an item onto parameter `index` through `fn` (normalized value -> normalized value).
void remapItem(Json& item, const std::string& list, uint32_t index, const std::function<float(float)>& fn) {
  item.object["index"] = Json::makeNumber(index);
  if (list == "automations" || list.compare(0, 8, "pattern:") == 0) {
    const double lo = item.num("min", 0), hi = item.num("max", 1);
    if (auto p = item.object.find("points"); p != item.object.end() && p->second.is(Json::Type::Array))
      for (auto& pt : p->second.array)
        if (pt.is(Json::Type::Array) && pt.array.size() >= 2 && pt.array[1].is(Json::Type::Number))
          pt.array[1].number = static_cast<float>(std::clamp(static_cast<double>(fn(static_cast<float>(lo + (hi - lo) * pt.array[1].number))), 0.0, 1.0));
    item.object.erase("min");
    item.object.erase("max");
  } else {
    const float lo = std::clamp(fn(static_cast<float>(item.num("min", 0))), 0.0f, 1.0f), hi = std::clamp(fn(static_cast<float>(item.num("max", 1))), 0.0f, 1.0f);
    item.object["min"] = Json::makeNumber(lo);
    item.object["max"] = Json::makeNumber(hi);
  }
}

PluginState stateOfJson(const Json& p) { return pluginStateFromJson(p); }

// Links of an original's parameters, cached per state (restores search all of them).
struct LinkCache {
  std::map<int, std::pair<bool, ParamLink>> links;
};
std::shared_ptr<LinkCache> cacheFor(const PluginState& orig) {
  static std::mutex m;
  static std::map<std::string, std::shared_ptr<LinkCache>> all;
  const std::string key = orig.type + "|" + std::to_string(std::hash<std::string>{}(orig.data)) + "|" + std::to_string(orig.data.size());
  std::lock_guard<std::mutex> lk(m);
  auto& c = all[key];
  if (!c) {
    if (all.size() > 32) {
      all.clear();
      return cacheFor(orig);
    }
    c = std::make_shared<LinkCache>();
  }
  return c;
}

bool cachedLink(Family f, const PluginState& orig, int index, ParamLink& out) {
  auto c = cacheFor(orig);
  {
    static std::mutex m;
    std::lock_guard<std::mutex> lk(m);
    if (auto it = c->links.find(index); it != c->links.end()) {
      out = it->second.second;
      return it->second.first;
    }
  }
  ParamLink l;
  bool ok = false;
  if (isSerum(f)) {
    ok = packs::plasma::serumParamLink(orig, index, l.standin, l.curve, l.title);
  } else if (isKick(f)) {
    ok = packs::tideline::kickstartParamLink(orig.type, index, l.standin, l.curve, l.title);
  } else if (f == Family::Kilohearts) {
    if (const khs::Product* p = khs::find(orig.type)) ok = khs::paramLink(*p, orig.type, orig.params.size(), index, l.standin, l.curve, l.title);
  }
  ok = ok && l.standin >= 0 && l.curve.size() >= 2;
  static std::mutex m2;
  std::lock_guard<std::mutex> lk(m2);
  c->links[index] = {ok, l};
  out = l;
  return ok;
}

int paramCount(Family f, const std::string& type, size_t saved) {
  if (isSerum(f)) return packs::plasma::serumParamCount(type);
  if (isKick(f)) return 12;
  if (f == Family::Kilohearts)
    if (const khs::Product* p = khs::find(type)) return static_cast<int>(khs::hostedList(*p, type, saved).size());
  return 0;
}

Json pluginJsonOf(const Original& o) {
  PluginState p;
  p.type = o.type;
  p.params = o.params;
  p.data = o.data;
  p.ins = o.ins;
  Json j = Json::makeObject();
  j.object["type"] = Json::makeString(p.type);
  Json params = Json::makeArray();
  for (float v : p.params) params.array.push_back(Json::makeNumber(v));
  j.object["params"] = params;
  if (!p.data.empty()) j.object["data"] = Json::makeString(p.data);
  if (!p.ins.empty()) j.object["ins"] = Json::makeString(p.ins);
  return j;
}

// Stand-in plugin -> original, with its automation items put back.
void restoreSlot(Json& project, Slot& s, const Original& o, std::vector<std::string>* report) {
  const Family f = familyOf(o.type, o.name, o.vendor);
  PluginState orig;
  orig.type = o.type;
  orig.params = o.params;
  orig.data = o.data;
  orig.ins = o.ins;
  const std::string standinType = s.plugin->text("type");
  *s.plugin = pluginJsonOf(o);
  // 1. recorded items: unchanged ones come back exactly, edited ones are inverted
  std::vector<Json*> done;
  for (const auto& it : o.items) {
    Json was = parse(it.was);
    if (!was.is(Json::Type::Object)) continue;
    Json* list = listOf(project, it.list);
    if (!list) continue;
    if (it.now.empty()) {  // set aside
      if (it.list == "automations") {
        const double id = was.num("id", -1);
        for (auto& a : list->array)
          if (a.is(Json::Type::Object) && a.num("id", -2) == id) {
            a = was;
            done.push_back(&a);
          }
      } else {
        list->array.push_back(was);
      }
      continue;
    }
    Json* found = nullptr;
    for (auto& a : list->array)
      if (a.is(Json::Type::Object) && jsonCompact(a) == it.now && std::find(done.begin(), done.end(), &a) == done.end()) {
        found = &a;
        break;
      }
    if (found) {
      *found = was;
      done.push_back(found);
      continue;
    }
    // edited since: same clip id (automations), else same target
    Json now = parse(it.now);
    for (auto& a : list->array) {
      if (!a.is(Json::Type::Object) || std::find(done.begin(), done.end(), &a) != done.end()) continue;
      const bool same = it.list == "automations" ? a.num("id", -1) == was.num("id", -2)
                                                 : a.num("owner", -1) == now.num("owner", -2) && a.num("index", -1) == now.num("index", -2);
      if (!same) continue;
      ParamLink l;
      const int k = static_cast<int>(was.num("index", 0) - s.base);
      if (cachedLink(f, orig, k, l)) remapItem(a, it.list, static_cast<uint32_t>(was.num("index", 0)), [&](float v) { return l.unmap(v); });
      else a.object["index"] = Json::makeNumber(was.num("index", 0));
      done.push_back(&a);
      break;
    }
  }
  // 2. other items on the stand-in's parameters (added since, or from an FL import): nearest original parameter
  std::vector<Ref> rs = refs(project);
  for (auto& r : rs) {
    if (std::find(done.begin(), done.end(), r.item) != done.end()) continue;
    int k;
    if (!targets(*r.item, s, k)) continue;
    const int n = paramCount(f, o.type, o.params.size());
    bool moved = false;
    for (int i = 0; i < n && !moved; ++i) {
      ParamLink l;
      if (!cachedLink(f, orig, i, l) || l.standin != k) continue;
      remapItem(*r.item, r.list, s.base + static_cast<uint32_t>(i), [&](float v) { return l.unmap(v); });
      moved = true;
    }
    if (!moved && r.list == "automations") r.item->object["owner"] = Json::makeNumber(kNoId);  // keeps the clip, targets nothing
    else if (!moved) r.item->object["owner"] = Json::makeNumber(-1);                           // dropped below
  }
  for (const char* key : {"links", "modLinks"})
    if (Json* a = listOf(project, key))
      a->array.erase(std::remove_if(a->array.begin(), a->array.end(), [](const Json& j) { return j.num("owner", 0) < 0; }), a->array.end());
  if (auto pit = project.object.find("patterns"); pit != project.object.end() && pit->second.is(Json::Type::Array))
    for (auto& p : pit->second.array)
      if (auto at = p.object.find("automation"); at != p.object.end() && at->second.is(Json::Type::Array))
        at->second.array.erase(std::remove_if(at->second.array.begin(), at->second.array.end(), [](const Json& j) { return j.num("owner", 0) < 0; }),
                               at->second.array.end());
  if (report) report->push_back(pluginNameOf(o.type, o.name, o.vendor) + (s.name.empty() ? "" : " (" + s.name + ")") + ": the installed plugin replaces " + standinType);
}

// Missing original -> stand-in, automation items moved (recorded in the Original).
void convertSlot(Json& project, Slot& s, const std::string& idName, const std::string& idVendor, std::vector<std::string>* report,
                 const std::string& customNotice = "") {
  PluginState orig = stateOfJson(*s.plugin);
  const Family f = familyOf(orig.type, idName, idVendor);
  PluginState st;
  if (!makeStandIn(orig, idName, idVendor, st)) return;
  Original o;
  fromText(st.original, o);
  o.name = pluginNameOf(orig.type, idName, idVendor);
  std::vector<Ref> rs = refs(project);
  for (auto& r : rs) {
    int k;
    if (!targets(*r.item, s, k)) continue;
    Original::Item item;
    item.list = r.list;
    item.was = jsonCompact(*r.item);
    ParamLink l;
    if (cachedLink(f, orig, k, l)) {
      remapItem(*r.item, r.list, s.base + static_cast<uint32_t>(l.standin), [&](float v) { return l.map(v); });
      item.now = jsonCompact(*r.item);
    } else if (r.list == "automations") {
      r.item->object["owner"] = Json::makeNumber(kNoId);  // set aside: the clip stays, targets nothing
    } else {
      r.item->object["owner"] = Json::makeNumber(-1);
    }
    o.items.push_back(std::move(item));
  }
  for (const char* key : {"links", "modLinks"})
    if (Json* a = listOf(project, key))
      a->array.erase(std::remove_if(a->array.begin(), a->array.end(), [](const Json& j) { return j.num("owner", 0) < 0; }), a->array.end());
  if (auto pit = project.object.find("patterns"); pit != project.object.end() && pit->second.is(Json::Type::Array))
    for (auto& p : pit->second.array)
      if (auto at = p.object.find("automation"); at != p.object.end() && at->second.is(Json::Type::Array))
        at->second.array.erase(std::remove_if(at->second.array.begin(), at->second.array.end(), [](const Json& j) { return j.num("owner", 0) < 0; }),
                               at->second.array.end());
  st.original = toText(o);
  *s.plugin = pluginStateToJson(st);
  if (report) {
    if (!customNotice.empty()) report->push_back(customNotice);
    else if (f == Family::Kilohearts) report->push_back(khsLine(o.name, st.type, s.name));
    else report->push_back(std::string(familyName(f)) + (s.name.empty() ? "" : " (" + s.name + ")") + " is not installed: opens as " + standInName(f));
  }
}

std::string formatLabelOf(const std::string& type) {
  const size_t c = type.find(':');
  const std::string f = c == std::string::npos ? std::string() : type.substr(0, c);
  if (f == "vst3") return "VST3";
  if (f == "vst2") return "VST2";
  if (f == "au") return "AU";
  if (f == "clap") return "CLAP";
  if (f == "lv2") return "LV2";
  return "plugin";
}

std::shared_ptr<const host::HostedClass> findInstalledForFamily(Family f) {
  if (f == Family::None) return nullptr;
  const std::vector<std::string> order = host::formatOrder(host::pluginPrefs().preferredFormat);
  auto rankOf = [&](const std::string& fmt) {
    auto it = std::find(order.begin(), order.end(), fmt);
    return it == order.end() ? static_cast<int>(order.size()) : static_cast<int>(it - order.begin());
  };
  std::shared_ptr<const host::HostedClass> best;
  int bestRank = 1 << 20;
  for (const auto& c : host::hostedClasses()) {
    if (!c || hidden(c->type, c->name)) continue;
    if (isSerum(f) && !c->instrument) continue;
    if (familyOf(c->type, c->name, c->vendor) != f) continue;
    const int rk = rankOf(c->format);
    if (!best || rk < bestRank) {
      best = c;
      bestRank = rk;
    }
  }
  return best;
}

// K-399: upgrades/moves a hosted Serum slot to an installed counterpart (cross-format or S1 -> S2).
bool upgradeSlotToInstalled(Json& project, Slot& s, const SerumResolution& r, std::vector<std::string>* report) {
  auto cls = host::hostedClass(r.type);
  if (!cls) return false;
  PluginState saved = stateOfJson(*s.plugin);
  // The saved plugin is kept as this slot's original (as a stand-in keeps it): its reference, its own
  // state and its automation items, so a computer that has it installed opens it again.
  Original orig;
  orig.type = saved.type;
  if (const Json* ij = s.plugin->find("ident"); ij && ij->is(Json::Type::Object)) orig.name = ij->text("name"), orig.vendor = ij->text("vendor");
  if (orig.name.empty()) orig.name = pluginNameOf(saved.type, orig.name, orig.vendor);
  orig.params = saved.params;
  orig.data = saved.data;
  orig.ins = saved.ins;
  const host::ident::Identity id = host::xformat::savedIdentity(saved, s.name);
  host::xformat::Conversion cv;
  if (!host::xformat::convert(saved, id, *cls, host::ident::Confidence::High, cv)) return false;
  if (r.upgradedToSerum2) {
    cv.note.via = "upgrade";
    cv.note.how = "Serum -> Serum 2" + (cv.note.how.empty() ? std::string() : " (" + cv.note.how + ")");
  }
  Json nj = pluginStateToJson(cv.state);
  Json* ij = nullptr;
  if (auto it = nj.object.find("ident"); it != nj.object.end() && it->second.is(Json::Type::Object)) ij = &it->second;
  if (!ij) {
    nj.object["ident"] = host::ident::toJson(host::ident::identityOf(*cls));
    ij = &nj.object["ident"];
  }
  ij->object["load"] = host::xformat::toJson(cv.note);
  // Remap automation / links to the new parameter indices where matched by name (each recorded, so a
  // restore puts it back exactly).
  if (!cv.indexMap.empty()) {
    for (auto& ref : refs(project)) {
      int k = -1;
      if (!targets(*ref.item, s, k)) continue;
      Original::Item item;
      item.list = ref.list;
      item.was = jsonCompact(*ref.item);
      const int to = k >= 0 && static_cast<size_t>(k) < cv.indexMap.size() ? cv.indexMap[static_cast<size_t>(k)] : -1;
      if (to >= 0) ref.item->object["index"] = Json::makeNumber(s.base + static_cast<uint32_t>(to));
      else ref.item->object["owner"] = Json::makeNumber(static_cast<double>(kNoId));
      item.now = jsonCompact(*ref.item);
      orig.items.push_back(std::move(item));
    }
  }
  if (Json oj; jsonParse(toText(orig), oj)) nj.object["original"] = std::move(oj);
  *s.plugin = std::move(nj);
  if (report) report->push_back(r.notice.empty() ? host::xformat::describe(cv.note) : r.notice);
  return true;
}

}  // namespace

// ------------------------------------------------------------------ families
Family familyOf(const std::string& type, const std::string& name, const std::string& vendor) {
  static const std::pair<const char*, Family> ids[] = {
      {"vst3:56534558667350736572756D20320000", Family::Serum2},
      {"au:aumu/Xf2X/XFER", Family::Serum2},
      {"vst2:58667358", Family::Serum1},
      {"au:aumu/XfsX/XFER", Family::Serum1},
      {"vst3:56535458667358736572756D00000000", Family::Serum1},
      {"vst3:ABCDEF019182FAEB43614E52434E4B32", Family::Kickstart2},
      {"vst2:434E4B32", Family::Kickstart2},
      {"au:aumf/CNK2/CaNR", Family::Kickstart2},
  };
  for (const auto& [id, f] : ids)
    if (type == id) return f;
  if (type.compare(0, 5, "clap:") == 0) {
    const std::string u = fold(type.substr(5));
    if (u.find("xfer") != std::string::npos) {
      if (u.find("serum2") != std::string::npos) return Family::Serum2;
      if (u.find("serum") != std::string::npos) return Family::Serum1;
    }
  }
  if (khs::find(type)) return Family::Kilohearts;
  if (!isHostedType(type)) return Family::None;
  std::string useName = name, useVendor = vendor;
  if (useName.empty()) {
    if (auto cls = host::hostedClass(type)) {
      useName = cls->name;
      if (useVendor.empty()) useVendor = cls->vendor;
    }
  }
  if (useName.empty()) return Family::None;
  if (khs::find("", useName, useVendor)) return Family::Kilohearts;
  // By name + vendor (FL projects name the plugin; other builds have other ids).
  const std::string n = fold(useName), v = fold(useVendor);
  const bool xfer = v.empty() || v.find("xfer") != std::string::npos;
  const bool kick = v.empty() || v.find("sonicacademy") != std::string::npos || v.find("nickyromero") != std::string::npos ||
                    v.find("kickstart") != std::string::npos;
  if (xfer && (n == "serum2" || n == "serum2x64")) return Family::Serum2;
  if (xfer && (n == "serum" || n == "serumx64")) return Family::Serum1;
  if (kick && (n == "kickstart2" || n == "kickstart2x64")) return Family::Kickstart2;
  if (kick && (n == "kickstart" || n == "kickstartx64")) return Family::Kickstart1;
  return Family::None;
}

const char* familyName(Family f) {
  switch (f) {
    case Family::Serum1: return "Serum";
    case Family::Serum2: return "Serum 2";
    case Family::Kickstart1: return "Kickstart";
    case Family::Kickstart2: return "Kickstart 2";
    case Family::Kilohearts: return "Kilohearts";
    default: return "";
  }
}
const char* standInType(Family f) {
  if (isSerum(f)) return packs::plasma::kType;
  if (isKick(f)) return "gl.tideline";
  return "";
}
const char* standInName(Family f) {
  if (isSerum(f)) return "Plasma";
  if (isKick(f)) return "Tideline";
  if (f == Family::Kilohearts) return "Gridline Suite Mini";
  return "";
}

std::string standInTypeOf(const std::string& type, const std::string& name, const std::string& vendor) {
  const Family f = familyOf(type, name, vendor);
  if (f == Family::Kilohearts) {
    const khs::Product* p = khs::find(type, name, vendor);
    return p ? p->mini : "";
  }
  return standInType(f);
}

std::string pluginNameOf(const std::string& type, const std::string& name, const std::string& vendor) {
  const Family f = familyOf(type, name, vendor);
  if (f == Family::Kilohearts) {
    const khs::Product* p = khs::find(type, name, vendor);
    return p ? p->name : name;
  }
  return f != Family::None ? familyName(f) : name;
}

void setHiddenPlugins(const std::vector<std::string>& entries) {
  std::lock_guard<std::mutex> lk(mu());
  testHidden() = entries;
}

bool hidden(const std::string& type, const std::string& name) {
  const auto entries = hiddenEntries();
  if (entries.empty()) return false;
  const Family f = familyOf(type, name);
  for (const auto& e : entries) {
    const std::string le = fold(e);
    if (e == type || (!name.empty() && le == fold(name))) return true;
    // K-78: "format:au" hides every plugin of a format (cross-format checks).
    if (e.compare(0, 7, "format:") == 0 && e.size() > 7 && type.compare(0, e.size() - 6, e.substr(7) + ":") == 0) return true;
    if (f == Family::None) continue;
    if (le == "all" || (le == "serum" && isSerum(f)) || (le == "kickstart" && isKick(f)) ||
        ((le == "kilohearts" || le == "khs") && f == Family::Kilohearts))
      return true;
  }
  return false;
}

bool installed(const std::string& type) { return host::hostedClass(type) != nullptr && !hidden(type); }

SerumResolution resolveSerumReference(Family want, const std::string& savedType, const std::string& savedName, const std::string& savedVendor) {
  SerumResolution r;
  if (want == Family::None) want = familyOf(savedType, savedName, savedVendor);
  if (!isSerum(want)) return r;
  if (!savedType.empty() && installed(savedType)) {
    r.type = savedType;
    r.exact = true;
    return r;
  }
  if (auto same = findInstalledForFamily(want)) {
    r.type = same->type;
    r.crossFormat = true;
    r.notice = std::string(familyName(want)) + ": loaded installed " + same->name + " (" + formatLabelOf(same->type) + ")" +
               (savedType.empty() ? std::string() : " (saved format " + formatLabelOf(savedType) + " is not installed)");
    return r;
  }
  if (want == Family::Serum1) {
    if (auto s2 = findInstalledForFamily(Family::Serum2)) {
      r.type = s2->type;
      r.upgradedToSerum2 = true;
      r.notice = std::string("Serum is not installed: loaded installed ") + s2->name + " (" + formatLabelOf(s2->type) + ")";
      return r;
    }
  }
  r.type = packs::plasma::kType;
  r.usedPlasma = true;
  if (want == Family::Serum2 && findInstalledForFamily(Family::Serum1)) {
    r.notice = "Serum 2 is not installed (Serum 1 cannot load Serum 2 state): opens as Plasma; the original plugin reference and saved state are kept";
  } else {
    r.notice = std::string(familyName(want)) + " is not installed: opens as Plasma; the original plugin reference and saved state are kept";
  }
  return r;
}

bool resolveSerumPreset(const std::string& path, PluginState& outState, std::string* notice) {
  if (notice) notice->clear();
  std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
  if (!in) return false;
  std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (bytes.size() < 4) return false;
  Family fam = Family::None;
  const bool isXferJson = bytes.size() >= 9 && bytes.compare(0, 8, "XferJson") == 0;
  const bool isFxp = bytes.compare(0, 4, "CcnK") == 0;
  if (isXferJson) fam = Family::Serum2;
  else if (isFxp) fam = Family::Serum1;
  else return false;

  const SerumResolution r = resolveSerumReference(fam, "");
  if (!r.usedPlasma && !r.type.empty()) {
    if (auto cls = host::hostedClass(r.type)) {
      if (isFxp) {
        std::string err;
        if (host::presets::importForPlugin(path, r.type, outState, nullptr, &err)) {
          if (notice) *notice = r.notice.empty() ? ("Loaded preset in installed " + cls->name + " (" + formatLabelOf(r.type) + ")") : r.notice;
          return true;
        }
      } else if (isXferJson) {
        outState = defaultPluginState(r.type);
        host::xstate::Core core;
        core.ok = true;
        core.bytes = bytes;
        core.source = "Serum 2 preset";
        std::string how;
        outState.data = host::xstate::rewrap(core, r.type, cls->name, &how, static_cast<int>(cls->params.size()));
        if (!outState.data.empty()) {
          if (notice) *notice = r.notice.empty() ? ("Loaded preset in installed " + cls->name + " (" + formatLabelOf(r.type) + ")") : r.notice;
          return true;
        }
      }
    }
  }
  packs::plasma::ImportReport rep;
  if (!packs::plasma::openPresetFile(path, outState, rep)) return false;
  if (notice) *notice = r.notice;
  return true;
}

// ------------------------------------------------------------------ the original record
std::string toText(const Original& o) {
  Json j = Json::makeObject();
  j.object["type"] = Json::makeString(o.type);
  if (!o.name.empty()) j.object["name"] = Json::makeString(o.name);
  if (!o.vendor.empty()) j.object["vendor"] = Json::makeString(o.vendor);
  Json params = Json::makeArray();
  for (float v : o.params) params.array.push_back(Json::makeNumber(v));
  j.object["params"] = params;
  if (!o.data.empty()) j.object["data"] = Json::makeString(o.data);
  if (!o.ins.empty()) j.object["ins"] = Json::makeString(o.ins);
  if (!o.format.empty()) j.object["format"] = Json::makeString(o.format);
  if (!o.notes.empty()) {
    Json n = Json::makeArray();
    for (const auto& s : o.notes) n.array.push_back(Json::makeString(s));
    j.object["notes"] = n;
  }
  if (!o.items.empty()) {
    Json a = Json::makeArray();
    for (const auto& it : o.items) {
      Json e = Json::makeObject();
      e.object["list"] = Json::makeString(it.list);
      if (!it.now.empty()) e.object["now"] = Json::makeString(it.now);
      e.object["was"] = Json::makeString(it.was);
      a.array.push_back(e);
    }
    j.object["items"] = a;
  }
  return jsonCompact(j);
}

bool fromText(const std::string& text, Original& o) {
  o = Original{};
  Json j;
  if (text.empty() || !jsonParse(text, j) || !j.is(Json::Type::Object)) return false;
  o.type = j.text("type");
  o.name = j.text("name");
  o.vendor = j.text("vendor");
  o.data = j.text("data");
  o.ins = j.text("ins");
  o.format = j.text("format");
  if (const Json* p = j.find("params"); p && p->is(Json::Type::Array))
    for (const auto& v : p->array) o.params.push_back(static_cast<float>(v.is(Json::Type::Number) ? v.number : 0));
  if (const Json* n = j.find("notes"); n && n->is(Json::Type::Array))
    for (const auto& v : n->array)
      if (v.is(Json::Type::String)) o.notes.push_back(v.str);
  if (const Json* a = j.find("items"); a && a->is(Json::Type::Array))
    for (const auto& e : a->array)
      if (e.is(Json::Type::Object)) o.items.push_back({e.text("list"), e.text("now"), e.text("was")});
  return !o.type.empty();
}

// ------------------------------------------------------------------ conversion
namespace {
bool convertNamed(Family f, const PluginState& orig, const std::string& name, const std::string& vendor, Conversion& out) {
  out = Conversion{};
  if (f == Family::Kilohearts) {
    const khs::Product* p = khs::find(orig.type, name, vendor);
    if (!p) {
      out.error = "not in the Kilohearts table";
      return false;
    }
    out.format = std::string(p->name) + " (saved parameters)";
    return khs::toMini(*p, orig.type, orig.params, out.state, out.notes);
  }
  if (isSerum(f)) {
    packs::plasma::ImportReport rep;
    const bool ok = packs::plasma::serumStateToPlasma(orig, out.state, rep);
    out.format = rep.format;
    out.error = rep.error;
    out.notes = rep.approximated;
    for (const auto& m : rep.missingFiles) out.notes.push_back("Missing file: " + m);
    return ok;
  }
  if (isKick(f)) {
    packs::tideline::KickstartReport rep;
    out.state = defaultPluginState("gl.tideline");
    const bool ok = packs::tideline::kickstartToTideline(orig.type, orig.data, orig.params, out.state.params, rep);
    normalizePluginState(out.state);
    out.format = rep.format;
    out.error = rep.error;
    out.notes = rep.notes;
    return ok;
  }
  out.error = "no stand-in for this plugin";
  return false;
}
}  // namespace

bool convert(Family f, const PluginState& orig, Conversion& out) { return convertNamed(f, orig, "", "", out); }

float ParamLink::map(float n) const {
  if (curve.empty()) return n;
  if (curve.size() == 1) return curve[0];
  const double x = std::clamp(static_cast<double>(n), 0.0, 1.0) * static_cast<double>(curve.size() - 1);
  const size_t i = std::min(static_cast<size_t>(x), curve.size() - 2);
  const double t = x - static_cast<double>(i);
  return static_cast<float>(curve[i] + (curve[i + 1] - curve[i]) * t);
}

float ParamLink::unmap(float v) const {
  if (curve.size() < 2) return v;
  float best = 0, err = 1e9f;
  for (int i = 0; i <= 512; ++i) {
    const float n = static_cast<float>(i) / 512.0f;
    const float e = std::fabs(map(n) - v);
    if (e < err - 1e-7f) err = e, best = n;
  }
  return best;
}

bool paramLink(Family f, const PluginState& orig, int index, ParamLink& out) { return cachedLink(f, orig, index, out); }

int paramIndexOfId(Family f, const std::string& type, uint32_t id) {
  if (isSerum(f)) return packs::plasma::serumParamIndexOfId(type, id);
  if (isKick(f)) return packs::tideline::kickstartParamIndexOfId(type, id);
  if (f == Family::Kilohearts)
    if (const khs::Product* p = khs::find(type)) return khs::paramIndexOfId(*p, type, id);
  return -1;
}

std::vector<uint32_t> vst3ParamIds(Family f, const std::string& type) {
  std::vector<uint32_t> ids;
  if (f != Family::Kilohearts || type.rfind("vst3:", 0) != 0) return ids;  // Serum / Kickstart: not listed here
  if (const khs::Product* p = khs::find(type))
    for (int k : khs::hostedList(*p, type, 0)) ids.push_back(static_cast<uint32_t>(p->params[static_cast<size_t>(k)].vst3Id));
  return ids;
}

bool makeStandIn(const PluginState& orig, const std::string& name, const std::string& vendor, PluginState& out,
                 std::vector<std::string>* notes) {
  const Family f = familyOf(orig.type, name, vendor);
  if (f == Family::None) return false;
  Conversion c;
  if (!convertNamed(f, orig, name, vendor, c)) return false;
  Original o;
  o.type = orig.type;
  o.name = name.empty() ? pluginNameOf(orig.type, name, vendor) : name;
  o.vendor = vendor;
  o.params = orig.params;
  o.data = orig.data;
  o.ins = orig.ins;
  o.format = c.format;
  o.notes = c.notes;
  out = c.state;
  out.ins = orig.ins;
  out.original = toText(o);
  if (notes) *notes = c.notes;
  return true;
}

bool isStandIn(const PluginState& s) { return !s.original.empty(); }

PluginState originalState(const PluginState& s) {
  PluginState p;
  Original o;
  if (!fromText(s.original, o)) return p;
  p.type = o.type;
  p.params = o.params;
  p.data = o.data;
  p.ins = o.ins;
  return p;
}

std::string describe(const PluginState& s) {
  Original o;
  if (!fromText(s.original, o)) return "";
  const Family f = familyOf(o.type, o.name, o.vendor);
  if (f == Family::Kilohearts) return khsLine(o.name.empty() ? pluginNameOf(o.type) : o.name, s.type, "");
  // the note above Plasma names no other product (the saved reference keeps the plugin's own name)
  if (isHostedType(s.type)) {
    const auto cls = host::hostedClass(s.type);
    return pluginNameOf(o.type, o.name, o.vendor) + " (" + formatLabelOf(o.type) + ") is not installed: opens in the installed " +
           (cls ? cls->name : pluginNameOf(s.type)) + " (" + formatLabelOf(s.type) + ")";
  }
  const std::string n = isSerum(f) ? "The original instrument" : f != Family::None ? familyName(f) : o.name;
  const std::string si = f != Family::None ? standInName(f) : s.type;
  return n + " is not installed: opens as " + si;
}

std::vector<std::string> notes(const PluginState& s) {
  Original o;
  fromText(s.original, o);
  return o.notes;
}

std::vector<std::string> summary(const Song& song) {
  std::vector<std::string> out;
  auto add = [&](const PluginState& p, const std::string& where) {
    Original o;
    if (p.original.empty() || !fromText(p.original, o)) return;
    const Family f = familyOf(o.type, o.name, o.vendor);
    if (f == Family::Kilohearts) {
      out.push_back(khsLine(o.name.empty() ? pluginNameOf(o.type) : o.name, p.type, where));
      return;
    }
    if (isHostedType(p.type)) {
      out.push_back(describe(p) + (where.empty() ? "" : " (" + where + ")"));
      return;
    }
    out.push_back(std::string(f != Family::None ? familyName(f) : o.name.c_str()) + (where.empty() ? "" : " (" + where + ")") + " is not installed: opens as " +
                  (f != Family::None ? standInName(f) : p.type.c_str()));
  };
  for (const auto& c : song.channels) add(c.plugin, c.name);
  for (const auto& m : song.mixer)
    for (const auto& sl : m.slots) add(sl.plugin, m.name);
  return out;
}

// ------------------------------------------------------------------ projects
void resolveProjectJson(Json& project, std::vector<std::string>* report) {
  if (!project.is(Json::Type::Object)) return;
  std::vector<Slot> ss = slots(project);
  for (auto& s : ss) {
    if (!s.plugin->is(Json::Type::Object)) continue;
    const std::string type = s.plugin->text("type");
    std::string idName, idVendor;
    if (const Json* ij = s.plugin->find("ident"); ij && ij->is(Json::Type::Object)) {
      idName = ij->text("name");
      idVendor = ij->text("vendor");
    }
    if (const Json* oj = s.plugin->find("original"); oj && oj->is(Json::Type::Object)) {
      Original o;
      if (!fromText(jsonCompact(*oj), o)) continue;
      const Family ofam = familyOf(o.type, o.name, o.vendor);
      if (isSerum(ofam)) {
        const SerumResolution r = resolveSerumReference(ofam, o.type, o.name, o.vendor);
        if (r.exact) {
          restoreSlot(project, s, o, report);
        } else if (!r.usedPlasma && !r.type.empty()) {
          restoreSlot(project, s, o, nullptr);
          upgradeSlotToInstalled(project, s, r, report);
        } else if (type != packs::plasma::kType && !installed(type)) {
          // saved in another installed plugin that is missing here too: the stand-in, from the original
          restoreSlot(project, s, o, nullptr);
          convertSlot(project, s, o.name, o.vendor, report, r.notice);
        }
        continue;
      }
      if (installed(o.type)) restoreSlot(project, s, o, report);
      continue;
    }
    const Family f = familyOf(type, idName, idVendor);
    if (f == Family::None || installed(type)) continue;
    if (isSerum(f)) {
      const SerumResolution r = resolveSerumReference(f, type, idName, idVendor);
      if (r.exact) continue;
      if (!r.usedPlasma && !r.type.empty() && upgradeSlotToInstalled(project, s, r, report)) continue;
      convertSlot(project, s, idName, idVendor, report, r.notice);
      continue;
    }
    convertSlot(project, s, idName, idVendor, report);
  }
}

void restoreProjectJson(Json& project) {
  if (!project.is(Json::Type::Object)) return;
  std::vector<Slot> ss = slots(project);
  for (auto& s : ss) {
    if (!s.plugin->is(Json::Type::Object)) continue;
    if (const Json* oj = s.plugin->find("original"); oj && oj->is(Json::Type::Object)) {
      Original o;
      if (fromText(jsonCompact(*oj), o)) restoreSlot(project, s, o, nullptr);
    }
  }
}

void restoreAll(Song& song) {
  bool any = false;
  for (const auto& c : song.channels) any = any || isStandIn(c.plugin);
  for (const auto& m : song.mixer)
    for (const auto& sl : m.slots) any = any || isStandIn(sl.plugin);
  if (!any) return;
  Json j = songToJson(song);
  restoreProjectJson(j);
  NoResolve guard;
  Song out;
  if (songFromJson(j, out)) song = std::move(out);
}

NoResolve::NoResolve() { ++noResolve; }
NoResolve::~NoResolve() { --noResolve; }
bool resolving() { return noResolve > 0; }

}  // namespace gl::standin
