// Gridline — "modulation" pack: Note Script 2, the compiler front end (UI thread only), the language's symbols,
// syntax colours and the examples library. See notescript.h; the engine is NoteScriptFx
// (modulation_notefx_dsp.cpp).
#include "notescript.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include "../../core/Platform.h"
#include "modulation.h"
#include "modulation_dsp.h"
#include "notescript_host.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::modulation::ns {

namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
std::string trim(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t\r");
  if (a == std::string::npos) return "";
  const size_t b = s.find_last_not_of(" \t\r");
  return s.substr(a, b - a + 1);
}
bool isIdent(const std::string& s) {
  if (s.empty() || !(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_')) return false;
  for (char c : s)
    if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.')) return false;
  return true;
}
uint32_t hash32(uint32_t x) {
  x ^= x >> 16;
  x *= 0x7feb352dU;
  x ^= x >> 15;
  x *= 0x846ca68bU;
  x ^= x >> 16;
  return x;
}
uint32_t hashStr(const std::string& s) {
  uint32_t h = 2166136261u;
  for (char c : s) h = (h ^ static_cast<uint8_t>(c)) * 16777619u;
  return h;
}

const char* const kOutputs[] = {"pitch", "vel", "velocity", "play", "length", "delay", "pan", "release", "modx", "mody", "fine", "color", "target", "chance"};
const char* const kKeywords[] = {"on", "note", "release", "start", "every", "free", "let", "var", "if", "else", "repeat", "as", "stop", "knob", "scale",
                                 "seed", "title", "and", "or", "add"};

bool isOutput(const std::string& n) {
  for (const char* o : kOutputs)
    if (n == o) return true;
  return false;
}

// The byte where a comment starts ('#', not the sharp of a note name such as F#3), or npos.
size_t commentAt(const std::string& line) {
  for (const auto& t : Expr::tokenize(line, true))
    if (t.kind == Expr::TkComment) return static_cast<size_t>(t.from);
  return std::string::npos;
}

int levenshtein(const std::string& a, const std::string& b) {
  std::vector<int> prev(b.size() + 1), cur(b.size() + 1);
  for (size_t j = 0; j <= b.size(); ++j) prev[j] = static_cast<int>(j);
  for (size_t i = 1; i <= a.size(); ++i) {
    cur[0] = static_cast<int>(i);
    for (size_t j = 1; j <= b.size(); ++j)
      cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
    std::swap(prev, cur);
  }
  return prev[b.size()];
}

const std::vector<Expr::HostFn>& hostFns() {
  static const std::vector<Expr::HostFn> v = {
      {"snap", HSnap, 1, 1},         {"snapup", HSnapUp, 1, 1},       {"snapdown", HSnapDown, 1, 1}, {"inscale", HInScale, 1, 1},
      {"degree", HDegree, 1, 1},     {"fromdegree", HFromDegree, 1, 2}, {"pc", HPc, 1, 1},          {"oct", HOct, 1, 1},
      {"transpose", HTranspose, 2, 2}, {"nearest", HNearest, 2, -1},  {"chord", HChord, 2, 2},       {"chordsize", HChordSize, 1, 1},
      {"diatonic", HDiatonic, 2, 3}, {"every", HEvery, 1, 1},         {"swing", HSwing, 1, 1},       {"phase", HPhase, 1, 1},
      {"euclid", HEuclid, 3, 3},     {"rand", HRand, 0, 1},           {"randint", HRandInt, 2, 2},   {"gauss", HGauss, 2, 2},
      {"choose", HChoose, 1, -1},    {"chance", HChanceF, 1, 1},      {"walk", HWalk, 1, 1},         {"shuffle", HShuffle, 2, 2},
      {"count", HCount, 1, 1},       {"toggle", HToggle, 0, 0},       {"hold", HHold, 1, 1},         {"held", HHeld, 0, 0},
      {"heldnote", HHeldNote, 1, 1}, {"lowest", HLowest, 0, 0},       {"highest", HHighest, 0, 0},
  };
  return v;
}

const std::vector<std::pair<std::string, double>>& chordConsts() {
  static const std::vector<std::pair<std::string, double>> v = {
      {"major", 0}, {"minor", 1},  {"dom7", 2},  {"maj7", 3},  {"min7", 4},  {"sus2", 5},  {"sus4", 6},     {"dim", 7},      {"aug", 8},
      {"maj6", 9},  {"min6", 10},  {"add9", 11}, {"min9", 12}, {"maj9", 13}, {"power", 14}, {"octaves", 15}, {"fifths", 16}, {"fourths", 17}};
  return v;
}

struct Builder {
  Program& p;
  int line = 0;
  std::string lineText;
  int curBlock = -1;
  struct Open {
    enum Kind { If, Else, Repeat } kind;
    int indent;
    int at;  // the statement to patch (if: the OpIfNot; else: the OpJump; repeat: the OpRepeat)
  };
  std::vector<Open> open;
  std::vector<int> letSlots;
  int hidden = 0;

  void diag(int col, int len, const std::string& msg, const std::string& hint = "", bool warn = false) {
    Diagnostic d;
    d.line = line, d.col = std::max(1, col), d.len = std::max(1, len), d.message = msg, d.hint = hint, d.warning = warn;
    p.diags.push_back(d);
    if (!warn && p.error.empty()) p.error = "line " + std::to_string(line) + ": " + msg + (hint.empty() ? "" : " (" + hint + ")");
  }
  int slotOf(const std::string& n) const {
    for (size_t i = 0; i < p.names.size(); ++i)
      if (p.names[i] == n) return static_cast<int>(i);
    return -1;
  }
  int declare(const std::string& n) {
    const int s = slotOf(n);
    if (s >= 0) return s;
    if (p.slots >= kMaxSlots) return -1;
    p.names.push_back(n);
    return p.slots++;
  }
  // Compiles a formula found at byte `at` of the line; -1 on error (reported).
  int expr(const std::string& text, int at) {
    Expr::Options o;
    o.fns = &hostFns();
    o.consts = &chordConsts();
    o.nextSite = &p.sites;
    o.music = true;
    o.randId = p.seeded ? HRand : -1;
    const int site0 = p.sites;
    Expr e;
    std::string err;
    int col = 1, len = 1;
    if (!e.compile(text, p.names, o, &err, &col, &len)) {
      std::string msg = err;
      const size_t atp = msg.rfind(" (at ");
      if (atp != std::string::npos) msg = msg.substr(0, atp);
      std::string hint;
      const size_t q1 = msg.find('\''), q2 = msg.rfind('\'');
      if (q1 != std::string::npos && q2 > q1) {
        const std::string bad = msg.substr(q1 + 1, q2 - q1 - 1);
        std::vector<std::string> extra = p.names;
        if (msg.find("function") != std::string::npos) extra.clear();
        const std::string dm = didYouMean(bad, extra);
        if (!dm.empty()) hint = "did you mean '" + dm + "'?";
      }
      diag(at + col, len, msg, hint);
      return -1;
    }
    for (int s = site0; s < p.sites; ++s) {  // each call site: its own stream (seed, the line's text, the occurrence)
      p.siteSeed.resize(static_cast<size_t>(s) + 1);
      p.siteSeed[static_cast<size_t>(s)] = hash32(p.seed ^ hash32(hashStr(trim(lineText)) + static_cast<uint32_t>(s - site0) * 0x9E3779B9u));
    }
    p.exprs.push_back(std::move(e));
    return static_cast<int>(p.exprs.size()) - 1;
  }
  Stmt& emit(Op op) {
    Stmt s;
    s.op = op;
    s.line = line;
    p.code.push_back(s);
    return p.code.back();
  }
  // Closes every open construct indented at or deeper than `indent`.
  void closeTo(int indent) {
    while (!open.empty() && open.back().indent >= indent) {
      const Open o = open.back();
      open.pop_back();
      if (o.kind == Open::If || o.kind == Open::Else) {
        p.code[static_cast<size_t>(o.at)].jump = static_cast<int>(p.code.size());
      } else {  // repeat: the loop's end
        Stmt& l = emit(OpLoop);
        l.slot = p.code[static_cast<size_t>(o.at)].slot;
        l.countSlot = p.code[static_cast<size_t>(o.at)].countSlot;
        l.jump = o.at + 1;
        p.code[static_cast<size_t>(o.at)].jump = static_cast<int>(p.code.size());
      }
    }
  }
  void endBlock() {
    closeTo(0);
    if (curBlock >= 0) emit(OpStop);
  }
  void startBlock(int b, int col) {
    endBlock();
    if (p.entry[b] >= 0) diag(col, 2, "this block is already defined", "join the two blocks into one");
    p.entry[b] = static_cast<int>(p.code.size());
    curBlock = b;
  }
  void ensureBlock() {
    if (curBlock < 0) {
      p.entry[EnNote] = static_cast<int>(p.code.size());
      curBlock = EnNote;
    }
  }
};

// Splits "a, b = c, (d, e)" at top-level commas; each part with its byte offset.
std::vector<std::pair<std::string, int>> splitArgs(const std::string& s, int at) {
  std::vector<std::pair<std::string, int>> out;
  int depth = 0;
  bool str = false;
  size_t start = 0;
  for (size_t i = 0; i <= s.size(); ++i) {
    const char c = i < s.size() ? s[i] : ',';
    if (c == '"') str = !str;
    if (str) continue;
    if (c == '(') ++depth;
    if (c == ')') --depth;
    if (c == ',' && depth == 0) {
      out.push_back({s.substr(start, i - start), at + static_cast<int>(start)});
      start = i + 1;
    }
  }
  return out;
}

// The index of a scale named by the rest of a scale line, -1 when unknown.
int scaleByName(const std::string& want) {
  const auto& sc = scales();
  const std::string w = lower(trim(want));
  static const std::pair<const char*, const char*> kAlias[] = {{"minor", "natural minor"},     {"aeolian", "natural minor"},
                                                               {"ionian", "major"},            {"pentatonic", "major pentatonic"},
                                                               {"minor penta", "minor pentatonic"}, {"major penta", "major pentatonic"},
                                                               {"harmonic", "harmonic minor"}, {"melodic", "melodic minor"}};
  std::string name = w;
  for (const auto& [a, b] : kAlias)
    if (w == a) name = b;
  for (size_t i = 0; i < sc.size(); ++i)
    if (lower(sc[i].name) == name) return static_cast<int>(i);
  int found = -1;
  for (size_t i = 0; i < sc.size(); ++i)
    if (lower(sc[i].name).rfind(name, 0) == 0) found = found < 0 ? static_cast<int>(i) : -2;
  return found >= 0 ? found : -1;
}

int pitchClassOf(const std::string& s) {
  if (s.empty()) return -1;
  static const int pcs[7] = {9, 11, 0, 2, 4, 5, 7};
  const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
  if (c < 'A' || c > 'G') return -1;
  int v = pcs[c - 'A'];
  if (s.size() == 2 && s[1] == '#') ++v;
  else if (s.size() == 2 && s[1] == 'b') --v;
  else if (s.size() != 1) return -1;
  return (v + 12) % 12;
}

// The old way: three formulas (pitch, velocity, play), each against today's variables, exactly as the first
// Note Script compiled them: a line it can't read is skipped (and reported), the rest runs. `bad` gets the
// numbers of the skipped lines.
void compileLegacy(const std::string& text, Program& out, std::vector<int>& bad) {
  size_t p = 0;
  int line = 0;
  while (p < text.size()) {
    size_t e = text.find('\n', p);
    std::string ln = text.substr(p, e == std::string::npos ? std::string::npos : e - p);
    p = e == std::string::npos ? text.size() : e + 1;
    ++line;
    const size_t eq = ln.find('=');
    const size_t f = ln.find_first_not_of(" \t\r");
    if (f == std::string::npos || ln[f] == '#') continue;
    auto fail = [&](const std::string& m) {
      if (out.error.empty()) out.error = "line " + std::to_string(line) + ": " + m;
      bad.push_back(line);
    };
    if (eq == std::string::npos) {
      fail("expected name = formula");
      continue;
    }
    std::string name = ln.substr(0, eq);
    name.erase(0, name.find_first_not_of(" \t"));
    name.erase(name.find_last_not_of(" \t") + 1);
    Expr* target = name == "pitch" ? &out.pitch : name == "velocity" || name == "vel" ? &out.velocity : name == "play" ? &out.play : nullptr;
    if (!target) {
      fail("unknown output '" + name + "'");
      continue;
    }
    std::string err;
    if (!target->compile(ln.substr(eq + 1), noteScriptVars(), &err)) fail(err);
  }
}

void compileV2(const std::string& text, Program& out);

}  // namespace

const std::vector<std::string>& fixedNames() {
  static const std::vector<std::string> v = {"pitch", "vel",  "velocity", "play", "length",  "delay",    "pan",     "release",   "modx",
                                             "mody",  "fine", "color",    "target", "chance", "a",       "b",       "c",         "d",
                                             "e",     "f",    "g",        "h",    "beat",    "t",        "n",       "bar",       "beatpos",
                                             "step16", "tempo", "playing", "interval", "since", "id",     "last.pitch", "last.vel", "last.beat"};
  return v;
}

std::string didYouMean(const std::string& name, const std::vector<std::string>& extra) {
  std::string best;
  int bestD = 3;
  auto consider = [&](const std::string& c) {
    if (c.empty() || c[0] == '_' || c == name) return;
    const int d = levenshtein(lower(name), lower(c));
    if (d < bestD || (d == bestD && !best.empty() && c.size() < best.size())) bestD = d, best = c;
  };
  for (const auto& s : symbols()) consider(s.name);
  for (const auto& f : Expr::builtinFunctions()) consider(f);
  for (const auto& e : extra) consider(e);
  return bestD <= std::max<int>(1, static_cast<int>(name.size()) / 3 + 1) ? best : std::string();
}

void compile(const std::string& body, Program& out) {
  out = Program{};
  const std::string text = body.empty() ? std::string(defaultNoteScript()) : body.substr(0, static_cast<size_t>(kMaxScriptBytes));
  // A script the first Note Script reads in full runs the old way. One with lines it can't read also does,
  // unless one of those lines is Note Script 2 (then the whole script is): an old script with a mistake in it
  // keeps playing as it did.
  std::vector<int> legacyBad;
  Program lp;
  compileLegacy(text, lp, legacyBad);
  if (legacyBad.empty()) {
    out.names = fixedNames();
    out.slots = SFixedCount;
    out.legacy = true;
    out.pitch = std::move(lp.pitch), out.velocity = std::move(lp.velocity), out.play = std::move(lp.play);
    return;
  }
  compileV2(text, out);
  bool newSyntax = false;
  for (int l : legacyBad) {
    bool err = false;
    for (const auto& d : out.diags) err = err || (d.line == l && !d.warning);
    newSyntax = newSyntax || !err;
  }
  if (!newSyntax) {  // keeps the diagnostics, for the editor
    out.legacy = true;
    out.pitch = std::move(lp.pitch), out.velocity = std::move(lp.velocity), out.play = std::move(lp.play);
    out.error = lp.error;
  }
}

namespace {

void compileV2(const std::string& text, Program& out) {
  out.names = fixedNames();
  out.slots = SFixedCount;
  for (int k = 0; k < kKnobs; ++k) out.knobs[static_cast<size_t>(k)] = Knob{};
  out.legacy = false;
  // The seed first (every stream depends on it).
  {
    size_t p = 0;
    while (p < text.size()) {
      size_t e = text.find('\n', p);
      const std::string ln = trim(text.substr(p, e == std::string::npos ? std::string::npos : e - p));
      p = e == std::string::npos ? text.size() : e + 1;
      if (ln.rfind("seed ", 0) == 0 || ln.rfind("seed\t", 0) == 0) {
        out.seeded = true;
        out.seed = hash32(static_cast<uint32_t>(std::llround(platform::parseDouble(trim(ln.substr(5)).c_str(), nullptr))) ^ 0x5EEDu);
      }
    }
  }
  Builder b{out, 0, {}, -1, {}, {}, 0};
  size_t pos = 0;
  bool firstComment = true;
  while (pos < text.size() || (pos == text.size() && false)) {
    const size_t e = text.find('\n', pos);
    std::string raw = text.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
    pos = e == std::string::npos ? text.size() : e + 1;
    ++b.line;
    if (!raw.empty() && raw.back() == '\r') raw.pop_back();
    b.lineText = raw;
    int indent = 0;
    size_t f = 0;
    for (; f < raw.size() && (raw[f] == ' ' || raw[f] == '\t'); ++f) indent += raw[f] == '\t' ? 4 : 1;
    const size_t cm = commentAt(raw);
    if (cm != std::string::npos && firstComment && trim(raw.substr(0, cm)).empty() && out.title.empty()) {
      std::string t = trim(raw.substr(cm));
      while (!t.empty() && t[0] == '#') t.erase(0, 1);
      t = trim(t);
      if (!t.empty() && t != "needs Note Script 2") out.title = t, firstComment = false;
    }
    std::string code = cm == std::string::npos ? raw : raw.substr(0, cm);
    const std::string s = trim(code);
    if (s.empty()) continue;
    const int col0 = static_cast<int>(f) + 1;
    // first word
    size_t w = 0;
    while (w < s.size() && (std::isalnum(static_cast<unsigned char>(s[w])) || s[w] == '_' || s[w] == '.')) ++w;
    const std::string word = s.substr(0, w);
    const std::string rest = trim(s.substr(w));
    const int restAt = static_cast<int>(f + (s.size() - (s.size() - w))) + static_cast<int>(s.substr(w).find_first_not_of(" \t") == std::string::npos ? 0 : s.substr(w).find_first_not_of(" \t"));

    // ---- header lines and block lines (at the left edge)
    if (word == "knob" || word == "scale" || word == "seed" || word == "title") {
      out.usesV2 = true;
      if (indent > 0) b.diag(col0, static_cast<int>(word.size()), "a " + word + " line belongs at the left edge");
      if (word == "seed") continue;
      if (word == "title") {
        std::string t = rest;
        if (t.size() >= 2 && t.front() == '"' && t.back() == '"') t = t.substr(1, t.size() - 2);
        out.title = t;
        firstComment = false;
        continue;
      }
      if (word == "scale") {
        const size_t sp = rest.find_first_of(" \t");
        const std::string root = sp == std::string::npos ? rest : rest.substr(0, sp);
        const int pc = pitchClassOf(root);
        const int si = sp == std::string::npos ? -1 : scaleByName(rest.substr(sp + 1));
        if (pc < 0) b.diag(restAt + 1, static_cast<int>(root.size()), "expected a key such as C, F# or Bb", "scale A minor");
        else if (si < 0) b.diag(restAt + static_cast<int>(root.size()) + 2, static_cast<int>(rest.size() - root.size()), "unknown scale", "one of: major, minor, dorian, blues, minor pentatonic...");
        else {
          out.scaleRoot = pc;
          out.scaleMask = scales()[static_cast<size_t>(si)].mask;
          out.scaleName = root + " " + lower(scales()[static_cast<size_t>(si)].name);
        }
        continue;
      }
      // knob <a-h> ["Name"] [lo..hi] [= default]
      std::string r = rest;
      if (r.empty() || r[0] < 'a' || r[0] > 'h' || (r.size() > 1 && !std::isspace(static_cast<unsigned char>(r[1])) && r[1] != '"')) {
        b.diag(restAt + 1, 1, "expected a knob letter a to h", "knob a \"Amount\" 0..1 = 0.5");
        continue;
      }
      Knob& k = out.knobs[static_cast<size_t>(r[0] - 'a')];
      k.declared = true;
      r = trim(r.substr(1));
      if (!r.empty() && r[0] == '"') {
        const size_t q = r.find('"', 1);
        k.name = r.substr(1, q == std::string::npos ? std::string::npos : q - 1);
        r = q == std::string::npos ? "" : trim(r.substr(q + 1));
      }
      const size_t dd = r.find("..");
      if (dd != std::string::npos) {
        char* end = nullptr;
        k.lo = platform::parseDouble(r.c_str(), &end);
        const std::string hiTxt = r.substr(dd + 2);
        k.hi = platform::parseDouble(hiTxt.c_str(), &end);
        const size_t eq = hiTxt.find('=');
        r = eq == std::string::npos ? "" : trim(hiTxt.substr(eq));
        if (!(k.hi > k.lo)) b.diag(restAt + 1, static_cast<int>(rest.size()), "the range must go up", "0..4");
      }
      if (!r.empty() && r[0] == '=') k.def = platform::parseDouble(trim(r.substr(1)).c_str(), nullptr);
      else k.def = k.lo + (k.hi - k.lo) * 0.5;
      k.def = gl::clampSafe(k.def, std::min(k.lo, k.hi), std::max(k.lo, k.hi));
      continue;
    }
    if (word == "on" && indent == 0) {
      out.usesV2 = true;
      const int blk = rest == "note" ? EnNote : rest == "release" ? EnRelease : rest == "start" ? EnStart : -1;
      if (blk < 0) {
        const std::string dm = didYouMean(rest);
        b.diag(restAt + 1, std::max<int>(1, static_cast<int>(rest.size())), "expected on note, on release or on start", dm.empty() ? "" : "did you mean '" + dm + "'?");
        continue;
      }
      b.startBlock(blk, col0);
      continue;
    }
    if (word == "every" && indent == 0 && !rest.empty() && rest[0] != '(') {
      out.usesV2 = true;
      std::string r = rest;
      const bool free = r.size() > 5 && r.substr(r.size() - 5) == " free";
      if (free) r = trim(r.substr(0, r.size() - 5));
      const int ei = b.expr(r, restAt);
      if (ei >= 0) out.clockBeats = std::clamp(out.exprs[static_cast<size_t>(ei)].eval(nullptr), 1.0 / 64.0, 64.0);
      out.clockFree = free;
      b.startBlock(EnClock, col0);
      continue;
    }

    // ---- statements
    if (word != "var") b.ensureBlock();  // a var line is a declaration (initialised once), not a statement
    if (word == "else") {
      b.closeTo(indent + 1);
      if (b.open.empty() || b.open.back().kind != Builder::Open::If || b.open.back().indent != indent) {
        b.diag(col0, 4, "else without an if above it at the same indent");
        continue;
      }
      out.usesV2 = true;
      const Builder::Open o = b.open.back();
      b.open.pop_back();
      Stmt& j = b.emit(OpJump);
      (void)j;
      const int jumpAt = static_cast<int>(out.code.size()) - 1;
      out.code[static_cast<size_t>(o.at)].jump = static_cast<int>(out.code.size());
      b.open.push_back({Builder::Open::Else, indent, jumpAt});
      if (!rest.empty()) b.diag(restAt + 1, static_cast<int>(rest.size()), "put what else does on the lines under it", "indent them");
      continue;
    }
    b.closeTo(indent);
    if (word == "if") {
      out.usesV2 = true;
      const int ei = b.expr(rest, restAt);
      Stmt& st = b.emit(OpIfNot);
      st.expr = ei;
      b.open.push_back({Builder::Open::If, indent, static_cast<int>(out.code.size()) - 1});
      continue;
    }
    if (word == "repeat") {
      out.usesV2 = true;
      std::string r = rest, var;
      const size_t as = r.rfind(" as ");
      if (as != std::string::npos) var = trim(r.substr(as + 4)), r = r.substr(0, as);
      if (!var.empty() && (!isIdent(var) || isOutput(var))) b.diag(restAt + static_cast<int>(as) + 5, static_cast<int>(var.size()), "a loop counter needs a new name");
      const int ei = b.expr(r, restAt);
      Stmt& st = b.emit(OpRepeat);
      st.expr = ei;
      st.slot = static_cast<int16_t>(b.declare(var.empty() || !isIdent(var) ? "_r" + std::to_string(b.hidden++) : var));
      st.countSlot = static_cast<int16_t>(b.declare("_n" + std::to_string(b.hidden++)));
      b.open.push_back({Builder::Open::Repeat, indent, static_cast<int>(out.code.size()) - 1});
      continue;
    }
    if (word == "stop" && rest.empty()) {
      out.usesV2 = true;
      b.emit(OpStop);
      continue;
    }
    if (word == "add" && !rest.empty() && rest[0] == '(') {
      out.usesV2 = true;
      const size_t close = rest.rfind(')');
      if (close == std::string::npos) {
        b.diag(restAt + 1, static_cast<int>(rest.size()), "expected ')'");
        continue;
      }
      const std::string inner = rest.substr(1, close - 1);
      Stmt st;
      st.op = OpAdd;
      st.line = b.line;
      int positional = 0;
      bool bad = false;
      for (const auto& [arg, at0] : splitArgs(inner, restAt + 1)) {
        const std::string a = trim(arg);
        const int at = at0 + static_cast<int>(arg.find_first_not_of(" \t") == std::string::npos ? 0 : arg.find_first_not_of(" \t"));
        size_t eq = a.find('=');
        int which = -1;
        std::string formula = a;
        if (eq != std::string::npos && eq + 1 < a.size() && a[eq + 1] != '=' && (eq == 0 || (a[eq - 1] != '<' && a[eq - 1] != '>' && a[eq - 1] != '!'))) {
          const std::string nm = trim(a.substr(0, eq));
          static const char* const kArgs[6] = {"pitch", "vel", "delay", "length", "pan", "target"};
          for (int k = 0; k < 6; ++k)
            if (nm == kArgs[k] || (k == 1 && nm == "velocity")) which = k;
          if (which < 0 && isIdent(nm)) {
            const std::string dm = didYouMean(nm, {"pitch", "vel", "delay", "length", "pan", "target"});
            b.diag(at + 1, static_cast<int>(nm.size()), "add() has no '" + nm + "'", dm.empty() ? "pitch, vel, delay, length, pan, target" : "did you mean '" + dm + "'?");
            bad = true;
            continue;
          }
          if (which >= 0) formula = a.substr(eq + 1);
        }
        if (which < 0) which = positional < 2 ? positional : -1, ++positional;
        if (which < 0) {
          b.diag(at + 1, static_cast<int>(a.size()), "add() takes pitch and vel first, then named values", "add(pitch + 12, vel, delay = 1/8)");
          bad = true;
          continue;
        }
        st.args[which] = b.expr(formula, which >= 0 && formula.size() != a.size() ? at + static_cast<int>(eq) + 1 : at);
        bad = bad || st.args[which] < 0;
      }
      if (!bad) out.code.push_back(st);
      continue;
    }
    if (word == "let" || word == "var") {
      out.usesV2 = true;
      const size_t eq = rest.find('=');
      const std::string nm = trim(eq == std::string::npos ? rest : rest.substr(0, eq));
      if (!isIdent(nm) || nm.find('.') != std::string::npos) {
        b.diag(restAt + 1, std::max<int>(1, static_cast<int>(nm.size())), "expected a name", word + " x = 0");
        continue;
      }
      if (b.slotOf(nm) >= 0 && b.slotOf(nm) < SFixedCount) {
        b.diag(restAt + 1, static_cast<int>(nm.size()), "'" + nm + "' is already a name of the language", "pick another name");
        continue;
      }
      const int ei = eq == std::string::npos ? -1 : b.expr(rest.substr(eq + 1), restAt + static_cast<int>(eq) + 1);
      const int slot = b.declare(nm);
      if (slot < 0) {
        b.diag(col0, static_cast<int>(s.size()), "too many names", "at most 96 let, var and note names");
        continue;
      }
      if (word == "var") {
        if (std::find(out.varSlots.begin(), out.varSlots.end(), slot) == out.varSlots.end()) {
          if (static_cast<int>(out.varSlots.size()) >= kVarSlots) {
            b.diag(col0, 3, "too many var names", "at most 64");
            continue;
          }
          out.varSlots.push_back(slot);
          out.varInit.push_back(ei);
        }
      } else if (ei >= 0) {
        Stmt& st = b.emit(OpSet);
        st.slot = static_cast<int16_t>(slot);
        st.expr = ei;
      }
      continue;
    }
    // name = formula
    {
      size_t eq = s.find('=');
      while (eq != std::string::npos && eq + 1 < s.size() && s[eq + 1] == '=') eq = s.find('=', eq + 2);
      if (eq == std::string::npos) {
        const std::string dm = didYouMean(word);
        b.diag(col0, std::max<int>(1, static_cast<int>(word.size())), "expected name = formula, or a statement",
               dm.empty() ? "if, else, repeat, add(...), let, var, stop" : "did you mean '" + dm + "'?");
        continue;
      }
      const std::string nm = trim(s.substr(0, eq));
      int slot = -1;
      if (nm.rfind("note.", 0) == 0 && isIdent(nm)) {
        out.usesV2 = true;
        slot = b.slotOf(nm);
        if (slot < 0) {
          if (static_cast<int>(out.noteVarSlots.size()) >= kNoteVars) {
            b.diag(col0, static_cast<int>(nm.size()), "too many note variables", "at most 8");
            continue;
          }
          slot = b.declare(nm);
          out.noteVarSlots.push_back(slot);
        }
      } else {
        slot = b.slotOf(nm);
        const bool writable = slot >= 0 && (slot < SKnobA || slot >= SFixedCount);
        if (!writable) {
          std::vector<std::string> outs(std::begin(kOutputs), std::end(kOutputs));
          for (int i = SFixedCount; i < out.slots; ++i) outs.push_back(out.names[static_cast<size_t>(i)]);
          const std::string dm = slot >= 0 ? "" : didYouMean(nm, outs);
          b.diag(col0, std::max<int>(1, static_cast<int>(nm.size())), slot >= 0 ? "'" + nm + "' can be read but not set" : "unknown name '" + nm + "'",
                 dm.empty() ? (slot >= 0 ? "" : "declare it with let or var") : "did you mean '" + dm + "'?");
          continue;
        }
        if (!(slot == SPitch || slot == SVel || slot == SVelocity || slot == SPlay)) out.usesV2 = true;
      }
      const int ei = b.expr(s.substr(eq + 1), static_cast<int>(f + eq) + 1);
      if (ei < 0) continue;
      Stmt& st = b.emit(OpSet);
      st.slot = static_cast<int16_t>(slot);
      st.expr = ei;
    }
  }
  b.line = std::max(1, b.line);
  b.endBlock();
  if (out.sites > kSites) {
    Diagnostic d;
    d.line = 1, d.message = "too many random, walk, count and hold calls (at most 256)";
    out.diags.push_back(d);
    if (out.error.empty()) out.error = "line 1: " + d.message;
  }
  if (out.siteSeed.size() < static_cast<size_t>(out.sites)) out.siteSeed.resize(static_cast<size_t>(out.sites));
  if (out.title.empty())
    for (const auto& d : out.diags) (void)d;
}

}  // namespace

// ---------------------------------------------------------------- symbols
const std::vector<Symbol>& symbols() {
  static const std::vector<Symbol> v = {
      // outputs
      {"pitch", "pitch", "the note's pitch (MIDI number); set it to move the note", Symbol::Output},
      {"velocity", "velocity", "how hard the note plays, 0..1 (vel is the same)", Symbol::Output},
      {"vel", "vel", "how hard the note plays, 0..1", Symbol::Output},
      {"play", "play", "0 drops the note, 1 plays it", Symbol::Output},
      {"length", "length", "beats; the note ends on its own (on release: how long it was held)", Symbol::Output},
      {"delay", "delay", "beats to wait before the note starts (up to 4 bars)", Symbol::Output},
      {"pan", "pan", "-1 left .. 1 right", Symbol::Output},
      {"release", "release", "release velocity 0..1", Symbol::Output},
      {"modx", "modx", "note modulation X 0..1", Symbol::Output},
      {"mody", "mody", "note modulation Y 0..1", Symbol::Output},
      {"fine", "fine", "fine pitch in semitones", Symbol::Output},
      {"color", "color", "the note colour group 0..15", Symbol::Output},
      {"target", "target", "0 this channel, 1..8 the routing targets", Symbol::Output},
      {"chance", "chance", "0..1: how likely the note plays", Symbol::Output},
      {"add", "add(pitch, vel, delay = 0, length = 0, pan = 0, target = 0)", "adds a note (up to 16 per event)", Symbol::Output},
      // inputs
      {"beat", "beat", "song position in beats", Symbol::Input},
      {"bar", "bar", "the bar (0 is the first)", Symbol::Input},
      {"beatpos", "beatpos", "0..1 within the beat", Symbol::Input},
      {"step16", "step16", "0..15: the sixteenth within the bar", Symbol::Input},
      {"tempo", "tempo", "beats per minute", Symbol::Input},
      {"playing", "playing", "1 while the transport plays", Symbol::Input},
      {"t", "t", "seconds on the processor's clock", Symbol::Input},
      {"n", "n", "notes seen since the start", Symbol::Input},
      {"interval", "interval", "pitch - last.pitch", Symbol::Input},
      {"since", "since", "beats since the last note", Symbol::Input},
      {"id", "id", "the note's id", Symbol::Input},
      {"last.pitch", "last.pitch", "the previous note's pitch", Symbol::Input},
      {"last.vel", "last.vel", "the previous note's velocity", Symbol::Input},
      {"last.beat", "last.beat", "the previous note's beat", Symbol::Input},
      // functions
      {"snap", "snap(p)", "nearest note of the scale", Symbol::Function},
      {"snapup", "snapup(p)", "the scale note at or above p", Symbol::Function},
      {"snapdown", "snapdown(p)", "the scale note at or below p", Symbol::Function},
      {"inscale", "inscale(p)", "1 when p is in the scale", Symbol::Function},
      {"degree", "degree(p)", "scale degree of p, 0 = the root", Symbol::Function},
      {"fromdegree", "fromdegree(d, oct)", "the note of degree d in octave oct (default 4)", Symbol::Function},
      {"pc", "pc(p)", "pitch class 0..11 (C = 0)", Symbol::Function},
      {"oct", "oct(p)", "octave (C4 = 4)", Symbol::Function},
      {"transpose", "transpose(p, steps)", "moves p by scale steps", Symbol::Function},
      {"nearest", "nearest(p, a, b, ...)", "the value closest to p", Symbol::Function},
      {"chord", "chord(name, i)", "the i-th interval of a chord (major, minor, dom7, maj7, min7, sus2, sus4, ...)", Symbol::Function},
      {"chordsize", "chordsize(name)", "how many notes the chord has", Symbol::Function},
      {"diatonic", "diatonic(p, i, k)", "the i-th note of a k-note chord on p in the scale", Symbol::Function},
      {"every", "every(div)", "1 when the note is on the grid of div beats", Symbol::Function},
      {"swing", "swing(amount)", "a delay that swings the off-beat eighths", Symbol::Function},
      {"phase", "phase(div)", "0..1 within a cycle of div beats", Symbol::Function},
      {"euclid", "euclid(k, n, step)", "1 when step is one of k hits spread over n steps", Symbol::Function},
      {"rand", "rand()", "0..1 at random (rand(seed): a fixed value per seed)", Symbol::Function},
      {"randint", "randint(lo, hi)", "a whole number from lo to hi", Symbol::Function},
      {"gauss", "gauss(mean, sd)", "a bell-curve random value", Symbol::Function},
      {"choose", "choose(x, y, ...)", "one of the values at random", Symbol::Function},
      {"chance", "chance(p)", "1 with probability p", Symbol::Function},
      {"walk", "walk(step)", "a random walk (its own memory per call)", Symbol::Function},
      {"shuffle", "shuffle(i, n)", "the i-th of 0..n-1 in a shuffled order", Symbol::Function},
      {"count", "count(k)", "0, 1, ... k-1, then again (its own counter per call)", Symbol::Function},
      {"toggle", "toggle()", "0, 1, 0, 1 ... (its own state per call)", Symbol::Function},
      {"hold", "hold(x)", "x, kept until the next note", Symbol::Function},
      {"held", "held()", "keys down now", Symbol::Function},
      {"heldnote", "heldnote(i)", "the i-th key down, lowest first", Symbol::Function},
      {"lowest", "lowest()", "the lowest key down", Symbol::Function},
      {"highest", "highest()", "the highest key down", Symbol::Function},
      // keywords
      {"on note", "on note", "runs for every note-on (the default block)", Symbol::Keyword},
      {"on release", "on release", "runs for every note-off", Symbol::Keyword},
      {"on start", "on start", "runs when the transport starts", Symbol::Keyword},
      {"every", "every 1/16", "runs on the song grid while playing (add free: always)", Symbol::Keyword},
      {"if", "if cond", "the indented lines run when cond is not 0", Symbol::Keyword},
      {"else", "else", "the indented lines run otherwise", Symbol::Keyword},
      {"repeat", "repeat n as i", "runs the indented lines n times (up to 16)", Symbol::Keyword},
      {"let", "let x = 0", "a name for this event", Symbol::Keyword},
      {"var", "var x = 0", "a name kept between events", Symbol::Keyword},
      {"stop", "stop", "ends the event", Symbol::Keyword},
      {"knob", "knob a \"Name\" 0..1 = 0.5", "names a knob and its range", Symbol::Keyword},
      {"scale", "scale A minor", "the scale snap() and friends use", Symbol::Keyword},
      {"seed", "seed 1", "repeatable randomness", Symbol::Keyword},
      {"title", "title \"...\"", "the script's title", Symbol::Keyword},
  };
  return v;
}

std::vector<LineTok> colourLine(const std::string& line) {
  std::vector<LineTok> out;
  const bool heading = trim(line).rfind("##", 0) == 0;
  for (const auto& t : Expr::tokenize(line, true)) {
    Tok k = TNone;
    switch (t.kind) {
      case Expr::TkNumber:
      case Expr::TkTime: k = TNumber; break;
      case Expr::TkNote: k = TNote; break;
      case Expr::TkString: k = TString; break;
      case Expr::TkComment: k = heading ? THeading : TComment; break;
      case Expr::TkFunction: {
        const std::string w = line.substr(static_cast<size_t>(t.from), static_cast<size_t>(t.to - t.from));
        k = w == "add" ? TOutput : TFunction;
        break;
      }
      case Expr::TkName: {
        const std::string w = line.substr(static_cast<size_t>(t.from), static_cast<size_t>(t.to - t.from));
        bool kw = false;
        for (const char* q : kKeywords) kw = kw || w == q;
        k = kw ? TKeyword : isOutput(w) ? TOutput : TName;
        break;
      }
      default: k = TNone; break;
    }
    if (k != TNone) out.push_back({k, t.from, t.to});
  }
  return out;
}

// ---------------------------------------------------------------- examples
const std::vector<Example>& examples() {
  static const std::vector<Example> v = {
      {"Humanize", "small random changes to timing and level",
       "# Humanize\n# needs Note Script 2\nknob a \"Timing\" 0..1 = 0.3\nknob b \"Level\" 0..1 = 0.3\n\non note\n  delay = a * rand() * 1/32\n"
       "  velocity = vel * (1 - b * 0.5 * rand())\n"},
      {"Strum", "each key of a chord starts a little later",
       "# Strum\n# needs Note Script 2\nknob a \"Spread\" 0..1 = 0.4\n\non note\n  # notes that arrive together are spread out by how many keys are down\n"
       "  delay = (held() - 1) * a * 1/32\n"},
      {"Echo", "fading repeats of every note",
       "# Echo\n# needs Note Script 2\nknob a \"Echoes\" 0..4 = 2\nknob b \"Decay\" 0..1 = 0.6\n\non note\n  repeat round(a) as i\n"
       "    add(pitch, vel * b ^ (i + 1), delay = (i + 1) * 1/8, length = 1/16)\n"},
      {"Scale lock", "every key lands in the scale",
       "# Scale lock\n# needs Note Script 2\nscale C major\n\non note\n  pitch = snap(pitch)\n"},
      {"Chance drums", "each hit plays with a chance",
       "# Chance drums\n# needs Note Script 2\nknob a \"Chance\" 0..1 = 0.75\nseed 7\n\non note\n  # downbeats always play\n  if beatpos > 0.01\n    chance = a\n"},
      {"Ratchet", "fast repeats of each note",
       "# Ratchet\n# needs Note Script 2\nknob a \"Hits\" 1..8 = 3\n\non note\n  length = 1/32\n  repeat round(a) - 1 as i\n"
       "    add(pitch, vel * 0.8, delay = (i + 1) * 1/32, length = 1/32)\n"},
      {"Euclid gate", "lets through notes on a spread rhythm",
       "# Euclid gate\n# needs Note Script 2\nknob a \"Hits\" 1..16 = 5\n\non note\n  play = euclid(round(a), 16, step16)\n"},
      {"Chord from key", "builds a scale chord on each key",
       "# Chord from key\n# needs Note Script 2\nscale A minor\nknob a \"Notes\" 2..5 = 3\n\non note\n  pitch = snap(pitch)\n  repeat round(a) - 1 as i\n"
       "    add(diatonic(pitch, i + 1, round(a)), vel * 0.85)\n"},
      {"Random walk", "the pitch wanders around the key",
       "# Random walk\n# needs Note Script 2\nscale D dorian\nknob a \"Range\" 0..12 = 5\nseed 3\n\non note\n"
       "  pitch = snap(pitch + round(walk(0.3) * a))\n"},
      {"Accent by beat", "louder on the beat, softer between",
       "# Accent by beat\n# needs Note Script 2\nknob a \"Accent\" 0..1 = 0.5\n\non note\n  if beatpos < 0.01\n    velocity = min(1, vel * (1 + a * 0.5))\n"
       "  else\n    velocity = vel * (1 - a * 0.4)\n"},
  };
  return v;
}

}  // namespace gl::packs::modulation::ns
