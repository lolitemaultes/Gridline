// What the in-tree CLAP test plugins saw last (exported as gridline_clap_probe()).
#pragma once
#include <atomic>
#include <thread>
#include <clap/clap.h>
#include "../NoteLog.h"

struct GridlineClapProbe {
  int transports = 0;
  clap_event_transport_t transport{};
  bool hadTransport = false;
  int renderMode = 0;      // last clap.render mode set
  double lastMod = 0;      // last PARAM_MOD amount on the synth's Gain
  int lastParamTime = -1;  // time of the last Level event (gain effect)
  int latencyRestarts = 0;
  uint32_t lastFrames = 0;
  int views = 0;  // interfaces attached now (macOS)
  // J-109: note-offs and channel-mode controllers the synth received.
  int noteOffs = 0;
  int allNotesOff = 0;  // CC 123 (any channel)
  int allSoundOff = 0;  // CC 120 (any channel)
  int sustainOff = 0;   // CC 64 = 0
  int chokes = 0, chokesAll = 0;  // K-567: note chokes, and those for every port, channel and key
  uint32_t soundOffChannels = 0;  // K-567: channels CC 120 came on (bit per channel)
  GridlineNoteLog notes;  // what the synth received
  GridlineNoteLog all;    // the same with controllers (key 1000 + 128 * number + value) and programs (100000 + program)
  // K-144: MPE: channels notes started on (bit per channel), the zone message (RPN 6 on
  // channel 0, -1 = none) and the bend range RPN 0 seen on channel 1 (-1 = none).
  uint32_t noteChannels = 0;
  int mpeZone = -1, mpeRange = -1;
  int rpnMsb[16] = {};
  // K-193: meter changes seen: each process call whose time signature differs from the one
  // before records its numerator and the transport position (beats) at its first sample.
  int tsigChanges = 0;
  int tsigNum[8] = {};
  double tsigBeats[8] = {};
  int lastTsig = 0;
  bool throwInProcess = false;  // K-9: process throws, as a bridge does when its other process is gone
  // K-99: per-note expression seen: the last pressure and brightness note expressions (-1 =
  // none), and the last channel pressure, CC 74 and poly aftertouch (with its channel) received.
  double exprPressure = -1, exprBrightness = -1;
  int chanPressure = -1, cc74 = -1, polyPressure = -1, exprChannel = -1;
  // K-506 (GRIDLINE_TEST_PLUGIN_FAULT=ui-...): the gain's misbehaving interface.
  int uiCalls = 0;          // times it made its wrong calls
  int uiSizeDepthMax = 0;   // deepest nesting of set_size / adjust_size (1: never called again from inside)
  int uiTicks = 0;          // times the gain's interface got its timer (GRIDLINE_TEST_GAIN_GUI, shown)
  int uiAbsurdAnswers = 0;  // of its last five impossible sizes, how many the host said yes to
  // K-321: the synth's calls that belong to the interface thread (init, activate, deactivate, destroy): how many
  // instances were made, and how many of the calls came from another thread than `uiThread` (set by a test).
  std::thread::id uiThread;
  std::atomic<int> made{0}, offUiThread{0};
  std::atomic<bool> hold{false};  // the synth's process does not return while set (a render that hangs)
};
