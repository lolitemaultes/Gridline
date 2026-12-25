# Versions and recovery

Gridline keeps your work in three ways, so that a crash, a power cut or a wrong edit does not cost you
more than a moment:

- **Versions**: copies of each project, kept automatically while you work and thinned out over time.
- **Crash recovery**: a recovery copy of the open project, offered again after a crash.
- **Recording recovery**: audio being recorded goes to the disk as it comes in, so a crash during a take
  does not lose the take.

The settings are in Settings > Versions and recovery. The History window and File > Revert to last
version use the same versions.

## Versions

### When a version is kept

While the project changes, a version is kept as often as Settings > Versions and recovery > HOW OFTEN
says: every 2 minutes unless you change it (from "Every minute" to "Only on saves and big changes").
One is also kept before edits that replace much of the project, on every save and before every restore.

Each version is a complete project file. Writing one never makes the interface wait: it is done in the
background, and a version is written to the disk, synced and read back before it counts.

### Where versions live

By default they are in Gridline's settings folder, so project folders stay clean:

| System | Folder |
| --- | --- |
| Linux and BSD | `~/.config/gridline/versions` |
| macOS | `~/.config/gridline/versions` |
| Windows | `%APPDATA%\gridline\versions` |

If you moved Gridline's data with Settings > Files > Data folder, they are under that folder's
`config/gridline/versions` instead (see [Data folder](data-folder.md)).

With **Keep versions next to the project once it has been saved** on, a saved project's versions go
into a `<name> Versions` folder beside the project file. They stay in the settings folder when:

- the project has not been saved yet;
- the project is on a network drive;
- the project is shared with collaborators;
- on Windows, the project's folder is so deep that the versions' files would pass the system's
  259-character path limit (this does not apply when long paths are turned on in Windows).

STORAGE > Show folder opens the folder that holds this project's versions.

Each version folder holds:

- `v/`: the versions themselves;
- `blobs/`: large parts that many versions share, such as a plugin's saved state. Each part is kept
  once, so 100 versions of a project with a 5 MB plugin state take about 5 MB, not 500 MB;
- `recording/`: recordings in progress (see Recording recovery below).

A version in `v/` opens with File > Open where it is. A copy moved somewhere else on its own cannot
be opened if it uses shared parts, because those stay in the store's `blobs/` folder. Use Open as new
project or Restore instead.

### How long versions are kept

Older versions are thinned out:

- in the last hour, at most one every 2 minutes;
- then one every 10 minutes for a day;
- then one an hour for 7 days;
- then one a day for 60 days;
- none older than that.

Some are always kept:

- versions you kept by hand ("Kept: never thinned out");
- the 3 newest versions;
- the newest good version.

Versions kept on a save, before a restore, after a crash or for a copied project are kept for 7 days
whatever the tiers say.

### Disk limits

STORAGE sets how much room versions may take:

- **Each project**: 500 MB or 20 times the project's size, whichever is more.
- **All projects**: 5 GB for all the versions in the settings folder.
- **Pause below**: no new version while the disk has less than 5 GB free.

When a project or all projects are over the limit, the oldest versions that may be thinned go first.
The ones that are always kept stay. Shared parts are counted once, however many versions use them.
**In use** shows what this project's versions and all projects' versions take now.

**Delete all versions of this project** removes them from this computer. The project file stays, and
so does a recording in progress.

### Previewing and restoring

The History window lists the versions of the open project, newest first:

- **Preview** (or **Open as new project**) opens the version as a separate, unsaved project to look at
  and listen to. The open project stays as it is.
- **Restore** puts the version back into the open project. The project as it was is kept as a version
  first, and Undo brings it back. In a shared project only the admin can restore, with **Restore for
  everyone**.
- **Delete** removes one version.

File > Revert to last version goes back to the newest version that differs from what is open. Choosing
it again, with nothing changed since, goes one version further back each time. Undo undoes each step.

If samples the version uses have changed or gone missing since then, Preview and Restore say which.

### Damaged versions

Every version records a fingerprint of what was written. A version is **damaged** when what is on
the disk no longer matches its fingerprint: for example, a part of the disk failed, a backup program
restored an older file over it, or a file was edited outside Gridline. This also applies to a shared
part in `blobs/`: if it is damaged, every version that uses it is damaged.

A damaged version is never opened as if it were good. Its row says "Damaged: it no longer matches
what was written". If you try to preview or restore it, a card says "This version is damaged" and
offers the nearest good version ("Open that version" or "Restore that version"), older ones first. If
no other version is good, the card says so.

## Crash recovery

While a project is open, Gridline keeps a recovery copy of it. After a crash, the next start offers
**Recover project** (or **Not now**). The recovered project opens unsaved: check it, then save to keep
it. **Compare with the saved file** lists what differs from the last saved file.

If several sessions crashed, the others are listed under "Other sessions that crashed, with a recovery
copy", each with its own **Recover**. **Not now** keeps them for later.

A shared project that crashed is reopened from the shared session, so nothing is lost. The local copy
is the fallback.

## Recording recovery

While you record, the incoming audio of every armed track is written to the project's version folder,
under `recording/`, about once a second. A normal Stop puts the takes into the project's recording
folder as always and then removes this copy. A take is only removed once it is safely on the disk.

If Gridline crashes during a recording, the recovery card says "A recording was in progress" and how
many takes were kept up to the crash. **Recover recording** puts them back on the playlist where they
were recorded. Check them, then save to keep them.

Recording protection pauses, and says why, when the disk runs short. It pauses when a write fails or
when the free space would fall below 2 GB or 5 % of the disk, whichever is more:

> Recording protection paused: the disk has too little free space. The recording goes on; Stop saves it
> as always.

The recording itself goes on: only the extra copy stops.

### Known gap: punched takes

A recovered take that was recorded with punch in and out goes back without the short crossfades that
Stop adds at the punch points, because those need audio from before the punch that does not survive a
crash. Such a take can click at its edges: fade them by hand.

## When something goes wrong

- **The disk is full or too full**: no version is kept while the disk is below "Pause below", and
  Gridline says so. Free some space and versions start again by themselves.
- **A write fails**: the version or project being written is not used, and the previous one stays
  whole. A failed write never replaces a good file.
- **A power cut**: every version, shared part and project save is synced to the disk before it
  replaces anything. After the restart you have either the old file or the new one, never half of
  one.
