#include "app.h"

static bool s_execute_sent = false;
static bool s_js_ready = false;

static void copy_utf8_safe(char *dst, size_t size, const char *src) {
  if (!dst || size == 0) {
    return;
  }
  if (!src) {
    dst[0] = '\0';
    return;
  }
  strncpy(dst, src, size - 1);
  dst[size - 1] = '\0';

  // Ensure we did not slice a multi-byte UTF-8 sequence at the boundary
  size_t len = strlen(dst);
  if (len == size - 1 && (dst[len - 1] & 0x80)) {
    size_t start = len - 1;
    while (start > 0 && (dst[start] & 0xC0) == 0x80) {
      start--;
    }
    uint8_t lead = (uint8_t)dst[start];
    size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    if (len - start < need) {
      dst[start] = '\0';
    }
  }
}

static void inbox_received_callback(DictionaryIterator *iter, void *context) {
  (void)context;

  Tuple *status_tuple = dict_find(iter, MESSAGE_KEY_KEY_STATUS);
  const int32_t status = status_tuple ? status_tuple->value->int32 : 0;
  const bool is_sync = (status == STATUS_CONFIG_SYNC || status == STATUS_JS_READY);

  // Sync cached target name
  Tuple *target_tuple = dict_find(iter, MESSAGE_KEY_KEY_TARGET_NAME);
  if (target_tuple && target_tuple->type == TUPLE_CSTRING) {
    const char *raw_target = target_tuple->value->cstring;
    char name_buf[TARGET_NAME_MAX];
    copy_utf8_safe(name_buf, sizeof(name_buf), raw_target);
    app_update_target_name(name_buf, is_sync);
  }

  // Sync cached action label
  Tuple *action_tuple = dict_find(iter, MESSAGE_KEY_KEY_ACTION_LABEL);
  if (action_tuple && action_tuple->type == TUPLE_CSTRING) {
    const char *raw_action = action_tuple->value->cstring;
    char action_buf[ACTION_LABEL_MAX];
    copy_utf8_safe(action_buf, sizeof(action_buf), raw_action);
    app_update_action_label(action_buf, is_sync);
  }

  // Sync app-menu auto-run preference
  Tuple *auto_run_tuple = dict_find(iter, MESSAGE_KEY_KEY_MENU_AUTO_RUN);
  if (auto_run_tuple) {
    app_update_menu_auto_run(auto_run_tuple->value->int32 != 0);
  }

  // Sync colored RGB backlight feedback preference
  Tuple *backlight_tuple = dict_find(iter, MESSAGE_KEY_KEY_COLOR_BACKLIGHT);
  if (backlight_tuple) {
    app_update_color_backlight(backlight_tuple->value->int32 != 0);
  }

  if (!status_tuple) {
    return;
  }

  char stage_buf[STAGE_MAX] = "";
  Tuple *stage_tuple = dict_find(iter, MESSAGE_KEY_KEY_ERROR_STAGE);
  if (stage_tuple && stage_tuple->type == TUPLE_CSTRING) {
    copy_utf8_safe(stage_buf, sizeof(stage_buf), stage_tuple->value->cstring);
  }

  char msg_buf[MESSAGE_MAX] = "";
  Tuple *msg_tuple = dict_find(iter, MESSAGE_KEY_KEY_MESSAGE);
  if (msg_tuple && msg_tuple->type == TUPLE_CSTRING) {
    copy_utf8_safe(msg_buf, sizeof(msg_buf), msg_tuple->value->cstring);
  }

  switch (status) {
    case STATUS_CONFIG_SYNC:
      // Settings already updated above; do not disrupt current state
      ui_refresh();
      break;

    case STATUS_JS_READY:
      s_js_ready = true;
      if (app_get_state() == STATE_LAUNCH && !s_execute_sent) {
        comms_send_execute();
      }
      break;

    case STATUS_DISPATCHING:
      if (!app_is_terminal() && !app_is_info_state()) {
        const char *detail = msg_buf[0] != '\0' ? msg_buf : "Calling Google Home...";
        if (app_get_state() == STATE_DISPATCHING) {
          // Update detail text (e.g. "Reading state..." -> "Calling Google Home...") without re-buzzing
          app_update_message(detail);
        } else {
          app_set_state(STATE_DISPATCHING, "", detail);
        }
      }
      break;

    case STATUS_SUCCESS:
      if (!app_is_terminal() && !app_is_info_state()) {
        app_set_state(STATE_SUCCESS, "", msg_buf[0] != '\0' ? msg_buf : "Action completed");
      }
      break;

    case STATUS_ERROR:
      if (!app_is_terminal() && !app_is_info_state()) {
        const char *stage = stage_buf[0] != '\0' ? stage_buf : "API";
        const char *detail = msg_buf[0] != '\0' ? msg_buf : "Action failed";
        app_set_state(STATE_ERROR, stage, detail);
      }
      break;

    default:
      break;
  }
}

