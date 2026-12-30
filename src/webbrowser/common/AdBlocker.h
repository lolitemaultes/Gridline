#pragma once

#include <cstddef>
#include <string>
#include <unordered_set>

namespace gl::web
{
/** Host-based ad/tracker blocker used by the CEF helper.

    Comes with a small built-in list and can load a hosts-style domain list
    (one domain per line) bundled with the helper.
*/
class AdBlocker
{
public:
    AdBlocker();

    /** Loads additional domains. Returns false if the file cannot be read. */
    bool loadHostsFile (const std::string& path);

    bool isBlockedUrl (const std::string& url) const;
    bool isBlockedHost (const std::string& host) const;

    static std::string hostFromUrl (const std::string& url);

    std::size_t getNumDomains() const noexcept { return domains_.size(); }

private:
    std::unordered_set<std::string> domains_;
};
} // namespace gl::web
