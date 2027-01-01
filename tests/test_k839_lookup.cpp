// Gridline - K-839: the internet is gone (the router answers, no name server does) while a shared project
// is open. The computer asks its address servers by name, and every lookup hangs. The hub's network
// thread went on to the next address server by destroying the running ICE agent, which waits for its
// lookup, while it held the lock Hub::poll takes: the whole interface stood still for as long as the
// lookup did (9.5 to 17.6 s measured), and a running recording lost what its buffer could not hold.
// Real ICE agents (libjuice); getaddrinfo is replaced in this program: names under .invalid hang for
// kHang seconds and then fail, everything else goes to the system. No packet leaves this computer.
#include <chrono>
#include <cstdio>
#if defined(GRIDLINE_COLLAB_NET) && defined(__linux__)
#include "Check.h"  // only here: elsewhere its helpers would be unused, a warning (an error in CI)
#include <dlfcn.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <thread>
#include "collab/CollabSim.h"
#include "collab/Hub.h"
#include "collab/Link.h"

using namespace gl;
using namespace gl::collab;

namespace {
constexpr double kHang = 4.0;
std::atomic<int> gHangs{0};
double secs() {
  static const auto t0 = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}
}  // namespace

extern "C" int getaddrinfo(const char* node, const char* service, const struct addrinfo* hints, struct addrinfo** res) {
  using Fn = int (*)(const char*, const char*, const struct addrinfo*, struct addrinfo**);
  static const Fn real = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "getaddrinfo"));
  if (hints && (hints->ai_flags & AI_NUMERICHOST)) return real(node, service, hints, res);  // asks no name server
  if (node && std::strstr(node, ".invalid")) {
    ++gHangs;
    std::this_thread::sleep_for(std::chrono::milliseconds(static_cast<int>(kHang * 1000)));
    return EAI_AGAIN;
  }
  if (node && std::strstr(node, ".local-test")) {  // a name that is found, "late" ones after a second
    if (std::strstr(node, "late")) std::this_thread::sleep_for(std::chrono::seconds(1));
    return real("127.0.0.1", service, hints, res);
  }
  return real(node, service, hints, res);
}

// An address server on this computer that never answers; tells when it was first asked.
struct Silent {
  int s = -1;
  uint16_t port = 0;
  double askedAt = -1;
  Silent() {
    s = ::socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ::bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a);
    socklen_t n = sizeof a;
    ::getsockname(s, reinterpret_cast<sockaddr*>(&a), &n);
    port = ntohs(a.sin_port);
  }
  ~Silent() { ::close(s); }
  Silent(const Silent&) = delete;
  Silent& operator=(const Silent&) = delete;
  void look() {
    char b[600];
    if (askedAt < 0 && ::recv(s, b, sizeof b, MSG_DONTWAIT) > 0) askedAt = secs();
  }
};

// Found by name but silent (UDP blocked): the next server is asked 2.5 s after the first could answer.
static void silentServer(const char* first, const char* name) {
  Silent a, b;
  NetSettings ns;
  ns.stunHost = first;
  ns.stunPort = a.port;
  ns.stunBackups = {{"second.local-test", b.port}};
  ns.portMapping = false;
  ns.loopback = true;
  EndpointConfig cfg;
  cfg.tag = "silent";
  auto fabric = makeJuiceFabric(ns);
  auto ep = fabric->create(cfg);
  expect(ep != nullptr, "an agent for the silent server");
  if (!ep) return;
  ep->gather();
  double worst = 0;
  for (const double end = secs() + 8; secs() < end && b.askedAt < 0;) {
    const double t = secs();
    ep->tick();
    worst = std::max(worst, secs() - t);
    a.look();
    b.look();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  std::printf("# %s: first server asked at %.2f s, the second %.2f s later, longest tick %.3f s\n", name, a.askedAt, b.askedAt - a.askedAt, worst);
  expect(a.askedAt > 0 && b.askedAt > 0, (std::string("both servers were asked: ") + name).c_str());
  expect(b.askedAt - a.askedAt > 2.2 && b.askedAt - a.askedAt < 4.0, (std::string("a silent server is left after 2.5 s: ") + name).c_str());
}

int main() {
  silentServer("first.local-test", "a quick lookup");
  silentServer("late.local-test", "a lookup of a second");
  NetSettings ns;
  ns.stunHost = "stun-a.invalid";
  ns.stunBackups = {{"stun-b.invalid", 3478}, {"stun-c.invalid", 3478}};
  ns.portMapping = false;
  ns.loopback = true;
  sim::Clock clock;
  sim::Peer p;
  p.id = crypto::Identity::generate();
  p.doc.reset(makeEmptySong());
  p.s = Session::create(p.doc, sim::config(sim::tmpDir("k839"), p.id, "Ann", &clock));
  Profile pr;
  pr.name = "Ann";
  VersionInfo v;
  v.app = "0.8.1";
  Hub hub(makeJuiceFabric(ns), p.id, pr, v, sim::tmpDir("k839_cfg"));
  hub.setSession(p.s.get());
  const std::string id = hub.createInvite(60);
  double worst = 0;
  bool ready = false;
  for (const double end = secs() + 3 * kHang + 3; secs() < end;) {
    const double t = secs();
    hub.poll(t);
    worst = std::max(worst, secs() - t);
    ready = ready || (hub.invite(id) && hub.invite(id)->status == Hub::InviteStatus::Ready);
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
  }
  std::printf("# longest wait of the interface thread %.3f s, lookups that hung %d\n", worst, gHangs.load());
  expect(gHangs >= 3, "every address server was asked, each lookup hung");
  expect(worst < 0.5, "the interface never waits for a name lookup");
  expect(ready, "the invite code is offered meanwhile (addresses on this network)");
  hub.setSession(nullptr);
  return finish();
}
#else
int main() {
  std::puts("ok 1 - skipped: needs collaboration networking and Linux");
  return 0;
}
#endif
