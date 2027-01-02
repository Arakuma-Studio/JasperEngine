# Saved data: SaveGame slots

A game keeps a player's progress in **save slots**: `SaveGame` gives Lua (and C++,
`engine/core/save/SaveGameStore.h`) named slots holding Lua tables, written off the main thread,
stamped with a data version that the game's migrations upgrade, kept in several checksummed
generations and recovered from the newest valid one. PlayerPrefs (`UserSettings`) stays the
place for settings: volume, key bindings, the last menu tab. (Specification:
[specs/savegame.md](specs/savegame.md).)

Unity has no built-in slot system; the closest named equivalent is Unreal's `USaveGame`
(`SaveGameToSlot`, `LoadGameFromSlot`), whose vocabulary `SaveGame` follows.

## Slots and namespaces

- A **slot** is a name of 1-48 characters `a-z`, `0-9`, `_`, `-` (lower case, so a slot is one
  file on any volume): `slot1`, `autosave`, `demo-slot1`. Another name fails every call with
  code `name` and a suggestion (*Slot names use a-z, 0-9, '_' and '-' (got "Slot 1"); try
  "slot-1".*).
- A slot holds up to 64 **namespaces** (named like slots, 1-32 characters), each one Lua value,
  usually a table. `write` without a namespace writes `main`. Writing a namespace replaces only
  that one, so systems that save separately (inventory, quests, the world) never trample each
  other; `replaceAll = true` drops the others. `Dialogue.variables.save(slot)` keeps the dialogue
  variables and visit counts in a namespace `dialogue` ([dialogue.md](dialogue.md)).
- Values: booleans, integers (64-bit) and floats (bit-exact, NaN and infinities too), strings
  (any bytes), tables with integer or string keys, `Vector2`, `Vector3`, `Vector4`, `Quaternion`
  and `Json.null`. Functions, threads, other userdata, boolean or float keys, cycles and nesting
  deeper than 64 fail with code `encode` and the place (*cannot save a function at
  $.player.onHit*, *cycle at $.a.parent*). A table reached twice is saved twice. Metatables are
  not saved: class instances come back as plain tables.
- `meta` is the slot's data for a save menu (title, play time, level), at most 4 KiB, which
  `list()` returns without decoding any namespace. `requires` records the content a save needs
  (`{dlc1 = 2}`); the engine stores and returns it and never interprets it.

```lua
local ok, err = SaveGame.write("slot1", {level = "forest", pos = Vector3(4, 0, 2), gold = 120},
    {meta = {title = "Forest - 2h 13m"}, owner = self, onComplete = function(done, e)
        if not done then Log.warn("Couldn't save: " .. e.message) end
    end})
SaveGame.write("slot1", inventory, {namespace = "inventory"})

local data, info = SaveGame.read("slot1")
if data then
    self.gold = data.gold
else
    Log.warn(info.code .. ": " .. info.message)
end
for _, s in ipairs(SaveGame.list()) do
    Log.print(s.slot .. " " .. tostring(s.meta and s.meta.title) .. " " .. s.status)
end
```

