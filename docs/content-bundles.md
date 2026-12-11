# Content bundles

How to split a game into parts that an installed game downloads and mounts: a minigame finished
after release, DLC, a fix of the menu or of a shared script, all without a store update
(docs/specs/content-bundles.md). Building the game itself is [shipping.md](shipping.md); agents:
`jasper://docs/shipping` (docs/mcp/guide/shipping.md), section "Content bundles".

## What a bundle is

A **bundle** is one or more scenes and everything those scenes use: their prefabs, materials,
textures, models, sounds, UI documents, fonts, data, the Lua scripts they run and the scripts
those require. The editor exports a bundle as one signed file per platform, `<name>-<platform>.jbundle`.
A built game that finds such a file in its bundles folder gains the bundle's scenes, assets and
scripts, or replaces what it already had with that newer build of the bundle.

- **`base`** is the bundle every project has without defining it: the start scene, the loading
  scene, every scene of Scenes In Build that no bundle names, and what belongs to the game as a
  whole (`main.lua` and what it requires, standalone prefabs, Always Include). It is always in the
  build, and its name is reserved. Updating the menu is exporting `base` again.
- **A bundle is self-contained.** It holds every file its scenes use, also when `base` or another
  bundle holds the same file. A mounted bundle needs nothing from any other bundle to run its
  scenes, only the player.
