// Gridline - K-321i (0.8.0): what a project file sounds like (engine/Fingerprint.h finds it), as the
// project keeps it (Saved::matches, by the file's SHA-256). A match is proposed, then used or turned
// down by the user; it is never applied by itself. A used match is also the file's origin in the
// project table (kind "match": the file's matched seconds come from that part of the licensed file),
// so build() traces it as it does a sidecar. Only the licensed file's name and SHA-256 are kept, never
// its path.
#pragma once
#include <string>
#include <vector>
#include "TrackReceipt.h"

namespace gl::receipt {

struct MatchRec {
  std::string licensed;      // SHA-256 of the licensed file
  std::string name;          // its file name
  double a = 0, b = 0;       // the part of the licensed file (seconds)
  double qa = 0, qb = 0;     // the part of the project file that sounds like it
  double semitones = 0, scale = 1, score = 0;
  std::string date;
  std::string state = "proposed";  // "proposed", "used", "rejected"
};
std::string matchJson(const MatchRec& m);  // compact
bool matchFromJson(const std::string& json, MatchRec& m);

// Keeps a proposal for the file (a file turned down for this licensed file is not offered it again;
// a used match stays). True when it was kept.
bool proposeMatch(Saved& s, const std::string& fileHash, const MatchRec& m);
// The user uses it: the origin of kind "match" and the licensed file's name in the project's table.
void useMatch(Saved& s, const std::string& fileHash);
// The project files to listen to (K-321i): on this computer, hashed, not named like a Tracklib
// download, with no origin of their own and no match proposed or used; each once (by hash).
struct ListenFile {
  std::string path, hash;
};
std::vector<ListenFile> listenCandidates(const Measurement& m, const Saved& s);
// The match the project keeps for a file (false when none).
bool matchOf(const Saved& s, const std::string& fileHash, MatchRec& m);
// The user turns it down (it is not offered again); a used one is taken back (its origin goes).
void rejectMatch(Saved& s, const std::string& fileHash);

}  // namespace gl::receipt
