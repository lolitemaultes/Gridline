// Gridline - the region shell of a layout (K-112). See LayoutShell.h.
#include "LayoutShell.h"
#include <algorithm>
#include <cmath>
#include "Json.h"
#include "ClampSafe.h"

namespace gl::layout {

namespace {

RegionSize px(float v, float maxShare = 0, float minPx = 0) {
  RegionSize s;
  s.px = v;
  s.maxShare = maxShare;
  s.minPx = minPx;
  return s;
}
RegionSize share(float v, float minPx, float maxShare) {
  RegionSize s;
  s.share = v;
  s.minPx = minPx;
  s.maxShare = maxShare;
  return s;
}

Region R(const char* id, const char* parent, Edge e, RegionSize sz, bool visible = true, TabStyle tabs = TabStyle::Dock,
         bool fixed = false) {
  Region r;
  r.id = id;
  r.parent = parent;
  r.edge = e;
  r.size = sz;
  r.visibleByDefault = visible;
  r.tabs = tabs;
  r.fixed = fixed;
  return r;
}

Shell studio() {
  Shell s;
  s.preset = Preset::Studio;
  s.centre = "studio.main";
  s.regions = {R("studio.browser", "", Edge::Left, share(0.15f, 180, 0.35f)),
               R("studio.mixer", "", Edge::Right, px(338, 0.35f, 180))};
  return s;
}

// Tracker: a header band of boxes on top, pages in the centre, a lower frame and a side panel (closed).
Shell tracker() {
  Shell s;
  s.preset = Preset::Tracker;
  s.centre = "tracker.pages";
  s.centreTabs = TabStyle::Pages;  // K-106: one page at a time, picked in the header band's page strip
  // K-106 cp14: 248 (was 232): the order list's five entries in the band's text size took the
  // height from the scope box's tools; the classic band is taller still for its window.
  s.regions = {R("tracker.header", "", Edge::Top, px(248, 0.35f, 120), true, TabStyle::Dock, true),
               R("tracker.side", "", Edge::Right, px(190, 0.25f, 150), false, TabStyle::Rail),  // K-237: its tools on a tab rail
               R("tracker.lower", "", Edge::Bottom, px(150, 0.3f, 100), false, TabStyle::Dock, true)};
  s.regions[0].keep = true;  // gap-1118: the header band is the Tracker's own (its boxes, the page strip)
  return s;
}

bool horizontal(Edge e) { return e == Edge::Left || e == Edge::Right; }

}  // namespace

const Shell& shell(Preset p) {
  static const Shell s[kLayoutCount] = {studio(), tracker()};
  const int i = static_cast<int>(p);
  return s[i >= 0 && i < kLayoutCount ? i : 0];
}

const Region* findRegion(Preset p, const std::string& id) {
  for (const Region& r : shell(p).regions)
    if (id == r.id) return &r;
  return nullptr;
}

bool hasRegion(Preset p, const std::string& id) { return id == shell(p).centre || findRegion(p, id) != nullptr; }

bool hasPaneTabs(const Region& r) { return r.tabs == TabStyle::Rail; }

bool visible(const Shell& sh, const State& st, const std::string& region) {
  if (region == sh.centre) return true;
  for (const Region& r : sh.regions)
    if (region == r.id) {
      if (*r.parent && !visible(sh, st, r.parent)) return false;
      return r.visibleByDefault ? !st.hidden.count(region) : st.shown.count(region) > 0;
    }
  return false;
}

void setVisible(const Shell& sh, State& st, const std::string& region, bool on, bool alone) {
  const Region* self = nullptr;
  for (const Region& r : sh.regions)
    if (region == r.id) self = &r;
  // K-112c: one region of a group at a time. 0.7.8: always (the Clips clip view and device view share
  // one spot and no longer stack), so `alone` only matters to regions outside a group.
  (void)alone;
  if (on && self && *self->group)
    for (const Region& r : sh.regions)
      if (region != r.id && std::string(r.group) == self->group && visible(sh, st, r.id)) setVisible(sh, st, r.id, false);
  for (const Region& r : sh.regions)
    if (region == r.id) {
      if (r.visibleByDefault) {
        if (on) st.hidden.erase(region);
        else st.hidden.insert(region);
      } else {
        if (on) st.shown.insert(region);
        else st.shown.erase(region);
      }
    }
}

std::string toJson(const State& st) {
  if (st == State{}) return "";
  Json o = Json::makeObject();
  auto list = [](const std::set<std::string>& s) {
    Json a = Json::makeArray();
    for (const std::string& v : s) a.array.push_back(Json::makeString(v));
    return a;
  };
  if (!st.hidden.empty()) o.object["hidden"] = list(st.hidden);
  if (!st.shown.empty()) o.object["shown"] = list(st.shown);
  if (!st.regionSize.empty()) {
    Json m = Json::makeObject();
    for (const auto& [k, v] : st.regionSize) m.object[k] = Json::makeNumber(std::round(static_cast<double>(v)));
    o.object["region"] = m;
  }
  if (!st.tabs.empty()) {
    Json m = Json::makeObject();
    for (const auto& [k, v] : st.tabs) m.object[k] = Json::makeString(v);
    o.object["tabs"] = m;
  }
  return jsonCompact(o);
}

State fromJson(Preset p, const std::string& text) {
  State st;
  Json o;
  if (text.empty() || !jsonParse(text, o) || !o.is(Json::Type::Object)) return st;
  auto known = [p](const std::string& id) { return findRegion(p, id) != nullptr; };
  for (const char* key : {"hidden", "shown"})
    if (const Json* a = o.find(key); a && a->is(Json::Type::Array))
      for (const Json& v : a->array)
        if (v.is(Json::Type::String) && known(v.str)) (std::string(key) == "hidden" ? st.hidden : st.shown).insert(v.str);
  // (Older states may hold "member", "size", "max" and "moved": exclusive regions, maximised panes and tabs
  // moved between panes are gone, so those are ignored.)
  if (const Json* m = o.find("region"); m && m->is(Json::Type::Object))
    for (const auto& [k, v] : m->object)
      if (known(k) && v.is(Json::Type::Number) && std::isfinite(v.number)) st.regionSize[k] = static_cast<float>(std::clamp(v.number, 40.0, 4000.0));
  if (const Json* m = o.find("tabs"); m && m->is(Json::Type::Object))
    for (const auto& [k, v] : m->object)
      if (known(k) && v.is(Json::Type::String) && !v.str.empty() && v.str.size() < 4096) st.tabs[k] = v.str;
  // c080-clips-c: a group shows one region at a time. A state saved before a region joined its group (the
  // Clips mixer band stood apart from the detail spot) may show two: the first one in the shell's order stays.
  const Shell& sh = shell(p);
  for (const Region& r : sh.regions) {
    if (!*r.group || !visible(sh, st, r.id)) continue;
    for (const Region& o : sh.regions)
      if (&o != &r && std::string(o.group) == r.group && &o > &r && visible(sh, st, o.id)) setVisible(sh, st, o.id, false);
  }
  return st;
}

std::string stateKey(Preset p) { return std::string("layout.") + id(p) + ".state"; }

float regionExtent(const Region& r, float parent, const State& st) {
  float v = r.size.px > 0 ? r.size.px : std::floor(parent * r.size.share);
  // K-297: where the person dragged it. Their size may go past the layout's own limit (which sizes the
  // default on small windows), up to 70 % of the parent, so a band can be pulled open to show a whole editor.
  bool dragged = false;
  if (auto it = st.regionSize.find(r.id); it != st.regionSize.end()) v = it->second, dragged = true;
  if (dragged) {
    float lo = 0, hi = 0;
    dragRange(r, parent, lo, hi);
    v = gl::clampSafe(v, lo, hi);
  } else {
    if (r.size.maxPx > 0) {
      v = std::min(v, r.size.maxPx);
    }
    if (r.size.maxShare > 0) {
      v = std::min(v, std::floor(parent * r.size.maxShare));
    }
    v = std::max(v, std::min(r.size.minPx, std::floor(parent * 0.5f)));
  }
  return std::floor(gl::clampSafe(v, 0.0f, std::max(0.0f, parent - 1.0f)));
}

void dragRange(const Region& r, float parent, float& lo, float& hi) {
  hi = std::max(0.0f, parent - 1.0f);
  if (r.size.dragMaxPx > 0) {
    hi = std::min(hi, r.size.dragMaxPx);
  }
  if (r.size.maxShare > 0) {
    hi = std::min(hi, std::floor(parent * std::max(r.size.maxShare, 0.7f)));
  }
  lo = std::min(std::min(r.size.minPx, std::floor(parent * 0.5f)), hi);
}

std::vector<Placed> solve(Preset p, float w, float h, const State& st) {
  const Shell& sh = shell(p);
  std::map<std::string, workspace::Rect> rest;  // what is left of each parent ("" = the whole area)
  rest[""] = {0, 0, std::max(w, 1.0f), std::max(h, 1.0f)};
  std::vector<Placed> out;
  for (const Region& r : sh.regions) {
    Placed pl;
    pl.id = r.id;
    pl.visible = visible(sh, st, r.id) && rest.count(r.parent);
    if (pl.visible) {
      workspace::Rect& pr = rest[r.parent];
      const bool hz = horizontal(r.edge);
      const float e = regionExtent(r, hz ? pr.w : pr.h, st);
      switch (r.edge) {
        case Edge::Left: pl.rect = {pr.x, pr.y, e, pr.h}; pr.x += e; pr.w -= e; break;
        case Edge::Right: pl.rect = {pr.x + pr.w - e, pr.y, e, pr.h}; pr.w -= e; break;
        case Edge::Top: pl.rect = {pr.x, pr.y, pr.w, e}; pr.y += e; pr.h -= e; break;
        case Edge::Bottom: pl.rect = {pr.x, pr.y + pr.h - e, pr.w, e}; pr.h -= e; break;
      }
      rest[r.id] = pl.rect;  // children split what is left of it
    }
    out.push_back(pl);
  }
  // A region with children ends up as what its children left.
  for (Placed& pl : out)
    if (pl.visible) pl.rect = rest[pl.id];
  out.push_back({sh.centre, rest[""], true});
  return out;
}

}  // namespace gl::layout
