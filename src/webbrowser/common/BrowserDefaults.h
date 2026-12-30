#pragma once

// Product defaults shared by the host side (the Web Browser panel) and the
// CEF helper process. One place to change the start page.

namespace gl::web
{
inline constexpr const char* kHomeUrl = "https://duckduckgo.com";
inline constexpr const char* kSearchUrlPrefix = "https://duckduckgo.com/?q=";
} // namespace gl::web
