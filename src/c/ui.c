#include "app.h"

#define SPINNER_TICK_MS      300
#define SUCCESS_ANIM_TICK_MS 33
#define SUCCESS_ANIM_FRAMES  14

static Window *s_window = NULL;
static Layer *s_canvas_layer = NULL;
static StatusBarLayer *s_status_bar = NULL;
static GPath *s_play_path = NULL;

// Execution-mode layers (LAUNCH, BT_SENT, DISPATCHING, SUCCESS, ERROR)
static TextLayer *s_target_layer = NULL;
static TextLayer *s_headline_layer = NULL;
static TextLayer *s_detail_layer = NULL;

// Info / Settings-mode layers (STATE_MENU_INFO, STATE_CONFIG)
static TextLayer *s_info_header_layer = NULL;
static TextLayer *s_info_eyebrow_layer = NULL;
static TextLayer *s_info_target_layer = NULL;
static TextLayer *s_info_action_layer = NULL;
static TextLayer *s_info_body_layer = NULL;

static AppTimer *s_spinner_timer = NULL;
static uint8_t s_spinner_step = 0;
static AppTimer *s_success_anim_timer = NULL;
static uint8_t s_success_anim_frame = SUCCESS_ANIM_FRAMES;
static bool s_success_anim_started = false;
static char s_headline_buf[32];

// Springy overshoot scale (percentage of base_radius, settles at 100%)
static const uint8_t s_success_pop_pct[SUCCESS_ANIM_FRAMES + 1] = {
  40, 67, 96, 113, 117, 110, 97, 100, 100, 100, 100, 100, 100, 100, 100
};

// 6 celebration burst ray unit vectors (scaled by 100): sides + 45-degree diagonals
static const int16_t s_burst_dirs[6][2] = {
  {  100,    0 },
  {   71,  -71 },
  {  -71,  -71 },
  { -100,    0 },
  {  -71,   71 },
  {   71,   71 }
};

// Crisp vector Play triangle centered around (0, 0) for the native ActionBar Select button
static const GPathInfo PLAY_ICON_PATH_INFO = {
  .num_points = 3,
  .points = (GPoint[]) {
    { -5, -8 },
    {  7,  0 },
    { -5,  8 }
  }
};

typedef struct {
  bool is_large;
  bool is_round;
  int16_t status_h;
  int16_t content_w;
  int16_t header_h;
  int16_t cx;
  int16_t cy;
  int16_t base_radius;
  int16_t headline_y;
  int16_t detail_y;
  int16_t divider_y;
  int16_t body_y;
} UiMetrics;

static UiMetrics compute_metrics(GRect bounds) {
  UiMetrics m;
  m.is_large = (bounds.size.h >= 200);
  m.is_round = PBL_IF_ROUND_ELSE(true, false);
  m.status_h = STATUS_BAR_LAYER_HEIGHT;
  m.content_w = bounds.size.w - ACTION_BAR_WIDTH;
  m.header_h = m.status_h + (m.is_large ? 36 : 26);

  m.cx = bounds.size.w / 2;
  if (m.is_large) {
    m.base_radius = m.is_round ? 34 : 30;
    m.cy = m.is_round ? (bounds.size.h / 2 - 4) : (m.status_h + 82);
    m.headline_y = m.cy + m.base_radius + 12;
    m.detail_y = m.headline_y + 30;
    m.divider_y = m.header_h + (m.is_round ? 74 : 76);
    m.body_y = m.divider_y + 6;
  } else {
    m.base_radius = 22;
    m.cy = m.is_round ? (bounds.size.h / 2 - 4) : (m.status_h + 62);
    m.headline_y = m.cy + m.base_radius + 6;
    m.detail_y = m.headline_y + 22;
    m.divider_y = m.header_h + 56;
    m.body_y = m.divider_y + 5;
  }
  return m;
}

static void cancel_spinner_timer(void) {
  if (s_spinner_timer) {
    app_timer_cancel(s_spinner_timer);
    s_spinner_timer = NULL;
  }
}

