// Gridline — audio clip playback (arrangement). Audio thread: no allocation.
//
// Plain clips read the source at a fixed rate through a band-limited
// windowed-sinc kernel; every output sample follows from the song position
// alone, so playback can start, seek or loop anywhere.
//
// J-87: pitched, stretched and tempo-synced clips play their offline-quality
// render (ProgAudioClip::hq, engine/TimeStretch) once it is ready, indexed by
// the sample count since the clip's first sample.
//
// J-153: while the render is on its way, and while the channel pitch is off
// the render's pitch (automation), the clip plays through the same stretch in
// realtime (ProgAudioClip::rt: one continuous engine stream; a jump restarts
// it, primed with the audio before, so its first frame is already settled).
// J-145: switching between the render and the realtime stretch crossfades
// over 10 ms.
#include <algorithm>
#include <cmath>
#include "Dsp.h"
#include "Program.h"
#include "SampleTap.h"
#include "../core/ClampSafe.h"

namespace gl {

namespace {
constexpr double kDeclick = 0.002;     // minimum fade at clip edges, seconds
constexpr double kSwitchFade = 0.010;  // seconds: render <-> realtime crossfade
constexpr double kPrimeAhead = 0.15;   // J-170: seconds ahead a clip's realtime stream begins priming
constexpr double kWarpCatchUp = 0.03;  // K-85: seconds over which a stream glides onto a moved warp
constexpr double kWarpRestart = 0.05;  // K-85: source seconds off the time map past which it restarts instead

// The realtime stretch's reader: source frames in clip direction (reverse
// clips read from the end), silence outside the sound and past the window.
void readClip(void* ctx, float* const* dst, int frames) {
  auto* v = static_cast<ClipVoice*>(ctx);
  const auto n = static_cast<int64_t>(v->src ? v->src->frames() : 0);
  for (int i = 0; i < frames; ++i) {
    const int64_t k = v->cursor + i;
    const int64_t f = v->reverse ? n - 1 - k : k;
    const bool in = k < v->endFrame && f >= 0 && f < n;
    dst[0][i] = in ? v->src->left[static_cast<size_t>(f)] : 0.f;
    dst[1][i] = in ? v->src->right[static_cast<size_t>(f)] : 0.f;
  }
  v->cursor += frames;
}

// Band-limited read (J-87): plain clips, sample-rate conversion.
inline void readFrameSinc(const Sample& s, double sec, bool reverse, float& l, float& r, const stretch::SincTable& t, double rate) {
  if (s.frames() == 0 || !std::isfinite(s.sampleRate) || s.sampleRate <= 0 || !std::isfinite(sec)) {
    l = r = 0.f;
    return;
  }
  double f = sec * s.sampleRate;
  const double last = static_cast<double>(s.frames() - 1);
  if (reverse) f = last - f;
  if (!(f >= -1e-6) || f > last + 1e-6) {
    l = r = 0.f;
    return;
  }
  const double fr = f - std::floor(f);
  if (rate <= 1.000001 && (fr < 1e-7 || fr > 1 - 1e-7)) {  // on a sample, not reading faster: exact
    const auto i = static_cast<size_t>(gl::clampSafe(std::llround(f), 0LL, static_cast<long long>(s.frames() - 1)));
    l = s.left[i];
    r = s.right[i];
    return;
  }
  stretch::readSinc2(s.left.data(), s.right.data(), static_cast<int64_t>(s.frames()), f, rate, t, l, r);
}

// J-170: the stream primed ahead is the one a start at the clip's first
// frame makes: the same sound, window, direction and speed, and the same
// source frame within rounding (the source position each block computes for
// the clip's first frame carries its own rounding, so the frame it floors to
// can differ by one; tempo-synced clips: the speed within rounding too). A
// channel pitch that moved since it began priming is glided to (the stream
// followed it while priming).
bool primedFits(const ClipVoice& rv, const Sample& s, const ProgAudioClip& c, double speed, double pitch, int64_t cursor0) {
  return rv.src == &s && rv.reverse == c.reverse && rv.endFrame == static_cast<int64_t>(std::ceil(c.srcEnd * s.sampleRate)) &&
         std::llabs(rv.primeCursor - cursor0) <= 1 && std::fabs(speed - rv.primeSpeed) <= 1e-9 * std::max(1.0, speed) && rv.primePitch > 0 && pitch > 0 &&
         std::fabs(std::log(pitch / rv.primePitch)) < std::log(2.0) / 24.0;
}

// K-85: the source position `p` source seconds into the clip's unwarped
// time map (srcStart + p unwarped; through the warp markers when it has them).
inline double clipSrc(const ProgAudioClip& c, double p) {
  return c.warp.empty() ? c.srcStart + p : warpSourceAt(c.warp.data(), c.warp.size(), c.warpBase + p);
}

// The heard pitch (before the channel's) at `secRate` source seconds per
// playback second. J-193: a resampled tempo-locked clip's follows its speed.
double pitchOf(const ProgAudioClip& c, double secRate) {
  if (c.resampleSync) return (c.granular ? c.pitch : 1.0) * secRate;
  return c.granular ? c.pitch : c.speed;
}

}  // namespace

std::shared_ptr<ClipVoice> makeClipVoice(double sampleRate, stretch::Engine engine, double sourceRate, bool spread) {
  auto v = std::make_shared<ClipVoice>();
  sampleRate = std::isfinite(sampleRate) && sampleRate > 0 ? sampleRate : 44100.0;
  sourceRate = std::isfinite(sourceRate) && sourceRate > 0 ? sourceRate : 0.0;
  const double toFrames = sourceRate > 0 && engine == stretch::Engine::Stretch ? std::clamp(sourceRate / sampleRate, 0.0625, 16.0) : 1.0;
  const double top = 8.0 * std::max(1.0, toFrames);
  v->voice.prepare(2, sampleRate, top, top, false, engine, toFrames / 8.0, sourceRate, spread);
  return v;
}

double audioClipLookahead() { return kPrimeAhead; }

bool audioClipsNear(const std::vector<ProgAudioClip>& clips, double t0, double tA) {
  for (const ProgAudioClip& c : clips) {
    if (static_cast<double>(c.start) > tA + 1.0) return false;  // sorted by start
    if (static_cast<double>(c.end) >= t0 - 1.0) return true;
  }
  return false;
}

void renderAudioClips(const std::vector<ProgAudioClip>& clips, const TempoMap& map, double sr, double anchorTick,
                      int64_t clock, int from, int len, float* L, float* R, double pitchSemis, const uint8_t* skipTrack) {
  if (clips.empty() || len <= 0 || !std::isfinite(sr) || sr <= 0) return;
  auto skipped = [&](const ProgAudioClip& c) { return skipTrack && c.track >= 0 && c.track < kMaxPlaylistTracks && skipTrack[c.track] != 0; };
  const double chanRatio = std::isfinite(pitchSemis) && pitchSemis != 0 ? std::pow(2.0, std::clamp(pitchSemis, -60.0, 60.0) / 12.0) : 1.0;
  const bool readsOnly = tap::readsOnly();
  const bool tapOn = tap::active();  // K-321: once per block, not per clip
  const stretch::SincTable& rt = stretch::sincTable(stretch::Quality::Realtime);  // built by the program builder
  const double t0 = map.tickAfterSamples(anchorTick, static_cast<double>(clock), sr);
  const double t1 = map.tickAfterSamples(anchorTick, static_cast<double>(clock + len), sr);
  const double sec0 = map.secondsAt(t0);
  auto sampleOf = [&](double tick) {  // same rounding as note dispatch
    return static_cast<int64_t>(std::ceil(map.samplesBetween(anchorTick, tick, sr) - 1e-9)) - clock;
  };
  auto tickAt = [&](int64_t i) { return t0 + (t1 - t0) * static_cast<double>(i) / static_cast<double>(len); };
  for (const ProgAudioClip& c : clips) {
    if (static_cast<double>(c.start) > t1 + 1.0) break;  // sorted by start
    if (static_cast<double>(c.end) < t0 - 1.0 || !c.sample || c.sample->frames() == 0 || !std::isfinite(c.sample->sampleRate) ||
        c.sample->sampleRate <= 0 || skipped(c))
      continue;
    int64_t a = gl::clampSafe<int64_t>(sampleOf(static_cast<double>(c.start)), 0, len);
    int64_t b = gl::clampSafe<int64_t>(sampleOf(static_cast<double>(c.end)), 0, len);
    if (b <= a) continue;
    const Sample& s = *c.sample;
    // Source position at playback time u (seconds since the clip start).
    auto srcAt = [&](double u, double tickAtU) {
      return clipSrc(c, c.secPerTick > 0 ? (tickAtU - static_cast<double>(c.start)) * c.secPerTick : u * c.speed);
    };
    auto uOf = [&](int64_t i) { return sec0 + static_cast<double>(i) / sr - c.startSec; };
    // Declick only where the clip cuts into the audio (an explicit fade replaces it).
    // J-43: FL's per-edge declicker mode: 2 bypasses it, 1 / 3 always declick.
    // J-196: the levels once per block (the UI thread may patch them).
    const uint8_t declickIn = c.declickIn, declickOut = c.declickOut;
    const double fadeIn = c.fadeIn, fadeOut = c.fadeOut;
    const double gain = c.gain;
    const double pan = std::clamp<double>(static_cast<double>(c.pan), -1.0, 1.0);
    double panL = 1.0, panR = 1.0;
    dsp::panGains(pan, panL, panR);
    // J-219: Track Receipt pass: the source seconds this block plays. K-321: the slot is found once
    // per clip, not per block; a file the pass doesn't watch has nothing to work out.
    if (tapOn && gain > 0) {
      tap::OwnerScope own(c.clip, t0);
      tap::Slot* const slot = tap::slotFor(&s, c.tapSlot);
      if (slot) {
        const int64_t firstAt = sampleOf(static_cast<double>(c.start));
        const double sa = srcAt(uOf(a), tickAt(a)), sb = std::min(srcAt(uOf(b), tickAt(b)), c.srcEnd);
        if (firstAt >= 0 && firstAt < len) {
          tap::play(slot);
          // K-321: the speed (source seconds per playback second, over this block) and the pitch heard.
          const double secRate = (sb - sa) * sr / static_cast<double>(b - a);
          const double heard = pitchOf(c, secRate) * chanRatio;
          if (heard > 0) tap::pitch(slot, 12.0 * std::log2(heard), secRate);
        }
        if (sb > sa) {  // K-321: with the block's output frames (play time, segments)
          const double total = s.seconds();
          if (c.reverse)
            tap::mark(slot, total - sb, total - sa, from + static_cast<int>(a), from + static_cast<int>(b), true);
          else
            tap::mark(slot, sa, sb, from + static_cast<int>(a), from + static_cast<int>(b));
        }
      }
    }
    if (readsOnly) {  // K-319: a Track Receipt pass that only measures: no sound
      continue;
    }
    const bool dIn = declickIn == 2 ? false : declickIn == 1 || declickIn == 3 || c.srcStart > 0;
    const bool dOut = declickOut == 2 ? false : declickOut == 1 || declickOut == 3 || c.cutEnd;
    const double fin = fadeIn > 0 ? fadeIn : (dIn ? kDeclick : 0.0);
    const double fout = fadeOut > 0 ? fadeOut : (dOut ? kDeclick : 0.0);
    // J-43: FL's fade law, sampled like FL (n = round(length · rate) steps).
    const FadeLaw lawIn = FadeLaw::make(c.shapeIn, c.tensionIn), lawOut = FadeLaw::make(c.shapeOut, c.tensionOut);
    const double nIn = fadeSamples(fadeIn, sr), nOut = fadeSamples(fadeOut, sr);
    // J-87: the offline render, while it applies.
    // (A render in progress publishes its finished start: frames below hqReady.)
    // J-145: a render at another pitch still plays while the realtime stretch fades in.
    const stretch::RenderedClip* hq = c.hq && !c.hq->failed.load(std::memory_order_acquire) ? c.hq.get() : nullptr;
    const bool hqPitch = hq && std::fabs(pitchSemis - c.hqSemis) < 1e-6;
    const int64_t hqReady = hq ? hq->readyFrames.load(std::memory_order_acquire) : 0;
    const int64_t hqFrames = hq ? hq->frames() : 0;
    const double mixStep = 1.0 / std::max(1.0, kSwitchFade * sr);
    const int64_t first = sampleOf(static_cast<double>(c.start));  // block index of the clip's first sample
    const double readRate = c.speed * s.sampleRate / sr;              // source frames per output frame (plain reads)
    // J-193: a resampled tempo-locked clip's read rate over this block.
    const double syncRate = c.resampleSync ? std::max(1e-6, c.secPerTick * (t1 - t0) * s.sampleRate / static_cast<double>(len)) : 1.0;
    const bool plain = !c.granular && chanRatio == 1.0;
    // J-153: the realtime stretch runs over the frames of this block unless
    // the render covers all of them (and the crossfade to it is complete).
    ClipVoice* rv = c.rt.get();
    bool rtOn = false;
    if (rv && !plain) {
      const int64_t ma = a - first, mb = b - first;
      const bool covered = hqPitch && ma >= 0 && (mb <= hqReady || hqReady >= hqFrames);
      rtOn = !(covered && (c.rtMixAt != ma || c.rtMix >= 1.0));
    }
    for (int64_t s0 = a; s0 < b; s0 += ClipVoice::kOut) {
      const int64_t s1 = std::min<int64_t>(b, s0 + ClipVoice::kOut);
      if (rtOn) {
        const int n = static_cast<int>(s1 - s0);
        const int64_t m0 = s0 - first;
        const double src0 = srcAt(uOf(s0), tickAt(s0)), src1 = srcAt(uOf(s1), tickAt(s1));
        // Source seconds per playback second over this stretch of the block.
        const double secRate = c.secPerTick > 0 || !c.warp.empty() ? std::max(0.0, (src1 - src0) * sr / n) : c.speed;
        const double toFrames = s.sampleRate / sr;
        double speed = secRate * toFrames;
        const double pitch = pitchOf(c, secRate) * chanRatio * toFrames;
        bool restart = rv->next != m0 || rv->gen != c.rtGen;  // a jump (or the first block, J-196: a new timing): a fresh stream, primed
        const int pre = rv->voice.prerollFor(speed);
        const int64_t cursor0 = static_cast<int64_t>(std::floor(src0 * s.sampleRate)) - pre;
        if (!restart && rv->primed)  // J-170: begun ahead; it plays only if it is the stream starting here would make
          restart = !primedFits(*rv, s, c, speed, pitch, cursor0);
        // K-85: a warp marker moved under a playing stream (the program keeps
        // its gen): the stream glides back onto the new time map within
        // kWarpCatchUp of playback instead of restarting (a restart every
        // frame of a drag clicks); a jump too far for that restarts it.
        if (!restart && !c.warp.empty()) {
          const double err = src0 - rv->pos;
          if (std::fabs(err) > kWarpRestart) {
            restart = true;
          } else {
            const double lim = 0.25 * speed + 0.01 * toFrames;
            speed += gl::clampSafe(err * s.sampleRate / (kWarpCatchUp * sr), -lim, lim);
          }
        }
        if (restart) {
          rv->gen = c.rtGen;
          rv->src = &s;
          rv->reverse = c.reverse;
          rv->endFrame = static_cast<int64_t>(std::ceil(c.srcEnd * s.sampleRate));
          rv->cursor = cursor0;
          rv->voice.start(&readClip, rv, speed, pitch, pre);
          rv->pos = src0;
        }
        rv->primed = false;
        float* o[2] = {rv->out[0], rv->out[1]};
        rv->voice.render(o, n, speed, pitch, &readClip, rv);
        rv->next = m0 + n;
        rv->pos += speed * n / s.sampleRate;
      }
      for (int64_t i = s0; i < s1; ++i) {
        const double u = uOf(i);
        double g = gain;
        // Fades (J-38: curve shape and tension; the 2 ms declick stays linear).
        if (fin > 0 && u < fin) g *= fadeIn > 0 ? lawIn.gain(fadeProgressIn(u * sr, nIn)) : std::max(0.0, u / fin);
        const double rest = c.durSec - u;
        if (fout > 0 && rest < fout) g *= fadeOut > 0 ? lawOut.gain(fadeProgressOut(rest * sr, nOut)) : std::max(0.0, rest / fout);
        if (g <= 0.0) continue;
        float l = 0.f, r = 0.f;
        const int64_t m = i - first;
        // The render's frame, if it has one here (past its end: silence).
        float hl = 0.f, hr = 0.f;
        const bool hqHas = hq && m >= 0 && (m < hqReady || hqReady >= hqFrames);
        if (hqHas && m < hqReady) hl = hq->L[static_cast<size_t>(m)], hr = hq->R[static_cast<size_t>(m)];
        const double target = hqHas && hqPitch ? 1.0 : 0.0;
        double mix = c.rtMixAt == m ? c.rtMix : target;  // after a jump: no fade
        mix = mix < target ? std::min(target, mix + mixStep) : std::max(target, mix - mixStep);
        if (!hqHas) mix = 0;
        c.rtMix = mix, c.rtMixAt = m + 1;
        if (hqPitch && m < 0) continue;
        if (mix >= 1.0) {
          l = hl, r = hr;
        } else if (rtOn) {
          l = rv->out[0][i - s0], r = rv->out[1][i - s0];
        } else {  // plain read (also the fallback without a realtime stretch: the timing stays)
          const double src = srcAt(u, tickAt(i));
          if (src < c.srcEnd) readFrameSinc(s, src, c.reverse, l, r, rt, c.resampleSync ? syncRate : c.secPerTick > 0 ? 1.0 : readRate);
        }
        if (mix > 0.0 && mix < 1.0) {  // crossfading (equal gain: both carry the same sound)
          // An S-curve over the linear ramp: no corner where the fade starts or ends.
          const double w = mix * mix * (3.0 - 2.0 * mix);
          l = static_cast<float>(w * hl + (1.0 - w) * l);
          r = static_cast<float>(w * hr + (1.0 - w) * r);
        }
        L[from + i] += l * static_cast<float>(g * panL);
        R[from + i] += r * static_cast<float>(g * panR);
      }
    }
  }

  // J-170: the realtime stream of a clip starting soon begins now and does
  // its start-up work (pre-roll, Rubber Band's start delay: 17 engine steps
  // at 44.1 kHz; K-64: the stretch's pre-roll: 8 engine steps, 17 from a 96 kHz
  // source) spread over the blocks before the clip, which then plays it from
  // its first frame (above) as if it had started there.
  const auto ahead = static_cast<int64_t>(std::llround(kPrimeAhead * sr));
  const double tA = map.tickAfterSamples(anchorTick, static_cast<double>(clock + len + ahead), sr);
  for (const ProgAudioClip& c : clips) {
    if (static_cast<double>(c.start) > tA + 1.0) break;  // sorted by start
    ClipVoice* rv = c.rt.get();
    if (!rv || !c.sample || c.sample->frames() == 0 || !std::isfinite(c.sample->sampleRate) || c.sample->sampleRate <= 0 ||
        (!c.granular && chanRatio == 1.0))
      continue;
    const int64_t first = sampleOf(static_cast<double>(c.start));
    if (first < len || first >= len + ahead) continue;
    if (c.hq && !c.hq->failed.load(std::memory_order_acquire) && std::fabs(pitchSemis - c.hqSemis) < 1e-6 &&
        c.hq->readyFrames.load(std::memory_order_acquire) > 0)
      continue;  // its render plays
    const Sample& s = *c.sample;
    // As the block it starts in will compute them.
    const double toFrames = s.sampleRate / sr;
    double secRate = c.secPerTick > 0 ? std::max(0.0, c.secPerTick * (t1 - t0) * sr / len) : c.speed;
    const double u = sec0 + static_cast<double>(first) / sr - c.startSec;
    const double tk = t0 + (t1 - t0) * static_cast<double>(first) / static_cast<double>(len);
    const double lin = c.secPerTick > 0 ? (tk - static_cast<double>(c.start)) * c.secPerTick : u * c.speed;
    const double src0 = clipSrc(c, lin);
    if (!c.warp.empty()) secRate *= warpSpeedAt(c.warp.data(), c.warp.size(), c.warpBase + lin);  // K-85: its first section's speed
    const double speed = secRate * toFrames;
    const double pitch = pitchOf(c, secRate) * chanRatio * toFrames;
    const int pre = rv->voice.prerollFor(speed);
    const int64_t cursor0 = static_cast<int64_t>(std::floor(src0 * s.sampleRate)) - pre;
    if (!(rv->primed && rv->next == 0 && rv->gen == c.rtGen && primedFits(*rv, s, c, speed, pitch, cursor0))) {
      rv->gen = c.rtGen;
      rv->src = &s;
      rv->reverse = c.reverse;
      rv->endFrame = static_cast<int64_t>(std::ceil(c.srcEnd * s.sampleRate));
      rv->cursor = cursor0;
      rv->voice.startLater(&readClip, rv, speed, pitch, pre);
      rv->primed = true, rv->next = 0, rv->pos = src0;
      rv->primeSpeed = speed, rv->primePitch = pitch, rv->primeCursor = cursor0, rv->credit = 0;
    }
    const int left = rv->voice.primeLeft(speed);
    if (left <= 0) continue;
    rv->credit += first <= 2 * static_cast<int64_t>(len) ? 1e9 : static_cast<double>(left) * len / static_cast<double>(first - len);
    if (rv->credit < std::min(256.0, static_cast<double>(left))) continue;  // (whole engine steps)
    const int64_t f0 = rv->voice.fedFrames();
    rv->voice.prime(&readClip, rv, speed, pitch, static_cast<int>(std::min(rv->credit, 1e9)));
    rv->credit -= static_cast<double>(rv->voice.fedFrames() - f0);
  }
}

}  // namespace gl
