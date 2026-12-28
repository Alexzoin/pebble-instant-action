# Design Document & Implementation Plan: Pebble Headless Home Trigger

## 1. Objective & Scope

Build a zero-interaction PebbleOS watchapp targeting the **Pebble Time 2 (`emery`)** (200×228, 64-color display) paired with an Android phone running the Core Devices Pebble mobile app (v2.0.0+).

The app is intended to be bound to a PebbleOS Quick Launch button combo (e.g., `Up + Down`). Upon launch, it immediately executes a single pre-configured Google Home action via the official `googlehome` Pebble plugin, communicates progress via distinct haptic patterns and a high-contrast status UI, and automatically exits to the watchface on success while lingering with diagnostic details on failure.

### Non-Goals

* No interactive device menus, scrolling lists, or confirmation prompts on the watch.
* No direct OAuth or HTTP calls to Google Home APIs from this app; all authentication, PIN challenge handling, and API communication are delegated to the installed `googlehome` plugin.
* No PIN storage in this app's settings page (handled by the `googlehome` plugin).

---

## 2. System Architecture

```text
[Pebble Time 2 (C / emery)]
   │  1. Launch (Quick Launch combo) -> Micro-buzz 1
   │  2. Wait for JS_READY (or timeout 5s)
   │  3. Send AppMessage (CMD_EXECUTE)
   ▼
[PebbleKit JS (Phone / Android)]
   │  4. Receive CMD_EXECUTE -> Send AppMessage (STATUS_DISPATCHING)
   │  5. Load saved target (pluginId, instanceId, action, args) from localStorage
   │  6. (If action == "toggle" and plugin only supports set_on):
   │       Pebble.readSource(...) -> invert current state
   │  7. Pebble.invokeAction({ plugin, action, args }) -> Await Promise
   ▼
[Official `googlehome` Plugin] ──HTTPS──▶ [Google Home]
   │  8. Resolve / Reject Promise
   ▼
[PebbleKit JS]
   │  9. Send AppMessage (STATUS_SUCCESS or STATUS_ERROR + detail string)
   ▼
[Pebble Time 2 (C / emery)]
     10a. SUCCESS: Draw checkmark + target name, play Success buzz, auto-exit after 1200ms
     10b. ERROR:   Draw error state + stage + message, play Error buzz, stay open until Back pressed
```

---

## 3. State Machine, UI, and Haptic Specification

Every state transition must update the watch screen immediately and trigger its assigned haptic pattern via `vibes_enqueue_custom_pattern()`. Keep the UI scannable at a glance on the 200×228 `emery` display: top header with configured target name (e.g., `Living Room Light`), large central status icon/graphic, and bottom 2–3 line diagnostic detail text.

| State | Trigger | On-Screen Display | Haptic Pattern (ms: ON, OFF, ...) | Exit Behavior |
| :--- | :--- | :--- | :--- | :--- |
| `STATE_LAUNCH` | `init()` called | Target name (cached in Persist) + `"Connecting to phone..."` | Single micro-pulse: `{ 35 }` | Transitions on `JS_READY` or 5s timeout |
| `STATE_BT_SENT` | C `outbox_sent_callback` for `CMD_EXECUTE` | `"Sent to phone..."` | None (merged with `DISPATCHING` to avoid muddled buzzes) | Transitions on `STATUS_DISPATCHING` or 5s timeout |
| `STATE_DISPATCHING` | PKJS confirms `invokeAction` started | `"Calling Google Home..."` (or `"Reading state..."` if read-modify-write) | Single crisp pulse: `{ 50 }` | Transitions on `SUCCESS`/`ERROR` or 12s timeout |
| `STATE_SUCCESS` | PKJS returns `STATUS_SUCCESS` | Green background/accent, large checkmark graphic, `"Done"` + resulting state (e.g., `"Turned OFF"`) | One long pulse: `{ 350 }` | `app_timer_register(1200, exit_cb, NULL)` → `window_stack_pop_all(true)` |
| `STATE_ERROR` | Any failure or timeout | Red background/accent, `"FAILED"` + failure stage (`BT`, `PLUGIN`, `CONFIG`, `API`, `TIMEOUT`) + error detail | Three long pulses: `{ 250, 150, 250, 150, 250 }` | Lingers indefinitely until user presses Back (or clicks Select to retry—optional, default off to keep strictly non-interactive) |