static void cancel_success_anim_timer(void) {
  if (s_success_anim_timer) {
    app_timer_cancel(s_success_anim_timer);
    s_success_anim_timer = NULL;
  }
}

static bool should_animate_spinner(void) {
  const AppState state = app_get_state();
  return state == STATE_LAUNCH || state == STATE_BT_SENT || state == STATE_DISPATCHING;
}

static void spinner_timer_cb(void *context) {
  (void)context;
  s_spinner_timer = NULL;
  if (!should_animate_spinner() || !s_canvas_layer) {
    return;
  }
  s_spinner_step = (uint8_t)((s_spinner_step + 1) % 3);
  layer_mark_dirty(s_canvas_layer);
  s_spinner_timer = app_timer_register(SPINNER_TICK_MS, spinner_timer_cb, NULL);
}

static void ensure_spinner_running(void) {
  if (!should_animate_spinner()) {
    cancel_spinner_timer();
    return;
  }
  if (!s_spinner_timer && s_canvas_layer) {
    s_spinner_timer = app_timer_register(SPINNER_TICK_MS, spinner_timer_cb, NULL);
  }
}

static void success_anim_cb(void *context) {
  (void)context;
  s_success_anim_timer = NULL;
  if (app_get_state() != STATE_SUCCESS || !s_canvas_layer) {
    return;
  }
  if (s_success_anim_frame < SUCCESS_ANIM_FRAMES) {
    s_success_anim_frame++;
    layer_mark_dirty(s_canvas_layer);
  }
  if (s_success_anim_frame < SUCCESS_ANIM_FRAMES) {
    s_success_anim_timer = app_timer_register(SUCCESS_ANIM_TICK_MS, success_anim_cb, NULL);
  }
}

static void sync_success_animation(AppState state) {
  if (state == STATE_SUCCESS) {
    if (!s_success_anim_started) {
      s_success_anim_started = true;
      s_success_anim_frame = 0;
      cancel_success_anim_timer();
      s_success_anim_timer = app_timer_register(SUCCESS_ANIM_TICK_MS, success_anim_cb, NULL);
    }
  } else {
    s_success_anim_started = false;
    s_success_anim_frame = SUCCESS_ANIM_FRAMES;
    cancel_success_anim_timer();
  }
}

static GColor header_color_for_state(AppState state) {
  switch (state) {
    case STATE_CONFIG:
      return PBL_IF_COLOR_ELSE(GColorChromeYellow, GColorBlack);
    case STATE_MENU_INFO:
      return PBL_IF_COLOR_ELSE(GColorVividCerulean, GColorBlack);
    case STATE_SUCCESS:
      return PBL_IF_COLOR_ELSE(GColorMalachite, GColorWhite);
    case STATE_ERROR:
      return PBL_IF_COLOR_ELSE(GColorSunsetOrange, GColorBlack);
    default:
      return GColorWhite;
  }
}

static GColor header_fg_for_state(AppState state) {
  switch (state) {
    case STATE_CONFIG:
    case STATE_MENU_INFO:
    case STATE_ERROR:
      return PBL_IF_COLOR_ELSE(GColorBlack, GColorWhite);
    default:
      return GColorBlack;
  }
}

static GColor background_for_state(AppState state) {
  switch (state) {
    case STATE_SUCCESS:
      return PBL_IF_COLOR_ELSE(GColorMalachite, GColorWhite);
    case STATE_ERROR:
      return PBL_IF_COLOR_ELSE(GColorSunsetOrange, GColorBlack);
    case STATE_CONFIG:
    case STATE_MENU_INFO:
    default:
      return GColorWhite;
  }
}

static GColor exec_fg_for_state(AppState state) {
  if (state == STATE_ERROR) {
    return PBL_IF_COLOR_ELSE(GColorBlack, GColorWhite);
  }
  return GColorBlack;
}

static void draw_dotted_rule(GContext *ctx, int16_t x0, int16_t x1, int16_t y, GColor color) {
  graphics_context_set_fill_color(ctx, color);
  for (int16_t x = x0; x <= x1; x += 4) {
    graphics_fill_rect(ctx, GRect(x, y, 2, 2), 0, GCornerNone);
  }
}

