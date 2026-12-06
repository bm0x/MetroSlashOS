#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  esp_lcd_panel_handle_t panel;
  uint16_t* fb0;
  uint16_t* fb1;
  uint16_t* fb2;
  uint16_t* front_fb;
  uint16_t* prev_front_fb;
  volatile uint16_t* active_dma_fb;
  volatile uint16_t* queued_fb;
  uint16_t* captured_fb;
  uint32_t  h_res;
  uint32_t  v_res;
  size_t    fb_bytes;
  int32_t   dirty_y1;
  int32_t   dirty_y2;
  bool      capture_only;
  bool      triple_fb;
  volatile uint32_t vsync_count;
  volatile uint32_t swap_count;
} rgb_antitear_t;

/**
 * Picks a hardware framebuffer that is guaranteed NOT currently being scanned
 * by the RGB DMA engine (ideal for tear-free Triple-FB compositing).
 */
uint16_t* rgb_antitear_pick_free_fb(rgb_antitear_t* ctx);

/**
 * Enables silent off-screen capture mode so a single lv_refr_now() renders
 * a new screen into the hidden back-buffer without flipping it onto the LCD.
 */
void rgb_antitear_set_capture_mode(rgb_antitear_t* ctx, bool enable);

/**
 * Syncs both fb0 and fb1 with identical content after a pure-C compositor transition
 * so LVGL Direct Mode resumes seamlessly with zero flicker.
 */
void rgb_antitear_sync_both_fbs(rgb_antitear_t* ctx, const uint16_t* final_frame);

/**
 * Records a dirty vertical range [y1..y2] drawn by LVGL during the current frame
 * so esp_cache_msync() flushes ONLY the touched scanlines instead of all 768 KB.
 */
void rgb_antitear_mark_dirty(rgb_antitear_t* ctx, int32_t y1, int32_t y2);

/**
 * Attaches IRAM_ATTR hardware VSYNC ISR callbacks to a double- or triple-buffered
 * RGB panel (fb2 may be NULL for 2-FB mode, or non-NULL for 3-FB PSRAM mode).
 */
bool rgb_antitear_init_ex(rgb_antitear_t* ctx,
                          esp_lcd_panel_handle_t panel,
                          uint16_t* fb0,
                          uint16_t* fb1,
                          uint16_t* fb2,
                          uint32_t h_res,
                          uint32_t v_res);

bool rgb_antitear_init(rgb_antitear_t* ctx,
                       esp_lcd_panel_handle_t panel,
                       uint16_t* fb0,
                       uint16_t* fb1,
                       uint32_t h_res,
                       uint32_t v_res);

/**
 * Performs CPU D-Cache writeback (C2M) for the completed PSRAM framebuffer,
 * queues a zero-copy atomic DMA buffer flip, and blocks until the hardware
 * VSYNC / bounce-buffer frame-complete ISR confirms the previous buffer is safe.
 */
void rgb_antitear_commit_frame(rgb_antitear_t* ctx, void* completed_fb);

/**
 * Triple-buffer mailbox commit for pure-C compositor transitions:
 * overlaps CPU rendering of frame N+1 with DMA VSYNC latching of frame N
 * so 40-45 Hz animations never halve to 20-22 FPS!
 */
void rgb_antitear_commit_triple(rgb_antitear_t* ctx, void* completed_fb);

/**
 * Waits cleanly for N hardware VSYNC pulses (0% CPU spin).
 */
void rgb_antitear_wait_vsync(rgb_antitear_t* ctx, int count);

/**
 * Blanks all hardware framebuffers to pure 0x0000 black, flushes D-Cache,
 * flips to fb0, and waits 2 full VSYNC frames so the TFT glass settles dark.
 */
void rgb_antitear_blank_all_fbs(rgb_antitear_t* ctx);

/**
 * Releases synchronization primitives before tearing down the RGB panel.
 */
void rgb_antitear_deinit(rgb_antitear_t* ctx);

#ifdef __cplusplus
}
#endif
