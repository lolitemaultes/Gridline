#include "AdBlocker.h"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace gl::web
{
namespace
{
// Small built-in fallback list (suffix matched), used even if the bundled
// hosts file is missing. Deliberately does not include domains required for
// media playback (e.g. googlevideo.com) or generic CDNs that also serve
// content.
constexpr const char* kBlockedDomains[] = {
    "doubleclick.net",
    "googlesyndication.com",
    "googleadservices.com",
    "googletagservices.com",
    "googletagmanager.com",
    "adservice.google.com",
    "ads.google.com",
    "adnxs.com",
    "adsrvr.org",
    "amazon-adsystem.com",
    "casalemedia.com",
    "criteo.com",
    "criteo.net",
    "exponential.com",
    "freewheel.tv",
    "indexww.com",
    "inmobi.com",
    "media.net",
    "mgid.com",
    "moatads.com",
    "openx.net",
    "outbrain.com",
    "pubmatic.com",
    "quantserve.com",
    "revcontent.com",
    "rubiconproject.com",
    "scorecardresearch.com",
    "serving-sys.com",
    "sharethrough.com",
    "smartadserver.com",
    "spotxchange.com",
    "taboola.com",
    "teads.tv",
    "tremorhub.com",
    "turn.com",
    "zedo.com",
    "zergnet.com",
    "adcolony.com",
    "applovin.com",
    "unityads.unity3d.com",
    "vungle.com",
    "chartbeat.com",
    "hotjar.com",
    "mixpanel.com",
    "segment.com",
    "segment.io",
    "fullstory.com",
    "mouseflow.com",
    "crazyegg.com",
    "optimizely.com",
    "krxd.net",
    "bluekai.com",
    "demdex.net",
    "everesttech.net",
    "omtrdc.net",
    "2o7.net",
    "facebook.net",
};

std::string toLower (std::string value)
{
    std::transform (value.begin(), value.end(), value.begin(),
                    [] (unsigned char c) { return (char) std::tolower (c); });
    return value;
}
} // namespace

AdBlocker::AdBlocker()
{
    for (const char* domain : kBlockedDomains)
        domains_.insert (domain);
}

bool AdBlocker::loadHostsFile (const std::string& path)
{
    std::ifstream input (path);
    if (! input)
        return false;

    std::string line;
    while (std::getline (input, line))
    {
        if (! line.empty() && line.back() == '\r')
            line.pop_back();

        const auto start = line.find_first_not_of (" \t");
        if (start == std::string::npos || line[start] == '#')
            continue;

        line = line.substr (start);
        const auto end = line.find_last_not_of (" \t\r");
        if (end == std::string::npos)
            continue;

        line = toLower (line.substr (0, end + 1));
        if (! line.empty())
            domains_.insert (std::move (line));
    }

    return true;
}

std::string AdBlocker::hostFromUrl (const std::string& url)
{
    const auto scheme = url.find ("://");
    std::size_t start = 0;

    if (scheme != std::string::npos)
        start = scheme + 3;
    else if (url.compare (0, 2, "//") == 0)
        start = 2;
    else
        return {};

    // Authority runs to the next slash, query or fragment (a colon may be
    // part of userinfo or a port, so it is handled after extraction).
    const auto end = url.find_first_of ("/?#", start);
    std::string host = url.substr (start, end == std::string::npos ? std::string::npos : end - start);

    if (const auto at = host.rfind ('@'); at != std::string::npos)
        host.erase (0, at + 1);
    if (const auto colon = host.find (':'); colon != std::string::npos)
        host.erase (colon);

    return toLower (std::move (host));
}

bool AdBlocker::isBlockedHost (const std::string& rawHost) const
{
    if (rawHost.empty())
        return false;

    std::string host = toLower (rawHost);
    if (! host.empty() && host.back() == '.')
        host.pop_back();

    // Check the host and every parent domain: ads.foo.example.com ->
    // ads.foo.example.com, foo.example.com, example.com, com.
    std::size_t position = 0;
    while (position < host.size())
    {
        if (domains_.find (host.substr (position)) != domains_.end())
            return true;

        const auto dot = host.find ('.', position);
        if (dot == std::string::npos)
            break;
        position = dot + 1;
    }

    return false;
}

bool AdBlocker::isBlockedUrl (const std::string& url) const
{
    const auto host = hostFromUrl (url);
    if (isBlockedHost (host))
        return true;

    // YouTube serves ads from its own host; block the ad-specific endpoints
    // without touching watch/playback requests.
    const bool isYouTube = host == "youtube.com"
                           || (host.size() > 12
                               && host.compare (host.size() - 12, 12, ".youtube.com") == 0);
    if (isYouTube)
    {
        if (url.find ("/pagead/") != std::string::npos
            || url.find ("/api/stats/ads") != std::string::npos
            || url.find ("/ptracking") != std::string::npos
            || url.find ("/get_midroll_info") != std::string::npos)
            return true;
    }

    return false;
}

} // namespace gl::web
