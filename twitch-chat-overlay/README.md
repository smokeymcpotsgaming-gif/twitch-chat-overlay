# Twitch Chat Overlay (local, OBS Browser Source)

A fully local Twitch chat overlay for OBS. No API keys, no OAuth, no third-party
websites — just your Twitch channel name. It connects directly to Twitch's chat
WebSocket as an anonymous guest (`justinfan...`), which is read-only and needs no
account.

> **Want a native OBS plugin instead?** See `../obs-twitch-chat-overlay/` — it
> registers a "Twitch Chat Overlay" source with a normal OBS Properties dialog
> (same overlay underneath, built as a C plugin).

## Files

| File | Purpose |
|---|---|
| `Twitch Chat Overlay.bat` | **Double-click to run** — opens the overlay in its own Chrome window (works with or without OBS) |
| `overlay.html` | The overlay itself — loaded by the launcher, or by OBS as a Browser Source |
| `settings.json` | Settings: channel, template, behavior, custom template values |
| `templates.json` | The built-in style templates (Dark Glass, Minimal Light, Neon, Boxed Classic) |

## Run it any time (Chrome window)

Double-click **`Twitch Chat Overlay.bat`**. It opens `overlay.html` in a clean
Chrome app window — no tabs or address bar, just the chat overlay. First run
asks for your channel; it's remembered afterwards.

- Resize the window freely — the overlay is responsive and scales with it.
- **Remembers size + position**: it reopens exactly as you closed it.
- **Single instance**: double-clicking the `.bat` while it's open just focuses
  the existing window — no duplicate copies.
- **Clean quit**: closing the window quits everything — the overlay runs in its
  own dedicated Chrome profile (`tto-chrome-profile` folder), so nothing lingers
  in the background and your normal Chrome browser is never touched.
- Optional custom size: `Twitch Chat Overlay.bat 600 800`
- **Try demo (twitchdev)** button on the start card (also in the `S` panel):
  live `#twitchdev` chat plus sample messages so the window is never blank —
  samples stop automatically once real chat messages arrive. Demo mode is never
  saved to memory.
- If chat is quiet you'll see "waiting for chat messages…" instead of an empty
  page.
- Tip: in OBS you can alternatively **Window Capture** this Chrome window.
- (If Chrome isn't found, it opens in your default browser instead.)

## 1. Run it

No setup needed — the overlay starts immediately and **asks for your channel on
first launch** (a small card in the overlay). Type your channel name, hit
**Connect**, and it's remembered for next time (cookie + localStorage memory).

You can also pre-set it in `settings.json`:

```json
"channel": "your_channel_name"
```

(Just the name — no `https://twitch.tv/`, no capital letters needed.)

## 2. Add it to OBS

1. OBS → **Sources → + → Browser**
2. Check **Local File** and browse to `overlay.html`
3. **Important:** check **Local file access** (this lets the overlay read the JSON files)
   - If you forget it, the overlay still works using built-in defaults — it just can't see your JSON edits.
4. Suggested size: **400 × 900** for a side column, **1280 × 250** for a bottom bar
   (it's responsive — text scales with the box size)
5. Leave custom CSS field empty (the overlay sets its own transparent background)
6. Optional: leave *"Shutdown source when not visible"* **off** so chat history survives scene switches

## 3. Pick a style

In `settings.json`, set:

```json
"template": "dark-glass"
```

Available: `dark-glass`, `minimal-light`, `neon`, `boxed-classic`, or `custom`
(all names are listed in `templates.json`).

### Custom template

Set `"template": "custom"`, then edit the `customTemplate` block in `settings.json`
(background + opacity, text color, accent, font family, corner radius, message gap,
backdrop blur, text shadow). All template fields are plain CSS values — you can
tweak any of them.

## 4. Settings panel (inside OBS)

You don't have to edit JSON by hand:

1. Right-click the browser source → **Interactions…**
2. Click in the preview and press **S**
3. Change channel / template / colors / behavior, then **Save (memory)**
4. **Copy settings.json** puts your current settings on the clipboard so you can
   paste them into the file to make them permanent

## Settings & "memory"

- Settings come from `settings.json` + `templates.json`.
- Everything you change in the panel is stored in **cookie + localStorage memory**
  and **overrides the JSON files** until you hit **Reset memory**.
- Precedence: **memory → JSON files → built-in defaults**.

### `behavior` keys

| Key | Meaning |
|---|---|
| `maxMessages` | How many messages stay on screen |
| `messageFadeSeconds` | Fade out messages after N seconds (0 = keep) |
| `scaleMode` | `"auto"` = responsive scaling with the source size, `"fixed"` = no scaling |
| `showBadges` | MOD/SUB/VIP/STREAMER pills |
| `showTimestamps` | HH:MM before each message |
| `usernameColors` | Twitch name colors (falls back to a palette) |
| `hideCommandMessages` | Hide messages starting with `!` |
| `showSubNotices` / `showRaidNotices` / `showRoomNotices` | Sub, raid, and room notice lines |
| `highlightMention` | Username — messages containing it get highlighted |
| `pageBackground` | `transparent` (default) or a CSS color like `#00ff00` — solid page background for **chroma keying** |
| `fontSize` | Font size override in px (also settable in the panel) |

## Chroma key (Window Capture)

If you capture the Chrome window (**Window Capture**) instead of using an OBS
Browser Source, transparency is lost — so set **Page background** to *Chroma
green* (or any key color) in the `S` panel, then add a **Chroma Key** filter on
the capture source in OBS and pick the same color.

Tip: translucent message bubbles let the key color bleed through — set the
template's background opacity to 100% (Custom template → Opacity) so the
messages key cleanly.

## Responsive behavior

With `scaleMode: "auto"` (default), fonts, badges, emotes, padding, and gaps all
scale smoothly with the browser-source size, so the same overlay works as a narrow
side column or a wide bottom bar. Long words and links wrap instead of overflowing.

## Notes

- The overlay is **read-only** — it can't send chat messages (that's exactly why no
  login/API is needed).
- Emote images are loaded from Twitch's public CDN; badges are shown as text pills
  (no badge API calls).
- Chat uses `wss://irc-ws.chat.twitch.tv` (secure WebSocket — the plain `ws://`
  endpoint was shut down by Twitch in August 2025).
- If chat doesn't appear: confirm the channel name, and confirm **Local file access**
  is checked. The overlay shows a status hint in its top-left corner while
  connecting or when something is wrong (it auto-hides when connected).
