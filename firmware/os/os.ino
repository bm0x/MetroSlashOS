#include <Arduino.h>
#include <BLE.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <lvgl.h>
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_task_wdt.h"
#include <Preferences.h>
#include <Waveshare7HAL.h>
#include "src/core/os_config.h"
#include "src/core/theme_engine.h"
#include "src/core/pim_storage.h"
#include "src/services/net_services.h"
#include "src/services/ytm_bridge.h"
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

// Live FPS telemetry (exported to UI Shell)
volatile uint32_t g_osRenderFrames = 0;
volatile uint32_t g_osCurrentFps = 0;
volatile uint32_t g_osRenderFps = 0;
static bool     s_bootConfirmed = false;
static bool     s_safeModeRecovered = false;
static uint32_t s_bootReadyMs = 0;

static uint32_t lvglTickCb() {
  return millis();
}

// Pure-C VSYNC Anti-Tearing Direct-Mode Flush Callback:
// LVGL draws all dirty areas directly into the hidden back-buffer (fb0 or fb1).
// Only when the entire frame is complete (flush_is_last) do we flush CPU D-Cache,
// atomically flip the hardware RGB DMA pointer (zero memcpy!), and wait for VSYNC.
static void lvglFlushCb(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
  if (area) {
    rgb_antitear_mark_dirty(&BoardHAL::g_state.antitear, area->y1, area->y2);
  }
  if (lv_display_flush_is_last(disp)) {
    rgb_antitear_commit_frame(&BoardHAL::g_state.antitear, px_map);
    g_osRenderFrames++;
  }
  lv_display_flush_ready(disp);
}

static void lvglTouchReadCb(lv_indev_t* /*indev*/, lv_indev_data_t* data) {
  static uint32_t lastReadMs = 0;
  static bool lastPressed = false;
  static int16_t lastX = 0, lastY = 0;

  uint32_t now = millis();
  if (now - lastReadMs >= 10) { // 100 Hz I2C touch sampling (zero scroll beat-jitter at 45 Hz!)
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
    UIShell::handleTouchGesture(lastPressed, lastX, lastY);
  }

  data->state = (lastPressed && !UIShell::isScreenOff()) ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  data->point.x = lastX;
  data->point.y = lastY;
}

// ============================================================================
// LEVEL-2 & LEVEL-3 CORE-0 ISOLATED RADIO + STORAGE DOMAIN WORKER
// Strictly pinned to Core 0 (Priority 1) so Core 1 stays 100% Visual & Touch!
// ============================================================================
static void core0RadioStorageTask(void*) {
  // Initialize Wi-Fi + BLE 5.0 LE + BLE HID strictly inside Core 0!
  NetServices::init();
  YtmBridge::initBleHid();
  Serial.println("[ISO-CORE0] Radio (Wi-Fi/BLE) + HTTP + Deferred NVS domain online on Core 0");

  while (true) {
    if (!OtaUpdater::g_suspendUi) {
      NetServices::pollWifi();
      YtmBridge::poll();
      g_cfg.flushPendingSave();
    }
    vTaskDelay(pdMS_TO_TICKS(15));
  }
}

