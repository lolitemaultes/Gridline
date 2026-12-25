// Gridline - K-524: record with no track ready asks to set one up.
//
// One check per frame, at the moment recording would start (the record button on and the transport
// rolling, in either order), so every way of starting behaves alike: the buttons, the keys, the
// menus, Clips' Arrangement record, the Tracker, Pads, MIDI controllers. The decision itself is
// recsetup::decide (core/RecordSetup.h). When it asks:
//   Record, then Play: the transport stops at once, back where Play started it, before anything
//     records; the answer continues as Play would (count-in and pre-roll included).
//   Play, then Record: playback goes on; recording waits (the record button blinks) until the answer.
// Never for MCP, scripts, OSC, a collaborator, Clips' Session record, a Pads loop layer or a quick
// punch already rolling. "Don't ask again" turns record.askArm off (Settings > Audio, and the Record
// window's Inputs page turn it back on). With no audio input at all: one calm notice instead.
#pragma once
#include <string>
#include <vector>

namespace gl {
class App;
}

namespace gl::recsetupui {

// MCP, scripts, OSC, a collaborator's transport: the start these make next never asks.
void markQuiet(App& a);
// Per frame, from App::processAudioRecording before anything starts recording.
void frame(App& a);
// The question (a small modal), per frame (Dialogs.cpp).
void draw(App& a);
// The question is open.
bool asking();
// Recording waits for the answer while the transport plays: the record buttons blink (true: lit now).
bool waitingBlink(const App& a);
// The record.askArm switch: Settings > Audio > Input & recording, and the Record window's Inputs page.
void settingsRow(App& a);
// --dev-input: off until a script says "recsetup enable", so the scripted runs written before it keep
// their behaviour (they press Record and Play with nothing armed).
void devHarness(bool on);
// "recsetup ..." dev-input commands (state, enable, noinput, pick, dontask). True when handled.
bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args, int frame);

}  // namespace gl::recsetupui
