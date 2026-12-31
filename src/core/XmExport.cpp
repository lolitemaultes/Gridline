// Gridline - K-433 (GitHub #81): FastTracker II (.xm v0x0104) binary exporter. See XmExport.h.
#include "XmExport.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include "ClipLoop.h"
#include "Lanes.h"
#include "PluginInfo.h"
#include "TrackerChannel.h"
#include "TrackerData.h"
#include "TrackerGrid.h"
#include "TrackerStream.h"
#include "XmCompat.h"
#include "../engine/Generators.h"
#include "../engine/Sample.h"
#include "../packs/Packs.h"
#include "../packs/tracker/tracker.h"
#include "ClampSafe.h"

namespace gl::xm {

namespace {

namespace fs = std::filesystem;

struct Writer {
  std::vector<uint8_t>& out;
  void u8(uint8_t v) { out.push_back(v); }
  void u16(uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
  }
  void u32(uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
  }
  void fixedText(const std::string& s, size_t n, uint8_t pad = 0) {
    size_t wrote = 0;
    for (char ch : s) {
      if (wrote >= n) break;
      const auto c = static_cast<unsigned char>(ch);
      out.push_back((c >= 32 && c < 127) ? c : static_cast<uint8_t>(' '));
      ++wrote;
    }
    while (wrote < n) {
      out.push_back(pad);
      ++wrote;
    }
  }
  void bytes(const void* p, size_t n) {
    const auto* b = static_cast<const uint8_t*>(p);
    out.insert(out.end(), b, b + n);
  }
};

struct BuiltSample {
  std::string name;
  tracker::SampleDef def;
  bool eightBit = false;
  std::vector<int16_t> pcm16;
  std::vector<int8_t> pcm8;
};

struct BuiltInstrument {
  std::string name;
  tracker::InstrumentDef def;
  std::vector<BuiltSample> samples;
};

int soundParamOf(const PluginState& st) {
  if (st.params.size() > static_cast<size_t>(tracker::PSound))
    return std::clamp(static_cast<int>(std::lround(st.params[tracker::PSound])), 0, packs::trackerpack::kSoundCount);
  return 0;
}

void floatToPcm(const std::vector<float>& mono, bool eightBit, std::vector<int16_t>& pcm16, std::vector<int8_t>& pcm8) {
  if (eightBit) {
    pcm8.resize(mono.size());
    for (size_t i = 0; i < mono.size(); ++i) {
      const double v = std::clamp(static_cast<double>(mono[i]), -1.0, 1.0) * 128.0;
      pcm8[i] = static_cast<int8_t>(std::clamp<long>(std::lround(v), -128L, 127L));
    }
  } else {
    pcm16.resize(mono.size());
    for (size_t i = 0; i < mono.size(); ++i) {
      // Exact inverse of drwav_s16_to_f32 (pIn[i] * (1 / 32768.0f)): round-trips every int16 bit-for-bit.
      const double v = std::clamp(static_cast<double>(mono[i]), -1.0, 1.0) * 32768.0;
      pcm16[i] = static_cast<int16_t>(std::clamp<long>(std::lround(v), -32768L, 32767L));
    }
  }
}

void sanitizeEnvelope(tracker::Envelope& e, bool isPan) {
  if (e.count > tracker::kEnvPoints) e.count = tracker::kEnvPoints;
  if (e.count == 0) {
    e.flags = 0;
    e.sustain = e.loopStart = e.loopEnd = 0;
    return;
  }
  const int maxY = isPan ? 63 : 64;
  for (int i = 0; i < tracker::kEnvPoints; ++i) {
    const auto idx = static_cast<size_t>(i);
    if (i < e.count) {
      e.x[idx] = static_cast<int16_t>(std::clamp<int>(e.x[idx], 0, 32767));
      if (i > 0 && e.x[idx] < e.x[idx - 1]) e.x[idx] = e.x[idx - 1];
      e.y[idx] = static_cast<int16_t>(gl::clampSafe<int>(e.y[idx], 0, maxY));
    } else {
      e.x[idx] = 0;
      e.y[idx] = 0;
    }
  }
  const uint8_t last = static_cast<uint8_t>(e.count - 1);
  if (e.sustain > last) e.sustain = last;
  if (e.loopStart > last) e.loopStart = last;
  if (e.loopEnd > last) e.loopEnd = last;
  if (e.loopEnd < e.loopStart) e.loopEnd = e.loopStart;
  e.flags &= 7;
}

void sanitizeSampleDef(tracker::SampleDef& sd, int32_t frameCount) {
  sd.length = std::max<int32_t>(0, frameCount);
  sd.volume = std::min<uint8_t>(sd.volume, 64);
  sd.relNote = static_cast<int8_t>(std::clamp<int>(sd.relNote, -48, 71));
  if (sd.loop > tracker::kLoopPingPong) sd.loop = tracker::kLoopPingPong;
  if (sd.loop != tracker::kLoopOff) {
    if (sd.loopStart < 0) sd.loopStart = 0;
    if (sd.loopStart >= sd.length) {
      sd.loop = tracker::kLoopOff;
      sd.loopStart = sd.loopLength = 0;
    } else {
      if (sd.loopLength <= 0) {
        sd.loop = tracker::kLoopOff;
        sd.loopStart = sd.loopLength = 0;
      } else if (static_cast<int64_t>(sd.loopStart) + sd.loopLength > sd.length) {
        sd.loopLength = sd.length - sd.loopStart;
        if (sd.loopLength <= 0) {
          sd.loop = tracker::kLoopOff;
          sd.loopStart = sd.loopLength = 0;
        }
      }
    }
  } else {
    sd.loopStart = sd.loopLength = 0;
  }
}

// Offline 1-note bounce (C-4 / MIDI 60) for non-XM built-in generators when opt.bounceUnsupported is enabled.
bool bounceBuiltinSynth(const Channel& ch, BuiltInstrument& out, std::string& noteMsg) {
  auto gen = createGenerator(ch.plugin.type);
  if (!gen) return false;
  ChannelAux aux;
  packs::prepareAux(ch.plugin, aux);
  constexpr double kSr = 44100.0;
  constexpr size_t kHoldFrames = 44100;       // 1.0 s hold
  constexpr size_t kReleaseFrames = 22050;    // 0.5 s release tail
  constexpr size_t kTotal = kHoldFrames + kReleaseFrames;
  std::vector<float> L(kTotal, 0.0f), R(kTotal, 0.0f);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 125.0;
  ctx.ppq = kDefaultPpq;
  gen->noteOn(1, 60.0, 100.0f / 127.0f, 0);
  for (size_t pos = 0; pos < kTotal; pos += 256) {
    if (pos == kHoldFrames) gen->noteOff(1, 0);
    const int n = static_cast<int>(std::min<size_t>(256, kTotal - pos));
    gen->process(ch.plugin, aux, ctx, L.data() + pos, R.data() + pos, n);
  }
  std::vector<float> mono(kTotal);
  float peak = 0.0f;
  size_t lastAudible = 0;
  for (size_t i = 0; i < kTotal; ++i) {
    const float v = std::isfinite(L[i]) && std::isfinite(R[i]) ? 0.5f * (L[i] + R[i]) : 0.0f;
    mono[i] = v;
    const float a = std::fabs(v);
    if (a > peak) peak = a;
    if (a > 1e-4f) lastAudible = i;
  }
  if (peak < 1e-5f) return false;
  const size_t trimmed = std::min(kTotal, std::max<size_t>(256, lastAudible + 256));
  mono.resize(trimmed);
  if (peak > 0.99f) {
    const float scale = 0.95f / peak;
    for (float& x : mono) x *= scale;
  }
  BuiltSample bs;
  bs.name = ch.name;
  bs.eightBit = false;
  bs.def = tracker::SampleDef{};
  bs.def.length = static_cast<int32_t>(mono.size());
  bs.def.volume = 64;
  bs.def.pan = 128;
  packs::trackerpack::tuneForRate(bs.def, kSr);
  floatToPcm(mono, false, bs.pcm16, bs.pcm8);
  sanitizeSampleDef(bs.def, static_cast<int32_t>(mono.size()));
  out.def = packs::trackerpack::defaultDefinition();
  out.def.keymap.fill(0);
  out.def.samples[0] = bs.def;
  out.samples.push_back(std::move(bs));
  noteMsg = "Bounced \"" + ch.name + "\" (" + ch.plugin.type + ") to 16-bit sample (" + std::to_string(mono.size()) + " frames)";
  return true;
}

BuiltInstrument buildInstrument(const Channel& ch, const ExportOptions& opt, ExportReport& rep) {
  BuiltInstrument bi;
  bi.name = ch.name;
  bi.def = tracker::InstrumentDef{};
  bi.def.keymap.fill(0);

  PluginState effState = ch.plugin;
  if (ch.plugin.type == "gl.sampler") {
    const std::string path = ch.plugin.data.substr(0, ch.plugin.data.find('\n'));
    SamplePtr sp = sampleCache().get(path);
    if (sp && sp->frames() > 0) {
      effState = packs::trackerpack::fromSamplerState(ch.plugin, static_cast<int32_t>(std::min<size_t>(sp->frames(), 0x3FFFFFFF)), sp->sampleRate, ch.name);
      rep.notes.push_back("Converted Sampler \"" + ch.name + "\" to .xm sample instrument");
    } else {
      rep.warnings.push_back("Sampler \"" + ch.name + "\" has no readable audio file: exported as empty placeholder");
      return bi;
    }
  } else if (ch.plugin.type != tracker::kInstrumentType) {
    if (opt.bounceUnsupported && !isHostedType(ch.plugin.type)) {
      std::string msg;
      if (bounceBuiltinSynth(ch, bi, msg)) {
        ++rep.bouncedInstruments;
        rep.notes.push_back(msg);
        return bi;
      }
    }
    const PluginInfo* pi = findPlugin(ch.plugin.type);
    rep.warnings.push_back("Instrument \"" + ch.name + "\" (" + (pi ? pi->name : ch.plugin.type) + ") is not native .xm: exported as empty placeholder");
    return bi;
  }

  const int soundIdx = soundParamOf(effState);
  const packs::trackerpack::Edit ed = packs::trackerpack::readEdit(effState.data, soundIdx);
  bi.def = ed.text.def;
  if (!ed.text.name.empty() && bi.name.empty()) bi.name = ed.text.name;

  // Determine highest used sample slot (keeping slot indices intact so keymap stays exact).
  int highestSlot = -1;
  bool anyFile = false;
  for (int k = 0; k < tracker::kMaxSamples; ++k) {
    const auto idx = static_cast<size_t>(k);
    if (ed.text.fileOf[idx] >= 0 || ed.text.def.samples[idx].present()) {
      highestSlot = k;
      if (ed.text.fileOf[idx] >= 0) anyFile = true;
    }
  }

  if (!anyFile && highestSlot < 0 && soundIdx > 0) {
    // Built-in Tracker Sampler waveform (PSound 1..5).
    if (const packs::trackerpack::BuiltinSound* bs = packs::trackerpack::builtinSound(soundIdx)) {
      bi.def = bs->def;
      BuiltSample smp;
      smp.name = packs::trackerpack::soundName(soundIdx);
      smp.def = bs->sample;
      smp.eightBit = false;
      floatToPcm(bs->frames, false, smp.pcm16, smp.pcm8);
      sanitizeSampleDef(smp.def, static_cast<int32_t>(bs->frames.size()));
      bi.def.samples[0] = smp.def;
      bi.samples.push_back(std::move(smp));
      rep.notes.push_back("Exported built-in Tracker sound \"" + std::string(packs::trackerpack::soundName(soundIdx)) + "\" for \"" + ch.name + "\"");
    }
  } else if (highestSlot >= 0) {
    bi.samples.resize(static_cast<size_t>(highestSlot + 1));
    for (int k = 0; k <= highestSlot; ++k) {
      const auto idx = static_cast<size_t>(k);
      BuiltSample& out = bi.samples[idx];
      out.name = ed.text.sampleNames[idx];
      out.def = ed.text.def.samples[idx];
      out.eightBit = ed.eightBit[idx];
      const int fi = ed.text.fileOf[idx];
      if (fi >= 0 && fi < static_cast<int>(ed.text.files.size()) && !ed.text.files[static_cast<size_t>(fi)].empty()) {
        const std::string& path = ed.text.files[static_cast<size_t>(fi)];
        SamplePtr sp = sampleCache().get(path);
        if (sp && sp->frames() > 0) {
          const int32_t total = static_cast<int32_t>(std::min<size_t>(sp->frames(), 0x3FFFFFFF));
          int32_t cutA = gl::clampSafe(ed.cuts.start[idx], 0, total);
          int32_t cutB = ed.cuts.end[idx] > 0 ? gl::clampSafe(ed.cuts.end[idx], cutA, total) : total;
          if (cutB <= cutA) cutA = 0, cutB = total;
          const int32_t nFrames = cutB - cutA;
          std::vector<float> mono(static_cast<size_t>(nFrames));
          const bool stereo = !sp->mono() && sp->right.size() >= static_cast<size_t>(cutB);
          for (int32_t f = 0; f < nFrames; ++f) {
            const size_t src = static_cast<size_t>(cutA + f);
            mono[static_cast<size_t>(f)] = stereo ? 0.5f * (sp->left[src] + sp->right[src]) : sp->left[src];
          }
          // Adjust loop coordinates for cut window.
          if (out.def.loop != tracker::kLoopOff && out.def.loopLength > 0) {
            const int32_t ls = out.def.loopStart - cutA;
            const int32_t le = ls + out.def.loopLength;
            if (ls >= 0 && le <= nFrames) {
              out.def.loopStart = ls;
              out.def.loopLength = le - ls;
            } else {
              out.def.loop = tracker::kLoopOff;
              out.def.loopStart = out.def.loopLength = 0;
            }
          }
          // Bake Gridline's reverse flag into PCM audio because FT2 has no reverse sample flag.
          if (out.def.reverse && nFrames > 0) {
            std::reverse(mono.begin(), mono.end());
            if (out.def.loop != tracker::kLoopOff && out.def.loopLength > 0) {
              out.def.loopStart = std::max<int32_t>(0, nFrames - (out.def.loopStart + out.def.loopLength));
            }
            out.def.reverse = false;
            rep.notes.push_back("Baked reversed sample on \"" + ch.name + "\" slot " + std::to_string(k + 1));
          }
          // Auto-detect lossless 8-bit PCM (e.g. classic FT2 8-bit samples imported as 16-bit WAVs
          // where every sample is an exact multiple of 256): halves .xm file size with zero loss.
          bool fits8Bit = !mono.empty();
          for (size_t i = 0; i < mono.size() && fits8Bit; ++i) {
            const double v = std::clamp(static_cast<double>(mono[i]), -1.0, 1.0) * 32768.0;
            const long s16 = std::clamp<long>(std::lround(v), -32768L, 32767L);
            if ((s16 & 0xFFL) != 0) fits8Bit = false;
          }
          out.eightBit = fits8Bit;
          floatToPcm(mono, out.eightBit, out.pcm16, out.pcm8);
          sanitizeSampleDef(out.def, nFrames);
        } else {
          out.def.length = out.def.loopStart = out.def.loopLength = 0;
          out.def.loop = tracker::kLoopOff;
          rep.warnings.push_back("Missing sample file \"" + path + "\" on \"" + ch.name + "\": exported empty");
        }
      } else {
        out.def.length = out.def.loopStart = out.def.loopLength = 0;
        out.def.loop = tracker::kLoopOff;
      }
      bi.def.samples[idx] = out.def;
    }
  }

  // Clamp keymap entries to available sample indices.
  const uint8_t maxKeySmp = bi.samples.empty() ? 0 : static_cast<uint8_t>(bi.samples.size() - 1);
  for (uint8_t& k : bi.def.keymap) {
    if (k > maxKeySmp) k = maxKeySmp;
  }
  sanitizeEnvelope(bi.def.vol, false);
  sanitizeEnvelope(bi.def.pan, true);
  bi.def.vibType &= 3;
  bi.def.vibDepth = std::min<uint8_t>(bi.def.vibDepth, 0x0F);
  bi.def.vibRate = std::min<uint8_t>(bi.def.vibRate, 0x3F);
  return bi;
}

void packPattern(const std::vector<tracker::Cell>& cells, int rows, int channels, std::vector<uint8_t>& packed) {
  packed.clear();
  bool any = false;
  for (int r = 0; r < rows && !any; ++r)
    for (int ch = 0; ch < channels && !any; ++ch)
      any = !cells[static_cast<size_t>(r) * static_cast<size_t>(channels) + static_cast<size_t>(ch)].empty();
  if (!any) return;  // FT2 convention: 0 packed bytes for completely empty pattern
  packed.reserve(static_cast<size_t>(rows) * static_cast<size_t>(channels) * 2);
  for (int r = 0; r < rows; ++r) {
    for (int ch = 0; ch < channels; ++ch) {
      const tracker::Cell& c = cells[static_cast<size_t>(r) * static_cast<size_t>(channels) + static_cast<size_t>(ch)];
      if (c.note != 0 && c.note < 0x80 && c.instr != 0 && c.vol != 0 && c.efx != 0 && c.param != 0) {
        // All 5 fields present: raw 5 bytes (bit 7 of note is 0).
        packed.push_back(c.note);
        packed.push_back(c.instr);
        packed.push_back(c.vol);
        packed.push_back(c.efx);
        packed.push_back(c.param);
      } else {
        uint8_t mask = 0x80;
        if (c.note != 0) mask |= 0x01;
        if (c.instr != 0) mask |= 0x02;
        if (c.vol != 0) mask |= 0x04;
        if (c.efx != 0) mask |= 0x08;
        if (c.param != 0) mask |= 0x10;
        packed.push_back(mask);
        if (c.note != 0) packed.push_back(c.note);
        if (c.instr != 0) packed.push_back(c.instr);
        if (c.vol != 0) packed.push_back(c.vol);
        if (c.efx != 0) packed.push_back(c.efx);
        if (c.param != 0) packed.push_back(c.param);
      }
    }
  }
}

void writeInstrument(Writer& w, const BuiltInstrument& bi) {
  const uint16_t nsmp = static_cast<uint16_t>(std::min<size_t>(bi.samples.size(), tracker::kMaxSamples));
  if (nsmp == 0) {
    w.u32(29);
    w.fixedText(bi.name, 22, 0);
    w.u8(0);
    w.u16(0);
    return;
  }
  w.u32(263);
  w.fixedText(bi.name, 22, 0);
  w.u8(0);
  w.u16(nsmp);
  w.u32(40);  // sample header size
  for (int i = 0; i < 96; ++i) w.u8(bi.def.keymap[static_cast<size_t>(i)]);
  for (int i = 0; i < 12; ++i) {
    w.u16(static_cast<uint16_t>(bi.def.vol.x[static_cast<size_t>(i)]));
    w.u16(static_cast<uint16_t>(bi.def.vol.y[static_cast<size_t>(i)]));
  }
  for (int i = 0; i < 12; ++i) {
    w.u16(static_cast<uint16_t>(bi.def.pan.x[static_cast<size_t>(i)]));
    w.u16(static_cast<uint16_t>(bi.def.pan.y[static_cast<size_t>(i)]));
  }
  w.u8(bi.def.vol.count);
  w.u8(bi.def.pan.count);
  w.u8(bi.def.vol.sustain);
  w.u8(bi.def.vol.loopStart);
  w.u8(bi.def.vol.loopEnd);
  w.u8(bi.def.pan.sustain);
  w.u8(bi.def.pan.loopStart);
  w.u8(bi.def.pan.loopEnd);
  w.u8(bi.def.vol.flags);
  w.u8(bi.def.pan.flags);
  w.u8(bi.def.vibType);
  w.u8(bi.def.vibSweep);
  w.u8(bi.def.vibDepth);
  w.u8(bi.def.vibRate);
  w.u16(bi.def.fadeout);
  // 22 reserved bytes (zeroed) -> total header size = 263 bytes.
  for (int i = 0; i < 22; ++i) w.u8(0);

  // Sample headers (nsmp * 40 bytes).
  for (uint16_t i = 0; i < nsmp; ++i) {
    const BuiltSample& s = bi.samples[static_cast<size_t>(i)];
    const bool is16 = !s.eightBit;
    const uint32_t mul = is16 ? 2u : 1u;
    const uint32_t frames = static_cast<uint32_t>(is16 ? s.pcm16.size() : s.pcm8.size());
    const uint32_t lenBytes = frames * mul;
    const bool looped = s.def.loop != tracker::kLoopOff && s.def.loopLength > 0 && s.def.loopStart >= 0 &&
                        static_cast<uint64_t>(s.def.loopStart) + static_cast<uint64_t>(s.def.loopLength) <= frames;
    const uint32_t loopStartBytes = looped ? static_cast<uint32_t>(s.def.loopStart) * mul : 0u;
    const uint32_t loopLenBytes = looped ? static_cast<uint32_t>(s.def.loopLength) * mul : 0u;
    const uint8_t flags = static_cast<uint8_t>((looped ? (s.def.loop & 3u) : 0u) | (is16 ? 16u : 0u));
    w.u32(lenBytes);
    w.u32(loopStartBytes);
    w.u32(loopLenBytes);
    w.u8(std::min<uint8_t>(s.def.volume, 64));
    w.u8(static_cast<uint8_t>(s.def.finetune));
    w.u8(flags);
    w.u8(s.def.pan);
    w.u8(static_cast<uint8_t>(s.def.relNote));
    w.u8(0);  // standard delta-PCM
    w.fixedText(s.name, 22, 0);
  }

  // Delta-encoded sample PCM data (unsigned arithmetic avoids signed-overflow UB under UBSan).
  for (uint16_t i = 0; i < nsmp; ++i) {
    const BuiltSample& s = bi.samples[static_cast<size_t>(i)];
    if (!s.eightBit) {
      uint16_t prev = 0;
      for (int16_t v : s.pcm16) {
        const uint16_t u = static_cast<uint16_t>(v);
        const uint16_t delta = static_cast<uint16_t>(u - prev);
        prev = u;
        w.u16(delta);
      }
    } else {
      uint8_t prev = 0;
      for (int8_t v : s.pcm8) {
        const uint8_t u = static_cast<uint8_t>(v);
        const uint8_t delta = static_cast<uint8_t>(u - prev);
        prev = u;
        w.u8(delta);
      }
    }
  }
}

bool isImported(const Note& n) { return n.tracker.size() >= 4 && (n.tracker[1] & tracker::kHasState); }

// One loop pass of an audible pattern clip, in song ticks.
struct Sub {
  const Pattern* pat = nullptr;
  int track = 0;
  Tick start = 0, end = 0;  // song ticks
  Tick content = 0;         // pattern tick playing at `start`
  Tick clipEnd = 0;         // song tick where the clip ends (its notes are cut there)
};

// A run of rows of one order position (at most 256), from song tick `start`.
struct Chunk {
  Tick start = 0, rowTicks = 1;
  int rows = 0;
  int globalRow = 0;            // rows of the chunks before it
  std::vector<tracker::Cell> cells;
  std::vector<int> speed, bpm;  // per row, from imported voices (0: not known)
};

struct Off {
  Tick at = 0;
  int lane = 0;
  int startRow = 0;  // global row the note started on
};

struct Builder {
  const Song& song;
  Arrangement& A;
  int channels = 0;
  int speed = 6;  // ticks per row the note delays and key offs are counted in
  std::vector<Chunk> chunks;
  std::vector<Off> offs;
  std::vector<std::vector<int>> laneStarts;  // per lane: global rows notes start on
  std::vector<int> laneTranspose;            // per lane: the transposition of the voice playing there
  int conflictChunk = -1;

