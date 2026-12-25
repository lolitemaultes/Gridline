// Gridline — K-546: a CLAP test plugin that models what makes real third-party plugins costly to host
// (built in-tree as GridlineHeavy.clap; never installed). Written against the CLAP headers only. It is a
// bundle of its own so the counts of the GridlineTest.clap classes the hosting tests pin stay as they are.
//   "org.gridline.heavy.fx"     effect: stereo in and out, Level (parameter 0) applied.
//   "org.gridline.heavy.synth"  instrument: one sine voice on CLAP or MIDI notes, Level (parameter 0).
// Both are set up from the environment when an instance is made:
//   GRIDLINE_HEAVY_PARAMS=<n>     n parameters (default 256, 1..8192): "Level" and then "Param 2".. (a big
//                                 synth's parameter list; each automatable).
//   GRIDLINE_HEAVY_DSP_US=<us>    each process call takes that long more (idle-heavy DSP: a plugin that
//                                 costs the same whether it hears anything or not).
//   GRIDLINE_HEAVY_IIR=<k>        k feedback filters per channel fed by the signal (decay 0.999 a
//                                 sample): after the sound stops they run down into denormal numbers and
//                                 stay there (the classic reverb/filter tail that is slow without FTZ).
//   GRIDLINE_HEAVY_SLEEP=1        returns CLAP_PROCESS_SLEEP while its input (fx) or voice (synth) is quiet
//                                 and its tail is over, and marks quiet outputs constant (constant_mask).
//   GRIDLINE_HEAVY_TIMER_MS=<ms>  its interface's timer period (default 16: a 60 fps redraw).
//   GRIDLINE_HEAVY_TAIL=<n>|inf   (K-546 fix 4) a tail extension reporting n samples (inf: infinite); unset:
//                                 none (its tail unknown, unless it answers CLAP_PROCESS_SLEEP).
//   GRIDLINE_HEAVY_ECHO_MS=<ms>   (effect) one echo of its input that many ms later (a delay whose sound
//                                 comes back after a silent gap; up to 4000 ms).
//   GRIDLINE_HEAVY_SIDECHAIN=1    (effect) a second, sidechain input port, added to its output.
//   GRIDLINE_HEAVY_MONO_OUT=1     (K-547 c-ii) its main output port is one channel (CLAP_PORT_MONO).
//   GRIDLINE_HEAVY_PULSE_BEATS=<period>:<at>[:<len>]  (K-546 fix 4b) a pattern of its own from the host's
//                                 transport (song position in beats): the effect adds a burst (a 440 Hz
//                                 sine, 0.5) from beat <at> for <len> beats (default 0.1) of every <period>
//                                 beats, whatever comes in (a groove box, a riser); the synth's voice
//                                 sounds only inside those windows (a gated pad: silent while its note is
//                                 held, outside them).
//   GRIDLINE_HEAVY_FTZ_OUT=1      (K-546 fix 2) the output says the processing thread's float mode: 1.0 when it
//                                 flushes denormals (FTZ and DAZ), 0.5 when not (input ignored).
//   GRIDLINE_HEAVY_REPORT=1       its counters to stderr when it is unloaded ("heavyprobe ...").
//   GRIDLINE_HEAVY_GUI_US=<us>    each timer tick of a shown interface takes that long (default 3000: a
//                                 redraw-heavy interface); GRIDLINE_HEAVY_GUI_HIDDEN=1: hidden ones too.
// The interface takes any window and draws nothing (any system). What the host did is counted in a probe
// the measuring tools read through the exported gridline_heavy_probe().
#include <clap/clap.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "../common/TestEnv.h"
#include "HeavyProbe.h"
#if defined(__SSE2__) || defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

