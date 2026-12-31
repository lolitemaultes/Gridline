// Gridline — minimal CLAP plugin used by the host tests (built in-tree as
// GridlineTest.clap; never installed). Written against the CLAP headers only.
//   "org.gridline.test.synth"  instrument: one sine voice, CLAP + MIDI note
//       dialects, tuning note expression, MIDI pitch bend (+-2 semitones), a
//       second output port ("Sub", one octave lower); MIDI CC 20 makes it
//       report a Gain edit as if made in its own editor; key 1 crashes it on
//       purpose (sandbox test). Gain is modulatable (PARAM_MOD). "Echo" sends
//       every note it receives back out one octave higher (note output
//       port, like an arpeggiator). Two presets through preset discovery
//       (plugin location) + preset-load. Its own interface on macOS (a
//       fixed 320 x 200 Cocoa view, clap.gui).
//   "org.gridline.test.gain"   effect: level (applied sample-accurately),
//       sidechain input mixed in by a parameter, 16 samples latency or 64
//       with "Long" (asks the host for a restart), a bypass parameter.
// Both record what the host told them (transport, render mode) in a probe
// the tests read through the exported gridline_clap_probe().
#include <stdexcept>
#include <clap/clap.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <limits>
#include <new>
#include <thread>
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#if defined(__OpenBSD__)
#include <pthread_np.h>
#endif
#endif

#include "../common/TestEnv.h"
#include "Probe.h"
#if defined(__APPLE__) || defined(GRIDLINE_TEST_X11_VIEW)
#include "../common/TestView.h"
#endif