  Tick songEnd() const { return chunks.empty() ? 0 : chunks.back().start + chunks.back().rows * chunks.back().rowTicks; }

  // The chunk and row of song tick `t` (false: outside the song); `rem`: ticks into the row.
  bool locate(Tick t, size_t& ci, int& row, Tick& rem) const {
    if (chunks.empty() || t < chunks.front().start || t >= songEnd()) return false;
    size_t lo = 0, hi = chunks.size();
    while (hi - lo > 1) {
      const size_t mid = (lo + hi) / 2;
      if (chunks[mid].start <= t) lo = mid;
      else hi = mid;
    }
    const Chunk& c = chunks[lo];
    const Tick rel = t - c.start;
    ci = lo;
    row = static_cast<int>(std::min<Tick>(rel / c.rowTicks, c.rows - 1));
    rem = rel - static_cast<Tick>(row) * c.rowTicks;
    if (rem >= c.rowTicks) rem = 0;  // a chunk rounded short: the tick falls on its last row
    return true;
  }
  tracker::Cell& cell(size_t ci, int row, int lane) {
    return chunks[ci].cells[static_cast<size_t>(row) * static_cast<size_t>(channels) + static_cast<size_t>(lane)];
  }
  // Ticks of the row a note delay or key off at `rem` into it needs (speed: no row of its own).
  int ticksInto(const Chunk& c, Tick rem) const {
    if (rem <= 0) return 0;
    return static_cast<int>(std::lround(static_cast<double>(rem) * speed / static_cast<double>(c.rowTicks)));
  }
  // Puts a starting cell at song tick `t` on `lane` (EDx for a start between rows); false when the
  // place is taken (counted as a layer conflict) or outside the song.
  bool placeStart(Tick t, int lane, tracker::Cell c, int* globalRow) {
    size_t ci = 0;
    int row = 0;
    Tick rem = 0;
    if (!locate(t, ci, row, rem)) return false;
    int d = ticksInto(chunks[ci], rem);
    if (d >= speed) {  // closer to the next row
      if (row + 1 < chunks[ci].rows) ++row;
      else if (ci + 1 < chunks.size()) ++ci, row = 0;
      d = 0;
    }
    tracker::Cell& dst = cell(ci, row, lane);
    if (!dst.empty()) {
      conflict(ci);
      return false;
    }
    if (d > 0 && c.efx == 0 && c.param == 0) {
      c.efx = 0x0E;
      c.param = static_cast<uint8_t>(0xD0 | std::min(d, 15));
      ++A.noteDelays;
    }
    dst = c;
    const int g = chunks[ci].globalRow + row;
    laneStarts[static_cast<size_t>(lane)].push_back(g);
    if (globalRow) *globalRow = g;
    return true;
  }
  void conflict(size_t ci) {
    ++A.layerConflicts;
    if (conflictChunk < 0) conflictChunk = static_cast<int>(ci);
  }
  uint8_t ft2Note(int midi) {
    if (midi < kMinMidiPitch || midi > kMaxMidiPitch) ++A.clampedNotes;
    return static_cast<uint8_t>(std::clamp(midi - tracker::kPitchOffset, 1, 96));
  }
  void sanitize(tracker::Cell& c) {
    if ((c.efx != 0 || c.param != 0) && !isValidXmEffect(c.efx, c.param)) c.efx = c.param = 0, ++A.invalidEffects;
    if (c.vol != 0 && !isValidXmVolCol(c.vol)) c.vol = 0, ++A.invalidEffects;
    if (c.note > tracker::kNoteOff) c.note = 0, ++A.invalidEffects;
  }
  static void velocityPan(tracker::Cell& c, int velocity, int pan) {
    if (velocity != 100) c.vol = static_cast<uint8_t>(0x10 + std::clamp(static_cast<int>(std::lround(velocity * 64.0 / 100.0)), 0, 64));
    if (pan != 0) {
      c.efx = 0x08;
      c.param = static_cast<uint8_t>(std::clamp((pan + 64) * 2, 0, 255));
    }
  }

