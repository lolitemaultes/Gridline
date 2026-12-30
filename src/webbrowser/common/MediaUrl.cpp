#include "MediaUrl.h"

#include <algorithm>
#include <cctype>

namespace gl::web
{
namespace
{
std::string toLowerCopy (std::string value)
{
    std::transform (value.begin(), value.end(), value.begin(),
                    [] (unsigned char c) { return (char) std::tolower (c); });
    return value;
}
} // namespace

std::string youtubeWatchUrl (const std::string& url)
{
    const auto scheme = url.find ("://");
    if (scheme == std::string::npos)
        return {};

    const auto hostStart = scheme + 3;
    const auto pathStart = url.find ('/', hostStart);
    std::string host = url.substr (hostStart,
                                   pathStart == std::string::npos
                                       ? std::string::npos
                                       : pathStart - hostStart);

    if (const auto at = host.rfind ('@'); at != std::string::npos)
        host.erase (0, at + 1);
    if (const auto colon = host.find (':'); colon != std::string::npos)
        host.erase (colon);
    host = toLowerCopy (host);

    const bool isYouTube = host == "youtube.com" || host == "www.youtube.com"
                           || host == "m.youtube.com" || host == "youtube-nocookie.com"
                           || host == "www.youtube-nocookie.com";
    if (! isYouTube)
        return {};

    const std::string path = pathStart == std::string::npos ? "/" : url.substr (pathStart);

    const auto identifier = [] (const std::string& value)
    {
        const auto end = value.find_first_of ("/?#");
        return value.substr (0, end == std::string::npos ? std::string::npos : end);
    };

    if (path.rfind ("/embed/", 0) == 0)
    {
        const auto id = identifier (path.substr (7));
        if (! id.empty())
            return "https://www.youtube.com/watch?v=" + id;
    }
    if (path.rfind ("/shorts/", 0) == 0)
    {
        const auto id = identifier (path.substr (8));
        if (! id.empty())
            return "https://www.youtube.com/watch?v=" + id;
    }
    if (path.rfind ("/live/", 0) == 0)
    {
        const auto id = identifier (path.substr (6));
        if (! id.empty())
            return "https://www.youtube.com/watch?v=" + id;
    }
    if (path.rfind ("/watch", 0) == 0)
        return "https://www.youtube.com" + path;

    return {};
}

std::string extractYouTubeUrl (const std::string& text)
{
    const auto check = [] (std::string candidate) -> std::string
    {
        while (! candidate.empty()
               && (candidate.front() == '(' || candidate.front() == '['
                   || candidate.front() == '{' || candidate.front() == '\''
                   || candidate.front() == '"'))
            candidate.erase (0, 1);

        while (! candidate.empty()
               && (candidate.back() == '.' || candidate.back() == ','
                   || candidate.back() == ')' || candidate.back() == ']'
                   || candidate.back() == '\'' || candidate.back() == '"'))
            candidate.pop_back();

        if (candidate.rfind ("http://", 0) != 0 && candidate.rfind ("https://", 0) != 0)
        {
            const auto lower = toLowerCopy (candidate);
            if (lower.rfind ("youtu.be/", 0) != 0
                && lower.rfind ("youtube.com/", 0) != 0
                && lower.rfind ("www.youtube.com/", 0) != 0
                && lower.rfind ("m.youtube.com/", 0) != 0
                && lower.rfind ("music.youtube.com/", 0) != 0)
                return {};
            candidate = "https://" + candidate;
        }

        const auto scheme = candidate.find ("://");
        const auto hostStart = scheme + 3;
        const auto pathStart = candidate.find ('/', hostStart);
        auto host = toLowerCopy (candidate.substr (hostStart,
                                                  pathStart == std::string::npos
                                                      ? std::string::npos
                                                      : pathStart - hostStart));

        if (const auto at = host.rfind ('@'); at != std::string::npos)
            host.erase (0, at + 1);
        if (const auto colon = host.find (':'); colon != std::string::npos)
            host.erase (colon);

        const bool isYouTube = host == "youtu.be" || host == "youtube.com"
                               || (host.size() > 11
                                   && host.compare (host.size() - 11, 11, "youtube.com") == 0
                                   && host[host.size() - 12] == '.');
        return isYouTube ? candidate : std::string();
    };

    std::string token;
    for (const char c : text)
    {
        if (std::isspace ((unsigned char) c) || c == '"' || c == '<' || c == '>')
        {
            if (const auto found = check (token); ! found.empty())
                return found;
            token.clear();
        }
        else
        {
            token += c;
        }
    }

    return check (token);
}

std::string chooseDownloadUrl (const std::string& pageUrl,
                               const std::string& clipboardText,
                               const std::string& mediaUrl,
                               bool mediaUrlAuthoritative)
{
    if (! extractYouTubeUrl (pageUrl).empty())
        return pageUrl;

    const auto clipboard = extractYouTubeUrl (clipboardText);

    if (mediaUrlAuthoritative && ! mediaUrl.empty())
        return mediaUrl;

    if (! clipboard.empty())
        return clipboard;

    if (! mediaUrl.empty())
        return mediaUrl;

    return pageUrl;
}

} // namespace gl::web