namespace {

GridlineClapProbe gProbe;
void logAll(bool on, int key, int offset) {
  gProbe.all.frames = gProbe.notes.frames;
  gProbe.all.add(on, key, -1, offset);
}
void logNote(bool on, int key, int id, int offset) {
  gProbe.notes.add(on, key, id, offset);
  logAll(on, key, offset);
}
// K-321: a call that belongs to the interface thread (Probe.h uiThread).
void uiCall() {
  if (gProbe.uiThread != std::thread::id() && gProbe.uiThread != std::this_thread::get_id()) ++gProbe.offUiThread;
}

// K-473: faults on purpose for the plugin-safety tests. GRIDLINE_TEST_PLUGIN_FAULT names one (the test
// gain effect only): process (a crash while processing), process-audio (the same, but only on the audio
// thread itself), process-pool (only on one of the audio helper threads; elsewhere the block takes 3 ms, so
// that two such effects are worth sharing out), state (while taking a saved state), editor-open
// (while opening its interface), thread (on a thread of its own, started when it is activated),
// hang-process (processing never returns), slow:<microseconds> (each block takes that long).
volatile int gFaultZero = 0;
const char* faultWanted() {
  const char* f = testEnv("GRIDLINE_TEST_PLUGIN_FAULT");
  return f ? f : "";
}
bool fault(const char* kind) { return std::strcmp(faultWanted(), kind) == 0; }
// Whether this block runs on one of Gridline's audio helper threads (engine/WorkerPool names them).
bool onPoolThread() {
#if defined(_WIN32)
  // (GetThreadDescription: Windows 10 1607 and later, looked up as core/ThreadName does.)
  using GetDesc = HRESULT(WINAPI*)(HANDLE, PWSTR*);
  HMODULE k = GetModuleHandleW(L"kernel32.dll");
  const auto get = k ? reinterpret_cast<GetDesc>(reinterpret_cast<void*>(GetProcAddress(k, "GetThreadDescription"))) : nullptr;
  PWSTR w = nullptr;
  if (!get || get(GetCurrentThread(), &w) < 0 || !w) return false;
  const bool pool = std::wcscmp(w, L"gl-audio-pool") == 0;
  LocalFree(w);
  return pool;
#else
  char name[32] = {};
#if defined(__OpenBSD__)
  pthread_get_name_np(pthread_self(), name, sizeof name);
#else
  pthread_getname_np(pthread_self(), name, sizeof name);
#endif
  return std::strcmp(name, "gl-audio-pool") == 0;
#endif
}
// K-473 S3: GRIDLINE_TEST_GAIN_LATENCY="<short>:<long>" sets the gain's two latencies (default 16 and 64,
// at most 1023), switched by its Long parameter through a restart as before.
int gainLatencyFor(bool longMode) {
  int sh = 16, lo = 64;
  if (const char* e = testEnv("GRIDLINE_TEST_GAIN_LATENCY"); e && *e) {
    sh = std::atoi(e);
    if (const char* c = std::strchr(e, ':')) lo = std::atoi(c + 1);
  }
  const int v = longMode ? lo : sh;
  return v < 0 ? 0 : v > 1023 ? 1023 : v;
}
void crashHere() { *reinterpret_cast<volatile int*>(static_cast<uintptr_t>(gFaultZero + 8)) = 1; }
void spinFor(int us) {
  const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(us);
  while (std::chrono::steady_clock::now() < until) {
  }
}
// K-474 M9: "synth-slow:<microseconds>" makes the test synth's blocks that slow (the gain's "slow:" stays
// the gain's alone).
void slowBlock(const char* prefix = "slow:") {
  const char* f = faultWanted();
  const size_t k = std::strlen(prefix);
  if (std::strncmp(f, prefix, k) != 0) return;
  spinFor(std::atoi(f + k));
}

// K-506: GRIDLINE_TEST_PLUGIN_FAULT can also name host calls the gain's interface (GRIDLINE_TEST_GAIN_GUI)
// makes the wrong way: a comma list of ui-restart, ui-resize, ui-reenter, ui-edit, ui-dirty, ui-show, or
// ui-all (all of those); ui-closed (not in ui-all) says its interface is gone (closed(true)). They are made
// from its timer, from inside the host's gui and state calls, and (ui-edit) in its next flush or process.
bool uiFault(const char* w) {
  const char* e = faultWanted();
  const size_t n = std::strlen(w);
  auto has = [e](const char* x, size_t len) {
    for (const char* p = e; (p = std::strstr(p, x)) != nullptr; p += len)
      if ((p == e || p[-1] == ',') && (p[len] == 0 || p[len] == ',')) return true;
    return false;
  };
  return has(w, n) || (std::strcmp(w, "ui-closed") != 0 && has("ui-all", 6));
}
bool anyUiFault() {
  for (const char* w : {"ui-restart", "ui-resize", "ui-reenter", "ui-edit", "ui-dirty", "ui-show", "ui-closed"})
    if (uiFault(w)) return true;
  return false;
}

// K-567: GRIDLINE_TEST_SYNTH makes the test synth ring on, as real instruments do (a comma list, read when
// it is made): release=<seconds to -60 dB after the note-off>, trem=<Hz, full depth, on the release>,
// ignore (deaf to All Notes Off, All Sound Off and chokes; its release goes on), drone (a sound of its
// own that never ends), dronetrem=<Hz, full depth>, latency=<samples>, midi (takes MIDI notes only).
// It then has eight voices and follows the sustain pedal.
double synthWish(const char* name, double none) {
  const char* e = testEnv("GRIDLINE_TEST_SYNTH");
  if (!e) return none;
  const size_t n = std::strlen(name);
  for (const char* p = e; p; p = std::strchr(p, ',')) {
    if (*p == ',') ++p;
    if (std::strncmp(p, name, n) != 0) continue;
    if (p[n] == '=') return std::atof(p + n + 1);
    if (p[n] == 0 || p[n] == ',') return 1;
  }
  return none;
}
struct Ringing {
  struct Voice {
    bool on = false, held = false, pedalled = false;
    int key = 60, channel = 0;
    double amp = 0, phase = 0, released = 0;  // released: samples since
  } voice[8];
  bool active = false, ignore = false, drone = false, pedal[16] = {};
  double release = 0, trem = 0, droneTrem = 0, dronePhase = 0, droneClock = 0;
  int latency = 0, pos = 0, next = 0;
  float late[4][8192] = {};
  void configure() {
    active = testEnv("GRIDLINE_TEST_SYNTH") != nullptr;
    ignore = synthWish("ignore", 0) > 0, drone = synthWish("drone", 0) > 0;
    release = synthWish("release", 0), trem = synthWish("trem", 0), droneTrem = synthWish("dronetrem", 0);
    latency = std::clamp(static_cast<int>(synthWish("latency", 0)), 0, 8191);
  }
  void on(int channel, int key, double amp) {
    Voice& v = voice[next++ & 7];
    v = Voice{};
    v.on = v.held = true, v.key = key, v.channel = channel, v.amp = amp;
  }
  void off(int channel, int key) {
    for (Voice& v : voice)
      if (v.held && v.channel == channel && v.key == key) v.held = false, v.pedalled = pedal[channel & 15];
  }
  void sustain(int channel, bool down) {
    pedal[channel] = down;
    if (!down)
      for (Voice& v : voice)
        if (v.channel == channel) v.pedalled = false;
  }
  void end(int channel, bool now) {  // -1: every channel
    if (ignore) return;
    for (Voice& v : voice)
      if (channel < 0 || v.channel == channel) {
        v.held = v.pedalled = false;
        if (now) v.on = false;
      }
  }
  void sample(double sr, double gain, float* o) {  // main L, R, sub L, R
    double x = 0, sub = 0;
    for (Voice& v : voice) {
      if (!v.on) continue;
      double g = v.amp * gain;
      if (!v.held && !v.pedalled) {
        if (release <= 0) { v.on = false; continue; }
        const double t = v.released++ / sr;
        g *= std::pow(10.0, -3.0 * t / release);
        if (trem > 0) g *= 0.5 + 0.5 * std::cos(2.0 * M_PI * trem * t);
        if (t > 2 * release) { v.on = false; continue; }
      }
      v.phase += 440.0 * std::pow(2.0, (v.key - 69.0) / 12.0) / sr;
      x += g * std::sin(2.0 * M_PI * v.phase), sub += g * std::sin(M_PI * v.phase);
    }
    if (drone) {
      dronePhase += 220.0 / sr;
      const double g = 0.2 * (droneTrem > 0 ? 0.5 + 0.5 * std::cos(2.0 * M_PI * droneTrem * droneClock / sr) : 1.0);
      ++droneClock;
      x += g * std::sin(2.0 * M_PI * dronePhase);
    }
    const float now[4] = {static_cast<float>(x), static_cast<float>(x), static_cast<float>(sub), static_cast<float>(sub)};
    for (int c = 0; c < 4; ++c) {
      late[c][pos] = now[c];
      o[c] = late[c][(pos - latency) & 8191];
    }
    pos = (pos + 1) & 8191;
  }
};

struct Synth {
  Ringing ring;  // K-567
  clap_plugin_t plugin;
  const clap_host_t* host;
  double sr = 48000;
  std::atomic<double> gain{0.5}, wave{0}, mode{0}, echo{0};
  double mod = 0;  // modulation on Gain (audio thread)
  std::atomic<int32_t> notes{0};
  int32_t noteId = -1;
  int key = 60;
  double tuning = 0, expr = 0, bend = 0, amp = 0, phase = 0, subPhase = 0;
  bool gui = false;     // clap.gui created
  void* view = nullptr;  // its view (macOS; Linux with GRIDLINE_TEST_X11_GUI)
};

struct Gain {
  clap_plugin_t plugin;
  const clap_host_t* host;
  std::atomic<double> level{1.0}, side{0.0}, longMode{0}, bypass{0};
  std::atomic<int> latency{16};
  float delay[2][1024] = {};  // (K-473 S3: room for GRIDLINE_TEST_GAIN_LATENCY up to 1023)
  int pos = 0;
  bool active = false;
  bool gui = false;      // GRIDLINE_TEST_GAIN_GUI: clap.gui created
  void* view = nullptr;  // its view (macOS)
  // Interface trouble on purpose (plugin window stress tests, GRIDLINE_TEST_GUI_* below).
  uint32_t guiW = 320, guiH = 200;
  clap_id timer = CLAP_INVALID_ID;
  std::chrono::steady_clock::time_point shownAt{};
  bool shown = false, busyDone = false;
  int ticks = 0;
  std::atomic<int> uiEdits{0};  // K-506: wrong edits waiting for the next flush / process call
  int sizeDepth = 0;            // K-506: set_size / adjust_size nesting
};

enum : clap_id { kGain = 1, kWave = 2, kMode = 3, kEcho = 4, kLevel = 10, kSide = 11, kLong = 12, kBypass = 13 };

const char* const kSynthFeatures[] = {CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER, CLAP_PLUGIN_FEATURE_STEREO, nullptr};
const char* const kGainFeatures[] = {CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, CLAP_PLUGIN_FEATURE_UTILITY, nullptr};

const clap_plugin_descriptor_t kSynthDesc = {CLAP_VERSION_INIT, "org.gridline.test.synth", "Gridline Test Synth (CLAP)", "Gridline Tests", "", "", "",
                                             "1.0.0", "test instrument", kSynthFeatures};
const clap_plugin_descriptor_t kGainDesc = {CLAP_VERSION_INIT, "org.gridline.test.gain", "Gridline Test Gain (CLAP)", "Gridline Tests", "", "", "",
                                            "1.0.0", "test effect", kGainFeatures};

Synth* synthOf(const clap_plugin_t* p) { return static_cast<Synth*>(p->plugin_data); }
Gain* gainOf(const clap_plugin_t* p) { return static_cast<Gain*>(p->plugin_data); }
void gainUiEdits(Gain* g, const clap_output_events_t* out);  // K-506 (below)
void gainUiCalls(Gain* g, const char* where);

template <class T>
bool writeAll(const clap_ostream_t* s, const T& v) {
  return s->write(s, &v, sizeof v) == static_cast<int64_t>(sizeof v);
}
template <class T>
bool readAll(const clap_istream_t* s, T& v) {
  return s->read(s, &v, sizeof v) == static_cast<int64_t>(sizeof v);
}

void setName(char* dst, const char* src) {
  std::strncpy(dst, src, CLAP_NAME_SIZE - 1);
  dst[CLAP_NAME_SIZE - 1] = 0;
}

void noteTransport(const clap_process_t* pr) {
  if (!pr->transport) return;
  gProbe.transport = *pr->transport;
  gProbe.hadTransport = true;
  ++gProbe.transports;
  gProbe.lastFrames = pr->frames_count;
  const int num = pr->transport->tsig_num;
  if (num != gProbe.lastTsig) {
    if (gProbe.tsigChanges < 8) {
      gProbe.tsigNum[gProbe.tsigChanges] = num;
      gProbe.tsigBeats[gProbe.tsigChanges] = static_cast<double>(pr->transport->song_pos_beats) / static_cast<double>(CLAP_BEATTIME_FACTOR);
    }
    ++gProbe.tsigChanges;
    gProbe.lastTsig = num;
  }
}

// ---------------------------------------------------------------- synth

void synthParam(Synth* s, clap_id id, double v) {
  if (id == kGain) s->gain = v;
  if (id == kWave) s->wave = v;
  if (id == kMode) s->mode = v;
  if (id == kEcho) s->echo = v;
}

void echoNote(const clap_event_note_t* n, const clap_output_events_t* out) {
  clap_event_note_t o = *n;
  o.header.size = sizeof o;
  o.port_index = 0;
  o.key = n->key + 12 <= 127 ? n->key + 12 : n->key;
  o.note_id = -1;
  out->try_push(out, &o.header);
}

void synthEvent(Synth* s, const clap_event_header_t* h, const clap_output_events_t* out) {
  if (h->space_id != CLAP_CORE_EVENT_SPACE_ID) return;
  switch (h->type) {
    case CLAP_EVENT_NOTE_ON: {
      auto* n = reinterpret_cast<const clap_event_note_t*>(h);
      if (n->key == 1) std::abort();  // crash on purpose (sandbox tests)
      logNote(true, n->key, n->note_id, static_cast<int>(h->time));
      if (n->channel >= 0 && n->channel < 16) gProbe.noteChannels |= 1u << n->channel;
      if (s->ring.active) {
        s->ring.on(n->channel < 0 ? 0 : n->channel & 15, n->key, n->velocity);
        break;
      }
      s->noteId = n->note_id;
      s->key = n->key;
      s->tuning = s->expr = 0;
      s->amp = n->velocity;
      s->phase = s->subPhase = 0;
      ++s->notes;
      if (s->echo.load() >= 0.5 && out) echoNote(n, out);
      break;
    }
    case CLAP_EVENT_NOTE_OFF: {
      auto* n = reinterpret_cast<const clap_event_note_t*>(h);
      ++gProbe.noteOffs;
      logNote(false, n->key, n->note_id, static_cast<int>(h->time));
      if (n->note_id == s->noteId || n->note_id == -1) s->amp = 0;
      s->ring.off(n->channel < 0 ? 0 : n->channel & 15, n->key);
      if (s->echo.load() >= 0.5 && out) echoNote(n, out);
      break;
    }
    case CLAP_EVENT_NOTE_CHOKE: {  // K-567
      auto* n = reinterpret_cast<const clap_event_note_t*>(h);
      const bool all = n->key < 0 && n->channel < 0 && n->port_index < 0 && n->note_id < 0;
      ++gProbe.chokes;
      if (all) ++gProbe.chokesAll, s->amp = 0, s->ring.end(-1, true);
      break;
    }
    case CLAP_EVENT_NOTE_EXPRESSION: {
      auto* e = reinterpret_cast<const clap_event_note_expression_t*>(h);
      if (e->expression_id == CLAP_NOTE_EXPRESSION_TUNING && (e->note_id == s->noteId || e->note_id == -1)) s->expr = e->value;
      if (e->expression_id == CLAP_NOTE_EXPRESSION_PRESSURE) gProbe.exprPressure = e->value;  // K-99
      if (e->expression_id == CLAP_NOTE_EXPRESSION_BRIGHTNESS) gProbe.exprBrightness = e->value;
      break;
    }
    case CLAP_EVENT_PARAM_VALUE: {
      auto* p = reinterpret_cast<const clap_event_param_value_t*>(h);
      synthParam(s, p->param_id, p->value);
      break;
    }
    case CLAP_EVENT_PARAM_MOD: {
      auto* m = reinterpret_cast<const clap_event_param_mod_t*>(h);
      if (m->param_id == kGain) s->mod = gProbe.lastMod = m->amount;
      break;
    }
    case CLAP_EVENT_MIDI: {
      auto* m = reinterpret_cast<const clap_event_midi_t*>(h);
      const int st = m->data[0] & 0xF0;
      if (st == 0x90 || st == 0x80) logNote(st == 0x90 && m->data[2] > 0, m->data[1], -1, static_cast<int>(h->time));
      if (st == 0xB0) logAll(true, 1000 + 128 * m->data[1] + m->data[2], static_cast<int>(h->time));
      if (st == 0xC0) logAll(true, 100000 + m->data[1], static_cast<int>(h->time));
      if (st == 0xE0) s->bend = (((m->data[1] & 0x7F) | ((m->data[2] & 0x7F) << 7)) - 8192) / 8192.0 * 2.0;
      if (s->ring.active) {  // K-567
        const int ch = m->data[0] & 15;
        if (st == 0x90 && m->data[2] > 0) s->ring.on(ch, m->data[1], m->data[2] / 127.0);
        else if (st == 0x80 || st == 0x90) s->ring.off(ch, m->data[1]);
        if (st == 0xB0 && m->data[1] == 64) s->ring.sustain(ch, m->data[2] >= 64);
        if (st == 0xB0 && (m->data[1] == 120 || m->data[1] == 123)) s->ring.end(ch, m->data[1] == 120);
      } else if (st == 0x90 && m->data[2] > 0) {
        s->key = m->data[1];
        s->amp = m->data[2] / 127.0;
        s->noteId = -1;
        ++s->notes;
      }
      if (st == 0x80 || (st == 0x90 && m->data[2] == 0)) s->amp = 0;
      if (st == 0x90 && m->data[2] > 0) gProbe.noteChannels |= 1u << (m->data[0] & 15);
      if (st == 0xB0 && m->data[1] == 100) gProbe.rpnMsb[m->data[0] & 15] = m->data[2];
      if (st == 0xB0 && m->data[1] == 6) {  // data entry: RPN 6 = MPE zone, RPN 0 = bend range
        const int ch = m->data[0] & 15;
        if (ch == 0 && gProbe.rpnMsb[0] == 6) gProbe.mpeZone = m->data[2];
        if (ch == 1 && gProbe.rpnMsb[1] == 0) gProbe.mpeRange = m->data[2];
      }
      if (st == 0xD0) gProbe.chanPressure = m->data[1], gProbe.exprChannel = m->data[0] & 15;  // K-99
      if (st == 0xB0 && m->data[1] == 74) gProbe.cc74 = m->data[2], gProbe.exprChannel = m->data[0] & 15;
      if (st == 0xA0) gProbe.polyPressure = m->data[2];
      if (st == 0xB0 && m->data[1] == 123) ++gProbe.allNotesOff, s->amp = 0;
      if (st == 0xB0 && m->data[1] == 120) ++gProbe.allSoundOff, s->amp = 0;
      if (st == 0xB0 && m->data[1] == 120) gProbe.soundOffChannels |= 1u << (m->data[0] & 15);
      if (st == 0xB0 && m->data[1] == 64 && m->data[2] == 0) ++gProbe.sustainOff;
      if (st == 0xB0 && m->data[1] == 20 && out) {  // behave like an edit in the plugin's own editor
        clap_event_param_gesture_t g{};
        g.header = {sizeof g, h->time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_GESTURE_BEGIN, 0};
        g.param_id = kGain;
        out->try_push(out, &g.header);
        clap_event_param_value_t v{};
        v.header = {sizeof v, h->time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
        v.param_id = kGain;
        v.note_id = -1;
        v.port_index = v.channel = v.key = -1;
        v.value = (m->data[2] & 0x7F) / 127.0;
        s->gain = v.value;
        out->try_push(out, &v.header);
        g.header.type = CLAP_EVENT_PARAM_GESTURE_END;
        out->try_push(out, &g.header);
      }
      break;
    }
    default:
      break;
  }
}

clap_process_status synthProcess(const clap_plugin_t* p, const clap_process_t* pr) {
  while (gProbe.hold) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  if (gProbe.throwInProcess) throw std::runtime_error("read: Connection reset by peer");
  slowBlock("synth-slow:");
  Synth* s = synthOf(p);
  noteTransport(pr);
  const uint32_t n = pr->frames_count;
  const uint32_t ne = pr->in_events->size(pr->in_events);
  uint32_t ei = 0;
  float* L = pr->audio_outputs_count > 0 ? pr->audio_outputs[0].data32[0] : nullptr;
  float* R = pr->audio_outputs_count > 0 ? pr->audio_outputs[0].data32[1] : nullptr;
  float* SL = pr->audio_outputs_count > 1 ? pr->audio_outputs[1].data32[0] : nullptr;
  float* SR = pr->audio_outputs_count > 1 ? pr->audio_outputs[1].data32[1] : nullptr;
  for (uint32_t i = 0; i < n; ++i) {
    while (ei < ne) {
      const clap_event_header_t* h = pr->in_events->get(pr->in_events, ei);
      if (h->time > i) break;
      synthEvent(s, h, pr->out_events);
      ++ei;
    }
    if (s->ring.active) {  // K-567
      float o[4];
      s->ring.sample(s->sr, std::fmin(1.0, std::fmax(0.0, s->gain.load() + s->mod)), o);
      if (L) L[i] = o[0], R[i] = o[1];
      if (SL) SL[i] = o[2], SR[i] = o[3];
      continue;
    }
    float o = 0, sub = 0;
    if (s->amp > 0) {
      double f = 440.0 * std::pow(2.0, (s->key + s->tuning + s->expr + s->bend - 69.0) / 12.0);
      s->phase += f / s->sr;
      s->phase -= std::floor(s->phase);
      s->subPhase += 0.5 * f / s->sr;
      s->subPhase -= std::floor(s->subPhase);
      double x = std::sin(2.0 * M_PI * s->phase);
      if (s->wave.load() >= 0.5) x = x >= 0 ? 1.0 : -1.0;
      const double g = std::fmin(1.0, std::fmax(0.0, s->gain.load() + s->mod));
      o = static_cast<float>(x * s->amp * g);
      sub = static_cast<float>(std::sin(2.0 * M_PI * s->subPhase) * s->amp * g);
    }
    if (L) L[i] = R[i] = o;
    if (SL) SL[i] = SR[i] = sub;
  }
  while (ei < ne) synthEvent(s, pr->in_events->get(pr->in_events, ei++), pr->out_events);
  gProbe.notes.frames += n;
  return CLAP_PROCESS_CONTINUE;
}

uint32_t synthParamCount(const clap_plugin_t*) { return 4; }
bool synthParamInfo(const clap_plugin_t*, uint32_t i, clap_param_info_t* info) {
  if (i > 3) return false;
  std::memset(info, 0, sizeof *info);
  info->flags = CLAP_PARAM_IS_AUTOMATABLE;
  if (i == 0) {
    info->id = kGain;
    setName(info->name, "Gain");
    info->min_value = 0;
    info->max_value = 1;
    info->default_value = 0.5;
    info->flags |= CLAP_PARAM_IS_MODULATABLE;
  } else if (i == 1) {
    info->id = kWave;
    setName(info->name, "Square");
    info->flags |= CLAP_PARAM_IS_STEPPED;
    info->max_value = 1;
  } else if (i == 2) {
    info->id = kMode;
    setName(info->name, "Mode");
    info->flags |= CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_ENUM;
    info->max_value = 2;
  } else {
    info->id = kEcho;
    setName(info->name, "Echo");
    info->flags |= CLAP_PARAM_IS_STEPPED;
    info->max_value = 1;
  }
  return true;
}
bool synthParamValue(const clap_plugin_t* p, clap_id id, double* v) {
  Synth* s = synthOf(p);
  if (id == kGain) *v = s->gain;
  else if (id == kWave) *v = s->wave;
  else if (id == kMode) *v = s->mode;
  else if (id == kEcho) *v = s->echo;
  else return false;
  return true;
}
bool synthParamText(const clap_plugin_t*, clap_id id, double v, char* out, uint32_t cap) {
  static const char* const modes[] = {"Soft", "Hard", "Fold"};
  if (id == kWave) std::snprintf(out, cap, "%s", v >= 0.5 ? "Square" : "Sine");
  else if (id == kMode) std::snprintf(out, cap, "%s", modes[std::lround(std::fmin(std::fmax(v, 0.0), 2.0))]);
  else if (id == kEcho) std::snprintf(out, cap, "%s", v >= 0.5 ? "On" : "Off");
  else std::snprintf(out, cap, "%.2f x", v);
  return true;
}
bool synthTextParam(const clap_plugin_t*, clap_id, const char*, double*) { return false; }
void synthFlush(const clap_plugin_t* p, const clap_input_events_t* in, const clap_output_events_t* out) {
  for (uint32_t i = 0; i < in->size(in); ++i) synthEvent(synthOf(p), in->get(in, i), out);
}
const clap_plugin_params_t kSynthParams = {synthParamCount, synthParamInfo, synthParamValue, synthParamText, synthTextParam, synthFlush};

bool synthSave(const clap_plugin_t* p, const clap_ostream_t* st) {
  Synth* s = synthOf(p);
  const double g = s->gain, w = s->wave, m = s->mode;
  const int32_t n = s->notes;
  return writeAll(st, g) && writeAll(st, w) && writeAll(st, m) && writeAll(st, n);
}
bool synthLoad(const clap_plugin_t* p, const clap_istream_t* st) {
  Synth* s = synthOf(p);
  double g, w, m;
  int32_t n;
  if (!readAll(st, g) || !readAll(st, w) || !readAll(st, m) || !readAll(st, n)) return false;
  s->gain = g;
  s->wave = w;
  s->mode = m;
  s->notes = n;
  return true;
}
const clap_plugin_state_t kSynthState = {synthSave, synthLoad};

uint32_t synthPortCount(const clap_plugin_t*, bool input) { return input ? 0 : 2; }
bool synthPortGet(const clap_plugin_t*, uint32_t i, bool input, clap_audio_port_info_t* info) {
  if (input || i > 1) return false;
  info->id = i;
  setName(info->name, i == 0 ? "Out" : "Sub");
  info->flags = i == 0 ? CLAP_AUDIO_PORT_IS_MAIN : 0;
  info->channel_count = 2;
  info->port_type = CLAP_PORT_STEREO;
  info->in_place_pair = CLAP_INVALID_ID;
  return true;
}
const clap_plugin_audio_ports_t kSynthPorts = {synthPortCount, synthPortGet};

uint32_t noteCount(const clap_plugin_t*, bool) { return 1; }
bool noteGet(const clap_plugin_t*, uint32_t i, bool input, clap_note_port_info_t* info) {
  if (i != 0) return false;
  info->id = 0;
  const bool midiOnly = synthWish("midi", 0) > 0;  // K-567
  info->supported_dialects = (midiOnly ? 0u : static_cast<uint32_t>(CLAP_NOTE_DIALECT_CLAP)) | CLAP_NOTE_DIALECT_MIDI;
  info->preferred_dialect = midiOnly ? CLAP_NOTE_DIALECT_MIDI : CLAP_NOTE_DIALECT_CLAP;
  setName(info->name, input ? "Notes" : "Echo");
  return true;
}
const clap_plugin_note_ports_t kNotePorts = {noteCount, noteGet};

bool renderHard(const clap_plugin_t*) { return false; }
bool renderSet(const clap_plugin_t*, clap_plugin_render_mode m) {
  gProbe.renderMode = m;
  return true;
}
const clap_plugin_render_t kRender = {renderHard, renderSet};

bool presetFromLocation(const clap_plugin_t* p, uint32_t kind, const char*, const char* key) {
  if (kind != CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN || !key) return false;
  Synth* s = synthOf(p);
  if (!std::strcmp(key, "soft")) s->gain = 0.2;
  else if (!std::strcmp(key, "loud")) s->gain = 0.9;
  else return false;
  return true;
}
const clap_plugin_preset_load_t kPresetLoad = {presetFromLocation};

// GRIDLINE_TEST_PLAIN_GUI: an interface that draws nothing and takes any window (messages and
// threads of interface calls, on any system, in the process that loads the plugin);
// GRIDLINE_TEST_GUI_CLOSE_HANGS: closing it never returns (a plugin hanging behind a bridge);
// GRIDLINE_TEST_GUI_CLOSE_MS=<ms>: closing it takes that long.
bool plainGui() { return testEnv("GRIDLINE_TEST_PLAIN_GUI") != nullptr; }

#if defined(__APPLE__)
constexpr const char* kGuiApi = CLAP_WINDOW_API_COCOA;
#elif defined(_WIN32)
constexpr const char* kGuiApi = CLAP_WINDOW_API_WIN32;
#else
constexpr const char* kGuiApi = CLAP_WINDOW_API_X11;
#endif

// The synth's own interface: an embedded, fixed 320 x 200 view (macOS; Linux with GRIDLINE_TEST_X11_GUI set).
#if defined(__APPLE__)
bool ownGui() { return true; }
void* viewParent(const clap_window_t* win) { return win ? win->cocoa : nullptr; }
#elif defined(GRIDLINE_TEST_X11_VIEW)
bool ownGui() { return testEnv("GRIDLINE_TEST_X11_GUI") != nullptr; }
void* viewParent(const clap_window_t* win) { return win ? reinterpret_cast<void*>(static_cast<uintptr_t>(win->x11)) : nullptr; }
#else
bool ownGui() { return false; }
#endif
constexpr uint32_t kGuiW = 320, kGuiH = 200;
const clap_plugin_gui_t kSynthGui = {
    [](const clap_plugin_t*, const char* api, bool floating) {
      if (gProbe.throwInProcess) throw std::runtime_error("read: Connection reset by peer");
      return !floating && api && !std::strcmp(api, kGuiApi);
    },
    [](const clap_plugin_t*, const char** api, bool* floating) {
      *api = kGuiApi;
      *floating = false;
      return true;
    },
    [](const clap_plugin_t* p, const char* api, bool floating) {
      if (floating || !api || std::strcmp(api, kGuiApi) || synthOf(p)->gui) return false;
      synthOf(p)->gui = true;
      return true;
    },
    [](const clap_plugin_t* p) {
      Synth* s = synthOf(p);
      if (testEnv("GRIDLINE_TEST_GUI_CLOSE_HANGS"))
        for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
      // GRIDLINE_TEST_GUI_CLOSE_MS=<ms>: closing it takes that long (a heavy interface; the host waits).
      if (const char* ms = testEnv("GRIDLINE_TEST_GUI_CLOSE_MS"))
        std::this_thread::sleep_for(std::chrono::milliseconds(std::max(0, std::atoi(ms))));
#if defined(__APPLE__) || defined(GRIDLINE_TEST_X11_VIEW)
      if (s->view) {
        gridlineTestViewRemove(s->view);
        s->view = nullptr;
        --gProbe.views;
      }
#endif
      s->gui = false;
    },
    [](const clap_plugin_t*, double) { return false; },
    [](const clap_plugin_t*, uint32_t* w, uint32_t* h) {
      *w = kGuiW;
      *h = kGuiH;
      return true;
    },
    [](const clap_plugin_t*) { return false; },
    [](const clap_plugin_t*, clap_gui_resize_hints_t*) { return false; },
    [](const clap_plugin_t*, uint32_t* w, uint32_t* h) {
      *w = kGuiW;
      *h = kGuiH;
      return true;
    },
    [](const clap_plugin_t*, uint32_t w, uint32_t h) { return w == kGuiW && h == kGuiH; },
    [](const clap_plugin_t* p, const clap_window_t* win) {
      Synth* s = synthOf(p);
      // GRIDLINE_TEST_GUI_REFUSES: it has an interface but takes no window (the host learns it only when it tries).
      if (testEnv("GRIDLINE_TEST_GUI_REFUSES")) return false;
      if (plainGui()) return s->gui && win;
#if defined(__APPLE__) || defined(GRIDLINE_TEST_X11_VIEW)
      if (!s->gui || s->view || !viewParent(win)) return false;
      s->view = gridlineTestViewAttach(viewParent(win), kGuiW, kGuiH, "CLAP test interface", 0.18f, 0.48f, 0.30f);
      if (s->view) ++gProbe.views;
      return s->view != nullptr;
#else
      return false;
#endif
    },
    [](const clap_plugin_t*, const clap_window_t*) { return false; },
    [](const clap_plugin_t*, const char*) {},
    [](const clap_plugin_t*) { return true; },
    [](const clap_plugin_t*) { return true; },
};

uint32_t synthLatency(const clap_plugin_t* p) { return static_cast<uint32_t>(synthOf(p)->ring.latency); }
const clap_plugin_latency_t kSynthLatency = {synthLatency};

const void* synthExt(const clap_plugin_t* p, const char* id) {
  if (!std::strcmp(id, CLAP_EXT_LATENCY)) return synthOf(p)->ring.latency > 0 ? &kSynthLatency : nullptr;  // K-567
  if (!std::strcmp(id, CLAP_EXT_GUI) && (ownGui() || plainGui())) return &kSynthGui;
  if (!std::strcmp(id, CLAP_EXT_PARAMS)) return &kSynthParams;
  if (!std::strcmp(id, CLAP_EXT_STATE)) return &kSynthState;
  if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &kSynthPorts;
  if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS)) return &kNotePorts;
  if (!std::strcmp(id, CLAP_EXT_RENDER)) return &kRender;
  if (!std::strcmp(id, CLAP_EXT_PRESET_LOAD)) return &kPresetLoad;
  return nullptr;
}

