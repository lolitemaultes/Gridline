// Development harness: launches the CEF helper against real shared memory and
// a test page, then verifies OSR frames and captured audio.
//
// Usage: GridlineWebHelperHarness <path-to-helper> [--media] [--rate=N] [--lldb] [--log]

#include "Ipc.h"
#include "Protocol.h"
#include "SharedAudio.h"
#include "SharedVideo.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace gl::web;

namespace
{
std::string writeTestPage (bool withAudio, bool withYouTubeFrame)
{
    const std::string path = "/tmp/glwb-harness-page.html";
    std::ofstream out (path);
    out << R"PAGE(<!doctype html>
<html><body style="margin:0;background:#101820;height:5000px">
<canvas id="c" width="800" height="600"></canvas>
<button id="fake-consent" onclick="document.title='CONSENT REJECTED'; this.remove()">Reject all</button>
<script>
setTimeout(function () {
  var status = {};
  function update() {
    if (status.gtm && status.ctrl)
      document.title = 'AD gtm=' + status.gtm + ' ctrl=' + status.ctrl;
  }
  function probe(name, url) {
    var el = document.createElement('script');
    el.src = url;
    el.onload = function () { status[name] = 'load'; update(); };
    el.onerror = function () { status[name] = 'error'; update(); };
    document.head.appendChild(el);
  }
  probe('gtm', 'https://www.googletagmanager.com/gtm.js?id=GTM-TEST');
  probe('ctrl', 'https://code.jquery.com/jquery-3.7.1.min.js');
}, 3000);
window.addEventListener('wheel', e => {
  document.title = 'WHEEL d=' + e.deltaY.toFixed(1) + ' y=' + window.scrollY.toFixed(1);
}, {passive: true});
window.addEventListener('mousedown', e => {
  document.title = 'MDOWN ' + e.clientX + ',' + e.clientY;
});
window.addEventListener('mousemove', e => {
  if (e.buttons) document.title = 'DRAG ' + e.clientX + ',' + e.clientY;
});
window.addEventListener('mouseup', e => {
  document.title = 'MUP ' + e.clientX + ',' + e.clientY;
});
window.addEventListener('click', e => {
  document.title = 'CLICK ' + e.clientX + ',' + e.clientY;
});
window.addEventListener('resize', () => {
  document.title = 'RESIZE dpr=' + window.devicePixelRatio + ' w=' + window.innerWidth;
});
const c = document.getElementById('c');
const g = c.getContext('2d');
let t = 0;
function draw() {
  t += 0.02;
  g.fillStyle = 'hsl(' + ((t * 40) % 360) + ',70%,35%)';
  g.fillRect(0, 0, 800, 600);
  g.fillStyle = 'white';
  g.font = '48px sans-serif';
  g.fillText("Gridline", 60, 100);
  g.fillText('t=' + t.toFixed(1), 60, 170);
  requestAnimationFrame(draw);
}
draw();
)PAGE";
    if (withAudio)
    {
        out << R"(
const ac = new AudioContext();
const o = ac.createOscillator();
const gain = ac.createGain();
gain.gain.value = 0.2;
o.frequency.value = 440;
o.connect(gain).connect(ac.destination);
o.start();
ac.resume();
)";
    }
    out << "</script>";
    if (withYouTubeFrame)
        out << "<iframe width=\"320\" height=\"180\" src=\"https://www.youtube.com/embed/jNQXAC9IVRw\"></iframe>";
    out << "</body></html>\n";
    return "file://" + path;
}

void appendArgs (std::vector<std::string>& storage, std::vector<char*>& result)
{
    result.clear();
    for (auto& s : storage)
        result.push_back (s.data());
    result.push_back (nullptr);
}
} // namespace

