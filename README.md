# Twitch Chat Overlay

A fully local Twitch chat overlay — no API keys, no login, no third-party
services. It connects directly to Twitch's chat WebSocket as an anonymous
guest (`justinfan...`), which is read-only and needs nothing but your channel
name.

## What's in this repo

| Path | What it is |
|---|---|
| `twitch-chat-overlay/` | **The overlay** — `overlay.html` (runs standalone), the Chrome launcher (`Twitch Chat Overlay.bat`), JSON settings and style templates |
| `obs-twitch-chat-overlay/` | **OBS plugin** (C, libobs) — registers a native "Twitch Chat Overlay" source with a Properties dialog |
| `publish.ps1` / `publish.bat` | GitHub publisher: versioned uploads, tags, releases and pull requests |
| `VERSION` | Current version (also the git tag: `v<version>`) |

## Quick start

Double-click **`twitch-chat-overlay/Twitch Chat Overlay.bat`**:

- Opens the overlay in its own Chrome window — remembers the **size and
  position** it was closed at, single instance, quits cleanly (dedicated
  Chrome profile, your browser is untouched)
- First run **asks for your channel** (or hit *Try demo (twitchdev)*)
- Press **S** inside the window for settings: style templates + custom
  template, colors, fades, badges, timestamps, chroma-key background, etc.

In OBS you can also use it as a **Browser Source** (`overlay.html`, enable
*Local file access*), or **Window Capture** the Chrome window with a chroma-key
background. The plugin source needs a one-time build (see
`obs-twitch-chat-overlay/README.md`); the built DLL can be installed per-user
in `C:\ProgramData\obs-studio\plugins\twitch-chat-overlay\` — no Administrator
rights needed.

## Publishing & versioning

The repo is public: https://github.com/smokeymcpotsgaming-gif/twitch-chat-overlay

After changing anything, upload a new version:

```bat
publish.bat release "what changed"
```

This uploads all changes as one clean commit on `main`, bumps the patch
version in `VERSION`, tags it `vX.Y.Z` and creates a GitHub release with the
change list. Use `publish.bat release minor "..."` or `release major "..."`
for bigger bumps. `publish.bat status` shows what would upload first.

Every change is published automatically as well: a scheduled task runs
`publish.bat autorelease` and releases a new patch version whenever the files
changed.

### Pull requests

```bat
publish.bat pr "My change" "why it's good"
```

Uploads the current files on a new branch (`change/vX.Y.Z`) and opens a pull
request against `main`. Review it on GitHub, or merge from the command line:

```bat
publish.bat merge <pr-number>
```

## Changelog

| Version | Highlights |
|---|---|
| v1.0.0 | Initial release - overlay, styles, Chrome launcher, OBS plugin, publisher |
| v1.0.2 | **OBS plugin fixes** - Properties now reach the page (local-file mode + generated settings page), `OBS_SOURCE_CUSTOM_DRAW` + `enum_active_sources` so the source renders instead of flooding `gs_effect_loop` and crashing OBS |
| v1.0.3 | Prebuilt plugin DLL attached to the releases (x64, built against OBS 33.0.3) - copy into `C:\ProgramData\obs-studio\plugins\twitch-chat-overlay\` and set `OBS_PLUGINS_PATH` |

## Security

The GitHub token is **never stored in this repository**. The publisher reads it
at runtime from the `GITHUB_TOKEN` environment variable or from
`%USERPROFILE%\.tto-github-token` (outside the repo). To set or rotate it:

```bat
publish.bat settoken <your-new-token>
```