### Watch-Side Failure Modes to Handle Explicitly

* **Bluetooth disconnected at launch:** Check `connection_service_peek_pebble_app_connection()` in `init()`. If `false`, immediately enter `STATE_ERROR` with `"BT: Phone disconnected"` instead of waiting for a 5s timeout.
* **Outbox failed (`outbox_failed_callback`):** Immediately enter `STATE_ERROR` with `"BT: Send failed (code X)"`.
* **PKJS never sends `JS_READY`:** 5-second watchdog timer transitions to `STATE_ERROR` with `"Phone: JS timeout"`.
* **Plugin hangs / no network:** 12-second watchdog timer after `STATE_DISPATCHING` transitions to `STATE_ERROR` with `"API: Request timed out"`.
* **Unconfigured app:** If PKJS has no saved device/action in `localStorage`, immediately return `STATUS_ERROR` with `"Config: Open phone settings"`.

---

## 4. AppMessage Protocol & Manifest (`package.json`)

Use `manifestVersion: 2` (default in current Pebble SDK) so plugin permissions are properly declared.

### `messageKeys`

```json
"messageKeys": [
  "KEY_CMD",
  "KEY_STATUS",
  "KEY_ERROR_STAGE",
  "KEY_MESSAGE",
  "KEY_TARGET_NAME"
]
```

* `KEY_CMD` (int, Watch → Phone): `1` = `CMD_EXECUTE`
* `KEY_STATUS` (int, Phone → Watch): `1` = `JS_READY`, `2` = `STATUS_DISPATCHING`, `3` = `STATUS_SUCCESS`, `4` = `STATUS_ERROR`
* `KEY_ERROR_STAGE` (cstring, Phone → Watch): Short tag (`CONFIG`, `PLUGIN`, `API`, `PERM`)
* `KEY_MESSAGE` (cstring, Phone → Watch): Human-readable status or error detail (truncate to ≤96 bytes to stay safely inside AppMessage buffer limits)
* `KEY_TARGET_NAME` (cstring, Phone → Watch): Cached in watch `persist_write_string()` whenever config updates or a run executes, so `STATE_LAUNCH` immediately displays the device name before Bluetooth responds.

### Permissions (`usesPermissions`)

* Must declare only the plugin/smart-home permissions required to enumerate, read, and invoke actions on the `googlehome` plugin, each with a concise `reason` and `"required": true`.
* **Do NOT declare `Internet` permission**—the watchapp itself makes no direct network calls; delegating to the plugin keeps the app's permission footprint minimal.

---

## 5. Phone Settings Page Design

* Triggered via `Pebble.addEventListener('showConfiguration', ...)` and saved via `webviewclosed` (or `Pebble.sendConfigMessage` if using the v2 native config bridge).
* **Dynamic Device Discovery:** On settings open, PKJS calls `Pebble.enumeratePlugins()` to verify the `googlehome` plugin is installed and queries its exposed device source(s) via `Pebble.readSource(...)`.
* **Config UI Fields:**
  1. **Plugin Status Banner:** Shows whether the official `googlehome` plugin is detected and accessible; if missing, instructs user to install/enable it in the Pebble app's Plugins tab.
  2. **Target Device Dropdown:** Populated with `{ instanceId, name, type }` from the plugin's source.
  3. **Action Dropdown:** Populated dynamically from the actions applicable to the selected device (e.g., `Toggle (Read + Invert)`, `Turn On`, `Turn Off`, `Run Routine`, etc.).
  4. **PIN Note (Read-Only):** Static helper text: *"PIN challenges (e.g., locks/garage) are handled automatically using the PIN configured inside the official Google Home plugin settings."*
* On Save: Persist `{ pluginId, instanceId, targetName, action, args }` in `localStorage` and push `KEY_TARGET_NAME` to the watch if connected.

---

## 6. Implementation Plan for Antigravity

### Phase 0: Plugin Schema Discovery (Mandatory Before Coding)

