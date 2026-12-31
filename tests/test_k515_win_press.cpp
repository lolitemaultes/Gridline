// Gridline: a press on an installed plugin's interface inside Gridline's own window is seen on Windows
// (native::takeDockedPress). Without it an interface there never kept the keyboard: its text fields
// lost every key to Gridline's shortcuts (the window gives the keyboard back unless the interface was
// clicked). The window is never shown and the pointer never moves: the presses are posted to it.
#include "Check.h"
#if defined(_WIN32)
#include <windows.h>
#include "host/ui/NativeView.h"

namespace native = gl::host::native;

namespace {
void pump() {
  MSG m;
  while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&m);
    DispatchMessageW(&m);
  }
}
void press(HWND h, UINT msg) {
  PostMessageW(h, msg, MK_LBUTTON, MAKELPARAM(10, 10));
  pump();
}
}  // namespace

int main() {
  HWND top = CreateWindowExW(0, L"STATIC", L"test", WS_OVERLAPPEDWINDOW, 0, 0, 640, 480, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  expect(top != nullptr, "a hidden top-level window");
  if (!top) return finish();
  const native::Window w{nullptr, top};
  void* c = native::createDockedContainer(w, gl::host::layout::Rect{20, 20, 400, 300});
  expect(c != nullptr, "a docked container");
  if (!c) return finish();
  HWND field = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE, 10, 10, 200, 24, static_cast<HWND>(c), nullptr, GetModuleHandleW(nullptr), nullptr);
  expect(field != nullptr, "a text field in the interface");
  pump();
  expect(!native::takeDockedPress(c), "no press before any click");
  press(field, WM_LBUTTONDOWN);
  expect(native::takeDockedPress(c), "a left press on the interface's text field is seen");
  expect(!native::takeDockedPress(c), "seen once (taken)");
  press(field, WM_RBUTTONDOWN);
  expect(native::takeDockedPress(c), "a right press is seen too");
  press(static_cast<HWND>(c), WM_LBUTTONDOWN);
  expect(native::takeDockedPress(c), "a press on the container itself is seen");
  press(top, WM_LBUTTONDOWN);
  expect(!native::takeDockedPress(c), "a press on Gridline's own part of the window is not the interface's");
  PostMessageW(field, WM_MOUSEMOVE, 0, MAKELPARAM(12, 12));
  pump();
  expect(!native::takeDockedPress(c), "a move is not a press");
  press(field, WM_LBUTTONDOWN);
  native::destroyDockedContainer(w, c);
  expect(!native::takeDockedPress(c), "a closed interface keeps no press");
  DestroyWindow(top);
  return finish();
}
#else
int main() {
  expect(true, "Windows only");
  return finish();
}
#endif
