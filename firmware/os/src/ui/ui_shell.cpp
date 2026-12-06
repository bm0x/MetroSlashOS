#include "ui_shell.h"
#include "ui_kit.h"
#include "app_interface.h"
#include "../fonts/fonts.h"
#include "../core/os_config.h"
#include "../core/theme_engine.h"
#include "../core/pim_storage.h"
#include "../services/net_services.h"
#include "../services/web_engine.h"
#include <Waveshare7HAL.h>

extern volatile uint32_t g_osCurrentFps;

// ============================================================================
// NOTHING // METRO OS v1.6 — SLIM MODULAR SHELL & APP MANAGER
// Manages Status Bar, Bootscreen, Action Drawer, MicroSD Hot-Plug Events,
// and Single-App Lifecycle (destroying Home/previous app completely on launch!)
// ============================================================================

namespace UIShell {

static lv_obj_t* s_root = nullptr;
static lv_obj_t* s_statusBar = nullptr;
static lv_obj_t* s_content = nullptr;
static lv_obj_t* s_actionDrawer = nullptr;
static lv_obj_t* s_bootOverlay = nullptr;

// Status bar labels
static lv_obj_t* s_sbClock = nullptr;
static lv_obj_t* s_sbThemeTag = nullptr;
static lv_obj_t* s_sbWifi = nullptr;
static lv_obj_t* s_sbBle = nullptr;
static lv_obj_t* s_sbSd = nullptr;

// Active app lifecycle
static Page        s_currentPage = Page::BOOT;
static SettingsTab s_settingsTab = SettingsTab::WIFI;
static IApp*       s_activeApp = nullptr;

// Bootscreen state
static lv_obj_t* s_bootBar = nullptr;
static lv_obj_t* s_bootStepLbl = nullptr;
static lv_obj_t* s_bootPctLbl = nullptr;
static int       s_bootProgress = 0;
static bool      s_bootFinished = false;
static bool      s_autoThemeApplied = false;

// Top-bar vertical swipe gesture state (replaces MENU button!)
static bool      s_swipeTracking = false;
static bool      s_swipeConsumed = false;
static int16_t   s_swipeStartY = 0;
static volatile bool s_pendingOpenDrawer = false;
static volatile bool s_pendingCloseDrawer = false;

void handleTouchGesture(bool pressed, int16_t /*x*/, int16_t y) {
  if (!s_bootFinished) return;
  if (pressed) {
    if (!s_swipeTracking) {
      s_swipeTracking = true;
      s_swipeConsumed = false;
      s_swipeStartY = y;
    } else if (!s_swipeConsumed) {
      int16_t dy = y - s_swipeStartY;
      // Swipe DOWN from top Status Bar (y <= 56) -> Pull open Action Drawer!
      if (!s_actionDrawer && s_swipeStartY <= 56 && dy >= 36) {
        s_swipeConsumed = true;
        s_pendingOpenDrawer = true;
      }
      // Swipe UP inside Action Drawer -> Close Action Drawer!
      else if (s_actionDrawer && dy <= -44) {
        s_swipeConsumed = true;
        s_pendingCloseDrawer = true;
      }
    }
  } else {
    s_swipeTracking = false;
    s_swipeConsumed = false;
  }
}

static void closeActionDrawer() {
  if (s_actionDrawer) {
    lv_anim_delete(s_actionDrawer, nullptr);
    lv_obj_delete(s_actionDrawer);
    s_actionDrawer = nullptr;
  }
}

static void toggleActionDrawer() {
  if (s_actionDrawer) { closeActionDrawer(); return; }
  const auto& th = ThemeEngine::current();

  s_actionDrawer = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_actionDrawer, 800, 444);
  lv_obj_set_pos(s_actionDrawer, 0, 36);
  lv_obj_set_style_bg_color(s_actionDrawer, UIKit::C(th.bg), 0);
  lv_obj_set_style_bg_opa(s_actionDrawer, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(s_actionDrawer, 0, 0);
  lv_obj_set_style_pad_all(s_actionDrawer, 20, 0);
  lv_obj_remove_flag(s_actionDrawer, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* hdr = lv_label_create(s_actionDrawer);
  lv_label_set_text(hdr, "CENTRO DE ACCIONES");
  lv_obj_set_style_text_font(hdr, &font_doto_28, 0);
  lv_obj_set_style_text_color(hdr, UIKit::C(th.text), 0);

  lv_obj_t* closeBtn = lv_btn_create(s_actionDrawer);
  lv_obj_set_size(closeBtn, 110, 36);
  lv_obj_align(closeBtn, LV_ALIGN_TOP_RIGHT, 0, 0);
  UIKit::styleFlatBox(closeBtn, th.surface2, th.border, 2);
  lv_obj_t* cl = lv_label_create(closeBtn);
  lv_label_set_text(cl, "CERRAR X");
  lv_obj_set_style_text_font(cl, &font_sm_12, 0);
  lv_obj_set_style_text_color(cl, UIKit::C(th.text), 0);
  lv_obj_center(cl);
  lv_obj_add_event_cb(closeBtn, [](lv_event_t*) { closeActionDrawer(); }, LV_EVENT_CLICKED, nullptr);

  auto makeQuickTile = [&](int col, int row, const char* title, const char* state, bool active, lv_event_cb_t cb) {
    lv_obj_t* t = lv_btn_create(s_actionDrawer);
    lv_obj_set_size(t, 240, 108);
    lv_obj_set_pos(t, col * 258, 56 + row * 124);
    UIKit::styleFlatBox(t, active ? th.accent : th.surface, active ? th.accent : th.border, 2);
    lv_obj_set_style_pad_all(t, 14, 0);

    lv_obj_t* lt = lv_label_create(t);
    lv_label_set_text(lt, title);
    lv_obj_set_style_text_font(lt, &font_sg_20, 0);
    lv_obj_set_style_text_color(lt, UIKit::C(active ? 0xFFFFFF : th.text), 0);
    lv_obj_align(lt, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t* ls = lv_label_create(t);
    lv_label_set_text(ls, state);
    lv_obj_set_style_text_font(ls, &font_sm_12, 0);
    lv_obj_set_style_text_color(ls, UIKit::C(active ? 0xF0F0F0 : th.muted), 0);
    lv_obj_align(ls, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    lv_obj_add_event_cb(t, cb, LV_EVENT_CLICKED, nullptr);
  };

  bool wifiOn = NetServices::g_wifiEnabled;
  makeQuickTile(0, 0, "Wi-Fi", wifiOn ? (WiFi.status() == WL_CONNECTED ? WiFi.SSID().c_str() : "ENCENDIDO") : "APAGADO", wifiOn,
    [](lv_event_t*) { NetServices::setWifiEnabled(!NetServices::g_wifiEnabled); closeActionDrawer(); toggleActionDrawer(); });

  makeQuickTile(1, 0, "Bluetooth LE", g_cfg.bleEnabled ? "ACTIVO (BLE 5.0)" : "APAGADO", g_cfg.bleEnabled,
    [](lv_event_t*) { NetServices::setBleEnabled(!g_cfg.bleEnabled); closeActionDrawer(); toggleActionDrawer(); });

  makeQuickTile(2, 0, "Cambiar Tema", th.name, true,
    [](lv_event_t*) {
      uint8_t next = (ThemeEngine::g_activeId + 1) % THEME_COUNT;
      g_cfg.themeId = next; g_cfg.save(); ThemeEngine::set(next);
      closeActionDrawer(); applyThemeAndRefresh();
    });

  makeQuickTile(0, 1, "Reiniciar", "REINICIO LIMPIO", false,
    [](lv_event_t*) { UIKit::systemReboot(); });

  makeQuickTile(1, 1, "Apagar", "SUSPENSIÓN PROFUNDA", false,
    [](lv_event_t*) { UIKit::systemPowerOff(); });

  makeQuickTile(2, 1, "Recovery", "ARRANQUE / SD FLASH", false,
    [](lv_event_t*) { UIKit::rebootToRecovery(); });

  lv_obj_t* foot = lv_obj_create(s_actionDrawer);
  lv_obj_set_size(foot, 756, 72);
  lv_obj_align(foot, LV_ALIGN_BOTTOM_MID, 0, -26);
  UIKit::styleFlatBox(foot, th.surface, th.border, 2);
  lv_obj_set_style_pad_all(foot, 10, 0);
  lv_obj_remove_flag(foot, LV_OBJ_FLAG_SCROLLABLE);

  char statBuf[220];
  snprintf(statBuf, sizeof(statBuf),
           "NOTHING-METRO v1.8 // %lu FPS (VSYNC) · PSRAM: %u KB · SRAM: %u KB\n"
           "RED // IP: %s  ·  MICROSD: %s (%llu MB)",
           (unsigned long)g_osCurrentFps,
           (unsigned)(ESP.getFreePsram() / 1024),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "0.0.0.0",
           BoardHAL::g_state.sd_ok ? "MONTADA" : "NO DETECTADA",
           (unsigned long long)BoardHAL::g_state.sd_total_mb);

  lv_obj_t* fl = lv_label_create(foot);
  lv_label_set_text(fl, statBuf);
  lv_obj_set_style_text_font(fl, &font_sm_14, 0);
  lv_obj_set_style_text_color(fl, UIKit::C(th.muted), 0);
  lv_obj_align(fl, LV_ALIGN_LEFT_MID, 4, 0);

  // Bottom Swipe-Up Drag Handle
  lv_obj_t* handle = lv_btn_create(s_actionDrawer);
  lv_obj_set_size(handle, 280, 22);
  lv_obj_align(handle, LV_ALIGN_BOTTOM_MID, 0, 4);
  lv_obj_set_style_bg_opa(handle, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(handle, 0, 0);
  lv_obj_set_style_pad_all(handle, 0, 0);
  lv_obj_add_event_cb(handle, [](lv_event_t*) { closeActionDrawer(); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* hPill = lv_obj_create(handle);
  lv_obj_set_size(hPill, 64, 4);
  lv_obj_align(hPill, LV_ALIGN_TOP_MID, 0, 2);
  UIKit::styleFlatBox(hPill, th.accent, th.accent, 2);
  lv_obj_remove_flag(hPill, LV_OBJ_FLAG_CLICKABLE);

  lv_obj_t* hLbl = lv_label_create(handle);
  lv_label_set_text(hLbl, "DESLIZA ARRIBA PARA CERRAR");
  lv_obj_set_style_text_font(hLbl, &font_sm_12, 0);
  lv_obj_set_style_text_color(hLbl, UIKit::C(th.muted), 0);
  lv_obj_align(hLbl, LV_ALIGN_BOTTOM_MID, 0, 0);

  // Smooth vertical pull-down animation from Status Bar!
  UIKit::animateSlideVertical(s_actionDrawer, -40, 36, 110);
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
    closeActionDrawer();
    UIKit::closeModalAndKeyboard();
    navigateTo(Page::START_TILES);
  }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* dot = lv_obj_create(homeArea);
  lv_obj_set_size(dot, 10, 10);
  lv_obj_align(dot, LV_ALIGN_LEFT_MID, 0, 0);
  UIKit::styleFlatBox(dot, th.accent, th.accent, LV_RADIUS_CIRCLE);

  lv_obj_t* brand = lv_label_create(homeArea);
  lv_label_set_text(brand, "NOTHING // METRO");
  lv_obj_set_style_text_font(brand, &font_sm_12, 0);
  lv_obj_set_style_text_color(brand, UIKit::C(th.text), 0);
  lv_obj_align(brand, LV_ALIGN_LEFT_MID, 18, 0);

  s_sbClock = lv_label_create(s_statusBar);
  lv_label_set_text(s_sbClock, "20:00");
  lv_obj_set_style_text_font(s_sbClock, &font_sm_14, 0);
  lv_obj_set_style_text_color(s_sbClock, UIKit::C(th.text), 0);
  lv_obj_align(s_sbClock, LV_ALIGN_CENTER, -36, 0);

  s_sbThemeTag = lv_label_create(s_statusBar);
  lv_label_set_text(s_sbThemeTag, th.code);
  lv_obj_set_style_text_font(s_sbThemeTag, &font_sm_12, 0);
  lv_obj_set_style_text_color(s_sbThemeTag, UIKit::C(th.accent), 0);
  lv_obj_align(s_sbThemeTag, LV_ALIGN_CENTER, 34, 0);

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

  // Subtle Nothing-style swipe-down pill cue at bottom center of status bar (no MENU button!)
  lv_obj_t* swipeCue = lv_obj_create(s_statusBar);
  lv_obj_set_size(swipeCue, 44, 3);
  lv_obj_align(swipeCue, LV_ALIGN_BOTTOM_MID, 0, -1);
  UIKit::styleFlatBox(swipeCue, th.border, th.border, 2);
  lv_obj_remove_flag(swipeCue, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(swipeCue, LV_OBJ_FLAG_SCROLLABLE);
}

static void buildBootScreen() {
  const auto& th = ThemeEngine::current();
  s_bootOverlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_bootOverlay, 800, 480);
  UIKit::styleFlatBox(s_bootOverlay, 0x000000, 0x000000, 0);
  lv_obj_remove_flag(s_bootOverlay, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* topTag = lv_label_create(s_bootOverlay);
  lv_label_set_text(topTag, "NOTHING // METRO OS v1.8  ·  VSYNC · QR YTM · SWIPE UI");
  lv_obj_set_style_text_font(topTag, &font_sm_12, 0);
  lv_obj_set_style_text_color(topTag, UIKit::C(0x666666), 0);
  lv_obj_align(topTag, LV_ALIGN_TOP_MID, 0, 32);

  lv_obj_t* hero1 = lv_label_create(s_bootOverlay);
  lv_label_set_text(hero1, "NOTHING");
  lv_obj_set_style_text_font(hero1, &font_doto_48, 0);
  lv_obj_set_style_text_color(hero1, UIKit::C(0xFFFFFF), 0);
  lv_obj_align(hero1, LV_ALIGN_CENTER, -120, -48);

  lv_obj_t* hero2 = lv_label_create(s_bootOverlay);
  lv_label_set_text(hero2, "METRO");
  lv_obj_set_style_text_font(hero2, &font_doto_48, 0);
  lv_obj_set_style_text_color(hero2, UIKit::C(th.accent), 0);
  lv_obj_align(hero2, LV_ALIGN_CENTER, 132, -48);

  lv_obj_t* dot = lv_obj_create(s_bootOverlay);
  lv_obj_set_size(dot, 12, 12);
  lv_obj_align(dot, LV_ALIGN_CENTER, 16, -48);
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
  lv_label_set_text(s_bootStepLbl, "CARGANDO MOTOR METRO v1.8...");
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

void navigateTo(Page page, SettingsTab tab) {
  Page prevPage = s_currentPage;
  bool shouldAnimate = (prevPage != Page::BOOT && prevPage != page);
  int slideDir = (page == Page::START_TILES) ? -1 : 1;

  // 1. Destroy previous app COMPLETELY (frees 100% of its widgets & timers!)
  if (s_activeApp) {
    s_activeApp->onDestroy();
    s_activeApp = nullptr;
  }
  UIKit::closeModalAndKeyboard();
  lv_anim_delete(s_content, nullptr);
  lv_obj_clean(s_content);
  lv_obj_set_pos(s_content, 0, 36);

  // 2. Instantiate ONLY the requested modular app
  s_currentPage = page;
  s_settingsTab = tab;
  s_activeApp = resolveApp(page);
  if (s_activeApp) {
    s_activeApp->onCreate(s_content, tab);
  }

  // 3. Play lightweight, zero-stutter Metro entrance choreography!
  if (shouldAnimate) {
    UIKit::animateMetroEntrance(s_content, slideDir);
  }
}

void applyThemeAndRefresh() {
  const auto& th = ThemeEngine::current();
  lv_obj_set_style_bg_color(s_root, UIKit::C(th.bg), 0);
  if (s_content) lv_obj_set_style_bg_color(s_content, UIKit::C(th.bg), 0);
  buildStatusBar();
  if (s_bootFinished) {
    navigateTo(s_currentPage, s_settingsTab);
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

  buildBootScreen();
}

void tick() {
  static uint32_t lastBootStep = 0;
  static uint32_t lastBarRefresh = 0;
  uint32_t now = millis();

  UIKit::tickToast();

  // 1. Animated Bootscreen Sequence
  if (!s_bootFinished) {
    if (now - lastBootStep >= 50) {
      lastBootStep = now;
      s_bootProgress += 5;
      if (s_bootProgress > 100) s_bootProgress = 100;
      if (s_bootBar) lv_bar_set_value(s_bootBar, s_bootProgress, LV_ANIM_ON);
      if (s_bootPctLbl) {
        char pb[16]; snprintf(pb, sizeof(pb), "%02d%%", s_bootProgress);
        lv_label_set_text(s_bootPctLbl, pb);
      }
      if (s_bootStepLbl) {
        if (s_bootProgress < 25)      lv_label_set_text(s_bootStepLbl, "HAL // DUAL-FB VSYNC @ 16MHZ · DIRTY SYNC");
        else if (s_bootProgress < 50) lv_label_set_text(s_bootStepLbl, BoardHAL::g_state.sd_ok ? "STORAGE // MICROSD CMD0 HOT-PLUG ACTIVO" : "STORAGE // CMD0 HOT-PLUG SD LISTO");
        else if (s_bootProgress < 75) lv_label_set_text(s_bootStepLbl, "MEDIA // BLE HID REMOTE + QR YTM BRIDGE");
        else if (s_bootProgress < 96) lv_label_set_text(s_bootStepLbl, "NET // WI-FI · BLE 5.0 · METRONET v1.8");
        else                          lv_label_set_text(s_bootStepLbl, "SHELL // ABRIENDO METRO START SCREEN");
      }
      if (s_bootProgress >= 100) {
        s_bootFinished = true;
        if (s_bootOverlay) { lv_obj_delete(s_bootOverlay); s_bootOverlay = nullptr; }
        navigateTo(Page::START_TILES);
      }
    }
    return;
  }

  // 1b. Handle Top-Bar Swipe-Down / Drawer Swipe-Up gestures safely on LVGL thread
  if (s_pendingOpenDrawer) {
    s_pendingOpenDrawer = false;
    if (!s_actionDrawer) toggleActionDrawer();
  }
  if (s_pendingCloseDrawer) {
    s_pendingCloseDrawer = false;
    closeActionDrawer();
  }

  // 2. Real-time MicroSD Hot-Plug Event Handler (reloads SD data without reboot!)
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
      navigateTo(Page::SETTINGS, SettingsTab::SYSTEM_SD);
    }
  }

  // 3. Tick ONLY the single active modular app!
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
    if (s_sbClock) lv_label_set_text(s_sbClock, tBuf);

    if (s_sbWifi) {
      if (!NetServices::g_wifiEnabled) {
        lv_label_set_text(s_sbWifi, "WIFI-");
        lv_obj_set_style_text_color(s_sbWifi, UIKit::C(th.muted), 0);
      } else if (WiFi.status() == WL_CONNECTED) {
        char wb[20]; snprintf(wb, sizeof(wb), "WF %d", (int)WiFi.RSSI());
        lv_label_set_text(s_sbWifi, wb);
        lv_obj_set_style_text_color(s_sbWifi, UIKit::C(th.text), 0);
      } else {
        lv_label_set_text(s_sbWifi, "WI-FI");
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