const clap_plugin_t* makeSynth(const clap_host_t* host) {
  Synth* s = new Synth;
  s->ring.configure();
  s->host = host;
  clap_plugin_t& p = s->plugin;
  p.desc = &kSynthDesc;
  p.plugin_data = s;
  p.init = [](const clap_plugin_t*) {
    uiCall();
    ++gProbe.made;
    // A plugin that loads slowly, from its third instance on (the scan makes one, the project one, a render the next).
    static std::atomic<int> made{0};
    const int n = made.fetch_add(1);
    if (const char* ms = testEnv("GRIDLINE_TEST_SLOW_NEXT_INSTANCE_MS"); ms && n > 1)
      std::this_thread::sleep_for(std::chrono::milliseconds(std::atoi(ms)));
    return true;
  };
  p.destroy = [](const clap_plugin_t* pl) {
    uiCall();
    delete synthOf(pl);
  };
  p.activate = [](const clap_plugin_t* pl, double sr, uint32_t, uint32_t) {
    uiCall();
    synthOf(pl)->sr = sr;
    return true;
  };
  p.deactivate = [](const clap_plugin_t*) {
    uiCall();
    if (testEnv("GRIDLINE_TEST_THROW_ON_CLOSE")) throw std::runtime_error("write: Broken pipe");
  };
  p.start_processing = [](const clap_plugin_t*) { return true; };
  p.stop_processing = [](const clap_plugin_t*) {};
  p.reset = [](const clap_plugin_t* pl) { synthOf(pl)->amp = 0; };
  p.process = synthProcess;
  p.get_extension = synthExt;
  p.on_main_thread = [](const clap_plugin_t*) {};
  return &s->plugin;
}

