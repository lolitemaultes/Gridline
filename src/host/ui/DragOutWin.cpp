// Gridline - K-559: the source side of a file drag on Windows (app/DragOut.h).
//
// Windows carries out a file drag inside one call (DoDragDrop) that returns when the drag is over. It starts only once the
// pointer is over a window that takes files and is not Gridline's, and ends by itself, nothing dropped, as soon as the
// pointer is over Gridline again: Gridline's own drag, held meanwhile, goes on there. Only a copy is offered.
#if defined(_WIN32)
#include <windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <atomic>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "../../app/DragOut.h"
#include "../../core/ExternalDrop.h"

namespace gl::dragout {
namespace {

constexpr DWORD kWriteMs = 3000;  // files still being written when the button is let go: no longer than this

using IsOurs = bool (*)(void*);

std::wstring widen(const std::string& s) {
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0');
  if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  for (wchar_t& c : w)
    if (c == L'/') c = L'\\';
  return w;
}

// The window under the pointer. A plugin's interface docked inside Gridline's window is a child window of it that takes
// drags itself; one that takes none is Gridline's place, as before.
Source::Over under(POINT at, IsOurs isOurs) {
  for (HWND w = WindowFromPoint(at); w; w = GetAncestor(w, GA_PARENT)) {
    if (w == GetDesktopWindow()) break;
    if (isOurs(static_cast<void*>(w))) return Source::Over::Gridline;
    const bool takes = GetPropW(w, L"OleDropTargetInterface") != nullptr || (GetWindowLongPtrW(w, GWL_EXSTYLE) & WS_EX_ACCEPTFILES) != 0;
    if (takes) return IsHungAppWindow(w) ? Source::Over::Nothing : Source::Over::Target;  // (a program that hangs is not asked)
  }
  return Source::Over::Nothing;
}

class Formats final : public IEnumFORMATETC {
 public:
  explicit Formats(ULONG at) : at_(at) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
    *out = id == IID_IUnknown || id == IID_IEnumFORMATETC ? static_cast<IEnumFORMATETC*>(this) : nullptr;
    if (!*out) return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG r = --refs_;
    if (r == 0) delete this;
    return r;
  }
  HRESULT STDMETHODCALLTYPE Next(ULONG n, FORMATETC* out, ULONG* got) override {
    ULONG k = 0;
    if (n > 0 && at_ == 0) out[0] = FORMATETC{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL}, k = 1, at_ = 1;
    if (got) *got = k;
    return k == n ? S_OK : S_FALSE;
  }
  HRESULT STDMETHODCALLTYPE Skip(ULONG n) override {
    at_ += n;
    return at_ <= 1 ? S_OK : S_FALSE;
  }
  HRESULT STDMETHODCALLTYPE Reset() override {
    at_ = 0;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE Clone(IEnumFORMATETC** out) override {
    *out = new Formats(at_);
    return S_OK;
  }

 private:
  virtual ~Formats() = default;
  std::atomic<ULONG> refs_{1};
  ULONG at_;
};

// The list of files, as Explorer gives it (CF_HDROP).
class Files final : public IDataObject {
 public:
  explicit Files(const std::vector<std::string>& files) {
    for (const std::string& f : files) list_ += widen(f) + L'\0';
    list_ += L'\0';
  }
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
    *out = id == IID_IUnknown || id == IID_IDataObject ? static_cast<IDataObject*>(this) : nullptr;
    if (!*out) return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG r = --refs_;
    if (r == 0) delete this;
    return r;
  }
  HRESULT STDMETHODCALLTYPE GetData(FORMATETC* f, STGMEDIUM* m) override {
    if (QueryGetData(f) != S_OK) return DV_E_FORMATETC;
    const size_t bytes = sizeof(DROPFILES) + list_.size() * sizeof(wchar_t);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    void* p = h ? GlobalLock(h) : nullptr;
    if (!p) {
      if (h) GlobalFree(h);
      return E_OUTOFMEMORY;
    }
    DROPFILES head{};
    head.pFiles = sizeof(DROPFILES);
    head.fWide = TRUE;
    std::memcpy(p, &head, sizeof head);
    std::memcpy(static_cast<char*>(p) + sizeof head, list_.data(), list_.size() * sizeof(wchar_t));
    GlobalUnlock(h);
    *m = STGMEDIUM{};
    m->tymed = TYMED_HGLOBAL;
    m->hGlobal = h;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override { return DV_E_FORMATETC; }
  HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* f) override {
    return f && f->cfFormat == CF_HDROP && f->dwAspect == DVASPECT_CONTENT && (f->tymed & TYMED_HGLOBAL) ? S_OK : DV_E_FORMATETC;
  }
  HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override {
    out->ptd = nullptr;
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }  // ("move done" too: refused)
  HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD direction, IEnumFORMATETC** out) override {
    *out = direction == DATADIR_GET ? new Formats(0) : nullptr;
    return *out ? S_OK : E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return OLE_E_ADVISENOTSUPPORTED; }
  HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
  HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }

 private:
  virtual ~Files() = default;
  std::atomic<ULONG> refs_{1};
  std::wstring list_;
};

