#include "app.h"

static AppState s_state = STATE_LAUNCH;
static bool s_state_initialized = false;
static bool s_is_manual_test = false;
static AppState s_return_state = STATE_MENU_INFO;
static char s_target_name[TARGET_NAME_MAX] = "";
static char s_action_label[ACTION_LABEL_MAX] = "";
static bool s_menu_auto_run = false;
static bool s_color_backlight = true;
static char s_stage[STAGE_MAX] = "";
static char s_message[MESSAGE_MAX] = "Connecting to phone...";
static AppTimer *s_timer = NULL;

static void cancel_state_timer(void) {
  if (s_timer) {
    app_timer_cancel(s_timer);
    s_timer = NULL;
  }
}

static void auto_exit_cb(void *context) {
  (void)context;
  s_timer = NULL;
  if (s_is_manual_test) {
    app_return_to_info_state();
    return;
  }
  window_stack_pop_all(true);
}

static void watchdog_cb(void *context) {
  (void)context;
  s_timer = NULL;

  if (app_is_terminal() || app_is_info_state()) {
    return;
  }

  switch (s_state) {
    case STATE_LAUNCH:
      app_set_state(STATE_ERROR, "TIMEOUT", "Phone: JS timeout");
      break;
    case STATE_BT_SENT:
      app_set_state(STATE_ERROR, "TIMEOUT", "Phone: No dispatch reply");
      break;
    case STATE_DISPATCHING:
      app_set_state(STATE_ERROR, "TIMEOUT", "API: Request timed out");
      break;
    default:
      break;
  }
}

bool app_is_terminal(void) {
  return s_state_initialized && (s_state == STATE_SUCCESS || s_state == STATE_ERROR);
}

bool app_is_info_state(void) {
  return s_state_initialized && (s_state == STATE_CONFIG || s_state == STATE_MENU_INFO);
}

bool app_is_manual_test(void) {
  return s_is_manual_test;
}

AppState app_get_state(void) {
  return s_state;
}

bool app_has_configured_target(void) {
  return s_target_name[0] != '\0';
}

const char *app_get_target_name(void) {
  return s_target_name[0] != '\0' ? s_target_name : "Instant Action";
}

const char *app_get_action_label(void) {
  return s_action_label;
}

bool app_get_menu_auto_run(void) {
  return s_menu_auto_run;
}

bool app_get_color_backlight(void) {
  return s_color_backlight;
}

static void update_backlight_for_state(AppState state) {
#ifdef PBL_RGB_BACKLIGHT
  if (!s_color_backlight) {
    light_set_system_color();
    return;
  }

  switch (state) {
    case STATE_SUCCESS:
      light_set_color_rgb888(0x0000FF00);
      light_enable_interaction();
      break;
    case STATE_ERROR:
      light_set_color_rgb888(0x00FF0000);
      light_enable_interaction();
      break;
    default:
      light_set_system_color();
      break;
  }
#else
  (void)state;
#endif
}

const char *app_get_stage(void) {
  return s_stage;
}

const char *app_get_message(void) {
  return s_message;
}

void app_update_target_name(const char *name, bool allow_clear) {
  if (!name) {
    return;
  }
  if (name[0] == '\0' && !allow_clear) {
    return;
  }
  if (strncmp(s_target_name, name, sizeof(s_target_name)) == 0) {
    return;
  }
  snprintf(s_target_name, sizeof(s_target_name), "%s", name);
  if (s_target_name[0] == '\0') {
    persist_delete(PERSIST_KEY_TARGET_NAME);
  } else {
    persist_write_string(PERSIST_KEY_TARGET_NAME, s_target_name);
  }
  ui_refresh();
}

void app_update_action_label(const char *label, bool allow_clear) {
  if (!label) {
    return;
  }
  if (label[0] == '\0' && !allow_clear) {
    return;
  }
  if (strncmp(s_action_label, label, sizeof(s_action_label)) == 0) {
    return;
  }
  snprintf(s_action_label, sizeof(s_action_label), "%s", label);
  if (s_action_label[0] == '\0') {
    persist_delete(PERSIST_KEY_ACTION_LABEL);
  } else {
    persist_write_string(PERSIST_KEY_ACTION_LABEL, s_action_label);
  }
  ui_refresh();
}

void app_update_menu_auto_run(bool enabled) {
  if (s_menu_auto_run == enabled && persist_exists(PERSIST_KEY_MENU_AUTO_RUN)) {
    return;
  }
  s_menu_auto_run = enabled;
  persist_write_bool(PERSIST_KEY_MENU_AUTO_RUN, s_menu_auto_run);
}

void app_update_color_backlight(bool enabled) {
  if (s_color_backlight == enabled && persist_exists(PERSIST_KEY_COLOR_BACKLIGHT)) {
    return;
  }
  s_color_backlight = enabled;
  persist_write_bool(PERSIST_KEY_COLOR_BACKLIGHT, s_color_backlight);
#ifdef PBL_RGB_BACKLIGHT
  if (!s_color_backlight) {
    light_set_system_color();
  }
#endif
}

void app_update_message(const char *message) {
  if (!message) {
    return;
  }
  snprintf(s_message, sizeof(s_message), "%s", message);
  ui_refresh();
}

