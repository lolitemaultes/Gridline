// Gridline: the Web Browser layout part: a real Chromium page (drawn by the CEF
// helper process) inside Gridline, with its audio monitored through the output,
// and the sample tools under it (live BPM / key, download, record, the sample
// list). The page is drawn here as an OpenGL texture; clicks and keys are
// forwarded over the control socket (common/Protocol.h).
#pragma once

#include <memory>

namespace gl {
class App;
}

namespace gl::webbrowserui {

// The panel's state and processes: made on first use, kept for the run.
class Panel {
 public:
  explicit Panel(App& a);
  ~Panel();
  Panel(const Panel&) = delete;
  Panel& operator=(const Panel&) = delete;

  // The part's body, each frame it is open (inside its window).
  void draw();
  // Each frame, open or not: stops the browser when the panel closed, polls jobs.
  void pump();
  // Stops the browser (its helper process), the analysis thread and any recording.
  void close();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// The part entry, called from LayoutParts.cpp.
void draw(App& a);
// Called once a frame from the app loop.
void pump(App& a);

}  // namespace gl::webbrowserui
