# Clips and Smooth in Gridline 0.8.0

Clips and Smooth are being rebuilt. Your projects and their clips are untouched. Gridline opens in
Studio for now; both layouts return in a later version.

## What changed

- **Studio and Tracker** are the window layouts in this version. Pick one in **View > Window
  layout**, from **Layout** on the welcome screen or in **Settings > Interface**.
- If you last used Clips or Smooth, Gridline opens in **Studio** and shows a short note once.
  The welcome screen's first-run picker does not come back.
- If you chose Clips' or Smooth's **shortcuts** or **menus** to go with another layout, Studio and the
  Tracker now use their own shortcuts and menus. Your choice stays in the settings file.
- Starting Gridline with `--layout clips`, `--layout smooth` (or `live`, `logic`) opens Studio for
  that run and prints the same note on the terminal.
- The assistant's `layout` tool answers a request for Clips or Smooth with an error that names the
  layouts there are (see [mcp.md](mcp.md)).

## What is kept

- **Your projects.** Clip slots, scenes, tracks, regions and every setting a project saved for
  Clips or Smooth stay in the project file exactly as they were. Opening and saving a project in
  this version keeps them, so they are all there when the layouts return.
- **Your settings for Clips and Smooth** (their window arrangements, workspaces and shortcut
  changes) stay in the settings file. This version does not use them and does not remove them.
- **Shared projects.** A collaborator on another version who still uses Clips or Smooth works on
  the same project; their clip and track data reaches you and is kept as it is.

## Where things are in Studio

- The **playlist** holds the arrangement: clips on tracks, loops and markers.
- **Pads** (View > Pads) plays the project's clip slots and scenes as a grid.
- The **mixer**, **piano roll** and **channel rack** are in the View menu and the toolbar.
- The **Score** is in the View menu under Piano roll; see [The Score](score.md).
- The **Notes** panel opens from View > Panels. In the Tracker, Notes and the Score are pages of
  their own.