int main (int argc, char* argv[])
{
    if (argc < 2)
    {
        std::printf ("usage: %s <helper-executable> [--media] [--rate=N] [--lldb] [--log]\n", argv[0]);
        return 2;
    }

    const std::string helper = argv[1];
    bool media = false;
    bool useLldb = false;
    bool cefLog = false;
    double rate = 48000.0;
    int wheelDelta = 0;
    bool clickTest = false;
    bool tabsTest = false;
    bool youtubeFrame = false;
    double zoomLevel = 999.0;
    std::string urlOverride;
    std::string cacheOverride;
    std::vector<std::string> extraCefArgs;

    for (int i = 2; i < argc; ++i)
    {
        if (std::strcmp (argv[i], "--media") == 0) media = true;
        if (std::strcmp (argv[i], "--lldb") == 0) useLldb = true;
        if (std::strcmp (argv[i], "--log") == 0) cefLog = true;
        if (std::strncmp (argv[i], "--rate=", 7) == 0) rate = std::atof (argv[i] + 7);
        if (std::strncmp (argv[i], "--wheel=", 8) == 0) wheelDelta = std::atoi (argv[i] + 8);
        if (std::strcmp (argv[i], "--click") == 0) clickTest = true;
        if (std::strcmp (argv[i], "--tabs") == 0) tabsTest = true;
        if (std::strcmp (argv[i], "--yt-frame") == 0) youtubeFrame = true;
        if (std::strncmp (argv[i], "--zoom=", 7) == 0) zoomLevel = std::atof (argv[i] + 7);
        if (std::strncmp (argv[i], "--url=", 6) == 0) urlOverride = argv[i] + 6;
        if (std::strncmp (argv[i], "--cache=", 8) == 0) cacheOverride = argv[i] + 8;
        if (std::strncmp (argv[i], "--cef=", 6) == 0) extraCefArgs.push_back (argv[i] + 6);
    }

    SharedAudioBuffer audio;
    SharedVideoBuffer video;
    if (! audio.create() || ! video.create())
    {
        std::printf ("shared memory creation failed\n");
        return 1;
    }
    audio.setTargetSampleRate (rate);

    const std::string socketPath = "/tmp/glwb-harness-" + std::to_string (getpid()) + ".sock";
    IpcChannel ipc;
    if (! ipc.listen (socketPath))
    {
        std::printf ("socket listen failed\n");
        return 1;
    }

    const std::string url = urlOverride.empty() ? writeTestPage (media, youtubeFrame) : urlOverride;
    const std::string cache = cacheOverride.empty()
                                  ? "/tmp/glwb-harness-cache-" + std::to_string (getpid())
                                  : cacheOverride;
    ::mkdir (cache.c_str(), 0700);

    std::vector<std::string> argsStorage;
    if (useLldb)
    {
        const std::string scriptPath = "/tmp/glwb-harness-lldb-" + std::to_string (getpid()) + ".cmds";
        std::ofstream script (scriptPath);
        script << "run\n"
               << "bt\n"
               << "register read\n"
               << "memory read -f s -s 8 -c 48 $sp\n"
               << "memory read -f s $x0\n"
               << "po (id)$x15\n"
               << "po (id)[NSBundle mainBundle]\n"
               << "po (id)[[NSBundle mainBundle] bundleIdentifier]\n"
               << "quit\n";
        argsStorage = { "/usr/bin/lldb", "--batch", "-s", scriptPath, "--" };
    }
    argsStorage.push_back (helper);
    argsStorage.push_back ("--socket=" + socketPath);
    argsStorage.push_back ("--audio-shm=" + audio.name());
    argsStorage.push_back ("--video-shm=" + video.name());
    argsStorage.push_back ("--cache=" + cache);
    argsStorage.push_back ("--width=800");
    argsStorage.push_back ("--height=600");
    argsStorage.push_back ("--scale=2");
    argsStorage.push_back ("--url=" + url);
    for (auto& extra : extraCefArgs)
        argsStorage.push_back (extra);
    if (cefLog)
    {
        argsStorage.push_back ("--enable-logging=stderr");
        argsStorage.push_back ("--v=1");
    }

    std::vector<char*> args;
    appendArgs (argsStorage, args);

    std::printf ("spawning: %s\n", helper.c_str());
    const pid_t child = ::fork();
    if (child == 0)
    {
        ::execv (args[0], args.data());
        std::perror ("execv");
        ::_exit (127);
    }

    if (! ipc.accept (15000))
    {
        std::printf ("helper did not connect\n");
        ::kill (child, SIGKILL);
        ::waitpid (child, nullptr, 0);
        return 1;
    }

    std::atomic<bool> running { true };
    std::atomic<bool> closeSent { false };
    std::thread reader ([&]
    {
        while (running.load())
        {
            std::uint16_t type = 0;
            std::vector<std::uint8_t> payload;
            if (! ipc.receive (type, payload))
                break;

            switch ((proto::Type) type)
            {
                case proto::Type::Ready:
                    std::printf ("[helper] ready\n");
                    break;
                case proto::Type::UrlChanged:
                {
                    proto::UrlChangedMsg message {};
                    if (payload.size() >= sizeof (message))
                    {
                        std::memcpy (&message, payload.data(), sizeof (message));
                        std::printf ("[helper] url: %s\n", message.url);
                    }
                    break;
                }
                case proto::Type::TitleChanged:
                {
                    proto::TitleChangedMsg message {};
                    if (payload.size() >= sizeof (message))
                    {
                        std::memcpy (&message, payload.data(), sizeof (message));
                        std::printf ("[helper] title: %s\n", message.title);
                    }
                    break;
                }
                case proto::Type::LoadingState:
                {
                    proto::LoadingStateMsg message {};
                    if (payload.size() >= sizeof (message))
                        std::printf ("[helper] loading=%d back=%d fwd=%d\n",
                                     message.isLoading, message.canGoBack, message.canGoForward);
                    break;
                }
                case proto::Type::MediaUrlChanged:
                {
                    proto::MediaUrlChangedMsg message {};
                    if (payload.size() >= sizeof (message))
                    {
                        std::memcpy (&message, payload.data(), sizeof (message));
                        std::printf ("[helper] media: %s\n", message.url);
                    }
                    break;
                }
                case proto::Type::TabList:
                {
                    proto::TabListMsg message {};
                    if (payload.size() >= sizeof (message))
                    {
                        std::memcpy (&message, payload.data(), sizeof (message));
                        std::printf ("[helper] tablist active=%d count=%d ids=", message.activeId, message.count);
                        for (int i = 0; i < message.count; ++i)
                            std::printf ("%d,", message.ids[i]);
                        std::printf ("\n");

                        if (tabsTest && message.count >= 2 && ! closeSent.exchange (true))
                        {
                            proto::CloseTabMsg close { message.activeId };
                            std::printf ("[harness] closing tab %d (sent=%d)\n", message.activeId,
                                         ipc.send ((std::uint16_t) proto::Type::CloseTab, &close, sizeof (close)));
                        }
                    }
                    break;
                }
                case proto::Type::TabState:
                {
                    proto::TabStateMsg message {};
                    if (payload.size() >= sizeof (message))
                    {
                        std::memcpy (&message, payload.data(), sizeof (message));
                        std::printf ("[helper] tabstate id=%d load=%d title='%s' url='%s'\n",
                                     message.tab.id, message.tab.loading, message.tab.title,
                                     message.tab.url);
                    }
                    break;
                }
                default:
                    break;
            }
        }
    });

    {
        proto::HelloMsg hello { proto::kVersion, 0 };
        ipc.send ((std::uint16_t) proto::Type::Hello, &hello, sizeof (hello));
        proto::SetViewSizeMsg size { 800, 600, 2.0f };
        ipc.send ((std::uint16_t) proto::Type::SetViewSize, &size, sizeof (size));
    }

    // Consume the audio ring in real time and measure the captured signal.
    std::atomic<bool> audioRunning { media };
    std::atomic<double> measuredRms { 0.0 };
    std::atomic<double> measuredFrequency { 0.0 };
    std::thread audioThread ([&]
    {
        if (! media)
            return;

        AudioRingConsumer consumer (*audio.get());
        const int framesPerTick = (int) (rate / 100.0); // 10 ms
        std::vector<float> left ((std::size_t) framesPerTick);
        std::vector<float> right ((std::size_t) framesPerTick);

        double sumSquares = 0.0;
        long long samples = 0;
        long long positiveCrossings = 0;
        float previous = 0.0f;
        bool signalStarted = false;

        while (audioRunning.load())
        {
            consumer.pull (left.data(), right.data(), framesPerTick);
            for (int i = 0; i < framesPerTick; ++i)
            {
                const float mono = 0.5f * (left[(std::size_t) i] + right[(std::size_t) i]);

                if (! signalStarted)
                {
                    if (std::abs (mono) > 0.001f)
                        signalStarted = true;
                    else
                        continue;
                }

                sumSquares += (double) mono * mono;
                ++samples;
                if (previous < 0.0f && mono >= 0.0f)
                    ++positiveCrossings;
                previous = mono;
            }
            std::this_thread::sleep_for (std::chrono::milliseconds (10));
        }

        measuredRms.store (samples > 0 ? std::sqrt (sumSquares / (double) samples) : 0.0);
        measuredFrequency.store (samples > 0
                                     ? (double) positiveCrossings * rate / (double) samples
                                     : 0.0);
    });

    std::this_thread::sleep_for (std::chrono::seconds (3));

    if (zoomLevel < 900.0)
    {
        proto::SetZoomMsg zoom { zoomLevel };
        std::printf ("zoom sent=%d\n", ipc.send ((std::uint16_t) proto::Type::SetZoom, &zoom, sizeof (zoom)));
        std::this_thread::sleep_for (std::chrono::milliseconds (500));
    }

    if (wheelDelta != 0 || clickTest)
    {
        proto::FocusMsg focus { 1, {} };
        std::printf ("focus sent=%d\n", ipc.send ((std::uint16_t) proto::Type::Focus, &focus, sizeof (focus)));
        std::this_thread::sleep_for (std::chrono::milliseconds (150));

        proto::MouseMoveMsg move { 400.0f, 300.0f, 0 };
        std::printf ("move sent=%d\n", ipc.send ((std::uint16_t) proto::Type::MouseMove, &move, sizeof (move)));
        std::this_thread::sleep_for (std::chrono::milliseconds (150));
    }

    if (tabsTest)
    {
        proto::NewTabMsg message {};
        proto::copyString (message.url, sizeof (message.url), url);
        std::printf ("[harness] new tab sent=%d\n",
                     ipc.send ((std::uint16_t) proto::Type::NewTab, &message, sizeof (message)));
    }

    if (clickTest)
    {
        proto::MouseButtonMsg down { 400.0f, 300.0f, 1 << 4, 0, 0, 1, {} };
        std::printf ("down sent=%d\n", ipc.send ((std::uint16_t) proto::Type::MouseButton, &down, sizeof (down)));
        std::this_thread::sleep_for (std::chrono::milliseconds (80));
        proto::MouseButtonMsg up { 400.0f, 300.0f, 0, 0, 1, 1, {} };
        std::printf ("up sent=%d\n", ipc.send ((std::uint16_t) proto::Type::MouseButton, &up, sizeof (up)));

        std::this_thread::sleep_for (std::chrono::milliseconds (500));
        proto::MouseButtonMsg ddown { 400.0f, 300.0f, 1 << 4, 0, 0, 1, {} };
        std::printf ("ddown sent=%d\n", ipc.send ((std::uint16_t) proto::Type::MouseButton, &ddown, sizeof (ddown)));
        std::this_thread::sleep_for (std::chrono::milliseconds (80));
        for (int i = 1; i <= 5; ++i) {
            proto::MouseMoveMsg mm { 400.0f, 300.0f - i * 20.0f, 1u << 4 };
            std::printf ("dragmove sent=%d\n", ipc.send ((std::uint16_t) proto::Type::MouseMove, &mm, sizeof (mm)));
            std::this_thread::sleep_for (std::chrono::milliseconds (50));
        }
        proto::MouseButtonMsg dup { 400.0f, 200.0f, 0, 0, 1, 1, {} };
        std::printf ("dup sent=%d\n", ipc.send ((std::uint16_t) proto::Type::MouseButton, &dup, sizeof (dup)));
    }
    else if (wheelDelta != 0)
    {
        proto::MouseWheelMsg wheel { 400.0f, 300.0f, 0, 0, wheelDelta };
        std::printf ("wheel sent=%d\n", ipc.send ((std::uint16_t) proto::Type::MouseWheel, &wheel, sizeof (wheel)));
    }

    std::this_thread::sleep_for (std::chrono::seconds (5));
    audioRunning.store (false);
    if (audioThread.joinable())
        audioThread.join();

    SharedVideoHeader& vh = video.get()->header;
    SharedAudioHeader& ah = audio.get()->header;
    const auto sequence = atomicLoadAcquire (vh.sequence);
    const auto framesWritten = atomicLoadAcquire (ah.framesWritten);
    const auto dropped = atomicLoadAcquire (ah.droppedFrames);

    std::printf ("frames=%u audioFrames=%llu dropped=%llu rms=%.4f freq=%.1fHz\n",
                 sequence,
                 (unsigned long long) framesWritten,
                 (unsigned long long) dropped,
                 measuredRms.load(),
                 measuredFrequency.load());

    ipc.send ((std::uint16_t) proto::Type::Shutdown, nullptr, 0);

    bool exited = false;
    for (int i = 0; i < 300; ++i)
    {
        int status = 0;
        if (::waitpid (child, &status, WNOHANG) == child)
        {
            exited = true;
            std::printf ("helper exited, status=%d\n", status);
            break;
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (20));
    }

    ipc.shutdown();
    running.store (false);
    if (reader.joinable())
        reader.join();

    if (! exited)
    {
        std::printf ("helper did not exit, killing\n");
        ::kill (child, SIGKILL);
        ::waitpid (child, nullptr, 0);
    }

    const double frequency = measuredFrequency.load();
    const bool audioOk = ! media || (measuredRms.load() > 0.02
                                    && frequency > 400.0 && frequency < 480.0);
    const bool ok = sequence > 5 && audioOk;
    std::printf ("RESULT: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
