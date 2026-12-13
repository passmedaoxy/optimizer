# How Optimizer works

A tour of the code for anyone who wants to change it or build on it. Read the first two
sections and you'll know where almost everything lives.

## The big picture

Optimizer is one Windows exe (C++20, no DLLs) that runs as administrator. It sits in the
tray, waits for a game you've added to start, applies the tweaks in your preset, and puts
every one of them back when the game closes.

It runs as two processes from the same exe:

- **The launcher** (`optimizer.exe` with no arguments) starts the worker and restarts it if
  it crashes or asks to reload.
- **The worker** (`optimizer.exe --worker`) does everything else, on a few threads. Only one runs at
  a time: starting Optimizer again just shows the window of the one that's running.
  - `optimizer_loop` waits for a game, applies the tweaks, watches the game, and restores
    everything when it closes.
  - `command_loop` runs commands typed on the Output page.
  - the tray thread, which also draws the window (Dear ImGui on DirectX 11).
  - `auto_discovery_loop`, which notices unknown games and offers to add them.

The code is split in two halves that only talk through one header:

| Folder | What's in it |
|---|---|
| `engine/` | Everything that touches Windows: the tweaks, sessions, config files, the updater. One file per area (`cpu.cpp`, `network.cpp`, `session.cpp`...). `engine.h` lists what the files share. |
| `ui/` | The window: pages, widgets, animation, the seasonal looks. One file per page. |
| `ui/ui.h` | The **bridge**: the only functions the window may call into the engine (`bridge::*`). |
| `dev/` | The preview harness: the real window running on fake data, no admin needed. |
| `resources/` | The icon, the embedded fonts, the exe's version info. |
| `third_party/` | Dear ImGui, nlohmann/json, NVIDIA's NVAPI headers. Don't edit. |
| `relay/` | The feedback relay (a Cloudflare Worker), for official builds. |
| `fork.h` | Where builds update from and whose name is on them. Change it if you fork. |

