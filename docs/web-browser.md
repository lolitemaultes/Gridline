# Web Browser panel

A real Chromium browser inside Gridline, as a dockable panel: browse sample sites or
YouTube, hear the page through Gridline's output, watch the live tempo and key, and
download or record what plays into a samples folder.

Open it from **View > Panels > Web Browser** (in every layout), or bind a key to
**Web Browser** in Settings > Shortcuts. Like the other panels it docks where the layout
puts it and can pop out into its own window.

The panel is built only on macOS and only when Gridline was built with a CEF binary
distribution (`GRIDLINE_WEB_BROWSER=ON`, see `src/webbrowser/README.md`). Without it the
panel does not appear.

## The browser

* **Tabs** along the top: click one to switch, its `×` closes it, `+` opens one. Only the
  tab in front plays audio.
* **Toolbar:** back, forward, reload, home, zoom out, the zoom level (click to reset),
  zoom in, the URL bar (Enter opens it; text that is not a URL searches the web) and the
  star, which saves or removes a bookmark.
* **Bookmarks** under the toolbar: click one to open it, right-click for Open and Remove.
* **The page** takes clicks, drags, the wheel, and the keyboard while it is focused.
  Click outside it (or press Esc) to give the keyboard back to Gridline.

The browser has ad and tracker blocking and rejects consent dialogs on its own, as
BrowserVST3 does.

## The bottom band

* **Tempo and key** of what plays, estimated live, with a level bar.
* **Download** rips the page's audio with yt-dlp (the same tools Import from URL uses)
  into the chosen samples folder, as a WAV with title, artist, tempo and key beside it.
  It prefers the page's embedded player, so a site that plays YouTube follows what you
  hear, and rejects the short placeholder streams some sites hand out.
* **Record** saves what you are hearing right now (for pages that only stream their
  preview), **Auto** starts it by itself when sound begins, and **Stop** ends it. Up to
  ten minutes.
* **The folder picker** chooses where downloads and recordings go; **Add...**,
  **Remove** and **Refresh** manage the list.
* **The sample list** under it shows each file with its tempo and key; the play button
  auditions it (through Gridline's preview), the `×` moves it to the trash.

## Where the sound goes

The browser's audio is mixed into what you hear, like the interface sounds: on top of the
song's output, after the master. It is never part of the song, a render or a meter, and
it does not play in an export. Downloads and recordings are ordinary files in the
samples folder, which you can drag into the project from Gridline's browser.

## What is kept

The last page, the bookmarks, the samples folders, the zoom level and the panel's sizes
are kept for you in Gridline's settings (never in the project). Web cookies and logins
do not persist between runs.

## Limitations

* The browser runs without CEF's sandbox for now; treat page content as untrusted.
* No IME composition, no native context menus, no browser extensions, no developer tools.
  Popups open in the same view.
* DRM-protected media (Widevine) does not play.
* Downloading needs yt-dlp and FFmpeg (Settings > Files > Import from URL shows them);
  some videos need a login or are restricted.
* Tempo and key estimation is a heuristic and can be wrong for speech or sparse audio.
