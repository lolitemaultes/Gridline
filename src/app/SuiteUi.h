// Gridline - Gridline Suite and Suite Mini plugins for other music programs, in the app
// (core/SuiteInstall.h; J-131, K-484). Gridline carries no plugin files: it downloads the plugins a
// person ticks, one by one, from the release of its version. Once, after the window is up, it asks
// whether to install some ("Choose plugins..." opens the picker); setting "suite.install" holds the
// answer ("" not asked, "yes" installed some, "no" never). Installed plugins from another version are
// brought to this one at start-up, whatever the answer. Settings > Files > Plugins for other programs
// shows the state and opens the picker (Instruments and Effects by category, the formats, a running
// count and size), updates or removes them.
#pragma once

namespace gl {
class App;
}

namespace gl::suiteui {

// After the main window is up (the app only). `automated`: screenshots,
// profiling, scripted input, --hidden: never asks, never downloads.
void start(App& a, bool automated);
// Per frame (drawDialogs): the first-launch question, the picker, finished downloads.
void draw(App& a);
// Settings > Files.
void settingsSection(App& a);
// Layout checks, no network (--show suite-offer / suite-picker / suite-aside): the question (0), the picker
// with a few plugins ticked and made-up sizes (1), Settings after an install that set files aside (2).
void devShow(App& a, int what);

}  // namespace gl::suiteui
