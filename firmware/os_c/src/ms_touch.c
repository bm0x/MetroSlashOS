#include "ms_touch.h"
#include "ms_hal.h"
#include "esp_timer.h"
#include <stdlib.h>

// Precision Pure-C GT911 Capacitive Touch Engine:
//  - Rate-limited to 100 Hz (10 ms) to keep I2C bus crisp & deterministic
//  - 3-sample median filter eliminates single-sample capacitive noise spikes
//  - 25 ms lift-hysteresis prevents false double-taps from brief finger bounce
//  - Clean 4-way edge swipe & double-tap state machine
static bool    s_prevPressed = false;
static int16_t s_downX = 0, s_downY = 0;
static int16_t s_filtX = 0, s_filtY = 0;
static int16_t s_histX[3] = {0}, s_histY[3] = {0};
static int     s_histN = 0;
static int64_t s_downUs = 0;
static int64_t s_lastPollUs = 0;
static int64_t s_releaseStartUs = 0;
static int64_t s_lastTapUs = 0;
static int16_t s_lastTapX = 0, s_lastTapY = 0;
static int64_t s_guardUntilUs = 0;
static bool    s_swipeConsumed = false;
static int64_t s_lastActivityUs = 0;

static inline int16_t median3(int16_t a, int16_t b, int16_t c) {
  if (a > b) { int16_t t = a; a = b; b = t; }
  if (b > c) { int16_t t = b; b = c; c = t; }
  if (a > b) { int16_t t = a; a = b; b = t; }
  return b;
}

void ms_touch_init(void) {
  s_prevPressed = false;
  s_swipeConsumed = false;
  s_histN = 0;
  s_releaseStartUs = 0;
  s_lastActivityUs = esp_timer_get_time();
}

void ms_touch_reset_guard(int guard_ms) {
  s_guardUntilUs = esp_timer_get_time() + (int64_t)guard_ms * 1000LL;
  s_swipeConsumed = true;
  s_histN = 0;
}

void ms_touch_poll(ms_touch_state_t* out, bool screen_off) {
  int64_t now = esp_timer_get_time();
  out->event = MS_GESTURE_NONE;
  out->last_activity_us = s_lastActivityUs;

  // Deterministic 100 Hz (10 ms) I2C sample cadence
  if (now - s_lastPollUs < 10000LL) {
    out->pressed = s_prevPressed && !screen_off;
    out->x = s_filtX;
    out->y = s_filtY;
    return;
  }
  s_lastPollUs = now;

  int16_t rawX = s_filtX, rawY = s_filtY;
  bool rawPressed = ms_hal_read_touch(&rawX, &rawY);

  // 25 ms lift-hysteresis: ignore 1-sample capacitive dropout while finger is down
  bool pressed = rawPressed;
  if (rawPressed) {
    s_releaseStartUs = 0;
  } else if (s_prevPressed) {
    if (s_releaseStartUs == 0) {
      s_releaseStartUs = now;
      pressed = true;
    } else if (now - s_releaseStartUs < 25000LL) {
      pressed = true;
    }
  }

  // 3-sample median noise filter on active coordinates
  if (rawPressed) {
    if (s_histN == 0) {
      s_histX[0] = s_histX[1] = s_histX[2] = rawX;
      s_histY[0] = s_histY[1] = s_histY[2] = rawY;
      s_histN = 1;
      s_filtX = rawX;
      s_filtY = rawY;
    } else {
      s_histX[s_histN % 3] = rawX;
      s_histY[s_histN % 3] = rawY;
      s_histN++;
      s_filtX = median3(s_histX[0], s_histX[1], s_histX[2]);
      s_filtY = median3(s_histY[0], s_histY[1], s_histY[2]);
    }
  }

  out->pressed = pressed && !screen_off;
  out->x = s_filtX;
  out->y = s_filtY;
  out->event_x = s_filtX;
  out->event_y = s_filtY;

  if (now < s_guardUntilUs) {
    if (!pressed) { s_prevPressed = false; s_swipeConsumed = false; s_histN = 0; }
    else s_prevPressed = true;
    return;
  }

  if (pressed) {
    if (!screen_off) s_lastActivityUs = now;
    out->last_activity_us = s_lastActivityUs;

    if (!s_prevPressed) {
      s_downX = s_filtX;
      s_downY = s_filtY;
      s_downUs = now;
      s_swipeConsumed = false;
    } else if (!s_swipeConsumed && !screen_off) {
      int dx = s_filtX - s_downX;
      int dy = s_filtY - s_downY;
      int adx = abs(dx), ady = abs(dy);
      if (s_downY <= 52 && dy >= 42 && ady > adx) {
        out->event = MS_GESTURE_SWIPE_DOWN;
        s_swipeConsumed = true;
      } else if (s_downY >= 415 && dy <= -42 && ady > adx) {
        out->event = MS_GESTURE_SWIPE_UP;
        s_swipeConsumed = true;
      } else if (s_downX <= 42 && dx >= 52 && adx > ady) {
        out->event = MS_GESTURE_SWIPE_RIGHT;
        s_swipeConsumed = true;
      }
    }
  } else if (s_prevPressed) {
    // Confirmed clean finger lift!
    int64_t durUs = now - s_downUs;
    int dx = abs(s_filtX - s_downX);
    int dy = abs(s_filtY - s_downY);
    if (!s_swipeConsumed && durUs < 500000LL && dx < 42 && dy < 42) {
      bool isDouble = (s_lastTapUs > 0 && (now - s_lastTapUs) < 460000LL &&
                       abs(s_downX - s_lastTapX) < 90 && abs(s_downY - s_lastTapY) < 90);
      if (screen_off) {
        if (isDouble) {
          s_lastTapUs = 0;
          out->event = MS_GESTURE_DOUBLE_TAP;
          s_lastActivityUs = now;
        } else {
          s_lastTapUs = now; s_lastTapX = s_downX; s_lastTapY = s_downY;
        }
      } else {
        if (isDouble && s_downY <= 38 && s_downX >= 200) {
          s_lastTapUs = 0;
          out->event = MS_GESTURE_DOUBLE_TAP;
        } else {
          s_lastTapUs = now; s_lastTapX = s_downX; s_lastTapY = s_downY;
          out->event = MS_GESTURE_TAP;
          out->event_x = s_downX;
          out->event_y = s_downY;
        }
      }
    }
    s_swipeConsumed = false;
    s_histN = 0;
  }

  s_prevPressed = pressed;
}
