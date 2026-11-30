# obs-twitch-chat-overlay — OBS plugin

Registers a native **"Twitch Chat Overlay"** source in OBS. All settings
(channel, template, colors, behavior) live in the normal OBS **Properties**
dialog. Chat connects to Twitch anonymously — **no API keys, no login**.

It wraps the bundled `data/overlay.html` (same overlay as the standalone
browser-source version, tested rendering: badges, username colors, Twitch
emotes, sub/raid/room notices, ban handling, responsive scaling) inside an
internal `browser_source`, and passes the properties to it as URL parameters.

## What you get in OBS

Sources → **+** → **Twitch Chat Overlay**:

- **Channel** — your Twitch username. Can be left **empty**: the source then
  shows an in-preview setup card asking for it (use **Interactions…** to type),
  and remembers the answer.
- **Template** — Dark Glass / Minimal Light / Neon / Boxed Classic / **Custom**
- **Custom template** group — background + opacity, text, accent, font family,
  radius, gap, blur, shadow
- Width/height, max messages, fade timer, font size, responsive or fixed scale
- Badges / timestamps / username colors / hide `!commands` toggles
- Sub / raid / room notices toggles, mention highlighting
- **Page background for chroma key** — Transparent / Chroma green / Chroma
  magenta / Custom color (for Window Capture workflows)

Settings are ordinary OBS scene-collection properties — they save and reload
automatically. (The overlay's built-in `S` panel is still there too; its
memory kicks in only when the plugin properties haven't changed.)

## Requirements

- OBS Studio 28+ (64-bit) with **obs-browser** — included in standard Windows
  OBS installs. If obs-browser is missing, the source logs an error instead.
- To build: **Visual Studio 2022** (Desktop development with C++),
  **CMake 3.22+**, and an **obs-studio build tree** that exports `libobs`.

## Building

### 1. Build libobs (once)

`find_package(libobs)` needs an obs-studio build tree:

```bat
git clone --recursive https://github.com/obsproject/obs-studio
cd obs-studio
```

Then follow the official Windows build instructions to configure once with the
prebuilt dependency package (`dependencies2022` from the OBS CI) — see
https://obsproject.com/kb/how-to-build-obs-studio — e.g.:

```bat
cmake -S . -B build64 -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH="C:\dev\obs-deps"
cmake --build build64 --config Release --target libobs
```

### 2. Build the plugin

```bat
set OBS_BUILD_DIR=C:\dev\obs-studio\build64
set OBS_INSTALL_DIR=C:\Program Files\obs-studio
build-windows.bat
```

The script configures, builds, and copies
`twitch-chat-overlay.dll` → `OBS\obs-plugins\64bit\` and
`data\` → `OBS\data\obs-plugins\twitch-chat-overlay\` (run as Administrator if
the copy fails). Then restart OBS.

Manual alternative:

```bat
cmake -S . -B build -A x64 -DCMAKE_PREFIX_PATH="C:\dev\obs-studio\build64"
cmake --build build --config Release
```

## Install layout

```
OBS/
  obs-plugins/64bit/twitch-chat-overlay.dll
  data/obs-plugins/twitch-chat-overlay/
    overlay.html          <- the overlay renderer
    locale/en-US.ini
```

## Troubleshooting

- **"could not create browser_source"** in the OBS log → obs-browser is not
  present/loaded. Reinstall OBS with the browser source component.
- **Nothing shows** → if no channel is set yet, the source shows a "Connect your
  Twitch chat" card — right-click the source → **Interactions…** and type it
  there (or set it in Properties). The top-left status line also reports
  connection state.
- **Props changes don't apply** → they always do: the plugin rewrites the page
  URL when properties change, which overrides any saved panel tweaks.
