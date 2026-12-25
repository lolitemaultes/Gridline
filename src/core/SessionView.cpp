// Gridline - K-472 V3: the live copy's view sidecar (SessionView.h).
#include "SessionView.h"

#include <algorithm>

#include <filesystem>
#include <fstream>
#include <sstream>
#include "Json.h"
#include "Project.h"

namespace gl::sessionview {

namespace fs = std::filesystem;

namespace {
Json num(double v) { return Json::makeNumber(v); }
Json boolean(bool b) {
  Json j;
  j.type = Json::Type::Bool;
  j.boolean = b;
  return j;
}
template <class T>
Json numbers(const std::vector<T>& v) {
  Json a = Json::makeArray();
  for (const T& x : v) a.array.push_back(num(static_cast<double>(x)));
  return a;
}
template <class T>
std::vector<T> numbersOf(const Json& j, const char* key) {
  std::vector<T> out;
  if (const Json* a = j.find(key); a && a->is(Json::Type::Array))
    for (const Json& x : a->array)
      if (x.is(Json::Type::Number)) out.push_back(jsonInt<T>(x.number));
  return out;
}
bool flag(const Json& j, const char* key) {
  const Json* v = j.find(key);
  return v && v->is(Json::Type::Bool) && v->boolean;
}
}  // namespace

std::string toJson(const SessionView& v) {
  Json j = Json::makeObject();
  j.object["format"] = num(v.format);
  j.object["written"] = num(static_cast<double>(v.written));
  j.object["layout"] = Json::makeString(v.layout);
  Json w = Json::makeArray();
  for (const std::string& s : v.windows) w.array.push_back(Json::makeString(s));
  j.object["windows"] = std::move(w);
  j.object["curPattern"] = num(v.curPattern);
  j.object["selChannel"] = num(v.selChannel);
  j.object["selMixer"] = num(v.selMixer);
  j.object["selChannels"] = numbers(v.selChannels);
  j.object["clips"] = numbers(v.clips);
  Json pl = Json::makeObject();
  pl.object["pxPerTick"] = num(v.plPxPerTick);
  pl.object["trackHeight"] = num(v.plTrackHeight);
  pl.object["scrollX"] = num(v.plScrollX);
  pl.object["scrollY"] = num(v.plScrollY);
  pl.object["selStart"] = num(static_cast<double>(v.plSelStart));
  pl.object["selEnd"] = num(static_cast<double>(v.plSelEnd));
  j.object["playlist"] = std::move(pl);
  Json pr = Json::makeObject();
  pr.object["pxPerTick"] = num(v.prPxPerTick);
  pr.object["rowHeight"] = num(v.prRowHeight);
  pr.object["scrollX"] = num(v.prScrollX);
  pr.object["scrollY"] = num(v.prScrollY);
  pr.object["pattern"] = num(v.prPattern);
  pr.object["channel"] = num(v.prChannel);
  pr.object["notes"] = numbers(v.prNotes);
  j.object["pianoRoll"] = std::move(pr);
  Json tk = Json::makeObject();
  tk.object["page"] = Json::makeString(v.trackerPage);
  tk.object["track"] = num(v.trackerTrack);
  tk.object["row"] = num(v.trackerRow);
  j.object["tracker"] = std::move(tk);
  Json tr = Json::makeObject();
  tr.object["mode"] = num(v.playMode);
  tr.object["position"] = num(v.position);
  tr.object["looping"] = boolean(v.looping);
  tr.object["loopStart"] = num(v.loopStart);
  tr.object["loopEnd"] = num(v.loopEnd);
  j.object["transport"] = std::move(tr);
  Json h = Json::makeObject();
  Json steps = Json::makeArray();
  for (const Step& s : v.steps) {
    Json st = Json::makeObject();
    st.object["label"] = Json::makeString(s.label);
    st.object["time"] = num(static_cast<double>(s.time));
    steps.array.push_back(std::move(st));
  }
  h.object["steps"] = std::move(steps);
  h.object["position"] = num(v.undoPos);
  j.object["history"] = std::move(h);
  Json sp = Json::makeArray();
  for (const Stale& s : v.stalePlugins) {
    Json o = Json::makeObject();
    o.object["name"] = Json::makeString(s.name);
    o.object["since"] = num(static_cast<double>(s.since));
    sp.array.push_back(std::move(o));
  }
  j.object["stalePlugins"] = std::move(sp);
  return jsonStringify(j, 1);
}

bool fromJson(const std::string& text, SessionView& v) {
  Json j;
  if (!jsonParse(text, j) || !j.is(Json::Type::Object)) return false;
  const int format = jsonInt<int>(j.num("format", 0));
  if (format < 1 || format > 1) return false;
  SessionView r;
  r.format = format;
  r.written = jsonInt<int64_t>(j.num("written"));
  r.layout = j.text("layout");
  if (const Json* w = j.find("windows"); w && w->is(Json::Type::Array))
    for (const Json& x : w->array)
      if (x.is(Json::Type::String)) r.windows.push_back(x.str);
  r.curPattern = jsonInt<uint32_t>(j.num("curPattern"));
  r.selChannel = jsonInt<uint32_t>(j.num("selChannel"));
  r.selMixer = jsonInt<uint32_t>(j.num("selMixer"));
  r.selChannels = numbersOf<uint32_t>(j, "selChannels");
  r.clips = numbersOf<uint32_t>(j, "clips");
  static const Json kEmpty = Json::makeObject();
  auto obj = [&](const char* k) -> const Json& {
    const Json* o = j.find(k);
    return o && o->is(Json::Type::Object) ? *o : kEmpty;
  };
  const Json& pl = obj("playlist");
  r.plPxPerTick = pl.num("pxPerTick"), r.plTrackHeight = pl.num("trackHeight");
  r.plScrollX = pl.num("scrollX"), r.plScrollY = pl.num("scrollY");
  r.plSelStart = jsonInt<int64_t>(pl.num("selStart")), r.plSelEnd = jsonInt<int64_t>(pl.num("selEnd"));
  const Json& pr = obj("pianoRoll");
  r.prPxPerTick = pr.num("pxPerTick"), r.prRowHeight = pr.num("rowHeight");
  r.prScrollX = pr.num("scrollX"), r.prScrollY = pr.num("scrollY");
  r.prPattern = jsonInt<uint32_t>(pr.num("pattern")), r.prChannel = jsonInt<uint32_t>(pr.num("channel"));
  r.prNotes = numbersOf<int>(pr, "notes");
  const Json& tk = obj("tracker");
  r.trackerPage = tk.text("page");
  r.trackerTrack = jsonInt<int>(tk.num("track")), r.trackerRow = jsonInt<int>(tk.num("row"));
  const Json& tr = obj("transport");
  r.playMode = jsonInt<int>(tr.num("mode"));
  r.position = tr.num("position");
  r.looping = flag(tr, "looping");
  r.loopStart = tr.num("loopStart"), r.loopEnd = tr.num("loopEnd");
  const Json& h = obj("history");
  if (const Json* s = h.find("steps"); s && s->is(Json::Type::Array))
    for (const Json& x : s->array)
      if (x.is(Json::Type::Object)) r.steps.push_back({x.text("label"), jsonInt<int64_t>(x.num("time"))});
  r.undoPos = jsonInt<int>(h.num("position"));
  if (r.undoPos < 0 || r.undoPos > static_cast<int>(r.steps.size())) r.undoPos = static_cast<int>(r.steps.size());
  if (const Json* sp = j.find("stalePlugins"); sp && sp->is(Json::Type::Array))
    for (const Json& o : sp->array)
      if (o.is(Json::Type::Object)) r.stalePlugins.push_back({o.text("name"), jsonInt<int64_t>(o.num("since"))});
  v = std::move(r);
  return true;
}

std::string sidecarPath(const std::string& recoveryDir, const std::string& sid) {
  return (fs::u8path(recoveryDir) / fs::u8path(sid + ".session.json")).u8string();
}

bool writeChecked(const std::string& path, const SessionView& v) {
  const std::string text = toJson(v);
  return writeFileSyncedChecked(path, text, [&text](const std::string& tmp) {
    std::ifstream in(fs::u8path(tmp), std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    SessionView back;
    return ss.str() == text && fromJson(ss.str(), back);
  });
}

std::vector<std::string> coveredSteps(const std::vector<Step>& steps, int64_t written, int64_t crashedAt,
                                      const std::vector<KeptVersion>& keptOldestFirst) {
  std::vector<std::string> ids(steps.size());
  if (steps.empty()) return ids;
  const int64_t from = steps.front().time - 1, to = std::max(written, crashedAt) + 1;
  for (const KeptVersion& v : keptOldestFirst)
    if (v.undoPos >= 1 && v.undoPos <= static_cast<int64_t>(steps.size()) && v.time >= from && v.time <= to)
      ids[static_cast<size_t>(v.undoPos - 1)] = v.id;
  return ids;
}

}  // namespace gl::sessionview