// ---------------------------------------------------------------- gain

clap_process_status gainProcess(const clap_plugin_t* p, const clap_process_t* pr) {
  if (gProbe.throwInProcess) throw std::runtime_error("read: Connection reset by peer");
  if (fault("process") || (fault("process-audio") && !onPoolThread())) crashHere();
  if (fault("process-pool")) {
    if (onPoolThread()) crashHere();
    spinFor(3000);
  }
  if (fault("hang-process"))
    for (;;) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  slowBlock();
  Gain* g = gainOf(p);
  noteTransport(pr);
  gainUiEdits(g, pr->out_events);
  if (pr->audio_inputs_count < 1 || pr->audio_outputs_count < 1) return CLAP_PROCESS_ERROR;
  const clap_audio_buffer_t& in = pr->audio_inputs[0];
  const clap_audio_buffer_t* sc = pr->audio_inputs_count > 1 ? &pr->audio_inputs[1] : nullptr;
  const clap_audio_buffer_t& out = pr->audio_outputs[0];
  const uint32_t ne = pr->in_events->size(pr->in_events);
  uint32_t ei = 0;
  const int lat = g->latency.load();
  for (uint32_t i = 0; i < pr->frames_count; ++i) {
    for (; ei < ne; ++ei) {  // sample-accurate parameter changes
      const clap_event_header_t* h = pr->in_events->get(pr->in_events, ei);
      if (h->time > i) break;
      if (h->space_id != CLAP_CORE_EVENT_SPACE_ID || h->type != CLAP_EVENT_PARAM_VALUE) continue;
      auto* v = reinterpret_cast<const clap_event_param_value_t*>(h);
      if (v->param_id == kLevel) {
        g->level = v->value;
        gProbe.lastParamTime = static_cast<int>(h->time);
      }
      if (v->param_id == kSide) g->side = v->value;
      if (v->param_id == kBypass) g->bypass = v->value;
      if (v->param_id == kLong && (v->value >= 0.5) != (g->longMode.load() >= 0.5)) {
        g->longMode = v->value;
        g->host->request_restart(g->host);  // the new latency applies after a restart
      }
    }
    const bool bypassed = g->bypass.load() >= 0.5;
    for (uint32_t c = 0; c < 2 && c < out.channel_count; ++c) {
      float x = in.data32[c][i];
      if (!bypassed) {
        x *= static_cast<float>(g->level.load());
        if (sc && c < sc->channel_count) x += sc->data32[c][i] * static_cast<float>(g->side.load());
      }
      // `lat` samples of latency (reported through clap.latency).
      g->delay[c][g->pos & 1023] = x;
      out.data32[c][i] = g->delay[c][(g->pos - lat) & 1023];
    }
    ++g->pos;
  }
  return CLAP_PROCESS_CONTINUE;
}
uint32_t gainParamCount(const clap_plugin_t*) { return 4; }
bool gainParamInfo(const clap_plugin_t*, uint32_t i, clap_param_info_t* info) {
  if (i > 3) return false;
  std::memset(info, 0, sizeof *info);
  static const clap_id ids[] = {kLevel, kSide, kLong, kBypass};
  static const char* const names[] = {"Level", "Sidechain", "Long", "Bypass"};
  info->id = ids[i];
  info->flags = CLAP_PARAM_IS_AUTOMATABLE;
  setName(info->name, names[i]);
  info->min_value = 0;
  info->max_value = i == 0 ? 2.0 : 1.0;
  info->default_value = i == 0 ? 1.0 : 0.0;
  if (i >= 2) info->flags |= CLAP_PARAM_IS_STEPPED;
  if (i == 3) info->flags |= CLAP_PARAM_IS_BYPASS;
  return true;
}
bool gainParamValue(const clap_plugin_t* p, clap_id id, double* v) {
  Gain* g = gainOf(p);
  if (id == kLevel) *v = g->level;
  else if (id == kSide) *v = g->side;
  else if (id == kLong) *v = g->longMode;
  else if (id == kBypass) *v = g->bypass;
  else return false;
  return true;
}
bool gainParamText(const clap_plugin_t*, clap_id, double v, char* out, uint32_t cap) {
  std::snprintf(out, cap, "%.2f", v);
  return true;
}
void gainFlush(const clap_plugin_t* p, const clap_input_events_t* in, const clap_output_events_t* out) {
  Gain* g = gainOf(p);
  gainUiEdits(g, out);
  for (uint32_t i = 0; i < in->size(in); ++i) {
    const clap_event_header_t* h = in->get(in, i);
    if (h->space_id != CLAP_CORE_EVENT_SPACE_ID || h->type != CLAP_EVENT_PARAM_VALUE) continue;
    auto* v = reinterpret_cast<const clap_event_param_value_t*>(h);
    if (v->param_id == kLevel) g->level = v->value;
    if (v->param_id == kSide) g->side = v->value;
    if (v->param_id == kLong) g->longMode = v->value;
    if (v->param_id == kBypass) g->bypass = v->value;
  }
}
const clap_plugin_params_t kGainParams = {gainParamCount, gainParamInfo, gainParamValue, gainParamText, synthTextParam, gainFlush};
bool gainSave(const clap_plugin_t* p, const clap_ostream_t* st) {
  gainUiCalls(gainOf(p), "save");
  const double l = gainOf(p)->level, s = gainOf(p)->side;
  return writeAll(st, l) && writeAll(st, s);
}
bool gainLoad(const clap_plugin_t* p, const clap_istream_t* st) {
  if (fault("state")) crashHere();
  gainUiCalls(gainOf(p), "load");
  double l, s;
  if (!readAll(st, l) || !readAll(st, s)) return false;
  gainOf(p)->level = l;
  gainOf(p)->side = s;
  return true;
}
const clap_plugin_state_t kGainState = {gainSave, gainLoad};
uint32_t gainPortCount(const clap_plugin_t*, bool input) { return input ? 2 : 1; }
bool gainPortGet(const clap_plugin_t*, uint32_t i, bool input, clap_audio_port_info_t* info) {
  if (i > (input ? 1u : 0u)) return false;
  info->id = i;
  setName(info->name, i == 0 ? "Main" : "Sidechain");
  info->flags = i == 0 ? CLAP_AUDIO_PORT_IS_MAIN : 0;
  info->channel_count = 2;
  info->port_type = CLAP_PORT_STEREO;
  info->in_place_pair = CLAP_INVALID_ID;
  return true;
}
const clap_plugin_audio_ports_t kGainPorts = {gainPortCount, gainPortGet};
uint32_t gainLatency(const clap_plugin_t* p) { return static_cast<uint32_t>(gainOf(p)->latency.load()); }
const clap_plugin_latency_t kGainLatency = {gainLatency};
// GRIDLINE_TEST_GAIN_GUI (0.7.8 tests): the gain gets an interface of its own like the synth's (an
// effect with a window: a mixer insert's window follows its effect when it moves). It draws on
// macOS; elsewhere it takes a window only with GRIDLINE_TEST_PLAIN_GUI, drawing nothing.
// Interfaces in trouble, for the plugin window stress tests (the gain's interface only):
//   GRIDLINE_TEST_GUI_OPEN_MS=<ms>  opening it (set_parent) takes that long;
//   GRIDLINE_TEST_GUI_BUSY_MS=<ms>  half a second after it first shows, its thread is busy that long (once per instance)
//                                   (a plugin loading a library, or holding the mouse in a loop of its own);
//   GRIDLINE_TEST_GUI_RESIZE=echo   resizable; each size the host sets is asked for again (request_resize
//                                   from inside set_size, as some plugin frameworks do);
//   GRIDLINE_TEST_GUI_RESIZE=loop   resizable; it asks for another size on every timer tick (20 a second);
//   GRIDLINE_TEST_LOG_GUI           each set_size and request_resize to stderr ("testgui ...").
int envMs(const char* name) {
  const char* e = testEnv(name);
  return e ? std::max(0, std::atoi(e)) : 0;
}
bool resizeMode(const char* mode) {
  const char* e = testEnv("GRIDLINE_TEST_GUI_RESIZE");
  return e && !std::strcmp(e, mode);
}
// GRIDLINE_TEST_RESIZABLE_GUI (K-404 tests): resizable in 20 px steps within [240..800] x [160..480].
bool gainResizableGui() { return testEnv("GRIDLINE_TEST_RESIZABLE_GUI") != nullptr; }
uint32_t snapStep(uint32_t v, uint32_t lo, uint32_t hi, uint32_t step) {
  const uint32_t clamped = std::clamp(v, lo, hi);
  return lo + ((clamped - lo) / step) * step;
}
bool guiResizable() { return resizeMode("echo") || resizeMode("loop") || gainResizableGui(); }
// GRIDLINE_TEST_GUI_SIZE=<w>x<h> (Device chain tests): the gain's interface is that fixed size
// (not resizable), e.g. 360x700, an interface taller than the panel. Default 320 x 200.
uint32_t fixedGuiW() {
  const char* e = testEnv("GRIDLINE_TEST_GUI_SIZE");
  const int w = e ? std::atoi(e) : 0;
  return w >= 64 ? static_cast<uint32_t>(w) : kGuiW;
}
uint32_t fixedGuiH() {
  const char* e = testEnv("GRIDLINE_TEST_GUI_SIZE");
  const char* x = e ? std::strchr(e, 'x') : nullptr;
  const int h = x ? std::atoi(x + 1) : 0;
  return h >= 48 ? static_cast<uint32_t>(h) : kGuiH;
}
bool logGui() { return testEnv("GRIDLINE_TEST_LOG_GUI") != nullptr; }
const clap_host_gui_t* hostGui(const Gain* g) {
  return g->host && g->host->get_extension ? static_cast<const clap_host_gui_t*>(g->host->get_extension(g->host, CLAP_EXT_GUI)) : nullptr;
}
bool gainAskSize(Gain* g, uint32_t w, uint32_t h) {
  if (logGui()) std::fprintf(stderr, "testgui request_resize %ux%u\n", w, h);
  if (const clap_host_gui_t* hg = hostGui(g)) return hg->request_resize(g->host, w, h);
  return false;
}
template <class T>
const T* hostExt(const Gain* g, const char* id) {
  return g->host && g->host->get_extension ? static_cast<const T*>(g->host->get_extension(g->host, id)) : nullptr;
}
// K-506: the wrong calls GRIDLINE_TEST_PLUGIN_FAULT asks for, made from `where` (see uiFault).
void gainUiCalls(Gain* g, const char* where) {
  if (!anyUiFault() || !g->host) return;
  ++gProbe.uiCalls;
  const bool sizing = !std::strcmp(where, "set_size") || !std::strcmp(where, "adjust_size") || !std::strcmp(where, "destroy");
  if (uiFault("ui-restart")) {
    g->host->request_restart(g->host);
    g->host->request_process(g->host);
    g->host->request_callback(g->host);
    if (auto* l = hostExt<clap_host_latency_t>(g, CLAP_EXT_LATENCY)) l->changed(g->host);
    if (auto* t = hostExt<clap_host_tail_t>(g, CLAP_EXT_TAIL)) t->changed(g->host);
    if (auto* pr = hostExt<clap_host_params_t>(g, CLAP_EXT_PARAMS)) {
      pr->rescan(g->host, CLAP_PARAM_RESCAN_VALUES | CLAP_PARAM_RESCAN_TEXT | CLAP_PARAM_RESCAN_INFO | CLAP_PARAM_RESCAN_ALL);
      pr->clear(g->host, kLevel, CLAP_PARAM_CLEAR_ALL);
      pr->clear(g->host, 999, CLAP_PARAM_CLEAR_ALL);
    }
    if (auto* ap = hostExt<clap_host_audio_ports_t>(g, CLAP_EXT_AUDIO_PORTS)) ap->rescan(g->host, 0xFFFFFFFFu);
    if (auto* np = hostExt<clap_host_note_ports_t>(g, CLAP_EXT_NOTE_PORTS)) np->rescan(g->host, 0xFFFFFFFFu);
  }
  if (uiFault("ui-edit")) {
    g->uiEdits.store(1);
    if (auto* pr = hostExt<clap_host_params_t>(g, CLAP_EXT_PARAMS)) pr->request_flush(g->host);
  }
  if (uiFault("ui-dirty"))
    if (auto* st = hostExt<clap_host_state_t>(g, CLAP_EXT_STATE)) {
      st->mark_dirty(g->host);
      st->mark_dirty(g->host);
    }
  if (const clap_host_gui_t* hg = hostGui(g)) {
    if (uiFault("ui-show")) {
      hg->request_show(g->host);
      hg->request_hide(g->host);
      hg->resize_hints_changed(g->host);
      hg->closed(g->host, false);
    }
    if (uiFault("ui-resize") && !sizing) {
      gProbe.uiAbsurdAnswers = 0;
      for (const uint32_t v : {0u, 0xFFFFFFFFu, 100000u, 0x80000000u})
        if (gainAskSize(g, v, v)) ++gProbe.uiAbsurdAnswers;
      if (gainAskSize(g, 0, 200)) ++gProbe.uiAbsurdAnswers;
      gainAskSize(g, g->guiW, g->guiH);  // and back to its own size
    }
    if (uiFault("ui-closed") && !std::strcmp(where, "timer")) hg->closed(g->host, true);
  }
}
// The edits ui-edit makes from the interface: none inside a gesture, ids it never listed, values no
// parameter has. Main thread (flush) or audio thread (process).
void gainUiEdits(Gain* g, const clap_output_events_t* out) {
  if (!out || !g->uiEdits.exchange(0)) return;
  auto value = [out](clap_id id, double v) {
    clap_event_param_value_t e{};
    e.header = {sizeof e, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
    e.param_id = id;
    e.note_id = -1, e.port_index = -1, e.channel = -1, e.key = -1;
    e.value = v;
    out->try_push(out, &e.header);
  };
  auto gesture = [out](clap_id id, bool begin) {
    clap_event_param_gesture_t e{};
    e.header = {sizeof e, 0, CLAP_CORE_EVENT_SPACE_ID, static_cast<uint16_t>(begin ? CLAP_EVENT_PARAM_GESTURE_BEGIN : CLAP_EVENT_PARAM_GESTURE_END), 0};
    e.param_id = id;
    out->try_push(out, &e.header);
  };
  value(kLevel, 0.6);  // no gesture
  gesture(kLevel, false);
  gesture(kLevel, false);  // ended twice, never begun
  gesture(999, true);      // an id it never listed
  value(999, 0.5);
  gesture(999, false);
  gesture(kLevel, true);
  value(kLevel, std::numeric_limits<double>::quiet_NaN());
  value(kLevel, std::numeric_limits<double>::infinity());
  value(kLevel, -std::numeric_limits<double>::infinity());
  value(kLevel, -5.0);
  value(kLevel, 50.0);
  value(kLevel, 1.0);
  gesture(kLevel, false);
  gesture(kSide, true);  // never ended
}
struct SizeNest {  // K-506: set_size / adjust_size called again from inside one of them
  Gain* g;
  explicit SizeNest(Gain* gg) : g(gg) {
    ++g->sizeDepth;
    gProbe.uiSizeDepthMax = std::max(gProbe.uiSizeDepthMax, g->sizeDepth);
  }
  ~SizeNest() { --g->sizeDepth; }
};
void gainTimer(const clap_plugin_t* p, clap_id) {
  Gain* g = gainOf(p);
  if (!g->gui || !g->shown) return;
  ++g->ticks, ++gProbe.uiTicks;
  gainUiCalls(g, "timer");
  const int busy = envMs("GRIDLINE_TEST_GUI_BUSY_MS");
  if (busy > 0 && !g->busyDone && std::chrono::steady_clock::now() - g->shownAt > std::chrono::milliseconds(500)) {
    g->busyDone = true;
    std::fprintf(stderr, "testgui busy %d ms\n", busy);
    std::this_thread::sleep_for(std::chrono::milliseconds(busy));
    std::fprintf(stderr, "testgui busy over\n");
  }
  if (resizeMode("loop")) gainAskSize(g, (g->ticks & 1) ? 360 : 320, (g->ticks & 1) ? 230 : 200);
}
const clap_plugin_timer_support_t kGainTimer = {gainTimer};
const clap_plugin_gui_t kGainGui = {
    [](const clap_plugin_t*, const char* api, bool floating) { return !floating && api && !std::strcmp(api, kGuiApi); },
    [](const clap_plugin_t*, const char** api, bool* floating) {
      *api = kGuiApi;
      *floating = false;
      return true;
    },
    [](const clap_plugin_t* p, const char* api, bool floating) {
      if (floating || !api || std::strcmp(api, kGuiApi) || gainOf(p)->gui) return false;
      if (fault("editor-open")) crashHere();
      Gain* g = gainOf(p);
      g->gui = true;
      g->shown = false;  // (busyDone stays: busy once per instance)
      g->ticks = 0;
      g->guiW = fixedGuiW(), g->guiH = fixedGuiH();
      if (g->timer == CLAP_INVALID_ID && g->host && g->host->get_extension)
        if (auto* ts = static_cast<const clap_host_timer_support_t*>(g->host->get_extension(g->host, CLAP_EXT_TIMER_SUPPORT)))
          if (!ts->register_timer(g->host, 50, &g->timer)) g->timer = CLAP_INVALID_ID;
      return true;
    },
    [](const clap_plugin_t* p) {
      Gain* g = gainOf(p);
      gainUiCalls(g, "destroy");
#if defined(__APPLE__) || defined(GRIDLINE_TEST_X11_VIEW)
      if (g->view) {
        gridlineTestViewRemove(g->view);
        g->view = nullptr;
        --gProbe.views;
      }
#endif
      if (g->timer != CLAP_INVALID_ID && g->host && g->host->get_extension)
        if (auto* ts = static_cast<const clap_host_timer_support_t*>(g->host->get_extension(g->host, CLAP_EXT_TIMER_SUPPORT)))
          ts->unregister_timer(g->host, g->timer);
      g->timer = CLAP_INVALID_ID;
      g->gui = g->shown = false;
    },
    [](const clap_plugin_t*, double) { return false; },
    [](const clap_plugin_t* p, uint32_t* w, uint32_t* h) {
      *w = gainOf(p)->guiW;
      *h = gainOf(p)->guiH;
      return true;
    },
    [](const clap_plugin_t*) { return guiResizable(); },
    [](const clap_plugin_t*, clap_gui_resize_hints_t* hints) {
      if (!gainResizableGui() || !hints) return false;
      hints->can_resize_horizontally = true;
      hints->can_resize_vertically = true;
      hints->preserve_aspect_ratio = false;
      hints->aspect_ratio_width = kGuiW;
      hints->aspect_ratio_height = kGuiH;
      return true;
    },
    [](const clap_plugin_t* p, uint32_t* w, uint32_t* h) {
      Gain* g = gainOf(p);
      SizeNest nest(g);
      if (uiFault("ui-reenter") && g->sizeDepth < 16) gainAskSize(g, *w + 10, *h + 10);  // from inside the host's size check
      if (gainResizableGui()) *w = snapStep(*w, 240, 800, 20), *h = snapStep(*h, 160, 480, 20);
      else if (!guiResizable()) *w = fixedGuiW(), *h = fixedGuiH();
      return true;
    },
    [](const clap_plugin_t* p, uint32_t w, uint32_t h) {
      Gain* g = gainOf(p);
      SizeNest nest(g);
      gainUiCalls(g, "set_size");
      if (uiFault("ui-reenter") && g->sizeDepth < 16) gainAskSize(g, w + 10, h + 10);  // from inside the host's set_size
      if (logGui()) std::fprintf(stderr, "testgui set_size %ux%u\n", w, h);
      if (!guiResizable()) return w == fixedGuiW() && h == fixedGuiH();
      if (gainResizableGui()) w = snapStep(w, 240, 800, 20), h = snapStep(h, 160, 480, 20);
      g->guiW = w, g->guiH = h;
#if defined(__APPLE__) || defined(GRIDLINE_TEST_X11_VIEW)
      if (g->view) gridlineTestViewResize(g->view, static_cast<int>(w), static_cast<int>(h));
#endif
      if (resizeMode("echo")) gainAskSize(g, w, h);
      return true;
    },
    [](const clap_plugin_t* p, const clap_window_t* win) {
      Gain* g = gainOf(p);
      gainUiCalls(g, "set_parent");
      if (const int ms = envMs("GRIDLINE_TEST_GUI_OPEN_MS")) {
        std::fprintf(stderr, "testgui opening for %d ms\n", ms);
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
      }
      if (plainGui()) return g->gui && win;  // (GRIDLINE_TEST_PLAIN_GUI: draws nothing, any system)
#if defined(__APPLE__) || defined(GRIDLINE_TEST_X11_VIEW)
      if (!g->gui || g->view || !ownGui() || !viewParent(win)) return false;
      g->view = gridlineTestViewAttach(viewParent(win), static_cast<int>(g->guiW), static_cast<int>(g->guiH), "CLAP test effect", 0.48f, 0.22f, 0.30f);
      if (g->view) ++gProbe.views;
      return g->view != nullptr;
#else
      (void)g, (void)win;
      return false;
#endif
    },
    [](const clap_plugin_t*, const clap_window_t*) { return false; },
    [](const clap_plugin_t*, const char*) {},
    [](const clap_plugin_t* p) {
      Gain* g = gainOf(p);
      g->shown = true;
      g->shownAt = std::chrono::steady_clock::now();
      gainUiCalls(g, "show");
      return true;
    },
    [](const clap_plugin_t* p) {
      gainOf(p)->shown = false;
      gainUiCalls(gainOf(p), "hide");
      return true;
    },
};

const void* gainExt(const clap_plugin_t*, const char* id) {
  if (!std::strcmp(id, CLAP_EXT_GUI) && testEnv("GRIDLINE_TEST_GAIN_GUI")) return &kGainGui;
  if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT) && testEnv("GRIDLINE_TEST_GAIN_GUI")) return &kGainTimer;
  if (!std::strcmp(id, CLAP_EXT_PARAMS)) return &kGainParams;
  if (!std::strcmp(id, CLAP_EXT_STATE)) return &kGainState;
  if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &kGainPorts;
  if (!std::strcmp(id, CLAP_EXT_LATENCY)) return &kGainLatency;
  return nullptr;
}
const clap_plugin_t* makeGain(const clap_host_t* host) {
  Gain* g = new Gain;
  g->host = host;
  clap_plugin_t& p = g->plugin;
  p.desc = &kGainDesc;
  p.plugin_data = g;
  p.init = [](const clap_plugin_t*) { return true; };
  p.destroy = [](const clap_plugin_t* pl) { delete gainOf(pl); };
  p.activate = [](const clap_plugin_t* pl, double, uint32_t, uint32_t) {
    Gain* gg = gainOf(pl);
    const int want = gg->longMode.load() >= 0.5 ? gainLatencyFor(true) : gainLatencyFor(false);
    if (want != gg->latency.load()) ++gProbe.latencyRestarts;
    gg->latency = want;
    if (fault("thread"))
      std::thread([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        crashHere();
      }).detach();
    return true;
  };
  p.deactivate = [](const clap_plugin_t*) {
    if (testEnv("GRIDLINE_TEST_THROW_ON_CLOSE")) throw std::runtime_error("write: Broken pipe");
  };
  p.start_processing = [](const clap_plugin_t*) { return true; };
  p.stop_processing = [](const clap_plugin_t*) {};
  p.reset = [](const clap_plugin_t*) {};
  p.process = gainProcess;
  p.get_extension = gainExt;
  p.on_main_thread = [](const clap_plugin_t*) {};
  return &g->plugin;
}