static void canvas_update_proc(Layer *layer, GContext *ctx) {
  const GRect bounds = layer_get_bounds(layer);
  const UiMetrics m = compute_metrics(bounds);
  const AppState state = app_get_state();

  graphics_context_set_antialiased(ctx, true);

  if (state == STATE_MENU_INFO || state == STATE_CONFIG) {
    // White native canvas
    graphics_context_set_fill_color(ctx, GColorWhite);
    graphics_fill_rect(ctx, bounds, 0, GCornerNone);

    // Flat Pebble color header band behind StatusBar + Title
    const int16_t header_w = m.is_round ? bounds.size.w : m.content_w;
    graphics_context_set_fill_color(ctx, header_color_for_state(state));
    graphics_fill_rect(ctx, GRect(0, 0, header_w, m.header_h), 0, GCornerNone);

    // Crisp 2px black bottom border under header band (classic Timeline card seam)
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_rect(ctx, GRect(0, m.header_h, header_w, 2), 0, GCornerNone);

    // Dotted horizontal rule separating selected action from Quick Launch guidance
    const int16_t rule_x0 = m.is_round ? 18 : 8;
    const int16_t rule_x1 = m.content_w - 8;
    draw_dotted_rule(ctx, rule_x0, rule_x1, m.divider_y,
                     PBL_IF_COLOR_ELSE(GColorDarkGray, GColorBlack));

    // Authentic PebbleOS right-edge Action Bar (black, rounded left corners)
    const int16_t bar_x = m.content_w + 3;
    const int16_t bar_w = bounds.size.w - bar_x;
    const int16_t bar_y = m.is_round ? (m.header_h + 4) : 2;
    const int16_t bar_h = bounds.size.h - bar_y - (m.is_round ? 10 : 2);
    const GRect bar_rect = GRect(bar_x, bar_y, bar_w, bar_h);
    graphics_context_set_fill_color(ctx, GColorBlack);
    graphics_fill_rect(ctx, bar_rect, 4, GCornersLeft);

    // Crisp white Play triangle centered vertically with the physical Select button
    if (s_play_path) {
      const GPoint icon_center = GPoint(bar_x + (bar_w / 2) + 1, bounds.size.h / 2);
      gpath_move_to(s_play_path, icon_center);
      graphics_context_set_fill_color(ctx, GColorWhite);
      gpath_draw_filled(ctx, s_play_path);
    }
    return;
  }

  // --- Full-bleed PebbleOS Dialog layout for Execution & Outcome states ---
  graphics_context_set_fill_color(ctx, background_for_state(state));
  graphics_fill_rect(ctx, bounds, 0, GCornerNone);

  const int16_t cx = m.cx;
  const int16_t cy = m.cy;
  const int16_t base_r = m.base_radius;
  const uint8_t ring_w = m.is_large ? 4 : 3;
  const uint8_t glyph_w = m.is_large ? 5 : 4;

  if (state == STATE_SUCCESS) {
    const uint8_t frame = s_success_anim_frame <= SUCCESS_ANIM_FRAMES
                            ? s_success_anim_frame
                            : SUCCESS_ANIM_FRAMES;
    const int16_t r = (int16_t)((base_r * s_success_pop_pct[frame]) / 100);

    // Whimsical celebratory burst rays (frames 4..12)
    if (frame >= 4 && frame <= 12) {
      const int16_t t = (int16_t)(frame - 4); // 0..8
      const int16_t span = m.is_large ? 14 : 10;
      const int16_t r_inner = (int16_t)(base_r + 4 + ((t * span) / 7));
      const int16_t r_outer = (int16_t)(base_r + 9 + ((t * span) / 8));
      if (r_outer > r_inner + 1) {
        graphics_context_set_stroke_color(ctx, GColorBlack);
        graphics_context_set_stroke_width(ctx, t < 6 ? 3 : 2);
        for (int i = 0; i < 6; i++) {
          const int16_t dx = s_burst_dirs[i][0];
          const int16_t dy = s_burst_dirs[i][1];
          const GPoint a = GPoint(cx + (dx * r_inner) / 100, cy + (dy * r_inner) / 100);
          const GPoint b = GPoint(cx + (dx * r_outer) / 100, cy + (dy * r_outer) / 100);
          graphics_draw_line(ctx, a, b);
        }
      }
    }

    // Crisp white badge fill + bold black outline
    graphics_context_set_fill_color(ctx, GColorWhite);
    graphics_fill_circle(ctx, GPoint(cx, cy), (uint16_t)r);
    graphics_context_set_stroke_color(ctx, GColorBlack);
    graphics_context_set_stroke_width(ctx, ring_w);
    graphics_draw_circle(ctx, GPoint(cx, cy), (uint16_t)r);

    // Snappy progressive stroke-draw checkmark (frames 2..9)
    if (frame >= 2) {
      graphics_context_set_stroke_width(ctx, glyph_w);
      const GPoint p1 = GPoint(cx - (base_r * 43) / 100, cy + (base_r * 4) / 100);
      const GPoint p2 = GPoint(cx - (base_r * 13) / 100, cy + (base_r * 36) / 100);
      const GPoint p3 = GPoint(cx + (base_r * 47) / 100, cy - (base_r * 33) / 100);

      if (frame <= 4) {
        const int16_t step = (int16_t)(frame - 1); // 1..3
        const GPoint mid = GPoint(
          p1.x + ((p2.x - p1.x) * step) / 3,
          p1.y + ((p2.y - p1.y) * step) / 3
        );
        graphics_draw_line(ctx, p1, mid);
      } else if (frame <= 8) {
        const int16_t step = (int16_t)(frame - 4); // 1..4
        const GPoint tip = GPoint(
          p2.x + ((p3.x - p2.x) * step) / 4,
          p2.y + ((p3.y - p2.y) * step) / 4
        );
        graphics_draw_line(ctx, p1, p2);
        graphics_draw_line(ctx, p2, tip);
      } else {
        graphics_draw_line(ctx, p1, p2);
        graphics_draw_line(ctx, p2, p3);
      }
    }
  } else if (state == STATE_ERROR) {
    // Crisp white badge fill + bold black outline + crisp X
    graphics_context_set_fill_color(ctx, GColorWhite);
    graphics_fill_circle(ctx, GPoint(cx, cy), (uint16_t)base_r);
    graphics_context_set_stroke_color(ctx, GColorBlack);
    graphics_context_set_stroke_width(ctx, ring_w);
    graphics_draw_circle(ctx, GPoint(cx, cy), (uint16_t)base_r);

    graphics_context_set_stroke_width(ctx, glyph_w);
    const int16_t d = (int16_t)((base_r * 40) / 100);
    graphics_draw_line(ctx, GPoint(cx - d, cy - d), GPoint(cx + d, cy + d));
    graphics_draw_line(ctx, GPoint(cx + d, cy - d), GPoint(cx - d, cy + d));
  } else {
    // Crisp black ring with vibrant cerulean/black animated progress dots
    graphics_context_set_stroke_color(ctx, GColorBlack);
    graphics_context_set_stroke_width(ctx, ring_w);
    graphics_draw_circle(ctx, GPoint(cx, cy), (uint16_t)base_r);

    const int16_t spacing = m.is_large ? 14 : 10;
    const uint16_t dot_active = m.is_large ? 6 : 4;
    const uint16_t dot_idle = m.is_large ? 4 : 3;

    for (int i = 0; i < 3; i++) {
      const int16_t dx = (int16_t)((i - 1) * spacing);
      const bool active = ((uint8_t)i == s_spinner_step);
      graphics_context_set_fill_color(
        ctx,
        active ? PBL_IF_COLOR_ELSE(GColorVividCerulean, GColorBlack) : GColorBlack
      );
      if (active) {
        graphics_fill_circle(ctx, GPoint(cx + dx, cy), dot_active);
      } else {
        graphics_fill_circle(ctx, GPoint(cx + dx, cy), dot_idle);
      }
    }
  }
}

