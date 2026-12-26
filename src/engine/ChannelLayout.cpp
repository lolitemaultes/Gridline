#include "ChannelLayout.h"

#include <algorithm>
#include <cstring>

namespace gl::chanlayout {
namespace {

// The format's numbers for the speakers a surround file has. Bit k of a bitmap is speaker k + 1.
enum Speaker : uint32_t { L = 1, R = 2, C = 3, LFE = 4, Ls = 5, Rs = 6, Lc = 7, Rc = 8, Cs = 9, Lsd = 10, Rsd = 11, Rls = 33, Rrs = 34 };
constexpr uint32_t kBitmap = 0x10000;

uint32_t be32(const uint8_t* p) { return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3]; }

// The layout chunk's body: tag, bitmap, number of descriptions, then 20 bytes for each (its first number: the speaker).
Layout parse(const uint8_t* p, size_t n, unsigned channels) {
  Layout out;
  if (n < 12) return out;
  out.tag = be32(p);
  const uint32_t bits = be32(p + 4), count = be32(p + 8);
  std::vector<uint32_t> s;
  if (out.tag == 0) {
    if (count != channels || (n - 12) / 20 < count) return out;
    for (uint32_t i = 0; i < count; ++i) s.push_back(be32(p + 12 + 20 * size_t{i}));
  } else if (out.tag == kBitmap) {
    for (uint32_t k = 0; k < 32; ++k)
      if (bits >> k & 1u) s.push_back(k + 1);
  } else if ((out.tag & 0xFFFFu) == channels) {
    switch (out.tag >> 16) {
      case 114: s = {C, L, R}; break;
      case 116: s = {C, L, R, Cs}; break;
      case 119: s = {L, C, R, Ls, Rs}; break;
      case 120: s = {C, L, R, Ls, Rs}; break;
      case 121: s = {L, R, C, LFE, Ls, Rs}; break;
      case 122: s = {L, R, Ls, Rs, C, LFE}; break;
      case 123: s = {L, C, R, Ls, Rs, LFE}; break;
      case 124: s = {C, L, R, Ls, Rs, LFE}; break;
      case 126: s = {L, R, C, LFE, Ls, Rs, Lc, Rc}; break;
      case 127: s = {C, Lc, Rc, L, R, Ls, Rs, LFE}; break;
      case 128: s = {L, R, C, LFE, Ls, Rs, Rls, Rrs}; break;
      default: break;
    }
  }
  if (s.size() == channels) out.speakers = std::move(s);
  return out;
}

}  // namespace

Layout read(const uint8_t* p, size_t n, unsigned channels) {
  if (n < 12) return {};
  const bool caf = std::memcmp(p, "caff", 4) == 0;
  if (!caf && std::memcmp(p, "FORM", 4) != 0) return {};
  const size_t head = caf ? 12 : 8;
  Layout out;
  bool pcm = !caf;
  for (size_t at = caf ? 8 : 12; n - at >= head;) {
    const uint64_t size = caf ? (uint64_t{be32(p + at + 4)} << 32 | be32(p + at + 8)) : be32(p + at + 4);
    const uint8_t* body = p + at + head;
    const size_t left = n - at - head;
    if (size > left) break;  // the last chunk, or a damaged file (a CAF's last data chunk may leave its size open)
    if (std::memcmp(p + at, caf ? "chan" : "CHAN", 4) == 0) out = parse(body, static_cast<size_t>(size), channels);
    if (caf && std::memcmp(p + at, "desc", 4) == 0) pcm = size >= 12 && std::memcmp(body + 8, "lpcm", 4) == 0;
    const uint64_t step = size + (caf ? 0 : (size & 1));
    if (step > left) break;
    at += head + static_cast<size_t>(step);
  }
  return pcm ? out : Layout{};
}

void reorder(float* data, uint64_t frames, unsigned channels, const int* from) {
  float frame[8];
  for (uint64_t i = 0; i < frames; ++i, data += channels) {
    std::copy_n(data, channels, frame);
    for (unsigned c = 0; c < channels; ++c) data[c] = frame[from[c]];
  }
}

void toWavOrder(float* data, uint64_t frames, unsigned channels, const Layout& layout, bool fold) {
  const uint32_t kind = layout.tag >> 16;
  if (layout.speakers.size() != channels) return;
  int from[8];
  if (kind == 114 || kind == 116 || kind == 119 || kind == 120) {  // 3 to 5 channels: L R C, then the others as they come
    unsigned at = 3;
    for (unsigned c = 0; c < channels; ++c) {
      const uint32_t s = layout.speakers[c];
      from[s == L ? 0 : s == R ? 1 : s == C ? 2 : at++] = static_cast<int>(c);
    }
    reorder(data, frames, channels, from);
    return;
  }
  if (channels != 6 && channels != 8) return;
  if (!fold && layout.tag != 0 && kind != 123 && kind != 124 && kind != 127) return;
  unsigned n = 0;
  auto take = [&](uint32_t speaker) {
    const auto it = std::find(layout.speakers.begin(), layout.speakers.end(), speaker);
    if (it == layout.speakers.end()) return false;
    from[n++] = static_cast<int>(it - layout.speakers.begin());
    return true;
  };
  for (uint32_t s : {L, R, C, LFE})
    if (!take(s)) return;
  // The pairs, back before side as in a WAV file; a wide front pair folds like a surround pair.
  constexpr uint32_t pairs[][2] = {{Rls, Rrs}, {Lc, Rc}, {Ls, Rs}, {Lsd, Rsd}};
  for (const auto& pair : pairs) {
    if (n + 2 > channels) break;
    const unsigned before = n;
    if (!take(pair[0]) || !take(pair[1])) n = before;
  }
  if (n == channels) reorder(data, frames, channels, from);
}

bool namesFrontPair(const std::vector<uint32_t>& speakers) {
  return std::count(speakers.begin(), speakers.end(), L) == 1 && std::count(speakers.begin(), speakers.end(), R) == 1;
}

void sortDecoded(float* data, uint64_t frames, const std::vector<uint32_t>& speakers) {
  const size_t channels = speakers.size();
  if (channels < 3 || channels > 8 || !namesFrontPair(speakers)) return;
  int from[8];
  bool used[8] = {};
  unsigned n = 0;
  for (uint32_t s : {L, R, C, LFE, Rls, Rrs, Lc, Rc, Cs, Ls, Rs, Lsd, Rsd})
    for (size_t c = 0; c < channels; ++c)
      if (speakers[c] == s && !used[c]) from[n++] = static_cast<int>(c), used[c] = true;
  for (size_t c = 0; c < channels; ++c)
    if (!used[c]) from[n++] = static_cast<int>(c);
  reorder(data, frames, static_cast<unsigned>(channels), from);
}

std::vector<uint32_t> streamOrder(unsigned channels) {
  switch (channels) {
    case 3: return {C, L, R};
    case 4: return {C, L, R, Cs};
    case 5: return {C, L, R, Ls, Rs};
    case 6: return {C, L, R, Ls, Rs, LFE};
    case 7: return {C, L, R, Ls, Rs, Cs, LFE};
    case 8: return {C, Lc, Rc, L, R, Ls, Rs, LFE};
    default: return {};
  }
}

}  // namespace gl::chanlayout