// ---------------------------------------------------------------- preset discovery

const clap_preset_discovery_provider_descriptor_t kProviderDesc = {CLAP_VERSION_INIT, "org.gridline.test.presets", "Gridline test presets",
                                                                   "Gridline Tests"};
const clap_preset_discovery_provider_t* createProvider(const clap_preset_discovery_factory_t*, const clap_preset_discovery_indexer_t* indexer,
                                                       const char* id) {
  if (std::strcmp(id, kProviderDesc.id) != 0) return nullptr;
  struct Prov {
    clap_preset_discovery_provider_t p;
    const clap_preset_discovery_indexer_t* ix;
  };
  Prov* pv = new Prov;
  pv->ix = indexer;
  pv->p.desc = &kProviderDesc;
  pv->p.provider_data = pv;
  pv->p.init = [](const clap_preset_discovery_provider_t* p) {
    auto* self = static_cast<Prov*>(p->provider_data);
    clap_preset_discovery_location_t loc{CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT, "Factory", CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr};
    return self->ix->declare_location(self->ix, &loc);
  };
  pv->p.destroy = [](const clap_preset_discovery_provider_t* p) { delete static_cast<Prov*>(p->provider_data); };
  pv->p.get_metadata = [](const clap_preset_discovery_provider_t*, uint32_t kind, const char*, const clap_preset_discovery_metadata_receiver_t* r) {
    if (kind != CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN) return false;
    const clap_universal_plugin_id_t synth{"clap", "org.gridline.test.synth"};
    const char* names[] = {"Soft Sine", "Loud Sine"};
    const char* keys[] = {"soft", "loud"};
    for (int i = 0; i < 2; ++i) {
      if (!r->begin_preset(r, names[i], keys[i])) return true;
      r->add_plugin_id(r, &synth);
      r->add_creator(r, "Gridline Tests");
      r->add_feature(r, "Lead");
    }
    return true;
  };
  pv->p.get_extension = [](const clap_preset_discovery_provider_t*, const char*) -> const void* { return nullptr; };
  return &pv->p;
}
uint32_t providerCount(const clap_preset_discovery_factory_t*) { return 1; }
const clap_preset_discovery_provider_descriptor_t* providerDesc(const clap_preset_discovery_factory_t*, uint32_t i) {
  return i == 0 ? &kProviderDesc : nullptr;
}
const clap_preset_discovery_factory_t kPresetFactory = {providerCount, providerDesc, createProvider};

