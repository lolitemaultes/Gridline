// Gridline — K-484: the assets a single-plugin file carries inside it (Plasma.clap is one file: no
// assets folder beside it). The build embeds them (cmake/EmbedPluginAssets.cmake): the interface
// fonts, the translations and, for Loupe, its audio scripts. The first instance in a process
// unpacks them into a folder of the user's cache named after the build's assets (unpacked once,
// shared by every single of the same build), which is then the plugin's assets folder.
#pragma once
#include <cstddef>
#include <string>

namespace gl::plugin {

struct EmbeddedAsset {
  const char* path;            // relative to the assets folder ("fonts/Inter-Regular.ttf")
  const unsigned char* data;   // gzip stream (packed) or the file's bytes
  unsigned dataSize;
  unsigned size;               // the file's size
  int packed;
};

// Generated (cmake/EmbedPluginAssets.cmake).
const EmbeddedAsset* embeddedAssets(size_t& count);
const char* embeddedAssetsTag();  // changes with any embedded file

// The file's bytes ("" when the data is damaged).
std::string unpackAsset(const EmbeddedAsset& a);
// The assets folder made from the embedded assets ("" when it cannot be written). Main thread.
std::string embeddedAssetsDir();

}  // namespace gl::plugin
