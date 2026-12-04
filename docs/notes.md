# Notes

Gridline's notes are rich text pages that live in the project: lyrics, to-do lists, mix notes, ideas
for the next session. The **Notes** plugin is a notebook of up to 100 pages, and Smooth's **Notes**
drawer holds the **Project** and **Track** notes. Both use the same editor: headings, lists,
checklists, highlights and links, plus live chips that point at anything in the project and open it
when clicked.

Add the Notes plugin from the plugin picker (under Visual) to any mixer track; in Smooth, open the
**Notes** drawer and pick **Project** or **Track** (the notes of the selected track).

## Writing

The page is edited in place: formatting shows as it will look, without marks around the text.

- **Text styles**: **Bold**, **Italic**, **Strikethrough**, **Highlight** (Amber, Green, Blue or Pink)
  and **Code**.
- **Line types**: **Heading**, **Subheading**, **Bullet list**, **Numbered list**, **Checklist** and
  **Code**, plus a **Divider** line. **Turn into** in the right-click menu changes a line's type.
- **Time stamps** at the song position, and **Links** to web pages.

There are four ways to format:

- **The toolbar** over a Notes page: the line type, bold, italic and strike, lists, the highlight
  colour, link, mention and time stamp, and **Insert**.
- **The format bar** that floats over a selection: bold, italic, strike, highlight, link and code.
- **Typed shortcuts** at the start of a line: `#` and a space for a heading, `##` for a subheading,
  `-` for a bullet, `1.` for a numbered item, `[ ]` for a checklist item and `---` for a divider.
  Keyboard shortcuts for bold, italic and the rest show beside each command in the right-click menu.
- **The / menu**: type **/** (or use **Insert...**) for a list of every block, a mention, a time
  stamp or a link. Type after the / to filter it; Enter inserts, Esc closes.

**Clear formatting** removes the styles from the selection. **Copy as plain text** copies without
them.

## Mentions and chips

Type **@** to mention something in the project: a channel, pattern, mixer track, marker, playlist
track, scene or LFO. You can also drag things onto a page: clips, track headers, mixer strips,
markers, notes from the piano roll, chords from the [chord lane](chord-lane.md), plugins from the
plugin picker or the Browser, items from inside some plugin editors, and files.

Each becomes a chip that keeps its live name and colour. Click a chip to open what it points to, in
whatever layout you use. A chip whose item was deleted shows struck through with its last name.

On any knob, the right-click menu has **Copy note reference**: paste it into a page and it becomes a
chip for that control.

## To-dos (Notes plugin)

The **To-dos** button of the Notes plugin (with the number of open tasks) shows every checklist item of every page, grouped by
page, with the count of open tasks. Tick a task there to tick it in its page (one undo step), click
it to jump to it, **Show done** to list ticked tasks as well, and **Back to page** (or Esc) to return.

## Saving and sharing

Notes are saved with the project, and every edit can be undone. In a collaboration session, when two
people edit the same Notes page at once, their edits are merged line by line so neither is lost.
Notes in imported projects keep their bold, italic, strike and highlight.

While you collaborate, the session also has a chat: **Send to chat...** on the right-click menu of a
clip, pattern, channel, knob or other item sends a message that points at it. See
[Chat](collaboration.md#chat).

## See also

- [Collaboration](collaboration.md)
- [The chord lane and the song key](chord-lane.md)
- [Opening files](opening-files.md)