`write` encodes the value before it returns: changing the table afterwards does not change the
save, and a `read` right after returns what was written, before it reaches the disk. It returns
`true`, or `false, err` at once for `name`, `encode`, `too_large`, `newer_version` and
`newer_format`; the file is written by a worker, and `onComplete(ok, err)` runs on the main thread
in a later frame. With `owner` (a script's `self`, a GameObject or a Scene), the callback of an
owner that is gone is dropped; the write still happens. `read` is synchronous (files are capped
and decode fast); `readAsync(slot, fn)` reads the file on a worker for large slots. Every error is
a value `{code, message, path}`: nothing raises but wrong argument types.

## Versions and migrations

`SaveGame.version` (default 1) is stamped into every write. When a game changes its data layout
it raises the version and registers one migration per step:

```lua
SaveGame.version = 3
SaveGame.addMigration(1, function(ns) ns.main.gold = ns.main.coins or 0; ns.main.coins = nil; return ns end)
SaveGame.addMigration(2, function(ns) ns.quests = ns.quests or {}; return ns end)
```

Reading a slot of version 1 runs both on every namespace of the slot (`ns` maps names to values)
and returns the result with `info.migratedFrom = 1`. The files keep version 1 until the next write
of that slot, which writes every namespace at version 3. A missing step or a migration that raises
or returns no table fails with code `migration` and leaves the files alone. A write at a newer
version from elsewhere (a dialogue's save hooks, `user_settings` `set` in Play) runs the same
migrations on the slot's other namespaces first; with no game running to run them it fails with
code `migration` rather than label old data with the new version.

A slot of a **newer** version than the game (a player who went back to an older build) reads as
`newer_version`, and a file of a newer engine format as `newer_format`: neither is ever written
over (`write` fails the same way unless `force = true`), and recovery never skips past them.

## Generations and recovery

Every landed write is a new file `<slot>.g<N>.jsave`; then the generations beyond **Backups Kept**
+ 1 are deleted, oldest first. `N` counts up from 1. **On the web it is a
time, not a count** (16 digits: the milliseconds since 1970 and three digits of the tab), so that the saves of
two browser tabs have different names and the later one is the newest: a game that shows
`info.generation` as "save number 12" keeps a counter of its own in the slot. Each file is written atomically (a temporary sibling, flushed,
renamed: `docs/data-safety.md`), so a crash, a power cut or a full disk leaves every earlier
generation whole and the new one complete or absent.

A read uses the newest generation that is complete, checks (an XXH3 checksum) and decodes. The
checksum comes first: a damaged format field reads as damage, and only a file whose checksum holds
reads as `newer_format`. When
the newest one is damaged, the read returns the previous one with `info.recoveredFrom` (the
generation used) and `info.problems` (*slot1.g41.jsave: checksum mismatch*), logs one warning per
slot per session, and sets the damaged file aside as `<name>.corrupt` (only the newest set-aside
file is kept). With no valid generation the read fails with code `corrupt` and every file stays.
A file that can't be read right now (another program holds it, a permission) is not damage: the
read fails with code `io`, nothing is set aside or deleted, and a write waits until it can be read.
A temporary file a killed write left behind is deleted the next time the game opens the saves
folder, and deleting a slot takes its temporary files too.

`SaveGame.getBackups(slot)` lists every generation; `SaveGame.restoreBackup(slot, generation)`
writes that generation's data as a new newest generation (the chosen file stays, so a restore can
be undone by restoring the previous newest).

The checksum detects damage, not edits: saves are not encrypted or signed, and a player can
change them.

## Writing often

Per slot at most one write is on its way to the disk and one waits; a write while one is in flight
replaces the waiting snapshot, and every `onComplete` of the writes a snapshot contains fires with
its result, in call order. Saving every frame never builds a queue, but save at checkpoints: each
landed snapshot is a file write, which costs flash wear and battery on phones.

`SaveGame.flush([slot])` blocks until what is queued has landed. The engine flushes every slot when
the app is paused (after `onPause`), when it quits (after `onShutdown`) and when the editor's Play
stops, for at most 2 s; what is still not written then is logged (*SaveGame: "slot1" was not
written before the app paused (2 s)*).

## Size and speed

- **Max Slot Size (MiB)** caps a slot's file (default 8, 1-64): a write past it fails with
  `too_large`, naming the size and the three largest namespaces.
- A write re-encodes only its namespace; the others stay encoded in memory. Split large data into
  namespaces (or slots): a 2 KiB namespace written into a 2.7 MiB slot costs a fraction of a
  millisecond on the main thread, whereas re-encoding the whole slot would not.
- One encode longer than 8 ms logs once: *SaveGame: encoding "world" took 23 ms; split it into
  namespaces*.
- `list()` reads only each slot's header and metadata.
- The store keeps the slots read or written this session in memory, at most 32 MiB; past it the
  least recently used ones without pending writes are dropped and reload on the next read.
  `SaveGame.unload([slot])` drops them now.
- Nothing exists until the first `SaveGame` call: a game that never saves pays nothing.

## Platforms and folders

| Where | Folder |
|---|---|
| Editor (Play) | `<project>/.jasperengine/user/rundata/saves/` |
| Desktop, Compile builds, and prebuilt players with Save Location: User Folder | `saves/` in the user data folder (`data://`: `%APPDATA%\<id>`, `$XDG_DATA_HOME/<id>` or `~/.local/share/<id>`, `~/Library/Application Support/<id>`; `<id>` is below) |
| Desktop, prebuilt players while Save Location is not chosen | `saves/` in the working directory the player is started in (`data://` is `.`). Explorer, `run_build` and Build And Run start it in the build's folder; macOS's Finder starts a bare executable in the home folder |
| Android | the app's internal files, `saves/` |
| iOS | Documents/`saves/` (backed up by iOS) |
| Web | `/datafs/<name>/saves/` in the site's IndexedDB; `<name>` is below ("The name of a web game's saves") |

### Save Location

**Project Settings > Player > Saved Data > Save Location** (`player.saved_data.save_location`) says where a Windows,
macOS or Linux game keeps `data://`: `SaveGame` slots, `UserSettings.xml`, the log and the files it writes.

| Value | Folder |
|---|---|
| **User Folder** (`user_folder`) | the user data folder of the table above, whichever the build method. New projects start with it |
| **Not Chosen** (`not_chosen`) | projects from before the setting. A prebuilt player: the folder it is started in. A Compile build: the user data folder |

- **A project from before the setting stays as it is until you choose**, and every desktop build reminds you with the
  warning `W-SAVE-LOCATION`. A build script that stops when the build lists a warning stops there until you
  choose User Folder.
- **When you choose User Folder for a game players have**, their `SaveGame` slots and `UserSettings.xml` are copied to the
  user data folder once, at the next start of the new build, and the old ones stay where they are. The rules, and
  what is not copied (files the game writes itself), are those of a compiled build, under "A desktop game that gets its first C++ script" below.
- **User Folder is one way.** A build that later stops using it shows players their old saves again, those from
  before the copy; what they saved since stays in the user data folder.
- The first compiled desktop build of a project that has not chosen notes that in `project.yaml`
  (`compiledGameBuilt`), with the folder's name when that is stored too, and once only. A later prebuilt
  build's warning then says whose saves it hides. When the file cannot be written, the build goes on.
- **Steam Auto-Cloud** needs the same folder: the root *WinAppDataRoaming*, *MacAppSupport* or *LinuxXdgDataHome*
  with the folder's name. Change it in the same update as Save Location, and keep the old path in Auto-Cloud too,
  so that a new computer still downloads the older saves.

### The name of a desktop game's folder

The first desktop build stores the folder's name in `project.yaml` (`saveFolder`), and every later build
uses it: a new Application Identifier, bundle identifier, Product Name or project name never moves the players'
saves. Commit the file. An older editor that saves the project keeps the name. The stored name is the one builds
had until then, the Application Identifier, else the project's name (other characters than letters, digits, `.`
and `-` as `_XX`), so a released game keeps its folder.

