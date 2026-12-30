# Web Browser panel

A real Chromium page inside Gridline, as a dockable panel: browse sample sites or
YouTube, hear the page through Gridline's output, watch the live BPM / key, and
download or record what plays into a samples folder.

This is the BrowserVST3 engine ported into Gridline: the CEF helper process and
the shared-memory transport are reused, the JUCE plugin shell and editor are
replaced by Gridline's panel (Dear ImGui).

## How it fits together

```
┌──────────────────────────── Gridline (one process) ────────────────────────────┐
│                                                                                │
│  Web Browser panel (src/webbrowser/WebBrowserUi.cpp, ImGui)                    │
│    ├─ tab strip / toolbar / bookmarks / page (an OpenGL texture)                │
│    └─ bottom band: BPM / key, Download, Record, sample list                     │
│                                                                                │
│  WebBrowserHost  ── Unix socket IPC (common/Ipc, common/Protocol) ──┐           │
│    ├─ shared audio ring  (common/SharedAudio)                       │           │
│    ├─ shared video frame (common/SharedVideo)                       │           │
│    └─ CEF helper process manager                                    │           │
│                                                                    │           │
│  WebAudio: the ring pulled in the audio callback (main.cpp),       │           │
│    mixed into the output, tapped for BPM / key and the recorder    │           │
└────────────────────────────────────────────────────────────────────┼───────────┘
                                                                     ▼
                                    ┌─────────────── GridlineWebHelper.app ───────────────┐
                                    │  CEF browser process (helper/)                      │
                                    │    ├─ CefRenderHandler: off-screen paint -> shm     │
                                    │    ├─ CefAudioHandler: decoded PCM -> resample -> shm│
                                    │    ├─ ad / consent blocking, page fixes             │
                                    │    └─ one CEF browser per tab                      │
                                    └─────────────────────────────────────────────────────┘
```

* `common/` – framework-free transport shared by both processes: POSIX shared
  memory, the lock-free audio ring, the double-buffered video frames, the framed
  IPC channel, the message protocol, ad blocking, URL helpers and the BPM / key
  analysis.
* `helper/` – the CEF browser process (its own macOS app). It never touches
  Gridline's code.
* `WebBrowserHost.*` – the Gridline side of the helper: starts it, owns the IPC,
  the rings and the tab / URL state.
* `WebAudio.*` – the audio bridge: the ring consumer on the audio thread, the
  analysis and recorder taps, mixed into the output in `main.cpp` like the
  interface sounds (never part of the song, a render or a meter).
* `RealtimeAnalyzer.*`, `SampleLibrary.*`, `SampleDownloader.*`, `SampleRecorder.*`
  – the panel's sample tools (BPM / key readout, the samples folder, downloads
  through Import from URL's yt-dlp, recording the browser's audio).

## Building

CEF is not part of the tree. Fetch it once (about 300 MB unzipped) and point
CMake at it:

```sh
tools/fetch-cef.sh                       # into build/cef
cmake -S . -B build -DGRIDLINE_WEB_BROWSER=ON -DGRIDLINE_CEF_ROOT="$PWD/build/cef"
cmake --build build --target GridlineWebHelper -j8
cmake --build build -j8
```

The panel is macOS only for now: the CEF helper is a macOS app (NSApplication
message loop). Without `GRIDLINE_WEB_BROWSER` nothing changes.

The build makes `GridlineWebHelper.app` beside `gridline-app`; `Gridline.app`
links to it. A release package copies it into `Gridline.app/Contents/Frameworks`
(`tools/release/package-macos.sh`).

## Runtime details

**Helper clone.** CEF's browser process resolves its framework against the
*outermost* app bundle, which breaks when the helper is nested inside
Gridline.app. On first use the helper app is cloned (APFS clonefile, a plain
copy otherwise) into `<cache>/gridline/WebHelper/Helper-<key>/` and launched from
there; old clones go after a week.

**Audio.** The helper is the single producer of the shared ring and Gridline's
audio callback the single consumer. The helper resamples CEF's decoded audio to
the device rate (published in shared memory by the audio engine's prepare), so
there is no extra latency; the ring absorbs scheduling jitter (about 1.4 s). On
underrun the consumer fades out and back in.

**Video.** CEF paints BGRA frames off screen into shared memory (two buffers,
capped at 2560x1600 physical pixels). The panel uploads the newest frame to one
OpenGL texture.

**Security.** The helper runs CEF with `no_sandbox = true` for now, as the
reference does. Page content is untrusted: a shipping build should enable the
CEF sandbox and sign the helper with the right entitlements.

## Licences

CEF / Chromium: BSD-style (see the CEF distribution's LICENSE.txt).
The StevenBlack hosts list used for ad blocking: MIT.
