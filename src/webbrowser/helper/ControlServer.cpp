#include "ControlServer.h"

#include "HelperContext.h"

#include <cstdint>
#include <utility>
#include <vector>

#include "include/base/cef_bind.h"
#include "include/base/cef_callback.h"
#include "include/wrapper/cef_closure_task.h"

namespace gl::web
{
ControlServer::ControlServer (HelperContext& context) : context_ (context) {}

ControlServer::~ControlServer()
{
    stop();
}

void ControlServer::start()
{
    if (! thread_.joinable())
        thread_ = std::thread ([this] { run(); });
}

void ControlServer::stop()
{
    stopping_.store (true, std::memory_order_release);
    context_.ipc.shutdown();

    if (thread_.joinable())
        thread_.join();
}

void ControlServer::run()
{
    while (! stopping_.load (std::memory_order_acquire))
    {
        std::uint16_t type = 0;
        std::vector<std::uint8_t> payload;

        if (! context_.ipc.receive (type, payload))
            break;

        CefPostTask (TID_UI,
                     base::BindOnce ([] (HelperContext* context,
                                         std::uint16_t messageType,
                                         std::vector<std::uint8_t> messagePayload)
                                     {
                                         context->handleControlMessage (messageType,
                                                                        std::move (messagePayload));
                                     },
                                     &context_, type, payload));
    }

    // Plugin went away without a shutdown message: close the browser too.
    if (! stopping_.load (std::memory_order_acquire))
        CefPostTask (TID_UI, base::BindOnce ([] (HelperContext* context)
                                            {
                                                context->requestShutdown();
                                            },
                                            &context_));
}

} // namespace gl::web
