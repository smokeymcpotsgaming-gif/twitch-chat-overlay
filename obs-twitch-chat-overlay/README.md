# obs-twitch-chat-overlay — OBS plugin

Registers a native **"Twitch Chat Overlay"** source in OBS. All settings
(channel, template, colors, behavior) live in the normal OBS **Properties**
dialog. Chat connects to Twitch anonymously — **no API keys, no login**.

It wraps the bundled `data/overlay.html` (same overlay as the standalone
browser-source version, tested rendering: badges, username colors, Twitch
emotes, sub/raid/room notices, ban handling, responsive scaling) inside an
internal `browser_source`, and hands the properties to it through a generated
local page — see *How the settings get to the page* below.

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
- **External Window** — button that opens the same overlay in a browser window
  (see *Streamer chat window*)

Settings are ordinary OBS scene-collection properties — they save and reload
automatically. (The overlay's built-in `S` panel is still there too; its
memory kicks in only when the plugin properties haven't changed.)

## How the settings get to the page

The Properties dialog values cannot travel in a URL. A browser source loads
the bundled page in obs-browser's **local file** mode (`is_local_file` +
`local_file`), which serves it from obs-browser's own `http://absolute/`
origin, and Chromium drops the query string on local file loads. A URL like
`overlay.html?channel=x&template=neon` therefore arrives with an **empty**
query: the properties are ignored and the page silently falls back to its own
saved memory. That is why properties appeared to do nothing.

So the plugin writes the settings **into the page**:

1. `build_params()` turns the properties into a URL-encoded parameter string.
2. `write_settings_page()` copies `overlay.html` into the plugin's data folder
   as `tto-settings-<hash>.html` with
   `<script>window.__TTO_QUERY="…"</script>` injected after `<head>`.
   The hash is of the settings, and only the newest generated file is kept.
3. The child browser source is pointed at that file with `is_local_file` +
   `local_file`.
4. `overlay.html` reads `window.__TTO_QUERY` exactly like a query string (it
   wins over panel memory when it changed), so Properties changes apply, and a
   changed setting produces a new file name — a new URL — so obs-browser
   actually reloads instead of skipping the update.

Two source-level details matter for a source that only draws a child source:

- `output_flags` must include **`OBS_SOURCE_CUSTOM_DRAW`**. Without it libobs
  starts its own effect pass around `video_render`, the child starts one
  inside it, and the log fills with `gs_effect_loop: An effect is already
  active` — nothing renders, and OBS can crash during scene load.
- The source must implement **`enum_active_sources`** and report the child.
  That is how libobs activates and ticks it; without it the CEF browser is
  never created and the source renders nothing.

## Streamer chat window

Sources → the overlay's **Properties** → **External Window**.

The button regenerates the settings page from the source's current properties
and opens it in the system's default browser. On Windows it uses
`ShellExecuteW`, and falls back to `explorer.exe` when ShellExecute refuses
(which it does inside OBS: its main thread COM setup makes `ShellExecuteW`
fail) — the fallback resolves the `.html` file association through
`CreateProcessW`, which needs neither ShellExecute nor COM. macOS uses `open`,
Linux `xdg-open`. The streamer gets their own readable
chat window — same channel, template, colors, badges and fade as the overlay
on stream — without adding anything to the scene, and OBS does not have to be
the viewer. It is a second view of the same anonymous chat connection, so it
costs nothing extra: no login, no API key, no bot.

The window keeps the page's own features: press **S** for the settings panel,
`panel=1` in the injected settings opens it on start.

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
    overlay.html          <- the overlay renderer (template)
    locale/en-US.ini
    tto-settings-<hash>.html   <- generated at runtime: the page with the
                                  current settings injected (auto-cleaned)
```

### Install without building OBS (per-user, no admin)

OBS 30+ also loads plugins from the per-user plugin folder, which is writable
without Administrator rights and does not need an obs-studio build tree for
`find_package(libobs)`:

```
C:\ProgramData\obs-studio\plugins\twitch-chat-overlay\
  bin\64bit\twitch-chat-overlay.dll
  data\overlay.html
  data\locale\en-US.ini
```

Copy the built `build\Release\twitch-chat-overlay.dll` and the `data\` folder
there, then start OBS. Keep the generated pages in this folder — the plugin
writes them next to `overlay.html`.

## Troubleshooting

- **"could not create browser_source"** in the OBS log → obs-browser is not
  present/loaded. Reinstall OBS with the browser source component.
- **Nothing shows** → if no channel is set yet, the source shows a "Connect your
  Twitch chat" card — right-click the source → **Interactions…** and type it
  there (or set it in Properties). The top-left status line also reports
  connection state.
- **Props changes don't apply** → check the OBS log for the line
  `[twitch-chat-overlay] settings page: …\tto-settings-<hash>.html`. If it is
  missing, the plugin cannot write into its data folder, so it falls back to a
  plain `file://` URL, where Chromium drops the query string and the settings
  are lost. Install into a writable plugin folder (see *Install without
  building OBS*), and keep the page template named exactly `overlay.html`.
- **`gs_effect_loop: An effect is already active` flooding the log** → the
  source is drawing a child source without `OBS_SOURCE_CUSTOM_DRAW` (see
  *How the settings get to the page*). This also crashes OBS on scene load.
