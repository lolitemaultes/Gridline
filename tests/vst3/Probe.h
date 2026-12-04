// What the in-tree VST3 test processors saw last (exported as gridline_vst3_probe()).
#pragma once
#include "../NoteLog.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

struct GridlineVst3Probe {
  Steinberg::Vst::ProcessContext context{};
  bool hadContext = false;
  Steinberg::int32 processMode = -1;
  Steinberg::int32 blocks = 0;
  int views = 0;  // interfaces attached now (macOS)
  GridlineNoteLog notes;  // what the synth received
  // GitHub #92: the gain effect's own view: its process calls, the last context and mode it got,
  // its last setupProcessing, and the latency changes it announced (0: from process(), 1: from
  // another thread, its interface's).
  Steinberg::int32 gainBlocks = 0;
  Steinberg::Vst::ProcessContext gainContext{};
  Steinberg::int32 gainMode = -1;
  double setupRate = 0;
  Steinberg::int32 setupMode = -1;
  int latencyRestarts[2] = {0, 0};
};
