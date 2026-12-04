// Gridline — "modulation" pack: Note Script 2 (gl.notescript). The compiler front end (UI thread) turns a script
// into an immutable Program: flat statements over Expr formulas, three entry points (note, release, clock) and a
// start block, the knob lines, the scale, the seed. A script that is today's three-formula kind (no blocks, no
// headers, only pitch / velocity / vel / play lines that compile as they always did) is compiled the old way and
// runs exactly as before. The engine (NoteScriptFx) runs a Program with fixed storage only.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>
#include "../../core/Expr.h"

namespace gl::packs::modulation::ns {

// ---- limits (the engine's fixed storage)
inline constexpr int kVarSlots = 64;       // `var` values kept between events
inline constexpr int kSites = 256;         // per-call-site state (walk, count, hold, toggle, seeded rand)
inline constexpr int kSounding = 128;      // notes sounding, each with its note variables
inline constexpr int kNoteVars = 8;
inline constexpr int kPending = 512;       // delayed adds and the note-offs of notes with a length
inline constexpr int kAddsPerEvent = 16;
inline constexpr int kRepeatMax = 16;
inline constexpr int kOpsPerEvent = 2048;
inline constexpr int kOpsPerBlock = 16384;
inline constexpr int kKnobs = 8;           // a..h
inline constexpr int kMaxScriptBytes = 64 * 1024;

// ---- the variable array every formula reads (one double each)
enum Slot : int {
  // the note (inputs and outputs)
  SPitch, SVel, SVelocity, SPlay, SLength, SDelay, SPan, SRelease, SModX, SModY, SFine, SColor, STarget, SChance,
  // knobs (display range)
  SKnobA, SKnobB, SKnobC, SKnobD, SKnobE, SKnobF, SKnobG, SKnobH,
  // time and the event
  SBeat, ST, SN, SBar, SBeatPos, SStep16, STempo, SPlaying, SInterval, SSince, SId, SLastPitch, SLastVel, SLastBeat,
  SFixedCount  // then: let / var / note.<name> / repeat counters, in the order the script declares them
};
inline constexpr int kMaxSlots = SFixedCount + 96;

// The names of the fixed slots (index = Slot).
const std::vector<std::string>& fixedNames();

// ---- statements
enum Op : uint8_t {
  OpSet,         // slot = expr (an output, let, var or note variable)
  OpIfNot,       // if expr == 0 jump
  OpJump,        // jump
  OpRepeat,      // counter slot = 0, count = clamp(expr, 0, 16); when 0 jump past the matching OpLoop
  OpLoop,        // ++counter; if counter < count jump back to the body
  OpAdd,         // add a note: args (pitch, vel, delay, length, pan, target) are exprs (-1 = not given)
  OpStop,        // end the event
};
struct Stmt {
  Op op = OpSet;
  int16_t slot = -1;  // OpSet: the slot; OpRepeat / OpLoop: the counter slot
  int expr = -1;      // OpSet / OpIfNot / OpRepeat
  int jump = -1;      // OpIfNot / OpJump / OpRepeat (past the loop) / OpLoop (the body)
  int line = 0;       // 1-based source line
  int args[6] = {-1, -1, -1, -1, -1, -1};
  int16_t countSlot = -1;  // OpRepeat / OpLoop: where the loop count is kept
};
enum Entry { EnNote, EnRelease, EnClock, EnStart, EnCount };

struct Knob {
  std::string name;        // "" = the plain letter
  double lo = 0, hi = 1, def = 0.5;
  bool declared = false;
};

struct Diagnostic {
  int line = 0, col = 1, len = 1;  // 1-based; col / len in bytes of the line
  std::string message, hint;
  bool warning = false;
};

struct Program {
  bool legacy = true;                     // today's three formulas (pitch / velocity / play), run the old way
  Expr pitch, velocity, play;             // legacy
  std::vector<Expr> exprs;                // v2
  std::vector<Stmt> code;
  int entry[EnCount] = {-1, -1, -1, -1};  // first statement of each block (-1: none)
  double clockBeats = 0.25;               // `every <time>`
  bool clockFree = false;                 // `every ... free`: also while the transport is stopped
  int slots = SFixedCount;                // slots in use
  std::vector<std::string> names;         // the slots' names
  std::vector<int> varSlots;              // `var` slots (kept between events) and their initial formula
  std::vector<int> varInit;
  std::vector<int> noteVarSlots;          // note.<name> slots (at most kNoteVars), kept per sounding note
  std::vector<uint32_t> siteSeed;         // per call site: the seeded stream's start (seed lines only)
  int sites = 0;
  bool seeded = false;
  uint32_t seed = 0;
  int scaleRoot = 0;
  unsigned scaleMask = 0xFFF;             // 0xFFF: no scale line (chromatic)
  std::string scaleName;
  std::string title;
  std::array<Knob, kKnobs> knobs{};
  bool usesV2 = false;                    // anything beyond today's three formulas (export approximates it)
  std::vector<Diagnostic> diags;          // every error and warning
  std::string error;                      // the first error as one line ("line N: ...")
};

// Compiles a script (body empty: the default script). Never throws; broken lines are reported and skipped.
void compile(const std::string& body, Program& out);

// ---- the editor's view of the language
struct Symbol {
  std::string name, signature, doc;
  enum Kind { Output, Input, Function, Keyword, Constant } kind;
};
const std::vector<Symbol>& symbols();
// Closest known name by edit distance ("" when none is close).
std::string didYouMean(const std::string& name, const std::vector<std::string>& extra = {});

// Syntax colours: a token kind per byte range of one line (from Expr::tokenize, with the language's keywords).
enum Tok : uint8_t { TNone, TKeyword, TOutput, TFunction, TNumber, TNote, TString, TComment, TName, THeading };
struct LineTok {
  Tok kind;
  int from, to;
};
std::vector<LineTok> colourLine(const std::string& line);

// The examples library (original scripts).
struct Example {
  const char* name;
  const char* what;
  const char* script;
};
const std::vector<Example>& examples();

// The marker comment new scripts carry (an older Gridline shows it with its error).
inline constexpr const char* kNeedsV2 = "# needs Note Script 2";

}  // namespace gl::packs::modulation::ns
