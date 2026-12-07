#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  MS_GESTURE_NONE = 0,
  MS_GESTURE_TAP,
  MS_GESTURE_SWIPE_DOWN,   // Top edge -> Action Drawer
  MS_GESTURE_SWIPE_UP,     // Bottom edge -> Home (or Unlock on Lock Screen)
  MS_GESTURE_SWIPE_RIGHT,  // Left edge -> Back
  MS_GESTURE_DOUBLE_TAP    // Double-tap wake / status-bar lock
} ms_gesture_t;

typedef struct {
  bool pressed;
  int16_t x;
  int16_t y;
  ms_gesture_t event;
  int16_t event_x;
  int16_t event_y;
  int64_t last_activity_us;
} ms_touch_state_t;

void ms_touch_init(void);
void ms_touch_poll(ms_touch_state_t* out, bool screen_off);
void ms_touch_reset_guard(int guard_ms);

#ifdef __cplusplus
}
#endif