Settings and history live in `%LOCALAPPDATA%\Optimizer\` (config.json, games.json,
presets.json...), never next to the exe. The original settings live somewhere else, in
`%ProgramData%\Optimizer-passmedaoxy\` (see below).

## Running as administrator, safely

Optimizer runs as administrator, and every other program you run can change the files in your
user folder. So those files are never trusted with more than they should be:

- **Originals and one-time fixes** (`originals.json`, `system_fixes.json`) are written back into
  Windows as they are, so they're kept in a folder only administrators can change: `SAFE_DIR`,
  one per user. `prepare_safe_dir` (`engine/core.cpp`) makes it at startup, and moves aside one
  that another program made. Anything new that gets written back into Windows belongs there.
- **Files in AppData** only pick from what Optimizer knows: which tweaks, which games, which
  colors. What 3.3 and older left there is only read once, and only for settings those versions
  changed (`old_reg_ok`).
- **Opening something for the user** (a link, a folder, a game, an app that was closed) goes
  through `open_as_user`, so Explorer opens it without administrator rights. Never `ShellExecute`.
- **Programs and DLLs** are started and loaded by their full path in System32, never by name
  alone, and scripts never run from Temp.
- **Deleting** (shader caches) skips a folder that's really a link to somewhere else.

## The one rule: everything goes back

Every change Optimizer makes remembers what was there and puts exactly that back. A change
that can't be put back doesn't get made.

- **Every change goes through the framework's store** (`framework/`, `originals.json`). Each
  change saves what it replaces first (to disk, before anything changes), with who owns it and
  for how long: a game session, while Optimizer runs, or kept until you turn it off. A setting
  goes back only when its last owner lets go, newest first, and only counts as back once
  reading it gives the original. If Optimizer or the PC crashes mid-game, the next start reads
  the store and puts everything back.
- **The end of a session, quitting, the panic hotkey and crash recovery** all use the same few lines
  (`put_back_session` in `engine/session.cpp`): stop what ran during the session, then let go of
  everything the session holds in the store.
- **Never write a setting directly in a tweak, and never "restore" by guessing a default.** A
  registry value is put back with its exact type and data, or deleted if there was none; a power
  plan value goes back into the plan it came from.
- **Windows tools** (netsh, powercfg, bcdedit) run through `run_system_tool`, never `system()`
  or PowerShell (hidden shells are what antivirus flags).

The **Keep on** settings (the code calls them "always on") are in the same store, kept until you turn them off, so crash
recovery leaves them alone, and a game session can share a setting with them without undoing it.
The **System checks** fixes keep their originals in `system_fixes.json`. Each has an undo, and
uninstalling runs all of them.

## Adding things

**A tweak** (something applied while a game runs):
1. A row in `TWEAKS` (`shared/tweak_defs.h`): its key, name, description, what it does and what it
   costs, its category, on/off for Safe, Balanced and Aggressive, and how it applies. The presets,
   the Tweaks page and the hardware locks are all built from this one row.
2. Its changes in `tweak_changes` (`engine/tweaks.cpp`), under the same key. A change is one setting
   and the value to write (`fw::Change::reg_dword`, `power_ac`, `priority`...).

That's all: a session goes through the table, makes the changes of every tweak that's on, and the
framework saves what each one replaces and puts it back. There's no restore to write. A tweak that
isn't a setting (one that acts on the game's own process, or runs while you play) says so in its row
(`fw::How`) and gets a line in `start_tweak` (`engine/session.cpp`) instead.

If it needs a kind of change the framework doesn't have, add the kind to `framework/change.cpp`
(read, write; the read-back and putting back come with it), or, for something only your app
reaches (a driver's settings, WMI), register your own with `fw::register_kind`.

If it only makes sense on some hardware, give its row a `.needs` (8+ cores, two CCDs, a Wi-Fi
adapter, a Windows build...), and the window shows it locked with the reason. A new kind of
requirement is a field in `fw::Needs` (`framework/tweak.h`) plus its wording in
`hardware_block_reason` (`engine/config.cpp`).

**A Keep on setting:** a row in `ALWAYS` (`engine/checks.cpp`). If it's only registry
values, rows in `ALWAYS_REG` are all it needs; otherwise add its changes to `always_changes`.

**A System check:** a row built in `bridge::system_checks` (`engine/bridge.cpp`), plus a fix
and undo in `engine/checks.cpp` if it has a button (`bridge::check_action`).

**Something the window needs from the engine:** declare it in `ui/ui.h`, implement it in
`engine/bridge.cpp`, and add a fake version to `dev/ui_preview.cpp` so the preview still builds.
Bridge calls run on the window's thread, so anything slow goes on its own thread.

**A setting in config.json:** a default in `make_default_config` and a line in `load_config`
(`engine/config.cpp`). The loader drops keys it doesn't know.

**A page or widget:** look at a neighbouring `ui/page_*.cpp`. Text goes through `Txt` with
`Body()` / `Semi()` so it follows the font setting; motion goes through `Ease` / `Spring` /
`Progress`; tooltips through `Tip`. Nothing may animate while the window doesn't have focus.

## Posting news

Optimizer reads `announcements.json` from the main branch of the repo in `fork.h`, at startup and
every 30 minutes. Each new item shows once as a notice card, and all of them sit in the News window the bell in the
title bar opens, above a "Join the Discord" button. Edit the file right on GitHub:

```json
[
  {
    "id": "new-tweak-guide",
    "title": "New to Optimizer? Start here",
    "body": "There's a short guide to the presets in the Discord, and you can ask anything there.",
    "date": "2026-12-20",
    "until": "2027-01-15",
    "discord": true
  }
]
```

- `id` and `title` are required. A new `id` means a new card; people who closed one never see it again.
- `body` is plain text (up to 500 characters). Links aren't supported on purpose.
- `date` hides an item until that day; `until` hides it after that day.
- `discord: true` adds a button that opens the Discord invite in `fork.h`. It's the only button an
  item can have, so someone who got into the repo couldn't use it to send people anywhere else.
- `min_version` / `max_version` show an item only to some versions, e.g. `"max_version": "3.2.9"`
  for a message to people who haven't updated.
- Keep it to plain letters and punctuation: the fonts don't have emoji.

## Seeing your change without running as admin

`dev\build_preview.cmd` builds `dev\ui_preview.exe`: the real window on fake data. It can
screenshot any page:

```
dev\ui_preview.exe --shot out.bmp --page 2
```

Pages: 0 Overview, 1 Games, 2 Tweaks, 3 Detection, 4 History, 5 Profiles, 6 Config, 7 Output,
8 Feedback, 9 About, 10 Settings. `--show icons` draws every icon, `--measure 10 out.txt`
reports frame rate and CPU, and `dev\build_preview.cmd asan` catches memory bugs.

Engine changes need the real app, run as administrator. `build.cmd dev` builds the Dev version,
which adds a Dev page with tools like a fake game session, a fake update and a test crash. Its
`dev fwtest` command (on the Output page) tries every tweak on your PC and checks that everything
goes back; `dev fwtest <tweak>` tries just one. The framework has a test of its own that needs no
admin rights: `dev\build_fw_test.cmd`.