static TextLayer *create_text_layer(GRect frame, const char *font_key, GColor color,
                                    GTextAlignment align, GTextOverflowMode overflow) {
  TextLayer *tl = text_layer_create(frame);
  text_layer_set_background_color(tl, GColorClear);
  text_layer_set_text_color(tl, color);
  text_layer_set_font(tl, fonts_get_system_font(font_key));
  text_layer_set_text_alignment(tl, align);
  text_layer_set_overflow_mode(tl, overflow);
  return tl;
}

static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  const GRect bounds = layer_get_bounds(root);
  const UiMetrics m = compute_metrics(bounds);

  const char *font_title = m.is_large ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18_BOLD;
  const char *font_sub = m.is_large ? FONT_KEY_GOTHIC_18_BOLD : FONT_KEY_GOTHIC_14_BOLD;
  const char *font_body = m.is_large ? FONT_KEY_GOTHIC_18 : FONT_KEY_GOTHIC_14;
  const int16_t exec_inset = m.is_round ? 22 : 8;
  const int16_t info_x = m.is_round ? 16 : 8;
  const int16_t info_w = m.content_w - info_x - 6;

  s_play_path = gpath_create(&PLAY_ICON_PATH_INFO);

  s_canvas_layer = layer_create(bounds);
  layer_set_update_proc(s_canvas_layer, canvas_update_proc);
  layer_add_child(root, s_canvas_layer);

  // Native PebbleOS StatusBarLayer (clock + dotted separator)
  s_status_bar = status_bar_layer_create();
  status_bar_layer_set_separator_mode(s_status_bar, StatusBarLayerSeparatorModeDotted);
  layer_add_child(root, status_bar_layer_get_layer(s_status_bar));

  // --- Execution-mode layers ---
  s_target_layer = create_text_layer(
    GRect(exec_inset, m.status_h + (m.is_large ? 4 : 2), bounds.size.w - (exec_inset * 2), m.is_large ? 32 : 24),
    font_title,
    GColorBlack,
    GTextAlignmentCenter,
    GTextOverflowModeTrailingEllipsis
  );
  layer_add_child(root, text_layer_get_layer(s_target_layer));

  s_headline_layer = create_text_layer(
    GRect(exec_inset, m.headline_y, bounds.size.w - (exec_inset * 2), m.is_large ? 30 : 22),
    font_title,
    GColorBlack,
    GTextAlignmentCenter,
    GTextOverflowModeTrailingEllipsis
  );
  layer_add_child(root, text_layer_get_layer(s_headline_layer));

  const int16_t detail_h = bounds.size.h - m.detail_y - (m.is_round ? 12 : 4);
  s_detail_layer = create_text_layer(
    GRect(exec_inset, m.detail_y, bounds.size.w - (exec_inset * 2), detail_h > 20 ? detail_h : 20),
    font_body,
    GColorBlack,
    GTextAlignmentCenter,
    GTextOverflowModeWordWrap
  );
  layer_add_child(root, text_layer_get_layer(s_detail_layer));

  // --- Info / Settings-mode layers ---
  const int16_t header_text_x = m.is_round ? 20 : 8;
  const int16_t header_text_w = (m.is_round ? bounds.size.w - 40 : m.content_w - 12);
  s_info_header_layer = create_text_layer(
    GRect(header_text_x, m.status_h + (m.is_large ? 2 : 1), header_text_w, m.is_large ? 32 : 24),
    font_title,
    GColorBlack,
    m.is_round ? GTextAlignmentCenter : GTextAlignmentLeft,
    GTextOverflowModeTrailingEllipsis
  );
  layer_add_child(root, text_layer_get_layer(s_info_header_layer));

  s_info_eyebrow_layer = create_text_layer(
    GRect(info_x, m.header_h + (m.is_large ? 6 : 3), info_w, 16),
    FONT_KEY_GOTHIC_14_BOLD,
    PBL_IF_COLOR_ELSE(GColorDarkGray, GColorBlack),
    GTextAlignmentLeft,
    GTextOverflowModeTrailingEllipsis
  );
  layer_add_child(root, text_layer_get_layer(s_info_eyebrow_layer));

  s_info_target_layer = create_text_layer(
    GRect(info_x, m.header_h + (m.is_large ? 20 : 16), info_w, m.is_large ? 30 : 22),
    font_title,
    GColorBlack,
    GTextAlignmentLeft,
    GTextOverflowModeTrailingEllipsis
  );
  layer_add_child(root, text_layer_get_layer(s_info_target_layer));

  s_info_action_layer = create_text_layer(
    GRect(info_x, m.header_h + (m.is_large ? 48 : 37), info_w, m.is_large ? 24 : 18),
    font_sub,
    PBL_IF_COLOR_ELSE(GColorCobaltBlue, GColorBlack),
    GTextAlignmentLeft,
    GTextOverflowModeTrailingEllipsis
  );
  layer_add_child(root, text_layer_get_layer(s_info_action_layer));

  const int16_t body_h = bounds.size.h - m.body_y - (m.is_round ? 14 : 4);
  s_info_body_layer = create_text_layer(
    GRect(info_x, m.body_y, info_w, body_h > 20 ? body_h : 20),
    font_body,
    GColorBlack,
    GTextAlignmentLeft,
    GTextOverflowModeWordWrap
  );
  layer_add_child(root, text_layer_get_layer(s_info_body_layer));

  ui_refresh();
}

