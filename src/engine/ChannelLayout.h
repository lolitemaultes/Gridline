// K-572: the channel layout a CAF ("chan") or AIFF ("CHAN") file states, and what the loader makes of it.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace gl::chanlayout {

// The speaker of every channel of an uncompressed CAF or AIFF file, in the file's order; empty: none stated, damaged,
// not for this many channels, or an order Gridline does not know. (A compressed CAF's decoder sorts its channels:
// FFmpeg by itself, the Mac's in AudioCodecsAac.cpp.)
struct Layout {
  uint32_t tag = 0;  // as written (0: a list of descriptions, 0x10000: a bitmap)
  std::vector<uint32_t> speakers;
};
Layout read(const uint8_t* p, size_t n, unsigned channels);

// Puts the frames in the WAV order (L R C LFE, then the surround pairs; the front pair is then the first two). A
// folded 5.1 / 7.1 load follows every order it can tell; a plain load the orders whose first two channels may not be the
// front pair: the tags 114 (3.0), 116 (4.0), 119, 120 (5.0), 123, 124 (5.1) and 127 (7.1), and a list of descriptions
// of 5.1 or 7.1 (user decisions 12-22). Anything else stays as the file has it.
void toWavOrder(float* data, uint64_t frames, unsigned channels, const Layout& layout, bool fold);

// For a system decoder that hands the channels over as the stream has them (AudioToolbox): puts the frames in the WAV
// order for good, plain and folded loads alike, as the other decoders do. `speakers`: the speaker of every channel in
// the format's own numbers; without a left and a right one among them nothing is moved.
void sortDecoded(float* data, uint64_t frames, const std::vector<uint32_t>& speakers);
// True when `speakers` tells where the front pair is: one left and one right (else a layout says nothing useful).
bool namesFrontPair(const std::vector<uint32_t>& speakers);
// The order AAC and Apple Lossless streams of 3 to 8 channels keep when nothing else is stated; empty: other counts.
std::vector<uint32_t> streamOrder(unsigned channels);

// Puts each frame's channels in a new order: channel c is taken from channel from[c] (up to 8 channels).
void reorder(float* data, uint64_t frames, unsigned channels, const int* from);

}  // namespace gl::chanlayout
