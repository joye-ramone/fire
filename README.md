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

### Quick Actions (`Ctrl+K` or right-click)
![Fire Quick Actions](docs/fire-actions.png)

### Hidden Easter Egg (`tetris`)
![Fire Tetris](docs/fire-tetris.png)

## Architecture

- **`lib/farui/`** — Standalone reusable Far Manager–style Win32 + Direct2D/DirectWrite UI component library (`Rect`, `Theme`, `Canvas`, `Window` [`Popup` / `SidePanel` / resizable `App`], `TextInput`, `TabBar`, `ListView`, `TableView`, `KeyValueList`, `StatusBar`, `ModalDialog`, `SplitPane`, `PopupWindow`). Zero external dependencies.
- **`src/`** — Fire launcher engine: config, multi-word + 1-typo fuzzy matcher, persistent frecency & clipboard history, async non-blocking sources, Core Audio controls, Window Tiling, calculator/converter, and Win32 execution.

## Sources & Features

| Tab | Key | What It Reaches |
|---|---|---|
| `0All` | `F10` | Multi-word + 1-typo fuzzy search across all sources; supports `<type>:` prefix filters (`web:`, `repo:`, `ssh:`, `snip:`, `tf:`, `port:`, `svc:`, `menu:`, `tool:`, `app:`, `cmd:`, `set:`, `sys:`) |
| `1Recent` | `F1` | *(Default)* Launch history sorted newest-first with background icon pre-warming; auto-switches to `0All` when typing something new |
| `2Commands` | `F2` | `[commands]` (supports `{1}` args & `;;` multi-launch), `[snippets]`, UUID/timestamp generators, clipboard transforms (`tf:`), `[menu:*]` submenus |
| `3Tools` | `F3` | Watched `[folders]` (supports `path \| *.ext \| depth=N` filters, 0% idle CPU), `[repos]`, `~/.ssh/config`, Quick Folders & Drives (with inline `\...\` compact paths) |
| `4Apps` | `F4` | Start Menu (`.lnk`/`.exe`), Windows `App Paths` registry, and UWP / Microsoft Store apps |
| `5Win` | `F5` | Live open window switcher (`w <query>`) with async 32×32 window icons |
| `6Settings` | `F6` | `ms-settings:*`, classic `.cpl`/`.msc` tools, Core Audio Volume/Mic/Output Switcher, Window Tiling, Power & Autostart (`$ <query>`, with natural-language synonym dictionary: `uninstall`, `remove app`, `dark mode`, `firewall`, `partitions`, `env`, etc.) |
| `7Clip` | `F7` | Persistent clipboard history (`fire_clipboard.tsv`, last 50 clips; `cb <query>`) |
| `8Procs` | `F8` | Async live process list sorted by RAM with full `.exe` paths & icons (`kill <name>`; `Enter` prompts confirmation & terminates) |
| `9Everything` | `F9` | Voidtools Everything IPC search (`f <query>`, zero SDK DLLs, `<File>`/`<Folder>` tags, live `shown/total` count, `Ctrl+F` filter cycling across 9 groups, `Ctrl+O` to open Everything with current query; auto-hidden if Everything is not running) |

Plus:
- **3-Panel Far Cockpit:** Left `HOTKEYS` cheat sheet (`Ctrl+H`) · Center `FIRE` with unified 2-line + 32×32 async icon status bar, context-aware bottom hints, and inline `\...\` compact paths · Right `SYSINFO` panel (`Ctrl+I` — `Host`, `User`, live `CPU`/`RAM`/`Commit` bars, `Procs`, `Disk` free, `Display`, `Uptime`, `Clock`, `Audio`/`Mic`, `Layout`, `Fire` RAM, `Battery`, `Timer`; 0% CPU when hidden).
- **Interactive Settings Dialog (`F12` / `Ctrl+,`):** Far-style dialog with live theme preset switching (`Far Black`, `Far Navy`, `Amber CRT`, `Matrix Green`), interactive global activation hotkey recorder, live TrueType monospace **Main Font & Size** picker, and 2-column source/panel checkboxes saved in a single batch write to `fire.ini`.
- **Navigation Stack:** Drilling into `<Menu>` submenus or `Ctrl+K` Quick Actions and pressing `Esc` / `Backspace` restores your exact previous tab, query, selected row, and scroll offset.
- **Window Tiling (`Window Tiling »` / `tile ...`):** Acts on the previously active window — *Left/Right/Top/Bottom Half*, *Center 75%*, *Maximize/Restore*, *Next Monitor*, *Toggle Always On Top*.
- **Confirmation Dialogs:** Far-style `Yes / No` modal before destructive actions (*Restart*, *Shut Down*, *Sign Out*, *Empty Recycle Bin*, *Kill Process*).
- **Live Path Browser:** Type `C:\...` or `F:\...` to browse directories live (`Enter` drills into folders, `Ctrl+Enter` opens Windows Terminal there).
- **Listening Port Inspector (`port:` / `Listening Ports »`):** Async `GetExtendedTcpTable` (IPv4 + IPv6) showing `:port  exe  [PID]`, full `.exe` path, and icon — `Enter` confirms and kills the owning process.
- **Windows Services Control (`svc:` / `Windows Services »`):** Async service list (`[Running]` / `[Stopped]`) with confirmation dialog to start/stop services via elevated `sc.exe`.
- **Clipboard Transforms (`tf:`):** Instant transforms on current clipboard text — **JSON Pretty-Print / Minify**, **Base64 Encode / Decode**, **URL Encode / Decode**, **UPPER / lower**, **Strip Newlines**, and **SHA-256 Hash** (`Enter` copies, `Ctrl+Enter` pastes directly).
- **Quick Calculator, Unit Converter, Notes & Timer:** `23*47`, `0xff + 0b10110`, `100 km to mi`, `4096 mb to gb`, `72 f to c`, 10-digit Unix timestamps · `note <text>` → `fire_notes.md` · `timer 5m coffee`.
- **Quick Actions (`Ctrl+K` or right-click):** Exclude item/filename, demote (`-50`) / boost (`+50`) `[ratings]` in `fire.ini`, run as Administrator, copy path, open containing folder, plus **Open in Editor** / **Open in File Manager** (when `editor` / `file_manager` are set in `fire.ini`).
- **Hidden Easter Egg:** Type `tetris` (or `play tetris`) for a built-in Far-style Tetris game (0% CPU when closed or paused).

## Keybinds

- `Alt + Space` — Toggle Fire (configurable via `Ctrl+,` Settings Dialog or `fire.ini`)
- `F1`–`F10` / `Tab` / `Shift+Tab` — Switch tabs (`F10` = `0All`, `F1` = `1Recent`)
- `Alt + 1..9` — Instant launch of visible row 1–9
- `Alt + <letter>` — Instant mnemonic launch for custom commands
- `Enter` / `Ctrl + Enter` — Run / Run as Administrator (or Direct Paste on Clip/Snippet; Terminal on Repo/Path)
- `Ctrl + K` (or right-click) — Quick Actions on selected item
- `F12` / `Ctrl + ,` — Open Fire Settings Dialog · `Shift + F12` — Edit `fire.ini`
- `Ctrl + F` / `Ctrl + O` *(on `9Everything` tab)* — Cycle Everything filter / Open Everything window with current query
- `Ctrl + H` / `Ctrl + I` — Toggle left `HOTKEYS` / right `SYSINFO` panels
- `Ctrl + V` / `Shift + Insert` — Paste clipboard (replaces query; `Ctrl + Shift + V` appends)
- `> <cmd>` — Run shell command · `g / gh / yt / cpp <query>` — Web search · `web: / ssh: / repo: / port: / svc: / tf:` — Type filters
- `F11` — Reload config & index · `Esc` — Back / Clear / Hide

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
- If you use **Visual Studio 2022** instead of 2026, update the two paths at the top of `build.bat`:
  - `vcvars64.bat` → `C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat`
  - `CLANG_BIN` → `C:/Program Files/Microsoft Visual Studio/2022/Community/VC/Tools/Llvm/x64/bin` (or `C:/Program Files/LLVM/bin` for standalone LLVM)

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

**Optional — Build standalone `farui` component demo (`WindowMode::App`, `TableView`, `SplitPane`, `ModalDialog`):**
```bat
cmake -S . -B build -DFARUI_BUILD_EXAMPLES=ON
cmake --build build --target farui_demo
build\lib\farui\farui_demo.exe
```

### Runtime Files (in `out\`)
- `fire.exe` — launcher executable
- `fire.ini` — configuration, themes, `[folders]`, `[repos]`, `[commands]`, `[menu:*]`, `[exclude]`, `[ratings]`
- `fire_history.tsv` — persistent launch frecency history (created automatically)
- `fire_clipboard.tsv` — persistent clipboard history (created automatically)
- `fire_notes.md` — quick capture notes from `note <text>` (created automatically)
