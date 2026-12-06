#include <Arduino.h>
#include <BLE.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <lvgl.h>
#include "esp_heap_caps.h"
#include <Waveshare7HAL.h>
#include "src/core/os_config.h"
#include "src/core/theme_engine.h"
#include "src/core/pim_storage.h"
#include "src/services/net_services.h"
#include "src/services/web_engine.h"
#include "src/ui/ui_shell.h"

// ============================================================================
// NOTHING // METRO OS v1.1 — 30+ FPS Optimized Entry (Waveshare ESP32-S3-7")
// ============================================================================
// Performance optimizations:
//  1. LVGL partial draw buffer placed in FAST internal SRAM (zero PSRAM read contention)
//  2. ST7262 RGB PCLK at 18 MHz (~44 Hz refresh) with SRAM bounce buffers
//  3. GT911 touch I2C sampled at 50 Hz (every 20 ms) with cached last state
//  4. Wi-Fi/BLE work pinned to Core 0 / rate-limited so Core 1 stays 100% LVGL
// ============================================================================

static lv_display_t* s_disp = nullptr;
static lv_indev_t*   s_indev = nullptr;
static uint8_t*      s_drawBuf = nullptr;

// Live FPS telemetry (exported to UI Shell)
volatile uint32_t g_osRenderFrames = 0;
volatile uint32_t g_osCurrentFps = 0;

static uint32_t lvglTickCb() {
  return millis();
}

static void lvglFlushCb(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
  esp_lcd_panel_draw_bitmap(BoardHAL::g_state.panel,
                            area->x1, area->y1,
                            area->x2 + 1, area->y2 + 1,
                            px_map);
  if (lv_display_flush_is_last(disp)) {
    g_osRenderFrames++;
  }
  lv_display_flush_ready(disp);
}

static void lvglTouchReadCb(lv_indev_t* /*indev*/, lv_indev_data_t* data) {
  static uint32_t lastReadMs = 0;
  static bool lastPressed = false;
  static int16_t lastX = 0, lastY = 0;

  uint32_t now = millis();
  if (now - lastReadMs >= 20) { // 50 Hz I2C touch sampling
    lastReadMs = now;
    int16_t tx = 0, ty = 0;
    if (BoardHAL::readTouch(tx, ty)) {
      BoardHAL::markUiBusy(350);
      lastPressed = true;
      lastX = tx;
      lastY = ty;
    } else {
      lastPressed = false;
    }
  }

  data->state = lastPressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  data->point.x = lastX;
  data->point.y = lastY;
}

void setup() {
  Serial.begin(115200);
  delay(120);
  Serial.println("\n=============================================");
  Serial.println("  NOTHING // METRO OS v1.6.1 (STABLE · -O2) ");
  Serial.println("=============================================");

  // 1. Hardware Bring-up (CH422G/CH32V003 + GT911 + ST7262 800x480 @ 16MHz + MicroSD)
  BoardHAL::initExpanderAndTouch();
  BoardHAL::initRGBDisplay(1, 16000000);
  BoardHAL::initSDCard();
  BoardHAL::startSDHotplugMonitor();

  // 2. Load persistent OS configuration (NVS), PIM (Calendar/Notes), & Web bookmarks
  g_cfg.load();
  PIMStorage::load();
  WebEngine::loadBookmarks();
  ThemeEngine::set(g_cfg.themeId);
  if (BoardHAL::g_state.sd_ok) {
    ThemeEngine::tryLoadSDThemeOverride();
  }

  // 3. Initialize LVGL v9.2.2 with FAST INTERNAL SRAM partial buffer (~62.5 KB)
  lv_init();
  lv_tick_set_cb(lvglTickCb);

  constexpr uint32_t BUF_LINES = 32; // 800 * 32 * 2 = 51.2 KB in internal SRAM (paired with 16-line RGB bounce buffers)
  constexpr uint32_t BUF_BYTES = BoardHAL::LCD_H_RES * BUF_LINES * sizeof(uint16_t);
  s_drawBuf = (uint8_t*)heap_caps_malloc(BUF_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!s_drawBuf) {
    Serial.println("[OS] Fallback: allocating LVGL draw buffer in PSRAM");
    s_drawBuf = (uint8_t*)heap_caps_malloc(BUF_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  } else {
    Serial.printf("[OS] Fast Internal SRAM LVGL draw buffer ready (%u bytes)\n", (unsigned)BUF_BYTES);
  }

  s_disp = lv_display_create(BoardHAL::LCD_H_RES, BoardHAL::LCD_V_RES);
  lv_display_set_flush_cb(s_disp, lvglFlushCb);
  lv_display_set_buffers(s_disp, s_drawBuf, nullptr, BUF_BYTES, LV_DISPLAY_RENDER_MODE_PARTIAL);

  s_indev = lv_indev_create();
  lv_indev_set_type(s_indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(s_indev, lvglTouchReadCb);

  // 4. Bring up UI Shell
  UIShell::init();
  lv_timer_handler();

  // 5. Initialize Wi-Fi + BLE 5.0 LE services
  NetServices::init();

  Serial.printf("[OS] Ready! Free Internal SRAM: %u KB, Free PSRAM: %u KB\n",
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                (unsigned)(ESP.getFreePsram() / 1024));
}

void loop() {
  static uint32_t lastFpsSample = 0;
  static uint32_t lastFrameCount = 0;

  NetServices::pollWifi();
  UIShell::tick();

  uint32_t sleepMs = lv_timer_handler();

  uint32_t now = millis();
  if (now - lastFpsSample >= 1000) {
    uint32_t frames = g_osRenderFrames;
    g_osCurrentFps = frames - lastFrameCount;
    lastFrameCount = frames;
    lastFpsSample = now;
  }

  // Yield briefly without artificial frame-rate cap
  if (sleepMs > 2) {
    vTaskDelay(1);
  } else {
    taskYIELD();
  }
}