static void destroy_text_layer(TextLayer **tl) {
  if (*tl) {
    text_layer_destroy(*tl);
    *tl = NULL;
  }
}

static void window_unload(Window *window) {
  (void)window;
  cancel_spinner_timer();
  cancel_success_anim_timer();

  destroy_text_layer(&s_info_body_layer);
  destroy_text_layer(&s_info_action_layer);
  destroy_text_layer(&s_info_target_layer);
  destroy_text_layer(&s_info_eyebrow_layer);
  destroy_text_layer(&s_info_header_layer);
  destroy_text_layer(&s_detail_layer);
  destroy_text_layer(&s_headline_layer);
  destroy_text_layer(&s_target_layer);

  if (s_status_bar) {
    status_bar_layer_destroy(s_status_bar);
    s_status_bar = NULL;
  }
  if (s_canvas_layer) {
    layer_destroy(s_canvas_layer);
    s_canvas_layer = NULL;
  }
  if (s_play_path) {
    gpath_destroy(s_play_path);
    s_play_path = NULL;
  }
}

static void set_layer_group_visibility(bool show_info) {
  layer_set_hidden(text_layer_get_layer(s_target_layer), show_info);
  layer_set_hidden(text_layer_get_layer(s_headline_layer), show_info);
  layer_set_hidden(text_layer_get_layer(s_detail_layer), show_info);

  layer_set_hidden(text_layer_get_layer(s_info_header_layer), !show_info);
  layer_set_hidden(text_layer_get_layer(s_info_eyebrow_layer), !show_info);
  layer_set_hidden(text_layer_get_layer(s_info_target_layer), !show_info);
  layer_set_hidden(text_layer_get_layer(s_info_action_layer), !show_info);
  layer_set_hidden(text_layer_get_layer(s_info_body_layer), !show_info);
}

