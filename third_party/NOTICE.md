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
| (not vendored) `rust/a11y_bridge/Cargo.lock` | AccessKit 0.25.2, accesskit_unix 0.24.2 and the crates they use | MIT OR Apache-2.0 (each crate: `accesskit-licences.tsv`) | screen readers (K-475 A7); the app only, built with cargo when present |
| `ara/` | Celemony ARA SDK 2.3.0 (ARA_API, ARA_Library, ARA_Examples' test plug-in) | Apache-2.0 | ARA 2 hosting of audio clips (K-91); the test plug-in is built for the tests only |

Every download of the app carries these texts in its `licences` folder (`share/gridline/licences`; in Gridline.app, `Contents/Resources/licences`).

The fonts are in `assets/fonts/`, listed in its `NOTICE.md` with their licences.

## Bravura (the Score's music signs)

| | |
|---|---|
| Font | Bravura 1.392, Copyright (C) 2019 Steinberg Media Technologies GmbH, with Reserved Font Name "Bravura" |
| Licence | SIL Open Font License 1.1 (`assets/fonts/Bravura-OFL.txt`, the package's `LICENSE.txt`) |
| Source | npm package `@vexflow-fonts/bravura` 1.0.2 (registry.npmjs.org), its `bravura.otf`. Not Steinberg's own upload |
| Files | `assets/fonts/Bravura.otf`, 512,924 bytes, sha256 `dca2d90c88437a701b1c2e71fa54e76f9fa41d7deee935d74dc871ea66ecfdd2` |
| | `assets/fonts/Bravura-OFL.txt`, sha256 `eaf7e8faffbe4e404fc19e625c89cef03992dc736051ae7e2fefe205cd6c93db` |

Both files are unmodified. A changed font (a subset too) must not be called Bravura: replace it only with a whole, unchanged file.

## Licence notes

Apache-2.0 (the ARA SDK) is compatible with the GPL-3.0 (one-way, into GPL-3.0 works). The SDK's files are
unmodified and keep their licence headers; `ara/` holds the SDK's LICENSE.txt files and the examples'
NOTICE.txt, as the Apache License asks.

MPL-2.0 (libjuice, libplum) is compatible with the GPL-3.0 through MPL-2.0 section 3.3; neither
library carries an "Incompatible With Secondary Licenses" notice. libjuice has one
small change and libplum two, listed in `libjuice/VERSION.txt` and `libplum/VERSION.txt` and marked in the files (libplum's internal
helper names are renamed at compile time so both link into one program, see CMakeLists.txt); the MPL requires that the source of these files stays available, which this
repository does.

`imgui/` carries small Gridline patches, each marked `GRIDLINE PATCH` in the source (search for it). Those for
accessibility (K-475) only report to the app and change nothing drawn: a text field's placeholder and text
(`GImGuiGridlineInputHint`), and a drag's or slider's text as shown, value and range (`GImGuiGridlineScalar`),
and which items draw no text of their own (`ImGuiItemStatusFlags_LabelNotShown`).
Four change pixels. K-614: in `ImFont::RenderText` and `RenderChar` a line of text keeps to whole device rows at
scales such as 125 %, where a thin line such as "-" was lost between two, and in `ImFont::GetFontBaked` a font drawn
without being pushed first is rasterised at the screen's density instead of stretched from 100 %. K-570: in
`RenderWindowDecorations` a floating window's ground reaches two pixels up behind its title bar, so the windows behind
do not show through the row where the two met half covered at a fractional title height (only behind an opaque title
bar); in `SliderScalar` a slider's value stands in a column right of its track, where the grab does not cover it.
K-544: in `BeginTabBarEx` the line under a row of tabs keeps the panel's colour instead of the shown tab's, which is tinted, and in
`TabItemEx` the shown tab's name takes the lit ink (`GImGuiGridlineTabInk`).

AccessKit and the crates it uses are not in this repository: cargo fetches them as pinned by
`rust/a11y_bridge/Cargo.lock` (or reads them from a `tools/a11y_vendor.sh` tarball). `accesskit-licences.tsv` lists
each crate, its version, licence and source; every one is under a permissive licence (MIT, Apache-2.0, BSD, ISC, Zlib,
Unicode-3.0 or Unlicense, mostly MIT OR Apache-2.0), and the build refuses any other (`tools/a11y_licences.py`).
The bridge is linked into the Gridline app only, never into a plugin. The Linux packages carry the crates' licence texts
(`share/gridline/licences/accesskit-licences.txt`, written by the build from the crates themselves; AccessKit's own crates
carry none, so theirs are in `accesskit/`), Rust's notices for its standard library, and the texts in this folder.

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
The full licence text is in that file and in `ft2-clone/LICENSE.txt`. ft2-clone and libxmp were also used, outside Gridline, as
reference players to check that imported modules sound the same; none of their code is included.

Not vendored, but included as data: the accent composition table of the Track Receipt
(`src/core/ReceiptNfc.cpp`, 497 pairs: a Latin letter and a combining mark to the precomposed
letter) is generated from the Unicode Character Database 15.1 (https://www.unicode.org/ucd/), so
the same file name is the same song whether a Mac gives it decomposed or not. The data is used
under the Unicode License v3:

> UNICODE LICENSE V3
>
> COPYRIGHT AND PERMISSION NOTICE
>
> Copyright © 1991-2023 Unicode, Inc.
>
> NOTICE TO USER: Carefully read the following legal agreement. BY DOWNLOADING, INSTALLING,
> COPYING OR OTHERWISE USING DATA FILES, AND/OR SOFTWARE, YOU UNEQUIVOCALLY ACCEPT, AND AGREE TO
> BE BOUND BY, ALL OF THE TERMS AND CONDITIONS OF THIS AGREEMENT. IF YOU DO NOT AGREE, DO NOT
> DOWNLOAD, INSTALL, COPY, DISTRIBUTE OR USE THE DATA FILES OR SOFTWARE.
>
> Permission is hereby granted, free of charge, to any person obtaining a copy of data files and
> any associated documentation (the "Data Files") or software and any associated documentation
> (the "Software") to deal in the Data Files or Software without restriction, including without
> limitation the rights to use, copy, modify, merge, publish, distribute, and/or sell copies of
> the Data Files or Software, and to permit persons to whom the Data Files or Software are
> furnished to do so, provided that either (a) this copyright and permission notice appear with
> all copies of the Data Files or Software, or (b) this copyright and permission notice appear in
> associated Documentation.
>
> THE DATA FILES AND SOFTWARE ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
> IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
> PARTICULAR PURPOSE AND NONINFRINGEMENT OF THIRD PARTY RIGHTS.
>
> IN NO EVENT SHALL THE COPYRIGHT HOLDER OR HOLDERS INCLUDED IN THIS NOTICE BE LIABLE FOR ANY
> CLAIM, OR ANY SPECIAL INDIRECT OR CONSEQUENTIAL DAMAGES, OR ANY DAMAGES WHATSOEVER RESULTING
> FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER
> TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THE DATA FILES
> OR SOFTWARE.
>
> Except as contained in this notice, the name of a copyright holder shall not be used in
> advertising or otherwise to promote the sale, use or other dealings in these Data Files or
> Software without prior written authorization of the copyright holder.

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

On Linux and the BSDs Gridline also runs this `ffmpeg` (or the system's) to decode M4A and AAC
samples, as a separate program; on macOS and Windows the system's own decoders (AudioToolbox,
Media Foundation) read them. No decoder library is linked or vendored for these formats.

FFmpeg is a trademark of Fabrice Bellard, originator of the FFmpeg project. Gridline is not
affiliated with the FFmpeg or yt-dlp projects.

Measured data, not code: `assets/hrir/sadie2_ku100_h0_48k.bin` (147 KB) holds head-related impulse
responses from the SADIE II Database 2-2 by AudioLab, University of York
(https://doi.org/10.5281/zenodo.12092466), Apache License 2.0; the licence and what was changed are in
`assets/hrir/LICENSE` and `assets/hrir/NOTICE`.

Not vendored, but credited: Split stems (`src/engine/stems/`) runs the Hybrid Transformer Demucs
models (https://github.com/facebookresearch/demucs, code MIT, Copyright (c) Meta Platforms, Inc.
and affiliates). Gridline's implementation is its own C++ written from the published architecture
and checked against the reference output; no Demucs source is included. The trained model weights
are not part of Gridline and are never shipped with it: they are downloaded on request from their
official address (dl.fbaipublicfiles.com), and the Demucs authors provide them for research use, a
note Gridline shows before every download (docs/stems.md).
