#include "HelperApp.h"

#include "HelperContext.h"

namespace gl::web
{
void HelperApp::OnBeforeCommandLineProcessing (const CefString& processType,
                                               CefRefPtr<CefCommandLine> commandLine)
{
    if (! processType.empty() || ! commandLine)
        return;

    commandLine->AppendSwitchWithValue ("autoplay-policy", "no-user-gesture-required");
    commandLine->AppendSwitch ("disable-gpu");
    commandLine->AppendSwitch ("disable-gpu-compositing");
    commandLine->AppendSwitch ("use-mock-keychain");
    commandLine->AppendSwitch ("no-first-run");
    commandLine->AppendSwitch ("no-default-browser-check");
    commandLine->AppendSwitch ("disable-background-timer-throttling");
    commandLine->AppendSwitch ("disable-backgrounding-occluded-windows");
    commandLine->AppendSwitch ("disable-renderer-backgrounding");
    commandLine->AppendSwitch ("disable-extensions");
    commandLine->AppendSwitch ("disable-sync");
    commandLine->AppendSwitch ("disable-translate");
    commandLine->AppendSwitch ("disable-default-apps");
    commandLine->AppendSwitch ("disable-spell-checking");
    commandLine->AppendSwitch ("disable-client-side-phishing-detection");
    commandLine->AppendSwitch ("disable-prompt-on-repost");
    commandLine->AppendSwitch ("enable-begin-frame-scheduling");
    commandLine->AppendSwitchWithValue ("disable-features",
                                        "CalculateNativeWinOcclusion,MacWebContentsOcclusion,OverlayScrollbar,Translate,MediaRouter");
}

void HelperApp::OnContextInitialized()
{
    if (context_ != nullptr)
        context_->createBrowser();
}

} // namespace gl::web