static void inbox_dropped_callback(AppMessageResult reason, void *context) {
  (void)context;
  APP_LOG(APP_LOG_LEVEL_ERROR, "Inbox dropped: %d", (int)reason);
  if (!app_is_terminal() && !app_is_info_state()) {
    char err_buf[MESSAGE_MAX];
    snprintf(err_buf, sizeof(err_buf), "BT: Recv dropped (code %d)", (int)reason);
    app_set_state(STATE_ERROR, "BT", err_buf);
  }
}

static void outbox_sent_callback(DictionaryIterator *iter, void *context) {
  (void)iter;
  (void)context;
  // Only advance to BT_SENT if we haven't already received STATUS_DISPATCHING or terminal state
  if (app_get_state() == STATE_LAUNCH) {
    app_set_state(STATE_BT_SENT, "", "Sent to phone...");
  }
}

static void outbox_failed_callback(DictionaryIterator *iter, AppMessageResult reason, void *context) {
  (void)iter;
  (void)context;
  APP_LOG(APP_LOG_LEVEL_ERROR, "Outbox failed: %d", (int)reason);
  if (!app_is_terminal() && !app_is_info_state()) {
    char err_buf[MESSAGE_MAX];
    snprintf(err_buf, sizeof(err_buf), "BT: Send failed (code %d)", (int)reason);
    app_set_state(STATE_ERROR, "BT", err_buf);
  }
}

static void connection_handler(bool connected) {
  if (!connected && !app_is_terminal() && !app_is_info_state()) {
    app_set_state(STATE_ERROR, "BT", "BT: Phone disconnected");
  }
}

bool comms_is_connected(void) {
  return connection_service_peek_pebble_app_connection();
}

bool comms_is_js_ready(void) {
  return s_js_ready;
}

void comms_reset_execute_state(void) {
  s_execute_sent = false;
}

void comms_send_execute(void) {
  if (app_is_terminal()) {
    return;
  }

  DictionaryIterator *iter = NULL;
  AppMessageResult begin_res = app_message_outbox_begin(&iter);
  if (begin_res != APP_MSG_OK || !iter) {
    char err_buf[MESSAGE_MAX];
    snprintf(err_buf, sizeof(err_buf), "BT: Outbox error (code %d)", (int)begin_res);
    app_set_state(STATE_ERROR, "BT", err_buf);
    return;
  }

  dict_write_int32(iter, MESSAGE_KEY_KEY_CMD, CMD_EXECUTE);
  s_execute_sent = true;

  AppMessageResult send_res = app_message_outbox_send();
  if (send_res != APP_MSG_OK) {
    s_execute_sent = false;
    char err_buf[MESSAGE_MAX];
    snprintf(err_buf, sizeof(err_buf), "BT: Send failed (code %d)", (int)send_res);
    app_set_state(STATE_ERROR, "BT", err_buf);
  }
}

void comms_init(void) {
  s_execute_sent = false;
  s_js_ready = false;
  connection_service_subscribe((ConnectionHandlers) {
    .pebble_app_connection_handler = connection_handler
  });
  app_message_register_inbox_received(inbox_received_callback);
  app_message_register_inbox_dropped(inbox_dropped_callback);
  app_message_register_outbox_sent(outbox_sent_callback);
  app_message_register_outbox_failed(outbox_failed_callback);

  app_message_open(512, 128);
}

void comms_deinit(void) {
  connection_service_unsubscribe();
  app_message_deregister_callbacks();
}
