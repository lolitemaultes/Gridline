// Gridline — native pieces of a plugin window on Windows (see NativeView.h): the container a
// hosted plugin's interface attaches to is a child window of the SDL window (HWND); "keep
// above" makes the plugin window an owned window of the main window (Windows keeps owned
// windows above their owner and minimises them with it).
//
// Keys (J-66): Windows sends keys to the focused window, the plugin's own. A keyboard hook on
// the UI thread sees them first: while a plugin view (not a text field) inside a container
// has the focus, the keys Gridline's global shortcuts use (Space, F1-F12, Ctrl / Alt chords)
// are queued for Gridline as well, and (GitHub #90) the typing keyboard's keys while it plays,
// so a click in the interface (a preset picked in its browser) no longer leaves the notes deaf;
// text fields keep every key. Keys a view passes on to its parent (the container) or typed while
// the container itself has the keyboard reach the container's window procedure: Gridline's too.
#if defined(_WIN32)
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include "NativeView.h"
#include "../../core/UiScale.h"

namespace gl::host::native {

namespace {

const wchar_t* const kContainerClass = L"GridlinePluginContainer";

HWND hwndOf(const void* p) { return static_cast<HWND>(const_cast<void*>(p)); }

HINSTANCE moduleInstance() {
  HMODULE h = nullptr;
  GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                     reinterpret_cast<LPCWSTR>(&moduleInstance), &h);
  return h;
}

LRESULT CALLBACK containerProc(HWND h, UINT msg, WPARAM wp, LPARAM lp);

bool registerClass() {
  static const bool ok = [] {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = containerProc;
    wc.hInstance = moduleInstance();
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = kContainerClass;
    return RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
  }();
  return ok;
}

// ---- keys
struct Keys {
  std::mutex mu;
  std::map<HWND, std::deque<KeyEvent>> queues;  // watched containers
  std::map<HWND, KeyCopies> copies;             // the keys the hook copied, per container
  std::map<HWND, HWND> savedFocus;
  HHOOK hook = nullptr;
  // K-515: containers whose interface was pressed (a mouse button down on it or in it) since Gridline
  // last asked (takeDockedPress). Until a press, an interface inside a Gridline window never keeps the
  // keyboard it took on its own (PluginWindow.cpp); without this, it never kept it at all on Windows.
  std::set<HWND> pressed;
  HHOOK msgHook = nullptr;
  // The key message the hook copied last (cleared at the next one): the same message passed on to
  // the container by the view is not queued twice.
  HWND copiedFor = nullptr;
  WPARAM copiedVk = 0;
  LPARAM copiedLp = 0;
};
Keys& keys() {
  static Keys k;
  return k;
}

// A text field of an interface: a Win32 edit control, a view that keeps a text selection
// (WM_GETDLGCODE answers DLGC_HASSETSEL, as edit controls do), or a view showing the blinking text
// caret (interfaces that draw their own fields and use the system caret).
bool isTextField(HWND w) {
  if (!w) return false;
  wchar_t cls[64] = {};
  GetClassNameW(w, cls, 63);
  if (wcsstr(cls, L"Edit") != nullptr || wcsstr(cls, L"EDIT") != nullptr || wcsstr(cls, L"RichEdit") != nullptr) return true;
  DWORD_PTR code = 0;
  if (SendMessageTimeoutW(w, WM_GETDLGCODE, 0, 0, SMTO_ABORTIFHUNG, 50, &code) && (code & DLGC_HASSETSEL) != 0) return true;
  GUITHREADINFO info{};
  info.cbSize = sizeof info;
  return GetGUIThreadInfo(GetWindowThreadProcessId(w, nullptr), &info) && info.hwndCaret == w && (info.flags & GUI_CARETBLINKING) != 0;
}

// The watched container holding `w`, nullptr when none.
HWND containerOf(HWND w) {
  Keys& k = keys();
  for (HWND p = w; p; p = GetParent(p))
    if (k.queues.count(p)) return p;
  return nullptr;
}

uint32_t modsNow() {
  uint32_t m = 0;
  if (GetKeyState(VK_SHIFT) & 0x8000) m |= kKeyShift;
  if (GetKeyState(VK_CONTROL) & 0x8000) m |= kKeyCtrl;
  if (GetKeyState(VK_MENU) & 0x8000) m |= kKeyAlt;
  if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000) m |= kKeyCmd;
  return m;
}

