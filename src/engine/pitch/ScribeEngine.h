// Gridline - Scribe engine versions (K-470 K1, k470-scribe-engine/PLAN.md 3.1): every Scribe keeps the analyser
// and the renderer it was made with, so an old project keeps its notes and its sound bit for bit; a newer engine is
// used only when the person asks for it ("Update the note engine", one undo step, edits carried over).
//
//   * The model records both: "ana" "ver" (the analyser) and "ana" "renderer" (absent = 1, every Scribe before 1.1).
//   * Analysis by version: the newest analyser is the live one (MelodicAnalysis.cpp); older ones are frozen copies
//     (FrozenEngines.h). A saved .glpitch is always used as it is; when it is missing it is made again with the
//     model's own version, never the newest. Analyser 1 existed in development builds only: it is re-made with 2.
//   * Rendering by version: RenderOptions::version picks the frozen renderer for an old model (CurveRender.h).
//   * Updating: the newest analysis of the same sound, and the old edits mapped onto its notes by time overlap (a new
//     note takes the edits of the old note it covers for at least half of that note's length); edits that find no
//     note are listed, never silently dropped.
// Plain C++; worker threads or the UI thread, never the audio thread.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "MelodicAnalysis.h"
#include "ScribeModel.h"

namespace gl::pitch {

// The analyser that makes an analysis of `version` again: itself when this build has it, analyser 2 for the
// development-only analyser 1 (and for 0, a model that never named one: the newest), 0 when it is newer than this
// build (it cannot be made here).
uint32_t analyserToRun(uint32_t version);
// The analysis by the analyser `version` (analyserToRun decides which); false when that version is unknown here,
// the input is unusable or the run was cancelled. `out.analyserVersion` tells which analyser made it.
bool analyseMelodicVersion(uint32_t version, const float* mono, int64_t n, double sampleRate, const MelodicSettings& s, MelodicAnalysis& out,
                           const std::function<void(float)>& progress = {}, const std::atomic<bool>* cancel = nullptr);

// K-470 K6, the analysis mode (MelodicSettings::mode): the analyser that makes an analysis of `version` in that mode
// (melodic: analyserToRun; chords and parts: the polyphonic analyser, 0 when `version` is newer than this build's),
// and the analysis itself. `out.mode` tells which mode made it.
uint32_t analyserToRun(uint32_t version, uint8_t mode);
bool analyseVersion(uint32_t version, const float* mono, int64_t n, double sampleRate, const MelodicSettings& s, MelodicAnalysis& out,
                    const std::function<void(float)>& progress = {}, const std::atomic<bool>* cancel = nullptr);

namespace scribe {

// The renderer a model's take is made with: its own (1 when it names none), the newest this build has when the
// model names a newer one.
uint32_t rendererFor(const Model& m);
// A seeded model whose analyser or renderer is older than this build's newest: "Update the note engine" applies.
bool engineOutdated(const Model& m);

struct EngineUpdate {
  Model model;                        // the updated model (the newest analysis, the edits carried over)
  std::vector<std::string> unmapped;  // ids of the old notes whose edits found no note
  int mapped = 0;                     // old notes with edits that found one
};
// The old model's edits on the notes of `fresh` (seeded with `freshRef`, which names the new analysis file and its
// versions). Per old note with edits: the new note it overlaps most, when the overlap is at least half the old
// note's length; one old note per new note (the larger overlap wins). Carried over: every edit field; a target
// pitch keeps its move from the sung centre, except a note placed exactly on a semitone of the model's tuning,
// which stays there; a note moved in time keeps where its ends sound; drawn curves keep their place in time. The
// scale, tuning and global wheels are kept. Deterministic.
EngineUpdate mapEdits(const Model& old, const MelodicAnalysis& fresh, const AnalysisRef& freshRef);

// K-470 K6: the analysis note behind a model's note: for a note seeded from the analysis ("a.<index>") that note; for a
// note made by an edit (split, drawn) the analysis note it overlaps most in time, nearest in pitch on a tie; null when
// none overlaps it.
const Note* analysisNote(const MelodicAnalysis& a, const NoteEdit& n);
// Its voice in a polyphonic analysis (0 = the lowest of the notes sounding with it), for drawing overlapping notes; -1
// for a melodic analysis or a note it has no note for.
int voiceOf(const MelodicAnalysis& a, const NoteEdit& n);

}  // namespace scribe
}  // namespace gl::pitch
