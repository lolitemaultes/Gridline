#pragma once

#include <string>

namespace gl::web
{
/** Converts an embedded YouTube player URL (embed/shorts/live/watch) into a
    normal watch URL that yt-dlp understands. Returns an empty string if the
    URL is not a YouTube player URL. */
std::string youtubeWatchUrl (const std::string& url);

/** Finds the first YouTube URL in arbitrary text (e.g. the clipboard).
    Returns an empty string if there is none. */
std::string extractYouTubeUrl (const std::string& text);

/** Picks what Download should feed to yt-dlp.

    Priority: the current page when it is YouTube, then a DOM-verified media
    URL, then a YouTube URL on the clipboard (Samplette's "copy link" button),
    then an unverified embedded-player URL, then the page itself.
*/
std::string chooseDownloadUrl (const std::string& pageUrl,
                               const std::string& clipboardText,
                               const std::string& mediaUrl,
                               bool mediaUrlAuthoritative);
} // namespace gl::web
