// Gridline — K-95 unit tests: WASAPI Exclusive format negotiation, sample packing
// (F32 / PCM32 / PCM24 / PCM24-in-32 / PCM16), period & latency math, HRESULT
// classification, exclusive->shared fallback state machine, and settings persistence.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "Check.h"
#include "core/Settings.h"
#include "engine/AudioWasapi.h"

namespace fs = std::filesystem;
using namespace gl;
using namespace gl::wasapi;

namespace {

bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

void testSamplePacking() {
  constexpr int kN = 64;
  float srcL[kN], srcR[kN], outL[kN], outR[kN];
  for (int i = 0; i < kN; ++i) {
    srcL[i] = static_cast<float>(0.85 * std::sin(0.23 * i));
    srcR[i] = static_cast<float>(0.85 * std::cos(0.31 * i));
  }
  const SampleFormat fmts[] = {
      SampleFormat::Float32, SampleFormat::Pcm24In32, SampleFormat::Pcm24, SampleFormat::Pcm32, SampleFormat::Pcm16,
  };
  for (SampleFormat f : fmts) {
    const int bps = formatContainerBytes(f);
    expect(bps >= 2 && bps <= 4 && formatValidBits(f) >= 16, (std::string("pack: metadata valid for ") + formatName(f)).c_str());
    std::vector<unsigned char> buf(static_cast<size_t>(kN * 2 * bps), 0xAA);
    packFromFloat(srcL, srcR, kN, f, 2, buf.data());
    unpackToFloat(buf.data(), f, 2, kN, outL, outR);
    const float tol = (f == SampleFormat::Pcm16) ? (1.5f / 32768.0f) : (f == SampleFormat::Float32 || f == SampleFormat::Pcm32) ? 1e-6f : (1.5f / 8388608.0f);
    bool ok = true;
    for (int i = 0; i < kN; ++i) {
      if (!near(srcL[i], outL[i], tol) || !near(srcR[i], outR[i], tol)) ok = false;
    }
    expect(ok, (std::string("pack: stereo round-trip accurate for ") + formatName(f)).c_str());
  }

  // Known bit patterns, clipping, and NaN/Inf safety.
  const float edgeL[4] = {0.5f, -1.0f, 1.5f, std::nanf("")};
  const float edgeR[4] = {-0.5f, 1.0f, -2.5f, std::numeric_limits<float>::infinity()};
  {
    int16_t i16[8] = {};
    packFromFloat(edgeL, edgeR, 4, SampleFormat::Pcm16, 2, i16);
    expect(i16[0] == 16384 && i16[1] == -16384, "pack: PCM16 +-0.5 exact");
    expect(i16[2] == -32768 && i16[3] == 32767, "pack: PCM16 full scale");
    expect(i16[4] == 32767 && i16[5] == -32768, "pack: PCM16 clips out-of-range");
    expect(i16[6] == 0 && i16[7] == 0, "pack: PCM16 writes silence for NaN and Inf");
  }
  {
    unsigned char b24[4 * 2 * 3] = {};
    packFromFloat(edgeL, edgeR, 4, SampleFormat::Pcm24, 2, b24);
    // frame 1 L = -1.0 -> 0x800000 little-endian: 00 00 80
    expect(b24[6] == 0x00 && b24[7] == 0x00 && b24[8] == 0x80, "pack: PCM24 -1.0 is 0x800000 LE");
    // frame 1 R = +1.0 -> 0x7FFFFF little-endian: FF FF 7F
    expect(b24[9] == 0xFF && b24[10] == 0xFF && b24[11] == 0x7F, "pack: PCM24 +1.0 clips to 0x7FFFFF LE");
    // frame 3 NaN / Inf -> 00 00 00
    expect(b24[18] == 0 && b24[19] == 0 && b24[20] == 0 && b24[21] == 0 && b24[22] == 0 && b24[23] == 0, "pack: PCM24 NaN/Inf -> 0");
  }
  {
    unsigned char b24in32[4 * 2 * 4] = {};
    packFromFloat(edgeL, edgeR, 4, SampleFormat::Pcm24In32, 2, b24in32);
    // Low byte must always be 0 (24 valid bits MSB-aligned in 32-bit container)
    bool lowZero = true;
    for (int s = 0; s < 8; ++s) lowZero = lowZero && (b24in32[s * 4] == 0);
    expect(lowZero, "pack: PCM24-in-32 keeps low byte zero");
    float uL[4], uR[4];
    unpackToFloat(b24in32, SampleFormat::Pcm24In32, 2, 4, uL, uR);
    expect(near(uL[0], 0.5f, 1e-6f) && near(uL[1], -1.0f, 1e-6f) && uL[3] == 0.0f, "pack: PCM24-in-32 unpack matches");
  }
  {
    // 4-channel packing zeroes extra channels 3 and 4.
    float f4[4] = {9.0f, 9.0f, 9.0f, 9.0f};
    const float one = 0.25f, two = -0.25f;
    packFromFloat(&one, &two, 1, SampleFormat::Float32, 4, f4);
    expect(f4[0] == 0.25f && f4[1] == -0.25f && f4[2] == 0.0f && f4[3] == 0.0f, "pack: extra channels > 2 are zero-filled");
  }
}

void testFormatNegotiation() {
  NegotiatedFormat neg;
  {
    // Device accepts everything -> prefers Float32 at requested sample rate.
    FormatRequest req{96000, 2, 128};
    const bool ok = negotiateFormat(req, [](const FormatCandidate&) { return true; }, neg);
    expect(ok && neg.format == SampleFormat::Float32 && neg.sampleRate == 96000 && neg.exactRate,
           "negotiate: prefers 32-bit float at requested rate");
  }
  {
    // Device rejects Float32 & 24-in-32, accepts packed PCM24 at 48 kHz.
    FormatRequest req{48000, 2, 64};
    const bool ok = negotiateFormat(
        req,
        [](const FormatCandidate& c) { return c.sampleRate == 48000 && (c.format == SampleFormat::Pcm24 || c.format == SampleFormat::Pcm16); },
        neg);
    expect(ok && neg.format == SampleFormat::Pcm24 && neg.sampleRate == 48000 && neg.exactRate,
           "negotiate: falls back from Float32 to PCM24");
  }
  {
    // Device only supports PCM16 at 44100 Hz while user requested 96000 Hz.
    FormatRequest req{96000, 2, 256};
    const bool ok = negotiateFormat(
        req, [](const FormatCandidate& c) { return c.sampleRate == 44100 && c.format == SampleFormat::Pcm16; }, neg);
    expect(ok && neg.format == SampleFormat::Pcm16 && neg.sampleRate == 44100 && !neg.exactRate,
           "negotiate: falls back to supported rate and PCM16 with exactRate=false");
  }
  {
    // Device rejects all candidates -> returns false.
    FormatRequest req{48000, 2, 128};
    const bool ok = negotiateFormat(req, [](const FormatCandidate&) { return false; }, neg);
    expect(!ok, "negotiate: returns false when no format is supported");
  }
}

// K-585: a 5.1 or 7.1 device is told where its channels go, not that it is a stereo one.
void testChannelMasks() {
  // The Windows speaker bits in the order the channels are interleaved.
  constexpr uint32_t kFL = 0x1, kFR = 0x2, kFC = 0x4, kLfe = 0x8, kBL = 0x10, kBR = 0x20, kSL = 0x200, kSR = 0x400;
  auto bits = [](uint32_t m) {
    int n = 0;
    for (; m; m &= m - 1) ++n;
    return n;
  };
  auto first = [](int ch) { return channelMasks(ch).mask[0]; };
  expect(first(1) == kFC && channelMasks(1).count == 1, "masks: mono is the front centre");
  expect(first(2) == (kFL | kFR) && channelMasks(2).count == 1, "masks: stereo is front left and right");
  const ChannelMasks m51 = channelMasks(6);
  expect(m51.count == 2 && m51.mask[0] == (kFL | kFR | kFC | kLfe | kSL | kSR), "masks: 5.1 names the side pair first, as an exported 5.1 file does");
  expect(m51.count == 2 && m51.mask[1] == (kFL | kFR | kFC | kLfe | kBL | kBR), "masks: 5.1 then the back pair, for devices that know only that");
  expect(first(8) == (kFL | kFR | kFC | kLfe | kBL | kBR | kSL | kSR), "masks: 7.1 names all eight speakers");
  for (int ch : {3, 4, 5, 7, 10, 12, 16, 32}) {
    const ChannelMasks m = channelMasks(ch);
    expect(m.count == 1 && m.mask[0] == 0, ("masks: " + std::to_string(ch) + " outputs are no speaker layout: none is named").c_str());
  }
  for (int ch = 1; ch <= 32; ++ch) {
    const ChannelMasks m = channelMasks(ch);
    for (int k = 0; k < m.count; ++k)
      expect(m.mask[k] == 0 || bits(m.mask[k]) == ch, ("masks: as many speakers as channels, " + std::to_string(ch)).c_str());
  }

  NegotiatedFormat neg;
  std::vector<uint32_t> asked;
  // A 5.1 device that names its surrounds "back" and takes 24-bit only.
  bool ok = negotiateFormat(FormatRequest{48000, 6, 0}, [&](const FormatCandidate& c) {
    asked.push_back(c.channelMask);
    return c.channels == 6 && c.format == SampleFormat::Pcm24 && c.channelMask == 0x3F;
  }, neg);
  expect(ok && neg.channels == 6 && neg.channelMask == 0x3F && neg.format == SampleFormat::Pcm24 && neg.exactRate,
         "masks: a 5.1 device that takes only the back pair opens with it");
  expect(asked.size() == 6 && asked[0] == 0x60F && asked[1] == 0x3F, "masks: both 5.1 names are asked in each format");
  ok = negotiateFormat(FormatRequest{48000, 8, 0}, [](const FormatCandidate& c) { return c.channelMask == 0x63F; }, neg);
  expect(ok && neg.channels == 8 && neg.channelMask == 0x63F, "masks: a 7.1 device opens as 7.1");
  asked.clear();
  ok = negotiateFormat(FormatRequest{48000, 2, 0}, [&](const FormatCandidate& c) { asked.push_back(c.channelMask); return false; }, neg);
  expect(!ok && asked.size() == 20 && asked[0] == 0x3, "masks: a stereo device is asked exactly as before (5 formats at 4 rates)");
}

// K-585: a surround project opens the outputs set in Settings, a stereo project two as before.
void testExclusiveOutputs() {
  for (int set : {2, 4, 6, 8}) {
    expect(exclusiveOutputs(false, set) == 2, ("outputs: a stereo project asks for two, " + std::to_string(set) + " set").c_str());
    expect(exclusiveOutputs(true, set) == set, ("outputs: a surround project asks for the " + std::to_string(set) + " set").c_str());
  }
  expect(exclusiveOutputs(true, 0) == 2 && exclusiveOutputs(true, 1000) == 32, "outputs: kept between 2 and 32");

  // Every channel lands in its own place, in every format.
  constexpr int kN = 16, kCh = 6;
  std::vector<float> in(kN * kCh);
  for (int i = 0; i < kN; ++i)
    for (int c = 0; c < kCh; ++c) in[static_cast<size_t>(i * kCh + c)] = static_cast<float>(0.1 * (c + 1)) * (i % 2 ? -1.f : 1.f);
  for (SampleFormat f : {SampleFormat::Float32, SampleFormat::Pcm24In32, SampleFormat::Pcm24, SampleFormat::Pcm32, SampleFormat::Pcm16}) {
    std::vector<unsigned char> buf(static_cast<size_t>(kN * kCh * formatContainerBytes(f)));
    packInterleaved(in.data(), kN, f, kCh, buf.data());
    std::vector<float> l(kN * kCh), r(kN * kCh);
    unpackToFloat(buf.data(), f, 1, kN * kCh, l.data(), r.data());
    bool ok = true;
    for (size_t i = 0; i < in.size(); ++i) ok = ok && near(in[i], l[i], 1.0f / 16384.0f);
    expect(ok, (std::string("outputs: six channels keep their places in ") + formatName(f)).c_str());
  }

#ifndef _WIN32
  // The simulated device: what is asked, what opens, and which callback plays.
  static std::atomic<int> multi{0}, stereo{0};
  auto run = [](const char* device, int channels, bool withMulti) {
    setenv("GRIDLINE_FAKE_WASAPI", device, 1);
    multi = 0, stereo = 0;
    ExclusiveHost host;
    Config cfg;
    cfg.channels = channels;
    if (withMulti) cfg.multi = [](void*, float*, int, int ch) { multi = ch; };
    int got = 0;
    if (host.open(cfg, [](void*, float*, float*, int) { stereo = 1; }, nullptr) && host.start()) {
      got = host.outputs();
      for (int k = 0; k < 400 && multi == 0 && stereo == 0; ++k) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    host.close();
    unsetenv("GRIDLINE_FAKE_WASAPI");
    return got;
  };
  expect(run("open:6", 6, true) == 6 && multi == 6 && stereo == 0, "outputs: a 5.1 device opens with six and plays all of them");
  expect(run("open:2", 6, true) == 2 && multi == 0 && stereo == 1, "outputs: a device that refuses six opens in stereo");
  expect(run("open:8", 2, true) == 2 && multi == 0 && stereo == 1, "outputs: two asked, two opened, whatever the device has");
  expect(run("open:8", 6, false) == 2 && multi == 0 && stereo == 1, "outputs: without a way to play six, stereo");
  expect(run("1", 6, true) == 0, "outputs: no device, nothing opens");
#endif
}

void testLatencyMath() {
  expect(framesToHns(480, 48000) == 100000, "latency: 480 frames @ 48kHz = 10 ms (100,000 HNS)");
  expect(hnsToFrames(100000, 48000) == 480, "latency: 100,000 HNS @ 48kHz = 480 frames");
  expect(hnsToFrames(30000, 48000) == 144, "latency: 3 ms min period @ 48kHz = 144 frames");

  const PeriodInfo period{100000, 30000};  // 10 ms default, 3 ms min
  expect(chooseExclusivePeriodHns(0, 48000, period) == 30000, "period: 0 frames selects device minimum period");
  expect(chooseExclusivePeriodHns(64, 48000, period) == 30000, "period: request below min clamps up to minPeriodHns");
  expect(chooseExclusivePeriodHns(256, 48000, period) == framesToHns(256, 48000), "period: request above min is honoured");

  const LatencyInfo excl = computeLatency(144, 20000, 48000, true, 144);
  // 2 * 144 (double buffer) + 96 (2 ms stream latency) = 384 frames = 8.0 ms; round-trip = 528 frames = 11.0 ms.
  expect(excl.streamLatencyFrames == 96, "latency: 2 ms stream latency = 96 frames @ 48kHz");
  expect(excl.totalOutputFrames == 384, "latency: exclusive total output = 2*buf + streamLatency");
  expect(std::fabs(excl.outputMs - 8.0) < 1e-6, "latency: exclusive outputMs = 8.0 ms");
  expect(std::fabs(excl.roundTripMs - 11.0) < 1e-6, "latency: exclusive roundTripMs = 11.0 ms");

  const LatencyInfo shared = computeLatency(256, 0, 44100, false, 0);
  expect(shared.totalOutputFrames == 256 && std::fabs(shared.outputMs - (1000.0 * 256.0 / 44100.0)) < 1e-6,
         "latency: shared mode outputMs matches buffer/rate");
}

void testFallbackStateMachine() {
  expect(classifyHResult(0u) == OpenFailure::None, "hresult: S_OK -> None");
  expect(classifyHResult(0x8889000Au) == OpenFailure::DeviceInUse, "hresult: AUDCLNT_E_DEVICE_IN_USE");
  expect(classifyHResult(0x8889000Eu) == OpenFailure::ExclusiveNotAllowed, "hresult: AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED");
  expect(classifyHResult(0x88890008u) == OpenFailure::FormatUnsupported, "hresult: AUDCLNT_E_UNSUPPORTED_FORMAT");
  expect(classifyHResult(0x88890019u) == OpenFailure::BufferInvalid, "hresult: AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED");
  expect(classifyHResult(0x88890004u) == OpenFailure::DeviceInvalidated, "hresult: AUDCLNT_E_DEVICE_INVALIDATED");
  expect(classifyHResult(0x80070490u) == OpenFailure::NoDevice, "hresult: E_NOTFOUND -> NoDevice");
  expect(classifyHResult(0x80004005u) == OpenFailure::ComError, "hresult: E_FAIL -> ComError");

  // Exclusive requested, device in use -> automatic fallback with clear reason.
  const BackendStatus fb = resolveFallbackStatus(true, OpenFailure::DeviceInUse, "", "WASAPI Shared (SDL)", "Speakers", 48000, 256, 256);
  expect(fb.mode == ActiveMode::WasapiSharedFallback && fb.fellBack && !fb.exclusiveActive && fb.exclusiveRequested,
         "fallback: exclusive busy transitions to WasapiSharedFallback");
  expect(fb.fallbackCode == OpenFailure::DeviceInUse && fb.fallbackReason.find("another application") != std::string::npos,
         "fallback: human-readable reason explains device busy");
  expect(fb.outputLatencyFrames == 256 && std::fabs(fb.outputLatencyMs - (1000.0 * 256.0 / 48000.0)) < 1e-6,
         "fallback: shared output latency reported accurately");
  expect(std::fabs(fb.roundTripLatencyMs - (1000.0 * 512.0 / 48000.0)) < 1e-6, "fallback: round-trip latency includes input");

  // Normal shared mode (exclusive NOT requested) -> no fallback banner.
  const BackendStatus sh = resolveFallbackStatus(false, OpenFailure::None, "", "CoreAudio (SDL)", "", 44100, 256, 0);
  expect(sh.mode == ActiveMode::SdlShared && !sh.fellBack && sh.fallbackReason.empty() && sh.deviceName == "System default",
         "fallback: normal shared mode reports SdlShared with empty fallbackReason");

#ifndef _WIN32
  // Non-Windows open cleanly reports NotAvailableOnPlatform without crashing.
  ExclusiveHost host;
  OpenFailure fail = OpenFailure::None;
  std::string err;
  expect(!host.open(Config{}, nullptr, nullptr, &fail, &err) && fail == OpenFailure::NotAvailableOnPlatform && !err.empty(),
         "host: non-Windows open fails cleanly with NotAvailableOnPlatform");
#endif
}

void testSettingsPersistence() {
  Settings s;
  expect(!s.getBool("audio.wasapi.exclusive"), "settings: audio.wasapi.exclusive defaults to false");
  expect(s.set("audio.wasapi.exclusive", true) && s.getBool("audio.wasapi.exclusive"), "settings: audio.wasapi.exclusive toggles true");
  const fs::path tmp = fs::temp_directory_path() / "gl_k95_wasapi_settings.json";
  std::string err;
  expect(s.save(tmp.string(), &err), "settings: save succeeds");
  Settings loaded;
  expect(loaded.load(tmp.string(), &err) && loaded.getBool("audio.wasapi.exclusive"), "settings: audio.wasapi.exclusive persists across load");
  std::error_code ec;
  fs::remove(tmp, ec);
}

}  // namespace

int main() {
  testSamplePacking();
  testFormatNegotiation();
  testChannelMasks();
  testExclusiveOutputs();
  testLatencyMath();
  testFallbackStateMachine();
  testSettingsPersistence();
  return finish();
}