  // A drawn note or step without tracker cells; its key off where it ends (clipped to its clip).
  void plain(Tick t, Tick end, int lane, uint8_t instNum, int pitch, int velocity, int pan) {
    tracker::Cell c;
    c.note = ft2Note(pitch);
    c.instr = instNum;
    velocityPan(c, velocity, pan);
    int g = 0;
    if (placeStart(t, lane, c, &g)) offs.push_back({end, lane, g});
  }

  // A note carrying tracker cells: an imported voice (its own channel, its rows as the module had
  // them) or cells drawn in the Tracker. Rows past its clip's end are cut, as playback cuts them.
  void stream(const Note& n, Tick t, Tick clipEnd, Tick rowTicks, int lane, uint8_t instNum, int shift, bool imported) {
    tracker::StreamHeader h;
    tracker::StreamReader rd;
    if (!rd.open(n.tracker.data(), n.tracker.size(), h)) return;
    // Playback moves every note of the voice with the note's own pitch (a transposed note).
    int base = 0;
    {
      tracker::StreamReader scan;
      tracker::StreamHeader sh;
      scan.open(n.tracker.data(), n.tracker.size(), sh);
      for (int guard = 0; guard < 4096 && !scan.done(); ++guard) {
        const tracker::StreamRow r = scan.next();
        if (r.cell.note >= 1 && r.cell.note <= 96) {
          base = r.cell.note;
          break;
        }
      }
    }
    // A continuation takes over the voice sounding on its channel, with that voice's transposition.
    const bool tie = imported && (h.flags & tracker::kTie);
    const int transpose = tie ? laneTranspose[static_cast<size_t>(lane)] : (base > 0 ? n.pitch - (base + tracker::kPitchOffset) : 0) + shift;
    laneTranspose[static_cast<size_t>(lane)] = transpose;
    bool hadOff = false;
    int startRow = -1;
    for (int k = 0; k < 4096 && !rd.done(); ++k) {
      const tracker::StreamRow sr = rd.next();
      if (rd.done()) break;
      const Tick at = t + static_cast<Tick>(k) * rowTicks;
      if (at >= clipEnd) break;
      size_t ci = 0;
      int row = 0;
      Tick rem = 0;
      if (!locate(at, ci, row, rem)) break;
      Chunk& ch = chunks[ci];
      if (imported) {
        ch.speed[static_cast<size_t>(row)] = std::clamp<int>(sr.speed, 1, kMaxSpeed);
        if (sr.bpm > 0) ch.bpm[static_cast<size_t>(row)] = std::clamp<int>(sr.bpm, kMinBpm, kMaxBpm);
      }
      tracker::Cell c = sr.cell;
      if (!imported && k == 0 && c.note == 0) c.note = ft2Note(n.pitch + shift);
      else if (c.note >= 1 && c.note <= 96) {
        const int moved = c.note + transpose;
        if (moved < 1 || moved > 96) ++A.clampedNotes;
        c.note = static_cast<uint8_t>(std::clamp(moved, 1, 96));
      }
      // The cell's own instrument number, renumbered; a note without one keeps the channel's
      // volume and panning (FT2 resets them only with an instrument number), so only the drawn
      // voice's first note gets one, to start its instrument.
      if (c.instr > 0 || (!imported && k == 0 && c.note >= 1 && c.note <= 96)) c.instr = instNum;
      sanitize(c);
      if (c.note == tracker::kNoteOff) hadOff = true;
      if (c.empty()) continue;
      tracker::Cell& dst = cell(ci, row, lane);
      if (!dst.empty()) {
        conflict(ci);
        continue;
      }
      dst = c;
      if (c.note >= 1 && c.note <= 96) laneStarts[static_cast<size_t>(lane)].push_back(ch.globalRow + row);
      if (startRow < 0) startRow = ch.globalRow + row;
    }
    if (!imported && !hadOff && startRow >= 0) offs.push_back({std::min(t + n.length, clipEnd), lane, startRow});
  }

