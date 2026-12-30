#pragma once

#include <atomic>
#include <thread>

namespace gl::web
{
struct HelperContext;

/** Reads control messages from the plugin on a background thread and applies
    them on the CEF UI thread. */
class ControlServer
{
public:
    explicit ControlServer (HelperContext& context);
    ~ControlServer();

    void start();
    void stop();

private:
    void run();

    HelperContext& context_;
    std::thread thread_;
    std::atomic<bool> stopping_ { false };
};

} // namespace gl::web
