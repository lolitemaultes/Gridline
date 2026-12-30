#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>

namespace gl::web::proto
{
inline constexpr std::uint16_t kVersion = 2;
inline constexpr std::size_t kMaxUrlLength = 2048;
inline constexpr std::size_t kMaxTitleLength = 512;
inline constexpr std::size_t kMaxErrorLength = 512;

enum class Type : std::uint16_t
{
    Hello = 1,
    Ready,
    Error,

    SetViewSize,
    MouseMove,
    MouseButton,
    MouseWheel,
    MouseLeave,
    KeyEvent,
    Focus,

    Navigate,
    Back,
    Forward,
    Reload,
    Shutdown,

    UrlChanged,
    TitleChanged,
    LoadingState,
    CursorChanged,

    SetZoom,
    MediaUrlChanged,

    NewTab,
    CloseTab,
    SelectTab,

    TabList,
    TabState,

    EditCommand
};

inline constexpr int kMaxTabs = 16;

struct HelloMsg
{
    std::uint16_t protocolVersion;
    std::uint16_t reserved;
};

struct ReadyMsg
{
    std::uint16_t protocolVersion;
    std::uint16_t reserved;
};

struct ErrorMsg
{
    char message[kMaxErrorLength];
};

struct SetViewSizeMsg
{
    std::int32_t width;  // DIP
    std::int32_t height; // DIP
    float scale;        // device scale factor
};

struct MouseMoveMsg
{
    float x;
    float y;
    std::uint32_t modifiers;
};

struct MouseButtonMsg
{
    float x;
    float y;
    std::uint32_t modifiers;
    std::int32_t button; // 0 left, 1 middle, 2 right
    std::uint8_t mouseUp;
    std::uint8_t clickCount;
    std::uint8_t reserved[2];
};

struct MouseWheelMsg
{
    float x;
    float y;
    std::uint32_t modifiers;
    std::int32_t deltaX;
    std::int32_t deltaY;
};

enum class KeyEventType : std::int32_t
{
    KeyDown = 1,
    KeyUp = 2,
    Char = 3
};

struct KeyEventMsg
{
    std::int32_t type; // KeyEventType
    std::int32_t windowsKeyCode;
    std::int32_t nativeKeyCode;
    std::uint32_t modifiers;
    std::uint16_t unmodifiedChar;
    std::uint16_t character;
    std::uint8_t focusOnEditableField;
    std::uint8_t reserved[3];
};

struct FocusMsg
{
    std::uint8_t focused;
    std::uint8_t reserved[3];
};

struct NavigateMsg
{
    char url[kMaxUrlLength];
};

struct UrlChangedMsg
{
    char url[kMaxUrlLength];
};

struct TitleChangedMsg
{
    char title[kMaxTitleLength];
};

struct LoadingStateMsg
{
    std::uint8_t isLoading;
    std::uint8_t canGoBack;
    std::uint8_t canGoForward;
    std::uint8_t reserved;
};

struct CursorChangedMsg
{
    std::int32_t cursorType;
};

struct SetZoomMsg
{
    double level; // CEF zoom level: 0 = 100%, log(1.2) per step
};

struct MediaUrlChangedMsg
{
    char url[kMaxUrlLength];
    std::uint8_t authoritative; // 1 = verified from the page DOM
    std::uint8_t reserved[3];
};

enum class EditCommand : std::int32_t
{
    Copy = 1,
    Cut = 2,
    Paste = 3,
    SelectAll = 4
};

struct EditCommandMsg
{
    std::int32_t command; // EditCommand
};

struct NewTabMsg
{
    char url[kMaxUrlLength];
};

struct CloseTabMsg
{
    std::int32_t tabId;
};

struct SelectTabMsg
{
    std::int32_t tabId;
};

struct TabSummary
{
    std::int32_t id;
    std::int32_t loading;
    std::int32_t canGoBack;
    std::int32_t canGoForward;
    char title[kMaxTitleLength];
    char url[kMaxUrlLength];
};

struct TabListMsg
{
    std::int32_t activeId;
    std::int32_t count;
    std::int32_t ids[kMaxTabs];
};

struct TabStateMsg
{
    TabSummary tab;
};

inline void copyString (char* destination, std::size_t capacity, const std::string& source)
{
    if (capacity == 0)
        return;
    const std::size_t length = source.size() < capacity - 1 ? source.size() : capacity - 1;
    std::memcpy (destination, source.data(), length);
    destination[length] = '\0';
}

inline std::string readString (const char* source, std::size_t capacity)
{
    std::size_t length = 0;
    while (length < capacity && source[length] != '\0')
        ++length;
    return std::string (source, length);
}

static_assert (std::is_trivially_copyable_v<HelloMsg>);
static_assert (std::is_trivially_copyable_v<SetViewSizeMsg>);
static_assert (std::is_trivially_copyable_v<MouseButtonMsg>);
static_assert (std::is_trivially_copyable_v<KeyEventMsg>);
static_assert (std::is_trivially_copyable_v<NavigateMsg>);

} // namespace gl::web::proto
