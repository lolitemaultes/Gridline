// Gridline - Scribe analysis file (.glpitch, K-84 phase 1): a MelodicAnalysis saved next to the
// project's audio so it is computed once and shared (collaborators fetch it like audio instead of
// recomputing it, which keeps every peer on the same notes whatever their CPU).
//
// Layout (little-endian):
//   "GLPITCH\0"            8 bytes magic
//   u32 format version     (kAnalysisFormatVersion; a newer file is refused)
//   u32 analyser version   (the analyser that made it: MelodicAnalysis::analyserVersion; K-470 K1)
//   chunks                 { u32 tag, u64 length, bytes }; unknown tags are skipped
//   "HASH" chunk           u64 FNV-1a of every byte before it; must be last and must match
// Chunks: SRC (source id: the audio file's content hash), SETS, META, F0, CENT, VOIC, LEVL, MARK,
// ONST, CONS, NOTE, KEY.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "MelodicAnalysis.h"

namespace gl::pitch {

inline constexpr uint32_t kAnalysisFormatVersion = 1;

uint64_t fnv1a64(const void* data, size_t n, uint64_t h = 1469598103934665603ull);

// The cache key for (source, settings, analyser version): 16 hex digits. Version 0: the newest of the settings' mode.
std::string analysisKey(const std::string& sourceId, const MelodicSettings& s, uint32_t analyserVersion = 0);

std::vector<uint8_t> encodeAnalysis(const MelodicAnalysis& a, const std::string& sourceId);

struct AnalysisFileInfo {
  uint32_t formatVersion = 0, analyserVersion = 0;
  std::string sourceId;
};
// False (with a reason in err) for a wrong magic, a newer format, a bad hash, a truncated or
// inconsistent file. `a` is only written on success.
bool decodeAnalysis(const uint8_t* p, size_t n, MelodicAnalysis& a, AnalysisFileInfo* info = nullptr, std::string* err = nullptr);

// Atomic write (temporary file, then rename). Never call from the audio thread.
bool writeAnalysisFile(const std::string& path, const MelodicAnalysis& a, const std::string& sourceId);
bool readAnalysisFile(const std::string& path, MelodicAnalysis& a, AnalysisFileInfo* info = nullptr, std::string* err = nullptr);

}  // namespace gl::pitch
