#pragma once

#include <pebble.h>

// Application state machine
typedef enum {
  STATE_LAUNCH = 0,
  STATE_BT_SENT,
  STATE_DISPATCHING,
  STATE_SUCCESS,
  STATE_ERROR,
  STATE_CONFIG,
  STATE_MENU_INFO
} AppState;

// AppMessage protocol values (must match src/pkjs/index.js)
#define CMD_EXECUTE        1

#define STATUS_JS_READY    1
#define STATUS_DISPATCHING 2
#define STATUS_SUCCESS     3
#define STATUS_ERROR       4
#define STATUS_CONFIG_SYNC 5

// Persistent storage keys
#define PERSIST_KEY_TARGET_NAME     1
#define PERSIST_KEY_ACTION_LABEL    2
#define PERSIST_KEY_MENU_AUTO_RUN   3
#define PERSIST_KEY_COLOR_BACKLIGHT 4

// String buffer capacities (including NUL terminator)
#define TARGET_NAME_MAX  48
#define ACTION_LABEL_MAX 36
#define STAGE_MAX        16
#define MESSAGE_MAX      96

// Watchdog & auto-exit durations (ms)
#define TIMEOUT_JS_READY_MS    5000
#define TIMEOUT_BT_SENT_MS     5000
#define TIMEOUT_DISPATCHING_MS 12000
#define AUTO_EXIT_SUCCESS_MS   1200

// Core state machine API (main.c)
void app_set_state(AppState state, const char *stage, const char *message);
void app_update_message(const char *message);
void app_trigger_manual_execute(void);
void app_return_to_info_state(void);
AppState app_get_state(void);
bool app_is_terminal(void);
bool app_is_info_state(void);
bool app_is_manual_test(void);
void app_update_target_name(const char *name, bool allow_clear);
void app_update_action_label(const char *label, bool allow_clear);
void app_update_menu_auto_run(bool enabled);
void app_update_color_backlight(bool enabled);
bool app_has_configured_target(void);
const char *app_get_target_name(void);
const char *app_get_action_label(void);
bool app_get_menu_auto_run(void);
bool app_get_color_backlight(void);
const char *app_get_stage(void);
const char *app_get_message(void);

// Haptics API (haptics.c)
void haptics_play(AppState state);
void haptics_cancel(void);

// UI API (ui.c)
void ui_init(void);
void ui_deinit(void);
void ui_refresh(void);

// Communications API (comms.c)
void comms_init(void);
void comms_deinit(void);
bool comms_is_connected(void);
bool comms_is_js_ready(void);
void comms_reset_execute_state(void);
void comms_send_execute(void);