- **Shared files repeat on disk, not in memory.** Two bundles that use the same texture each carry
  a copy, so the download and the storage count it twice. At run time one copy serves every read
  (the newest, see [At start](#what-happens-at-start)), and it is loaded once.
- **Nothing changes without them.** A project with no bundle defined and no signing key builds
  exactly as before, and its game runs no bundle code beyond one check at start.

Hosting the files and downloading them is the game's job: any static file host works, and
`Http.download` writes them where the game reads them.

## Defining bundles

**Build Settings > Bundles** (the tab beside Build Profiles) lists the project's bundles with
`base` first. Each row shows its scenes, an estimate of its size and whether the build ships it
(**in build** or **download only**). Type a name and press **Add Bundle**; a row's context menu has
**Duplicate**, **Rename** and **Delete** (`base` has none: it has no file). Every edit is one undo
step. Each bundle is a file in `EditorSettings/Bundles/<name>.bundle`, committed with the project.

The fields of the selected bundle:

| Field | What it holds |
|---|---|
| **Scenes** | Scenes of Scenes In Build, picked with **Add Scene...**. A scene belongs to one bundle; the list says which bundle holds the others, and the start and loading scenes stay in `base`. Removing a scene from a bundle gives it back to `base`. A child scene of a bundle's scene goes with that bundle. |
| **Extra Paths** | Project-relative globs (`*` within a folder, `**` across folders) of files the scenes do not reach that the bundle must hold: files a script loads by a path built at run time. `base`'s are Project Settings > Player > Always Include. |
| **Include In Build** | On: player builds ship the bundle inside the game. Off (**download only**): the game gets it as a file. `base` is always in the build. |
| **Key** | **Project** (the default) or **Own**: see [Content protection](#content-protection). `base` is always Project. |
| **Data** | String keys and values the game reads before and after it mounts the bundle (`Bundles.list()`, `Bundles.info(path)`, the rows of `Bundles.compare`): a title for the download menu, a price id, an icon name. |

A name is 1 to 64 lowercase letters, digits, `-` and `_`. It is the bundle's identity on players'
devices: renaming an exported bundle makes a new bundle there, beside the old one.

Duplicate copies every field but the scenes (a scene belongs to one bundle).

Below the fields, **Contents** shows the number of files and their size, and **Show Files** lists
each file with **Size**, **Why** (what reached it: "Texture in scenes/Racing.scene", "literal in
shared/Cosmetics.lua:120") and **Also In** (the other bundles that hold it). The sizes are the
source files': the export cooks and compresses them, so a `.jbundle` is usually smaller.
**Warnings** lists what stops the export (red) and what the export will warn about, each opening
the file at its line.

Scenes In Build stays the list of every scene the game has: never take a scene out of the build
to make it a download, put it in a bundle.

## What the editor puts in a bundle

The editor computes a bundle's contents from its scenes; nothing is listed by hand but Extra
Paths. From each scene: the cooked scene and its child scenes, the prefabs it places and the ones
its script properties name, and every reference the asset index records (materials, textures,
models, audio, UI documents, stylesheets, fonts, data assets, ...). From each Lua script reached:
its `require`s, every string literal that names an existing file, and the paths it builds in code
(below). Then the same from every file reached, until nothing new is found. Shader variants are
the ones the bundle's scenes need; `base` adds the project's additions and the warm-up list.

The input actions and the audio mixer that Project Settings name are in every bundle, with a copy
of the project settings, so the settings a bundle was exported with always find their files.

Files no bundle reaches follow Asset Stripping: with **Ship All Assets** they go to `base`; with
**Referenced Only** they ship nowhere, except the files that mode never strips (Lua, data files),
which stay in `base`. Exclude From Build applies to every bundle and wins: a file a bundle needs
that Exclude From Build names stops the export (`E-BUNDLE-EXCLUDED`). With a Build Profile, its
Scene List and exclusions apply first, and a bundle scene the profile leaves out is not exported
for it.

### Paths built in Lua

A path a script builds in code becomes a pattern, with `*` for each part known only at run time,
and the bundle holds every existing file the pattern matches:

| In the script | The bundle holds |
|---|---|
| `"Models/Hats/" .. name .. ".glb"` | `Models/Hats/*.glb` |
| `string.format("Audio/Music/%s.ogg", id)` (also `fmt:format(...)`, `("..."):format(...)`) | `Audio/Music/*.ogg` |
| `local SFX = "Audio/Sfx/"` then `SFX .. "Coin.mp3"` | `Audio/Sfx/Coin.mp3` (a constant is a fixed part) |
| `local P = { hats = "Hats/" }` then `P.hats .. n` | `Hats/*` |
| `DIR .. (big and "A.png" or "B.png")` | `DIR/A.png` and `DIR/B.png` |
| `require("games." .. id)` | `games/*.lua`, from the Lua folder |
| `'url("/ui/' .. n .. '.png")'` | `/ui/*.png` |

A constant is a local never assigned after its declaration, a global assigned once in the file,
or a field of such a local's table constructor that the file never assigns. Only strings that read
as paths count: no `"Score: " .. n`, `"%d / %d"` or `n .. "px"`. A string is a path when it starts
with `asset://` or `lua://`, ends with a known asset or script extension, or has a literal folder
name followed by `/`.

The analysis does not follow values from function calls (other than `string.format`), function
parameters, loop variables, locals assigned again after their declaration, tables passed around,
or where a value goes after it is built. A path built from such values that has no fixed folder
and no fixed file name besides its extension would match every file, so it matches none and the
bundle warns **`W-BUNDLE-PATH-UNRESOLVED`** with the script and the line, once per place:

```lua
local function load(folder, name)
    return Texture(folder .. name .. ".png")     -- W-BUNDLE-PATH-UNRESOLVED: nothing fixed but ".png"
end
```

Fix it by writing a fixed folder into the path (`"Textures/Hats/" .. name .. ".png"`), or add the
files to the bundle's **Extra Paths** (`assets/Textures/Hats/**`).

### String Tables

A scene lists the String Tables its texts come from: **Scene Settings > Localization > String
Tables** (`set_scene_settings` `string_tables` for agents). A bundle holds the tables its scenes
list, plus every table whose keys the bundle's UI documents, Text components and Lua string
literals name (`<namespace>.<key>`, and the Default Table for a key with no namespace), with their
translations. It holds no other table: exporting a minigame does not carry the menu's texts.
A scene that lists a table the project no longer has stops the export
(`E-BUNDLE-STRING-TABLE-MISSING`). The languages, the default language, the Default Table and the
fonts are project settings and travel as the other settings do.

## Signing

Every bundle is signed, and a release player mounts only bundles signed with a key its build
lists. Before the first export, open **Build Settings > Bundles**, select any bundle and press
**Signing > Create Key...**:

- The **public key** joins `EditorSettings/BundleSigning.yaml`, which you commit. Every player build
  carries every key listed there.
- The **secret key file** is written outside the project (the dialog proposes
  `bundle-keys/<project folder>.jbkey` in the editor's user folder; Browse picks another place;
  a file inside the project is refused). It is never written into the project or a build and never
  logged. With Protect Content it also holds the content key.
- The editor finds the secret key file through the environment variable
  `JASPER_BUNDLE_SIGNING_KEY` (a path), else the per-user setting Create Key writes
  (`.jasperengine/user/build.yaml`). Set the variable on build machines and in CI. The **Secret Key
  File** row shows which one is in use.
- `jasperengine-editor bundle create-key --project P [--secret F]` does the same from a shell.

**A player build turns bundles on only when the project has a signing key**: it then ships
`bundles/index.json` with the public keys. A game built before the key existed never mounts a
bundle, so create the key before you build the game you release.

**Back up the secret key file.** Losing it means games already installed can never accept another
bundle (nor open one, with Protect Content) until an app update ships a new key.

**Rotation.** Create Key again adds a key and makes it the one that signs; the older keys stay
listed, so players built from then on accept bundles of either. Games installed before the new key
existed know only the older ones: they refuse what the new key signs (`bad_signature`), and so
does their `Bundles.compare` with a catalog it signs. A rotation therefore goes with an app update.
To keep updating older installs, export their bundles from a checkout of the project from before
the rotation (its `BundleSigning.yaml` names the old key as the signing one); the secret key file
keeps every seed Create Key added, so it signs with either. Removing a key from the list is not
offered in Build Settings yet.

## Exporting a bundle

Select the bundle and a platform in Build Settings and press **Build Bundle** (the window's Build
button becomes it while a bundle is selected). From a shell:

```
jasperengine-editor build --project MyGame --platform android --bundle minigame-n --out dist/android
jasperengine-editor build --project MyGame --platform linux --backend vulkan --bundle all --out dist/linux-vulkan
```

`--bundle all` exports `base` and every bundle. Agents: `build_project {bundle, platform}`.

An export writes into the output folder (Build Settings: the player's output folder with
`-bundles` added, `<output>-bundles`):

| File | What it is |
|---|---|
| `<name>-<platform>[-<backend>].jbundle` | The bundle. The backend is in the name only where the platform has several: `minigame-n-android.jbundle`, `minigame-n-web.jbundle`, `minigame-n-ios.jbundle`, `minigame-n-windows-d3d11.jbundle`, `minigame-n-linux-vulkan.jbundle`, `minigame-n-macos-metal.jbundle`. A platform's first backend is used when none is named (Windows d3d11, Linux glcore, macOS metal). |
| `bundles-<platform>[-<backend>].jcatalog` | The **catalog**: one entry per bundle exported into this folder for that target, replaced when the bundle is exported again, the others kept. It is signed with the project's key. |
| `<name>-<platform>[-<backend>].report.json` | The export report (below). |

A bundle is exported for one platform and one graphics backend: a Windows game that runs Vulkan
and D3D11 players needs a file of each. Each file of a bundle is stored compressed with
Zstandard, except files compressing saves less than 5% of (cooked textures, Ogg, MP3, PNG, video)
and files read in ranges (video, streamed sounds).

**The build stamp.** Every export has a build stamp, the time of the export in UTC seconds, the
same for every bundle of one export. On a device the higher stamp wins. `--stamp <n>` or the
environment variable `SOURCE_DATE_EPOCH` sets it: two exports of an unchanged project with the same
stamp give the same bytes. An export from an old checkout gets a new stamp and wins over what is
installed, so always export from the project as it is now; `bundle check` (below) shows what would
win before you upload.

**The export report** (`.report.json`, and the result of `build --bundle` and `build_project`)
gives the download size, the unpacked size, the bytes also held by other bundles, the categories
and largest files as the Build Report gives them, every packed file with its stored and unpacked
size and method, every source file with why it is in the bundle and which other bundles hold it,
the warnings, and the line of what the Lua compatibility check cannot see
([Compatibility](#compatibility-between-bundles)). The project's Download Budget applies to each
bundle (`W-BUILD-OVER-BUDGET`).

**Export checks.** An export fails, naming the cause and the fix, when the project has no signing
key, a scene is in two bundles, a bundle scene is not in Scenes In Build or is the start or
loading scene, a scene references a missing asset, or a file the bundle needs is excluded from the
build. It warns `W-BUNDLE-PATH-UNRESOLVED` and `W-BUNDLE-CPP-SCRIPT` (a bundle scene uses a C++
script: the bundle then mounts only on players built with that class).

**Inspecting files.**

```
jasperengine-editor bundle info minigame-n-android.jbundle --project MyGame [--extract DIR]
jasperengine-editor bundle info bundles-android.jcatalog --project MyGame
jasperengine-editor bundle check new/base-android.jbundle new/minigame-n-android.jbundle --base path/to/game-build --project MyGame
```

`bundle info` prints a bundle's or a catalog's envelope, manifest summary or entries, and checks
its signature against the project's keys. `bundle check` runs a player's resolution over the
files (and, with `--base`, the bundles a build folder embeds): the active build of each name,
every bundle's status, which bundle serves each path several hold, and every Lua break with its
reason. It assumes a player with every module and C++ script class. Run it on the files you are
about to upload together with what players have. `python3 tools/jpak.py list <file>.jbundle`
lists an unencrypted bundle's files.

## What a game build ships

With a signing key, a player build (prebuilt or Compile, and a source export) ships `base` and
every **Include In Build** bundle. Their files are stored once, in the layout of a build without
bundles (loose files, or `content.jpak` with Pack Content and on the web; on Android the APK's
assets or the App Bundle's `game_content` pack), with one manifest per bundle beside them
(`bundles/<name>.json`) and `bundles/index.json`. The files that only a download-only bundle holds
do not ship. `content-manifest.json` and its checks cover what ships, as before.

A project that defines bundles but has no signing key builds as if it had none: every scene ships.

## Hosting

Upload, for each platform (and backend) you ship, the `.jbundle` files and the `.jcatalog` of that
folder to any static file host or CDN, side by side. The engine does not need a server of its own:
the game downloads the catalog, compares it with what it has, and downloads the files it wants.
Your server decides who gets what: serve a catalog per app version (see
[Engine compatibility](#engine-compatibility)), and for bundles with their own key, the key to
players entitled to it.

Export every bundle of one platform into the same folder so its catalog lists them all. Exporting
into a folder whose catalog the project's keys do not verify replaces that catalog
(`W-BUNDLE-CATALOG-REPLACED`).

## The game side

The `Bundles` table (C++: `jasperengine::Bundles`, `engine/core/bundle/Bundles.h`):

| Call | Returns |
|---|---|
| `Bundles.directory` | `"data://bundles/"`: where bundle files go |
| `Bundles.list()` | every bundle the game knows (built in, or a file of the directory), the newest build of a name first: `name`, `stamp`, `version`, `source` (`"embedded"` or `"file"`), `path`, `status`, `data`, `scenes` (names), `privateModules`, `reason` |
| `Bundles.get(name)` | the one of that name in use, else the newest the game knows; `nil` when none |
| `Bundles.info(path)` | a file of `data://` read without mounting it: `name`, `stamp`, `version`, `platform`, `shaderLanguage`, `data`, `scenes`, `downloadSize`, `unpackedSize`, `locked`, `compatible`, `reason` |
| `Bundles.compare(catalog)` | the catalog file's bytes, or a `data://` path to it, compared with what is installed: one row per bundle (below) |
| `Bundles.mount(path [, options] [, callback])` | verifies a file of the directory off the main thread, mounts it, then calls `callback(result, err)` on the main thread |
| `Bundles.unlock(name, key [, {remember = true}])` | gives a locked bundle its key and mounts it |
| `Bundles.forget(name)` | deletes a remembered key |
| `Bundles.remove(name)` | deletes that name's files (a mounted one stays until the game ends) |
| `Bundles.enable(name)` | a bundle startup protection disabled goes back on probation, from the next start |
| `Bundles.markHealthy()` | this start is healthy now (see [Startup protection](#startup-protection)) |

A call that fails returns `nil` and an error table `{code, message}`; the message names the fix.
`mount`'s `options` are `apply` (`"next_start"` or `"when_mounted"`; default: Apply Updates),
`key` and `remember`; its result has `name`, `stamp`, `status`, `activated` (bundles that became
active), `reloaded`, `failedToReload`, `waitingForRestart` and `scenes` (the scenes it made
loadable). A game built without a signing key answers every call with `not_available`, and
`Bundles.list()` is empty.

### A complete download menu

The script below runs in the menu scene. It downloads the catalog from your host, updates the
bundles the device has, and downloads a minigame when the player picks it, with progress and an
answer for every outcome. The download, the mount and the scene load are the calls the engine's
end-to-end test runs in a real player.

```lua
---@class BundleMenu : ScriptInstance
local BundleMenu = {
    properties = {
        -- one catalog per platform; the bundle files sit beside it
        { name = "catalogUrl", displayName = "Catalog URL", type = "string",
          default = "https://cdn.example.com/mygame/android/bundles-android.jcatalog" },
    }
}

local function folderOf(url) return url:match("^(.*/)") end

function BundleMenu:init()
    self.rows = {}          -- the catalog's rows, by bundle name
    self.progress = nil     -- 0..1 while a download runs
    self.message = ""       -- what the menu shows the player
end

function BundleMenu:start()
    -- the menu is up: the bundles that started with it are healthy (startup protection)
    Bundles.markHealthy()
    self:checkCatalog()
end

-- 1. Ask the host what exists. Offline, the game plays with what it has.
function BundleMenu:checkCatalog()
    -- your server may answer per app version: ?app=1.4.0
    local url = self.catalogUrl .. "?app=" .. System.getAppVersion()
    Http.get(url, {responseType = "binary", owner = self}, function(res)
        if not res.ok then
            Log.warn("catalog: " .. res.error)
            return
        end
        local rows, err = Bundles.compare(res.body)
        if not rows then
            -- bad_signature: not signed by a key this build knows; wrong_platform: another platform's catalog
            Log.warn("catalog refused: " .. err.code .. ": " .. err.message)
            return
        end
        for _, row in ipairs(rows) do
            self.rows[row.name] = row
            if row.status == "update_available" then
                self:download(row)                    -- a newer build of something installed
            elseif row.status == "incompatible" then
                -- row.code: needs_app_update (update the app) or wrong_platform (wrong catalog)
                Log.print(row.name .. ": " .. row.reason)
            end
            -- not_installed: offered in the menu (row.data has its Data rows);
            -- up_to_date, installed_newer: nothing to do;
            -- disabled: this build failed to start twice here: do not download it again
        end
    end)
end

-- 2. Download one bundle and mount it. A new name gets its own file per build, so the build
--    before it stays on the device until the new one has started well.
function BundleMenu:download(row, onMounted)
    local path = Bundles.directory .. row.name .. "-" .. row.catalogStamp .. ".jbundle"
    self.progress = 0
    Http.download(folderOf(self.catalogUrl) .. row.file, path, {
        owner = self,
        onProgress = function(req, received, total)
            if total > 0 then self.progress = received / total end
        end,
    }, function(res)
        self.progress = nil
        if not res.ok then
            self.message = "Download failed: " .. res.error
            return
        end
        Bundles.mount(path, {}, function(result, err)
            if err then
                self:mountFailed(row, err)
                return
            end
            if result.status == "pending_restart" then
                self.message = row.name .. " is updated from the next start"
            end
            if onMounted then onMounted(result) end
        end)
    end)
end

function BundleMenu:mountFailed(row, err)
    if err.code == "needs_app_update" or err.code == "wrong_platform" then
        self.message = "Update the game to play " .. row.name
    elseif err.code == "restart_required" then
        self.message = row.name .. " is ready from the next start"
    elseif err.code == "needs_update" then
        self.message = row.name .. " needs a newer version: try again later"
    elseif err.code == "bad_signature" or err.code == "corrupt" then
        Bundles.remove(row.name)                   -- a damaged download: the file is deleted
        self.message = "The download was damaged, try again later"
    else
        self.message = err.message
    end
    Log.warn("mount " .. row.name .. ": " .. err.code .. ": " .. err.message)
end

-- 3. The menu's button for a minigame: play it, downloading it first when needed.
function BundleMenu:play(bundleName, sceneName)
    local installed = Bundles.get(bundleName)
    if installed and installed.status == "active" then
        SceneManager.loadScene(sceneName)
        return
    end
    local row = self.rows[bundleName]
    if not row or row.status == "incompatible" or row.status == "disabled" then
        self.message = bundleName .. " is not available"
        return
    end
    self:download(row, function(result)
        SceneManager.loadScene(sceneName)
    end)
end

return BundleMenu
```

`Bundles.mount` takes only files directly in `Bundles.directory` with the `.jbundle` extension
(`not_in_bundle_directory` otherwise). `Http.download` writes `<path>.part` and renames it when the
download is complete, so the game never sees half a bundle. Name each download after its build
(`<name>-<stamp>.jbundle`, as above): a file being replaced while the game has it mounted cannot be
overwritten on Windows, and the earlier file is what [startup protection](#startup-protection)
falls back to.

### Statuses and error codes

The status of a bundle (`Bundles.list()`, `Bundles.get`, a mount's result), and the error codes a
call returns:

| Code | What it means | What the game does |
|---|---|---|
| `active` | In use: its scenes load and its files are read. | Nothing. |
| `superseded` | Another build of its name is active: a newer one, or this file is older than what is in use. | Nothing; the file is deleted once a newer build has started well. |
| `pending_restart` | Mounted while the game runs as a newer build of an active bundle: it takes part from the next start. | Tell the player the update applies at the next start, or carry on. |
| `disabled` | Startup protection turned this build off after two failed starts; the build before it runs. | Download a newer build, or `Bundles.enable(name)` to retry it. `Bundles.compare` reports that build as `disabled`, so the game does not download it again. |
| `locked` | Its key is its own and has not been given. | Get the key from your server, then `Bundles.unlock(name, key)`. |
| `needs_update` | A single-copy module it uses changed incompatibly in a newer bundle ([Compatibility](#compatibility-between-bundles)), or it was exported by an editor of an older content format. The reason names the module and what is missing. | Download a newer build of it. |
| `needs_app_update` | The player cannot run it: a newer content format, a player module this player leaves out, a C++ script class it does not have. | Ask the player to update the app; do not download it again. |
| `wrong_platform` | Exported for another platform, graphics backend or texture format. | Download the file of this platform; check the catalog URL. |
| `bad_signature` | Not signed, changed since it was signed, or signed by a key this build does not list. | `Bundles.remove(name)` (the file is not in use, so it is deleted at once) and download it again; if it stays, the file on the host was signed with another key. |
| `bad_key` | The key given to `Bundles.unlock` or `mount` does not open it. | Ask your server again. |
| `corrupt` | A file of it failed its check when it was read, or it cannot be read. The reason names the file. | `Bundles.remove(name)`: a mounted bundle's files are deleted when the game ends, so download it again after the next start. |
| `restart_required` (error only) | A mount while the game runs found that the bundle needs a newer copy of a single-copy module than the running one. It takes part from the next start. | Tell the player to restart. |
| `not_in_bundle_directory` (error only) | The path is not a `.jbundle` file directly in `Bundles.directory` (`info` and `compare`: not a `data://` path), or no file of that name is there (`remove`, `unlock`). | Download into `Bundles.directory`. |
| `not_available` (error only) | The game has no bundles (it was built without a signing key), or the call asks for what this player does not do (the message says which). | Build the game with a signing key; follow the message. |

`Bundles.compare` returns one row per bundle of the catalog: `name`, `file` (to download beside
the catalog), `version`, `downloadSize`, `unpackedSize`, `sha256`, `data`, `installedStamp` (0:
none in use), `catalogStamp`, `ownKey` (it needs `Bundles.unlock`), `status`, and with
`incompatible`, `code` and `reason`:

| Row status | Meaning |
|---|---|
| `not_installed` | No bundle of that name is in the build or on the device. |
| `update_available` | The catalog's build is newer than the one in use. |
| `up_to_date` | That build is in use, or mounted and waiting for a restart. |
| `installed_newer` | The device has a newer build than the catalog (an old catalog, replayed, is harmless). |
| `disabled` | That build is on the device and startup protection disabled it. |
| `incompatible` | This player cannot mount that build: `code` is `needs_app_update` or `wrong_platform`. |

`Bundles.compare` reads no network and no file but the catalog and the bundle state. It refuses a
catalog whose signature fails (`bad_signature`), one of another platform or backend
(`wrong_platform`), and one of a newer catalog format (`needs_app_update`). A file of the
catalog's build that is on the device but not in use (locked, `needs_update`, `corrupt`) gives
`update_available`: look at `Bundles.get(name).status` before downloading it again.

## What happens at start

At every start the player gathers the bundles built into the game and the `*.jbundle` files of
`data://bundles/`, and checks each file's signature against the keys of the build (nothing is
trusted from an earlier run). A file is a candidate when its signature verifies, it fits this
player (platform, graphics backend, texture formats, content format, player modules, C++ script
classes) and startup protection has not disabled it.

- **For each bundle name, the highest build stamp is active**; the other builds of that name are
  superseded and not read. A file of `base` with a newer stamp than the build replaces the
  build's menu; an older one is ignored.
- **Newest wins, per file.** A file held by several active bundles is read from the bundle with
  the highest stamp (a tie goes to the name that sorts first). Scenes, prefabs and String Table
  namespaces held by several bundles come from the newest the same way.
- **Order never matters.** The result is the same whatever order files were downloaded or
  mounted in.
- **A newer file replaces, it does not take away.** What the build itself holds and no active
  bundle file holds stays usable: a file, script or scene you deleted from `base` before exporting
  it again is still in games built earlier.
- **Settings.** The project settings applied at start are those of the active bundle with the
  highest stamp, so a minigame that needs a new layer or collision pair works on an old install
  after a restart. The window, the app's identity and storage folder, logging and crash reporting
  are read before the bundles mount and always come from the build. The start scene comes from
  the active `base`.
- **Every read is checked.** Each file of a downloaded bundle is checked against the hash its
  signed index records every time it is read, so a file changed on the device after the download
  is caught too (`corrupt`). Files built into the game are trusted as the app's own package is.

The log names what it found: `Bundles: 1 embedded, 2 files in <folder>; active: base 1000
(embedded), minigame-n 2000 (file)`, then a line for each file that is not used and why. A
Development Build started with `--allow-unsigned-bundles` also mounts unsigned files; a release
player never does. `--scene <name>` picks a scene of the build's own list.

## Updating content

Export the bundle again and upload the new file and the catalog: a newer stamp wins at the next
start, on every device that downloads it. Updating the menu, a shared script or the project
settings is exporting `base` again. There is no separate kind of update bundle.

A file mounted while the game runs (`Bundles.mount`) makes a new bundle name active at once: its
scenes load and the files only it holds become readable. What happens to content the game already
has, when the file holds newer copies of it or is a newer build of an active bundle, is
**Project Settings > Player > Bundles > Apply Updates** (`Bundles.mount(path, {apply = ...})`
overrides it for one call):

- **At Next Start** (the default). Nothing already in use changes: newer copies of files, a newer
  build of an active bundle (`pending_restart`) and newer settings wait for the next start. The new
  bundle's Lua is checked against the modules as they run now, so a bundle that needs a newer copy
  of a shared module gets its own copy, or `restart_required` when that module is single-copy.
- **When Mounted.** The game is brought to the new content at once, between frames with no load
  in flight, exactly as a start would choose it. Every Lua module and attached script whose copy
  changed is hot reloaded (instances keep their identity and field values, modules keep their
  tables; a module that fails to reload keeps its old code and is reported in `failedToReload`);
  a file not loaded yet is read from its new copy when it loads; an asset in use keeps its old copy
  until nothing uses it, in practice the next scene load; a loaded scene is not rebuilt, and loading
  it again gives the new one. Tags, layers, sorting layers, collision matrices, shader globals and
  input actions apply at once; physics capacities, the window and the audio device wait for the
  next start (`waitingForRestart`). A bundle the Lua check would now refuse stays as it was for this
  session. A module that keeps state must survive a reload as it does in the editor's Play
  (`onReload`: docs/mcp/guide/lua-api.md, section 7).

## Compatibility between bundles

Files need no rule: a bundle always holds its own copy of every file it uses, so nothing it needs
goes missing, and the newest copy is the one read. Lua modules shared between bundles need one:
a menu exported in June may have changed a module that a minigame exported in March still calls.

At export, the editor reads every Lua file of the bundle and records in it what the file **uses**
from each module it requires (`M.name`, `M:name(...)`, `M["name"]` on a local bound to
`require("...")`, and `require("...").name`) and what it **exports** (`function M.name`,
`M.name = ...`, the fields of the returned table). On the device, each bundle is checked against
the newest copy of every module it requires. A bundle is **broken** against that copy when a name
it uses is not exported there, or when the two copies have different `---@compat` numbers. A
broken bundle runs **its own copy** of the module: a second instance, loaded from its own file,
whose own `require`s resolve the same way. `Bundles.list()` names such modules in
`privateModules`. The check works both ways: a new bundle is also protected from an older module
that lacks what it uses.

An attached script (a Script component in a bundle's scene) is checked the same way: by its
`---@compat`, and by the properties the bundle's scenes set on it, which the newest copy must still
declare with the same type. A broken scene instantiates the bundle's own copy of the script.

### `---@single_copy`

A module that keeps state for the whole game must never run twice: two instances would each hold
half the truth. Mark it with a line `---@single_copy`:

```lua
-- shared/Wallet.lua: the player's coins, for the menu and every minigame
---@single_copy
local Wallet = { coins = 0 }
function Wallet.add(n) Wallet.coins = Wallet.coins + n end
function Wallet.spend(n) ... end
return Wallet
```

When a single-copy module (marked in either copy) breaks a bundle, the bundle is not mounted: its
scenes do not register and it reports `needs_update`, naming the module and the missing names,
until a newer build of it is installed (`restart_required` when it was mounted while the game
runs). Typical single-copy modules: currencies and wallets, inventory, the audio manager, ads,
in-app purchases, analytics, save data. A module of helper functions without state (math, string
formatting) does not need it: a bundle that runs its own copy of it is fine.

**`base` is never refused because of another bundle.** When `base` would be broken against the
newest copy of a single-copy module that another bundle supplies, that bundle is refused instead
(`needs_update`, naming `base`, the module and what is missing), so the game always has its menu.
A newer build of `base` itself that changes a single-copy module refuses the older bundles that
need the old one.

### `---@compat`

A line `---@compat <n>` (a whole number; 0 without one) marks a change the analysis cannot see.
Raise it when a function keeps its name but changes what it does (`Wallet.price` now returns cents,
not coins), or when an attached script renames a callback: every bundle exported with the old
number is then broken against the new copy and runs its own (or is refused, for a single-copy
module).

### What is not detected

The check reads names, not behaviour. It does not see:

- methods called on objects (`local w = Wallet.new(); w:spend(3)`);
- names built in code (`M["get" .. kind]`);
- a callback of an attached script that was renamed;
- a function that kept its name and changed its behaviour.

The last two are what `---@compat` is for. A module whose returned value the analysis cannot follow
(it returns a function, a call's result or a table with a metatable, or stores its table elsewhere)
has open exports: no name can be missing from it, so only `---@compat` breaks bundles against it.
The export report repeats this list. Before you upload, `bundle check` with the new files and the
ones players have prints every break it finds.

Inside the game, `package.loaded[name]` is the instance the calling script's bundle sees, and
`pairs(package.loaded)` lists only the modules no bundle holds.

## Startup protection

A new bundle file is **on probation** until the game has started with it: the start scene has
loaded and ten seconds have run without a script error, or the game called
`Bundles.markHealthy()`. A start with a bundle on probation **fails** when the session ends
uncleanly before that (a crash, a kill) or a Lua error is raised in that window. A quit or a
suspend the platform reports does not count, and the ten seconds do not run while the app is in the
background.

After **two failed starts** the bundle file is **disabled**: the build before it runs again (an
older file of that name, else the build's own), and `Bundles.list()` shows it `disabled`. A failed
start counts against every bundle on probation in it. `Bundles.enable(name)` puts a disabled
bundle back on probation with its count at zero, from the next start, so a game can retry them one
at a time. Once a newer build has passed probation, the older files of its name are deleted.

A bundle mounted while the game runs is not on probation in that session: its probation is the
next start. Bundles built into the game are never on probation. Call `Bundles.markHealthy()` when
the game knows it started well (the menu is up and responds), so a slow first scene does not keep
the window open.

## Removing bundles

`Bundles.remove(name)` deletes every file of that name in `Bundles.directory`. A mounted bundle
stays in use until the game ends; the files go at the end of the session (on Windows, at the next
start when a file is still open). A bundle built into the game cannot be removed. Nothing can be
unmounted while the game runs.

## Engine compatibility

A bundle records what it needs, and a player refuses one it cannot run (`needs_app_update` or
`wrong_platform`, with the reason) before mounting it:

- **The content format.** Every build of this editor writes content format 1.15 (prefabs are known
  by their GUID: their files are `prefabs/<guid>.jpfb`, and Lua's prefab ids are handles of the
  running game). A bundle of a newer major needs an app update; one of an older major needs a new
  export. Keep exporting bundles with the editor version that built the game players have; a newer
  editor's content may use what the installed player skips.
- **The player modules.** A prebuilt build picks the smallest player that holds what the build
  reaches (Strip Engine Code). A download-only bundle that needs a module the shipped player left
  out (the HTML UI, video, 3D or 2D physics) cannot mount. A game that will get bundles using
  other modules than its first release turns **Strip Engine Code** off, or reaches those modules
  from `base`.
- **C++ script classes.** A bundle holds no native code. Its scenes may only use C++ scripts the
  installed game was compiled with (`W-BUNDLE-CPP-SCRIPT` at export).
- **The platform, graphics backend and texture formats** of the export.

Gate bundles by app version on your server: serve each app version the catalog of bundles exported
for it. `Bundles.info(path)` and the catalog's rows say whether this player can mount a bundle
before it is downloaded.

## Platform notes

- **Android**: bundles built into the game are read from the APK (or the App Bundle's
  `game_content` pack); downloaded ones from the app's internal storage (`data://` is its files
  folder), which uninstalling the app or clearing its data deletes. Store delivery (Play Asset
  Delivery's on-demand and fast-follow packs) is not used; the install-time `game_content` pack is
  unchanged.
- **iOS**: `data://` is the app's Documents folder, which iOS backs up: downloaded bundles are
  backed up with it.
- **Web**: `data://` is IndexedDB, mirrored in the page's memory, so every downloaded bundle stays
  in memory for as long as the page runs, on top of what the game loads. A web game has at most
  2 GB of memory, and mobile browsers stop pages well before that: keep the bundles a web game
  downloads small, a few tens of MB each, and their total well under the memory the game itself
  needs. The browser's storage quota limits them too.
- **Desktop**: downloaded bundles live in the game's data folder (the start's log line names it).
- **Stores**: both stores allow downloading interpreted code that does not change what the app
  is; you answer for your own use.

## Limits

- No native code in a bundle: no C++ scripts, native plugins or engine. A bundle is scenes,
  prefabs, assets and Lua.
- No unmounting while the game runs; removal takes effect at the next start.
- A bundle downloads whole: no download of only the files that changed, and files two bundles
  share are stored twice on the device.
- Store delivery systems (Play Asset Delivery on demand, iOS On-Demand Resources) are not used.

## Testing in the editor

In editor Play every bundle's content is the project's, and `Bundles.list()` reports the
project's bundles as mounted. To test a download flow, turn on **Simulate Not Installed** for a
bundle (per user, not saved in the project): its scenes then fail to load as they would in a
player, until the game mounts a `.jbundle` file of that name from its Play data folder. The file is
verified; the content still comes from the project.

While a scene of a bundle runs in Play, the editor records the content files it opens. After Stop
it lists the ones the scene's bundle does not hold (a path the analysis could not see), in the
Console and in the bundle's Warnings, with **Add To Extra Paths**. The trace is kept under
`.jasperengine/`, costs nothing outside Play and never ships.

On a real build: build the game, export the bundles with a later stamp, and put the files in the
game's bundles folder (agents: `run_build {bundles}`), or serve them locally and let the game
download them.

## Troubleshooting

| Code | Cause | Fix |
|---|---|---|
| `E-BUNDLE-NAME` | A bundle named `base`, two bundles of one name, or a name with other characters than lowercase letters, digits, `-` and `_`. | Rename it. |
| `E-BUNDLE-DEFINITION` | The bundle's definition is invalid (no scene, an invalid Extra Paths glob, an empty or repeated Data key, Key Own on `base`, an unreadable file). | The message names the field. |
| `E-BUNDLE-SCENE-NOT-IN-BUILD` | A bundle scene is not in Scenes In Build. | Add it to Scenes In Build, or remove it from the bundle. |
| `E-BUNDLE-SCENE-UNKNOWN` | A bundle names a scene the project no longer has. | Remove it from the bundle. |
| `E-BUNDLE-START-SCENE` | A bundle names the start or the loading scene. | Remove it: `base` holds them. |
| `E-BUNDLE-SCENE-TWICE` | A scene is in two bundles. | Keep it in one. |
| `E-BUNDLE-MISSING-ASSET` | A bundle's scene or prefab references an asset that is missing. | Point the reference at an asset or clear it (Window > Assets > Missing Assets). |
| `E-BUNDLE-EXCLUDED` | A file the bundle needs is excluded from the build (Exclude From Build, a Build Profile). | Remove the exclusion or the reference. |
| `E-BUNDLE-STRING-TABLE-MISSING` | A scene lists a String Table the project does not have. | Remove it from the scene's String Tables, or restore the file. |
| `W-BUNDLE-PATH-UNRESOLVED` | A script builds a path from values known only at run time. | Write a fixed folder into the path, or add the files to Extra Paths. |
| `W-BUNDLE-CPP-SCRIPT` | A bundle scene uses a C++ script. | Ship a player built with that class, or use a Lua script. |
| `W-BUNDLE-CATALOG-REPLACED` | The output folder's catalog was not one the project's keys verify, and was replaced. | Export every bundle of the platform into one folder. |
| `W-BUNDLE-EMBEDDED-MISSING` | A player build could not find some files of a bundle it ships. | Build again; report it if it stays. |
| `W-BUILD-OVER-BUDGET` | A bundle downloads more than the Download Budget. | Move scenes to another bundle, or raise the budget. |
| No signing key | Build Bundle is disabled; the export fails. | Build Settings > Bundles > Signing > Create Key, or set `JASPER_BUNDLE_SIGNING_KEY`. |

In a game, the log's `Bundles:` lines name every file that is not used and why, every failed start
counted, and every bundle disabled.

## Content protection

**Project Settings > Player > Build > Protect Content** encrypts what release builds and bundles
ship and turns their Lua into bytecode: [shipping.md, Content protection](shipping.md#content-protection).
It does not make taking the content impossible. A bundle whose **Key** is **Own** is encrypted
with a key of its own, written beside it as `<file>.jbundle.key` (64 hex digits) and never into a
build: it is `locked` on a device until the game gives it that key from your server with
`Bundles.unlock(name, key)` or `Bundles.mount(path, {key = key})`. Without `{remember = true}` the
key is never written to the device and the bundle is locked again at the next start (your server
can take access back); with it, the key is kept encrypted in the bundle state file and the bundle
opens at later starts with no network, until `Bundles.forget(name)`. A locked bundle takes no part
in a start, and `Bundles.info` gives only its name, stamp, platform and shader language. `base`
cannot have its own key: the first start has none.

## How it is stored

For the curious; the detail is in docs/specs/content-bundles.md.

- **`EditorSettings/Bundles/<name>.bundle`**: YAML, `formatVersion: 1`, `scenes` (GUID and path),
  `extraPaths`, `includeInBuild`, `data`, `key`; keys a newer editor adds are kept.
- **`EditorSettings/BundleSigning.yaml`**: the public keys (`id`, `publicKey`, `created`) and which
  one signs.
- **`.jbundle`**: a pack of format version 2 (the `.jpak` magic). A 72-byte header, a clear
  envelope (build stamp, the id of the key that opens it, name, platform, shader language), each
  file's stored bytes (Zstandard or as they are, encrypted when protected), an index with each
  file's path, sizes, method and the SHA-256 of its stored bytes, and an 80-byte signature trailer
  over the header, the envelope and the index. The bundle's manifest is the entry `bundle.json`:
  name, stamp, version, platform, shader language, texture families, content format, player
  modules, C++ classes, scenes, prefabs by GUID, Data, the project settings, String Tables, and per
  Lua file its uses, exports, compat and single-copy mark.
- **`.jcatalog`**: a 116-byte header (`JCAT`, version, flags, the signer's key id, the signature,
  a nonce) and the catalog's JSON, encrypted with Protect Content. The signature covers every byte
  of the file but itself.
- **In a build**: `bundles/index.json` (the build's stamp, the embedded bundles' names, every public
  key) and `bundles/<name>.json` (each embedded bundle's manifest).
- **On a device**: `data://bundles/*.jbundle` and `data://bundles/bundle-state.json` (probation,
  failed starts, disabled files and remembered keys), written so that a crash never leaves it
  half-written.