void ui_refresh(void) {
  if (!s_window || !s_canvas_layer) {
    return;
  }

  const GRect bounds = layer_get_bounds(window_get_root_layer(s_window));
  const UiMetrics m = compute_metrics(bounds);
  const AppState state = app_get_state();
  const bool is_info = (state == STATE_MENU_INFO || state == STATE_CONFIG);

  window_set_background_color(s_window, background_for_state(state));
  set_layer_group_visibility(is_info);

  // Align StatusBarLayer width & colors natively to the active screen layout
  if (s_status_bar) {
    const int16_t status_w = (is_info && !m.is_round) ? m.content_w : bounds.size.w;
    layer_set_frame(status_bar_layer_get_layer(s_status_bar),
                    GRect(0, 0, status_w, m.status_h));
    status_bar_layer_set_colors(
      s_status_bar,
      header_color_for_state(state),
      header_fg_for_state(state)
    );
  }

  if (is_info) {
    const bool has_target = app_has_configured_target();
    const char *action = app_get_action_label();

    text_layer_set_text_color(s_info_header_layer, header_fg_for_state(state));
    text_layer_set_text(
      s_info_header_layer,
      state == STATE_CONFIG ? "Settings" : "Instant Action"
    );
    text_layer_set_text(s_info_eyebrow_layer, m.is_large ? "SELECTED ACTION" : "ACTION");
    text_layer_set_text(
      s_info_target_layer,
      has_target ? app_get_target_name() : "Not Configured"
    );
    text_layer_set_text_color(
      s_info_action_layer,
      has_target
        ? PBL_IF_COLOR_ELSE(GColorCobaltBlue, GColorBlack)
        : PBL_IF_COLOR_ELSE(GColorDarkGray, GColorBlack)
    );
    text_layer_set_text(
      s_info_action_layer,
      has_target
        ? (action && action[0] != '\0' ? action : "Google Home")
        : "Open Pebble app"
    );

    if (state == STATE_CONFIG) {
      text_layer_set_text(
        s_info_body_layer,
        "Configure in Pebble app.\nSelect to test."
      );
    } else if (has_target) {
      text_layer_set_text(
        s_info_body_layer,
        m.is_large
          ? "Bind to Quick Launch for instant run.\nSelect to test."
          : "Bind Quick Launch.\nSelect to test."
      );
    } else {
      text_layer_set_text(
        s_info_body_layer,
        "Set action in Pebble app, then bind Quick Launch."
      );
    }
  } else {
    const char *stage = app_get_stage();
    const GColor fg = exec_fg_for_state(state);

    switch (state) {
      case STATE_LAUNCH:
        snprintf(s_headline_buf, sizeof(s_headline_buf), "Connecting");
        break;
      case STATE_BT_SENT:
        snprintf(s_headline_buf, sizeof(s_headline_buf), "Sent");
        break;
      case STATE_DISPATCHING:
        snprintf(s_headline_buf, sizeof(s_headline_buf), "Running");
        break;
      case STATE_SUCCESS:
        snprintf(s_headline_buf, sizeof(s_headline_buf), "Done");
        break;
      case STATE_ERROR:
        if (stage && stage[0] != '\0') {
          snprintf(s_headline_buf, sizeof(s_headline_buf), "Failed (%s)", stage);
        } else {
          snprintf(s_headline_buf, sizeof(s_headline_buf), "Failed");
        }
        break;
      default:
        s_headline_buf[0] = '\0';
        break;
    }

    text_layer_set_text_color(s_target_layer, fg);
    text_layer_set_text_color(s_headline_layer, fg);
    text_layer_set_text_color(s_detail_layer, fg);
    text_layer_set_text(s_target_layer, app_get_target_name());
    text_layer_set_text(s_headline_layer, s_headline_buf);
    text_layer_set_text(s_detail_layer, app_get_message());
  }

  ensure_spinner_running();
  sync_success_animation(state);
  layer_mark_dirty(s_canvas_layer);
}

static void select_click_handler(ClickRecognizerRef recognizer, void *context) {
  (void)recognizer;
  (void)context;
  if (app_is_info_state()) {
    app_trigger_manual_execute();
  }
}

static void back_click_handler(ClickRecognizerRef recognizer, void *context) {
  (void)recognizer;
  (void)context;
  if (app_is_manual_test()) {
    app_return_to_info_state();
    return;
  }
  window_stack_pop(true);
}

static void click_config_provider(void *context) {
  (void)context;
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click_handler);
  window_single_click_subscribe(BUTTON_ID_BACK, back_click_handler);
}

void ui_init(void) {
  s_window = window_create();
  window_set_background_color(s_window, GColorWhite);
  window_set_click_config_provider(s_window, click_config_provider);
  window_set_window_handlers(s_window, (WindowHandlers) {
    .load = window_load,
    .unload = window_unload,
  });
  // Push without animation for snappier Quick Launch feel
  window_stack_push(s_window, false);
}

void ui_deinit(void) {
  cancel_spinner_timer();
  cancel_success_anim_timer();
  if (s_window) {
    window_destroy(s_window);
    s_window = NULL;
  }
}
