// Gridline — piano roll scripts (see PianoRollScript.h).
#include "PianoRollScript.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <numeric>
#include <sstream>
#include "NoteBend.h"
#include "NoteSpelling.h"
#include "NoteTools.h"
#include "NoteVibrato.h"
#include "lua/src/lauxlib.h"
#include "lua/src/lua.h"
#include "ClampSafe.h"
#include "SingWords.h"

namespace gl::script {

namespace fs = std::filesystem;

namespace {

// Score and form helpers, defined in Lua before the script runs.
const char* kScorePrelude = R"LUA(
score = { ppq = 96, tsNum = 4, tsDen = 4, bar = 384, length = 0, root = 0, scale = 0, scaleName = '',
          scaleSteps = {}, selStart = 0, selEnd = 0, seed = 1, channel = '', pattern = '',
          _notes = {}, _markers = {} }
local S = score
local function note(t)
  local n = { time = 0, length = math.max(1, S.ppq // 4), pitch = 60, velocity = 100, pan = 0, fine = 0,
              release = 64, modx = 128, mody = 128, color = 0, slide = false, porta = false, muted = false,
              selected = false }
  if t ~= nil then
    if type(t) ~= 'table' then error('a note must be a table', 3) end
    for k, v in pairs(t) do n[k] = v end
  end
  return n
end
function score:newNote(t) return note(t) end
function score:count() return #self._notes end
function score:get(i)
  local n = self._notes[i]
  if n == nil then error('no note at index ' .. tostring(i), 2) end
  return n
end
function score:add(t)
  local n = note(t)
  self._notes[#self._notes + 1] = n
  return #self._notes, n
end
function score:remove(i)
  if self._notes[i] == nil then error('no note at index ' .. tostring(i), 2) end
  table.remove(self._notes, i)
end
function score:notes() return ipairs(self._notes) end
function score:hasSelection()
  for _, n in ipairs(self._notes) do if n.selected then return true end end
  return false
end
-- Indices of the selected notes, or of every note when none is selected.
function score:selection()
  local out, any = {}, self:hasSelection()
  for i, n in ipairs(self._notes) do if not any or n.selected then out[#out + 1] = i end end
  return out
end
-- The note tables the selection() indices refer to.
function score:targets()
  local out = {}
  for k, i in ipairs(self:selection()) do out[k] = self._notes[i] end
  return out
end
-- Removes the selected notes (all notes when none is selected or `all`).
function score:clear(all)
  if all or not self:hasSelection() then self._notes = {} return end
  local keep = {}
  for _, n in ipairs(self._notes) do if not n.selected then keep[#keep + 1] = n end end
  self._notes = keep
end
function score:sort()
  table.sort(self._notes, function(a, b)
    if a.time ~= b.time then return a.time < b.time end
    return a.pitch < b.pitch
  end)
end
function score:markerCount() return #self._markers end
function score:getMarker(i)
  local m = self._markers[i]
  if m == nil then error('no marker at index ' .. tostring(i), 2) end
  return m
end
function score:addMarker(t)
  if type(t) ~= 'table' then error('a marker must be a table', 2) end
  self._markers[#self._markers + 1] = { time = t.time or 0, name = t.name or '', tsNum = t.tsNum or 0,
                                        tsDen = t.tsDen or 0, action = t.action or 0 }
  return #self._markers
end
function score:removeMarker(i)
  if self._markers[i] == nil then error('no marker at index ' .. tostring(i), 2) end
  table.remove(self._markers, i)
end
function score:inScale(p)
  if #self.scaleSteps == 0 then return true end
  local d = (math.floor(p) - self.root) % 12
  for _, s in ipairs(self.scaleSteps) do if s == d then return true end end
  return false
end
-- Nearest pitch in the scale (ties go down).
function score:snap(p)
  p = math.floor(p)
  if #self.scaleSteps == 0 then return p end
  for k = 0, 6 do
    if self:inScale(p - k) then return p - k end
    if self:inScale(p + k) then return p + k end
  end
  return p
end
-- Pitch `degree` steps up the scale from `base` (negative = down).
function score:degree(base, degree)
  local p = self:snap(base)
  local step = degree >= 0 and 1 or -1
  for _ = 1, math.abs(math.floor(degree)) do
    repeat p = p + step until self:inScale(p)
  end
  return p
end

)LUA";

// Declarative parameter forms (shared by every script kind with a form()).
const char* kFormPrelude = R"LUA(
local Form = {}
Form.__index = Form
local function addp(f, p)
  if type(p.name) ~= 'string' or p.name == '' then error('a control needs a name', 3) end
  for _, q in ipairs(f._p) do
    if q.name == p.name then error('duplicate control name: ' .. p.name, 3) end
  end
  p.group = f._group
  f._p[#f._p + 1] = p
end
function Form:knob(name, value, min, max, hint) addp(self, { kind = 'knob', name = name, value = value, min = min, max = max, hint = hint }) end
function Form:knobInt(name, value, min, max, hint) addp(self, { kind = 'knobInt', name = name, value = value, min = min, max = max, hint = hint }) end
function Form:combo(name, items, value, hint) addp(self, { kind = 'combo', name = name, items = items, value = value, hint = hint }) end
function Form:check(name, value, hint) addp(self, { kind = 'check', name = name, value = value, hint = hint }) end
function Form:text(name, value, hint) addp(self, { kind = 'text', name = name, value = value, hint = hint }) end
function Form:group(name) self._group = name end
function Form:endGroup() self._group = nil end
function Form:description(t) self._desc = t end
function _gl_newForm() return setmetatable({ _p = {} }, Form) end
)LUA";

bool finite(double v) { return std::isfinite(v); }

}  // namespace

const char* formPrelude() { return kFormPrelude; }

// Reads the `_p` list of a form object at stack index idx.
bool readForm(lua_State* L, int idx, Form& out, std::string* err) {
  idx = lua_absindex(L, idx);
  out = Form{};
  out.description = fieldString(L, idx, "_desc", "");
  lua_getfield(L, idx, "_p");
  int list = lua_gettop(L);
  if (!lua_istable(L, list)) {
    if (err) *err = "the form's control list was replaced";
    lua_settop(L, list - 1);
    return false;
  }
  const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, list));
  for (lua_Integer i = 1; i <= n && i <= 128; ++i) {
    lua_rawgeti(L, list, i);
    int t = lua_gettop(L);
    if (!lua_istable(L, t)) {
      if (err) *err = "control " + std::to_string(i) + " is not a table";
      lua_settop(L, list - 1);
      return false;
    }
    FormParam p;
    std::string kind = fieldString(L, t, "kind", "");
    p.name = fieldString(L, t, "name", "");
    p.hint = fieldString(L, t, "hint", "");
    p.group = fieldString(L, t, "group", "");
    auto bad = [&](const std::string& why) {
      if (err) *err = "control '" + p.name + "': " + why;
      lua_settop(L, list - 1);
      return false;
    };
    if (kind == "knob" || kind == "knobInt") {
      p.kind = kind == "knob" ? FormKind::Knob : FormKind::KnobInt;
      p.min = fieldNumber(L, t, "min", 0);
      p.max = fieldNumber(L, t, "max", 1);
      p.value = fieldNumber(L, t, "value", p.min);
      if (!finite(p.min) || !finite(p.max) || !finite(p.value)) return bad("values must be finite numbers");
      if (p.max < p.min) std::swap(p.min, p.max);
      if (p.kind == FormKind::KnobInt) p.min = std::round(p.min), p.max = std::round(p.max), p.value = std::round(p.value);
      p.value = gl::clampSafe(p.value, p.min, p.max);
      p.def = p.value;
    } else if (kind == "combo") {
      p.kind = FormKind::Combo;
      lua_getfield(L, t, "items");
      if (!lua_istable(L, -1)) return bad("items must be a list of strings");
      const lua_Integer k = static_cast<lua_Integer>(lua_rawlen(L, -1));
      for (lua_Integer j = 1; j <= k && j <= 256; ++j) {
        lua_rawgeti(L, -1, j);
        if (lua_type(L, -1) != LUA_TSTRING && lua_type(L, -1) != LUA_TNUMBER) return bad("items must be a list of strings");
        p.items.emplace_back(lua_tostring(L, -1));
        lua_pop(L, 1);
      }
      lua_pop(L, 1);
      if (p.items.empty()) return bad("needs at least one item");
      p.min = 1;
      p.max = static_cast<double>(p.items.size());
      double v = fieldNumber(L, t, "value", 1);
      p.value = gl::clampSafe(finite(v) ? std::round(v) : 1.0, 1.0, p.max);
    } else if (kind == "check") {
      p.kind = FormKind::Check;
      p.max = 1;
      p.value = fieldBool(L, t, "value", false) ? 1 : 0;
    } else if (kind == "text") {
      p.kind = FormKind::Text;
      p.text = fieldString(L, t, "value", "");
      if (p.text.size() > 1024) p.text.resize(1024);
    } else {
      return bad("unknown control kind");
    }
    out.params.push_back(std::move(p));
    lua_pop(L, 1);
  }
  lua_pop(L, 1);
  return true;
}

void pushNote(lua_State* L, const Note& n, bool selected) {
  lua_createtable(L, 0, 16);
  auto num = [&](const char* k, lua_Integer v) {
    lua_pushinteger(L, v);
    lua_setfield(L, -2, k);
  };
  auto flag = [&](const char* k, bool v) {
    lua_pushboolean(L, v);
    lua_setfield(L, -2, k);
  };
  num("time", n.start);
  num("length", n.length);
  num("pitch", n.pitch);
  num("velocity", n.velocity);
  num("pan", n.pan);
  num("fine", n.fine);
  num("release", n.release);
  num("modx", n.modX);
  num("mody", n.modY);
  num("color", n.color);
  flag("slide", n.slide);
  flag("porta", n.porta);
  flag("muted", n.muted);
  flag("selected", selected);
  if (n.step) flag("step", true);  // K-22: a rack step (plays as one while it lasts one step)
  if (spelling::counts(n)) {  // K-657: how the Score writes it
    lua_pushstring(L, spelling::text(n.writtenAs).c_str());
    lua_setfield(L, -2, "written");
  }
  if (!n.bend.empty()) {  // K-25: { {time = ticks from the note start, semis = semitones, curve = 0..4, tension = -1..1}, ... }
    lua_createtable(L, static_cast<int>(n.bend.size()), 0);
    for (size_t i = 0; i < n.bend.size(); ++i) {
      lua_createtable(L, 0, 4);
      lua_pushnumber(L, static_cast<lua_Number>(n.bend[i].tick));
      lua_setfield(L, -2, "time");
      lua_pushnumber(L, static_cast<lua_Number>(n.bend[i].semis));
      lua_setfield(L, -2, "semis");
      lua_pushinteger(L, n.bend[i].curve);
      lua_setfield(L, -2, "curve");
      lua_pushnumber(L, static_cast<lua_Number>(n.bend[i].tension));  // K-28
      lua_setfield(L, -2, "tension");
      lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    lua_setfield(L, -2, "bend");
  }
  // K-144: expression lanes, { {time = ticks from the note start, value = 0..1, curve, tension}, ... }
  // (timbre: 0.5 is its centre).
  auto lane = [&](const std::vector<BendPoint>& pts, const char* key, double base) {
    if (pts.empty()) return;
    lua_createtable(L, static_cast<int>(pts.size()), 0);
    for (size_t i = 0; i < pts.size(); ++i) {
      lua_createtable(L, 0, 4);
      lua_pushnumber(L, static_cast<lua_Number>(pts[i].tick));
      lua_setfield(L, -2, "time");
      lua_pushnumber(L, static_cast<lua_Number>(base + static_cast<double>(pts[i].semis)));
      lua_setfield(L, -2, "value");
      lua_pushinteger(L, pts[i].curve);
      lua_setfield(L, -2, "curve");
      lua_pushnumber(L, static_cast<lua_Number>(pts[i].tension));
      lua_setfield(L, -2, "tension");
      lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    lua_setfield(L, -2, key);
  };
  lane(n.pressure, "pressure", 0.0);
  lane(n.timbre, "timbre", 0.5);
  if (!n.word.empty()) {  // K-603: what it sings
    lua_pushlstring(L, n.word.text.data(), n.word.text.size());
    lua_setfield(L, -2, "word");
    lua_pushlstring(L, n.word.sounds.data(), n.word.sounds.size());
    lua_setfield(L, -2, "sounds");
    lua_pushboolean(L, n.word.goesOn);
    lua_setfield(L, -2, "wordGoesOn");
  }
  // K-687: the rest of the note, so a script gives back what it did not touch.
  auto real = [&](const char* k, double v) {
    lua_pushnumber(L, static_cast<lua_Number>(v));
    lua_setfield(L, -2, k);
  };
  if (n.program >= 0) num("program", n.program);
  if (n.articulation > 0) num("articulation", n.articulation);
  if (n.group > 0) num("group", n.group);
  if (n.vib.active()) {
    lua_createtable(L, 0, 12);
    real("depth", n.vib.depth);
    real("rate", n.vib.rate);
    flag("sync", n.vib.sync);
    real("delay", n.vib.delay);
    real("fadeIn", n.vib.fadeIn);
    real("fadeOut", n.vib.fadeOut);
    real("inCurve", n.vib.fadeInCurve);
    real("outCurve", n.vib.fadeOutCurve);
    num("shape", n.vib.shape);
    real("phase", n.vib.phase);
    real("rateEnd", n.vib.rateEnd);
    real("centre", n.vib.centre);
    lua_setfield(L, -2, "vib");
  }
  if (!n.tracker.empty()) {
    lua_pushlstring(L, reinterpret_cast<const char*>(n.tracker.data()), n.tracker.size());
    lua_setfield(L, -2, "tracker");
  }
  if (n.frac != 0.f || n.endFrac != 0.f) {
    real("frac", n.frac);
    real("endFrac", n.endFrac);
    lua_createtable(L, 0, 4);  // what the two belong to: readNote drops them beside another time or length
    num("time", n.start);
    num("length", n.length);
    real("frac", n.frac);
    real("endFrac", n.endFrac);
    lua_setfield(L, -2, "_exact");
  }
}

namespace {
// Integer field with range check; false + message for non-numbers.
bool intField(lua_State* L, int t, const char* key, long long def, long long lo, long long hi, long long* out, std::string* err) {
  lua_getfield(L, t, key);
  double v = static_cast<double>(def);
  if (!lua_isnil(L, -1)) {
    if (!lua_isnumber(L, -1)) {
      lua_pop(L, 1);
      if (err) *err = std::string("field '") + key + "' must be a number";
      return false;
    }
    v = lua_tonumber(L, -1);
  }
  lua_pop(L, 1);
  if (!std::isfinite(v)) {
    if (err) *err = std::string("field '") + key + "' is not a finite number";
    return false;
  }
  double r = std::round(v);
  *out = static_cast<long long>(gl::clampSafe(r, static_cast<double>(lo), static_cast<double>(hi)));
  return true;
}

// Number field of the table at `t`, `def` when it is missing, no number or not finite.
double realField(lua_State* L, int t, const char* key, double def) {
  lua_getfield(L, t, key);
  const double v = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : def;
  lua_pop(L, 1);
  return std::isfinite(v) ? v : def;
}

// K-687: a note's part of a tick, within (lo, 1). It belongs to the tick it was read with: when the script moved that
// (`moved`) and left the part as it was, it is dropped, so the note lies exactly where the script put it.
bool subTick(lua_State* L, int t, const char* key, double lo, bool moved, double was, float* out, std::string* err) {
  lua_getfield(L, t, key);
  const bool none = lua_isnil(L, -1), number = lua_isnumber(L, -1);
  const double v = number ? lua_tonumber(L, -1) : 0.0;
  lua_pop(L, 1);
  if (!none && (!number || !std::isfinite(v))) {
    if (err) *err = std::string("field '") + key + (number ? "' is not a finite number" : "' must be a number");
    return false;
  }
  constexpr float kMost = 0.99999994f;  // the largest float below 1
  *out = moved && v == was ? 0.f : gl::clampSafe(static_cast<float>(std::clamp(v, -1.0, 1.0)), lo < 0 ? -kMost : 0.f, kMost);
  return true;
}

}  // namespace

bool readNote(lua_State* L, int t, Note& n, bool& selected, std::string* err) {
  long long v = 0;
  const long long kMaxTick = 1LL << 40;
  if (!intField(L, t, "time", 0, 0, kMaxTick, &v, err)) return false;
  n.start = v;
  if (!intField(L, t, "length", 24, 1, kMaxTick, &v, err)) return false;
  n.length = v;
  if (!intField(L, t, "pitch", 60, 0, 127, &v, err)) return false;
  n.pitch = static_cast<int>(v);
  if (!intField(L, t, "velocity", 100, 0, 127, &v, err)) return false;
  n.velocity = static_cast<int>(v);
  if (!intField(L, t, "pan", 0, -kNotePanMax, kNotePanMax, &v, err)) return false;
  n.pan = static_cast<int>(v);
  if (!intField(L, t, "fine", 0, -kNoteFineMax, kNoteFineMax, &v, err)) return false;
  n.fine = static_cast<int>(v);
  if (!intField(L, t, "release", kNoteReleaseDefault, 0, 127, &v, err)) return false;
  n.release = static_cast<int>(v);
  if (!intField(L, t, "modx", kNoteModCentre, 0, kNoteModMax, &v, err)) return false;
  n.modX = static_cast<int>(v);
  if (!intField(L, t, "mody", kNoteModCentre, 0, kNoteModMax, &v, err)) return false;
  n.modY = static_cast<int>(v);
  if (!intField(L, t, "color", 0, 0, kNoteColors - 1, &v, err)) return false;
  n.color = static_cast<int>(v);
  n.slide = fieldBool(L, t, "slide", false);
  n.porta = fieldBool(L, t, "porta", false);
  n.muted = fieldBool(L, t, "muted", false);
  selected = fieldBool(L, t, "selected", false);
  n.step = fieldBool(L, t, "step", false);  // K-22
  lua_getfield(L, t, "written");  // K-657 (one that is not the pitch: a script moved the note)
  n.writtenAs = lua_type(L, -1) == LUA_TSTRING ? spelling::parse(lua_tostring(L, -1)) : uint8_t{0};
  lua_pop(L, 1);
  if (!spelling::counts(n)) n.writtenAs = 0;
  n.bend.clear();  // K-25
  t = lua_absindex(L, t);
  lua_getfield(L, t, "bend");
  if (lua_istable(L, -1)) {
    const lua_Integer count = std::min<lua_Integer>(static_cast<lua_Integer>(lua_rawlen(L, -1)), gl::bend::kMaxPoints * 2);
    for (lua_Integer i = 1; i <= count; ++i) {
      lua_rawgeti(L, -1, i);
      if (lua_istable(L, -1)) {
        auto field = [&](const char* k) {
          lua_getfield(L, -1, k);
          const double v = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 0.0;
          lua_pop(L, 1);
          return std::isfinite(v) ? v : 0.0;
        };
        BendPoint p;
        p.tick = static_cast<float>(std::clamp(field("time"), 0.0, 1e9));
        p.semis = static_cast<float>(std::clamp(field("semis"), -1e3, 1e3));
        p.curve = static_cast<uint8_t>(std::clamp(field("curve"), 0.0, static_cast<double>(gl::bend::CurveCount - 1)));
        p.tension = static_cast<float>(std::clamp(field("tension"), -1.0, 1.0));  // K-28
        n.bend.push_back(p);
      }
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);
  gl::bend::normalize(n.bend);
  auto lane = [&](std::vector<BendPoint>& pts, const char* key, double base) {  // K-144
    pts.clear();
    lua_getfield(L, t, key);
    if (lua_istable(L, -1)) {
      const lua_Integer count = std::min<lua_Integer>(static_cast<lua_Integer>(lua_rawlen(L, -1)), gl::bend::kMaxPoints * 2);
      for (lua_Integer i = 1; i <= count; ++i) {
        lua_rawgeti(L, -1, i);
        if (lua_istable(L, -1)) {
          auto field = [&](const char* k, double dflt) {
            lua_getfield(L, -1, k);
            const double v = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : dflt;
            lua_pop(L, 1);
            return std::isfinite(v) ? v : dflt;
          };
          BendPoint p;
          p.tick = static_cast<float>(std::clamp(field("time", 0), 0.0, 1e9));
          p.semis = static_cast<float>(std::clamp(field("value", base), 0.0, 1.0) - base);
          p.curve = static_cast<uint8_t>(std::clamp(field("curve", 0), 0.0, static_cast<double>(gl::bend::CurveCount - 1)));
          p.tension = static_cast<float>(std::clamp(field("tension", 0), -1.0, 1.0));
          pts.push_back(p);
        }
        lua_pop(L, 1);
      }
    }
    lua_pop(L, 1);
    gl::bend::normalize(pts);
  };
  lane(n.pressure, "pressure", 0.0);
  lane(n.timbre, "timbre", 0.5);
  const auto text = [&](const char* key) {  // K-603
    lua_getfield(L, t, key);
    size_t len = 0;
    const char* p = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &len) : nullptr;
    std::string v = p && len <= gl::singing::kMaxText ? std::string(p, len) : std::string();
    lua_pop(L, 1);
    return v;
  };
  n.word.text = text("word"), n.word.sounds = text("sounds");
  n.word.goesOn = !n.word.empty() && fieldBool(L, t, "wordGoesOn", false);
  // K-687
  if (!intField(L, t, "program", -1, -1, 127, &v, err)) return false;
  n.program = static_cast<int>(v);
  if (!intField(L, t, "articulation", 0, 0, 1000000000, &v, err)) return false;
  n.articulation = static_cast<int>(v);
  if (!intField(L, t, "group", 0, 0, 1000000000, &v, err)) return false;
  n.group = static_cast<int>(v);
  n.vib = NoteVibrato{};
  lua_getfield(L, t, "vib");
  if (lua_istable(L, -1)) {
    const int vt = lua_gettop(L);
    const NoteVibrato d;
    auto real = [&](const char* k, float def) { return static_cast<float>(std::clamp(realField(L, vt, k, def), -1e6, 1e6)); };
    n.vib.sync = fieldBool(L, vt, "sync", false);
    n.vib.depth = real("depth", d.depth);
    n.vib.rate = real("rate", d.rate);
    n.vib.delay = real("delay", d.delay);
    n.vib.fadeIn = real("fadeIn", d.fadeIn);
    n.vib.fadeOut = real("fadeOut", d.fadeOut);
    n.vib.fadeInCurve = real("inCurve", d.fadeInCurve);
    n.vib.fadeOutCurve = real("outCurve", d.fadeOutCurve);
    n.vib.shape = static_cast<uint8_t>(std::clamp(real("shape", d.shape), 0.f, 255.f));
    n.vib.phase = real("phase", d.phase);
    n.vib.rateEnd = real("rateEnd", d.rateEnd);
    n.vib.centre = real("centre", d.centre);
    vib::clamp(n.vib);
  }
  lua_pop(L, 1);
  n.tracker.clear();
  lua_getfield(L, t, "tracker");
  if (lua_type(L, -1) == LUA_TSTRING) {
    size_t size = 0;
    const char* cells = lua_tolstring(L, -1, &size);
    if (size <= 65536) n.tracker.assign(cells, cells + size);  // (the project file's limit)
  }
  lua_pop(L, 1);
  bool moved = false, resized = false;
  double frac = 0, endFrac = 0;
  lua_getfield(L, t, "_exact");
  if (lua_istable(L, -1)) {
    const int et = lua_gettop(L);
    moved = realField(L, et, "time", -1) != static_cast<double>(n.start);
    resized = realField(L, et, "length", -1) != static_cast<double>(n.length);
    frac = realField(L, et, "frac", 0);
    endFrac = realField(L, et, "endFrac", 0);
  }
  lua_pop(L, 1);
  return subTick(L, t, "frac", 0, moved, frac, &n.frac, err) && subTick(L, t, "endFrac", -1, resized, endFrac, &n.endFrac, err);
}

namespace {

void setInt(lua_State* L, int t, const char* k, lua_Integer v) {
  lua_pushinteger(L, v);
  lua_setfield(L, t, k);
}
void setStr(lua_State* L, int t, const char* k, const std::string& v) {
  lua_pushlstring(L, v.data(), v.size());
  lua_setfield(L, t, k);
}

// Fills the global `score` from ctx.
void pushContext(lua_State* L, const PianoRollContext& ctx) {
  lua_getglobal(L, "score");
  int t = lua_gettop(L);
  setInt(L, t, "ppq", ctx.ppq);
  setInt(L, t, "tsNum", ctx.tsNum);
  setInt(L, t, "tsDen", ctx.tsDen);
  setInt(L, t, "bar", static_cast<lua_Integer>(ctx.ppq) * 4 * ctx.tsNum / std::max(1, ctx.tsDen));
  setInt(L, t, "length", ctx.length);
  setInt(L, t, "root", ((ctx.root % 12) + 12) % 12);
  setInt(L, t, "scale", ctx.scale);
  setInt(L, t, "selStart", ctx.selStart);
  setInt(L, t, "selEnd", ctx.selEnd);
  setInt(L, t, "seed", ctx.seed);
  setStr(L, t, "channel", ctx.channel);
  setStr(L, t, "pattern", ctx.pattern);
  const auto& sc = tools::scales();
  lua_newtable(L);
  if (ctx.scale > 0 && static_cast<size_t>(ctx.scale) < sc.size()) {
    lua_Integer k = 1;
    for (int s : sc[static_cast<size_t>(ctx.scale)].steps) {
      lua_pushinteger(L, s);
      lua_rawseti(L, -2, k++);
    }
    setStr(L, t, "scaleName", sc[static_cast<size_t>(ctx.scale)].name);
  }
  lua_setfield(L, t, "scaleSteps");
  lua_createtable(L, static_cast<int>(std::min<size_t>(ctx.notes.size(), 1u << 20)), 0);
  for (size_t i = 0; i < ctx.notes.size(); ++i) {
    pushNote(L, ctx.notes[i], i < ctx.sel.size() && ctx.sel[i]);
    lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
  }
  lua_setfield(L, t, "_notes");
  lua_newtable(L);
  for (size_t i = 0; i < ctx.markers.size(); ++i) {
    const Marker& m = ctx.markers[i];
    lua_createtable(L, 0, 5);
    int mt = lua_gettop(L);
    setInt(L, mt, "time", m.pos);
    setStr(L, mt, "name", m.name);
    setInt(L, mt, "tsNum", m.timeSigNum);
    setInt(L, mt, "tsDen", m.timeSigDen);
    setInt(L, mt, "action", static_cast<int>(m.action));
    lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
  }
  lua_setfield(L, t, "_markers");
  lua_pop(L, 1);
}

}  // namespace

void pushFormValues(lua_State* L, const Form& form, const std::vector<FormParam>& values) {
  lua_newtable(L);
  for (const FormParam& d : form.params) {
    const FormParam* p = &d;
    for (const auto& v : values)
      if (v.name == d.name && v.kind == d.kind) p = &v;
    switch (d.kind) {
      case FormKind::Knob: lua_pushnumber(L, gl::clampSafe(p->value, d.min, d.max)); break;
      case FormKind::KnobInt:
      case FormKind::Combo: lua_pushinteger(L, static_cast<lua_Integer>(gl::clampSafe(std::round(p->value), d.min, d.max))); break;
      case FormKind::Check: lua_pushboolean(L, p->value >= 0.5); break;
      case FormKind::Text: lua_pushlstring(L, p->text.data(), p->text.size()); break;
    }
    lua_setfield(L, -2, d.name.c_str());
  }
}

bool buildForm(Vm& vm, Form& out, std::string* err) {
  out = Form{};
  if (!vm.hasFunction("form")) return true;
  // Protected: the script may have replaced _gl_newForm or the form's
  // fields (J-36: errors there aborted the process).
  bool read = false;
  std::string why;
  if (!vm.protect(
          [&](lua_State* L) {
            lua_getglobal(L, "_gl_newForm");
            lua_call(L, 0, 1);
            lua_getglobal(L, "form");
            lua_pushvalue(L, -2);
            lua_call(L, 1, 0);
            read = readForm(L, -1, out, &why);
          },
          err))
    return false;
  if (!read) {
    if (err) *err = why;
    return false;
  }
  return true;
}

int Form::find(const std::string& name) const {
  for (size_t i = 0; i < params.size(); ++i)
    if (params[i].name == name) return static_cast<int>(i);
  return -1;
}

std::vector<ScriptInfo> scanScripts(const std::vector<std::pair<std::string, bool>>& dirs) {
  std::map<std::string, ScriptInfo> byId;
  for (const auto& [dir, user] : dirs) {
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
      if (it->path().extension() != ".lua") continue;
      std::ifstream is(it->path(), std::ios::binary);
      std::string head(4096, '\0');
      is.read(&head[0], static_cast<std::streamsize>(head.size()));
      head.resize(static_cast<size_t>(is.gcount()));
      Header h = parseHeader(head);
      ScriptInfo s;
      s.path = it->path().string();
      s.id = it->path().stem().string();
      s.name = h.get("name", s.id);
      s.category = h.get("category", "Other");
      s.description = h.get("description");
      s.author = h.get("author");
      s.user = user;
      byId[s.id] = s;
    }
  }
  std::vector<ScriptInfo> out;
  for (auto& [id, s] : byId) out.push_back(s);
  std::sort(out.begin(), out.end(), [](const ScriptInfo& a, const ScriptInfo& b) {
    return a.category != b.category ? a.category < b.category : a.name < b.name;
  });
  return out;
}

bool PianoRollScript::loadFile(const std::string& path, std::string* err) {
  std::ifstream is(path, std::ios::binary);
  if (!is) {
    if (err) *err = "cannot read " + path;
    return false;
  }
  std::stringstream ss;
  ss << is.rdbuf();
  if (!loadSource(ss.str(), fs::path(path).stem().string(), err)) return false;
  path_ = path;
  return true;
}

bool PianoRollScript::loadSource(const std::string& source, const std::string& name, std::string* err) {
  source_.clear();
  path_.clear();
  header_ = parseHeader(source);
  name_ = header_.get("name", name);
  form_ = Form{};
  Limits lim;
  lim.instructions = 2'000'000;
  lim.seconds = 1.0;
  Vm vm(lim);
  if (!vm.ok() || !vm.exec(kScorePrelude, "score", err) || !vm.exec(kFormPrelude, "form", err)) return false;
  if (!vm.exec(source, name_, err)) return false;
  if (!buildForm(vm, form_, err)) return false;
  if (form_.description.empty()) form_.description = header_.get("description");
  source_ = source;
  return true;
}

Limits previewLimits(const Limits& full) {
  Limits l = full;
  l.seconds = std::min(full.seconds, kPreviewSeconds);
  l.instructions = std::min(full.instructions, kPreviewInstructions);
  return l;
}

void PreviewScheduler::changed(double now, bool dragging) {
  changedAt_ = now;
  dragging_ = dragging;
  pending_ = dragging ? Pending::Preview : Pending::Full;
}

void PreviewScheduler::released() {
  dragging_ = false;
  // Values not run yet, or the last preview ran out of budget: one full run.
  if (pending_ == Pending::Preview || (pending_ == Pending::None && partial_)) pending_ = Pending::Full;
}

PreviewScheduler::Run PreviewScheduler::poll(double now) {
  switch (pending_) {
    case Pending::None: return Run::None;
    case Pending::Full: return Run::Full;
    case Pending::Preview:
      return now - changedAt_ >= kSettle || now - lastRunAt_ >= kMaxWait ? Run::Preview : Run::None;
  }
  return Run::None;
}

void PreviewScheduler::ran(Run kind, double now, bool limitHit) {
  if (kind == Run::None) return;
  lastRunAt_ = now;
  pending_ = Pending::None;
  partial_ = kind == Run::Preview && limitHit;
  if (partial_ && !dragging_) pending_ = Pending::Full;
}

PianoRollResult PianoRollScript::run(const PianoRollContext& ctx, const std::vector<FormParam>& values, const Limits& limits,
                                     const std::string& fileRoot) const {
  PianoRollResult r;
  if (source_.empty()) {
    r.error = "no script loaded";
    return r;
  }
  Vm vm(limits, fileRoot, false);
  lua_State* L = vm.L();
  if (!vm.ok() || !vm.exec(kScorePrelude, "score", &r.error) || !vm.exec(kFormPrelude, "form", &r.error)) return r;
  pushContext(L, ctx);
  // Deterministic randomness per run.
  lua_getglobal(L, "math");
  lua_getfield(L, -1, "randomseed");
  lua_pushinteger(L, static_cast<lua_Integer>(ctx.seed));
  lua_call(L, 1, 0);
  lua_pop(L, 1);
  bool ok = vm.exec(source_, name_, &r.error);
  if (ok && vm.hasFunction("apply"))
    ok = vm.protect(
        [&](lua_State* S) {
          lua_getglobal(S, "apply");
          lua_getglobal(S, "score");
          pushFormValues(S, form_, values);
          lua_call(S, 2, 0);
        },
        &r.error);
  if (!ok) {
    r.log = vm.log();
    r.limitHit = !vm.abortReason().empty();  // instruction / time limit (memory errors are not budget)
    return r;
  }
  // Read the notes back, protected: note tables may carry metamethods that
  // raise or loop (J-36: an error there aborted the process).
  std::string readErr;
  if (vm.protect([&](lua_State* S) { readBack(S, r); }, &readErr)) {
    r.markersChanged = r.markers != ctx.markers;
  } else {
    r.ok = false;
    r.notes.clear(), r.sel.clear(), r.markers.clear();
    r.error = readErr;
    r.limitHit = !vm.abortReason().empty();
  }
  r.log = vm.log();
  return r;
}

void PianoRollScript::readBack(lua_State* L, PianoRollResult& r) const {
  lua_getglobal(L, "score");
  int st = lua_gettop(L);
  if (!lua_istable(L, st)) {
    r.error = "score is not a table";
    return;
  }
  lua_getfield(L, st, "_notes");
  if (!lua_istable(L, -1)) {
    r.error = "score._notes is not a list";
    lua_settop(L, st - 1);
    return;
  }
  const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, -1));
  if (static_cast<size_t>(n) > kMaxNotes) {
    r.error = "too many notes (" + std::to_string(n) + ")";
    lua_settop(L, st - 1);
    return;
  }
  std::vector<Note> notes;
  std::vector<bool> sel;
  notes.reserve(static_cast<size_t>(n));
  for (lua_Integer i = 1; i <= n; ++i) {
    lua_rawgeti(L, -1, i);
    Note x;
    bool s = false;
    std::string why;
    if (!lua_istable(L, -1)) why = "is not a table";
    if (why.empty()) readNote(L, lua_gettop(L), x, s, &why);
    lua_pop(L, 1);
    if (!why.empty()) {
      r.error = "note " + std::to_string(i) + ": " + why;
      lua_settop(L, st - 1);
      return;
    }
    notes.push_back(x);
    sel.push_back(s);
  }
  lua_pop(L, 1);
  // Markers.
  lua_getfield(L, st, "_markers");
  if (lua_istable(L, -1)) {
    const lua_Integer m = std::min<lua_Integer>(static_cast<lua_Integer>(lua_rawlen(L, -1)), 10000);
    for (lua_Integer i = 1; i <= m; ++i) {
      lua_rawgeti(L, -1, i);
      if (lua_istable(L, -1)) {
        int t = lua_gettop(L);
        Marker mk;
        long long v = 0;
        std::string why;
        if (intField(L, t, "time", 0, 0, 1LL << 40, &v, &why)) mk.pos = v;
        mk.name = fieldString(L, t, "name", "");
        if (mk.name.size() > 256) mk.name.resize(256);
        if (intField(L, t, "tsNum", 0, 0, 16, &v, &why)) mk.timeSigNum = static_cast<int>(v);
        if (intField(L, t, "tsDen", 0, 0, 16, &v, &why)) mk.timeSigDen = static_cast<int>(v);
        if (intField(L, t, "action", 0, 0, static_cast<long long>(MarkerAction::Count) - 1, &v, &why)) mk.action = static_cast<MarkerAction>(v);
        r.markers.push_back(mk);
      }
      lua_pop(L, 1);
    }
  }
  lua_settop(L, st - 1);
  std::stable_sort(r.markers.begin(), r.markers.end(), [](const Marker& a, const Marker& b) { return a.pos < b.pos; });

  // Sort notes (start, pitch), selection follows.
  std::vector<size_t> order(notes.size());
  std::iota(order.begin(), order.end(), 0);
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    return notes[a].start != notes[b].start ? notes[a].start < notes[b].start : notes[a].pitch < notes[b].pitch;
  });
  r.notes.reserve(notes.size());
  r.sel.reserve(notes.size());
  for (size_t i : order) r.notes.push_back(notes[i]), r.sel.push_back(sel[i]);
  r.ok = true;
}

}  // namespace gl::script