  // Key offs where drawn notes end, unless a later note on the channel took over first.
  void writeOffs() {
    for (auto& v : laneStarts) std::sort(v.begin(), v.end());
    const Tick endT = songEnd();
    for (const Off& o : offs) {
      if (o.at >= endT) continue;
      size_t ci = 0;
      int row = 0;
      Tick rem = 0;
      if (!locate(o.at, ci, row, rem)) continue;
      int k = ticksInto(chunks[ci], rem);
      if (k >= speed) {
        if (row + 1 < chunks[ci].rows) ++row;
        else if (ci + 1 < chunks.size()) ++ci, row = 0;
        else continue;
        k = 0;
      }
      const int g = chunks[ci].globalRow + row;
      if (g <= o.startRow) continue;  // shorter than a row: it ends with its row
      const auto& st = laneStarts[static_cast<size_t>(o.lane)];
      const auto it = std::upper_bound(st.begin(), st.end(), o.startRow);
      if (it != st.end() && *it <= g) continue;
      tracker::Cell& c = cell(ci, row, o.lane);
      if (c.note != 0) continue;
      if (k > 0 && c.efx == 0 && c.param == 0) {
        c.efx = 0x14;  // Kxx: key off at tick xx of the row
        c.param = static_cast<uint8_t>(k);
      } else {
        c.note = tracker::kNoteOff;
      }
    }
  }

