# Third-party code in Gridline

Gridline is GPL-3.0. The code below is vendored in this folder under its own licence, all
GPL-3.0-compatible; each folder holds the licence text and a VERSION.txt with the exact version,
where it comes from and whether it was changed.

| Folder | Version | Licence | Used for |
|---|---|---|---|
| `imgui/` | Dear ImGui 1.92.9 (docking) | MIT | the interface |
| `lua/` | Lua 5.4 | MIT | scripting (one patch, see README.gridline.md) |
| `rtmidi/` | RtMidi | MIT-style | MIDI devices |
| `signalsmith-stretch/`, `signalsmith-linear/` | Signalsmith Stretch / Linear | MIT | time stretching, pitch shifting |
| `rubberband/` | Rubber Band Library 4.0.0 | GPL-2.0-or-later | the Rubber Band time mode (three patches, see README.gridline.md) |
| `clap/` | CLAP headers | MIT | hosting CLAP plugins, the CLAP build |
| `vst3/` | VST 3 plug-in interfaces | MIT | hosting VST3 plugins, the VST3 build |
| `lv2/` | LV2 headers | ISC | hosting LV2 plugins |
| `dr_libs/`, `stb/stb_vorbis.c` | dr_wav / dr_flac / dr_mp3, stb_vorbis | public domain or MIT-0 / MIT | audio decoding |
| `nanosvg/` | nanosvg | zlib | interface icons |
| `stb/stb_image.h`, `stb/stb_image_write.h` | 2.30 / 1.16 | public domain or MIT | profile pictures (J-111) |
| `libjuice/` | libjuice 1.7.4 | MPL-2.0 | collaboration: ICE, STUN, TURN (J-111) |
| `libplum/` | libplum 0.6.0 | MPL-2.0 | collaboration: router port mapping (J-111) |
| `monocypher/` | Monocypher 4.0.2 | BSD-2-Clause or CC0-1.0 | collaboration: encryption, signatures (J-111) |
| `ara/` | Celemony ARA SDK 2.3.0 (ARA_API, ARA_Library, ARA_Examples' test plug-in) | Apache-2.0 | ARA 2 hosting of audio clips (K-91); the test plug-in is built for the tests only |

Apache-2.0 (the ARA SDK) is compatible with the GPL-3.0 (one-way, into GPL-3.0 works). The SDK's files are
unmodified and keep their licence headers; `ara/` holds the SDK's LICENSE.txt files and the examples'
NOTICE.txt, as the Apache License asks.

MPL-2.0 (libjuice, libplum) is compatible with the GPL-3.0 through MPL-2.0 section 3.3; neither
library carries an "Incompatible With Secondary Licenses" notice. Their source files are unmodified
(libplum's internal helper names are renamed at compile time so both link into one program, see
CMakeLists.txt); the MPL requires that the source of these files stays available, which this
repository does.

Not vendored, but credited: the layout of Serum 1 `.fxp` / VST2 chunks that Plasma reads
(`src/packs/plasma/plasma_serum_dsp.cpp`: parameter order, modulation source ids, menu orders)
follows the format notes of serum2vital (https://github.com/btesser/serum2vital, GPL-3.0).

## Mixxx (Platter's controller jog wheel)

| | |
|---|---|
| Project | Mixxx, Digital DJ'ing software: https://mixxx.org, https://github.com/mixxxdj/mixxx |
| Version | 2.4.2 (tag `2.4.2`) |
| Licence | GPL-2.0-or-later, used under the GPL-3.0 (the full text is in `LICENSE`) |
| Copyright | Copyright (C) 2001-2024 Mixxx Development Team |
| Gridline files | `src/packs/platter/platter_mixxx_scratch.h`, `src/packs/platter/platter_mixxx_scratch_dsp.cpp` |

Platter's controller jog wheel (a DDJ-200 or any MIDI wheel bound to the jog and touch controls)
scratches with code ported from Mixxx 2.4.2, modified for Gridline (one deck per object, no Qt
timers or allocation on the audio thread, state hooks for performance capture). It is derived from:

- `src/util/alphabetafilter.h` (AlphaBetaFilter, itself a C++ version of xwax's `pitch.h`,
  Copyright (C) 2010 Mark Hills)
- `src/util/rotary.h`, `src/util/rotary.cpp` (the jog control's moving average)
- `src/controllers/scripting/legacy/controllerscriptinterfacelegacy.cpp` (scratchEnable,
  scratchTick, scratchProcess, scratchDisable and the 1 ms scratch timer)
- `src/engine/controls/ratecontrol.cpp` (getJogFactor, the scratch and jog part of calculateSpeed)
- `src/engine/bufferscalers/enginebufferscalelinear.cpp` (the rate ramp across an audio buffer)
- `res/controllers/Pioneer-DDJ-200-scripts.js` (the DDJ-200 mapping's touch, scratch and jog
  handlers and their filter values)

Both files carry Mixxx's copyright and licence notice. The rest of Platter's scratching (the
mouse's scratch loop, the throw, the motor, the level curve) follows Mixxx's approach but is
Gridline's own code.

Not vendored, but included as data: the period table that tracker modules use for pitch
(`src/core/TrackerTables.cpp`, 96 values) is taken from ft2-clone
(https://github.com/8bitbubsy/ft2-clone, BSD-3-Clause, Copyright (c) 2016-2026, Olav Sørensen),
because those values cannot be rebuilt from a formula and modules only play in tune with them.
The full licence text is in that file. ft2-clone and libxmp were also used, outside Gridline, as
reference players to check that imported modules sound the same; none of their code is included.

## Programs shipped beside Gridline (Import from URL, J-192)

The release packages carry two separate programs that Gridline runs for File > Import > Import
from URL. They are not linked into Gridline and not kept in this repository: the release workflow
fetches them (`tools/release/fetch-media-tools.py`, versions and SHA-256 in
`tools/release/media-tools.json`), and Gridline installs the same files on first use where a
package has none (`docs/import-url.md`). Each package's `tools` folder holds their licence texts
(`LICENSES/`) and `SOURCES.txt` with the exact source and build settings.

| Program | Version | Licence | Source |
|---|---|---|---|
| yt-dlp | 2026.10.26 (official release binary) | Unlicense (public domain) | https://github.com/yt-dlp/yt-dlp |
| FFmpeg (`ffmpeg`, `ffprobe`) | 9.0.2, built from the unmodified source, audio only, without GPL or nonfree parts | LGPL-2.1-or-later | https://ffmpeg.org/releases/ffmpeg-9.0.2.tar.xz |
| LAME (`libmp3lame`, linked into FFmpeg) | 3.100, built from the unmodified source as a static library (the MP3 encoder) | LGPL-2.0-or-later | https://lame.sourceforge.io/ |

On Linux and the BSDs Gridline also runs this `ffmpeg` (or the system's) to decode M4A and AAC
samples, as a separate program; on macOS and Windows the system's own decoders (AudioToolbox,
Media Foundation) read them. No decoder library is linked or vendored for these formats.

FFmpeg is a trademark of Fabrice Bellard, originator of the FFmpeg project. Gridline is not
affiliated with the FFmpeg or yt-dlp projects.

Not vendored, but credited: Split stems (`src/engine/stems/`) runs the Hybrid Transformer Demucs
models (https://github.com/facebookresearch/demucs, code MIT, Copyright (c) Meta Platforms, Inc.
and affiliates). Gridline's implementation is its own C++ written from the published architecture
and checked against the reference output; no Demucs source is included. The trained model weights
are not part of Gridline and are never shipped with it: they are downloaded on request from their
official address (dl.fbaipublicfiles.com), and the Demucs authors provide them for research use, a
note Gridline shows before every download (docs/stems.md).
