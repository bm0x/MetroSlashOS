#include "sys_isolator.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <string.h>

static esp_lcd_panel_handle_t s_panel = NULL;
static uint32_t s_nominalPclkHz = 12000000UL;
static uint32_t s_activePclkHz  = 12000000UL;
static const uint32_t kCalmPclkHz = 10000000UL; // ~25 Hz ultra-safe low-bandwidth PCLK

static SemaphoreHandle_t s_busMutex   = NULL;
static SemaphoreHandle_t s_flashMutex = NULL;

static int      s_calmRefCount     = 0;
static uint32_t s_calmActivations  = 0;
static uint32_t s_dmaResyncs       = 0;
static uint32_t s_shieldedNvsCount = 0;

static void ensure_mutexes(void) {
  if (!s_busMutex)   s_busMutex   = xSemaphoreCreateMutex();
  if (!s_flashMutex) s_flashMutex = xSemaphoreCreateRecursiveMutex();
}

void sys_iso_init(esp_lcd_panel_handle_t panel, uint32_t nominal_pclk_hz) {
  ensure_mutexes();
  if (s_busMutex) xSemaphoreTake(s_busMutex, portMAX_DELAY);
  s_panel         = panel;
  s_nominalPclkHz = (nominal_pclk_hz >= 10000000UL && nominal_pclk_hz <= 20000000UL)
                      ? nominal_pclk_hz : 12000000UL;
  s_activePclkHz  = s_nominalPclkHz;
  s_calmRefCount  = 0;
  if (s_busMutex) xSemaphoreGive(s_busMutex);
}

void sys_iso_detach_panel(void) {
  ensure_mutexes();
  if (s_busMutex) xSemaphoreTake(s_busMutex, pdMS_TO_TICKS(100));
  s_panel = NULL;
  s_calmRefCount = 0;
  if (s_busMutex) xSemaphoreGive(s_busMutex);
}

void sys_iso_pin_visual_core1(void) {
  // Elevate Core 1 LVGL/Touch task above Core 0 Radio/Storage workers (prio 1)
  vTaskPrioritySet(NULL, 4);
}

void sys_iso_resync_display(void) {
  ensure_mutexes();
  if (s_busMutex && xSemaphoreTake(s_busMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    if (s_panel) {
      esp_lcd_rgb_panel_restart(s_panel);
      s_dmaResyncs++;
    }
    xSemaphoreGive(s_busMutex);
  }
}

void sys_iso_acquire_bus_calm(void) {
  ensure_mutexes();
  bool needWaitLatch = false;
  if (s_busMutex && xSemaphoreTake(s_busMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
    s_calmRefCount++;
    if (s_calmRefCount == 1 && s_panel && s_nominalPclkHz > kCalmPclkHz) {
      if (esp_lcd_rgb_panel_set_pclk(s_panel, kCalmPclkHz) == ESP_OK) {
        s_activePclkHz = kCalmPclkHz;
        s_calmActivations++;
        needWaitLatch = true;
      }
    }
    xSemaphoreGive(s_busMutex);
  }
  // Allow 1 VSYNC period (~32 ms) for hardware PCLK down-shift to latch before burst!
  if (needWaitLatch) {
    vTaskDelay(pdMS_TO_TICKS(34));
  }
}

void sys_iso_release_bus_calm(void) {
  ensure_mutexes();
  if (s_busMutex && xSemaphoreTake(s_busMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
    if (s_calmRefCount > 0) s_calmRefCount--;
    if (s_calmRefCount == 0 && s_panel) {
      // Always re-lock DMA frame alignment first, then restore nominal PCLK cleanly on VSYNC!
      esp_lcd_rgb_panel_restart(s_panel);
      s_dmaResyncs++;
      if (s_activePclkHz != s_nominalPclkHz) {
        if (esp_lcd_rgb_panel_set_pclk(s_panel, s_nominalPclkHz) == ESP_OK) {
          s_activePclkHz = s_nominalPclkHz;
        }
      }
    }
    xSemaphoreGive(s_busMutex);
  }
}

void sys_iso_flash_begin(void) {
  ensure_mutexes();
  if (s_flashMutex) xSemaphoreTakeRecursive(s_flashMutex, portMAX_DELAY);
  sys_iso_acquire_bus_calm();
}

void sys_iso_flash_end(void) {
  ensure_mutexes();
  if (s_busMutex && xSemaphoreTake(s_busMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    s_shieldedNvsCount++;
    if (s_panel) {
      // Immediate post-Flash DMA VSYNC re-sync eliminates ANY 1-pixel horizontal drift!
      esp_lcd_rgb_panel_restart(s_panel);
      s_dmaResyncs++;
    }
    xSemaphoreGive(s_busMutex);
  }
  sys_iso_release_bus_calm();
  if (s_flashMutex) xSemaphoreGiveRecursive(s_flashMutex);
}

void sys_iso_get_stats(sys_iso_stats_t* out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  ensure_mutexes();
  if (s_busMutex && xSemaphoreTake(s_busMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    out->nominal_pclk_hz     = s_nominalPclkHz;
    out->active_pclk_hz      = s_activePclkHz;
    out->calm_activations    = s_calmActivations;
    out->dma_resyncs         = s_dmaResyncs;
    out->shielded_nvs_writes = s_shieldedNvsCount;
    out->calm_active         = (s_calmRefCount > 0);
    xSemaphoreGive(s_busMutex);
  }
}
