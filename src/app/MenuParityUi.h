// Gridline — J-27 menu parity sweep: the menu entries added to the main menu
// and the context menus (operations in core/MenuParity, engine/NoteFxBurn).
// Each function draws a block of items inside an open menu.
#pragma once
#include <string>
#include <vector>
#include "../core/Params.h"
#include "../core/Remote.h"
#include "../core/Types.h"

namespace gl {

class App;

namespace menuparity {

// ---- main menu ----
void fileItems(App& a);     // File: save to a new project folder
void exportItems(App& a);   // File › Export: render again with the last settings
void addItems(App& a);      // Add: automation clip for the last tweaked control
void viewItems(App& a);       // View › Windows: project picker (browser)
void viewHintItems(App& a);   // View › Appearance: played chord hint
void optionsItems(App& a);    // Options: MIDI master sync output
// Tools, in the menu's sections (K-77):
void toolsControlItems(App& a);  // last tweaked controls
void toolsNoteItems(App& a);     // composing: last piano roll script, note clipboard as MIDI
void toolsScoreLogItem(App& a);  // recording: score logger
// k078-flkey: puts the notes played in the last `seconds` into the selected pattern and channel (a
// controller's score log button); returns how many.
int dumpScoreLogNow(App& a, double seconds);
void toolsMacroItems(App& a);    // macros: lock tracks, live area, audio clip channels, declicking
void toolsCleanupItems(App& a);  // clean-up: delete unused automation clips

// ---- context menus ----
// The channel menu, in its sections (K-77):
void channelItems(App& a, ObjectId channel);        // create: clone with controller links
void channelStepItems(App& a, ObjectId channel);    // steps: repeat the first bar, bake note effects
// K-438: write what the channel's sequencers play into the current pattern: "Bake note effects"
// (its note processors) and, for an instrument with a sequencer of its own, "Write the sequence to
// the piano roll". Each is one undo step. `useful`: only the items that apply (the plugin window
// menu); else both show, greyed out when they do not apply (the channel menu).
void printItems(App& a, ObjectId channel, bool useful = false);
// K-438: the channel's instrument sends MIDI (an installed plugin with a MIDI output, a built-in
// instrument with a sequencer of its own).
bool sendsMidi(App& a, ObjectId channel, bool* hosted = nullptr);
// Starts / stops recording the channel's MIDI output into a new pattern (App::outTake).
void startMidiOutTake(App& a, ObjectId channel);
void stopMidiOutTake(App& a);
// Every UI frame: takes what was captured; ends the recording when the transport stops.
void midiOutTakeFrame(App& a);
void channelSampleItems(App& a, ObjectId channel);  // instrument: the sample in a new channel
void channelLayerItems(App& a, ObjectId channel);   // properties: a layer's channels
void rackItems(App& a, const std::vector<ObjectId>& selection);  // channel rack menu > Selected channels: swing typed in, declicking
void rackAllItems(App& a);                                        // channel rack menu > All channels: audio clip channels
void pianoEditItems(App& a);                                    // piano roll › Edit
void pianoToolItems(App& a);                                    // piano roll › Tools
void pianoSelectItems(App& a);                                  // piano roll › Select
void pianoViewItems(App& a);                                    // piano roll › View
void knobItems(App& a, ParamId pid);                            // knob menu (tempo presets)

// ---- top bar ----
std::string positionText(App& a, double tick);  // song position in the chosen time format
void timeFormatMenu(App& a);                    // right-click on the song position
void stopMenuItems(App& a);                     // right-click on the stop button
bool returnsToSeek(const App& a);               // GitHub #92: Stop goes back to the set position (this layout's choice)
void stopPressed(App& a);                       // the stop button (remember seek time; J-109: twice = panic)
void stopButtonPressed(App& a);                 // the button itself: pressed while stopped, also back to the beginning
void tracksStop(App& a);                        // R02-11: the Tracks layout: stop in place; stopped: to the start (or the cycle's)
void panicPressed(App& a);                      // J-109: stop and silence everything now
// J-112: the Play the user presses while the transport is stopped (Space, the
// Play button, the Play / Pause remote / MIDI / MMC action). Plugin playback
// sounding (AudioEngine::pluginPlayback) is stopped instead and the transport
// stays stopped (returns false); otherwise the pattern / song starts (true).
bool playPressed(App& a);
// J-112: what Play does now, for the Play button's tooltip ("" = it plays).
std::string playButtonHint(App& a);
void transportTick(App& a);                     // per frame: playback start position

// ---- MIDI input ----
void logMidi(App& a, const MidiMessage& m);  // score logger

}  // namespace menuparity
}  // namespace gl
