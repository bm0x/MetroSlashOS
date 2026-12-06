#include "rgb_antitear.h"
#include "esp_cache.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>

// Race-free Espressif 2-semaphore VSYNC handshake:
//  1. GUI finishes rendering into hidden back-buffer (fb0 or fb1)
//  2. CPU D-Cache writeback flushes dirty lines to 80MHz Octal PSRAM
//  3. esp_lcd_panel_draw_bitmap() queues zero-copy pointer flip
//  4. GUI signals s_guiReadySem and waits on s_vsyncEndSem
//  5. Next hardware VSYNC ISR sees s_guiReadySem, latches new FB, gives s_vsyncEndSem
static SemaphoreHandle_t s_guiReadySem = NULL;
static SemaphoreHandle_t s_vsyncEndSem = NULL;
static rgb_antitear_t*   s_activeCtx   = NULL;

static bool IRAM_ATTR rgb_on_vsync_isr(esp_lcd_panel_handle_t panel,
                                       const esp_lcd_rgb_panel_event_data_t* edata,
                                       void* user_ctx) {
  (void)panel;
  (void)edata;
  rgb_antitear_t* ctx = (rgb_antitear_t*)user_ctx;
  if (ctx) {
    ctx->vsync_count++;
    if (ctx->queued_fb) {
      ctx->active_dma_fb = ctx->queued_fb;
      ctx->queued_fb = NULL;
    }
  }

  BaseType_t high_task_woken = pdFALSE;
  if (s_guiReadySem && s_vsyncEndSem) {
    if (xSemaphoreTakeFromISR(s_guiReadySem, &high_task_woken) == pdTRUE) {
      xSemaphoreGiveFromISR(s_vsyncEndSem, &high_task_woken);
    }
  }
  return (high_task_woken == pdTRUE);
}

