# Import from URL

**File > Import > Import from URL...** (Ctrl+Shift+U) brings the audio of a web page (a video or
music page on most sites, or a playlist) into the project as a lossless WAV file.

A browser folder's right-click menu has **Paste a link to download audio...** too: the link on the
clipboard is downloaded straight into that folder as an MP3 (see [Into a folder](#into-a-folder)).

Import only media you have the rights to use. Gridline does not sign in to sites, does not read
your browser's cookies and does not get around copy protection (DRM): such links stop with a
clear message.

## Steps

1. **Paste the link.** The field is focused when the popup opens; if the clipboard holds a link it
   is filled in already. **Paste** takes the link from the clipboard.
2. **Fetch** reads the link: title, uploader or site, length, and for a playlist its items.
3. Choose where the audio goes (**Place**):
   * **Clip on a new track** (the default): a sampler channel plus an audio clip on the first
     free playlist track, at the playhead.
   * **Browser only**: the file is saved and listed, nothing is placed. In a collaborative project
     each file also gets a channel (no clip), because collaborators receive only the files the
     project uses: the file joins the shared project audio for everyone.
4. **Only part** keeps a range (minutes:seconds, like `1:30` to `2:05`); the rest is never
   written.
5. Playlists: **First item**, or **Choose items** (with All / None). A playlist's own link opens
   the playlist; a video link opened from inside a playlist (it has both the video and the list
   in it) imports that video only.
6. **Import** downloads the best audio the site offers and converts it once, without loss, to a
   32-bit float WAV at the source's sample rate (levels above 0 dBFS are kept). Mono and stereo
   stay as they are. Where a site offers a surround track (a film's 5.1 mix, for example) beside a
   stereo one, the stereo one is taken; a source with only a surround track is mixed down to
   stereo, so the clip plays all of it. A playlist item is named by its own title, also where
   the playlist lists its items only by number. All placed clips are one undo step.

The popup shows the progress of each step (reading the link, downloading the best audio,
converting to WAV) with the sizes and the item number of a playlist. **Cancel** stops at once:
the programs Gridline started are ended, together with any programs they started, and the
unfinished files are deleted. A step that hangs is stopped after a time limit (reading the link:
three minutes; downloading or converting: two minutes without progress).

Some sites, video sites above all, now and then refuse a download link they gave out a moment
before (HTTP 403), or a connection breaks off. Gridline then reads the page again and tries once
more, up to three tries in all; the popup shows "trying again (2 of 3)".

## Into a plugin

Every plugin that loads audio has Import from URL beside its own Load button, and in its
window's menu (the menu at the top left of a plugin window): Sampler (also **Import from URL...**
in the Audio clip window), Kerf, Granular, Abacus (into the selected pad and layer), Tercet's
custom wave, Seltmann, Platter (deck A or B), Loupe, Convolver, Turntable, Grain Scanner, Spline
Scratch, Multisampler (a new zone, or **Replace from URL...** in a zone's menu), Scratch Sampler,
Tracker Sampler, Plasma (a layer's sample or wavetable, the wavetable editor and an impulse
response), Halftone (into the part shown) and Facet. In the Tracker layout the Sample editor has
**URL...** beside **Load...**, and an entry's menu has **Import from URL into entry...**. The
channel rack's **Add** menu has **Audio from URL as sampler...**: each imported file becomes a new
sampler channel. Ctrl+Shift+U in a focused plugin window opens the popup for that plugin.

The popup is the same one, with the same options (the link and what it holds, the first or
chosen playlist items, **Only part**), and the file is kept the same way in the project's
`Imported` folder. **Place** offers the plugin first, then a clip or the browser. The plugin loads
the file the way its own Load button does: Seltmann chops it, Kerf slices it, Platter analyses it
for the deck, Multisampler and Tracker Sampler add each playlist item as its own sample. The
whole import into a plugin is one undo step, and in a collaborative project the file and the
change reach everyone, as a dropped file does.

## Where the files go

* A saved project: `<project folder>/Imported/`.
* A project that was never saved: the `Imported` folder in Gridline's settings folder.

The browser lists the folder under **Imported**. Each file gets a `<file>.source.json` beside it
with the title, uploader, length, the link and the date; the clip's properties show them (with
**Copy link**). File names come from the title, made safe for every system; a name that is taken
gets a number.

## Into a folder

Right-click a folder in the browser (a tree row, a section's title, a folder you added, or a place
in the sidebar) and choose **Paste a link to download audio...**: the link on the clipboard is
downloaded into that folder.

* The file is an **MP3** (the best VBR quality, encoded once from the site's best audio), named
  after the item's own title, made safe; a taken name gets a number.
* Its `<file>.source.json` is written beside it, as for the popup's imports.
* A notification card shows the progress with **Cancel**; the browser's listing and search index
  refresh when the file is there.
* The same errors and explanations as the popup apply (`The clipboard holds no link`, a missing
  yt-dlp or FFmpeg, a read-only folder, a refused download...).

## The programs it runs

Gridline runs two separate programs for this:
[yt-dlp](https://github.com/yt-dlp/yt-dlp) (reads the page, downloads the audio; public domain)
and [FFmpeg](https://ffmpeg.org) (converts it; LGPL, with the LAME MP3 encoder for folder downloads,
also LGPL). Gridline uses the first copy it finds:

1. The copy that came with Gridline: the release packages carry both, in
   `Gridline.app/Contents/Resources/tools` (macOS), `tools\` beside `gridline-app.exe` (Windows)
   and `share/gridline/tools` (Linux AppImage, `.deb`, `.rpm` and `.tar.gz`). Their licences and
   sources are listed in `tools/LICENSES` and `tools/SOURCES.txt`.
2. The copy Gridline installed or updated (in `gridline/tools` in the system's application data folder).
3. The system's copy (on the `PATH`, or where Homebrew, pkgsrc, WinGet, Scoop or Chocolatey put it).

The copies Gridline installed or updated come before the ones that came with it, so updates win
(for FFmpeg only while the update is at least as new as the copy in the app: after the app itself
is updated with a newer FFmpeg, that one is used). With
the environment variables `GRIDLINE_YTDLP` and `GRIDLINE_FFMPEG` a program of your own is used
instead (nothing else is tried).

On macOS, an app copied out of a downloaded disk image carries the system's download flag
(quarantine) on every file inside it, and macOS stops a flagged program that is not notarized
as soon as it starts. Opening Gridline once clears the flag of the app, not of the programs
inside it, so Gridline removes it from its own yt-dlp, ffmpeg and ffprobe before it runs them.
When the app's folder cannot be changed (Gridline started straight from the disk image, or an
app another user installed), it copies them into its own tools folder without the flag and uses
those copies.

Some sites need a JavaScript runtime for their full list of formats (YouTube most of all: without
one, yt-dlp warns that some formats may be missing). Gridline looks for deno, then node, then bun,
on the `PATH`, in the folders their own installers and version managers use in your home folder
(`~/.deno/bin`, `~/.bun/bin`, the newest nvm version, Volta, fnm, mise, asdf, `~/.local/bin`) and
in the usual system places (Homebrew's folders included), none of which an app started from the
Finder or a desktop menu sees, and hands the first one found to yt-dlp. None is needed for most
sites, and Gridline does not install one; installing deno or Node.js helps with YouTube.

### First use without the programs

Builds without them (a self-built Gridline, the BSD packages, a package with the folder removed)
set them up the first time the popup is used: it shows "Setting up the downloader (once)..." with
progress and then goes on with the import.

* yt-dlp comes from yt-dlp's own newest release on GitHub and is checked against that release's
  `SHA2-256SUMS` and by running it.
* FFmpeg comes from Gridline's own releases (`Gridline-<version>-media-tools-<system>.zip`, built
  by the release workflow from the official source) and is checked against the release's
  `SHA256SUMS`.

Nothing is used that does not match its checksum. On FreeBSD, OpenBSD and NetBSD (no ready-made
programs for these systems) Gridline uses the system's yt-dlp and ffmpeg; when they are missing
the popup names the packages to install (for example `pkg install yt-dlp ffmpeg`).

### Updates

Sites change often, so Gridline keeps its own copies of yt-dlp and FFmpeg up to date, at most once
a day: while it starts (behind the start screen, in the background, never holding up the start)
and when the popup is used. yt-dlp comes from its newest release, FFmpeg from the newest Gridline
release that has a newer one, each checked the same way as on first use and run once before it
replaces anything. The previous copy is kept, and anything that goes wrong leaves the copy in use
as it was (the next start tries again). The copy that came with Gridline is never changed; the
update goes into Gridline's own folder and is used from then on. See
[docs/updates.md](updates.md#yt-dlp-and-ffmpeg).

**Settings > Files > Import from URL** shows which copy of each program is used and its version,
when the programs were last checked, and has **Update now** and **Reinstall the tools** (downloads
yt-dlp, and FFmpeg unless the copy that came with Gridline is used, again into Gridline's own
folder, checked the same way). "Keep yt-dlp and FFmpeg up to date automatically" turns the daily
check off. When a program is missing, **Set up now** installs what is missing. A copy given by
`GRIDLINE_YTDLP` or `GRIDLINE_FFMPEG`, and the system's own copy (installed with a package manager,
for example), are never updated by Gridline: Settings says so, and your package manager keeps them
current.

## When an import fails

The popup says what went wrong and what to try:

* **The link**: not a media page the downloader knows, private, removed or not found (HTTP 404),
  needs a signed-in account, protected (DRM), a live stream, or not available in your region.
  Check the link, or use one that plays in a browser without signing in. Some sites let the
  downloader in only with a signed-in account (Vimeo, at the time of writing, for every video):
  Gridline does not sign in, so those links stop with that message. Some Internet Archive items
  play only for signed-in users or in some regions; their pages show no playable audio.
* **Refused**: the site refused the download (HTTP 403) on every try, or is limiting requests
  from your connection (HTTP 429). Wait a minute (or up to an hour) and try again.
* **The connection**: the site could not be reached or stopped answering. Check the internet
  connection and try again.
* **The site changed**: sites change often and an older yt-dlp no longer understands them (for
  example "Unable to extract" or no audio stream found). Press **Update now** in Settings
  and try again. A site that asks to confirm you are not a bot usually lets you in again after a
  while.
* **The programs**: a program that is missing, cannot run on this computer or is stopped by the
  system. Press **Reinstall the tools** in Settings, or install yt-dlp and FFmpeg yourself (for
  example `brew install yt-dlp ffmpeg`).
* **The set-up**: no connection to GitHub, GitHub limiting requests (try again in an hour), or a
  download that does not match its published checksum (it is never used).

**Copy details** on the error screen puts the link, the programs used (with their folders and
the JavaScript runtime) and the failed command with the end of its error output on the
clipboard, for a bug report. Nothing is sent anywhere.

## For packagers

`tools/release/fetch-media-tools.py --target <target> --out <dir> [--zip <file>]` makes the
`tools` folder: it downloads yt-dlp's release binary, FFmpeg's source tarball and LAME's (the MP3
encoder), checks them against `tools/release/media-tools.json`, builds `ffmpeg` and `ffprobe`
audio only without GPL or nonfree parts (for Windows with the pinned llvm-mingw toolchain), and
writes the licences and `SOURCES.txt`. CMake installs such a folder with
`-DGRIDLINE_MEDIA_TOOLS_DIR=<dir>`; the macOS disk image takes it from `GRIDLINE_MEDIA_TOOLS`
(`tools/release/package-macos.sh`). It runs only in the release workflow; normal CI and builds
never download anything.
