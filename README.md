# Fire

An ultra-lightweight, native C++20 Windows launcher inspired by **Alfred** and styled after **Far Manager**, built on Win32 + Direct2D / DirectWrite with zero external dependencies (~460 KB static `.exe`, ~5–15 MB RAM).

## Screenshots

### Main Window + Left Hotkeys Panel (`1Recent` default tab)
![Fire Main and Hotkeys](docs/fire-main.png)

### Windows Settings & Embedded Far-Style Scrollbar (`F6`)
![Fire Settings](docs/fire-settings.png)

### Quick Actions (`Ctrl+K` or right-click)
![Fire Quick Actions](docs/fire-actions.png)

## Architecture

- **`lib/farui/`** — Standalone reusable Far Manager–style Win32 + Direct2D/DirectWrite UI library (`farui::PopupWindow`, `farui::Theme`, `farui::ViewModel`): double-line box frame, top title & bottom hint cutouts, F1–F10 tab strip, yellow fuzzy-match highlighting, embedded `▲ ░ █ ▼` border scrollbar, status bar, Per-Monitor HiDPI, and sharp Windows 11 corners.
- **`src/`** — Fire launcher engine: config, multi-word fuzzy matcher, persistent frecency & clipboard history, sources, calculator/converter, and Win32 execution.

## Sources & Features

| Tab | Key | What It Reaches |
|---|---|---|
| `0All` | `F10` | Unified multi-word fuzzy search across Apps, Tools, Settings, Windows, Repos, SSH, Snippets |
| `1Recent` | `F1` | *(Default)* Launch history sorted newest-first; auto-switches to `0All` when typing something new |
| `2Custom` | `F2` | `[commands]`, `[snippets]`, built-in generators (UUID, ISO/Unix timestamps), and `[menu:*]` submenus |
| `3Tools` | `F3` | Watched `[folders]` (0% idle CPU change detection), `[repos]`, `~/.ssh/config`, Quick Folders & Drives |
| `4Apps` | `F4` | Start Menu (`.lnk`/`.exe`), Windows `App Paths` registry, and UWP / Microsoft Store apps |
| `5Win` | `F5` | Live open window switcher (`w <query>`) |
| `6Settings` | `F6` | `ms-settings:*` catalog, classic `.cpl`/`.msc` admin tools, Core Audio Volume & Mic mute, Power & Autostart (`$ <query>`) |
| `7Clip` | `F7` | Persistent clipboard history (`fire_clipboard.tsv`, last 50 clips; `cb <query>`) |
| `8Procs` | `F8` | Live process list sorted by RAM (`kill <name>`; `Enter` terminates & refreshes) |
| `9Files` | `F9` | Voidtools Everything IPC search (`f <query>`, zero SDK DLLs) |

Plus:
- **Quick Calculator & Converter:** `23*47`, `0xff + 16`, `2^10`, `sqrt(256)` (with hex/binary display) and 10-digit Unix timestamp → local date (`Enter` copies).
- **Quick Actions (`Ctrl+K` or right-click):** Exclude item, exclude filename, demote (`-50`) / boost (`+50`) rating in `fire.ini`, run as Administrator, copy path, open containing folder.
- **Pattern Ratings (`[ratings]`):** Boost or demote items by glob pattern (e.g. `*setup* = -60`).
- **Theme Presets (`[theme]`):** `preset = far-navy | amber | green` (or custom hex colors).

## Keybinds

- `Alt + Space` — Toggle Fire (configurable in `fire.ini`)
- `F1`–`F10` / `Tab` / `Shift+Tab` — Switch tabs (`F10` = `0All`, `F1` = `1Recent`)
- `Alt + 1..9` — Instant launch of visible row 1–9
- `Alt + <letter>` — Instant mnemonic launch for custom commands
- `Enter` / `Ctrl + Enter` — Run / Run as Administrator (or Direct Paste on Clip/Snippet; Terminal on Repo)
- `Ctrl + K` (or right-click) — Quick Actions on selected item
- `> <cmd>` — Run shell command · `g / gh / yt / cpp <query>` — Web search
- `F11` — Reload config & index · `F12` — Edit `fire.ini` · `Esc` — Back / Clear / Hide

## Build (Windows + Clang + CMake + Ninja)

```bat
build.bat
```

Outputs a self-contained `out\fire.exe` + `out\fire.ini` (all `.obj` intermediates stay in `build\`).