void app_set_state(AppState state, const char *stage, const char *message) {
  // Never leave a terminal state (prevents late watchdogs/messages from overwriting results)
  if (app_is_terminal()) {
    return;
  }

  const bool changed = !s_state_initialized || (s_state != state);
  s_state = state;
  s_state_initialized = true;

  snprintf(s_stage, sizeof(s_stage), "%s", stage ? stage : "");
  snprintf(s_message, sizeof(s_message), "%s", message ? message : "");

  // Always cancel any prior watchdog/exit timer on state transition
  cancel_state_timer();

  // Immediately update screen, haptics, and RGB backlight
  ui_refresh();
  if (changed) {
    haptics_play(state);
    update_backlight_for_state(state);
  }

  // Schedule next watchdog or auto-exit timer
  switch (state) {
    case STATE_LAUNCH:
      s_timer = app_timer_register(TIMEOUT_JS_READY_MS, watchdog_cb, NULL);
      break;
    case STATE_BT_SENT:
      s_timer = app_timer_register(TIMEOUT_BT_SENT_MS, watchdog_cb, NULL);
      break;
    case STATE_DISPATCHING:
      s_timer = app_timer_register(TIMEOUT_DISPATCHING_MS, watchdog_cb, NULL);
      break;
    case STATE_SUCCESS:
      s_timer = app_timer_register(AUTO_EXIT_SUCCESS_MS, auto_exit_cb, NULL);
      break;
    case STATE_ERROR:
    case STATE_CONFIG:
    case STATE_MENU_INFO:
      // Lingers indefinitely until user presses Back (or Select in info/settings states)
      break;
    default:
      break;
  }
}

void app_trigger_manual_execute(void) {
  if (!app_is_info_state()) {
    return;
  }
  s_return_state = s_state;
  s_is_manual_test = true;
  comms_reset_execute_state();

  if (!comms_is_connected()) {
    app_set_state(STATE_ERROR, "BT", "BT: Phone disconnected");
    return;
  }
  app_set_state(STATE_LAUNCH, "", "Connecting to phone...");
  if (comms_is_js_ready()) {
    comms_send_execute();
  }
}

void app_return_to_info_state(void) {
  if (!s_is_manual_test) {
    return;
  }
  const AppState target = s_return_state;
  s_is_manual_test = false;
  cancel_state_timer();
  haptics_cancel();
  comms_reset_execute_state();
  // Allow leaving terminal state cleanly back to the originating info/settings screen
  s_state_initialized = false;
  app_set_state(target, "", "");
}

static void load_cached_settings(void) {
  if (persist_exists(PERSIST_KEY_TARGET_NAME)) {
    char buf[TARGET_NAME_MAX];
    int bytes = persist_read_string(PERSIST_KEY_TARGET_NAME, buf, sizeof(buf));
    if (bytes > 0 && buf[0] != '\0') {
      buf[sizeof(buf) - 1] = '\0';
      snprintf(s_target_name, sizeof(s_target_name), "%s", buf);
    }
  }
  if (persist_exists(PERSIST_KEY_ACTION_LABEL)) {
    char buf[ACTION_LABEL_MAX];
    int bytes = persist_read_string(PERSIST_KEY_ACTION_LABEL, buf, sizeof(buf));
    if (bytes > 0 && buf[0] != '\0') {
      buf[sizeof(buf) - 1] = '\0';
      snprintf(s_action_label, sizeof(s_action_label), "%s", buf);
    }
  }
  if (persist_exists(PERSIST_KEY_MENU_AUTO_RUN)) {
    s_menu_auto_run = persist_read_bool(PERSIST_KEY_MENU_AUTO_RUN);
  }
  if (persist_exists(PERSIST_KEY_COLOR_BACKLIGHT)) {
    s_color_backlight = persist_read_bool(PERSIST_KEY_COLOR_BACKLIGHT);
  }
}

static void init(void) {
  load_cached_settings();
  ui_init();
  comms_init();

  const AppLaunchReason reason = launch_reason();
  APP_LOG(APP_LOG_LEVEL_INFO, "Launch reason: %d (menu_auto_run=%d)", (int)reason, (int)s_menu_auto_run);

  // Never auto-execute when launched by the phone (opening Settings / pebble install) or system
  if (reason == APP_LAUNCH_PHONE || reason == APP_LAUNCH_SYSTEM) {
    app_set_state(STATE_CONFIG, "", "");
    return;
  }

  // When launched from the watch App List, show the Quick Launch info & test screen
  // unless the user disabled it in phone settings
  if (reason == APP_LAUNCH_USER && !s_menu_auto_run) {
    app_set_state(STATE_MENU_INFO, "", "");
    return;
  }

  // Fail fast if Bluetooth / Pebble mobile app is disconnected at launch
  if (!comms_is_connected()) {
    app_set_state(STATE_ERROR, "BT", "BT: Phone disconnected");
    return;
  }

  app_set_state(STATE_LAUNCH, "", "Connecting to phone...");
}

static void deinit(void) {
  cancel_state_timer();
  haptics_cancel();
#ifdef PBL_RGB_BACKLIGHT
  light_set_system_color();
#endif
  comms_deinit();
  ui_deinit();
}

int main(void) {
  init();
  app_event_loop();
  deinit();
  return 0;
}