void queueKey(std::deque<KeyEvent>& q, int usage, bool down, LPARAM lp, uint32_t mods) {
  KeyEvent e;
  e.down = down;
  e.repeat = down && (lp & (1 << 30)) != 0;
  e.code = macKeyOfHidUsage(usage);
  e.mods = mods;
  if (e.code == 0xFFFF) return;
  q.push_back(e);
  if (q.size() > 256) q.pop_front();  // nobody reads it: keep it bounded
}

LRESULT CALLBACK keyHook(int code, WPARAM vk, LPARAM lp) {
  if (code == HC_ACTION) {
    Keys& k = keys();
    HWND focus = GetFocus();
    HWND c = nullptr;
    {
      std::lock_guard<std::mutex> g(k.mu);
      k.copiedFor = nullptr;  // a new key message
      c = focus ? containerOf(focus) : nullptr;
    }
    if (c && focus != c) {  // a view of the interface has the keyboard (the container's own keys: containerProc)
      const bool text = isTextField(focus);  // asks the view: outside the lock
      const uint32_t mods = modsNow();
      const int usage = hidUsageOfWinVk(static_cast<int>(vk));
      const bool down = (lp & (1u << 31)) == 0;
      std::lock_guard<std::mutex> g(k.mu);
      auto q = k.queues.find(c);
      // J-91 / GitHub #90: the same rule as X11 (host/KeyForward.h).
      if (q != k.queues.end() && k.copies[c].copy(usage, mods, down, text, typingKeysOn())) {
        queueKey(q->second, usage, down, lp, mods);
        k.copiedFor = c;
        k.copiedVk = vk;
        k.copiedLp = lp;
      }
    }
  }
  return CallNextHookEx(nullptr, code, vk, lp);
}

// Key messages at the container itself: the view passed them on (it did not use them), or the
// container has the keyboard. Gridline's, unless the hook already copied that very message.
LRESULT CALLBACK containerProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  const bool key = msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP;
  if (key) {
    Keys& k = keys();
    std::lock_guard<std::mutex> g(k.mu);
    auto q = k.queues.find(h);
    if (q != k.queues.end()) {
      if (k.copiedFor == h && k.copiedVk == wp && k.copiedLp == lp) {
        k.copiedFor = nullptr;
      } else {
        const int usage = hidUsageOfWinVk(static_cast<int>(wp));
        const bool down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
        if (usage > 0) queueKey(q->second, usage, down, lp, modsNow());
      }
      if (msg == WM_KEYDOWN || msg == WM_KEYUP) return 0;
    }
  }
  return DefWindowProcW(h, msg, wp, lp);
}

// K-515: a mouse button pressed on a view inside a watched container marks the container pressed.
// A message hook (not a mouse hook): it sees every button message the thread takes from its queue,
// from the mouse or posted (tests post them to a hidden window: nothing on the screen, no real pointer).
bool buttonDown(UINT m) {
  return m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN || m == WM_XBUTTONDOWN || m == WM_LBUTTONDBLCLK ||
         m == WM_RBUTTONDBLCLK || m == WM_MBUTTONDBLCLK || m == WM_XBUTTONDBLCLK || m == WM_NCLBUTTONDOWN || m == WM_NCRBUTTONDOWN;
}
LRESULT CALLBACK pressHook(int code, WPARAM how, LPARAM lp) {
  const MSG* m = reinterpret_cast<const MSG*>(lp);
  if (code == HC_ACTION && how == PM_REMOVE && m && m->hwnd && buttonDown(m->message)) {
    Keys& k = keys();
    std::lock_guard<std::mutex> g(k.mu);
    if (HWND c = containerOf(m->hwnd)) k.pressed.insert(c);
  }
  return CallNextHookEx(nullptr, code, how, lp);
}

