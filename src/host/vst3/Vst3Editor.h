// Gridline — VST3 hosting: host side of plugin editors (IPlugFrame) and the
// Linux run loop plugins use for their UI timers and X11 connections.
// Windowing itself (SDL child windows, native handles) lives in the app.
#pragma once
#include <functional>
#include <vector>
#include "Vst3Common.h"

namespace gl::vst3 {

// Process-wide run loop (Linux IRunLoop): file descriptors and timers that
// plugin editors register; the UI thread calls pump() every frame.
class RunLoop final : public HostObject<sb::Linux::IRunLoop> {
 public:
  sb::tresult PLUGIN_API registerEventHandler(sb::Linux::IEventHandler* handler, sb::Linux::FileDescriptor fd) override;
  sb::tresult PLUGIN_API unregisterEventHandler(sb::Linux::IEventHandler* handler) override;
  sb::tresult PLUGIN_API registerTimer(sb::Linux::ITimerHandler* handler, sb::Linux::TimerInterval milliseconds) override;
  sb::tresult PLUGIN_API unregisterTimer(sb::Linux::ITimerHandler* handler) override;
  // Dispatches ready descriptors and due timers (never blocks).
  void pump();
  // K-546: a timer registered through one editor's frame (FrameRunLoop) carries that frame as its owner; while an
  // owner is hidden (its window minimised) its timers run at most kHiddenInterval apart. Descriptors keep their pace.
  sb::tresult registerTimerFor(const void* owner, sb::Linux::ITimerHandler* handler, sb::Linux::TimerInterval milliseconds);
  void setOwnerHidden(const void* owner, bool hidden);
  static constexpr double kHiddenInterval = 0.25;

 private:
  struct Fd {
    sb::Linux::IEventHandler* handler;
    int fd;
  };
  struct Timer {
    sb::Linux::ITimerHandler* handler;
    double interval, due;  // seconds
    const void* owner = nullptr;  // K-546: the frame it came through (nullptr: none)
  };
  std::vector<Fd> fds_;
  std::vector<Timer> timers_;
  std::vector<const void*> hidden_;  // K-546: owners whose windows are minimised
};
RunLoop* runLoop();

// K-546: the run loop one editor's frame gives its plugin: the process-wide loop, with the plugin's timers tagged as
// this frame's (so a minimised editor's timers can slow while the others keep their pace).
class FrameRunLoop final : public HostObject<sb::Linux::IRunLoop> {
 public:
  explicit FrameRunLoop(const void* owner) : owner_(owner) {}
  sb::tresult PLUGIN_API registerEventHandler(sb::Linux::IEventHandler* handler, sb::Linux::FileDescriptor fd) override;
  sb::tresult PLUGIN_API unregisterEventHandler(sb::Linux::IEventHandler* handler) override;
  sb::tresult PLUGIN_API registerTimer(sb::Linux::ITimerHandler* handler, sb::Linux::TimerInterval milliseconds) override;
  sb::tresult PLUGIN_API unregisterTimer(sb::Linux::ITimerHandler* handler) override;

 private:
  const void* owner_;
};

// The frame an editor view lives in. `onResize` applies a size the plugin asks
// for (resize the native window, then call view->onSize).
class PlugFrame final : public HostObject<sb::IPlugFrame> {
 public:
  ~PlugFrame() override;
  std::function<bool(sb::IPlugView*, sb::ViewRect*)> onResize;
  sb::tresult PLUGIN_API resizeView(sb::IPlugView* view, sb::ViewRect* newSize) override;
  // K-546: its window minimised (true) or back (false): the timers its plugin registered through it slow down
  void setHidden(bool hidden);

 protected:
  sb::tresult queryExtra(const sb::TUID iid, void** obj) override;
};

// Platform type string for IPlugView::attached ("NSView", "X11EmbedWindowID").
const char* platformViewType();

}  // namespace gl::vst3
