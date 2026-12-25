// Gridline — K-479: Capture what I just played, in the app. Every way in (the Studio bar's button and its options,
// the key, the Record menu, the Record window, the palette, controller actions, the Launchpad's Capture button, the
// FLkey's score-log button, assistants through mcpCall, the dev command) runs run() or the same steps.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../core/Json.h"
#include "../core/PlayedCapture.h"

namespace gl {
class App;
}

namespace gl::capture {

// Captures (one undo step) and says so in a toast. Large logs (over 50,000 events, R16) are worked out on a worker
// first (a progress toast); the Document edit is always made here, on the interface thread. Returns the notes
// written (0: nothing, already captured, or still working).
int run(App& a, const played::CaptureOptions& opt = {});
// Per frame: a worker's result; the capture mark across a project that is opened (its history cleared).
void frame(App& a);
// Once a frame, in the application and in Gridline as a plugin: the played log follows its settings ("Listen to what I play", ...).
void followSettings(App& a);
// The newest seq a capture took, as the history stands (undo brings the dot back).
uint32_t capturedUpTo(const App& a);
// Something played since the last capture (the button's dot).
bool hasNew(App& a);
// Notes kept that a phrase capture could still take (not taken by a capture or a recording).
int keptNotes(App& a);
// The last result (dev and tests).
const played::CaptureResult& last();
// K-479 P5: the button's tooltip: "Capture what you just played (12 notes, about 92 BPM) · Ctrl+Alt+R".
// Without `detail` (nobody looks at it) the part in brackets is left out and nothing is worked out (K-573).
std::string buttonHint(App& a, bool detail);
// K-479 P5: the button's options (inside a popup the caller opened): what to take, the loop passes, the inputs, the
// punch range, quantising, the tempo it was played at ("Use N BPM", "Starts on"), listening, how long to keep, and
// "Forget what I played". Rows that do not apply are left out.
void popover(App& a);
// Dev: "capture [phrase|bars <n>|all] [merged|takes] [quantize] [punch] [noguess] [starts <beat>]" captures (and
// prints the guess); "capture usetempo" is "Use N BPM" for the last guess; "capture state" prints
// "capture frame <f>: upto <seq|none> newest <seq|none> new <0|1> kept <n> working <0|1>".
bool devCommand(App& a, const std::vector<std::string>& args, int frame);
// K-479 P6b: the MCP tools' way in (AppBridge::capture): "capture", "state", "use_tempo", "forget" (McpCapture.cpp says
// what each takes). Reading never returns the notes or events, only counts, times, the tempo, channels and inputs.
// A null Json and `err` when refused.
Json mcpCall(App& a, const std::string& action, const Json& args, std::string& err);

}  // namespace gl::capture
