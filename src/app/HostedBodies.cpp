// Gridline - window bodies any host can draw (K-112). See HostedBodies.h.
#include "HostedBodies.h"
#include <algorithm>
#include <cstdio>
#include <iterator>
#include <map>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "Widgets.h"
#include "../packs/PacksUi.h"

namespace gl {

void drawLoupeBody(App& a, float w, float h) { packs::drawLoupeBody(a, w, h); }

namespace hostbody {

namespace {
constexpr int kCount = static_cast<int>(Body::Count);
const char* gNow[kCount] = {};   // claimed this frame (by host)
const char* gLast[kCount] = {};  // claimed last frame
struct Draw {
  int body = 0;
  ObjectId owner = kNoId;
  int slot = -1, count = 0;
  char host[48] = {};  // the window it was drawn in (the first draw's)
};
constexpr int kDraws = 32;
Draw gDrawNow[kDraws], gDrawLast[kDraws];
int gDrawNowN = 0, gDrawLastN = 0;
}  // namespace

void drawn(Body b, ObjectId owner, int slot) {
  for (int i = 0; i < gDrawNowN; ++i)
    if (gDrawNow[i].body == static_cast<int>(b) && gDrawNow[i].owner == owner && gDrawNow[i].slot == slot) {
      ++gDrawNow[i].count;
      return;
    }
  if (gDrawNowN >= kDraws) return;
  Draw& d = gDrawNow[gDrawNowN++];
  d = Draw{static_cast<int>(b), owner, slot, 1, {}};
  const ImGuiWindow* w = ImGui::GetCurrentContext() ? ImGui::GetCurrentWindowRead() : nullptr;
  if (w) w = w->RootWindow;  // a child (the chain's body) reports its window
  std::snprintf(d.host, sizeof d.host, "%s", w ? ui::stableWindowName(w->Name) : "-");
}

int drawnNow(Body b, ObjectId owner, int slot, std::string* host) {
  for (int i = 0; i < gDrawNowN; ++i)
    if (gDrawNow[i].body == static_cast<int>(b) && gDrawNow[i].owner == owner && gDrawNow[i].slot == slot) {
      if (host) *host = gDrawNow[i].host;
      return gDrawNow[i].count;
    }
  if (host) host->clear();
  return 0;
}

std::string drawnReport() {
  std::string out;
  for (int i = 0; i < gDrawLastN; ++i) {
    const Draw& d = gDrawLast[i];
    out += std::string(out.empty() ? "" : "; ") + name(static_cast<Body>(d.body)) + " " + std::to_string(static_cast<unsigned long long>(d.owner)) +
           "/" + std::to_string(d.slot) + " x" + std::to_string(d.count) + " @" + d.host;
  }
  return out;
}

const char* name(Body b) {
  switch (b) {
    case Body::ChannelSettings: return "channel settings";
    case Body::EffectEditor: return "effect editor";
    case Body::MasterChain: return "master chain";
    case Body::Loupe: return "Loupe";
    case Body::ClipEditor: return "Audio clip";
    default: return "";
  }
}

void claim(Body b, const char* host) {
  const int k = static_cast<int>(b);
  if (k >= 0 && k < kCount) gNow[k] = host && *host ? host : "host";
}

bool claimed(Body b) {
  const int k = static_cast<int>(b);
  return k >= 0 && k < kCount && (gLast[k] != nullptr || gNow[k] != nullptr);
}

const char* claimedBy(Body b) {
  const int k = static_cast<int>(b);
  if (k < 0 || k >= kCount) return "";
  return gNow[k] ? gNow[k] : gLast[k] ? gLast[k] : "";
}

void frameBegin() {
  // K-615: a host can hold several Gridline windows, each with its own Device chain: a window's claims
  // are its own (told apart by its Dear ImGui context, which outlives its frames).
  struct Claims {
    const char* last[kCount] = {};
    const char* now[kCount] = {};
  };
  static std::map<const ImGuiContext*, Claims> all;
  static const ImGuiContext* window = nullptr;
  if (const ImGuiContext* c = ImGui::GetCurrentContext(); c != window) {
    if (window) {
      Claims& was = all[window];
      std::copy(std::begin(gLast), std::end(gLast), was.last), std::copy(std::begin(gNow), std::end(gNow), was.now);
      const Claims& own = all[c];
      std::copy(std::begin(own.last), std::end(own.last), gLast), std::copy(std::begin(own.now), std::end(own.now), gNow);
    }
    window = c;
  }
  for (int k = 0; k < kCount; ++k) {
    gLast[k] = gNow[k];
    gNow[k] = nullptr;
  }
  for (int i = 0; i < gDrawNowN; ++i) gDrawLast[i] = gDrawNow[i];
  gDrawLastN = gDrawNowN;
  gDrawNowN = 0;
}

}  // namespace hostbody
}  // namespace gl
