// Gridline - safe mode (K-473 S5): Gridline starts with third-party plugins off, so a plugin that
// closes Gridline at start cannot keep it from opening. The plugins stay known (no stand-ins, the
// project keeps every plugin's settings byte for byte); they are just not loaded. No plugin scan, no
// project opened by itself, no controller scripts, no MCP or OSC listeners.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gl::host::safemode {

bool on();
void set(bool on);

// Shift held while Gridline starts (SDL key modifiers): safe mode.
bool shiftHeld(uint16_t sdlModState);

// ---- the crash-loop guard ----
// One earlier session, newest first: its report said it crashed or froze, and how long it had run.
struct Session {
  int64_t pid = 0;
  bool died = false;     // a crash or freeze report names it
  int64_t uptime = -1;   // seconds it ran (from its report), -1: not known
};
// The rule: the last two sessions both died within `withinSeconds` of their start. Pure logic.
bool crashLoop(const std::vector<Session>& newestFirst, int64_t withinSeconds = 60);
// The sessions before this one (from <config>/gridline/session-starts.txt and the crash reports).
std::vector<Session> recentSessions(const std::string& configDir);
// Notes this session's start (its process id), keeping the last few.
void noteStart(const std::string& configDir, int64_t pid);

}  // namespace gl::host::safemode