- **Project Settings > Player > Saved Data > Save Folder** (`player.saved_data.save_folder`) shows and changes
  it. After a release a change leaves the players' saves in the old folder.
- **An identifier set later does not change it.** A test build before you set one stores the project's name, and
  another game with that name would share the folder. Every desktop build then warns `W-SAVE-FOLDER-NAME` with
  the folder's name, until you choose: keep it when players have the game, prebuilt or compiled (**Keep This
  Folder**, or set the same name), or compiled builds may not find their saves; else set the identifier. A
  build script that stops when the build lists a warning stops there until then.
- The build writes that value alone, none of the project's unsaved changes. When it cannot (another program
  changed the file), it warns, and the next save of the project stores it.
- A Build Profile with an Identifier of its own (a demo) is another game: its folder has that identifier's name,
  or the Save Folder the profile overrides.
- **A project saved with Save Project As, or made from a template of yours, starts without one**; the log of
  Save Project As names the folder, for a copy that is still the same game. A folder copied by hand keeps it:
  for another game, clear Save Folder before its first release.

### The name of a web game's saves

A browser keeps one storage per site, and a site may show several games. Slots are in `/datafs/<name>/saves/` and
UserSettings in localStorage keys `<name>/<key>`. `webSaveFolder` in `project.yaml` is that name, and every web build
uses it, prebuilt or compiled: a new project name, identifier, build method or desktop Save Folder never moves the
players' saves.

**A project made now** has the name from the start: its own name, eight random digits and `._web`
(`Box_Quest-1f0c9a7e._web`). By that ending the web game has a place of its own: the files it writes itself
(`data://progress.json`, downloads, bundles) are in `/datafs/<name>/files/`, and it neither loads nor changes those of
other games, which leave its place alone. Its scripts see no difference. So two games of one site, whatever they are
called, never meet. Save Project As and a template give the new project another name. In a folder copied by hand for
another game, change the digits before its first release, or the two games share everything.

