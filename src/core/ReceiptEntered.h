// Gridline - K-321f: what the user enters for a use the Track Receipt cannot measure (a sample
// played inside a third-party plugin): the parts used ("0:01-0:03, 0:10-0:12") or only a length
// ("4.5", "4.5 s", "0:04.5"). Kept in FileFields::uses by the use's key; build() applies them
// before the file's own typed parts (FileFields::ranges) and length (FileFields::seconds).
#pragma once
#include <string>
#include "TrackReceipt.h"

namespace gl::receipt {

struct Entry {
  enum class Kind { None, Ranges, Seconds, Invalid };
  Kind kind = Kind::None;
  Ranges ranges;       // Kind::Ranges
  double seconds = 0;  // Kind::Seconds
};
// What `text` says: empty is None; parts, else a length; anything else Invalid.
Entry parseEntry(const std::string& text);
// The key of a use in FileFields::uses: "<owner>:<slot>".
std::string useKey(ObjectId owner, int slot);
// Whether the window shows a file's own "Parts used" field (typed for the whole file before 0.8.0):
// only while it holds parts or a length, so a project saved with one keeps showing and applying it.
inline bool showsFileParts(const FileFields& f) { return !f.ranges.empty() || !f.seconds.empty(); }

}  // namespace gl::receipt
