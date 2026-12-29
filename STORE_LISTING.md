# RePebble Appstore Listing — Instant Action

## Listing Metadata

- **App Name:** `Instant Action`
- **Author:** `Alexzoin`
- **Version:** `1.0.0`
- **Live Store URL:** https://apps.repebble.com/instant-action_45125edce18c494790a878c1
- **Source URL:** https://github.com/Alexzoin/pebble-instant-action
- **Suggested Category:** `Tools & Utilities` (or `Remotes`)
- **Small Icon (80×80):** `store/icon_small_80x80.png`
- **Large Icon (144×144):** `store/icon_large_144x144.png`
- **Supported Platforms:** `aplite`, `basalt`, `chalk`, `diorite`, `emery`, `flint`, `gabbro`

## Description (Appstore Copy — ~920 chars)

Trigger a Google Home device, scene, or household automation from your Pebble with a single Quick Launch press—no menus, no scrolling, and no pulling out your phone.

Designed for eyes-free control, Instant Action launches straight into your pre-configured Google Home action, confirms progress with distinct haptic pulses (plus green/red RGB backlight feedback on Pebble Time 2), and automatically returns to your watchface on success. If something goes wrong, it lingers with clear diagnostics so you know why.

Features:
- Zero-interaction Quick Launch execution (bind to Up + Down or any shortcut)
- Supports Toggle On/Off, Turn On/Off, Lock/Unlock (uses your Google Home plugin PIN), Brightness, Mute, Media Controls, Scenes, and Household Automations
- Helpful App Menu screen showing your configured action with a Select-to-test button (optional toggle to auto-trigger from the app list too)
- Green/red RGB backlight feedback on supported Pebble watches (toggleable in settings)
- Minimal permissions: delegates all authentication and API calls to the official Google Home plugin (requests zero direct Internet permission)

Requirements:
- Core Devices Pebble mobile app (v2.0+) with the official Google Home plugin installed and signed in.

## Release Notes (`1.0.0`)

Initial release of Instant Action by Alexzoin:
- Headless Quick Launch Google Home trigger with distinct haptics and animated confirmation UI
- Native PebbleOS visual design across all Pebble platforms (including Pebble Time 2 RGB backlight feedback)
- Zero-CDN phone settings page with live device & automation discovery, Test Now, and watch behavior toggles

## Publish via CLI (Draft First)

From your Ubuntu WSL terminal inside the project directory:

```bash
pebble publish \
  --no-gif-all-platforms \
  --name "Instant Action" \
  --category "tools-and-utilities" \
  --icon-small "store/icon_small_80x80.png" \
  --icon-large "store/icon_large_144x144.png" \
  --screenshots \
    store/screenshots/emery_success.png \
    store/screenshots/emery_in_progress.png \
    store/screenshots/emery_failure.png \
    store/screenshots/emery_menu_info.png \
    store/screenshots/flint_success.png \
    store/screenshots/flint_menu_info.png \
    store/screenshots/basalt_success.png \
    store/screenshots/chalk_success.png \
  --release-notes "Initial release of Instant Action."
```

- By default `pebble publish` creates a **private draft** (it does **not** pass `--is-published`).
- Review your listing at **https://developer.repebble.com/dashboard**, paste the description above if prompted or not already entered, and click **Publish** when ready!
- *(Tip: if you want to pass the description non-interactively too, omit `--non-interactive` and `pebble publish` will interactively prompt you for any missing fields and show the exact valid category keys.)*