**A project from before that** keeps the places its players' files are in, and all that follows is about it. Its first web build
stores the name. **Commit the file before you release.** A build machine that throws its copy away names it again each
time, and after a rename the players start without their saves. If it has no web release yet, you can give it a place of
its own: write `webSaveFolder: "<name>-<digits>._web"` yourself. After a release that leaves the players' files behind.

- The stored name is the one that build had until then: a prebuilt build the project's name with other characters
  than letters and digits as `_` (`Box_Quest`), a compiled one the identifier, else the project's name with them
  as `_XX` (`Box_20Quest`).
- **Older names.** Before this version the first C++ script, a new name or a new identifier changed the name, and the
  players' saves stayed under the old one. `webSaveFolderBefore` lists the other names the game may have had (the other
  build method's, the desktop Save Folder), with commas, the newest first. At its start a game without saves of its own
  copies the slots of the one that was saved under last, and that one's settings: never slots of two names. It only
  reads the old ones, and replaces and deletes nothing.
- **A game that got another name all the same**, because it was renamed before its first build with this version or
  its `project.yaml` was not committed: write the old name yourself, encoded as above,
  `webSaveFolderBefore: "Old_Name"` below `webSaveFolder`, and build again. Players who have no save under the
  new name yet find their old ones.
- Slots are copied all together or not at all, once, by one tab. None are when the game has or had `saves/` of its own
  (`.jasperengine-saves` beside it says so): a player who deletes every save does not get old ones back, and a game
  with saves under both names shows its own.
- **When the copy fails**, the next start tries again, whatever the player saved meanwhile. In a full storage the game
  shows the older slots all the same, and reads them from under the old name until there is space: what the player saves
  over or deletes stays so. When the browser does not answer for one of the files, the game starts without them; the slots
  the player then saves are the game's own, the older ones of the same name stay under the old name, the console names
  them, and the other slots still come. A file the browser cannot read at three starts in a row is left out from then on. A slot file that is
  damaged stops nothing: it is copied as it is with the others, the console names it, and the game reports it as any
  damaged slot. When every slot is damaged, none is copied. The browser's console says what was copied from which
  name, or why not.
- Slots name their game since this version. One that names neither this game nor an older name of it is never copied.
  Older slots and settings name none. So names that many games have ("New Project", "My Game", the templates' names, `var`, which a prebuilt
  build makes of a name without a Latin letter) are not looked for, not even when you write them; the build's log says it.
- A file the game writes itself (`data://progress.json`) is under no name: every version of the game finds it, and so do other games
  of the site. Put the game's name in the path.
- A compiled web build of a Build Profile whose Save Folder or Identifier is its own (a demo) is another game, as it always was:
  the name is the profile's Save Folder, else its Identifier (with `._web` when the project's ends so), and it looks for no saves of the full game. A prebuilt one shares the full game's saves.
- A project saved with Save Project As, or made from a template of yours, starts without these keys. In a folder copied by hand
  for another game, delete both lines before its first release.

### A desktop game that gets its first C++ script

The first C++ script turns a prebuilt build into a compiled one. With Save Location: User Folder both save in the
user data folder, and nothing moves. While it is not chosen, a prebuilt player saves in the folder it is started in,
always; a compiled build in the user data folder. A compiled build, and a prebuilt one whose project chose User
Folder since, copies the players' `SaveGame` slots and `UserSettings.xml` there. It only reads the old folder, and replaces and deletes nothing a player has.

- **The slots** are copied when the user data folder has no `saves/`: those of the folder the game is started
  in, else of the game's own folder. They appear together or not at all; only a slot file that cannot be read stays
  behind (below). While `saves/` is there, in any form,
  none are copied, so a player who deletes every save in the game does not get the old ones back.
- **Deleting by hand:** when a compiled build of this version has seen `saves/`, deleting that folder does not
  bring the old slots back either (a small file, `.jasperengine-saves`, says so). Without that file they are
  copied again: after deleting the whole user data folder, when only older compiled builds had run, or when
  `saves/` was made since the last start.
- **`UserSettings.xml`** is copied once, from the folder the game is started in, when the user data folder has
  none. When it cannot be read, the next start tries again, and never over one the game has written meanwhile. Any
  other failure is not tried again, as in older engines.
