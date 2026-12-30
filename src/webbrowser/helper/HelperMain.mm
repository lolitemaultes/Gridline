// Entry point for the CEF helper process. This file is Objective-C++ because
// CEF on macOS requires an NSApplication subclass that implements
// CefAppProtocol before CefInitialize is called.

#import <Cocoa/Cocoa.h>

#include "HelperApp.h"
#include "HelperContext.h"
#include "HelperOptions.h"

#include <mach-o/dyld.h>
#include <climits>
#include <cstdlib>
#include <string>

#include "include/cef_application_mac.h"
#include "include/cef_command_line.h"
#include "include/wrapper/cef_library_loader.h"

@interface GridlineWebHelperApplication : NSApplication <CefAppProtocol>
{
@private
    BOOL handlingSendEvent_;
}
@end

@implementation GridlineWebHelperApplication
- (BOOL)isHandlingSendEvent
{
    return handlingSendEvent_;
}

- (void)setHandlingSendEvent:(BOOL)handlingSendEvent
{
    handlingSendEvent_ = handlingSendEvent;
}

- (void)sendEvent:(NSEvent*)event
{
    CefScopedSendingEvent sendingEventScoper;
    [super sendEvent:event];
}
@end

namespace
{
std::string executablePath()
{
    char buffer[PATH_MAX];
    std::uint32_t size = sizeof (buffer);
    if (_NSGetExecutablePath (buffer, &size) != 0)
        return {};

    char resolved[PATH_MAX];
    if (realpath (buffer, resolved) == nullptr)
        return std::string (buffer);

    return std::string (resolved);
}
} // namespace

int main (int argc, char* argv[])
{
    @autoreleasepool
    {
        CefScopedLibraryLoader libraryLoader;
        if (! libraryLoader.LoadInMain())
            return 1;

        CefMainArgs mainArgs (argc, argv);
        CefRefPtr<gl::web::HelperApp> app (new gl::web::HelperApp());

        // Must be the first CEF call. Returns -1 in the browser process and
        // runs/exits the renderer, GPU, utility... subprocesses.
        const int subprocessExitCode = CefExecuteProcess (mainArgs, nullptr, nullptr);
        if (subprocessExitCode >= 0)
            return subprocessExitCode;

        gl::web::HelperOptions options = gl::web::HelperOptions::parse (argc, argv);
        if (! options.valid)
            return 2;

        [GridlineWebHelperApplication sharedApplication];

        gl::web::HelperContext context (std::move (options));
        if (! context.initialize())
            return 3;

        app->setContext (&context);

        CefSettings settings;
        settings.no_sandbox = true;
        settings.windowless_rendering_enabled = true;
        settings.multi_threaded_message_loop = false;
        settings.external_message_pump = false;
        settings.persist_session_cookies = true;
        settings.log_severity = LOGSEVERITY_WARNING;

        const std::string helperExecutable = executablePath();
        CefString (&settings.browser_subprocess_path) = helperExecutable;

        // The bundled hosts-based block list lives next to the helper's
        // Info.plist inside its own .app bundle.
        if (const auto contents = helperExecutable.find ("/Contents/MacOS/");
            contents != std::string::npos)
        {
            context.adBlocker.loadHostsFile (helperExecutable.substr (0, contents)
                                             + "/Contents/Resources/adblock_hosts.txt");
        }

        // CEF compares the cache paths after canonicalisation; /tmp is a
        // symlink to /private/tmp on macOS.
        char resolvedCache[PATH_MAX];
        if (realpath (context.options.cachePath.c_str(), resolvedCache) != nullptr)
            context.options.cachePath = resolvedCache;

        CefString (&settings.root_cache_path) = context.options.cachePath;
        CefString (&settings.cache_path) = context.options.cachePath + "/cache";
        CefString (&settings.log_file) = context.options.cachePath + "/cef.log";
        CefString (&settings.user_agent) =
            "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 "
            "(KHTML, like Gecko) Chrome/158.0.0.0 Safari/537.36";

        if (! CefInitialize (mainArgs, settings, app, nullptr))
            return CefGetExitCode();

        context.startControl();

        CefRunMessageLoop();

        context.cleanup();
        CefShutdown();
    }

    return 0;
}
