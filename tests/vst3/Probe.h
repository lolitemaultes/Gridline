// What the in-tree VST3 test processors saw last (exported as gridline_vst3_probe()).
#pragma once
#include "../NoteLog.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

struct GridlineVst3Probe {
  Steinberg::Vst::ProcessContext context{};
  bool hadContext = false;
  Steinberg::int32 processMode = -1;
  Steinberg::int32 blocks = 0;
  int views = 0;  // interfaces attached now (macOS; K-506: the gain's on every system with GRIDLINE_TEST_VST3_GUI)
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
  // K-506 (GRIDLINE_TEST_VST3_GUI + GRIDLINE_TEST_PLUGIN_FAULT=ui-...): the gain's misbehaving interface.
  int uiCalls = 0;             // times it made its wrong calls
  int uiSizeDepthMax = 0;      // deepest nesting of onSize / checkSizeConstraint (1: never called again from inside)
  int uiLastW = 0, uiLastH = 0;  // the last size the host set
  int uiAbsurdAnswers = 0;     // of its last five impossible sizes, how many the host said yes to
  int uiLateResizes = 0;       // resizes through a frame the host had taken back (ui-keep-frame)
  Steinberg::tresult uiLateResize = -1;  // the host's answer to the last one
  int uiMenusOffered = 0;      // the handler offered IComponentHandler3
};
