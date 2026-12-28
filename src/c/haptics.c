#include "app.h"

// Distinct haptic patterns (ms: ON, OFF, ON, ...) per design specification
static const uint32_t s_vibe_launch[] = { 35 };
static const uint32_t s_vibe_dispatch[] = { 50 };
static const uint32_t s_vibe_success[] = { 350 };
static const uint32_t s_vibe_error[] = { 250, 150, 250, 150, 250 };

static void play_pattern(const uint32_t *segments, uint32_t count) {
  vibes_cancel();
  const VibePattern pattern = {
    .durations = segments,
    .num_segments = count,
  };
  vibes_enqueue_custom_pattern(pattern);
}

void haptics_play(AppState state) {
  switch (state) {
    case STATE_LAUNCH:
      play_pattern(s_vibe_launch, ARRAY_LENGTH(s_vibe_launch));
      break;
    case STATE_BT_SENT:
      // Intentionally silent (merged with STATE_DISPATCHING to avoid muddled buzzes)
      break;
    case STATE_DISPATCHING:
      play_pattern(s_vibe_dispatch, ARRAY_LENGTH(s_vibe_dispatch));
      break;
    case STATE_SUCCESS:
      play_pattern(s_vibe_success, ARRAY_LENGTH(s_vibe_success));
      break;
    case STATE_ERROR:
      play_pattern(s_vibe_error, ARRAY_LENGTH(s_vibe_error));
      break;
    default:
      break;
  }
}

void haptics_cancel(void) {
  vibes_cancel();
}