namespace {

GridlineHeavyProbe gProbe;
// (K-546 fix 3) the interface's timer: first and last tick, for its rate in the exit report
std::chrono::steady_clock::time_point gFirstTick{}, gLastTick{};
std::chrono::steady_clock::time_point gShowAt{};  // K-546: the last gui show
uint64_t gTicksAtShow = 0;
// GRIDLINE_HEAVY_REPORT=1: the counters to stderr when the bundle is unloaded or the process ends normally
// ("heavyprobe ..." line; app runs read it).
struct ReportAtExit {
  ~ReportAtExit() {
    const char* e = testEnv("GRIDLINE_HEAVY_REPORT");
    if (!e || !*e || *e == '0') return;
    std::fprintf(stderr, "heavyprobe instances %llu process %llu sleeps %llu paramEvents %llu paramValue %llu paramText %llu paramInfo %llu flush %llu "
                 "timerTicks %llu redraws %llu timerHz %.1f guiShows %llu guiHides %llu afterShowHz %.1f\n",
                 static_cast<unsigned long long>(gProbe.instances.load()), static_cast<unsigned long long>(gProbe.process.load()),
                 static_cast<unsigned long long>(gProbe.sleeps.load()), static_cast<unsigned long long>(gProbe.paramEvents.load()),
                 static_cast<unsigned long long>(gProbe.paramValue.load()), static_cast<unsigned long long>(gProbe.paramText.load()),
                 static_cast<unsigned long long>(gProbe.paramInfo.load()), static_cast<unsigned long long>(gProbe.flush.load()),
                 static_cast<unsigned long long>(gProbe.timerTicks.load()), static_cast<unsigned long long>(gProbe.redraws.load()),
                 gProbe.timerTicks.load() > 1 ? static_cast<double>(gProbe.timerTicks.load() - 1) / std::chrono::duration<double>(gLastTick - gFirstTick).count() : 0.0,
                 static_cast<unsigned long long>(gProbe.guiShows.load()), static_cast<unsigned long long>(gProbe.guiHides.load()),
                 gLastTick > gShowAt && gProbe.timerTicks.load() > gTicksAtShow
                     ? static_cast<double>(gProbe.timerTicks.load() - gTicksAtShow) / std::chrono::duration<double>(gLastTick - gShowAt).count()
                     : 0.0);
  }
} gReportAtExit;

int envInt(const char* name, int def, int lo, int hi) {
  const char* e = testEnv(name);
  if (!e || !*e) return def;
  return std::clamp(std::atoi(e), lo, hi);
}
void busy(int us) {
  if (us <= 0) return;
  const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(us);
  volatile double x = 1.0;
  while (std::chrono::steady_clock::now() < until) x = x * 1.0000001 + 1e-9;
}
// Whether this thread flushes denormals (x86: FTZ and DAZ; ARM64: FZ).
bool flushesDenormals() {
#if defined(__SSE2__) || defined(__x86_64__) || defined(_M_X64)
  return (_mm_getcsr() & 0x8040u) == 0x8040u;
#elif defined(__aarch64__)
  unsigned long fpcr;
  __asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
  return (fpcr & (1ul << 24)) != 0;
#else
  return false;
#endif
}
void bump(std::atomic<uint64_t>& c, uint64_t by = 1) { c.fetch_add(by, std::memory_order_relaxed); }

#if defined(__APPLE__)
constexpr const char* kGuiApi = CLAP_WINDOW_API_COCOA;
#elif defined(_WIN32)
constexpr const char* kGuiApi = CLAP_WINDOW_API_WIN32;
#else
constexpr const char* kGuiApi = CLAP_WINDOW_API_X11;
#endif

constexpr int kMaxIir = 64;

struct Heavy {
  clap_plugin_t plugin{};
  const clap_host_t* host = nullptr;
  bool synth = false;
  bool monoOut = false;  // GRIDLINE_HEAVY_MONO_OUT: the main output is one channel (K-547 c-ii)
  // set up from the environment
  int nParams = 256, dspUs = 0, iir = 0, timerMs = 16, guiUs = 3000;
  bool sleepWhenQuiet = false, guiHidden = false, ftzOut = false, sidechain = false;
  int64_t tail = -2;  // GRIDLINE_HEAVY_TAIL: -2 none (no extension), -1 infinite, else samples
  int echoMs = 0;
  double pulsePeriod = 0, pulseAt = 0, pulseLen = 0.1, pulsePhase = 0;  // GRIDLINE_HEAVY_PULSE_BEATS
  std::unique_ptr<float[]> echo;  // 2 channels x echoLen (made at activate)
  int echoLen = 0, echoPos = 0;
  std::unique_ptr<std::atomic<double>[]> values;
  // K-547: GRIDLINE_HEAVY_ALLOC_MB: a block this big, every page written (a sampler's loaded sounds), kept
  // until the instance is destroyed; the probe counts live instances.
  std::unique_ptr<char[]> ballast;
  size_t ballastBytes = 0;
  ~Heavy();
  // audio thread
  double sr = 48000, phase = 0, amp = 0, freq = 440;
  int voiceKey = -1;
  float state[2][kMaxIir] = {};
  // interface (main thread)
  bool gui = false, shown = false;
  clap_id timer = CLAP_INVALID_ID;
};

const char* kFxFeatures[] = {CLAP_PLUGIN_FEATURE_AUDIO_EFFECT, nullptr};
const char* kSynthFeatures[] = {CLAP_PLUGIN_FEATURE_INSTRUMENT, nullptr};
const clap_plugin_descriptor_t kFxDesc = {CLAP_VERSION_INIT, "org.gridline.heavy.fx", "Gridline Heavy Effect (CLAP)", "Gridline Tests", "", "", "",
                                          "1.0", "K-546 cost model", kFxFeatures};
const clap_plugin_descriptor_t kSynthDesc = {CLAP_VERSION_INIT, "org.gridline.heavy.synth", "Gridline Heavy Synth (CLAP)", "Gridline Tests", "", "", "",
                                             "1.0", "K-546 cost model", kSynthFeatures};

Heavy* of(const clap_plugin_t* p) { return static_cast<Heavy*>(p->plugin_data); }

void noteOn(Heavy* h, int key) {
  h->voiceKey = key;
  h->amp = 0.25;
  h->freq = 440.0 * std::pow(2.0, (key - 69) / 12.0);
}
void noteOff(Heavy* h, int key) {
  if (key < 0 || key == h->voiceKey) h->amp = 0, h->voiceKey = -1;
}
void event(Heavy* h, const clap_event_header_t* e) {
  if (e->space_id != CLAP_CORE_EVENT_SPACE_ID) return;
  switch (e->type) {
    case CLAP_EVENT_PARAM_VALUE: {
      auto* v = reinterpret_cast<const clap_event_param_value_t*>(e);
      bump(gProbe.paramEvents);
      if (v->param_id < static_cast<clap_id>(h->nParams)) h->values[v->param_id].store(v->value, std::memory_order_relaxed);
      break;
    }
    case CLAP_EVENT_NOTE_ON: noteOn(h, reinterpret_cast<const clap_event_note_t*>(e)->key); break;
    case CLAP_EVENT_NOTE_OFF:
    case CLAP_EVENT_NOTE_CHOKE: noteOff(h, reinterpret_cast<const clap_event_note_t*>(e)->key); break;
    case CLAP_EVENT_MIDI: {
      auto* m = reinterpret_cast<const clap_event_midi_t*>(e);
      const int st = m->data[0] & 0xF0;
      if (st == 0x90 && m->data[2] > 0) noteOn(h, m->data[1]);
      else if (st == 0x80 || st == 0x90) noteOff(h, m->data[1]);
      break;
    }
    default: break;
  }
}

clap_process_status process(const clap_plugin_t* p, const clap_process_t* pr) {
  Heavy* h = of(p);
  bump(gProbe.process);
  bump(gProbe.frames, pr->frames_count);
  busy(h->dspUs);
  if (pr->audio_outputs_count < 1) return CLAP_PROCESS_ERROR;
  if (h->ftzOut) {
    const float v = flushesDenormals() ? 1.0f : 0.5f;
    for (uint32_t c = 0; c < pr->audio_outputs[0].channel_count; ++c)
      std::fill(pr->audio_outputs[0].data32[c], pr->audio_outputs[0].data32[c] + pr->frames_count, v);
    return CLAP_PROCESS_CONTINUE;
  }
  clap_audio_buffer_t& out = pr->audio_outputs[0];  // (constant_mask is the plugin's to set)
  const clap_audio_buffer_t* in = !h->synth && pr->audio_inputs_count > 0 ? &pr->audio_inputs[0] : nullptr;
  const clap_audio_buffer_t* sc = !h->synth && h->sidechain && pr->audio_inputs_count > 1 ? &pr->audio_inputs[1] : nullptr;
  const uint32_t ne = pr->in_events->size(pr->in_events);
  uint32_t ei = 0;
  bool loud = false;
  float tail = 0;
  const double inc = h->freq / h->sr;
  // (GRIDLINE_HEAVY_PULSE_BEATS) the song position at this block's start, in beats, and beats a sample
  double beat0 = -1, beatInc = 0;
  if (h->pulsePeriod > 0 && pr->transport && (pr->transport->flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE) &&
      (pr->transport->flags & CLAP_TRANSPORT_HAS_TEMPO) && (pr->transport->flags & CLAP_TRANSPORT_IS_PLAYING)) {
    beat0 = static_cast<double>(pr->transport->song_pos_beats) / static_cast<double>(CLAP_BEATTIME_FACTOR);
    beatInc = pr->transport->tempo / 60.0 / h->sr;
  }
  auto inPulse = [&](uint32_t i) {
    if (beat0 < 0) return false;
    const double b = std::fmod(beat0 + beatInc * i, h->pulsePeriod);
    return b >= h->pulseAt && b < h->pulseAt + h->pulseLen;
  };
  for (uint32_t i = 0; i < pr->frames_count; ++i) {
    for (; ei < ne; ++ei) {
      const clap_event_header_t* e = pr->in_events->get(pr->in_events, ei);
      if (e->time > i) break;
      event(h, e);
    }
    const float level = static_cast<float>(h->values[0].load(std::memory_order_relaxed));
    float s = 0;
    if (h->synth && h->amp > 0) {
      s = static_cast<float>(std::sin(2.0 * M_PI * h->phase) * h->amp);
      if (h->pulsePeriod > 0 && !inPulse(i)) s = 0;  // (a gated pad)
      h->phase += inc;
      h->phase -= std::floor(h->phase);
    }
    float burst = 0;
    if (!h->synth && h->pulsePeriod > 0) {
      if (inPulse(i)) {
        burst = static_cast<float>(0.5 * std::sin(2.0 * M_PI * h->pulsePhase));
        h->pulsePhase += 440.0 / h->sr;
        h->pulsePhase -= std::floor(h->pulsePhase);
      } else {
        h->pulsePhase = 0;
      }
    }
    for (uint32_t c = 0; c < 2 && c < out.channel_count; ++c) {
      float x = in && c < in->channel_count ? in->data32[c][i] : s;
      if (sc && c < sc->channel_count) x += sc->data32[c][i];
      x += burst;
      if (h->echoLen > 0) {  // one echo, echoLen samples later
        float* line = h->echo.get() + static_cast<size_t>(c) * static_cast<size_t>(h->echoLen);
        const float back = line[h->echoPos];
        line[h->echoPos] = x;
        x += back;
      }
      if (x != 0.0f) loud = true;
      float acc = 0;
      for (int k = 0; k < h->iir; ++k) {
        float& st = h->state[c][k];
        st = st * 0.999f + x * 0.001f;
        acc += st;
      }
      tail = std::max(tail, std::fabs(acc));
      // The filters are part of the sound (very quietly), so their work cannot be left out.
      out.data32[c][i] = x * level + acc * 1e-6f;
    }
    if (h->echoLen > 0 && ++h->echoPos >= h->echoLen) h->echoPos = 0;
  }
  for (; ei < ne; ++ei) event(h, pr->in_events->get(pr->in_events, ei));
  if (!h->sleepWhenQuiet) return CLAP_PROCESS_CONTINUE;
  const bool quiet = !loud && tail < 1e-9f && (!h->synth || h->amp <= 0);
  if (!quiet) return CLAP_PROCESS_CONTINUE;
  // Quiet: the output is constant (all zero apart from a sub-audible tail) and the plugin may sleep.
  for (uint32_t c = 0; c < 2 && c < out.channel_count; ++c) std::fill(out.data32[c], out.data32[c] + pr->frames_count, 0.0f);
  out.constant_mask = (out.channel_count >= 64) ? ~0ull : ((1ull << out.channel_count) - 1);
  bump(gProbe.sleeps);
  return CLAP_PROCESS_SLEEP;
}

// ---------------------------------------------------------------- params
uint32_t paramCount(const clap_plugin_t* p) {
  bump(gProbe.paramCount);
  return static_cast<uint32_t>(of(p)->nParams);
}
bool paramInfo(const clap_plugin_t* p, uint32_t i, clap_param_info_t* info) {
  bump(gProbe.paramInfo);
  if (i >= static_cast<uint32_t>(of(p)->nParams)) return false;
  std::memset(info, 0, sizeof *info);
  info->id = i;
  info->flags = CLAP_PARAM_IS_AUTOMATABLE;
  info->min_value = 0;
  info->max_value = 1;
  info->default_value = i == 0 ? 1.0 : 0.5;
  if (i == 0) std::snprintf(info->name, sizeof info->name, "Level");
  else std::snprintf(info->name, sizeof info->name, "Param %u", i + 1);
  std::snprintf(info->module, sizeof info->module, "Page %u", i / 64 + 1);
  return true;
}
bool paramValue(const clap_plugin_t* p, clap_id id, double* v) {
  bump(gProbe.paramValue);
  if (id >= static_cast<clap_id>(of(p)->nParams)) return false;
  *v = of(p)->values[id].load(std::memory_order_relaxed);
  return true;
}
bool paramText(const clap_plugin_t* p, clap_id id, double v, char* out, uint32_t cap) {
  bump(gProbe.paramText);
  // K-546 (PA-4): parameter 2's text depends on parameter 1, as a rate's on a sync switch: in bars once 1 is at 0.75
  // or more (its default 0.5 leaves every text as it was)
  const Heavy* h = of(p);
  if (id == 2 && h->nParams > 2 && h->values[1].load(std::memory_order_relaxed) >= 0.75) {
    std::snprintf(out, cap, "%.2f bars", v * 4.0);
    return true;
  }
  std::snprintf(out, cap, "%.1f %%", v * 100.0);
  return true;
}
bool textParam(const clap_plugin_t*, clap_id, const char*, double*) { return false; }
void flush(const clap_plugin_t* p, const clap_input_events_t* in, const clap_output_events_t*) {
  bump(gProbe.flush);
  for (uint32_t i = 0; i < in->size(in); ++i) event(of(p), in->get(in, i));
}
const clap_plugin_params_t kParams = {paramCount, paramInfo, paramValue, paramText, textParam, flush};

// ---------------------------------------------------------------- state
bool save(const clap_plugin_t* p, const clap_ostream_t* st) {
  Heavy* h = of(p);
  const int32_t n = h->nParams;
  if (st->write(st, &n, sizeof n) != static_cast<int64_t>(sizeof n)) return false;
  for (int i = 0; i < n; ++i) {
    const double v = h->values[i].load();
    if (st->write(st, &v, sizeof v) != static_cast<int64_t>(sizeof v)) return false;
  }
  return true;
}
bool load(const clap_plugin_t* p, const clap_istream_t* st) {
  Heavy* h = of(p);
  int32_t n = 0;
  if (st->read(st, &n, sizeof n) != static_cast<int64_t>(sizeof n)) return false;
  for (int i = 0; i < n; ++i) {
    double v = 0;
    if (st->read(st, &v, sizeof v) != static_cast<int64_t>(sizeof v)) return false;
    if (i < h->nParams) h->values[i].store(v);
  }
  return true;
}
const clap_plugin_state_t kState = {save, load};

// ---------------------------------------------------------------- ports
uint32_t portCount(const clap_plugin_t* p, bool input) {
  if (!input) return 1;
  return of(p)->synth ? 0 : of(p)->sidechain ? 2 : 1;
}
bool portGet(const clap_plugin_t* p, uint32_t i, bool input, clap_audio_port_info_t* info) {
  if (i > (input && of(p)->sidechain ? 1u : 0u)) return false;
  info->id = input ? i : 9;
  std::snprintf(info->name, sizeof info->name, "%s", input ? (i ? "Sidechain" : "In") : "Out");
  info->flags = i == 0 ? CLAP_AUDIO_PORT_IS_MAIN : 0;
  const bool mono = !input && of(p)->monoOut;
  info->channel_count = mono ? 1 : 2;
  info->port_type = mono ? CLAP_PORT_MONO : CLAP_PORT_STEREO;
  info->in_place_pair = CLAP_INVALID_ID;
  return true;
}
const clap_plugin_audio_ports_t kPorts = {portCount, portGet};
uint32_t notePortCount(const clap_plugin_t* p, bool input) { return input && of(p)->synth ? 1 : 0; }
bool notePortGet(const clap_plugin_t*, uint32_t i, bool input, clap_note_port_info_t* info) {
  if (i != 0 || !input) return false;
  info->id = 0;
  info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
  info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
  std::snprintf(info->name, sizeof info->name, "Notes");
  return true;
}
const clap_plugin_note_ports_t kNotePorts = {notePortCount, notePortGet};

// ---------------------------------------------------------------- interface
const clap_host_timer_support_t* hostTimers(const Heavy* h) {
  return h->host && h->host->get_extension
             ? static_cast<const clap_host_timer_support_t*>(h->host->get_extension(h->host, CLAP_EXT_TIMER_SUPPORT))
             : nullptr;
}
void onTimer(const clap_plugin_t* p, clap_id) {
  Heavy* h = of(p);
  if (!h->gui) return;
  bump(gProbe.timerTicks);
  gLastTick = std::chrono::steady_clock::now();
  if (gFirstTick == std::chrono::steady_clock::time_point{}) gFirstTick = gLastTick;
  if (!h->shown && !h->guiHidden) return;
  bump(gProbe.redraws);
  // A redraw: what a heavy interface does each frame (meters, spectrum, animated knobs), and reading
  // back its own parameters as a real one does.
  for (int i = 0; i < h->nParams; ++i) (void)h->values[i].load(std::memory_order_relaxed);
  busy(h->guiUs);
}
const clap_plugin_timer_support_t kTimer = {onTimer};
const clap_plugin_gui_t kGui = {
    [](const clap_plugin_t*, const char* api, bool floating) { return !floating && api && !std::strcmp(api, kGuiApi); },
    [](const clap_plugin_t*, const char** api, bool* floating) {
      *api = kGuiApi;
      *floating = false;
      return true;
    },
    [](const clap_plugin_t* p, const char* api, bool floating) {
      Heavy* h = of(p);
      if (floating || !api || std::strcmp(api, kGuiApi) || h->gui) return false;
      h->gui = true;
      h->shown = false;
      bump(gProbe.guiCreated);
      if (h->timer == CLAP_INVALID_ID)
        if (auto* ts = hostTimers(h))
          if (!ts->register_timer(h->host, static_cast<uint32_t>(h->timerMs), &h->timer)) h->timer = CLAP_INVALID_ID;
      return true;
    },
    [](const clap_plugin_t* p) {
      Heavy* h = of(p);
      if (h->timer != CLAP_INVALID_ID)
        if (auto* ts = hostTimers(h)) ts->unregister_timer(h->host, h->timer);
      h->timer = CLAP_INVALID_ID;
      h->gui = h->shown = false;
    },
    [](const clap_plugin_t*, double) { return false; },
    [](const clap_plugin_t*, uint32_t* w, uint32_t* hh) {
      *w = 640;
      *hh = 400;
      return true;
    },
    [](const clap_plugin_t*) { return false; },
    [](const clap_plugin_t*, clap_gui_resize_hints_t*) { return false; },
    [](const clap_plugin_t*, uint32_t* w, uint32_t* hh) {
      *w = 640;
      *hh = 400;
      return true;
    },
    [](const clap_plugin_t*, uint32_t w, uint32_t hh) { return w == 640 && hh == 400; },
    [](const clap_plugin_t* p, const clap_window_t* win) { return of(p)->gui && win; },
    [](const clap_plugin_t*, const clap_window_t*) { return false; },
    [](const clap_plugin_t*, const char*) {},
    [](const clap_plugin_t* p) {
      of(p)->shown = true;
      bump(gProbe.guiShows);
      gShowAt = std::chrono::steady_clock::now();  // K-546: the timer's rate after the last show
      gTicksAtShow = gProbe.timerTicks.load();
      return true;
    },
    [](const clap_plugin_t* p) {
      of(p)->shown = false;
      bump(gProbe.guiHides);
      return true;
    },
};

uint32_t tailGet(const clap_plugin_t* p) {
  const int64_t t = of(p)->tail;
  return t < 0 ? UINT32_MAX : static_cast<uint32_t>(t);
}
const clap_plugin_tail_t kTail = {tailGet};

const void* extension(const clap_plugin_t* p, const char* id) {
  if (!std::strcmp(id, CLAP_EXT_TAIL) && of(p)->tail != -2) return &kTail;
  if (!std::strcmp(id, CLAP_EXT_PARAMS)) return &kParams;
  if (!std::strcmp(id, CLAP_EXT_STATE)) return &kState;
  if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &kPorts;
  if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS) && of(p)->synth) return &kNotePorts;
  if (!std::strcmp(id, CLAP_EXT_GUI)) return &kGui;
  if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT)) return &kTimer;
  return nullptr;
}

