# Releasing Gridline

Releases are built and published by `.github/workflows/release.yml` when a tag `v<version>` is
pushed. It builds every download (macOS disk image, Windows setup and zip, Linux AppImage,
tar.gz, .deb and .rpm, FreeBSD, OpenBSD and NetBSD tarballs), checks the versions inside them,
starts the programs on their own systems, writes `Gridline-<version>-SHA256SUMS` and creates the
GitHub release "Gridline <version>". Its notes are `docs/releases/<version>.md` when that file
exists, otherwise the CHANGELOG.md section `## <version>` (the section must exist either way, and
the notes may not contain em or en dashes). When the repository has the signing key, the workflow
also signs `SHA256SUMS` for automatic updates ([updates.md](updates.md#release-signing)).
"Run workflow" with `dry_run` (the default) builds and checks everything without publishing.
A dry run keeps all release files as the artifact `Gridline-<version>-all` for a week.

The release is a draft until every file is uploaded, and only then becomes visible, so a failed upload
never leaves half a release for people or for Gridline's update check. If an upload fails for good, the
draft is deleted; if the job itself is stopped, the draft stays, seen only by people who may edit releases.
Either way, run the failed job again: it uploads everything into a new draft and publishes that one.
Delete an old draft by hand on the releases page. A version that is already published is refused.

The `media-tools` job first fetches yt-dlp and builds FFmpeg for Import from URL
(`tools/release/fetch-media-tools.py`, pinned in `tools/release/media-tools.json`). The release packages do
not carry them: `Gridline-<version>-media-tools-<system>.zip` is a release file of its own, from which
Gridline sets up FFmpeg ([import-url.md](import-url.md)) and installed copies update it when a newer
release carries a newer one ([updates.md](updates.md#yt-dlp-and-ffmpeg)). To move to newer
versions, change the manifest's versions, URLs and SHA-256 values.

The AppImage is made with linuxdeploy and the AppImage runtime at the releases and SHA-256 values in
`tools/release/fetch-linuxdeploy.sh`; to move to newer ones, change them there.

## Where the version is set

Only at the top of `CMakeLists.txt`:

```cmake
project(gridline VERSION 0.7.0 LANGUAGES C CXX)
set(GRIDLINE_VERSION_PRE "beta.1")
```

`GRIDLINE_VERSION_PRE` is a prerelease label (letters and digits separated by dots: `beta.1`,
`rc.2`), or `""` for a release. Together they give the forms below (`cmake/GridlineVersion.cmake`;
`tools/release/version.sh` gives the same ones to the scripts):

| Form | Beta | Release | Used for |
|---|---|---|---|
| Full | `0.7.0-beta.1` | `0.7.0` | `--version`, the About box and splash, the plugins' version text, the user agent, every file name, the git tag, the release title, the README badge, the CHANGELOG section |
| Numbers | `0.7.0` | `0.7.0` | macOS `CFBundleShortVersionString` and `CFBundleVersion` (app, VST3, CLAP, AU), the AU version number, the Windows binary version numbers (the version strings are the full version), the rpm Version |
| Debian | `0.7.0~beta.1` | `0.7.0` | the .deb version (`~` sorts before the release, so 0.7.0 replaces the beta) |
| rpm Release | `0.1.beta.1` | `1` | the .rpm Release (Fedora's convention for prereleases) |

`tools/ci/check-version.sh` (run by CI and the release) checks that the README badge and a
CHANGELOG section say the full version. In the shields.io badge URL a `-` is written `--`:
`https://img.shields.io/badge/version-0.7.0--beta.1-...`.

## Cutting a beta

1. Set `GRIDLINE_VERSION_PRE` (for example `"beta.1"`; the next one `"beta.2"`).
2. Name the CHANGELOG section `## 0.7.0-beta.1` (all changes since the last release; for
   `beta.2`, rename the section and add to it) and update the README badge
   (`alt="Version 0.7.0-beta.1"`, `.../badge/version-0.7.0--beta.1-...`).
   Add `<release version="0.7.0-beta.1" date="<release day>" type="development">` at the top of
   `<releases>` in `assets/linux/com.lolitemaultes.Gridline.metainfo.xml` (software centres on Linux;
   the release workflow checks it).
3. `bash tools/ci/check-version.sh 0.7.0-beta.1`, then run the workflow with `dry_run` on the
   branch and check the files it uploads.
4. Push the tag `v0.7.0-beta.1`.

With a label, the release is created as a GitHub **pre-release** and never marked "Latest"
(`gh release create --prerelease --latest=false`). The update check of people without "Include
beta versions" reads `/releases/latest`, which keeps answering the newest release, so they are
not offered the beta; people with the box ticked read the release list and are (docs/updates.md).

## Making the release final

1. Set `GRIDLINE_VERSION_PRE ""` (the one-line change); `project(VERSION)` stays.
2. Rename the CHANGELOG section `## 0.7.0-beta.1` to `## 0.7.0` (with several betas, merge their
   sections into that one, without repeated items, so the release notes cover everything since the
   last release), drop the beta line at its top, and set the badge to `Version 0.7.0`,
   `.../badge/version-0.7.0-...`. Each version has exactly one section: a beta's section holds
   everything since the last release, and there is never a separate `## 0.7.0` heading waiting
   below it.
3. Add `<release version="0.7.0" date="<release day>">` at the top of `<releases>` in
   `assets/linux/com.lolitemaultes.Gridline.metainfo.xml` (keep the beta entries below it).
4. Check, dry run and push the tag `v0.7.0`.

Without a label the release is a normal GitHub release marked "Latest". It is offered to
everyone, including people on a 0.7.0 beta (a beta sorts before its release). For the next
version, raise `project(VERSION)` and start again with a label or without one.

## Linux build system, Debian and Ubuntu

The Linux packages (`.deb`, `.rpm`, AppImage, `.tar.gz`, x86_64 and aarch64) are built in a
`debian:11` container (glibc 2.31, GCC 10, the system's SDL2 2.0.14, and Kitware's CMake 3.31,
which `tools/ci/install-deps.sh` adds there because the app tests need CMake 3.19), so they run on
every system with glibc 2.31 or later. The AppImage carries its own SDL 2.30.9, built in the same
container with its audio and window backends loaded at run time, so it talks to the host's PipeWire,
PulseAudio, ALSA and JACK directly instead of through Debian 11's SDL. It also carries `libgpg-error`, which linuxdeploy
leaves out but minimal Debian 13 systems do not have. The Import from URL tools (ffmpeg) are built in the same container.
`tools/release/check-glibc.sh` fails the build when anything in the AppImage or the `.tar.gz` needs
a newer glibc, and `tools/release/deb-depends.sh` adds the names Debian 13 and Ubuntu 24.04 gave
renamed libraries (`libasound2 | libasound2t64`) to the `.deb`'s Depends. The CI workflow builds
and tests every change on Debian 11 with the same compiler, so code that GCC 10 cannot build fails
there and not at release time.

The release workflow's **Debian** jobs install the release's `.deb` with apt into fresh
`debian:11`, `debian:12`, `debian:13` and `ubuntu:24.04` containers, for x86_64 and ARM64, and run
`tools/ci/debian-check.sh`: every program and plugin finds its libraries, the CLI smoke test, the
app and the AppImage start hidden under Xvfb and draw. The Linux job itself installs the `.deb` on
its Ubuntu 22.04 runner. Debian 11 is past its long-term support: `tools/ci/debian-archive.sh` points
apt at `archive.debian.org` for what the mirrors no longer serve (its security updates today).

To check a release by hand on a Linux computer with Docker:

    docker run --rm -v "$PWD:/w" -w /w debian:11 bash tools/ci/debian-check.sh \
      dist/Gridline-<version>-linux-amd64.deb dist/Gridline-<version>-linux-x86_64.AppImage <version>

## Chromebooks

The release workflow's **ChromeOS** jobs install the release's `.deb` and AppImage, for x86_64 and
ARM64, into the container images ChromeOS itself installs for its Linux development environment
(Google's image of the newest ChromeOS milestone, and its Debian 11 image from the newest milestone
that still offers one; fetched and checked against their SHA-256 by `tools/ci/crostini_image.py`,
imported into Docker by `tools/ci/crostini-docker.sh`), and run `tools/ci/chromeos-check.sh` there:
the CLI smoke test, the app on Mesa with OpenGL capped at 3.0 and 2.1, the Chromebook defaults of a
new installation. The release is only published when they pass. When Google's newest milestone
cannot be found or fetched, `crostini_image.py` uses the pinned milestone `FALLBACK_MILESTONE`
instead, so a broken new index does not stop a release. There is no separate Chromebook package:
Chromebook users install the Linux `.deb` (docs/chromeos.md).

The **ChromeOS** workflow (`.github/workflows/chromeos.yml`) also builds Gridline and tests it
inside both images (four jobs share the tests; the whole-catalogue audits are left out, as in the
main CI), then installs the `.deb` made there. It takes hours, so it runs every Monday, on each
version tag and on "Run workflow", not on every change.

To check a release by hand on a Linux computer with Docker:

    bash tools/ci/crostini-docker.sh /tmp/crostini            # or: ... /tmp/crostini bullseye
    docker run --rm -v "$PWD:/w" -w /w gridline-crostini bash tools/ci/chromeos-check.sh \
      dist/Gridline-<version>-linux-amd64.deb dist/Gridline-<version>-linux-x86_64.AppImage <version>

## Stores and package repositories

Each release also has `Gridline-<version>-symbols-<target>.zip` (macOS, Windows and Linux): the debug
line tables of `gridline-app`, so a crash code from that release resolves to functions and lines with
`tools/crash_symbolize.py` ([crash-reports.md](crash-reports.md)). The programs themselves stay small.
Gridline Suite's and Suite Mini's plugins have no line tables in a release: over 20 GB per processor.

Each release also has `Gridline-<version>-source.tar.gz` (in `SHA256SUMS` like every file), and
the release workflow uploads the workflow artifact `packaging-<version>`: the Flathub manifest,
AUR, Homebrew, winget, Scoop, Chocolatey, FreeBSD port, COPR and snap files filled in for this
release. Submitting them is a manual step per channel.

Each release also carries the plugin downloads of Gridline Suite and Suite Mini
([gridline-suite.md](gridline-suite.md)), every plugin a file of its own per format (built by the
`gridline_singles` target), per suite: a pick-your-plugins installer per system
(`Gridline-Suite[-Mini]-<version>-macos-universal.pkg`, `-windows-setup.exe` for x64 and ARM64,
`-linux-<x86_64|aarch64>-setup.run`, `-<freebsd|openbsd|netbsd>-x86_64-setup.run`) and the
all-plugins zips (Gridline Suite: one per format and processor or system, `-linux-x86_64-vst3.zip`,
macOS two per format, `-macos-vst3-instruments.zip` and `-effects.zip`, because each file there holds
both processors; Suite Mini: one per family, `-<windows|linux|bsd>-all.zip`, macOS one per format; the
split is `zip_plan` in `tools/release/package-plugins.py`, which stops as soon as a zip is near the
2 GiB GitHub takes). `downloads.json` lists every plugin file in the zips
with its size and SHA-256; Gridline reads it (checked against `SHA256SUMS`) to download only the
plugins a person ticks, with HTTP range requests. The app downloads carry no suite. The macOS job
makes its own; `windows-plugins` puts together the plugin files of both Windows builds, and
`linux-plugins` and `bsd-plugins` build in parts on separate runners (`suite-release.py build
--only`; each Suite `.run` is about 18 minutes of xz), put together and checked by
`linux-plugins-check` and `bsd-plugins-check`. All of them use `tools/release/suite-release.py`
(stage, build, check): every zip holds every plugin of its suite once and keeps execute bits, the
.pkg shows one choice per plugin, the Windows setup installs for the current user and uninstalls,
and one .run installs into a scratch folder. The Packaging workflow runs the same steps (without BSD) on its build
runs, as workflow artifacts only. The plugin bundles are signed ad hoc on macOS; the .pkg and
the Windows setup are not signed.

## Installer design

The disk image window, the Windows setup wizard art and the setup icon are made by
`tools/make_installer_art.py` (Pillow) from the brand: `tools/release/dmg/` (background at 1x and
2x, `layout.json`) and `tools/windows/art/`. `tools/release/make_dmg.py` writes the disk image
with its window (dmgbuild: Finder view settings without Finder or AppleScript, so it runs on CI);
`make_dmg.py --check <mount point>` checks a mounted image. The Windows installer needs Inno Setup
6.6 or later for its dark wizard and art. After a brand change, run
`python3 tools/make_installer_art.py` (`--preview <dir>` writes mock-ups of every design
direction; `--check` fails when the committed files are out of date).
