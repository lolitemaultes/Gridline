// Gridline — small math expression language (formula controller, link mapping
// formulas, note scripts). Compiled once on the UI thread into a flat stack
// program; evaluation is allocation-free and realtime-safe.
//
// Syntax:  numbers, variables (names given at compile time), pi, e,
//          + - * / % ^ (power, right-assoc), unary - + !, comparisons
//          < <= > >= == != (yield 0/1), && || (and/or), c ? a : b.
// Functions (case-insensitive):
//   sin cos tan asin acos atan atan2(y,x) sinh cosh tanh sqrt abs sign exp
//   log/ln log2 log10 pow(x,y) min(..) max(..) floor ceil round trunc frac
//   fmod/mod(x,y) clamp(x,lo,hi) lerp(a,b,t) step(edge,x) smoothstep(e0,e1,x)
//   if(c,a,b) saw(x) tri(x) sqr(x) pulse(x,w) wrap(x) fold(x) quant(x,n)
//   rand() rand(seed) deg(x) rad(x) tension(x,t) (bend 0..1 by t in -1..1)
// Waveforms take a phase in cycles and return 0..1 (saw ramps up, tri peaks at
// half a cycle, sqr is 1 for the first half). rand() draws a new value per
// evaluation from the caller's seeded state; rand(seed) is a fixed hash.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace gl {

class Expr {
 public:
  static constexpr int kMaxStack = 48;

  // Compiles `text`; variable i of `vars` is read from vars[i] at evaluation.
  // On failure returns false, leaves the expression empty (evaluates to 0)
  // and fills `err` with a readable message.
  bool compile(const std::string& text, const std::vector<std::string>& vars, std::string* err = nullptr);
  bool empty() const { return ops_.empty(); }
  // Realtime-safe evaluation. `rng` is the state for rand(); may be null (rand() = 0.5).
  double eval(const double* vars, uint32_t* rng = nullptr) const;

  // Extensions for a host language (Note Script 2), all optional. Host functions are called back at
  // evaluation with their id, a call-site number (unique per call in everything compiled with the same
  // `nextSite` counter) and the argument values; named constants are numbers; variable names may hold one
  // dot ("last.pitch"); `music` reads note names (C4, F#3, Bb2: MIDI numbers), a fraction of two whole
  // numbers as a note length in beats (1/16 = 0.25, dotted 1/8. = 0.75, triplet 1/8t = 1/3) and "<n> bars"
  // (beatsPerBar each). `errCol` receives the 1-based column of an error, `errLen` its length.
  struct HostFn {
    std::string name;
    int id = 0;
    int minArgs = 0, maxArgs = 0;  // maxArgs < 0: any number (up to the stack)
  };
  struct Options {
    const std::vector<HostFn>* fns = nullptr;
    const std::vector<std::pair<std::string, double>>* consts = nullptr;
    int* nextSite = nullptr;
    bool music = false;
    double beatsPerBar = 4.0;
    // rand() / rand(seed) are host function `randId` when >= 0 (so a host can give each call site a stream)
    int randId = -1;
  };
  using HostCall = double (*)(void* ctx, int fn, int site, const double* args, int argc);
  bool compile(const std::string& text, const std::vector<std::string>& vars, const Options& opt, std::string* err, int* errCol = nullptr,
               int* errLen = nullptr);
  double eval(const double* vars, uint32_t* rng, HostCall host, void* ctx) const;
  // The tokens of one line as the parser sees them (for syntax colours): kind and byte range.
  enum TokKind : uint8_t { TkNumber, TkName, TkFunction, TkOperator, TkNote, TkTime, TkComment, TkString, TkSpace, TkOther };
  struct Token {
    TokKind kind;
    int from, to;
  };
  static std::vector<Token> tokenize(const std::string& line, bool music);
  // The built-in function names (for completion).
  static std::vector<std::string> builtinFunctions();
  // Number of variables the expression was compiled against.
  size_t varCount() const { return nvars_; }
  // True when the expression reads variable i.
  bool uses(size_t var) const;

  struct Op {
    uint8_t code = 0;
    uint8_t argc = 0;
    int index = 0;
    double value = 0;
  };

 private:
  std::vector<Op> ops_;
  size_t nvars_ = 0;
};

}  // namespace gl