void ensureHook() {
  Keys& k = keys();
  if (!k.hook) k.hook = SetWindowsHookExW(WH_KEYBOARD, keyHook, nullptr, GetCurrentThreadId());
  if (!k.msgHook) k.msgHook = SetWindowsHookExW(WH_GETMESSAGE, pressHook, nullptr, GetCurrentThreadId());
}

}  // namespace

Window windowOfView(void* view) {
  Window w;
  if (HWND h = hwndOf(view)) w.handle = GetAncestor(h, GA_ROOT);
  return w;
}

void* createContainer(const Window& w, const layout::Rect& r) {
  if (!w.handle || !registerClass()) return nullptr;
  HWND c = CreateWindowExW(0, kContainerClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, r.x, r.y, std::max(1, r.w),
                           std::max(1, r.h), hwndOf(w.handle), nullptr, moduleInstance(), nullptr);
  if (c) watchKeys(c);
  return c;
}

void setContainerFrame(const Window&, void* container, const layout::Rect& r) {
  if (container) SetWindowPos(hwndOf(container), nullptr, r.x, r.y, std::max(1, r.w), std::max(1, r.h), SWP_NOZORDER | SWP_NOACTIVATE);
}

// 0.7.8: docked interfaces. The container sits in a clipping child window of its own, moved and
// sized to the part shown; holes are cut with a window region.
namespace {
std::map<void*, HWND>& dockedWin() {
  static std::map<void*, HWND> m;
  return m;
}
}  // namespace

