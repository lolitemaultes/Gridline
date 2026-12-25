// Gridline — K-506 (GitHub #46): the sizes a plugin's interface may ask its window for.
#pragma once

namespace gl::host {

// The largest side (logical pixels) an interface may ask for. A size of 0 or below is refused; a
// larger one is taken as this (no window can be 100000 pixels wide; some plugins ask anyway).
constexpr int kMaxEditorSize = 16384;
inline bool editorSizeAllowed(long long w, long long h) { return w > 0 && h > 0; }
inline int editorSizeLimited(long long v) { return static_cast<int>(v > kMaxEditorSize ? kMaxEditorSize : v); }

}  // namespace gl::host