Heavy::~Heavy() { gProbe.live.fetch_sub(1); }

const clap_plugin_t* make(const clap_host_t* host, bool synth) {
  Heavy* h = new Heavy;
  h->host = host;
  h->synth = synth;
  h->nParams = envInt("GRIDLINE_HEAVY_PARAMS", 256, 1, 8192);
  if (const int mb = envInt("GRIDLINE_HEAVY_ALLOC_MB", 0, 0, 4096); mb > 0) {
    h->ballastBytes = static_cast<size_t>(mb) << 20;
    h->ballast.reset(new char[h->ballastBytes]);
    for (size_t i = 0; i < h->ballastBytes; i += 4096) h->ballast[i] = static_cast<char>(i >> 12);
  }
  gProbe.live.fetch_add(1);
  h->dspUs = envInt("GRIDLINE_HEAVY_DSP_US", 0, 0, 1000000);
  h->iir = envInt("GRIDLINE_HEAVY_IIR", 0, 0, kMaxIir);
  h->sleepWhenQuiet = envInt("GRIDLINE_HEAVY_SLEEP", 0, 0, 1) != 0;
  h->timerMs = envInt("GRIDLINE_HEAVY_TIMER_MS", 16, 1, 1000);
  h->guiUs = envInt("GRIDLINE_HEAVY_GUI_US", 3000, 0, 1000000);
  h->guiHidden = envInt("GRIDLINE_HEAVY_GUI_HIDDEN", 0, 0, 1) != 0;
  h->ftzOut = envInt("GRIDLINE_HEAVY_FTZ_OUT", 0, 0, 1) != 0;
  h->sidechain = !synth && envInt("GRIDLINE_HEAVY_SIDECHAIN", 0, 0, 1) != 0;
  h->monoOut = envInt("GRIDLINE_HEAVY_MONO_OUT", 0, 0, 1) != 0;
  if (const char* pb = testEnv("GRIDLINE_HEAVY_PULSE_BEATS"); pb && *pb) {
    double per = 0, at = 0, len = 0.1;
    if (std::sscanf(pb, "%lf:%lf:%lf", &per, &at, &len) >= 2 && per > 0) h->pulsePeriod = per, h->pulseAt = at, h->pulseLen = len;
  }
  h->echoMs = synth ? 0 : envInt("GRIDLINE_HEAVY_ECHO_MS", 0, 0, 4000);
  if (const char* t = testEnv("GRIDLINE_HEAVY_TAIL"); t && *t) h->tail = std::strcmp(t, "inf") == 0 ? -1 : std::max(0, std::atoi(t));
  h->values.reset(new std::atomic<double>[static_cast<size_t>(h->nParams)]);
  for (int i = 0; i < h->nParams; ++i) h->values[i].store(i == 0 ? 1.0 : 0.5);
  clap_plugin_t& p = h->plugin;
  p.desc = synth ? &kSynthDesc : &kFxDesc;
  p.plugin_data = h;
  p.init = [](const clap_plugin_t*) { return true; };
  p.destroy = [](const clap_plugin_t* pl) { delete of(pl); };
  p.activate = [](const clap_plugin_t* pl, double sr, uint32_t, uint32_t) {
    of(pl)->sr = sr;
    Heavy* hv = of(pl);
    hv->echoLen = static_cast<int>(sr * hv->echoMs / 1000.0);
    hv->echoPos = 0;
    hv->echo.reset(hv->echoLen > 0 ? new float[2 * static_cast<size_t>(hv->echoLen)]() : nullptr);
    bump(gProbe.activations);
    return true;
  };
  p.deactivate = [](const clap_plugin_t*) {};
  p.start_processing = [](const clap_plugin_t*) { return true; };
  p.stop_processing = [](const clap_plugin_t*) {};
  p.reset = [](const clap_plugin_t* pl) {
    Heavy* hh = of(pl);
    std::memset(hh->state, 0, sizeof hh->state);
    if (hh->echo) std::fill(hh->echo.get(), hh->echo.get() + 2 * static_cast<size_t>(hh->echoLen), 0.0f);
    hh->amp = 0;
  };
  p.process = process;
  p.get_extension = extension;
  p.on_main_thread = [](const clap_plugin_t*) {};
  bump(gProbe.instances);
  return &h->plugin;
}

uint32_t count(const clap_plugin_factory_t*) { return 2; }
const clap_plugin_descriptor_t* descriptor(const clap_plugin_factory_t*, uint32_t i) { return i == 0 ? &kFxDesc : i == 1 ? &kSynthDesc : nullptr; }
const clap_plugin_t* create(const clap_plugin_factory_t*, const clap_host_t* host, const char* id) {
  if (!std::strcmp(id, kFxDesc.id)) return make(host, false);
  if (!std::strcmp(id, kSynthDesc.id)) return make(host, true);
  return nullptr;
}
const clap_plugin_factory_t kFactory = {count, descriptor, create};

bool entryInit(const char*) { return true; }
void entryDeinit() {}
const void* entryFactory(const char* id) { return !std::strcmp(id, CLAP_PLUGIN_FACTORY_ID) ? &kFactory : nullptr; }

}  // namespace

extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry = {CLAP_VERSION_INIT, entryInit, entryDeinit, entryFactory};
extern "C" CLAP_EXPORT GridlineHeavyProbe* gridline_heavy_probe() { return &gProbe; }
