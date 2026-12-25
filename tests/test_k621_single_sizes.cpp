// Gridline — K-621: the first size a host hears for a plugin in a window of its own is the size its editor has at 100 %
// (src/plugin/SingleSizes.inc), so a host that asks once and gives no other size later shows the editor whole and at
// full size. Every built-in plugin's editor is drawn in its real view under X11 and compared with that table.
// Each window is closed again, and nothing its interface kept (pictures, icons, draw lists) may stay behind.
//   gridline_tests_single_sizes --write   measures again and writes the table (after an editor changed size)
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "../third_party/imgui/imgui_internal.h"
#include "Check.h"
#include "Hermetic.h"
#include "app/App.h"
#include "core/PluginInfo.h"
#include "plugin/PluginCore.h"
#include "plugin/PluginView.h"
// Last: its macros (None, Bool, ...) are names in the headers above.
#include <X11/Xlib.h>
#undef Status  // (a member of ImTextureData)

using namespace gl;

namespace {

// The table with new rows under the comment it starts with; false: not written.
bool writeTable(const std::vector<std::string>& rows) {
  std::string text;
  std::FILE* f = std::fopen(GRIDLINE_SINGLE_SIZES, "rb");
  if (!f) return false;
  for (int c; (c = std::fgetc(f)) != EOF;) text += static_cast<char>(c);
  std::fclose(f);
  const size_t first = text.find("{\"");
  if (first == std::string::npos) return false;
  text.resize(first);
  for (const std::string& r : rows) text += r + "\n";
  f = std::fopen(GRIDLINE_SINGLE_SIZES, "wb");
  if (!f) return false;
  const bool all = std::fwrite(text.data(), 1, text.size(), f) == text.size();
  return std::fclose(f) == 0 && all;
}

long long live = 0;  // bytes the interface library holds now
// A window's context always lands on the same address, as it can by chance: what a closed window left under that address
// would be taken for the new one's.
alignas(16) unsigned char contextRoom[sizeof(ImGuiContext) + 16];
bool contextTaken = false;
void* countedAlloc(size_t size, void*) {
  if (size == sizeof(ImGuiContext) && !contextTaken) {
    contextTaken = true;
    *reinterpret_cast<size_t*>(contextRoom) = size;
    live += static_cast<long long>(size);
    return contextRoom + 16;
  }
  auto* p = static_cast<size_t*>(std::malloc(size + 16));
  if (!p) return nullptr;
  *p = size;
  live += static_cast<long long>(size);
  return reinterpret_cast<char*>(p) + 16;
}
void countedFree(void* p, void*) {
  if (!p) return;
  auto* q = reinterpret_cast<size_t*>(static_cast<char*>(p) - 16);
  live -= static_cast<long long>(*q);
  if (static_cast<void*>(q) == static_cast<void*>(contextRoom)) contextTaken = false;
  else std::free(q);
}

// Furrow's running picture (800 x 256) in a window opened `times` times at one address: is it there, and known to the
// renderer, the last time?
bool furrowPicture(Display* d, int times) {
  plugin::Instance inst(plugin::Variant::Effect, "gl.furrow");
  int w = 0, h = 0;
  inst.preferredViewSize(w, h);
  bool there = false;
  for (int n = 0; n < times; ++n) {
    const ::Window win = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, static_cast<unsigned>(w), static_cast<unsigned>(h), 0, 0, 0);
    XMapWindow(d, win);
    XSync(d, False);
    std::unique_ptr<plugin::View> view = plugin::createView(inst);
    there = false;
    if (view->attach(reinterpret_cast<void*>(static_cast<uintptr_t>(win)))) {
      for (int k = 0; k < 6; ++k) view->tick();  // (the first draw makes the context)
      for (const ImTextureData* t : contextTaken ? reinterpret_cast<ImGuiContext*>(contextRoom + 16)->UserTextures : ImVector<ImTextureData*>())
        there = there || (t->Width == 800 && t->Height == 256 && t->Status == ImTextureStatus_OK && t->TexID != ImTextureID_Invalid);
    }
    view.reset();
    XDestroyWindow(d, win);
  }
  return there;
}

}  // namespace

