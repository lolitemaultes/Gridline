#pragma once

#include "AdBlocker.h"
#include "HelperOptions.h"
#include "Ipc.h"
#include "Protocol.h"
#include "SharedAudio.h"
#include "SharedVideo.h"

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "include/cef_browser.h"

namespace gl::web
{
class ControlServer;
class BrowserClient;

struct HelperContext
{
    struct Tab
    {
        int id = 0;
        CefRefPtr<CefBrowser> browser;
        bool loading = false;
        bool canGoBack = false;
        bool canGoForward = false;
        std::string title;
        std::string url;
    };

    explicit HelperContext (HelperOptions helperOptions);
    ~HelperContext();

    bool initialize();
    void startControl();
    void cleanup();

    void send (proto::Type type, const void* payload, std::size_t size);
    void sendUrl (const std::string& url);
    void sendTitle (const std::string& title);
    void sendLoadingState (bool isLoading, bool canGoBack, bool canGoForward);
    void sendCursor (int cursorType);

    // ------------------------------------------------------------------
    // Tabs (UI thread unless noted)
    // ------------------------------------------------------------------
    int createTab (const std::string& url);
    void selectTab (int id);
    void closeTab (int id);
    void tabCreated (int id, CefRefPtr<CefBrowser> browser);
    void tabClosed (int id);
    void tabUrlChanged (int id, const std::string& url);
    void tabTitleChanged (int id, const std::string& title);
    void tabLoadingChanged (int id, bool loading, bool canGoBack, bool canGoForward);
    void sendTabList();
    void sendTabState (int id);

    Tab* findTab (int id);
    Tab* activeTab();
    CefRefPtr<CefBrowser> activeBrowser();

    bool isTabActive (int id) const noexcept
    {
        return activeTabId_.load (std::memory_order_acquire) == id;
    }
    int getActiveTabId() const noexcept
    {
        return activeTabId_.load (std::memory_order_acquire);
    }

    /** Only one tab's audio stream may write the shared ring at a time. */
    bool tryClaimAudio (int tabId) noexcept
    {
        int expected = 0;
        return audioOwner_.compare_exchange_strong (expected, tabId,
                                                    std::memory_order_acq_rel);
    }
    void releaseAudio() noexcept
    {
        audioOwner_.store (0, std::memory_order_release);
    }

    /** Looks for an embedded YouTube player in the active frame tree and
        reports it to the plugin as the preferred download URL. UI thread. */
    void updateMediaUrl();
    std::string findMediaUrl();
    void scheduleMediaUrlUpdate();
    void setHuntedMediaUrl (const std::string& url);
    void resetMediaUrl();

    void createBrowser();
    void requestShutdown();
    void handleControlMessage (std::uint16_t type, std::vector<std::uint8_t> payload);

    HelperOptions options;

    AdBlocker adBlocker;

    SharedAudioBuffer audio;
    SharedVideoBuffer video;
    IpcChannel ipc;
    std::unique_ptr<ControlServer> control;

    bool shuttingDown = false;

    int viewWidth = 0;  // DIP
    int viewHeight = 0; // DIP
    double scale = 2.0;

private:
    void applyViewSize();
    void publishMediaUrl();
    void flushAudio();

    std::vector<std::unique_ptr<Tab>> tabs_;
    std::atomic<int> activeTabId_ { 0 };
    std::atomic<int> audioOwner_ { 0 };
    int nextTabId_ = 1;

    std::string frameMediaUrl_;
    std::string huntedMediaUrl_;
    std::string lastMediaUrl_;
};

} // namespace gl::web
