// Gridline — "modulation" pack: the Note Script engine (gl.notescript). Runs a compiled ns::Program on the audio
// thread with fixed storage only (no allocation, no locks, no I/O in process): the note table (sounding notes,
// their added notes and note variables), the pending queue (delayed notes and the ends of notes with a length),
// per-call-site state and the preview ring the open editor reads. A program of today's three formulas runs the
// old way, note for note as before.
#pragma once
#include <atomic>
#include <memory>
#include "../../engine/NoteFx.h"
#include "notescript.h"

namespace gl::packs::modulation {

// The compiled script in NoteFxAux::custom.
struct NoteScriptAux final : AuxData {
  ns::Program prog;
};

class NoteScriptFx final : public NoteFx {
 public:
  void process(const PluginState& s, const NoteFxAux& aux, const NoteFxContext& ctx, const NoteBuffer& in, NoteBuffer& out) override;
  void reset() override;
  int position() const override { return lastStep_; }

  // ---- the live preview: what came in and what went out (written here, read by the editor; single writer,
  // single reader, no locks). kind 0 in, 1 out; beat = song beat; len = beats (0: until its note-off).
  struct PreviewEv {
    uint8_t kind = 0;
    float beat = 0, pitch = 60, vel = 0.8f, len = 0;
  };
  static constexpr int kRing = 256;
  int readPreview(PreviewEv* dst, int max, uint32_t& cursor) const;
  // Set when a limit dropped something (too many notes, the step budget); the editor shows it and clears it.
  std::atomic<int> overflow{0};

  // Host callback (Expr): the language's functions over this engine's state.
  static double host(void* self, int fn, int site, const double* a, int argc);

 private:
  struct Sounding {
    bool used = false;
    uint32_t in = 0;
    float pitch = 60, vel = 0.8f;
    double startBeat = 0;
    int nOut = 0;
    uint32_t out[ns::kAddsPerEvent + 1] = {};
    int16_t target[ns::kAddsPerEvent + 1] = {};
    double vars[ns::kNoteVars] = {};
  };
  struct Pending {
    int64_t due = 0;  // processor clock (samples)
    NoteMsg msg;
  };
  void runLegacy(const NoteScriptAux& sa, const PluginState& s, const NoteFxContext& ctx, NoteMsg m, NoteBuffer& out);
  void runEvent(int entry, const NoteFxContext& ctx, int off, NoteMsg* note, Sounding* sd, NoteBuffer& out);
  void emitNote(const NoteFxContext& ctx, int off, NoteMsg m, double delayBeats, double lengthBeats, Sounding* sd, NoteBuffer& out, bool own);
  void queue(int64_t due, const NoteMsg& m);
  void flushPending(const NoteFxContext& ctx, int64_t until, NoteBuffer& out);
  void initProgram();
  void preview(uint8_t kind, double beat, float pitch, float vel, float len);
  double draw(int site);  // 0..1 from the call site's stream (seeded) or the shared one

  const ns::Program* prog_ = nullptr;
  const NoteScriptAux* progAux_ = nullptr;
  const NoteFxAux* aux_ = nullptr;
  double v_[ns::kMaxSlots] = {};
  double siteVal_[ns::kSites] = {};
  uint32_t siteRng_[ns::kSites] = {};
  Sounding sound_[ns::kSounding];
  Pending pend_[ns::kPending];
  int nPend_ = 0;
  int64_t clock_ = 0;
  uint64_t count_ = 0;
  uint32_t rng_ = 0xC0FFEEu;
  int opsBlock_ = 0;
  bool inNote_ = false;
  int addsLeft_ = 0;
  bool started_ = false, wasPlaying_ = false;
  double lastClockTick_ = -1;
  int64_t nextFree_ = -1;
  int lastStep_ = -1;
  double curBeat_ = 0;
  // the legacy drop ring (today's scripts)
  static constexpr int kDrop = 128;
  uint32_t dropped_[kDrop] = {};
  int dropN_ = 0;
  // preview ring
  PreviewEv ring_[kRing];
  std::atomic<uint32_t> ringHead_{0};
};

// Runs a compiled program over a phrase with no audio (the editor's test phrase): notes in (beat, pitch, vel,
// length in beats), what comes out (same form); deterministic for a seeded script.
struct PhraseNote {
  double beat = 0, len = 0.5;
  float pitch = 60, vel = 0.8f;
};
std::vector<PhraseNote> runPhrase(const PluginState& state, std::shared_ptr<const NoteScriptAux> aux, const std::vector<PhraseNote>& in,
                                  double tempo = 120.0, double beats = 8.0);

// A knob line's default ("knob a 2..5 = 3"): when a script replaces another, each knob whose line is new or
// changed (range or default) starts at its declared default; knobs whose line is unchanged keep their value.
// Returns the number of knobs set. `params` are the processor's values (0..1 each).
int applyKnobDefaults(const std::string& oldBody, const std::string& newBody, std::vector<float>& params);

}  // namespace gl::packs::modulation