  // Fxx where an imported voice's row speed or BPM differs from what the module plays there.
  void writeTempo() {
    int curS = A.speed, curB = A.bpm;
    for (Chunk& ch : chunks) {
      for (int r = 0; r < ch.rows; ++r) {
        auto rowCell = [&](int lane) -> tracker::Cell& { return ch.cells[static_cast<size_t>(r) * static_cast<size_t>(channels) + static_cast<size_t>(lane)]; };
        for (int l = 0; l < channels; ++l) {
          const tracker::Cell& c = rowCell(l);
          if (c.efx == 0x0F && c.param > 0) (c.param < 32 ? curS : curB) = c.param;
        }
        auto put = [&](int value) {
          for (int l = 0; l < channels; ++l) {
            tracker::Cell& c = rowCell(l);
            if (c.efx == 0 && c.param == 0) {
              c.efx = 0x0F;
              c.param = static_cast<uint8_t>(value);
              ++A.tempoEffects;
              return true;
            }
          }
          return false;
        };
        const int ws = ch.speed[static_cast<size_t>(r)], wb = ch.bpm[static_cast<size_t>(r)];
        if (ws > 0 && ws != curS && put(ws)) curS = ws;
        if (wb > 0 && wb != curB && put(wb)) curB = wb;
      }
    }
  }
};

}  // namespace

Arrangement arrange(const Song& song0, int forceChannels) {
  // Step lanes with a grid or loop of their own play as notes (as the MIDI export burns them).
  Song burnt;
  const bool burn = lanes::needsBurn(song0);
  if (burn) burnt = song0, lanes::burnSong(burnt);
  const Song& song = burn ? burnt : song0;

  Arrangement A;
  const LaneLayout L = laneLayout(song);
  if (forceChannels > 0) A.channels = std::clamp(forceChannels + (forceChannels & 1), 2, kMaxChannels);
  else if (song.strictXm && song.xmChannels >= kMinChannels) A.channels = clampChannelLimit(song.xmChannels);
  else A.channels = std::clamp(std::max(2, L.total + (L.total & 1)), 2, kMaxChannels);
  int rowsPerBeat = 4;
  deriveSongTiming(song, A.speed, A.bpm, rowsPerBeat);

  Builder b{song, A, A.channels, A.speed, {}, {}, {}, {}, -1};
  b.laneTranspose.assign(static_cast<size_t>(A.channels), 0);
  b.laneStarts.resize(static_cast<size_t>(A.channels));

  // ---- what plays: every loop pass of every audible pattern clip ----
  const Tick origin = std::max<Tick>(0, song.live.areaEnd);
  std::vector<Sub> subs;
  for (const Clip& c : song.playlist) {
    if (c.kind != ClipKind::Pattern || c.pattern == kNoId || c.muted || c.start < origin) continue;
    if (c.track >= 0 && static_cast<size_t>(c.track) < song.tracks.size() && song.tracks[static_cast<size_t>(c.track)].muted) continue;
    const Pattern* p = song.pattern(c.pattern);
    const Tick len = song.clipLength(c);
    if (!p || len <= 0) continue;
    for (const ClipPass& ps : clipPasses(song, c))
      if (ps.len > 0) subs.push_back({p, c.track, c.start + ps.at, c.start + ps.at + ps.len, ps.content, c.start + len});
  }
  if (subs.empty()) {  // no playlist: each pattern once, in order
    Tick at = origin;
    for (const Pattern& p : song.patterns) {
      const Tick len = std::max<Tick>(1, song.patternLength(p));
      subs.push_back({&p, 0, at, at + len, 0, at + len});
      at += len;
    }
  }
  std::set<Tick> cuts;
  for (const Sub& s : subs) cuts.insert(s.start), cuts.insert(s.end);
  if (!cuts.empty()) cuts.insert(origin);

  // ---- slices between cuts, each one order position (split at 256 rows) ----
  struct Slice {
    Tick a = 0, b = 0;
    std::vector<const Sub*> on;  // top track first
    size_t firstChunk = 0, endChunk = 0;
  };
  std::vector<Slice> slices;
  Tick rt = std::max<Tick>(1, static_cast<Tick>(song.ppq) / 4);
  for (auto it = cuts.begin(); it != cuts.end() && std::next(it) != cuts.end(); ++it) {
    Slice sl;
    sl.a = *it;
    sl.b = *std::next(it);
    for (const Sub& s : subs)
      if (s.start <= sl.a && s.end >= sl.b) sl.on.push_back(&s);
    std::stable_sort(sl.on.begin(), sl.on.end(), [](const Sub* x, const Sub* y) { return x->track < y->track; });
    if (!sl.on.empty()) rt = std::max<Tick>(1, trk::gridOf(song, *sl.on.front()->pat).rowTicks);
    const Tick len = sl.b - sl.a;
    if (len % rt != 0) ++A.timingSlices;
    const int rows = static_cast<int>((len + rt / 2) / rt);
    sl.firstChunk = b.chunks.size();
    for (int done = 0; done < rows; done += kMaxRows) {
      Chunk ch;
      ch.start = sl.a + static_cast<Tick>(done) * rt;
      ch.rowTicks = rt;
      ch.rows = std::min(kMaxRows, rows - done);
      ch.globalRow = b.chunks.empty() ? 0 : b.chunks.back().globalRow + b.chunks.back().rows;
      ch.cells.assign(static_cast<size_t>(ch.rows) * static_cast<size_t>(A.channels), tracker::Cell{});
      ch.speed.assign(static_cast<size_t>(ch.rows), 0);
      ch.bpm.assign(static_cast<size_t>(ch.rows), 0);
      b.chunks.push_back(std::move(ch));
    }
    sl.endChunk = b.chunks.size();
    slices.push_back(std::move(sl));
  }

  // ---- notes, slice by slice, the top track first ----
  const size_t exportCh = std::min<size_t>(song.channels.size(), kMaxInstruments);
  std::map<std::pair<const Pattern*, ObjectId>, ChannelColumns> colCache;
  for (const Slice& sl : slices) {
    if (sl.firstChunk == sl.endChunk) continue;
    for (const Sub* s : sl.on) {
      const Pattern& pat = *s->pat;
      const Tick cFrom = s->content + (sl.a - s->start), cTo = cFrom + (sl.b - sl.a);
      const Tick patRow = std::max<Tick>(1, trk::gridOf(song, pat).rowTicks);
      for (size_t ci = 0; ci < exportCh; ++ci) {
        const Channel& ch = song.channels[ci];
        const uint8_t instNum = static_cast<uint8_t>(ci + 1);
        const auto nit = pat.notes.find(ch.id);
        const auto sit = pat.steps.find(ch.id);
        if ((nit == pat.notes.end() || nit->second.empty()) && sit == pat.steps.end()) continue;
        auto key = std::make_pair(&pat, ch.id);
        auto cit = colCache.find(key);
        if (cit == colCache.end()) cit = colCache.emplace(key, channelColumns(song, pat, ch.id)).first;
        const ChannelColumns& cc = cit->second;
        const auto bit = L.base.find(ch.id);
        const int base = bit == L.base.end() ? -1 : bit->second;
        // Channel transpose and pitch in whole semitones (the cents part has no .xm equivalent).
        const int shift = static_cast<int>(std::lround(ch.transpose + (ch.pitchCents + static_cast<float>(ch.fine)) / 100.0f + song.masterPitch));
        if (nit != pat.notes.end()) {
          const std::vector<Note>& ns = nit->second;
          for (size_t i = 0; i < ns.size(); ++i) {
            const Note& n = ns[i];
            if (n.muted || n.start < cFrom || n.start >= cTo) continue;
            const Tick t = sl.a + (n.start - cFrom);
            if (isImported(n)) {
              const int lane = n.tracker[2];
              if (lane >= A.channels) {
                ++A.droppedNotes;
                continue;
              }
              b.stream(n, t, s->clipEnd, patRow, lane, instNum, shift, true);
              continue;
            }
            const int col = i < cc.note.size() ? cc.note[i] : -1;
            const int lane = base >= 0 && col >= 0 ? base + col : -1;
            if (lane < 0 || lane >= A.channels) {
              ++A.droppedNotes;
              continue;
            }
            const Tick end = std::min(t + n.length, s->clipEnd);
            if (!n.tracker.empty()) b.stream(n, t, s->clipEnd, patRow, lane, instNum, shift, false);
            else b.plain(t, end, lane, instNum, n.pitch + shift, n.velocity, n.pan);
          }
        }
        if (sit != pat.steps.end()) {
          const auto pit = pat.stepProps.find(ch.id);
          for (const auto& [step, col] : cc.steps) {
            const size_t si = static_cast<size_t>(step);
            if (si >= sit->second.size() || sit->second[si] == 0) continue;
            const StepProps* sp = pit != pat.stepProps.end() && si < pit->second.size() ? &pit->second[si] : nullptr;
            const Tick at = static_cast<Tick>(step) * patRow + (sp ? static_cast<Tick>(std::lround(static_cast<double>(sp->shift) * patRow / kStepShiftMax)) : 0);
            if (at < cFrom || at >= cTo) continue;
            const int lane = base >= 0 ? base + col : -1;
            if (lane < 0 || lane >= A.channels) {
              ++A.droppedNotes;
              continue;
            }
            const Tick t = sl.a + (at - cFrom);
            b.plain(t, std::min(t + patRow, s->clipEnd), lane, instNum, (sp && sp->pitch >= 0 ? sp->pitch : 60) + shift, sit->second[si],
                    sp ? sp->pan : 0);
          }
        }
      }
    }
  }
  b.writeOffs();

  // The module starts at the first imported row's own speed and BPM, when it has one.
  if (!b.chunks.empty() && b.chunks.front().speed[0] > 0) {
    A.speed = b.chunks.front().speed[0];
    if (b.chunks.front().bpm[0] > 0) A.bpm = b.chunks.front().bpm[0];
  }
  b.writeTempo();

  // FT2 loads a pattern with no cells at all as 64 rows, whatever its header says: an empty run of
  // another length keeps its length with one cell that does nothing (a volume slide down by 0).
  for (Chunk& ch : b.chunks) {
    if (ch.rows == 64) continue;
    bool any = false;
    for (const tracker::Cell& c : ch.cells) any = any || !c.empty();
    if (!any) ch.cells[0].vol = 0x60;
  }

  // ---- identical chunks share a pattern ----
  std::map<std::vector<uint8_t>, uint8_t> uniq;
  int uniqueCount = 0;
  std::vector<int> chunkOrder(b.chunks.size(), -1);
  for (size_t ci = 0; ci < b.chunks.size(); ++ci) {
    const Chunk& ch = b.chunks[ci];
    std::vector<uint8_t> key;
    key.reserve(2 + ch.cells.size() * 5);
    key.push_back(static_cast<uint8_t>(ch.rows & 0xFF));
    key.push_back(static_cast<uint8_t>(ch.rows >> 8));
    for (const tracker::Cell& c : ch.cells) {
      key.push_back(c.note);
      key.push_back(c.instr);
      key.push_back(c.vol);
      key.push_back(c.efx);
      key.push_back(c.param);
    }
    auto it = uniq.find(key);
    if (it == uniq.end()) {
      ++uniqueCount;
      if (A.rows.size() >= static_cast<size_t>(kMaxPatterns)) {
        A.tooManyPatterns = true;
        continue;
      }
      it = uniq.emplace(std::move(key), static_cast<uint8_t>(A.rows.size())).first;
      A.rows.push_back(ch.rows);
      A.cells.push_back(ch.cells);
    }
    if (A.tooManyPatterns || A.orders.size() >= static_cast<size_t>(kMaxOrders)) {
      A.tooManyOrders = A.tooManyOrders || A.orders.size() >= static_cast<size_t>(kMaxOrders);
      continue;
    }
    chunkOrder[ci] = static_cast<int>(A.orders.size());
    A.orders.push_back(it->second);
  }
  A.positions = static_cast<int>(b.chunks.size());
  A.uniquePatterns = uniqueCount;
  if (b.conflictChunk >= 0) A.firstConflictOrder = chunkOrder[static_cast<size_t>(b.conflictChunk)];
  if (A.rows.empty()) {  // an empty song: one empty pattern
    A.rows.push_back(64);
    A.cells.emplace_back(static_cast<size_t>(64) * static_cast<size_t>(A.channels), tracker::Cell{});
  }
  if (A.orders.empty()) A.orders.push_back(0);

  // Restart position from the song's loop marker.
  for (const Marker& m : song.markers) {
    if (m.action != MarkerAction::SongLoop) continue;
    for (size_t ci = 0; ci < b.chunks.size(); ++ci) {
      const Chunk& ch = b.chunks[ci];
      if (m.pos < ch.start + static_cast<Tick>(ch.rows) * ch.rowTicks && chunkOrder[ci] >= 0) {
        A.restart = chunkOrder[ci];
        break;
      }
    }
    break;
  }
  return A;
}

bool exportXmBytes(const Song& song, std::vector<uint8_t>& out, ExportReport& report, const ExportOptions& opt, std::string* err) {
  const SampleCache::FoldScope fold(song.surround.foldFiles);  // K-480 Q6: the samples as this song plays them
  out.clear();
  report = ExportReport{};

  // 1. Patterns and order list.
  const Arrangement A = arrange(song, opt.forceChannels);
  bool linear = opt.linearFreq;
  for (const Channel& ch : song.channels) {
    if (ch.plugin.type == tracker::kInstrumentType && ch.plugin.params.size() > static_cast<size_t>(tracker::PAmiga)) {
      linear = ch.plugin.params[tracker::PAmiga] < 0.5f;
      break;
    }
  }
  if (opt.forceChannels <= 0 && !(song.strictXm && song.xmChannels >= kMinChannels)) {
    const int used = usedChannels(song);
    if (used > kMaxChannels) report.warnings.push_back("The song needs " + std::to_string(used) + " channels; .xm holds 32: the notes past them were left out");
  }

  // 2. Instruments (up to 128): channel i is instrument i + 1.
  const size_t totalCh = song.channels.size();
  const size_t exportCh = std::min<size_t>(totalCh, kMaxInstruments);
  if (totalCh > kMaxInstruments)
    report.warnings.push_back("The song has " + std::to_string(totalCh) + " channels; .xm holds 128 instruments: the rest were left out");
  std::vector<BuiltInstrument> instruments;
  instruments.reserve(exportCh);
  for (size_t i = 0; i < exportCh; ++i) {
    BuiltInstrument bi = buildInstrument(song.channels[i], opt, report);
    for (const BuiltSample& s : bi.samples)
      if (!s.pcm16.empty() || !s.pcm8.empty()) ++report.samples;
    instruments.push_back(std::move(bi));
  }

  // 3. What the .xm leaves out: the validator's findings, worded by the shared rule table.
  for (const Issue& iss : validateSong(song, A.channels).issues)
    if (const char* fx = rule(iss.code).exportEffect) report.warnings.push_back(iss.title + ": " + fx);
  if (A.tooManyOrders) report.warnings.push_back("The song needs more than 256 order positions: the rest was left out");
  if (A.tooManyPatterns) report.warnings.push_back("The song needs more than 256 different patterns: the rest was left out");
  if (A.layerConflicts > 0)
    report.warnings.push_back(std::to_string(A.layerConflicts) + " cell(s) of overlapping clips fell on the same channel and row: the top track's were kept");
  if (A.timingSlices > 0)
    report.warnings.push_back(std::to_string(A.timingSlices) + " clip(s) or gap(s) end between rows: rounded to whole rows");
  if (A.droppedNotes > 0)
    report.warnings.push_back(std::to_string(A.droppedNotes) + " note(s) needed more than " + std::to_string(A.channels) + " channels and were left out");
  if (A.clampedNotes > 0) report.warnings.push_back(std::to_string(A.clampedNotes) + " note(s) outside C-0..B-7 were moved into range");
  if (A.tempoEffects > 0) report.notes.push_back("Wrote " + std::to_string(A.tempoEffects) + " speed and BPM change(s) as Fxx effects");
  if (A.noteDelays > 0) report.notes.push_back("Wrote " + std::to_string(A.noteDelays) + " note delay(s) (EDx) for notes between rows");

  // 4. Main XM v0x0104 header (60 + 276 = 336 bytes).
  const uint16_t numPatterns = static_cast<uint16_t>(A.rows.size());
  const uint16_t numInstruments = static_cast<uint16_t>(instruments.size());
  Writer w{out};
  w.bytes("Extended Module: ", 17);
  w.fixedText(song.info.title, 20, 0);
  w.u8(0x1A);
  w.bytes("Gridline            ", 20);
  w.u16(0x0104);                                        // XM version 1.04
  w.u32(276);                                           // header size from offset 60
  w.u16(static_cast<uint16_t>(A.orders.size()));        // song length
  w.u16(static_cast<uint16_t>(A.restart));              // restart position
  w.u16(static_cast<uint16_t>(A.channels));             // channel count
  w.u16(numPatterns);                                   // pattern count
  w.u16(numInstruments);                                // instrument count
  w.u16(linear ? 1 : 0);                                // flags: 1 = Linear frequency table
  w.u16(static_cast<uint16_t>(A.speed));                // default speed (ticks/row)
  w.u16(static_cast<uint16_t>(A.bpm));                  // default BPM
  for (size_t i = 0; i < 256; ++i) w.u8(i < A.orders.size() ? A.orders[i] : 0);

  // 5. Patterns.
  for (size_t pi = 0; pi < A.rows.size(); ++pi) {
    std::vector<uint8_t> packed;
    packPattern(A.cells[pi], A.rows[pi], A.channels, packed);
    w.u32(9);                                       // pattern header length
    w.u8(0);                                        // packing type (always 0)
    w.u16(static_cast<uint16_t>(A.rows[pi]));       // row count 1..256
    w.u16(static_cast<uint16_t>(packed.size()));    // packed pattern data size
    if (!packed.empty()) w.bytes(packed.data(), packed.size());
  }

  // 6. Instruments + sample headers + delta-encoded PCM data.
  for (const BuiltInstrument& bi : instruments) writeInstrument(w, bi);

  report.channels = A.channels;
  report.patterns = numPatterns;
  report.orders = static_cast<int>(A.orders.size());
  report.instruments = numInstruments;
  report.speed = A.speed;
  report.bpm = A.bpm;
  report.bytes = out.size();
  (void)err;
  return true;
}

bool exportXmFile(const Song& song, const std::string& path, ExportReport& report, const ExportOptions& opt, std::string* err) {
  std::vector<uint8_t> bytes;
  if (!exportXmBytes(song, bytes, report, opt, err)) return false;
  const fs::path p = fs::u8path(path);
  std::error_code ec;
  if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
  std::ofstream os(p, std::ios::binary | std::ios::trunc);
  if (!os) {
    if (err) *err = "cannot open output file " + path;
    return false;
  }
  os.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  if (!os) {
    if (err) *err = "failed while writing " + path;
    return false;
  }
  return true;
}

std::string exportSummary(const ExportReport& report, const std::string& fileName) {
  char buf[256];
  std::snprintf(buf, sizeof buf, "Exported %s (%d ch, %d patterns, %d instruments, %d samples, %.1f KB%s)",
                fileName.c_str(), report.channels, report.patterns, report.instruments, report.samples,
                static_cast<double>(report.bytes) / 1024.0,
                report.warnings.empty() ? "" : (", " + std::to_string(report.warnings.size()) + " warning(s)").c_str());
  return buf;
}

}  // namespace gl::xm