int main(int argc, char** argv) {
  gl::test::hermeticTestEnv("k621sizes");
  ImGui::SetAllocatorFunctions(countedAlloc, countedFree);
  const bool write = argc > 1 && std::strcmp(argv[1], "--write") == 0;
  std::vector<std::string> rows, changed;
  Display* d = XOpenDisplay(nullptr);
  if (!d) {
    std::printf("no display\n");
    return 77;
  }
  int drawn = 0, kept = 0;
  for (const PluginInfo& info : pluginCatalog()) {
    plugin::Instance inst(info.kind == PluginKind::Generator ? plugin::Variant::Instrument : plugin::Variant::Effect, info.type);
    if (!inst.single()) continue;
    int w = 0, h = 0, cw = 0, ch = 0, asks = 0;
    inst.preferredViewSize(w, h);  // what the host hears, before anything is drawn
    const ::Window win = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, static_cast<unsigned>(w), static_cast<unsigned>(h), 0, 0, 0);
    XMapWindow(d, win);
    XSync(d, False);
    const long long before = live;
    std::unique_ptr<plugin::View> view = plugin::createView(inst);
    view->requestResize = [&](int nw, int nh) {
      ++asks;
      XResizeWindow(d, win, static_cast<unsigned>(nw), static_cast<unsigned>(nh));
      XSync(d, False);
      view->setSize(nw, nh);
      return true;
    };
    const bool open = view->attach(reinterpret_cast<void*>(static_cast<uintptr_t>(win)));
    for (int k = 0; open && k < 12; ++k) view->tick();
    inst.editorContent(cw, ch);
    view.reset();
    XDestroyWindow(d, win);
    if (live != before) {
      ++kept;
      std::printf("# %s: its closed window keeps %lld bytes\n", info.name.c_str(), live - before);
    }
    if (cw <= 0 || ch <= 0) {
      expect(false, (info.name + ": its editor is drawn").c_str());
      continue;
    }
    ++drawn;
    rows.push_back("{\"" + info.type + "\", " + std::to_string(cw) + ", " + std::to_string(ch) + "},");
    if (w != cw || h != ch) changed.push_back(rows.back() + "  // " + info.name + ", was " + std::to_string(w) + ", " + std::to_string(h));
    if (write) continue;
    if (w != cw || h != ch || asks) std::printf("# %s (%s): a host hears %dx%d, the editor is %dx%d (asked %d more time(s))\n", info.name.c_str(), info.type.c_str(), w, h, cw, ch, asks);
    expect(w == cw && h == ch && asks == 0, (info.name + ": the first size a host hears is its editor's at 100 %").c_str());
  }
  if (!write) {
    expect(furrowPicture(d, 1), "Furrow's window shows its running picture");
    expect(furrowPicture(d, 2), "... and so does the one opened after it was closed");
  }
  XCloseDisplay(d);
  if (!changed.empty()) {
    std::printf("#\n# %d editor(s) of another size than src/plugin/SingleSizes.inc says:\n", static_cast<int>(changed.size()));
    for (const std::string& c : changed) std::printf("#   %s\n", c.c_str());
    if (!write) std::printf("# If that is meant, write the table again with this command, build, and commit the file with the editor:\n"
                            "#   xvfb-run -a -s \"-screen 0 2560x1700x24\" %s --write\n#\n", argv[0]);
  }
  if (write) {  // every editor or none: a table with a row missing would bring the estimate back
    const bool ok = drawn > 150 && drawn == static_cast<int>(rows.size()) && failures == 0 && writeTable(rows);
    std::printf("%s %s\n", ok ? "written:" : "NOT written:", GRIDLINE_SINGLE_SIZES);
    return ok ? 0 : 1;
  }
  expect(drawn > 150, "the built-in plugins' editors were drawn");
  expect(kept == 0, "a closed plugin window keeps nothing its interface made (each is named above)");
  return finish();
}