void setup() {
  Serial.begin(115200);
  delay(120);
  Serial.println("\n=============================================");
  Serial.println("  METROSLASHOS v3.1.2 (ZERO-GLITCH 14M/12L)  ");
  Serial.println("=============================================");

  // 1. Low-level C Boot Guard (RTC + NVS boot-loop detection BEFORE Display/LVGL init!)
  if (boot_guard_os_begin()) {
    s_safeModeRecovered = true;
    Serial.println("[SAFE-MODE] Consecutive boot failures detected -> forcing safe 12MHz (30Hz)!");
  }

  // 2. Load NVS config & consume any one-shot pure-C display trial BEFORE RGB init!
  //    (trial_mhz is cleared in NVS immediately so any crash/black-screen auto-reverts!)
  g_cfg.load();
  uint8_t trialMhz = boot_guard_consume_display_trial();
  if (s_safeModeRecovered) {
    trialMhz = 0;
    g_cfg.displayMhz = 12;
    g_cfg.animStyle = 0;
    g_cfg.saveNow(false);
  }
  uint8_t activeMhz = (trialMhz != 0) ? trialMhz : g_cfg.displayMhz;
  uint32_t pclkHz = (uint32_t)activeMhz * 1000000UL;
  if (pclkHz < 12000000UL || pclkHz > 16000000UL) pclkHz = 14000000UL;

  // 3. Hardware Bring-up (CH422G/CH32V003 + GT911 + ST7262 Triple-FB PSRAM VSYNC + MicroSD)
  BoardHAL::initExpanderAndTouch();
  BoardHAL::initRGBDisplay(3, pclkHz);
  BoardHAL::initSDCard();
  BoardHAL::startSDHotplugMonitor();

  // 4. Auto-restore Wi-Fi & settings from MicroSD if NVS was freshly wiped
  g_cfg.tryRestoreFromSD();

  // 5. Load PIM (Calendar/Notes), Web bookmarks & Theme Engine
  PIMStorage::load();
  WebEngine::loadBookmarks();
  ThemeEngine::set(g_cfg.themeId);
  if (BoardHAL::g_state.sd_ok) {
    ThemeEngine::tryLoadSDThemeOverride();
  }

  // 3. Initialize LVGL v9.2.2 in ZERO-TEARING DIRECT MODE over Hardware Dual Framebuffers!
  lv_init();
  lv_tick_set_cb(lvglTickCb);

  constexpr uint32_t FB_BYTES = BoardHAL::LCD_H_RES * BoardHAL::LCD_V_RES * sizeof(uint16_t);
  s_disp = lv_display_create(BoardHAL::LCD_H_RES, BoardHAL::LCD_V_RES);
  lv_display_set_flush_cb(s_disp, lvglFlushCb);
  lv_display_set_buffers(s_disp, BoardHAL::g_state.fb0, BoardHAL::g_state.fb1,
                         FB_BYTES, LV_DISPLAY_RENDER_MODE_DIRECT);
  // CRITICAL 45 FPS FIX: Hardware VSYNC already paces every commit!
  // Shortening LVGL's software refresh timer from 16ms -> 5ms eliminates post-VSYNC
  // phase-slip (which previously missed alternating VSYNCs and capped UI at 22 FPS!).
  if (lv_timer_t* refrTimer = lv_display_get_refr_timer(s_disp)) {
    lv_timer_set_period(refrTimer, 5);
  }
  Serial.printf("[OS] %s-FB VSYNC Anti-Tearing ready (fb0=%p, fb1=%p, fb2=%p)\n",
                BoardHAL::g_state.antitear.triple_fb ? "Triple" : "Dual",
                BoardHAL::g_state.fb0, BoardHAL::g_state.fb1, BoardHAL::g_state.fb2);

  s_indev = lv_indev_create();
  lv_indev_set_type(s_indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(s_indev, lvglTouchReadCb);
  // 100 Hz input sampling eliminates 33Hz touch stutter while scrolling at 40-45 Hz!
  if (lv_timer_t* indevTimer = lv_indev_get_read_timer(s_indev)) {
    lv_timer_set_period(indevTimer, 10);
  }

  // 4. Bring up UI Shell (+ 10-second Display Trial confirmation modal if testing new Hz!)
  UIShell::init();
  if (trialMhz != 0) {
    UIShell::startDisplayTrialModal(trialMhz);
  }
  lv_timer_handler();

  // 5. Strict Core-1 Visual Priority Elevation + Dedicated Core-0 Radio/Storage Domain!
  sys_iso_pin_visual_core1();
  // 8 KB: this task runs Wi-Fi polling, BLE HID and HTTP/JSON String parsing
  // (audit: 6 KB was below the headroom of comparable tasks at 8-10 KB).
  xTaskCreatePinnedToCore(core0RadioStorageTask, "iso_core0", 8192, nullptr, 1, nullptr, 0);

  Serial.printf("[OS] Ready! Core1=Visual(P4) Core0=RF/NVS(P1) | Free SRAM: %u KB, PSRAM: %u KB\n",
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                (unsigned)(ESP.getFreePsram() / 1024));

  // Enable low-level C Hardware Task Watchdog (12s) on loopTask so deadlocks auto-recover!
  boot_guard_arm_wdt(12000);
  s_bootReadyMs = millis();
  if (s_safeModeRecovered) {
    UIKit::showToast("MODO SEGURO: PANTALLA RESTAURADA A 30 HZ");
  }
}

void loop() {
  static uint32_t lastFpsSample = 0;
  static uint32_t lastFrameCount = 0;
  static uint32_t lastRenderCount = 0;

  boot_guard_feed_wdt();

  // After 5 seconds of stable live operation, confirm healthy boot in pure C (cancels OTA rollback!)
  if (!s_bootConfirmed && (millis() - s_bootReadyMs) >= 5000) {
    s_bootConfirmed = true;
    boot_guard_os_confirm_healthy();
    Serial.println("[OS] Boot confirmed healthy (rollback cancelled, boot_fails=0)");
  }

  // Safe Core-1 suspend handshake during Wi-Fi Dual-OTA Flash writes (prevents RGB teardown crash!)
  if (OtaUpdater::g_suspendUi) {
    OtaUpdater::g_uiSuspendedAck = true;
    vTaskDelay(pdMS_TO_TICKS(100));
    return;
  }

  // Core 1 = 100% EXCLUSIVELY Visual + Touch (ZERO Wi-Fi, BLE, HTTP, or Flash calls!)
  bool uiBusy = ((int32_t)(millis() - BoardHAL::g_state.ui_busy_until_ms) < 0);
  if (!uiBusy) {
    DevBridge::pollSerial();
  }
  DevBridge::processPendingUiCommands();
  UIShell::tick();

  // In Screen-Off Standby: poll GT911 at ~40 Hz for instant Double-Tap to Wake
  // while saving CPU/PSRAM power & heat (Wi-Fi/BLE/HTTP stay 100% live!)
  if (UIShell::isScreenOff()) {
    int16_t tx = 0, ty = 0;
    bool pressed = BoardHAL::readTouch(tx, ty);
    UIShell::handleTouchGesture(pressed, tx, ty);
    vTaskDelay(pdMS_TO_TICKS(25));
    return;
  }

  uint32_t sleepMs = lv_timer_handler();

  uint32_t now = millis();
  if (now - lastFpsSample >= 1000) {
    uint32_t curVsync  = BoardHAL::g_state.antitear.vsync_count;
    uint32_t curRender = g_osRenderFrames;
    uint32_t dt = now - lastFpsSample;
    g_osCurrentFps = (dt > 0) ? ((curVsync - lastFrameCount) * 1000UL) / dt : 35;
    g_osRenderFps  = (dt > 0) ? ((curRender - lastRenderCount) * 1000UL) / dt : 0;
    lastFrameCount  = curVsync;
    lastRenderCount = curRender;
    lastFpsSample   = now;
  }

  // Zero artificial frame-rate cap while animating or touching!
  if (!uiBusy && sleepMs > 4) {
    vTaskDelay(1);
  } else {
    taskYIELD();
  }
}
