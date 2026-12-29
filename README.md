# Instant Action (Google Home for Pebble)

**Install on your Pebble:** [RePebble Appstore — Instant Action](https://apps.repebble.com/instant-action_45125edce18c494790a878c1)

Zero-interaction PebbleOS watchapp by **Alexzoin** supporting **all Pebble platforms** (`aplite`, `basalt`, `chalk`, `diorite`, `emery`, `flint`, `gabbro`) paired with the Core Devices Pebble mobile app (`v2.0.0+`).

Bind **Instant Action** to a Quick Launch button shortcut (e.g., `Up + Down`) to trigger a pre-configured Google Home device, scene, or household automation through the official `googlehome` Pebble plugin—with distinct haptic pulses, green/red RGB backlight feedback on Pebble Time 2, a snappy animated confirmation screen, and automatic return to your watchface.

<p align="center">
  <img src="store/screenshots/emery_menu_info.png" alt="App Menu Info" width="160">
  <img src="store/screenshots/emery_in_progress.png" alt="In Progress" width="160">
  <img src="store/screenshots/emery_success.png" alt="Success" width="160">
  <img src="store/screenshots/emery_failure.png" alt="Failure" width="160">
</p>

## Features

- **Eyes-Free Quick Launch:** Launches straight into your configured Google Home action and auto-exits after 1.2s on success.
- **App Menu Info & Test Screen:** Opening from the watch app menu shows your selected target & action, a Quick Launch reminder, and a **Select-to-test** button (returns smoothly to the info screen without closing). Includes a phone setting to disable this screen and trigger immediately from the app list if preferred.
- **Safe Phone Settings Mode:** Opening settings on the phone puts the watch calmly into Settings Mode so configuring never fires your smart home or closes the settings page.
- **Haptics & RGB Backlight Feedback:** Distinct custom vibration patterns (`launch`, `dispatch`, `success`, `error`) plus optional green/red RGB backlight flashes on Pebble Time 2 (`emery`).
- **Broad Google Home Support:** Toggle On/Off, Turn On/Off, Toggle Lock / Lock / Unlock (delegates lock PINs to the official Google Home plugin), Brightness, Toggle Mute, Media Controls, Scenes, and Household Automations.
- **Minimal Permissions:** Uses Pebble `manifestVersion: 2` and declares only `InvokeAction` scoped to the official `googlehome` plugin (`d93ea4f2-6bb2-4f51-a766-29dbe481c170`). Requests **no direct Internet permission**.

## Architecture & Plugin Schema

Delegates all Google Home OAuth, PIN challenges, and API calls to [`coredevices/pebble-apps/googlehome`](https://github.com/coredevices/pebble-apps/tree/main/googlehome):

- **Plugin UUID:** `d93ea4f2-6bb2-4f51-a766-29dbe481c170`
- **Sources:** `home/device` and `home/automation`
- **Toggle Engine:** Because `googlehome` exposes explicit actions (`turn_on` / `turn_off`, `lock` / `unlock`, `set_muted`), toggle actions perform a one-shot `Pebble.subscribeToSource('home', 'device')` read, invert live state, and invoke the matching action.
- **Settings Page:** Zero-CDN bundled `config.html` communicating live with PKJS over Pebble v2's `configmessage` bridge.

## Project Structure

- `package.json` — Pebble manifest v2 (all 7 platforms), `messageKeys`, `usesPermissions`, `configPage`, menu icon
- `wscript` — Pebble SDK build rules
- `src/c/app.h` — State machine, persistence keys, protocol constants
- `src/c/main.c` — Lifecycle, launch-reason routing (`Quick Launch` / `App Menu` / `Phone Settings`), RGB backlight feedback, watchdog timers
- `src/c/haptics.c` — Custom `VibePattern` cadence (`{35}`, `{50}`, `{350}`, `{250,150,250,150,250}`)
- `src/c/ui.c` — Responsive native PebbleOS UI (`StatusBarLayer`, right-edge Action Bar, white-badge dialogs, bouncy checkmark animation)
- `src/c/comms.c` — `AppMessage` inbox/outbox handlers and `connection_service` disconnect monitoring
- `src/pkjs/index.js` — Phone-side PKJS runner, toggle engine, error classification, and settings sync
- `config.html` — Offline-ready mobile settings page
- `resources/images/menu_icon.png` — 25×25 watch launcher icon
- `store/` — Algorithmic vector-rendered store icons (`80×80`, `144×144`) and multi-platform Appstore screenshots
- `test/pkjs.test.mjs` — Node.js unit & integration test suite

## Building & Testing

### 1. Install Pebble SDK (Linux / macOS / WSL Ubuntu)

```bash
sudo apt update
sudo apt install -y nodejs npm libsdl2-2.0-0 libglib2.0-0t64 libpixman-1-0 zlib1g libfdt1
curl -LsSf https://astral.sh/uv/install.sh | sh
source "$HOME/.local/bin/env"
uv tool install pebble-tool --python 3.13
pebble sdk install latest
```

### 2. Build & Run in Emulator

```bash
pebble build
pebble install --emulator emery
pebble logs --emulator emery
```

### 3. Install to Watch

Enable **Dev Connection** in the Pebble mobile app, then run:

```bash
pebble install --phone <YOUR_PHONE_IP> --logs
# or via CloudPebble relay:
pebble login --no-open-browser
pebble install --cloudpebble --logs
```

### 4. Run JS Unit Tests

```bash
node test/pkjs.test.mjs
```

## License

Released under the [MIT License](LICENSE).
