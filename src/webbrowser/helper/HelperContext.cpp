#include "HelperContext.h"

#include "BrowserClient.h"
#include "ControlServer.h"
#include "MediaUrl.h"

#include <algorithm>
#include <cctype>
#include <cstring>

#include "include/cef_app.h"
#include "include/base/cef_bind.h"
#include "include/base/cef_callback.h"
#include "include/wrapper/cef_closure_task.h"

namespace gl::web
{
HelperContext::HelperContext (HelperOptions helperOptions)
    : options (std::move (helperOptions)),
      viewWidth (options.width),
      viewHeight (options.height),
      scale (options.scale)
{
}

HelperContext::~HelperContext()
{
    cleanup();
}

bool HelperContext::initialize()
{
    if (! audio.attach (options.audioShmName))
        return false;
    if (! video.attach (options.videoShmName))
        return false;
    if (! ipc.connect (options.socketPath, 8000))
        return false;

    proto::HelloMsg hello { proto::kVersion, 0 };
    ipc.send ((std::uint16_t) proto::Type::Hello, &hello, sizeof (hello));
    return true;
}

void HelperContext::startControl()
{
    control = std::make_unique<ControlServer> (*this);
    control->start();
}

void HelperContext::cleanup()
{
    if (control)
    {
        control->stop();
        control.reset();
    }
    ipc.close();
}

void HelperContext::send (proto::Type type, const void* payload, std::size_t size)
{
    ipc.send ((std::uint16_t) type, payload, (std::uint32_t) size);
}

void HelperContext::sendUrl (const std::string& url)
{
    proto::UrlChangedMsg message {};
    proto::copyString (message.url, sizeof (message.url), url);
    send (proto::Type::UrlChanged, &message, sizeof (message));
}

void HelperContext::sendTitle (const std::string& title)
{
    proto::TitleChangedMsg message {};
    proto::copyString (message.title, sizeof (message.title), title);
    send (proto::Type::TitleChanged, &message, sizeof (message));
}

void HelperContext::sendLoadingState (bool isLoading, bool canGoBack, bool canGoForward)
{
    proto::LoadingStateMsg message {};
    message.isLoading = isLoading ? 1 : 0;
    message.canGoBack = canGoBack ? 1 : 0;
    message.canGoForward = canGoForward ? 1 : 0;
    send (proto::Type::LoadingState, &message, sizeof (message));
}

void HelperContext::sendCursor (int cursorType)
{
    proto::CursorChangedMsg message { cursorType };
    send (proto::Type::CursorChanged, &message, sizeof (message));
}

std::string HelperContext::findMediaUrl()
{
    const auto browser = activeBrowser();
    if (! browser)
        return {};

    std::vector<CefString> identifiers;
    browser->GetFrameIdentifiers (identifiers);

    for (const auto& identifier : identifiers)
    {
        const auto frame = browser->GetFrameByIdentifier (identifier);
        if (frame == nullptr)
            continue;

        const auto watchUrl = gl::web::youtubeWatchUrl (frame->GetURL().ToString());
        if (! watchUrl.empty())
            return watchUrl;
    }

    return {};
}

void HelperContext::updateMediaUrl()
{
    frameMediaUrl_ = findMediaUrl();
    publishMediaUrl();
}

void HelperContext::setHuntedMediaUrl (const std::string& url)
{
    huntedMediaUrl_ = url;
    publishMediaUrl();
}

void HelperContext::resetMediaUrl()
{
    frameMediaUrl_.clear();
    huntedMediaUrl_.clear();
    publishMediaUrl();
}

void HelperContext::publishMediaUrl()
{
    // A DOM-hunted link is authoritative: iframe URLs go stale when the site
    // reuses one player for many videos.
    const std::string& effective = ! huntedMediaUrl_.empty() ? huntedMediaUrl_ : frameMediaUrl_;

    if (effective == lastMediaUrl_)
        return;

    lastMediaUrl_ = effective;

    proto::MediaUrlChangedMsg message {};
    proto::copyString (message.url, sizeof (message.url), effective);
    message.authoritative = huntedMediaUrl_.empty() ? 0 : 1;
    send (proto::Type::MediaUrlChanged, &message, sizeof (message));
}

void HelperContext::scheduleMediaUrlUpdate()
{
    CefPostDelayedTask (TID_UI,
                        base::BindOnce ([] (HelperContext* context)
                                        {
                                            if (context->shuttingDown)
                                                return;
                                            context->updateMediaUrl();
                                            context->scheduleMediaUrlUpdate();
                                        },
                                        this),
                        1000);
}

void HelperContext::createBrowser()
{
    createTab (options.url);
    scheduleMediaUrlUpdate();
}

int HelperContext::createTab (const std::string& url)
{
    const int id = nextTabId_++;
    auto tab = std::make_unique<Tab>();
    tab->id = id;
    tab->url = url;
    tabs_.push_back (std::move (tab));

    if (activeTabId_.load (std::memory_order_acquire) == 0)
        activeTabId_.store (id, std::memory_order_release);

    CefWindowInfo windowInfo;
    windowInfo.SetAsWindowless (0);

    CefBrowserSettings settings;
    settings.windowless_frame_rate = 60;
    settings.background_color = 0xffffffff;

    CefRefPtr<BrowserClient> client = new BrowserClient (this, id);
    CefBrowserHost::CreateBrowser (windowInfo, client, url, settings, nullptr, nullptr);

    sendTabList();
    return id;
}

HelperContext::Tab* HelperContext::findTab (int id)
{
    for (auto& tab : tabs_)
        if (tab->id == id)
            return tab.get();
    return nullptr;
}

HelperContext::Tab* HelperContext::activeTab()
{
    return findTab (activeTabId_.load (std::memory_order_acquire));
}

CefRefPtr<CefBrowser> HelperContext::activeBrowser()
{
    if (auto* tab = activeTab())
        return tab->browser;
    return nullptr;
}

void HelperContext::tabCreated (int id, CefRefPtr<CefBrowser> browser)
{
    auto* tab = findTab (id);
    if (tab == nullptr)
    if (tab == nullptr)
        return;

    tab->browser = browser;

    if (browser && browser->GetHost())
    {
        browser->GetHost()->WasResized();
        browser->GetHost()->WasHidden (! isTabActive (id));
        if (isTabActive (id))
            browser->GetHost()->Invalidate (PET_VIEW);
    }

    sendTabList();
    sendTabState (id);

    proto::ReadyMsg ready { proto::kVersion, 0 };
    send (proto::Type::Ready, &ready, sizeof (ready));
}

void HelperContext::tabClosed (int id)
{
    const bool wasActive = isTabActive (id);

    tabs_.erase (std::remove_if (tabs_.begin(), tabs_.end(),
                                [id] (const auto& tab) { return tab->id == id; }),
                 tabs_.end());

    if (wasActive)
    {
        activeTabId_.store (0, std::memory_order_release);
        if (! tabs_.empty())
            selectTab (tabs_.front()->id);
    }

    sendTabList();

    if (shuttingDown && tabs_.empty())
        CefQuitMessageLoop();
}

void HelperContext::selectTab (int id)
{
    if (id == 0 || isTabActive (id))
        return;

    auto* target = findTab (id);
    if (target == nullptr)
        return;

    activeTabId_.store (id, std::memory_order_release);

    for (auto& tab : tabs_)
    {
        if (tab->browser == nullptr || tab->browser->GetHost() == nullptr)
            continue;

        const bool active = tab->id == id;
        tab->browser->GetHost()->WasHidden (! active);
        if (active)
        {
            tab->browser->GetHost()->WasResized();
            tab->browser->GetHost()->Invalidate (PET_VIEW);
            tab->browser->GetHost()->SetFocus (true);
        }
    }

    flushAudio();
    sendTabList();
    sendTabState (id);
    sendUrl (target->url);
    sendTitle (target->title);
    sendLoadingState (target->loading, target->canGoBack, target->canGoForward);
    resetMediaUrl();
    updateMediaUrl();
}

void HelperContext::closeTab (int id)
{
    if (tabs_.size() <= 1)
        return;

    auto* tab = findTab (id);
    if (tab == nullptr || tab->browser == nullptr)
        return;

    if (isTabActive (id))
    {
        for (auto& other : tabs_)
        {
            if (other->id != id)
            {
                selectTab (other->id);
                break;
            }
        }
    }

    const auto browser = tab->browser; // keep it alive across the call
    if (browser->GetHost())
        browser->GetHost()->CloseBrowser (true);
}

void HelperContext::tabUrlChanged (int id, const std::string& url)
{
    if (auto* tab = findTab (id))
    {
        tab->url = url;
        sendTabState (id);
    }
}

void HelperContext::tabTitleChanged (int id, const std::string& title)
{
    if (auto* tab = findTab (id))
    {
        tab->title = title;
        sendTabState (id);
    }
}

void HelperContext::tabLoadingChanged (int id, bool loading, bool canGoBack, bool canGoForward)
{
    if (auto* tab = findTab (id))
    {
        tab->loading = loading;
        tab->canGoBack = canGoBack;
        tab->canGoForward = canGoForward;
        sendTabState (id);
    }
}

void HelperContext::sendTabList()
{
    proto::TabListMsg message {};
    message.activeId = activeTabId_.load (std::memory_order_acquire);
    message.count = std::min<int> ((int) tabs_.size(), proto::kMaxTabs);

    for (int i = 0; i < message.count; ++i)
        message.ids[i] = tabs_[(std::size_t) i]->id;

    send (proto::Type::TabList, &message, sizeof (message));
}

void HelperContext::sendTabState (int id)
{
    auto* tab = findTab (id);
    if (tab == nullptr)
        return;

    proto::TabStateMsg message {};
    message.tab.id = tab->id;
    message.tab.loading = tab->loading ? 1 : 0;
    message.tab.canGoBack = tab->canGoBack ? 1 : 0;
    message.tab.canGoForward = tab->canGoForward ? 1 : 0;
    proto::copyString (message.tab.title, sizeof (message.tab.title), tab->title);
    proto::copyString (message.tab.url, sizeof (message.tab.url), tab->url);

    send (proto::Type::TabState, &message, sizeof (message));
}

void HelperContext::flushAudio()
{
    if (auto* ring = audio.get())
        atomicAddRelaxed (ring->header.generation, 1u);
}

void HelperContext::requestShutdown()
{
    if (shuttingDown)
        return;

    shuttingDown = true;

    std::vector<CefRefPtr<CefBrowser>> browsers;
    for (auto& tab : tabs_)
        if (tab->browser)
            browsers.push_back (tab->browser);

    if (browsers.empty())
    {
        CefQuitMessageLoop();
        return;
    }

    for (auto& browser : browsers)
        if (browser->GetHost())
            browser->GetHost()->CloseBrowser (true);
}

void HelperContext::applyViewSize()
{
    for (auto& tab : tabs_)
    {
        if (tab->browser == nullptr || tab->browser->GetHost() == nullptr)
            continue;

        tab->browser->GetHost()->NotifyScreenInfoChanged();
        tab->browser->GetHost()->WasResized();
        if (isTabActive (tab->id))
            tab->browser->GetHost()->Invalidate (PET_VIEW);
    }
}

void HelperContext::handleControlMessage (std::uint16_t rawType, std::vector<std::uint8_t> payload)
{
    const auto type = (proto::Type) rawType;
    const auto browser = activeBrowser();

    switch (type)
    {
        case proto::Type::Hello:
            // Version compatibility was checked by the plugin before spawning us.
            break;

        case proto::Type::SetViewSize:
        {
            if (payload.size() < sizeof (proto::SetViewSizeMsg))
                break;
            proto::SetViewSizeMsg message {};
            std::memcpy (&message, payload.data(), sizeof (message));
            viewWidth = std::clamp (message.width, 1, 4000);
            viewHeight = std::clamp (message.height, 1, 4000);
            scale = std::clamp (message.scale, 1.0f, 2.0f);
            applyViewSize();
            break;
        }

        case proto::Type::MouseMove:
        {
            if (! browser || payload.size() < sizeof (proto::MouseMoveMsg))
                break;
            proto::MouseMoveMsg message {};
            std::memcpy (&message, payload.data(), sizeof (message));

            CefMouseInputEvent event;
            event.type = CEF_MOUSE_EVENT_MOVE;
            event.modifiers = message.modifiers;
            event.x = message.x;
            event.y = message.y;
            event.screen_x = message.x;
            event.screen_y = message.y;
            event.button = CEF_MOUSE_BUTTON_NONE;
            event.click_count = 0;
            event.pointer_type = CEF_POINTER_TYPE_MOUSE;
            event.pointer_id = INT32_MAX;
            browser->GetHost()->SendMouseEvent (event);
            break;
        }

        case proto::Type::MouseLeave:
        {
            if (! browser)
                break;

            CefMouseInputEvent event;
            event.type = CEF_MOUSE_EVENT_LEAVE;
            event.button = CEF_MOUSE_BUTTON_NONE;
            event.pointer_type = CEF_POINTER_TYPE_MOUSE;
            event.pointer_id = INT32_MAX;
            browser->GetHost()->SendMouseEvent (event);
            break;
        }

        case proto::Type::MouseButton:
        {
            if (! browser || payload.size() < sizeof (proto::MouseButtonMsg))
                break;
            proto::MouseButtonMsg message {};
            std::memcpy (&message, payload.data(), sizeof (message));

            CefMouseInputEvent event;
            event.type = message.mouseUp != 0 ? CEF_MOUSE_EVENT_UP : CEF_MOUSE_EVENT_DOWN;
            event.modifiers = message.modifiers;
            event.x = message.x;
            event.y = message.y;
            event.screen_x = message.x;
            event.screen_y = message.y;
            event.button = message.button == 2 ? CEF_MOUSE_BUTTON_RIGHT
                          : message.button == 1 ? CEF_MOUSE_BUTTON_MIDDLE
                                               : CEF_MOUSE_BUTTON_LEFT;
            event.click_count = std::max (1, (int) message.clickCount);
            event.pointer_type = CEF_POINTER_TYPE_MOUSE;
            event.pointer_id = INT32_MAX;
            browser->GetHost()->SendMouseEvent (event);
            break;
        }

        case proto::Type::MouseWheel:
        {
            if (! browser || payload.size() < sizeof (proto::MouseWheelMsg))
                break;
            proto::MouseWheelMsg message {};
            std::memcpy (&message, payload.data(), sizeof (message));

            CefWheelInputEvent event;
            event.modifiers = message.modifiers;
            event.x = message.x;
            event.y = message.y;
            event.screen_x = message.x;
            event.screen_y = message.y;

            // The plugin sends pixel deltas, positive = scroll down/right
            // (CEF's wheel fields use the opposite, up/left-positive sign).
            event.delta_x = -(float) message.deltaX;
            event.delta_y = -(float) message.deltaY;
            event.wheel_ticks_x = event.delta_x / 40.0f;
            event.wheel_ticks_y = event.delta_y / 40.0f;
            event.delta_units = CEF_GESTURE_SCROLL_PRECISE_PIXEL;
            event.phase = CEF_WHEEL_PHASE_NONE;
            event.momentum_phase = CEF_WHEEL_PHASE_NONE;

            browser->GetHost()->SendWheelEvent (event);
            break;
        }

        case proto::Type::KeyEvent:
        {
            if (! browser || payload.size() < sizeof (proto::KeyEventMsg))
                break;
            proto::KeyEventMsg message {};
            std::memcpy (&message, payload.data(), sizeof (message));

            CefKeyboardInputEvent event;
            switch ((proto::KeyEventType) message.type)
            {
                case proto::KeyEventType::KeyDown: event.type = CEF_KEY_EVENT_RAWKEYDOWN; break;
                case proto::KeyEventType::KeyUp:   event.type = CEF_KEY_EVENT_KEYUP; break;
                case proto::KeyEventType::Char:    event.type = CEF_KEY_EVENT_CHAR; break;
            }

            event.modifiers = message.modifiers;
            event.windows_key_code = message.windowsKeyCode;
            event.is_system_key = 0;

            if (event.type == CEF_KEY_EVENT_CHAR)
            {
                event.text[0] = (char16_t) message.character;
                event.text[1] = 0;
                event.unmodified_text[0] = (char16_t) message.unmodifiedChar;
                event.unmodified_text[1] = 0;
            }
            else
            {
                event.text[0] = 0;
                event.unmodified_text[0] = (char16_t) message.unmodifiedChar;
                event.unmodified_text[1] = 0;
            }

            browser->GetHost()->SendKeyboardEvent (event);
            break;
        }

        case proto::Type::EditCommand:
        {
            if (! browser || payload.size() < sizeof (proto::EditCommandMsg))
                break;
            proto::EditCommandMsg message {};
            std::memcpy (&message, payload.data(), sizeof (message));
            auto frame = browser->GetFocusedFrame();
            if (! frame) frame = browser->GetMainFrame();
            if (! frame) break;
            switch (static_cast<proto::EditCommand> (message.command))
            {
                case proto::EditCommand::Copy:      frame->Copy();      break;
                case proto::EditCommand::Cut:       frame->Cut();       break;
                case proto::EditCommand::Paste:     frame->Paste();     break;
                case proto::EditCommand::SelectAll: frame->SelectAll(); break;
            }
            break;
        }

        case proto::Type::Focus:
        {
            if (! browser || payload.size() < sizeof (proto::FocusMsg))
                break;
            proto::FocusMsg message {};
            std::memcpy (&message, payload.data(), sizeof (message));
            browser->GetHost()->SetFocus (message.focused != 0);
            break;
        }

        case proto::Type::Navigate:
        {
            if (! browser || payload.size() < sizeof (proto::NavigateMsg))
                break;
            proto::NavigateMsg message {};
            std::memcpy (&message, payload.data(), sizeof (message));
            const std::string url = proto::readString (message.url, sizeof (message.url));
            if (! url.empty() && browser->GetMainFrame())
                browser->GetMainFrame()->LoadURL (url);
            break;
        }

        case proto::Type::Back:
            if (browser)
                browser->GoBack();
            break;

        case proto::Type::Forward:
            if (browser)
                browser->GoForward();
            break;

        case proto::Type::Reload:
            if (browser)
                browser->Reload();
            break;

        case proto::Type::NewTab:
        {
            std::string url = gl::web::kHomeUrl;
            if (payload.size() >= sizeof (proto::NewTabMsg))
            {
                proto::NewTabMsg message {};
                std::memcpy (&message, payload.data(), sizeof (message));
                const auto requested = proto::readString (message.url, sizeof (message.url));
                if (! requested.empty())
                    url = requested;
            }

            selectTab (createTab (url));
            break;
        }

        case proto::Type::CloseTab:
        {
            if (payload.size() < sizeof (proto::CloseTabMsg))
                break;
            proto::CloseTabMsg message {};
            std::memcpy (&message, payload.data(), sizeof (message));
            closeTab (message.tabId);
            break;
        }

        case proto::Type::SelectTab:
        {
            if (payload.size() < sizeof (proto::SelectTabMsg))
                break;
            proto::SelectTabMsg message {};
            std::memcpy (&message, payload.data(), sizeof (message));
            selectTab (message.tabId);
            break;
        }

        case proto::Type::SetZoom:
        {
            if (! browser || payload.size() < sizeof (proto::SetZoomMsg))
                break;
            proto::SetZoomMsg message {};
            std::memcpy (&message, payload.data(), sizeof (message));
            browser->GetHost()->SetZoomLevel (message.level);
            break;
        }

        case proto::Type::Shutdown:
            requestShutdown();
            break;

        default:
            break;
    }
}

} // namespace gl::web
