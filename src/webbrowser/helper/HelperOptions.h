#pragma once

#include "BrowserDefaults.h"

#include <string>

namespace gl::web
{
struct HelperOptions
{
    std::string socketPath;
    std::string audioShmName;
    std::string videoShmName;
    std::string cachePath;
    std::string url { gl::web::kHomeUrl };
    int width = 1100;
    int height = 700;
    double scale = 2.0;
    bool valid = false;

    static HelperOptions parse (int argc, char* argv[]);
};
} // namespace gl::web
