# Fire

[![Build Fire](https://github.com/joye-ramone/fire/actions/workflows/build.yml/badge.svg)](https://github.com/joye-ramone/fire/actions/workflows/build.yml)

An ultra-lightweight, native C++20 Windows launcher inspired by **Alfred** and styled after **Far Manager**, built on Win32 + Direct2D / DirectWrite with zero external dependencies (~480 KB static `.exe`, ~5–15 MB RAM, fully async I/O).

## Screenshots

### 3-Panel Far Cockpit (`HOTKEYS` · `FIRE` · `SYSINFO`)
![Fire 3-Panel Cockpit](docs/fire-main.png)

### Interactive Settings Dialog (`F12` / `Ctrl+,` or tray menu)
![Fire Settings Dialog](docs/fire-settings-dialog.png)

### Everything File & Folder Search (`F9` · `Ctrl+F` Filters · `Ctrl+O` Open Everything)
![Fire Everything Tab](docs/fire-everything.png)

### Quick Actions (`Shift+Enter` or right-click)
![Fire Quick Actions](docs/fire-actions.png)

## Architecture

- **`lib/farui/`** — Standalone reusable Far Manager–style text UI library for Win32 + Direct2D/DirectWrite. Every window is a `Screen` of characters, as in a console, and is as large as its columns and rows; only images are drawn in pixels. `Window` (`Popup` / `SidePanel` / resizable `App`), `CharWindow` (a window sized by its content), `Form` (dialogs: check boxes, radio buttons, fields, hotkeys, lists, buttons), `TextEdit`, `DropList`, `ListBox` (a list or table with keys, mouse and scrollbar), `ScrollBar`, `TabBar`, `ListView`, `TableView`, `TextViewer` (scrolling, wrapping, finding, copying), `KeyValueList`, `StatusBar`, `Question` (message boxes), `PopupWindow`, `Theme`, `Effects` (an old monitor: scanlines, glow, curved glass, flicker, afterglow, burning frames, neon frames, broken glass; also soft shadows, a glint on the focus, a lamp, a trail and a lens at the mouse, waves from a click, drawn with Direct3D 11 shaders; off unless the theme has them; see the [guide](lib/farui/docs/effects.md)). Zero external dependencies.
- **`src/`** — Fire launcher engine: config, multi-word + 1-typo fuzzy matcher, persistent frecency & clipboard history, async non-blocking sources, Core Audio controls, Window Tiling, calculator/converter, and Win32 execution.
- **`third_party/ghupdate`** — Finds, downloads and installs a release from GitHub (unmodified, MIT licence).

## Sources & Features

| Tab | Key / Prefix | What It Reaches |
|---|---|---|
| `0All` | `F10` · `l ` | Multi-word + 1-typo fuzzy search across all sources; supports `<type>:` prefix filters (`fire:`, `web:`, `repo:`, `ssh:`, `snip:`, `tf:`, `port:`, `svc:`, `menu:`, `tool:`, `app:`, `cmd:`, `set:`, `sys:`) |
| `1Recent` | `F1` · `r ` | *(Default)* Launch history sorted newest-first with background icon pre-warming; auto-switches to `0All` when typing something new |
| `2Commands` | `F2` · `m ` | `[commands]` (supports `{1}` args & `;;` multi-launch), `[snippets]`, UUID/timestamp generators, clipboard transforms (`tf:`), `[menu:*]` submenus |
| `3Tools` | `F3` · `t ` | Watched `[folders]` (supports `path \| *.ext \| depth=N` filters, 0% idle CPU), `[repos]`, `~/.ssh/config`, Quick Folders & Drives (with inline `\...\` compact paths) |
| `4Apps` | `F4` · `a ` | Start Menu (`.lnk`/`.exe`), Windows `App Paths` registry, and UWP / Microsoft Store apps |
| `5Win` | `F5` · `w ` | Live open window switcher with async 32×32 window icons |
| `6Settings` | `F6` · `s ` | `ms-settings:*`, classic `.cpl`/`.msc` tools, Core Audio Volume/Mic/Output Switcher, Window Tiling, Power & Autostart (with natural-language synonym dictionary: `uninstall`, `remove app`, `dark mode`, `firewall`, `partitions`, `env`, etc.) |
| `7Clip` | `F7` · `c ` | Persistent clipboard history (`fire_clipboard.tsv`, last 50 clips) |
| `8Procs` | `F8` · `p ` | Async live process list sorted by RAM with full `.exe` paths & icons (`Enter` prompts confirmation & terminates) |
| `9Everything` | `F9` · `e ` | Voidtools Everything IPC search (zero SDK DLLs, `<File>`/`<Folder>` tags, live `shown/total` count, `Ctrl+F` filter cycling across 9 groups, `Ctrl+O` to open Everything with current query; auto-hidden if Everything is not running) |

Plus:
- **3-Panel Far Cockpit:** Left `HOTKEYS` cheat sheet (`Ctrl+H`) · Center `FIRE` (with top-left version badge, aligned `detail_col` middle column, unified 2-line + 32×32 async icon status bar, context-aware bottom hints, and inline `\...\` compact paths) · Right `SYSINFO` panel (`Ctrl+I` — `Host`, `User`, live `CPU`/`RAM`/`Commit` bars, `Procs`, `Disk` free, `Display`, `Uptime`, `Clock`, `Audio`/`Mic`, `Layout`, `Fire` RAM, `Battery`, `Timer`; 0% CPU when hidden).
- **Far-Style File & Action Colors (`[colors]`):** Color-code real files and folders by glob mask with explicit `file:` / `folder:` / `any:` scopes in `fire.ini` (e.g. `*.exe;*.msi = 55FF55`, `*.ps1;*.bat;*.ahk = FF6666`, `folder: _*;.* = 888888`), plus built-in semantic colors (red for destructive actions, amber for Admin elevation, bright green for primary/Fire actions, yellow for `<Menu>` submenus).
- **Interactive Settings Dialog (`F12` / `Ctrl+,`):** Far-style dialog with live theme preset switching (`Far Black`, `Far Navy`, `Amber CRT`, `Matrix Green`), interactive global activation hotkey recorder, live TrueType monospace **Main Font & Size** picker (`Space`, `Alt+Down` or a click opens the font list; type to find a font), and 2-column checkboxes (`Sources` on the left, `UI & Behavior` — `Left Hotkeys Panel`, `Right SysInfo Panel`, `Selected Item Icon`, `Always On Top`, `Quick Tab Prefixes` — on the right) saved in a single batch write to `fire.ini`.
- **Navigation Stack:** Drilling into `<Menu>` submenus or `Shift+Enter` Quick Actions and pressing `Esc` / `Backspace` restores your exact previous tab, query, selected row, and scroll offset.
- **Window Tiling (`Window Tiling »` / `tile:`):** Acts on the previously active window — *Left/Right/Top/Bottom Half*, *Center 75%*, *Maximize/Restore*, *Next Monitor*, *Toggle Always On Top*.
- **Confirmation Dialogs:** Far-style `Yes / No` modal before destructive actions (*Restart*, *Shut Down*, *Sign Out*, *Empty Recycle Bin*, *Kill Process*).
- **Live Path Browser (`Alt+\`):** Starts at your `[paths]` favorite start folders (from `fire.ini`) above local drives, and browses directories live (`Enter` drills into folders, `Tab` completes, `Ctrl+Enter` opens Windows Terminal there).
- **Listening Port Inspector (`port:` / `Listening Ports »`):** Async `GetExtendedTcpTable` (IPv4 + IPv6) showing `:port  exe  [PID]`, full `.exe` path, and icon — `Enter` confirms and kills the owning process.
- **Windows Services Control (`svc:` / `Windows Services »`):** Async service list (`[Running]` / `[Stopped]`) with confirmation dialog to start/stop services via elevated `sc.exe`.
- **Clipboard Transforms (`tf:`):** Instant transforms on current clipboard text — **JSON Pretty-Print / Minify**, **Base64 Encode / Decode**, **URL Encode / Decode**, **UPPER / lower**, **Strip Newlines**, and **SHA-256 Hash** (`Enter` copies, `Ctrl+Enter` pastes directly).
- **Quick Calculator, Unit Converter, Notes & Timer:** Inline math/unit conversions (`23*47`, `0xff + 0b10110`, `100 km to mi`, `4096 mb to gb`, `72 f to c`, 10-digit Unix timestamps) · `fire:note <note>` → `fire_notes.md` · `fire:timer <sec|min|hr> [label]`.
- **Quick Actions (`Shift+Enter` or right-click):** Exclude item/filename, demote (`-50`) / boost (`+50`) `[ratings]` in `fire.ini`, run as Administrator, copy path, **Copy File/Folder to Clipboard** & **Paste File(s) Here** (`CF_HDROP`), open containing folder, **Open in Editor** / **Open in File Manager**, plus **Run in Fire Console** (built-in Far-styled live non-interactive output viewer with `Ctrl+C` process-tree stop, `F5`/`R` re-run, and `Ctrl+C` copy all).
- **Git-Aware `[repos]` (`repo:`):** Only indexes real `.git` directories (supports `path | depth=N` for nested repo groups), shows `<path>  [branch]` read directly from `.git/HEAD` (<0.1 ms, zero `git.exe` spawning), plus `Shift+Enter` actions for **Open in Terminal**, **Open Remote in Browser** (auto-converts SSH `git@` URLs), **Git Status**, **Git Pull**, and **Git Log** streamed in Fire Console.

## Interaction Model (3 Layers)

All features in Fire map cleanly to one of three orthogonal layers:

1. **Tabs (`F1`–`F10` / `Left`–`Right` / `<red-char> <query>`)** — Curated views (`0All`, `1Recent`, `2Commands`, `3Tools`, `4Apps`, `5Win`, `6Settings`, `7Clip`, `8Procs`, `9Everything`). Each tab highlights its unique 1-char shortcut letter in red (`l/r/m/t/a/w/s/c/p/e <query>`, toggleable via `Quick Tab Prefixes` in `F12` Settings).
2. **Type Filters (`<type>:<query>`)** — Unified filter matching any item `<Tag>` in Fire:
   - **Pre-indexed types:** `fire:` (`<Fire>` — Settings, Start on Login, Reload, Edit Config, Quick Note `fire:note <note>`, Countdown Timer `fire:timer <sec|min|hr> [label]`), `web:` (`<Web>`), `repo:` (`<Repo>`), `ssh:` (`<SSH>`), `snip:` (`<Snip>`), `tf:` (`<Tf>` — Clipboard Transforms), `menu:` (`<Menu>`), `tool:` (`<Tool>`), `app:` (`<App>`), `cmd:` (`<Custom>`), `set:` (`<Setting>`), `sys:` (`<System>`).
   - **Live on-demand types:** `port:` (`<Port>`), `svc:` (`<Svc>`), `proc:` (`<Proc>`), `win:` (`<Window>`), `clip:` (`<Clip>`), `audio:` (`<Audio>`), `tile:` (`<System>`).
3. **Unique Modes** — Explicit `Alt` toggles that switch the prompt, hide/lock tabs, and keep their own persistent history (`fire_modes.tsv`):
   - **`Alt + ?`** (prompt `?`) — Shell runner (`cmd.exe /k` + recent command history)
   - **`Alt + =`** (prompt `=`) — Calculator & unit converter (`100 km to mi`, `4096 mb to gb`, `0xff + 0b10110` + recent calc history)
   - **`Alt + \`** (prompt `\`) — Live filesystem path browser (`[paths]` favorites + local drives, `Enter` drills in, `Tab` completes, `Ctrl+Enter` opens Terminal)

## Keybinds

- `Alt + Space` — Toggle Fire (configurable via `F12` Settings Dialog or `fire.ini`)
- `F1`–`F10` / `Left` / `Right` — Switch tabs (`F10` = `0All`, `F1` = `1Recent`)
- `Ctrl + Left` / `Ctrl + Right`, `Home` / `End` — Move in the query, with `Shift` selecting; `Delete`, `Ctrl + Backspace`, `Ctrl + A` / `C` / `X` and the mouse work as in any text field
- `Tab` — Autocomplete selected item into search input (paths, `{1}` commands, titles)
- `Alt + 1..0` / `Alt + A..Z` — Instant launch of visible rows (`1..9`, `0` = 10th, `a..z` = 11th+) or custom mnemonic commands
- `Enter` / `Ctrl + Enter` / `Shift + Enter` — Run / Admin (or Paste / Terminal) / Quick Actions (or right-click)
- `F12` / `Ctrl + ,` — Open Fire Settings Dialog · `Shift + F12` — Edit `fire.ini`
- `Ctrl + F` / `Ctrl + O` *(on `9Everything` tab)* — Cycle Everything filter / Open Everything window with current query
- `Ctrl + H` / `Ctrl + I` — Toggle left `HOTKEYS` / right `SYSINFO` panels
- `Ctrl + V` / `Shift + Insert` — Paste clipboard (replaces the query, or goes in at the caret when that is not at the end; `Ctrl + Shift + V` appends)
- `F11` — Reload config & index · `Esc` — Back / Clear / Hide

## Updates

Fire can look for a new version of itself on GitHub. When it starts it asks once whether to do that every day; **Daily Update Check** in the `F12` settings, or `check_updates` in `fire.ini`, changes it later. `Fire: Check for Updates` in the list and **Check for Updates** in the tray menu look at any time, whatever the setting.

- When the daily check finds a new version, a line above the right end of Fire's window says so. It takes no keys, and its cross puts it away until the next day's check. Nothing is shown while Fire is hidden.
- **Update** downloads the new `fire.exe`, compares it with the checksum GitHub has for it and puts it in the old one's place. **Restart Fire** then starts it. Nothing is installed without that button, and `fire.ini` is not touched. The old file stays as `fire.exe.old` until the new version has started.
- Where Fire's folder cannot be written to (below `Program Files`, for example) the button opens the release's page instead.
- A check sends nothing but the request itself: GitHub sees the computer's address and the name `fire`.
- `fire.exe` is not signed. What protects an update is HTTPS and the checksum, both GitHub's; they do not help if the GitHub account itself is taken over.

---

## Build Environment Setup (Windows)

### Prerequisites
1. **Windows 10 / 11 (x64)**
2. **Visual Studio 2022 or 2026** (or **Visual Studio Build Tools**) with the **Desktop development with C++** workload and these components checked in Visual Studio Installer:
   - **Windows 10/11 SDK** (provides Win32, Direct2D, DirectWrite, DWM, Core Audio headers & `.lib`s)
   - **C++ CMake tools for Windows** (provides `cmake` and `ninja`)
   - **C++ Clang Compiler for Windows** *(recommended — provides `clang-cl` and `lld-link` for ~1s incremental rebuilds; standard MSVC `cl.exe` also works)*

> No external third-party packages, vcpkg, Conan, or runtime DLLs are required. Everything links statically (`/MT`) against standard Windows SDK libraries.

### Quick Build (`build.bat`)
```bat
git clone https://github.com/joye-ramone/fire.git
cd fire
build.bat
```
- `build.bat` stops any running `fire.exe`, initializes the x64 Visual Studio toolchain, configures CMake + Ninja + `clang-cl` + `lld-link`, and builds:
  - **`out\fire.exe`** — self-contained executable
  - **`out\fire.ini`** — copied on first build only (preserved across rebuilds)
  - **`build\`** — all intermediate `.obj` / CMake files
- `build.bat --no-kill` leaves a running `fire.exe` alone (the build then fails at the link step if that is `out\fire.exe`).
- Nothing to edit: `build.bat` finds the newest installed Visual Studio (any edition, or Build Tools) with `vswhere` and uses its `clang-cl` and `lld-link`.

### Version
The version in the file properties, the top-left badge and the tray tooltip comes from git when CMake configures: the newest `v*` tag, plus the commits since it (`0.7.0`, `0.7.0-1-gabcdef`, with `-dirty` for uncommitted changes). Without git it is `0.0.0`, meaning unknown. To set it yourself, configure with `-DFIRE_VERSION=1.2.3`.

### Manual CMake Build (Clang or MSVC)
Open an **x64 Native Tools Command Prompt for VS** and run:

**With Clang + Ninja (fastest):**
```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_CXX_COMPILER=clang-cl -DCMAKE_LINKER=lld-link
cmake --build build
```

**With MSVC (`cl.exe`) + Ninja:**
```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

**Optional — Build the standalone `farui` demos (`farui_demo`: `WindowMode::App`, `TableView`, `KeyValueList`, `Question`; `farui_controls`: Far dialogs on a character grid, sized by their font; `farui_effects`: the smallest window with effects):**
```bat
cmake -S . -B build -DFARUI_BUILD_EXAMPLES=ON
cmake --build build --target farui_demo farui_controls farui_effects
build\lib\farui\farui_demo.exe
build\lib\farui\farui_controls.exe
build\lib\farui\farui_effects.exe
```

### Runtime Files (in `out\`)
- `fire.exe` — launcher executable
- `fire.ini` — configuration, themes, `[folders]`, `[repos]`, `[paths]`, `[commands]`, `[menu:*]`, `[exclude]`, `[ratings]`
- `fire_history.tsv` — persistent launch frecency history (created automatically)
- `fire_clipboard.tsv` — persistent clipboard history (created automatically)
- `fire_modes.tsv` — persistent Shell (`Alt+?`) and Calculator (`Alt+=`) history (created automatically)
- `fire_notes.md` — quick capture notes from `fire:note <note>` (created automatically)
