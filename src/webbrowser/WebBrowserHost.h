// Gridline: the Web Browser panel's host side. Owns the CEF helper process and
// this process's end of the IPC: the shared-memory audio ring, the shared
// video frame buffer and the control socket. Ported from BrowserVST3
// (Source/Plugin/BrowserHost) with JUCE types replaced by Gridline's
// (std::string, std::filesystem, gl::platform::Process).
//
// Message-thread methods: start, stop, navigation, input, frame access. The
// IPC reader runs on its own thread; the audio callback never touches this
// class (it only reads the shared audio ring through the WebAudioSource the
// panel registers).
#pragma once

#include "common/Ipc.h"
#include "common/Protocol.h"
#include "common/SharedAudio.h"
#include "common/SharedVideo.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace gl::platform {
class Process;
}

namespace gl::web {

class WebBrowserHost {
 public:
  struct Tab {
    int id = 0;
    std::string title;
    std::string url;
    bool loading = false;
    bool canGoBack = false;
    bool canGoForward = false;
  };

  // `audioBuffer` is the shared audio ring created by the WebAudioSource; it
  // must outlive the host.
  explicit WebBrowserHost(SharedAudioBuffer* audioBuffer);
  ~WebBrowserHost();
  WebBrowserHost(const WebBrowserHost&) = delete;
  WebBrowserHost& operator=(const WebBrowserHost&) = delete;

  void start(int widthDip, int heightDip, double scale, const std::string& initialUrl);
  void stop();
  bool isRunning() const noexcept { return running_.load(std::memory_order_acquire); }
  bool isConnected() const noexcept { return connected_.load(std::memory_order_acquire); }

  void setViewSize(int widthDip, int heightDip, double scale);

  void navigate(const std::string& url);
  void goBack();
  void goForward();
  void reload();
  void setFocus(bool focused);

  void newTab();
  void closeTab(int id);
  void selectTab(int id);

  std::vector<Tab> getTabs() const;
  int getActiveTabId() const;
  std::uint32_t getTabGeneration() const noexcept {
    return tabGeneration_.load(std::memory_order_acquire);
  }

  void zoomIn();
  void zoomOut();
  void resetZoom();
  double getZoomLevel() const noexcept { return zoomLevel_; }

  // `modifiers`: CEF event flags (bit 1 shift, 2 control, 3 alt, 4..6 mouse
  // buttons, 7 command).
  void mouseMove(float x, float y, std::uint32_t modifiers);
  void mouseDown(float x, float y, std::uint32_t modifiers, int button, int clickCount);
  void mouseUp(float x, float y, std::uint32_t modifiers, int button, int clickCount);
  void mouseWheel(float x, float y, std::uint32_t modifiers, float deltaX, float deltaY,
                 bool isSmooth);
  void mouseLeave();

  void keyEvent(proto::KeyEventType type, int windowsKeyCode, int nativeKeyCode,
                std::uint32_t modifiers, char16_t unmodifiedChar, char16_t character);
  void editCommand(proto::EditCommand command);

  // The newest OSR frame, locked for reading (BGRA, width * height * 4 bytes).
  // Returns nullptr when nothing new is available; pair with endFrame().
  const std::uint8_t* beginFrame(int& width, int& height, std::uint32_t& sequence);
  void endFrame();

  std::string getUrl() const;
  std::string getMediaUrl() const;
  bool isMediaUrlAuthoritative() const;
  std::string getTitle() const;
  std::string getStatusMessage() const;
  bool isLoading() const noexcept { return isLoading_.load(std::memory_order_relaxed); }
  bool canGoBack() const noexcept { return canGoBack_.load(std::memory_order_relaxed); }
  bool canGoForward() const noexcept { return canGoForward_.load(std::memory_order_relaxed); }
  int getCursorType() const noexcept { return cursorType_.load(std::memory_order_relaxed); }
  bool hasReceivedFrame() const noexcept { return lastFrameSequence_ != 0; }

 private:
  void run();
  void handleMessage(std::uint16_t type, const std::vector<std::uint8_t>& payload);
  void send(proto::Type type, const void* payload, std::size_t size);
  void setStatus(const std::string& status);

  struct ViewState {
    int width = 1100;
    int height = 700;
    double scale = 2.0;
  };

  SharedAudioBuffer* audio_;
  std::unique_ptr<SharedVideoBuffer> video_;
  std::unique_ptr<VideoFrameReader> frameReader_;
  IpcChannel ipc_;
  std::unique_ptr<gl::platform::Process> childProcess_;
  std::thread ipcThread_;

  std::atomic<bool> running_{false};
  std::atomic<bool> connected_{false};
  std::atomic<bool> stopRequested_{false};

  mutable std::mutex stateMutex_;
  std::string url_;
  std::string mediaUrl_;
  bool mediaUrlAuthoritative_ = false;
  std::string title_;
  std::string statusMessage_{"Browser not started"};

  mutable std::mutex viewMutex_;
  ViewState view_;

  std::atomic<bool> isLoading_{false};
  std::atomic<bool> canGoBack_{false};
  std::atomic<bool> canGoForward_{false};
  std::atomic<int> cursorType_{0};

  std::vector<Tab> tabs_;
  int activeTabId_ = 0;
  std::atomic<std::uint32_t> tabGeneration_{0};

  std::uint32_t lastFrameSequence_ = 0;

  double zoomLevel_ = 0.0;
  float wheelRemainderX_ = 0.0f;
  float wheelRemainderY_ = 0.0f;

  std::string socketPath_;
  std::string cachePath_;
};

}  // namespace gl::web
