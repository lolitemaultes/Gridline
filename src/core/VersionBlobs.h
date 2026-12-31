// Gridline: K-472 "Never lose work", slice V8: shared blobs in the versions store.
//
// A version file is the project's text. Its large strings (a hosted plugin's saved state, FL Studio import data, a
// named checkpoint's snapshot, anything else of kMinBytes or more) are what makes 100 versions of a project with a
// 5 MB plugin state take 500 MB, although they rarely change between two versions. So each one is written once per
// store, as <store>/blobs/<sha256> (the string's bytes exactly as the project text holds them, quotes and escapes
// excluded), and the version file holds a reference in its place:
//
//   "data": "gl-blob:<sha256 of the bytes, 64 hex digits>:<their length>"
//
// and its top-level format tag reads "gridline-project+blobs" instead of "gridline-project", so a Gridline from
// before V8 refuses the file as not a project ("bad format tag") instead of loading those references as data.
//
// join() puts the strings back byte for byte (the result is the exact text that was split, so the version's meta
// sha256 still checks the whole project), checking each blob's length and hash on the way: a blob that is missing or
// no longer matches its name makes the version damaged, never a project with wrong data. loadProject() joins a file
// that holds references from the blobs folder next to its folder (<store>/v/../blobs), so File > Open opens a version
// file where it is.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace gl::versions::blobs {

// Strings shorter than this stay in the version file (a named constant: the budget tests and the bench use it).
inline constexpr size_t kMinBytes = 64 * 1024;
inline constexpr const char* kTag = "gridline-project+blobs";  // the format tag of a version file that holds references
inline constexpr const char* kFolder = "blobs";               // <store>/blobs

struct Part {
  std::string sha;    // lower-case hex sha256 of `bytes`
  std::string bytes;  // the string as the text holds it (escaped JSON, without its quotes)
};
struct Ref {
  std::string sha;
  int64_t size = 0;
  bool operator<(const Ref& o) const { return sha != o.sha ? sha < o.sha : size < o.size; }
  bool operator==(const Ref& o) const { return sha == o.sha && size == o.size; }
};

// Splits `text` (a project's text): strings of `minBytes` or more go to `parts` (each distinct one once, in the order
// first met) and `compact` holds the references. false (compact and parts left empty) when there is nothing to share,
// or when the text cannot be split safely (no top-level "format": "gridline-project", or it already holds something
// that reads like a reference): then the version is written whole, as before V8.
bool split(const std::string& text, size_t minBytes, std::string& compact, std::vector<Part>& parts);
// Whether `text` is a version file that holds references (its top-level format tag is kTag).
bool isCompact(const std::string& text);
// The references in a compact text, each distinct one once.
std::vector<Ref> refsIn(const std::string& compact);
// The whole text back from `compact` and the blobs in `blobsDir`. false + err when a blob is missing, has another
// length or no longer matches its hash (badSha names it), or when `compact` is not a split text.
bool join(const std::string& compact, const std::string& blobsDir, std::string& full, std::string* err = nullptr,
          std::string* badSha = nullptr);
// The blobs folder of the store a version file at `versionFile` belongs to (<store>/v/<id>.gridline -> <store>/blobs).
std::string folderForVersionFile(const std::string& versionFile);
// The file of blob `sha` in `blobsDir`.
std::string pathOf(const std::string& blobsDir, const std::string& sha);
bool validSha(const std::string& sha);

}  // namespace gl::versions::blobs