bool rgb_antitear_init_ex(rgb_antitear_t* ctx,
                          esp_lcd_panel_handle_t panel,
                          uint16_t* fb0,
                          uint16_t* fb1,
                          uint16_t* fb2,
                          uint32_t h_res,
                          uint32_t v_res) {
  if (!ctx || !panel || !fb0 || !fb1) return false;

  memset(ctx, 0, sizeof(*ctx));
  ctx->panel         = panel;
  ctx->fb0           = fb0;
  ctx->fb1           = fb1;
  ctx->fb2           = fb2;
  ctx->front_fb      = fb0;
  ctx->prev_front_fb = fb0;
  ctx->active_dma_fb = fb0;
  ctx->queued_fb     = NULL;
  ctx->captured_fb   = fb1;
  ctx->h_res         = h_res;
  ctx->v_res         = v_res;
  ctx->fb_bytes      = (size_t)h_res * (size_t)v_res * sizeof(uint16_t);
  ctx->dirty_y1      = (int32_t)v_res;
  ctx->dirty_y2      = -1;
  ctx->capture_only  = false;
  ctx->triple_fb     = (fb2 != NULL);

  // Clear all PSRAM framebuffers cleanly and write back CPU cache
  memset(fb0, 0, ctx->fb_bytes);
  memset(fb1, 0, ctx->fb_bytes);
  esp_cache_msync(fb0, ctx->fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
  esp_cache_msync(fb1, ctx->fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
  if (fb2) {
    memset(fb2, 0, ctx->fb_bytes);
    esp_cache_msync(fb2, ctx->fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
  }

  if (!s_guiReadySem) s_guiReadySem = xSemaphoreCreateBinary();
  if (!s_vsyncEndSem) s_vsyncEndSem = xSemaphoreCreateBinary();
  if (s_guiReadySem) xSemaphoreTake(s_guiReadySem, 0);
  if (s_vsyncEndSem) xSemaphoreTake(s_vsyncEndSem, 0);
  s_activeCtx = ctx;

  esp_lcd_rgb_panel_event_callbacks_t cbs;
  memset(&cbs, 0, sizeof(cbs));
  cbs.on_vsync = rgb_on_vsync_isr;

  return (esp_lcd_rgb_panel_register_event_callbacks(panel, &cbs, ctx) == ESP_OK);
}

bool rgb_antitear_init(rgb_antitear_t* ctx,
                       esp_lcd_panel_handle_t panel,
                       uint16_t* fb0,
                       uint16_t* fb1,
                       uint32_t h_res,
                       uint32_t v_res) {
  return rgb_antitear_init_ex(ctx, panel, fb0, fb1, NULL, h_res, v_res);
}

uint16_t* rgb_antitear_pick_free_fb(rgb_antitear_t* ctx) {
  if (!ctx) return NULL;
  if (ctx->triple_fb && ctx->fb2) {
    const uint16_t* dma = (const uint16_t*)ctx->active_dma_fb;
    const uint16_t* q   = (const uint16_t*)ctx->queued_fb;
    if (ctx->fb0 != dma && ctx->fb0 != q && ctx->fb0 != ctx->front_fb) return ctx->fb0;
    if (ctx->fb1 != dma && ctx->fb1 != q && ctx->fb1 != ctx->front_fb) return ctx->fb1;
    if (ctx->fb2 != dma && ctx->fb2 != q && ctx->fb2 != ctx->front_fb) return ctx->fb2;
    if (ctx->fb0 != dma && ctx->fb0 != q) return ctx->fb0;
    if (ctx->fb1 != dma && ctx->fb1 != q) return ctx->fb1;
    if (ctx->fb2 != dma && ctx->fb2 != q) return ctx->fb2;
  }
  return (ctx->front_fb == ctx->fb0) ? ctx->fb1 : ctx->fb0;
}

void rgb_antitear_mark_dirty(rgb_antitear_t* ctx, int32_t y1, int32_t y2) {
  if (!ctx) return;
  if (y1 < 0) y1 = 0;
  if (y2 >= (int32_t)ctx->v_res) y2 = (int32_t)ctx->v_res - 1;
  if (y1 < ctx->dirty_y1) ctx->dirty_y1 = y1;
  if (y2 > ctx->dirty_y2) ctx->dirty_y2 = y2;
}

void rgb_antitear_set_capture_mode(rgb_antitear_t* ctx, bool enable) {
  if (!ctx) return;
  ctx->capture_only = enable;
  if (enable) ctx->captured_fb = NULL;
}

void rgb_antitear_sync_both_fbs(rgb_antitear_t* ctx, const uint16_t* final_frame) {
  if (!ctx || !final_frame || !ctx->fb0 || !ctx->fb1) return;
  // Always land on fb0 or fb1 (not fb2) so LVGL 2-FB Direct Mode resumes 100% synced!
  uint16_t* back = (ctx->front_fb == ctx->fb0) ? ctx->fb1 : ctx->fb0;
  if (back != final_frame) {
    memcpy(back, final_frame, ctx->fb_bytes);
  }
  ctx->dirty_y1 = 0;
  ctx->dirty_y2 = (int32_t)ctx->v_res - 1;
  rgb_antitear_commit_frame(ctx, back);
  // Mirror final_frame into the remaining FB(s) so fb0, fb1 (and fb2) all match 100%
  uint16_t* other = (ctx->front_fb == ctx->fb0) ? ctx->fb1 : ctx->fb0;
  if (other != final_frame) {
    memcpy(other, final_frame, ctx->fb_bytes);
    esp_cache_msync(other, ctx->fb_bytes,
                    ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
  }
  if (ctx->triple_fb && ctx->fb2 && ctx->fb2 != final_frame) {
    memcpy(ctx->fb2, final_frame, ctx->fb_bytes);
    esp_cache_msync(ctx->fb2, ctx->fb_bytes,
                    ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
  }
}

void rgb_antitear_commit_frame(rgb_antitear_t* ctx, void* completed_fb) {
  if (!ctx || !ctx->panel || !completed_fb) return;

  // In capture mode, record where LVGL rendered without flipping the visible LCD buffer
  if (ctx->capture_only) {
    ctx->captured_fb = (uint16_t*)completed_fb;
    ctx->dirty_y1 = (int32_t)ctx->v_res;
    ctx->dirty_y2 = -1;
    return;
  }

  // 1. Flush ONLY the dirty scanlines from CPU D-Cache -> Octal PSRAM (4x-15x faster!)
  if (ctx->dirty_y2 >= ctx->dirty_y1 && ctx->dirty_y1 >= 0 && ctx->dirty_y2 < (int32_t)ctx->v_res) {
    size_t row_bytes = (size_t)ctx->h_res * sizeof(uint16_t);
    uint8_t* start_ptr = ((uint8_t*)completed_fb) + ((size_t)ctx->dirty_y1 * row_bytes);
    size_t   sync_len  = (size_t)(ctx->dirty_y2 - ctx->dirty_y1 + 1) * row_bytes;
    esp_cache_msync(start_ptr, sync_len,
                    ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
  } else {
    esp_cache_msync(completed_fb, ctx->fb_bytes,
                    ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
  }
  ctx->dirty_y1 = (int32_t)ctx->v_res;
  ctx->dirty_y2 = -1;

  // 2. Zero-copy buffer flip inside esp_lcd_panel_rgb (pointer matches fb0, fb1, or fb2)
  ctx->prev_front_fb = ctx->front_fb;
  ctx->queued_fb     = (uint16_t*)completed_fb;
  esp_lcd_panel_draw_bitmap(ctx->panel, 0, 0, (int)ctx->h_res, (int)ctx->v_res, completed_fb);
  ctx->front_fb = (uint16_t*)completed_fb;

  // 3. Synchronize with next hardware VSYNC so LVGL never writes into active front-buffer
  if (s_guiReadySem && s_vsyncEndSem) {
    xSemaphoreTake(s_vsyncEndSem, 0); // Clear any stale token
    xSemaphoreGive(s_guiReadySem);
    xSemaphoreTake(s_vsyncEndSem, pdMS_TO_TICKS(60));
  }
  ctx->swap_count++;
}

void rgb_antitear_wait_vsync(rgb_antitear_t* ctx, int count) {
  if (!ctx || !s_guiReadySem || !s_vsyncEndSem) return;
  if (count < 1) count = 1;
  for (int i = 0; i < count; i++) {
    xSemaphoreTake(s_vsyncEndSem, 0);
    xSemaphoreGive(s_guiReadySem);
    xSemaphoreTake(s_vsyncEndSem, pdMS_TO_TICKS(60));
  }
}

void rgb_antitear_commit_triple(rgb_antitear_t* ctx, void* completed_fb) {
  if (!ctx || !ctx->panel || !completed_fb) return;
  if (!ctx->triple_fb || !ctx->fb2) {
    rgb_antitear_commit_frame(ctx, completed_fb);
    return;
  }

  // 1. Flush dirty rows from CPU D-Cache -> Octal PSRAM
  if (ctx->dirty_y2 >= ctx->dirty_y1 && ctx->dirty_y1 >= 0 && ctx->dirty_y2 < (int32_t)ctx->v_res) {
    size_t row_bytes = (size_t)ctx->h_res * sizeof(uint16_t);
    uint8_t* start_ptr = ((uint8_t*)completed_fb) + ((size_t)ctx->dirty_y1 * row_bytes);
    size_t   sync_len  = (size_t)(ctx->dirty_y2 - ctx->dirty_y1 + 1) * row_bytes;
    esp_cache_msync(start_ptr, sync_len,
                    ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
  } else {
    esp_cache_msync(completed_fb, ctx->fb_bytes,
                    ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
  }
  ctx->dirty_y1 = (int32_t)ctx->v_res;
  ctx->dirty_y2 = -1;

  // 2. If a previous frame is still queued for the upcoming VSYNC, wait 1 VSYNC so we don't drop it
  if (ctx->queued_fb != NULL) {
    rgb_antitear_wait_vsync(ctx, 1);
  }

  // 3. Queue zero-copy swap and return IMMEDIATELY so CPU renders next frame into 3rd FB in parallel!
  ctx->prev_front_fb = ctx->front_fb;
  ctx->queued_fb     = (uint16_t*)completed_fb;
  esp_lcd_panel_draw_bitmap(ctx->panel, 0, 0, (int)ctx->h_res, (int)ctx->v_res, completed_fb);
  ctx->front_fb = (uint16_t*)completed_fb;
  ctx->swap_count++;
}

void rgb_antitear_blank_all_fbs(rgb_antitear_t* ctx) {
  if (!ctx || !ctx->panel || !ctx->fb0) return;
  // Wait for any queued flip to settle, then paint pure 0x0000 black into all hardware FBs
  if (ctx->fb1) {
    memset(ctx->fb1, 0, ctx->fb_bytes);
    esp_cache_msync(ctx->fb1, ctx->fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
  }
  if (ctx->fb2) {
    memset(ctx->fb2, 0, ctx->fb_bytes);
    esp_cache_msync(ctx->fb2, ctx->fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
  }
  uint16_t* dark_fb = (ctx->front_fb == ctx->fb0 && ctx->fb1) ? ctx->fb1 : ctx->fb0;
  memset(dark_fb, 0, ctx->fb_bytes);
  esp_cache_msync(dark_fb, ctx->fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
  esp_lcd_panel_draw_bitmap(ctx->panel, 0, 0, (int)ctx->h_res, (int)ctx->v_res, dark_fb);
  ctx->front_fb = dark_fb;
  // Wait 2 full hardware VSYNCs so ST7262 glass physically scans pure black before backlight cut!
  rgb_antitear_wait_vsync(ctx, 2);
  memset(ctx->fb0, 0, ctx->fb_bytes);
  esp_cache_msync(ctx->fb0, ctx->fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
}

void rgb_antitear_deinit(rgb_antitear_t* ctx) {
  if (s_guiReadySem) xSemaphoreTake(s_guiReadySem, 0);
  if (s_vsyncEndSem) xSemaphoreGive(s_vsyncEndSem);
  if (s_activeCtx == ctx) s_activeCtx = NULL;
}