- **Files the game writes itself stay where they are** (`data://save.json`, `data://saves/slot1.json`), as do
  logs, caches and downloaded bundles. A compiled build does not see them: a game that keeps its progress in
  such files, not in SaveGame slots or UserSettings, starts without it after the change. They are in the folder
  the prebuilt build was started in.
- **A slot file that cannot be read** (a disk error, no permission, a link to a drive that is not there) is tried again a few times in the same start, for
  less than a second in all. Then the others are copied without it. It stays in the old folder, the log names it, and no later
  start copies it: by then the player may have newer saves. When it is the newest file of its slot, the game loads
  the slot's older one.
- **When the slots cannot be copied**, none are: on a full disk, when the folder cannot be listed, or when no slot
  file is a save that can be read. The game starts without them in the user data folder, the log says why, and the
  next start tries again. A save made meanwhile gives that folder its `saves/`: the old slots then stay in the
  old folder. A save that fails too does not: the game removes the `saves/` it made for it. Only when the game is
  killed during that first save can `saves/` stay without a save, and end the tries.
  When two copies of the game run at once and both find the disk full, removing that folder can make the other
  copy's save fail too, with an error; saves that are there are never touched.
- Each slot names its game since this version. Slots of another game are never copied; slots without a name
  are, but only from the game's own folder, as a home folder can hold those of other games.
- **A game folder that came with the developer's saves** gives them to a new player: a compiled build copies
  them as it would the player's own. `publish prepare` leaves them out (`W-PLAYER-DATA`). When you zip or upload
  the folder yourself, build again first, or delete `saves/`, `UserSettings.xml` and `.jasperengine-*` from it.

**Going back to a prebuilt build brings nothing back.** The prebuilt player shows what is in its own folder, and
the progress made in compiled builds stays in the user data folder. Once players have a compiled build, set
**Save Location** to User Folder, or **Build Method** to Compile, for every later release. In these cases too the last progress is on the disk, but
not the one shown:

