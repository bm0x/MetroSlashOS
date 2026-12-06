#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "rgb_antitear.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  RGB_TRANS_NONE = 0,
  RGB_TRANS_PUSH_LEFT,       // New app slides in from right, old app parallax-slides left
  RGB_TRANS_POP_RIGHT,       // Current app slides out to right, previous/Home slides in from left (iOS Back)
  RGB_TRANS_HOME_UP,         // Current app slides up & away, revealing Home underneath (iOS Home Swipe)
  RGB_TRANS_DRAWER_DOWN,     // Action Drawer pulls down from top bar over live app
  RGB_TRANS_DRAWER_UP,       // Action Drawer retracts upward revealing live app underneath
  RGB_TRANS_WIPE_CURTAIN,    // Center split curtain reveal with Nothing Red accent edge
  RGB_TRANS_ZOOM_POP         // Expanding box-zoom reveal of incoming app
} rgb_trans_type_t;

/**
 * Allocates the two 768 KB PSRAM snapshot buffers once during OS boot.
 */
bool rgb_transition_init(uint32_t h_res, uint32_t v_res);

/**
 * Captures the currently displayed screen into the internal OLD snapshot buffer.
 */
void rgb_transition_capture_old(rgb_antitear_t* at);

/**
 * Captures the newly rendered off-screen buffer into the NEW snapshot buffer.
 */
void rgb_transition_capture_new(rgb_antitear_t* at, const uint16_t* new_fb);

/**
 * Plays a pure-C, VSYNC-locked 39.5 FPS hardware scanline-composited transition
 * between OLD and NEW snapshots (bypassing LVGL completely during the animation!),
 * then synchronizes both hardware framebuffers cleanly.
 */
void rgb_transition_play(rgb_antitear_t* at,
                         rgb_trans_type_t type,
                         int top_static_rows,
                         uint16_t accent_rgb565,
                         int num_frames);

/**
 * Pure-C glitch-free Boot Shutdown animation (zero LVGL!):
 * Smooth dual-curtain collapse to a Nothing-Red horizon line -> dot -> pure 0x0000 black,
 * then flushes all framebuffers and waits 2 full VSYNCs before backlight cutoff.
 */
void rgb_transition_play_shutdown(rgb_antitear_t* at, uint16_t accent_rgb565);

#ifdef __cplusplus
}
#endif