// ---------------------------------------------------------------- factory / entry

uint32_t count(const clap_plugin_factory_t*) { return 2; }
const clap_plugin_descriptor_t* descriptor(const clap_plugin_factory_t*, uint32_t i) { return i == 0 ? &kSynthDesc : i == 1 ? &kGainDesc : nullptr; }
const clap_plugin_t* create(const clap_plugin_factory_t*, const clap_host_t* host, const char* id) {
  if (!std::strcmp(id, kSynthDesc.id)) return makeSynth(host);
  if (!std::strcmp(id, kGainDesc.id)) return makeGain(host);
  return nullptr;
}
const clap_plugin_factory_t kFactory = {count, descriptor, create};

bool entryInit(const char*) { return true; }
void entryDeinit() {}
const void* entryFactory(const char* id) {
  if (!std::strcmp(id, CLAP_PLUGIN_FACTORY_ID)) return &kFactory;
  if (!std::strcmp(id, CLAP_PRESET_DISCOVERY_FACTORY_ID)) return &kPresetFactory;
  return nullptr;
}

}  // namespace

extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry = {CLAP_VERSION_INIT, entryInit, entryDeinit, entryFactory};
extern "C" CLAP_EXPORT GridlineClapProbe* gridline_clap_probe() { return &gProbe; }