| What happened | What is shown | Where the rest is |
|---|---|---|
| A compiled build, then a prebuilt one without User Folder | the prebuilt build's folder | the user data folder |
| Both have saves (older engines' builds of both methods, or a prebuilt release that ran after the copy), then a compiled build | the user data folder | the prebuilt build's folder |

Downloaded [content bundles](content-bundles.md) go to `data://bundles/` of the same folder
([specs/content-bundles.md](specs/content-bundles.md) R15): on Android the app's internal files
(`files/bundles/`), on iOS `Documents/bundles/`, on the web `/datafs/bundles/` (IndexedDB: every
file there is held in memory while the game runs, as the IndexedDB mount restores it at start). A
game that ships bundles keeps that folder out of the device's backups: iOS and macOS mark it
excluded from backup when the game starts (Apple's storage guidelines: content the app can download
again is not backed up), and Android's manifest names backup rules that leave out `files/bundles/`
(Auto Backup's 25 MB would otherwise be exceeded, and then nothing of the app is backed up). Saves
stay in the backups.

Nothing else in that folder is touched; a demo and its full game share it on purpose (progress
carries over); prefix slot names to keep them apart. Two copies of a desktop game writing one
folder at once: the last writer wins per generation.

**Slow browser storage** never makes a returning player a new one: a web game starts once the stored
files are loaded. After 3 s the page shows "Loading your saved games..."; after 10 s without a new file,
or at once when the browser breaks the loading off (it is tried again every 2 s), it also offers **Play
without saving**, and says that nothing done in that session will be saved. That session stores nothing
(SaveGame writes complete with `unavailable`) and takes nothing the storage answers later, so the two never
mix and the saves are there at the next start. `File` and `Json` writes to `data://` return `nil` and why
there, `System.syncFileSystem()` false; `SaveGame.delete` and `flush` return `false` with `unavailable`, and
`InputRecording.stop` returns `nil` and why. UserSettings can be read and set, and downloads to `data://`
(content bundles too) can be used; both end with the session. A page's own texts, or a translation, replace
these (Head Include or Custom HTML Shell; the box is `#jasperengine-user-data`):
`<script>window.jasperengine = Object.assign(window.jasperengine || {}, {userDataText: {loading: "...", choice: "...", play: "..."}})</script>`
(written so, it keeps the page's other texts, `noWebGLText` of docs/shipping.md).

**Several browser tabs** of a web game share the saves. A tab stores only the files it wrote and removes
only files it had, and loads what the other tabs stored before each store and when it is shown again. A
save never replaces another tab's, and the later one is the slot's newest. Of any other `data://` file
both tabs write, the last one stored stays, file by file: keep data that belongs together in one slot, or
the player ends up with one tab's `world.json` and the other's `player.json`. A deleted file goes from the
other tabs too; one that only went missing (the site's data was cleared, or a tab with an older build
stored without it) is stored again by a tab that still has it. `Engine.onUserDataChanged` runs, and the
Console warns once, when a tab loaded what another tab of the game stored: read a slot again there, every
namespace of it that the game keeps in memory, before writing over it. A write of one namespace leaves the
others as the other tab saved them. While the clock was ahead for one of two saves (set wrong once, or set
back between them) and the second tab saves before it has loaded the first one's, the save with the higher
time is the newest and the other one a backup (`SaveGame.getBackups`). A player who clears the site's data
closes the game's tabs first, else an open one stores its files again.

- **Web**: a write lands in memory, then the store asks the browser to store it; `onComplete`
  fires once IndexedDB has it. A full site storage completes it with code `quota` (*free space in
  the browser's site data or save less*). A store that failed is tried again by itself, first after a
  second and at most a minute apart, and once more as the page is hidden, so a file is not lost for want of a
  next write; the Console has one error for the whole time. A save whose `onComplete` had the error may be
  stored by a later try, and the game is not told again. With IndexedDB unavailable (private mode, storage off)
  writes complete with `unavailable` (*saves last until the page closes*) and stay readable for
  the session. The first write asks the browser to keep the site's data
  (`navigator.storage.persist()`); browsers may still evict a site nobody visits (Safari after 7
  days). Save while the game runs, not when it closes: a browser may drop what is written at that very
  moment (Firefox and WebKit, the engine of Safari, do). `SaveGame.storage()` returns `{used, quota}` from `navigator.storage.estimate()`.
- **Android, iOS**: the pause flush is synchronous; a write from `onPause` is flushed by the pause
  path. `SaveGame.storage()` returns the volume's free space (`free`) and `quota = -1`.

## The Saved Data window

**Window > General > Saved Data** shows the project's saved data, live while the game plays (at
most 4 refreshes a second; nothing while closed):

- **Save Slots**: Slot (a dot: written in this Play session), Version, Saved, Size, Backups,
  Status (OK, Recovered, Corrupt, Newer Version, Newer Format) and Title (`meta.title`). The
  toolbar has **Refresh**, **Open Folder** and **Clear All Saves...**.
- Selecting a slot shows its namespaces as a read-only tree (vectors as `(x, y, z)`, long strings
  cut with their size), **Copy as JSON**, the metadata and `requires`, and its **Backups**
  (generation, saved, version, size, Valid or Corrupt) with **Restore Backup** per row.
  **Delete Slot**, and under **Testing**, **Corrupt Newest Generation** (Truncate, Flip a Byte,
  Overwrite Header) to check that the game survives a damaged save.
- **PlayerPrefs**: every key and value, **Delete Key** and **Clear User Settings...**.

Delete Slot, Restore Backup, Corrupt Newest Generation and Clear All Saves are undo steps (Edit >
Undo puts the files back byte for byte); undo refuses when the game saved that slot since. A step
that fails partway (a slot that can't be deleted, a restore still writing after two seconds) says
so and stays one undo step for what it changed. Deleting a slot while one of its writes is still
running is refused; try again once it lands. Viewing a slot reads it without repairing it. Saved
data is not project content: these never mark a scene modified.

**Project Settings > Player > Saved Data** holds **Backups Kept** (2, 0-9) and **Max Slot Size
(MiB)** (8, 1-64); Play applies a change at its next write, and builds take them along.

Agents use the same operations through `user_settings` with `store: "saves"`
(`docs/mcp/guide/saved-data.md`).

## File format

A save file is little-endian: the magic `JSAV\r\n\x1A\n` (a text-mode copy or a cut download
breaks it), the format version (1), the generation, the time saved, the data version, the
metadata, then one section per namespace, and a footer with the XXH3-64 of everything before it
and `JSAVEND\n`. Readers check every length against the bytes left before they allocate. A value
is one JLV1 value (`engine/core/save/SaveValue.h`): equal values give equal bytes. Format 1 is
frozen by a committed golden file; a reader of format k reads every format up to k.
