# ANTI OCD

**A personal game launcher for Windows that keeps track of everything for you** — playtime, save backups, achievements, recordings — so you don't have to.

<!-- Add a screenshot or two here, e.g.
![Library](docs/screenshots/library.png)
![Game page](docs/screenshots/game-page.png)




-->

<img width="1548" height="878" alt="Screenshot 2026-12-21 112026" src="https://github.com/user-attachments/assets/f94957eb-0297-4a9e-8897-eb20c7e420fe" />


ANTI OCD is a single, portable `.exe` (no installer, no extra DLLs). Add your games once — Steam, Epic, GOG, emulators, anything with an `.exe` — and it quietly tracks every session, backs up your saves, shows your achievements and can record your gameplay.

> **Status:** personal project, Windows 10/11 64-bit only. The built-in recorder is in beta.

---

## Features

### Library & playtime
- Add games by browsing for the `.exe`, picking a running program, or drag & drop.
- Playtime is tracked automatically whenever a game's process runs — whether you started it from ANTI OCD or not. Quick restarts (launchers, shader compiling) are merged into one session.
- Per-game stats: total time, sessions, average and longest session, first/last played, an activity chart.
- Ratings, favourites, notes, categories and genres; archive finished games without losing their history.
- **Your week** — a weekly summary of what you played (with an optional Monday notification), plus an **All time** page: last 12 months, day of the week, time of day, most played, by genre, longest session and streak.
- **Performance tab** on every game, measured in the background while you play (nothing is injected into the game):
  - live: FPS, 1% low, frame time and a frame-time graph with stutters marked, GPU usage (the game's and all apps'), GPU temperature, clock, power and fan, the game's video memory, CPU and memory;
  - per session: average FPS, 1% and 0.1% lows, average and worst frame time, stutters, GPU % and temperature (average / hottest), GPU clock and power, video memory, CPU, RAM, and an FPS-over-time chart.

  FPS comes from Windows' own graphics events (ETW: DXGI for DirectX 10/11/12, D3D9, and the graphics kernel for Vulkan/OpenGL), the same source PresentMon and CapFrameX use. Reading them needs admin rights or the built-in Windows group "Performance Log Users"; "Allow FPS measuring" adds your account to it once (Windows asks for admin), then sign out and in. GPU temperature/clock/power come from the driver data Task Manager shows (NVIDIA's driver as a fallback for temperature). CPU temperature isn't available without installing a driver, so it isn't shown.
