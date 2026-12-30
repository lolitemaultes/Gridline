#include "HelperOptions.h"

#include <cstdlib>
#include <cstring>

namespace gl::web
{
namespace
{
    bool startsWith (const std::string& value, const char* prefix)
    {
        const std::size_t n = std::strlen (prefix);
        return value.size() >= n && value.compare (0, n, prefix) == 0;
    }

    std::string valueOf (const std::string& argument)
    {
        const auto equals = argument.find ('=');
        return equals == std::string::npos ? std::string() : argument.substr (equals + 1);
    }
} // namespace

HelperOptions HelperOptions::parse (int argc, char* argv[])
{
    HelperOptions options;

    for (int i = 1; i < argc; ++i)
    {
        const std::string argument (argv[i]);

        if (startsWith (argument, "--socket="))
            options.socketPath = valueOf (argument);
        else if (startsWith (argument, "--audio-shm="))
            options.audioShmName = valueOf (argument);
        else if (startsWith (argument, "--video-shm="))
            options.videoShmName = valueOf (argument);
        else if (startsWith (argument, "--cache="))
            options.cachePath = valueOf (argument);
        else if (startsWith (argument, "--url="))
            options.url = valueOf (argument);
        else if (startsWith (argument, "--width="))
            options.width = std::atoi (valueOf (argument).c_str());
        else if (startsWith (argument, "--height="))
            options.height = std::atoi (valueOf (argument).c_str());
        else if (startsWith (argument, "--scale="))
            options.scale = std::atof (valueOf (argument).c_str());
    }

    options.width = options.width > 0 ? options.width : 1100;
    options.height = options.height > 0 ? options.height : 700;
    if (! (options.scale >= 1.0 && options.scale <= 2.0))
        options.scale = 2.0;
    if (options.url.empty())
        options.url = gl::web::kHomeUrl;

    options.valid = ! options.socketPath.empty()
                    && ! options.audioShmName.empty()
                    && ! options.videoShmName.empty()
                    && ! options.cachePath.empty();
    return options;
}

} // namespace gl::web
