#include "ui_shell.h"
#include "ui_kit.h"
#include "app_interface.h"
#include "../fonts/fonts.h"
#include "../core/os_config.h"
#include "../core/theme_engine.h"
#include "../core/pim_storage.h"
#include "../services/net_services.h"
#include "../services/web_engine.h"
#include "../services/notif_center.h"
#include "../services/ota_updater.h"
#include <Waveshare7HAL.h>

extern volatile uint32_t g_osCurrentFps;

// ============================================================================
// NOTHING // METRO OS v1.9 — PURE-C 39.5 FPS COMPOSITOR SHELL
//  - Pure-C Hardware VSYNC Screen Transitions (Zero LVGL Animation Lag!)
//  - iPhone-Style Edge Gestures: Top-Down Drawer, Left-Right Back, Bottom-Up Home
//  - Live Phone Notification Center (BLE GATT 0xFFF0 + HTTP Webhook) & Replies
// ============================================================================

namespace UIShell {

static lv_obj_t* s_root = nullptr;
static lv_obj_t* s_statusBar = nullptr;
static lv_obj_t* s_content = nullptr;
static lv_obj_t* s_actionDrawer = nullptr;
static lv_obj_t* s_lockOverlay = nullptr;
static lv_obj_t* s_lockClockLbl = nullptr;
static lv_obj_t* s_lockDateLbl = nullptr;
static lv_obj_t* s_homePill = nullptr;
static lv_obj_t* s_bootOverlay = nullptr;

// Status bar labels
static lv_obj_t* s_sbClock = nullptr;
static lv_obj_t* s_sbThemeTag = nullptr;
static lv_obj_t* s_sbNotif = nullptr;
static lv_obj_t* s_sbWifi = nullptr;
static lv_obj_t* s_sbBle = nullptr;
static lv_obj_t* s_sbSd = nullptr;

// Active app lifecycle + Back stack
static Page        s_currentPage = Page::BOOT;
static SettingsTab s_settingsTab = SettingsTab::WIFI;
static Page        s_prevPage = Page::START_TILES;
static SettingsTab s_prevTab = SettingsTab::WIFI;
static IApp*       s_activeApp = nullptr;

// Bootscreen state
static lv_obj_t* s_bootBar = nullptr;
static lv_obj_t* s_bootStepLbl = nullptr;
static lv_obj_t* s_bootPctLbl = nullptr;
static int       s_bootProgress = 0;
static bool      s_bootFinished = false;
static bool      s_autoThemeApplied = false;

// Power & Lock Screen State Machine (v2.0)
enum class PowerState : uint8_t {
  ACTIVE = 0,
  LOCK_SCREEN,
  SCREEN_OFF
};
static volatile PowerState s_powerState = PowerState::ACTIVE;
static uint32_t  s_lastActivityMs = 0;
static uint32_t  s_stateGuardUntilMs = 0;

// GT911 Double-Tap Wake & Status-Bar Double-Tap Lock detector
static bool      s_prevPressed = false;
static uint32_t  s_tapDownMs = 0;
static int16_t   s_tapDownX = 0;
static int16_t   s_tapDownY = 0;
static uint32_t  s_lastWakeTapMs = 0;
static int16_t   s_lastWakeTapX = 0;
static int16_t   s_lastWakeTapY = 0;
static uint32_t  s_lastTopTapMs = 0;

// 4-Way Smartphone Edge Gesture State
static bool      s_swipeTracking = false;
static bool      s_swipeConsumed = false;
static int16_t   s_swipeStartX = 0;
static int16_t   s_swipeStartY = 0;
static volatile bool s_pendingOpenDrawer = false;
static volatile bool s_pendingCloseDrawer = false;
static volatile bool s_pendingGestureBack = false;
static volatile bool s_pendingGestureHome = false;
static volatile bool s_pendingWakeLock = false;
static volatile bool s_pendingUnlock = false;
static volatile bool s_pendingLockOff = false;

static uint32_t  s_replyTargetId = 0;

// Pure-C 10-Second Safe Display Frequency Trial Modal (v2.3.0)
static uint8_t   s_trialMhz = 0;
static lv_obj_t* s_trialOverlay = nullptr;
static lv_obj_t* s_trialCountLbl = nullptr;
static uint32_t  s_trialDeadlineMs = 0;
static int       s_trialLastSec = -1;

// Full-Screen Recovery-Style Live Percentage OTA Console Overlay (v2.5.2)
static lv_obj_t* s_otaOverlay = nullptr;
static lv_obj_t* s_otaTitleLbl = nullptr;
static lv_obj_t* s_otaLogsLbl = nullptr;
static lv_obj_t* s_otaPctLbl = nullptr;
static lv_obj_t* s_otaBytesLbl = nullptr;
static lv_obj_t* s_otaStepLbl = nullptr;
static lv_obj_t* s_otaBar = nullptr;
static lv_obj_t* s_otaCloseBtn = nullptr;

static void syncOtaConsoleOverlay() {
  if (!OtaUpdater::g_consoleVisible) {
    if (s_otaOverlay) {
      lv_obj_delete(s_otaOverlay);
      s_otaOverlay = nullptr;
      s_otaTitleLbl = s_otaLogsLbl = s_otaPctLbl = s_otaBytesLbl = s_otaStepLbl = s_otaBar = s_otaCloseBtn = nullptr;
    }
    return;
  }

  const auto& th = ThemeEngine::current();
  if (!s_otaOverlay) {
    UIKit::closeModalAndKeyboard();
    s_otaOverlay = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_otaOverlay, 800, 480);
    lv_obj_set_pos(s_otaOverlay, 0, 0);
    UIKit::styleFlatBox(s_otaOverlay, 0x000000, 0x000000, 0);
    lv_obj_set_style_pad_all(s_otaOverlay, 24, 0);
    lv_obj_remove_flag(s_otaOverlay, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* brand = lv_label_create(s_otaOverlay);
    lv_label_set_text(brand, "METROSLASHOS");
    lv_obj_set_style_text_font(brand, &font_doto_28, 0);
    lv_obj_set_style_text_color(brand, UIKit::C(0xFFFFFF), 0);
    lv_obj_align(brand, LV_ALIGN_TOP_LEFT, 0, 0);

    s_otaTitleLbl = lv_label_create(s_otaOverlay);
    lv_label_set_text(s_otaTitleLbl, "OTA WI-FI FLASHER");
    lv_obj_set_style_text_font(s_otaTitleLbl, &font_doto_28, 0);
    lv_obj_set_style_text_color(s_otaTitleLbl, UIKit::C(th.accent), 0);
    lv_obj_align(s_otaTitleLbl, LV_ALIGN_TOP_RIGHT, 0, 0);

    lv_obj_t* div = lv_obj_create(s_otaOverlay);
    lv_obj_set_size(div, 752, 2);
    lv_obj_align(div, LV_ALIGN_TOP_MID, 0, 38);
    UIKit::styleFlatBox(div, th.accent, th.accent, 0);

    // Terminal console card (matches Recovery MicroSD Flasher aesthetics!)
    lv_obj_t* term = lv_obj_create(s_otaOverlay);
    lv_obj_set_size(term, 752, 206);
    lv_obj_align(term, LV_ALIGN_TOP_MID, 0, 54);
    UIKit::styleFlatBox(term, 0x101010, 0x343434, 2);
    lv_obj_set_style_pad_all(term, 14, 0);
    lv_obj_remove_flag(term, LV_OBJ_FLAG_SCROLLABLE);

    s_otaLogsLbl = lv_label_create(term);
    lv_label_set_text(s_otaLogsLbl, "[SYS] INICIANDO ACTUALIZACION WI-FI...");
    lv_obj_set_width(s_otaLogsLbl, 720);
    lv_obj_set_style_text_font(s_otaLogsLbl, &font_sm_14, 0);
    lv_obj_set_style_text_color(s_otaLogsLbl, UIKit::C(0xE0E0E0), 0);
    lv_obj_set_style_text_line_space(s_otaLogsLbl, 6, 0);

    // Huge live percentage + live KB transferred
    s_otaPctLbl = lv_label_create(s_otaOverlay);
    lv_label_set_text(s_otaPctLbl, "0%");
    lv_obj_set_style_text_font(s_otaPctLbl, &font_doto_48, 0);
    lv_obj_set_style_text_color(s_otaPctLbl, UIKit::C(th.accent), 0);
    lv_obj_align(s_otaPctLbl, LV_ALIGN_BOTTOM_LEFT, 0, -92);

    s_otaBytesLbl = lv_label_create(s_otaOverlay);
    lv_label_set_text(s_otaBytesLbl, "0 / 0 KB");
    lv_obj_set_style_text_font(s_otaBytesLbl, &font_sm_14, 0);
    lv_obj_set_style_text_color(s_otaBytesLbl, UIKit::C(0xAAAAAA), 0);
    lv_obj_align(s_otaBytesLbl, LV_ALIGN_BOTTOM_RIGHT, 0, -104);

    // Full-width Nothing-Red progress bar (identical to Recovery SD Flasher!)
    s_otaBar = lv_bar_create(s_otaOverlay);
    lv_obj_set_size(s_otaBar, 752, 22);
    lv_obj_align(s_otaBar, LV_ALIGN_BOTTOM_MID, 0, -56);
    lv_bar_set_range(s_otaBar, 0, 100);
    lv_bar_set_value(s_otaBar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_otaBar, UIKit::C(0x1C1C1C), LV_PART_MAIN);
    lv_obj_set_style_border_color(s_otaBar, UIKit::C(0x444444), LV_PART_MAIN);
    lv_obj_set_style_border_width(s_otaBar, 1, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_otaBar, UIKit::C(th.accent), LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_otaBar, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(s_otaBar, 0, LV_PART_INDICATOR);

    s_otaStepLbl = lv_label_create(s_otaOverlay);
    lv_label_set_text(s_otaStepLbl, "PREPARANDO...");
    lv_obj_set_style_text_font(s_otaStepLbl, &font_sm_14, 0);
    lv_obj_set_style_text_color(s_otaStepLbl, UIKit::C(0xFFFFFF), 0);
    lv_obj_align(s_otaStepLbl, LV_ALIGN_BOTTOM_LEFT, 0, -20);

    s_otaCloseBtn = lv_btn_create(s_otaOverlay);
    lv_obj_set_size(s_otaCloseBtn, 180, 36);
    lv_obj_align(s_otaCloseBtn, LV_ALIGN_BOTTOM_RIGHT, 0, -8);
    UIKit::styleFlatBox(s_otaCloseBtn, th.accent, th.accent, 2);
    lv_obj_t* cl = lv_label_create(s_otaCloseBtn);
    lv_label_set_text(cl, "VOLVER A AJUSTES");
    lv_obj_set_style_text_font(cl, &font_sm_12, 0);
    lv_obj_set_style_text_color(cl, UIKit::C(0xFFFFFF), 0);
    lv_obj_center(cl);
    lv_obj_add_flag(s_otaCloseBtn, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_otaCloseBtn, [](lv_event_t*) {
      OtaUpdater::consoleClose();
    }, LV_EVENT_CLICKED, nullptr);
  }

  if (!OtaUpdater::g_consoleDirty) return;
  OtaUpdater::g_consoleDirty = false;

  String title, step, allLogs;
  int pct = 0;
  size_t curB = 0, totB = 0;
  bool canClose = false;
  OtaUpdater::ensureMutex();
  if (xSemaphoreTake(OtaUpdater::g_statusMutex, pdMS_TO_TICKS(30)) == pdTRUE) {
    title = OtaUpdater::g_consoleTitle;
    step = OtaUpdater::g_consoleStep;
    pct = OtaUpdater::g_consolePct;
    curB = OtaUpdater::g_consoleBytes;
    totB = OtaUpdater::g_consoleTotal;
    canClose = OtaUpdater::g_consoleCanClose;
    for (int i = 0; i < OtaUpdater::g_consoleLogCount; i++) {
      if (i > 0) allLogs += "\n";
      allLogs += OtaUpdater::g_consoleLogs[i];
    }
    xSemaphoreGive(OtaUpdater::g_statusMutex);
  }

  if (s_otaTitleLbl) lv_label_set_text(s_otaTitleLbl, title.c_str());
  if (s_otaLogsLbl && allLogs.length() > 0) lv_label_set_text(s_otaLogsLbl, allLogs.c_str());
  if (s_otaBar) lv_bar_set_value(s_otaBar, pct, LV_ANIM_OFF);
  if (s_otaPctLbl) {
    char pb[16]; snprintf(pb, sizeof(pb), "%d%%", pct);
    lv_label_set_text(s_otaPctLbl, pb);
  }
  if (s_otaBytesLbl) {
    char bb[48];
    if (totB > 0) snprintf(bb, sizeof(bb), "%u / %u KB", (unsigned)(curB / 1024), (unsigned)(totB / 1024));
    else          snprintf(bb, sizeof(bb), "%u KB", (unsigned)(curB / 1024));
    lv_label_set_text(s_otaBytesLbl, bb);
  }
  if (s_otaStepLbl) lv_label_set_text(s_otaStepLbl, step.c_str());
  if (s_otaCloseBtn) {
    if (canClose) lv_obj_remove_flag(s_otaCloseBtn, LV_OBJ_FLAG_HIDDEN);
    else          lv_obj_add_flag(s_otaCloseBtn, LV_OBJ_FLAG_HIDDEN);
  }
}

static void showDisplayTrialModalNow() {
  if (s_trialMhz == 0 || s_trialOverlay) return;
  const auto& th = ThemeEngine::current();
  int hz = (s_trialMhz == 18) ? 45 : ((s_trialMhz == 16) ? 40 : ((s_trialMhz == 14) ? 35 : 30));

  s_trialOverlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_trialOverlay, 800, 480);
  lv_obj_set_pos(s_trialOverlay, 0, 0);
  lv_obj_set_style_bg_color(s_trialOverlay, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(s_trialOverlay, LV_OPA_80, 0);
  lv_obj_set_style_border_width(s_trialOverlay, 0, 0);
  lv_obj_remove_flag(s_trialOverlay, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* card = lv_obj_create(s_trialOverlay);
  lv_obj_set_size(card, 560, 236);
  lv_obj_center(card);
  UIKit::styleFlatBox(card, th.surface, th.accent, 2);
  lv_obj_set_style_border_width(card, 2, 0);
  lv_obj_set_style_pad_all(card, 20, 0);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

  char titleBuf[64];
  snprintf(titleBuf, sizeof(titleBuf), "PRUEBA DE PANTALLA · %d HZ (%u MHZ)", hz, (unsigned)s_trialMhz);
  lv_obj_t* lt = lv_label_create(card);
  lv_label_set_text(lt, titleBuf);
  lv_obj_set_style_text_font(lt, &font_sg_20, 0);
  lv_obj_set_style_text_color(lt, UIKit::C(th.text), 0);
  lv_obj_align(lt, LV_ALIGN_TOP_LEFT, 0, 0);

  lv_obj_t* ls = lv_label_create(card);
  lv_label_set_text(ls, BoardHAL::g_state.antitear.triple_fb
                        ? "TRIPLE-FB PSRAM ACTIVO · ¿LA IMAGEN SE VE NITIDA Y ESTABLE?"
                        : "DUAL-FB PSRAM ACTIVO · ¿LA IMAGEN SE VE NITIDA Y ESTABLE?");
  lv_obj_set_style_text_font(ls, &font_sm_12, 0);
  lv_obj_set_style_text_color(ls, UIKit::C(th.muted), 0);
  lv_obj_align(ls, LV_ALIGN_TOP_LEFT, 0, 34);

  s_trialCountLbl = lv_label_create(card);
  lv_label_set_text(s_trialCountLbl, "REVIRTIENDO AUTOMATICAMENTE EN 10s...");
  lv_obj_set_style_text_font(s_trialCountLbl, &font_sg_16, 0);
  lv_obj_set_style_text_color(s_trialCountLbl, UIKit::C(th.accent), 0);
  lv_obj_align(s_trialCountLbl, LV_ALIGN_TOP_LEFT, 0, 74);

  lv_obj_t* btnOk = lv_btn_create(card);
  lv_obj_set_size(btnOk, 250, 56);
  lv_obj_align(btnOk, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  UIKit::styleFlatBox(btnOk, th.accent, th.accent, 2);
  lv_obj_t* okL = lv_label_create(btnOk);
  lv_label_set_text(okL, "CONFIRMAR Y GUARDAR");
  lv_obj_set_style_text_font(okL, &font_sm_14, 0);
  lv_obj_set_style_text_color(okL, UIKit::C(0xFFFFFF), 0);
  lv_obj_center(okL);
  lv_obj_add_event_cb(btnOk, [](lv_event_t*) {
    g_cfg.displayMhz = s_trialMhz;
    g_cfg.save();
    s_trialMhz = 0;
    if (s_trialOverlay) {
      lv_obj_delete(s_trialOverlay);
      s_trialOverlay = nullptr;
      s_trialCountLbl = nullptr;
    }
    UIKit::showToast("FRECUENCIA DE PANTALLA GUARDADA!");
  }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* btnRev = lv_btn_create(card);
  lv_obj_set_size(btnRev, 250, 56);
  lv_obj_align(btnRev, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
  UIKit::styleFlatBox(btnRev, th.surface2, th.border, 2);
  lv_obj_t* revL = lv_label_create(btnRev);
  lv_label_set_text(revL, "REVERTIR AHORA");
  lv_obj_set_style_text_font(revL, &font_sm_14, 0);
  lv_obj_set_style_text_color(revL, UIKit::C(th.text), 0);
  lv_obj_center(revL);
  lv_obj_add_event_cb(btnRev, [](lv_event_t*) {
    UIKit::systemReboot();
  }, LV_EVENT_CLICKED, nullptr);

  s_trialDeadlineMs = millis() + 10000UL;
  s_trialLastSec = 10;
}

void startDisplayTrialModal(uint8_t trialMhz) {
  s_trialMhz = trialMhz;
  if (s_bootFinished) {
    showDisplayTrialModalNow();
  }
}

bool isScreenOff() {
  return (s_powerState == PowerState::SCREEN_OFF);
}

static void buildLockScreen();
static void dismissLockScreen(bool animated = true);

static void resetTouchGesturesAndGuard(uint32_t guardMs = 700) {
  s_swipeTracking = false;
  s_swipeConsumed = true;
  s_lastTopTapMs = 0;
  s_lastWakeTapMs = 0;
  s_pendingOpenDrawer = false;
  s_pendingCloseDrawer = false;
  s_pendingGestureBack = false;
  s_pendingGestureHome = false;
  s_pendingWakeLock = false;
  s_pendingUnlock = false;
  s_pendingLockOff = false;
  s_stateGuardUntilMs = millis() + guardMs;
}

void lockScreen(bool turnOffBacklight) {
  if (!s_bootFinished) return;
  if ((int32_t)(millis() - s_stateGuardUntilMs) < 0 && s_powerState == PowerState::ACTIVE) return;
  resetTouchGesturesAndGuard(650);
  UIKit::closeModalAndKeyboard();
  if (s_actionDrawer) {
    lv_obj_delete(s_actionDrawer);
    s_actionDrawer = nullptr;
  }
  if (!s_lockOverlay) {
    buildLockScreen();
    lv_refr_now(nullptr);
  }
  s_lastActivityMs = millis();
  if (turnOffBacklight) {
    s_powerState = PowerState::SCREEN_OFF;
    BoardHAL::setBacklight(false);
    Serial.println("[PWR] Screen OFF (Standby · GT911 Double-Tap Wake active)");
  } else {
    s_powerState = PowerState::LOCK_SCREEN;
    BoardHAL::setBacklight(true);
    Serial.println("[PWR] Lock Screen active");
  }
}

void wakeToLockScreen() {
  if (!s_bootFinished) return;
  resetTouchGesturesAndGuard(500);
  if (!s_lockOverlay) {
    buildLockScreen();
  }
  s_powerState = PowerState::LOCK_SCREEN;
  s_lastActivityMs = millis();
  lv_obj_invalidate(lv_layer_top());
  lv_refr_now(nullptr);
  BoardHAL::setBacklight(true);
  Serial.println("[PWR] Woke to Nothing-Metro Lock Screen");
}

static inline uint16_t hexToRgb565(uint32_t hex) {
  uint8_t r = (uint8_t)((hex >> 16) & 0xFF);
  uint8_t g = (uint8_t)((hex >> 8) & 0xFF);
  uint8_t b = (uint8_t)(hex & 0xFF);
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static void updateHomePillVisibility() {
  if (!s_homePill) return;
  bool show = (s_bootFinished && s_currentPage != Page::START_TILES && !s_actionDrawer && !s_lockOverlay);
  if (show) lv_obj_remove_flag(s_homePill, LV_OBJ_FLAG_HIDDEN);
  else      lv_obj_add_flag(s_homePill, LV_OBJ_FLAG_HIDDEN);
}

static void updateStatusNotifBadge() {
  if (!s_sbNotif) return;
  const auto& th = ThemeEngine::current();
  int unread = NotifCenter::unreadCount();
  if (unread > 0) {
    char nb[16];
    snprintf(nb, sizeof(nb), "MSG %d", unread);
    lv_label_set_text(s_sbNotif, nb);
    lv_obj_set_style_text_color(s_sbNotif, UIKit::C(th.accent), 0);
  } else {
    lv_label_set_text(s_sbNotif, "");
  }
}

void handleTouchGesture(bool pressed, int16_t x, int16_t y) {
  if (!s_bootFinished) return;
  uint32_t now = millis();

  // During post-transition guard window, ignore residual finger lift/bounce!
  if ((int32_t)(now - s_stateGuardUntilMs) < 0) {
    if (!pressed) {
      s_prevPressed = false;
      s_swipeTracking = false;
      s_swipeConsumed = false;
    } else {
      s_prevPressed = true;
    }
    return;
  }

  // ---- STATE 1: SCREEN OFF -> GT911 DOUBLE-TAP TO WAKE ----
  if (s_powerState == PowerState::SCREEN_OFF) {
    if (pressed && !s_prevPressed) {
      s_tapDownMs = now;
      s_tapDownX = x;
      s_tapDownY = y;
    } else if (!pressed && s_prevPressed) {
      if (g_cfg.doubleTapWake && (now - s_tapDownMs <= 340)) {
        int16_t dx = s_tapDownX - s_lastWakeTapX; if (dx < 0) dx = -dx;
        int16_t dy = s_tapDownY - s_lastWakeTapY; if (dy < 0) dy = -dy;
        if (s_lastWakeTapMs > 0 && (now - s_lastWakeTapMs <= 460) && dx < 95 && dy < 95) {
          s_lastWakeTapMs = 0;
          s_pendingWakeLock = true;
        } else {
          s_lastWakeTapMs = now;
          s_lastWakeTapX = s_tapDownX;
          s_lastWakeTapY = s_tapDownY;
        }
      }
    }
    s_prevPressed = pressed;
    return;
  }

  if (pressed) s_lastActivityMs = now;

  // ---- STATE 2: LOCK SCREEN -> SWIPE UP FROM ANYWHERE TO UNLOCK ----
  if (s_powerState == PowerState::LOCK_SCREEN) {
    if (pressed) {
      if (!s_swipeTracking) {
        s_swipeTracking = true;
        s_swipeConsumed = false;
        s_swipeStartX = x;
        s_swipeStartY = y;
      } else if (!s_swipeConsumed) {
        int16_t dx = x - s_swipeStartX; int16_t adx = dx < 0 ? -dx : dx;
        int16_t dy = y - s_swipeStartY; int16_t ady = dy < 0 ? -dy : dy;
        if (dy <= -42 && ady > adx) {
          s_swipeConsumed = true;
          s_pendingUnlock = true;
        }
      }
    } else {
      s_swipeTracking = false;
      s_swipeConsumed = false;
    }
    s_prevPressed = pressed;
    return;
  }

  // ---- STATE 3: ACTIVE -> DOUBLE-TAP STATUS BAR TO LOCK + 4-WAY EDGE GESTURES ----
  if (pressed && !s_prevPressed) {
    s_tapDownMs = now;
    s_tapDownX = x;
    s_tapDownY = y;
  } else if (!pressed && s_prevPressed) {
    // Double-tap on Status Bar (right of brand logo, y <= 38) -> Instant Screen Lock!
    if (!s_actionDrawer && s_tapDownY <= 38 && s_tapDownX >= 220 && (now - s_tapDownMs <= 280)) {
      if (s_lastTopTapMs > 0 && (now - s_lastTopTapMs <= 420)) {
        s_lastTopTapMs = 0;
        s_pendingLockOff = true;
      } else {
        s_lastTopTapMs = now;
      }
    }
  }
  s_prevPressed = pressed;

  if (pressed) {
    if (!s_swipeTracking) {
      s_swipeTracking = true;
      s_swipeConsumed = false;
      s_swipeStartX = x;
      s_swipeStartY = y;
    } else if (!s_swipeConsumed) {
      int16_t dx = x - s_swipeStartX;
      int16_t dy = y - s_swipeStartY;
      int16_t adx = dx < 0 ? -dx : dx;
      int16_t ady = dy < 0 ? -dy : dy;

      // 1. Top Edge Swipe DOWN -> Pull open Action Drawer + Notifications
      if (!s_actionDrawer && s_swipeStartY <= 56 && dy >= 34 && dy > adx) {
        s_swipeConsumed = true;
        s_pendingOpenDrawer = true;
      }
      // 2. Action Drawer Swipe UP -> Retract Action Drawer
      else if (s_actionDrawer && dy <= -42 && ady > adx) {
        s_swipeConsumed = true;
        s_pendingCloseDrawer = true;
      }
      // 3. iPhone Bottom Edge Swipe UP -> Return straight to Home!
      else if (!s_actionDrawer && s_currentPage != Page::START_TILES &&
               s_swipeStartY >= 426 && dy <= -42 && ady > adx) {
        s_swipeConsumed = true;
        s_pendingGestureHome = true;
      }
      // 4. iPhone Left Edge Swipe RIGHT -> Navigate Back!
      else if (!s_actionDrawer && s_swipeStartX <= 42 && dx >= 50 && dx > ady) {
        s_swipeConsumed = true;
        s_pendingGestureBack = true;
      }
    }
  } else {
    s_swipeTracking = false;
    s_swipeConsumed = false;
  }
}

// ============================================================================
// Pure-C Hardware VSYNC Transition Runner (Zero LVGL Animation Overhead!)
// ============================================================================
template <typename BuildFn>
static void runCompositedTransition(rgb_trans_type_t transType, int frames, BuildFn&& applyUiChange) {
  auto& at = BoardHAL::g_state.antitear;
  bool canComposite = (BoardHAL::g_state.antitear_ok && transType != RGB_TRANS_NONE);

  if (!canComposite) {
    applyUiChange();
    return;
  }

  BoardHAL::markUiBusy(400);

  // 1. Snapshot currently displayed screen directly from PSRAM front-buffer (~4 ms)
  rgb_transition_capture_old(&at);

  // 2. Apply LVGL widget tree changes and render ONCE silently into hidden back-buffer
  rgb_antitear_set_capture_mode(&at, true);
  applyUiChange();
  lv_obj_invalidate(lv_screen_active());
  lv_obj_invalidate(lv_layer_top());
  lv_refr_now(nullptr);
  rgb_antitear_set_capture_mode(&at, false);

  if (at.captured_fb) {
    rgb_transition_capture_new(&at, at.captured_fb);
    uint16_t acc565 = hexToRgb565(ThemeEngine::current().accent);
    // 3. Play locked 39.5 FPS pure-C scanline compositor animation!
    rgb_transition_play(&at, transType, 36, acc565, frames);
  }
}

static void toggleActionDrawer(bool animated = true);

static void openNotifReplyModal(uint32_t notifId, const String& sender, const String& preview) {
  s_replyTargetId = notifId;
  const auto& th = ThemeEngine::current();

  lv_obj_t* overlay = UIKit::createModalContainer(208, true);
  lv_obj_t* card = lv_obj_create(overlay);
  lv_obj_set_size(card, 772, 184);
  lv_obj_center(card);
  UIKit::styleFlatBox(card, th.surface, th.accent, 2);
  lv_obj_set_style_pad_all(card, 12, 0);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* ttl = lv_label_create(card);
  String t = "RESPONDER A: " + sender;
  lv_label_set_text(ttl, t.c_str());
  lv_obj_set_style_text_font(ttl, &font_sg_16, 0);
  lv_obj_set_style_text_color(ttl, UIKit::C(th.accent), 0);

  lv_obj_t* pv = lv_label_create(card);
  lv_label_set_text(pv, preview.c_str());
  lv_obj_set_width(pv, 742);
  lv_label_set_long_mode(pv, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_font(pv, &font_sm_12, 0);
  lv_obj_set_style_text_color(pv, UIKit::C(th.muted), 0);
  lv_obj_align(pv, LV_ALIGN_TOP_LEFT, 0, 22);

  lv_obj_t* ta = lv_textarea_create(card);
  lv_obj_set_size(ta, 744, 42);
  lv_obj_align(ta, LV_ALIGN_TOP_LEFT, 0, 44);
  lv_textarea_set_one_line(ta, true);
  lv_textarea_set_placeholder_text(ta, "Escribe una respuesta rápida...");
  UIKit::styleFlatBox(ta, th.bg, th.accent, 2);
  lv_obj_set_style_text_color(ta, UIKit::C(th.text), 0);
  lv_obj_set_style_text_font(ta, &font_sg_16, 0);

  // Quick reply presets row + Cancel/Send
  auto makeQuickBtn = [&](int x, int w, const char* txt, bool primary, lv_event_cb_t cb, void* ud = nullptr) {
    lv_obj_t* b = lv_btn_create(card);
    lv_obj_set_pos(b, x, 98);
    lv_obj_set_size(b, w, 36);
    UIKit::styleFlatBox(b, primary ? th.accent : th.surface2, primary ? th.accent : th.border, 2);
    lv_obj_t* l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, &font_sm_12, 0);
    lv_obj_set_style_text_color(l, UIKit::C(primary ? 0xFFFFFF : th.text), 0);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
  };

  makeQuickBtn(0,   100, "CANCELAR", false, [](lv_event_t*) { UIKit::closeModalAndKeyboard(); });
  makeQuickBtn(110, 96,  "OK",       false, [](lv_event_t*) {
    NotifCenter::sendReply(s_replyTargetId, "OK");
    UIKit::closeModalAndKeyboard();
    UIKit::showToast("RESPUESTA ENVIADA: OK");
  });
  makeQuickBtn(216, 132, "YA VOY",   false, [](lv_event_t*) {
    NotifCenter::sendReply(s_replyTargetId, "Ya voy");
    UIKit::closeModalAndKeyboard();
    UIKit::showToast("RESPUESTA ENVIADA: YA VOY");
  });
  makeQuickBtn(358, 186, "TE LLAMO LUEGO", false, [](lv_event_t*) {
    NotifCenter::sendReply(s_replyTargetId, "Te llamo luego");
    UIKit::closeModalAndKeyboard();
    UIKit::showToast("RESPUESTA ENVIADA");
  });
  makeQuickBtn(556, 188, "ENVIAR ->", true, [](lv_event_t* e) {
    lv_obj_t* input = (lv_obj_t*)lv_event_get_user_data(e);
    if (input) {
      String txt = lv_textarea_get_text(input);
      if (txt.length() > 0) {
        NotifCenter::sendReply(s_replyTargetId, txt);
        UIKit::showToast("RESPUESTA ENVIADA AL TELÉFONO");
      }
    }
    UIKit::closeModalAndKeyboard();
  }, ta);

  UIKit::attachKeyboard(ta, [](lv_obj_t* input) {
    if (input) {
      String txt = lv_textarea_get_text(input);
      if (txt.length() > 0) {
        NotifCenter::sendReply(s_replyTargetId, txt);
        UIKit::showToast("RESPUESTA ENVIADA AL TELÉFONO");
      }
    }
    UIKit::closeModalAndKeyboard();
  });
}

static void closeActionDrawer(bool animated = true) {
  if (!s_actionDrawer) return;
  auto doClose = [&]() {
    if (s_actionDrawer) {
      lv_obj_delete(s_actionDrawer);
      s_actionDrawer = nullptr;
    }
    updateHomePillVisibility();
  };
  if (animated) runCompositedTransition(RGB_TRANS_DRAWER_UP, 8, doClose);
  else          doClose();
}

static void buildActionDrawerWidgets() {
  const auto& th = ThemeEngine::current();
  NotifCenter::markAllRead();
  updateStatusNotifBadge();

  s_actionDrawer = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_actionDrawer, 800, 444);
  lv_obj_set_pos(s_actionDrawer, 0, 36);
  lv_obj_set_style_bg_color(s_actionDrawer, UIKit::C(th.bg), 0);
  lv_obj_set_style_bg_opa(s_actionDrawer, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(s_actionDrawer, 0, 0);
  lv_obj_set_style_pad_all(s_actionDrawer, 14, 0);
  lv_obj_remove_flag(s_actionDrawer, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* hdr = lv_label_create(s_actionDrawer);
  lv_label_set_text(hdr, "ACCIONES Y NOTIFICACIONES");
  lv_obj_set_style_text_font(hdr, &font_sm_14, 0);
  lv_obj_set_style_text_color(hdr, UIKit::C(th.accent), 0);

  char statBuf[120];
  snprintf(statBuf, sizeof(statBuf), "MetroSlashOS v2.2.4 · %lu HZ · IP %s · SD %s",
           (unsigned long)g_osCurrentFps,
           WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "OFF",
           BoardHAL::g_state.sd_ok ? "OK" : "--");
  lv_obj_t* stLbl = lv_label_create(s_actionDrawer);
  lv_label_set_text(stLbl, statBuf);
  lv_obj_set_style_text_font(stLbl, &font_sm_12, 0);
  lv_obj_set_style_text_color(stLbl, UIKit::C(th.muted), 0);
  lv_obj_align(stLbl, LV_ALIGN_TOP_RIGHT, 0, 2);

  // Compact 6 Quick-Control Row (6 x 122px)
  auto makeQuickTile = [&](int idx, const char* title, const char* state, bool active, lv_event_cb_t cb) {
    lv_obj_t* t = lv_btn_create(s_actionDrawer);
    lv_obj_set_size(t, 122, 72);
    lv_obj_set_pos(t, idx * 130, 28);
    UIKit::styleFlatBox(t, active ? th.accent : th.surface, active ? th.accent : th.border, 2);
    lv_obj_set_style_pad_all(t, 8, 0);
    lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* lt = lv_label_create(t);
    lv_label_set_text(lt, title);
    lv_obj_set_style_text_font(lt, &font_sg_16, 0);
    lv_obj_set_style_text_color(lt, UIKit::C(active ? 0xFFFFFF : th.text), 0);
    lv_obj_align(lt, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t* ls = lv_label_create(t);
    lv_label_set_text(ls, state);
    lv_obj_set_width(ls, 104);
    lv_label_set_long_mode(ls, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(ls, &font_sm_12, 0);
    lv_obj_set_style_text_color(ls, UIKit::C(active ? 0xF0F0F0 : th.muted), 0);
    lv_obj_align(ls, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    lv_obj_add_event_cb(t, cb, LV_EVENT_CLICKED, nullptr);
  };

  bool wifiOn = NetServices::g_wifiEnabled;
  makeQuickTile(0, "Wi-Fi", wifiOn ? (WiFi.status() == WL_CONNECTED ? "OK" : "ON") : "OFF", wifiOn,
    [](lv_event_t*) { NetServices::setWifiEnabled(!NetServices::g_wifiEnabled); closeActionDrawer(false); toggleActionDrawer(false); });
  makeQuickTile(1, "BLE", g_cfg.bleEnabled ? "5.0 LE" : "OFF", g_cfg.bleEnabled,
    [](lv_event_t*) { NetServices::setBleEnabled(!g_cfg.bleEnabled); closeActionDrawer(false); toggleActionDrawer(false); });
  makeQuickTile(2, "Tema", th.code, true,
    [](lv_event_t*) {
      uint8_t next = (ThemeEngine::g_activeId + 1) % THEME_COUNT;
      g_cfg.themeId = next; g_cfg.save(); ThemeEngine::set(next);
      closeActionDrawer(false); applyThemeAndRefresh();
    });
  makeQuickTile(3, "Bloquear",  "REPOSO", false, [](lv_event_t*) { lockScreen(true); });
  makeQuickTile(4, "Reiniciar", "LIMPIO", false, [](lv_event_t*) { UIKit::systemReboot(); });
  makeQuickTile(5, "Recovery",  "V2.2",   false, [](lv_event_t*) { UIKit::rebootToRecovery(); });

  // ---- PHONE NOTIFICATION CENTER FEED ----
  lv_obj_t* nHdr = lv_label_create(s_actionDrawer);
  lv_label_set_text(nHdr, "NOTIFICACIONES DEL TELÉFONO (TOCA PARA RESPONDER)");
  lv_obj_set_style_text_font(nHdr, &font_sm_12, 0);
  lv_obj_set_style_text_color(nHdr, UIKit::C(th.muted), 0);
  lv_obj_set_pos(nHdr, 0, 114);

  lv_obj_t* clrBtn = lv_btn_create(s_actionDrawer);
  lv_obj_set_size(clrBtn, 94, 24);
  lv_obj_set_pos(clrBtn, 678, 108);
  UIKit::styleFlatBox(clrBtn, th.surface2, th.border, 2);
  lv_obj_t* cl = lv_label_create(clrBtn);
  lv_label_set_text(cl, "LIMPIAR");
  lv_obj_set_style_text_font(cl, &font_sm_12, 0);
  lv_obj_set_style_text_color(cl, UIKit::C(th.text), 0);
  lv_obj_center(cl);
  lv_obj_add_event_cb(clrBtn, [](lv_event_t*) {
    NotifCenter::clearAll();
    closeActionDrawer(false);
    toggleActionDrawer(false);
  }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* feed = lv_obj_create(s_actionDrawer);
  lv_obj_set_pos(feed, 0, 138);
  lv_obj_set_size(feed, 772, 246);
  UIKit::styleFlatBox(feed, th.surface, th.border, 2);
  lv_obj_set_style_pad_all(feed, 10, 0);
  lv_obj_set_flex_flow(feed, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(feed, 8, 0);

  std::vector<PhoneNotif> copy;
  NotifCenter::ensureMutex();
  if (xSemaphoreTake(NotifCenter::g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    copy = NotifCenter::g_notifs;
    xSemaphoreGive(NotifCenter::g_mutex);
  }

  if (copy.empty()) {
    lv_obj_t* emp = lv_label_create(feed);
    String hint = "Sin notificaciones aún.\nEnvía desde tu teléfono escaneando el QR en YouTube Music (/api/notify)\no por Bluetooth LE GATT servicio 0xFFF0 / 0xFFF1 (APP|REMITENTE|MENSAJE).";
    lv_label_set_text(emp, hint.c_str());
    lv_obj_set_width(emp, 744);
    lv_obj_set_style_text_font(emp, &font_sm_14, 0);
    lv_obj_set_style_text_color(emp, UIKit::C(th.muted), 0);
  } else {
    for (const auto& n : copy) {
      lv_obj_t* card = lv_btn_create(feed);
      lv_obj_set_size(card, 746, 68);
      UIKit::styleFlatBox(card, th.bg, n.replied ? th.border : th.accent, 2);
      lv_obj_set_style_pad_hor(card, 12, 0);
      lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

      lv_obj_t* topL = lv_label_create(card);
      String hdrStr = n.app + " · " + n.sender + "  (" + n.timeStr + ")";
      lv_label_set_text(topL, hdrStr.c_str());
      lv_obj_set_style_text_font(topL, &font_sm_12, 0);
      lv_obj_set_style_text_color(topL, UIKit::C(th.accent), 0);
      lv_obj_align(topL, LV_ALIGN_TOP_LEFT, 0, 6);

      lv_obj_t* msgL = lv_label_create(card);
      String bodyStr = n.replied ? (n.message + "  [RESP: " + n.replyText + "]") : n.message;
      lv_label_set_text(msgL, bodyStr.c_str());
      lv_obj_set_width(msgL, 620);
      lv_label_set_long_mode(msgL, LV_LABEL_LONG_DOT);
      lv_obj_set_style_text_font(msgL, &font_sg_16, 0);
      lv_obj_set_style_text_color(msgL, UIKit::C(th.text), 0);
      lv_obj_align(msgL, LV_ALIGN_BOTTOM_LEFT, 0, -8);

      lv_obj_t* act = lv_label_create(card);
      lv_label_set_text(act, n.replied ? "ENVIADO" : "RESPONDER >");
      lv_obj_set_style_text_font(act, &font_sm_12, 0);
      lv_obj_set_style_text_color(act, UIKit::C(n.replied ? th.muted : th.accent2), 0);
      lv_obj_align(act, LV_ALIGN_RIGHT_MID, 0, 0);

      struct ReplyCtx { uint32_t id; String sender; String msg; };
      ReplyCtx* rc = new ReplyCtx{n.id, n.sender, n.message};
      lv_obj_add_event_cb(card, [](lv_event_t* e) {
        ReplyCtx* r = (ReplyCtx*)lv_event_get_user_data(e);
        if (r) {
          uint32_t id = r->id; String s = r->sender; String m = r->msg;
          closeActionDrawer(false);
          openNotifReplyModal(id, s, m);
        }
      }, LV_EVENT_CLICKED, rc);
      lv_obj_add_event_cb(card, [](lv_event_t* e) { delete (ReplyCtx*)lv_event_get_user_data(e); }, LV_EVENT_DELETE, rc);
    }
  }

  // Bottom Swipe-Up Handle
  lv_obj_t* handle = lv_btn_create(s_actionDrawer);
  lv_obj_set_size(handle, 280, 26);
  lv_obj_align(handle, LV_ALIGN_BOTTOM_MID, 0, 6);
  lv_obj_set_style_bg_opa(handle, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(handle, 0, 0);
  lv_obj_set_style_pad_all(handle, 0, 0);
  lv_obj_add_event_cb(handle, [](lv_event_t*) { closeActionDrawer(true); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* hPill = lv_obj_create(handle);
  lv_obj_set_size(hPill, 72, 4);
  lv_obj_align(hPill, LV_ALIGN_TOP_MID, 0, 2);
  UIKit::styleFlatBox(hPill, th.accent, th.accent, 2);
  lv_obj_remove_flag(hPill, LV_OBJ_FLAG_CLICKABLE);

  lv_obj_t* hLbl = lv_label_create(handle);
  lv_label_set_text(hLbl, "DESLIZA ARRIBA PARA CERRAR");
  lv_obj_set_style_text_font(hLbl, &font_sm_12, 0);
  lv_obj_set_style_text_color(hLbl, UIKit::C(th.muted), 0);
  lv_obj_align(hLbl, LV_ALIGN_BOTTOM_MID, 0, 0);

  updateHomePillVisibility();
}

static void toggleActionDrawer(bool animated) {
  if (s_actionDrawer) { closeActionDrawer(animated); return; }
  if (animated) runCompositedTransition(RGB_TRANS_DRAWER_DOWN, 8, [&]() { buildActionDrawerWidgets(); });
  else          buildActionDrawerWidgets();
}

static void buildStatusBar() {
  const auto& th = ThemeEngine::current();
  if (s_statusBar) lv_obj_delete(s_statusBar);

  s_statusBar = lv_obj_create(s_root);
  lv_obj_set_size(s_statusBar, 800, 36);
  lv_obj_align(s_statusBar, LV_ALIGN_TOP_MID, 0, 0);
  UIKit::styleFlatBox(s_statusBar, th.bg, th.border, 0);
  lv_obj_set_style_border_side(s_statusBar, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_pad_hor(s_statusBar, 14, 0);
  lv_obj_set_style_pad_ver(s_statusBar, 0, 0);
  lv_obj_remove_flag(s_statusBar, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* homeArea = lv_obj_create(s_statusBar);
  lv_obj_set_size(homeArea, 210, 32);
  lv_obj_align(homeArea, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_set_style_bg_opa(homeArea, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(homeArea, 0, 0);
  lv_obj_set_style_pad_all(homeArea, 0, 0);
  lv_obj_remove_flag(homeArea, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(homeArea, [](lv_event_t*) {
    closeActionDrawer(false);
    UIKit::closeModalAndKeyboard();
    navigateTo(Page::START_TILES);
  }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* dot = lv_obj_create(homeArea);
  lv_obj_set_size(dot, 10, 10);
  lv_obj_align(dot, LV_ALIGN_LEFT_MID, 0, 0);
  UIKit::styleFlatBox(dot, th.accent, th.accent, LV_RADIUS_CIRCLE);

  lv_obj_t* brand = lv_label_create(homeArea);
  lv_label_set_text(brand, "METROSLASHOS");
  lv_obj_set_style_text_font(brand, &font_sm_12, 0);
  lv_obj_set_style_text_color(brand, UIKit::C(th.text), 0);
  lv_obj_align(brand, LV_ALIGN_LEFT_MID, 18, 0);

  s_sbClock = lv_label_create(s_statusBar);
  lv_label_set_text(s_sbClock, "20:00");
  lv_obj_set_style_text_font(s_sbClock, &font_sm_14, 0);
  lv_obj_set_style_text_color(s_sbClock, UIKit::C(th.text), 0);
  lv_obj_align(s_sbClock, LV_ALIGN_CENTER, -34, 0);

  s_sbThemeTag = lv_label_create(s_statusBar);
  lv_label_set_text(s_sbThemeTag, th.code);
  lv_obj_set_style_text_font(s_sbThemeTag, &font_sm_12, 0);
  lv_obj_set_style_text_color(s_sbThemeTag, UIKit::C(th.accent), 0);
  lv_obj_align(s_sbThemeTag, LV_ALIGN_CENTER, 44, 0);

  lv_obj_t* rightBox = lv_obj_create(s_statusBar);
  lv_obj_set_size(rightBox, 260, 32);
  lv_obj_align(rightBox, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_obj_set_style_bg_opa(rightBox, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(rightBox, 0, 0);
  lv_obj_set_style_pad_all(rightBox, 0, 0);
  lv_obj_set_flex_flow(rightBox, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(rightBox, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(rightBox, 10, 0);
  lv_obj_remove_flag(rightBox, LV_OBJ_FLAG_SCROLLABLE);

  s_sbNotif = lv_label_create(rightBox);
  lv_label_set_text(s_sbNotif, "");
  lv_obj_set_style_text_font(s_sbNotif, &font_sm_12, 0);
  lv_obj_set_style_text_color(s_sbNotif, UIKit::C(th.accent), 0);

  s_sbSd = lv_label_create(rightBox);
  lv_label_set_text(s_sbSd, BoardHAL::g_state.sd_ok ? "SD" : "--");
  lv_obj_set_style_text_font(s_sbSd, &font_sm_12, 0);
  lv_obj_set_style_text_color(s_sbSd, UIKit::C(BoardHAL::g_state.sd_ok ? th.text : th.muted), 0);

  s_sbBle = lv_label_create(rightBox);
  lv_label_set_text(s_sbBle, g_cfg.bleEnabled ? "BLE" : "BLE-");
  lv_obj_set_style_text_font(s_sbBle, &font_sm_12, 0);
  lv_obj_set_style_text_color(s_sbBle, UIKit::C(g_cfg.bleEnabled ? th.accent2 : th.muted), 0);

  s_sbWifi = lv_label_create(rightBox);
  lv_label_set_text(s_sbWifi, "WI-FI");
  lv_obj_set_style_text_font(s_sbWifi, &font_sm_12, 0);
  lv_obj_set_style_text_color(s_sbWifi, UIKit::C(th.muted), 0);

  updateStatusNotifBadge();
}

static void buildLockScreen() {
  const auto& th = ThemeEngine::current();
  if (s_lockOverlay) {
    lv_obj_delete(s_lockOverlay);
    s_lockOverlay = nullptr;
  }
  s_lockClockLbl = s_lockDateLbl = nullptr;

  s_lockOverlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_lockOverlay, 800, 480);
  lv_obj_set_pos(s_lockOverlay, 0, 0);
  UIKit::styleFlatBox(s_lockOverlay, 0x000000, 0x000000, 0);
  lv_obj_set_style_pad_all(s_lockOverlay, 24, 0);
  lv_obj_remove_flag(s_lockOverlay, LV_OBJ_FLAG_SCROLLABLE);

  // Top telemetry bar
  lv_obj_t* dot = lv_obj_create(s_lockOverlay);
  lv_obj_set_size(dot, 10, 10);
  lv_obj_align(dot, LV_ALIGN_TOP_LEFT, 0, 4);
  UIKit::styleFlatBox(dot, th.accent, th.accent, LV_RADIUS_CIRCLE);

  lv_obj_t* brand = lv_label_create(s_lockOverlay);
  lv_label_set_text(brand, "METROSLASHOS v2.2.4  ·  BLOQUEADO");
  lv_obj_set_style_text_font(brand, &font_sm_12, 0);
  lv_obj_set_style_text_color(brand, UIKit::C(th.muted), 0);
  lv_obj_align(brand, LV_ALIGN_TOP_LEFT, 18, 2);

  char stLine[64];
  snprintf(stLine, sizeof(stLine), "%s  ·  %s  ·  %s",
           WiFi.status() == WL_CONNECTED ? "WI-FI OK" : "SIN WI-FI",
           g_cfg.bleEnabled ? "BLE 5.0" : "BLE-",
           BoardHAL::g_state.sd_ok ? "SD OK" : "--");
  lv_obj_t* stR = lv_label_create(s_lockOverlay);
  lv_label_set_text(stR, stLine);
  lv_obj_set_style_text_font(stR, &font_sm_12, 0);
  lv_obj_set_style_text_color(stR, UIKit::C(th.muted), 0);
  lv_obj_align(stR, LV_ALIGN_TOP_RIGHT, 0, 2);

  // Giant Hero Dot-Matrix Clock + Date
  char tBuf[24], dBuf[48];
  UIKit::getFormattedTime(tBuf, sizeof(tBuf), dBuf, sizeof(dBuf));

  s_lockClockLbl = lv_label_create(s_lockOverlay);
  lv_label_set_text(s_lockClockLbl, tBuf);
  lv_obj_set_style_text_font(s_lockClockLbl, &font_doto_48, 0);
  lv_obj_set_style_text_color(s_lockClockLbl, UIKit::C(0xFFFFFF), 0);
  lv_obj_align(s_lockClockLbl, LV_ALIGN_TOP_MID, 0, 42);

  s_lockDateLbl = lv_label_create(s_lockOverlay);
  String dFull = String(dBuf) + "  ·  " + g_cfg.ownerName;
  lv_label_set_text(s_lockDateLbl, dFull.c_str());
  lv_obj_set_style_text_font(s_lockDateLbl, &font_sm_14, 0);
  lv_obj_set_style_text_color(s_lockDateLbl, UIKit::C(th.accent), 0);
  lv_obj_align(s_lockDateLbl, LV_ALIGN_TOP_MID, 0, 108);

  // Up to 2 live incoming phone notifications on Lock Screen
  std::vector<PhoneNotif> copy;
  NotifCenter::ensureMutex();
  if (xSemaphoreTake(NotifCenter::g_mutex, pdMS_TO_TICKS(30)) == pdTRUE) {
    for (size_t i = 0; i < NotifCenter::g_notifs.size() && i < 2; i++) {
      copy.push_back(NotifCenter::g_notifs[i]);
    }
    xSemaphoreGive(NotifCenter::g_mutex);
  }

  int cardY = 152;
  if (copy.empty()) {
    lv_obj_t* idleCard = lv_obj_create(s_lockOverlay);
    lv_obj_set_size(idleCard, 560, 56);
    lv_obj_align(idleCard, LV_ALIGN_TOP_MID, 0, cardY + 24);
    UIKit::styleFlatBox(idleCard, 0x101010, 0x262626, 2);
    lv_obj_remove_flag(idleCard, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* il = lv_label_create(idleCard);
    lv_label_set_text(il, "SIN NOTIFICACIONES PENDIENTES · DOBLE TOQUE PARA DESPERTAR");
    lv_obj_set_style_text_font(il, &font_sm_12, 0);
    lv_obj_set_style_text_color(il, UIKit::C(th.muted), 0);
    lv_obj_center(il);
  } else {
    for (const auto& n : copy) {
      lv_obj_t* nc = lv_obj_create(s_lockOverlay);
      lv_obj_set_size(nc, 620, 62);
      lv_obj_align(nc, LV_ALIGN_TOP_MID, 0, cardY);
      UIKit::styleFlatBox(nc, 0x121212, th.accent, 2);
      lv_obj_set_style_pad_hor(nc, 14, 0);
      lv_obj_remove_flag(nc, LV_OBJ_FLAG_SCROLLABLE);

      lv_obj_t* nh = lv_label_create(nc);
      String hs = n.app + " · " + n.sender + " (" + n.timeStr + ")";
      lv_label_set_text(nh, hs.c_str());
      lv_obj_set_style_text_font(nh, &font_sm_12, 0);
      lv_obj_set_style_text_color(nh, UIKit::C(th.accent), 0);
      lv_obj_align(nh, LV_ALIGN_TOP_LEFT, 0, 6);

      lv_obj_t* nm = lv_label_create(nc);
      lv_label_set_text(nm, n.message.c_str());
      lv_obj_set_width(nm, 590);
      lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
      lv_obj_set_style_text_font(nm, &font_sg_16, 0);
      lv_obj_set_style_text_color(nm, UIKit::C(0xFFFFFF), 0);
      lv_obj_align(nm, LV_ALIGN_BOTTOM_LEFT, 0, -6);

      cardY += 74;
    }
  }

  // Quick Screen-Off Standby button placed safely at TOP-RIGHT (away from center/bottom swipe-up!)
  lv_obj_t* sleepBtn = lv_btn_create(s_lockOverlay);
  lv_obj_set_size(sleepBtn, 148, 34);
  lv_obj_align(sleepBtn, LV_ALIGN_TOP_RIGHT, 0, 26);
  UIKit::styleFlatBox(sleepBtn, 0x141414, 0x333333, 2);
  lv_obj_t* sl = lv_label_create(sleepBtn);
  lv_label_set_text(sl, "APAGAR LCD");
  lv_obj_set_style_text_font(sl, &font_sm_12, 0);
  lv_obj_set_style_text_color(sl, UIKit::C(th.muted), 0);
  lv_obj_center(sl);
  lv_obj_add_event_cb(sleepBtn, [](lv_event_t*) {
    if (!s_swipeConsumed && s_powerState == PowerState::LOCK_SCREEN) {
      lockScreen(true);
    }
  }, LV_EVENT_CLICKED, nullptr);

  // Unlock swipe cue (plus optional clean 1-tap unlock pill at bottom)
  lv_obj_t* unlockHit = lv_btn_create(s_lockOverlay);
  lv_obj_set_size(unlockHit, 420, 44);
  lv_obj_align(unlockHit, LV_ALIGN_BOTTOM_MID, 0, 2);
  lv_obj_set_style_bg_opa(unlockHit, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(unlockHit, 0, 0);
  lv_obj_set_style_pad_all(unlockHit, 0, 0);
  lv_obj_add_event_cb(unlockHit, [](lv_event_t*) {
    if (s_powerState == PowerState::LOCK_SCREEN) {
      s_pendingUnlock = true;
    }
  }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* pill = lv_obj_create(unlockHit);
  lv_obj_set_size(pill, 120, 4);
  lv_obj_align(pill, LV_ALIGN_TOP_MID, 0, 4);
  UIKit::styleFlatBox(pill, th.accent, th.accent, 2);
  lv_obj_remove_flag(pill, LV_OBJ_FLAG_CLICKABLE);

  lv_obj_t* hint = lv_label_create(unlockHit);
  lv_label_set_text(hint, "^ DESLIZA HACIA ARRIBA PARA DESBLOQUEAR ^");
  lv_obj_set_style_text_font(hint, &font_sm_12, 0);
  lv_obj_set_style_text_color(hint, UIKit::C(0xCCCCCC), 0);
  lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -4);

  updateHomePillVisibility();
}

static void dismissLockScreen(bool animated) {
  if (!s_lockOverlay) {
    s_powerState = PowerState::ACTIVE;
    s_lastActivityMs = millis();
    resetTouchGesturesAndGuard(700);
    return;
  }
  resetTouchGesturesAndGuard(800);
  auto doUnlock = [&]() {
    if (s_lockOverlay) {
      lv_obj_delete(s_lockOverlay);
      s_lockOverlay = nullptr;
      s_lockClockLbl = s_lockDateLbl = nullptr;
    }
    s_powerState = PowerState::ACTIVE;
    updateHomePillVisibility();
  };
  if (animated) runCompositedTransition(RGB_TRANS_HOME_UP, 9, doUnlock);
  else          doUnlock();
  s_lastActivityMs = millis();
  resetTouchGesturesAndGuard(700);
}

void unlockScreen() {
  if (s_powerState == PowerState::SCREEN_OFF) {
    BoardHAL::setBacklight(true);
  }
  dismissLockScreen(false);
}

static void buildBootScreen() {
  const auto& th = ThemeEngine::current();
  s_bootOverlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_bootOverlay, 800, 480);
  UIKit::styleFlatBox(s_bootOverlay, 0x000000, 0x000000, 0);
  lv_obj_remove_flag(s_bootOverlay, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* topTag = lv_label_create(s_bootOverlay);
  lv_label_set_text(topTag, "METROSLASHOS v3.1.2  ·  ZERO-GLITCH 14M/12L · TRIPLE-FB");
  lv_obj_set_style_text_font(topTag, &font_sm_12, 0);
  lv_obj_set_style_text_color(topTag, UIKit::C(0x666666), 0);
  lv_obj_align(topTag, LV_ALIGN_TOP_MID, 0, 32);

  lv_obj_t* hero1 = lv_label_create(s_bootOverlay);
  lv_label_set_text(hero1, "METRO");
  lv_obj_set_style_text_font(hero1, &font_doto_48, 0);
  lv_obj_set_style_text_color(hero1, UIKit::C(0xFFFFFF), 0);
  lv_obj_align(hero1, LV_ALIGN_CENTER, -110, -48);

  lv_obj_t* hero2 = lv_label_create(s_bootOverlay);
  lv_label_set_text(hero2, "SLASH");
  lv_obj_set_style_text_font(hero2, &font_doto_48, 0);
  lv_obj_set_style_text_color(hero2, UIKit::C(th.accent), 0);
  lv_obj_align(hero2, LV_ALIGN_CENTER, 108, -48);

  lv_obj_t* dot = lv_obj_create(s_bootOverlay);
  lv_obj_set_size(dot, 12, 12);
  lv_obj_align(dot, LV_ALIGN_CENTER, 0, -48);
  UIKit::styleFlatBox(dot, th.accent, th.accent, LV_RADIUS_CIRCLE);

  s_bootBar = lv_bar_create(s_bootOverlay);
  lv_obj_set_size(s_bootBar, 480, 12);
  lv_obj_align(s_bootBar, LV_ALIGN_CENTER, 0, 38);
  lv_bar_set_range(s_bootBar, 0, 100);
  lv_bar_set_value(s_bootBar, 5, LV_ANIM_OFF);
  lv_obj_set_style_bg_color(s_bootBar, UIKit::C(0x1E1E1E), LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_bootBar, UIKit::C(th.accent), LV_PART_INDICATOR);
  lv_obj_set_style_radius(s_bootBar, 0, LV_PART_MAIN);
  lv_obj_set_style_radius(s_bootBar, 0, LV_PART_INDICATOR);

  s_bootStepLbl = lv_label_create(s_bootOverlay);
  lv_label_set_text(s_bootStepLbl, "CARGANDO METROSLASHOS v3.1.2...");
  lv_obj_set_style_text_font(s_bootStepLbl, &font_sm_14, 0);
  lv_obj_set_style_text_color(s_bootStepLbl, UIKit::C(0xAAAAAA), 0);
  lv_obj_align(s_bootStepLbl, LV_ALIGN_CENTER, 0, 74);

  s_bootPctLbl = lv_label_create(s_bootOverlay);
  lv_label_set_text(s_bootPctLbl, "00%");
  lv_obj_set_style_text_font(s_bootPctLbl, &font_sm_12, 0);
  lv_obj_set_style_text_color(s_bootPctLbl, UIKit::C(th.accent), 0);
  lv_obj_align(s_bootPctLbl, LV_ALIGN_BOTTOM_MID, 0, -28);
}

static IApp* resolveApp(Page page) {
  switch (page) {
    case Page::START_TILES:     return getHomeTilesApp();
    case Page::APP_LIST:        return getAppListApp();
    case Page::SETTINGS:        return getSettingsApp();
    case Page::YOUTUBE_MUSIC:   return getYTMusicApp();
    case Page::WEB_BROWSER:     return getBrowserApp();
    case Page::CALENDAR_EVENTS: return getCalendarApp();
    case Page::NOTES:           return getNotesApp();
    default:                    return getHomeTilesApp();
  }
}

static void navigateInternal(Page page, SettingsTab tab, rgb_trans_type_t transType) {
  if (s_currentPage != Page::BOOT && s_currentPage != page) {
    s_prevPage = s_currentPage;
    s_prevTab  = s_settingsTab;
  }

  auto swapApp = [&]() {
    if (s_activeApp) {
      s_activeApp->onDestroy();
      s_activeApp = nullptr;
    }
    UIKit::closeModalAndKeyboard();
    lv_anim_delete(s_content, nullptr);
    lv_obj_clean(s_content);
    lv_obj_set_pos(s_content, 0, 36);

    s_currentPage = page;
    s_settingsTab = tab;
    s_activeApp = resolveApp(page);
    if (s_activeApp) {
      s_activeApp->onCreate(s_content, tab);
    }
    updateHomePillVisibility();
  };

  if (transType != RGB_TRANS_NONE) {
    runCompositedTransition(transType, 9, swapApp);
  } else {
    swapApp();
  }
}

void navigateTo(Page page, SettingsTab tab) {
  rgb_trans_type_t trans = RGB_TRANS_NONE;
  if (s_currentPage != Page::BOOT && s_currentPage != page) {
    if (g_cfg.animStyle == 1)      trans = RGB_TRANS_WIPE_CURTAIN;
    else if (g_cfg.animStyle == 2) trans = RGB_TRANS_ZOOM_POP;
    else if (g_cfg.animStyle == 3) trans = RGB_TRANS_NONE;
    else trans = (page == Page::START_TILES) ? RGB_TRANS_POP_RIGHT : RGB_TRANS_PUSH_LEFT;
  }
  navigateInternal(page, tab, trans);
}

void navigateBack() {
  if (s_actionDrawer) {
    closeActionDrawer(true);
    return;
  }
  if (s_currentPage == Page::START_TILES) return;

  if (s_currentPage == Page::WEB_BROWSER && WebEngine::canGoBack()) {
    WebEngine::goBack();
    return;
  }
  Page dst = (s_prevPage != s_currentPage && s_prevPage != Page::BOOT) ? s_prevPage : Page::START_TILES;
  navigateInternal(dst, s_prevTab, RGB_TRANS_POP_RIGHT);
}

void applyThemeAndRefresh() {
  const auto& th = ThemeEngine::current();
  lv_obj_set_style_bg_color(s_root, UIKit::C(th.bg), 0);
  if (s_content) lv_obj_set_style_bg_color(s_content, UIKit::C(th.bg), 0);
  buildStatusBar();
  if (s_bootFinished) {
    navigateInternal(s_currentPage, s_settingsTab, RGB_TRANS_NONE);
  }
}

void init() {
  const auto& th = ThemeEngine::current();
  s_root = lv_screen_active();
  lv_obj_set_style_bg_color(s_root, UIKit::C(th.bg), 0);
  lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
  lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);

  buildStatusBar();

  s_content = lv_obj_create(s_root);
  lv_obj_set_size(s_content, 800, 444);
  lv_obj_set_pos(s_content, 0, 36);
  lv_obj_set_style_bg_color(s_content, UIKit::C(th.bg), 0);
  lv_obj_set_style_bg_opa(s_content, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(s_content, 0, 0);
  lv_obj_set_style_pad_all(s_content, 0, 0);
  lv_obj_remove_flag(s_content, LV_OBJ_FLAG_SCROLLABLE);

  // Sleek iPhone / NothingOS Home Gesture Pill at bottom center
  s_homePill = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_homePill, 116, 4);
  lv_obj_align(s_homePill, LV_ALIGN_BOTTOM_MID, 0, -4);
  UIKit::styleFlatBox(s_homePill, 0xAAAAAA, 0xAAAAAA, 2);
  lv_obj_remove_flag(s_homePill, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(s_homePill, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_homePill, LV_OBJ_FLAG_HIDDEN);

  buildBootScreen();
}

void tick() {
  static uint32_t lastBootStep = 0;
  static uint32_t lastBarRefresh = 0;
  uint32_t now = millis();

  UIKit::tickToast();

  // 1. Animated Bootscreen Sequence
  if (!s_bootFinished) {
    if (now - lastBootStep >= 45) {
      lastBootStep = now;
      s_bootProgress += 5;
      if (s_bootProgress > 100) s_bootProgress = 100;
      if (s_bootBar) lv_bar_set_value(s_bootBar, s_bootProgress, LV_ANIM_OFF);
      if (s_bootPctLbl) {
        char pb[16]; snprintf(pb, sizeof(pb), "%02d%%", s_bootProgress);
        lv_label_set_text(s_bootPctLbl, pb);
      }
      if (s_bootStepLbl) {
        if (s_bootProgress < 25)      lv_label_set_text(s_bootStepLbl, "HAL // COMPOSITOR C 39.5 FPS · DUAL-FB VSYNC");
        else if (s_bootProgress < 50) lv_label_set_text(s_bootStepLbl, BoardHAL::g_state.sd_ok ? "STORAGE // MICROSD CMD0 + NVS WEAR-GUARD" : "STORAGE // CMD0 HOT-PLUG + NVS WEAR-GUARD");
        else if (s_bootProgress < 75) lv_label_set_text(s_bootStepLbl, "PWR // LOCK SCREEN · DOBLE TOQUE GT911 · OTA");
        else if (s_bootProgress < 96) lv_label_set_text(s_bootStepLbl, "CORE0 // WI-FI + BLE + NVS AISLADOS DE CORE1");
        else                          lv_label_set_text(s_bootStepLbl, "SHELL // ABRIENDO METROSLASHOS v3.1.2");
      }
      if (s_bootProgress >= 100) {
        s_bootFinished = true;
        s_lastActivityMs = millis();
        if (s_bootOverlay) { lv_obj_delete(s_bootOverlay); s_bootOverlay = nullptr; }
        navigateInternal(Page::START_TILES, SettingsTab::WIFI, RGB_TRANS_NONE);
        if (s_trialMhz != 0) {
          showDisplayTrialModalNow();
        }
      }
    }
    return;
  }

  // 0a. Full-Screen Live Percentage OTA Console Overlay (v2.5.2)
  syncOtaConsoleOverlay();
  if (s_otaOverlay) {
    s_lastActivityMs = now;
    return;
  }

  // 0. Pure-C 10-Second Safe Display Trial Countdown (auto-reverts on timeout!)
  if (s_trialOverlay) {
    s_lastActivityMs = now;
    int rem = ((int32_t)(s_trialDeadlineMs - now) > 0)
                ? (int)((s_trialDeadlineMs - now + 999UL) / 1000UL)
                : 0;
    if (rem != s_trialLastSec) {
      s_trialLastSec = rem;
      if (s_trialCountLbl) {
        char cb[64];
        snprintf(cb, sizeof(cb), "REVIRTIENDO AUTOMATICAMENTE EN %ds...", rem);
        lv_label_set_text(s_trialCountLbl, cb);
      }
    }
    if (rem <= 0) {
      Serial.println("[DISPLAY-TRIAL] 10s timeout -> auto-reverting to last safe clock!");
      UIKit::systemReboot();
    }
  }

  // 1a. Power & Lock Screen State Machine Events
  if (s_pendingWakeLock) {
    s_pendingWakeLock = false;
    wakeToLockScreen();
  }
  if (s_pendingUnlock) {
    s_pendingUnlock = false;
    dismissLockScreen(true);
  }
  if (s_pendingLockOff) {
    s_pendingLockOff = false;
    lockScreen(true);
  }

  // Auto-timeout from Lock Screen -> Screen OFF after 12 seconds
  if (s_powerState == PowerState::LOCK_SCREEN && (now - s_lastActivityMs >= 12000)) {
    lockScreen(true);
  }
  // Configurable Auto-Lock from Active -> Screen OFF after inactivity
  if (s_powerState == PowerState::ACTIVE && g_cfg.autoLockSec > 0 &&
      (now - s_lastActivityMs >= (uint32_t)g_cfg.autoLockSec * 1000UL)) {
    lockScreen(true);
  }

  // Wake Lock Screen briefly when a new phone notification arrives during standby!
  if (NotifCenter::g_hasNewToast && s_powerState == PowerState::SCREEN_OFF) {
    NotifCenter::g_hasNewToast = false;
    wakeToLockScreen();
    updateStatusNotifBadge();
    return;
  }

  if (s_powerState == PowerState::SCREEN_OFF) {
    return;
  }

  // Keep Lock Screen clock updated every second while visible
  if (s_powerState == PowerState::LOCK_SCREEN) {
    if (now - lastBarRefresh >= 1000) {
      lastBarRefresh = now;
      char tBuf[24], dBuf[48];
      UIKit::getFormattedTime(tBuf, sizeof(tBuf), dBuf, sizeof(dBuf));
      if (s_lockClockLbl) lv_label_set_text(s_lockClockLbl, tBuf);
      if (s_lockDateLbl) {
        String dFull = String(dBuf) + "  ·  " + g_cfg.ownerName;
        lv_label_set_text(s_lockDateLbl, dFull.c_str());
      }
    }
    return;
  }

  // 1b. Handle 4-Way Smartphone Edge Gestures on LVGL thread
  if (s_pendingOpenDrawer) {
    s_pendingOpenDrawer = false;
    if (!s_actionDrawer) toggleActionDrawer(true);
  }
  if (s_pendingCloseDrawer) {
    s_pendingCloseDrawer = false;
    closeActionDrawer(true);
  }
  if (s_pendingGestureHome) {
    s_pendingGestureHome = false;
    if (s_currentPage != Page::START_TILES) {
      navigateInternal(Page::START_TILES, SettingsTab::WIFI, RGB_TRANS_HOME_UP);
    }
  }
  if (s_pendingGestureBack) {
    s_pendingGestureBack = false;
    navigateBack();
  }

  // 1c. Incoming Phone Notification Toast & Badge Refresh
  if (NotifCenter::g_hasNewToast) {
    NotifCenter::g_hasNewToast = false;
    UIKit::showToast(NotifCenter::g_latestToastText.c_str(), 3600);
    updateStatusNotifBadge();
    if (s_actionDrawer) {
      closeActionDrawer(false);
      toggleActionDrawer(false);
    }
  } else if (NotifCenter::g_dirty) {
    NotifCenter::g_dirty = false;
    updateStatusNotifBadge();
  }

  // 2. Real-time MicroSD Hot-Plug Event Handler
  if (BoardHAL::g_state.sd_event_changed) {
    BoardHAL::g_state.sd_event_changed = false;
    const auto& th = ThemeEngine::current();
    if (s_sbSd) {
      lv_label_set_text(s_sbSd, BoardHAL::g_state.sd_ok ? "SD" : "--");
      lv_obj_set_style_text_color(s_sbSd, UIKit::C(BoardHAL::g_state.sd_ok ? th.text : th.muted), 0);
    }
    if (BoardHAL::g_state.sd_ok) {
      ThemeEngine::tryLoadSDThemeOverride();
      WebEngine::loadBookmarks();
      PIMStorage::load();
      char toastMsg[64];
      snprintf(toastMsg, sizeof(toastMsg), "MICROSD MONTADA (%llu MB)", (unsigned long long)BoardHAL::g_state.sd_total_mb);
      UIKit::showToast(toastMsg);
    } else {
      UIKit::showToast("MICROSD EXTRAÍDA (MODO NVS INTERNO)");
    }
    if (s_currentPage == Page::SETTINGS && s_settingsTab == SettingsTab::SYSTEM_SD) {
      navigateInternal(Page::SETTINGS, SettingsTab::SYSTEM_SD, RGB_TRANS_NONE);
    }
  }

  // 3. Tick ONLY the single active modular app
  if (s_activeApp) {
    s_activeApp->onTick();
  }

  // 4. Status Bar 1-second refresh & NTP auto-theme check
  if (now - lastBarRefresh >= 1000) {
    lastBarRefresh = now;
    const auto& th = ThemeEngine::current();

    char tBuf[24], dBuf[48];
    struct tm ti;
    UIKit::getFormattedTime(tBuf, sizeof(tBuf), dBuf, sizeof(dBuf), &ti);
    if (s_sbClock) UIKit::setLabelIfChanged(s_sbClock, tBuf);

    if (s_sbWifi) {
      if (!NetServices::g_wifiEnabled) {
        UIKit::setLabelIfChanged(s_sbWifi, "WIFI-");
        lv_obj_set_style_text_color(s_sbWifi, UIKit::C(th.muted), 0);
      } else if (WiFi.status() == WL_CONNECTED) {
        char wb[20]; snprintf(wb, sizeof(wb), "WF %d", (int)WiFi.RSSI());
        UIKit::setLabelIfChanged(s_sbWifi, wb);
        lv_obj_set_style_text_color(s_sbWifi, UIKit::C(th.text), 0);
      } else {
        UIKit::setLabelIfChanged(s_sbWifi, "WI-FI");
        lv_obj_set_style_text_color(s_sbWifi, UIKit::C(th.muted), 0);
      }
    }

    if (!s_autoThemeApplied && g_cfg.autoThemeByDate && NetServices::g_ntpSynced && ti.tm_year >= 120) {
      s_autoThemeApplied = true;
      int holiday = ThemeEngine::detectSeasonalTheme(ti.tm_mon + 1, ti.tm_mday, g_cfg.bdayMonth, g_cfg.bdayDay);
      if (holiday >= 0 && holiday != ThemeEngine::g_activeId) {
        ThemeEngine::set((uint8_t)holiday);
        applyThemeAndRefresh();
      }
    }
  }
}

} // namespace UIShell
