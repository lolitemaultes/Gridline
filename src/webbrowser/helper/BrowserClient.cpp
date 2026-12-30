#include "BrowserClient.h"

#include "AdBlocker.h"
#include "HelperContext.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace gl::web
{
namespace
{
    constexpr int kInputChunkFrames = 2048;
    constexpr int kOutputScratchFrames = 65536;

    std::uint32_t loadTargetRate (SharedAudio& ring) noexcept
    {
        auto rate = atomicLoadAcquire (ring.header.targetSampleRate);
        return rate > 0 ? rate : 48000u;
    }

    const char* pageFixesScript()
    {
        return R"JS(
(function () {
  if (window.__gridlineFixesInstalled) return;
  window.__gridlineFixesInstalled = true;

  var style = document.createElement('style');
  style.textContent =
      'ins.adsbygoogle{display:none!important}' +
      '#player-ads,.ytp-ad-overlay-container,.ytp-ad-image-overlay,' +
      'ytd-ad-slot-renderer,ytd-in-feed-ad-layout-renderer,#masthead-ad,' +
      'ytd-banner-promo-renderer,.ytp-ad-progress-list{display:none!important}';
  (document.head || document.documentElement).appendChild(style);

  var consentPattern = new RegExp(
      '^(reject all( cookies)?|reject cookies|decline all( cookies)?|' +
      'decline optional cookies|deny all|no,? thanks|only necessary( cookies)?|' +
      'necessary cookies only|use necessary cookies only|accept only necessary|' +
      'continue without accepting|do not sell or share my personal information|opt out)$', 'i');

  function tryRejectConsent() {
    var elements = document.querySelectorAll(
        'button, a, [role="button"], input[type="button"], input[type="submit"]');
    for (var i = 0; i < elements.length; ++i) {
      var el = elements[i];
      if (el.getClientRects().length === 0) continue;
      var label = (el.innerText || el.value || el.getAttribute('aria-label') || '')
                      .trim().replace(/\s+/g, ' ');
      if (label && label.length <= 80 && consentPattern.test(label)) {
        el.click();
        return true;
      }
    }
    return false;
  }
  setInterval(tryRejectConsent, 750);

  function fixYouTube() {
    var player = document.querySelector('.html5-video-player');
    if (!player) return;
    var video = player.querySelector('video');
    var showing = player.classList.contains('ad-showing');
    if (showing) {
      if (!window.__gridlineAdState)
        window.__gridlineAdState = { wasMuted: video ? video.muted : false,
                                 wasRate: video ? video.playbackRate : 1 };
      if (video) {
        if (!video.muted) video.muted = true;
        if (video.playbackRate < 8) video.playbackRate = 16;
      }
      var buttons = player.querySelectorAll(
          '.ytp-ad-skip-button, .ytp-skip-ad-button, .ytp-ad-skip-button-modern, ' +
          '.ytp-ad-skip-button-container button, button.ytp-ad-skip-button, ' +
          '.ytp-ad-overlay-close-button');
      for (var i = 0; i < buttons.length; ++i) {
        try { buttons[i].click(); } catch (e) {}
      }
      if (video && isFinite(video.duration) && video.duration > 1 &&
          video.currentTime < video.duration - 1) {
        video.currentTime = video.duration - 0.25;
      }
    } else if (window.__gridlineAdState) {
      if (video) {
        video.muted = window.__gridlineAdState.wasMuted;
        video.playbackRate = window.__gridlineAdState.wasRate;
      }
      window.__gridlineAdState = null;
    }
  }
  setInterval(fixYouTube, 250);

  // The page's player can change videos without changing the iframe URL, so
  // hunt the DOM for the current YouTube id and report it to the helper.
  var lastReportedLink = '';
  var lastReportTime = 0;
  if (location.hostname === 'samplette.io' || location.hostname.endsWith('.samplette.io')) {
    setInterval(function () {
      try {
        var html = document.documentElement.innerHTML;
        var re = /(?:youtube(?:-nocookie)?\.com\/(?:embed|watch[^"']*?v=)|youtu\.be\/)([\w-]{11})/g;
        var seen = {}; var match; var first = '';
        while ((match = re.exec(html))) {
          if (!seen[match[1]]) { seen[match[1]] = 1; if (!first) first = match[1]; }
        }
        var now = Date.now();
        if (first && (first !== lastReportedLink || now - lastReportTime > 3000)) {
          lastReportedLink = first;
          lastReportTime = now;
          console.log('GRIDLINELINK https://www.youtube.com/watch?v=' + first);
        }
      } catch (e) {}
    }, 1500);
  }

})();
)JS";
    }
} // namespace

BrowserClient::BrowserClient (HelperContext* context, int tabId)
    : context_ (context),
      tabId_ (tabId),
      videoWriter_ (*context->video.get()),
      audioProducer_ (*context->audio.get()),
      inputLeft_ (kInputChunkFrames, 0.0f),
      inputRight_ (kInputChunkFrames, 0.0f),
      outputInterleaved_ ((std::size_t) kOutputScratchFrames * 2, 0.0f)
{
}

// ---------------------------------------------------------------------------
// Life span
// ---------------------------------------------------------------------------

void BrowserClient::OnAfterCreated (CefRefPtr<CefBrowser> browser)
{
    context_->tabCreated (tabId_, browser);
}

void BrowserClient::OnBeforeClose (CefRefPtr<CefBrowser> browser)
{
    (void) browser;
    context_->tabClosed (tabId_);
}

bool BrowserClient::OnBeforePopup (CefRefPtr<CefBrowser> browser,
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
                                   bool* no_javascript_access)
{
    (void) frame;
    (void) popup_id;
    (void) target_frame_name;
    (void) target_disposition;
    (void) user_gesture;
    (void) popupFeatures;
    (void) windowInfo;
    (void) client;
    (void) settings;
    (void) extra_info;
    (void) no_javascript_access;

    // Keep everything in the single OSR view instead of opening a popup window.
    const std::string url = target_url.ToString();
    if (! url.empty() && browser && browser->GetMainFrame()
        && ! context_->adBlocker.isBlockedUrl (url))
        browser->GetMainFrame()->LoadURL (url);

    return true;
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

void BrowserClient::GetViewRect (CefRefPtr<CefBrowser> browser, CefRect& rect)
{
    (void) browser;
    rect = CefRect (0, 0, context_->viewWidth, context_->viewHeight);
}

bool BrowserClient::GetScreenInfo (CefRefPtr<CefBrowser> browser, CefScreenInfo& screenInfo)
{
    (void) browser;
    const CefRect view (0, 0, context_->viewWidth, context_->viewHeight);
    screenInfo.Set ((float) context_->scale, 32, 8, false, view, view);
    return true;
}

void BrowserClient::OnPopupShow (CefRefPtr<CefBrowser> browser, bool show)
{
    popupVisible_ = show;
    if (! show)
        popupImage_.clear();

    if (browser && browser->GetHost() && context_->isTabActive (tabId_))
        browser->GetHost()->Invalidate (PET_VIEW);
}

void BrowserClient::OnPopupSize (CefRefPtr<CefBrowser> browser, const CefRect& rect)
{
    popupRect_ = rect;
    if (browser && browser->GetHost() && context_->isTabActive (tabId_))
        browser->GetHost()->Invalidate (PET_VIEW);
}

void BrowserClient::OnPaint (CefRefPtr<CefBrowser> browser,
                             PaintElementType type,
                             const RectList& dirtyRects,
                             const void* buffer,
                             int width,
                             int height)
{
    (void) dirtyRects;

    if (! context_->isTabActive (tabId_))
        return;

    if (buffer == nullptr || width <= 0 || height <= 0)
        return;

    if (type == PET_POPUP)
    {
        // Popups are delivered as a separate image; keep a copy and ask for a
        // view repaint so the frame we publish contains the composited result.
        popupImage_.resize ((std::size_t) width * (std::size_t) height * 4);
        std::memcpy (popupImage_.data(), buffer, popupImage_.size());
        popupImageWidth_ = width;
        popupImageHeight_ = height;
        if (popupVisible_ && browser && browser->GetHost())
            browser->GetHost()->Invalidate (PET_VIEW);
        return;
    }

    if (type != PET_VIEW)
        return;

    if ((std::uint32_t) width > kMaxVideoWidth || (std::uint32_t) height > kMaxVideoHeight)
        return;

    std::uint8_t* destination = videoWriter_.beginFrame();
    if (destination == nullptr)
        return;

    const auto* source = static_cast<const std::uint8_t*> (buffer);
    const std::size_t rowBytes = (std::size_t) width * 4;
    for (int y = 0; y < height; ++y)
        std::memcpy (destination + (std::size_t) y * rowBytes,
                     source + (std::size_t) y * rowBytes,
                     rowBytes);

    if (popupVisible_)
        compositePopupInto (destination, width, height);

    videoWriter_.publish (width, height);
}

void BrowserClient::compositePopupInto (std::uint8_t* destination, int frameWidth, int frameHeight) noexcept
{
    if (popupImage_.empty() || popupRect_.IsEmpty())
        return;

    const int imageWidth = popupImageWidth_;
    const int imageHeight = popupImageHeight_;
    if (imageWidth <= 0 || imageHeight <= 0)
        return;
    if ((std::size_t) imageWidth * (std::size_t) imageHeight * 4 != popupImage_.size())
        return;

    const int originX = (int) std::lround (popupRect_.x * context_->scale);
    const int originY = (int) std::lround (popupRect_.y * context_->scale);

    for (int y = 0; y < imageHeight; ++y)
    {
        const int destY = originY + y;
        if (destY < 0 || destY >= frameHeight)
            continue;

        for (int x = 0; x < imageWidth; ++x)
        {
            const int destX = originX + x;
            if (destX < 0 || destX >= frameWidth)
                continue;

            const std::uint8_t* src = popupImage_.data() + ((std::size_t) y * imageWidth + x) * 4;
            std::uint8_t* dst = destination + ((std::size_t) destY * frameWidth + destX) * 4;

            const std::uint32_t alpha = src[3];
            if (alpha == 255)
            {
                std::memcpy (dst, src, 4);
            }
            else if (alpha != 0)
            {
                // Premultiplied BGRA source-over.
                const std::uint32_t inverse = 255u - alpha;
                for (int c = 0; c < 3; ++c)
                    dst[c] = (std::uint8_t) std::min (255u, (std::uint32_t) src[c]
                                                              + (std::uint32_t) dst[c] * inverse / 255u);
                dst[3] = (std::uint8_t) std::min (255u, alpha + (std::uint32_t) dst[3] * inverse / 255u);
            }
        }
    }
}

bool BrowserClient::OnCursorChange (CefRefPtr<CefBrowser> browser,
                                    CefCursorHandle cursor,
                                    cef_cursor_type_t type,
                                    const CefCursorInfo& customCursorInfo)
{
    (void) browser;
    (void) cursor;
    (void) customCursorInfo;

    if (context_->isTabActive (tabId_))
        context_->sendCursor ((int) type);

    return true;
}

// ---------------------------------------------------------------------------
// Audio
// ---------------------------------------------------------------------------

bool BrowserClient::GetAudioParameters (CefRefPtr<CefBrowser> browser, CefAudioParameters& params)
{
    (void) browser;
    params.sample_rate = 48000;
    params.channel_layout = CEF_CHANNEL_LAYOUT_STEREO;
    // Leave frames_per_buffer at CEF's default; zero is rejected.
    return true;
}

void BrowserClient::OnAudioStreamStarted (CefRefPtr<CefBrowser> browser,
                                          const CefAudioParameters& params,
                                          int channels)
{
    (void) browser;
    sourceRate_ = params.sample_rate > 0 ? (double) params.sample_rate : 48000.0;
    streamChannels_ = std::max (1, channels);
    wasActive_ = false;
}

void BrowserClient::OnAudioStreamPacket (CefRefPtr<CefBrowser> browser,
                                         const float** data,
                                         int frames,
                                         std::int64_t pts)
{
    (void) browser;
    (void) pts;

    if (data == nullptr || frames <= 0)
        return;

    if (! context_->isTabActive (tabId_))
    {
        wasActive_ = false;
        return;
    }

    // Another tab's stream may still be finishing a write.
    if (! context_->tryClaimAudio (tabId_))
        return;

    if (! wasActive_)
    {
        wasActive_ = true;
        targetRate_ = (double) loadTargetRate (*context_->audio.get());
        resampler_.reset (sourceRate_, targetRate_);
        audioProducer_.streamStarted (sourceRate_, streamChannels_);
    }

    const std::uint32_t target = loadTargetRate (*context_->audio.get());
    if ((double) target != targetRate_)
    {
        targetRate_ = (double) target;
        resampler_.setRates (sourceRate_, targetRate_);
    }

    int remaining = frames;
    int offset = 0;
    const int channels = streamChannels_;

    while (remaining > 0)
    {
        const int chunk = std::min (remaining, kInputChunkFrames);

        for (int i = 0; i < chunk; ++i)
        {
            const int index = offset + i;
            float left = data[0] != nullptr ? data[0][index] : 0.0f;
            float right = channels >= 2 && data[1] != nullptr ? data[1][index] : left;

            if (channels > 2 && data[2] != nullptr)
            {
                const float centre = data[2][index] * 0.5f;
                left += centre;
                right += centre;
            }

            inputLeft_[(std::size_t) i] = left;
            inputRight_[(std::size_t) i] = right;
        }

        int outputFrames = 0;
        resampler_.process (inputLeft_.data(), inputRight_.data(), chunk,
                            [this, &outputFrames] (float l, float r)
                            {
                                if (outputFrames < kOutputScratchFrames)
                                {
                                    outputInterleaved_[(std::size_t) outputFrames * 2] = l;
                                    outputInterleaved_[(std::size_t) outputFrames * 2 + 1] = r;
                                    ++outputFrames;
                                }
                            });

        if (outputFrames > 0)
            audioProducer_.pushInterleaved (outputInterleaved_.data(), outputFrames);

        offset += chunk;
        remaining -= chunk;
    }

    context_->releaseAudio();
}

void BrowserClient::OnAudioStreamStopped (CefRefPtr<CefBrowser> browser)
{
    (void) browser;
    if (context_->isTabActive (tabId_))
        audioProducer_.streamStopped();
    wasActive_ = false;
}

void BrowserClient::OnAudioStreamError (CefRefPtr<CefBrowser> browser, const CefString& message)
{
    (void) browser;
    (void) message;
    if (context_->isTabActive (tabId_))
        audioProducer_.streamStopped();
    wasActive_ = false;
}

// ---------------------------------------------------------------------------
// Load / display
// ---------------------------------------------------------------------------

void BrowserClient::OnLoadingStateChange (CefRefPtr<CefBrowser> browser,
                                          bool isLoading,
                                          bool canGoBack,
                                          bool canGoForward)
{
    (void) browser;
    context_->tabLoadingChanged (tabId_, isLoading, canGoBack, canGoForward);

    if (context_->isTabActive (tabId_))
    {
        context_->sendLoadingState (isLoading, canGoBack, canGoForward);
        context_->updateMediaUrl();
    }
}

void BrowserClient::OnAddressChange (CefRefPtr<CefBrowser> browser,
                                     CefRefPtr<CefFrame> frame,
                                     const CefString& url)
{
    (void) browser;
    if (frame && frame->IsMain())
    {
        context_->tabUrlChanged (tabId_, url.ToString());

        if (context_->isTabActive (tabId_))
        {
            context_->sendUrl (url.ToString());
            context_->resetMediaUrl();
            context_->updateMediaUrl();
        }
    }
}

void BrowserClient::OnTitleChange (CefRefPtr<CefBrowser> browser, const CefString& title)
{
    (void) browser;
    context_->tabTitleChanged (tabId_, title.ToString());

    if (context_->isTabActive (tabId_))
        context_->sendTitle (title.ToString());
}

bool BrowserClient::OnConsoleMessage (CefRefPtr<CefBrowser> browser,
                                      cef_log_severity_t level,
                                      const CefString& message,
                                      const CefString& source,
                                      int line)
{
    (void) browser;
    (void) level;
    (void) source;
    (void) line;

    constexpr const char* prefix = "GRIDLINELINK ";
    const std::string text = message.ToString();

    if (text.rfind (prefix, 0) == 0)
    {
        const auto url = text.substr (std::strlen (prefix));
        if (! url.empty())
            context_->setHuntedMediaUrl (url);
    }

    return false;
}

// ---------------------------------------------------------------------------
// Page fixes, ad blocking
// ---------------------------------------------------------------------------

void BrowserClient::injectPageFixes (CefRefPtr<CefFrame> frame)
{
    if (frame && frame->IsValid())
        frame->ExecuteJavaScript (pageFixesScript(), frame->GetURL(), 0);
}

void BrowserClient::OnLoadEnd (CefRefPtr<CefBrowser> browser,
                               CefRefPtr<CefFrame> frame,
                               int httpStatusCode)
{
    (void) browser;
    (void) httpStatusCode;
    injectPageFixes (frame);

    if (context_->isTabActive (tabId_))
        context_->updateMediaUrl();
}

bool BrowserClient::OnBeforeBrowse (CefRefPtr<CefBrowser> browser,
                                    CefRefPtr<CefFrame> frame,
                                    CefRefPtr<CefRequest> request,
                                    bool userGesture,
                                    bool isRedirect)
{
    (void) browser;
    (void) frame;
    (void) userGesture;
    (void) isRedirect;
    return request && context_->adBlocker.isBlockedUrl (request->GetURL().ToString());
}

CefRefPtr<CefResourceRequestHandler> BrowserClient::GetResourceRequestHandler (
    CefRefPtr<CefBrowser> browser,
    CefRefPtr<CefFrame> frame,
    CefRefPtr<CefRequest> request,
    bool isNavigation,
    bool isDownload,
    const CefString& requestInitiator,
    bool& disableDefaultHandling)
{
    (void) browser;
    (void) frame;
    (void) request;
    (void) isNavigation;
    (void) isDownload;
    (void) requestInitiator;
    (void) disableDefaultHandling;
    return this;
}

cef_return_value_t BrowserClient::OnBeforeResourceLoad (CefRefPtr<CefBrowser> browser,
                                                        CefRefPtr<CefFrame> frame,
                                                        CefRefPtr<CefRequest> request,
                                                        CefRefPtr<CefCallback> callback)
{
    (void) browser;
    (void) frame;
    (void) callback;

    if (request && context_->adBlocker.isBlockedUrl (request->GetURL().ToString()))
    {
        // Don't block images/fonts/styles/media - avoids breaking album art and site layout.
        const auto type = request->GetResourceType();
        if (type == RT_IMAGE || type == RT_FONT_RESOURCE || type == RT_STYLESHEET
            || type == RT_MEDIA || type == RT_FAVICON)
            return RV_CONTINUE;
        return RV_CANCEL;
    }

    return RV_CONTINUE;
}

} // namespace gl::web