void* createDockedContainer(const Window& w, const layout::Rect& full) {
  if (!w.handle || !registerClass()) return nullptr;
  HWND clip = CreateWindowExW(0, kContainerClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, full.x, full.y, std::max(1, full.w),
                              std::max(1, full.h), hwndOf(w.handle), nullptr, moduleInstance(), nullptr);
  if (!clip) return nullptr;
  HWND c = CreateWindowExW(0, kContainerClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, std::max(1, full.w), std::max(1, full.h),
                           clip, nullptr, moduleInstance(), nullptr);
  if (!c) {
    DestroyWindow(clip);
    return nullptr;
  }
  SetWindowPos(clip, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  dockedWin()[c] = clip;
  watchKeys(c);
  return c;
}

void setDockedFrame(const Window&, void* container, const layout::Rect& full, const layout::Rect& visible, const std::vector<layout::Rect>& holes) {
  auto it = dockedWin().find(container);
  if (it == dockedWin().end()) return;
  HWND clip = it->second;
  if (visible.empty()) {
    releaseKeyFocus(container);
    ShowWindow(clip, SW_HIDE);
    return;
  }
  SetWindowPos(clip, nullptr, visible.x, visible.y, std::max(1, visible.w), std::max(1, visible.h), SWP_NOZORDER | SWP_NOACTIVATE);
  SetWindowPos(hwndOf(container), nullptr, full.x - visible.x, full.y - visible.y, std::max(1, full.w), std::max(1, full.h), SWP_NOZORDER | SWP_NOACTIVATE);
  if (holes.empty()) {
    SetWindowRgn(clip, nullptr, TRUE);
  } else {
    HRGN rgn = CreateRectRgn(0, 0, visible.w, visible.h);
    for (const layout::Rect& h : holes) {
      HRGN cut = CreateRectRgn(h.x - visible.x, h.y - visible.y, h.right() - visible.x, h.bottom() - visible.y);
      CombineRgn(rgn, rgn, cut, RGN_DIFF);
      DeleteObject(cut);
    }
    SetWindowRgn(clip, rgn, TRUE);  // the window owns the region now
  }
  ShowWindow(clip, SW_SHOWNA);
}

void destroyDockedContainer(const Window&, void* container) {
  auto it = dockedWin().find(container);
  if (it == dockedWin().end()) return;
  HWND clip = it->second;
  dockedWin().erase(it);
  unwatchKeys(container);
  DestroyWindow(hwndOf(container));
  DestroyWindow(clip);
}

bool dockedHolesCut() { return true; }
bool takeDockedPress(void* container) {
  if (!container) return false;
  Keys& k = keys();
  std::lock_guard<std::mutex> g(k.mu);
  return k.pressed.erase(hwndOf(container)) > 0;
}
void releaseKeyFocus(void* container) {
  if (!container || keyFocus(container) == KeyFocus::Host) return;
  if (HWND top = GetAncestor(hwndOf(container), GA_ROOT)) SetFocus(top);
}

void containerMoved(const Window&, void*) {}

void destroyContainer(const Window&, void* container) {
  if (!container) return;
  unwatchKeys(container);
  DestroyWindow(hwndOf(container));
}

void keepAbove(const Window& child, const Window& parent, bool on) {
  if (!child.handle) return;
  SetWindowLongPtrW(hwndOf(child.handle), GWLP_HWNDPARENT, on && parent.handle ? reinterpret_cast<LONG_PTR>(parent.handle) : 0);
}

double backingScale(const Window&) { return 1.0; }  // SDL window units are pixels (per-monitor DPI aware)
long windowNumber(const Window&) { return -1; }
std::string xResources(const Window&) { return {}; }  // X11 only
bool xServerAnswers() { return false; }
void installX11SafetyHandlers() {}

bool keepThreadDpiAwareness() {
  // (DPI_AWARENESS_CONTEXT is a handle; looked up by name: user32 of Windows 10 1607 and later)
  using Get = HANDLE(WINAPI*)();
  using Set = HANDLE(WINAPI*)(HANDLE);
  using Same = BOOL(WINAPI*)(HANDLE, HANDLE);
  static const HMODULE user = GetModuleHandleW(L"user32.dll");
  static const Get get = user ? reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(user, "GetThreadDpiAwarenessContext"))) : nullptr;
  static const Set set = user ? reinterpret_cast<Set>(reinterpret_cast<void*>(GetProcAddress(user, "SetThreadDpiAwarenessContext"))) : nullptr;
  static const Same same = user ? reinterpret_cast<Same>(reinterpret_cast<void*>(GetProcAddress(user, "AreDpiAwarenessContextsEqual"))) : nullptr;
  if (!get || !set || !same) return false;
  static const HANDLE first = get();
  if (!first || same(get(), first)) return false;
  set(first);
  return true;
}
void* sideWindowOpen(const std::string&, int, int, bool) { return nullptr; }
void sideWindowResize(void*, int, int, bool) {}
bool sideWindowPump(void*, int&, int&) { return false; }
void sideWindowClose(void*) {}

PointerSize pointerSize(const Window&) {
  PointerSize r;
  const int h = GetSystemMetrics(SM_CYCURSOR);  // the cursor cell at the system DPI (32 at 100 %)
  r.arrowH = uiscale::pointerArrowHeight(uiscale::PointerSystem::Windows, h > 0 ? h : 0, 1.0);
  r.source = h > 0 ? "SM_CYCURSOR " + std::to_string(h) : std::string("Windows default");
  return r;
}
bool captureWindow(const Window&, const std::string&, const unsigned char*, int, int) { return false; }
bool captureStack(const Window&, const unsigned char*, int, int, const std::string&) { return false; }
void compositeDockedViews(const Window&, unsigned char*, int, int, int, int) {}
long windowLevel(const Window&) { return 0; }

