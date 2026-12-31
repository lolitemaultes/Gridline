// Gridline — application entry: SDL2 window + OpenGL 3 + Dear ImGui, audio
// device, default layout, typing keyboard, file drops.
#include "LayoutAudit.h"
#include "AuditStill.h"
#include "../core/SongLookup.h"
#include "ModLearn.h"
#include "../core/ClipLock.h"
#include "../core/Motion.h"  // K-475 A1
#include "../host/a11y/ScreenReader.h"  // K-475 A7
#include "ModRing.h"
#include "RecordSetupUi.h"
#include "PluginIcons.h"
#include "GraphDev.h"
#include "ClipEditor.h"
#include "../core/ThreadName.h"
#include "imgui_hooks/ImGuiItemHook.h"
#include "WarpWave.h"
#include "FreezeUi.h"
#include "CacheUi.h"
#include "DrumKitUi.h"
#include "FileDialogUi.h"
#include "HistoryTimelineUi.h"
#include "Look.h"
#include "MidiUi.h"
#include "Surfaces.h"
#include "SettingsPages.h"
#include "SnapMenu.h"
#include "SpeechUi.h"
#include "GamepadUi.h"
#include "GridlineVersion.h"
#include <SDL.h>
#include <SDL_opengl.h>
#include "SysWm.h"
#include "VideoDriver.h"
#include "KeyFocus.h"
#include "TextEvents.h"
#include "KeyRepeatPairs.h"
#include "EndlessDragUi.h"
#include "AudioRecordUi.h"
#include "MainWindowRole.h"
#include "../core/VideoDriverChoice.h"
#include "../core/ChromeOs.h"
#include "../core/LibraryCheck.h"  // K-478 L6
#include "../core/ClipWindow.h"
#if defined(_WIN32)
#include <shellapi.h>  // CommandLineToArgvW
#else
#include <fcntl.h>     // K-471 P6: the CJK fallback font mapped (open, mmap)
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <limits>
#include <cstring>
#include <cstdio>
#include <chrono>
#include <cstdlib>
#include <thread>
#include <csignal>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>
#if defined(__GLIBC__)
#include <execinfo.h>
#include <pthread.h>
#include <csignal>
#include <exception>
#endif
#if !defined(_WIN32)
#include <signal.h>  // (sigaction: SIGPIPE)
#include <stdlib.h>  // (getloadavg)
#include <time.h>    // (clock_gettime: a thread's processor time)
#endif
#include "../engine/ChannelIns.h"
#include "../engine/Sample.h"
#include "../engine/TimeStretch.h"
#include "DevSignal.h"
#include "FlpExportUi.h"
#include "GrooveUi.h"
#include "LfoUi.h"
#include "CurveUi.h"
#include "../core/Lfo.h"
#include "../packs/modulation/modulation_ui.h"
#include "../packs/seltmann/seltmann_ui.h"
#include "StageView.h"
#include "J59Ui.h"
#include "FrameProfile.h"
#include "FrameStats.h"
#include "McpUi.h"
#include "OscUi.h"
#include "ThemeSettings.h"
#include "DisplayConfirmUi.h"
#include "LiveResize.h"
#include "LiveTakes.h"
#include "Viewports.h"
#include "DragLog.h"
#include "../core/I18n.h"
#include "../core/HistoryTimeline.h"
#include "../core/KeyCaps.h"
#include "../core/Platform.h"
#include "../core/UiScale.h"
#include "AlignAudit.h"
#include "HeaderAudit.h"
#include "GsfLive.h"
#include "GsfControls.h"
#include "GsfCanvas.h"
#include "GsfParts.h"
#include "HelpCard.h"
#include "HelpWindow.h"
#include "HelpDev.h"
#include "IdSweep.h"
#include "AppIcon.h"
#include "AudioDriver.h"
#include "AudioNames.h"
#include "WindowFrame.h"
#include "MacroUi.h"
#include "HostedUi.h"
#include "PluginFavsUi.h"
#include "../host/HostedPlugins.h"
#include "../host/SafeMode.h"
#include "../host/audio/AsioHost.h"
#include "../host/audio/DeviceRender.h"
#include "../host/audio/JackApi.h"
#include "../host/audio/JackCore.h"
#include "../host/audio/JackFake.h"
#include "../host/audio/JackHost.h"
#include "../host/PluginPrefs.h"
#include "../host/vst3/Vst3Scan.h"
#include "../host/ui/NativeView.h"
#include "../collab/Hub.h"
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_impl_opengl3.h"
#include "../../third_party/imgui/imgui_impl_sdl2.h"
#include "../../third_party/imgui/imgui_internal.h"
#include <cfloat>
#include <climits>
#include <stdexcept>
#include "../core/ClipSources.h"
#include "../core/NoteBend.h"
#include "../core/TrackModes.h"
#include "../core/TrackOrder.h"
#include "../core/MenuParity.h"
#include "ClipGridShared.h"
#include "SessionRecord.h"
#include "../core/Project.h"
#include "../core/Workspace.h"
#include "../packs/PacksUi.h"
#include "DialogLayout.h"
#include "ExportUi.h"
#include "RenderSheetUi.h"
#include "GlEpoch.h"
#include "GlRecovery.h"
#include <fstream>
#include <sstream>
#include "../core/WindowPlacement.h"
#include "../core/Log.h"
#include "DevStress.h"
#include "StemsUi.h"
#include "ClipToolsUi.h"
#include "SampleToMidiUi.h"
#include "TrackReceiptUi.h"
#include "../core/MidiFile.h"
#include "Keys.h"
#include "KeysSdl.h"
#include "KeyGlide.h"
#include "App.h"
#include "CaptureUi.h"
#include "FlkeyUi.h"
#include "../core/RackSelect.h"
#include "../core/RemoteFs.h"
#include "../core/SetupTour.h"
#include "../core/SingleInstance.h"
#include "../core/SurroundOps.h"
#include "SetupWizardUi.h"
#include "GuidedTourUi.h"
#include "WindowActivate.h"
#include "WindowRaise.h"
#include "ChordStampUi.h"
#include "FitChordsUi.h"
#include "HarmonyUi.h"
#include "../core/SongTools.h"
#include "MelodyUi.h"
#include "../core/Meter.h"
#include "LinuxGestures.h"
#include "ForeignGl.h"
#include "CollabUi.h"
#include "PluginUI.h"
#include "PreviewPanel.h"
#include "PreviewPlayer.h"
#include "EditorZoomUi.h"
#include "ToggleLog.h"
#include "InkAudit.h"
#include "OpenDocuments.h"
#include "../core/EditorZoom.h"
#include "AutomationEditor.h"
#include "BrowserUi.h"
#include "CommandPaletteUi.h"
#include "ContextMenus.h"
#include "../core/NoteTools.h"
#include "EditTools.h"
#include "J31Ui.h"
#include "ChordEditorUi.h"
#include "MenuParityUi.h"
#include "ScriptUi.h"
#include "Theme.h"
#include "Widgets.h"
#include "KnobKinds.h"
#include "MidiArm.h"
#include "MidiBackend.h"
#include "RecordRowsUi.h"
#include "CompVersionsUi.h"
#include "Windows.h"
#include "MixCheckUi.h"
#include "RecordMoreUi.h"
#include "TrackModeUi.h"
#include "TrackPlusUi.h"
#include "ChopUi.h"
#include "RecordSpillUi.h"
#include "CrashUi.h"
#include "UndoUi.h"
#include "VersionsUi.h"
#include "../core/RecordSpill.h"
#include "../core/Versions.h"
#include "../core/Crash.h"
#include "../core/HeldFeatures.h"
#include "ScoreGlyphs.h"
#include "SheetMusicUi.h"
#include "TextSigns.h"
#include "../core/Settings.h"
#include "Shell.h"
#include "LayoutPresets.h"
#include "LayoutReport.h"
#include "LayoutShellUi.h"
#include "WorkspacesUi.h"
#include "XmExportUi.h"
#include "DockPlanUi.h"
#include "ZoneKeysUi.h"
#include "ToolbarUi.h"
#include "../core/LayoutHomes.h"
#include "ClipGridView.h"
#include "TransportShared.h"
#include "PadsView.h"
#include "icons/IconTexture.h"
#include "icons/Prewarm.h"
#include "LayoutStyleUi.h"
#include "HostedBodies.h"
#include "LayoutParts.h"
#include "TrackerEditors.h"
#include "TrackerView.h"
#include "MenuTreeUi.h"
#include "NoteRefs.h"
#include "MixerHideUi.h"
#include "SystemMenu.h"
#include "LookChrome.h"
#include "SmoothScrollUi.h"
#include "TrackpadGestureUi.h"
#include "DragOut.h"
#include "ExternalDragUi.h"
#include "SuiteUi.h"
#include "LauncherUi.h"
#include "IdlePace.h"
#include "CpuReport.h"
#include "PerfReport.h"
#include "UiWake.h"
#include "ChromeBanner.h"
#include "ProjectLoadUi.h"
#include "ProgressUi.h"
#include "RecordCard.h"
#include "LocationsUi.h"  // K-358 R1
#include "RecordSetupsUi.h"  // K-358 R3
#include "UpdateUi.h"
#include "SplashUpdate.h"
#include "Splash.h"
#include "UrlImportUi.h"
#include "../host/net/Http.h"
#include "../core/SafeFs.h"
#include "../host/ui/QuietWindows.h"
#include "AraUi.h"
#include "../core/ClampSafe.h"
#include "A11yDev.h"
#include "A11yUi.h"
#include "A11yKeys.h"
#include "A11yGraphUi.h"
#include "A11yTree.h"  // K-475 A6
#include "A11yEditors.h"  // K-475 A8b

namespace fs = std::filesystem;
using namespace gl;
using namespace gl::shell;

// The usable area of the display the main window was last planned on (the "sdlwin show" dev line).
static SDL_Rect gPlannedIn{};

namespace {

SDL_AudioDeviceID gDevice = 0;
SDL_AudioDeviceID gInDevice = 0;  // capture (J-8)
uisound::Player* gUiSounds = nullptr;  // J-48: interface sounds, mixed after the master

// MIDI-1118: hidden and scripted runs (--hidden, --dev-input, --screenshot: tests and tools) open
// no system MIDI ports, so the user's keyboard or stray device traffic never reaches a test; tests
// inject MIDI through the dev commands instead. GRIDLINE_TEST_MIDI (any value: 1 opens the real
// devices, fail / hang simulate a broken service, fake lists stand-in devices that a dev command
// plugs in and out: MIDIHP-1119) brings the system MIDI service back.
bool systemMidiPorts(int argc, char** argv) {
  if (const char* t = std::getenv("GRIDLINE_TEST_MIDI"); t && *t) {
    return true;
  }
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--hidden" || arg == "--dev-input" || arg == "--screenshot") {
      return false;
    }
  }
  return true;
}

void initMidi(App& a, bool systemPorts) {
  a.midi = std::make_unique<MidiManager>(a.engine, systemPorts);
  a.midi->setPlayedLog(a.playedLog.get());  // K-479: before any input opens
  a.midi->load((fs::path(a.configDir()) / "midi.json").string());
  // The system MIDI service is asked on a background thread: it can hang or refuse, and then
  // Gridline starts without MIDI devices and keeps trying (Settings > MIDI says so). A working
  // service answers well within this wait, so its devices are open before the first frame.
  a.midi->scan();  // new devices are enabled with the next free port number (opened on the answer)
  a.midi->waitForService(0.5);
  a.loadControllerTemplates();
  a.publishMidi();
}

// J-217 dev checks: GRIDLINE_SYNTH_INPUT=1 replaces the capture device with a
// generated stereo input (never a microphone), pushed from the output callback
// so it runs in real time with the engine: a square wave (period 100 frames)
// whose amplitude alternates every second between 0.2 and 0.7.
std::atomic<bool> gSynthInput{false};
void pushSynthInput(AudioEngine& eng, int frames) {
  static int64_t pos = 0;
  static float buf[2 * 1024];
  const double sr = eng.sampleRate() > 0 ? eng.sampleRate() : 48000.0;
  for (int done = 0; done < frames;) {
    const int n = std::min(frames - done, 1024);
    for (int i = 0; i < n; ++i, ++pos) {
      const float amp = (static_cast<int64_t>(static_cast<double>(pos) / sr) % 2) == 0 ? 0.2f : 0.7f;
      const float v = (pos % 100) < 50 ? amp : -amp;
      buf[2 * i] = v, buf[2 * i + 1] = v;
    }
    eng.pushInput(buf, n);
    done += n;
  }
}

// K-123 (0.7.7) dev checks: GRIDLINE_LOOPBACK_INPUT=<frames> replaces the capture device with a
// simulated loopback cable (never a microphone): the output comes back as stereo In 1 - In 2 that
// many frames later, pushed from the output callback. For the latency check in the app.
std::atomic<int> gLoopbackFrames{0};
constexpr int kLoopbackRing = 1 << 16;  // frames (fixed: the callback never allocates)
float gLoopbackBuf[2 * kLoopbackRing] = {};
int64_t gLoopbackPos = 0;
void pushLoopbackInput(AudioEngine& eng, int frames) {
  const int d = std::clamp(gLoopbackFrames.load(std::memory_order_relaxed), 0, kLoopbackRing - 4096);
  static float chunk[2 * 1024];
  for (int done = 0; done < frames;) {
    const int n = std::min(frames - done, 1024);
    for (int i = 0; i < n; ++i) {
      const int64_t at = gLoopbackPos + done + i - d;
      const size_t k = static_cast<size_t>(((at % kLoopbackRing) + kLoopbackRing) % kLoopbackRing);
      chunk[2 * i] = at >= 0 ? gLoopbackBuf[2 * k] : 0.f;
      chunk[2 * i + 1] = at >= 0 ? gLoopbackBuf[2 * k + 1] : 0.f;
    }
    eng.pushInput(chunk, n);
    done += n;
  }
}
void keepLoopbackOutput(const float* out, int frames, int chans) {
  for (int i = 0; i < frames; ++i) {
    const auto k = static_cast<size_t>((gLoopbackPos + i) % kLoopbackRing);
    gLoopbackBuf[2 * k] = out[static_cast<size_t>(i) * static_cast<size_t>(chans)];
    gLoopbackBuf[2 * k + 1] = out[static_cast<size_t>(i) * static_cast<size_t>(chans) + 1];
  }
  gLoopbackPos += frames;
}

// J-218: development / tests: GRIDLINE_TEST_INPUT=<audio file> stands in for an input device
// (never a microphone): the file loops into the engine's device input as stereo In 1 - In 2,
// paced by the output callback. Only when no input device is chosen.
struct TestInput {
  std::vector<float> L, R;
  size_t pos = 0;
  float chunk[2 * 1024] = {};
};
std::atomic<TestInput*> gTestInput{nullptr};

void feedTestInput(AudioEngine* eng, int frames) {
  TestInput* ti = gTestInput.load(std::memory_order_acquire);
  if (!ti || ti->L.empty()) return;
  while (frames > 0) {
    const int k = std::min(frames, 1024);
    for (int i = 0; i < k; ++i) {
      ti->chunk[2 * i] = ti->L[ti->pos];
      ti->chunk[2 * i + 1] = ti->R[ti->pos];
      if (++ti->pos >= ti->L.size()) ti->pos = 0;
    }
    eng->pushInput(ti->chunk, k);
    frames -= k;
  }
}

// K-10 dev capture, --video-clock <fps>: no audio device; every frame advances the engine by exactly one
// video frame of samples on this thread, and the interface by 1/fps, so footage and meters are frame exact
// however long a frame takes to draw. With --video-out <file or fifo> each frame goes out as raw RGB
// (top row first); --video-cursor draws a pointer, which an off-screen frame otherwise lacks.
// K-480: --video-audio <file>: the main output's samples of the same frames, raw 32-bit float stereo at the engine's rate.
int gVideoFps = 0;
long long gVideoFrames = 0;
long long gVideoRemainder = 0;
bool gVideoKeepSound = false;     // --video-audio: gVideoSound has this frame's samples (written with its picture, by the frame loop)
std::vector<float> gVideoSound;
void videoClockStep(AudioEngine& eng) {
  gVideoSound.clear();
  static float block[2 * 256];
  gVideoRemainder += static_cast<long long>(eng.sampleRate());
  long long samples = gVideoRemainder / gVideoFps;
  gVideoRemainder %= gVideoFps;
  while (samples > 0) {
    const int k = static_cast<int>(std::min<long long>(samples, 256));
    eng.processInterleaved(block, k);
    if (gVideoKeepSound) gVideoSound.insert(gVideoSound.end(), block, block + 2 * k);
    samples -= k;
  }
  ++gVideoFrames;
}

// K-101 follow-up: the system audio device's channel count (2 unless Settings > Audio > Output
// channels asks for more: channels 3-4, 5-6, ... are then extra output pairs), and the main pair
// of a multichannel buffer for the interface sounds (sized when the device opens).
int gOutChannels = 2;
std::vector<float> gMainPairMix;

// K-142 (0.7.8 follow-up): how another thread wakes the sleeping interface loop (UiWake.h): an SDL
// event of its own (SDL_WaitEventTimeout returns for it; the loop skips it) and, on macOS, the run
// loop the wait sleeps in (frameClockSleep; nothing when the frame clock is not running).
constexpr Sint32 kUiWakeCode = 0x476C576B;
void wakeUiLoop() {
  SDL_Event e{};
  e.type = SDL_USEREVENT;
  e.user.code = kUiWakeCode;
  SDL_PushEvent(&e);
  host::native::frameClockWake();
}

// K-410: maps detached Gridline viewport native windows to their offset relative to the main window.
SDL_Window* gGestureMainWindow = nullptr;
bool gestureWindowOffset(void* nativeWindow, float& offX, float& offY, uint32_t& sdlWinId) {
  if (!nativeWindow || !gGestureMainWindow) return false;
  int mx = 0, my = 0;
  SDL_GetWindowPosition(gGestureMainWindow, &mx, &my);
  for (Uint32 id : viewports::windowIds()) {
    SDL_Window* w = SDL_GetWindowFromID(id);
    if (!w) continue;
    SDL_SysWMinfo wm{};
    SDL_VERSION(&wm.version);
    if (!SDL_GetWindowWMInfo(w, &wm)) continue;
    void* handle = nullptr;
#if defined(__APPLE__)
    if (wm.subsystem == SDL_SYSWM_COCOA) handle = static_cast<void*>(wm.info.cocoa.window);
#elif defined(_WIN32)
    if (wm.subsystem == SDL_SYSWM_WINDOWS) handle = static_cast<void*>(wm.info.win.window);
#endif
    if (handle == nativeWindow) {
      int wx = 0, wy = 0;
      SDL_GetWindowPosition(w, &wx, &wy);
      offX = static_cast<float>(wx - mx);
      offY = static_cast<float>(wy - my);
      sdlWinId = static_cast<uint32_t>(id);
      return true;
    }
  }
  return false;
}

void audioCallback(void* user, Uint8* stream, int len) {
  auto* eng = static_cast<AudioEngine*>(user);
  crash::noteAudioThread();  // K-39: which thread a report comes from (a relaxed store)
  static thread_local bool named = false;  // K-142: the device's thread, named once
  if (!named) gl::threads::setName("gl-audio"), uiwake::markRealtimeThread(), named = true;  // (K-142 follow-up: its pokes never wake)
  const cpureport::AudioCallbackScope cpuScope;  // K-142: counted (and timed, K-142z) only while a CPU report records
  if (crash::audioCrashRequested()) crash::crashNowForTest();
  const int chans = gOutChannels;
  const int frames = len / static_cast<int>(sizeof(float) * static_cast<size_t>(chans));
  const bool stats = fstats::enabled();
  const Uint64 t0 = stats ? SDL_GetPerformanceCounter() : 0;
  const bool loopbackSim = gLoopbackFrames.load(std::memory_order_relaxed) > 0;  // K-123 (0.7.7)
  if (gSynthInput) pushSynthInput(*eng, frames);
  else if (loopbackSim) pushLoopbackInput(*eng, frames);
  else feedTestInput(eng, frames);
  auto* out = reinterpret_cast<float*>(stream);
  if (chans <= 2) {
    eng->processInterleaved(out, frames);
    if (loopbackSim) keepLoopbackOutput(out, frames, 2);  // K-123: what the simulated cable carries back (the song only)
    // Interface sounds go on top of the finished output: outside the song mixer,
    // so they are never recorded, rendered or metered.
    if (gUiSounds) gUiSounds->mix(out, frames);
  } else {
    eng->processInterleaved(out, frames, chans);
    if (gUiSounds && 2 * static_cast<size_t>(frames) <= gMainPairMix.size()) {  // the main pair only
      float* m = gMainPairMix.data();
      const auto c = static_cast<size_t>(chans);
      for (size_t i = 0; i < static_cast<size_t>(frames); ++i) m[2 * i] = out[i * c], m[2 * i + 1] = out[i * c + 1];
      gUiSounds->mix(m, frames);
      for (size_t i = 0; i < static_cast<size_t>(frames); ++i) out[i * c] = m[2 * i], out[i * c + 1] = m[2 * i + 1];
    }
  }
  if (stats && eng->sampleRate() > 0)  // J-66 --frame-stats: blocks that missed their deadline
    fstats::audioBlock(static_cast<double>(SDL_GetPerformanceCounter() - t0) / static_cast<double>(SDL_GetPerformanceFrequency()),
                       static_cast<double>(frames) / eng->sampleRate());
}

std::atomic<int> gInStride{2};  // K-430: actual channel stride of the open SDL capture stream

void inputCallback(void* user, Uint8* stream, int len) {
  auto* eng = static_cast<AudioEngine*>(user);
  const int stride = std::max(1, gInStride.load(std::memory_order_acquire));
  const int bpf = static_cast<int>(sizeof(float)) * stride;
  if (len <= 0 || bpf <= 0) return;
  eng->pushInput(reinterpret_cast<const float*>(stream), len / bpf, stride);
}

// Capture device for mixer inputs (J-8, K-430). Opened only when an input device is
// chosen (Settings → Audio). Negotiates native channels/rate gracefully so mono USB mics
// and 48 kHz devices record cleanly into any project sample rate without starving.
void openAudioInput(App& a, int rate, int outFrames) {
  if (gInDevice) {
    SDL_CloseAudioDevice(gInDevice);
    gInDevice = 0;
  }
  a.audioInputDevices.clear();
  for (int i = 0, n = SDL_GetNumAudioDevices(1); i < n; ++i)
    if (const char* nm = SDL_GetAudioDeviceName(i, 1)) a.audioInputDevices.push_back(nm);
  a.audioInputLatency = 0;
  a.audioInputHwChannels = 0;
  a.audioInputReqChannels = 0;
  a.audioInputRate = rate;
  a.audioInputBuffer = 0;
  a.audioInputOutFrames = outFrames;
  a.audioInputOpenedAt = a.now;
  a.audioInputLiveDevice = false;
  a.audioInputStatus.clear();
  a.engine.setInputSampleRate(0.0);
  a.engine.setInputPrefill(0);
  gSynthInput = false;
  gLoopbackFrames = 0;
  if (const char* lb = std::getenv("GRIDLINE_LOOPBACK_INPUT"); lb && std::atoi(lb) > 0) {  // K-123 (0.7.7) dev checks
    a.audioInputDevice = "Loopback (simulated)";
    a.engine.setInputChannels(2);
    a.audioInputChannels = a.audioInputHwChannels = a.audioInputReqChannels = 2;
    a.audioInputLatency = outFrames;
    a.audioInputStatus = "Recording from a simulated loopback cable (development).";
    gLoopbackFrames = std::atoi(lb);
    return;
  }
  if (const char* synth = std::getenv("GRIDLINE_SYNTH_INPUT"); synth && *synth && *synth != '0') {  // J-217 dev checks
    a.audioInputDevice = "Synthetic input";
    a.engine.setInputChannels(2);
    a.audioInputChannels = a.audioInputHwChannels = a.audioInputReqChannels = 2;
    a.audioInputLatency = outFrames;
    a.audioInputStatus = "Recording from the synthetic input (development).";
    gSynthInput = true;
    return;
  }
  if (a.audioInputDevice.empty()) {
    a.engine.setInputChannels(0);
    if (const char* f = std::getenv("GRIDLINE_TEST_INPUT"); f && *f) {  // J-218 (see TestInput)
      static TestInput ti;
      gTestInput.store(nullptr, std::memory_order_release);
      ti.L.clear();
      ti.R.clear();
      ti.pos = 0;
      if (SamplePtr s = loadSample(f); s && s->frames() > 1 && rate > 0) {  // at the device's rate (linear)
        const std::vector<float> sr = s->right.vec();
        const double step = s->sampleRate / rate;
        const auto n = static_cast<size_t>(static_cast<double>(s->frames() - 1) / step);
        ti.L.resize(n);
        ti.R.resize(n);
        for (size_t i = 0; i < n; ++i) {
          const double x = static_cast<double>(i) * step;
          const auto k = static_cast<size_t>(x);
          const auto u = static_cast<float>(x - static_cast<double>(k));
          ti.L[i] = s->left[k] + (s->left[k + 1] - s->left[k]) * u;
          ti.R[i] = sr[k] + (sr[k + 1] - sr[k]) * u;
        }
      }
      if (!ti.L.empty()) {
        a.engine.setInputChannels(2);
        a.audioInputChannels = a.audioInputHwChannels = a.audioInputReqChannels = 2;
        a.audioInputStatus = "Recording from the test signal (GRIDLINE_TEST_INPUT).";
        gTestInput.store(&ti, std::memory_order_release);
      }
    }
    return;
  }
  gTestInput.store(nullptr, std::memory_order_release);
  const int want = std::clamp(static_cast<int>(a.settings.getNumber("audio.inputChannels")), 1, kMaxInputChannels);
  a.audioInputReqChannels = want;
  const char* name = a.audioInputDevice == "*" ? nullptr : a.audioInputDevice.c_str();
  // K-430: query hardware native spec where supported (SDL 2.0.16+) so mono USB microphones
  // (e.g. 1-ch 48 kHz devices) open cleanly instead of failing or forcing broken remixing.
  SDL_AudioSpec nativeSpec{};
  bool hasNative = false;
  if (!name) {
    hasNative = audiodriver::queryDefaultCaptureSpec(&nativeSpec);
  } else {
    for (int i = 0, n = static_cast<int>(a.audioInputDevices.size()); i < n; ++i) {
      if (a.audioInputDevices[static_cast<size_t>(i)] == a.audioInputDevice) {
        hasNative = audiodriver::queryCaptureDeviceSpec(i, &nativeSpec);
        break;
      }
    }
  }
  const int openCh = (hasNative && nativeSpec.channels > 0 && want > static_cast<int>(nativeSpec.channels))
                         ? static_cast<int>(nativeSpec.channels)
                         : want;
  const char* drv = SDL_GetCurrentAudioDriver();
  const bool isPulse = drv && std::strcmp(drv, "pulseaudio") == 0;
  // PulseAudio / pipewire-pulse rejects or falls back to large default fragments when fragsize
  // is ultra-tiny (e.g. 64 frames); requesting >= 256 frames keeps low-latency capture stable.
  const int minReqSamples = isPulse ? 256 : 128;
  const int reqSamples = std::clamp(std::max(minReqSamples, outFrames), 64, 4096);
  SDL_AudioSpec spec{}, have{};
  spec.freq = rate;
  spec.format = AUDIO_F32SYS;
  spec.channels = static_cast<Uint8>(openCh);
  spec.samples = static_cast<Uint16>(reqSamples);
  spec.callback = inputCallback;
  spec.userdata = &a.engine;
  audionames::applyStreamName(true);  // K-357: "Recording" in a PipeWire / PulseAudio patchbay
  const int allowFlags = SDL_AUDIO_ALLOW_SAMPLES_CHANGE | SDL_AUDIO_ALLOW_CHANNELS_CHANGE | SDL_AUDIO_ALLOW_FREQUENCY_CHANGE;
  gInDevice = SDL_OpenAudioDevice(name, 1, &spec, &have, allowFlags);
  if (!gInDevice && hasNative && (nativeSpec.freq > 0 || nativeSpec.channels > 0)) {
    // Retry at the device's own preferred rate and channel count.
    if (nativeSpec.freq > 0) spec.freq = nativeSpec.freq;
    if (nativeSpec.channels > 0) spec.channels = nativeSpec.channels;
    gInDevice = SDL_OpenAudioDevice(name, 1, &spec, &have, allowFlags);
  }
  if (!gInDevice && spec.channels != 1) {
    // Last fallback for mono-only hardware on backends without SDL_GetAudioDeviceSpec.
    spec.channels = 1;
    gInDevice = SDL_OpenAudioDevice(name, 1, &spec, &have, allowFlags);
  }
  char buf[320];
  if (!gInDevice) {
    a.engine.setInputChannels(0);
    std::snprintf(buf, sizeof buf, "No audio input: %s", SDL_GetError());
    a.audioInputStatus = buf;
    logging::warning("audio", std::string("capture open failed for ") + (name ? name : "default") + ": " + SDL_GetError());
    a.notify(a.audioInputStatus, true);
    return;
  }
  const int hwCh = std::max(1, static_cast<int>(have.channels));
  const int engCh = std::clamp(hwCh, 1, kMaxInputChannels);
  const int capRate = have.freq > 0 ? have.freq : rate;
  const int capBuf = std::max(1, static_cast<int>(have.samples));
  const int capBufOut = static_cast<int>(std::llround(static_cast<double>(capBuf) * static_cast<double>(std::max(1, rate)) / static_cast<double>(capRate)));
  const int initPrefill = std::max<int>({capBufOut, outFrames, 256});
  gInStride.store(hwCh, std::memory_order_release);
  a.engine.setInputChannels(engCh);
  a.engine.setInputSampleRate(static_cast<double>(capRate));
  a.engine.setInputPrefill(initPrefill);
  a.audioInputChannels = engCh;
  a.audioInputHwChannels = hwCh;
  a.audioInputRate = capRate;
  a.audioInputBuffer = capBuf;
  a.audioInputOutFrames = outFrames;
  a.audioInputOpenedAt = a.now;
  a.audioInputLiveDevice = true;
  // Capture buffer + jitter buffer, plus the output buffer the performer hears through.
  a.audioInputLatency = capBufOut + initPrefill + outFrames;
  const char* devLabel = name ? name : "the default input";
  if (capRate != rate) {
    std::snprintf(buf, sizeof buf, "Recording from %s: %d channel%s%s, %d Hz -> %d Hz, %d-frame buffer.", devLabel, hwCh, hwCh == 1 ? "" : "s",
                  hwCh == 1 ? " (mono)" : "", capRate, rate, capBuf);
  } else {
    std::snprintf(buf, sizeof buf, "Recording from %s: %d channel%s%s, %d Hz, %d-frame buffer.", devLabel, hwCh, hwCh == 1 ? "" : "s",
                  hwCh == 1 ? " (mono)" : "", capRate, capBuf);
  }
  a.audioInputStatus = buf;
  {
    char logBuf[384];
    std::snprintf(logBuf, sizeof logBuf, "capture open (%s): %s | req %d ch @ %d Hz (%d smp) -> got %d ch @ %d Hz (%d smp, prefill %d smp)",
                  drv ? drv : "unknown", devLabel, want, rate, reqSamples, hwCh, capRate, capBuf, initPrefill);
    logging::info("audio", logBuf);
  }
  SDL_PauseAudioDevice(gInDevice, 0);
}

// ---- K-6 / K-357: shared realtime render callback (ASIO on Windows, JACK / PipeWire on Linux) ----
// Fixed-size scratch buffers so neither ASIO nor dynamic-quantum JACK/PipeWire periods ever allocate
// or resize on the realtime audio thread.
struct DeviceRender {
  AudioEngine* eng = nullptr;
  const std::atomic<bool>* freewheel = nullptr;  // JACK freewheel: skip UI sounds and fstats
  float inter[kMaxInputChannels * AudioEngine::kMaxBlock] = {};
  float mix[2 * AudioEngine::kMaxBlock] = {};
  float monoR[AudioEngine::kMaxBlock] = {};
  int extraCount = 0;
  int extraMixer[asio::kMaxExtraOutputs] = {};
  int extraOut[asio::kMaxExtraOutputs] = {};  // index of the pair's left channel in out[]
  bool mono = false;
};

void deviceRender(void* user, const float* const* in, int nIn, float* const* out, int nOut, int frames) {
  auto* r = static_cast<DeviceRender*>(user);
  AudioEngine& eng = *r->eng;
  crash::noteAudioThread();
  static thread_local bool named = false;  // K-142: the driver's thread, named once; its pokes never wake
  if (!named) gl::threads::setName("gl-audio"), uiwake::markRealtimeThread(), named = true;
  const cpureport::AudioCallbackScope cpuScope;  // K-142, K-142z
  const bool freewheel = r->freewheel && r->freewheel->load(std::memory_order_relaxed);
  const AudioEngine::CallbackClock deadline(eng, freewheel ? 0 : frames);  // K-474: dropouts (freewheeling has no deadline)
  const bool stats = !freewheel && fstats::enabled();
  const Uint64 t0 = stats ? SDL_GetPerformanceCounter() : 0;
  const int inClamped = std::min(nIn, kMaxInputChannels);
  const bool hasOut = nOut > 0 && out && out[0] && (r->mono || (nOut >= 2 && out[1]));
  for (int done = 0; done < frames;) {
    const int n = std::min(AudioEngine::kMaxBlock, frames - done);
    if (inClamped > 0 && in) {
      float* x = r->inter;
      for (int c = 0; c < inClamped; ++c) {
        const float* src = in[c];
        if (src) {
          const float* s = src + done;
          for (int i = 0; i < n; ++i) x[static_cast<size_t>(i) * static_cast<size_t>(inClamped) + static_cast<size_t>(c)] = s[i];
        } else {
          for (int i = 0; i < n; ++i) x[static_cast<size_t>(i) * static_cast<size_t>(inClamped) + static_cast<size_t>(c)] = 0.f;
        }
      }
      eng.pushInput(x, n);
    } else if (gSynthInput) {
      pushSynthInput(eng, n);
    } else {
      feedTestInput(&eng, n);
    }
    if (hasOut) {
      float* L = out[0] + done;
      float* R = r->mono ? r->monoR : (out[1] + done);
      float* tl[asio::kMaxExtraOutputs];
      float* tr[asio::kMaxExtraOutputs];
      int validExtras = 0;
      for (int k = 0; k < r->extraCount && k < asio::kMaxExtraOutputs; ++k) {
        const int idx = r->extraOut[k];
        if (idx >= 0 && idx + 1 < nOut && out[idx] && out[idx + 1]) {
          tl[validExtras] = out[idx] + done;
          tr[validExtras] = out[idx + 1] + done;
          ++validExtras;
        } else {
          break;
        }
      }
      AudioEngine::OutputTaps taps;
      taps.count = validExtras;
      taps.mixer = r->extraMixer;
      taps.L = tl;
      taps.R = tr;
      eng.process(L, R, n, validExtras > 0 ? &taps : nullptr);
      if (gUiSounds && !freewheel) {  // interface sounds on top of the main pair only (never recorded or metered)
        float* m = r->mix;
        for (int i = 0; i < n; ++i) m[2 * i] = L[i], m[2 * i + 1] = R[i];
        gUiSounds->mix(m, n);
        for (int i = 0; i < n; ++i) L[i] = m[2 * i], R[i] = m[2 * i + 1];
      }
      if (r->mono)
        for (int i = 0; i < n; ++i) L[i] = 0.5f * (L[i] + R[i]);
    }
    done += n;
  }
  if (stats && eng.sampleRate() > 0)
    fstats::audioBlock(static_cast<double>(SDL_GetPerformanceCounter() - t0) / static_cast<double>(SDL_GetPerformanceFrequency()),
                       static_cast<double>(frames) / eng.sampleRate());
}

// ---- K-6: ASIO backend (Windows; the simulated drivers with GRIDLINE_FAKE_ASIO) ----
asio::Host gAsio;
DeviceRender gAsioRender;
bool gAsioActive = false;        // the engine runs on the ASIO driver
bool gAsioSkip = false;          // the next openAudio uses the system audio (the driver stopped)
bool gAsioFollowDriver = false;  // the driver asked for a reset: take its new preferred buffer
std::string gSdlInputDevice;     // the system input choice, kept while ASIO / JACK runs
int gAsioPreferred = 0;          // the driver's preferred buffer when it was opened
std::string gAsioPreferredOf;

void* nativeWindowHandle() {
#ifdef _WIN32
  if (SDL_Window* w = SDL_GL_GetCurrentWindow()) {
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (SDL_GetWindowWMInfo(w, &info) && info.subsystem == SDL_SYSWM_WINDOWS) return info.info.win.window;
  }
#endif
  return nullptr;
}

asio::Config asioConfig(const Settings& st) {
  asio::Config c;
  c.driver = st.getString("audio.asio.driver");
  c.buffer = static_cast<int>(st.getNumber("audio.asio.buffer"));
  c.rate = static_cast<int>(st.getNumber("audio.asio.sampleRate"));
  c.channels.inFirst = static_cast<int>(st.getNumber("audio.asio.inFirst"));
  c.channels.inCount = static_cast<int>(st.getNumber("audio.asio.inCount"));
  c.channels.outMain = static_cast<int>(st.getNumber("audio.asio.outMain"));
  c.channels.extras = asio::parseExtraOuts(st.getString("audio.asio.extraOuts"));
  return c;
}

void publishAsio(App& a) {
  App::AsioState& s = a.asio;
  const auto& d = gAsio.device();
  const auto& p = gAsio.plan();
  s.active = gAsioActive;
  s.driver = gAsioActive ? d.driver : "";
  s.numIn = d.numIn, s.numOut = d.numOut;
  s.inNames = d.inNames, s.outNames = d.outNames;
  s.bufferChoices = d.bufferChoices, s.rates = d.rates;
  s.minBuffer = d.buffers.minSize, s.maxBuffer = d.buffers.maxSize, s.preferredBuffer = d.buffers.preferred, s.granularity = d.buffers.granularity;
  s.buffer = gAsio.bufferFrames(), s.rate = gAsio.sampleRate();
  s.inLatency = gAsio.inputLatency(), s.outLatency = gAsio.outputLatency();
  s.inputs = static_cast<int>(p.inputs.size());
  s.inFirst = p.inputs.empty() ? 0 : p.inputs.front();
  s.mainOut = std::max(0, p.mainL);
  s.mono = p.mainL >= 0 && p.mainL == p.mainR;
  s.extraOuts = static_cast<int>(p.extras.size());
  s.format = p.mainL >= 0 && p.mainL < static_cast<int>(d.outTypes.size()) ? asio::formatName(d.outTypes[static_cast<size_t>(p.mainL)]) : "";
  s.outputReady = gAsio.usesOutputReady();
}

// Opens the chosen ASIO driver and starts the engine on it; false (and a.asio.error) on failure.
bool openAsio(App& a, int depth = 0) {
  Settings& st = a.settings;
  const asio::Config cfg = asioConfig(st);
  gAsioRender.eng = &a.engine;
  gAsioRender.freewheel = nullptr;
  std::string err;
  if (!gAsio.open(cfg, nativeWindowHandle(), deviceRender, &gAsioRender, &err)) {
    a.asio.error = err;
    gAsioFollowDriver = false;
    return false;
  }
  const auto& dev = gAsio.device();
  // A reset after the driver's own panel changed its buffer: follow the driver's new size.
  if (gAsioFollowDriver && depth == 0 && gAsioPreferredOf == dev.driver && gAsioPreferred > 0 && dev.buffers.preferred != gAsioPreferred &&
      static_cast<int>(st.getNumber("audio.asio.buffer")) != 0) {
    st.set("audio.asio.buffer", 0);
    gAsio.close();
    gAsioFollowDriver = false;
    return openAsio(a, 1);
  }
  gAsioFollowDriver = false;
  gAsioPreferred = dev.buffers.preferred, gAsioPreferredOf = dev.driver;
  const asio::ChannelPlan& plan = gAsio.plan();
  const int frames = gAsio.bufferFrames();
  const int nIn = static_cast<int>(plan.inputs.size());
  gAsioRender.mono = plan.mainL == plan.mainR;
  gAsioRender.extraCount = static_cast<int>(plan.extras.size());
  for (int k = 0; k < gAsioRender.extraCount; ++k) {
    gAsioRender.extraMixer[k] = plan.extras[static_cast<size_t>(k)].mixer;
    gAsioRender.extraOut[k] = plan.extraOut(k);
  }
  const int rate = gAsio.sampleRate();
  a.engine.setSampleRate(rate);  // the driver is not streaming yet
  gUiSounds = nullptr;
  if (!a.uiSoundsDisabled && !a.assetsDir.empty()) {
    a.loadSoundTheme(rate, true);
    gUiSounds = &a.uiSounds;
  }
  a.audioSampleRate = rate;
  a.audioBuffer = frames;
  a.audioInputStatus.clear();
  a.audioInputLatency = 0;
  gSynthInput = false;
  if (nIn > 0) {  // the driver's inputs feed the mixer's In 1.. (same callback: no jitter buffer)
    gTestInput.store(nullptr, std::memory_order_release);
    a.engine.setInputChannels(nIn);
    a.engine.setInputPrefill(0);
    a.audioInputDevice = "ASIO: " + dev.driver;
    a.audioInputChannels = nIn;
    // The driver's reported input and output latency: what a recording is moved earlier by.
    a.audioInputLatency = gAsio.inputLatency() + gAsio.outputLatency();
    char buf[256];
    const size_t first = static_cast<size_t>(plan.inputs.front());
    const std::string firstName = first < dev.inNames.size() && !dev.inNames[first].empty() ? dev.inNames[first] : "input " + std::to_string(first + 1);
    std::snprintf(buf, sizeof buf, "Recording from %s: %d input%s, In 1 is %s.", dev.driver.c_str(), nIn, nIn == 1 ? "" : "s", firstName.c_str());
    a.audioInputStatus = buf;
  }
  a.asio.error.clear();
  if (!gAsio.start(&err)) {
    gAsio.close();
    a.asio.error = err;
    return false;
  }
  gAsioActive = true;
  if (nIn == 0) {  // no driver inputs: the system input device (if one is chosen) feeds the mixer
    a.audioInputDevice = gSdlInputDevice;
    openAudioInput(a, rate, gAsio.outputLatency());
  }
  char buf[256];
  std::snprintf(buf, sizeof buf, "Running on the ASIO driver %s: %d Hz, %d-frame buffer, latency %d in / %d out.", dev.driver.c_str(), rate, frames,
                gAsio.inputLatency(), gAsio.outputLatency());
  a.audioStatus = buf;
  publishAsio(a);
  return true;
}

void closeAsio(App& a) {
  if (gAsio.isOpen()) gAsio.close();
  if (gAsioActive) {  // back to the system audio: its own settings again
    gAsioActive = false;
    if (a.audioInputDevice.rfind("ASIO: ", 0) == 0) a.audioInputDevice = gSdlInputDevice;
    a.audioSampleRate = static_cast<int>(a.settings.getNumber("audio.sampleRate"));
    a.audioBuffer = static_cast<int>(a.settings.getNumber("audio.bufferFrames"));
  }
  a.asio.active = false;
}

// UI thread, every frame: what the driver asked for (resets, latency changes, a stopped device).
void pollAsio(App& a) {
  if (a.asio.panelRequest) {
    a.asio.panelRequest = false;
    if (gAsioActive && !gAsio.controlPanel()) a.notify("This ASIO driver has no control panel.");
  }
  if (!gAsioActive) return;
  const int ev = gAsio.poll();
  if (ev & asio::Host::Latency) {
    if (a.audioInputDevice.rfind("ASIO: ", 0) == 0) a.audioInputLatency = gAsio.inputLatency() + gAsio.outputLatency();
    publishAsio(a);
  }
  if (ev & asio::Host::Stalled) {
    a.notify("The ASIO driver stopped delivering audio (was the device unplugged?). Using the system audio; choose the driver again to retry.", true);
    gAsioSkip = true;
    a.audioReopen = true;
    return;
  }
  // A new rate from the driver's own panel: the device's clock wins.
  if ((ev & asio::Host::RateChanged) && static_cast<int>(a.settings.getNumber("audio.asio.sampleRate")) != 0) a.settings.set("audio.asio.sampleRate", 0);
  if (ev & (asio::Host::Reset | asio::Host::Resync | asio::Host::RateChanged)) {
    gAsioFollowDriver = (ev & asio::Host::Reset) != 0;
    a.audioReopen = true;
  }
}

// ---- K-95: Windows WASAPI Exclusive backend (event-driven, MMCSS Pro Audio) ----
wasapi::ExclusiveHost gWasapi;
struct WasapiRender {
  AudioEngine* eng = nullptr;
  std::vector<float> mix;  // interleaved stereo scratch for UI sounds (sized on UI thread in openWasapi)
};
WasapiRender gWasapiRender;
int gWasapiAsked = 2;  // K-585: the outputs it was opened for

// K-585: the outputs Exclusive mode should have for the open project.
int wasapiOutputs(App& a) {
  return wasapi::exclusiveOutputs(a.doc.song().surround.layout != SurroundLayout::Off, static_cast<int>(a.settings.getNumber("audio.outputChannels")));
}

// K-585: more than two outputs, interleaved: as the shared device's callback.
void wasapiRenderMulti(void* user, float* out, int frames, int channels) {
  auto* r = static_cast<WasapiRender*>(user);
  AudioEngine& eng = *r->eng;
  crash::noteAudioThread();
  static thread_local bool named = false;
  if (!named) uiwake::markRealtimeThread(), named = true;
  const cpureport::AudioCallbackScope cpuScope;
  const bool stats = fstats::enabled();
  const Uint64 t0 = stats ? SDL_GetPerformanceCounter() : 0;
  if (gSynthInput) pushSynthInput(eng, frames);
  else feedTestInput(&eng, frames);
  eng.processInterleaved(out, frames, channels);  // (counts its own dropouts)
  if (gUiSounds && static_cast<size_t>(frames) * 2 <= r->mix.size()) {  // the main pair only
    float* m = r->mix.data();
    const auto c = static_cast<size_t>(channels);
    for (size_t i = 0; i < static_cast<size_t>(frames); ++i) m[2 * i] = out[i * c], m[2 * i + 1] = out[i * c + 1];
    gUiSounds->mix(m, frames);
    for (size_t i = 0; i < static_cast<size_t>(frames); ++i) out[i * c] = m[2 * i], out[i * c + 1] = m[2 * i + 1];
  }
  if (stats && eng.sampleRate() > 0)
    fstats::audioBlock(static_cast<double>(SDL_GetPerformanceCounter() - t0) / static_cast<double>(SDL_GetPerformanceFrequency()),
                       static_cast<double>(frames) / eng.sampleRate());
}
bool gWasapiActive = false;
bool gWasapiSkip = false;  // set if the exclusive endpoint was invalidated until the user toggles/reopens

void wasapiRender(void* user, float* outL, float* outR, int frames) {
  auto* r = static_cast<WasapiRender*>(user);
  AudioEngine& eng = *r->eng;
  crash::noteAudioThread();
  static thread_local bool named = false;  // its pokes never wake (uiwake), as the SDL callback's
  if (!named) uiwake::markRealtimeThread(), named = true;
  const cpureport::AudioCallbackScope cpuScope;
  const AudioEngine::CallbackClock deadline(eng, frames);  // K-474: dropouts
  const bool stats = fstats::enabled();
  const Uint64 t0 = stats ? SDL_GetPerformanceCounter() : 0;
  if (gSynthInput) pushSynthInput(eng, frames);
  else feedTestInput(&eng, frames);
  for (int done = 0; done < frames;) {
    const int n = std::min(AudioEngine::kMaxBlock, frames - done);
    eng.process(outL + done, outR + done, n);
    done += n;
  }
  if (gUiSounds && static_cast<size_t>(frames) * 2 <= r->mix.size()) {
    float* m = r->mix.data();
    for (int i = 0; i < frames; ++i) m[2 * i] = outL[i], m[2 * i + 1] = outR[i];
    gUiSounds->mix(m, frames);
    for (int i = 0; i < frames; ++i) outL[i] = m[2 * i], outR[i] = m[2 * i + 1];
  }
  if (stats && eng.sampleRate() > 0)
    fstats::audioBlock(static_cast<double>(SDL_GetPerformanceCounter() - t0) / static_cast<double>(SDL_GetPerformanceFrequency()),
                       static_cast<double>(frames) / eng.sampleRate());
}

std::string sdlDriverLabel(const char* drv) {
  if (!drv || !*drv) return "System audio (SDL)";
  const std::string d(drv);
  if (d == "coreaudio") return "CoreAudio (SDL)";
  if (d == "wasapi") return "WASAPI Shared (SDL)";
  if (d == "directsound") return "DirectSound (SDL)";
  if (d == "pipewire") return "PipeWire (SDL)";
  if (d == "pulseaudio") return "PulseAudio (SDL)";
  if (d == "alsa") return "ALSA (SDL)";
  if (d == "jack") return "JACK (SDL)";
  if (d == "sndio") return "sndio (SDL)";
  if (d == "dummy") return "Dummy (SDL)";
  return d + " (SDL)";
}

void closeWasapi() {
  if (gWasapi.isOpen()) gWasapi.close();
  gWasapiActive = false;
}

void pollWasapi(App& a) {
  if (!gWasapiActive) return;
  if (gWasapi.deviceLost()) {
    a.notify("WASAPI Exclusive device was disconnected or invalidated. Falling back to shared audio.", true);
    gWasapiSkip = true;
    a.audioReopen = true;
  } else if (wasapiOutputs(a) != gWasapiAsked && !a.engine.playing()) {  // K-585: surround switched on or off, or another project
    a.audioReopen = true;
  }
}

// ---- K-357: JACK / PipeWire audio backend (Linux; simulated server with GRIDLINE_FAKE_JACK) ----
jack::Host gJack;
jack::RetryWorker gJackRetry;
DeviceRender gJackRender;
bool gJackActive = false;
bool gJackSkip = false;
bool gJackHiddenRun = false;
const jack::Api* gJackApi = nullptr;
jack::Api gJackFakeApi;
std::vector<jack::Link> gJackReopenLinks;
std::vector<jack::Link> gJackLastLinks;
// The project's saved links that could not be made yet (their peer's program was not running): made
// when that peer appears, then forgotten. Links the user removed since are never made again.
std::vector<jack::Link> gJackPendingLinks;
std::string gJackAliasSig;

std::vector<jack::TrackInputRef> trackInputRefs(const Song& s) {
  std::vector<jack::TrackInputRef> refs;
  for (size_t i = 1; i < s.mixer.size(); ++i) {
    const MixerTrack& m = s.mixer[i];
    if (m.input >= 0) refs.push_back({mixerTrackName(s, i), m.input, m.inputStereo});
  }
  return refs;
}

std::string trackAliasSignature(const Song& s) {
  std::string sig;
  for (size_t i = 1; i < s.mixer.size(); ++i) {
    const MixerTrack& m = s.mixer[i];
    if (m.input >= 0) {
      sig += std::to_string(m.input) + (m.inputStereo ? "s:" : "m:") + mixerTrackName(s, i) + "|";
    }
  }
  return sig;
}

std::vector<jack::Link> songLinksToJack(const std::vector<Song::PortLink>& in) {
  std::vector<jack::Link> out;
  out.reserve(in.size());
  for (const auto& l : in) out.push_back({l.own, l.peer});
  return out;
}

const jack::Api* resolveJackApi(const Settings& st, std::string* err, bool* missing) {
  if (missing) *missing = false;
  if (jack::fakeEnabled()) {
    gJackFakeApi = jack::appFakeServer().api();
    return &gJackFakeApi;
  }
  const jack::Api* api = jack::loadApi(st.getString("audio.jack.library"), err);
  if (!api && missing) *missing = true;
  return api;
}

void publishJack(App& a) {
  App::JackState& s = a.jack;
  s.active = gJackActive;
  s.viaPipeWire = gJack.viaPipeWire();
  s.fake = gJack.isFake();
  s.clientName = gJackActive ? gJack.clientName() : "";
  s.rate = gJack.sampleRate();
  s.buffer = gJack.bufferFrames();
  s.inLatency = gJack.inputLatency();
  s.outLatency = gJack.outputLatency();
  s.xruns = gJack.xruns();
  s.inputs = static_cast<int>(gJack.plan().ins.size());
  s.outputs = static_cast<int>(gJack.plan().outs.size());
  s.extraPairs = std::max(0, (s.outputs - 2) / 2);
  s.inPorts.clear();
  s.outPorts.clear();
  s.extOutPorts.clear();
  s.extInPorts.clear();
  if (gJackActive) {
    gJackLastLinks.clear();
    for (const jack::PortInfo& pi : gJack.queryPorts()) {
      for (const std::string& peer : pi.connected) gJackLastLinks.push_back({pi.shortName, peer});
      App::JackPortView v{pi.shortName, pi.fullName, pi.alias, pi.input, pi.channel, pi.connected};
      if (pi.input)
        s.inPorts.push_back(std::move(v));
      else
        s.outPorts.push_back(std::move(v));
    }
    s.extOutPorts = gJack.listExternalPorts(true);
    s.extInPorts = gJack.listExternalPorts(false);
    jack::StatusInfo st{s.clientName, s.viaPipeWire, s.fake, s.rate, s.buffer, s.inputs, s.outputs, s.inLatency, s.outLatency, s.xruns};
    a.audioStatus = jack::formatStatusLine(st);
  }
}

void applyJackProjectLinks(App& a, const std::vector<jack::Link>& reopenLinks) {
  if (!gJackActive) return;
  const Settings& st = a.settings;
  gJackPendingLinks.clear();
  if (!reopenLinks.empty()) {
    gJack.restoreLinks(reopenLinks);
  } else if (st.getBool("audio.jack.restoreLinks") && !a.doc.song().portLinks.empty()) {
    gJackPendingLinks = songLinksToJack(a.doc.song().portLinks);
    gJack.restoreLinks(gJackPendingLinks);
    const std::vector<jack::Link> made = gJack.snapshotLinks();
    gJackPendingLinks.erase(std::remove_if(gJackPendingLinks.begin(), gJackPendingLinks.end(),
                                           [&](const jack::Link& l) { return std::find(made.begin(), made.end(), l) != made.end(); }),
                            gJackPendingLinks.end());
  } else {
    gJack.autoConnect(st.getBool("audio.jack.connectOutputs"), st.getBool("audio.jack.connectInputs"));
    if (gJack.isFake() && gJack.plan().ins.size() >= 2) {
      // Simulated server: patch the built-in "Tone" peer into In 1 / In 2 on a fresh project so
      // input menus, meters and recording work out of the box in hidden/dev runs.
      gJack.connect("In 1", "Tone:out_1");
      gJack.connect("In 2", "Tone:out_2");
    }
  }
  gJack.refreshLatencies();
  a.audioInputLatency = gJack.inputLatency() + gJack.outputLatency();
}

bool openJack(App& a) {
  gJackRetry.stop();
  a.jack.waitingReturn = false;
  a.jack.libraryMissing = false;
  if (gJackHiddenRun && !jack::fakeEnabled()) {
    a.jack.error = "Hidden run: JACK not opened.";
    return false;
  }
  Settings& st = a.settings;
  std::string err;
  bool missing = false;
  const jack::Api* api = resolveJackApi(st, &err, &missing);
  if (!api) {
    a.jack.libraryMissing = missing;
    a.jack.error = err;
    return false;
  }
  gJackApi = api;

  jack::Config cfg;
  cfg.inputs = std::clamp(static_cast<int>(st.getNumber("audio.jack.inputs")), 0, jack::kMaxInputs);
  cfg.extraPairs = std::clamp(static_cast<int>(st.getNumber("audio.jack.extraPairs")), 0, jack::kMaxExtraPairs);
  cfg.clientName = st.getString("audio.jack.clientName");
  cfg.requestFrames = std::max(0, static_cast<int>(st.getNumber("audio.jack.bufferRequest")));
  cfg.library = st.getString("audio.jack.library");
  cfg.autoConnectOutputs = st.getBool("audio.jack.connectOutputs");
  cfg.autoConnectInputs = st.getBool("audio.jack.connectInputs");

  gJackRender.eng = &a.engine;
  gJackRender.freewheel = &gJack.freewheelFlag();
  gJackRender.mono = false;
  if (!gJack.open(*api, cfg, deviceRender, &gJackRender, &err)) {
    a.jack.error = err;
    return false;
  }

  const int nIn = static_cast<int>(gJack.plan().ins.size());
  const int extraPairs = std::max(0, (static_cast<int>(gJack.plan().outs.size()) - 2) / 2);
  const std::vector<int> mixers = jack::resolveExtraMixers(extraPairs, asio::parseExtraOuts(st.getString("audio.jack.extraOuts")));
  gJackRender.extraCount = extraPairs;
  for (int k = 0; k < extraPairs && k < asio::kMaxExtraOutputs; ++k) {
    gJackRender.extraMixer[k] = mixers[static_cast<size_t>(k)];
    gJackRender.extraOut[k] = 2 + 2 * k;
  }

  const int rate = gJack.sampleRate();
  const int frames = gJack.bufferFrames();
  a.engine.setSampleRate(rate);  // client is not active yet
  gUiSounds = nullptr;
  if (!a.uiSoundsDisabled && !a.assetsDir.empty()) {
    a.loadSoundTheme(rate, true);
    gUiSounds = &a.uiSounds;
  }
  a.audioSampleRate = rate;
  a.audioBuffer = frames;
  a.audioOutputPairs = extraPairs;
  a.audioInputStatus.clear();
  a.audioInputLatency = 0;
  gSynthInput = false;
  gTestInput.store(nullptr, std::memory_order_release);
  a.engine.setInputChannels(nIn);
  a.engine.setInputPrefill(0);  // input and output arrive in the same callback: no jitter buffer
  if (nIn > 0) {
    a.audioInputDevice = "JACK: " + gJack.clientName();
    a.audioInputChannels = nIn;
    char buf[192];
    std::snprintf(buf, sizeof buf, "JACK / PipeWire (%s): %d named input%s (In 1%s).", gJack.clientName().c_str(), nIn,
                  nIn == 1 ? "" : "s", nIn > 1 ? (" to In " + std::to_string(nIn)).c_str() : "");
    a.audioInputStatus = buf;
  } else {
    a.audioInputDevice.clear();
    a.audioInputChannels = 0;
    a.audioInputStatus = "JACK / PipeWire: 0 input ports.";
  }

  a.jack.error.clear();
  if (!gJack.activate(&err)) {
    gJack.close();
    a.jack.error = err;
    return false;
  }
  gJackActive = true;
  gJack.setEngineOutputLatency(a.engine.outputLatency());
  const std::vector<jack::Link> reopen = std::move(gJackReopenLinks);
  gJackReopenLinks.clear();
  applyJackProjectLinks(a, reopen);
  gJack.updateInputAliases(trackInputRefs(a.doc.song()));
  gJackAliasSig = trackAliasSignature(a.doc.song());
  a.captureJackLinks = []() {
    std::vector<Song::PortLink> out;
    if (!gJackActive) return out;
    for (const jack::Link& l : gJack.snapshotLinks()) out.push_back({l.own, l.peer});
    return out;
  };
  publishJack(a);
  return true;
}

void closeJack(App& a, bool snapshotForReopen) {
  if (gJackActive && snapshotForReopen) gJackReopenLinks = gJack.snapshotLinks();
  if (gJack.isOpen()) gJack.close();
  if (gJackActive) {
    gJackActive = false;
    if (a.audioInputDevice.rfind("JACK: ", 0) == 0) a.audioInputDevice = gSdlInputDevice;
    a.audioSampleRate = static_cast<int>(a.settings.getNumber("audio.sampleRate"));
    a.audioBuffer = static_cast<int>(a.settings.getNumber("audio.bufferFrames"));
  }
  a.jack.active = false;
  gJackAliasSig.clear();
}

void pollJack(App& a) {
  if (a.jack.reconnectRequest) {
    a.jack.reconnectRequest = false;
    gJackSkip = false;
    gJackRetry.stop();
    a.jack.waitingReturn = false;
    a.audioReopen = true;
    return;
  }
  if (!gJackActive) {
    if (gJackRetry.takeServerBack()) {
      a.jack.waitingReturn = false;
      if (a.settings.getString("audio.backend") == "jack" && a.settings.getBool("audio.jack.autoReturn")) {
        gJackSkip = false;
        a.notify("The JACK server is back: running on it again.");
        a.audioReopen = true;
      }
    }
    return;
  }

  gJack.setEngineOutputLatency(a.engine.outputLatency());

  // Keep input port aliases / pretty names in sync with mixer track names and inputs (UI thread only).
  const std::string aliasSig = trackAliasSignature(a.doc.song());
  if (aliasSig != gJackAliasSig) {
    gJackAliasSig = aliasSig;
    gJack.updateInputAliases(trackInputRefs(a.doc.song()));
    publishJack(a);
  }

  // Project opened or started: restore saved per-computer links (or auto-connect on a fresh song).
  if (a.jack.restoreProjectLinks) {
    a.jack.restoreProjectLinks = false;
    applyJackProjectLinks(a, {});
    publishJack(a);
  }

  // Explicit connect / disconnect requests from Settings > Audio.
  if (!a.jack.patchRequests.empty()) {
    std::vector<App::JackState::PatchRequest> reqs;
    reqs.swap(a.jack.patchRequests);
    for (const auto& r : reqs) {
      if (r.connect)
        gJack.connect(r.own, r.peer);
      else
        gJack.disconnect(r.own, r.peer);
      // (a link the user changed by hand is theirs now: not made again when its peer reappears)
      gJackPendingLinks.erase(std::remove(gJackPendingLinks.begin(), gJackPendingLinks.end(), jack::Link{r.own, r.peer}), gJackPendingLinks.end());
    }
    a.audioInputLatency = gJack.inputLatency() + gJack.outputLatency();
    publishJack(a);
  }

  if (a.jack.refreshGraphRequest) {
    a.jack.refreshGraphRequest = false;
    publishJack(a);
  }

  const int ev = gJack.poll();
  if (ev & jack::Host::Shutdown) {
    const std::string why = gJack.shutdownReason();
    a.jack.error = "The JACK server stopped" + (why.empty() ? "." : " (" + why + ").");
    a.notify(a.jack.error + " Using the system audio until it is back.", true);
    gJackReopenLinks = gJackLastLinks;
    gJackSkip = true;
    a.audioReopen = true;
    if (a.settings.getBool("audio.jack.autoReturn") && gJackApi && (!gJackHiddenRun || jack::fakeEnabled())) {
      gJackRetry.start(gJackApi, 2000);
      a.jack.waitingReturn = true;
    }
    return;
  }
  if (ev & jack::Host::RateChanged) {
    a.notify("The server changed its sample rate to " + std::to_string(gJack.sampleRate()) + " Hz: reopened.");
    gJackReopenLinks = gJack.snapshotLinks();
    a.audioReopen = true;
    return;
  }
  if ((ev & jack::Host::ClientAppeared) && !gJackPendingLinks.empty()) {  // a program the project was linked to started
    gJack.restoreLinks(gJackPendingLinks);
    const std::vector<jack::Link> made = gJack.snapshotLinks();
    gJackPendingLinks.erase(std::remove_if(gJackPendingLinks.begin(), gJackPendingLinks.end(),
                                           [&](const jack::Link& l) { return std::find(made.begin(), made.end(), l) != made.end(); }),
                            gJackPendingLinks.end());
  }
  if (ev & jack::Host::BufferChanged) {
    a.audioBuffer = gJack.bufferFrames();
  }
  if (ev & (jack::Host::BufferChanged | jack::Host::Latency | jack::Host::Graph | jack::Host::ClientAppeared | jack::Host::Xrun)) {
    a.audioInputLatency = gJack.inputLatency() + gJack.outputLatency();
    publishJack(a);
  }
}

const char* gDevDeviceRate = nullptr;  // (tests) GRIDLINE_DEV_DEVICE_RATE or "audiodevice": the rate the device runs at, or none
std::string gDevDeviceRateSet;

void openAudio(App& a) {
  a.audioDeviceOpen = false;
  struct Opened {  // K-547: whichever way it opened
    App& a;
    ~Opened() { a.audioDeviceOpen = gDevice || gWasapiActive || gJackActive || a.asio.active || gVideoFps > 0; }
  } opened{a};
  gTestInput.store(nullptr, std::memory_order_release);  // J-218: before the output callback stops
  if (gInDevice) {
    SDL_CloseAudioDevice(gInDevice);
    gInDevice = 0;
  }
  if (gDevice) {
    SDL_CloseAudioDevice(gDevice);
    gDevice = 0;
  }
  closeAsio(a);
  closeWasapi();
  const bool wantJack = jack::backendAvailable() && a.settings.getString("audio.backend") == "jack" && !gJackSkip;
  closeJack(a, wantJack);
  a.audioOutputPairs = 0;  // K-101 follow-up: set again when the system device opens with more channels
  a.audioClockRealtime = gVideoFps <= 0;  // c080-hype-bugs: SDL's test drivers are ruled out below
  if (gVideoFps > 0) {  // K-10: the engine runs from the frame loop (videoClockStep)
    a.engine.setSampleRate(a.audioSampleRate);
    a.audioStatus = "Video clock: no audio device.";
    a.audioBackendStatus = wasapi::BackendStatus{};
    a.audioBackendStatus.backendName = "Video clock";
    a.audioBackendStatus.sampleRate = a.audioSampleRate;
    a.audioBackendStatus.bufferFrames = a.audioBuffer;
    return;
  }
  a.asio.available = asio::backendAvailable();
  a.asio.drivers.clear();
  if (a.asio.available)
    for (const auto& d : asio::listDrivers()) a.asio.drivers.push_back(d.name);
  if (a.asio.available && a.settings.getString("audio.backend") == "asio" && !gAsioSkip) {
    gSdlInputDevice = a.audioInputDevice;
    if (openAsio(a)) {
      wasapi::BackendStatus bs;
      bs.mode = wasapi::ActiveMode::Asio;
      bs.backendName = "ASIO";
      bs.deviceName = a.asio.driver;
      bs.sampleFormat = a.asio.format.empty() ? "32-bit PCM" : a.asio.format;
      bs.sampleRate = a.asio.rate;
      bs.bufferFrames = a.asio.buffer;
      bs.outputLatencyFrames = a.asio.outLatency;
      bs.inputLatencyFrames = a.asio.inLatency;
      bs.outputLatencyMs = 1000.0 * a.asio.outLatency / std::max(1, a.asio.rate);
      bs.roundTripLatencyMs = 1000.0 * (a.asio.inLatency + a.asio.outLatency) / std::max(1, a.asio.rate);
      a.audioBackendStatus = bs;
      return;
    }
    a.audioInputDevice = gSdlInputDevice;
    a.notify(a.asio.error + " Using the system audio.", true);
  }
  gAsioSkip = false;
  a.jack.available = jack::backendAvailable();
  if (a.jack.available && a.settings.getString("audio.backend") == "jack" && !gJackSkip) {
    gSdlInputDevice = a.audioInputDevice;
    if (openJack(a)) return;
    a.audioInputDevice = gSdlInputDevice;
    if (!gJackHiddenRun || jack::fakeEnabled()) a.notify(a.jack.error + " Using the system audio.", true);
  }
  gJackSkip = false;

  // The output list in Settings (and the Tracker's) is filled before an exclusive open can return.
  a.audioDevices.clear();
  for (int i = 0, n = SDL_GetNumAudioDevices(0); i < n; ++i)
    if (const char* nm = SDL_GetAudioDeviceName(i, 0)) a.audioDevices.push_back(nm);

  // K-95: Attempt WASAPI Exclusive when enabled; on any error fall back cleanly to SDL shared audio
  // and preserve the human-readable fallback reason for Settings > Audio.
  const bool wantWasapiExcl = a.settings.getBool("audio.wasapi.exclusive") && wasapi::ExclusiveHost::backendAvailable() && !gWasapiSkip;
  wasapi::OpenFailure wasapiFail = wasapi::OpenFailure::None;
  std::string wasapiFailDetail;
  if (wantWasapiExcl) {
    wasapi::Config wcfg;
    wcfg.deviceName = a.audioDevice;
    wcfg.sampleRate = a.audioSampleRate;
    wcfg.bufferFrames = a.audioBuffer;
    wcfg.channels = gWasapiAsked = wasapiOutputs(a);
    wcfg.multi = wasapiRenderMulti;
    gWasapiRender.eng = &a.engine;
    std::string werr;
    if (gWasapi.open(wcfg, wasapiRender, &gWasapiRender, &wasapiFail, &werr)) {
      const auto& wst = gWasapi.status();
      gWasapiRender.mix.assign(2 * static_cast<size_t>(std::max(64, wst.bufferFrames)), 0.0f);
      a.engine.setSampleRate(wst.sampleRate);
      gUiSounds = nullptr;
      if (!a.uiSoundsDisabled && !a.assetsDir.empty()) {
        a.loadSoundTheme(wst.sampleRate, true);
        gUiSounds = &a.uiSounds;
      }
      if (gWasapi.start(&werr)) {
        gWasapiActive = true;
        a.audioSampleRate = wst.sampleRate;
        a.audioBuffer = wst.bufferFrames;
        a.audioBackendStatus = wst;
        openAudioInput(a, wst.sampleRate, wst.outputLatencyFrames);
        if (a.audioInputLatency > 0) {
          const auto lat = wasapi::computeLatency(wst.bufferFrames, 0, wst.sampleRate, true, a.audioInputLatency);
          a.audioBackendStatus.inputLatencyFrames = a.audioInputLatency;
          a.audioBackendStatus.roundTripLatencyMs = lat.roundTripMs;
        }
        char wbuf[256];
        const int outs = gWasapi.outputs();
        if (outs > 2)
          std::snprintf(wbuf, sizeof wbuf, "Running on %s via WASAPI Exclusive: %d Hz, %d-frame buffer, %d outputs (%s, %.1f ms).",
                        wst.deviceName.c_str(), wst.sampleRate, wst.bufferFrames, outs, wst.sampleFormat.c_str(), wst.outputLatencyMs);
        else
          std::snprintf(wbuf, sizeof wbuf, "Running on %s via WASAPI Exclusive: %d Hz, %d-frame buffer (%s, %.1f ms).",
                        wst.deviceName.c_str(), wst.sampleRate, wst.bufferFrames, wst.sampleFormat.c_str(), wst.outputLatencyMs);
        a.audioStatus = wbuf;
        a.audioOutputPairs = std::min(AudioEngine::kMaxDevicePairs, (outs - 2) / 2);
        if (outs < gWasapiAsked) {  // K-585: the device refused them: stereo, and the reason where its state shows
          char msg[160];
          std::snprintf(msg, sizeof msg, i18n::tr("The audio device has no %d output channels: using 2."), gWasapiAsked);  // count-ok: more than 2
          a.audioStatus += std::string(" ") + msg;
          a.notify(msg, true);
        }
        return;
      }
      gWasapi.close();
      wasapiFail = wasapi::OpenFailure::StreamInitFailed;
      wasapiFailDetail = werr;
    } else {
      wasapiFailDetail = werr;
    }
    a.notify(wasapi::describeFailure(wasapiFail), true);
  }
  gWasapiSkip = false;

  SDL_AudioSpec want{}, have{};
  want.freq = a.audioSampleRate;
  want.format = AUDIO_F32SYS;
  // K-101 follow-up: more than two output channels when asked (Hardware Insert sends, Voltage Out);
  // the default stays the stereo device exactly as before.
  const int wantCh = std::clamp(static_cast<int>(a.settings.getNumber("audio.outputChannels")), 2, 2 + 2 * AudioEngine::kMaxDevicePairs);
  want.channels = static_cast<Uint8>(wantCh);
  want.samples = static_cast<Uint16>(a.audioBuffer);
  want.callback = audioCallback;
  want.userdata = &a.engine;
  const char* name = a.audioDevice.empty() ? nullptr : a.audioDevice.c_str();
  const int flags = SDL_AUDIO_ALLOW_FREQUENCY_CHANGE | SDL_AUDIO_ALLOW_SAMPLES_CHANGE;
  gOutChannels = 2;
  a.audioOutputPairs = 0;
  audionames::applyStreamName(false);  // K-357: "Playback" in a PipeWire / PulseAudio patchbay
  if (!gDevDeviceRate) gDevDeviceRate = std::getenv("GRIDLINE_DEV_DEVICE_RATE");
  const bool devNone = gDevDeviceRate && std::strcmp(gDevDeviceRate, "none") == 0;
  gDevice = devNone ? 0 : SDL_OpenAudioDevice(name, 0, &want, &have, flags);
  if (!gDevice && name && !devNone) gDevice = SDL_OpenAudioDevice(nullptr, 0, &want, &have, flags);
  if (!gDevice && wantCh > 2 && !devNone) {  // the device (or the driver) refuses that many: stereo, as before
    char msg[160];
    std::snprintf(msg, sizeof msg, i18n::tr("The audio device has no %d output channels: using 2."), wantCh);  // count-ok: more than 2
    a.notify(msg, true);
    want.channels = 2;
    gDevice = SDL_OpenAudioDevice(name, 0, &want, &have, flags);
    if (!gDevice && name) gDevice = SDL_OpenAudioDevice(nullptr, 0, &want, &have, flags);
  }
  if (gDevice) {
    gOutChannels = std::max(2, static_cast<int>(have.channels));
    a.audioOutputPairs = std::min(AudioEngine::kMaxDevicePairs, (gOutChannels - 2) / 2);
    gMainPairMix.assign(gOutChannels > 2 ? 2 * static_cast<size_t>(std::max<int>(have.samples, 4096)) : 0, 0.f);
  }
  char buf[256];
  if (!gDevice) {
    std::snprintf(buf, sizeof buf, "No audio output: %s", SDL_GetError());
    a.audioStatus = buf;
    a.audioBackendStatus = wasapi::resolveFallbackStatus(wantWasapiExcl, wasapiFail, {}, "No audio output", name ? name : "", a.audioSampleRate, a.audioBuffer, 0);
    a.notify(a.audioStatus, true);
    return;
  }
  if (const char* e = gDevDeviceRate; e && std::atoi(e) >= 8000) have.freq = std::atoi(e);  // tests: a device that runs at its own rate
  a.engine.setSampleRate(have.freq);
  if (const char* drv = SDL_GetCurrentAudioDriver(); drv && (std::strcmp(drv, "dummy") == 0 || std::strcmp(drv, "disk") == 0))
    a.audioClockRealtime = false;  // c080-hype-bugs: no deadline, so no load reading (hidden runs, tests)
  // J-48: the device is still paused, so the callback cannot be reading the clips.
  gUiSounds = nullptr;
  if (!a.uiSoundsDisabled && !a.assetsDir.empty()) {
    a.loadSoundTheme(have.freq, true);  // J-133: the chosen sound theme (assets/sounds/<theme>/)
    gUiSounds = &a.uiSounds;
  }
  if (gOutChannels > 2)
    std::snprintf(buf, sizeof buf, "Running on %s via %s: %d Hz, %d-frame buffer, %d outputs (%d extra pair%s).", name ? name : "the default device",
                  SDL_GetCurrentAudioDriver(), have.freq, have.samples, gOutChannels, a.audioOutputPairs, a.audioOutputPairs == 1 ? "" : "s");
  else
    std::snprintf(buf, sizeof buf, "Running on %s via %s: %d Hz, %d-frame buffer.", name ? name : "the default device",
                  SDL_GetCurrentAudioDriver(), have.freq, have.samples);
  a.audioStatus = buf;
  SDL_PauseAudioDevice(gDevice, 0);
  openAudioInput(a, have.freq, have.samples);
  const std::string drvLabel = sdlDriverLabel(SDL_GetCurrentAudioDriver());
  const std::string devLabel = name ? name : "System default";
  a.audioBackendStatus = wasapi::resolveFallbackStatus(wantWasapiExcl, wasapiFail, {}, drvLabel, devLabel, have.freq, have.samples, a.audioInputLatency);
  (void)wasapiFailDetail;
}

std::string findAssets(const char* argv0) {
  std::vector<fs::path> cands;
  if (const char* env = std::getenv("GRIDLINE_ASSETS")) cands.emplace_back(env);
  if (char* base = SDL_GetBasePath()) {
    fs::path b(base);
    SDL_free(base);
    cands.push_back(b / "assets");
    cands.push_back(b / ".." / "assets");
    cands.push_back(b / ".." / ".." / "assets");
    cands.push_back(b / ".." / "share" / "gridline" / "assets");
    cands.push_back(b / ".." / "Resources" / "assets");
  }
  cands.push_back(fs::path(argv0).parent_path() / ".." / "assets");
  cands.emplace_back("assets");
#ifdef GRIDLINE_SOURCE_ASSETS
  cands.emplace_back(GRIDLINE_SOURCE_ASSETS);
#endif
  cands.emplace_back("/usr/share/gridline/assets");
  cands.emplace_back("/usr/local/share/gridline/assets");
  for (const auto& c : cands) {
    std::error_code ec;
    if (fs::exists(c / "fonts" / "Inter-Regular.ttf", ec)) return fs::weakly_canonical(c, ec).string();
  }
  return "";
}


// Off-screen render target for --screenshot at sizes larger than the display
// (and for simulating HiDPI with --scale). GL 3 entry points come from SDL.
struct OffscreenTarget {
  using GenFB = void (*)(GLsizei, GLuint*);
  using BindFB = void (*)(GLenum, GLuint);
  using FBTex = void (*)(GLenum, GLenum, GLenum, GLuint, GLint);
  static constexpr GLenum kFramebuffer = 0x8D40, kColorAttachment0 = 0x8CE0;
  GLuint fbo = 0, tex = 0;
  int w = 0, h = 0;
  BindFB bind = nullptr;
  bool create(int width, int height) {
    auto gen = reinterpret_cast<GenFB>(SDL_GL_GetProcAddress("glGenFramebuffers"));
    bind = reinterpret_cast<BindFB>(SDL_GL_GetProcAddress("glBindFramebuffer"));
    auto attach = reinterpret_cast<FBTex>(SDL_GL_GetProcAddress("glFramebufferTexture2D"));
    if (!gen || !bind || !attach || width <= 0 || height <= 0) return false;
    w = width;
    h = height;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
    gen(1, &fbo);
    bind(kFramebuffer, fbo);
    attach(kFramebuffer, kColorAttachment0, GL_TEXTURE_2D, tex, 0);
    bind(kFramebuffer, 0);
    return true;
  }
  void use(bool on) const {
    if (bind) bind(kFramebuffer, on ? fbo : 0);
  }
};

void writePpm(const char* path, int w, int h, SDL_Window* win = nullptr) {
  const size_t rowBytes = static_cast<size_t>(w) * 3u;
  std::vector<unsigned char> px(rowBytes * static_cast<size_t>(h));
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
  std::vector<unsigned char> topDown(rowBytes * static_cast<size_t>(h));
  for (int y = 0; y < h; ++y)
    std::memcpy(topDown.data() + static_cast<size_t>(y) * rowBytes,
                px.data() + static_cast<size_t>(h - 1 - y) * rowBytes, rowBytes);
  if (win) hostedui::compositeDockedViewsForScreenshot(win, topDown.data(), w, h);
  if (FILE* f = std::fopen(path, "wb")) {
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    std::fwrite(topDown.data(), 1, topDown.size(), f);
    std::fclose(f);
  }
}

void writeVideoFrame(FILE* f, int w, int h) {  // K-10: --video-out
  static std::vector<unsigned char> px;
  px.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
  for (int y = h - 1; y >= 0; --y) std::fwrite(px.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 3, 1, static_cast<size_t>(w) * 3, f);
  std::fflush(f);
}

// K-324: the main window's frame ends here. SDL's Wayland driver skips the swap of a hidden window
// (the compositor would stall it), so nothing told the GL driver the frame was over: Mesa's software
// rasterizer (llvmpipe, the Weston CI) went on collecting frame after frame into one batch, every
// replaced vertex buffer (about 10 MB a frame in the editor audit) kept alive until the batch was
// full. How much was held at any moment depended on timing, and the k155_audit_memory gate read
// it as growth. A software driver's swap on X11 waits for the frame to be drawn; a hidden window
// on Wayland now does the same.
void endMainFrame(SDL_Window* window, bool waylandDriver) {
  if (waylandDriver && (SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN)) {
    glFinish();
    return;
  }
  SDL_GL_SwapWindow(window);
}

void drawVideoCursor() {  // K-10: --video-cursor, a plain arrow at the dev pointer
  const ImGuiIO& io = ImGui::GetIO();
  if (!ImGui::IsMousePosValid(&io.MousePos)) return;
  // Filled only: a thin outline polyline breaks up on the arrow's sharp corners at this size. The
  // outline is the arrow drawn black a pixel out all round, under the white.
  static const ImVec2 kArrow[7] = {{0, 0}, {0, 16.5f}, {4.1f, 12.7f}, {6.9f, 19.1f}, {9.6f, 17.9f}, {6.8f, 11.6f}, {12.2f, 11.6f}};
  ImDrawList* d = ImGui::GetForegroundDrawList();
  // Convex pieces (the concave fill drops the stem): the head as a fan from the tip, the stem as a quad.
  auto arrow = [&](float dx, float dy, ImU32 col) {
    ImVec2 p[7];
    for (int i = 0; i < 7; ++i) p[i] = ImVec2(io.MousePos.x + kArrow[i].x + dx, io.MousePos.y + kArrow[i].y + dy);
    d->AddTriangleFilled(p[0], p[1], p[2], col);
    d->AddTriangleFilled(p[0], p[2], p[5], col);
    d->AddTriangleFilled(p[0], p[5], p[6], col);
    const ImVec2 stem[4] = {p[2], p[3], p[4], p[5]};
    d->AddConvexPolyFilled(stem, 4, col);
  };
  arrow(0.9f, 1.4f, IM_COL32(0, 0, 0, 60));  // soft shadow
  static const float kRing[8][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-0.7f, -0.7f}, {0.7f, -0.7f}, {-0.7f, 0.7f}, {0.7f, 0.7f}};
  for (const auto& o : kRing) arrow(o[0], o[1], IM_COL32(0, 0, 0, 255));
  arrow(0.1f, 0.25f, IM_COL32(255, 255, 255, 255));  // (in from the tip, so the white never passes the outline there)
}


// GitHub #88 (KeyRepeatPairs.h): a held key's repeats that arrive as a release and a new press are one
// press; the main loop's events come through it.
keyrepeat::Pairs gKeyPairs;
std::deque<SDL_Event> gKeyReady;
// SDL_PollEvent through gKeyPairs: false when nothing is left to handle now (a release that waits for
// its key's press stays until its time runs out).
bool pollKeyEvent(SDL_Event& out) {
  SDL_Event e;
  while (gKeyReady.empty() && SDL_PollEvent(&e)) gKeyPairs.push(e, gKeyReady);
  if (gKeyReady.empty()) gKeyPairs.flush(SDL_GetTicks(), gKeyReady);
  if (gKeyReady.empty()) return false;
  out = gKeyReady.front();
  gKeyReady.pop_front();
  return true;
}

struct HeldNote {
  ObjectId channel;
  int pitch;
  double startTick;
  std::vector<ObjectId> also;  // K-232: the other selected channels the key plays (sound only)
};

// K-232: the channels a typed key plays: the selected channel first, then every other selected one.
std::vector<ObjectId> typedTargets(const App& app) {
  std::vector<ObjectId> order;
  order.reserve(app.doc.song().channels.size());
  for (const auto& c : app.doc.song().channels) order.push_back(c.id);
  return rackselect::playTargets(order, app.selChannels, app.selChannel);
}

// J-109: ends every note held on the typing keyboard (on the channel each key started it on).
void releaseTypedNotes(App& app, std::map<SDL_Scancode, HeldNote>& held) {
  if (draglog::on() && (!held.empty() || app.typing.anyHeld())) draglog::note("typing keyboard: every held note released (%zu keys)", held.size());
  for (const auto& [k, h] : held)
    for (int p : app.typing.keyUp(app.typing.keyAt(static_cast<int>(k)))) {
      app.engine.noteOff(h.channel, p);
      for (ObjectId o : h.also) app.engine.noteOff(o, p);
      app.playedNoteOff(h.channel, p);
    }
  for (int p : app.typing.releaseAllKeys()) {  // (keys not in `held`; K-175: every key counts as up)
    app.engine.noteOff(app.selChannel, p);
    app.playedNoteOff(app.selChannel, p);
  }
  held.clear();
}

// J-28 dev check: scripted input for interaction checks (--dev-input file).
// One command per line, "<frame> <command> <args>", in logical pixels:
//   move x y · down b · up b · mod ctrl|shift|alt|super 0|1 (super = Cmd: Ctrl + click is a right click on macOS) · wheel dy · key <letter>
//   audio <wav> <track> <bar> (browser drop path) · dump (playlist clips to stdout)
//   shot <out.ppm> (J-37: this frame is saved once rendered — frame sequences)
//   text <characters> (J-182: typed into the focused text field)
//   playmode song|pattern (K-4: the transport's play mode)
//   key space (J-49) · key escape · key left|right|up|down|enter|delete|tab (J-141) · key pageup|pagedown|home|end|kpenter · keyhold up|down 1|0 (K-160), notes (Q-3: piano roll notes to stdout) · transport (J-49: song position / playing / seek position to stdout)
//   scroll dx dy (J-67: one trackpad-style two-axis scroll event, wheel units)
//   momentum dx dy frames (J-67: a decaying scroll stream over the next frames, like an OS fling)
//   trace on|off (J-67: per frame, the drawn scroll positions to stdout)
//   J-75 drags from other applications (logical pixels): dragenter x y <file|promise:file|"path with spaces">...,
//   dragmove x y, drop [x y], dragleave · undo · channels (channel names / samples / routing / steps to stdout)
//   (J-97: a "plugin:<type>" item drags a plugin like the browser does; J-110: "clipsrc:last" (the newest audio
//   clip source, a take just recorded) or "clipsrc:<channel index>" drags it like the playlist picker does)
//   mixer (J-83: track volumes / pans, the strips pane's scroll and wheel policy to stdout)
//   rack (J-84: channel rack layout, step scroll, channel volumes / pans, step velocities / pitches to stdout)
//   launcher [home|back|close] (J-141: the welcome launcher's state and tiles to stdout, or show it / leave it /
//   Close project); signals launcher-shown / launcher-hidden
//   quit [discard] (J-103: an SDL_QUIT, the normal quit path: unsaved-changes guard, teardown, settings saved;
//   "discard" drops unsaved changes first, as the prompt's "Don't save")
//   J-109: sdlkey <key>[@<position>] down|up [ctrl|super] (K-175: #<scan code> for <key>, "repeat" among the mods: a key repeat; #52: "orphan": naming no window) · sdltext <text> [orphan] · focuslost [<window>] · 0.7.8: focusgained [<window>] · lostup <b> (the button let go where Gridline never hears of it: no event) · typing on|off|show · K-226: recopt show|list|play|stop|arm 0|1|<option> <n> (record options, the recorded notes) · K-175: typing octave · K-113: typing layout <id> · typing labels · noteon|noteoff <channel index> <pitch> ·
//   previewfile <wav> · sound (output peak since the last "sound", live notes held, preview, panics, playing);
//   waitfor output-silent: the output stayed below 1e-5 for 0.2 s (forget output-silent to wait again)
//   J-110: stopvia button|menu|remote (the Stop button's action, Tools > Stop all sound, a MIDI controller's /
//   remote Stop) · epoch (the engine's stop epoch to stdout) · forget <name> (a later waitfor <name> waits for it anew)
//   J-112: playvia remote (the Play / Pause remote / MIDI action) · startsong (a start that is not the Play command, as a
//   playlist click) · playstate (transport, plugin playback, stop epoch, the focused window to stdout) · focus <window>;
//   reported each frame for waitfor: transport-playing / transport-stopped, plugin-playback, transport-moved (playing at
//   least a tick past the set position)
//   J-111: collab profile <name> · collab new <folder> · collab invite <file> [minutes] · collab join <code file> <folder>
//   (waits for the file) · collab open <file|folder> · collab edit <channel name> · collab reconnect-code <file> ·
//   collab reconnect <file> · collab stall <seconds> · collab report <file> (JSON: shared song digest, members, connected, unseen,
//   name, title) · collab links · J-111f: collab new <folder> [name] · collab rename "<name>" · collab rename-window ·
//   collab name-window · collab project-info [rename] · collab demo-rename "<name>" (the --show collab-demo collaborator renames);
//   J-111h: collab share-name "<name>" · collab share-folder <dir> · collab share · collab rename-type "<name>" [folder] ·
//   collab rename-ok · collab demo-cursor-edge <window> <cover> <dx> · collab window settings|info|none ·
//   collab section-probe · windows [frames] (window positions and sizes to stdout);
//   strip [on|off] [frames] (the plugin window's channel strip: shown fraction, heights, eye button and window rects; Windows.h) ·
//   plugwin chan <index> | fx <mixer index> <slot> | close (opens / closes plugin windows);
//   waitfor signals collab-active / -ready / -invite-ready / -joined / -join-failed / -connected / -all-connected /
//   -synced / -members:<n> / -left-members:<n> / -channel:<name> / -name:<project name>
//   J-111d: collab point <window> <kind> <a> <b> <cx> <cy> (the pointer to a cursor anchor, CursorAnchor.h) ·
//   collab demo-cursor <same> (the simulated collaborator's pointer, --show collab-cursors) · collab cursors <file>
//   (JSON: cursors shown and what each is over here) · collab pixel <file>; signals collab-cursor:<kind>:shown|hidden,
//   collab-cursor-window:<window>:shown|hidden
//   signals plugin-not-responding, plugin-responding-again (HostedUi.cpp: a plugin in its own process)
//   J-111g: collab picture <file|#RRGGBB> · collab panel · collab pictures <file> (JSON: members' pictures announced,
//   received, kept, drawn, a pixel) · collab open-editor chN · collab demo-cursor-plugin chN|none · collab trace-reset;
//   signals collab-picture:<name> (drawn here), collab-picture-kept:<name> (kept on this computer, the one drawn),
//   collab-picture-changed:<name> (a picture other than the first one drawn here for them is drawn)
//   waitfor <name> <seconds> (J-108: the script and --frames stop counting until the app reports
//   devsig::reach(name) or the seconds pass; prints "waitfor <name>: reached|timed out after <s> s");
//   K-B: waitfor "file:<path>" <seconds> waits until that file exists (another app run's report)
//   K-15: loupe (the Loupe panel: pinned, docked with which window, size, its form's layout to stdout) ·
//   loupe pin tab|below|left|right|float (pins the panel's / first Loupe there) · loupe unpin
//   K-19: edzoom fxeditor|channelsettings (the plugin window's editor zoom, design size and window to stdout) ·
//   edzoomset <plugin type> <zoom> (the zoom remembered for a plugin type, 0 = automatic; atparam points at the magnified spot)
//   K-10: cursor 0|1 (hides or shows the --video-cursor pointer)
//   0.7.8: idconflicts (Dear ImGui's conflicting-ID finding, counted since the start) · idsweep <windows> [max] [dwell] | stop | demo
//   (the pointer over every visible item of those windows, [dwell] frames each; IdSweep.h)
//   K-442: dialogfit ["<label>"...] (each dialog's rect against the work area, "inside 0|1"; then each label's last item:
//   clipped by its window, in the work area, covered by another window, "visible 0|1"; to stdout)
//   stampstate (the chord stamp to stdout), zorder (the floating windows back to front, the focused window and the last one a press raised, to stdout)
//   stage (the Stage window: each shown pill's centre, span, thickness, stored and live values, the selection, undo position)
//   groove (the song's swing, the swing preset chip, its menu rows and the Groove editor's lanes and buttons to stdout)
//   K-247: lfo [report] | new | link <n> <owner> <index> [amount] | open | detail | select <n> | compact 0|1 | popout | filter <0..2> |
//   addtarget <n> [search] | settings <n> <owner> <index> | toggle (the LFO board: cards, handles, chips to stdout)
//   K-9: save <file> (the project, plugin state included) · rmchan <index> (removes a channel, its plugin window open or not);
//   K-148: knobs (every knob / plugin editor control drawn last frame: item, window, id, name, value, normalized value and default,
//   centre, size, to stdout) · atknob <item hex> [dx dy] (the pointer to that knob's centre plus logical px) · closepopups
//   K-499: scalehandle (the piano roll's time-scale handle: box, span, readout, undo position, to stdout)
//   atitem "<label>" [dx dy]: the pointer to the centre of the item so labelled last frame (menu and popup rows first;
//     a trailing * matches the start of a label), so scripts pick menu rows by name, not by a pixel offset
//   GitHub #93: sdlrel dx dy (a motion of (dx, dy) window pixels: the place stops at the window's edge, the travel goes on) ·
//   endless [refuse 0|1] (the endless drag's state to stdout; hidden runs: its stand-in system, which may refuse)
//   --dev-input-live <file>: a test harness drives a running app: whenever <file> exists, its lines ("0 <command> <args>")
//   run on the next frame and the file is removed (tests/yabridge)
std::string devShotPending;
std::string devStackPending;  // 0.7.8: dev-input "stackshot"
// Tests: GRIDLINE_NO_RAISE_ON_PRESS=1 runs without ui::raiseOnPress (the behaviour before it, for comparison).
const bool noRaiseOnPress = std::getenv("GRIDLINE_NO_RAISE_ON_PRESS") != nullptr;
int devFontGrow = 0;  // GSF A2: dev "fontgrow"
bool devFitNote = false;    // ... of a note processor: its whole panel
bool devFitHeader = false;  // the header check reads this frame (HeaderAudit.h)
bool devFitNoDraw = false;  // K-147: a fitall sweep without screenshots only lays windows out (no GL drawing)
bool devNoDraw = false;     // --no-draw: frames are laid out, not drawn (a slow software OpenGL spends most of a frame drawing);
                            // the frames a script's "shot" or --screenshot saves are drawn all the same
bool devLoadHold = true;  // J-167: frames do not count while a project loads ("loadhold off")
bool devTrace = false;
bool devVideoCursor = false;  // K-10
ImVec2 devTraceWheel;  // this frame's wheel input (io clears it at the end of the frame)
struct DevWait {
  std::string name;
  double seconds = 0;
  Uint64 start = 0;
  bool on = false;
  double uiStart = 0;  // the interface's clock (ImGui::GetTime) when the wait began
  int bar = -1;  // K-627: "waitfor bar": the bar the wait began in
} devWait;
// A --dev-input script counts frames, and two of its events a frame or two apart mean a quick
// double-click or one wheel gesture. On a slow machine (software OpenGL on a shared runner) a frame
// can take a few hundred ms; the interface's clock then moves on at most this much per frame, so
// the script means the same everywhere. (--fixed-dt sets every frame's step instead.)
// K-306: under the double-click time (0.30 s) with room for three steps: down, up, down, up on
// frames n, n+1, n+3, n+4 is a double-click on any machine. At 0.1 s the three steps came to
// exactly the double-click time on a slow runner, and the second click was a single one.
constexpr float kDevInputMaxStep = 0.09f;
float devSoundPeak = 0;  // J-109: output peak since the last "sound" (also drained each frame for "output-silent")
double devLongestFrameMs = 0;  // K-71: the longest frame (its work, not the wait for the display) since the last "scan"
double devSecondFrameMs = 0;   // ... and the next longest (tests tell one outlier on a busy machine from a stall)
double devFrameMsSum = 0;      // K-73: ... and the sum and count of those frames (their average)
int devFrameCount = 0;
// K-192: the interface thread's own processor time in a frame (its work, whatever else the machine
// runs), the longest two since the last "scan". A frame that is long only because the machine gave
// this thread no processor shows in the frame times above, not here.
double devLongestFrameCpuMs = 0;
double devSecondFrameCpuMs = 0;
double devThreadCpuMs() {
#if defined(_WIN32)
  return -1;  // (not measured here: the scan stress tests run on POSIX systems)
#else
  timespec ts{};
  if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return -1;
  return 1e3 * static_cast<double>(ts.tv_sec) + 1e-6 * static_cast<double>(ts.tv_nsec);
#endif
}
// K-192: the system's run queue (the 1 minute load average) against its processors: a machine with
// more runnable threads than processors holds up this thread's frames for reasons of its own.
double devLoadAverage() {
#if defined(_WIN32)
  return -1;
#else
  double l[1] = {-1};
  return getloadavg(l, 1) == 1 ? l[0] : -1;
#endif
}
// J-108: true while a "waitfor" holds the script's frame count (checked once per frame).
bool devWaitHolds(const App& app) {
  if (!devWait.on) return false;
  const double t = static_cast<double>(SDL_GetPerformanceCounter() - devWait.start) / static_cast<double>(SDL_GetPerformanceFrequency());
  if (devWait.name.rfind("file:", 0) == 0 && !devsig::reached(devWait.name)) {  // K-B: "waitfor file:<path>": the file exists
    std::error_code ec;
    if (fs::exists(fs::u8path(devWait.name.substr(5)), ec)) devsig::reach(devWait.name);
  }
  if (devWait.name.rfind("gridbar:", 0) == 0 && livelook::sessionRecordBars(app) >= std::atof(devWait.name.c_str() + 8)) devsig::reach(devWait.name);  // K-670: the clip being recorded has played that many bars
  const bool reached = devsig::reached(devWait.name);
  // A wait that times out gives the interface that much of its own clock too (kDevInputMaxStep):
  // animations a script waits for get their time on a slow machine as well.
  if (!reached && (t < devWait.seconds || ImGui::GetTime() - devWait.uiStart < devWait.seconds)) return true;
  std::printf("waitfor %s: %s after %.2f s\n", devWait.name.c_str(), reached ? "reached" : "timed out", t);
  std::fflush(stdout);
  devWait.on = false;
  return false;
}
struct DevMomentum {
  float dx = 0, dy = 0;
  int left = 0;
} devMomentum;
struct DevAimAgain {  // "atparam" on a control it scrolled into view: aimed at again until it shows
  std::string k, dx, dy;
  int until = 0;
} devAimAgain;
bool gDevQuitDiscard = false;  // N59-08: a scripted "quit discard" asked (later edits are dropped too)
bool gIdleFrame = false;       // K-142: this frame is one of the idle ones (IdlePace): it waits for no display refresh
// 0.7.8: the mouse buttons the system holds in a scripted run (down / up / sdldown / sdlup set them,
// "lostup" lets one go where Gridline never hears of it), in place of SDL_GetGlobalMouseState.
unsigned gDevSystemButtons = 0;
// K-516: SDL's button number as ImGui counts them (-1 for none).
int imguiButtonOf(Uint8 b) {
  switch (b) {
    case SDL_BUTTON_LEFT: return 0;
    case SDL_BUTTON_RIGHT: return 1;
    case SDL_BUTTON_MIDDLE: return 2;
    case SDL_BUTTON_X1: return 3;
    case SDL_BUTTON_X2: return 4;
    default: return -1;
  }
}
// K-516: a wait this long for a plugin's interface (opening or closing it) drops the clicks made meanwhile.
constexpr uint32_t kUiWaitDropMs = 250;
struct DevInputLine {
  int frame = 0;
  std::string cmd, a0, a1, a2;
  std::vector<std::string> args;  // every argument (quotes group words)
};
// K-102 dev commands (one branch in the command chain):
//   harmony: the chord lane's state and its drawn pills to stdout ("harmony frame N:" ... "harmony end")
//   atchord <i> [dx dy]: the pointer to the centre of chord pill i (song order) drawn last frame, plus logical px
//   atlane <tick> [dy]: the pointer over the chord lane at song tick <tick>
//   harmonytype "<chords>" [bar]: types chords into the lane from that bar (1-based; one bar each), one undo step
//   harmonykey <root 0..11> <scale index> [bar]: the key from that bar
std::vector<gl::ObjectId> devPlacedClips;  // K-477 H0 (dev): the clips harmonyplace placed, in order (atclip pN)
bool devHarmonyCommand(gl::App& app, const DevInputLine& l, int frame, ImVec2& pointer) {
  using namespace gl;
  ImGuiIO& io = ImGui::GetIO();
  if (l.cmd == "atwindow" || l.cmd == "windowat") {  // atwindow <name part> [dx dy]: the pointer on the middle of the frontmost shown window so named
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const ImGuiWindow* hit = nullptr;
    for (int i = g.Windows.Size - 1; i >= 0 && !hit; --i) {
      const ImGuiWindow* w = g.Windows[i];
      if (w->Active && !w->Hidden && !(w->Flags & ImGuiWindowFlags_ChildWindow) && std::strstr(w->Name, l.a0.c_str())) hit = w;
    }
    if (hit && l.cmd == "windowat") {  // windowat <name part> x y: the window moved there (out of the way of what a test drags)
      ImGui::SetWindowPos(const_cast<ImGuiWindow*>(hit), ImVec2(std::strtof(l.a1.c_str(), nullptr), std::strtof(l.a2.c_str(), nullptr)));
    } else if (hit) {
      pointer = ImVec2(hit->Pos.x + hit->Size.x * 0.5f + std::strtof(l.a1.c_str(), nullptr), hit->Pos.y + hit->Size.y * 0.5f + std::strtof(l.a2.c_str(), nullptr));
      io.AddMousePosEvent(pointer.x, pointer.y);
    }
    std::printf("atwindow frame %d: \"%s\" %s\n", frame, l.a0.c_str(), hit ? hit->Name : "not shown");
    std::fflush(stdout);
    return true;
  }
  if (l.cmd == "harmonypattern") {  // a pattern of <bars> (default 4), selected, and an instrument if none (a new Clips set has neither)
    const int bars = l.a0.empty() ? 4 : std::max(1, std::atoi(l.a0.c_str()));
    if (app.doc.song().channels.empty()) app.addInstrument("gl.synth");
    const ObjectId id = app.doc.addPattern("Melody", bars);
    if (id != kNoId) app.selectPattern(id);
    return true;
  }
  if (l.cmd == "melody") {
    gl::melodyui::devCommand(app, l.args, frame);
    return true;
  }
  if (l.cmd == "chordtool") {  // the chord progression window's toolbar groups and sliders as last drawn
    gl::j31::chordEditorDevCommand(app, l.args, frame);
    return true;
  }
  if (l.cmd == "keybox") {  // c080-hype-bugs: the Clips toolbar key box as last drawn
    std::printf("keybox frame %d: %s\n", frame, devClipsKeyBox().c_str());
    std::fflush(stdout);
    return true;
  }
  if (l.cmd == "mem") {  // K-471: mem <label>: a memory snapshot (--mem-report)
    perfreport::memory(app, l.a0.empty() ? std::string("mem") : l.a0);
    return true;
  }
  // K-474 (shots): "dropouts realtime on|off" sets the real-time audio clock as a device would (hidden runs
  // have none); "dropouts fake N" counts N device callbacks held past a 32-frame deadline.
  if (l.cmd == "dropouts" && l.a0 == "realtime") {
    app.audioClockRealtime = l.a1 != "off";
    return true;
  }
  if (l.cmd == "dropouts" && l.a0 == "fake") {
    for (int k = std::max(0, std::atoi(l.a1.c_str())); k > 0; --k) {
      const AudioEngine::CallbackClock c(app.engine, 32);
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
  }
  if (l.cmd == "dropouts") {  // K-474: device callbacks timed against their deadline (AudioEngine::CallbackClock)
    std::printf("dropouts frame %d: callbacks %llu missed %llu near %llu realtime %d since-play %llu\n", frame,
                static_cast<unsigned long long>(app.engine.deviceCallbacks()), static_cast<unsigned long long>(app.engine.deadlineMisses()),
                static_cast<unsigned long long>(app.engine.deadlineNearMisses()), app.audioClockRealtime ? 1 : 0,
                static_cast<unsigned long long>(app.perf.drops.dropouts(app.engine.deadlineMisses())));
    std::fflush(stdout);
    return true;
  }
  if (l.cmd == "frametimes") {  // K-471: the longest and second longest frame (work, wall and CPU) and the average since the last one; then reset
    std::printf("frametimes frame %d: longest %.2f ms second %.2f ms average %.2f ms frames %d longest cpu %.2f ms second cpu %.2f ms\n", frame,
                devLongestFrameMs, devSecondFrameMs, devFrameCount ? devFrameMsSum / devFrameCount : 0.0, devFrameCount, devLongestFrameCpuMs,
                devSecondFrameCpuMs);
    std::fflush(stdout);
    devLongestFrameMs = devSecondFrameMs = devFrameMsSum = 0;
    devLongestFrameCpuMs = devSecondFrameCpuMs = 0;
    devFrameCount = 0;
    return true;
  }
  if (l.cmd == "cpu") {  // c080-hype-bugs: the audio load meter's reading (what the CPU readouts show)
    std::printf("cpu frame %d engine %.3f realtime %d shown %s\n", frame, static_cast<double>(app.engine.cpuLoad()), app.audioClockRealtime ? 1 : 0,
                App::cpuNumber(app.cpuLoadShown()).c_str());
    std::fflush(stdout);
    return true;
  }
  if (l.cmd == "harmony") {
    std::printf("harmony frame %d:\n%sharmony end\n", frame, harmonyui::devReport(app).c_str());
    std::fflush(stdout);
    return true;
  }
  if (l.cmd == "atchord") {
    ImVec2 c, sz;
    if (harmonyui::pillCentre(std::atoi(l.a0.c_str()), c, &sz)) {
      pointer = ImVec2(c.x + std::strtof(l.a1.c_str(), nullptr), c.y + std::strtof(l.a2.c_str(), nullptr));
      io.AddMousePosEvent(pointer.x, pointer.y);
    } else {
      std::printf("atchord frame %d: %s not shown\n", frame, l.a0.c_str());
      std::fflush(stdout);
    }
    return true;
  }
  if (l.cmd == "atplus" || l.cmd == "atsuggest") {  // K-477 H6: the "+" after the last chord / suggestion <i>
    ImVec2 c;
    if (l.cmd == "atplus" ? harmonyui::plusCentre(c) : harmonyui::suggestRowCentre(std::atoi(l.a0.c_str()), c)) {
      pointer = c;
      io.AddMousePosEvent(pointer.x, pointer.y);
    } else {
      std::printf("%s frame %d: not shown\n", l.cmd.c_str(), frame);
      std::fflush(stdout);
    }
    return true;
  }
  if (l.cmd == "atpoproot") {
    ImVec2 c;
    if (harmonyui::popRootCentre(std::atoi(l.a0.c_str()), c)) {
      pointer = c;
      io.AddMousePosEvent(pointer.x, pointer.y);
    } else {
      std::printf("atpoproot frame %d: %s not shown\n", frame, l.a0.c_str());
      std::fflush(stdout);
    }
    return true;
  }
  if (l.cmd == "attrackerchord") {
    ImVec2 c;
    if (harmonyui::trackerChordPoint(std::atoi(l.a0.c_str()), c)) {
      pointer = c;
      io.AddMousePosEvent(pointer.x, pointer.y);
    } else {
      std::printf("attrackerchord frame %d: the chord column is not shown\n", frame);
      std::fflush(stdout);
    }
    return true;
  }
  if (l.cmd == "atlane") {
    ImVec2 at;
    if (harmonyui::lanePoint(std::strtod(l.a0.c_str(), nullptr), at)) {
      pointer = ImVec2(at.x, at.y + std::strtof(l.a1.c_str(), nullptr));
      io.AddMousePosEvent(pointer.x, pointer.y);
    } else {
      std::printf("atlane frame %d: the lane is not shown\n", frame);
      std::fflush(stdout);
    }
    return true;
  }
  if (l.cmd == "harmonytype" && !l.args.empty()) {
    const Song& s = app.doc.song();
    const MeterMap mm(s);
    const Tick at = mm.barStart(l.args.size() > 1 ? std::max(0, std::atoi(l.args[1].c_str()) - 1) : 0);
    const std::string text = l.args[0];
    app.doc.editHarmony("type chords", [&](Harmony& h, Song& ids) { harmony::typeChords(h, ids, at, mm.barLenAt(at), text); });
    return true;
  }
  if (l.cmd == "harmonyplace") {  // K-477 H0: harmonyplace <track> <bar> [bars]: a clip of the current pattern there
    const MeterMap mm(app.doc.song());
    const Tick at = mm.barStart(std::max(0, std::atoi(l.a1.c_str()) - 1));
    const int bars = l.a2.empty() ? 0 : std::max(1, std::atoi(l.a2.c_str()));
    const ObjectId id = app.doc.addClip(app.curPattern, std::max(0, std::atoi(l.a0.c_str())), at, bars ? bars * mm.barLenAt(at) : 0);
    devPlacedClips.push_back(id);  // (atclip p1, p2, ...)
    std::printf("harmonyplace frame %d: clip %u start %lld\n", frame, static_cast<unsigned>(id), static_cast<long long>(at));
    std::fflush(stdout);
    return true;
  }
  if (l.cmd == "atclip") {  // K-477 H0: atclip <clip id | pN> [dx dy]: the pointer to the middle of that playlist clip (last frame;
    // pN: the N-th clip harmonyplace placed)
    ImVec2 p0, p1;
    ObjectId cid = static_cast<ObjectId>(std::strtoul(l.a0.c_str(), nullptr, 10));
    if (!l.a0.empty() && l.a0[0] == 'p') {
      const size_t n = static_cast<size_t>(std::max(1, std::atoi(l.a0.c_str() + 1)));
      cid = n <= devPlacedClips.size() ? devPlacedClips[n - 1] : kNoId;
    }
    if (devPlaylistClipRect(cid, p0, p1)) {
      pointer = ImVec2((p0.x + p1.x) * 0.5f + std::strtof(l.a1.c_str(), nullptr), (p0.y + p1.y) * 0.5f + std::strtof(l.a2.c_str(), nullptr));
      io.AddMousePosEvent(pointer.x, pointer.y);
    } else {
      std::printf("atclip frame %d: %s not shown\n", frame, l.a0.c_str());
      std::fflush(stdout);
    }
    return true;
  }
  if (l.cmd == "atpiano") {  // K-477 H2: atpiano <tick> <pitch> [dx dy]: the pointer onto that piano roll cell (last frame)
    ImVec2 at;
    if (devPianoPoint(static_cast<Tick>(std::atoll(l.a0.c_str())), std::atoi(l.a1.c_str()), at)) {
      pointer = ImVec2(at.x + std::strtof(l.a2.c_str(), nullptr), at.y);
      io.AddMousePosEvent(pointer.x, pointer.y);
    } else {
      std::printf("atpiano frame %d: the piano roll is not shown\n", frame);
      std::fflush(stdout);
    }
    return true;
  }
  if (l.cmd == "recsets") {  // K-358 R3: the record setups ("<name>:<armed tracks>")
    std::string r;
    for (const RecSet& x : app.doc.song().recordSetups) {
      int n = 0;
      for (const RecSet::Track& t : x.tracks) n += t.armed ? 1 : 0;
      r += " [" + x.name + "]:" + std::to_string(n);
    }
    std::printf("recsets frame %d:%s recallx%s\n", frame, r.empty() ? " none" : r.c_str(), recsetsui::devRecallX().c_str());
    std::fflush(stdout);
    return true;
  }
  if (l.cmd == "locations") {  // K-358 R1: the locations, a waiting recall and the time selection (LocationsUi.h)
    std::printf("locations frame %d: %s\n", frame, locui::devReport(app).c_str());
    std::fflush(stdout);
    return true;
  }
  if (l.cmd == "fitchords") {  // K-477 H3: the Fit to chords popover's state (FitChordsUi.h)
    std::printf("fitchords frame %d: %s\n", frame, fitui::devReport(app).c_str());
    std::fflush(stdout);
    return true;
  }
  if (l.cmd == "harmonyctx") {  // K-477 H0 (A9): where the piano roll reads the chords and key, and the tones there
    const Song& s = app.doc.song();
    const Tick at = harmonyui::patternAt(app, app.curPattern);
    bool tones[12] = {};
    const bool has = harmonyui::chordTonesAt(s, at, tones);
    std::string bits;
    for (bool t : tones) bits += t ? '1' : '0';
    Tick dotsAt = -1;
    uint16_t dots = 0;
    devPianoKeyDots(dotsAt, dots);
    std::string dbits;
    for (int k = 0; k < 12; ++k) dbits += (dots >> k) & 1u ? '1' : '0';
    std::printf("harmonyctx frame %d: pattern %u from %u at %lld key %d tones %s chordTones %d snap %d dots %s dotsAt %lld stamp %d\n", frame,
                static_cast<unsigned>(app.curPattern), static_cast<unsigned>(app.pianoFromClip), static_cast<long long>(at), ops::keyAt(s, at).root,
                has ? bits.c_str() : "none", app.settings.getBool("piano.chordTones") ? 1 : 0, app.settings.getBool("piano.snapChordTones") ? 1 : 0,
                dbits.c_str(), static_cast<long long>(dotsAt), app.piano.stampAuto);
    {  // K-477 H6: the hollow dots of the next chord (pitch classes), none outside its last beat
      const uint16_t nx = devPianoNextDots();
      std::string nb;
      for (int k = 0; k < 12; ++k) nb += (nx >> k) & 1u ? '1' : '0';
      std::printf("harmonyctx frame %d: next %s\n", frame, nx ? nb.c_str() : "none");
    }
    std::fflush(stdout);
    return true;
  }
  if (l.cmd == "harmonykey") {
    const Song& s = app.doc.song();
    const MeterMap mm(s);
    const Tick at = mm.barStart(l.args.size() > 2 ? std::max(0, std::atoi(l.args[2].c_str()) - 1) : 0);
    const int root = std::atoi(l.a0.c_str()), scale = std::max(1, std::atoi(l.a1.c_str()));
    app.doc.editHarmony("set key", [&](Harmony& h, Song& ids) { harmony::setKey(h, ids, at, root, scale); });
    return true;
  }
  return false;
}

// The MIDI dev commands (one branch in the command chain: MSVC limits how deeply it nests).
//   midiretry: the Retry button in Settings > MIDI
//   midirescan: MIDIHP-1119: the Rescan devices button in Settings > MIDI
//   midifake in|out add|remove "<name>": MIDIHP-1119 (GRIDLINE_TEST_MIDI=fake): a stand-in device
//     plugged in or out while the app runs · midifake send "<input>" <status> <data1> <data2>:
//     a message as if that open input sent it · midifake later <ms> "<input>" <status> <data1> <data2>:
//     K-142 (0.7.8 follow-up): that message from a thread of its own after <ms> (as the input's
//     thread brings it, also while the interface sleeps drawing nothing)
//   midiopen: the open inputs (their port numbers, the notes each holds), the selected output, the note-offs sent
//     for inputs that closed, the listed inputs, the background rescans started
//   played dump|summary [seconds] | clear: K-479: the played log (every event and note played; summary: the count line)
bool devMidiCommand(App& app, const DevInputLine& l, int frame) {
  if (l.cmd == "midiretry") {
    if (app.midi) {
      app.midi->retry();
    }
  } else if (l.cmd == "midirescan") {
    if (app.midi) {
      app.midi->scan();
      app.midi->apply();
    }
  } else if (l.cmd == "midifake" && !(l.args.size() >= 1 && l.args[0] == "sent")) {
    if (l.args.size() >= 3 && (l.args[0] == "in" || l.args[0] == "out")) {
      midiFakeSetPort(l.args[0] == "out", l.args[2], l.args[1] == "add");
      std::printf("midifake frame %d: %s %s \"%s\"\n", frame, l.args[0].c_str(), l.args[1].c_str(), l.args[2].c_str());
    } else if (l.args.size() >= 4 && l.args[0] == "ump" && app.midi) {  // K-479 P6b: ump <device> <word0> <word1> [<word2> <word3>] (hex)
      midi2::UmpPacket pkt{};
      for (size_t i = 2; i < l.args.size() && i < 6; ++i) pkt.words[i - 2] = static_cast<uint32_t>(std::strtoul(l.args[i].c_str(), nullptr, 16));
      const bool sent = app.midi->deviceUmp(l.args[1], pkt);
      std::printf("midifake frame %d: ump \"%s\" %08X %08X %s\n", frame, l.args[1].c_str(), pkt.words[0], pkt.words[1], sent ? "delivered" : "not-open");
    } else if (l.args.size() >= 3 && l.args[0] == "send" && app.midi) {
      std::vector<unsigned char> msg;
      for (size_t i = 2; i < l.args.size(); ++i) {
        msg.push_back(static_cast<unsigned char>(std::strtol(l.args[i].c_str(), nullptr, 0)));
      }
      const bool sent = app.midi->deviceMessage(l.args[1], msg);
      std::printf("midifake frame %d: send \"%s\" %s\n", frame, l.args[1].c_str(), sent ? "delivered" : "not-open");
    } else if (l.args.size() >= 4 && l.args[0] == "later" && app.midi) {
      std::vector<unsigned char> msg;
      for (size_t i = 3; i < l.args.size(); ++i) msg.push_back(static_cast<unsigned char>(std::strtol(l.args[i].c_str(), nullptr, 0)));
      const int ms = std::max(0, std::atoi(l.args[1].c_str()));
      MidiManager* m = app.midi.get();  // (the run lasts longer than the wait: a test's own timing)
      std::thread([m, ms, device = l.args[2], msg] {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        const bool sent = m->deviceMessage(device, msg);
        std::printf("midifake later: send \"%s\" %s\n", device.c_str(), sent ? "delivered" : "not-open");
        std::fflush(stdout);
      }).detach();
      std::printf("midifake frame %d: later %d ms \"%s\"\n", frame, ms, l.args[2].c_str());
    } else if (l.args.size() >= 3 && l.args[0] == "burst" && app.midi) {
      // K-479 (R1): "midifake burst <pairs> "<input>"": from a thread of its own, <pairs> notes (on and off) with
      // a pitch bend between them, as fast as it can, while the interface runs; prints "midifake burst-done" when sent.
      const int pairs = std::max(0, std::atoi(l.args[1].c_str()));
      MidiManager* m = app.midi.get();
      std::thread([m, pairs, device = l.args[2]] {
        int sent = 0;
        for (int i = 0; i < pairs; ++i) {
          const unsigned char key = static_cast<unsigned char>(36 + i % 48);
          sent += m->deviceMessage(device, {0x90, key, 100}) ? 1 : 0;
          sent += m->deviceMessage(device, {0xE0, 0, static_cast<unsigned char>(i % 128)}) ? 1 : 0;
          sent += m->deviceMessage(device, {0x80, key, 0}) ? 1 : 0;
        }
        std::printf("midifake burst-done: %d sent\n", sent);
        std::fflush(stdout);
      }).detach();
      std::printf("midifake frame %d: burst %d \"%s\"\n", frame, pairs, l.args[2].c_str());
    }
    std::fflush(stdout);
  } else if (l.cmd == "midifake" && l.args.size() >= 2 && l.args[0] == "sent" && app.midi) {
    // k078-flkey: "midifake sent <output> [clear]": what Gridline sent to that stand-in output, a line each
    const auto msgs = app.midi->fakeSent(l.args[1], l.args.size() >= 3 && l.args[2] == "clear");
    std::printf("midifake frame %d: sent \"%s\" %zu\n", frame, l.args[1].c_str(), msgs.size());
    for (const auto& msg : msgs) {
      std::string hex;
      char b[4];
      for (unsigned char c : msg) {
        std::snprintf(b, sizeof b, "%02X ", c);
        hex += b;
      }
      std::printf("midifake out: %s\n", hex.c_str());
    }
    std::fflush(stdout);
  } else if (l.cmd == "flkey") {  // k078-flkey: the FLkey surfaces (model, ports, pages, banks, pad colours)
    const auto lines = flkeyDescribe();
    std::printf("flkey frame %d: %zu\n", frame, lines.size());
    for (const auto& line : lines) std::printf("flkey: %s\n", line.c_str());
    std::fflush(stdout);
  } else if (l.cmd == "midiopen") {
    if (app.midi) {
      std::string names, ports, held, listed;
      for (const auto& n : app.midi->openInputNames()) {
        const MidiInputConfig* c = app.midi->inputConfig(n);
        names += (names.empty() ? "" : "|") + n;
        ports += (ports.empty() ? "" : ",") + std::to_string(c ? c->port : -1);
        held += (held.empty() ? "" : ",") + std::to_string(app.midi->heldNotes(n));
      }
      for (const auto& n : app.midi->inputs) {
        listed += (listed.empty() ? "" : "|") + n;
      }
      std::printf("midiopen frame %d: inputs \"%s\" ports \"%s\" held \"%s\" output %d released %d listed \"%s\" outputs %zu rescans %d\n",
                  frame, names.c_str(), ports.c_str(), held.c_str(), app.midi->outputOpen() ? 1 : 0, app.midi->releasedNotes(), listed.c_str(),
                  app.midi->outputs.size(), app.midi->rescans());
    }
    std::fflush(stdout);
  } else if (l.cmd == "linkctl") {
    // k078-linkctl: the "Link to controller" dialog without a mouse.
    //   linkctl open channel <i> | open mixer <i> | open action play | open song <tempo|swing|pitch|accent>:
    //   right-click > Link to controller
    //   linkctl state: listening, what it captured, the meter; linkctl apply | cancel | remove: its buttons
    //   linkctl links: the song's controller links and each target's value
    const auto& song = app.doc.song();
    const std::string sub = l.args.empty() ? "state" : l.args[0];
    const int idx = l.args.size() >= 3 ? std::atoi(l.args[2].c_str()) : 0;
    if (sub == "open" && l.args.size() >= 2) {
      if (l.args[1] == "channel" && idx >= 0 && idx < static_cast<int>(song.channels.size()))
        app.openRemoteDialog(channelParam(song.channels[static_cast<size_t>(idx)].id, ChannelParam::Volume));
      else if (l.args[1] == "mixer" && idx >= 0 && idx < static_cast<int>(song.mixer.size()))
        app.openRemoteDialog(mixerParam(song.mixer[static_cast<size_t>(idx)].id, MixerParam::Volume));
      else if (l.args[1] == "action")
        app.openRemoteDialog(RemoteAction::PlayPause);
      else if (l.args[1] == "song" && l.args.size() >= 3) {  // k078-songlinks: tempo | swing | pitch | accent
        const std::string& w = l.args[2];
        const SongParam p = w == "tempo" ? SongParam::Tempo : w == "pitch" ? SongParam::MasterPitch : w == "accent" ? SongParam::GrooveAccent : SongParam::Swing;
        app.openRemoteDialog(songParam(p));
      }
    } else if (sub == "apply") {
      remoteDialogApply(app);
    } else if (sub == "cancel") {
      remoteDialogCancel(app);
    } else if (sub == "remove") {
      remoteDialogRemove(app);
    } else if (sub == "remove-internal") {  // k078-songlinks: Remove beside an internal link on a song setting
      remoteDialogRemoveInternal(app);
    }
    if (sub == "links") {
      std::printf("linkctl frame %d: links %zu\n", frame, song.links.size());
      for (const auto& k : song.links) {
        const auto v = getParam(song, {k.owner, k.index});
        std::printf("linkctl link: \"%s\" -> \"%s\" value %.4f\n", remoteSourceLabel(k).c_str(),
                    k.action != RemoteAction::None ? remoteActionName(k.action) : paramDisplayName(song, {k.owner, k.index}).c_str(), v ? *v : -1.0);
      }
    } else {
      std::printf("linkctl frame %d: %s\n", frame, remoteDialogDescribe(app).c_str());
    }
    std::fflush(stdout);
  } else if (surfaceui::devCommand(app, l.cmd, l.args, frame)) {  // surface list | log | sent | clear
  } else if (l.cmd == "capture") {  // K-479: capture [phrase|bars <n>|all] [merged|takes] [quantize] [punch] [recorded] | capture state | capture layout
    capture::devCommand(app, l.args, frame);
  } else if (l.cmd == "played" && app.playedLog) {
    // K-479: "played dump|summary [seconds]": the played log (its last 600 s, or <seconds>): a summary line, each event
    // ("  ev <input> <status> <d1> <d2> flags <f> mark <ch> <pitch> <consumed> <recording> | none") and each note
    // ("  note <ch> <pitch> <vel> <length ms> marked <0|1> held <0|1> rec <0|1>"); "played clear".
    if (!l.args.empty() && l.args[0] == "clear") {
      auto lk = app.lockPlayed();
      app.playedLog->clear();
      std::printf("played frame %d: cleared\n", frame);
    } else {
      const bool summary = !l.args.empty() && l.args[0] == "summary";  // (the summary line only)
      const double seconds = l.args.size() >= 2 ? std::atof(l.args[1].c_str()) : 600.0;
      const double now = MidiManager::clockNow();
      auto lk = app.lockPlayed();
      PlayedLog& log = *app.playedLog;
      const auto ev = log.events(now - seconds, now);
      const auto notes = played::notesOf(log, ev, app.selChannel, now);
      std::printf("played frame %d: events %zu notes %zu written %llu capacity %zu keep %.0f listening %d expression %d\n", frame, ev.size(),
                  notes.size(), static_cast<unsigned long long>(log.written()), log.capacity(), log.keepSeconds, log.enabled ? 1 : 0,
                  log.keepExpression ? 1 : 0);
      for (const PlayedEvent& e : ev) {
        if (summary) break;
        const PlayedMark* m = log.markOf(e.seq);
        char mk[96] = "none";
        if (m) std::snprintf(mk, sizeof mk, "%u %d %d %d", static_cast<unsigned>(m->channel), m->pitch, m->consumed, m->recording);
        std::printf("  ev \"%s\" %02X %d %d flags %d mark %s\n", e.port ? log.portName(e.port).c_str() : "(gridline)", e.status, e.d1, e.d2, e.flags, mk);
      }
      for (const PlayedNote& n : notes)
        if (!summary) std::printf("  note %u %d %d %.0f marked %d held %d rec %d\n", static_cast<unsigned>(n.channel), n.pitch, n.velocity, (n.off - n.on) * 1000.0,
                    n.marked ? 1 : 0, n.held ? 1 : 0, n.at.recording);
    }
    std::fflush(stdout);
  } else {
    return false;
  }
  return true;
}
std::pair<int, int> devSdlPointer{0, 0};  // J-91: last "sdlmove" position (window pixels)
float devDragScale = 1.0f;  // this frame's interface scale (drag commands post window coordinates)

std::vector<std::string> splitArgs(const char* line) {
  std::vector<std::string> out;
  std::string cur;
  bool quoted = false, any = false;
  for (const char* p = line; *p; ++p) {
    const char c = *p;
    if (c == '"') {
      quoted = !quoted;
      any = true;
    } else if (!quoted && (c == ' ' || c == '\t' || c == '\n' || c == '\r')) {
      if (any) out.push_back(cur);
      cur.clear();
      any = false;
    } else {
      cur += c;
      any = true;
    }
  }
  if (any) out.push_back(cur);
  return out;
}

std::vector<DevInputLine> loadDevInput(const std::string& path) {
  std::vector<DevInputLine> out;
  FILE* f = std::fopen(path.c_str(), "r");
  if (!f) return out;
  char line[1024];
  while (std::fgets(line, sizeof line, f)) {
    char c[64] = "", x[512] = "", y[64] = "", z[64] = "";
    int fr = 0;
    if (line[0] == '#' || std::sscanf(line, "%d %63s %511s %63s %63s", &fr, c, x, y, z) < 2) continue;
    std::vector<std::string> args = splitArgs(line);
    args.erase(args.begin(), args.begin() + static_cast<long>(std::min<size_t>(2, args.size())));
    out.push_back({fr, c, x, y, z, args});
  }
  std::fclose(f);
  return out;
}

// Q-4 piano roll checks on the edited pattern / channel (--edit p c):
//   mknotes <count> <step ticks> <length ticks>[x<chord size>] (velocity 64, pitches 60, 64, 68, ...)
//   selnotes <i,j,...|none> · notes (the notes to stdout) · lane (event lane geometry to stdout)
//   K-28: pianosnap <Line|Cell|None|"1/6 step"|"1/4 step"|...|Bar> (the snap mode, printed)
//   K-29: bendline <note index> <tick:semis[:curve[:amount]]> ... (sets that note's bend line, one undo step)
void devPianoCommand(App& app, const DevInputLine& l, int frame) {
  const Pattern* pat = app.doc.song().pattern(app.curPattern);
  const ObjectId ch = app.selChannel;
  if (l.cmd == "alane") {  // K-171: the automation lane (target, points, selection, rects) to stdout
    std::printf("alane frame %d: %s\n", frame, automationLaneDump(app, app.curPattern).c_str());
  } else if (l.cmd == "alanetarget") {  // K-171: alanetarget <owner> <index>: the lane shows that control (none: note properties)
    pianoAutomationLane() = l.args.size() >= 2 ? ParamId{static_cast<ObjectId>(std::atoi(l.args[0].c_str())), static_cast<uint32_t>(std::atoi(l.args[1].c_str()))}
                                               : ParamId{};
  } else if (l.cmd == "alaneshape") {  // K-171: alaneshape 0|1|2: the lane draws stepped / linear / smooth
    setLaneDrawShape(app, l.a0 == "2" ? AutoShape::Smooth : l.a0 == "1" ? AutoShape::Curve : AutoShape::Hold);
  } else if (l.cmd == "alanesimplify") {  // K-171: alanesimplify <tolerance %> <0 linear|1 smooth>: the Simplify popover's Apply
    simplifyAutomationLane(app, app.curPattern, std::atof(l.a0.c_str()) / 100.0, l.a1 == "1" ? AutoShape::Smooth : AutoShape::Curve);
  } else if (l.cmd == "pianotool") {  // K-171: pianotool draw|select|erase|zoom: the piano roll's tool
    app.piano.tool = l.a0 == "select" ? Tool::Select : l.a0 == "erase" ? Tool::Erase : l.a0 == "zoom" ? Tool::Zoom : l.a0 == "vibrato" ? Tool::Vibrato : Tool::Draw;  // K-262: vibrato
  } else if (l.cmd == "pianobar") {  // Studio's piano roll toolbar: the Vibrato icon and the zoom buttons last frame
    int vib = -1, zoom = -1;
    pianoToolbarState(vib, zoom);
    std::printf("pianobar frame %d: vibrato icon %d zoom buttons %d vibrato tool %d tool %d fold %s\n", frame, vib, zoom, app.piano.tool == Tool::Vibrato ? 1 : 0,
                static_cast<int>(app.piano.tool), pianoToolbarFold().c_str());
  } else if (l.cmd == "scalehandle") {  // K-499 (GitHub #93): the piano roll's time-scale handle last frame
    const PianoScaleHandle& h = pianoScaleHandle();
    std::printf("scalehandle frame %d: shown %d hover %d dragging %d box %.1f %.1f %.1f %.1f span %lld %lld count %d readout x%.2f undo %zu tag %.1f %.1f %.1f %.1f fill %08X popup %08X round %.1f ink %08X valueink %08X inkbg %08X marker %.1f rows %.1f %.1f keys %.1f drawn %.1f %.1f\n", frame,
                h.shown ? 1 : 0, h.hover ? 1 : 0, h.dragging ? 1 : 0, static_cast<double>(h.x0), static_cast<double>(h.y0), static_cast<double>(h.x1),
                static_cast<double>(h.y1), static_cast<long long>(h.first), static_cast<long long>(h.last), h.count, h.factor, app.doc.history().position(),
                static_cast<double>(h.tx0), static_cast<double>(h.ty0), static_cast<double>(h.tx1), static_cast<double>(h.ty1), h.tagFill, h.popupFill,
                static_cast<double>(h.tagRound), h.factorInk, h.valueInk, h.factorBg, static_cast<double>(h.markX), static_cast<double>(h.rowY0),
                static_cast<double>(h.rowY1), static_cast<double>(h.keysX0), static_cast<double>(h.drawnY0), static_cast<double>(h.drawnY1));
  } else if (l.cmd == "lane") {
    const PianoLaneGeometry& g = pianoLaneGeometry();
    std::printf("lane frame %d: x0 %.3f pxPerTick %.6f yTop %.2f yBottom %.2f valid %d pitchY0 %.2f rowH %.3f preview %d live %d"
                " view sx %.3f sy %.3f grid %.2f %.2f %.2f %.2f hthumb %.3f %.3f y %.2f vthumb %.3f %.3f x %.2f\n",
                frame, g.x0, g.pxPerTick, g.yTop, g.yBottom, g.valid ? 1 : 0, g.pitchY0, g.rowH, g.preview, app.engine.liveHeld(), g.scrollX,
                g.scrollY, g.gridX0, g.gridY0, g.gridX1, g.gridY1, g.hThumb0, g.hThumb1, g.hBarY, g.vThumb0, g.vThumb1, g.vBarX);
  } else if (l.cmd == "pianolane") {  // K-655 (dev): pianolane <0..7>: the lower lane shows that property (0 velocity ... 7 note timbre)
    devPianoLane(std::atoi(l.a0.c_str()));
  } else if (l.cmd == "pianodrawn") {  // K-655 (dev): notes the lower lane and the ghost notes went through and drew last frame
    const PianoDrawn& d = pianoDrawn();
    std::printf("pianodrawn frame %d: lane %d of %d ghosts %d of %d\n", frame, d.lane, d.laneNotes, d.ghosts, d.ghostNotes);
  } else if (!pat || ch == kNoId) {
    std::printf("%s frame %d: no pattern / channel\n", l.cmd.c_str(), frame);
  } else if (l.cmd == "pianosnap") {  // K-28: pianosnap <mode name, e.g. Line, None, "1/4 step">: the piano roll's snap
    for (int i = 0; i < kSnapCount; ++i)
      if (l.args.size() >= 1 && l.args[0] == snapName(static_cast<Snap>(i))) app.piano.snap = static_cast<Snap>(i);
    std::printf("pianosnap frame %d: %s grid %lld\n", frame, snapName(app.piano.snap), static_cast<long long>(static_cast<Tick>(app.piano.effGrid)));
  } else if (l.cmd == "pianozoom") {  // K-499 (dev): pianozoom <px per tick> [<tick>]: the piano roll's time zoom, scrolled to the start (or that tick)
    app.piano.pxPerTick = static_cast<float>(std::clamp(std::atof(l.a0.c_str()), 0.01, 8.0));
    app.piano.scrollX = static_cast<float>(std::max(0.0, std::atof(l.a1.c_str())) * static_cast<double>(app.piano.pxPerTick));
    std::printf("pianozoom frame %d: %.4f\n", frame, static_cast<double>(app.piano.pxPerTick));
  } else if (l.cmd == "pianogridfirm") {  // pianogridfirm <0..3>: the piano roll grid's firmness (0 = as before)
    app.piano.gridFirm = static_cast<float>(std::clamp(std::atof(l.a0.c_str()), 0.0, 3.0));
    std::printf("pianogridfirm frame %d: %.2f\n", frame, static_cast<double>(app.piano.gridFirm));
  } else if (l.cmd == "bendline") {  // K-29
    auto it = pat->notes.find(ch);
    const size_t ni = static_cast<size_t>(std::max(0, std::atoi(l.a0.c_str())));
    if (it != pat->notes.end() && ni < it->second.size()) {
      std::vector<Note> ns = it->second;
      ns[ni].bend.clear();
      for (size_t i = 1; i < l.args.size(); ++i) {
        float t = 0, v = 0, k = 0;
        int c = 0;
        if (std::sscanf(l.args[i].c_str(), "%f:%f:%d:%f", &t, &v, &c, &k) >= 2) ns[ni].bend.push_back(BendPoint(t, v, static_cast<uint8_t>(c), k));
      }
      bend::normalize(ns[ni].bend);
      app.doc.setNotes(pat->id, ch, ns, "dev bend line", 0);
    }
  } else if (l.cmd == "mknotes") {  // a2 = "<length>" or "<length>x<chord size>"
    const int count = std::atoi(l.a0.c_str());
    const Tick step = std::atoll(l.a1.c_str());
    char* e = nullptr;
    const Tick len = std::max<Tick>(1, std::strtoll(l.a2.c_str(), &e, 10));
    const int chord = e && *e == 'x' ? std::clamp(std::atoi(e + 1), 1, 8) : 1;
    std::vector<Note> ns;
    for (int i = 0; i < count; ++i)
      for (int k = 0; k < chord; ++k) ns.push_back(Note(static_cast<Tick>(i) * step, len, 60 + 4 * k, 64));
    app.doc.setNotes(pat->id, ch, ns, "dev notes", 0);
    app.piano.selected.clear();
  } else if (l.cmd == "selnotes") {
    app.piano.selected.clear();
    if (l.a0 != "none") {
      const char* p = l.a0.c_str();
      while (*p) {
        char* e = nullptr;
        const long v = std::strtol(p, &e, 10);
        if (e == p) break;
        app.piano.selected.insert(static_cast<size_t>(v));
        p = *e == ',' ? e + 1 : e;
      }
    }
  } else {  // notes
    auto it = pat->notes.find(ch);
    const size_t n = it == pat->notes.end() ? 0 : it->second.size();
    std::printf("notes frame %d: %zu notes, undo %zu\n", frame, n, app.doc.history().position());
    for (size_t i = 0; i < n; ++i) {
      const Note& x = it->second[i];
      std::printf("  note %zu start %lld len %lld pitch %d vel %d pan %d rel %d fine %d modx %d mody %d sel %d\n", i, static_cast<long long>(x.start),
                  static_cast<long long>(x.length), x.pitch, x.velocity, x.pan, x.release, x.fine, x.modX, x.modY, app.piano.selected.count(i) ? 1 : 0);
    }
  }
  std::fflush(stdout);
}

// J-111h: "windows [frames]": the main window's size and every shown root window's position and size
// (this frame, or each of the next `frames` frames) to stdout, to see a window's size change over frames.
int devWindowsLeft = 0;
bool devFlpAsk = false;  // K-110: --show flp-export-options
void devDumpWindows(int frame) {
  const ImGuiContext& g = *ImGui::GetCurrentContext();
  int ww = 0, wh = 0;
  if (SDL_Window* w = SDL_GL_GetCurrentWindow()) SDL_GetWindowSize(w, &ww, &wh);
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  std::printf("windows frame %d: main %dx%d viewport %.0fx%.0f\n", frame, ww, wh, static_cast<double>(vp->Size.x), static_cast<double>(vp->Size.y));
  for (const ImGuiWindow* w : g.Windows)
    if (w->WasActive && !w->Hidden && !(w->Flags & ImGuiWindowFlags_ChildWindow) && !w->DockIsActive)
      std::printf("  window \"%s\" pos %.1f,%.1f size %.1fx%.1f\n", ui::stableWindowName(w->Name), static_cast<double>(w->Pos.x),
                  static_cast<double>(w->Pos.y), static_cast<double>(w->Size.x), static_cast<double>(w->Size.y));
  std::fflush(stdout);
}

// SDL key modifiers of a dev key command: "ctrl", "super", "shift", "alt", joined with '+'.
int devKeyMods(const std::string& m) {
  int r = KMOD_NONE;
  if (m.find("ctrl") != std::string::npos) r |= KMOD_LCTRL;
  if (m.find("super") != std::string::npos) r |= KMOD_LGUI;
  if (m.find("shift") != std::string::npos) r |= KMOD_LSHIFT;
  if (m.find("alt") != std::string::npos) r |= KMOD_LALT;
  return r;
}

// "atitem": every labelled item (menu rows, selectables, buttons) of the last frame drawn, so a
// script finds a menu row by its label rather than by a pixel offset that breaks whenever a row is
// added above it. On from the first scripted frame (the dev input runs before the next NewFrame,
// so `items` then holds the whole frame just drawn).
struct DevLabelItem {
  std::string label;  // as shown: the text before any "##"
  ImVec2 min, max;
  bool popup = false;  // in a popup or menu window
  bool disabled = false;  // K-581
  ImVec2 clipMin, clipMax;  // K-442: its window's clip rect then (a scrolled body's or the dialog's)
  ImGuiID root = 0;         // K-442: its root window
};
struct DevLabels {
  std::vector<DevLabelItem> items;
  int frame = -1;
} gDevLabels;
void devLabelHook(ImGuiID, const char* label, int) {
  ImGuiContext& g = *ImGui::GetCurrentContext();
  if (g.FrameCount != gDevLabels.frame) {
    gDevLabels.items.clear();
    gDevLabels.frame = g.FrameCount;
  }
  if (!label || !*label || !g.CurrentWindow) return;
  const char* end = std::strstr(label, "##");
  DevLabelItem it;
  it.label.assign(label, end ? static_cast<size_t>(end - label) : std::strlen(label));
  if (it.label.empty()) return;
  it.min = g.LastItemData.Rect.Min;
  it.max = g.LastItemData.Rect.Max;
  it.popup = (g.CurrentWindow->RootWindow->Flags & ImGuiWindowFlags_Popup) != 0;
  it.disabled = (g.CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
  it.clipMin = g.CurrentWindow->ClipRect.Min;
  it.clipMax = g.CurrentWindow->ClipRect.Max;
  it.root = g.CurrentWindow->RootWindow->ID;
  edzoomui::devToScreen(g.CurrentWindow, it.min);  // a magnified editor's item (or its popup's): where it shows
  edzoomui::devToScreen(g.CurrentWindow, it.max);
  edzoomui::devToScreen(g.CurrentWindow, it.clipMin);  // (its clip rect in the same place, for the K-442 clipped check)
  edzoomui::devToScreen(g.CurrentWindow, it.clipMax);
  gDevLabels.items.push_back(std::move(it));
}
// The last-drawn item labelled `want` (a trailing '*': a label starting with the rest), rows of
// popups and menus first; nullptr when the last frame drew none.
const DevLabelItem* devFindLabel(const std::string& want) {
  const bool prefix = !want.empty() && want.back() == '*';
  const std::string w = prefix ? want.substr(0, want.size() - 1) : want;
  auto match = [&](const DevLabelItem& it) { return prefix ? it.label.compare(0, w.size(), w) == 0 : it.label == w; };
  const DevLabelItem* any = nullptr;
  for (auto it = gDevLabels.items.rbegin(); it != gDevLabels.items.rend(); ++it) {
    if (!match(*it)) continue;
    if (it->popup) return &*it;
    if (!any) any = &*it;
  }
  return any;
}

// K-442: "dialogfit [labels...]": every dialog shown (a window that never docks, a modal popup,
// floating; not Gridline's bars) against the work area between the bars: its rect, and whether it
// lies wholly inside. Then each label asked for: the last item so labelled, whether it is visible
// (inside its window's clip rect, inside the work area, and the front-most window under its centre
// is its own dialog: not covered by another window).
void devDialogFit(const std::vector<std::string>& labels, int frame) {
  ImGuiContext& g = *ImGui::GetCurrentContext();
  ImVec2 a0, a1;
  ui::WorkArea(a0, a1);
  const ImVec2 da = ui::DialogArea();
  std::printf("dialogfit frame %d: area %.0f,%.0f %.0f,%.0f dialogarea %.0fx%.0f\n", frame, static_cast<double>(a0.x), static_cast<double>(a0.y),
              static_cast<double>(a1.x), static_cast<double>(a1.y), static_cast<double>(da.x), static_cast<double>(da.y));
  constexpr float kTol = 0.5f;
  auto inside = [&](ImVec2 p0, ImVec2 p1) { return p0.x >= a0.x - kTol && p0.y >= a0.y - kTol && p1.x <= a1.x + kTol && p1.y <= a1.y + kTol; };
  auto dialog = [](const ImGuiWindow* w) {
    if (!w->WasActive || w->Hidden || w->DockIsActive || w != w->RootWindow) return false;
    if (w->Flags & (ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_ChildMenu)) return false;
    if (w->Flags & ImGuiWindowFlags_Modal) return true;
    if (w->Flags & ImGuiWindowFlags_Popup) return false;
    if (w->Name[0] == '#' && w->Name[1] == '#') return ui::IsDialogWindow(w);  // (a "##" dialog with a footer or body)
    return (w->Flags & ImGuiWindowFlags_NoDocking) != 0 || ui::IsDialogWindow(w);
  };
  for (const ImGuiWindow* w : g.Windows)
    if (dialog(w))
      std::printf("dialogfit window \"%s\" pos %.1f,%.1f size %.1fx%.1f inside %d\n", ui::stableWindowName(w->Name), static_cast<double>(w->Pos.x),
                  static_cast<double>(w->Pos.y), static_cast<double>(w->Size.x), static_cast<double>(w->Size.y),
                  inside(w->Pos, ImVec2(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y)) ? 1 : 0);
  for (const std::string& want : labels) {
    const DevLabelItem* it = nullptr;
    for (auto r = gDevLabels.items.rbegin(); r != gDevLabels.items.rend() && !it; ++r)
      if (r->label == want) it = &*r;
    if (!it) {
      std::printf("dialogfit item \"%s\" shown 0 visible 0\n", want.c_str());
      continue;
    }
    const bool clipped = it->min.x < it->clipMin.x - kTol || it->min.y < it->clipMin.y - kTol || it->max.x > it->clipMax.x + kTol || it->max.y > it->clipMax.y + kTol;
    const ImVec2 c((it->min.x + it->max.x) * 0.5f, (it->min.y + it->max.y) * 0.5f);
    const ImGuiWindow* front = nullptr;  // the front-most window under the item's centre (g.Windows: back to front)
    for (const ImGuiWindow* w : g.Windows)
      if (w->WasActive && !w->Hidden && w == w->RootWindow && !(w->Flags & (ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_NoInputs)) &&
          c.x >= w->Pos.x && c.y >= w->Pos.y && c.x < w->Pos.x + w->Size.x && c.y < w->Pos.y + w->Size.y)
        front = w;
    const ImGuiWindow* own = ImGui::FindWindowByID(it->root);
    const bool covered = !front || front->ID != it->root;
    std::printf("dialogfit item \"%s\" window \"%s\" rect %.1f,%.1f %.1f,%.1f shown 1 clipped %d inarea %d covered %d%s%s visible %d\n", want.c_str(),
                own ? ui::stableWindowName(own->Name) : "?", static_cast<double>(it->min.x), static_cast<double>(it->min.y), static_cast<double>(it->max.x),
                static_cast<double>(it->max.y), clipped ? 1 : 0, inside(it->min, it->max) ? 1 : 0, covered ? 1 : 0, covered && front ? " by " : "",
                covered && front ? ui::stableWindowName(front->Name) : "", !clipped && inside(it->min, it->max) && !covered ? 1 : 0);
  }
  std::fflush(stdout);
}

static bool gDevHelpTestWindow = false;  // K-482 H2: "helptestwindow": a hinted and an unhinted button (the coverage test)
static std::string gDevLastHint;  // hunt-1119: the hint the last frame showed (the dev input runs after it is cleared)
static bool gDevRectProbe = false;  // K-482 H5: the help test window's rectangle-hover probe (whatsthis)

// K-459: dev input that opens the windows and menus --show / --menu open at the start, during a run
// (one run checks them all): "devmenu <name> | off", "show <window> | none".
static bool windowDevCommand(App& app, const std::string& cmd, const std::string& w) {
  if (cmd == "devmenu") {  // a menu as --menu <name> opens it (open popups closed first)
    ImGui::ClosePopupsExceptModals();
    devMenuShow(w == "off" ? std::string() : w);
    return true;
  }
  if (cmd != "show") return false;
  app.showAbout = app.showShortcuts = app.showExport = app.showInfo = app.showPluginManager = app.showGroove = app.showMaster = false;
  app.showLivePads = app.showSettings = false;
  if (w == "about") app.showAbout = true;
  else if (w == "shortcuts") app.showShortcuts = true;
  else if (w == "export") app.showExport = true;
  else if (w == "info") app.showInfo = true;
  else if (w == "plugins") app.showPluginManager = true;
  else if (w == "groove") app.showGroove = true;
  else if (w == "master") app.showMaster = true;
  else if (w == "livepads") app.showLivePads = true;
  else if (w.rfind("settings:", 0) == 0) app.showSettings = true, app.settingsTab = std::atoi(w.c_str() + 9);
  return true;
}

static bool gDevCornerReport = false;  // K-499: "corners" (reported before the frame renders, with the layout's style in place)

void runDevInput(App& app, const std::vector<DevInputLine>& script, int frame) {
  ImGuiIO& io = ImGui::GetIO();
  static const bool labelsOn = (imhook::setDevLabelHook(&devLabelHook), true);  // "atitem": the items' labels from now on
  (void)labelsOn;
  // The scripted pointer stays put between commands (the backend would
  // otherwise report the real pointer whenever the window has focus).
  static ImVec2 pointer(-FLT_MAX, -FLT_MAX);
  // C44-06: not during a file drag from another program, whose position is the pointer (xdragui).
  if (pointer.x > -FLT_MAX && !xdragui::active()) io.AddMousePosEvent(pointer.x, pointer.y);
  if (devMomentum.left > 0) {  // the fling decays like an OS momentum phase (~0.9 per 60 Hz frame);
    // events land on two of every three frames, like OS event timing against frame timing
    if (devMomentum.left % 3 != 0) io.AddMouseWheelEvent(devMomentum.dx, devMomentum.dy);
    devMomentum.dx *= 0.9f;
    devMomentum.dy *= 0.9f;
    --devMomentum.left;
  }
  static int lastFrame = INT_MIN;  // a "waitfor" holds the frame: its commands run once
  const bool fresh = frame != lastFrame;
  lastFrame = frame;
  if (fresh && !devAimAgain.k.empty()) {  // (before this frame's commands: a newer "atparam" wins)
    const bool slot = app.fxEditor.first != kNoId && app.fxEditor.second >= 0;
    const int i = std::atoi(devAimAgain.k.c_str());
    const ParamId pid = slot ? slotParam(app.fxEditor.first, app.fxEditor.second, i) : channelPluginParam(app.settingsChannel, i);
    const char* zkey = slot ? "fxeditor" : "channelsettings";
    pui::DevItem it;
    if (frame > devAimAgain.until || ImGui::IsAnyMouseDown() || !pui::devItem(pid, it)) {
      devAimAgain.k.clear();
    } else if (!pui::devReveal(it, edzoomui::toScreen(zkey, ImVec2((it.x0 + it.x1) * 0.5f, (it.y0 + it.y1) * 0.5f)))) {
      pointer = edzoomui::toScreen(zkey, ImVec2((it.x0 + it.x1) * 0.5f + std::strtof(devAimAgain.dx.c_str(), nullptr),
                                                (it.y0 + it.y1) * 0.5f + std::strtof(devAimAgain.dy.c_str(), nullptr)));
      io.AddMousePosEvent(pointer.x, pointer.y);
      std::printf("atparam frame %d: param %s revealed at %.1f %.1f\n", frame, devAimAgain.k.c_str(), static_cast<double>(pointer.x),
                  static_cast<double>(pointer.y));
      devAimAgain.k.clear();
    }
  }
  // K-147: "fitall [frames]": every built-in plugin's editor opened in turn (effects in the
  // last slot of insert 1, instruments and note processors on a channel), each one's window
  // fit report (edfit) once its window has kept its size for two frames (at most `frames`
  // frames); "edfit done" at the end, and the app quits (the run never waits on its frame count).
  static struct {
    bool on = false;
    size_t i = 0;
    int f = 0, per = 12, stable = 0;
    ImVec2 last{0, 0};
    Uint32 t0 = 0;
    std::string shots;  // a directory: a screenshot of each one (<n>_<type>.ppm)
    ObjectId chan = kNoId;
    std::vector<std::string> types;
  } fit;
  for (const DevInputLine& l : script)
    if (fresh && l.frame == frame && l.cmd == "fitall") {
      fit = {};
      fit.on = true;
      fit.per = std::max(4, l.a0.empty() ? 12 : std::atoi(l.a0.c_str()));
      fit.shots = l.args.size() > 1 ? l.args[1] : std::string();
      const char* only = std::getenv("GRIDLINE_FIT_ONLY");  // comma separated types (dev aid)
      for (const auto& p : pluginCatalog())
        // (the sampler's settings are the Audio clip window, not a plugin window: no editor to fit;
        // Loupe's effect window is sized by the person and its editor fills it, so it has no fit either)
        if (!p.hidden && !isHostedType(p.type) && !clipwin::ownsType(p.type) && p.type != "gl.edison" &&
            (!only || (std::string(",") + only + ",").find("," + p.type + ",") != std::string::npos))
          fit.types.push_back(p.type);
    }
  devFitNoDraw = fit.on && fit.shots.empty();
  devFitHeader = fit.on && hdraudit::on();
  if (fresh && fit.on) {
    if (fit.i >= fit.types.size()) {
      std::printf("edfit done %zu\n", fit.types.size());
      std::fflush(stdout);
      fit.on = false;
      app.doc.markSaved();  // the plugins it added are not the user's: quit without asking
      SDL_Event q{};
      q.type = SDL_QUIT;
      SDL_PushEvent(&q);
    } else {
      const std::string& type = fit.types[fit.i];
      const PluginInfo* info = findPlugin(type);
      if (fit.f == 0) {
        fit.stable = 0;
        fit.last = ImVec2(0, 0);
        fit.t0 = SDL_GetTicks();
      }
      devFitNote = info && info->kind == PluginKind::NoteFx;
      if (hdraudit::on()) app.channelTab = devFitNote ? 1 : 0;  // (a note processor's panel stands on the Misc page)
      if (fit.f == 0 && info) {
        if (fit.chan != kNoId) app.doc.removeChannel(fit.chan);
        fit.chan = kNoId;
        app.settingsChannel = kNoId;
        app.fxEditor = {kNoId, -1};
        if (info->kind == PluginKind::Generator) {
          app.settingsChannel = fit.chan = app.addInstrument(type);
        } else if (info->kind == PluginKind::NoteFx) {
          app.settingsChannel = fit.chan = app.addInstrument("gl.hat");
          app.doc.addNoteFx(fit.chan, type);
        } else if (app.doc.song().mixer.size() > 1) {
          const ObjectId mt = app.doc.song().mixer[1].id;
          app.doc.setSlotPlugin(mt, kDefaultEffectSlots - 1, type);
          app.fxEditor = {mt, kDefaultEffectSlots - 1};
        }
        app.syncEngine();
      }
      const char* key = info && info->kind == PluginKind::Effect ? "fxeditor" : "channelsettings";
      const ImVec2 size = fit.f > 0 ? edzoomui::devWindowSize(key) : ImVec2(0, 0);
      fit.stable = size.x > 0 && size.x == fit.last.x && size.y == fit.last.y ? fit.stable + 1 : 0;
      fit.last = size;
      if (++fit.f >= fit.per || (fit.f >= 4 && fit.stable >= 2)) {
        std::printf("edfit plugin %s kind %d frames %d settled %d ms %llu\n", type.c_str(), info ? static_cast<int>(info->kind) : -1, fit.f,
                    fit.stable >= 2 ? 1 : 0, static_cast<unsigned long long>(SDL_GetTicks() - fit.t0));
        edzoomui::devDump(key);
        if (hdraudit::on()) hdraudit::print(type);
        if (!fit.shots.empty()) devShotPending = fit.shots + "/" + std::to_string(fit.i) + "_" + type + ".ppm";
        fit.f = 0;
        ++fit.i;
      }
    }
  }
  if (fresh && devWindowsLeft > 0) {
    --devWindowsLeft;
    devDumpWindows(frame);
  }
  if (fresh && devFlpAsk && frame == 3) {  // K-110 layout check: the FL export options window
    devFlpAsk = false;
    const char* name = std::getenv("GRIDLINE_DEV_FLP_NAME");  // K-538: tests give it a long file name
    flpexport::askAndStart(app, (std::filesystem::path(app.configDir()) / "dev-flp-export" / (name && *name ? name : "check.flp")).string(), false);
  }
  for (const auto& l : script) {
    if (!fresh || l.frame != frame) continue;
    if (l.cmd == "sdlwin") {  // K-153: the main window as the window system has it (Wayland checks)
      SDL_Window* w = SDL_GL_GetCurrentWindow();
      if (!w) continue;
      if (l.a0 == "size" && l.args.size() >= 3) {
        SDL_SetWindowSize(w, std::atoi(l.args[1].c_str()), std::atoi(l.args[2].c_str()));
      } else if (l.a0 == "fullscreen") {
        SDL_SetWindowFullscreen(w, l.a1 == "1" ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
      } else if (l.a0 == "maximize") {
        if (l.a1 == "1") SDL_MaximizeWindow(w); else SDL_RestoreWindow(w);
      } else if (l.a0 == "clipset" && l.args.size() >= 2) {
        std::printf("sdlwin frame %d: clipset %s\n", frame, SDL_SetClipboardText(l.args[1].c_str()) == 0 ? "ok" : SDL_GetError());
      } else if (l.a0 == "drop" && l.args.size() >= 2) {  // a file dropped by another program, as SDL reports it
        const Uint32 id = SDL_GetWindowID(w);
        SDL_Event e{};
        e.type = SDL_DROPBEGIN, e.drop.windowID = id;
        SDL_PushEvent(&e);
        e = SDL_Event{};
        e.type = SDL_DROPFILE, e.drop.windowID = id, e.drop.file = SDL_strdup(l.args[1].c_str());
        SDL_PushEvent(&e);
        e = SDL_Event{};
        e.type = SDL_DROPCOMPLETE, e.drop.windowID = id;
        SDL_PushEvent(&e);
      } else if (l.a0 == "clipget") {
        char* t = SDL_GetClipboardText();
        std::printf("sdlwin frame %d: clip \"%s\"\n", frame, t ? t : "");
        SDL_free(t);
      } else {
        int ww = 0, wh = 0, dw = 0, dh = 0;
        SDL_GetWindowSize(w, &ww, &wh);
        SDL_GL_GetDrawableSize(w, &dw, &dh);
        const Uint32 f = SDL_GetWindowFlags(w);
        const ImGuiIO& gio = ImGui::GetIO();
        SDL_Rect usableNow{};  // the display's usable area now, beside the one the start planned in
        SDL_GetDisplayUsableBounds(std::max(0, SDL_GetWindowDisplayIndex(w)), &usableNow);
        std::printf("sdlwin frame %d: driver %s window %dx%d drawable %dx%d imgui %.0fx%.0f fb-scale %.2f fullscreen %d maximized %d shown %d "
                    "focus %d displays %d display %d ui-scale %.2f planned-in %dx%d usable-now %dx%d\n",
                    frame, SDL_GetCurrentVideoDriver(), ww, wh, dw, dh, static_cast<double>(gio.DisplaySize.x), static_cast<double>(gio.DisplaySize.y),
                    static_cast<double>(gio.DisplayFramebufferScale.x), (f & SDL_WINDOW_FULLSCREEN) ? 1 : 0, (f & SDL_WINDOW_MAXIMIZED) ? 1 : 0,
                    (f & SDL_WINDOW_SHOWN) ? 1 : 0, (f & SDL_WINDOW_INPUT_FOCUS) ? 1 : 0, SDL_GetNumVideoDisplays(), SDL_GetWindowDisplayIndex(w),
                    static_cast<double>(uiscale::detected()), gPlannedIn.w, gPlannedIn.h, usableNow.w, usableNow.h);
      }
      std::fflush(stdout);
      continue;
    }
    if (viewports::devCommand(app, l.cmd, l.args, frame)) continue;  // J-113
    if (chromebanner::devCommand(l.cmd, l.args, frame)) continue;  // K-315: banner time <s> | run | next | stats
    if (pluginWindowDevCommand(app, l.cmd, l.args, frame)) continue;  // plugin windows, their channel strip
    if (l.cmd == "combofit") {  // K-547: combofit [all|clear]: every dropdown whose value did not fit its width so far (all: every one seen)
      if (!l.args.empty() && l.args[0] == "clear") {
        ui::combofit::clear();
      } else if (!l.args.empty() && l.args[0] == "buttons") {  // K-545: worded buttons of a fixed width too, from here on
        ui::combofit::watchButtons();
      } else {
        const bool all = !l.args.empty() && l.args[0] == "all";  // combofit all: every dropdown seen, with ok / MISS
        const std::string r = ui::combofit::report(all);
        std::printf("COMBOFIT %d\n%s", static_cast<int>(std::count(r.begin(), r.end(), '\n')), r.c_str());
      }
      std::fflush(stdout);
      continue;
    }
    if (renderui::devCommand(app, l.cmd, l.args, frame)) continue;  // K-254: render ...
    if (araui::devCommand(app, l.cmd, l.args)) continue;  // K-465: ara state | open | close | link | remove | print | capture
    if (packs::devCommand(app, l.cmd, l.args)) continue;  // K-15: loupe [pin <tab|below|left|right|float> | unpin]
    if (livetake::devCommand(app, l.cmd, l.args, frame)) continue;  // J-217: live recording checks
    if (idsweep::devCommand(l.cmd, l.args, frame)) continue;
    if (l.cmd == "mixcheck") {  // mixcheck measure | wide | narrow | advanced | main | open <n> | intended <n> | report
      std::string what;
      for (const std::string& x : l.args) what += (what.empty() ? "" : " ") + x;
      mixcheckui::dev(app, what);
      continue;
    }
    if (windowDevCommand(app, l.cmd, l.a0)) continue;  // K-459: devmenu <name> | off · show <window> | none  // 0.7.8: idconflicts · idsweep <windows> [max] [dwell] | stop | demo (IdSweep.h)
    if (recordrows::devCommand(app, l.cmd, l.args, frame)) continue;  // K-123: takes, input filter, recover, arming
    if (compui::devCommand(app, l.cmd, l.args, frame)) continue;  // K-358 R4: comp versions
    if (recsetupui::devCommand(app, l.cmd, l.args, frame)) continue;  // K-524: the record set-up question
    if (recmore::devCommand(app, l.cmd, l.args, frame)) continue;  // K-123 (0.7.7): quick punch, capture, start, latency
    if (gestureui::devCommand(app, l.cmd, l.args, frame, pointer)) continue;  // K-410: pinch, smartzoom, pan, gestures
    // The commands in parts, each a chain of its own: an else-if counts as one more nested block, and MSVC allows 128 (C1061).
    // tests/nesting_depth.py keeps every chain far from that: start a new part as below when one grows past about 30 commands.
    bool nextPart = false;
    if (l.cmd == "move") {
      pointer = ImVec2(std::strtof(l.a0.c_str(), nullptr), std::strtof(l.a1.c_str(), nullptr));
      io.AddMousePosEvent(pointer.x, pointer.y);
    }
    else if (l.cmd == "down" || l.cmd == "up") {
      const int b = std::atoi(l.a0.c_str());
      io.AddMouseButtonEvent(b, l.cmd == "down");
      if (b >= 0 && b < 8) gDevSystemButtons = l.cmd == "down" ? gDevSystemButtons | (1u << b) : gDevSystemButtons & ~(1u << b);
    }
    else if (l.cmd == "lostup") {  // 0.7.8: the button let go over another application: no event reaches Gridline
      const int b = std::atoi(l.a0.c_str());
      if (b >= 0 && b < 8) gDevSystemButtons &= ~(1u << b);
    }
    else if (l.cmd == "mousestate") {  // K-516: the buttons ImGui holds and the ones the system holds (bit per button)
      unsigned held = 0;
      for (int b = 0; b < ImGuiMouseButton_COUNT; ++b)
        if (ImGui::IsMouseDown(b)) held |= 1u << b;
      std::printf("mousestate frame %d: held %u system %u clips-offered %zu\n", frame, held, gDevSystemButtons, dragout::clipsOffered());
      std::fflush(stdout);
    }
    else if (l.cmd == "sdlrel") {
      // GitHub #93: "sdlrel dx dy": a pointer motion of (dx, dy) window pixels as the system reports it
      // at the window's edge: the place stops at the edge (clamped to the window), the travel goes on.
      SDL_Window* w = SDL_GL_GetCurrentWindow();
      int ww = 1, wh = 1;
      if (w) SDL_GetWindowSize(w, &ww, &wh);
      const int dx = std::atoi(l.a0.c_str()), dy = std::atoi(l.a1.c_str());
      devSdlPointer = {gl::clampSafe(devSdlPointer.first + dx, 0, std::max(0, ww - 1)), gl::clampSafe(devSdlPointer.second + dy, 0, std::max(0, wh - 1))};
      SDL_Event e{};
      e.type = SDL_MOUSEMOTION;
      e.motion.windowID = w ? SDL_GetWindowID(w) : 0;
      e.motion.x = devSdlPointer.first;
      e.motion.y = devSdlPointer.second;
      e.motion.xrel = dx;
      e.motion.yrel = dy;
      e.motion.state = gDevSystemButtons & 1u ? SDL_BUTTON_LMASK : 0;
      SDL_PushEvent(&e);
      pointer = ImVec2(-FLT_MAX, -FLT_MAX);
    }
    else if (l.cmd == "sdlmove" || l.cmd == "sdldown" || l.cmd == "sdlup") {
      // J-91: real SDL mouse events in window pixels (read next frame like the OS's): the path a
      // click takes through the backend and the interface scale.
      SDL_Event e{};
      SDL_Window* w = SDL_GL_GetCurrentWindow();
      if (l.cmd == "sdlmove") {
        const std::pair<int, int> from = devSdlPointer;
        devSdlPointer = {std::atoi(l.a0.c_str()), std::atoi(l.a1.c_str())};
        e.type = SDL_MOUSEMOTION;
        e.motion.windowID = w ? SDL_GetWindowID(w) : 0;
        e.motion.x = devSdlPointer.first;
        e.motion.y = devSdlPointer.second;
        e.motion.xrel = devSdlPointer.first - from.first;  // GitHub #93: the travel, as the system reports it
        e.motion.yrel = devSdlPointer.second - from.second;
      } else {
        e.type = l.cmd == "sdldown" ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
        e.button.windowID = w ? SDL_GetWindowID(w) : 0;
        e.button.button = static_cast<Uint8>(std::atoi(l.a0.c_str()) == 1 ? SDL_BUTTON_RIGHT : std::atoi(l.a0.c_str()) == 2 ? SDL_BUTTON_MIDDLE : SDL_BUTTON_LEFT);  // 1 right, 2 middle
        e.button.state = l.cmd == "sdldown" ? SDL_PRESSED : SDL_RELEASED;
        if (const int b = std::atoi(l.a0.c_str()); b >= 0 && b < 8)
          gDevSystemButtons = l.cmd == "sdldown" ? gDevSystemButtons | (1u << b) : gDevSystemButtons & ~(1u << b);
        e.button.clicks = 1;
        e.button.x = devSdlPointer.first;
        e.button.y = devSdlPointer.second;
      }
      SDL_PushEvent(&e);
      pointer = ImVec2(-FLT_MAX, -FLT_MAX);  // the scripted logical pointer gives way to the SDL one
    }
    else if (l.cmd == "sdlat") {  // J-91: the SDL pointer to the centre of a top bar button ("play", "stop", "rec", "metro")
      float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
      if (topBarButtonRect(l.a0.c_str(), x0, y0, x1, y1) || gl::padsview::devRect(l.a0, x0, y0, x1, y1)) {  // K-100: the Pads view's controls too
        if (l.a0.rfind("chroute", 0) == 0) {  // K-19: the channel window's targets show where its zoom puts them
          const ImVec2 p0 = edzoomui::toScreen("channelsettings", ImVec2(x0, y0)), p1 = edzoomui::toScreen("channelsettings", ImVec2(x1, y1));
          x0 = p0.x, y0 = p0.y, x1 = p1.x, y1 = p1.y;
        }
        const std::pair<int, int> from = devSdlPointer;
        devSdlPointer = {static_cast<int>(std::lround((x0 + x1) * 0.5f * devDragScale)), static_cast<int>(std::lround((y0 + y1) * 0.5f * devDragScale))};
        SDL_Event e{};
        SDL_Window* w = SDL_GL_GetCurrentWindow();
        e.type = SDL_MOUSEMOTION;
        e.motion.windowID = w ? SDL_GetWindowID(w) : 0;
        e.motion.x = devSdlPointer.first;
        e.motion.y = devSdlPointer.second;
        e.motion.xrel = devSdlPointer.first - from.first;
        e.motion.yrel = devSdlPointer.second - from.second;
        SDL_PushEvent(&e);
        pointer = ImVec2(-FLT_MAX, -FLT_MAX);
        std::printf("sdlat frame %d: %s at %d,%d (window pixels, scale %.2f)\n", frame, l.a0.c_str(), devSdlPointer.first, devSdlPointer.second,
                    static_cast<double>(devDragScale));
      } else {
        std::printf("sdlat frame %d: %s not shown\n", frame, l.a0.c_str());
      }
      std::fflush(stdout);
    }
    else if (l.cmd == "sdlctl" || l.cmd == "ctl") {
      // J-98: track sliders. "sdlctl <param> <frac|handle> [px]": the SDL pointer to a point of the
      // last drawn slider of parameter index <param> (fraction of its track, or its handle) plus px
      // logical pixels along the track. "ctl <param> <frac> [px]": prints the value and how far
      // (logical px) the handle is from where the pointer put it (frac, minus the grab offset px).
      pui::DevTrack tr;
      const uint32_t idx = static_cast<uint32_t>(std::atoi(l.a0.c_str()));
      if (!pui::devTrack(idx, tr)) {
        std::printf("%s frame %d: param %u not shown\n", l.cmd.c_str(), frame, idx);
      } else if (l.cmd == "sdlctl") {
        const double f = l.a1 == "handle" ? tr.norm : std::strtod(l.a1.c_str(), nullptr);
        const double px = l.a2.empty() ? 0.0 : std::strtod(l.a2.c_str(), nullptr);
        const double along = tr.horizontal ? tr.start + f * tr.len + px : tr.start + (1.0 - f) * tr.len - px;
        const double x = tr.horizontal ? along : tr.cross, y = tr.horizontal ? tr.cross : along;
        devSdlPointer = {static_cast<int>(std::lround(x * devDragScale)), static_cast<int>(std::lround(y * devDragScale))};
        SDL_Event e{};
        SDL_Window* w = SDL_GL_GetCurrentWindow();
        e.type = SDL_MOUSEMOTION;
        e.motion.windowID = w ? SDL_GetWindowID(w) : 0;
        e.motion.x = devSdlPointer.first;
        e.motion.y = devSdlPointer.second;
        SDL_PushEvent(&e);
        pointer = ImVec2(-FLT_MAX, -FLT_MAX);
      } else {
        const double want = std::strtod(l.a1.c_str(), nullptr) - (l.a2.empty() ? 0.0 : std::strtod(l.a2.c_str(), nullptr)) / std::max(1.0f, tr.len);
        const double off = (tr.norm - std::clamp(want, 0.0, 1.0)) * tr.len;
        std::printf("ctl frame %d: param %u value %.4f norm %.5f track %.1f px off %.3f px %s\n", frame, idx, tr.value, tr.norm,
                    static_cast<double>(tr.len), off, std::fabs(off) <= 1.0 ? "ok" : "MISS");
      }
      std::fflush(stdout);
    }
    else if (l.cmd == "sdlpt" || l.cmd == "pts") {
      // J-105: point editors (Convolver EQ / IR envelope). "sdlpt <name> <x> <v> [dx dy]": the SDL
      // pointer to x (0..1 of the editor's span) and value v (0..1), plus logical px; "sdlpt <name>
      // pt <i> [dx dy]": to point i. "pts <name>": the points, the drag and the undo position.
      pui::DevPoints g;
      if (!pui::devPoints(l.a0, g)) {
        std::printf("%s frame %d: %s not shown\n", l.cmd.c_str(), frame, l.a0.c_str());
      } else if (l.cmd == "sdlpt") {
        const auto num = [&](size_t i) { return i < l.args.size() ? std::strtod(l.args[i].c_str(), nullptr) : 0.0; };
        double fx = 0, fv = 0;
        if (l.a1 == "pt") {
          const size_t i = static_cast<size_t>(std::max(0, std::atoi(l.a2.c_str())));
          if (i < g.pts.size()) fx = g.pts[i][0] / std::max(1e-9, g.span), fv = g.pts[i][1];
        } else {
          fx = std::strtod(l.a1.c_str(), nullptr), fv = std::strtod(l.a2.c_str(), nullptr);
        }
        const double x = g.x0 + fx * (g.x1 - g.x0) + num(3), y = g.y1 - fv * (g.y1 - g.y0) + num(4);
        devSdlPointer = {static_cast<int>(std::lround(x * devDragScale)), static_cast<int>(std::lround(y * devDragScale))};
        SDL_Event e{};
        SDL_Window* w = SDL_GL_GetCurrentWindow();
        e.type = SDL_MOUSEMOTION;
        e.motion.windowID = w ? SDL_GetWindowID(w) : 0;
        e.motion.x = devSdlPointer.first;
        e.motion.y = devSdlPointer.second;
        SDL_PushEvent(&e);
        pointer = ImVec2(-FLT_MAX, -FLT_MAX);
      } else {
        std::printf("pts frame %d: %s n %zu drag %d hot %d undo %zu\n", frame, l.a0.c_str(), g.pts.size(), g.drag, g.hot,
                    app.doc.history().position());
        for (size_t i = 0; i < g.pts.size(); ++i)
          std::printf("  pt %zu x %.4f v %.4f k %.4f\n", i, g.pts[i][0] / std::max(1e-9, g.span), g.pts[i][1], g.pts[i][2]);
        // K-539: the screen span the points map into (x 0..1 of pts runs x0..x1), after the points
        std::printf("  area %.1f %.1f %.1f %.1f\n", static_cast<double>(g.x0), static_cast<double>(g.y0), static_cast<double>(g.x1),
                    static_cast<double>(g.y1));
      }
      std::fflush(stdout);
    }
    else if (l.cmd == "ptat") {
      // K-538: "ptat <name> <i>": where point i's handle is drawn against the scripted SDL pointer (logical px):
      // a dragged point should sit under the pointer (within 1 px on each axis: the pointer
      // lands on whole window pixels, so at 150 % a point can only be placed to two thirds of a design pixel).
      pui::DevPoints g;
      // ("ptat <name> drag": the point being dragged, whatever its index now: a point sorted past a neighbour)
      const bool shown = pui::devPoints(l.a0, g);
      const size_t i = static_cast<size_t>(std::max(0, l.a1 == "drag" ? g.drag : std::atoi(l.a1.c_str())));
      if (!shown || (l.a1 == "drag" && g.drag < 0) || (g.at.empty() ? i >= g.pts.size() : i >= g.at.size())) {
        std::printf("ptat frame %d: %s %zu not shown\n", frame, l.a0.c_str(), i);
      } else {
        const double ax = g.at.empty() ? g.x0 + g.pts[i][0] / std::max(1e-9, g.span) * (g.x1 - g.x0) : g.at[i].x;
        const double ay = g.at.empty() ? g.y1 - g.pts[i][1] * (g.y1 - g.y0) : g.at[i].y;
        const double px = devSdlPointer.first / static_cast<double>(devDragScale), py = devSdlPointer.second / static_cast<double>(devDragScale);
        // the larger of the two axes' distance; "ptat <name> <i> x": across only (a point that rides a curve up and down)
        const double off = l.a2 == "x" ? std::fabs(ax - px) : std::max(std::fabs(ax - px), std::fabs(ay - py));
        std::printf("ptat frame %d: %s %zu at %.2f %.2f pointer %.2f %.2f drag %d off %.2f %s\n", frame, l.a0.c_str(), i, ax, ay, px, py, g.drag,
                    off, off <= 1.0 ? "ok" : "MISS");
      }
      std::fflush(stdout);
    }
    else if (l.cmd == "setparam") {  // K-538: "setparam <owner id> <index> <value>": any parameter (a board LFO's Phase: index 2)
      app.doc.setParam(ParamId{static_cast<ObjectId>(std::strtoul(l.a0.c_str(), nullptr, 10)), static_cast<uint32_t>(std::strtoul(l.a1.c_str(), nullptr, 10))},
                       std::strtod(l.a2.c_str(), nullptr), false);
      app.syncEngine();
    }
    else if (l.cmd == "chanparam") {  // K-544: "chanparam <channel id> <index>": a parameter of a channel's instrument (its index in the plugin), and the undo position
      const ObjectId cid = static_cast<ObjectId>(std::strtoul(l.a0.c_str(), nullptr, 10));
      const int k = std::atoi(l.a1.c_str());
      const auto v = k >= 0 && app.doc.song().channel(cid) ? getParam(app.doc.song(), channelPluginParam(cid, k)) : std::nullopt;
      if (v)
        std::printf("chanparam frame %d: %d = %.4f undo %zu\n", frame, k, *v, app.doc.history().position());
      else
        std::printf("chanparam frame %d: %d not shown\n", frame, k);
      std::fflush(stdout);
    }
    else if (l.cmd == "fxparam") {  // K-535: "fxparam <index>": a parameter of the effect in the effect window, and the undo position
      const MixerTrack* mt = app.doc.song().mixerTrack(app.fxEditor.first);
      const int slot = app.fxEditor.second, k = std::atoi(l.a0.c_str());
      if (mt && slot >= 0 && slot < static_cast<int>(mt->slots.size()) && k >= 0 && k < static_cast<int>(mt->slots[static_cast<size_t>(slot)].plugin.params.size()))
        std::printf("fxparam frame %d: %d = %.4f undo %zu\n", frame, k, static_cast<double>(mt->slots[static_cast<size_t>(slot)].plugin.params[static_cast<size_t>(k)]),
                    app.doc.history().position());
      else
        std::printf("fxparam frame %d: %d not shown\n", frame, k);
      std::fflush(stdout);
    }
    else if (l.cmd == "devview") {  // K-538: "devview <name> <a> <b>": a view for a graph to show (GraphDev.h)
      pui::devViewRequest(l.a0, std::strtod(l.a1.c_str(), nullptr), std::strtod(l.a2.c_str(), nullptr));
    }
    else if (l.cmd == "dot") {
      // K-538: "dot <name>": a graph's live dot against its drawn line (logical px): on the line within 1 px.
      pui::DevDot d;
      if (!pui::devDot(l.a0, d)) {
        std::printf("dot frame %d: %s not shown\n", frame, l.a0.c_str());
      } else {
        // (the distance to the drawn line, not the y gap at the dot's x: that misleads where the line is steep)
        double off = static_cast<double>(d.dist);
        float want = 0;  // and, where the graph reports the engine's position, across at it
        const bool hasWant = pui::devDotWanted(l.a0, want);
        if (hasWant) off = std::max(off, std::fabs(static_cast<double>(d.x - want)));
        std::printf("dot frame %d: %s at %.2f %.2f line %.2f%s run %d drawn %d dist %.2f off %.2f %s\n", frame, l.a0.c_str(), static_cast<double>(d.x),
                    static_cast<double>(d.y), static_cast<double>(d.lineY), hasWant ? (" want " + std::to_string(want)).c_str() : "",
                    d.run ? 1 : 0, d.frame, static_cast<double>(d.dist), off, off <= 1.0 ? "ok" : "MISS");
      }
      std::fflush(stdout);
    }
    else if (l.cmd == "playmode") {  // K-4: "playmode song|pattern": the transport's play mode (the L key)
      app.engine.setMode(l.a0 == "pattern" ? PlayMode::Pattern : PlayMode::Song);
    }
    else if (l.cmd == "seekbeat") {  // J-91: the song position to a beat of the metronome ("2.5")
      // "seekbeat <beat> seek": also the set position (as a ruler click), where Stop returns
      const double beat = std::strtod(l.a0.c_str(), nullptr);
      const MeterMap mm(app.doc.song());
      Tick to = static_cast<Tick>(beat * static_cast<double>(app.doc.song().beatTicks()));
      if (!mm.constant() && app.engine.mode() != PlayMode::Pattern) {
        // K-193: the metronome's beats in song time (MeterMap::beatCount): each section counts its
        // own beats, a short section's rounded up.
        const auto& segs = mm.segments();
        double n = 0;
        for (size_t i = 0; i < segs.size(); ++i) {
          const MeterSeg& g = segs[i];
          const double inSeg = i + 1 < segs.size() ? static_cast<double>((segs[i + 1].start - g.start + g.beat - 1) / g.beat) : 1e300;
          if (beat < n + inSeg) {
            to = g.start + static_cast<Tick>((beat - n) * static_cast<double>(g.beat));
            if (i + 1 < segs.size()) to = std::min(to, segs[i + 1].start);
            break;
          }
          n += inSeg;
        }
      }
      app.engine.setPosition(to, l.a1 == "seek");
    }
    else if (l.cmd == "metro") {  // J-91: metronome state and its glyph's pose (J-97: +1 / -1)
      // (the song plays on in real time: "drawn" is the beat the shown pose was drawn for, "beat" the one now)
      // (and whether it ticked then, from which beat: the one it was switched on in)
      double anchor = 0;
      const bool ticked = topBarMetronomeTicking(&anchor);
      std::printf("metro frame %d: on %d playing %d mirror %.3f beat %.3f drawn %.3f ticking %d from %.0f\n", frame, app.metronome ? 1 : 0,
                  app.engine.playing() ? 1 : 0, static_cast<double>(topBarMetronomeMirror()),
                  app.engine.mode() != PlayMode::Pattern  // K-193: song time counts the meter map's beats (as the top bar)
                      ? MeterMap(app.doc.song()).beatCount(app.engine.position())
                      : app.engine.position() / static_cast<double>(std::max<Tick>(1, app.doc.song().beatTicks())),
                  topBarMetronomeBeat(), ticked ? 1 : 0, anchor);
      std::fflush(stdout);
    }
    else if (l.cmd == "rectof") {  // K-452: "rectof <name> [<name>...]": where noted rectangles (sdlat targets) sit, in logical px
      std::vector<std::string> names = l.args;
      if (names.empty() && !l.a0.empty()) names.push_back(l.a0);
      std::printf("rectof frame %d:", frame);
      for (const std::string& n : names) {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        if (topBarButtonRect(n.c_str(), x0, y0, x1, y1))
          std::printf(" %s %.1f %.1f %.1f %.1f", n.c_str(), static_cast<double>(x0), static_cast<double>(y0), static_cast<double>(x1), static_cast<double>(y1));
        else std::printf(" %s -", n.c_str());
      }
      std::printf("\n");
      std::fflush(stdout);
    }
    else if (l.cmd == "clipsmetro") {  // 0.7.8: the Clips metronome box: on, its beat pose, its menu, and where it and its neighbours sit
      bool left = false, menu = false;
      clipsMetronomeState(&left, &menu);
      std::printf("clipsmetro frame %d: on %d playing %d left %d menu %d countin %d beat %.3f", frame, app.metronome ? 1 : 0, app.engine.playing() ? 1 : 0,
                  left ? 1 : 0, menu ? 1 : 0, app.countInBars,
                  app.engine.mode() != PlayMode::Pattern ? MeterMap(app.doc.song()).beatCount(app.engine.position())
                                                          : app.engine.position() / static_cast<double>(std::max<Tick>(1, app.doc.song().beatTicks())));
      for (const char* n : {"clipssig", "metro", "clipsmetroarrow", "clipsquant"}) {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        if (topBarButtonRect(n, x0, y0, x1, y1)) std::printf(" %s %.1f %.1f %.1f %.1f", n, static_cast<double>(x0), static_cast<double>(y0), static_cast<double>(x1), static_cast<double>(y1));
        else std::printf(" %s -", n);
      }
      std::printf("\n");
      std::fflush(stdout);
    }
    else if (l.cmd == "recording") {
      std::printf("recording frame %d: armed %d\n", frame, app.recordArmed ? 1 : 0);
      std::fflush(stdout);
    }
    else if (l.cmd == "wheel") io.AddMouseWheelEvent(0, std::strtof(l.a0.c_str(), nullptr));
    else if (l.cmd == "scroll") io.AddMouseWheelEvent(std::strtof(l.a0.c_str(), nullptr), std::strtof(l.a1.c_str(), nullptr));
    else if (l.cmd == "momentum") devMomentum = {std::strtof(l.a0.c_str(), nullptr), std::strtof(l.a1.c_str(), nullptr), std::atoi(l.a2.c_str())};
    else if (l.cmd == "trace") devTrace = l.a0 != "off";
    else if (l.cmd == "theme" && (l.a0 == "dark" || l.a0 == "light" || l.a0 == "high-dark" || l.a0 == "high-light")) {
      // "theme dark|light|high-dark|high-light": as View > Dark theme or Settings > Appearance does (K-475 A3)
      const dispconf::Snapshot before = dispconf::take(app.settings, dispconf::themeKeys());
      theme::modeToSettings(l.a0 == "dark"        ? theme::Mode::Dark
                            : l.a0 == "light"     ? theme::Mode::Light
                            : l.a0 == "high-dark" ? theme::Mode::HighDark
                                                  : theme::Mode::HighLight,
                            app.settings);
      theme::applyFromSettings(app.settings);
      ::gl::ui::confirmTheme(app, before, "Theme");
      std::fprintf(stderr, "DEV_THEME %s frame %d\n", l.a0.c_str(), ImGui::GetFrameCount());
    }
    else if (l.cmd == "theme" && (l.a0 == "brightness" || l.a0 == "whitetext")) {  // K-177: as Settings > Theme does
      const dispconf::Snapshot before = dispconf::take(app.settings, dispconf::themeKeys());
      theme::Tweaks t = theme::tweaksFromSettings(app.settings);
      if (l.a0 == "brightness") t.brightness = std::clamp(std::strtof(l.a1.c_str(), nullptr), -1.0f, 1.0f);
      else t.whiteText = l.a1 == "on";
      theme::tweaksToSettings(t, app.settings);
      theme::applyFromSettings(app.settings);
      ::gl::ui::confirmTheme(app, before, "Theme");
      std::fprintf(stderr, "DEV_THEME %s %s frame %d\n", l.a0.c_str(), l.a1.c_str(), ImGui::GetFrameCount());
    }
    else if (l.cmd == "setting") {  // J-188: "setting <key> on|off": a switch changed as the Settings dialog does (live)
      if (l.a1 == "on" || l.a1 == "off") app.settings.set(l.a0, l.a1 == "on");
      else if (!l.a1.empty()) app.settings.set(l.a0, std::strtod(l.a1.c_str(), nullptr));  // K-136: "setting <key> <number>"
    } else if (l.cmd == "toasts" && l.a0 == "list") {  // K-473 S6: "toasts list": the notification cards up now (English)
      std::printf("toasts frame %d: %zu\n", frame, app.toasts.size());
      for (const Toast& t : app.toasts) std::printf("  toast %s: %s\n", t.error ? "error" : t.warning ? "warning" : "info", t.english.c_str());
      std::fflush(stdout);
    } else if (l.cmd == "stall") {  // K-472 V9 (dev): stall <ms>: the UI thread waits, as on a loaded machine (timing checks)
      std::this_thread::sleep_for(std::chrono::milliseconds(std::clamp(std::atoi(l.a0.c_str()), 0, 10000)));
    } else if (l.cmd == "toasts") app.toasts.clear();  // J-78: "toasts clear": no notification cards (control runs)
    else if (l.cmd == "toastaction") {  // K-112c checkpoint 55: "toastaction <n>": button n of the newest offer
      const bool ran = app.runToastAction(static_cast<size_t>(std::max(0, std::atoi(l.a0.c_str()))));
      std::printf("toastaction %s frame %d: %s\n", l.a0.c_str(), frame, ran ? "ran" : "none");
      std::fflush(stdout);
    } else {
      nextPart = true;
    }
    if (nextPart) {
    nextPart = false;
    if (l.cmd == "notify" && !l.args.empty()) {  // K-534 (dev): notify plain|error|warning|offer "<text>": a notice as the app posts them
      std::string text;
      for (size_t i = 1; i < l.args.size(); ++i) text += (i > 1 ? " " : "") + l.args[i];
      for (size_t at = text.find("\\n"); at != std::string::npos; at = text.find("\\n", at)) text.replace(at, 2, "\n");  // (\n: a line of its own)
      if (l.a0 == "error") {
        app.notify(text, true);
      } else if (l.a0 == "offer") {  // two buttons, as an offer card has
        app.notifyAction(text, {{"OK", [] {}}, {"Show", [] {}}}, 1e9);
      } else {
        app.notifyAction(text, {}, 1e9);  // (held up: a screenshot finds it)
        if (l.a0 == "warning" && !app.toasts.empty()) app.toasts.back().warning = true;
      }
    } else if (l.cmd == "logtail") {  // #37 (dev): logtail [n]: the log's last n entries (1 by default), one line each
      const std::vector<logging::Entry> all = logging::entries();
      const size_t n = std::min(all.size(), static_cast<size_t>(std::max(1, l.a0.empty() ? 1 : std::atoi(l.a0.c_str()))));
      for (size_t i = all.size() - n; i < all.size(); ++i) std::printf("logtail frame %d: %s\n", frame, logging::format(all[i]).c_str());
      std::fflush(stdout);
    } else if (l.cmd == "toastrects") {  // K-534: the cards' rectangles last frame (stacking checks)
      std::printf("toastrects frame %d\n%s", frame, devToastRects().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "toastlist") {  // checkpoint 55: the cards up now, with their buttons
      std::printf("toastlist frame %d: %zu\n", frame, app.toasts.size());
      for (const Toast& t : app.toasts) {
        std::string acts;
        for (const Toast::Action& ac : t.actions) {
          acts += " [" + ac.label + "]";
        }
        if (t.warning) acts += " {warning}";  // K-532 (f)
        if (!t.closable) acts += " {no-close}";
        std::string text;  // (K-533: a line break shows as \n, one card to a line)
        for (char ch : t.english) text += ch == '\n' ? std::string("\\n") : std::string(1, ch);
        std::printf("  toast \"%s\"%s\n", text.c_str(), acts.c_str());
      }
      std::fflush(stdout);
    }
    else if (l.cmd == "mod") {
      const bool on = std::atoi(l.a1.c_str()) != 0;
      // (macOS: "ctrl" is the physical Ctrl key, "super" the Cmd key — ImGui swaps them)
      ImGuiKey k = l.a0 == "ctrl" ? ImGuiMod_Ctrl : l.a0 == "shift" ? ImGuiMod_Shift : l.a0 == "super" ? ImGuiMod_Super : ImGuiMod_Alt;
      io.AddKeyEvent(k, on);
    } else if (l.cmd == "key" && l.a0.size() == 1 && l.a0[0] >= 'a' && l.a0[0] <= 'z') {
      ImGuiKey k = static_cast<ImGuiKey>(ImGuiKey_A + (l.a0[0] - 'a'));
      io.AddKeyEvent(k, true);
      io.AddKeyEvent(k, false);
    } else if (l.cmd == "key" && l.a0.size() == 1 && l.a0[0] >= '0' && l.a0[0] <= '9') {  // the digit row (the Stage's 0: reset)
      ImGuiKey k = static_cast<ImGuiKey>(ImGuiKey_0 + (l.a0[0] - '0'));
      io.AddKeyEvent(k, true);
      io.AddKeyEvent(k, false);
    } else if (l.cmd == "key" && l.a0 == "space") {
      io.AddKeyEvent(ImGuiKey_Space, true);
      io.AddKeyEvent(ImGuiKey_Space, false);
    } else if (l.cmd == "key" && l.a0.size() >= 2 && l.a0.size() <= 3 && l.a0[0] == 'f' && std::atoi(l.a0.c_str() + 1) >= 1 &&
               std::atoi(l.a0.c_str() + 1) <= 12) {  // K-124: function keys (f2 rename, f12 close all)
      const ImGuiKey k = static_cast<ImGuiKey>(ImGuiKey_F1 + (std::atoi(l.a0.c_str() + 1) - 1));
      io.AddKeyEvent(k, true);
      io.AddKeyEvent(k, false);
    } else if (l.cmd == "key" && (l.a0 == "pageup" || l.a0 == "pagedown" || l.a0 == "home" || l.a0 == "end" || l.a0 == "kpenter")) {  // K-160
      const ImGuiKey k = l.a0 == "pageup" ? ImGuiKey_PageUp : l.a0 == "pagedown" ? ImGuiKey_PageDown : l.a0 == "home" ? ImGuiKey_Home
                       : l.a0 == "end" ? ImGuiKey_End : ImGuiKey_KeypadEnter;
      io.AddKeyEvent(k, true);
      io.AddKeyEvent(k, false);
    } else if (l.cmd == "keyhold" && (l.a0 == "up" || l.a0 == "down" || l.a0 == "enter" || l.a0 == "kpenter" || l.a0 == "escape")) {  // K-160: "keyhold down 1" presses an arrow and keeps it held ("0" lets go)
      io.AddKeyEvent(l.a0 == "up" ? ImGuiKey_UpArrow : l.a0 == "down" ? ImGuiKey_DownArrow : l.a0 == "enter" ? ImGuiKey_Enter
                     : l.a0 == "kpenter" ? ImGuiKey_KeypadEnter : ImGuiKey_Escape, l.a1 != "0");
    } else if (l.cmd == "key" && l.a0 == "escape") {  // Q-3: cancel a drag
      io.AddKeyEvent(ImGuiKey_Escape, true);
      io.AddKeyEvent(ImGuiKey_Escape, false);
    } else if (l.cmd == "key" && l.a0 == "backslash") {  // K-270: the Stage's rooms column
      io.AddKeyEvent(ImGuiKey_Backslash, true);
      io.AddKeyEvent(ImGuiKey_Backslash, false);
    } else if (l.cmd == "key" && (l.a0 == "left" || l.a0 == "right" || l.a0 == "up" || l.a0 == "down" || l.a0 == "enter" || l.a0 == "delete" || l.a0 == "insert" || l.a0 == "tab")) {
      // J-141: launcher keyboard checks
      const ImGuiKey k = l.a0 == "left" ? ImGuiKey_LeftArrow : l.a0 == "right" ? ImGuiKey_RightArrow : l.a0 == "up" ? ImGuiKey_UpArrow
                       : l.a0 == "down" ? ImGuiKey_DownArrow : l.a0 == "enter" ? ImGuiKey_Enter : l.a0 == "tab" ? ImGuiKey_Tab : l.a0 == "insert" ? ImGuiKey_Insert : ImGuiKey_Delete;
      io.AddKeyEvent(k, true);
      io.AddKeyEvent(k, false);
    } else if (l.cmd == "text") {  // J-182: typed characters into the focused text field ("text 2:1:000", quotes group words)
      std::string typed;
      for (size_t i = 0; i < l.args.size(); ++i) typed += (i ? " " : "") + l.args[i];
      io.AddInputCharactersUTF8(typed.c_str());
    } else if (l.cmd == "langnames") {  // K-545i: each language's name as Settings shows it, whole in its own script or English
      for (const auto& lg : i18n::available(app.languageDir())) {
        const std::string shown = ui::languageShown(lg.code, lg.name, app.fontRegular);
        std::printf("langname %s %s %s %s\n", lg.code.c_str(), shown == lg.name ? "own" : "english", ui::drawsWhole(shown, app.fontRegular) ? "whole" : "missing",
                    shown.c_str());
      }
    } else if (l.cmd == "hint") {  // hunt-1119: the hint (status line, Quick help) the last frame showed
      std::printf("hint frame %d: %s\n", frame, gDevLastHint.c_str());
    } else if (l.cmd == "notes") {  // Q-3: the piano roll's notes (current pattern, selected channel) and selection
      const Song& s = app.doc.song();
      const Pattern* p = s.pattern(app.curPattern);
      const auto* ns = p && p->notes.count(app.selChannel) ? &p->notes.at(app.selChannel) : nullptr;
      std::printf("notes frame %d: %zu notes, %zu selected\n", frame, ns ? ns->size() : size_t(0), app.piano.selected.size());
      if (ns)
        for (size_t i = 0; i < ns->size(); ++i) {
          const Note& n = (*ns)[i];
          std::printf("  note %zu start %lld len %lld pitch %d vel %d pan %d color %d slide %d group %d sel %d bend %zu", i, static_cast<long long>(n.start),
                      static_cast<long long>(n.length), n.pitch, n.velocity, n.pan, n.color, n.slide ? 1 : 0, n.group, app.piano.selected.count(i) ? 1 : 0,
                      n.bend.size());
          for (const auto& b : n.bend) {  // K-25 (K-28: the curve amount when set)
            std::printf(" %.2f:%.2f:%d", static_cast<double>(b.tick), static_cast<double>(b.semis), b.curve);
            if (b.tension != 0.f) std::printf(":%.2f", static_cast<double>(b.tension));
          }
          if (!n.timbre.empty() || !n.pressure.empty())  // K-479 P6b: the note's other expression lanes (points, the last value)
            std::printf(" timbre %zu:%.2f pressure %zu:%.2f", n.timbre.size(), n.timbre.empty() ? 0.0 : static_cast<double>(n.timbre.back().semis),
                        n.pressure.size(), n.pressure.empty() ? 0.0 : static_cast<double>(n.pressure.back().semis));
          if (n.vib.active())  // K-262: depth (cents), rate, sync, fade in, fade out, delay, shape
            std::printf(" vib %.0f %.2f %d %.2f %.2f %.2f %d", static_cast<double>(n.vib.depth), static_cast<double>(n.vib.rate), n.vib.sync ? 1 : 0,
                        static_cast<double>(n.vib.fadeIn), static_cast<double>(n.vib.fadeOut), static_cast<double>(n.vib.delay), n.vib.shape);
          std::printf("\n");
        }
      std::fflush(stdout);
    } else if (l.cmd == "noteregion") {  // K-560: noteregion <tick> <tick>: opens a note's reference to that range (current pattern and channel)
      noteref::open(app, noteref::regionRef(app, app.curPattern, app.selChannel, std::atoll(l.a0.c_str()), std::atoll(l.a1.c_str()), 1), 1);
    } else if (l.cmd == "beside") {  // K-571: beside <rack row> <place>: that channel edited beside the piano roll's, with that note selected
      const auto& chs = app.doc.song().channels;
      if (const size_t r = static_cast<size_t>(std::max(0, std::atoi(l.a0.c_str()))); r < chs.size()) {
        app.piano.editChannels.insert(chs[r].id);
        app.piano.editSel[chs[r].id] = {static_cast<size_t>(std::max(0, std::atoi(l.a1.c_str())))};
      }
    } else if (l.cmd == "rackrow") {  // K-22: the selected channel's rack steps in the current pattern (velocities, 0 = off)
      const Pattern* p = app.doc.song().pattern(app.curPattern);
      const auto* row = p && p->steps.count(app.selChannel) ? &p->steps.at(app.selChannel) : nullptr;
      size_t on = 0;
      if (row)
        for (uint8_t v : *row) on += v > 0;
      std::printf("rackrow frame %d: %zu steps, undo %zu, row", frame, on, app.doc.history().position());
      if (row)
        for (uint8_t v : *row) std::printf(" %d", v);
      std::printf("\n");
      std::fflush(stdout);
    } else if (l.cmd == "transport") {
      std::printf("transport frame %d: pos %.0f playing %d seek %.0f mode %d\n", frame, app.engine.position(), app.engine.playing() ? 1 : 0,
                  app.engine.seekPosition(), static_cast<int>(app.engine.mode()));
      std::fflush(stdout);
    } else if (l.cmd == "sdlkey" || l.cmd == "focuslost" || l.cmd == "focusgained") {
      // J-109: a real SDL key down / up ("sdlkey z down", "sdlkey z up ctrl") or the
      // main window losing focus (to another application or window).
      SDL_Event e{};
      SDL_Window* w = SDL_GL_GetCurrentWindow();
      if (l.cmd != "sdlkey" && !l.a0.empty()) w = SDL_GetWindowFromID(viewports::sdlWindowOf(l.a0));  // J-113: "focuslost <window>"
      if (l.cmd != "sdlkey") {  // 0.7.8: "focusgained": the keys come back (Command-Tab back to Gridline)
        e.type = SDL_WINDOWEVENT;
        e.window.event = l.cmd == "focuslost" ? SDL_WINDOWEVENT_FOCUS_LOST : SDL_WINDOWEVENT_FOCUS_GAINED;
        e.window.windowID = w ? SDL_GetWindowID(w) : 0;
      } else {
        const bool down = l.a1 != "up";
        e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
        e.key.windowID = w ? SDL_GetWindowID(w) : 0;
        e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
        e.key.keysym.sym = l.a0.empty() ? 0 : static_cast<SDL_Keycode>(l.a0[0]);
        // K-112c: a key by its name ("escape", "tab", "return", "left"): before, "sdlkey escape" sent
        // its first letter, 'e' (a script that meant to close a menu left it open).
        if (l.a0.size() > 1 && l.a0[0] != '#' && l.a0[1] != '@')
          if (const SDL_Keycode named = SDL_GetKeyFromName(l.a0.c_str()); named != SDLK_UNKNOWN) e.key.keysym.sym = named;
        e.key.keysym.scancode = SDL_GetScancodeFromKey(e.key.keysym.sym);
        if (l.a0.size() == 3 && l.a0[1] == '@')  // ";@z": the key in the Z position types ';' (another layout)
          e.key.keysym.scancode = static_cast<SDL_Scancode>(TypingKeyboard::positionOfKey(l.a0[2]));
        if (l.a0.size() > 1 && l.a0[0] == '#') {  // K-175: "#86", a key by its scan code (keypad -, a modifier...)
          e.key.keysym.scancode = static_cast<SDL_Scancode>(std::clamp(std::atoi(l.a0.c_str() + 1), 0, SDL_NUM_SCANCODES - 1));
          e.key.keysym.sym = SDL_GetKeyFromScancode(e.key.keysym.scancode);
          // GitHub #79: with a layout standing in for the computer's ("keys system"), the key types what that layout does there.
          const int sc = e.key.keysym.scancode;
          if (keycaps::simulatedSystem() != TypingLayout::Computer && ((sc >= 4 && sc <= 39) || (sc >= 45 && sc <= 56 && sc != 50)))
            e.key.keysym.sym = keycaps::systemChar(sc);
        }
        e.key.keysym.mod = static_cast<Uint16>(devKeyMods(l.a2));  // "ctrl", "super", "shift", "ctrl+shift"...
        e.key.repeat = down && l.a2.find("repeat") != std::string::npos ? 1 : 0;  // K-175: "sdlkey ] down repeat"
        // GitHub issue #52: "orphan" among the mods sends the key naming no window, as SDL does while
        // the system never said which window has the keyboard focus.
        if (l.a2.find("orphan") != std::string::npos) e.key.windowID = 0;
      }
      SDL_PushEvent(&e);
    } else if (l.cmd == "sdltext") {  // GitHub issue #52: "sdltext <text> [orphan]": typed text as SDL sends it
      SDL_Event e{};
      e.type = SDL_TEXTINPUT;
      SDL_Window* w = SDL_GL_GetCurrentWindow();
      e.text.windowID = l.a1 == "orphan" || !w ? 0 : SDL_GetWindowID(w);
      std::snprintf(e.text.text, sizeof e.text.text, "%s", l.a0.c_str());
      SDL_PushEvent(&e);
    } else if (l.cmd == "typing" && l.a0 == "show") {  // the notes held, octave and velocity
      std::printf("typing notes");
      for (int p : app.typing.heldNotes()) std::printf(" %d", p);
      std::printf(" octave %d velocity %d chord %d\n", app.typing.octave, app.typing.velocity, app.typing.chordMode ? 1 : 0);
      std::fflush(stdout);
    } else if (l.cmd == "typing" && l.a0 == "count") {  // GitHub #88: the engine's live note-ons and note-offs so far
      std::printf("typing count %s on %llu off %llu folded %u\n", l.a1.c_str(), static_cast<unsigned long long>(app.engine.liveNoteCount()),
                  static_cast<unsigned long long>(app.engine.liveNoteOffCount()), gKeyPairs.folded());
      std::fflush(stdout);
    } else if (l.cmd == "armstate") {  // GitHub #89: the input device, the engine's input channels and each mixer track's arm and input
      std::printf("armstate frame %d: device [%s] inputs %d status [%s]\n", frame, app.audioInputDevice.c_str(), app.engine.inputChannels(),
                  app.audioInputStatus.c_str());
      const Song& s = app.doc.song();
      for (size_t i = 0; i < s.mixer.size(); ++i)
        if (s.mixer[i].armed || s.mixer[i].input >= 0)
          std::printf("  arm %zu armed %d input %d stereo %d\n", i, s.mixer[i].armed ? 1 : 0, s.mixer[i].input, s.mixer[i].inputStereo ? 1 : 0);
      std::fflush(stdout);
    } else if (l.cmd == "typing" && l.a0 == "select") {  // GitHub #42: typing select <channel index or name> [open]: as a click on the channel (open: its editor too)
      const Song& s = app.doc.song();
      const std::string which = l.args.size() > 1 ? l.args[1] : l.a1;  // (a quoted name may hold spaces)
      const std::string how = l.args.size() > 2 ? l.args[2] : l.a2;
      ObjectId id = kNoId;
      for (const Channel& c : s.channels)
        if (c.name == which) id = c.id;
      const bool digits = !which.empty() && which.find_first_not_of("0123456789") == std::string::npos;
      if (id == kNoId && digits && static_cast<size_t>(std::atoi(which.c_str())) < s.channels.size())
        id = s.channels[static_cast<size_t>(std::atoi(which.c_str()))].id;
      if (id != kNoId) {
        app.selectChannel(id);
        if (how == "open") app.settingsChannel = id;
      }
    } else if (l.cmd == "typing" && l.a0 == "where") {  // GitHub #42: the channel the keys play, the notes held, the octave and its counting
      const Channel* c = app.doc.song().channel(app.selChannel);
      std::printf("typing where frame %d: channel \"%s\" type %s notes", frame, c ? c->name.c_str() : "-", c ? c->plugin.type.c_str() : "-");
      for (int p : app.typing.heldNotes()) std::printf(" %d", p);
      std::printf(" octave %d base %d tracker %d arow %d steps %d\n", app.typing.octave, app.typing.baseNote(), app.typing.trackerOctaves ? 1 : 0,
                  app.typing.aRow ? 1 : 0, app.typing.octaveSteps());
      std::fflush(stdout);
    } else if (l.cmd == "typing" && l.a0 == "octave") {  // K-175: the octave, the steps keys made, the pattern, zoom
      std::printf("typing octave %d steps %d pattern %d notes %zu\n", app.typing.octave, app.typing.octaveSteps(),
                  app.doc.song().patternIndex(app.curPattern), app.typing.heldNotes().size());
      std::fflush(stdout);
    } else {
      nextPart = true;
    }
    }  // (end of this part)
    if (nextPart) {
    nextPart = false;
    if (l.cmd == "typing" && l.a0 == "layout") {  // K-113: typing layout <id> (standard, qwertz, azerty, dvorak, colemak, computer)
      setTypingLayout(app, typingLayoutFromId(l.a1));
    } else if (l.cmd == "typing" && l.a0 == "labels") {  // K-113: the layout in use and every typing key's name
      std::printf("typing labels %s:", typingLayoutId(typingLayout));
      for (const char* k = "zsxdcvgbhnjm,l.;/q2w3er5t6y7ui9o0p[]-=\\'"; *k; ++k) std::printf(" %s", typingKeyName(*k).c_str());
      std::printf("\n");
      std::fflush(stdout);
    } else if (l.cmd == "keys" && l.a0 == "say") {  // GitHub #79: "keys say <id>": My keys say (computer, qwerty, qwertz, azerty, dvorak, colemak)
      setTypingLayout(app, keycaps::capsFromId(l.a1));
    } else if (l.cmd == "keys" && l.a0 == "system") {  // GitHub #79: "keys system <id>": a listed layout stands in for the computer's (computer: the real one)
      keycaps::simulateSystem(keycaps::capsFromId(l.a1));
    } else if (l.cmd == "keys" && l.a0 == "label") {  // GitHub #79: "keys label <command>": what menus show for it, then every chord
      const char* lab = keys::label(l.a1.c_str());
      std::printf("keys label %s: %s [%s]\n", l.a1.c_str(), lab ? lab : "-", keys::labels(l.a1.c_str()).c_str());
      std::fflush(stdout);
    } else if (l.cmd == "keys" && l.a0 == "state") {  // GitHub #79: the choice, the computer's layout, the punctuation rule, keys without a key
      std::printf("keys state say %s system %s bytyped %d missing", keycaps::capsId(keycaps::caps()), keycaps::capsId(keycaps::simulatedSystem()),
                  keycaps::punctuationByTyped() ? 1 : 0);
      for (int k = 1; k < static_cast<int>(keys::Key::Count); ++k)
        if (keycaps::positionOf(static_cast<keys::Key>(k)) == 0) std::printf(" %s", keys::keyName(static_cast<keys::Key>(k)));
      std::printf("\n");
      std::fflush(stdout);
    } else if (l.cmd == "keys" && l.a0 == "down") {  // GitHub #79: the keys the shortcuts see held (after "sdlkey ... down")
      std::printf("keys down:");
      for (int k = 1; k < static_cast<int>(keys::Key::Count); ++k)
        if (ImGui::IsKeyDown(keys::toImGui(static_cast<keys::Key>(k)))) std::printf(" %s", keys::keyName(static_cast<keys::Key>(k)));
      std::printf("\n");
      std::fflush(stdout);
    } else if (l.cmd == "typing" && l.a0 == "state") {  // the typing keyboard on or off, and Settings > MIDI's start choice
      std::printf("typing state %s atstart %s\n", app.typingKeyboard ? "on" : "off", app.settings.getString("keys.typingAtStart").c_str());
      std::fflush(stdout);
    } else if (l.cmd == "recopt" && l.a0 == "show") {  // K-226: the record options to stdout
      const RecordOptions& o = app.recOptions;
      std::printf("recopt overdub %d quantize %d qlen %d takes %d notes %d auto %d target %d countin %d punch %d audio %d\n", o.overdub ? 1 : 0,
                  o.quantize ? 1 : 0, o.quantizeLength ? 1 : 0, o.takes ? 1 : 0, o.notes ? 1 : 0, o.automation ? 1 : 0,
                  static_cast<int>(o.autoTarget), app.countInBars, app.recPunch ? 1 : 0, app.recAudio ? 1 : 0);
      std::fflush(stdout);
    } else if (l.cmd == "recopt" && l.a0 == "list") {  // K-226: the selected pattern's notes of the selected channel, as recorded
      const Pattern* p = app.doc.song().pattern(app.curPattern);
      std::vector<Note> ns;
      if (p)
        if (auto it = p->notes.find(app.selChannel); it != p->notes.end()) ns = it->second;
      std::printf("recnotes frame %d: pattern %d \"%s\" recording %d notes %zu:", frame, app.doc.song().patternIndex(app.curPattern),
                  p ? p->name.c_str() : "", app.recorder.active() ? 1 : 0, ns.size());
      for (const Note& n : ns) std::printf(" %d@%lld+%lld", n.pitch, static_cast<long long>(n.start), static_cast<long long>(n.length));
      std::printf(" undo \"%s\"\n", app.doc.history().undoLabel().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "recopt" && l.a0 == "play") {  // K-226: Play as the transport button starts it (the count-in when armed)
      app.startPlayback();
    } else if (l.cmd == "recopt" && l.a0 == "stop") {
      menuparity::stopPressed(app);
    } else if (l.cmd == "recopt" && l.a0 == "arm") {  // K-226: "recopt arm 0|1": the record button
      app.recordArmed = std::atoi(l.a1.c_str()) != 0;
    } else if (l.cmd == "recopt") {  // K-226: "recopt <overdub|quantize|qlen|takes|notes|auto|target|countin|punch|audio> <n>", as the menus set them
      RecordOptions& o = app.recOptions;
      const int v = std::atoi(l.a1.c_str());
      if (l.a0 == "overdub") o.overdub = v != 0;
      else if (l.a0 == "quantize") o.quantize = v != 0;
      else if (l.a0 == "qlen") o.quantizeLength = v != 0;
      else if (l.a0 == "takes") o.takes = v != 0;
      else if (l.a0 == "notes") o.notes = v != 0;
      else if (l.a0 == "auto") o.automation = v != 0;
      else if (l.a0 == "target" && v >= 0 && v < static_cast<int>(AutoRecordTarget::Count)) o.autoTarget = static_cast<AutoRecordTarget>(v);
      else if (l.a0 == "countin") app.countInBars = v;
      else if (l.a0 == "punch") app.recPunch = v != 0;
      else if (l.a0 == "audio") app.recAudio = v != 0;
    } else if (l.cmd == "typing" && l.a0 == "atstart") {  // typing atstart last|on|off: the start choice, as the settings page sets it
      app.settings.set("keys.typingAtStart", l.a1);
    } else if (l.cmd == "typing") {  // J-109: the typing keyboard on / off
      app.typingKeyboard = l.a0 != "off";
    } else if (l.cmd == "noteon" || l.cmd == "noteoff") {  // J-109: a live note on channel <index> (pads, preview keys)
      const auto& chs = app.doc.song().channels;
      const size_t ci = static_cast<size_t>(std::max(0, std::atoi(l.a0.c_str())));
      if (ci < chs.size()) {
        if (l.cmd == "noteon") app.engine.noteOn(chs[ci].id, std::atoi(l.a1.c_str()), 0.9f);
        else app.engine.noteOff(chs[ci].id, std::atoi(l.a1.c_str()));
      }
    } else if (l.cmd == "stopvia") {  // J-110: the other ways to stop
      if (l.a0 == "menu") menuparity::panicPressed(app);
      else if (l.a0 == "remote") app.runAction(RemoteAction::Stop);
      else if (l.a0 == "button") menuparity::stopButtonPressed(app);
      else menuparity::stopPressed(app);
      std::printf("stopvia frame %d: %s epoch %u\n", frame, l.a0.c_str(), app.engine.stopEpoch());
      std::fflush(stdout);
    } else if (l.cmd == "playvia") {  // J-112
      if (l.a0 == "remote") app.runAction(RemoteAction::PlayPause);
      else menuparity::playPressed(app);
    } else if (l.cmd == "startsong") {
      app.startPlayback();
    } else if (l.cmd == "focus") {
      app.focusWindow = l.args.empty() ? l.a0 : l.args[0];
    } else if (l.cmd == "quietcheck") {  // quiet windows (host/ui/QuietWindows.h): nothing on the screen, never the active app
      std::printf("quietcheck frame %d: %s\n", frame, quiet::describe(quiet::check()).c_str());
      std::fflush(stdout);
    } else if (l.cmd == "focusinfo") {  // K-297: the window with the keys, and whether it is on screen
      const ImGuiContext& g = *ImGui::GetCurrentContext();
      const ImGuiWindow* nav = g.NavWindow ? g.NavWindow->RootWindow : nullptr;
      const ImGuiDockNode* n = nav && nav->DockIsActive ? nav->DockNode : nullptr;
      const ImGuiWindow* vis = n ? n->VisibleWindow : nullptr;
      const ImGuiWindow* hov = g.HoveredWindow ? g.HoveredWindow->RootWindow : nullptr;
      std::printf("focusinfo frame %d: focus \"%s\" active %d hidden %d docked %d front \"%s\" text %d active-id %u"
                  " drag %d type \"%s\" accept %d cursor %d over \"%s\"\n", frame,
                  nav ? nav->Name : "-", nav && nav->Active ? 1 : 0, nav && nav->Hidden ? 1 : 0, n ? 1 : 0, vis ? vis->Name : "-",
                  g.IO.WantTextInput ? 1 : 0, static_cast<unsigned>(g.ActiveId), g.DragDropActive ? 1 : 0,
                  g.DragDropActive ? g.DragDropPayload.DataType : "", g.DragDropAcceptIdPrev ? 1 : 0, static_cast<int>(g.MouseCursor), hov ? hov->Name : "-");
      std::fflush(stdout);
    } else if (l.cmd == "playstate") {
      const ImGuiContext& g = *ImGui::GetCurrentContext();
      const ImGuiWindow* nav = g.NavWindow ? g.NavWindow->RootWindow : nullptr;
      std::printf("playstate frame %d: playing %d own %d epoch %u focus \"%s\"\n", frame, app.engine.playing() ? 1 : 0,
                  static_cast<int>(app.engine.pluginPlayback().kind), app.engine.stopEpoch(), nav ? nav->Name : "-");
      std::fflush(stdout);
    } else if (l.cmd == "midistate") {  // the system MIDI service: answered, refused or hung
      if (app.midi)
        std::printf("midistate frame %d: state %s attempts %d inputs %zu outputs %zu retryin %.1f age %.2f error \"%s\"\n", frame,
                    midiOpenStateName(app.midi->serviceState()), app.midi->serviceAttempts(), app.midi->inputs.size(),
                    app.midi->outputs.size(), app.midi->serviceRetryIn(), app.midi->serviceAge(), app.midi->serviceError().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "midiports") {  // MIDI-1118: system MIDI ports open (hidden / scripted runs: none)
      if (app.midi) {
        std::printf("midiports frame %d: system %d inputs %d output %d device-outputs %d\n", frame, app.midi->systemPorts() ? 1 : 0,
                    app.midi->openInputs(), app.midi->outputOpen() ? 1 : 0, app.midi->openDeviceOutputs());
      }
      std::fflush(stdout);
    } else if (devMidiCommand(app, l, frame)) {  // midiretry, midirescan, midifake, midiopen
    } else {
      nextPart = true;
    }
    }  // (end of this part)
    if (nextPart) {
    nextPart = false;
    if (l.cmd == "forget") {
      devsig::forget(l.args.empty() ? l.a0 : l.args[0]);  // (a quoted name may hold spaces)
    } else if (l.cmd == "epoch") {
      std::printf("epoch frame %d: %u playing %d\n", frame, app.engine.stopEpoch(), app.engine.playing() ? 1 : 0);
      std::fflush(stdout);
    } else if (l.cmd == "previewfile") {  // J-109: the browser's sample preview
      app.previewSample(l.args.empty() ? l.a0 : l.args[0]);  // (a quoted path may hold spaces)
    } else if (l.cmd == "sound") {  // J-109: what is sounding (output peak since the last "sound")
      const float peak = std::max(devSoundPeak, app.engine.takeOutputPeak());
      devSoundPeak = 0;
      std::printf("sound frame %d: peak %.6f live %d previewing %d panics %u playing %d\n", frame, static_cast<double>(peak),
                  app.engine.liveHeld(), app.engine.previewing() ? 1 : 0, app.engine.panicsDone(), app.engine.playing() ? 1 : 0);
      std::fflush(stdout);
    } else if (l.cmd == "audiodevice") {  // K-547: the sound device goes, or comes back at another rate: audiodevice <rate|none>
      gDevDeviceRateSet = l.a0;
      gDevDeviceRate = gDevDeviceRateSet.c_str();
      app.audioReopen = true;
    } else if (l.cmd == "surround") {  // K-585: surround <off|5.1|7.1>: as the Stage toolbar's switch
      surround::setLayout(app.doc, surround::layoutOfKey(l.a0));
    } else if (l.cmd == "audiodev") {  // K-585: the open output device
      std::printf("audiodev frame %d: exclusive %d outputs %d asked %d pairs %d | %s\n", frame, gWasapiActive ? 1 : 0, gWasapi.outputs(), gWasapiAsked,
                  app.audioOutputPairs, app.audioStatus.c_str());
      std::fflush(stdout);
    } else if (l.cmd == "audio") {
      browserui::DropPlace place;
      // (J-110: a quoted path may hold spaces)
      const bool q = l.args.size() >= 3;
      place.track = std::atoi((q ? l.args[1] : l.a1).c_str());
      place.tick = MeterMap(app.doc.song()).barStart(std::atoi((q ? l.args[2] : l.a2).c_str()));  // K-193: a bar of the song's meters
      browserui::performDrop(app, q ? l.args[0] : l.a0, browse::DropTarget::Playlist, place);
    } else if (l.cmd == "newclip" && !l.args.empty()) {  // K-581 (dev): commands that choose the track of their new clip:
      // newclip import <file> | playlist <file> | automation <channel id> | sequence | replace <folder>
      const std::string more = l.args.size() > 1 ? l.args[1] : std::string();
      if (l.args[0] == "import") exportui::importAudioAsClip(app, more);
      if (l.args[0] == "playlist") browserui::addFileToPlaylist(app, more);
      if (l.args[0] == "automation") createAutomationClip(app, ParamId{static_cast<ObjectId>(std::strtoul(more.c_str(), nullptr, 10)), static_cast<uint32_t>(ChannelParam::Volume)});
      if (l.args[0] == "sequence") packs::seltmann::sui::devSendToProject(app);
      if (l.args[0] == "replace") exportui::devReplacePattern(app, more);
    } else if (l.cmd == "dragenter" && l.args.size() >= 3) {  // J-75
      std::vector<std::string> files(l.args.begin() + 2, l.args.end());
      xdragui::devEnter(std::strtof(l.a0.c_str(), nullptr) * devDragScale, std::strtof(l.a1.c_str(), nullptr) * devDragScale, files);
    } else if (l.cmd == "dragmove") {
      xdragui::devMove(std::strtof(l.a0.c_str(), nullptr) * devDragScale, std::strtof(l.a1.c_str(), nullptr) * devDragScale);
    } else if (l.cmd == "drop") {
      xdragui::devDrop(std::strtof(l.a0.c_str(), nullptr) * devDragScale, std::strtof(l.a1.c_str(), nullptr) * devDragScale, l.args.size() >= 2);
    } else if (l.cmd == "dragleave") {
      xdragui::devLeave();
    } else if (l.cmd == "mixer") {  // J-83: mixer track volumes / pans and the strips pane's scroll to stdout
      const Song& s = app.doc.song();
      std::string selected;  // K-176: the selected tracks (mixer indexes) and the focused one
      for (ObjectId id : mixerSelection(app)) selected += (selected.empty() ? "" : ",") + std::to_string(s.mixerIndex(id));
      std::printf("mixer frame %d: scroll %.1f wheelScrolls %d undo %zu scrollX %.1f sel %s focus %d\n", frame, mixerStripsScrollY(), mixerWheelScrolls() ? 1 : 0,
                  app.doc.history().position(), mixerStripsScrollX(), selected.empty() ? "-" : selected.c_str(), s.mixerIndex(app.selMixer));
      for (size_t i = 0; i < s.mixer.size(); ++i)
        std::printf("  track %zu volume %.4f pan %.4f sep %.4f eqlow %.4f\n", i, static_cast<double>(s.mixer[i].volume), static_cast<double>(s.mixer[i].pan),
                    static_cast<double>(s.mixer[i].stereoSep), static_cast<double>(s.mixer[i].eqGain[0]));
      // The tracks' ids, names and sends, the channels' routing and the strip / menu rects (after the lines above).
      for (size_t i = 0; i < s.mixer.size(); ++i) {
        std::printf("  mtrack %zu id %llu name [%s] sends", i, static_cast<unsigned long long>(s.mixer[i].id), s.mixer[i].name.c_str());
        for (const auto& sd : s.mixer[i].sends) std::printf(" %llu", static_cast<unsigned long long>(sd.to));
        std::printf("\n");
      }
      for (const auto& c : s.channels)
        std::printf("  mchannel [%s] mixer %llu\n", c.name.c_str(), static_cast<unsigned long long>(c.mixerTrack));
      devMenuRects();
      std::printf("  %s\n", mixerDragDev().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "mixsurround") {  // K-480 S5: the strips' surround parts and the Tracker angle cells (Windows.h)
      if (l.args.size() >= 2 && l.args[0] == "sel") {  // K-480 S6a: "mixsurround sel <i>" selects mixer track i (rows next frame)
        const int m = std::atoi(l.args[1].c_str());
        if (m >= 0 && m < static_cast<int>(app.doc.song().mixer.size())) app.selMixer = app.doc.song().mixer[static_cast<size_t>(m)].id;
        std::printf("mixsurround sel %d\n", m);
      } else {
        std::printf("%s", mixerSurroundDev(app, frame).c_str());
      }
      std::fflush(stdout);
    } else if (l.cmd == "mixhide") {  // hidden, narrow and folded mixer strips (MixerHideUi.h)
      mixhideui::devCommand(app, l.args, frame);
    } else if (l.cmd == "rackdrop") {  // audio dropped on the rack: the rack's drop state and each channel's sampler window
      rackDropDevDump(app, frame);
    } else if (l.cmd == "rack") {  // J-84: channel rack layout, step scroll and values to stdout
      rackDevDump(app, frame);
    } else if (l.cmd == "stage") {  // the Stage: pills, values, selection, undo position
      stageui::devCommand(app, frame, l.args);
    } else if (l.cmd == "groove") {  // the song's swing and the swing preset chip / menu / Groove editor geometry
      grooveui::devCommand(app, frame);
    } else if (l.cmd == "curve") {  // 0.7.9: mapping curves (rows, the open curve popover, every link's curve)
      curveui::devCommand(app, l.args, frame);
    } else if (l.cmd == "lfo") {  // K-247: the LFO board (cards, chips, handles; new, link, open, popovers)
      lfoui::devCommand(app, l.args, frame);
    } else if (l.cmd == "modring") {  // K-476: the modulation rings drawn last frame (ModRing.h)
      modring::devCommand(app, frame, l.args.empty() ? std::string() : l.args[0]);
    } else if (l.cmd == "modlearn") {  // K-476 M3: touch to link (ModLearn.h)
      modlearn::devCommand(app, frame, l.args);
    } else if (l.cmd == "quit") {  // J-103: the window's close request (SDL_QUIT), like the user quitting Gridline
      // "quit discard": unsaved changes dropped (as "Don't save"). Checkpoint 60 (N59-08): also an edit
      // landing before the quit is handled (a dropped file's clip is placed once its audio is read, a
      // frame or more after the drop): the quit takes it as unsaved too, instead of stopping at a Save
      // prompt a hidden run cannot answer.
      if (l.a0 == "discard") app.doc.markSaved(), gDevQuitDiscard = true;
      SDL_Event q{};
      q.type = SDL_QUIT;
      SDL_PushEvent(&q);
    } else if (l.cmd == "browser") {  // K-17 / K-18: browser rows and file operations (BrowserUi.h)
      browserui::devCommand(app, l.args, frame);
    } else if (l.cmd == "arr") {  // K-406: arrangements (Live.cpp)
      devArrangementCommand(app, l.args, frame);
    } else if (l.cmd == "layout" && !l.args.empty() && (l.args[0] == "minimize" || l.args[0] == "restore")) {
      // K-297 (development builds): the main window minimised or restored, as the window system does
      // it. A hidden run cannot minimise its window: there the events a real minimise sends (focus
      // lost, minimised; restored, focus gained) are queued for the next frame instead. (Here, not in
      // LayoutShellUi.cpp: the plugin bundles link the interface without SDL.)
      SDL_Window* w = SDL_GetWindowFromID(static_cast<Uint32>(reinterpret_cast<intptr_t>(ImGui::GetMainViewport()->PlatformHandle)));
      if (w && layout::devSetting(app.settings)) {  // (the backend keeps its id)
        const bool down = l.args[0] == "minimize";
        const bool shown = (SDL_GetWindowFlags(w) & SDL_WINDOW_SHOWN) != 0;
        if (shown && down) SDL_MinimizeWindow(w);
        else if (shown) SDL_RestoreWindow(w);
        else
          for (const Uint8 ev : down ? std::vector<Uint8>{SDL_WINDOWEVENT_FOCUS_LOST, SDL_WINDOWEVENT_MINIMIZED}
                                     : std::vector<Uint8>{SDL_WINDOWEVENT_RESTORED, SDL_WINDOWEVENT_FOCUS_GAINED}) {
            SDL_Event e{};
            e.type = SDL_WINDOWEVENT;
            e.window.windowID = SDL_GetWindowID(w);
            e.window.event = ev;
            SDL_PushEvent(&e);
          }
        std::printf("frame %d layout %s (%s)\n", frame, l.args[0].c_str(), shown ? "window system" : "events");
      }
    } else if (l.cmd == "workspace") {  // K-237: workspaces (WorkspacesUi.h): add, select, close, undo, rename, starters, dump
      workspacesui::devCommand(app, l.args);
    } else if (l.cmd == "barchord") {  // K-499: the chord readout's text
      std::printf("barchord frame %d: %s\n", frame, devBarChord(app).c_str());
      std::fflush(stdout);
    } else if (l.cmd == "corners") {  // K-499: the corner factor and the style's roundings, reported at this frame's end
      gDevCornerReport = true;
    } else if (l.cmd == "toolbar") {  // K-256: the control bars (ToolbarUi.h): dump, hide/show/always/move a part, pin, unpin, icon, run, reset, list, find
      toolbarui::devCommand(app, l.args);
    } else {
      nextPart = true;
    }
    }  // (end of this part)
    if (nextPart) {
    nextPart = false;
    if (l.cmd == "zones") {  // K-340: Studio's zone keys (ZoneKeysUi.h): on, off, jump, back, set, dump
      zonekeysui::devCommand(app, l.args);
    } else if (l.cmd == "layout") {  // K-112: the region shell (LayoutShellUi.h): dump, show/hide <region>, open/close <window>, state
      layoutui::devCommand(app, l.args, frame);
    } else if (l.cmd == "barcounters") {  // the bar's readouts that change while playing (topbar_flicker_app)
      std::printf("barcounters frame %d: %s\n", frame, devBarCounters().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "barlit") {  // Smooth's control bar: its pane buttons drawn last frame, lit or not
      std::printf("barlit frame %d: %s\n", frame, devBarLit().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "tracker") {  // K-106: the pattern editor (TrackerView.h): dump, focus, cursor, edit, step, follow, select, geometry
      trackerview::devCommand(app, l.args, frame);
      // K-106 cp19: "tracker editors ins at ..." placed the scripted pointer over a part of the Instrument editor.
      // As sdlat: a real SDL motion event in window pixels, so "sdldown 0" / "sdlup 0" press there.
      if (float px = 0, py = 0; trackereditors::takeDevPointer(&px, &py)) {
        devSdlPointer = {static_cast<int>(std::lround(px * devDragScale)), static_cast<int>(std::lround(py * devDragScale))};
        SDL_Event e{};
        SDL_Window* w = SDL_GL_GetCurrentWindow();
        e.type = SDL_MOUSEMOTION;
        e.motion.windowID = w ? SDL_GetWindowID(w) : 0;
        e.motion.x = devSdlPointer.first;
        e.motion.y = devSdlPointer.second;
        SDL_PushEvent(&e);
        pointer = ImVec2(-FLT_MAX, -FLT_MAX);
      }
    } else if (l.cmd == "parts") {  // K-112: the layout parts (LayoutParts.h): notes set/dump/focus/blur
      layoutparts::devCommand(app, l.args);
    } else if (l.cmd == "sysmenu") {  // K-112: the system menu bar (SystemMenu.h): dump, status, choose <path>
      sysmenu::devCommand(app, l.args, frame);
    } else if (l.cmd == "centre") {  // K-112 (dev): the text centring report (LiveLook.h)
      livelook::devCentreAsk();
    } else if (l.cmd == "pads") {  // K-100 (dev): the Pads view: state and controls, ring, action, note (PadsView.h)
      gl::padsview::devCommand(app, l.args, frame);
    } else if (l.cmd == "livegrid") {  // K-287 (dev): the Live clip grid's slots (LiveLook.h)
      livelook::devGridAsk();
    } else if (l.cmd == "livestate") {  // grid-1118 (dev): the launched clips per track, and which tracks the grid took
      std::printf("livestate frame %d: mode %d playing %d pos %.0f back %d\n", frame, static_cast<int>(app.engine.mode()), app.engine.playing() ? 1 : 0,
                  app.engine.position(), app.engine.anyArrangementOverridden() ? 1 : 0);
      for (int t = 0; t < static_cast<int>(app.doc.song().tracks.size()) && t < kMaxPlaylistTracks; ++t)
        std::printf("  live %d active %u queued %u off %d\n", t, static_cast<unsigned>(app.engine.liveActive(t)),
                    static_cast<unsigned>(app.engine.liveQueued(t)), app.engine.arrangementOverridden(t) ? 1 : 0);
      std::fflush(stdout);
    } else if (l.cmd == "grid2state") {  // grid2-1118 (dev): scenes, launch settings, stop buttons, the edit grid, the selection
      // K-94: grid2state grid - | slot <track> <scene> | arm <track> | record <track> <scene> | launch <track> <scene> |
      // layer <track> <scene> (its layer recording on/off) |
      // close - (the Pads window) | delete <track> |
      // partner <track> (deleted without the menu, as by a partner) | insert <at> | move <from> <before>, then the state
      if (l.args.size() > 1) {
        const int x = std::atoi(l.args[1].c_str()), y = l.args.size() > 2 ? std::atoi(l.args[2].c_str()) : 0;
        if (l.args[0] == "slot") livelook::selectSlot(app, x, y);
        if (l.args[0] == "arm") livelook::gMidiArmed.insert(x);
        if (l.args[0] == "grid") ops::prepareClipGrid(app.doc, trackmodes::sceneTicksOf(app.doc.song()));  // (as the Pads' button does)
        if (l.args[0] == "record") livelook::startSessionRecord(app, x, y);
        if (l.args[0] == "launch")
          for (const Clip& c : app.doc.song().playlist)
            if (c.track == x && c.start == static_cast<Tick>(y) * trackmodes::sceneTicksOf(app.doc.song())) livelook::surface::launchClip(app, c.id);
        if (l.args[0] == "layer") padsview::toggleLayerRecord(app, livelook::surface::slotClip(app, x, y));
        if (l.args[0] == "close") app.showLivePads = false;
        if (l.args[0] == "delete") livelook::deleteTracks(app, x);
        if (l.args[0] == "partner") app.doc.editSong("delete track", [&](Song& s) { trackmodes::deleteTracks(s, {x}); });  // (told by nobody here)
        if (l.args[0] == "insert") app.doc.editSong("insert track", [&](Song& s) { trackmodes::insertTrackAt(s, x); });
        if (l.args[0] == "move") trackorder::movePlaylistTracks(app.doc, {x}, y);
      }
      livelook::devGrid2State(app, frame);
    } else if (l.cmd == "plrows") {  // K-112c (dev): the playlist's rows as drawn (Windows.h)
      devPlaylistRowsAsk();
    } else if (l.cmd == "pltool") {  // K-287 (dev): pltool draw|select: the playlist's tool, as its tool menu picks it
      app.playlist.tool = l.a0 == "select" ? Tool::Select : Tool::Draw;
    } else if (l.cmd == "pianofold") {  // K-112 (dev): the piano roll's Fold (Live): on / off
      app.piano.fold = !l.args.empty() && l.args[0] == "on";
    } else if (l.cmd == "clipsel") {  // K-112 (dev): clipsel <clip id>: that clip alone selected (none: no clip); prints the audio clip the band is to show
      app.playlist.selected.clear();
      for (const std::string& id : l.args) app.playlist.selected.insert(static_cast<ObjectId>(std::strtoul(id.c_str(), nullptr, 10)));  // (K-581: several)
      std::printf("clipsel frame %d: audio clip %u\n", frame, static_cast<unsigned>(livelook::focusedAudioClip(app)));
    } else if (l.cmd == "timerange" && l.args.size() >= 2) {  // K-581: timerange <a> <b> [position]: the time selection (song ticks), and the song position
      app.playlist.selStart = static_cast<Tick>(std::atoll(l.args[0].c_str())), app.playlist.selEnd = static_cast<Tick>(std::atoll(l.args[1].c_str()));
      app.playlist.selTracks.clear();
      if (l.args.size() > 2) app.engine.setPosition(static_cast<Tick>(std::atoll(l.args[2].c_str())), true);
    } else if (l.cmd == "stemsopen") {  // (dev): stemsopen <clip id> [t0 t1]: the Split stems window for that clip (song ticks [t0, t1) of it)
      const ObjectId id = l.args.empty() ? kNoId : static_cast<ObjectId>(std::strtoul(l.args[0].c_str(), nullptr, 10));
      const Tick t0 = l.args.size() > 2 ? static_cast<Tick>(std::atoll(l.args[1].c_str())) : 0;
      const Tick t1 = l.args.size() > 2 ? static_cast<Tick>(std::atoll(l.args[2].c_str())) : 0;
      stemsui::openForClip(app, id, t0, t1);
    } else if (l.cmd == "clipeditor") {  // K-249 (dev): the audio clip editor (ClipEditor.h)
      clipeditor::devCommand(app, l.cmd, l.args);
    } else if (l.cmd == "cliptools" || l.cmd == "receipt") {  // (dev): the clip menus' Audio tools (ClipToolsUi.h);
      // K-321m: receipt parts|jump|state|hover|geom (TrackReceiptUi.h; one branch: MSVC limits how deeply the chain nests)
      if (l.cmd == "receipt") receiptui::devCommand(app, l.args, frame);
      else cliptoolsui::devCommand(app, l.args, frame);
    } else if (l.cmd == "s2m") {  // K-259 (dev): Sample to MIDI dialog (SampleToMidiUi.h)
      s2mui::devCommand(app, l.args, frame);
    } else if (l.cmd == "warpwave") {  // K-248 (dev): the warp marker lanes drawn lately (WarpWave.h)
      warpwave::devCommand(app, l.args);
    } else if (l.cmd == "clipview") {  // K-112 (dev): what the clip band drew: the audio clip view (1) or not (0)
      std::printf("clipview frame %d: audio %d\n", frame, clipeditor::shown(clipeditor::Host::Clips) ? 1 : 0);  // K-249: the audio clip editor
    } else if (l.cmd == "template") {  // K-112c (dev): template <demo|starter|name>: a new project from it
      app.newFromTemplate(l.a0 == "-" ? std::string() : l.a0);
    } else if (l.cmd == "menutree") {  // K-112: the menu tree (MenuTreeUi.h): dump [style]
      menutreeui::devCommand(app, l.args, frame);
    } else if (l.cmd == "recspill") {  // K-472 V7 follow-up: recspill pending|recover <n>|discard <n>|confirm (RecordSpillUi.h)
      recspillui::devCommand(app, l.args);
    } else if (l.cmd == "versions") {  // K-472 V2: versions keep|list|restore <n>|open <n>|wait (VersionsUi.h)
      versionsui::devCommand(app, l.args);
    } else if (l.cmd == "mcp") {  // K-281: mcp call <tool> <json arguments> (McpUi.h)
      mcpui::devCommand(app, l.args);
    } else if (l.cmd == "palette") {  // K-93: the command palette (CommandPaletteUi.h): open, close, dump, state, run <id>
      cmdpalette::devCommand(app, l.args, frame);
    } else if (l.cmd == "keypoll") {  // K-534 D1b (GRIDLINE_DEV_KEYPOLL): keypoll [clear]: the palette commands a handler asked for
      keys::devKeyPoll(l.args);
    } else {
      nextPart = true;
    }
    }  // (end of this part)
    if (nextPart) {
    nextPart = false;
    if (l.cmd == "freeze") {  // K-87: freeze / hibernate (FreezeUi.h): state, freeze, unfreeze, hibernate, wait
      freezeui::devCommand(app, l.args);
    } else if (l.cmd == "drumkit") {  // K-162: drumkit load <path> / report / close (DrumKitUi.h)
      drumkitui::devCommand(app, l.args);
    } else if (l.cmd == "cache") {  // K-45: the unpacked project cache (CacheUi.h)
      cacheui::devCommand(l.args);
    } else if (l.cmd == "collab") {  // J-111: collaboration (CollabUi.h)
      ImVec2 to;
      if (collabui::devCommand(app, l.args, frame, &to)) {  // "collab point": the pointer to an anchor
        pointer = to;
        io.AddMousePosEvent(to.x, to.y);
      }
    } else if (l.cmd == "appclock") {  // GSF A2: the app's clock on this frame, in seconds
      std::printf("appclock frame %d: %.3f\n", frame, app.now);
      std::fflush(stdout);
    } else if (l.cmd == "fontgrow") {  // GSF A2: fontgrow [n]: the font texture is replaced in this frame (and the n - 1 after it)
      devFontGrow = l.args.empty() ? 1 : std::max(1, std::atoi(l.args[0].c_str()));
    } else if (l.cmd == "cursor") {  // K-10
      devVideoCursor = l.a0 != "0";
    } else if (l.cmd == "save") {  // K-9: save <file>
      const std::string to = l.args.empty() ? l.a0 : l.args[0];
      const bool saved = app.saveProject(to);
      exportui::waitFileJob();  // K-47: a zipped project saves in the background; its card follows on the next frame
      std::printf("save frame %d: %s %s\n", frame, saved ? "saved" : "failed", to.c_str());
      std::fflush(stdout);
    } else if (l.cmd == "ppmdiff" && l.args.size() >= 2) {  // K-47: ppmdiff <a> <b>: how many pixels of two "shot" pictures differ
      auto readPpm = [](const std::string& file) {
        std::ifstream f(fs::u8path(file), std::ios::binary);
        std::string magic;
        int w = 0, h = 0, depth = 0;
        f >> magic >> w >> h >> depth;
        f.get();
        std::vector<char> px(static_cast<size_t>(std::max(w, 0)) * static_cast<size_t>(std::max(h, 0)) * 3);
        f.read(px.data(), static_cast<std::streamsize>(px.size()));
        return px;
      };
      const std::vector<char> pa = readPpm(l.args[0]), pb = readPpm(l.args[1]);
      size_t differ = 0;
      for (size_t i = 0; i + 2 < pa.size() && i + 2 < pb.size(); i += 3) differ += pa[i] != pb[i] || pa[i + 1] != pb[i + 1] || pa[i + 2] != pb[i + 2] ? 1 : 0;
      std::printf("ppmdiff pixels %zu differ %zu\n", pa.size() / 3, pa.size() == pb.size() ? differ : pa.size() / 3);
      std::fflush(stdout);
    } else if (l.cmd == "keybeds") {  // the instrument editors' audition keyboards drawn lately (rectangle, keys, the key sounding)
      std::printf("keybeds frame %d live %d\n%skeybeds end\n", frame, app.engine.liveHeld(), keyglide::devReport().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "slotpick") {  // a slot's effect picker popup drawn last (its rectangle, scrollbar, the room it had)
      std::printf("%s", devSlotPickReport().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "pickrows") {  // K-551: the plugin pickers' rows of the last frame: icons and rows their list cuts
      std::printf("%s", favui::devRowsReport().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "plugsearch") {  // the plugin pickers' search field (rectangle, focus, first row below it)
      std::printf("%s", favui::devSearchReport().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "knobs") {  // K-148: every knob and plugin editor control of the last frame (window, id, value, centre)
      std::printf("knobs frame %d undo %zu\n%sknobs end\n", frame, app.doc.history().position(), ui::devKnobReport().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "closepopups") {  // K-148: closes every open popup (a knob's type-in or menu) but modal ones
      ImGui::ClosePopupsExceptModals();
    } else if (l.cmd == "atknob") {  // K-148: atknob <item hex> [dx dy]: the pointer to that knob's centre (last frame) plus logical px
      ImVec2 c;
      std::string win;
      if (ui::devKnobCentre(static_cast<unsigned>(std::strtoul(l.a0.c_str(), nullptr, 16)), c, &win)) {
        c = ImVec2(c.x + std::strtof(l.a1.c_str(), nullptr), c.y + std::strtof(l.a2.c_str(), nullptr));  // (the editor's own pixels)
        if (win == "channelsettings" || win == "fxeditor") c = edzoomui::toScreen(win.c_str(), c);  // K-19: a magnified editor
        pointer = c;
        io.AddMousePosEvent(pointer.x, pointer.y);
      } else {
        std::printf("atknob frame %d: %s not shown\n", frame, l.a0.c_str());
        std::fflush(stdout);
      }
    } else if (l.cmd == "paths") {  // K-482 H1: paths [prefix]: every named element of the frame just drawn (GsfLive.h)
      const std::string want = l.a0;
      int n = 0;
      for (const gsf::live::Rec& r : gsf::live::frame())
        if (r.path.compare(0, want.size(), want) == 0) {
          std::printf("path %s at %.0f,%.0f %.0fx%.0f%s%s\n", r.path.c_str(), static_cast<double>(r.min.x), static_cast<double>(r.min.y),
                      static_cast<double>(r.max.x - r.min.x), static_cast<double>(r.max.y - r.min.y), r.pid.owner != kNoId ? " param" : "",
                      r.hovered ? " hovered" : "");
          ++n;
        }
      std::printf("paths frame %d: %d named, %d invalid\n", frame, n, gsf::live::invalidCount());
      std::fflush(stdout);
    } else if (l.cmd == "atpath") {  // K-482 H1: atpath <path> [dx dy]: the pointer to the centre of the element so named
      if (const gsf::live::Rec* r = gsf::live::find(l.a0)) {
        const float dx = l.args.size() > 1 ? std::strtof(l.args[1].c_str(), nullptr) : 0.0f;
        const float dy = l.args.size() > 2 ? std::strtof(l.args[2].c_str(), nullptr) : 0.0f;
        pointer = ImVec2((r->min.x + r->max.x) * 0.5f + dx, (r->min.y + r->max.y) * 0.5f + dy);
        io.AddMousePosEvent(pointer.x, pointer.y);
      } else {
        std::printf("atpath frame %d: %s not shown\n", frame, l.a0.c_str());
        std::fflush(stdout);
      }
    } else if (l.cmd == "rectprobe") {  // K-482 H5: did the help test window's rectangle-hover probe see the pointer
      std::printf("rectprobe frame %d: hovered %d\n", frame, gDevRectProbe ? 1 : 0);
      std::fflush(stdout);
    } else if (l.cmd == "menugeom") {  // K-482 H5: the last control menu's geometry on its first visible frame and now
      std::printf("menugeom frame %d: %s\n", frame, helpcard::menuGeometry().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "whatsthis") {  // K-482 H5: whatsthis [on|off]: What's this?, and its state
      if (l.a0 == "on" || l.a0 == "off") helpcard::setWhatsThis(l.a0 == "on");
      else std::printf("whatsthis frame %d: %s\n", frame, helpcard::whatsThis() ? "on" : "off"), std::fflush(stdout);
    } else if (l.cmd == "helpcard") {  // K-482 H5: the help card: "open <path> | <title> | <topic chain>", "pending" or "closed"
      std::printf("helpcard frame %d: %s\n", frame, helpcard::describe().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "tooltip") {  // K-482 H4: the text of the last ui::Tooltip shown
      std::printf("tooltip frame %d: %s\n", frame, gsf::live::lastTooltip().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "gsfrequest") {  // K-482 H4: gsfrequest [frames]: name the next frames (as F1 and hints ask)
      gsf::live::request(l.a0.empty() ? 2 : std::max(1, std::atoi(l.a0.c_str())));
    } else if (l.cmd == "helpwindow") {  // K-482 H6: helpwindow open [topic] | close | query "<text>" | size <w> <h> | tags | describe
      if (l.a0 == "open") helpwindow::open(l.a1);
      else if (l.a0 == "close") helpwindow::close();
      else if (l.a0 == "tags") helpwindow::toggleTags();
      else if (l.a0 == "size") helpwindow::setSize(static_cast<float>(std::atof(l.a1.c_str())), static_cast<float>(std::atof(l.a2.c_str())));
      else if (l.a0 == "query") helpwindow::open(), helpwindow::setQuery(l.args.size() > 1 ? l.args[1] : std::string());
      std::printf("helpwindow frame %d: %s\n", frame, helpwindow::describe().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "helpdev") {  // K-482 H9 (GRIDLINE_DEV_HELP): helpdev [edit <path> | set <field> <text…> | save | editor]
      std::string rest;
      for (size_t i = 2; i < l.args.size(); ++i) rest += (i > 2 ? " " : "") + l.args[i];
      if (l.a0 == "edit") helpdev::openEditor(app, l.a1), helpwindow::open(helpdev::kEditorPage);
      else if (l.a0 == "set") helpdev::setField(l.a1, rest);
      else if (l.a0 == "save") helpdev::save(app, nullptr);
      if (l.a0.empty())
        std::printf("helpdev frame %d: %s%s\n", frame, helpdev::enabled() ? "" : "off; ", helpdev::describeCoverage().c_str());
      else
        std::printf("helpdev frame %d: %s\n", frame, helpdev::describeEditor().c_str());
      std::fflush(stdout);
    } else {
      nextPart = true;
    }
    }  // (end of this part)
    if (nextPart) {
    nextPart = false;
    if (l.cmd == "helptestwindow") {
      gDevHelpTestWindow = true;
    } else if (l.cmd == "helpcoverage") {  // K-482 H2: helpcoverage on | off | reset | all | <window>: path templates with and without a hint
      if (l.a0 == "on" || l.a0 == "off") {
        gsf::live::setHelpCoverage(l.a0 == "on");
      } else if (l.a0 == "reset") {
        gsf::live::helpCoverageReset();
      } else if (l.a0 == "list") {  // every template: path, container flag, hint (tools/help_audit.py)
        for (const gsf::live::HelpTemplate& h : gsf::live::helpTemplates())
          std::printf("helpcov tpl %s\t%d\t%s\n", h.tpl.c_str(), h.container ? 1 : 0, h.hint.empty() ? "-" : h.hint.c_str());
        for (const gsf::live::HelpTemplate& h : gsf::live::helpTemplates())  // H7: the control types (own lines: the tpl rows stay as they were)
          if (h.type) std::printf("helpcov type %s\t%s\n", h.tpl.c_str(), h.type);
        for (const auto& [path, text] : gsf::live::shownHints()) {  // H4: what the status line showed, per hovered path
          std::string one;
          for (char c : text) one += c == '\n' ? std::string("\\n") : c == '\t' ? std::string("\\t") : std::string(1, c);
          std::printf("helpcov shown %s\t%s\n", path.c_str(), one.c_str());
        }
      } else {
        int items = 0, hinted = 0;
        for (const gsf::live::HelpCoverage& c : gsf::live::helpCoverage()) {
          if (!l.a0.empty() && l.a0 != "all" && l.a0 != c.window) continue;
          std::printf("helpcov window %s items %d hinted %d containers %d\n", c.window.c_str(), c.items, c.hinted, c.containers);
          for (const std::string& gp : c.gaps) std::printf("helpcov gap %s\n", gp.c_str());
          items += c.items, hinted += c.hinted;
        }
        const auto [hov, hovHinted] = gsf::live::hoveredCounts();
        std::printf("helpcoverage frame %d: templates %d hinted %d hovered %d with a hint %d\n", frame, items, hinted, hov, hovHinted);
      }
      std::fflush(stdout);
    } else if (l.cmd == "pathcoverage") {  // K-482 H1: pathcoverage on | [window]: items with and without a path, per window
      if (l.a0 == "on") {
        gsf::live::setCoverage(true);
      } else {
        int items = 0, named = 0, implicit = 0;
        for (const gsf::live::WindowCoverage& c : gsf::live::coverage()) {
          std::printf("pathcov window \"%s\" path %s items %d named %d implicit %d\n", c.window.c_str(), c.path.empty() ? "-" : c.path.c_str(), c.items, c.named,
                      c.implicit);
          if (!l.a0.empty() && (l.a0 == "all" || l.a0 == c.window))
            for (const std::string& ip : c.implicitPaths) std::printf("pathcov implicit \"%s\" %s\n", c.window.c_str(), ip.c_str());
          if (ImGuiWindow* w = ImGui::FindWindowByName(c.window.c_str()); w && l.a0 == c.window)
            std::printf("pathcov ids tab 0x%08X node 0x%08X tabbar 0x%08X host %s\n", w->TabId, w->DockNode ? w->DockNode->ID : 0u,
                        w->DockNode && w->DockNode->TabBar ? w->DockNode->TabBar->ID : 0u, w->DockNode && w->DockNode->HostWindow ? w->DockNode->HostWindow->Name : "-");
          items += c.items, named += c.named, implicit += c.implicit;
          if (!l.a0.empty() && (l.a0 == "all" || l.a0 == c.window))
            for (const gsf::live::Unnamed& u : c.unnamed)
              std::printf("pathcov unnamed \"%s\" \"%s\" at %.0f,%.0f %.0fx%.0f id 0x%08X\n", c.window.c_str(), u.label.c_str(), static_cast<double>(u.min.x),
                          static_cast<double>(u.min.y), static_cast<double>(u.max.x - u.min.x), static_cast<double>(u.max.y - u.min.y), u.id);
        }
        const std::vector<std::string> dups = gsf::live::duplicates();
        for (const std::string& d : dups) std::printf("pathcov duplicate %s\n", d.c_str());
        std::printf("pathcoverage frame %d: items %d named %d implicit %d duplicates %zu\n", frame, items, named, implicit, dups.size());
      }
      std::fflush(stdout);
    } else if (l.cmd == "hoverpath") {  // K-482 H1: the named element under the pointer in the frame just drawn
      const std::string h = gsf::live::hovered();
      std::printf("hoverpath frame %d: %s\n", frame, h.empty() ? "-" : h.c_str());
      std::fflush(stdout);
    } else if (l.cmd == "pointer") {  // K-358 R1: the pointer's logical position (crops around a menu it opened)
      std::printf("pointer frame %d: %.1f %.1f\n", frame, static_cast<double>(io.MousePos.x), static_cast<double>(io.MousePos.y));
      std::fflush(stdout);
    } else if (l.cmd == "atitem") {  // atitem "<label>" [dx dy]: the pointer to the centre of the item so labelled (last frame;
      // popup and menu rows first; "Create*" matches a label starting "Create"), plus logical px
      const std::string want = l.args.empty() ? std::string() : l.args[0];
      if (const DevLabelItem* it = devFindLabel(want)) {
        const float dx = l.args.size() > 1 ? std::strtof(l.args[1].c_str(), nullptr) : 0.0f;
        const float dy = l.args.size() > 2 ? std::strtof(l.args[2].c_str(), nullptr) : 0.0f;
        pointer = ImVec2((it->min.x + it->max.x) * 0.5f + dx, (it->min.y + it->max.y) * 0.5f + dy);
        io.AddMousePosEvent(pointer.x, pointer.y);
      } else {
        std::printf("atitem frame %d: \"%s\" not shown\n", frame, want.c_str());
        std::fflush(stdout);
      }
    } else if (l.cmd == "fontdensity") {  // each font's pixel density as text is drawn with it now (no control has pushed it yet)
      std::printf("fontdensity frame %d: %.2f fonts", frame, static_cast<double>(io.DisplayFramebufferScale.x));
      for (const ImFont* f : io.Fonts->Fonts) std::printf(" %.2f", f ? static_cast<double>(f->CurrentRasterizerDensity) : 0.0);
      std::printf("\n");
      std::fflush(stdout);
    } else if (l.cmd == "previewat") {  // previewat <browser | dialog> <part> [dx dy]: the pointer to a part of the preview's panel (PreviewPanel.h)
      ImVec2 at;
      if (preview::devPart(l.args.empty() || l.args[0] != "dialog" ? "browser" : "file dialog", l.args.size() > 1 ? l.args[1] : "", at)) {
        pointer = ImVec2(at.x + (l.args.size() > 2 ? std::strtof(l.args[2].c_str(), nullptr) : 0.0f), at.y + (l.args.size() > 3 ? std::strtof(l.args[3].c_str(), nullptr) : 0.0f));
        io.AddMousePosEvent(pointer.x, pointer.y);
        std::printf("previewat frame %d: %s at %.1f %.1f\n", frame, l.args.size() > 1 ? l.args[1].c_str() : "", static_cast<double>(at.x), static_cast<double>(at.y));
      } else {
        std::printf("previewat frame %d: \"%s\" not shown\n", frame, l.args.size() > 1 ? l.args[1].c_str() : "");
        std::fflush(stdout);
      }
    } else if (l.cmd == "preview") {  // preview play|stop|toggle [<key>] (core/PreviewSource.h)
      preview::command(app, l.args.empty() ? "" : l.args[0], l.args.size() > 1 ? l.args[1] : "");
    } else if (l.cmd == "atpid") {  // atpid <owner> <index | pK>: the pointer to the centre of the control of that parameter
      // (pK: the channel's plugin parameter K) drawn last frame (any window: pui::devItem), else "not shown"
      const ObjectId owner = static_cast<ObjectId>(std::strtoul(l.a0.c_str(), nullptr, 10));
      const ParamId pid = !l.a1.empty() && l.a1[0] == 'p' ? channelPluginParam(owner, std::atoi(l.a1.c_str() + 1))
                                                          : ParamId{owner, static_cast<uint32_t>(std::strtoul(l.a1.c_str(), nullptr, 10))};
      pui::DevItem it;
      if (pui::devItem(pid, it) && it.frame >= ImGui::GetFrameCount() - 2) {
        pointer = ImVec2((it.x0 + it.x1) * 0.5f, (it.y0 + it.y1) * 0.5f);
        io.AddMousePosEvent(pointer.x, pointer.y);
        std::printf("atpid frame %d: %s %s at %.1f %.1f\n", frame, l.a0.c_str(), l.a1.c_str(), static_cast<double>(pointer.x), static_cast<double>(pointer.y));
      } else {
        std::printf("atpid frame %d: %s %s not shown\n", frame, l.a0.c_str(), l.a1.c_str());
      }
      std::fflush(stdout);
    } else if (l.cmd == "popuplabels") {  // popuplabels [tag]: the labelled rows of the popups and menus drawn last frame
      std::string rows;
      for (const DevLabelItem& it : gDevLabels.items)
        if (it.popup) rows += " \"" + it.label + "\"";
      std::printf("popuplabels frame %d %s:%s\n", frame, l.a0.empty() ? "-" : l.a0.c_str(), rows.c_str());
      std::fflush(stdout);
    } else if (l.cmd == "popuprows") {  // K-581: popuprows: the rows "popuplabels" names, one line each, with on or off
      for (const DevLabelItem& it : gDevLabels.items)
        if (it.popup) std::printf("popuprow frame %d %s \"%s\"\n", frame, it.disabled ? "off" : "on", it.label.c_str());
      std::fflush(stdout);
    } else if (l.cmd == "songsum") {  // K-581: songsum: a sum of the clips on locked playlist tracks, and of the song's clips and notes
      const Song& s = app.doc.song();
      size_t locked = 0, count = 0;
      Song k;
      for (const Clip& c : s.playlist)
        if (cliplock::locked(s, c)) k.playlist.push_back(c), ++count;
      locked = std::hash<std::string>{}(jsonCompact(songToJson(k)));
      std::printf("songsum frame %d: locked %zu clips %016zx song %016zx undo %zu\n", frame, count, locked, std::hash<std::string>{}(jsonCompact(songToJson(s))),
                  app.doc.history().position());
      std::fflush(stdout);
    } else if (l.cmd == "scriptform") {  // the script window's knobs: value and where each one is
      std::printf("scriptform frame %d\n%s", frame, devScriptForm().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "docstate") {  // K-47: is the project modified, and where does it live
      std::printf("docstate modified %d path %s\n", app.doc.modified() ? 1 : 0, app.projectFile().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "glreset") {  // K-47: glreset: the next frame finds the OpenGL context lost; all that follows is real
      glrecovery::simulateLoss();
    } else if (l.cmd == "glforeign") {  // K-511: no context current behind SDL's back, as a plugin's own OpenGL may leave it
      std::printf("glforeign frame %d: %s\n", frame, glrecovery::devLeaveContext() ? "left" : "cannot");
      std::fflush(stdout);
    } else if (l.cmd == "filejob" || l.cmd == "progsize") {  // K-47: filejob data|bones|zip|clip|sample <target> · cancel · wait · state
      // 0.7.8: progsize show <popup> <frac> <stalled> "<text>" · off · trace on|off · rects (ProgressUi.h; one
      // branch with filejob: MSVC limits how deeply the command chain nests)
      if (l.cmd == "progsize") progui::devCommand(app, l.args, frame);
      else exportui::devFileJob(app, l.args);
    } else if (l.cmd == "scan") {  // K-71: scan start|force [scanner] · folder <format|*> <folder> (a Rescan button) · state (and the longest frame since)
      // K-73: tests name a stand-in scanner (fake plugins); the app's own scanner otherwise.
      const std::string scanner = (l.a0 == "start" || l.a0 == "force") && l.args.size() >= 2 ? l.args[1] : host::selfExecutablePath();
      // call: how long the interface thread spent in the request itself (a search done there, not
      // on the worker, shows here whatever else holds up the frame on a busy machine)
      const auto callAt = std::chrono::steady_clock::now();
      if (l.a0 == "start" || l.a0 == "force") host::startScan(scanner, l.a0 == "force");
      else if (l.a0 == "folder" && l.args.size() >= 3) host::rescanFolder(host::selfExecutablePath(), l.args[1], l.args[2]);
      const double callMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - callAt).count();
      const host::ScanStatus st = host::scanStatus();
      // lock-wait: the longest the interface waited for the scan's lock since the last "scan" (a
      // stall caused by the scan, whatever the machine's speed)
      // K-192: cpu: the interface thread's own work in its two longest frames; load: the machine's
      // run queue and processors (how busy it was with everything else)
      std::printf("scan running %d done %d total %d active %d searching %d failed %d classes %d longest-frame %.1f ms average-frame %.2f ms frames %d second-frame %.1f ms lock-wait %.1f ms call %.1f ms "
                  "cpu-longest %.1f ms cpu-second %.1f ms load %.2f cores %u\n",
                  st.running ? 1 : 0, st.done, st.total, st.active, st.searching.empty() ? 0 : 1, st.failed, st.classes, devLongestFrameMs,
                  devFrameCount ? devFrameMsSum / devFrameCount : 0.0, devFrameCount, devSecondFrameMs, 1e3 * host::scanReadLongestWait(true), callMs,
                  devLongestFrameCpuMs, devSecondFrameCpuMs, devLoadAverage(), std::thread::hardware_concurrency());
      std::fflush(stdout);
      devLongestFrameMs = 0;
      devSecondFrameMs = 0;
      devLongestFrameCpuMs = 0;
      devSecondFrameCpuMs = 0;
      devFrameMsSum = 0;
      devFrameCount = 0;
    } else if (l.cmd == "livebar") {  // K-112c: the Live control bar's Capture, Session record and Draw mode
      const Song& s = app.doc.song();
      size_t notes = 0;
      if (const Pattern* p = s.pattern(app.curPattern))
        if (auto it = p->notes.find(app.selChannel); it != p->notes.end()) notes = it->second.size();
      std::printf("livebar frame %d: kept %d notes %zu undo \"%s\" armed %d pattern-mode %d playing %d recording %d draw %d tools %d %d\n", frame,
                  capture::keptNotes(app), notes, app.doc.history().undoLabel().c_str(), app.recordArmed ? 1 : 0,
                  app.engine.mode() == PlayMode::Pattern ? 1 : 0, app.engine.playing() ? 1 : 0, app.recorder.active() ? 1 : 0,
                  livelook::drawMode(app) ? 1 : 0, static_cast<int>(app.playlist.tool), static_cast<int>(app.piano.tool));
      std::fflush(stdout);
    } else if (l.cmd == "knobmenu") {  // K-112c: knobmenu newlane|mute|reenable|copyname|state: the Live knob menu's rows on channel 1's volume
      const Song& s = app.doc.song();
      if (!s.channels.empty()) {
        const ParamId pid = channelParam(s.channels[0].id, ChannelParam::Volume);
        if (l.a0 == "newlane") knobNewLane(app, pid);
        else if (l.a0 == "reenable") knobReenable(app, pid);
        else if (l.a0 == "copyname") knobCopyName(app, pid);
        else if (l.a0 == "mod") {  // 0.7.8: knobmenu mod new <lfo|chaos|random> | toggle <kind> <n> | removeall | undo: the Modulate rows
          const std::string what = l.args.size() > 1 ? l.args[1] : "";
          const std::string kn = l.args.size() > 2 ? l.args[2] : "";
          const LfoKind kind = kn == "chaos" ? LfoKind::Chaos : kn == "random" ? LfoKind::Random : LfoKind::Lfo;
          if (what == "new") lfoui::knobNew(app, pid, kind);
          else if (what == "toggle" && l.args.size() > 3) {
            int n = std::atoi(l.args[3].c_str());
            for (const SongLfo& x : s.lfos)
              if (x.kind == kind && --n == 0) {
                lfoui::knobToggle(app, pid, x.id);
                break;
              }
          } else if (what == "removeall") packs::modulation::removeAllModulation(app, pid);
          else if (what == "undo") app.doc.undo();
          const Song& t = app.doc.song();
          std::string links;
          for (const ModLink* m : lfoLinksOn(t, pid.owner, pid.index)) links += (links.empty() ? "" : ",") + lfo::number(t, m->sourceOwner);
          std::printf("knobmod frame %d: sources %zu links \"%s\" undo \"%s\"\n", frame, t.lfos.size(), links.c_str(), app.doc.history().undoLabel().c_str());
          std::fflush(stdout);
        }
        else if (l.a0 == "mute") {  // every automation clip of that control muted (sets up reenable)
          std::set<ObjectId> all;
          for (const Clip& c : s.playlist)
            if (const AutomationClip* ac = c.kind == ClipKind::Automation ? s.automation(c.source) : nullptr; ac && ac->owner == pid.owner && ac->index == pid.index)
              all.insert(c.id);
          ops::muteClips(app.doc, all, 1);
        }
        const Song& t = app.doc.song();
        int autos = 0, lastTrack = -1;
        for (const Clip& c : t.playlist)
          if (const AutomationClip* ac = c.kind == ClipKind::Automation ? t.automation(c.source) : nullptr; ac && ac->owner == pid.owner && ac->index == pid.index)
            ++autos, lastTrack = c.track;
        int used = 0;
        for (const Clip& c : t.playlist) used = std::max(used, c.track + 1);
        const char* clip = ImGui::GetClipboardText();
        std::printf("knobmenu frame %d: clips %d muted %zu track %d used %d name \"%s\" clipboard \"%s\" undo \"%s\"\n", frame, autos,
                    knobMutedAutomation(app, pid).size(), lastTrack, used,
                    lastTrack >= 0 && lastTrack < static_cast<int>(t.tracks.size()) ? t.tracks[static_cast<size_t>(lastTrack)].name.c_str() : "",
                    clip ? clip : "", app.doc.history().undoLabel().c_str());
      }
    } else if (l.cmd == "edit") {  // K-47: edit copy|paste <mixer|rack> [mixer index], through the Edit menu's own code
      const std::string what = l.args.empty() ? "" : l.args[0];
      if (l.args.size() > 1 && l.args[1] == "mixer") app.editFocus = App::EditFocus::Mixer;
      if (l.args.size() > 2) {
        const int m = std::atoi(l.args[2].c_str());
        if (m >= 0 && m < static_cast<int>(app.doc.song().mixer.size())) app.selMixer = app.doc.song().mixer[static_cast<size_t>(m)].id;
      }
      if (what == "copy") menus::editCopy(app);
      else if (what == "paste") menus::editPaste(app);
      std::printf("edit %s frame %d\n", what.c_str(), frame);
      std::fflush(stdout);
    } else if (l.cmd == "stress") {  // a seeded stress run (DevStress.h)
      devstress::start(l.args);
    } else if (l.cmd == "export") {  // export: the render job's state to stdout (ExportUi.h)
      std::printf("export frame %d: %s\n", frame, exportui::devState().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "exportstart") {  // exportstart <formats mask> <folder>: a render of the song with the dialog's other settings
      exportui::DevRender r;
      r.formats = std::atoi(l.a0.c_str());
      r.folder = l.args.size() > 1 ? l.args[1] : l.a1;
      exportui::devStart(app, r);
    } else if (l.cmd == "markerareas") {  // Export marker areas: open | dump | start <folder> | tick <row> on|off | pattern <text> (ExportUi.h)
      exportui::devMarkerAreas(app, l.args, frame);
    } else if (l.cmd == "exportdlg") {  // the Export audio dialog's choices: see ExportUi.h devExportDialog
      exportui::devExportDialog(app, l.args, frame);
    } else if (l.cmd == "exportcancel") {
      exportui::devCancel();
    } else if (l.cmd == "rmchan") {  // K-9: rmchan <index>, as the rack's Delete
      const auto& chs = app.doc.song().channels;
      const size_t ci = static_cast<size_t>(std::max(0, std::atoi(l.a0.c_str())));
      if (ci < chs.size()) app.doc.removeChannel(chs[ci].id);
    } else {
      nextPart = true;
    }
    }  // (end of this part)
    if (nextPart) {
    nextPart = false;
    if (l.cmd == "rackzip") {  // K-136: rackzip <index> [off]: the rack row zipped (a thin strip) or unzipped
      const auto& chs = app.doc.song().channels;
      const size_t ci = static_cast<size_t>(std::max(0, std::atoi(l.a0.c_str())));
      if (ci < chs.size()) {
        if (l.a1 == "off") app.rack.zipped.erase(chs[ci].id);
        else app.rack.zipped.insert(chs[ci].id);
      }
    } else if (l.cmd == "osopen") {  // K-119: osopen <file>...: the open request macOS sends to a running Gridline
      gl::opendocs::post(l.args.empty() ? std::vector<std::string>{l.a0} : l.args);
    } else if (l.cmd == "open") {  // J-167: open <file>: the normal open path (unsaved changes dropped first)
      app.doc.markSaved();
      app.openProject(l.args.empty() ? l.a0 : l.args[0]);
    } else if (l.cmd == "dialogopen") {  // J-167: File > Open, then OK on <file> the frame after the dialog shows
      app.doc.markSaved();
      app.openDialog();
      app.fileDialog.devAccept = l.args.empty() ? l.a0 : l.args[0];
    } else if (l.cmd == "filedialog") {  // the Open / Save dialog (FileDialogUi.h): open, place, go, sort, path, select, accept, state ...
      filedlgui::devCommand(app, l.args, frame);
    } else if (l.cmd == "dialogok") {  // J-184: OK with <file> on the file dialog that is (or next) open, whoever opened it
      app.fileDialog.devAccept = l.args.empty() ? l.a0 : l.args[0];
    } else if (l.cmd == "loadchoose") {  // K-42: answers the "which project in this archive" question
      app.projectLoad.choose(std::atoi(l.a0.c_str()));
    } else if (l.cmd == "loadstate") {  // J-167: the project load's phase, counts, log and the open popups to stdout
      projloadui::devReport(app, frame);
    } else if (l.cmd == "loadhold") {  // J-167: loadhold on|off: frames count during a load (off) or wait for it (on)
      devLoadHold = l.a0 != "off";
    } else if (l.cmd == "loadcancel") {  // J-167: the window's Cancel
      app.cancelProjectLoad();
    } else if (l.cmd == "loadfilter") {  // J-167: loadfilter on|off: the log shows only the warnings (the footer's toggle)
      projloadui::setWarningsOnly(l.a0 != "off");
    } else if (l.cmd == "urlimport") {  // J-192: Import from URL (UrlImportUi.h)
      urlimportui::devCommand(app, l.args);
    } else if (l.cmd == "waitfor") {  // J-108
      // (J-111f: a quoted name may hold spaces, "collab-name:Night Drive")
      const std::string& name = l.args.empty() ? l.a0 : l.args[0];
      const std::string& secs = l.args.size() > 1 ? l.args[1] : l.a1;
      devWait = {name, std::max(0.0, std::strtod(secs.c_str(), nullptr)), SDL_GetPerformanceCounter(), true, ImGui::GetTime()};
    } else if (l.cmd == "gsfdemo") {  // GSF G1: "gsfdemo on|off" the controls window; "gsfdemo" its rects and values
      if (l.a0 == "layout") gsf::devLayoutCommand(app, l.a1, frame);  // G5: "gsfdemo layout <px>" / "gsfdemo layout"
      else gsf::devDemoCommand(app, l.a0, frame);
    } else if (l.cmd == "taptempo") {  // K-48: "taptempo": the shared tapper to stdout; "taptempo action": the controller action; "taptempo bar": where the top bar's groups sit
      if (l.a0 == "action") {
        app.runAction(RemoteAction::TapTempo);
      } else if (l.a0 == "monitor") {  // K-48 review: "taptempo monitor <cpu %|off> [<out dB>]": what the bar's monitor shows
        const float cpu = l.a1 == "off" ? -1.0f : static_cast<float>(std::strtod(l.a1.c_str(), nullptr));
        const float db = l.args.size() > 2 ? static_cast<float>(std::strtod(l.args[2].c_str(), nullptr)) : std::numeric_limits<float>::quiet_NaN();
        devTopBarMonitor(cpu, db);
      } else if (l.a0 == "fit") {  // K-132: "taptempo fit <px>": the bar fits into that width (the overflow popup)
        devTopBarFitWidth(static_cast<float>(std::strtod(l.a1.c_str(), nullptr)));
      } else if (l.a0 == "bar") {
        for (const char* n : {"stop", "bar_transport", "bar_tempo", "taptempo", "bar_pos", "bar_pattern", "bar_master", "bar_monitor", "bar_windows", "bar_more"}) {
          float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
          if (topBarButtonRect(n, x0, y0, x1, y1)) std::printf("bar frame %d: %s %.1f %.1f %.1f %.1f\n", frame, n, static_cast<double>(x0), static_cast<double>(y0), static_cast<double>(x1), static_cast<double>(y1));
        }
      } else {
        std::printf("taptempo frame %d: taps %d bpm %.3f tempo %.3f undo %zu listening %d\n", frame, static_cast<int>(app.tapper.taps.size()), app.tapper.bpm(), app.doc.song().tempo, app.doc.history().position(), app.tapListening() ? 1 : 0);
      }
      std::fflush(stdout);
    } else if (l.cmd == "endless") {  // GitHub #93: the endless drag's state (stand-in system); "endless refuse 0|1"
      if (l.a0 == "refuse") {
        endlessdrag::setSimulatedRefusal(l.a1 == "1");
      } else {
        const endlessdrag::Session& es = endlessdrag::session();
        const endlessdrag::SimState& sim = endlessdrag::simulated();
        std::printf("endless frame %d: active %d begins %d ends %d refused %d relative %d warps %d warp %d %d start %d %d\n", frame, es.active() ? 1 : 0,
                    es.begins(), es.ends(), es.refusals(), sim.relative ? 1 : 0, sim.warps, sim.x, sim.y, es.startX(), es.startY());
      }
      std::fflush(stdout);
    } else if (l.cmd == "tempo" && l.a0.empty()) {  // J-198: the song tempo to stdout
      std::printf("tempo frame %d: %.3f undo %zu\n", frame, app.doc.song().tempo, app.doc.history().position());
      std::fflush(stdout);
    } else if (l.cmd == "tempo") {  // J-193: tempo <bpm>: the song tempo, as the tempo display sets it (one undo step)
      app.doc.setParam(songParam(SongParam::Tempo), std::strtod(l.a0.c_str(), nullptr), false);
      app.syncEngine();
    } else if (l.cmd == "crashbox") {  // K-538 (dev): the crash code box's room and its widest line
      crashui::devBox(frame);
    } else if (l.cmd == "crashpick") {  // K-472 V3 (dev): crashpick <n>: a button of the crash pop-up (CrashUi.h devPick)
      crashui::devPick(std::atoi(l.a0.c_str()));
    } else if (l.cmd == "history") {  // K-472 V3 (dev): the undo history and the "Before the crash" list
      undoui::devPrint(app, frame);
    } else if (l.cmd == "undo") {
      app.doc.undo();
      app.syncEngine();
    } else if (l.cmd == "redo") {  // J-213
      app.doc.redo();
      app.syncEngine();
    } else if (l.cmd == "replace") {  // J-213: replace <type>: the open channel's instrument, as "Replace instrument" picks it
      const ObjectId ch = app.settingsChannel != kNoId ? app.settingsChannel : app.selChannel;
      if (app.doc.setChannelPlugin(ch, l.args.empty() ? l.a0 : l.args[0])) pui::pluginReplaced(PluginTarget{ch, -1});  // (a quoted type may hold a space)
      app.syncEngine();
    } else if (l.cmd == "addvia") {  // K-125: addvia <rack|below|replace|droprack|dropplaylist|picker> <type>: an instrument added the way that path adds it
      // (K-289: also dropmixer <type>, filemixer|filerack|fileopen|filedesk <path>, which may be quoted)
      const std::string type = l.args.size() > 1 ? l.args[1] : l.a1;
      if (l.a0 == "rack") menus::addInstrumentPick(app, type);
      else if (l.a0 == "below") menus::addInstrumentPick(app, type, app.selChannel);
      else if (l.a0 == "replace") menus::replaceInstrumentPick(app, app.selChannel, type);
      else if (l.a0 == "droprack") browserui::performPluginDrop(app, type, browse::DropTarget::Rack, {});
      else if (l.a0 == "dropplaylist") browserui::performPluginDrop(app, type, browse::DropTarget::Playlist, {});
      else if (l.a0 == "picker") browserui::pickerAdd(app, type);
      // K-289: onto mixer track 1 (a plugin, or a file); a file onto the rack, opened as a double-click
      // in the browser does, or dropped from the desktop onto the rack
      else if (l.a0 == "dropmixer" || l.a0 == "filemixer") {
        browserui::DropPlace pl;
        if (app.doc.song().mixer.size() > 1) pl.mixer = app.doc.song().mixer[1].id;
        if (l.a0 == "dropmixer") browserui::performPluginDrop(app, type, browse::DropTarget::MixerTrack, pl);
        else browserui::performDrop(app, type, browse::DropTarget::MixerTrack, pl);
      } else if (l.a0 == "filerack") browserui::performDrop(app, type, browse::DropTarget::Rack, {});
      else if (l.a0 == "fileopen") browserui::openFile(app, type);
      else if (l.a0 == "filedesk") {
        xdrop::Item it;
        it.path = type;
        it.name = std::filesystem::path(type).filename().string();
        browserui::performItems(app, {it}, browse::DropTarget::Rack, {}, {});
      }
      app.syncEngine();
    } else if (l.cmd == "plugicons") {  // K-450: "plugicons reset" / "plugicons": plugin icons drawn per surface since the reset
      if (l.a0 == "reset") {
        ui::resetPluginIconCounts();
      } else {
        const ui::PluginIconCounts& pc = ui::pluginIconCounts();
        std::printf("plugicons frame %d:", frame);
        for (int k = 0; k < static_cast<int>(ui::PluginIconSurface::Count); ++k)
          std::printf(" %s %d/%d/%d", ui::pluginIconSurfaceName(static_cast<ui::PluginIconSurface>(k)), pc.own[k], pc.generic[k], pc.mistakes[k]);
        std::printf("\n");
        std::fflush(stdout);
      }
    } else if (l.cmd == "pickerhead") {  // dev: the plugin picker's header parts, overlaps, parts outside (BrowserUi.h)
      std::printf("%s", browserui::devPickerHeader().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "openwin") {  // K-450 (dev): openwin <window name>: a layout window opens (as from the View menu)
      std::string w;
      for (size_t i = 0; i < l.args.size(); ++i) w += (i ? " " : "") + l.args[i];
      if (bool* f = layoutui::windowOpenFlag(app, w.empty() ? l.a0 : w)) *f = true;
    } else if (l.cmd == "closeplugins") {  // K-125: every plugin window closed, as View > Close plugin windows
      app.closePluginWindows();
    } else if (l.cmd == "instview") {  // K-124 / K-125: the open channel settings and the focused window
      const Channel* c = app.doc.song().channel(app.settingsChannel);
      const ImGuiContext& g = *ImGui::GetCurrentContext();
      const ImGuiWindow* nav = g.NavWindow ? g.NavWindow->RootWindow : nullptr;
      std::printf("instview frame %d: open \"%s\" type %s focus \"%s\" channels %zu undo %zu popup %d text %d fx %d\n", frame,
                  c ? c->name.c_str() : "-", c ? c->plugin.type.c_str() : "-", nav ? ui::stableWindowName(nav->Name) : "-",
                  app.doc.song().channels.size(), app.doc.history().position(),
                  ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) ? 1 : 0,
                  ImGui::GetIO().WantTextInput ? 1 : 0, app.fxEditor.first != kNoId ? app.fxEditor.second : -1);  // K-289: the open effect slot
      std::fflush(stdout);
    } else if (l.cmd == "pickpreset") {  // J-213: pickpreset <index>: the open plugin header loads that entry of its preset list
      const bool slot = app.fxEditor.first != kNoId && app.fxEditor.second >= 0;
      pui::devPickPreset(slot ? PluginTarget{app.fxEditor.first, app.fxEditor.second} : PluginTarget{app.settingsChannel, -1}, std::atoi(l.a0.c_str()));
    } else if (l.cmd == "savepreset") {  // K-562: savepreset <name>: the open plugin saved as a user preset, as its header does
      const bool slot = app.fxEditor.first != kNoId && app.fxEditor.second >= 0;
      const PluginTarget t = slot ? PluginTarget{app.fxEditor.first, app.fxEditor.second} : PluginTarget{app.settingsChannel, -1};
      const bool ok = pui::devSavePreset(app, t, l.a0);
      const PluginState* st = t.state(app.doc.song());
      std::printf("savepreset %s sandboxed %d\n", ok ? "saved" : "failed", st && host::runsInSandbox(st->type) ? 1 : 0);
    } else {
      nextPart = true;
    }
    }  // (end of this part)
    if (nextPart) {
    nextPart = false;
    if (l.cmd == "renamechannel") {  // J-213: renamechannel <name>: the open channel, as its name field does
      app.doc.renameChannel(app.settingsChannel, l.args.empty() ? l.a0 : l.args[0]);
    } else if (l.cmd == "pluginview") {  // J-213: what the open plugin window shows: title, plugin, preset selector
      const bool slot = app.fxEditor.first != kNoId && app.fxEditor.second >= 0;
      const PluginTarget t = slot ? PluginTarget{app.fxEditor.first, app.fxEditor.second} : PluginTarget{app.settingsChannel, -1};
      const Song& s = app.doc.song();
      const PluginState* st = t.state(s);
      const PluginInfo* info = st ? findPlugin(st->type) : nullptr;
      const Channel* c = slot ? nullptr : s.channel(t.owner);
      std::string headerType;
      bool onB = false;
      const std::string preset = pui::devHeaderPreset(t, &headerType, &onB);
      std::printf("pluginview frame %d: window \"%s\" plugin %s \"%s\" header %s preset \"%s\" ab %s undo %zu \"%s\"\n", frame,
                  c ? c->name.c_str() : "-", st ? st->type.c_str() : "-", info ? info->name.c_str() : "-", headerType.empty() ? "-" : headerType.c_str(),
                  preset.c_str(), onB ? "B" : "A", app.doc.history().position(), app.doc.history().undoLabel().c_str());
      std::fflush(stdout);
    } else if (l.cmd == "atparam" || l.cmd == "plug") {
      // "atparam <k> [dx dy]": the scripted pointer to the centre of the last drawn control of
      // parameter k of the open plugin editor (the --plugin / --fx / --chan target), plus logical px.
      // "plug [k...]": the undo position, the labels around it, a hash of the plugin's data and
      // the values of parameters k (undo tests for plugin editors).
      const bool slot = app.fxEditor.first != kNoId && app.fxEditor.second >= 0;
      auto pidOf = [&](const std::string& k) {
        const int i = std::atoi(k.c_str());
        return slot ? slotParam(app.fxEditor.first, app.fxEditor.second, i) : channelPluginParam(app.settingsChannel, i);
      };
      if (l.cmd == "atparam") {
        pui::DevItem it;
        if (!pui::devItem(pidOf(l.a0), it)) {
          std::printf("atparam frame %d: param %s not shown\n", frame, l.a0.c_str());
        } else {
          const char* zkey = slot ? "fxeditor" : "channelsettings";
          const ImVec2 centre = edzoomui::toScreen(zkey, ImVec2((it.x0 + it.x1) * 0.5f, (it.y0 + it.y1) * 0.5f));
          // A control scrolled out of its window's view (a tall editor in Clips' short room above its
          // band, at the tests' pinned 100 %) is scrolled into view first, then aimed at again on the
          // next frames ("atparam ... revealed"). Never while a button is held: a drag aims past the
          // control on purpose.
          if (!ImGui::IsAnyMouseDown() && pui::devReveal(it, centre)) devAimAgain = {l.a0, l.a1, l.a2, frame + 8};
          pointer = ImVec2((it.x0 + it.x1) * 0.5f + std::strtof(l.a1.c_str(), nullptr), (it.y0 + it.y1) * 0.5f + std::strtof(l.a2.c_str(), nullptr));
          pointer = edzoomui::toScreen(zkey, pointer);  // K-19: where it shows in a magnified editor
          io.AddMousePosEvent(pointer.x, pointer.y);
          std::printf("atparam frame %d: param %s at %.1f %.1f\n", frame, l.a0.c_str(), static_cast<double>(pointer.x), static_cast<double>(pointer.y));
        }
      } else {
        const Song& s = app.doc.song();
        const Channel* ch = slot ? nullptr : s.channel(app.settingsChannel);
        const MixerTrack* mt = slot ? s.mixerTrack(app.fxEditor.first) : nullptr;
        const PluginState* st = ch ? &ch->plugin : mt && app.fxEditor.second >= 0 && static_cast<size_t>(app.fxEditor.second) < mt->slots.size() ? &mt->slots[static_cast<size_t>(app.fxEditor.second)].plugin : nullptr;
        const UndoStack& h = app.doc.history();
        std::printf("plug frame %d: undo %zu of %zu undoLabel \"%s\" redoLabel \"%s\" data %016llx\n", frame, h.position(), h.size(),
                    h.undoLabel().c_str(), h.redoLabel().c_str(),
                    static_cast<unsigned long long>(st ? std::hash<std::string>{}(st->data) : 0));
        for (const std::string& k : l.args)
          std::printf("  param %s %.6f\n", k.c_str(), getParam(s, pidOf(k)).value_or(-1.0));
      }
      std::fflush(stdout);
    } else if (l.cmd == "channels") {
      const Song& s = app.doc.song();
      std::printf("channels frame %d: %zu channels, %zu patterns, undo %zu\n", frame, s.channels.size(), s.patterns.size(), app.doc.history().position());
      const Pattern* pat = s.pattern(app.curPattern);
      for (const auto& c : s.channels) {
        // J-97: routing, volume, pan and the current pattern's steps / notes (kept by drop-to-replace).
        int steps = 0;
        size_t notes = 0;
        if (pat) {
          if (auto it = pat->steps.find(c.id); it != pat->steps.end())
            for (uint8_t v : it->second) steps += v > 0;
          if (auto it = pat->notes.find(c.id); it != pat->notes.end()) notes = it->second.size();
        }
        std::printf("  channel %u %s type %s data %s mixer %d vol %.3f pan %.3f steps %d notes %zu\n", static_cast<unsigned>(c.id), c.name.c_str(),
                    c.plugin.type.c_str(), std::filesystem::path(c.plugin.data).filename().string().c_str(), s.mixerIndex(c.mixerTrack),
                    static_cast<double>(c.gain), static_cast<double>(c.pan), steps, notes);
      }
      std::fflush(stdout);
    } else if (l.cmd == "routes") {  // J-195: each channel's mixer track (index and name), the mixer size, the selected track
      const Song& s = app.doc.song();
      std::printf("routes frame %d: %zu mixer tracks, selected %d, undo %zu \"%s\"\n", frame, s.mixer.size(), s.mixerIndex(app.selMixer),
                  app.doc.history().position(), app.doc.history().undoLabel().c_str());
      for (const auto& c : s.channels) {
        const int mi = std::max(0, s.mixerIndex(c.mixerTrack));
        std::printf("  route %s -> %d \"%s\"\n", c.name.c_str(), mi, mixerTrackName(s, static_cast<size_t>(mi)).c_str());
      }
      std::fflush(stdout);
    } else if (l.cmd == "edzoom") {  // K-19: edzoom <window key> (fxeditor | channelsettings): the editor zoom drawn last frame
      edzoomui::devDump(l.a0.c_str());
    } else if (l.cmd == "hdrpreset") {  // K-286: hdrpreset: the open plugin header's preset name and its place in the list
      const bool slot = app.fxEditor.first != kNoId && app.fxEditor.second >= 0;
      int index = -1;
      const std::string name = pui::devHeaderPreset(slot ? PluginTarget{app.fxEditor.first, app.fxEditor.second} : PluginTarget{app.settingsChannel, -1}, nullptr, nullptr, &index);
      std::printf("hdrpreset frame %d: \"%s\" index %d undo %zu\n", frame, name.c_str(), index, app.doc.history().position());
      std::fflush(stdout);
    } else if (l.cmd == "hdrlayout") {  // c080: hdrlayout: every plugin header's B2 layout (type, fold, strip, items)
      pui::devPrintHeaderLayouts(frame);
    } else if (l.cmd == "hdrmix") {  // K-286: hdrmix: the effect header's mix knob (last drawn) against its window's right edge
      const pui::DevHeaderMix& m = pui::devHeaderMix();
      std::printf("hdrmix frame %d: drawn %d knob %.1f,%.1f-%.1f,%.1f content right %.1f gap %.1f\n", frame, m.frame, static_cast<double>(m.min.x),
                  static_cast<double>(m.min.y), static_cast<double>(m.max.x), static_cast<double>(m.max.y), static_cast<double>(m.contentRight),
                  static_cast<double>(m.contentRight - m.max.x));
      std::fflush(stdout);
    } else if (l.cmd == "inkaudit") {  // K-492: inkaudit <window name part> [label]: text contrast against what lies under it, after this frame
      inkaudit::request(l.a0, l.a1);
    } else if (l.cmd == "togglelog") {  // K-542: togglelog [label]: how this frame's shared button faces were drawn (underlines, lit edges, tints)
      togglelog::request(l.a0);
    } else if (l.cmd == "flatknobs") {  // K-634: flatknobs 0|1
      ui::devFlatKnobs(l.a0 == "1");
    } else if (l.cmd == "edzoomset") {  // K-19: edzoomset <plugin type> <zoom, 0 = automatic>: as the Editor size menu sets it
      app.settings.set("ui.editorZoom", edzoom::withZoom(app.settings.getString("ui.editorZoom"), l.a0, std::strtof(l.a1.c_str(), nullptr)));
    } else if (l.cmd == "dialogfit") {  // K-442: dialogfit ["<label>"...]: each dialog's rect against the work area, the labels' visibility
      devDialogFit(l.args, frame);
    } else if (l.cmd == "windows") {  // J-111h: windows [frames]
      devWindowsLeft = std::max(1, std::atoi(l.a0.c_str()));
    } else if (l.cmd == "zorder") {  // the floating windows back to front and the focused one (WindowRaise.h)
      ui::devDumpZOrder(frame);
    } else if (devHarmonyCommand(app, l, frame, pointer)) {  // K-102
    } else if (l.cmd == "stampstate") {  // the piano roll's chord stamp: chord, inversion, scale chord, recent chords
      std::string rec;
      for (int c : stampui::recent(app)) rec += (rec.empty() ? "" : ",") + std::to_string(c);
      std::printf("stampstate frame %d: on %d chord %d inversion %d auto %d label \"%s\" recent \"%s\" tool %d\n", frame, stampui::on(app.piano) ? 1 : 0,
                  app.piano.stampChord, app.piano.stampInversion, app.piano.stampAuto, stampui::shortLabel(app.piano).c_str(), rec.c_str(),
                  static_cast<int>(app.piano.tool));
      std::fflush(stdout);
    } else if (l.cmd == "shot") {
      devShotPending = l.args.empty() ? l.a0 : l.args[0];  // J-97: a quoted path may hold spaces
    } else if (l.cmd == "stackshot") {  // 0.7.8: stackshot <png>: the main window's frame with this app's windows over it as stacked (macOS)
      devStackPending = l.args.empty() ? l.a0 : l.args[0];
    } else if (l.cmd == "mknotes" || l.cmd == "notes" || l.cmd == "selnotes" || l.cmd == "lane" || l.cmd == "scalehandle" || l.cmd == "pianozoom" || l.cmd == "pianolane" || l.cmd == "pianodrawn" || l.cmd == "pianosnap" || l.cmd == "pianogridfirm" || l.cmd == "bendline" ||
               l.cmd == "alane" || l.cmd == "alanetarget" || l.cmd == "alaneshape" || l.cmd == "alanesimplify" || l.cmd == "pianotool" || l.cmd == "pianobar") {
      devPianoCommand(app, l, frame);
    } else if (l.cmd == "perfpanel") {  // 0.7.8: the Performance panel's last layout (the Tracker's own look: its boxes, texts cut or wrapped)
      if (l.args.size() > 1 && l.args[0] == "phase") performanceDevPhase(std::atoi(l.args[1].c_str()));  // K-475
      else performanceDevReport(app, frame);
    } else if (l.cmd == "speech") {  // K-107: opens the Speech dialog (any layout); K-313: speech <style> "<text>" [preview]; speech lit
      if (l.args.empty()) speechui::open(app);
      else if (l.args[0] == "fit") speechui::devFit(frame);  // K-487
      else if (l.args[0] == "clear") speechui::devClear();
      else if (l.args[0] == "state") speechui::devState(frame);
      else if (l.args[0] == "pick" && l.args.size() > 2) speechui::devPick(std::atoi(l.args[1].c_str()), std::atoi(l.args[2].c_str()));
      else if (l.args[0] == "lit") std::printf("speech preview frame %d lit %d\n", frame, speechui::devPlaying(app) ? 1 : 0);
      else speechui::devSet(l.args[0], l.args.size() > 1 ? l.args[1] : std::string(), l.args.size() > 2 && l.args[2] == "preview",
                            l.args.size() > 2 && l.args[2] == "add");
    } else if (l.cmd == "gamepad") {  // K-199: gamepad button <name> [l1] | gamepad state
      gamepadui::devCommand(app, l.args, frame);
    } else if (l.cmd == "launcher") {  // J-141: launcher [home|back|close]: the launcher's state and tiles to stdout
      if (l.a0 == "home") app.home.showHome(app.now);
      else if (l.a0 == "back") app.home.back(app.now);
      else if (l.a0 == "close") app.closeProject();
      else launcherui::devReport(app);
    } else if (l.cmd == "a11y" && l.a0 == "reader") {  // K-475 A7: SCREEN_READER platform=... listening=... sent=...
      screenreader::printState();
    } else if (l.cmd == "a11y" && l.a0 == "tree") {  // K-475 A6: a11y tree on|off|dump <file>|count|find <name or id>
      std::string rest;
      for (size_t k = 1; k < l.args.size(); ++k) rest += (k > 1 ? " " : "") + l.args[k];
      a11ytree::devCommand(app, rest);
    } else if (l.cmd == "a11y") {  // K-475 A4: a11y next|prev|tab|backtab|esc|state
      a11ykeys::devCommand(app, l.a0.c_str(), std::atoi(l.a1.c_str()));
    } else if (l.cmd == "wizard") {  // K-105: wizard open|step <1..4>|next|back|close|look <id>|tone|state
      setupwizard::devCommand(app, l.args, frame);
    } else if (l.cmd == "tour") {  // K-105: tour start [demo]|menu|next|back|step <1..N>|stop|state
      guidedtour::devCommand(app, l.args, frame);
    } else {
      nextPart = true;
    }
    }  // (end of this part)
    if (nextPart) {
    nextPart = false;
    if (l.cmd == "dump") {
      const Song& s = app.doc.song();
      std::printf("dump frame %d: %zu clips, %zu selected, undo %zu\n", frame, s.playlist.size(), app.playlist.selected.size(),
                  app.doc.history().position());
      for (const auto& c : s.playlist)
        std::printf("  clip %u kind %d track %d start %lld len %lld offset %lld audioStart %.6f muted %d pattern %u group %u sel %d"
                    " source %u audioEnd %.6f fadeIn %.6f fadeOut %.6f gain %.4f pitch %.2f stretch %.4f reverse %d syncBpm %.4f tempoLock %d loop %d"
                    " loopStart %lld loopLength %lld warp %zu\n",
                    static_cast<unsigned>(c.id), static_cast<int>(c.kind), c.track, static_cast<long long>(c.start),
                    static_cast<long long>(s.clipLength(c)), static_cast<long long>(c.offset), c.audioStart, c.muted ? 1 : 0,
                    static_cast<unsigned>(c.pattern), static_cast<unsigned>(c.group), app.playlist.selected.count(c.id) ? 1 : 0,
                    static_cast<unsigned>(c.source), c.audioEnd, c.fadeIn, c.fadeOut, static_cast<double>(c.gain),
                    static_cast<double>(c.pitch), c.stretch, c.reverse ? 1 : 0, c.syncBpm, c.tempoLock ? 1 : 0, c.loop ? 1 : 0,
                    static_cast<long long>(c.loopStart), static_cast<long long>(c.loopLength), c.warp.size());  // (K-114: loop; K-140: its own loop; K-85: warp markers)
      // K-489: the live area (the clip grid's storage), whether it is a grid only, where this layout starts the song.
      // The transport's position as its display writes it (from the song's start).
      std::printf("  live area %lld gridonly %d origin %lld postext %s\n", static_cast<long long>(s.live.areaEnd), s.live.gridOnly ? 1 : 0,
                  static_cast<long long>(livelook::arrangementOrigin(app)),
                  menuparity::positionText(app, app.engine.position(), livelook::songOrigin(app)).c_str());
      // K-112b (R02-01 / R02-04): the tracks' automation lanes and the cycle area.
      // (no ";" in dumps: CMake tests split a captured output at it)
      std::printf("  cycle on %d start %lld end %lld, tracks %zu, channels %zu, automations %zu, position %lld\n", s.cycleOn ? 1 : 0,
                  static_cast<long long>(s.cycleStart), static_cast<long long>(s.cycleEnd), s.tracks.size(), s.channels.size(), s.automations.size(),
                  static_cast<long long>(app.engine.position()));
      for (size_t t = 0; t < s.tracks.size(); ++t)
        if (s.tracks[t].laneSet || s.tracks[t].channel != kNoId)
          std::printf("  track %zu name %s lane shown %d set %d owner %u index %u channel %u\n", t, s.tracks[t].name.c_str(), s.tracks[t].laneShown ? 1 : 0,
                      s.tracks[t].laneSet ? 1 : 0, static_cast<unsigned>(s.tracks[t].laneOwner), s.tracks[t].laneIndex, static_cast<unsigned>(s.tracks[t].channel));
      std::fflush(stdout);
    } else if (l.cmd == "serials") {  // K-471 P2: whole-song serializations the interface thread has made so far
      std::printf("serials frame %d: interface %llu timeline %llu\n", frame, static_cast<unsigned long long>(interfaceThreadSerializations()),
                  static_cast<unsigned long long>(history::sessionTimelineBuilds()));  // (K-471 P3: history timeline builds)
      std::fflush(stdout);
    } else if (l.cmd == "atlashash") {  // K-471 P6: the icon atlas's bytes, hashed (pre-raster on and off give the same)
      uint64_t h = 1469598103934665603ull;
      const auto& pages = icons::atlas().pages();
      for (const auto& pg : pages)
        for (uint8_t b : pg.alpha) h = (h ^ b) * 1099511628211ull;
      std::printf("atlashash %016llx pages %d entries %d ui_rasters %d taken %d\n", static_cast<unsigned long long>(h),
                  static_cast<int>(pages.size()), icons::atlas().entryCount(), icons::prewarm::interfaceRasters(), icons::prewarm::taken());
      std::fflush(stdout);
    } else if (l.cmd == "glyphcheck") {  // K-471 P6: glyphcheck <utf-8 text>: the characters the interface font cannot draw
      int total = 0, missing = 0;
      ImFont* f = ImGui::GetIO().FontDefault ? ImGui::GetIO().FontDefault : ImGui::GetFont();
      for (const char* t = l.a0.c_str(); *t;) {
        unsigned int c = 0;
        const int n = ImTextCharFromUtf8(&c, t, nullptr);
        if (n <= 0) break;
        t += n;
        ++total;
        if (!f || !f->IsGlyphInFont(static_cast<ImWchar>(c))) ++missing;
      }
      std::printf("glyphcheck frame %d: chars %d missing %d\n", frame, total, missing);
      std::fflush(stdout);
    } else if (l.cmd == "songlookups") {  // K-471 P4: the interface thread's song id look-ups since the last one; then reset
      const SongLookupStats st = songLookupStats();
      std::printf("songlookups frame %d: lookups %llu visits %llu rebuilds %llu misses %llu none %llu\n", frame,
                  static_cast<unsigned long long>(st.lookups), static_cast<unsigned long long>(st.visits),
                  static_cast<unsigned long long>(st.rebuilds), static_cast<unsigned long long>(st.misses),
                  static_cast<unsigned long long>(st.noIdMisses));
      std::fflush(stdout);
      resetSongLookupStats();
    } else if (l.cmd == "builds") {  // J-196: program builds and clip level patches so far, renders waiting for an edit to end
      std::printf("builds frame %d: builds %llu patches %llu deferred %d voices made %llu kept %llu params %llu fxwarm %llu\n", frame,
                  static_cast<unsigned long long>(app.builder.builds()), static_cast<unsigned long long>(app.builder.patches()),
                  app.builder.deferredRenders() ? 1 : 0, static_cast<unsigned long long>(app.builder.voicesMade()),
                  static_cast<unsigned long long>(app.builder.voicesReused()), static_cast<unsigned long long>(app.builder.paramPatches()),
                  static_cast<unsigned long long>(app.builder.buildFxWarmUps()));  // K-471 P2, P7
      std::fflush(stdout);
    } else if (l.cmd == "autoedit") {  // J-173: what the automation editor shows (a playlist clip or a pattern's clip)
      ObjectId aid = kNoId, pid = kNoId;
      ParamId tgt{};
      const bool open = automationEditorTarget(&aid, &pid, &tgt);
      const AutomationEditorView& av = automationEditorView();
      std::printf("autoedit frame %d: open %d automation %u pattern %u target %u %u view sx %.3f pxPerTick %.6f hthumb %.3f %.3f y %.2f grid %.2f %.2f\n",
                  frame, open ? 1 : 0, static_cast<unsigned>(aid), static_cast<unsigned>(pid), static_cast<unsigned>(tgt.owner),
                  static_cast<unsigned>(tgt.index), av.scrollX, av.pxPerTick, av.thumb0, av.thumb1, av.barY, av.gridX0, av.gridX1);
      std::fflush(stdout);
    } else if (l.cmd == "aepoints") {  // K-202: the editor's draw-curve chooser, value area and points
      const AutomationEditorView& av = automationEditorView();
      std::string items;
      for (int i = 0; i < 6; ++i) {  // the open chooser's items (-1 -1: not shown)
        ImVec2 c(-1, -1);
        curveChooserItemCenter(i, &c);
        char b[48];
        std::snprintf(b, sizeof b, " %.0f %.0f", static_cast<double>(c.x), static_cast<double>(c.y));
        items += b;
      }
      std::printf("aepoints frame %d: chip %.1f %.1f %.1f %.1f gridy %.1f %.1f gridx %.1f %.1f shape %d undo %zu items%s %s\n", frame, av.chipX0,
                  av.chipY0, av.chipX1, av.chipY1, av.gridY0, av.gridY1, av.gridX0, av.gridX1, av.drawShape, app.doc.history().position(),
                  items.c_str(), automationEditorPointsDump(app).c_str());
      std::fflush(stdout);
    } else if (l.cmd == "selpattern") {  // J-173: selpattern <id>: the current pattern
      app.selectPattern(static_cast<ObjectId>(std::atoi(l.a0.c_str())));
    } else if (l.cmd == "patterns") {  // K-428: pattern names and undo state to stdout
      const Song& s = app.doc.song();
      std::printf("patterns frame %d: cur %u undo %zu \"%s\"", frame, static_cast<unsigned>(app.curPattern),
                  app.doc.history().position(), app.doc.history().undoLabel().c_str());
      for (const auto& p : s.patterns) std::printf(" [%u:\"%s\"]", static_cast<unsigned>(p.id), p.name.c_str());
      std::printf("\n");
      std::fflush(stdout);
    } else if (l.cmd == "patauto") {  // J-173: every pattern's automation clips to stdout
      const Song& s = app.doc.song();
      std::printf("patauto frame %d: undo %zu\n", frame, app.doc.history().position());
      for (const auto& p : s.patterns)
        for (const auto& c : p.automation)
          std::printf("  pa %u %u %u name \"%s\" points %zu\n", static_cast<unsigned>(p.id), static_cast<unsigned>(c.owner),
                      static_cast<unsigned>(c.index), c.name.c_str(), c.points.size());
      std::printf("  automations %zu playlist %zu\n", s.automations.size(), s.playlist.size());
      std::fflush(stdout);
    } else if (l.cmd == "autooverride") {  // N59-01: autooverride show <owner> <index> | show pan <mixer index> | reenable
      if (l.a0 == "reenable") {
        reenableAutomation(app);
      } else {
        ParamId pid{static_cast<ObjectId>(std::atoi(l.a1.c_str())), static_cast<uint32_t>(std::atoi(l.a2.c_str()))};
        const size_t mi = static_cast<size_t>(std::max(0, std::atoi(l.a2.c_str())));
        if (l.a1 == "pan" && mi < app.doc.song().mixer.size()) pid = mixerParam(app.doc.song().mixer[mi].id, MixerParam::Pan);
        double live = 0;
        const bool driven = app.builder.modulatedValue(pid, live);
        const auto stored = getParam(app.doc.song(), pid);
        char lv[32] = "none";
        if (driven) std::snprintf(lv, sizeof lv, "%.4f", std::clamp(live, -1e6, 1e6));
        std::printf("autooverride frame %d: count %d overridden %d held %d live %s stored %.4f undo %zu playing %d\n", frame,
                    automationOverrideCount(), automationOverridden(pid) ? 1 : 0, app.builder.automationHeld(pid) ? 1 : 0, lv,
                    stored ? *stored : 0.0, app.doc.history().position(), app.engine.playing() ? 1 : 0);
        std::fflush(stdout);
      }
    } else if (l.cmd == "autolane") {  // K-112b: autolane <track>: the Tracks layout's automation lane under it
      devShowAutomationLane(std::atoi(l.a0.c_str()));
    } else if (l.cmd == "menu" && l.a0 == "open") {  // K-112b: menu open <id>: that menu opens (Windows.h devMenuOpen)
      devMenuOpen(l.a1);
    } else if (l.cmd == "menu" && l.a0 == "click") {  // K-456: menu click <row>: a click on a row devRackItem names
      std::printf("menu click frame %d: %s %s\n", frame, l.a1.c_str(), devRackClick(l.a1) ? "clicked" : "not shown");
      std::fflush(stdout);
    } else if (l.cmd == "fxopen") {  // K-112b: fxopen <mixer track> <slot>: the effect window shows that slot (as --fx)
      const size_t mi = static_cast<size_t>(std::atoi(l.a0.c_str()));
      if (mi < app.doc.song().mixer.size()) app.fxEditor = {app.doc.song().mixer[mi].id, std::atoi(l.a1.c_str())};
    } else if (l.cmd == "zoomsl") {  // 0.7.8 (dev): the time zoom sliders (Smooth): track ends, centre line, the frame last drawn; the zooms
      for (int w = 0; w < 2; ++w) {
        const ZoomSliderGeometry& g = zoomSliderGeometry(w);
        std::printf("zoomsl frame %d: %s x0 %.1f x1 %.1f y %.1f drawn %d px %.7f scroll %.3f\n", frame, w ? "piano" : "tracks",
                    static_cast<double>(g.x0), static_cast<double>(g.x1), static_cast<double>(g.y), g.frame,
                    static_cast<double>(w ? app.piano.pxPerTick : app.playlist.pxPerTick), static_cast<double>(w ? app.piano.scrollX : app.playlist.scrollX));
      }
      std::fflush(stdout);
    } else if (l.cmd == "plgeom") {  // J-118: the playlist's geometry (Windows.h PlaylistGeometry)
      const PlaylistGeometry& g = playlistGeometry();
      std::printf("plgeom frame %d: valid %d x0 %.3f pxPerTick %.6f tabs %.1f %.1f %.1f tabY %.1f\n", frame, g.valid ? 1 : 0,
                  static_cast<double>(g.x0), static_cast<double>(g.pxPerTick), static_cast<double>(g.tabX[0]),
                  static_cast<double>(g.tabX[1]), static_cast<double>(g.tabX[2]), static_cast<double>(g.tabY));
      std::printf("  plus %.1f %.1f droptrack %d patterns %zu current %u undo %zu \"%s\"\n", static_cast<double>(g.plusX),
                  static_cast<double>(g.plusY), g.dropTrack, app.doc.song().patterns.size(), static_cast<unsigned>(app.curPattern),
                  app.doc.history().position(), app.doc.history().undoLabel().c_str());  // J-208
      std::printf("  view scrollY %.3f trackHeight %.4f grid %.1f %.1f %.1f vthumb %.2f %.2f x %.1f hthumb %.2f %.2f y %.1f\n",
                  static_cast<double>(g.scrollY), static_cast<double>(g.trackHeight), static_cast<double>(g.gridX0), static_cast<double>(g.gridY0),
                  static_cast<double>(g.gridY1), static_cast<double>(g.vThumb0), static_cast<double>(g.vThumb1), static_cast<double>(g.vBarX),
                  static_cast<double>(g.hThumb0), static_cast<double>(g.hThumb1), static_cast<double>(g.hBarY));  // K-24
      std::printf("  head settings %u renaming %d\n", static_cast<unsigned>(app.settingsChannel), g.renaming);  // header double-clicks
      std::printf("  timesel %lld %lld tracks %zu\n", static_cast<long long>(app.playlist.selStart), static_cast<long long>(app.playlist.selEnd),
                  app.playlist.selTracks.size());  // hunt-clips2-1119: the time selection
      {  // GitHub #46: the header column, a header drag's drop point and the selected headers
        std::string sel;
        for (int k : app.playlist.trackSel) sel += (sel.empty() ? "" : ",") + std::to_string(k);
        std::printf("  headcol %.1f %.1f dragbefore %d tracksel %s\n", static_cast<double>(g.headX0), static_cast<double>(g.headX1), g.dragBefore,
                    sel.empty() ? "-" : sel.c_str());
      }
      std::printf("  patmenu clone %.1f %.1f\n", static_cast<double>(g.cloneX), static_cast<double>(g.cloneY));  // a pattern menu's Clone
      std::printf("  loopbadge %d x %.1f y %.1f\n", g.loopBadge ? 1 : 0, static_cast<double>(g.loopBadgeX), static_cast<double>(g.loopBadgeY));  // K-140
      for (size_t i = 0; i < g.trackTop.size(); ++i) {
        const Song& s = app.doc.song();
        const PlaylistTrack* t = i < s.tracks.size() ? &s.tracks[i] : nullptr;  // J-208: the mode, the linked channel, the name
        int fx = 0;
        if (const MixerTrack* mt = trackmodes::linkedMixer(s, static_cast<int>(i)))
          for (const auto& sl : mt->slots) fx += sl.plugin.empty() ? 0 : 1;
        const Channel* lc = trackmodes::linkedChannel(s, static_cast<int>(i));
        std::printf("  track %zu top %.1f h %.1f mode %d channel %u type %s fx %d name \"%s\"\n", i, static_cast<double>(g.trackTop[i]),
                    static_cast<double>(g.trackH[i]), t ? static_cast<int>(t->mode) : 0, t ? static_cast<unsigned>(t->channel) : 0u,
                    lc ? lc->plugin.type.c_str() : "-", fx, t ? t->name.c_str() : "");
      }
      {  // K-12: the track "+" (button and its neighbours on the hovered header), its menu rows, the piano roll
        const trackplusui::DevGeom& tp = trackplusui::devGeom();
        std::printf("  tplus on %d track %d box %.1f %.1f %.1f %.1f name %.1f %.1f %.1f %.1f handle %.1f %.1f led %.1f %.1f ctl %.1f %.1f icon %.1f"
                    " menu %d piano %d pattern %u channel %u start %d patterns %zu channels %zu\n",
                    tp.on ? 1 : 0, tp.track, static_cast<double>(tp.x0), static_cast<double>(tp.y0), static_cast<double>(tp.x1),
                    static_cast<double>(tp.y1), static_cast<double>(tp.nameX0), static_cast<double>(tp.nameX1), static_cast<double>(tp.nameY0),
                    static_cast<double>(tp.nameY1), static_cast<double>(tp.handleX0), static_cast<double>(tp.handleX1), static_cast<double>(tp.ledX0),
                    static_cast<double>(tp.ledX1), static_cast<double>(tp.ctlX0), static_cast<double>(tp.ctlX1), static_cast<double>(tp.iconX1),
                    tp.menu, app.showPiano ? 1 : 0, static_cast<unsigned>(app.curPattern), static_cast<unsigned>(app.selChannel),
                    app.settings.getBool("ui.trackPlusPattern") ? 1 : 0, app.doc.song().patterns.size(), app.doc.song().channels.size());
        for (const auto& r : tp.rows) std::printf("  tprow %s x %.1f y %.1f\n", r.key.c_str(), static_cast<double>(r.x), static_cast<double>(r.y));
      }
      for (const auto& r : g.rows)
        std::printf("  row %u x %.1f y %.1f\n", r.id, static_cast<double>(r.x), static_cast<double>(r.y));
      for (const auto& c : g.clips)  // J-142: clip, title strip, menu arrow and name box spans (0 0 when not drawn)
        std::printf("  clip %u x %.1f %.1f y %.1f %.1f head %.1f menu %.1f %.1f name %.1f %.1f\n", c.id, static_cast<double>(c.g.x0),
                    static_cast<double>(c.g.x1), static_cast<double>(c.g.y0), static_cast<double>(c.g.y1), static_cast<double>(c.g.headH),
                    static_cast<double>(c.g.hasMenu ? c.g.menuX0 : 0), static_cast<double>(c.g.hasMenu ? c.g.menuX1 : 0),
                    static_cast<double>(c.g.hasName ? c.g.nameX0 : 0), static_cast<double>(c.g.hasName ? c.g.nameX1 : 0));
      for (const auto& c : g.curves)  // J-173: pattern automation curves on pattern clips
        std::printf("  pcurve %u %u %u x %.1f y %.1f\n", c.clip, c.owner, c.index, static_cast<double>(c.x), static_cast<double>(c.y));
      for (const auto& d : g.divots)  // K-388: Smooth's loop divots
        std::printf("  divot %u at %lld x %.3f cx %.3f top %d\n", d.clip, d.at, static_cast<double>(d.x), static_cast<double>(d.cx), d.top ? 1 : 0);
      std::printf("  find %.1f %.1f clear %.1f text \"%s\" else %.1f %.1f / %.1f %.1f / %.1f %.1f sel %zu\n", static_cast<double>(g.findX), static_cast<double>(g.findY),
                  static_cast<double>(g.findClearX), app.playlist.pickerFind, static_cast<double>(g.elseX[0]), static_cast<double>(g.elseY[0]),
                  static_cast<double>(g.elseX[1]), static_cast<double>(g.elseY[1]), static_cast<double>(g.elseX[2]), static_cast<double>(g.elseY[2]),
                  app.playlist.pickerSel.size());  // K-645
      for (int k = 0; k < 7; ++k)  // K-647
        std::printf("  corner %d %.1f %.1f %s\n", k, static_cast<double>(g.cornerX[k]), static_cast<double>(g.cornerY[k]), g.cornerOn[k] ? "on" : "off");
      std::fflush(stdout);
    }
    }  // (end of the last part)
  }
}

}  // namespace

#if defined(__GLIBC__)
// K-9, GRIDLINE_DEV_BACKTRACE (the yabridge test): an uncaught exception, or SIGUSR2 for a process
// that hangs, prints where the thread is. Development only; the process reports itself.
static void devBacktrace(const char* why) {
  char name[32] = "";
  pthread_getname_np(pthread_self(), name, sizeof name);
  std::fprintf(stderr, "backtrace (%s) in thread %s\n", why, name);
  void* frames[64];
  backtrace_symbols_fd(frames, backtrace(frames, 64), 2);
  std::fprintf(stderr, "backtrace end\n");
}
static void devInstallBacktrace() {
  if (!std::getenv("GRIDLINE_DEV_BACKTRACE")) return;
  std::set_terminate([] {
    devBacktrace("uncaught exception");
    std::abort();
  });
  std::signal(SIGUSR2, [](int) { devBacktrace("asked"); });
}
#else
static void devInstallBacktrace() {}
#endif

// GitHub issue #50: the size, place and state the main window was left at (layout.ini [Main] of
// the layout preset this run reads), fitted to the displays there are now; a file without them:
// the default size, centred. `forcedSize` (--size): that size, centred on the display. Read before
// the main window exists on X11 and Wayland (it is created at this size, issue #33) and again when
// the splash becomes the main window elsewhere.
static place::MainWindowPlan planMainWindowNow(const Settings& settings, const std::string& devLayoutPreset, std::pair<int, int> forcedSize,
                                               int display, place::SavedMain& savedMain) {
  savedMain = place::SavedMain{};
  if (forcedSize.first <= 0) {
    const layout::Preset p = devLayoutPreset.empty() ? layout::current(settings) : layout::fromId(devLayoutPreset);
    std::ifstream in(fs::u8path(Settings::defaultPath()).parent_path() / layout::iniFileName(p), std::ios::binary);
    if (in) {
      std::stringstream ss;
      ss << in.rdbuf();
      place::readSavedMainSection(ss.str(), savedMain);
    }
  }
  std::vector<place::Rect> work;
  for (int n = 0, count = SDL_GetNumVideoDisplays(); n < count; ++n) {
    SDL_Rect u{};
    if (SDL_GetDisplayUsableBounds(n, &u) != 0 || u.w <= 0 || u.h <= 0)
      if (SDL_GetDisplayBounds(n, &u) != 0 || u.w <= 0 || u.h <= 0) continue;
    work.push_back(place::Rect{static_cast<float>(u.x), static_cast<float>(u.y), static_cast<float>(u.w), static_cast<float>(u.h)});
  }
  const int current = display >= 0 && display < static_cast<int>(work.size()) ? display : 0;
  if (!work.empty()) {
    const place::Rect& u = work[static_cast<size_t>(current)];
    gPlannedIn = SDL_Rect{static_cast<int>(u.x), static_cast<int>(u.y), static_cast<int>(u.w), static_cast<int>(u.h)};
  }
  place::MainWindowPlan plan = place::planMainWindow(savedMain, work, current, winrole::kMainMinW, winrole::kMainMinH);
  if (work.empty()) plan.x = plan.y = static_cast<int>(SDL_WINDOWPOS_CENTERED);  // no display information: centred by the system
  if (forcedSize.first > 0) {
    plan.w = forcedSize.first;
    plan.h = forcedSize.second;
    plan.maximize = false;
    if (!work.empty()) {  // centred on the display, as before
      const place::Rect& m = work[static_cast<size_t>(current)];
      plan.x = static_cast<int>(m.x) + (static_cast<int>(m.w) - plan.w) / 2;
      plan.y = static_cast<int>(m.y) + (static_cast<int>(m.h) - plan.h) / 2;
    }
  }
  return plan;
}

// GitHub issue #52 (KeyFocus.h): a key or typed text that names no window goes to the main window;
// said once in the log, so a report shows the system never told SDL which window had the focus.
static void adoptUnfocusedKeys(SDL_Event& ev, SDL_Window* window) {
  static bool said = false;
  if (!keyfocus::adopt(ev, SDL_GetWindowID(window)) || said) return;
  said = true;
  logging::info("app", "keyboard: keys arrive while no window has the keyboard focus; they go to the main window");
  std::fprintf(stderr, "[keyboard] keys arrive while no window has the keyboard focus; they go to the main window\n");
}

// K-133: a lost OpenGL context while one window draws alone (the splash, the crash pop-up): what the
// main window's recovery does (K-47), without what exists only later (plugin windows, the detached
// windows' contexts). False: no new context could be had (ImGui then has no renderer).
static bool rebuildLoneContext(SDL_Window* window, SDL_GLContext& gl, const char* where, const char* why) {
  crash::crumb("graphics reset", why);
  logging::warning("graphics", std::string("The OpenGL context was lost (") + where + "): " + why);
  const int interval = SDL_GL_GetSwapInterval();
  glrecovery::waitForResetToEnd(10000);
  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplSDL2_Shutdown();
  SDL_GL_MakeCurrent(window, nullptr);
  SDL_GL_DeleteContext(gl);
  gl = glrecovery::recreateContext(window, 10000);
  if (!gl) {
    std::fprintf(stderr, "[graphics] no new context (%s)\n", where);
    return false;
  }
  SDL_GL_MakeCurrent(window, gl);
  SDL_GL_SetSwapInterval(interval);
  glrecovery::attach();
  crash::setGpu(reinterpret_cast<const char*>(glGetString(GL_VENDOR)), reinterpret_cast<const char*>(glGetString(GL_RENDERER)),
                reinterpret_cast<const char*>(glGetString(GL_VERSION)));
  ImGui_ImplSDL2_InitForOpenGL(window, gl);
  ImGui_ImplOpenGL3_Init(glrecovery::glsl());
  if (std::getenv("GRIDLINE_DEV_NO_VTX_OFFSET")) ImGui::GetIO().BackendFlags &= ~ImGuiBackendFlags_RendererHasVtxOffset;
  glepoch::next();
  glrecovery::restoreTextures();
  std::fprintf(stderr, "[graphics] context rebuilt (%s)\n", where);
  return true;
}

// K-133 dev checks: GRIDLINE_DEV_GL_LOSS_EARLY=splash|dialog loses the context once, on the third
// frame of the splash or of the crash pop-up; all that follows is the real path.
static void devEarlyLoss(const char* where, int frame) {
  static bool done = false;
  const char* e = std::getenv("GRIDLINE_DEV_GL_LOSS_EARLY");
  if (done || !e || std::strcmp(e, where) != 0 || frame != 2) return;
  done = true;
  glrecovery::simulateLoss();
}

// J-91: what the system's interface scale is read from (core/UiScale.h): the desktop's own scale
// setting, never the panel's physical pixel density. K-471: also asked before the splash's first frame
// (`noteMenuWindow` false then: the Linux global menu learns its window once the main window is up).
static uiscale::Inputs scaleInputs(SDL_Window* window, bool noteMenuWindow) {
  uiscale::Inputs si;
#if defined(__APPLE__)
  si.desktop = uiscale::Desktop::MacOS;
  (void)noteMenuWindow;
#elif defined(_WIN32)
  si.desktop = uiscale::Desktop::Windows;
  SDL_GetDisplayDPI(SDL_GetWindowDisplayIndex(window), &si.displayDpi, nullptr, nullptr);
  (void)noteMenuWindow;
#else
  const char* driver = SDL_GetCurrentVideoDriver();
  si.desktop = driver && std::strcmp(driver, "wayland") == 0 ? uiscale::Desktop::Wayland
               : driver && std::strcmp(driver, "x11") == 0  ? uiscale::Desktop::X11
                                                              : uiscale::Desktop::Other;
  si.gdkScale = std::getenv("GDK_SCALE");
  si.gdkDpiScale = std::getenv("GDK_DPI_SCALE");
  si.qtScaleFactor = std::getenv("QT_SCALE_FACTOR");
#if defined(SDL_VIDEO_DRIVER_X11)
  SDL_SysWMinfo wm;
  SDL_VERSION(&wm.version);
  if (SDL_GetWindowWMInfo(window, &wm) && wm.subsystem == SDL_SYSWM_X11) {
    if (noteMenuWindow) sysmenu::setWindow(static_cast<unsigned long>(wm.info.x11.window));  // K-112: the Linux global menu's window
    host::native::Window xw;
    xw.display = static_cast<void*>(wm.info.x11.display);
    xw.handle = reinterpret_cast<void*>(static_cast<uintptr_t>(wm.info.x11.window));
    const std::string res = host::native::xResources(xw);
    si.xftDpi = uiscale::parseXftDpi(res.c_str());
  }
#else
  (void)noteMenuWindow;
#endif
#endif
  int dh = 0, wh = 0;
  SDL_GL_GetDrawableSize(window, &si.drawableW, &dh);
  SDL_GetWindowSize(window, &si.windowW, &wh);
  return si;
}

// K-475: the pace of a window with a loop of its own, where nothing moves by itself: at most 60 frames a second while somebody
// uses it, else it sleeps until an event and looks once every `idle` ms. The buffer swap does not always wait for the display (a
// software renderer, a window the desktop hides), and such a loop then drew without a pause and took a core or two.
struct LonePace {
  Uint32 start = SDL_GetTicks(), last = start;
  void input() { last = SDL_GetTicks(); }
  void wait(Uint32 idle) {  // before the frame's events are read
    const Uint32 now = SDL_GetTicks(), spent = now - start, turn = now - last < 500 ? 16 : idle;
    if (spent < turn) SDL_WaitEventTimeout(nullptr, static_cast<int>(turn - spent));
    start = SDL_GetTicks();
  }
};

// K-39: the pop-up as a small process of its own, right after a crash or during a freeze (see
// core/Crash.h). Only SDL, OpenGL, ImGui and the theme: nothing that may be what failed.
static int runCrashDialog(SDL_Window* window, SDL_GLContext gl, const std::string& report, const std::string& session, const std::string& shot,
                          int shotFrames, float forcedScale, ImFont* fBold, ImFont* fMono, const std::string& assets) {
  Settings st;
  st.load(Settings::defaultPath());
  theme::applyFromSettings(st);
  if (!assets.empty()) {
    const std::string dir = (fs::path(assets) / "i18n").string();
    i18n::setLanguage(i18n::startupLanguage(st.getString("general.language"), dir), dir);
  }
  const std::string configDir = fs::u8path(Settings::defaultPath()).parent_path().u8string();
  const float uiScale = forcedScale > 0 ? forcedScale : uiscale::effectiveScale(st.getNumber("ui.scale"), false, 1.0f, 0, 0);
  int w = 0, h = 0;
  crashui::dialogSize(w, h);
  w = static_cast<int>(static_cast<float>(w) * uiScale);
  h = static_cast<int>(static_cast<float>(h) * uiScale);
  OffscreenTarget offscreen;
  const bool useOffscreen = !shot.empty() && offscreen.create(w, h);
  if (shot.empty()) {
    SDL_SetWindowBordered(window, SDL_TRUE);
    SDL_SetWindowResizable(window, SDL_TRUE);
    SDL_SetWindowMinimumSize(window, 480, 400);
    SDL_SetWindowSize(window, w, h);
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_SetWindowTitle(window, "Gridline");
    SDL_ShowWindow(window);
    SDL_RaiseWindow(window);
  }
  crashui::DialogState* state = crashui::dialogOpen(configDir, report, session);
  crashui::DialogFonts fonts{fBold, fMono};
  ImGuiIO& io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;  // K-475: Tab, Space and Enter (Esc: dialogFrame)
  LonePace pace;
  for (int frameNo = 0;; ++frameNo) {
    if (shot.empty() && frameNo > 2) pace.wait(250);
    SDL_Event e;
    bool closing = false;
    while (SDL_PollEvent(&e)) {
      pace.input();
      ImGui_ImplSDL2_ProcessEvent(&e);
      if (e.type == SDL_QUIT || (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_CLOSE)) closing = true;
    }
    int winW = w, winH = h, fbW = w, fbH = h;
    if (!useOffscreen) {
      SDL_GetWindowSize(window, &winW, &winH);
      SDL_GL_GetDrawableSize(window, &fbW, &fbH);
    }
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    io.DisplaySize = ImVec2(static_cast<float>(winW) / uiScale, static_cast<float>(winH) / uiScale);
    io.DisplayFramebufferScale = ImVec2(static_cast<float>(fbW) / io.DisplaySize.x, static_cast<float>(fbH) / io.DisplaySize.y);
    ImGuiContext& g = *ImGui::GetCurrentContext();
    for (ImGuiInputEvent& ev : g.InputEventsQueue)
      if (ev.Type == ImGuiInputEventType_MousePos && ev.MousePos.PosX > -FLT_MAX * 0.5f && ev.EventId > 0) {
        ev.MousePos.PosX /= uiScale;
        ev.MousePos.PosY /= uiScale;
        ev.EventId = 0;  // done once
      }
    ImGui::NewFrame();
    const bool more = crashui::dialogFrame(state, fonts);
    ImGui::Render();
    ImGui::UpdatePlatformWindows();
    if (useOffscreen) offscreen.use(true);
    glViewport(0, 0, fbW, fbH);
    const ImU32 bg = theme::pal().surface900;
    glClearColor(static_cast<float>(bg & 255) / 255.0f, static_cast<float>((bg >> 8) & 255) / 255.0f, static_cast<float>((bg >> 16) & 255) / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    if (!shot.empty() && frameNo >= shotFrames) {
      writePpm(shot.c_str(), fbW, fbH);
      closing = true;
    }
    if (useOffscreen) offscreen.use(false);
    devEarlyLoss("dialog", frameNo);
    const char* lost = glrecovery::poll();  // K-133: as the main window does (K-47)
    if (!lost) SDL_GL_SwapWindow(window);
    if (lost && !closing) {
      if (!rebuildLoneContext(window, gl, "crash pop-up", lost)) {
        // Nothing can be drawn any more. The report stays unread, so the next start shows it and
        // offers its recovery copy; a box from the system says so now.
        crashui::dialogClose(state);
        std::fprintf(stderr, "Gridline's crash pop-up lost its graphics driver; the report is shown at the next start.\n");
        if (shot.empty())
          SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Gridline",
                                   i18n::tr("Gridline stopped unexpectedly, and the graphics driver restarted while its report was shown. "
                                            "The report and any recovered work are shown the next time Gridline starts."),
                                   nullptr);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 3;
      }
      if (useOffscreen) offscreen.create(w, h);
      continue;  // the frame again, on the new context
    }
    if (!more || closing) break;
  }
  crashui::dialogClose(state);
  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplSDL2_Shutdown();
  ImGui::DestroyContext();
  SDL_GL_DeleteContext(gl);
#ifdef __linux__
  linuxgestures::uninstallNative();  // K-410 Part 2
#endif
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}

// K-121: one Gridline per user on Linux, the BSDs and Windows (core/SingleInstance.h). A launch
// with only files (the file manager, Open with) or with nothing (the menu, a launcher icon) hands
// them to the Gridline that is running and exits; that one opens them as macOS does (the
// unsaved-changes prompt first) and comes to the front. Without files the running one only
// comes forward: each Gridline has the sound card, the MIDI ports and the window layout to
// itself, so a second one would compete for them. GRIDLINE_SINGLE_INSTANCE=0 starts every launch
// on its own. Runs with options (tests, tools, --hidden) never meet the user's Gridline; the tests
// use their own endpoint (GRIDLINE_TEST_INSTANCE_ENDPOINT; K-153: visible runs too, for the Wayland
// window checks).
namespace {
struct InstancePlan {
  std::string endpoint;            // "" = this launch runs on its own
  std::vector<std::string> files;  // absolute paths to hand over
  bool claimOnly = false;          // a restart after a crash: takes the endpoint if free, never hands over
};

InstancePlan planInstance(int argc, char** argv, bool hiddenRun) {
  InstancePlan p;
  if (const char* o = std::getenv("GRIDLINE_SINGLE_INSTANCE"); o && std::string(o) == "0") return p;
  const char* test = std::getenv("GRIDLINE_TEST_INSTANCE_ENDPOINT");
  const bool testRun = test && *test;
  if (hiddenRun && !testRun) return p;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a.rfind("-psn_", 0) == 0) continue;  // (macOS process serial)
    if (a == "--crash-recover") {
      ++i;
      p.claimOnly = true;
      continue;
    }
    if (!a.empty() && a[0] == '-') {
      if (!testRun) return InstancePlan{};  // a run with options
      for (const char* v : {"--dev-input", "--dev-input-live", "--size", "--ui-scale", "--frames", "--screenshot"})
        if (a == v) ++i;
      continue;
    }
    std::error_code ec;
    const fs::path abs = a.find("://") != std::string::npos ? fs::u8path(a) : fs::absolute(fs::u8path(a), ec);
    p.files.push_back(ec ? a : abs.u8string());
  }
  p.endpoint = testRun ? gl::single::testEndpoint(test)
                       : gl::single::defaultEndpoint(fs::u8path(Settings::defaultPath()).parent_path().u8string());
  return p;
}

#if !defined(__APPLE__)
// Quiet windows on Linux and Windows (host/ui/QuietWindows.h): a window, once shown, is fully
// transparent (it was shown without being activated). macOS: QuietWindowsMac.mm does it in AppKit.
int quietShown(void*, SDL_Event* e) {
  if (e->type == SDL_WINDOWEVENT && e->window.event == SDL_WINDOWEVENT_SHOWN)
    if (SDL_Window* w = SDL_GetWindowFromID(e->window.windowID)) {
      SDL_SetWindowOpacity(w, 0.0f);
      quiet::noteQuieted();
    }
  return 1;
}
#endif
}  // namespace

int main(int argc, char** argv) {
  gl::threads::setName("gl-main");  // K-142: the interface thread
  perfreport::configure(argc, argv);  // K-471: --startup-report / --mem-report (off: nothing measured)
  devInstallBacktrace();
#if !defined(_WIN32)
  // Output into a pipe whose reader has gone (gridline-app | less, then q; a launcher that
  // stopped reading) must not kill Gridline with SIGPIPE: the write just fails. A handler, not
  // SIG_IGN, so programs Gridline starts get the usual SIGPIPE back.
  {
    struct sigaction sa {};
    sa.sa_handler = [](int) {};
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGPIPE, &sa, nullptr);
  }
#endif
#if defined(_WIN32)
  // A GUI program has no console: --version / --help / errors go to the one it was started from.
  if (AttachConsole(ATTACH_PARENT_PROCESS)) {
    std::FILE* f = nullptr;
    if (_fileno(stdout) < 0) freopen_s(&f, "CONOUT$", "w", stdout);
    if (_fileno(stderr) < 0) freopen_s(&f, "CONOUT$", "w", stderr);
  }
  SDL_SetMainReady();  // SDL_MAIN_HANDLED: this is the real entry (WinMain below)
#endif
  // Child processes (see host/PluginScan.h): plugin scanner and plugin
  // sandbox; no window, no audio.
  if (int rc = host::childMain(argc, argv); rc >= 0) return rc;
  // K-267 / K-268: the interface thread hosts plugins: OLE before anything else can enter another
  // kind of COM apartment on it, and before the first plugin loads (as in every VST3 host on Windows).
  platform::initPluginThread();
  if (argc >= 2 && std::string(argv[1]) == "--version") {
    std::printf("Gridline " GRIDLINE_VERSION "\n");
    return 0;
  }
  // K-478 L6: the library's index run on its own for the user's read-only check (tools/k478/user_check.sh);
  // no window, no audio, writes only into its --out folder.
  if (argc >= 2 && std::string(argv[1]) == "--headless-index") return libcheck::headlessIndexMain(argc, argv);
  if (argc >= 2 && std::string(argv[1]) == "--check-updates")  // J-89: result on stdout, no window
    return http::checkCommand(argc >= 3 && std::string(argv[2]) == "--beta");
  // K-39: the separate process that outlives a crash; no window, no audio.
  if (argc >= 2 && std::string(argv[1]) == "--crash-sentinel") return crash::sentinelMain(argc, argv);
  std::string crashDialogReport, crashDialogSession, crashDialogShot;
  int crashDialogFrames = 6;
  float crashDialogScale = 0.0f;
  if (argc >= 3 && std::string(argv[1]) == "--crash-dialog") {
    crashDialogReport = argv[2];
    for (int i = 3; i + 1 < argc; ++i) {
      const std::string a = argv[i];
      if (a == "--crash-session") crashDialogSession = argv[++i];
      else if (a == "--screenshot") crashDialogShot = argv[++i];
      else if (a == "--frames") crashDialogFrames = std::atoi(argv[++i]);
      else if (a == "--ui-scale") crashDialogScale = static_cast<float>(std::atof(argv[++i]));
    }
  }
  bool hiddenRun = false;
  for (int i = 1; i < argc; ++i) hiddenRun = hiddenRun || std::string(argv[i]) == "--hidden";
  // K-471: what the splash needs of the interface scale before the arguments are read in full: --ui-scale,
  // and whether this is a picture or profile run (those lay out at system scale 1, as the main window does).
  float splashDevScale = 0.0f;
  bool splashFixedSystem = false;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--ui-scale" && i + 1 < argc) splashDevScale = static_cast<float>(std::atof(argv[i + 1]));
    if (a == "--screenshot" || a == "--profile-frames") splashFixedSystem = true;
  }
  gJackHiddenRun = hiddenRun;  // K-357: hidden runs never touch a real JACK server
  // Automated --hidden runs are silent: they use SDL's dummy audio driver, so tests and tools never
  // play through the speakers. A run that sets SDL_AUDIODRIVER itself, or GRIDLINE_HIDDEN_AUDIO=1,
  // keeps the real device.
  if (hiddenRun && !std::getenv("SDL_AUDIODRIVER") && !std::getenv("GRIDLINE_HIDDEN_AUDIO")) {
#ifdef _WIN32
    _putenv_s("SDL_AUDIODRIVER", "dummy");
#else
    setenv("SDL_AUDIODRIVER", "dummy", 1);
#endif
  }
  // Quiet windows (host/ui/QuietWindows.h): a --hidden run, and every run under ctest, never shows a
  // window on the user's screen or takes the keyboard from the app the user is in; its windows are
  // still made, shown and drawn. GRIDLINE_QUIET_WINDOWS=0 shows them.
  if (hiddenRun) quiet::enableForHiddenRun();
  quiet::install();
  // Forced failures for the crash tests: a --hidden run with the variable set, and nothing else.
  std::string crashForce;
  int crashForceFrame = 5;
  long long crashForceSpill = 0;  // K-472 V7: <kind>@spill:<n>
  if (const char* f = std::getenv("GRIDLINE_CRASH_TEST_FORCE"); f && *f && hiddenRun) {
    crashForce = f;
    if (const size_t c = crashForce.rfind('@'); c != std::string::npos) {
      if (crashForce.compare(c + 1, 6, "spill:") == 0)  // K-472 V7: after the n-th whole recording spill
        crashForceSpill = std::atoi(crashForce.c_str() + c + 7);
      else
        crashForceFrame = std::atoi(crashForce.c_str() + c + 1);
      crashForce.resize(c);
    }
    if (crashForce.rfind("kill-at:", 0) == 0) {  // K-495: killed outright when an export reaches that stage
      gl::crash::killAtStageForTest(gl::crash::stageFromWord(crashForce.substr(8)));
      crashForce.clear();
    }
  }
  // K-121: hand the files to the Gridline that is running, or become the one later launches find.
  gl::single::Server instance;
  if (const InstancePlan plan = crashDialogReport.empty() ? planInstance(argc, argv, hiddenRun) : InstancePlan{}; !plan.endpoint.empty()) {
    for (int attempt = 0; attempt < 2; ++attempt) {
      std::string err;
      const gl::single::Server::Claim c = instance.claim(plan.endpoint, &err);
      if (c == gl::single::Server::Claim::Taken) {
        if (hiddenRun) std::printf("single instance: listening\n");
        break;
      }
      if (c == gl::single::Server::Claim::Failed) {
        std::fprintf(stderr, "[instance] %s: this Gridline runs on its own\n", err.c_str());
        break;
      }
      if (plan.claimOnly) break;
      const gl::single::Handover h = gl::single::handOver(plan.endpoint, plan.files, &err);
      if (h == gl::single::Handover::Sent) {
        if (hiddenRun) std::printf("single instance: handed over %zu file(s)\n", plan.files.size());
        std::fflush(stdout);
        return 0;
      }
      if (h == gl::single::Handover::Failed) {
        std::fprintf(stderr, "[instance] the running Gridline did not answer (%s): starting another one\n", err.c_str());
        break;
      }
      // NoServer: it has just quit; this launch takes its place
    }
    std::fflush(stdout);
    instance.start([] { uiwake::poke(); });  // (the interface thread takes the requests; K-142: woken for them, also when nothing is drawn)
  }
  if (crashDialogReport.empty() && !std::getenv("GRIDLINE_NO_CRASH_HANDLER")) {
    crash::Config cc;
    cc.configDir = fs::u8path(Settings::defaultPath()).parent_path().u8string();
    cc.sentinel = !hiddenRun || std::getenv("GRIDLINE_CRASH_TEST_SENTINEL");
    cc.devBacktrace = std::getenv("GRIDLINE_DEV_BACKTRACE") != nullptr;
    if (const char* t = std::getenv("GRIDLINE_CRASH_TEST_FREEZE_SECONDS"); t && hiddenRun) cc.frozenAfterSeconds = std::atoi(t);
    crash::install(cc);
  }
  SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
  audionames::applyAppName();  // K-357: streams show as Gridline (read when the audio subsystem starts)
  gl::opendocs::setCommandLine(argc, argv);  // K-119: (AppKit repeats them as an open request)
  appicon::prepareIdentity();  // K-14: X11 WM_CLASS / Wayland app_id = the desktop entry id
  // K-432 (GL-8006CE18): on Linux/BSD, call XInitThreads() and install a permanent non-fatal
  // XSetErrorHandler before videodriver::prepare() (xServerAnswers -> XOpenDisplay) or SDL_Init().
  // On Wayland, SDL2 never initializes X11, leaving _XDefaultError active for XWayland plugins.
  host::native::installX11SafetyHandlers();
  double splashUserScale = 1.0;  // K-471: the splash draws at the interface scale too (below)
  bool splashFollowSystem = true;
  {  // X11 where an X server answers: what plugin interfaces can open on (K-153: unless the setting says Wayland)
    Settings early;
    early.load(Settings::defaultPath());
    videodriver::prepare(early.getString("ui.windowSystem"));
    splashUserScale = early.getNumber("ui.scale");
    splashFollowSystem = early.getBool("ui.scaleAuto");
  }
  audiodriver::prepare();  // K-430: prefer native PipeWire on Linux when compiled in and running
  host::native::keepThreadDpiAwareness();  // K-516: (Windows) the interface thread's DPI awareness, kept from here on
  bool sdlStarted = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER) == 0;
  if (!sdlStarted && audiodriver::dropRequest()) sdlStarted = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER) == 0;
  if (!sdlStarted && videodriver::dropRequest()) sdlStarted = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER) == 0;
  host::native::installX11SafetyHandlers();  // re-ensure after SDL_Init (never clobbers SDL's own handler)
  perfreport::mark("sdl_ready");
#if defined(__APPLE__)
  if (sdlStarted) textevents::install(host::native::keyboardElsewhere);  // K-552: a plugin's keys make no text of Gridline's
#else
  if (sdlStarted && quiet::on()) SDL_AddEventWatch(quietShown, nullptr);  // quiet windows: each window shown fully transparent
#endif
  videodriver::finish();
  audiodriver::finish();
  if (const std::string sys = chromeos::describe(chromeos::current()); !sys.empty()) std::fprintf(stderr, "[system] %s\n", sys.c_str());  // K-75
  if (!sdlStarted) {
    std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
    crash::markCleanExit();  // said so; the pop-up has nothing to add
    return 1;
  }
  for (int i = 1; i + 1 < argc; ++i)  // K-119 dev check: the open request macOS sends when a file is double-clicked
    if (std::string(argv[i]) == "--dev-os-open") gl::opendocs::post({argv[i + 1]});
#if defined(__APPLE__)
  const char* glsl = "#version 150";
#else
  const char* glsl = "#version 130";
#endif
  const auto setGlAttributes = [] {
#if defined(__APPLE__)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
  };
  setGlAttributes();
  // Start as a compact borderless splash (macOS, Windows); becomes the main window once loaded.
  // J-78: --hidden (automated off-screen runs with --size / --screenshot): the
  // window is never shown on the user's desktop.
  bool startHidden = false;
  for (int i = 1; i < argc; ++i) startHidden = startHidden || std::string(argv[i]) == "--hidden";
  // GitHub #93: hidden and scripted runs (tests) hide, hold and move no real pointer: the endless drag
  // talks to a stand-in system there (its requests show in the dev report "endless").
  endlessdrag::installSdlPlatform();
  endlessdrag::setSimulated(std::any_of(argv + 1, argv + argc, [](const char* v) {
    const std::string a = v;
    return a == "--hidden" || a == "--dev-input" || a == "--dev-input-live" || a == "--screenshot" || a == "--profile-frames";
  }));
  // J-216: a run started with any "--" option (tests, screenshots, audits, the dev layout options)
  // never writes the saved window layout; only a plain start (no options, or a project to open) does.
  bool devOptions = false;
  // (K-39: a restart that recovers a project is an ordinary start.)
  for (int i = 1; i < argc; ++i) {
    if (std::string(argv[i]) == "--crash-recover") {
      ++i;
      continue;
    }
    if (std::string(argv[i]) == "--safe-mode") continue;  // K-473: an ordinary start too
    devOptions = devOptions || std::string(argv[i]).rfind("--", 0) == 0;
  }
  // GitHub issue #33 / #52: on X11 and Wayland the program starts in the main window itself, at its
  // planned size, with the loading screen drawn inside it (MainWindowRole.h); elsewhere in the splash.
  const auto createSplashWindow = [&]() -> SDL_Window* {
    // K-475 A7c: a build with the screen-reader bridge creates the splash hidden and shows it once the bridge has
    // subclassed it (winrole::showCreated below); every other build exactly as before
    if (!winrole::loadsInMainWindow()) return winrole::createSplash(startHidden || screenreader::kSplashWaitsForBridge);
    std::pair<int, int> size{0, 0};
    std::string layoutArg;
    for (int i = 1; i + 1 < argc; ++i) {
      const std::string a = argv[i];
      if (a == "--size") {
        int w = 0, h = 0;
        if (std::sscanf(argv[i + 1], "%dx%d", &w, &h) == 2 && w > 0 && h > 0) size = {w, h};
      } else if (a == "--layout") {
        layoutArg = argv[i + 1];
      }
    }
    Settings s;
    s.load(Settings::defaultPath());
    place::SavedMain saved;
    const place::MainWindowPlan plan = planMainWindowNow(s, layoutArg, size, 0, saved);
    return winrole::createMain(startHidden, {plan.w, plan.h, plan.x, plan.y, plan.maximize && !startHidden});
  };
  SDL_Window* window = createSplashWindow();
  // An X server that answers but cannot give an OpenGL window: SDL's own choice gets a try.
  if (!window && videodriver::dropRequest()) {
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) == 0) {
      setGlAttributes();
      window = createSplashWindow();
    }
    videodriver::finish();
  }
  if (!window) {
    std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
    crash::markCleanExit();
    return 1;
  }
  // K-475 A7: screen readers listen from here (AccessKit; nothing without the bridge). With the bridge, Windows and macOS
  // subclass the window, which must happen before it is first shown: the splash was created hidden and is shown now.
  screenreader::start(window, startHidden);
  if (screenreader::kSplashWaitsForBridge) winrole::showCreated(window, startHidden);
  // K-473 S5: safe mode (third-party plugins off): --safe-mode, or Shift held while Gridline starts.
  SDL_PumpEvents();
  if (std::any_of(argv + 1, argv + argc, [](const char* v) { return std::string(v) == "--safe-mode"; }) ||
      (!startHidden && host::safemode::shiftHeld(static_cast<uint16_t>(SDL_GetModState()))))
    host::safemode::set(true);
  SDL_GLContext gl = glrecovery::createContext(window);  // K-47: robust where the driver offers it
  if (!gl) {
    std::fprintf(stderr, "No OpenGL context (3.0 core, 3.0 compatibility or 2.1): %s\n", SDL_GetError());
    crash::markCleanExit();
    return 1;
  }
  SDL_GL_MakeCurrent(window, gl);
  // K-153: a hidden Wayland window is never shown, so the compositor never says "draw the next one":
  // with vsync every swap would wait for that (for ever with SDL 2.0's driver, a second with later ones).
  const char* videoNow = SDL_GetCurrentVideoDriver();
  SDL_GL_SetSwapInterval(startHidden && videoNow && std::strcmp(videoNow, "wayland") == 0 ? 0 : 1);
  glrecovery::attach();
  glsl = glrecovery::glsl();  // K-75: GLSL 1.20 on an OpenGL 2.x context
  perfreport::mark("window_gl_ready");
  {
    // The window system goes with the driver line of a crash report.
    const char* glVersion = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    const char* videoName = SDL_GetCurrentVideoDriver();
    const std::string versionLine = std::string(glVersion ? glVersion : "?") + " / " + (videoName ? videoName : "?");
    crash::setGpu(reinterpret_cast<const char*>(glGetString(GL_VENDOR)), reinterpret_cast<const char*>(glGetString(GL_RENDERER)), versionLine.c_str());
    cpureport::setRenderer(reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
    std::fprintf(stderr, "[graphics] OpenGL %s, shaders %s\n", versionLine.c_str(), glsl);  // K-75
  }

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ui::installGlyphHook();  // ImGui's own arrows, checks and crosses as SVG icons from the first frame
  araui::installSdlWindows();  // K-91: the ARA plug-ins' windows are SDL windows (the program only)
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;  // layout.ini is loaded once the main window is placed (below)
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  io.ConfigWindowsMoveFromTitleBarOnly = true;
  io.ConfigDragClickToInputText = true;
  io.ConfigDebugHighlightIdConflicts = false;  // K-459: switched on below for tests and development runs only

  // ---- fonts (needed to draw the splash) ----
  std::string assets = findAssets(argv[0]);
  if (assets.empty()) std::fprintf(stderr, "warning: assets folder not found; using the built-in font\n");
  appicon::apply(window);  // K-14: window / dock icon, built into the program (AppIcon.h)
  auto findCjkFallback = []() -> std::string {
    if (std::getenv("GRIDLINE_NO_CJK_FONT")) return {};  // K-545i test aid: a computer without a CJK font
    std::error_code ec;
    static const char* const kCandidates[] = {
#if defined(__APPLE__)
        "/System/Library/Fonts/\xE3\x83\x92\xE3\x83\xA9\xE3\x82\xAE\xE3\x83\x8E\xE8\xA7\x92\xE3\x82\xB4\xE3\x82\xB7\xE3\x83\x83\xE3\x82\xAF W3.ttc",  // Hiragino Kaku Gothic W3 (Japanese forms)
        "/System/Library/Fonts/Hiragino Sans GB.ttc",
        "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
        "/System/Library/Fonts/STHeiti Medium.ttc",
#elif defined(_WIN32)
        "C:\\Windows\\Fonts\\meiryo.ttc",
        "C:\\Windows\\Fonts\\YuGothR.ttc",
        "C:\\Windows\\Fonts\\msgothic.ttc",
#else
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/ipafont-gothic/ipag.ttf",
        "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
        "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",  // K-471 P6: WenQuanYi (Debian, Ubuntu: fonts-wqy-*)
        "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
        "/usr/share/fonts/wenquanyi/wqy-microhei/wqy-microhei.ttc",  // (Fedora, Arch)
        "/usr/share/fonts/wenquanyi/wqy-zenhei/wqy-zenhei.ttc",
#endif
    };
    for (const char* cand : kCandidates)
      if (fs::exists(cand, ec)) return cand;
    return {};
  };
  // K-88: CJK glyphs for the Japanese catalogue come from a system font merged into the text
  // fonts, shared by the three merges (the atlas does not own it; it lives as long as the program).
  // K-471 P6: the file is mapped, not read: the atlas looks glyphs up on demand, so only the parts a
  // CJK glyph look-up touches are ever read from disk (an English session: next to nothing of its
  // megabytes), while names in Chinese, Japanese or Korean still draw from the first frame. Where
  // mapping fails it is read whole, as before. GRIDLINE_NO_CJK_FALLBACK (tests) leaves it out.
  static const unsigned char* cjkFontPtr = nullptr;
  static size_t cjkFontSize = 0;
  static std::vector<unsigned char> cjkFontRead;
  if (const std::string cjkPath = std::getenv("GRIDLINE_NO_CJK_FALLBACK") ? std::string() : findCjkFallback(); !cjkPath.empty()) {
#if defined(_WIN32)
    HANDLE f = CreateFileW(fs::u8path(cjkPath).wstring().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    LARGE_INTEGER sz{};
    if (f != INVALID_HANDLE_VALUE && GetFileSizeEx(f, &sz) && sz.QuadPart > 0) {
      if (HANDLE m = CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr)) {
        if (void* v = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0)) cjkFontPtr = static_cast<const unsigned char*>(v), cjkFontSize = static_cast<size_t>(sz.QuadPart);
        CloseHandle(m);  // the view keeps the mapping
      }
    }
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
#else
    const int fd = ::open(cjkPath.c_str(), O_RDONLY);
    struct stat st{};
    if (fd >= 0 && ::fstat(fd, &st) == 0 && st.st_size > 0) {
      void* v = ::mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
      if (v != MAP_FAILED) cjkFontPtr = static_cast<const unsigned char*>(v), cjkFontSize = static_cast<size_t>(st.st_size);
    }
    if (fd >= 0) ::close(fd);  // the mapping stays
#endif
    if (!cjkFontPtr) {
      std::ifstream in(fs::u8path(cjkPath), std::ios::binary);
      cjkFontRead.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
      if (!cjkFontRead.empty()) cjkFontPtr = cjkFontRead.data(), cjkFontSize = cjkFontRead.size();
    }
  }
  static std::vector<unsigned char> signFont[2];  // K-560: the flat and sharp signs of the text, regular and bold (read once, kept for the atlas)
  for (int i = 0; i < 2 && held::score() && !assets.empty(); ++i)
    if (std::ifstream in(fs::path(assets) / "fonts" / (i ? "JetBrainsMono-Bold.ttf" : "JetBrainsMono-Regular.ttf"), std::ios::binary); in)
      signFont[i].assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  auto font = [&](const char* file, float size, bool mergeCjk = false) -> ImFont* {
    if (assets.empty()) return nullptr;
    std::string p = (fs::path(assets) / "fonts" / file).string();
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    ImFont* base = io.Fonts->AddFontFromFileTTF(p.c_str(), size, &cfg);
    if (base && std::strncmp(file, "Inter", 5) == 0) textsigns::add(*io.Fonts, signFont[std::strstr(file, "Bold") ? 1 : 0], size);  // (before the CJK font: its signs are as wide as a kanji)
    if (base && mergeCjk && cjkFontPtr) {
      ImFontConfig cjk;
      cjk.MergeMode = true;
      cjk.OversampleH = 1;
      cjk.OversampleV = 1;
      cjk.FontDataOwnedByAtlas = false;
      io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(cjkFontPtr), static_cast<int>(cjkFontSize), size, &cjk);  // (read only)
    }
    return base;
  };
  ImFont* fRegular = font("Inter-Regular.ttf", 14.0f, true);
  ImFont* fBold = font("Inter-SemiBold.ttf", 14.0f, true);
  ImFont* fLarge = font("Inter-Bold.ttf", 20.0f, true);
  ImFont* fMono = font("JetBrainsMono-Regular.ttf", 13.0f, true);  // K-545i: with the CJK fallback (translated words in mono)
  ImFont* fMonoBold = font("JetBrainsMono-Bold.ttf", 13.0f, true);
  // c080: the Notes page's italic (an older assets folder may not have it: the page then shears).
  std::error_code italicEc;
  ImFont* fItalic = !assets.empty() && fs::exists(fs::path(assets) / "fonts" / "Inter-Italic.ttf", italicEc) ? font("Inter-Italic.ttf", 14.0f, true) : nullptr;
  // K-560: the Score's music font (unmodified, under its own name; without the file the Score draws stand-in signs).
  if (held::score() && !assets.empty()) scoreglyphs::loadFont((fs::path(assets) / "fonts" / "Bravura.otf").u8string());
#ifndef GRIDLINE_PLUGIN_SHELL
  sheetmusicui::setFonts(assets.empty() ? std::string() : (fs::path(assets) / "fonts").u8string(), cjkFontPtr, cjkFontSize);
  if (SDL_Locale* const all = SDL_GetPreferredLocales()) {
    if (all[0].language && all[0].country) sheetmusicui::setCountry(all[0].country);
    SDL_free(all);
  }
#endif
  if (!fRegular) fRegular = io.Fonts->AddFontDefault();
  if (!fBold) fBold = fRegular;
  if (!fLarge) fLarge = fBold;
  if (!fMono) fMono = fRegular;
  if (!fMonoBold) fMonoBold = fMono;
  io.FontDefault = fRegular;
  perfreport::note("cjk_font_bytes", static_cast<double>(cjkFontRead.size()));  // K-471 P6: read into memory (0 when mapped)
  perfreport::note("cjk_font_mapped", static_cast<double>(cjkFontRead.empty() ? cjkFontSize : 0));
  perfreport::mark("fonts_ready");
  // K-471 P6: the icons the previous start's first frames rasterised are rasterised again by a few worker
  // threads while the splash runs (icons/Prewarm.h); the interface takes the finished ones, never waits.
  // This start's first frames are recorded for the next one (written when the list changed).
  const std::string iconListPath = (fs::u8path(Settings::defaultPath()).parent_path() / "icon-prewarm.txt").u8string();
  const std::string iconListBuild = icons::prewarm::buildTag(GRIDLINE_VERSION);
  const std::vector<icons::prewarm::Key> iconList = icons::prewarm::readList(iconListPath, iconListBuild);
  {
    const unsigned hw = std::thread::hardware_concurrency();
    const int threads = std::getenv("GRIDLINE_NO_ICON_PREWARM") ? 0 : std::min(3, hw > 1 ? static_cast<int>(hw) - 1 : 0);
    icons::prewarm::setWait(std::getenv("GRIDLINE_ICON_PREWARM_WAIT") != nullptr);  // (tests only)
    icons::prewarm::start(iconList, threads);
    icons::prewarm::setRecording(true);
    perfreport::note("icon_prewarm_jobs", threads > 0 ? static_cast<double>(iconList.size()) : 0.0);
  }
  auto finishIconPrewarm = [&]() {
    if (!icons::prewarm::recording()) return;
    icons::prewarm::setRecording(false);
    if (icons::prewarm::noted() != iconList)
      icons::prewarm::writeList(iconListPath, iconListBuild, ImGui::GetIO().DisplayFramebufferScale.x, icons::prewarm::noted());
    icons::prewarm::stop();  // (the workers are long done: joined, their rasters freed)
  };
  theme::apply(true);
  ImGui_ImplSDL2_InitForOpenGL(window, gl);
  ImGui_ImplOpenGL3_Init(glsl);
  // K-24 dev check: render as on an OpenGL 3.0/3.1 driver, where the renderer cannot honour draw
  // command vertex offsets (large meshes then rely on 32-bit indices alone).
  if (std::getenv("GRIDLINE_DEV_NO_VTX_OFFSET")) ImGui::GetIO().BackendFlags &= ~ImGuiBackendFlags_RendererHasVtxOffset;
  if (!crashDialogReport.empty()) {
    theme::setMarkTextureProvider(&markTexture);
    return runCrashDialog(window, gl, crashDialogReport, crashDialogSession, crashDialogShot, crashDialogFrames, crashDialogScale, fBold, fMono, assets);
  }
  viewports::install(window, gl, {startHidden});  // J-113: detachable windows
  // 0.7.8 (dev): a hidden run shows its main window, so plugin interfaces inside it draw and can be
  // captured (plugwin winshot: that window only).
  if (startHidden && std::getenv("GRIDLINE_DEV_SHOW_MAIN")) SDL_ShowWindow(window);
  draglog::install();  // 0.7.8: GRIDLINE_DRAGLOG=<file>, why a drag stops following the pointer
  auto keepDevClipboard = [startHidden]() {
    if (!startHidden) return;
    // J-78: automated runs keep their own clipboard (a scripted click on a
    // notification must not replace what the user copied); stdout shows it.
    static std::string devClipboard;
    if (const char* text = std::getenv("GRIDLINE_DEV_CLIPBOARD")) devClipboard = text;  // (what another program copied before)
    ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
    pio.Platform_SetClipboardTextFn = [](ImGuiContext*, const char* text) {
      devClipboard = text ? text : "";
      std::printf("clipboard: %s\n", devClipboard.c_str());
    };
    pio.Platform_GetClipboardTextFn = [](ImGuiContext*) -> const char* { return devClipboard.c_str(); };
  };
  keepDevClipboard();
  theme::setMarkTextureProvider(&markTexture);

  // ---- splash: each real start-up step advances the bar ----
  // K-471: at the interface scale the main window will use (ui.scale, times the desktop's scale when it
  // follows it; --ui-scale), so a HiDPI desktop Gridline scales itself (X11, Windows) shows it full size.
  // A Retina or Wayland framebuffer already carries its density: the system scale is 1 there.
  const float splashScale = splashDevScale > 0 ? uiscale::effectiveScale(splashDevScale, false, 1.0f, 0, 0)
                                               : uiscale::effectiveScale(splashUserScale, splashFollowSystem,
                                                                         splashFixedSystem ? 1.0f : uiscale::systemScale(scaleInputs(window, false)), 0, 0);
  Uint64 splashT0 = SDL_GetPerformanceCounter();
  float shown = 0.0f;
  int splashFrames = 0;
  auto splash = [&](float target, const char* status) {
    perfreport::mark(status);  // K-471: the step named on the splash begins
    // K-471 P6: one frame per step, the bar at the step's value. It used to render until an eased bar had
    // caught up (about 10 frames a step, ~790 ms of the start); the start-up's own work is what the bar shows.
    // (The loop only repeats a frame the graphics driver lost.)
    for (int f = 0; f < 60; ++f) {
      SDL_Event e;
      while (SDL_PollEvent(&e))
        if (!gl::opendocs::take(e)) {  // K-119: a file macOS asks to open is kept
          adoptUnfocusedKeys(e, window);  // GitHub issue #52
          ImGui_ImplSDL2_ProcessEvent(&e);
        }
      shown = target;
      double tt = static_cast<double>(SDL_GetPerformanceCounter() - splashT0) / static_cast<double>(SDL_GetPerformanceFrequency());
      if (std::getenv("GRIDLINE_SPLASH_SHOT")) tt = std::max(tt, 1.0);  // (dev picture: fully faded in, whatever the machine's speed)
      ImGui_ImplOpenGL3_NewFrame();
      ImGui_ImplSDL2_NewFrame();
      if (splashScale != 1.0f) {  // K-471: the logical size and density at the interface scale (uiscale::displayAt)
        int sw = 0, sh = 0, fw = 0, fh = 0;
        SDL_GetWindowSize(window, &sw, &sh);
        SDL_GL_GetDrawableSize(window, &fw, &fh);
        const uiscale::Display d = uiscale::displayAt(sw, sh, fw, fh, splashScale);
        ImGui::GetIO().DisplaySize = ImVec2(d.w, d.h);
        ImGui::GetIO().DisplayFramebufferScale = ImVec2(d.fbScaleX, d.fbScaleY);
      }
      ImGui::NewFrame();
      drawSplash(fBold, fMono, shown, status, tt);
      ImGui::Render();
      ImGui::UpdatePlatformWindows();  // no detached windows yet; the first frame with them checks this was called
      int w, h;
      SDL_GL_GetDrawableSize(window, &w, &h);
      glViewport(0, 0, w, h);
      glClearColor(0.043f, 0.043f, 0.043f, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT);
      ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
      if (const char* shot = std::getenv("GRIDLINE_SPLASH_SHOT"); shot && target > 0.4f && target < 0.5f && f == 0)
        writePpm(shot, w, h);
      devEarlyLoss("splash", splashFrames++);
      if (const char* lost = glrecovery::poll()) {  // K-133: as the main window does (K-47)
        if (!rebuildLoneContext(window, gl, "splash", lost)) crash::endAfterGraphicsLoss(lost);  // no project yet: a report, the pop-up
        glsl = glrecovery::glsl();
        viewports::backendRestarted(gl);
        keepDevClipboard();
        continue;  // the frame again, on the new context
      }
      SDL_GL_SwapWindow(window);
      break;
    }
  };
  splash(0.12f, "Loading interface");
  splash(0.22f, "Reading settings");
  // Automatic updates: an update that was cut short is finished or undone, and a new version that
  // keeps failing to start gives way to the old one, before the settings are read (SplashUpdate.h).
  const std::vector<std::string> launchArgs(argv + 1, argv + argc);
  if (splashupd::recoverAtStart(fs::u8path(Settings::defaultPath()).parent_path().u8string(), launchArgs)) {
    crash::markCleanExit();
    return 0;
  }
  keycaps::setSystem([](int position) -> int { return SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(position)); });  // GitHub #79
  App app;
  app.fontRegular = fRegular;
  app.fontBold = fBold;
  app.fontLarge = fLarge;
  app.fontMono = fMono;
  app.fontMonoBold = fMonoBold;
  app.fontItalic = fItalic;
  theme::applyFromSettings(app.settings);
  std::string iniPath = (fs::path(app.configDir()) / "layout.ini").string();
  {
    std::error_code ec;
    fs::create_directories(app.configDir(), ec);
  }
  bool firstRun = !gl::safefs::existsAt(iniPath);

  {  // Automatic updates: checked, downloaded and installed here, before the audio starts.
    std::string devState, devShot;
    float devScale = 1.0f;
    bool automated = hiddenRun, noCheck = false;
    for (int i = 1; i < argc; ++i) {
      const std::string a = argv[i];
      if (a == "--dev-update-splash" && i + 1 < argc) devState = argv[i + 1];
      if (a == "--screenshot" && i + 1 < argc) devShot = argv[i + 1];
      if (a == "--scale" && i + 1 < argc) devScale = std::clamp(static_cast<float>(std::atof(argv[i + 1])), 1.0f, 4.0f);
      if (a == "--no-update-check") noCheck = true;
      if (a == "--screenshot" || a == "--profile-frames" || a == "--dev-input") automated = true;
    }
    LonePace pace;
    auto updateFrame = [&](const SplashUpdateView& view, bool* quit) {
      pace.wait(16);  // K-475: its bar moves: 60 a second, also where the swap does not wait
      SDL_Event e;
      while (SDL_PollEvent(&e)) {
        if (gl::opendocs::take(e)) continue;  // K-119: kept for after the start
        if (e.type == SDL_QUIT || (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_CLOSE)) *quit = true;
        adoptUnfocusedKeys(e, window);
        ImGui_ImplSDL2_ProcessEvent(&e);
      }
      const double tt = static_cast<double>(SDL_GetPerformanceCounter() - splashT0) / static_cast<double>(SDL_GetPerformanceFrequency());
      ImGui_ImplOpenGL3_NewFrame();
      ImGui_ImplSDL2_NewFrame();
      ImGui::NewFrame();
      drawSplashUpdate(fBold, fMono, view, tt);
      ImGui::Render();
      ImGui::UpdatePlatformWindows();
      int w, h;
      SDL_GL_GetDrawableSize(window, &w, &h);
      glViewport(0, 0, w, h);
      glClearColor(0.043f, 0.043f, 0.043f, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT);
      ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
      SDL_GL_SwapWindow(window);
    };
    SplashUpdateView devView;
    if (!devState.empty() && splashupd::devView(devState, devView)) {
      // Dev check: each update state for screenshots, off-screen at --scale (2 = a 200% display).
      int ww = 0, wh = 0;
      SDL_GetWindowSize(window, &ww, &wh);
      OffscreenTarget off;
      const int fw = static_cast<int>(static_cast<float>(ww) * devScale), fh = static_cast<int>(static_cast<float>(wh) * devScale);
      if (!devShot.empty() && off.create(fw, fh)) {
        for (int f = 0; f < 8; ++f) {
          ImGui_ImplOpenGL3_NewFrame();
          ImGui_ImplSDL2_NewFrame();
          io.DisplaySize = ImVec2(static_cast<float>(ww), static_cast<float>(wh));
          io.DisplayFramebufferScale = ImVec2(devScale, devScale);
          ImGui::NewFrame();
          drawSplashUpdate(fBold, fMono, devView, 2.0 + f * 0.016);
          ImGui::Render();
          ImGui::UpdatePlatformWindows();
          off.use(true);
          glViewport(0, 0, fw, fh);
          glClearColor(0.043f, 0.043f, 0.043f, 1.0f);
          glClear(GL_COLOR_BUFFER_BIT);
          ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
          if (f == 7) writePpm(devShot.c_str(), fw, fh);
          off.use(false);
        }
        std::printf("update splash shot: %s (%s, %dx%d)\n", devShot.c_str(), devState.c_str(), fw, fh);
      }
      crash::markCleanExit();
      return 0;
    }
    splashupd::Options uo;
    uo.automated = automated;
    uo.disabled = noCheck;
    const splashupd::Result r = splashupd::run(app, launchArgs, uo, updateFrame);
    if (r != splashupd::Result::Continue) {
      // Restart: the watcher starts the new version as soon as this process has ended.
      if (hiddenRun) std::printf("update: %s\n", r == splashupd::Result::Restart ? "restarting into the new version" : "quit at the splash");
      std::fflush(stdout);
      crash::markCleanExit();
      return 0;
    }
    // yt-dlp and ffmpeg (Import from URL): checked once a day and updated in the background; the
    // start never waits for it.
    urlimportui::startupUpdate(app, automated, noCheck);
  }
  splash(0.42f, "Starting audio engine");
  app.audioSampleRate = static_cast<int>(app.settings.getNumber("audio.sampleRate"));
  gl::setLegacyRateReference(app.audioSampleRate);  // J-104: old Bitcrusher "Downsample N" loads as this rate / N
  app.audioBuffer = static_cast<int>(app.settings.getNumber("audio.bufferFrames"));
  app.audioInputDevice = app.settings.getString("audio.inputDevice");
  for (int i = 1; i < argc; ++i)  // screenshot runs never open the microphone
    if (std::string(argv[i]) == "--screenshot") app.audioInputDevice.clear();
  // J-48: interface sounds are off for --no-ui-sounds, GRIDLINE_NO_UI_SOUNDS (tests, CI)
  // and automated runs (screenshots, profiling, thumbnails).
  app.uiSoundsDisabled = std::getenv("GRIDLINE_NO_UI_SOUNDS") != nullptr;
  app.windowSystem = videodriver::currentName();  // K-153: Settings > Interface shows it
  setRunLoopGlBracket(foreigngl::runLoopBracket);  // K-153: GLX interfaces while Gridline draws with EGL
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--no-ui-sounds" || arg == "--screenshot" || arg == "--profile-frames") app.uiSoundsDisabled = true;
    if (arg == "--video-clock" && i + 1 < argc) gVideoFps = std::max(0, std::atoi(argv[i + 1]));  // K-10: before the audio device opens
  }
  app.assetsDir = assets;
  if (const char* hf = std::getenv("GRIDLINE_HELP_FILE"); hf && *hf) gsf::live::setHelpFile(hf);  // K-482 H4 (tests): another help.json
  else gsf::live::setHelpFile(assets + "/help/help.json");  // K-482 H4: hints from help topics (read on the first hovered hint)
  openAudio(app);
  splash(0.58f, "Scanning MIDI devices");
  initMidi(app, systemMidiPorts(argc, argv));
  splash(0.70f, "Loading the plugin list");
  host::initHosting(app.configDir());
  splash(0.74f, "Preparing instruments and effects");
  app.syncEngine();
  bool plainLaunchAtStart = false;
  {  // J-24: Settings > General > On startup (screenshot runs keep the built-in starter project)
    bool shot = false;
    for (int i = 1; i < argc; ++i) shot = shot || std::string(argv[i]) == "--screenshot";
    // J-141: a plain launch (no files, no options; macOS may add a -psn_ process serial) may show
    // the welcome launcher; files and options (tests, tools) keep opening straight into a project.
    bool plainLaunch = true;
    for (int i = 1; i < argc; ++i) plainLaunch = plainLaunch && std::string(argv[i]).rfind("-psn_", 0) == 0;
    // K-119: a launch to open a document (macOS sends it as an open request, not an argument) is no plain launch.
    plainLaunch = plainLaunch && !gl::opendocs::pending();
    plainLaunchAtStart = plainLaunch;
    if (shot)
      app.applySettingsHooks();
    else
      app.applyStartup(plainLaunch && !app.embedded);
  }
  // (dev, tests) GRIDLINE_DEV_DISK_FREE_GB=<n>: the free space the versions' and the recording spill's floors read, so
  // the tests that write them pass on a nearly full disk too (the floors themselves are tested with low readings).
  if (const char* f = std::getenv("GRIDLINE_DEV_DISK_FREE_GB"); f && std::atof(f) > 0) {
    const int64_t freeBytes = static_cast<int64_t>(std::atof(f) * static_cast<double>(versions::kGB));
    versions::setFreeSpaceProbeForTests([freeBytes](const std::string&) { return freeBytes; });
    recspill::setSpaceProbeForTests([freeBytes](const std::string&) { return recspill::Space{freeBytes, 2 * freeBytes}; });
  }
  versionsui::startup(app);  // K-472 V2: the versions worker (before the crash copies, which it writes)
  crashui::startup(app);  // K-39: reports from earlier runs, the recovery copies
  // Opened with files (file manager, "Open with", the Linux desktop entry's %F): no options,
  // only paths; the first project among them opens (J-167: in the loading window, over the
  // starting interface).
  bool onlyPaths = argc > 1;
  for (int i = 1; i < argc; ++i) onlyPaths = onlyPaths && argv[i][0] != '-';
  bool argOpened = false;
  for (int i = 1; onlyPaths && i < argc; ++i) {
    std::error_code ec;
    // K-42: a project on a web drive is not stat-ed while starting: the loading window reports it.
    if ((gl::remotefs::isRemote(argv[i]) || fs::is_regular_file(fs::u8path(argv[i]), ec)) && app.openProject(argv[i])) {
      argOpened = true;
      break;
    }
  }
  // K-119: macOS started Gridline to open documents: the first project among them, as from the command line.
  for (const std::string& f : gl::opendocs::takeReady()) {
    if (hiddenRun) std::printf("os open: %s (starting)\n", f.c_str());
    std::error_code ec;
    if (!argOpened && fs::is_regular_file(fs::u8path(f), ec) && app.openProject(f)) argOpened = true;
  }
  gl::opendocs::startupDone();

  // Command line: [project] [--screenshot out.ppm] [--frames N (K-327: ends the run, unsaved changes discarded)] [--play] [--fx mixer slot] [--chan index]
  //               [--plugin type] [--size WxH]
  splash(0.88f, "Opening project");
  std::string shotPath;
  int shotFrames = 45;
  bool framesGiven = false;  // K-327: --frames was given: the run ends after that many frames (non-interactive)
  std::string videoOutPath;  // K-10: raw RGB frames
  FILE* videoOut = nullptr;
  std::string videoAudioPath;  // K-480: their sound
  FILE* videoAudio = nullptr;
  std::pair<int, int> forcedSize{0, 0};  // --size WxH (window size for layout checks)
  std::pair<int, int> resizeTo{0, 0};    // --resize WxH (applied halfway through --frames)
  std::string devMenu;                    // --menu name: open a menu for screenshots
  bool devLight = false;                  // --light (kept when --layout re-reads the theme)
  std::string devLayoutPreset;            // K-79 --layout studio|performance|tracks: this run only (nothing saved)
  std::vector<std::string> devPanes;      // K-79 --pane mixer|stage|piano|rack|history|browser|pads|settings: open a window at frame 3
  bool devSwitchCheck = false;
  bool hasPluginArg = false;  // K-105: --plugin suppresses first-run setup wizard
  bool devShowWizard = false;
  bool devA11yOffer = false;  // K-475 A3: --dev-a11y-offer
  bool devSuiteQuestion = false;  // K-812: --dev-suite-question
  bool devShowTour = false;
  std::string devStyleReport;             // K-112 --style-report <file>: the layout style report of the last frame
  int devSwitchFrame = -100;  // the frame a layout switch was applied on (for --switch-check)
  Uint64 devCheckTicks = 0;   // K-291: the switch frame's own state check (wall, counter ticks) and CPU time (ns)
  long long devCheckCpu = 0;
  std::vector<std::pair<int, std::string>> devSwitches;  // K-79 --switch-layout <id>@<frame>: choose a preset while running
  std::string devFocus;                   // --show <window>: focus a docked window once the layout exists
  bool devLive = false;                   // --live: launch live clips once the program exists
  int devAutoEdit = 0;                    // --show autoedit / autolfo
  int devExport = 0;                      // --show stems / renderclip / missing / midiimport (J-20)
  int devRemote = 0;                      // --show remote / remote-action: remote control dialog (frame 3)
  std::string devTool;                    // --tool name: J-11 tool window (frame 3) on the --edit target
  std::string devDialog;                 // --show open / saveas / prompt (J-54, frame 3; file dialogs browse the source tree)
  bool devChords = false;                // --show chords: chord progression editor (frame 3)
  std::string devScript;                  // --script id: J-24 piano roll script window (frame 3) on the --edit target
  bool devPlaylistOnly = false;           // --show playlist: other panels closed
  bool devMixerOnly = false;              // --show mixer: the mixer fills the window
  std::string devCollabDemo;              // --show collab-demo / collab-review / collab-demo-panel (J-111)
  float shotScale = 1.0f;                 // --scale F: framebuffer scale of an off-screen shot (HiDPI check)
  std::string devAlignAudit;              // --align-audit <file> (J-128)
  int devGallery = -1, devGalleryPage = 1;  // J-129 --gallery
  float devUiScale = 0.0f;                // --ui-scale F: interface scale for this run only (not saved; J-54 layout checks)
  std::string devInputLive;   // --dev-input-live file (K-9)
  std::string devSaveAtExit;  // --save-at-exit path: project saved when the run ends (plugin state round trips)
  std::string devSaveAt;      // --save-at path: project saved at frame 3 (J-78: the notification shows in the shot)
  int devWindowCycle = 0;  // --plugin-window-cycle N: close / reopen the plugin window N times
  bool devHostedEditor = false;           // --hosted-editor: open the native editor of the --plugin target
  std::vector<DevInputLine> devInput;     // --dev-input file: scripted mouse / key input (J-28)
  std::string profilePath;                // --profile-frames out.json: per-window UI CPU time per frame (J-25)
  int profileWarmup = 30;                 // --profile-warmup N: frames not recorded (layout, caches)
  double fixedDt = 0;                     // --fixed-dt ms: fixed UI frame time (J-37 animation frame sequences)
  bool auditStillClock = false;           // --layout-audit / --light-audit: with --fixed-dt, the app clock counts frames
  std::vector<std::string> devHide;       // --hide rack|browser|mixer|playlist|piano: closed once the layout exists
  updui::Options updateOpts;              // J-89: --no-update-check, --fake-update <version>
  int devLauncher = -1;                   // J-141: --show launcher (0) / launcher-templates (1) / launcher-collab (2, J-146)
  bool devLauncherCollabDemo = false;     // J-146: --show launcher-collab-demo (simulated collaborators)
  bool argProject = false;                // a project path on the command line opened
  cpureport::Options cpuReport;           // K-142: --cpu-report
  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];
    bool nextPart = false;  // the options in parts, each a chain of its own (see runDevInput)
    if (arg == "--screenshot" && i + 1 < argc) shotPath = argv[++i];
    else if (arg == "--profile-frames" && i + 1 < argc) profilePath = argv[++i];
    else if (arg == "--profile-warmup" && i + 1 < argc) profileWarmup = std::max(0, std::atoi(argv[++i]));
    else if ((arg == "--startup-report" || arg == "--mem-report") && i + 1 < argc) ++i;  // K-471: read at the start (PerfReport.h)
    else if (arg == "--frames" && i + 1 < argc) shotFrames = std::atoi(argv[++i]), framesGiven = true;
    else if (arg == "--video-clock" && i + 1 < argc) ++i;  // K-10: read before the audio device opens
    else if (arg == "--dev-os-open" && i + 1 < argc) ++i;  // K-119: posted after SDL_Init
    else if (arg == "--video-out" && i + 1 < argc) videoOutPath = argv[++i];
    else if (arg == "--video-audio" && i + 1 < argc) videoAudioPath = argv[++i], gVideoKeepSound = true;
    else if (arg == "--video-cursor") devVideoCursor = true;
    else if (arg == "--menu" && i + 1 < argc) devMenu = argv[++i];
    else if (arg == "--layout" && i + 1 < argc) {
      devLayoutPreset = argv[++i];
      if (layout::retiredId(devLayoutPreset)) {
        std::fprintf(stderr, "gridline: %s\n", layout::retiredNote());  // K-534: Studio this run
        devLayoutPreset = "studio";
      }
    }
    else if (arg == "--system-menu") sysmenu::setDevForce(true);  // K-112: a hidden run fills the system menu bar too
    else if (arg == "--layout-dev") layoutui::setDevLayouts(true);  // K-112: developer commands this run (development builds)
    else if (arg == "--pane" && i + 1 < argc) devPanes.push_back(argv[++i]);
    else if (arg == "--switch-check") devSwitchCheck = true;  // K-79: report each layout switch's frames (stderr)
    else if (arg == "--style-report" && i + 1 < argc) devStyleReport = argv[++i];
    else if (arg == "--switch-layout" && i + 1 < argc) {
      const std::string v = argv[++i];
      const size_t at = v.find('@');
      std::string to = v.substr(0, at);
      if (layout::retiredId(to)) {
        std::fprintf(stderr, "gridline: %s\n", layout::retiredNote());  // K-534: the switch goes to Studio
        to = "studio";
      }
      devSwitches.push_back({at == std::string::npos ? 10 : std::atoi(v.c_str() + at + 1), to});
    }
    else if (arg == "--tool" && i + 1 < argc) devTool = argv[++i];
    else if (arg == "--script" && i + 1 < argc) devScript = argv[++i];
    else if (arg == "--dev-input" && i + 1 < argc) devInput = loadDevInput(argv[++i]), ui::devKnobsEnable(true), recsetupui::devHarness(true), gsf::live::setAlwaysOn(std::getenv("GRIDLINE_DEV_GSF_IDLE") == nullptr);  // K-482: idle = as in normal use (cost measurement)  // K-148: "knobs"; K-524
    else if (arg == "--dev-input-live" && i + 1 < argc) {  // K-9: see the command list above runDevInput
      devInputLive = argv[++i];
      devInput.push_back({0, "#", "", "", "", {}});  // the session counts frames from the start
    }
    else if (arg == "--play") app.engine.play();
    else if (arg == "--fx" && i + 2 < argc) {
      size_t mi = static_cast<size_t>(std::atoi(argv[++i]));
      int slot = std::atoi(argv[++i]);
      if (mi < app.doc.song().mixer.size()) app.fxEditor = {app.doc.song().mixer[mi].id, slot};
    } else if (arg == "--chan" && i + 1 < argc) {
      const std::string v = argv[++i];
      size_t ci = static_cast<size_t>(std::atoi(v.c_str()));
      if (ci < app.doc.song().channels.size()) app.settingsChannel = app.doc.song().channels[ci].id;
      if (v.find(":misc") != std::string::npos) app.channelTab = 1;  // K-144: "N:misc" opens the channel's Misc page
    } else if (arg == "--edit" && i + 2 < argc) {  // dev check: select pattern <p> and channel <c>, focus the piano roll
      size_t pi = static_cast<size_t>(std::atoi(argv[++i]));
      size_t ci = static_cast<size_t>(std::atoi(argv[++i]));
      if (pi < app.doc.song().patterns.size()) app.selectPattern(app.doc.song().patterns[pi].id);
      if (ci < app.doc.song().channels.size()) app.selectChannel(app.doc.song().channels[ci].id);
      devFocus = "Piano roll";
    } else if (arg == "--plugin" && i + 1 < argc) {
      hasPluginArg = true;
      // Opens a plugin's editor on the demo song: instruments get a new channel,
      // effects go into the last slot of insert 1.
      std::string type = argv[++i];
      if (const PluginInfo* info = findPlugin(type)) {
        if (info->kind == PluginKind::Generator) {
          app.settingsChannel = app.addInstrument(type);
        } else if (info->kind == PluginKind::NoteFx) {  // note processor: on a new synth channel
          app.settingsChannel = app.addInstrument("gl.hat");  // small editor: the chain stays in view
          app.doc.addNoteFx(app.settingsChannel, type);
          app.channelTab = 1;  // K-457: the Misc page, where the note processors' editors are
        } else if (app.doc.song().mixer.size() > 1) {
          ObjectId mt = app.doc.song().mixer[1].id;
          app.doc.setSlotPlugin(mt, kDefaultEffectSlots - 1, type);
          app.fxEditor = {mt, kDefaultEffectSlots - 1};
        }
        app.syncEngine();
      } else {
        std::fprintf(stderr, "unknown plugin type: %s\n", type.c_str());
      }
    } else if (arg == "--plugin-data" && i + 1 < argc) {  // dev check (K-144): the data of the instrument opened by --plugin
      const std::string data = argv[++i];
      if (app.settingsChannel != kNoId) app.doc.editChannel(app.settingsChannel, "", [&](Channel& c) { c.plugin.data = data; });
      app.syncEngine();
    } else if (arg == "--wrapper-page" && i + 1 < argc) {  // dev check: hosted plugin window page
      setHostedWrapperPage(std::atoi(argv[++i]));
    } else if (arg == "--param" && i + 2 < argc) {  // dev check: set a parameter of the plugin opened by --plugin
      int k = std::atoi(argv[++i]);
      double v = std::atof(argv[++i]);
      if (app.fxEditor.second >= 0) app.doc.setParam(slotParam(app.fxEditor.first, app.fxEditor.second, k), v, false);
      else if (app.settingsChannel != kNoId) app.doc.setParam(channelPluginParam(app.settingsChannel, k), v, false);
      app.syncEngine();
    } else if (arg == "--preset" && i + 1 < argc) {
      // Dev check: load factory preset N into the effect opened by --plugin.
      int idx = std::atoi(argv[++i]);
      if (app.fxEditor.first != kNoId) {
        const MixerTrack* m = app.doc.song().mixerTrack(app.fxEditor.first);
        const PluginInfo* info = m && app.fxEditor.second >= 0 && static_cast<size_t>(app.fxEditor.second) < m->slots.size() ? findPlugin(m->slots[static_cast<size_t>(app.fxEditor.second)].plugin.type) : nullptr;
        if (info && idx >= 0 && static_cast<size_t>(idx) < info->presets.size()) {
          PluginState ps = presetState(*info, static_cast<size_t>(idx));
          app.doc.editMixerTrack(app.fxEditor.first, "preset", [&](MixerTrack& t) { t.slots[static_cast<size_t>(app.fxEditor.second)].plugin = ps; });
          app.syncEngine();
        }
      }
    } else {
      nextPart = true;
    }
    if (nextPart) {
    nextPart = false;
    if (arg == "--zoom" && i + 1 < argc) {
      // Dev check: zoom factor applied to the playlist and piano roll (e.g. 50, or "max").
      std::string z = argv[++i];
      float f = z == "max" ? 1e9f : static_cast<float>(std::atof(z.c_str()));
      if (f > 0) app.playlist.zoomRequest = app.piano.zoomRequest = f;
    } else if (arg == "--no-draw") {  // dev check: every frame is laid out but nothing is drawn (long scripted sessions that read state, not pixels)
      devNoDraw = true;
    } else if (arg == "--fixed-dt" && i + 1 < argc) {  // J-37 dev check: every frame advances UI time by N ms (reproducible animation)
      fixedDt = std::max(0.0, std::atof(argv[++i])) / 1000.0;
    } else if (arg == "--scrollx" && i + 1 < argc) {  // dev check: playlist horizontal scroll (px)
      app.playlist.scrollX = static_cast<float>(std::atof(argv[++i]));
    } else if (arg == "--size" && i + 1 < argc) {
      int w = 0, h = 0;
      if (std::sscanf(argv[++i], "%dx%d", &w, &h) == 2 && w > 0 && h > 0) forcedSize = {w, h};
    } else if (arg == "--settings-size" && i + 1 < argc) {  // J-137: settings window size for layout checks
      int w = 0, h = 0;
      if (std::sscanf(argv[++i], "%dx%d", &w, &h) == 2 && w > 0 && h > 0) setDevSettingsSize(static_cast<float>(w), static_cast<float>(h));
    } else if (arg == "--resize" && i + 1 < argc) {
      // Dev check for live resizing: switch to this size halfway through --frames.
      int w = 0, h = 0;
      if (std::sscanf(argv[++i], "%dx%d", &w, &h) == 2 && w > 0 && h > 0) resizeTo = {w, h};
    } else if (arg == "--dev-suite-question") {  // K-812: a scripted run asks about plugins for other programs as a person's start does
      devSuiteQuestion = true;
    } else if (arg == "--dev-a11y-offer") {  // K-475 A3: the high-contrast notice in a scripted run (GRIDLINE_HIGH_CONTRAST=1)
      devA11yOffer = true;
    } else if (arg == "--show" && i + 1 < argc) {  // open a window for layout checks
      std::string w = argv[++i];
      bool nextShow = false;  // (as nextPart, for the windows)
      if (w == "about") app.showAbout = true;
      else if (w == "wizard") devShowWizard = true;         // K-105: first-run setup wizard
      else if (w == "motion-check") a11ydev::showMotionCheck(true);  // K-475 A1: decorative motion, for frame compares
      else if (w == "tour") devShowTour = true;             // K-105: interactive guided tour
      else if (w == "launcher") devLauncher = 0;            // J-141: the welcome launcher
      else if (w == "launcher-templates") devLauncher = 1;  // ... on its Templates view
      else if (w == "launcher-collab") devLauncher = 2;     // J-146: ... on its Collaborative view
      else if (w == "launcher-collab-demo") devLauncher = 2, devLauncherCollabDemo = true;  // ... with simulated collaborators
      else if (w == "settings") app.showSettings = true;
      else if (w.rfind("settings:", 0) == 0) app.showSettings = true, app.settingsTab = std::atoi(w.c_str() + 9);  // K-112c: on that page
      else if (w == "suite-offer") suiteui::devShow(app, 0);   // K-484: the question about plugins for other programs
      else if (w == "suite-picker") suiteui::devShow(app, 1);  // K-484: ... the plugin picker (made-up sizes)
      else if (w == "suite-aside") suiteui::devShow(app, 2);   // K-577: Settings after an install that set files aside (made-up names)
      else if (w == "shortcuts") app.showShortcuts = true;
      else if (w == "export") app.showExport = true;
      else if (w == "info") app.showInfo = true;
      else if (w == "history") app.showHistory = true, devFocus = "Undo history";  // docked behind the browser: bring its tab to the front
      else if (w == "history-timeline") app.showHistoryTimeline = true, devFocus = "Project history timeline";
      else if (w == "history-timeline-demo") {
        gl::historyui::populateDemo(app);
        devFocus = "Project history timeline";
      }
      else if (w == "performance") app.showPerformance = true;
      else if (w == "groove") app.showGroove = true;  // K-151: the Groove editor
      else if (w == "stage") app.showStage = true, devFocus = "Mixer";  // the mixer window in its Stage view
      else if (w == "plugins") app.showPluginManager = true;
      else if (w == "piano") devFocus = "Piano roll";
      else if (w == "playlist") devPlaylistOnly = true;  // the playlist fills the window
      else if (w == "mixer") devMixerOnly = true;        // the mixer fills the window
      else if (w == "open" || w == "saveas" || w == "prompt" || w == "unsaved" || w == "ppqwarn" || w == "delsource") devDialog = w;  // J-54: file dialogs / one-line prompt (frame 3)
      else if (w == "presetprogress") {  // J-54 layout check: FL preset import progress (no worker runs)
        app.showSettings = true, app.settingsTab = 2;
        app.presetImport.running = true, app.presetImport.done = 1234, app.presetImport.total = 5678;
      }
      else if (w == "livepads") app.showLivePads = true;
      else if (w == "mixcheck") app.showMixCheck = true;
      else if (w == "master") app.showMaster = true;  // RN-09 (GRIDLINE_MASTER_DEMO=1 adds the chain to the demo song)
      else if (w == "autoedit") devAutoEdit = 1;  // automation clip editor on a demo clip
      else if (w == "autolfo") devAutoEdit = 2;   // … with the LFO tool open
      else nextShow = true;
      if (nextShow) {
      nextShow = false;
      if (w == "autolane") devAutoEdit = 3, devFocus = "Piano roll";  // pattern automation lane
      else if (w == "midi") app.showSettings = true, app.settingsTab = 1;
      else if (w == "midi-mpe") {  // K-99: visual proof of Settings > MIDI MPE controls
        app.showSettings = true, app.settingsTab = 1;
        gl::MpeZoneConfig mc;
        mc.enabled = true;
        mc.setMode(gl::MpeZoneMode::Lower);
        mc.lowerBendRange = mc.upperBendRange = 48.0f;
        if (app.midi) app.midi->routing.setMpeConfig(mc);
      }
      else if (w == "project-settings") app.showSettings = true, app.settingsTab = 2;
      else if (w == "backup") app.showSettings = true, app.settingsTab = 3;
      else if (w == "files") app.showSettings = true, app.settingsTab = 6;  // K-45 Files page
      else if (w == "interface") app.showSettings = true, app.settingsTab = 4;
      else if (w == "general") app.showSettings = true, app.settingsTab = 5;
      else if (w == "files") app.showSettings = true, app.settingsTab = 6;
      else if (w == "debug") app.showSettings = true, app.settingsTab = 7;
      else if (w == "keys") app.showSettings = true, app.settingsTab = 8;   // J-55 shortcut editor
      else if (w == "theme") app.showSettings = true, app.settingsTab = 9;  // J-55 theme page
      else if (w == "integrations") app.showSettings = true, app.settingsTab = 10;  // SC-07 AI assistants page
      else if (w == "collab-settings") app.showSettings = true, app.settingsTab = 11;  // J-111 Collaboration page
      else if (w == "plugin-folders") app.showSettings = true, app.settingsTab = 12;  // K-13 Plugins page
      else if (w == "project-settings") app.showSettings = true, app.settingsTab = 2;  // K-110 FL Studio export section
      else if (w == "flp-export-options") devFlpAsk = true;  // K-110 export options window (needs the song loaded first and a --dev-input script)
      else if (w == "collab") app.showCollab = true;                                // J-111 panel (no session)
      else if (w == "collab-join") gl::collabui::openJoin(app);                      // J-111 join dialog
      else if (w == "collab-demo" || w == "collab-review" || w == "collab-demo-panel" || w == "collab-cursors") {  // J-111: a simulated collaborator
        devCollabDemo = w;
      }
      else if (w == "mcplog") gl::mcpui::showActivity();                            // SC-07 activity log
      else if (w == "newproject") app.showNewProject = true;
      else if (w == "loopstarter") gl::j59::openLoopStarter(app);  // J-59
      else if (w.rfind("loopmade", 0) == 0) gl::j59::createFromLoopStarter(app, std::atoi(w.c_str() + 8));  // J-59: "loopmade<style>"
      else if (w == "rendersampler") {                             // J-59: on the selected (else the first) channel
        const gl::ObjectId sel = app.doc.song().channel(app.selChannel) ? app.selChannel : gl::kNoId;
        if (sel || !app.doc.song().channels.empty()) gl::j59::openRenderSampler(app, sel ? sel : app.doc.song().channels[0].id);
      }
      else if (w == "savetemplate") app.showSaveTemplate = true;
      else if (w == "rackgraph") app.rack.showGraph = true, app.rack.graphLane = 1;   // J-11 graph editor (pan lane)
      else if (w == "rackkeys") app.rack.showGraph = true, app.rack.graphLane = 7;    // J-11 keyboard editor
      else if (w == "remote") devRemote = 1;
      else if (w == "remote-action") devRemote = 2;
      else nextShow = true;
      }  // (end of this part)
      if (nextShow) {
      nextShow = false;
      if (w == "stems") devExport = 1;         // J-20: render dialog with split mixer tracks
      else if (w == "renderclip") devExport = 2;    // render dialog → audio clip
      else if (w == "missing") devExport = 3;       // missing samples window (two references broken)
      else if (w == "midiimport") devExport = 4;    // MIDI import options (the demo song as MIDI)
      else if (w == "rendersummary") devExport = 5; // renders the song (WAV + FLAC + MIDI) into the temp folder, then the summary
      else if (w == "importreport") {  // layout check: a sample FL import summary
        app.showImportReport = true;
        app.importReport.missingPluginsOnly = false;
        app.importReport.source = "Sample song.flp";
        app.importReport.counts = {{"Channels", 14}, {"Patterns", 9}, {"Playlist clips", 41}, {"Mixer inserts", 12}, {"Effects", 23}};
        app.importReport.unmapped = {{"Third-party plugin (no installed match)", 2},
                                     {"Wrapped third-party instrument whose plugin file is not installed on this computer", 1}};
        app.importReport.warnings = {"Two automation clips target parameters that have no Gridline equivalent; they were kept but do nothing.",
                                     "Time stretching of one audio clip is approximated."};
      } else if (w == "missingplugins") {  // Q-14 layout check: missing/unscanned hosted plugins dialog
        app.showImportReport = true;
        app.importReport = App::ImportReport{};
        app.importReport.missingPluginsOnly = true;
        app.importReport.source = app.projectPath.empty() ? "Project" : std::filesystem::u8path(app.projectPath).filename().u8string();
      } else if (w == "steprec") {  // layout check: step record cursor in the piano roll
        app.stepRecord = true;
        app.stepRecorder.cursor = app.doc.song().ppq * 2;
        devFocus = "Piano roll";
      } else if (w == "chanmisc") {  // layout check: channel settings, misc tab
        if (!app.doc.song().channels.empty()) app.settingsChannel = app.doc.song().channels[0].id;
        app.channelTab = 1;
      } else if (w == "chanenv") {  // layout check: channel settings, envelope page (J-72) of the first channel that has one
        app.showImportReport = false;
        for (const auto& ch : app.doc.song().channels)
          if (insSupported(ch.plugin.type)) {
            app.settingsChannel = ch.id;
            app.channelTab = 2;
            break;
          }
      } else if (w == "chords") {  // J-36 QA: chord progression editor on the selected pattern / channel (frame 3)
        devChords = true;
      } else if (w == "flpexport") {  // J-80 layout check: FL export of the song into the config folder, then its report
        const char* name = std::getenv("GRIDLINE_DEV_FLP_NAME");  // K-538: tests give it a long file name
        const std::string out = (std::filesystem::path(app.configDir()) / "dev-flp-export" / (name && *name ? name : "check.flp")).string();
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(out).parent_path(), ec);
        flpexport::start(app, out, false, [](bool) { flpexport::openReport(); });
      } else if (w == "xmcheck") {  // K-538 layout check: the .xm compatibility check of the opened song
        xmexportui::openCompatCheck(app);
      } else if (w == "toast") {  // layout check: notification toasts
        app.notify("Saved the project");
        app.notify("Cannot decode sample: missing.wav", true);
      } else if (w == "toast-plugin") {  // layout check: why a plugin's interface cannot open
        app.notify(std::string("Long Plugin Name 2: ") + videodriver::blockMessage(videodriver::Block::NoXServer), true);
        app.notify(std::string("Long Plugin Name 2: ") + videodriver::blockMessage(videodriver::Block::WaylandByChoice), true);
        app.notify("Long Plugin Name 2: the plugin's bridge refused to open its interface. Check that it works in another host, and its logs", true);
      }
      }  // (end of the last part)
    } else if (arg == "--rack" && i + 1 < argc) {  // J-84 dev check: rack pattern length / size / docking
      rackDevSpec(argv[++i]);
    } else if (arg == "--hide" && i + 1 < argc) {  // dev check (README shots): close a main window
      devHide.push_back(argv[++i]);
    } else if (arg == "--mixer-view" && i + 1 < argc) {
      // Dev check: mixer view options, comma separated: compact, normal, wide, rows2..4, ext, wave,
      // rms, both, nohold, routing, arm1 (arm insert 1), sel1-3 (select inserts 1..3).
      std::string o = argv[++i] + std::string(",");
      MixerViewState& mv = app.mixerView;
      for (size_t a0 = 0, b0; (b0 = o.find(',', a0)) != std::string::npos; a0 = b0 + 1) {
        std::string k = o.substr(a0, b0 - a0);
        const Song& song = app.doc.song();
        if (k == "compact") mv.layout = MixerViewState::Compact, mv.layoutOverride = true;
        else if (k == "normal") mv.layout = MixerViewState::Wide, mv.layoutOverride = true;
        else if (k == "wide") mv.layout = MixerViewState::ExtraLarge, mv.layoutOverride = true;
        else if (k.rfind("rows", 0) == 0) mv.rows = std::clamp(std::atoi(k.c_str() + 4), 1, 4);
        else if (k == "ext") mv.extended = true;
        else if (k == "wave") mv.waveforms = true;
        else if (k == "rms") mv.meterMode = MixerViewState::Rms;
        else if (k == "both") mv.meterMode = MixerViewState::PeakRms;
        else if (k == "nohold") mv.peakHold = false;
        else if (k == "routing") mv.showRouting = true;
        else if (k.rfind("arm", 0) == 0 && static_cast<size_t>(std::atoi(k.c_str() + 3)) < song.mixer.size())
          app.doc.editMixerTrack(song.mixer[static_cast<size_t>(std::atoi(k.c_str() + 3))].id, "arm", [](MixerTrack& t) { t.armed = true; });
        else if (k.rfind("sel", 0) == 0) {
          int a1 = 0, b1 = 0;
          if (std::sscanf(k.c_str() + 3, "%d-%d", &a1, &b1) == 2)
            for (int q = a1; q <= b1 && q < static_cast<int>(song.mixer.size()); ++q) mv.sel.insert(song.mixer[static_cast<size_t>(q)].id);
          if (!mv.sel.empty()) app.selMixer = *mv.sel.begin();
        }
      }
    } else if (arg == "--layout-audit" && i + 1 < argc) {  // Q-7: inset check of every editor + contact sheets
      browserui::beginAuditMode(app, argv[++i]);
      auditStillClock = true;  // with --fixed-dt: the app's clock counts frames (G5: two runs give the same sheets)
    } else if (arg == "--a11y-editors" && i + 1 < argc) {  // K-475 A8b: every editor's unnamed controls (TSV), then quit
      a11yeditors::start(app, argv[++i]);
    } else if (arg == "--a11y-graph-points") {  // K-475: a graph's points from the keyboard (off until its look is approved)
      a11ygraph::setOn(true);
    } else if (arg == "--a11y-editor-pages" && i + 1 < argc) {  // K-475: the same with every page, tab and mode opened
      a11yeditors::start(app, argv[++i], true);
    } else if (arg == "--a11y-dump" && i + 1 < argc) {  // K-475 A6: the accessibility tree of the last frame (TSV)
      a11ytree::setDump(argv[++i]);
    } else if (arg == "--align-audit" && i + 1 < argc) {  // J-128: alignment check of every window on the last frame (TSV)
      devAlignAudit = argv[++i];
    } else if (arg == "--light-audit" && i + 2 < argc) {  // K-457: every editor and every page in Light, dark regions fail
      browserui::beginAuditMode(app, argv[++i]);
      browserui::setLightAudit(argv[++i]);
      auditStillClock = true;
    } else if (arg == "--binding-crawl") {  // J-92: --layout-audit also clicks through every editor (param_bindings.tsv)
      browserui::setBindingCrawl(true);
    } else if (arg == "--make-thumbs") {  // render every built-in editor into <config>/thumbs (plugin picker)
      browserui::beginThumbMode(app);
    } else if (arg == "--make-thumb" && i + 1 < argc) {
      browserui::beginThumbMode(app, argv[++i]);
    } else if (arg == "--picker") {  // dev check: plugin picker open
      browserui::togglePluginPicker();
    } else if (arg == "--browser-search" && i + 1 < argc) {
      app.browserSearch = argv[++i];
    } else if (arg == "--plugin-window-keys") {  // J-66 dev check: Space typed into the plugin's interface
      setPluginWindowDevKeys(true);
    } else if (arg == "--cpu-report" && i + 1 < argc) {  // K-142: idle CPU report (CpuReport.h), then quit discarding changes
      cpuReport.seconds = std::max(0.0, std::atof(argv[++i]));
    } else if (arg == "--cpu-report-out" && i + 1 < argc) {
      cpuReport.out = argv[++i];
    } else if (arg == "--cpu-settle" && i + 1 < argc) {
      cpuReport.settle = std::max(0.0, std::atof(argv[++i]));
    } else if (arg == "--cpu-states" && i + 1 < argc) {
      if (!cpureport::parseStates(argv[++i], cpuReport.states)) {
        std::fprintf(stderr, "--cpu-states: a list of visible, unfocused, minimised, hidden (recording visible)\n");
        cpuReport.states = {"visible"};
      }
    } else {
      nextPart = true;
    }
    }  // (end of this part)
    if (nextPart) {
    nextPart = false;
    if (arg == "--frame-stats") {  // J-66: frame rate, frame time parts, CPU, plugin interface draws (stderr, each second)
      fstats::enable(true);
      setPluginWindowDrawStats(true);
    } else if (arg == "--hosted-editor") {
      devHostedEditor = true;
      setPluginWindowLog(true);
    } else if (arg == "--plugin-panel" && i + 1 < argc) {  // dev check: plugin window settings unfolded on page N
      setPluginWindowPanel(std::atoi(argv[++i]));
    } else if (arg == "--save-at" && i + 1 < argc) {  // dev check: save the project at frame 3
      devSaveAt = argv[++i];
    } else if (arg == "--save-at-exit" && i + 1 < argc) {  // dev check: save the project when the run ends
      devSaveAtExit = argv[++i];
    } else if (arg == "--plugin-window-action" && i + 1 < argc) {  // dev check: press a plugin window bar button
      setPluginWindowDevAction(argv[++i]);
    } else if (arg == "--plugin-window-cycle" && i + 1 < argc) {
      devWindowCycle = std::atoi(argv[++i]);
    } else if (arg == "--dev-sandbox" && i + 2 < argc) {  // dev check: "Run in sandbox" for a hosted type (before --plugin)
      const std::string type = argv[++i];
      host::setRunInSandbox(type, std::atoi(argv[++i]) != 0);
    } else if (arg == "--plugin-window-resize" && i + 1 < argc) {  // dev check: drag plugin windows to WxH
      int rw = 0, rh = 0;
      if (std::sscanf(argv[++i], "%dx%d", &rw, &rh) == 2) setPluginWindowDevResize(rw, rh);
    } else if (arg == "--live") {  // dev check: live mode, first live clip of every track launched (frame 3)
      devLive = true;
    } else if (arg == "--no-ui-sounds") {  // J-48: handled before the audio device opens
    } else if (arg == "--lang" && i + 1 < argc) {  // J-55 dev check: interface language for this run only (not saved)
      i18n::setLanguage(argv[++i], app.languageDir());
    } else if (arg == "--gallery" && i + 1 < argc) {  // J-129 dev: element gallery of a look ("graphite", "lumen:2", ...)
      std::string g = argv[++i];
      const size_t colon = g.find(':');
      if (colon != std::string::npos) devGalleryPage = std::atoi(g.c_str() + colon + 1), g.resize(colon);
      look::Dir d{};
      if (look::parseDir(g.c_str(), d)) devGallery = static_cast<int>(d);
    } else if (arg == "--look" && i + 1 < argc) {  // J-129 dev: draw the shared elements in a candidate look
      look::Dir d{};
      if (look::parseDir(argv[++i], d)) ui::forceControlStyle(d);
    } else if (arg == "--light") {
      theme::apply(false);
      devLight = true;
    } else if (arg == "--ui-scale" && i + 1 < argc) {
      devUiScale = std::clamp(static_cast<float>(std::atof(argv[++i])), 0.75f, 2.0f);
    } else if (arg == "--scale" && i + 1 < argc) {
      shotScale = std::clamp(static_cast<float>(std::atof(argv[++i])), 0.5f, 4.0f);
    } else if (arg == "--no-update-check") {  // J-89
      updateOpts.disabled = true;
    } else if (arg == "--fake-update" && i + 1 < argc) {  // J-89 dev check: a made-up newer release is offered (no network)
      updateOpts.fakeVersion = argv[++i];
    } else if (arg == "--crash-recover" && i + 1 < argc) {  // K-39: restart from the crash pop-up
      crashui::recoverFrom(app, argv[++i]);
    } else if (arg == "--hidden") {
      // J-78: read before the window is created (see startHidden)
      // K-45: scripted runs leave the default cache alone (their own has GRIDLINE_CACHE_DIR).
      if (!std::getenv("GRIDLINE_CACHE_DIR")) cacheui::skipStartupSweep();
      sysmenu::setHiddenRun(true);  // K-112: a scripted run never takes over the desktop's menu bar
    } else if ((gl::remotefs::isRemote(arg) || gl::safefs::exists(arg)) && !onlyPaths) {
      // Options after the project (--chan, --fx, --edit, --plugin) act on it: it loads now (J-167).
      argProject = app.openProject(arg) || argProject;
      app.finishProjectLoad();
    }
    }  // (end of the last part)
  }
  cpureport::configure(cpuReport);
  if (devLauncher >= 0) {  // J-141: with a project argument, that project stays open behind it
    app.finishProjectLoad();  // J-167: (opened before the launcher shows over it)
    launcherui::setView(devLauncher);
    if (devLauncherCollabDemo) gl::collabui::startLauncherDemo(app, (std::filesystem::path(app.configDir()) / "launcher-collab-demo").string());
    if (argProject) app.home.showHome(app.now);
    else app.home.showAtStartup(app.now);
  }
  int frameNo = 0;
  int liveFrames = 0;  // J-48: frames drawn (startup sound after the third)
  workspace::Rect rackPlacement;  // floating rack rectangle of the default layout (screen coordinates)
  bool placeRack = false;
  if (!profilePath.empty()) {
    // Profiling: no vsync wait, the measured frames come after the warm-up.
    prof::enable(true);
    prof::setWarmup(profileWarmup);
    SDL_GL_SetSwapInterval(0);
  }
  splash(1.0f, "Ready");
  perfreport::note("splash_frames", static_cast<double>(splashFrames));  // K-471 P6
  // New or changed plugins are scanned in the background, each in a child
  // process (screenshot, profile, hidden/test runs and GRIDLINE_NO_PLUGIN_SCAN skip it).
  if (shotPath.empty() && profilePath.empty() && !startHidden && !std::getenv("GRIDLINE_NO_PLUGIN_SCAN") && !host::safemode::on())  // K-473
    host::startScan(host::selfExecutablePath());
  const PluginTarget devEditorTarget = app.fxEditor.first != kNoId ? PluginTarget{app.fxEditor.first, app.fxEditor.second}
                                                                   : PluginTarget{app.settingsChannel, -1};

  // ---- become the main window ----
  {
    place::SavedMain savedMain;
    place::MainWindowPlan plan = planMainWindowNow(app.settings, devLayoutPreset, forcedSize, SDL_GetWindowDisplayIndex(window), savedMain);
    // A hidden run never maximises a window it does not show; it still saves it as maximised.
    const bool maximize = plan.maximize && !startHidden;
    if (plan.restored || plan.maximize) viewports::mainWindowRestored(savedMain.w, savedMain.h, savedMain.maximized, savedMain.fullscreen, plan.maximize && !maximize);
    if (startHidden && (plan.restored || plan.maximize))
      std::printf("mainwin plan: %dx%d at %d,%d display %d maximize %d (saved %dx%d max %d full %d)\n", plan.w, plan.h, plan.x, plan.y, plan.display,
                  plan.maximize ? 1 : 0, savedMain.w, savedMain.h, savedMain.maximized ? 1 : 0, savedMain.fullscreen ? 1 : 0);
    if (browserui::thumbMode() && !shotPath.empty() && forcedSize.first > 0) SDL_HideWindow(window);  // background thumbnail run
    // GitHub issue #33: macOS and Windows turn the splash into the main window here; on X11 and
    // Wayland the window has been the main window since it was first mapped (MainWindowRole.h).
    winrole::becomeMain(window, {plan.w, plan.h, plan.x, plan.y, maximize});
  }

  // Screenshots with an explicit size render off-screen at exactly that size
  // (the OS may clamp a real window to the display). K-153: so do hidden runs with a size on Wayland,
  // where a window that is never shown keeps the size it was created with (the splash's) whatever
  // it is resized to, and scripted pictures and pixel checks would read that.
  OffscreenTarget offscreen;
  const char* driverNow = SDL_GetCurrentVideoDriver();
  const bool onWaylandDriver = driverNow && std::strcmp(driverNow, "wayland") == 0;  // K-324: endMainFrame
  const bool hiddenOnWayland = startHidden && onWaylandDriver;
  // That stand-in for the window is the size the window would be: never under the main window's
  // minimum, which the window keeps everywhere else (a smaller --size gets the minimum, as on X11,
  // macOS and Windows). Pictures keep the exact size asked for.
  if (hiddenOnWayland && shotPath.empty() && profilePath.empty() && forcedSize.first > 0)
    forcedSize = {std::max(forcedSize.first, winrole::kMainMinW), std::max(forcedSize.second, winrole::kMainMinH)};
  const bool useOffscreen = (!shotPath.empty() || !profilePath.empty() || hiddenOnWayland) && forcedSize.first > 0 &&
                            offscreen.create(static_cast<int>(static_cast<float>(forcedSize.first) * shotScale),
                                             static_cast<int>(static_cast<float>(forcedSize.second) * shotScale));
  // J-91: the system's interface scale (core/UiScale.h): the desktop's own
  // scale setting, never the panel's physical pixel density.
  float autoDpi = 1.0f;
  {
    const uiscale::Inputs si = scaleInputs(window, true);
    // Off-screen runs (tests, screenshots at a given size) lay out the same on every machine.
    autoDpi = useOffscreen ? 1.0f : uiscale::systemScale(si);
    uiscale::setDetected(uiscale::systemScale(si));
    if (uiscale::systemScale(si) != 1.0f)
      std::fprintf(stderr, "[ui-scale] system scale %.2f (%s)\n", static_cast<double>(uiscale::systemScale(si)), uiscale::systemScaleSource(si).c_str());
  }
  ImU32 lastScaledEvent = 0;
  // J-66 (macOS): no blocking vsync swap; the frame clock waits for the
  // display inside the Cocoa run loop, where hosted plugin interfaces live.
  host::native::Window mainNative;
  {
    SDL_SysWMinfo wm;
    SDL_VERSION(&wm.version);
#if defined(__APPLE__)
    if (SDL_GetWindowWMInfo(window, &wm) && wm.subsystem == SDL_SYSWM_COCOA) mainNative.handle = static_cast<void*>(wm.info.cocoa.window);
#elif defined(_WIN32)
    if (SDL_GetWindowWMInfo(window, &wm) && wm.subsystem == SDL_SYSWM_WINDOWS) mainNative.handle = static_cast<void*>(wm.info.win.window);
#endif
  }
  // J-111g: collaborators' cursors are drawn the size of this computer's pointer
  // (host/ui/NativeView.h pointerSize; X11 reads the main window's display).
  host::native::Window pointerNative = mainNative;
#if defined(SDL_VIDEO_DRIVER_X11) && !defined(__APPLE__) && !defined(_WIN32)
  {
    SDL_SysWMinfo wm;
    SDL_VERSION(&wm.version);
    if (SDL_GetWindowWMInfo(window, &wm) && wm.subsystem == SDL_SYSWM_X11) {
      pointerNative.display = static_cast<void*>(wm.info.x11.display);
      pointerNative.handle = reinterpret_cast<void*>(static_cast<uintptr_t>(wm.info.x11.window));
    }
  }
#endif
  host::native::PointerSize pointerSize;
  double pointerAt = -1;
  if (mainNative.valid() && !xdrop::native::install(mainNative.handle))  // J-75: hover, promises, links (macOS)
    std::fprintf(stderr, "[drop] native drop target unavailable; using SDL drop events\n");
  gGestureMainWindow = window;
  if (mainNative.valid() && !startHidden) gesture::native::install(mainNative.handle, &wakeUiLoop, &gestureWindowOffset);  // K-410
#ifdef __linux__
  // K-410 part 2: Wayland and X11 (XInput 2.4) pinch, into the gesture bus. Installed while Trackpad gestures is
  // on (GitHub #97: with it off, the window's X input selection is never touched); turned on later, it installs then.
  bool linuxGesturesInstalled = false;
  auto installLinuxGestures = [&] {
    if (linuxGesturesInstalled || startHidden || !app.settings.getBool("input.trackpadGestures")) return;
    linuxGesturesInstalled = true;
    linuxgestures::installNative(window, &wakeUiLoop);
  };
  installLinuxGestures();
#endif
  {  // J-89: update check once the window is up; automated runs never touch the network
    updateOpts.hidden = startHidden;
    updateOpts.disabled = updateOpts.disabled || update::disabledByEnvironment();
    updateOpts.automated = startHidden || !shotPath.empty() || !profilePath.empty() || browserui::thumbMode() || !devInput.empty();
    // K-459: Dear ImGui's "conflicting ID" popup and red outlines only in tests and development runs, never for users.
    idsweep::setHighlight(idsweep::highlightFor(updateOpts.automated));
    ImGui::GetIO().ConfigDebugHighlightIdConflicts = idsweep::highlight();
    updateOpts.openUrl = [](const std::string& url) { return SDL_OpenURL(url.c_str()) == 0; };
    if (startHidden)  // K-475: a hidden run (the walks press every button) says the address, as the update notice does
      updateOpts.openUrl = [](const std::string& url) { return std::printf("open url: %s\n", url.c_str()) > 0 && std::fflush(stdout) == 0; };
    collabui::setOpenUrl(updateOpts.openUrl);  // J-111e: Show in Finder / Files
    updui::start(app, updateOpts);
    suiteui::start(app, updateOpts.automated && !devSuiteQuestion);  // J-131: Gridline Suite into the plug-in folders
    urlimportui::start(updateOpts.automated);    // J-192: scripted runs never download the tools
  }
  {  // K-105: First-run setup wizard on genuine new interactive launches (never blocks automated/quiet/upgraded runs).
    if (devShowWizard) {
      setupwizard::open(app, true);
    } else if (devShowTour) {
      guidedtour::start(app, false);
    } else {
      setuptour::FirstRunInputs fri;
      fri.setupDone = app.settings.getBool("ui.setupDone");
      // Settings already on disk at start: an existing installation, never a first run (ui.layoutChosen
      // is only written when a layout was picked explicitly).
      fri.layoutChosen = app.settings.getBool("ui.layoutChosen") || !app.freshInstall();
      fri.plainLaunch = plainLaunchAtStart;
      fri.hidden = startHidden;
      fri.quietWindows = quiet::on();
      fri.automated = updateOpts.automated || !devMenu.empty() || devOptions;
      fri.embedded = app.embedded;
      fri.hasPluginArg = hasPluginArg;
      if (setuptour::shouldShowFirstRunWizard(fri)) setupwizard::open(app, true);
    }
  }
  // K-475 A3: the desktop asks for high contrast: offered once in a notice (--dev-a11y-offer: shown in a scripted run too).
  a11yui::offerHighContrast(app, !devA11yOffer && (updateOpts.automated || !devMenu.empty() || devOptions));
  if (gVideoFps > 0) {
    fixedDt = 1.0 / gVideoFps;
    SDL_GL_SetSwapInterval(0);
  }
  browserui::setAuditStillAtlas(auditStillClock && fixedDt > 0 && gVideoFps <= 0);  // G5 (b)
  audit::stillPictures = auditStillClock && fixedDt > 0 && gVideoFps <= 0;
  // GSF A2: a picture taken with --fixed-dt repeats pixel for pixel: the app's clock (notices fade by it) counts frames and
  // no load measured in this run is shown. A video export is no picture run: it keeps its own clock and shows its loads.
  const bool stillPicture = fixedDt > 0 && gVideoFps <= 0 && !shotPath.empty();
  AudioEngine::setStillCpu(stillPicture);
  const bool frameClock = gVideoFps == 0 && profilePath.empty() && mainNative.valid() && !std::getenv("GRIDLINE_VSYNC_SWAP") && host::native::frameClockStart(mainNative);
  if (frameClock) SDL_GL_SetSwapInterval(0);
  // 0.7.8 (X11) + 0.7.9 (Wayland): SDL older than 2.0.16 (Debian 11, the Chromebook's Linux) has
  // no sleeping wait: SDL_WaitEventTimeout looks for events every few milliseconds, most of an
  // idle interface thread's time (0.7 to 0.9 % of a core hidden). There the idle wait sleeps on
  // SDL's own X11 or Wayland display fd instead (NativeView.h displaySleep).
  // GRIDLINE_DISPLAY_WAIT=1 uses it with any SDL, 0 never.
  bool displayWait = false;
#if !defined(__APPLE__) && !defined(_WIN32)
  if (!frameClock) {
    SDL_version sv;
    SDL_GetVersion(&sv);
    const char* dw = std::getenv("GRIDLINE_DISPLAY_WAIT");
    const bool want = dw ? std::strcmp(dw, "0") != 0 : SDL_VERSIONNUM(sv.major, sv.minor, sv.patch) < SDL_VERSIONNUM(2, 0, 16);
    if (want) {
#if defined(SDL_VIDEO_DRIVER_X11)
      if (pointerNative.display) displayWait = host::native::displayWaitStart(pointerNative.display);
#endif
#if defined(SDL_VIDEO_DRIVER_WAYLAND)
      if (!displayWait) {
        SDL_SysWMinfo wm;
        SDL_VERSION(&wm.version);
        if (SDL_GetWindowWMInfo(window, &wm) && wm.subsystem == SDL_SYSWM_WAYLAND && wm.info.wl.display)
          displayWait = host::native::displayWaitStartWayland(static_cast<void*>(wm.info.wl.display));
      }
#endif
    }
  }
#endif
  // The saved layout, read now that the main window is where it will be (J-113: detached
  // windows are saved relative to it), then saved there on exit.
  viewports::setVirtualMonitors(useOffscreen);
  // K-79: the layout preset (Settings > Interface > Layout) decides which layout file is read;
  // Studio keeps layout.ini. --layout shows another one for this run without saving anything.
  layout::Preset layoutPreset = layout::shown(app.settings);
  if (!devLayoutPreset.empty()) {
    layoutPreset = layout::fromId(devLayoutPreset);
    layoutui::setDevOverride(layoutPreset);
    layoutui::applyKeyProfile(app);
    theme::applyFromSettings(app.settings);
    if (devLight) theme::apply(false);
  }
  layoutui::setActive(layoutPreset);
  if (app.showAbout) {  // K-329: --show about opens the About people get from the Help menu (the Tracker's own there)
    app.showAbout = false;
    trackerview::openAbout(app);
  }
  iniPath = (fs::path(app.configDir()) / layoutui::iniFile(app, layoutPreset)).string();
  firstRun = !gl::safefs::existsAt(iniPath);
  bool layoutRebuild = false;  // K-79: a preset switch found no saved layout file
  bool layoutRebuildKeep = false;  // ... and the windows open before the switch stay open
  ImGui::LoadIniSettingsFromDisk(iniPath.c_str());
  // K-537: no Gridline window folds to its title bar; a layout saved by an older build with one folded (a double-click on
  // its title did it: every channel's settings then opened as an unresizable bar) opens it whole.
  for (ImGuiWindowSettings* ws = ImGui::GetCurrentContext()->SettingsWindows.begin(); ws; ws = ImGui::GetCurrentContext()->SettingsWindows.next_chunk(ws))
    ws->Collapsed = false;
  // Automated runs and the dev options (--show mixer rebuilds the layout around one panel) read the
  // saved layout but never write it back: a test run must not leave its layout in the user's own.
  // (GRIDLINE_SAVE_LAYOUT=1: tests of the saved layout itself, in their own config folder.)
  const bool keepSavedLayout = (devOptions || updateOpts.automated) && !std::getenv("GRIDLINE_SAVE_LAYOUT");
  io.IniFilename = keepSavedLayout ? nullptr : iniPath.c_str();
  if (keepSavedLayout) std::fprintf(stderr, "layout: %s is read, not saved (a run with options)\n", iniPath.c_str());
  // K-297 (round 7): a start with the layout's dock file opens it as it was left. A region shell
  // (Clips, Smooth, the Tracker) is built again from the person's region state (the splits kept in
  // the settings) with the panes that were open; it came back with no regions, the windows of a new
  // project floating over the tracks. Studio's dock file holds its arrangement: its open windows
  // come back here.
  bool restorePanesAtStart = !firstRun;
  if (!firstRun) {
    if (layoutui::shellBuilt(app, layoutPreset)) layoutRebuild = true;
    else layoutui::restorePanes(app, layoutPreset);
  }

  std::map<SDL_Scancode, HeldNote> held;
  std::string lastTitle;
  bool running = true;
  // K-327: a --frames run is non-interactive: it ends after its frames whatever the song's state, with
  // no "save changes?" prompt and nothing saved (a note says unsaved changes were discarded). A
  // screenshot or profile run ends on its frame as before; any other --frames run once it has drawn N
  // frames, and a --dev-input script's run only once its last line has run too (its frame numbers
  // count, so a script running past N still ends with its own "quit"). --dev-input-live sessions
  // are driven from outside and never end on a frame count.
  bool framesEnded = false;
  int plainFrames = 0;
  // A script's pointer is its own, not the system's (K-559: but for a scripted run whose pointer the test moves on its X server).
  const bool realPointer = devInput.empty() || std::getenv("GRIDLINE_DEV_REAL_POINTER") != nullptr;
  int devInputLastFrame = 0;
  for (const DevInputLine& l : devInput) devInputLastFrame = std::max(devInputLastFrame, l.frame);
  // K-106: a hidden (development) run ends on SIGTERM at once, whatever it waits for (a script's
  // "waitfor", a save question nobody can answer); SDL's own handler would only ask to quit.
  static volatile std::sig_atomic_t termAsked = 0;
  if (startHidden) std::signal(SIGTERM, [](int) { termAsked = 1; });
  Uint64 t0 = SDL_GetPerformanceCounter();
  // One complete frame after the events: tick, interface, render and swap of every window. The
  // main loop draws it after each event pump; J-116: SDL's event watch also draws it from inside
  // a pump the window system blocks while a window is resized (`live`, see LiveResize.h).
  int crashForceCount = 0;
  float lastUiScale = 1.0f;  // the failing-interface pop-up draws at the same size
  bool crashTestDirty = hiddenRun && std::getenv("GRIDLINE_CRASH_TEST_DIRTY") != nullptr;
  const char* graphicsLost = nullptr;  // K-47: why, until it is dealt with
  long long reportGlCpu = 0;  // the CPU report's share of a turn's frame inside the OpenGL calls (drawing and presenting it)
  auto frame = [&](bool live) {
    const Document::FrameScope keepReplaced(app.doc);  // an edit from inside a menu's loop leaves what the frame still reads
    const Uint64 frameStart = SDL_GetPerformanceCounter();  // K-71: "scan state"
    const long long frameCpu0 = devSwitchCheck ? prof::threadCpuNow() : 0;  // K-112: the switch frame's own CPU time
    static const bool gsfCycle = std::getenv("GRIDLINE_DEV_GSF_CYCLE") != nullptr;  // K-482: naming on / idle / off, frame by frame
    if (gsfCycle) gsf::live::devCycleMode(frameNo % 3);
    const double frameCpuStart = devThreadCpuMs();          // K-192
    liveresize::frameBegin(live);
    uint64_t statT = 0;
    // J-109: Gridline lost focus (another application, a plugin window, a key released
    // over another window): no key-up will come, so every note held from the interface
    // ends now (typed keys, clicked keys, pads). J-113: not when the focus only moved
    // between the main window and a detached one.
    if (viewports::takeAppFocusLost()) {
      if (draglog::on()) draglog::note("the app lost the focus");
      releaseTypedNotes(app, held);
      app.engine.releaseLiveNotes();
      // 0.7.8: a mouse button held meanwhile keeps its drag (the focus loss is kept from ImGui until
      // the release, below), but an on-screen keyboard's key stays silent until the button is let go.
      keyglide::silenceHeld();
      // K-175: the modifiers' key-ups went to the other application too: none counts as held now
      // (Caps Lock and Num Lock stay as they are).
      SDL_SetModState(static_cast<SDL_Keymod>(SDL_GetModState() & (KMOD_NUM | KMOD_CAPS | KMOD_MODE)));
    }
    xdragui::pump(app);  // J-75: drags from other applications
    if (termAsked) {
      std::printf("close request: SIGTERM, quit\n"), std::fflush(stdout);
      termAsked = 0;
      running = false;
    }
    if (app.quitRequested && app.stopsAssistant()) app.quitRequested = false;  // K-483: closing is the user's to do
    if (app.assistantFrames > 0) --app.assistantFrames;
    if (app.quitRequested) {
      app.quitRequested = false;
      if (gDevQuitDiscard) app.doc.markSaved();  // N59-08 (see "quit discard")
      app.cancelProjectLoad();  // J-167: quitting while a project loads: the load stops, the open project is the one asked about
      app.guardUnsaved([&running]() { running = false; });
    }
    pollAsio(app);  // K-6: driver resets, latency changes, the control panel
    pollWasapi(app);  // K-95: endpoint invalidation -> automatic fallback
    pollJack(app);  // K-357: JACK / PipeWire server events, port aliases, links and retry worker
    armInputCheck(app);  // GitHub #89: a track just armed with no input device chosen opens the default one
    if (gDevice && SDL_GetAudioDeviceStatus(gDevice) == SDL_AUDIO_STOPPED) app.audioDeviceOpen = false;  // K-547: unplugged
    if (app.audioReopen) {
      app.audioReopen = false;
      openAudio(app);
    }
    if (!app.typingKeyboard && app.typing.anyHeld()) releaseTypedNotes(app, held);

    double now = static_cast<double>(SDL_GetPerformanceCounter() - t0) / static_cast<double>(SDL_GetPerformanceFrequency());
    if (gVideoFps > 0) now = static_cast<double>(gVideoFrames) / gVideoFps;
    // (K-534 dev: GRIDLINE_DEV_STILL with --fixed-dt: the app's clock counts frames too, as a video export's
    // does, so time-driven animations and readouts repeat byte for byte in test pictures; GSF A2: and any --fixed-dt picture run)
    if (static const bool stillClock = std::getenv("GRIDLINE_DEV_STILL") != nullptr; (stillClock || auditStillClock || stillPicture) && fixedDt > 0 && gVideoFps <= 0) {
      static long long stillFrames = 0;
      now = static_cast<double>(stillFrames++) * fixedDt;
    }
    {
      prof::Scope ps("tick");
      fstats::Timer ft(fstats::Tick);
      app.tick(now);
      collabui::frame(app, now);  // J-111: network, collaborators' edits, saving
      araui::frame(app, now);  // K-91: ARA 2 documents, their archives, the plug-ins' windows
      pumpHostedPlugins(app);
      macroui::frame(app);  // K-245: a macro learning takes the next moved control
      versionsui::frame(app);  // K-472 V2: versions while the project changes
      crashui::frame(app);  // K-39: the recovery copy
      app.processMidi();
      app.followSelection();        // K-234
      if (static bool dataFolderTold = false; !dataFolderTold) {  // K-265: once a run
        dataFolderTold = true;
        if (const auto& df = platform::dataFolder(); df.missing)
          app.notify("The data folder " + df.wanted + " is not there (an unplugged drive?): Gridline uses the default folders for now.", true);
      }
      app.processAudioRecording();  // J-8

    }
    app.engine.setMetronome(app.metronome);
    app.engine.setReturnToSeek(menuparity::returnsToSeek(app));  // J-49 (GitHub #92: Smooth's own choice too)
    app.engine.setStopAtEnd(app.settings.getBool("transport.stopAtEnd"));        // K-415
    gDevLastHint = app.hint;
    gsf::live::noteHoverHint(app.hint);  // K-482 H2: a hover sweep records the hint by the hovered element's path
    app.hint.clear();
    statT = fstats::stamp();
    // Interface scale: the UI is laid out in logical pixels on a virtual display
    // of window/scale and rendered at the real framebuffer density, so every
    // window (including fixed-size editors) scales as one and stays sharp.
    int winW, winH, fbW, fbH;
    SDL_GetWindowSize(window, &winW, &winH);
    SDL_GL_GetDrawableSize(window, &fbW, &fbH);
    if (useOffscreen && resizeTo.first > 0 && frameNo == shotFrames / 2) {
      forcedSize = resizeTo;
      offscreen.create(static_cast<int>(static_cast<float>(forcedSize.first) * shotScale),
                       static_cast<int>(static_cast<float>(forcedSize.second) * shotScale));
    }
    if (useOffscreen) {
      winW = forcedSize.first;
      winH = forcedSize.second;
      fbW = offscreen.w;
      fbH = offscreen.h;
    }
    // The user's interface scale, times the system's unless turned off (J-91); --ui-scale is exact.
    const float uiScale = devUiScale > 0 ? uiscale::effectiveScale(devUiScale, false, 1.0f, winW, winH)
                                         : uiscale::effectiveScale(app.settings.getNumber("ui.scale"), app.settings.getBool("ui.scaleAuto"), autoDpi, winW, winH);

    lastUiScale = uiScale;
    endlessdrag::newFrame(uiScale);  // GitHub #93: a drag no field held last frame lets go of the pointer
    // K-35: the plugin windows' bars follow the scale asked for; the limit above is this window's size.
    setPluginWindowUiScale(devUiScale > 0 ? uiscale::effectiveScale(devUiScale, false, 1.0f, 0, 0)
                                          : uiscale::effectiveScale(app.settings.getNumber("ui.scale"), app.settings.getBool("ui.scaleAuto"), autoDpi, 0, 0));
    viewports::setAllowed(app.settings.getBool("ui.detachWindows"));
    glrecovery::ensureMainCurrent(window, gl);  // K-511: the frame is drawn in Gridline's own context
    ImGui_ImplOpenGL3_NewFrame();
    {
      ImGuiContext& gx = *ImGui::GetCurrentContext();
      const int queuedBefore = gx.InputEventsQueue.Size;
      ImGui_ImplSDL2_NewFrame();
      // A scripted run (--dev-input): the pointer is only where the script or its SDL events put it. The
      // backend's fallback (the system pointer, when the window has focus but the pointer is not over it:
      // a hidden window under X11) would move it each frame to wherever the X server's pointer happens to be.
      if ((!realPointer || a11yeditors::pages()) && !xdragui::active())
        for (int i = gx.InputEventsQueue.Size - 1; i >= queuedBefore; --i)
          if (gx.InputEventsQueue[i].Type == ImGuiInputEventType_MousePos) gx.InputEventsQueue.erase(gx.InputEventsQueue.Data + i);
    }
    if (winW > 0 && winH > 0) viewports::beginFrame(uiScale, ImVec2(static_cast<float>(winW) / uiScale, static_cast<float>(winH) / uiScale));
    xdragui::feedPointer();  // J-75: the drag position wins over the backend's pointer fallback
    if (realPointer) dragout::pump(app);  // K-559: files dragged into a plugin's own interface or another program
    if (fixedDt > 0) io.DeltaTime = static_cast<float>(fixedDt);
    else if (!devInput.empty()) io.DeltaTime = std::min(io.DeltaTime, kDevInputMaxStep);
    if (winW > 0 && winH > 0) {
      io.DisplaySize = ImVec2(static_cast<float>(winW) / uiScale, static_cast<float>(winH) / uiScale);
      io.DisplayFramebufferScale = ImVec2(static_cast<float>(fbW) / io.DisplaySize.x, static_cast<float>(fbH) / io.DisplaySize.y);
    }
    {  // queued mouse positions are in window pixels: map them to logical pixels
      ImGuiContext& g = *ImGui::GetCurrentContext();
      for (ImGuiInputEvent& e : g.InputEventsQueue) {
        if (e.EventId <= lastScaledEvent) continue;
        lastScaledEvent = e.EventId;
        if (e.Type == ImGuiInputEventType_MousePos && e.MousePos.PosX > -FLT_MAX * 0.5f) {
          e.MousePos.PosX /= uiScale;
          e.MousePos.PosY /= uiScale;
        }
      }
      if (!devInput.empty()) {
        devDragScale = uiScale;
        if (!devInputLive.empty()) {  // K-9: commands of a test harness, for the next frame
          std::error_code liveEc;
          if (fs::exists(fs::u8path(devInputLive), liveEc)) {
            for (DevInputLine& l : loadDevInput(devInputLive)) {
              l.frame = frameNo + 1;
              devInput.push_back(std::move(l));
            }
            fs::remove(fs::u8path(devInputLive), liveEc);
          }
        }
        devstress::frame(app);  // a seeded stress run, if one was asked for
        // GitHub #88: a scripted frame stands for at least a frame's time (hidden runs draw them far
        // faster than real time), so a key's release from an earlier scripted frame goes on now and is
        // never paired with a press the script gives later (a press in the same frame still is).
        gKeyPairs.flush(0, gKeyReady, true);
        runDevInput(app, devInput, frameNo);
        idsweep::frame(io, frameNo);  // 0.7.8: the ID-conflict sweep's pointer (logical pixels, like the script's)
        lastScaledEvent = g.InputEventsNextEventId - 1;  // already in logical pixels
      }
      if (a11yeditors::pages()) {  // K-475: the page walk's pointer and presses, in logical pixels too
        a11yeditors::input();
        lastScaledEvent = g.InputEventsNextEventId - 1;
      }
    }
    if (gVideoFps > 0) videoClockStep(app.engine);  // K-10: after the frame's commands, so a seek holds for this frame
    if (pointerAt < 0 || now - pointerAt >= 3.0) {  // J-111g: the system pointer's size (Settings may change it)
      pointerSize = host::native::pointerSize(pointerNative);
      pointerAt = now;
    }
    collabui::setPointerSize(static_cast<float>(pointerSize.arrowH) / uiScale, pointerSize.source);
    scrollui::configure(app.settings);  // J-67: smooth scrolling / elastic edges for every ImGui scroll region
    gestureui::beginFrame(app.settings, uiScale);  // K-410: trackpad pinch, smart-zoom, 2D pan
#ifdef __linux__
    installLinuxGestures();  // (Trackpad gestures turned on in Settings)
#endif
    ui::SetWindowRubber(scrollui::params().elastic);  // J-117: the same switch for the windows' elastic boundary
    scrollui::beforeNewFrame();
    edzoomui::mapPointer();  // K-19: the pointer over a magnified plugin editor, in its design coordinates
    bool iconsDeferredThisFrame = false;
    if (layout::Preset to; layoutui::takeSwitch(&to)) {
      // K-79: another layout preset. The current arrangement is kept in its own file (a later
      // start in that layout opens it as it was left). K-284: the layout switched to always opens
      // its designed arrangement: its saved dock file and region state are dropped and the dock
      // tree and its windows are built from the layout's default, as View > Reset window layout does.
      const double switchStart = SDL_GetPerformanceCounter() / static_cast<double>(SDL_GetPerformanceFrequency());
      if (io.IniFilename) ImGui::SaveIniSettingsToDisk(io.IniFilename);
      layoutui::leaveLayout(app);  // K-112: windows a region only hid are open again
      layoutui::setActive(to);
      if (to == layout::Preset::Studio) app.showLivePads = false;  // closed there; View opens it (c080-pads-dock: a tab beside the Playlist)
      iniPath = (fs::path(app.configDir()) / layoutui::iniFile(app, to)).string();
      io.IniFilename = keepSavedLayout ? nullptr : iniPath.c_str();
      if (!keepSavedLayout) {
        std::error_code ec;
        fs::remove(fs::u8path(iniPath), ec);  // rewritten with the default arrangement
      }
      layoutui::enterLayout(app, to);  // the regions as designed (K-297: as left, when visited before in this run)
      if (!layoutui::shellBuilt(app, to))  // the new parts a region shell opened are closed here by design
        for (const layout::Item& it : layout::items())
          if (*it.window && it.home[static_cast<int>(to)].kind == layout::HomeKind::Part)
            if (bool* f = layoutui::windowOpenFlag(app, it.window)) *f = false;
      // The open project, its selection and playback stay as they are; the arrangement and the
      // layout's windows are its default ones.
      layoutRebuild = true;
      layoutRebuildKeep = false;
      layoutui::noteSwitched(ImGui::GetTime());
      // K-112: icons the new layout shows at sizes not seen yet are drawn from a size already made
      // on this frame (it is covered by the snapshot) and made exactly over the next frames.
      icons::setDeferFits(true);
      iconsDeferredThisFrame = true;
      if (devSwitchCheck) {
        prof::setTrace(true, frameNo);  // K-112: the switch frame's parts, timed (stderr), until the frame is shown
        const double ms = (SDL_GetPerformanceCounter() / static_cast<double>(SDL_GetPerformanceFrequency()) - switchStart) * 1000.0;
        std::fprintf(stderr, "[layout-switch] frame %d to %s took %.2f ms\n", frameNo, layout::id(to), ms);
        devSwitchFrame = frameNo;
      }
    }
    winframe::sync();  // K-177: the desktop title bar follows the theme (new windows, theme changes)
    if (static const char* dumpAt = std::getenv("GL_THEME_DUMP"); dumpAt && std::atoi(dumpAt) == ImGui::GetFrameCount()) {
      // K-177 tests: the palette and the colours the top bar, browser and playlist drew last frame.
      static char buf[2048];
      theme::devDump(buf, sizeof buf);
      const winframe::Look fl = winframe::lastApplied();
      std::fprintf(stderr, "THEME_DUMP frame %d %s frame.dark=%d frame.caption=#%06X frame.count=%d\n", ImGui::GetFrameCount(), buf, fl.dark ? 1 : 0,
                   static_cast<unsigned>(fl.caption), winframe::applyCount());
    }
    layoutui::beginStyleFrame(app, app.home.visible());  // K-112: the layout's sizes (Studio: nothing)
    browserui::auditAtlasBeforeFrame();  // G5 (b): a glyph atlas packed the same way every run
    {
      prof::Scope ps("newframe");
      ImGui::NewFrame();
      // Every font starts at this frame's pixel density: ImGui sets it only for the font a control pushes, so text drawn straight into a
      // draw list with another one (the Tracker's bold names) was made at 100 % and stretched at 200 %.
      for (ImFont* f : io.Fonts->Fonts)
        if (f) f->CurrentRasterizerDensity = ImGui::GetFontRasterizerDensity();
    }
    edzoomui::restorePointer();  // K-538: the pointer's exact place over a magnified editor
    keys::escapeFrameBegin();  // K-124: what Esc may meet this frame (popups, drags, text fields)
    a11ykeys::beginFrame(app), a11ykeys::claimPress();  // K-475 A4: pane keys, Tab in reading order, Esc and clicks end control focus
    a11ytree::beginFrame(app);  // K-475 A6: collect this frame's tree when something reads it
    screenreader::beginFrame();  // K-475 A7b: a screen reader's requests (focus, click, steps, values), before any window
    a11ytree::watch(app);       // K-475 A9: the transport and the history, said when they change
    helpwindow::frameBegin();  // K-482 H6: Esc in the Help window (Back, clear the search) before the dialogs' Esc
    helpcard::frameBegin();  // K-482 H5: F1 asked: the element under the pointer, from the last frame named in full
    app.runLater();  // song edits picked in menus last frame (App::later)
    snapmenu::publishMain(app.playlist.snap);  // GitHub #58: the editors' "Main" snap follows the playlist's
    publishNewColors(app);  // GitHub #74: the colour new channels and patterns take
    if (crashTestDirty && !app.doc.song().channels.empty()) {  // K-39 tests: unsaved work to recover
      crashTestDirty = false;
      app.doc.renameChannel(app.doc.song().channels[0].id, "k39-unsaved-marker");
    }
    if (!crashForce.empty() && ++crashForceCount >= crashForceFrame &&
        (crashForceSpill <= 0 || gl::recspillui::spills() >= crashForceSpill)) {  // K-39 tests only (see above)
      if (crashForce == "exception-always") throw std::runtime_error("forced repeating failure");
      const std::string k = crashForce;
      crashForce.clear();
      crash::forceForTest(k);
    }
    const bool alignFrame = !devAlignAudit.empty() && !shotPath.empty() && frameNo == shotFrames - 1;
    if (alignFrame) alignaudit::begin();  // J-128
    if (devFitHeader) hdraudit::begin();
    pointerGestureFrame(app);  // one undo step per pointer gesture, in every editor
    viewports::afterNewFrame();
    dragout::frame(app);  // K-559
    if (!noRaiseOnPress) ui::raiseOnPress();  // a press anywhere on a window brings it forward (WindowRaise.h)
    scrollui::afterNewFrame();
    collabui::beginFrame(app);  // J-111d: pointer anchors collected while the windows draw
    // K-849: the windows' own sizes, kept with the settings (once the drag is over); a changed setting is taken over.
    if (static std::string seen; ui::SyncDialogSizes(app.settings.getString("ui.dialogSizes"), seen)) app.settings.set("ui.dialogSizes", seen);
    ui::ClampTrackedWindows();  // J-91 / J-117: floating windows kept in the work area (elastic) before they are laid out
    ui::wheelFrameBegin();     // J-83: wheel routing over controls in scrolling panes
    xdragui::beginFrame(app);  // J-75: an external drag is an ImGui drag from outside
    devTraceWheel = ImVec2(io.MouseWheelH, io.MouseWheel);
    {  // splash -> main window: the workspace fades in from the splash surface over the first frames
      static int introFrame = 0;
      if (introFrame < 12 && motion::animationsOn()) {  // K-475 A1: no fade under reduced motion
        const float t = static_cast<float>(introFrame++) / 12.0f;
        ImGuiViewport* fvp = ImGui::GetMainViewport();
        ImGui::GetForegroundDrawList(fvp)->AddRectFilled(fvp->Pos, ImVec2(fvp->Pos.x + fvp->Size.x, fvp->Pos.y + fvp->Size.y),
                                                         theme::rgb(0x0B0B0B, (1.0f - t) * (1.0f - t)));
      }
    }

    // J-141: the welcome launcher replaces the project view while it shows (the project stays
    // open behind it); dialogs, settings and notifications still draw over it.
    const bool homeShown = app.home.visible();
    layoutui::regionsFrameStart(app);  // gap-1118: windows closed after last frame's layout pass close now
    if (homeShown) {
      prof::Scope ps("launcher");
      launcherui::draw(app);
    } else {
    launcherui::drawReturnFade(app);
    float topH = 0;
    {
      prof::Scope ps("topbar");
      topH = drawTopBar(app);
      topH += recordcard::drawStrip(app, topH);  // K-123: the record strip, when chosen
    }
    {  // K-237: the workspace strip (only once the layout has a second workspace)
      const ImGuiViewport* mvp = ImGui::GetMainViewport();
      topH += workspacesui::drawStrip(app, ImVec2(mvp->WorkPos.x, mvp->WorkPos.y + topH), mvp->WorkSize.x);
      // K-256: the drawer of workspace cards, under the strip while open.
      topH += workspacesui::drawDrawer(app, ImVec2(mvp->WorkPos.x, mvp->WorkPos.y + topH), mvp->WorkSize.x);
    }
    // Dock space between the top bar and the status bar.
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 dpos(vp->WorkPos.x, vp->WorkPos.y + topH), dsize(vp->WorkSize.x, vp->WorkSize.y - topH - layoutui::statusBarHeight());
    ImGui::SetNextWindowPos(dpos);
    ImGui::SetNextWindowSize(dsize);
    ImGui::SetNextWindowViewport(vp->ID);
    const float dockPad = layoutui::dockMargin();  // K-112: the layout's outer margin (Studio: 4)
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(dockPad, dockPad));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::vec(theme::pal().surface950));
    ImGui::Begin("##dockhost", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoSavedSettings);
    ImGuiID dockId = ImGui::GetID("GridlineDock");
    // J-28: saved layouts from before the current default are replaced once (K-79: per preset).
    const layout::Preset preset = layoutui::active();
    static bool builtThisRun[layout::kLayoutCount] = {};  // (a --layout run stores no version)
    const bool migrate = static_cast<int>(app.settings.getNumber(layoutui::versionKey(app, preset))) < layout::defaultVersion(preset) &&
                         !builtThisRun[static_cast<int>(preset)];
    // Dev layout options (--show mixer / playlist, --hide) ask for the default layout they adjust,
    // whatever layout.ini holds (it is read since J-113).
    static bool devLayout = devMixerOnly || devPlaylistOnly || !devHide.empty();
    layoutui::collapseRegions(app);  // gap-1118: an emptied region collapses (an opened window shows its own) this frame
    if (layoutui::takeShellRebuild()) layoutRebuild = layoutRebuildKeep = true;  // K-112: a region was shown or hidden
    // drag-1119: the item pressed when the dock tree is rebuilt (a region shown or hidden while a clip is
    // dragged) stays the pressed item. The windows docked by the rebuild are focused in turn, and focusing
    // another window let go of the pressed item: the drag stopped on the track it had reached. (Kept alive
    // too, for a window that skips a frame of drawing as it is redocked.)
    static ImGuiID rebuildHeldId = 0;
    static int rebuildHeldFrames = 0;
    static ImGuiWindow* rebuildHeldWindow = nullptr;
    bool builtNow = false;
    if (firstRun || migrate || app.resetLayout || devLayout || layoutRebuild || !ImGui::DockBuilderGetNode(dockId)) {
      prof::Scope ps("dockbuild");
      if (ImGui::GetActiveID() != 0 && ImGui::IsAnyMouseDown()) {
        ImGuiContext& g = *ImGui::GetCurrentContext();
        rebuildHeldId = g.ActiveId;
        rebuildHeldWindow = g.ActiveIdWindow ? g.ActiveIdWindow->RootWindow : nullptr;
        rebuildHeldFrames = 3;
        g.ActiveIdNoClearOnFocusLoss = true;  // (the redocked windows are focused in turn as they dock)
      }
      builtNow = true;
      devLayout = false;
      layoutRebuild = false;
      const ImVec2 inner(dsize.x - 2 * dockPad, dsize.y - 2 * dockPad);  // dock host padding
      if (app.resetLayout) app.settings.set("ui.dialogSizes", "");  // K-849: the windows' own sizes too
      if (app.resetLayout) viewports::gatherAll();  // J-113: detached windows come back too
      const bool shellLayout = layoutui::shellBuilt(app, preset);  // K-112: built from the layout's region tree
      workspace::Rect r;
      // R02-05: Reset layout brings a region layout back to its default regions (and so its windows).
      if (shellLayout && app.resetLayout) {
        layoutui::setRegionState(app, preset, layout::State{});
        layoutRebuildKeep = false;  // its default windows open, the others close (an open one would reopen its pane)
      }
      // K-256: a Studio workspace's own dock plan (its panes and floating windows) instead of the default.
      const bool fromPlan = !shellLayout && preset == layout::Preset::Studio && dockplanui::buildPending(app, dockId, inner);
      if (shellLayout) layoutui::buildShell(app, preset, dockId, inner);
      else if (!fromPlan) r = buildLayout(preset, dockId, inner, static_cast<int>(app.doc.song().channels.size()));
      rackPlacement = {dpos.x + 4 + r.x, dpos.y + 4 + r.y, r.w, r.h};
      placeRack = preset == layout::Preset::Studio && !fromPlan;  // the other presets dock the rack (a plan places it itself)
      if (!layoutui::hasDevOverride()) app.settings.set(layoutui::versionKey(app, preset), layout::defaultVersion(preset));
      builtThisRun[static_cast<int>(preset)] = true;
      firstRun = false;
      app.resetLayout = false;
      if (!layoutRebuildKeep) {
        if (shellLayout) layoutui::showShellWindows(app, preset);
        else layoutui::showPresetWindows(app, preset);
      }
      if (restorePanesAtStart && shellLayout && !migrate) layoutui::restorePanes(app, preset);
      restorePanesAtStart = false;
      layoutRebuildKeep = false;
      if (devPlaylistOnly) app.showBrowser = app.showRack = app.showPiano = app.showMixer = false;
      for (const std::string& w : devHide) {
        if (w == "rack") app.showRack = false;
        else if (w == "browser") app.showBrowser = false;
        else if (w == "mixer") app.showMixer = false;
        else if (w == "playlist") app.showPlaylist = false;
        else if (w == "piano") app.showPiano = false;
      }
      if (devMixerOnly && shellLayout) {
        // K-112c (round 37): a region-shell layout shows the mixer in its home (Clips: the mixer band
        // under the main view), the other windows where they are. Clearing the dock tree here left
        // the window empty with the arrangement floating, the mixer being closed in that layout.
        app.showMixer = true;
      } else if (devMixerOnly) {
        app.showBrowser = app.showRack = app.showPiano = app.showPlaylist = false;
        ImGui::DockBuilderRemoveNode(dockId);
        ImGui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockId, dsize);
        ImGui::DockBuilderDockWindow("Mixer", dockId);
        ImGui::DockBuilderFinish(dockId);
      }
      if (app.focusWindow.empty()) app.focusWindow = devMixerOnly ? "Mixer" : "Playlist";
    }
    {  // window/scale changed since last frame: refit the docked panels
      static ImVec2 lastDock(0, 0);
      ImVec2 avail(dsize.x - 2 * dockPad, dsize.y - 2 * dockPad);  // dock host padding
      // (Not the panes built in this frame: they have the new size already. A switch from a layout with another margin made Studio's
      // sidebar 212 px wide, 213 after a start.)
      if (!builtNow && lastDock.x > 0 && (std::fabs(avail.x - lastDock.x) > 0.5f || std::fabs(avail.y - lastDock.y) > 0.5f))
        fitDockTree(ImGui::DockBuilderGetNode(dockId), ImVec2(avail.x / lastDock.x, avail.y / lastDock.y), avail);
      lastDock = avail;
    }
    if (rebuildHeldFrames > 0) {
      --rebuildHeldFrames;
      ImGuiContext& g = *ImGui::GetCurrentContext();
      if (g.ActiveId == rebuildHeldId && ImGui::IsAnyMouseDown()) {
        ImGui::KeepAliveID(rebuildHeldId);  // (alive this frame; drawn again, the item keeps itself alive)
        g.ActiveIdNoClearOnFocusLoss = true;
        // The keys go back to the dragged window (a window docked by the rebuild was focused).
        if (rebuildHeldFrames == 0 && rebuildHeldWindow && g.ActiveIdWindow && g.ActiveIdWindow->RootWindow == rebuildHeldWindow &&
            (!g.NavWindow || g.NavWindow->RootWindow != rebuildHeldWindow)) {
          ImGui::FocusWindow(rebuildHeldWindow);
        }
      } else {
        rebuildHeldFrames = 0;
      }
      if (rebuildHeldFrames == 0) {
        rebuildHeldWindow = nullptr;
      }
    }
    layoutui::pinBands(app);  // rsz-1118: before the layout pass, so a resized frame draws the bands at their size
    {
      prof::Scope ps("dockspace");
      viewports::beginDockSpace(dockId);  // J-114: tab bars get the pop-out / dock-back button
      // clips-audit: inset panels (Clips) stand on the backdrop, so an idle divider is the backdrop too; the
      // line colour there drew a dark grey bar between the panels in Light (hover and drag still show the line).
      const bool insetGaps = layoutui::styled() && layoutui::style().panels == layout::PanelShape::Inset;
      if (insetGaps) ImGui::PushStyleColor(ImGuiCol_Border, theme::vec(theme::pal().surface950));  // (docking draws its idle dividers in Border)
      ImGui::DockSpace(dockId, ImVec2(0, 0), ImGuiDockNodeFlags_None);
      if (insetGaps) ImGui::PopStyleColor();
      viewports::endDockSpace();
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);

    hostbody::frameBegin();  // K-112: the bodies the layout parts drew last frame keep their windows closed
    {
      prof::Scope ps("browser");
      drawBrowser(app);
    }
    {
      prof::Scope ps("playlist");
      drawPlaylist(app);
    }
    // The Audio clip window (Studio's place for it; in every layout a channel's window opens there,
    // drawn whether or not the playlist is shown).
    clipeditor::drawWindow(app);
    {
      prof::Scope ps("shell");
      layoutui::shellFrame(app);  // K-112: the region shell's exclusive regions and fixed bands
      livelook::leftFrame();
      trackerChannelFrame(app);  // K-314 (A-01): the instrument window open outside the Tracker, kept through a visit there
      cycleLayoutFrame(app);  // K-314 (A-06): Studio's time selection or the Tracker's Loop block back after Smooth
      livelook::transportFrame(app);  // K-112c (N55-02, N55-04): the engine's loop range and the Arrangement's start and end
    }
    {
      prof::Scope ps("livepads");
      drawLivePads(app);
    }
    trackui::devDemo(app);  // PL-08 / RN-09 screenshot set-ups
    chopui::devDemo(app);   // PL-13 screenshot set-ups
    {
      prof::Scope ps("master");
      drawMasterPanel(app);  // RN-09
      mixcheckui::draw(app);
    }
    menutreeui::devFrame(app, frameNo);  // K-112 (dev): menu tree dumps
    livelook::devCentreFrame(app);        // K-112 (dev): the text centring report
    {
      prof::Scope ps("sysmenu");
      sysmenu::frame(app);  // K-112: the system menu bar (macOS, Linux global menu)
    }
    {
      prof::Scope ps("parts");
      layoutparts::draw(app);  // K-112: the layout parts that are open (Inspector, Library, Device chain, ...)
    }
    {
      prof::Scope ps("pianoroll");
      drawPianoRoll(app);
    }
    {
      prof::Scope ps("rack");
      // J-77: choosing PAT shows the rack: a closed rack reopens where it was, an open one comes to the
      // front (not moved; the keyboard focus stays where it is, e.g. in a text field).
      const RackReveal::Action reveal = app.rackReveal.step(app.engine.mode(), app.showRack);
      if (reveal == RackReveal::Action::Show && !trackerview::shown()) app.showRack = true;  // K-106: not over the tracker's pattern page
      if (placeRack && app.showRack) ImGui::SetNextWindowDockID(0, ImGuiCond_Always);  // default layout: the rack floats
      rackDevBefore(app, frameNo);  // J-84 dev check (--rack)
      drawChannelRack(app);
      if (reveal != RackReveal::Action::None)
        if (ImGuiWindow* rw = ImGui::FindWindowByName("Channel rack")) {
          if (rw->DockIsActive && rw->DockNode) {
            if (rw->DockNode->TabBar) rw->DockNode->TabBar->NextSelectedTabId = rw->TabId;  // docked: its tab comes forward
          } else {
            ImGui::BringWindowToDisplayFront(rw);
          }
        }
      if (placeRack && app.showRack) {  // ... over the playlist's left part (once the window exists)
        if (ImGuiWindow* rw = ImGui::FindWindowByName("Channel rack")) {
          ImGui::SetWindowPos(rw, ImVec2(rackPlacement.x, rackPlacement.y), ImGuiCond_Always);
          ImGui::SetWindowSize(rw, ImVec2(rackPlacement.w, rackPlacement.h), ImGuiCond_Always);
          placeRack = false;
        }
      }
      rackDevAfter(app, frameNo);
    }
    {
      prof::Scope ps("mixer");
      stageui::sync(app);  // the Stage asked for elsewhere: the mixer shows it
      drawMixer(app);
      lfoui::drawBoard(app);   // K-247: the LFO board (a tab beside the mixer in Studio)
      lfoui::drawDetail(app);
    }
    {
      prof::Scope ps("plugin_editors");
      drawChannelSettings(app);
      drawEffectEditor(app);
      packs::drawWindows(app);  // pack-owned windows (audio editor) and their background work
      gsf::devDemoDraw(app);  // dev (GSF G1): the "gsfdemo" controls window
      gsf::devLayoutDraw(app);  // dev (GSF G5): the "gsfdemo layout" window
    }
    }  // J-141: !homeShown
    {
      prof::Scope ps("dialogs");
      drawAutomationEditor(app);
      drawDialogs(app);
      browserui::drawPluginPicker(app);
      cmdpalette::draw(app);  // K-93: over the windows and dialogs, under collaboration and load pop-ups
      {
        static const bool gamepadStarted = (gamepadui::init(app, startHidden), true);  // K-199: SDL's controllers, once
        (void)gamepadStarted;
      }
      gamepadui::draw(app);   // K-199: controller commands and the command pad (only while open)
      collabui::draw(app);  // J-111
      projloadui::draw(app);  // J-167: last, at the root level (it replaces any popup open when a load starts)
      crashui::draw(app);     // K-39: a failure's pop-up goes over everything
    }
    browserui::thumbDraw(app);
    if (!devMenu.empty()) drawDevMenu(app, devMenu);
    else if (!devMenuShown().empty()) drawDevMenu(app, devMenuShown());  // K-459: "devmenu <name>"
    if (!devFocus.empty() && frameNo == 3) app.focusWindow = devFocus;
    for (const auto& [f, id] : devSwitches)
      if (frameNo == f) layoutui::choose(app, layout::fromId(id), layout::linkedFromSettings(app.settings));
    if (frameNo == 3)
      for (const std::string& w : devPanes) {  // K-79: screenshots of the presets' panes
        if (w == "mixer") app.showMixer = true;
        else if (w == "stage") stageui::setView(app, true);
        else if (w == "piano") app.showPiano = true;
        else if (w == "rack") app.showRack = true;
        else if (w == "history") app.showHistory = true;
        else if (w == "browser") app.showBrowser = true;  // K-289: Smooth starts with it closed
        else if (w == "pads") layoutui::toggleMainView(app);
        else if (w == "settings" && !app.doc.song().channels.empty()) app.settingsChannel = app.doc.song().channels.front().id;
        else if (w == "launcher-layout") launcherui::openLayoutChooser();
      }
    if (devHostedEditor && frameNo == 3) openHostedEditor(app, devEditorTarget);
    if (devWindowCycle > 0 && frameNo >= 10 && frameNo % 10 == 0 && frameNo / 10 <= 2 * devWindowCycle) {
      togglePluginWindow(app, devEditorTarget);  // channel button / slot click
      std::fprintf(stderr, "[plugin-window] toggled: %s\n", hostedEditorOpen(devEditorTarget) ? "open" : "closed");
    }
    if (devAutoEdit && frameNo == 2) devAutomationEditor(app, devAutoEdit);
    if (!devCollabDemo.empty() && frameNo == 2) {  // J-111
      gl::collabui::startDemo(app, (std::filesystem::path(app.configDir()) / "collab-demo").string(), devCollabDemo == "collab-cursors" || devCollabDemo == "collab-demo-panel");
      if (devCollabDemo == "collab-review") app.showSyncReview = true;
      if (devCollabDemo == "collab-demo-panel") app.showCollab = true;
    }
    if (devExport && frameNo == 2) {
      if (devExport == 1) gl::exportui::openRender(app, gl::exportui::Preset::Stems);
      if (devExport == 2) gl::exportui::openRender(app, gl::exportui::Preset::PatternReplace);
      if (devExport == 3) {
        app.doc.editSong("dev: missing samples", [](gl::Song& s) {
          const char* paths[] = {"C:/Samples/Drums/Kick 03.wav", "/Volumes/Old drive/Kits/Snare tight.wav", "/Volumes/Old drive/Loops/Breakbeat 92.flac"};
          for (const char* p : paths) {
            gl::Channel c;
            c.id = s.allocateId();
            c.name = std::filesystem::path(p).stem().string();
            c.plugin = gl::defaultPluginState("gl.sampler");
            c.plugin.data = p;
            c.mixerTrack = s.masterId();
            s.channels.push_back(c);
          }
        });
        gl::exportui::openMissingSamples(app);
      }
      if (devExport == 5) {
        gl::exportui::openRender(app, gl::exportui::Preset::Audio);
        gl::exportui::startRenderTo(app, (std::filesystem::temp_directory_path() / "gridline-dev-render").string());
      }
      if (devExport == 4) {
        const std::string mid = (std::filesystem::temp_directory_path() / "gridline-dev-import.mid").string();
        gl::writeMidiFile(mid, gl::songToMidi(app.doc.song()));
        gl::exportui::importMidiFile(app, mid);
      }
    }
    if (!devTool.empty() && frameNo == 3) devOpenTool(app, devTool);
    if (!devScript.empty() && frameNo == 3) devOpenScript(app, devScript);
    if (!devSaveAt.empty() && frameNo == 3) {
      app.saveProject(devSaveAt);
      flpexport::wait();  // J-80: an FL format saves in the background; its card is up on the next frame
      exportui::waitFileJob();  // K-47: so does a zipped project
    }
    if (devChords && frameNo == 3) j31::openChordEditor(app);
    if (!devDialog.empty() && frameNo == 3) {  // a popup opened before frame 3 is closed again
      if (devDialog == "open") app.openDialog();
      if (devDialog == "saveas") app.saveAs();
      if (devDialog == "unsaved") app.confirmDiscard = true;
      if (devDialog == "ppqwarn") devShowPpqWarning(app, 48);
      if (devDialog == "delsource")  // J-82: delete the first used audio clip source (asks first)
        for (const auto& c : app.doc.song().channels)
          if (gl::ops::isAudioClipSource(c) && gl::ops::clipSourceUses(app.doc.song(), gl::ClipKind::Audio, c.id) > 0) {
            gl::requestDeleteSources(app, gl::ClipKind::Audio, {c.id});
            break;
          }
      if (devDialog == "prompt") menus::openPrompt("Rename pattern", "Pattern 1", [](const std::string&) {});
      // Layout checks never list the user's own folders: browse the Gridline source tree.
#ifdef GRIDLINE_SOURCE_ASSETS
      if (devDialog == "open" || devDialog == "saveas") app.fileDialog.dir = fs::path(GRIDLINE_SOURCE_ASSETS).parent_path().string();
#else
      if (devDialog == "open" || devDialog == "saveas") app.fileDialog.dir = fs::path(app.assetsDir).parent_path().string();
#endif
    }
    if (devRemote && frameNo == 3 && !app.doc.song().channels.empty()) {
      if (devRemote == 1) {
        app.openRemoteDialog(channelParam(app.doc.song().channels[0].id, ChannelParam::Volume));
        app.remoteEdit.cc = 74;
        app.remoteEdit.curve = ModCurve::Formula;
        app.remoteEdit.formula = "smoothstep(0, 1, input)";
        app.remoteEdit.takeover = RemoteTakeover::Pickup;
        app.remoteEdit.min = 0.1f;
        app.remoteEdit.max = 0.9f;
      } else {
        app.openRemoteDialog(RemoteAction::PlayPause);
        app.remoteEdit.source = RemoteSource::Note;
        app.remoteEdit.cc = 93;
        app.remoteListening = false;
      }
    }
    if (devLive && frameNo == 3) {
      app.engine.setMode(PlayMode::Live);
      const Song& ls = app.doc.song();
      std::set<int> seen;
      for (const auto& c : ls.playlist)
        if (c.start < ls.live.areaEnd && seen.insert(c.track).second) app.engine.launchClip(c.id);
    }
    if (!app.focusWindow.empty()) {
      // R06-10: a window is named "Shown###English" (ui::windowTitle), and one just opened exists only
      // from the next frame: look it up by either name, and keep asking a few frames until it is there.
      // K-297 (round 8): a window opened this frame is drawn first next frame (Clips' mixer, Smooth's
      // lower pane the first time they open), and one homed in a region of the layout is asked again
      // once it docks there: the rebuild that shows its region gave the keys back to the main view.
      static std::string waitingFor;
      static int tries = 0;
      if (waitingFor != app.focusWindow) waitingFor = app.focusWindow, tries = 0;
      ImGuiWindow* fw = ImGui::FindWindowByName(app.focusWindow.c_str());
      if (!fw && app.focusWindow.find("###") == std::string::npos) fw = ImGui::FindWindowByName(("###" + app.focusWindow).c_str());
      if (fw && !(fw->Active || fw->WasActive)) fw = nullptr;  // (not drawn yet)
      // A press this frame focuses the window under it when the frame ends (ImGui's click focus):
      // the request waits for a frame without one, or the press's window would take the keys back.
      const ImGuiIO& fio = ImGui::GetIO();
      const bool press = fio.MouseClicked[0] || fio.MouseClicked[1] || fio.MouseClicked[2];
      // A modal pop-up open over it (a drum kit's import report over the channel settings it opened)
      // keeps the request until it closes: focusing a window behind a modal closes the modal.
      const ImGuiWindow* modal = ImGui::GetTopMostPopupModal();
      if (fw && modal && fw->RootWindow != modal->RootWindow) {
        // (held: no try counted)
      } else if (fw && press && tries < 6) {
        ++tries;
      } else if (fw) {
        ImGui::FocusWindow(fw);
        const bool docksLater = !fw->DockIsActive && layoutui::shellBuilt(app, layoutui::active()) &&
                                layout::windowHome(ui::stableWindowName(fw->Name), layoutui::active()).kind == layout::HomeKind::Dock;
        if (!docksLater || ++tries > 20) app.focusWindow.clear(), waitingFor.clear(), tries = 0;
      } else if (++tries > 20) {
        app.focusWindow.clear(), waitingFor.clear(), tries = 0;
      }
    }
    if (app.typingKeyboard && app.hint.empty()) {
      std::string h = "Typing keyboard: " + typingKeyName('z') + "…" + typingKeyName('/') + " and " + typingKeyName('q') + "…" + typingKeyName('p') +
                      " play from " + midiNoteName(app.typing.baseNote()) + " · " + typingKeyName('[') + " " + typingKeyName(']') + " octave · " +
                      typingKeyName('-') + " " + typingKeyName('=') + " velocity " + std::to_string(app.typing.velocity) + " · " + typingKeyName('\\') + " chord mode";
      if (app.typing.chordMode) h += std::string(" (") + i18n::tr(chordTypeName(app.typing.chord)) + ", " + typingKeyName('\'') + " next)";
      if (app.stepRecord) h += " · step record: ← → step (held keys: length), ⌫ back";
      app.setHint(h);
    }
    if (!homeShown) {
      prof::Scope ps("statusbar");
      a11ykeys::hintBar(app);  // K-475 A9: the focused control's keys (a11y.keyHints)
      drawStatusBar(app);
      if (!app.projectLoadBlocking()) handleGlobalShortcuts(app);  // J-167: no shortcut reaches the project behind
      else pointerGestureFrameEnd(app);
    } else {
      pointerGestureFrameEnd(app);
    }

    xdragui::endFrame(app);  // J-75: a drop no window took opens the files
    dockplanui::frame(app);  // K-256: a Studio workspace's floating windows placed as they appear
    {
      // K-297 (round 6): an item of Gridline's own dragged over a place that takes no drop shows the
      // not-allowed pointer. It kept the plain arrow over the bars, the browser and the empty parts
      // of the panels, the same as over a place that takes it (those light up and show the hand).
      // (A drag from another application keeps the arrow: dropped where no window takes it, it opens.)
      const ImGuiContext& g = *ImGui::GetCurrentContext();
      const bool ours = g.DragDropActive && !xdragui::active() && !std::strncmp(g.DragDropPayload.DataType, "GL_", 3);
      if (ours && g.MouseCursor == ImGuiMouseCursor_Arrow)  // (a place that takes it: the hand, as the browser's file drops show)
        ImGui::SetMouseCursor(g.DragDropAcceptIdCurr || dragout::accepted() ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_NotAllowed);
      else if (dragout::outside())  // (clips moved out of the playlist)
        ImGui::SetMouseCursor(dragout::accepted() ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_NotAllowed);
      // A drop taken by another window gives it the keys: a pattern dropped from the browser onto the
      // playlist is selected there, and Delete or the arrows act on it (the browser kept them). (The
      // target ends the drag as it takes it: the drag of the frame before was over a taker, the button
      // went up in this one.)
      static bool overTaker = false;
      ImGuiWindow* to = g.HoveredWindow ? g.HoveredWindow->RootWindow : nullptr;
      if (overTaker && (!g.DragDropActive || g.DragDropPayload.Delivery) && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && to && to->Name[0] != '#' &&
          !(to->Flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip)) && (!g.NavWindow || g.NavWindow->RootWindow != to))
        ImGui::FocusWindow(to);
      overTaker = ours && g.DragDropAcceptIdCurr;
    }
    // K-297 (round 7): the docked area with the keys gets a quiet frame in the Tracker. Studio marks it
    // on the tab's top line (its look stays as it is).
    if (!homeShown && layoutui::active() != layout::Preset::Studio) ui::drawKeyFocusFrame(0u);
    guidedtour::draw(app);   // K-105: interactive spotlight & floating coachmark card over real workspace
    setupwizard::draw(app);  // K-105: 4-step first-run setup wizard overlay
    a11ydev::drawMotionCheck();  // K-475 A1: --show motion-check
    if (a11yeditors::frame(app)) {  // K-475 A8b: --a11y-editors walked every editor: quit (nothing saved)
      static bool asked = false;
      if (!asked) {
        asked = true;
        app.doc.markSaved();
        gDevQuitDiscard = true;
        SDL_Event q{};
        q.type = SDL_QUIT;
        SDL_PushEvent(&q);
      }
    }
    ui::wheelFrameEnd();     // J-83
    gsf::canvasFrameEnd(app.doc);  // GSF G4: a canvas gesture whose canvas was not drawn this frame is closed
    collabui::drawCursors(app);  // J-111: collaborators' cursors, last: on top of every window, popup and menu
    layoutui::devFrame(app, frameNo);  // K-112: "layout inventory" (dev), once every window of the frame is drawn
    idsweep::drawDemo();  // 0.7.8: "idsweep demo" (dev): the ID-conflict check's own conflicting pair
    {
    prof::Scope psRender("render");
    viewports::drawTitleButtons();  // J-114
    if (devFontGrow > 0) {  // GSF A2 (dev "fontgrow"): the font texture replaced in the middle of a frame, as new letters can do
      --devFontGrow;
      ImFontAtlasTextureGrow(io.Fonts);
    }
    if (devFitHeader) hdraudit::finish(devFitNote);
    if (alignFrame) {  // J-128
      // GSF A2: the font texture was replaced within the audited frame: what was drawn before can't be read back. One more
      // frame, once, is the audited and the last one.
      if (static bool again = false; !again && alignaudit::textureReplaced()) {
        again = true;
        ++shotFrames;
        std::printf("align audit: the font texture was replaced in frame %d, the next one is audited\n", frameNo);
        std::fflush(stdout);
      } else {
        alignaudit::finish(devAlignAudit);
      }
    }
    if (devGallery >= 0 && devGalleryPage == 3) look::chrome::drawGalleryPage(static_cast<look::Dir>(devGallery), ImGui::GetTime());  // K-112
    else if (devGallery >= 0) look::drawGallery(static_cast<look::Dir>(devGallery), ImGui::GetTime(), devGalleryPage);  // J-129
    // K-112: the last frame before a layout switch over the new layout while it settles, then
    // cross-faded out (K-79's short fade when there is no snapshot).
    if (!layoutui::drawSnapshot(ImGui::GetTime(), fbW, fbH, homeShown) && !homeShown) layoutui::drawSwitchFade(ImGui::GetTime());
    if (devSwitchCheck && frameNo > devSwitchFrame && frameNo <= devSwitchFrame + 4) {
      const std::string bad = layoutui::switchCheck(app);
      std::fprintf(stderr, "[layout-switch] frame %d %s playing %d tick %.0f open %s%s%s\n", frameNo, layout::id(layoutui::active()),
                   app.engine.playing() ? 1 : 0, static_cast<double>(app.engine.position()), layoutui::openWindows(app).c_str(),
                   bad.empty() ? " ok" : " BLANK", bad.c_str());
    }
    if (devSwitchCheck && frameNo == devSwitchFrame + 8)  // K-112: the icon sizes the switch put off are made by now
      std::fprintf(stderr, "[layout-switch] frame %d icons pending %d\n", frameNo, icons::deferredCount());
    if (devSwitchCheck && frameNo >= devSwitchFrame && frameNo <= devSwitchFrame + 12) {  // K-112: what the switch kept, frame by frame
      // K-291: the check itself (the project's hash of a big project, every window's state) is the
      // test's work, not the switch's: its time is taken out of the switch frame's figures below.
      const Uint64 check0 = SDL_GetPerformanceCounter();
      const long long checkCpu0 = prof::threadCpuNow();
      const std::string bad = layoutui::switchCheck(app);
      std::printf("frame %d %s check %s\n", frameNo, layoutui::stateLine(app).c_str(), bad.empty() ? "ok" : bad.c_str());
      std::fflush(stdout);
      if (frameNo == devSwitchFrame) devCheckTicks = SDL_GetPerformanceCounter() - check0, devCheckCpu = prof::threadCpuNow() - checkCpu0;
    }
    if (devVideoCursor) drawVideoCursor();  // K-10
    if (gDevCornerReport) {  // K-499
      gDevCornerReport = false;
      const ImGuiStyle& cs = ImGui::GetStyle();
      std::printf("corners frame %d layout %s setting %g factor %.2f radius %.2f %.2f %.2f window %.2f child %.2f popup %.2f frame %.2f grab %.2f tab %.2f scroll %.2f\n", frameNo,
                  layout::id(layoutui::active()), app.settings.getNumber("ui.cornerScale"), static_cast<double>(theme::cornerFactor()),
                  static_cast<double>(theme::radiusSm()), static_cast<double>(theme::radius()), static_cast<double>(theme::radiusLg()),
                  static_cast<double>(cs.WindowRounding), static_cast<double>(cs.ChildRounding), static_cast<double>(cs.PopupRounding),
                  static_cast<double>(cs.FrameRounding), static_cast<double>(cs.GrabRounding), static_cast<double>(cs.TabRounding),
                  static_cast<double>(cs.ScrollbarRounding));
      {  // a plugin editor's body keeps its own corners
        const layoutui::BaseStyleScope body;
        std::printf("corners editor factor %.2f radius %.2f frame %.2f\n", static_cast<double>(theme::cornerFactor()), static_cast<double>(theme::radius()),
                    static_cast<double>(ImGui::GetStyle().FrameRounding));
      }
      std::fflush(stdout);
    }
    if (!devStyleReport.empty() && !shotPath.empty() && frameNo == shotFrames - 1) {  // K-112: the Studio golden's text level
      if (FILE* rf = std::fopen(devStyleReport.c_str(), "wb")) {
        const std::string rep = layoutui::styleReport(app);
        std::fwrite(rep.data(), 1, rep.size(), rf);
        std::fclose(rf);
      }
    }
    if (gDevHelpTestWindow) {  // K-482 H2: the coverage test's window (dev input only)
      // dev-only test window: its texts are constants so the translation template and the UI-text lint skip them
      static const char* const kTitle = "Help test###helptest";
      static const char* const kAlpha = "Alpha";
      static const char* const kBeta = "Beta";
      ImGui::SetNextWindowPos(ImVec2(200, 200), ImGuiCond_Always);
      if (ImGui::Begin(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse)) {
        gsf::live::Scope helpTest("helpTest");
        ImGui::Button(kAlpha);
        gsf::live::item("alpha");
        static const char* const kAlphaHint = "Does alpha";
        ui::Hint(kAlphaHint);
        static const char* const kAlphaTip = "Alpha tooltip";
        ui::Tooltip(kAlphaTip);  // H4: a tooltip on an item whose hint is its topic keeps its own text
        ImGui::Button(kBeta);
        gsf::live::item("beta");
        static const char* const kGamma = "Gamma";
        static const char* const kGammaTip = "Gamma tooltip";
        ImGui::Button(kGamma);
        gsf::live::item("gamma");
        ui::Tooltip(kGammaTip);  // H4: a tooltip alone: its topic's summary
        {  // H5: a drawn control that tests the pointer against its own rectangle (as ~20 of Gridline's do)
          const ImVec2 p0 = ImGui::GetCursorScreenPos();
          ImGui::Dummy(ImVec2(60, 20));
          gsf::live::item("probe");
          gDevRectProbe = ImGui::IsMouseHoveringRect(p0, ImVec2(p0.x + 60, p0.y + 20));
        }
        ImGui::BeginChild("##area", ImVec2(120, 40), ImGuiChildFlags_Borders);  // a scroll area: a container, never a gap
        static const char* const kInside = "inside";
        ImGui::TextUnformatted(kInside);
        ImGui::EndChild();
        gsf::live::item("area");
      }
      ImGui::End();
    }
    helpwindow::draw(app);  // K-482 H6: the Help window (under the card)
    helpcard::draw(app);  // K-482 H5: the help card (F1) and What's this?, over every window (last before Render)
    gsf::live::noteForCrash();  // #37: the element in play, by GSF path, for crash and error reports
    gl::layoutAboveCards();  // K-472 V4: a tooltip is never under a notification card
    modlearn::frame(app);  // K-476 M3: touch to link (a source dropped on a plugin window; its next moved control)
    modring::flush();  // K-476: the modulation rings, each fitted to its control's cell
    a11ykeys::endFrame();  // K-475 A4: the focused pane's and control's outlines
    a11ytree::endFrame(app, frameNo == shotFrames - 1);  // K-475 A6: the tree (--a11y-dump writes the last frame's)
    screenreader::frame();  // K-475 A7: the tree to a listening screen reader (what changed)
    {
      prof::Scope ps("imgui_render");
      dragout::hideLabel();  // K-559
      ImGui::Render();
    }
    idsweep::afterRender(!devInput.empty(), frameNo);  // 0.7.8: Dear ImGui's conflicting-ID finding, counted for scripted runs
    hostedui::placeDockedInterfaces();  // 0.7.8: installed plugins' interfaces inside Gridline follow their panes
    layoutui::endStyleFrame();  // K-112: the base sizes back for the next frame
    edzoomui::afterRender();  // K-19: magnified plugin editors
    inkaudit::afterRender();  // K-492: the ink audit (dev), on the vertices as drawn
    togglelog::afterRender();  // K-542: the toggle draw-log (dev)
    if (useOffscreen) offscreen.use(true);
    long long reportGl0 = cpureport::on() ? prof::threadCpuNow() : 0;  // (reportGlCpu)
    glViewport(0, 0, fbW, fbH);
    ImVec4 bg = theme::vec(theme::pal().chrome);
    glClearColor(bg.x, bg.y, bg.z, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    const bool savedFrame = !devShotPending.empty() || (!shotPath.empty() && frameNo + 1 >= shotFrames);  // (--no-draw draws these)
    long long switchGlCpu = 0;  // K-112: the switch frame's CPU time inside the GL calls (a software renderer's work)
    if (!devFitNoDraw && (!devNoDraw || savedFrame) && !(browserui::thumbMode() && browserui::thumbSkipDraw())) {  // (K-490: an audit frame nobody reads)
      prof::Scope ps("gl_draw");
      const bool timeGl = devSwitchCheck && frameNo == devSwitchFrame;
      const long long glCpu0 = timeGl ? prof::threadCpuNow() : 0;
      ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
      if (browserui::thumbMode()) browserui::thumbNoteDrawn();  // K-490
      if (timeGl) switchGlCpu = prof::threadCpuNow() - glCpu0;
      // Tests: GRIDLINE_DEV_SLOW_DRAW_MS=<ms> makes each drawn frame that much longer (a software
      // OpenGL on a shared runner), so a check can be run as slowly as it runs there.
      static const int slowDrawMs = std::getenv("GRIDLINE_DEV_SLOW_DRAW_MS") ? std::max(0, std::atoi(std::getenv("GRIDLINE_DEV_SLOW_DRAW_MS"))) : 0;
      if (slowDrawMs > 0) SDL_Delay(static_cast<Uint32>(slowDrawMs));
    }
    if (cpureport::on()) reportGlCpu += prof::threadCpuNow() - reportGl0;
    {  // Tests: GRIDLINE_DEV_SLOW_FRAME_MS=<ms>: every frame, drawn or not, that much longer (a loaded machine)
      static const int slowFrameMs = std::getenv("GRIDLINE_DEV_SLOW_FRAME_MS") ? std::max(0, std::atoi(std::getenv("GRIDLINE_DEV_SLOW_FRAME_MS"))) : 0;
      if (slowFrameMs > 0) SDL_Delay(static_cast<Uint32>(slowFrameMs));
    }
    if (layoutui::switchPending()) layoutui::captureSnapshot(fbW, fbH);  // K-112: the frame the switch fades from
    if (iconsDeferredThisFrame) icons::setDeferFits(false);
    else icons::serviceDeferred(4.0);  // K-112: the icon sizes a switch put off, a few each frame
    if (devSwitchCheck && frameNo == devSwitchFrame) {  // K-112: the whole switch frame (load, rebuild, every window, drawing)
      const double ms = 1e3 * static_cast<double>(SDL_GetPerformanceCounter() - frameStart - devCheckTicks) / static_cast<double>(SDL_GetPerformanceFrequency());
      const double cpuMs = static_cast<double>(prof::threadCpuNow() - frameCpu0 - devCheckCpu) * 1e-6;
      const double checkMs = 1e3 * static_cast<double>(devCheckTicks) / static_cast<double>(SDL_GetPerformanceFrequency());
      devCheckTicks = 0, devCheckCpu = 0;
      // The GL calls' share and whether the renderer is a software one (Mesa's llvmpipe, softpipe or
      // swrast, SwiftShader, Apple's software renderer): there the drawing itself runs on the CPU,
      // k112_switch holds the interface's own CPU time and gives the wall time a software budget.
      static const bool softGl = cpureport::softwareRenderer(reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
      std::fprintf(stderr, "[layout-switch] frame %d whole frame %.2f ms cpu %.2f ms gl %.2f ms renderer %s (state check %.2f ms not counted)\n", frameNo, ms,
                   cpuMs, static_cast<double>(switchGlCpu) * 1e-6, softGl ? "software" : "hardware", checkMs);
      prof::setTrace(false);
    }
    if (browserui::thumbMode() && !browserui::thumbCapture(app, fbW, fbH)) running = false;
    if (!profilePath.empty() && shotPath.empty() && ++frameNo >= shotFrames + profileWarmup) running = false, framesEnded = true;
    if (!devInput.empty()) {  // J-112: for "waitfor"
      devsig::reach(app.engine.playing() ? "transport-playing" : "transport-stopped");
      // K-B: playback has moved on from where it started (the set position), for scripts that check it ran
      if (app.engine.playing() && app.engine.position() >= app.engine.seekPosition() + 1.0) devsig::reach("transport-moved");
      if (app.engine.pluginPlaybackActive()) devsig::reach("plugin-playback");
      {  // J-109: "output-silent" once the output stayed below 1e-5 for 0.2 s (the peak still counts for "sound")
        static double quietSince = -1;
        const float p = app.engine.takeOutputPeak();
        devSoundPeak = std::max(devSoundPeak, p);
        const double now = static_cast<double>(SDL_GetPerformanceCounter()) / static_cast<double>(SDL_GetPerformanceFrequency());
        if (p >= 1e-5f) quietSince = -1;
        else if (quietSince < 0) quietSince = now;
        else if (now - quietSince >= 0.2) devsig::reach("output-silent");
      }
      collabui::devFrame(app);  // J-111: collab-connected, collab-joined, collab-synced, ...
      if (!host::scanStatus().running) devsig::reach("scan-idle");  // K-71
      // K-192: no probe of the MIDI service out (answered, refused or never asked; "waitfor" before a Retry)
      if (app.midi && app.midi->serviceState() != MidiOpenState::Opening) devsig::reach("midi-settled");
      if (app.midi) {  // MIDIHP-1119: "midi-open:<open inputs, | between>", "midi-output:<0|1>"
        std::string open;
        for (const auto& n : app.midi->openInputNames()) {
          open += (open.empty() ? "" : "|") + n;
        }
        devsig::reach("midi-open:" + open);
        devsig::reach(std::string("midi-output:") + (app.midi->outputOpen() ? "1" : "0"));
      }
      const double frameMs = 1e3 * static_cast<double>(SDL_GetPerformanceCounter() - frameStart) / static_cast<double>(SDL_GetPerformanceFrequency());
      if (frameMs > devLongestFrameMs) devSecondFrameMs = devLongestFrameMs, devLongestFrameMs = frameMs;
      else devSecondFrameMs = std::max(devSecondFrameMs, frameMs);
      devFrameMsSum += frameMs;
      ++devFrameCount;
      const double frameCpuMs = frameCpuStart >= 0 ? devThreadCpuMs() - frameCpuStart : -1;
      if (static const bool perFrame = std::getenv("GRIDLINE_DEV_FRAME_CPU") != nullptr; perFrame)  // K-482: per-frame CPU (medians, naming cost)
        std::printf("framecpu %d %.4f %.4f %d\n", frameNo, frameCpuMs, frameMs, frameNo % 3);
      if (frameCpuMs > devLongestFrameCpuMs) devSecondFrameCpuMs = devLongestFrameCpuMs, devLongestFrameCpuMs = frameCpuMs;
      else devSecondFrameCpuMs = std::max(devSecondFrameCpuMs, frameCpuMs);
    }
    // J-108: "waitfor" keeps the script (and --frames) on this frame; J-167: so does a project load
    // (scripts and screenshots see the project loaded; "loadhold off" watches a load frame by frame).
    if (devWait.on && devWait.name == "bar" && app.engine.playing()) {  // K-627: "waitfor bar": just after a bar of the song (4/4) that began during the wait
      const double beat = app.doc.song().ppq, at = app.engine.position();
      const int bar = static_cast<int>(at / (4 * beat));
      if (devWait.bar < 0) devWait.bar = bar;
      else if (bar != devWait.bar && std::fmod(at, 4 * beat) < beat) devsig::reach("bar");
    }
    if (devWait.on && devWait.name == "preview-jumped" && !app.engine.previewQueue().queued) devsig::reach("preview-jumped");
    const bool devHold = devWaitHolds(app) || (devLoadHold && app.projectLoading());
    // J-103: a --dev-input session without --screenshot counts its frames too (its script ends it with "quit").
    if (!devInput.empty() && shotPath.empty() && profilePath.empty() && frameNo < INT_MAX && !devHold) ++frameNo;
    if (devTrace) {  // J-67: the scroll positions this frame was drawn with
      ImGuiContext& g = *ImGui::GetCurrentContext();
      const ImGuiWindow* hw = g.HoveredWindow;
      std::printf("trace frame %d: wheel %.3f %.3f playlist %.2f %.2f piano %.2f %.2f window %s %.2f %.2f\n", frameNo, devTraceWheel.x, devTraceWheel.y,
                  app.playlist.scrollX, app.playlist.scrollY, app.piano.scrollX, app.piano.scrollY, hw ? hw->Name : "-", hw ? hw->Scroll.x : 0.0f,
                  hw ? hw->Scroll.y : 0.0f);
      std::fflush(stdout);
    }
    if (!videoOutPath.empty() && !devHold) {  // K-10: frames the script counts, so its frame numbers are the video's
      if (!videoOut) videoOut = std::fopen(videoOutPath.c_str(), "wb");
      if (videoOut) writeVideoFrame(videoOut, fbW, fbH);
    }
    if (!videoAudioPath.empty() && !devHold) {  // K-480: the same frames
      if (!videoAudio) videoAudio = std::fopen(videoAudioPath.c_str(), "wb");
      if (videoAudio) std::fwrite(gVideoSound.data(), sizeof(float), gVideoSound.size(), videoAudio);
    }
    if (!devShotPending.empty()) {  // J-37: dev-input "shot" (frame sequences)
      writePpm(devShotPending.c_str(), fbW, fbH, window);
      devShotPending.clear();
    }
    if (!devStackPending.empty()) {  // 0.7.8: dev-input "stackshot"
      std::vector<unsigned char> px(static_cast<size_t>(fbW) * static_cast<size_t>(fbH) * 4);
      glPixelStorei(GL_PACK_ALIGNMENT, 1);
      glReadPixels(0, 0, fbW, fbH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
      for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
      const bool ok = host::native::captureStack(mainNative, px.data(), fbW, fbH, devStackPending);
      std::printf("stackshot frame %d: %s\n", frameNo, ok ? devStackPending.c_str() : "not supported here");
      std::fflush(stdout);
      devStackPending.clear();
    }
    if (!shotPath.empty() && !devHold && ++frameNo >= shotFrames) {
      // Save the rendered frame (binary PPM) and quit — used for visual checks.
      writePpm(shotPath.c_str(), fbW, fbH, window);
      if (devHostedEditor && !screenshotHostedEditor(devEditorTarget, shotPath + ".editor.png"))
        std::fprintf(stderr, "no editor screenshot\n");
      running = false;
      framesEnded = true;
    }
    if (framesGiven && running && shotPath.empty() && profilePath.empty() && devInputLive.empty() && !devHold) {  // K-327 (above)
      const int counted = devInput.empty() ? ++plainFrames : frameNo;
      if (counted >= shotFrames && (devInput.empty() || frameNo > devInputLastFrame)) {
        running = false;
        framesEnded = true;
      }
    }
    if (cpureport::on()) reportGl0 = prof::threadCpuNow();
    if (useOffscreen) offscreen.use(false);
    glrecovery::ensureMainCurrent(window, gl);  // K-511: a plugin's own OpenGL may have left another context current
    if (const char* why = glrecovery::poll()) graphicsLost = why;  // K-47: seen on the main context, dealt with between frames
    fstats::since(fstats::Ui, statT);
    statT = fstats::stamp();
    viewports::renderWindows();  // J-113: the detached windows
    endMainFrame(window, onWaylandDriver);
    if (cpureport::on()) reportGlCpu += prof::threadCpuNow() - reportGl0;
    fstats::since(fstats::Present, statT);
    statT = fstats::stamp();
    renderHostedEditors(app);  // control bars of open plugin windows
    fstats::since(fstats::PluginWindows, statT);
    if (static bool noted = false; !noted) {  // K-471 P6: icons the interface thread rasterised for the first frame
      noted = true;
      perfreport::note("icon_ui_rasters", static_cast<double>(icons::prewarm::interfaceRasters()));
      perfreport::note("icon_prewarm_taken", static_cast<double>(icons::prewarm::taken()));
    }
    if (static int iconFrames = 0; ++iconFrames == 120) finishIconPrewarm();  // K-471 P6: the first frames recorded
    perfreport::frameDone(app);  // K-471: the first one ends the start-up report
    // K-142: an idle frame does not wait for a refresh (the display link is stopped meanwhile; the
    // loop's own wait spaces the idle frames).
    if (frameClock && !live && !gIdleFrame) {  // J-66: wait for the next refresh inside the run loop (plugin interfaces draw meanwhile; not from a blocked pump, J-116)
      statT = fstats::stamp();
      static unsigned followTick = 0;
      if ((++followTick & 63u) == 1u) host::native::frameClockFollow(mainNative);  // the window may move to another display
      host::native::frameClockWait();
      fstats::since(fstats::Wait, statT);
    }
    }
    if (!app.uiSoundsReady && ++liveFrames >= 3) {  // J-48: the window is on screen: startup sound, once
      app.uiSoundsReady = true;
      app.uiSound(uisound::Event::Startup);
    }

    {
      prof::Scope ps("sync");
      // Sync the engine after the UI's edits this frame.
      app.syncEngine();
      std::string title = app.windowTitle();
      if (title != lastTitle) {
        SDL_SetWindowTitle(window, title.c_str());
        lastTitle = title;
      }
    }
    liveresize::frameEnd();
  };
  // K-39: a frame that throws is reported and left behind; the app goes on. Three in a row: what
  // draws the interface is broken for now, so the pop-up alone, until the user decides.
  int failedFrames = 0, goodFrames = 0;
  auto guardedFrame = [&](bool live) {
    crash::uiHeartbeat();
    try {
      frame(live);
      if (failedFrames && ++goodFrames > 30) failedFrames = 0;
    } catch (...) {
      crash::reportCurrentException("Drawing the interface");
      if (ImGui::GetCurrentContext()->WithinFrameScope) ImGui::EndFrame();  // closes what the frame left open
      if (ImGui::GetCurrentContext()->FrameCountPlatformEnded < ImGui::GetFrameCount()) ImGui::UpdatePlatformWindows();
      liveresize::frameEnd();
      goodFrames = 0;
      ++failedFrames;
    }
  };
  auto keepsFailing = [&]() {
    // Until the user decides. An automated run takes its picture and ends.
    LonePace pace;
    for (int shown = 0;; ++shown) {
      if (shotPath.empty() && shown > 2) pace.wait(250);
      crash::uiHeartbeat();
      SDL_Event e;
      while (SDL_PollEvent(&e)) pace.input(), ImGui_ImplSDL2_ProcessEvent(&e);
      int winW = 0, winH = 0, fbW = 0, fbH = 0;
      SDL_GetWindowSize(window, &winW, &winH);
      SDL_GL_GetDrawableSize(window, &fbW, &fbH);
      if (useOffscreen) {
        winW = fbW = offscreen.w;
        winH = fbH = offscreen.h;
      }
      ImGui_ImplOpenGL3_NewFrame();
      ImGui_ImplSDL2_NewFrame();
      if (winW > 0 && winH > 0) {
        io.DisplaySize = ImVec2(static_cast<float>(winW) / lastUiScale, static_cast<float>(winH) / lastUiScale);
        io.DisplayFramebufferScale = ImVec2(static_cast<float>(fbW) / io.DisplaySize.x, static_cast<float>(fbH) / io.DisplaySize.y);
      }
      ImGui::NewFrame();
      const crashui::KeepsFailingResult r = crashui::drawKeepsFailing(app);
      ImGui::Render();
      ImGui::UpdatePlatformWindows();
      if (useOffscreen) offscreen.use(true);
      glViewport(0, 0, fbW, fbH);
      glClear(GL_COLOR_BUFFER_BIT);
      ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
      const bool automated = !shotPath.empty() && shown >= 5;
      if (automated) writePpm(shotPath.c_str(), fbW, fbH);
      if (useOffscreen) offscreen.use(false);
      endMainFrame(window, onWaylandDriver);
      if (automated) {
        crash::markCleanExit();
        std::fflush(nullptr);
        std::_Exit(0);
      }
      if (r.done) {
        if (r.retry) {
          failedFrames = 0;
          return;
        }
        crash::markCleanExit();  // the copy is saved and the new start is under way
        std::fflush(nullptr);
        std::_Exit(0);
      }
    }
  };
  liveresize::install(window, [&guardedFrame]() { guardedFrame(true); });
  // K-47: the context is gone (a driver update, a driver timeout): it and what lives in it are made
  // again; the project and the sound never noticed. False: no new context could be had.
  int graphicsRecoveries = 0;
  std::vector<double> graphicsLosses;
  auto recoverGraphics = [&](const char* why) {
    crash::BusyScope busy("graphics driver reset", 60);
    crash::crumb("graphics reset", why);
    logging::warning("graphics", std::string("The OpenGL context was lost: ") + why);
    const int interval = SDL_GL_GetSwapInterval();
    glrecovery::waitForResetToEnd(10000);
    pluginWindowsGraphicsLost();
    layoutui::releaseSnapshot();   // K-112
    ImGui_ImplOpenGL3_Shutdown();  // (the detached windows go here; they come back on the next frame)
    ImGui_ImplSDL2_Shutdown();
    SDL_GL_MakeCurrent(window, nullptr);
    SDL_GL_DeleteContext(gl);
    gl = glrecovery::recreateContext(window, 10000);
    if (!gl) return false;
    SDL_GL_MakeCurrent(window, gl);
    SDL_GL_SetSwapInterval(interval);
    glrecovery::attach();
    glsl = glrecovery::glsl();
    crash::setGpu(reinterpret_cast<const char*>(glGetString(GL_VENDOR)), reinterpret_cast<const char*>(glGetString(GL_RENDERER)),
                  reinterpret_cast<const char*>(glGetString(GL_VERSION)));
    cpureport::setRenderer(reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
    ImGui_ImplSDL2_InitForOpenGL(window, gl);
    ImGui_ImplOpenGL3_Init(glsl);
    if (std::getenv("GRIDLINE_DEV_NO_VTX_OFFSET")) ImGui::GetIO().BackendFlags &= ~ImGuiBackendFlags_RendererHasVtxOffset;
    keepDevClipboard();
    viewports::backendRestarted(gl);
    glepoch::next();
    glrecovery::restoreTextures();
    pluginWindowsGraphicsBack(window, gl);
    if (useOffscreen) offscreen.create(offscreen.w, offscreen.h);
    reopenHostedEditorsAfterGraphicsReset(app);  // K-133: a plugin's own OpenGL is built again by the plugin
    SDL_GL_MakeCurrent(window, gl);
    ++graphicsRecoveries;
    devsig::reach("graphics-recovered");
    return true;
  };
  auto dealWithGraphicsLoss = [&]() {
    const char* why = graphicsLost;
    graphicsLost = nullptr;
    // A driver that keeps resetting is not coming back either.
    const double nowSeconds = static_cast<double>(SDL_GetTicks()) / 1000.0;
    graphicsLosses.erase(std::remove_if(graphicsLosses.begin(), graphicsLosses.end(), [&](double t) { return nowSeconds - t > 60.0; }), graphicsLosses.end());
    graphicsLosses.push_back(nowSeconds);
    bool back = false;
    if (graphicsLosses.size() <= 3) {
      try {
        back = recoverGraphics(why);
      } catch (...) {
        crash::reportCurrentException("Rebuilding the display");
      }
    }
    if (!back) {
      try {
        captureHostedStates(app);  // (the copy below holds what the plugins say now)
      } catch (...) {
        crash::crumb("graphics: plugin state not read");
      }
      crash::endAfterGraphicsLoss(why, graphicsLosses.size() > 3 ? "the display was lost 4 times within a minute" : nullptr);
    }
    app.notify("The graphics driver restarted. Gridline rebuilt its display, and your project and the sound are as they were.");
  };
  crash::armWatchdog();
  // K-153: on SDL's Wayland driver a drop waits for the pointer to come back into the window (no
  // pointer position during a drag there; core/ExternalDrop.h DropTiming).
  xdrop::DropTiming dropTiming;
  const bool waylandDriver = [] {
    const char* d = SDL_GetCurrentVideoDriver();
    return d && std::strcmp(d, "wayland") == 0;
  }();
  // K-277: idle frame pacing (IdlePace.h). Scripted runs (tests, screenshots, profiles, video)
  // count frames and keep the full rate; GRIDLINE_IDLE_PACING=1 paces them too,
  // GRIDLINE_NO_IDLE_PACING=1 never paces.
  uiwake::setWaker(&wakeUiLoop);  // K-142 (follow-up): MIDI input, OSC, the AI assistant's server, a later launch
  collab::Hub::setUiWake(&uiwake::poke);  // K-142 (follow-up): a collaborator's message
  idlepace::IdlePace pace;
  pace.setEnabled(std::getenv("GRIDLINE_IDLE_PACING") ? true
                  : std::getenv("GRIDLINE_NO_IDLE_PACING")
                      ? false
                      : cpureport::on() || (devInput.empty() && shotPath.empty() && profilePath.empty() && gVideoFps == 0 && !browserui::thumbMode()));
  const auto paceNow = [] { return static_cast<double>(SDL_GetPerformanceCounter()) / static_cast<double>(SDL_GetPerformanceFrequency()); };
  pace.active(paceNow());
  uint64_t paceAudible = 0, paceRevision = 0;
  double paceMidi = -1;
  // Something the interface shows changes on its own: draw every refresh. K-142: `shown` is
  // whether any window of Gridline's is on screen; hidden, what only changes the picture (a
  // notification card counting down, the About banner) draws nothing.
  const auto paceBusy = [&](bool shown) {
    const ImGuiIO& pio = ImGui::GetIO();
    bool mouseDown = false;
    for (bool d : pio.MouseDown) mouseDown = mouseDown || d;
    if (mouseDown || ImGui::IsAnyItemActive() || ImGui::GetDragDropPayload() != nullptr) return true;
    if (app.engine.playing() || app.engine.liveHeld() > 0 || app.engine.previewing() || app.projectLoading() || (shown && !app.toasts.empty())) return true;
    // K-142: a collaborative session no longer keeps the full rate: its network thread runs on its own,
    // and the idle frames (never the deep idle while one is open, anythingShown below) take its edits
    // within a frame of the idle pace.
    if (host::scanStatus().running) return true;
    if (gamepadui::busy()) return true;  // K-556: the right stick held scrolls on without events
    if (shown && chromebanner::wantsFrames()) return true;  // K-315: the Tracker About banner on screen
    // (K-546: a plugin interface in use no longer makes Gridline draw at full rate: its timers and
    // event pump get their own tick between frames, below.)
    bool changed = false;
    if (const uint64_t a = app.engine.audibleBlocks(); a != paceAudible) paceAudible = a, changed = true;  // sound: meters move
    if (const uint64_t r = app.doc.revision(); r != paceRevision) paceRevision = r, changed = true;
    if (app.midi)
      if (const double m = app.midi->lastActivity(); m != paceMidi) paceMidi = m, changed = true;
    return changed;
  };
  // K-142 (0.7.8): whether the interface is on screen at all. The main window minimised or hidden
  // (the window events say so; its detached windows go with it, Viewports.cpp), or on macOS fully
  // covered, on another Space or the application hidden (occlusion): nothing is drawn while idle.
  // An open plugin window keeps the idle frames (its control bar and, off macOS, its event pump),
  // as does a collaborative session (its own timed work). The AI assistant and OSC servers keep them
  // only while a request is under way: a new one wakes the loop (0.7.8 follow-up, UiWake.h).
  bool mainShown = true;  // from the main window's events
  if (frameClock && !startHidden) host::native::watchOnScreen(mainNative);
  const auto anythingShown = [&]() {
    // K-142 (0.7.8 follow-up): their requests and messages wake the loop themselves (UiWake.h); they
    // keep turns only while one is under way (a connection open, a job, a timed bundle, a gesture).
    if (mcpui::needsTurns(app) || oscui::needsTurns(app)) return true;
    // A collaborative session's messages wake the loop too (Hub::setUiWake: a host relays others'
    // edits at once); its own timed work (presence, file transfers, version exchanges, retries)
    // still runs in turns, so it keeps the idle frames.
    if (collabui::active(app)) return true;
    if (hostedui::hasFloatingOrExternalEditor()) return true;
    if (!mainShown) return false;
    // (a hidden run's window is never on screen: there the events alone tell)
    if (!startHidden && mainNative.valid() && !host::native::windowOnScreen(mainNative)) return viewports::detachedCount() > 0;
    return true;
  };
  double lastDrawn = paceNow();  // (the wait itself: idlepace::planWait)
  // K-546: plugin interfaces' timers and event pump between frames (hostedui::pumpPluginTimers): at
  // the full rate while one is in use (GitHub #66: the pointer over it or the keyboard in it), so it
  // animates and answers as before, while Gridline's own window draws at its idle pace; and at a low
  // rate while a plugin window is on screen but Gridline's main window is not (minimised, covered),
  // so its interface does not stop. Gridline draws only for its own reasons (input, sound, changes).
  double lastPluginTick = 0;
  const auto pluginTickPeriod = [&](bool mainVisible) {
    for (const PluginTarget& t : openHostedEditorTargets())
      if (hostedEditorEngaged(t)) return idlepace::kPluginTickEngaged;
    return !mainVisible && hostedui::hasVisibleHostedEditor() ? idlepace::kPluginTickShown : 0.0;
  };
  while (running) {
    if (pace.enabled()) {  // K-277: idle: wait for input, sound or the next idle frame
      // K-142: the wait sleeps until then (no wake every refresh: the display link stops) and
      // looks at what changes without an event (sound, MIDI, the song) every refresh while shown,
      // and, while nothing is shown, only when woken or its next duty is due (IdlePace.h planWait).
      bool reportOnly = false;
      cpureport::MainLoop& loopCount = cpureport::mainLoop();
      const long long waitCpu0 = cpureport::on() ? prof::threadCpuNow() : 0;
      for (;;) {
        crash::uiHeartbeat();  // K-142: waiting with nothing to draw is not a freeze (the watchdog counts these)
        const bool mainVis = mainShown && (startHidden || !mainNative.valid() || host::native::windowOnScreen(mainNative));
        hostedui::setMainWindowVisible(mainVis);  // K-404 / K-142: immediately detach inline views if occluded/minimized
        const bool shown = anythingShown();
        pace.setDeep(!hostedui::hasVisibleHostedEditor() && !collabui::sendingFiles(app));  // K-142 / 0.7.9 E3 / K-404: deep sleep whenever no hosted editor is actively visible/engaged
        // (a game controller's buttons are read only when the loop looks: SDL has no wake for them)
        const bool joyInit = SDL_WasInit(SDL_INIT_JOYSTICK) != 0;
        const int numJoy = joyInit ? SDL_NumJoysticks() : 0;
        const double waitNow = paceNow();
        idlepace::Wait w = idlepace::planWait(pace, waitNow, shown, app.doc.modified(), lastDrawn, cpureport::secondsToNext(), numJoy > 0,
                                              app.midi ? app.midi->secondsToNextLook(MidiManager::clockNow()) : 1e300);
        w.nap = std::min(w.nap, crash::frozenAfterSeconds() / 3.0);  // (the watchdog hears from a sleeping loop well within its limit)
        reportOnly = w.reportOnly;
        if (w.left <= 0) break;
        if (const double tick = pluginTickPeriod(mainVis); tick > 0) {  // K-546
          const double due = lastPluginTick + tick - waitNow;
          if (due <= 0) {
            lastPluginTick = waitNow;
            ++loopCount.pluginTicks;
            pumpPluginTimers(app);
            continue;
          }
          w.nap = std::min(w.nap, std::max(0.001, due));
        }
        if (frameClock) host::native::frameClockIdle(true);
        // Events already queued (this thread's own, such as a window state the CPU report gives, or
        // ones SDL read meanwhile) take their turn now: the sleeps below wake only for new ones.
        if (SDL_HasEvents(SDL_FIRSTEVENT, SDL_LASTEVENT) || gKeyPairs.pending()) {  // (GitHub #88: a key's release waits a few ms)
          ++loopCount.events;
          pace.active(paceNow());
          break;
        }
        // K-142 (0.7.8 follow-up): work another thread queued (UiWake.h) takes a turn now; one that
        // comes while the loop sleeps wakes it (the waker set below).
        if (!uiwake::beginWait()) break;
        bool woke = true;
        ++loopCount.sleeps;
        if (frameClock) woke = host::native::frameClockSleep(w.nap);
        else if (displayWait) woke = host::native::displaySleep(w.nap);
        else {
          // 0.7.9 (TASKS.md:1441): SDL >= 2.0.16 falls back to a 1 ms polling loop in
          // SDL_WaitEventTimeout whenever joystick events are enabled. Suppress joystick event
          // state during the kernel sleep when hidden or with no joystick attached, and restore
          // before SDL_PumpEvents() so hotplug and 4 Hz hidden polling still work cleanly.
          const bool pauseJoy = joyInit && idlepace::suppressJoystickWait(shown, numJoy);
          const int prevJoy = pauseJoy ? SDL_JoystickEventState(SDL_QUERY) : SDL_IGNORE;
          const int prevPad = pauseJoy ? SDL_GameControllerEventState(SDL_QUERY) : SDL_IGNORE;
          if (pauseJoy) {
            if (prevPad == SDL_ENABLE) SDL_GameControllerEventState(SDL_IGNORE);
            if (prevJoy == SDL_ENABLE) SDL_JoystickEventState(SDL_IGNORE);
          }
          SDL_WaitEventTimeout(nullptr, std::max(1, static_cast<int>(std::ceil(w.nap * 1000.0))));
          if (pauseJoy) {
            if (prevJoy == SDL_ENABLE) SDL_JoystickEventState(SDL_ENABLE);
            if (prevPad == SDL_ENABLE) SDL_GameControllerEventState(SDL_ENABLE);
          }
        }
        uiwake::endWait();
        if (woke) SDL_PumpEvents();
        if (termAsked) break;  // (a hidden run's SIGTERM: the turn ends the run)
        if (uiwake::takePending()) {
          ++loopCount.pokes;
          break;
        }
        const bool event = SDL_HasEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
        if (event || paceBusy(shown)) {
          ++(event ? loopCount.events : loopCount.busy);
          pace.active(paceNow());
          break;
        }
        ++loopCount.timeouts;
      }
      if (cpureport::on()) loopCount.waitCpuNs += prof::threadCpuNow() - waitCpu0;
      if (reportOnly) {  // K-142: the CPU report's next step, nothing drawn
        if (cpureport::frame(app, window, false, 0)) {
          app.doc.markSaved();
          gDevQuitDiscard = true;
          SDL_Event q{};
          q.type = SDL_QUIT;
          SDL_PushEvent(&q);
        }
        continue;
      }
      gIdleFrame = pace.idle(paceNow());
      if (frameClock) host::native::frameClockIdle(gIdleFrame);
      pace.framed(paceNow());
    }
    lastDrawn = paceNow();
    ++cpureport::mainLoop().turns;
    uiwake::takePending();  // K-142 (follow-up): this turn takes what was queued so far
    const long long frameCpu0 = cpureport::on() ? prof::threadCpuNow() : 0;
    reportGlCpu = 0;
    prof::beginFrame();
    SDL_Event ev;
    int paceEvents = 0;
    uint64_t statT = fstats::stamp();
    liveresize::pumpBegin();
    static Uint32 cmdWDownAt = 0;
    static bool focusLostHeld = false;  // 0.7.8: the keys went while a mouse button was held (below)
    static int focusLostUpFrames = 0;    // frames the system has reported no button held meanwhile
    static bool focusBack = false;       // a window of Gridline's has the keys again since then
    // K-516: buttons pressed on Gridline's windows as the system reported them (ImGui's numbering), until
    // their release comes. A release that goes elsewhere (to a plugin's own view or window, which took
    // the pointer meanwhile) never comes here: ImGui held the button, and every move after it dragged
    // whatever it was pressed on. Let go of below once the system holds no button for a few frames.
    static unsigned sdlHeld = 0;
    static int sdlHeldUpFrames = 0;
    // K-516: clicks made while a plugin held the interface still (opening or closing its own interface
    // takes seconds for some) wait in the queue and came all at once, on whatever was under them by then
    // (closing a plugin added a pattern). Such a batch of clicks is dropped, with their releases.
    static int dropClicks = 0;           // batches of events whose clicks are dropped
    static unsigned droppedHeld = 0;     // buttons whose press was dropped: their releases go too
    auto noteUiWait = [&](int batches) {
      std::string who, what;
      const uint32_t ms = takeHostedUiWait(who, what);
      if (ms < kUiWaitDropMs) return;
      dropClicks = std::max(dropClicks, batches);
      logging::info("plugins", who + ": " + what + " its interface held Gridline for " + std::to_string(ms) + " ms; clicks made meanwhile are ignored");
      std::fprintf(stderr, "[plugin-window] %s: %s its interface took %u ms; clicks made meanwhile are ignored\n", who.c_str(), what.c_str(), ms);
      if (draglog::on()) draglog::note("plugin %s %s took %u ms: clicks queued meanwhile dropped", who.c_str(), what.c_str(), ms);
    };
    noteUiWait(1);  // a wait during the last frame: this batch holds the clicks made meanwhile
    static Uint32 pageCloseAt = 0;  // K-106: when a page took the window's close request (SDL's quit after it, below)  // K-106: when W went down with Command (the close request it brings, below)
    std::vector<SDL_Scancode> pendingUps;  // K-175: typed keys let go in this batch of events
    std::map<SDL_Scancode, double> upStamps;  // K-226: when they were let go
    // K-226: when SDL saw a key event (MidiManager::clockNow seconds), so a recorded note lands where it
    // was played, not where this frame handles it.
    auto keyStamp = [](uint32_t timestamp) {
      const uint32_t nowMs = SDL_GetTicks();
      const double ago = timestamp > 0 && timestamp <= nowMs ? static_cast<double>(nowMs - timestamp) / 1000.0 : 0.0;
      return MidiManager::clockNow() - std::min(ago, 1.0);
    };
    auto endTypedKey = [&](SDL_Scancode sc, double stamp) {
      const auto h = held.find(sc);
      const ObjectId chId = h != held.end() ? h->second.channel : app.selChannel;
      std::vector<ObjectId> also;
      if (h != held.end()) also = h->second.also, held.erase(h);
      for (int p : app.typing.release(sc)) {
        app.engine.noteOff(chId, p);
        for (ObjectId o : also) {
          app.engine.noteOff(o, p);
          midiarm::layerNote(app, o, p, 0, false, app.recordTick(stamp));  // R11-03 (K-123: armed channels)
        }
        app.playedNoteOff(chId, p, stamp);
      }
    };
    if (host::native::keepThreadDpiAwareness() && draglog::on())  // K-516: (Windows) a plugin changed it meanwhile
      draglog::note("the thread's DPI awareness was changed (a plugin): put back");
    keycaps::refresh();  // GitHub #79: the computer's layout may have changed (shortcut names, the / key)
    while (pollKeyEvent(ev)) {  // (GitHub #88: SDL_PollEvent, a held key's release-and-press repeats folded)
      ++paceEvents;  // K-277
      if (ev.type == SDL_USEREVENT && ev.user.code == kUiWakeCode) continue;  // K-142: another thread woke the loop (its work is taken below)
      if (draglog::on()) {  // 0.7.8: the frame's mouse, window and key events
        if (ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_MOUSEBUTTONUP)
          draglog::note("sdl button %s %d win %u at %d %d clicks %d which %u", ev.type == SDL_MOUSEBUTTONDOWN ? "down" : "up", ev.button.button,
                        ev.button.windowID, ev.button.x, ev.button.y, ev.button.clicks, ev.button.which);
        else if (ev.type == SDL_MOUSEMOTION)
          draglog::note("sdl motion win %u at %d %d state %u", ev.motion.windowID, ev.motion.x, ev.motion.y, ev.motion.state);
        else if (ev.type == SDL_WINDOWEVENT && ev.window.event != SDL_WINDOWEVENT_MOVED)
          draglog::note("sdl window %u event %d data %d %d", ev.window.windowID, ev.window.event, ev.window.data1, ev.window.data2);
        else if (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP)
          draglog::note("sdl key %s %d mod %04x win %u", ev.type == SDL_KEYDOWN ? "down" : "up", ev.key.keysym.scancode, ev.key.keysym.mod, ev.key.windowID);
      }
      if (ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_MOUSEBUTTONUP) {  // K-516 (above)
        const int b = imguiButtonOf(ev.button.button);
        const unsigned bit = b >= 0 ? 1u << b : 0u;
        if (ev.type == SDL_MOUSEBUTTONDOWN && dropClicks > 0 && ev.button.which != SDL_TOUCH_MOUSEID) {
          droppedHeld |= bit;
          if (draglog::on()) draglog::note("click dropped: made while a plugin held the interface");
          continue;
        }
        if (ev.type == SDL_MOUSEBUTTONUP && (droppedHeld & bit)) {
          droppedHeld &= ~bit;
          continue;
        }
        if (ev.button.which != SDL_TOUCH_MOUSEID && (ev.button.windowID == SDL_GetWindowID(window) || viewports::ownsWindow(ev.button.windowID))) {
          if (ev.type == SDL_MOUSEBUTTONDOWN) sdlHeld |= bit;
          else sdlHeld &= ~bit;
          sdlHeldUpFrames = 0;
        }
      }
      if (gl::opendocs::take(ev)) continue;  // K-119: a file macOS asks the running Gridline to open (below)
      if (endlessdrag::filterEvent(ev)) continue;  // GitHub #93: a held value's drag past the edge (its pointer stays put)
      if (hostedui::dockedKeyEvent(ev)) continue;  // 0.7.8: a key typed into an installed plugin's interface inside Gridline
      adoptUnfocusedKeys(ev, window);        // GitHub issue #52: keys that name no window are the main window's
      // K-340: Studio's zone keys take Tab (and a digit while it is held) before anything else sees them.
      if (!app.projectLoadBlocking() && zonekeysui::sdlEvent(app, ev, SDL_GetWindowID(window))) continue;
      // 0.7.8: a window of Gridline's that loses the keys while a mouse button is held keeps its drag.
      // ImGui lets go of the mouse when told the application lost the focus, so a note, a region or a
      // marker being dragged stopped where it was while the button was still down (another window
      // came to the front for a moment). The pointer's moves and its release still come here; ImGui
      // hears of the loss once the button is up, if the keys have not come back by then.
      bool keepFocusFromImGui = false;
      if (ev.type == SDL_WINDOWEVENT && (ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST || ev.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) &&
          (ev.window.windowID == SDL_GetWindowID(window) || viewports::ownsWindow(ev.window.windowID))) {
        // (The keys coming back leave focusLostHeld set: the button may have been let go over the
        // other application, its release never coming here. The check below lets go for it.)
        focusBack = ev.window.event == SDL_WINDOWEVENT_FOCUS_GAINED;
        if (ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST && ImGui::IsAnyMouseDown()) {
          focusLostHeld = true;
          focusLostUpFrames = 0;
          keepFocusFromImGui = true;
          if (draglog::on()) draglog::note("focus lost with a mouse button held: ImGui hears of it at the release");
        }
      }
      if (!keepFocusFromImGui) keys::processEvent(ev);  // (ImGui_ImplSDL2_ProcessEvent; GitHub #79: a layout without a / key gets punctuation by what it types)
      viewports::onEvent(ev);  // J-113: focus over Gridline's windows, minimise
      if (ev.type == SDL_WINDOWEVENT && ev.window.windowID == SDL_GetWindowID(window)) {  // K-142: on screen or not
        if (ev.window.event == SDL_WINDOWEVENT_MINIMIZED || ev.window.event == SDL_WINDOWEVENT_HIDDEN) {
          mainShown = false;
          hostedui::setMainWindowVisible(false);
        } else if (ev.window.event == SDL_WINDOWEVENT_RESTORED || ev.window.event == SDL_WINDOWEVENT_SHOWN || ev.window.event == SDL_WINDOWEVENT_EXPOSED ||
                   ev.window.event == SDL_WINDOWEVENT_MAXIMIZED) {
          mainShown = true;
          hostedui::setMainWindowVisible(true);
        }
      }
      gamepadui::handleEvent(app, ev);  // K-199: game controllers
#ifdef __linux__
      linuxgestures::processNativeSdlEvent(&ev);  // K-410 Part 2: X11 XInput 2.4 XI_GesturePinch*
#endif
      // K-175: a held typed key ends on its key-up whatever window gets it (a plugin window took the
      // focus meanwhile) and whatever changed meanwhile (a modifier pressed, a text field focused,
      // the typing keyboard switched off, a project loading, no channel selected); at the end of
      // this batch of events, see below.
      if (ev.type == SDL_KEYUP && (held.count(ev.key.keysym.scancode) || app.typing.isDown(ev.key.keysym.scancode)) &&
          std::find(pendingUps.begin(), pendingUps.end(), ev.key.keysym.scancode) == pendingUps.end()) {
        pendingUps.push_back(ev.key.keysym.scancode);
        upStamps[ev.key.keysym.scancode] = keyStamp(ev.key.timestamp);
      }
      // K-175: as the keyboard focus moves between windows the system may let go of the keys held and
      // report them down again in the new window (SDL on X11 does). A key that comes back down that way
      // never went up: it keeps its notes and is no new press. Other keys reported down then are keys
      // held from before (pressed in another application): they neither play nor move the octave.
      if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) app.typing.focusGained();
      if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
        const auto up = std::find(pendingUps.begin(), pendingUps.end(), ev.key.keysym.scancode);
        if (up != pendingUps.end()) {
          pendingUps.erase(up);
          if (app.typing.settling()) continue;
          endTypedKey(ev.key.keysym.scancode, upStamps[ev.key.keysym.scancode]);  // released and pressed again in one batch: both count
        }
      }
      if (hostedEditorEvent(app, ev)) {  // plugin editor windows
        noteUiWait(2);  // K-516: closing one here: the rest of this batch and the next hold clicks made meanwhile
        continue;
      }
      if (ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_W && (ev.key.keysym.mod & KMOD_GUI) && !ev.key.repeat)
        cmdWDownAt = ev.key.timestamp ? ev.key.timestamp : 1;
      if (ev.type == SDL_QUIT || (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_CLOSE &&
                                  ev.window.windowID == SDL_GetWindowID(window))) {
        // K-297: Cmd+W (the window menu's Close, Cmd held) on a Tracker page closes the page.
        // K-106: on macOS SDL reports the W key down before AppKit's menu sends the close request
        // (SDL_cocoaevents.m: SDL's key handling, then -[NSApplication sendEvent:]'s key
        // equivalents), in the same batch of events; a quick tap may let go of Command in that batch
        // too, so the W press with Command counts as well as Command still held.
        const bool cmdClose = ev.type == SDL_WINDOWEVENT &&
                              ((SDL_GetModState() & KMOD_GUI) != 0 || (cmdWDownAt != 0 && ev.window.timestamp - cmdWDownAt <= 500));
        if (ev.type == SDL_QUIT && pageCloseAt != 0 && ev.quit.timestamp - pageCloseAt <= 250) {
          // K-106: SDL follows the last window's close request with a quit of its own
          // (SDL_windowevents.c, SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE): a request a page took closes
          // only the page.
          pageCloseAt = 0;
        } else if (cmdClose && trackerview::closePageOnCloseRequest(app)) {
          pageCloseAt = ev.window.timestamp ? ev.window.timestamp : 1;
          if (startHidden) std::printf("close request: Command+W, a page closes\n"), std::fflush(stdout);
        } else {
          if (startHidden) std::printf("close request: %s, quit\n", ev.type == SDL_QUIT ? "SDL quit" : cmdClose ? "Command+W, no page in front" : "window"), std::fflush(stdout);
          app.assistantFrames = 0;  // (the window's own close button: the user's)
          app.quitRequested = true;
        }
        cmdWDownAt = 0;
      }
      // J-55 / K-395: "Follow system" picks up a desktop appearance change when Gridline is focused again,
      // only re-applying if the resolved dark/light state actually changed.
      if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_FOCUS_GAINED &&
          ev.window.windowID == SDL_GetWindowID(window) && theme::modeFromSettings(app.settings) == theme::Mode::System &&
          theme::systemPrefersDark() != theme::isDark())
        theme::applyFromSettings(app.settings, true);
      // J-75: files dropped by other applications. macOS reports them (with
      // the hover) through xdrop::native; elsewhere SDL reports them on release:
      // collected, then dropped at the pointer like any drag.
      if (ev.type == SDL_DROPBEGIN) xdragui::sdlDropBegin();
      if (ev.type == SDL_DROPFILE || ev.type == SDL_DROPTEXT) {
        const std::string text = ev.drop.file ? ev.drop.file : "";
        SDL_free(ev.drop.file);
        if (ev.type == SDL_DROPFILE) xdragui::sdlDropFile(text);
        else xdragui::sdlDropText(text);
      }
      if (ev.type == SDL_DROPCOMPLETE && dropTiming.completed(waylandDriver, SDL_GetTicks() / 1000.0)) {
        int mx = 0, my = 0, wx = 0, wy = 0;
        SDL_GetGlobalMouseState(&mx, &my);
        SDL_GetWindowPosition(window, &wx, &wy);
        xdragui::sdlDropComplete(static_cast<float>(mx - wx), static_cast<float>(my - wy));
      }
      if (ev.type == SDL_MOUSEMOTION && ev.motion.windowID == SDL_GetWindowID(window) && dropTiming.pointerMoved())
        xdragui::sdlDropComplete(static_cast<float>(ev.motion.x), static_cast<float>(ev.motion.y));
      // K-106: the tracker pattern editor takes its keys while it has the keyboard (notes, values, moves,
      // blocks); its key-ups end the notes it auditioned and go on as usual.
      // K-475: while control focus is on, Tab is the focus's alone (it moves on; the cursor and the envelopes stay).
      const bool focusTab = ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_TAB && a11ykeys::controlFocus();
      if ((ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) && !focusTab && !io.WantTextInput && !app.projectLoadBlocking() &&
          trackerview::sdlKey(app, ev.key.keysym.scancode, ev.key.keysym.sym, ev.key.keysym.mod, ev.type == SDL_KEYDOWN, ev.key.repeat != 0))
        continue;
      // GitHub #71: step record keys, with the typing keyboard on or the piano roll in front: Right and
      // Left (Shift too) move the step cursor, or lengthen and shorten the chord held; Backspace steps
      // back and deletes. The piano roll leaves its own Left / Right (move notes) alone meanwhile.
      if (ev.type == SDL_KEYDOWN && !ev.key.repeat && app.stepRecord && !app.engine.playing() && !io.WantTextInput &&
          !app.projectLoadBlocking() && !(ev.key.keysym.mod & (KMOD_CTRL | KMOD_GUI | KMOD_ALT)) &&
          (app.typingKeyboard || keys::focusContext() == keys::Context::PianoRoll)) {
        const SDL_Keycode k = ev.key.keysym.sym;
        if (k == SDLK_RIGHT || k == SDLK_LEFT || (k == SDLK_BACKSPACE && app.typingKeyboard)) {
          app.stepRecordKey(k == SDLK_RIGHT ? 1 : k == SDLK_LEFT ? -1 : 0);
        }
      }
      // Typing keyboard (key events straight from SDL so key-up is never missed; key-ups above).
      // K-175: one press, one step: TypingKeyboard::press ignores repeats and keys already down.
      if (ev.type == SDL_KEYDOWN && app.typingKeyboard && !io.WantTextInput && !app.projectLoadBlocking() &&
          !(ev.key.keysym.mod & (KMOD_CTRL | KMOD_GUI | KMOD_ALT))) {
        const SDL_Scancode sc = ev.key.keysym.scancode;
        if (app.typing.keyAt(static_cast<int>(sc)) > 0 && app.selChannel != kNoId) {
          std::vector<int> on = app.typing.press(sc, ev.key.repeat != 0);
          const double stamp = keyStamp(ev.key.timestamp);
          std::vector<ObjectId> also = typedTargets(app);  // K-232: every selected instrument plays
          if (!also.empty()) also.erase(also.begin());
          const ObjectId live = midiarm::liveChannel(app);  // R10-03: Smooth's armed / monitored track (K-123: an armed channel)
          if (live != app.selChannel) also.clear();
          {  // R11-03: every other armed or monitored track of Smooth plays (and records) the note too
            const std::vector<ObjectId> lives = midiarm::liveChannels(app);
            for (size_t k = 1; k < lives.size(); ++k) {
              if (std::find(also.begin(), also.end(), lives[k]) == also.end()) also.push_back(lives[k]);
            }
          }
          for (int p : on) {
            app.engine.noteOn(live, p, app.typing.velocity / 127.0f);
            for (ObjectId o : also) {
              app.engine.noteOn(o, p, app.typing.velocity / 127.0f);
              midiarm::layerNote(app, o, p, app.typing.velocity, true, app.recordTick(stamp));
            }
            app.playedNoteOn(live, p, app.typing.velocity, stamp);
          }
          if (!on.empty()) held[sc] = {live, 0, 0, also};

        }
      }
    }
    if (gesture::hasPending()) ++paceEvents;  // K-410: native trackpad gestures wake idle pacing
    if (dropClicks > 0) --dropClicks;
    if (sdlHeld) {  // K-516 (above): a press whose release went elsewhere
      const bool systemUp = realPointer ? SDL_GetGlobalMouseState(nullptr, nullptr) == 0 : gDevSystemButtons == 0;
      sdlHeldUpFrames = systemUp ? sdlHeldUpFrames + 1 : 0;
      if (sdlHeldUpFrames >= 3) {
        for (int b = 0; b < ImGuiMouseButton_COUNT; ++b)
          if ((sdlHeld & (1u << b)) && ImGui::IsMouseDown(b)) {
            io.AddMouseButtonEvent(b, false);
            std::fprintf(stderr, "[input] mouse button %d: its release went elsewhere (a plugin's interface took it); let go\n", b);
            if (draglog::on()) draglog::note("button %d held with the system's up: its release went elsewhere, let go", b);
          }
        sdlHeld = 0;
        sdlHeldUpFrames = 0;
      }
    }
    if (focusLostHeld) {  // 0.7.8 (above): the focus loss reaches ImGui once the button is up
      // The release normally comes to the window the press went to. Should it go elsewhere (or the
      // keys come back with the button already up), the system's own button state lets go for it (a
      // few frames, as SDL's state lags; a scripted run's system buttons are its own, gDevSystemButtons).
      const bool systemUp = realPointer ? SDL_GetGlobalMouseState(nullptr, nullptr) == 0 : gDevSystemButtons == 0;
      focusLostUpFrames = systemUp ? focusLostUpFrames + 1 : 0;
      if (ImGui::IsAnyMouseDown() && focusLostUpFrames >= 3)
        for (int b = 0; b < ImGuiMouseButton_COUNT; ++b)
          if (ImGui::IsMouseDown(b)) io.AddMouseButtonEvent(b, false);
      if (!ImGui::IsAnyMouseDown()) {
        focusLostHeld = false;
        SDL_Window* kf = SDL_GetKeyboardFocus();
        const bool ours = focusBack || (kf && (kf == window || viewports::ownsWindow(SDL_GetWindowID(kf))));
        if (!ours) io.AddFocusEvent(false);
        if (draglog::on()) draglog::note("button up after a focus loss: the keys are %s", ours ? "back with Gridline" : "elsewhere");
      }
    }
    for (SDL_Scancode sc : pendingUps) endTypedKey(sc, upStamps[sc]);
    pendingUps.clear();
    app.typing.settle();  // K-175: keys pressed from the next batch of events on are presses again
    // K-175: while the typing keyboard plays, its keys run no other command (keypad - + also
    // switching the pattern, - = zooming, a single-key shortcut set's letters).
    {  // R06-15 / N48-08: the A-row note keys only when the
       // person chose the home row (keys.typingRows "auto" / "home" / "two"); else the two rows.
      const std::string rows = app.settings.getString("keys.typingRows");
      const bool aRow = rows == "home";
      // GitHub #42 (0.7.8): in the Tracker the note keys play the octave its pattern editor types,
      // wherever the keyboard is (an instrument, a preset or a plugin window picked meanwhile).
      const bool trackerOctaves = layoutui::active() == layout::Preset::Tracker;
      if (aRow != app.typing.aRow || trackerOctaves != app.typing.trackerOctaves) {
        if (draglog::on()) draglog::note("typing keyboard: rows %d -> %d, tracker octaves %d -> %d", app.typing.aRow ? 1 : 0, aRow ? 1 : 0, app.typing.trackerOctaves ? 1 : 0, trackerOctaves ? 1 : 0);
        releaseTypedNotes(app, held);
        held.clear();
        app.typing.aRow = aRow;
        app.typing.trackerOctaves = trackerOctaves;
      }
    }
    keys::setTypingKeyboard(app.typingKeyboard && app.selChannel != kNoId, app.typing.aRow);
    host::setTypingKeysOn(app.typingKeyboard && app.selChannel != kNoId);  // GitHub #90: a plugin's interface copies them
    // K-552: a text field of Gridline's opened (from a shortcut the interface passed on, say): typing goes into it.
    static bool fieldOpen = false;
    if (io.WantTextInput && !fieldOpen) hostedui::dockedKeyboardBack();
    fieldOpen = io.WantTextInput;
    keys::setEditorKeys(trackerview::hasKeyboard());  // K-106: the pattern editor's own keys run no command
    keys::setSampleEditorKeys(trackereditors::hasKeys());  // K-106 cp18: the lower band's Sample editor's
    liveresize::pumpEnd();
    if (dropTiming.expired(SDL_GetTicks() / 1000.0)) {  // K-153: Wayland, the pointer did not come back
      int mx = 0, my = 0;
      SDL_GetMouseState(&mx, &my);
      xdragui::sdlDropComplete(static_cast<float>(mx), static_cast<float>(my));
    }
    // K-121: a later launch handed its files over (Linux, Windows): they open as macOS's requests do
    // below. Every launch brings the window forward (K-153: with the launch's activation token, which
    // a Wayland compositor wants before it lets a window come forward).
    for (gl::single::Request& r : instance.take()) {
      std::printf("single instance: request with %zu file(s), activation token %s\n", r.files.size(), r.activation.empty() ? "none" : "received");
      if (!r.files.empty()) gl::opendocs::queue(r.files);
      if (!startHidden)
        std::printf("single instance: brought forward (%s)\n", gl::activate::bringForward(window, r.activation) ? "activation token to the compositor" : "raise");
      std::fflush(stdout);
    }
    // K-119: files the system asked to open (macOS: a double click in the Finder, Open with, the Dock icon),
    // once no project is loading: as a double click in the browser, the unsaved-changes prompt first.
    if (gl::opendocs::pending() && !app.projectLoadBlocking()) {
      const std::vector<std::string> files = gl::opendocs::takeReady();
      if (hiddenRun)
        for (const std::string& f : files) std::printf("os open: %s (running)\n", f.c_str());
      std::fflush(stdout);
      if (!startHidden) {
        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(window);  // K-121
        SDL_RaiseWindow(window);
      }
      gl::opendocs::open(app, files);
    }
    fstats::since(fstats::Events, statT);
    if (graphicsLost) dealWithGraphicsLoss();
    guardedFrame(false);
    if (draglog::on()) {
      int gx = 0, gy = 0, lx = 0, ly = 0;
      const Uint32 gb = SDL_GetGlobalMouseState(&gx, &gy), lb = SDL_GetMouseState(&lx, &ly);
      SDL_Window* kf = SDL_GetKeyboardFocus();
      SDL_Window* mf = SDL_GetMouseFocus();
      char pl[200];
      std::snprintf(pl, sizeof pl, "| sdl buttons %u at %d %d global %u at %d %d keyfocus %u mousefocus %u", lb, lx, ly, gb, gx, gy, kf ? SDL_GetWindowID(kf) : 0u,
                    mf ? SDL_GetWindowID(mf) : 0u);
      draglog::frameEnd(pl);
    }
    if (failedFrames >= 3) keepsFailing();
    if (pace.enabled() && (paceEvents > 0 || paceBusy(anythingShown()))) pace.active(paceNow());  // K-277
    browserui::holdIndexWhileBusy(app);  // GitHub #66
    prof::endFrame();
    if (fstats::enabled()) fstats::engineBlocks(app.engine.serialBlocks(), app.engine.parallelBlocks(), app.engine.workerWakeups());
    fstats::endFrame();
    if (cpureport::on() && cpureport::frame(app, window, true, prof::threadCpuNow() - frameCpu0, reportGlCpu)) {  // K-142: the report is written: quit, changes discarded
      app.doc.markSaved();
      gDevQuitDiscard = true;
      SDL_Event q{};
      q.type = SDL_QUIT;
      SDL_PushEvent(&q);
    }
  }
  liveresize::uninstall();
  perfreport::memory(app, "exit");  // K-471 (--mem-report; off: nothing)
  if (framesEnded && app.doc.modified()) {  // K-327: a --frames run never asks; it saves nothing
    std::printf("--frames run ended: unsaved changes discarded (nothing saved)\n");
    std::fflush(stdout);
    app.doc.markSaved();
  }
  instance.stop();          // K-121: the next launch starts a Gridline of its own (its socket goes)
  crashui::shutdown(app);   // K-39: the user answered "save changes?"; this run's copy goes
  versionsui::shutdown(app);  // K-472 V2: what was posted is written
  crash::markCleanExit();   // what follows is teardown: a failure there still gets a report
  if (!profilePath.empty()) {
    std::string label = std::to_string(forcedSize.first) + "x" + std::to_string(forcedSize.second);
    if (prof::writeJson(profilePath, label))
      std::fprintf(stderr, "profile: %d frames -> %s\n", prof::recordedFrames(), profilePath.c_str());
  }

  if (!keepSavedLayout) layoutui::savePanes(app);  // K-297 (round 7): with the dock file, for the next start
  if (!devSaveAtExit.empty()) {
    captureHostedStates(app);
    std::fprintf(stderr, "%s %s\n", app.saveProject(devSaveAtExit) && (flpexport::wait(), exportui::waitFileJob(), true) ? "saved" : "could not save", devSaveAtExit.c_str());
  }
  // J-103: no background thread may run into static teardown (a plugin scan finishing then
  // locked the destroyed class registry mutex: "mutex lock failed", abort on quit).
  host::shutdownScan();        // the scanner child is killed; unscanned entries wait for the next start
  renderui::shutdown();        // K-254: a render preview still running stops
  mixcheckui::shutdown();      // a running Mix check too
  exportui::shutdown();        // a running audio export / render to sampler is cancelled and joined
  stemsui::shutdown();         // J-191: a running stem split / model download likewise
  cliptoolsui::shutdown();     // a running Audio tools job likewise
  s2mui::shutdown();           // K-259: a running Sample to MIDI job likewise
  receiptui::shutdown();       // J-219: a running Track Receipt measurement likewise
  j59::shutdownRenderSampler();
  browserui::shutdownIndex();  // J-46: no worker left running into static teardown
  updui::shutdown();           // J-89: a running installer download is cancelled
  splashupd::shutdown();       // an update download moved to the background stops (kept for the next start)
  urlimportui::shutdown();     // J-192: running downloads / conversions are stopped
  app.shutdownProjectLoad();   // J-167: a load in progress stops; its reader is joined
  // K-9: the project is dealt with by now; a plugin that never returns from closing (a bridged
  // one whose Windows side hangs) must not leave an invisible process behind.
  std::thread([] { gl::threads::setName("gl-quit-guard");
    std::this_thread::sleep_for(std::chrono::seconds(20));
    std::fprintf(stderr, "quit: a plugin did not close in 20 seconds, leaving anyway\n");
    std::_Exit(0);
  }).detach();
  closeAllHostedEditors(app);
  settleClosingHostedEditors();
  if (videoOut) std::fclose(videoOut);
  if (videoAudio) std::fclose(videoAudio);
  if (frameClock) host::native::frameClockStop();
  if (gDevice) SDL_CloseAudioDevice(gDevice);
  if (gInDevice) SDL_CloseAudioDevice(gInDevice);  // (SDL_Quit would too; explicit, like the output)
  gAsio.close();  // K-6: the driver stops before the engine goes
  gWasapi.close();  // K-95: stop WASAPI Exclusive render thread before the engine goes
  gJackRetry.stop();
  gJack.close();  // K-357: JACK client stops before the engine goes
  araui::shutdown();  // K-465: ARA editors and documents, while the windows still exist
  // J-103: the static sample cache's decoders and the clip render thread are joined here,
  // not by their static destructors (a decode or render still running then would use
  // statics already destroyed). Offline work after this point decodes / renders inline.
  // FRZ-1118 (0.7.8): a decoder stuck on a drive that stopped answering is waited for two seconds, not for
  // the 20 s quit guard above.
  const bool decodersDone = sampleCache().shutdown(2000);
  if (!decodersDone) std::fprintf(stderr, "quit: a sample decoder did not finish in 2 seconds (a drive that does not answer?), leaving it\n");
  stretch::shutdownClipRenderer();
  layoutui::releaseSnapshot();  // K-112: the switch snapshot's texture, while the context is current
  endlessdrag::shutdown();      // GitHub #93: the pointer shown again, should a drag still hold it
  finishIconPrewarm();          // K-471 P6: a session shorter than 120 frames; the icon workers joined
  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplSDL2_Shutdown();
  ImGui::DestroyContext();
  SDL_GL_DeleteContext(gl);
#ifdef __linux__
  linuxgestures::uninstallNative();  // K-410 Part 2
#endif
  audit::modCoverWrite(app.doc.song());  // K-476 M0: GRIDLINE_DEV_MODCOVER (controls without a modulation overlay)
  gesture::native::uninstall();
  gGestureMainWindow = nullptr;
  screenreader::stop();  // K-475 A7
  SDL_DestroyWindow(window);
  dragout::shutdown();
  SDL_Quit();
  const int exitCode = browserui::auditIssueCount() > 0 ? 1 : 0;  // Q-7: --layout-audit fails on any inset issue
  if (!decodersDone || backgroundReadsRunning() > 0) {  // FRZ-1118 (0.7.8): a stuck reader would run into static destruction
    std::fflush(nullptr);
    std::_Exit(exitCode);
  }
  if (hostedEditorAbandoned()) {  // K-37: nothing may tear the bridge down around that thread
    std::fprintf(stderr, "quit: a plugin's interface never closed, leaving without teardown\n");
    std::fflush(nullptr);
    std::_Exit(exitCode);
  }
  return exitCode;
}

#if defined(_WIN32)
// Windows GUI entry: the command line as UTF-8 arguments (the process code page is UTF-8 too,
// see assets/windows/gridline.manifest), then main().
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  int argc = 0;
  wchar_t** wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
  std::vector<std::string> args;
  for (int i = 0; i < argc; ++i) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, nullptr, 0, nullptr, nullptr);
    std::string a(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, a.data(), n, nullptr, nullptr);
    args.push_back(a);
  }
  LocalFree(wargv);
  std::vector<char*> argv;
  for (auto& a : args) argv.push_back(a.data());
  argv.push_back(nullptr);
  return main(argc, argv.data());
}
#endif
