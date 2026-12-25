// Gridline - K-471 (0.8.0): the speed reports of a run, development flags for the benchmark scripts
// (tools/perf):
//
//   --startup-report <file.json>  each start-up step stamped (time since the process started, process
//                                 processor time, memory), then the first interactive frame; the file is
//                                 written once that frame is on screen.
//   --mem-report <file.json>      memory snapshots: at the first frame, at every dev-input "mem <label>"
//                                 and when the run ends (resident memory, heap in use, decoded samples,
//                                 undo history); the file is rewritten at each snapshot.
// Both also stamp every project open (the loader's time and the frame that swaps the project in).
//
// Off (neither flag), every call here is one branch on a plain bool: nothing is measured or written.
#pragma once
#include <string>

namespace gl {
class App;
}

namespace gl::perfreport {

// main(), first thing: reads the two flags from the command line.
void configure(int argc, char** argv);
bool on();
// A start-up step begins (the splash's own steps and a few more); the name is kept as given.
void mark(const char* step);
// A number worth knowing about the start (e.g. the bytes of a fallback font read).
void note(const char* name, double value);
// The main loop finished a frame: the first one ends the start-up report.
void frameDone(const App& a);
// A memory snapshot (dev-input "mem <label>", the end of the run).
void memory(const App& a, const std::string& label);
// The project load finished: `loaderMs` from the open request to the loaded result, `swapMs` the
// frame that installs it (App::completeProjectLoad).
void projectOpened(const std::string& name, double loaderMs, double swapMs);
// Seconds since the process started (the system's own start time where it says, else since configure).
double sinceProcessStart();

}  // namespace gl::perfreport