void watchKeys(void* container) {
  if (!container) return;
  Keys& k = keys();
  std::lock_guard<std::mutex> g(k.mu);
  ensureHook();
  k.queues[hwndOf(container)];
}
void unwatchKeys(void* container) {
  Keys& k = keys();
  std::lock_guard<std::mutex> g(k.mu);
  k.queues.erase(hwndOf(container));
  k.copies.erase(hwndOf(container));
  k.savedFocus.erase(hwndOf(container));
  k.pressed.erase(hwndOf(container));
  if (k.copiedFor == hwndOf(container)) k.copiedFor = nullptr;
}
bool containerKey(void*, void*, bool) { return false; }
bool popKey(void* container, KeyEvent& e) {
  Keys& k = keys();
  std::lock_guard<std::mutex> g(k.mu);
  auto it = k.queues.find(hwndOf(container));
  if (it == k.queues.end() || it->second.empty()) return false;
  e = it->second.front();
  it->second.pop_front();
  return true;
}
KeyFocus keyFocus(void* container) {
  HWND f = GetFocus();
  if (!container || !f) return KeyFocus::Host;
  for (HWND p = f; p; p = GetParent(p))
    if (p == hwndOf(container)) return f == p ? KeyFocus::Host : isTextField(f) ? KeyFocus::PluginText : KeyFocus::Plugin;
  return KeyFocus::Host;
}
bool keyboardElsewhere() { return false; }
void saveKeyFocus(void* container) {
  HWND f = GetFocus();
  if (!container || !f || keyFocus(container) == KeyFocus::Host) return;
  Keys& k = keys();
  std::lock_guard<std::mutex> g(k.mu);
  k.savedFocus[hwndOf(container)] = f;
}
void restoreKeyFocus(void* container) {
  Keys& k = keys();
  HWND f = nullptr;
  {
    std::lock_guard<std::mutex> g(k.mu);
    auto it = k.savedFocus.find(hwndOf(container));
    if (it != k.savedFocus.end()) {
      f = it->second;
      k.savedFocus.erase(it);  // once: a later activation must not take the keyboard back again
    }
  }
  // K-268 (GitHub #46): this runs when Gridline handles the window's activation, after the click
  // that activated it has reached the plugin. That click may have opened one of the plugin's pop-up
  // menus or put the keyboard on another of its controls: moving the focus then closed the menu
  // (pop-ups close when their owner loses the keyboard), so its menus worked only in a fresh window.
  // The keyboard goes back only while nothing else has it: the window itself (or nothing) has the
  // focus, and the window is still the active one.
  if (!f || !IsWindow(f) || !IsChild(hwndOf(container), f)) return;
  const HWND top = GetAncestor(hwndOf(container), GA_ROOT);
  const HWND now = GetFocus();
  if (GetForegroundWindow() != top || (now && now != top)) return;
  SetFocus(f);
}
void* devTestKeyView(void*, int) { return nullptr; }
bool devSendKey(void*, uint16_t, bool, uint32_t, const char*) { return false; }

bool frameClockStart(const Window&) { return false; }  // vsync swap (SDL)
void frameClockFollow(const Window&) {}
void frameClockWait() {}
void frameClockStop() {}
void frameClockIdle(bool) {}
bool frameClockSleep(double) { return false; }
bool displayWaitStart(void*) { return false; }
bool displayWaitStartWayland(void*) { return false; }
bool displaySleep(double) { return false; }
void frameClockWake() {}
bool windowOnScreen(const Window&) { return true; }
void watchOnScreen(const Window&) {}
int onScreenChanges() { return 0; }
void keepAwake(bool) {}

void startDrawStats(void*) {}
DrawStats takeDrawStats() { return {}; }
void devDrag(const Window&, void*, int, int, double) {}
void devPostMouse(const Window&, int, double, double) {}
void orderAbove(const Window&, const Window&) {}
void setTakesNoKeys(const Window&, bool) {}
void raiseChild(const Window&, const Window&) {}  // an activated owned window comes to the top of its owner's windows
void devLiveResize(const Window&, double, double, int) {}
void devPerformClose(const Window&) {}
std::string devCommandW(const Window&, int) { return "no AppKit"; }

// J-116: DefWindowProc's modal size / move loop (WM_ENTERSIZEMOVE .. WM_EXITSIZEMOVE) blocks the
// event pump; SDL keeps sending RESIZED (WM_WINDOWPOSCHANGED) and EXPOSED (its 10 ms timer) then.
bool inModalSizeLoop() {
  GUITHREADINFO info{};
  info.cbSize = sizeof info;
  return GetGUIThreadInfo(GetCurrentThreadId(), &info) && (info.flags & GUI_INMOVESIZE) != 0;
}

}  // namespace gl::host::native
#endif