- **Search filters** in the search box — `time<10h`, `ttb<12h`, `last>30d`, `rating>=7`, `genre:horror`, `shelf:backlog`, `unplayed`, `fav`, `installed`, `saves`, `!` for "not" — and saved searches.
- **Scan this PC for games** — looks through game folders on every drive (Games, Steam libraries, Epic, GOG, Xbox …) and Program Files (for games on PCGamingWiki's list) and adds the ones you tick.
- **Session summary** popup when you stop playing (time, average FPS, 1% low, hottest GPU temperature, time played today), and an optional **FPS counter** in a corner of the screen while playing (hidden from recordings and screenshots).
- **Random game** picker (skip beaten games, only installed, only backlog, never played) and a **duplicate finder** that merges two copies of a game.
- **Emulators / ROM library** — point it at an emulator (presets for DuckStation, PCSX2, RPCS3, shadPS4, PPSSPP, Dolphin, Cemu, Ryujinx, xemu, melonDS, mGBA, RetroArch, or anything else) and a ROM folder; every game becomes a library entry that starts straight into the game. `.cue`/`.m3u` files replace the discs they list. Several games on one emulator are told apart by the emulator's command line.
- **Controller support** — move around with a gamepad; the Console look is made for it (A plays, Y opens the page, X random game, LB/RB jump). Optional: Back + Start brings ANTI OCD to the front.
- Game info and cover art from IGDB and SteamGridDB (optional, with your own free API keys).

### Looks
Five complete looks, switchable at any time in **Settings → Looks**:

| Look | What it's like |
|---|---|
| **Original** | ANTI OCD's own style — your colours, fonts and layout (Appearance + Layout settings) |
| **Steam** | Blue-grey, game list on the left, big art and a green Play bar |
| **Epic** | Near-black, a slim menu rail, big rounded covers |
| **Console** | Big-screen home: the game's art fills the screen, arrow keys to browse |
| **Ledger** | Every game in one sortable table — hours, sessions, achievements |

Your own colours are kept aside while you use another look and come back when you switch to Original.

### Saves
- **Finds the save folder by itself** when you add a game:
  1. looks the game up in [Ludusavi's manifest](https://github.com/mtkennerly/ludusavi-manifest) — save locations for tens of thousands of PC games, compiled from [PCGamingWiki](https://www.pcgamingwiki.com) — by Steam app ID, install folder, name or `.exe` name;
  2. for games that save to Steam's cloud, checks the Steam emulator's own folder for the game (`RUNE\<id>`, `GSE Saves\<id>`, `EMPRESS\<id>\remote\<id>` …), which also holds the achievement record;
  3. otherwise looks for a folder named like the game in Documents, My Games, Saved Games and AppData;
  4. and if nothing matches, watches which folder the game writes save files to while you play and suggests it on the game's page afterwards ("Use it as the save folder").

  Found folders are stored with `%APPDATA%`-style paths so they keep working after a restore on another PC. "Set Save Folder…" on a game's page shows everything it found.
- One click backs up a game's whole save folder to a `.zip` (optionally date-stamped, keeping only the newest N per game).
- **Automatic backup when you stop playing** (skips huge save folders; can be turned off per game).
- Every backup is **tested** after it's written; a backup that fails never replaces a good one.
- **Restore** any backup from the game's page. The saves that are there now are zipped first ("Before Restore - …"), and files that aren't in the backup are left alone.
- **Newer saves in a backup?** Before a game starts, ANTI OCD checks whether the newest backup has newer saves than this PC (played on another PC, backups synced through Google Drive) and offers to restore them first.
- **Saves in a backup?** When a game comes back (from Archived or Removed games, a reinstall) or is added on a PC whose backups folder has its saves (e.g. a new PC with Google Drive), and its save folder is empty or older than the backup, ANTI OCD offers to put the backup back. It never restores without asking, and zips whatever is there first.
- **Character popup** (Settings → Achievements → Style: *Card with a character*): a picture of your choice stands in the corner with a speech bubble ("Good job!", editable) and her own sound (.wav or .mp3), with the achievement card in front. Put `mascot.png` (see-through background) and `mascot.wav`/`.mp3` in ANTI OCD's data folder, or pick files in Settings. No picture is included. Unlock sounds can now be .mp3 too.
- **Decorated popup styles**: *Sticker*, *Manga panel*, *Dreamy pastel* and *Maid café* (Settings → Achievements → Style) – your picture becomes a die-cut sticker with a white edge, each style has its own speech bubble and wording (or yours), and the whole thing mirrors for left corners. Their fixed parts are pictures in `res/pop`, made by `tools/gen_layers.py`; the fonts in `res/fonts` are open-licence fonts cut down to Latin and renamed (see `res/fonts/OFL.txt`). Titles in other scripts fall back to Segoe UI.
- **Achievement popups in recordings**: the built-in recorder records only the game's window, so ANTI OCD draws the achievement popup (either style) into the video itself, in the same corner and with the same slide-in. Settings → Recording → *Show achievement popups in recordings* (on by default).
- **Cracks that record nothing** (FLT, SteamLAN – also found in Unreal's `Engine\Binaries\ThirdParty\Steamworks` folder): the Achievements tab says why there's nothing to show, and if the game folder ships a Goldberg version of the crack (e.g. `NoDVD\Goldberg`), offers to switch to it – the old files go into a backup folder (nothing deleted), and the Steam ID / name / language are carried over so saves stay put. Without a Goldberg version in the folder, *Use a GSE / Goldberg DLL…* puts in one you pick (checked: right name, right bitness, a Goldberg/GSE build); the DLC the old crack unlocked carry over.
- **Beaten and Archived are marks**: *Mark as beaten* puts a gold BEATEN tag on a game; *Mark as archived* (deleted / not installed) a grey ARCHIVED one – in the list, on its cover and on its page (hover for the date). By default there's one list (Settings → Layout → *One list*; turn it off for separate Library / Archived lists).
- **A game list like Steam's** (Settings → Layout, on by default): A–Z, in groups you can fold – FAVORITES, PLAYING, your categories, then ALL GAMES (beaten first, then archived, then the rest). A game in two groups shows in both. Turn it off to pick the order yourself.
- **A Playing category from the marks** (Settings → Layout): a game without the BEATEN or ARCHIVED mark is Playing; beaten and archived stay just marks. Your own categories called Playing, Beaten or Archived are hidden while it's on and come back when it's off.
- **Leave beaten or archived games out of the list**: click the "14 games" button above the list (or Settings → Appearance) and untick *Beaten games* / *Archived games*. The button then shows e.g. "11/14 games".
- **Upload recordings straight to Google Drive** (Settings → Recording → Google Drive → *Upload straight to Drive*): no Drive for desktop needed and no second copy written on your SSD – the video is only read. Resumable 32 MB pieces, and the video on this PC goes to the Recycle Bin (or is deleted) only after Drive's MD5 matches. Uses your own Google Cloud *Desktop app* client (steps are in Settings). By default videos go into the same folders Drive for desktop used (My Drive\ANTI OCD\<game>), which needs whole-Drive access; turn off *Use my existing Drive folder* to give ANTI OCD only the `drive.file` permission (it then sees only what it uploaded, in a folder of its own).
- **Google Drive progress**: the button under the game list shows the percentage while videos move or upload; click it for details or to stop. Uploads wait while a game runs, and what closing ANTI OCD cuts off goes on at the next start (uploads from where they stopped). Both can be turned off on the Google Drive page.
- **Less graphics power when idle** (Settings → General): the window redraws about 25 times a second when nobody touches it.
- **Start with Windows checks itself**: if Windows didn't start ANTI OCD at a sign-in, it's noted in `startup.log` and a shortcut goes into the Startup folder as a second way in.
- **Game designs (beta)** (Settings → Looks & colours): open a game and its page turns into that game – its own typefaces, buttons that behave like its menus, a background effect and its colours. Resident Evil, Elden Ring / Bloodborne, Spider-Man, Fortnite, Valorant, Counter-Strike, DOOM, Marvel, Red Dead, Minecraft, Final Fantasy, Factorio, pixel-art games, 007 and Phantom Blade each have a design of their own (found from the name); other games get one from what kind of game they are, in colours worked out from their art. Right-click a game > *Game theme* to turn it off or give it any design. The game list on the left, the library and every window keep your own look.
- **Tidier Settings**: a list of pages on the left with a search that finds any setting (and jumps to it); the longer explanations show when you point at a setting (or always, if you tick *Show the explanations*).
- **Slim game list like Steam** (Settings → Appearance, on by default): thin rows with a small icon, the name and the marks, so many more games fit; hover a game for its playtime. A running game's name turns green. In the list, beaten and archived show as small icons – a gold tick and a grey bin (Settings → Appearance, turn off for the words).
- **Achievements are kept apart from the save.** A backup holds the emulator's achievement record (and GSE / Goldberg's `stats` folder) next to the save, from the same moment. On restore the save goes back as it was, but by default the backup's achievements are **added** to the ones on this PC: anything unlocked in either stays unlocked (earliest unlock time kept), progress and stats keep the higher number, so restoring an older save never takes an achievement away. *Replace* (put the backup's record and stats back exactly) and *Leave alone* can be picked per restore; the default is in **Settings → Backups**. Adding works for JSON records (GSE, Goldberg, EMPRESS) and one-section-per-achievement `.ini` records (CODEX, RUNE, CreamAPI …); for other formats this PC's record is kept and you're told what the backup has that it doesn't.
- **Registry saves** — for games that save in the Windows registry (found through Ludusavi's list), the key is exported into the backup and imported again on restore.
- If the game runs through a Steam emulator, its achievement file goes into the zip too.
- **Save inspector**: shows what's inside many save files (titles, progress, values you can turn into achievements). Includes a decryptor for Capcom's DSSS/"Lime" saves (e.g. Resident Evil 4 remake), ported from [LimebrellaSharp](https://github.com/mi5hmash/LimebrellaSharp) — it decrypts your own saves with your own Steam account ID.
- Rockstar saves (Red Dead Redemption 2): save title, completion % and last mission.

### Achievements
- **From Steam emulator records** — emulators keep a record of what you've unlocked. Once a game has its save folder set, ANTI OCD finds that record by the game's Steam app ID and reads it live while you play. Names, descriptions, icons and rarity come from the game's public Steam achievement page (no account, no key), cached so it works offline. Supported:

  | Emulator | Where the record is |
  |---|---|
  | RUNE, CODEX | `Public\Documents\Steam\RUNE` / `CODEX\<app id>`, `%APPDATA%\Steam\CODEX\<app id>` |
  | GSE, Goldberg | `%APPDATA%\GSE Saves\<app id>`, `%APPDATA%\Goldberg SteamEmu Saves\<app id>` |
  | EMPRESS | `%APPDATA%\EMPRESS\<app id>\remote\<app id>`, `Public\Documents\EMPRESS\<app id>` |
  | Online-Fix | `Public\Documents\OnlineFix\<app id>\Stats` (achievements named by their shown name work too) |
  | SKIDROW | `%LOCALAPPDATA%\SKIDROW\<app id>`, `Documents\SkidRow\<app id>` |
  | SmartSteamEmu | `%APPDATA%\SmartSteamEmu\<app id>\stats.bin` (binary, matched by CRC32) |
  | CreamAPI | `%APPDATA%\CreamAPI\<app id>\stats\CreamAPI.Achievements.cfg` |
  | Reloaded (RLD!) / 3DM | `%PROGRAMDATA%\Steam\<any>\<app id>` |
  | GreenLuma | registry: `HKCU\SOFTWARE\GLR` (or `GL2020`) `\AppID\<app id>\Achievements` |
  | ALI213, Hoodlum, DARKSiDERS, newer SKIDROW | found from the emulator's `.ini` next to the game's `.exe` (`ALI213.ini`, `valve.ini`, `hlm.ini`, `ds.ini`, `steam_api.ini`...) |
  | Tenoke | `SteamData\user_stats.ini` next to the game |
  | anything else writing one of these files | the game's save folder |

  The file formats (plain, hex-encoded RLD!/3DM values, Hoodlum's split sections, Tenoke, CreamAPI's shortened times, SmartSteamEmu's binary file, UTF-16 files, times in milliseconds, "progress full = unlocked") follow the research of [Achievement Watcher](https://github.com/xan105/achievement-watcher) and [Achievements](https://github.com/PSerban93/Achievements).
- **From save files** — define your own achievements that unlock when something in a save file matches (ready-made sets included for some games).
- **In-game popup** — a Steam-style "Achievement unlocked" toast in the corner of the screen, with the icon, rarity and a chime. It never takes focus and shows over windowed and borderless games.
- ANTI OCD deliberately does **not** read real Steam achievements — Steam already shows those.

### Recording
Two recorders to choose from (**Settings → Recording**):

- **Built-in (beta)** — no extra software. Records the game's own window (on any monitor, even behind other windows) with only the game's sound plus your microphone, using your graphics card's hardware encoder (H.264 / HEVC / AV1 via Media Foundation). Falls back to whole-monitor capture for games whose window gives no picture.
- **OBS** — controls OBS 28+ through its WebSocket server: starts/stops recording with the game, points Application Audio Capture at the game, mutes other audio, and puts files in the game's folder. A watchdog restarts the recording if OBS stops.

Recording can start automatically with a game or by hand. While recording you get:
- a **REC badge** with a timer over the game (click it to stop) — it is excluded from every capture, so it never ends up in the video,
- a global hotkey, **Ctrl+Alt+R**, to stop (or start) recording,
- a red tray icon with a *Stop recording* item, and a red bar with a Stop button inside ANTI OCD.

Recordings can be moved to Google Drive (via Google Drive for desktop) and renamed by date. A single video or screenshot can be deleted from a game's Recordings tab (right-click → Delete…, or the Del key): it goes to the Recycle Bin and is never moved to Drive.

### While you play
- **Pause hotkey** (default Ctrl+Alt+P) freezes the game's processes and stops its playtime — for games without a pause button.
- **Screenshot hotkey** (default Ctrl+Alt+S); and an optional **souvenir** screenshot the moment an achievement unlocks.
- Your own **unlock sound** (.wav).
- **Keeps the PC (and screen) awake** while a game runs.
- Per game: **screen mode / refresh rate and HDR** switched while it runs and put back afterwards.
- **Scripts** before a game starts (optionally waiting for them) and after it closes — for all games and per game, with `%AOCD_GAME%`, `%AOCD_EXE%`, `%AOCD_SAVEDIR%`, `%AOCD_PLAYED_SECONDS%`.
- Every hotkey can be changed or turned off.

### Other
- Runs in the tray; optional start with Windows.
- Desktop shortcuts that launch a game through ANTI OCD (so a "start your recorder" reminder can come first).
- **Add to Steam** as a non-Steam game (Steam has to be closed): it starts the game through ANTI OCD, so playtime and backups keep working from Steam / Big Picture. ANTI OCD's cover and banner are given to Steam too; the old `shortcuts.vdf` is kept as `shortcuts.vdf.before-anti-ocd`.
- **Pick covers and banners from SteamGridDB** in a game's Edit window (with your own free API key).
- **Look it up** — PCGamingWiki, Nexus Mods, HowLongToBeat, Steam, SteamDB, YouTube from a game's right-click menu.
- **Export** the library to CSV, or make a **cover collage** of your most-played games.
- **Update check** against your GitHub repository's latest release (Settings > Data) and a **bug report** zip (logs, settings without passwords/keys, Windows/GPU info).
- Backup and restore of ANTI OCD's own data (optionally to Google Drive, daily).
- If ANTI OCD ever crashes it writes `crash.log` (where it crashed and what it was doing) to its data folder.

---


**GSE / Goldberg without an achievement list?** These emulators only record achievements listed in `steam_settings\achievements.json` (what "generate emu config" makes). When a game's emulator has none, its Achievements tab offers **Create the achievement list…**: ANTI OCD takes the list from Steam's public achievement page (internal names, titles, descriptions, hidden flags, pictures), shows it to you, and writes `steam_settings\achievements.json` plus `steam_settings\images` only when you click. An existing file is kept as `achievements.json.before-anti-ocd`.

## Running it

1. Download `ANTI OCD.exe` from the [Releases](../../releases) page (or build it — see below).
2. Put it anywhere (for example `C:\ANTI OCD\`) and double-click it.

Windows SmartScreen may warn the first time because the exe isn't signed: **More info → Run anyway**.

### First start
The first time ANTI OCD opens, a short setup guide walks you through five steps:

1. **Have you used ANTI OCD before?**
   - *No, I'm new* — start with an empty library.
   - *I have a backup* — pick a `.zip` made with **Settings → Data → Back up**.
   - *I have my old ANTI OCD folder* — e.g. `%APPDATA%\ANTI OCD` copied from another PC; pick the `library.json` inside it (cover art comes along).
   - If Google Drive for desktop is installed and ANTI OCD has backed up there before, the newest backup is offered straight away.

   Restoring brings back your games, playtime and settings, and ANTI OCD restarts with them.
2. **Pick a look** — it changes live.
3. **Do you want to record your gameplay?** — no; yes with the built-in recorder (resolution, fps, quality, sound and mic); yes with OBS (port, password and a connection test); or "I use my own recorder" (ShadowPlay, AMD, Game Bar…), which turns on a reminder before each game starts. If you record, new games can record automatically.
4. **Everyday options** — start with Windows, keep running in the tray, achievement popup, weekly summary, daily backup to Google Drive.
5. **Add your first game** — browse for its `.exe` or pick it from the programs that are running.

Every answer is an ordinary setting you can change later, and the guide can be opened again from **Settings → Behavior**.

### Where your data lives
Everything is in `%APPDATA%\ANTI OCD`:

| File / folder | What it is |
|---|---|
| `library.json` | your games, sessions, notes, ratings |
| `settings.json` | settings (API keys and the OBS password are encrypted with Windows DPAPI, so they only work on your account) |
| `Backups\` | save backups (location can be changed) |
| `art\` | cover art, icons, cached achievement pictures |
| `recorder.log` | what the built-in recorder did (useful for bug reports) |
| `crash.log` | only exists if ANTI OCD crashed |

**Portable mode:** put an empty `portable.txt` next to the exe and ANTI OCD keeps its data in a `data` folder beside it instead.

### Optional setup
- **Game info & covers** — create a free app at [dev.twitch.tv/console/apps](https://dev.twitch.tv/console/apps) (IGDB uses Twitch logins) and optionally get a [SteamGridDB API key](https://www.steamgriddb.com/profile/preferences/api), then paste them into **Settings → Game info**.
- **OBS** — in OBS: *Tools → WebSocket Server Settings → Enable WebSocket server*; copy the port and password into **Settings → Recording**.

---

## Privacy — what goes over the network
ANTI OCD has no account, no telemetry and no server of its own. It only connects to:
- `raw.githubusercontent.com` — Ludusavi's save-location list (about 18 MB, downloaded the first time a save folder is looked up, then refreshed weekly);
- `steamcommunity.com`, `api.steampowered.com`, `store.steampowered.com`, `steamspy.com`, `cdn.cloudflare.steamstatic.com` — public pages and pictures for achievements and game info (no login);
- `id.twitch.tv`, `api.igdb.com`, `images.igdb.com`, `steamgriddb.com` — only if you entered your own keys;
- `api.github.com` — only if you typed a repository for the update check: asks for the latest release's version number;
- SteamGridDB's image servers — when you browse pictures in the SteamGridDB picker;
- OBS on your own PC (or the address you enter), if you use OBS.

The "Look it up" menu opens pages in your browser; ANTI OCD itself doesn't contact those sites.

---

## Building from source

The code is plain C++17 with Win32, Direct3D 11 and Media Foundation; the UI is [Dear ImGui](https://github.com/ocornut/imgui). All dependencies are included in `third_party/`, so there's nothing to download.

### Windows — MSYS2 (recommended, this is what releases are built with)
1. Install [MSYS2](https://www.msys2.org/) and open **MSYS2 MINGW64**.
2. Install the tools:
   ```sh
   pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-cmake make
   ```
3. Build:
   ```sh
   cmake -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
   cmake --build build
   ```
   The result is `build/ANTI OCD.exe`.

### Linux — cross-compile with MinGW-w64
```sh
sudo apt install g++-mingw-w64-x86-64-posix   # Debian/Ubuntu
./build.sh                                     # -> build/ANTI OCD.exe (+ build/aocd.map)
```
`build.sh` also works inside MSYS2: `CXX=g++ CC=gcc WINDRES=windres ./build.sh`.
Keep `build/aocd.map` from a release build: it turns the addresses in a `crash.log` into function names.

### Visual Studio
`CMakeLists.txt` has MSVC settings (`cmake -B build` then `cmake --build build --config Release` from an *x64 Native Tools* prompt), but releases are built with MinGW-w64 and the MSVC build isn't regularly tested.

### Versions and releases
The version is `AOCD_VERSION` at the top of `src/extras2.inc` (and the version resource in `res/app.rc`). Tag GitHub releases the same way (`v1.0.0`, `v1.1.0` …) and put the repository's `owner/name` into Settings > Data — the update check compares the latest release's tag with the running version.

### Project layout
```
src/
  main.cpp        the app: library, tracking, UI, settings, OBS, Google Drive, ...
  looks.inc       the five looks (Original, Steam, Epic, Console, Ledger)
  recorder.h      built-in recorder (capture -> GPU scaler -> Media Foundation encoder, WASAPI audio)
  wgc.h           window capture (Windows.Graphics.Capture, declared by hand for MinGW)
  recbadge.inc    REC badge over the game + red tray icon while recording
  overlay.inc     in-game achievement popup (GDI+ layered window)
  setup.inc       the first-start guide (restore / look / recording / everyday / first game)
  emu_ach.inc     achievements from Steam emulator records (where each emulator keeps them) + Steam's public page
  steamach.h      parsers for that page and for every emulator record format
  savefmt.h       save-file inspector (formats, Rockstar titles, DSSS)
  savefind.inc    finds a game's save folder (Ludusavi manifest, emulator folders, names, watching a session)
  extras.inc      hotkeys (pause, screenshot), keep awake, backups (test, keep N, automatic, restore, newer-backup check,
                  registry), per-game screen mode / HDR, scripts, CPU/GPU/memory, scan for games, random game,
                  duplicates, All-time stats
  extras2.inc     Add to Steam, update check, bug report, SteamGridDB picker, controller, emulators / ROM library,
                  CSV export, lookups, cover collage
  perf.inc        Performance tab: frame timing from ETW, GPU data (D3DKMT, NVAPI fallback), GPU/CPU counters
  lime_decrypt.h  Capcom DSSS/Lime save decryption (port of LimebrellaSharp)
  obs_ws.h        minimal OBS WebSocket v5 client
res/              icon, manifest, version resource
third_party/      Dear ImGui, nlohmann/json, miniz
```

---

## Credits
- [Dear ImGui](https://github.com/ocornut/imgui) — MIT
- [nlohmann/json](https://github.com/nlohmann/json) — MIT
- [miniz](https://github.com/richgel999/miniz) — MIT
- [LimebrellaSharp](https://github.com/mi5hmash/LimebrellaSharp) by mi5hmash — MIT (the DSSS decryptor is a port of it)
- [Ludusavi manifest](https://github.com/mtkennerly/ludusavi-manifest) by mtkennerly (MIT), compiled from [PCGamingWiki](https://www.pcgamingwiki.com) — downloaded at run time to find save folders; not included in this repository.
- [Achievement Watcher](https://github.com/xan105/achievement-watcher) by xan105 (LGPL-3.0) and [Achievements](https://github.com/PSerban93/Achievements) by PSerban93 (MIT) — where emulators keep their achievement records and how each format is written. ANTI OCD reads them with its own code; none of theirs is included.

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for the license texts.

## License
<!-- Pick a license and add a LICENSE file, e.g. MIT: https://choosealicense.com/licenses/mit/ -->
MIT License

ANTI OCD is not affiliated with Valve, Epic Games, Rockstar Games, Capcom, OBS Project, Twitch/IGDB or SteamGridDB. Game names and artwork belong to their owners.
