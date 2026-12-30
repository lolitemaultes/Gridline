#pragma once

#include "SharedAudio.h"
#include "SharedVideo.h"
#include "StereoResampler.h"

#include <cstdint>
#include <vector>

#include "include/cef_audio_handler.h"
#include "include/cef_client.h"
#include "include/cef_display_handler.h"
#include "include/cef_life_span_handler.h"
#include "include/cef_load_handler.h"
#include "include/cef_render_handler.h"
#include "include/cef_request_handler.h"
#include "include/cef_resource_request_handler.h"

namespace gl::web
{
struct HelperContext;

class BrowserClient : public CefClient,
                      public CefLifeSpanHandler,
                      public CefRenderHandler,
                      public CefAudioHandler,
                      public CefLoadHandler,
                      public CefDisplayHandler,
                      public CefRequestHandler,
                      public CefResourceRequestHandler
{
public:
    BrowserClient (HelperContext* context, int tabId);

    int getTabId() const noexcept { return tabId_; }

    // CefClient
    CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
    CefRefPtr<CefRenderHandler> GetRenderHandler() override { return this; }
    CefRefPtr<CefAudioHandler> GetAudioHandler() override { return this; }
    CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
    CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }
    CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }

    // CefLifeSpanHandler
    void OnAfterCreated (CefRefPtr<CefBrowser> browser) override;
    void OnBeforeClose (CefRefPtr<CefBrowser> browser) override;
    bool OnBeforePopup (CefRefPtr<CefBrowser> browser,
                        CefRefPtr<CefFrame> frame,
                        int popup_id,
                        const CefString& target_url,
                        const CefString& target_frame_name,
                        CefLifeSpanHandler::WindowOpenDisposition target_disposition,
                        bool user_gesture,
                        const CefPopupFeatures& popupFeatures,
                        CefWindowInfo& windowInfo,
                        CefRefPtr<CefClient>& client,
                        CefBrowserSettings& settings,
                        CefRefPtr<CefDictionaryValue>& extra_info,
                        bool* no_javascript_access) override;

    // CefRenderHandler
    void GetViewRect (CefRefPtr<CefBrowser> browser, CefRect& rect) override;
    bool GetScreenInfo (CefRefPtr<CefBrowser> browser, CefScreenInfo& screenInfo) override;
    void OnPaint (CefRefPtr<CefBrowser> browser,
                  PaintElementType type,
                  const RectList& dirtyRects,
                  const void* buffer,
                  int width,
                  int height) override;
    void OnPopupShow (CefRefPtr<CefBrowser> browser, bool show) override;
    void OnPopupSize (CefRefPtr<CefBrowser> browser, const CefRect& rect) override;

    // CefAudioHandler
    bool GetAudioParameters (CefRefPtr<CefBrowser> browser, CefAudioParameters& params) override;
    void OnAudioStreamStarted (CefRefPtr<CefBrowser> browser,
                               const CefAudioParameters& params,
                               int channels) override;
    void OnAudioStreamPacket (CefRefPtr<CefBrowser> browser,
                              const float** data,
                              int frames,
                              std::int64_t pts) override;
    void OnAudioStreamStopped (CefRefPtr<CefBrowser> browser) override;
    void OnAudioStreamError (CefRefPtr<CefBrowser> browser, const CefString& message) override;

    // CefLoadHandler
    void OnLoadingStateChange (CefRefPtr<CefBrowser> browser,
                               bool isLoading,
                               bool canGoBack,
                               bool canGoForward) override;
    void OnLoadEnd (CefRefPtr<CefBrowser> browser,
                    CefRefPtr<CefFrame> frame,
                    int httpStatusCode) override;

    // CefRequestHandler / CefResourceRequestHandler
    bool OnBeforeBrowse (CefRefPtr<CefBrowser> browser,
                         CefRefPtr<CefFrame> frame,
                         CefRefPtr<CefRequest> request,
                         bool userGesture,
                         bool isRedirect) override;
    CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler (
        CefRefPtr<CefBrowser> browser,
        CefRefPtr<CefFrame> frame,
        CefRefPtr<CefRequest> request,
        bool isNavigation,
        bool isDownload,
        const CefString& requestInitiator,
        bool& disableDefaultHandling) override;
    ReturnValue OnBeforeResourceLoad (CefRefPtr<CefBrowser> browser,
                                      CefRefPtr<CefFrame> frame,
                                      CefRefPtr<CefRequest> request,
                                      CefRefPtr<CefCallback> callback) override;

    // CefDisplayHandler
    void OnAddressChange (CefRefPtr<CefBrowser> browser,
                          CefRefPtr<CefFrame> frame,
                          const CefString& url) override;
    void OnTitleChange (CefRefPtr<CefBrowser> browser, const CefString& title) override;
    bool OnConsoleMessage (CefRefPtr<CefBrowser> browser,
                           cef_log_severity_t level,
                           const CefString& message,
                           const CefString& source,
                           int line) override;
    bool OnCursorChange (CefRefPtr<CefBrowser> browser,
                         CefCursorHandle cursor,
                         cef_cursor_type_t type,
                         const CefCursorInfo& customCursorInfo) override;

private:
    void compositePopupInto (std::uint8_t* destination, int frameWidth, int frameHeight) noexcept;
    void injectPageFixes (CefRefPtr<CefFrame> frame);

    HelperContext* context_;
    int tabId_;
    bool wasActive_ = false;
    VideoFrameWriter videoWriter_;
    AudioRingProducer audioProducer_;
    StereoResampler resampler_;

    std::vector<float> inputLeft_;
    std::vector<float> inputRight_;
    std::vector<float> outputInterleaved_;

    std::vector<std::uint8_t> popupImage_;
    CefRect popupRect_;
    int popupImageWidth_ = 0;
    int popupImageHeight_ = 0;
    bool popupVisible_ = false;

    double sourceRate_ = 48000.0;
    double targetRate_ = 0.0;
    int streamChannels_ = 2;

    IMPLEMENT_REFCOUNTING(BrowserClient);
    DISALLOW_COPY_AND_ASSIGN(BrowserClient);
};

} // namespace gl::web
