// Gridline — K-259 (GitHub #58): interactive Sample-to-MIDI preview dialog
// linked to the Piano Roll. Accessible from Sampler / Audio Clip windows and
// playlist Audio Clip right-click menus ("Audio tools > Convert to MIDI...").
#pragma once
#include <string>
#include <vector>
#include "../core/Types.h"

namespace gl {
class App;

namespace s2mui {

// Opens the interactive Sample-to-MIDI dialog for a playlist audio clip.
void openForClip(App& a, ObjectId clipId);

// Opens the interactive Sample-to-MIDI dialog for a sampler channel (no clip needed).
void openForChannel(App& a, ObjectId channelId);

// Draws the dialog (call once per frame from drawDialogs).
void draw(App& a);

// Stops and joins any background analysis job before application teardown.
void shutdown();

// Development / automated test driver ("s2m <subcommand> ...").
bool devCommand(App& a, const std::vector<std::string>& args, int frame);

}  // namespace s2mui
}  // namespace gl
