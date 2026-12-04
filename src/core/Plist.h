// Gridline: minimal property list reader (binary "bplist00" and XML) for
// plugin states saved as Audio Unit class info. Only what state decoders
// need: the data / string values of the top-level dictionary.
#pragma once
#include <cstdint>
#include <string>

namespace gl::plist {

// True when `bytes` looks like a binary ("bplist00") or XML ("<plist") property list.
bool isPlist(const std::string& bytes);
// Value of `key` in the top-level dictionary of `bytes` (a data or string
// value; data is returned as raw bytes). False when absent or not a plist.
bool topValue(const std::string& bytes, const std::string& key, std::string& out);
// Integer value of `key` in the top-level dictionary of `bytes`. False when absent or not an integer.
bool topInt(const std::string& bytes, const std::string& key, int64_t& out);

}  // namespace gl::plist
