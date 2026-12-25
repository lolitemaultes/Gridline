// Gridline - K-560: the Score in the Gridline plugin's own window, as a host opens it (X11).
//   test_k560_plugin <Gridline.clap or .vst3> <song.gridline.json> <channel id> <picture.ppm>
// The bundle is loaded by Gridline's plugin host with its editor in a real window; a real press of Ctrl+Shift+F8, which the
// driver's settings give to the Score, opens it; the window's picture is written. GRIDLINE_ASSETS names the assets folder, so the driver
// (k560_plugin_app.py) runs it with the music font, without it and with a damaged one.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include "core/PluginInfo.h"
#include "engine/Generators.h"
#include "host/Backend.h"
#include "host/HostedPlugins.h"
#include "host/PluginScan.h"
#include "host/vst3/Vst3Editor.h"
// Xlib last: its macros would clash with Gridline's names.
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

using namespace gl;

namespace {

int fail(const char* what) {
  std::printf("not ok - %s\n", what);
  return 1;
}

Window childOf(Display* d, Window w) {
  Window root = 0, parent = 0, *kids = nullptr;
  unsigned n = 0;
  Window out = 0;
  if (XQueryTree(d, w, &root, &parent, &kids, &n) && n > 0) out = kids[0];
  if (kids) XFree(kids);
  return out;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 5) return fail("arguments");
  constexpr int W = 1280, H = 800;
  const std::string bundle = argv[1], ext = std::filesystem::path(bundle).extension().string();
  const std::string format = ext == ".clap" ? "clap" : "vst3";
  std::ifstream in(argv[2], std::ios::binary);
  std::stringstream text;
  text << in.rdbuf();
  const host::ScanResult r = host::findFormat(format)->scanInProcess(bundle);
  if (!r.ok || r.classes.empty()) return fail("the plugin is scanned");
  host::registerScanResult(r);
  std::string type;
  for (const auto& c : r.classes)
    if (type.empty() && c.instrument) type = format + ":" + c.uid;
  if (type.empty()) return fail("the instrument is found");
  const std::string state = "{\"format\":\"gridline-plugin\",\"version\":1,\"project\":" + text.str() +
                            ",\"settings\":{\"followHost\":true,\"midiMode\":0,\"mode\":0,\"pattern\":1,\"channel\":" + argv[3] + "}}";
  std::unique_ptr<Generator> gen = createGenerator(type);
  PluginState st = defaultPluginState(type);
  st.data = format == "clap" ? "clap1:" + host::base64Encode(state) : "vst3s1:" + host::base64Encode(state) + ":";
  if (!gen) return fail("the plugin loads");
  gen->prepareHost(st, 48000.0);
  host::HostedInstance* hi = host::hostedInstance(gen.get());
  if (!hi || !hi->backend()->hasEditor()) return fail("the plugin has an editor");
  Display* d = XOpenDisplay(nullptr);
  if (!d) return fail("a display");
  const Window top = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, W, H, 0, 0, 0);
  XMapWindow(d, top);
  XSync(d, False);
  host::Backend* b = hi->backend();
  std::unique_ptr<host::Editor> e = b->createEditor();
  if (!e) return fail("the editor is made");
  e->requestResize = [](int, int) { return true; };
  if (!e->attach(reinterpret_cast<void*>(static_cast<uintptr_t>(top)))) return fail("the editor opens");
  e->setSize(W, H);
  const auto frames = [&](int n) {
    for (int k = 0; k < n; ++k) {
      vst3::runLoop()->pump();  // (the timers of a VST3 plugin)
      e->idle(), b->idle();
      std::this_thread::sleep_for(std::chrono::milliseconds(20));  // (the plugin draws by a timer)
    }
  };
  frames(20);
  const Window view = childOf(d, top);
  if (!view) return fail("the editor has its window");
  const auto key = [&](KeySym sym, unsigned mods) {
    XEvent ev{};
    ev.xkey.display = d, ev.xkey.window = view, ev.xkey.root = DefaultRootWindow(d), ev.xkey.same_screen = True;
    ev.xkey.keycode = XKeysymToKeycode(d, sym), ev.xkey.state = mods;
    for (int t : {KeyPress, KeyRelease}) {
      ev.type = t;
      XSendEvent(d, view, False, NoEventMask, &ev);
      XSync(d, False);
      frames(2);
    }
  };
  key(XK_F8, ControlMask | ShiftMask);
  frames(40);
  XImage* img = XGetImage(d, view, 0, 0, W, H, AllPlanes, ZPixmap);
  if (!img) return fail("the picture is read");
  std::ofstream out(argv[4], std::ios::binary);
  out << "P6\n" << W << " " << H << "\n255\n";
  for (int y = 0; y < H; ++y)
    for (int x = 0; x < W; ++x) {
      const unsigned long p = XGetPixel(img, x, y);
      for (int s : {16, 8, 0}) out.put(static_cast<char>((p >> s) & 255));
    }
  out.close();
  XDestroyImage(img);
  e.reset();
  gen.reset();
  XDestroyWindow(d, top);
  XCloseDisplay(d);
  std::printf("ok - opened, drawn and closed\n");
  return 0;
}