1. Fetch or inspect `https://github.com/coredevices/pebble-apps` (specifically the `googlehome` plugin directory) and the Pebble v2 plugin docs at `https://developer.repebble.com/guides/plugins/preview/`.
2. Record the exact values for:
   * Plugin identifier string for `googlehome`
   * Source `category` and `item` names for listing devices and reading on/off state
   * Exact action names and JSON Schema `args` (confirm whether a native `toggle` action exists or if `set_on` + `readSource` is required)
   * Required `usesPermissions` entries in `package.json` for consuming smart-home plugins
   * Exact `Pebble.invokeAction()` return/error payload shape.

### Phase 1: Project Scaffold & Build Verification

1. Verify local toolchain (`pebble sdk list` / `pebble sdk install latest`).
2. Scaffold project with `pebble new-project` targeting `emery` in `package.json` (`"targetPlatforms": ["emery"]`).
3. Configure `messageKeys` and `usesPermissions` from Phase 0 findings.
4. Run `pebble build` and confirm a clean `.pbw` build for `emery`.

### Phase 2: Watchapp C Implementation (`src/c/`)

1. Implement `main.c` with a clean `AppState` enum, `AppTimer` watchdog management (canceling stale timers on every state transition), and `persist_read_string` / `persist_write_string` for cached target name.
2. Implement `haptics.c` containing the exact `VibePattern` arrays (`VIBE_LAUNCH`, `VIBE_DISPATCH`, `VIBE_SUCCESS`, `VIBE_ERROR`).
3. Implement `ui.c` for `emery` (200×228):
   * Custom `Layer` draw proc for vector status icons (spinner/dots for in-progress, bold checkmark for success, bold X for error) using `graphics_draw_*` primitives—no external bitmap bloat.
   * Color-coded background/header (`GColorBlack` neutral, `GColorIslamicGreen` success, `GColorDarkCandyAppleRed` error).
   * Word-wrapped `TextLayer` for diagnostic error strings.
4. Implement `comms.c` for `AppMessage` inbox/outbox handlers (`app_message_open(256, 128)`), Bluetooth connection pre-check, and `window_stack_pop_all(true)` auto-exit timer on `STATE_SUCCESS`.

### Phase 3: PebbleKit JS Implementation (`src/pkjs/index.js`)

1. On `ready`: send `KEY_STATUS = JS_READY` to watch immediately.
2. On `appmessage` (`CMD_EXECUTE`):
   * Validate saved config in `localStorage`; if missing, send `STATUS_ERROR` (`CONFIG`).
   * Send `STATUS_DISPATCHING` immediately so the watch plays the dispatch haptic.
   * Execute the action against `googlehome` via `Pebble.invokeAction(...)` (preceded by `Pebble.readSource(...)` if using read-invert-write toggle).
   * Catch `PERMISSION_DENIED`, plugin-not-installed, and API rejection errors; format concise diagnostic messages (`≤96` chars) and send `STATUS_ERROR` or `STATUS_SUCCESS`.
3. Note: Account for hardened JS / strict mode rules in the new Pebble runtime (no monkey-patching built-in prototypes).

### Phase 4: Configuration Page (`src/pkjs/config.html` or hosted data-URI)

1. Build a lightweight, mobile-friendly HTML/JS settings page (no heavy external CDN dependencies so it opens fast offline/on cellular).
2. Pass discovered devices/actions from PKJS into the config view, allow selecting one device + action, and return the JSON payload on save.

### Phase 5: Testing & Verification

1. **Emulator smoke test:** `pebble build && pebble install --emulator emery` and `pebble logs --emulator emery`. Verify all state transitions, timeouts (simulate missing PKJS response), and auto-exit behavior.
2. **Hardware test (Pixel 10 + Pebble Time 2):**
   * Enable Dev Connection in the Pebble mobile app (`Devices → ⋯ → Dev Connection`) and run `pebble login` + `pebble install`.
   * Bind `Up + Down` Quick Launch to the app in the Pebble mobile app.
   * Test 4 scenarios:
     1. Screen-off Pixel 10 in pocket → toggle test light → verify haptics-only cadence and auto-exit.
     2. Airplane mode / BT off → verify immediate `BT` error haptic without hanging.
     3. Invalid/deleted device ID → verify `API` error lingers on screen with readable message.
     4. Rapid repeat trigger (toggle on, wait 3s, toggle off) → verify clean `deinit()` and no leaked timers or stuck AppMessage state.