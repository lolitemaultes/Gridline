#pragma once

#include "include/cef_app.h"
#include "include/cef_browser_process_handler.h"

namespace gl::web
{
struct HelperContext;

class HelperApp : public CefApp, public CefBrowserProcessHandler
{
public:
    HelperApp() = default;

    void setContext (HelperContext* context) { context_ = context; }

    // CefApp
    CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override { return this; }
    void OnBeforeCommandLineProcessing (const CefString& processType,
                                        CefRefPtr<CefCommandLine> commandLine) override;

    // CefBrowserProcessHandler
    void OnContextInitialized() override;

private:
    HelperContext* context_ = nullptr;

    IMPLEMENT_REFCOUNTING(HelperApp);
    DISALLOW_COPY_AND_ASSIGN(HelperApp);
};

} // namespace gl::web