class Drag final : public IDropSource {
 public:
  Drag(IsOurs isOurs, Write write) : isOurs_(isOurs), write_(write) {}
  bool back = false, escaped = false;  // ended over Gridline with the button held; by Escape

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
    *out = id == IID_IUnknown || id == IID_IDropSource ? static_cast<IDropSource*>(this) : nullptr;
    if (!*out) return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG r = --refs_;
    if (r == 0) delete this;
    return r;
  }
  HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD keys) override {
    if (escape || (keys & MK_RBUTTON)) {
      escaped = true;
      return DRAGDROP_S_CANCEL;
    }
    POINT at{};
    GetCursorPos(&at);
    const Source::Over o = under(at, isOurs_);
    if (o == Source::Over::Gridline) {  // Gridline's own drag goes on, or its release is Gridline's
      back = true;
      return DRAGDROP_S_CANCEL;
    }
    if (keys & MK_LBUTTON) return S_OK;
    const Ready ready = write_ ? write_() : nullptr;  // (only now: a drag that is cancelled writes nothing)
    for (const ULONGLONG t = GetTickCount64(); ready && *ready == 0 && GetTickCount64() - t < kWriteMs;) Sleep(5);
    return ready && *ready <= 0 ? DRAGDROP_S_CANCEL : DRAGDROP_S_DROP;
  }
  HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }

 private:
  virtual ~Drag() = default;
  IsOurs isOurs_;
  Write write_;
  std::atomic<ULONG> refs_{1};
};

class WinSource final : public Source {
 public:
  explicit WinSource(IsOurs isOurs) : isOurs_(isOurs), ole_(SUCCEEDED(OleInitialize(nullptr))) {}
  ~WinSource() override {
    if (ole_) OleUninitialize();
  }
  Over hover(const std::vector<std::string>& files, bool& buttonDown, Write write) override {
    accepted_ = escaped_ = false;
    POINT at{};
    GetCursorPos(&at);
    const int button = GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
    buttonDown = (GetAsyncKeyState(button) & 0x8000) != 0;
    const Over o = under(at, isOurs_);
    if (!ole_ || o != Over::Target || !buttonDown) return o;
    auto* data = new Files(files);
    auto* drag = new Drag(isOurs_, write);
    if (const HWND w = GetCapture()) pressed_ = w;  // SDL holds the pointer while the button is down
    else pressed_ = GetActiveWindow();
    took_ = true;
    ReleaseCapture();
    DWORD effect = DROPEFFECT_NONE;
    xdrop::setOwnDrag(true);
    const HRESULT r = DoDragDrop(data, drag, DROPEFFECT_COPY, &effect);
    xdrop::setOwnDrag(false);
    const bool back = drag->back;
    escaped_ = drag->escaped;
    drag->Release();
    data->Release();
    accepted_ = r == DRAGDROP_S_DROP && effect == DROPEFFECT_COPY;
    buttonDown = (GetAsyncKeyState(button) & 0x8000) != 0;
    if (back) return Over::Gridline;
    if (!escaped_) buttonDown = false;  // dropped, or let go where nothing takes it
    return Over::Target;
  }
  bool accepted() const override { return accepted_; }
  bool escaped() const override { return escaped_; }
  void drop() override {}  // (DoDragDrop has)
  void cancel() override {}
  bool tookPointer() override { return std::exchange(took_, false); }
  bool held() const override { return (GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0; }
  void letGo() override {
    POINT at{};
    GetCursorPos(&at);
    if (!IsWindow(pressed_)) return;
    ScreenToClient(pressed_, &at);
    PostMessageW(pressed_, WM_LBUTTONUP, 0, MAKELPARAM(at.x, at.y));
  }

 private:
  IsOurs isOurs_;
  HWND pressed_ = nullptr;  // the window the drag began in
  bool ole_ = false, accepted_ = false, escaped_ = false, took_ = false;
};

}  // namespace

std::unique_ptr<Source> makeWinSource(bool (*isOurs)(void*)) { return std::make_unique<WinSource>(isOurs); }

}  // namespace gl::dragout
#endif
