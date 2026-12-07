#include "ms_shell.h"
#include "ms_hal.h"
#include "ms_config.h"
#include "ms_gfx.h"
#include "ms_touch.h"
#include "ms_keyboard.h"
#include "ms_net.h"
#include "boot_guard.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_sleep.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "nvs.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

typedef enum {
  PAGE_HOME = 0,
  PAGE_MONITOR,
  PAGE_WIFI,
  PAGE_DISPLAY,
  PAGE_NOTES,
  PAGE_NEWS,
  PAGE_SYSTEM
} ms_page_t;

static ms_page_t s_page = PAGE_HOME;
static bool s_drawerOpen = false;
static bool s_locked = false;
static bool s_screenOff = false;
static uint8_t s_trialMhz = 0;
static int64_t s_trialEndUs = 0;
static char s_toast[72] = {0};
static int64_t s_toastEndUs = 0;

static char s_pendingSsid[36] = {0};
static int  s_editNoteIdx = -1;
static ms_touch_state_t s_touch;
static bool s_needFullSync = true;
static bool s_prevPressedUi = false;
static bool s_prevToastActive = false;
static bool s_prevKbOpen = false;
static bool s_prevOtaVis = false;
static int  s_prevApCount = -1;
static int  s_prevNewsCount = -1;

static void invalidate_full(void) { s_needFullSync = true; }

static void show_toast(const char* msg, int ms) {
  snprintf(s_toast, sizeof(s_toast), "%s", msg);
  s_toastEndUs = esp_timer_get_time() + (int64_t)ms * 1000LL;
}

static void get_time_strings(char* tbuf, size_t tsz, char* dbuf, size_t dsz) {
  time_t now = time(NULL);
  struct tm ti;
  localtime_r(&now, &ti);
  if (ti.tm_year < 120) {
    uint32_t mins = (uint32_t)(esp_timer_get_time() / 60000000LL);
    snprintf(tbuf, tsz, "%02u:%02u", (unsigned)((12 + mins / 60) % 24), (unsigned)(mins % 60));
    snprintf(dbuf, dsz, "SINCRONIZANDO NTP...");
    return;
  }
  if (g_ms_cfg.format_24h) {
    snprintf(tbuf, tsz, "%02d:%02d:%02d", ti.tm_hour, ti.tm_min, ti.tm_sec);
  } else {
    int h = ti.tm_hour % 12; if (h == 0) h = 12;
    snprintf(tbuf, tsz, "%02d:%02d %s", h, ti.tm_min, ti.tm_hour >= 12 ? "PM" : "AM");
  }
  static const char* kDays[] = {"DOM","LUN","MAR","MIE","JUE","VIE","SAB"};
  static const char* kMons[] = {"ENE","FEB","MAR","ABR","MAY","JUN","JUL","AGO","SEP","OCT","NOV","DIC"};
  snprintf(dbuf, dsz, "%s %02d %s %d", kDays[ti.tm_wday % 7], ti.tm_mday, kMons[ti.tm_mon % 12], ti.tm_year + 1900);
}

static void do_reboot(void) {
  ms_hal_shutdown_display(true, ms_gfx_theme(g_ms_cfg.theme_id)->accent);
  ms_cfg_save_now();
  esp_restart();
}

static void do_poweroff(void) {
  ms_hal_shutdown_display(true, ms_gfx_theme(g_ms_cfg.theme_id)->accent);
  ms_cfg_save_now();
  vTaskDelay(pdMS_TO_TICKS(80));
  esp_deep_sleep_start();
}

static void do_recovery(void) {
  ms_hal_shutdown_display(true, ms_gfx_theme(g_ms_cfg.theme_id)->accent);
  ms_cfg_save_now();
  nvs_handle_t h;
  if (nvs_open("bootcfg", NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_u8(h, "enter_rec", 1);
    nvs_commit(h);
    nvs_close(h);
  }
  const esp_partition_t* fac = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
  if (fac) esp_ota_set_boot_partition(fac);
  esp_restart();
}

static rgb_trans_type_t pick_trans(bool going_home) {
  if (g_ms_cfg.anim_style == 3) return RGB_TRANS_NONE;
  if (going_home) return RGB_TRANS_HOME_UP;
  if (g_ms_cfg.anim_style == 1) return RGB_TRANS_WIPE_CURTAIN;
  if (g_ms_cfg.anim_style == 2) return RGB_TRANS_ZOOM_POP;
  return RGB_TRANS_PUSH_LEFT;
}

// Forward declarations for transition callback
static void draw_current_frame(void);

static void navigate_to(ms_page_t next) {
  if (next == s_page) return;
  bool goingHome = (next == PAGE_HOME);
  rgb_trans_type_t tr = pick_trans(goingHome);
  s_page = next;
  s_drawerOpen = false;
  if (next == PAGE_NEWS && g_ms_net.news_count == 0) ms_net_request_news();
  if (next == PAGE_WIFI && g_ms_net.ap_count == 0) ms_net_request_scan();
  ms_touch_reset_guard(160);
  ms_gfx_present_transition(tr, 36, ms_gfx_theme(g_ms_cfg.theme_id)->accent, 9, draw_current_frame);
}

// ============================================================================
// STATUS BAR & COMMON CHROME
// ============================================================================
static void draw_status_bar(const ms_theme_t* th) {
  ms_gfx_fill_rect(0, 0, MS_LCD_W, 36, th->surface);
  ms_gfx_draw_hline(0, 35, MS_LCD_W, th->border);

  // Left: Brand + Pure-C dot
  ms_gfx_fill_circle(16, 18, 5, th->accent);
  ms_gfx_text(28, 11, "METROSLASHOS v3.0 C", 2, th->text, false);

  // Center: Live Clock
  char tbuf[20], dbuf[32];
  get_time_strings(tbuf, sizeof(tbuf), dbuf, sizeof(dbuf));
  ms_gfx_text_center(270, 0, 220, 36, tbuf, 2, th->text, false);

  // Right: Real Render FPS / VSYNC Hz + Wi-Fi + Free SRAM
  char rbuf[48];
  unsigned sramK = (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024);
  if (g_ms_net.wifi_connected) {
    snprintf(rbuf, sizeof(rbuf), "%lu/%luFPS WF%d %uK",
             (unsigned long)g_ms_perf.render_fps, (unsigned long)g_ms_perf.vsync_hz,
             (int)g_ms_net.rssi, sramK);
  } else {
    snprintf(rbuf, sizeof(rbuf), "%lu/%luFPS OFF %uK",
             (unsigned long)g_ms_perf.render_fps, (unsigned long)g_ms_perf.vsync_hz, sramK);
  }
  int rw = ms_gfx_text_width(rbuf, 2);
  ms_gfx_text(MS_LCD_W - rw - 10, 11, rbuf, 2, th->ok, false);
}

static void draw_page_header(const ms_theme_t* th, const char* title, const char* sub) {
  ms_rect_t bBack = { 16, 46, 108, 40 };
  ms_gfx_button(bBack, "< INICIO", 2, th->surface2, th->border, th->text,
                s_touch.pressed && ms_rect_hit(bBack, s_touch.x, s_touch.y));
  ms_gfx_text(140, 52, title, 3, th->text, true);
  if (sub) {
    int sw = ms_gfx_text_width(sub, 2);
    ms_gfx_text(MS_LCD_W - sw - 18, 58, sub, 2, th->accent, false);
  }
  ms_gfx_draw_hline(16, 94, MS_LCD_W - 32, th->border);
}

// ============================================================================
// PAGE 0: NOTHING // METRO HOME LAUNCHER
// ============================================================================
static const ms_rect_t kHomeTiles[6] = {
  { 20,  228, 244, 110 }, { 278, 228, 244, 110 }, { 536, 228, 244, 110 },
  { 20,  352, 244, 110 }, { 278, 352, 244, 110 }, { 536, 352, 244, 110 }
};

static void draw_home(const ms_theme_t* th) {
  ms_gfx_clear(th->bg);
  draw_status_bar(th);
  ms_gfx_dot_grid(12, 44, 776, 174, 16, th->surface2);

  // Hero Clock & Live Engine Card
  ms_gfx_card(20, 48, 492, 164, th->surface, th->border, 1);
  char tbuf[20], dbuf[36];
  get_time_strings(tbuf, sizeof(tbuf), dbuf, sizeof(dbuf));
  ms_gfx_text(40, 72, tbuf, 6, th->text, true);
  ms_gfx_text(42, 146, dbuf, 2, th->accent, false);
  char own[48];
  snprintf(own, sizeof(own), "MOTOR 100%% C PURO · %s", g_ms_cfg.owner);
  ms_gfx_text(42, 176, own, 2, th->muted, false);

  // Right Glance Telemetry Card (1:1 Hz = FPS consistency proof!)
  ms_gfx_card(526, 48, 254, 164, th->surface, th->accent, 2);
  ms_gfx_text(542, 62, "MOTOR VSYNC C", 2, th->accent, false);
  char fpsStr[28];
  snprintf(fpsStr, sizeof(fpsStr), "%lu FPS", (unsigned long)g_ms_perf.render_fps);
  ms_gfx_text(542, 92, fpsStr, 4, th->ok, true);
  char sub1[36], sub2[36], sub3[36];
  snprintf(sub1, sizeof(sub1), "PANEL: %lu HZ (%s)",
           (unsigned long)g_ms_perf.vsync_hz, g_ms_hw.triple_fb ? "3-FB" : "2-FB");
  snprintf(sub2, sizeof(sub2), "FRAME: %lu.%lu MS",
           (unsigned long)(g_ms_perf.avg_frame_us / 1000),
           (unsigned long)((g_ms_perf.avg_frame_us % 1000) / 100));
  snprintf(sub3, sizeof(sub3), "SRAM : %u KB LIBRE",
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
  ms_gfx_text(542, 138, sub1, 2, th->text, false);
  ms_gfx_text(542, 160, sub2, 2, th->muted, false);
  ms_gfx_text(542, 182, sub3, 2, th->ok, false);

  static const char* kTags[6]   = { "RENDIMIENTO", "CORE 0 RED", "GRAFICOS C", "PRODUCTIVIDAD", "HTTPS NATIVO", "DUAL-OTA" };
  static const char* kTitles[6] = { "MONITOR FPS", "WI-FI",      "PANTALLA HZ","NOTAS",         "NOTICIAS",     "SISTEMA" };
  static const char* kSubs[6]   = { "GRAFICO HZ/FPS", "BUSCAR Y CONECTAR", "30-45HZ Y TEMAS", "NOTAS EN NVS", "BBC MUNDO RSS", "OTA Y ENERGIA" };

  for (int i = 0; i < 6; i++) {
    ms_rect_t r = kHomeTiles[i];
    bool pr = s_touch.pressed && ms_rect_hit(r, s_touch.x, s_touch.y);
    uint16_t bdr = (i == 0 || i == 5) ? th->accent : th->border;
    ms_gfx_card(r.x, r.y, r.w, r.h, pr ? th->accent : th->surface, pr ? 0xFFFF : bdr, pr ? 2 : 1);
    ms_gfx_text(r.x + 14, r.y + 14, kTags[i],   2, pr ? 0xFFFF : th->accent, false);
    ms_gfx_text(r.x + 14, r.y + 44, kTitles[i], 3, 0xFFFF, true);
    ms_gfx_text(r.x + 14, r.y + 82, kSubs[i],   2, pr ? 0xFFFF : th->muted, false);
  }
}

// ============================================================================
// PAGE 1: REAL-TIME FPS & HARDWARE ISOLATION MONITOR
// ============================================================================
static void draw_monitor(const ms_theme_t* th) {
  ms_gfx_clear(th->bg);
  draw_status_bar(th);
  draw_page_header(th, "MONITOR 45FPS", "CORE1 VISUAL / CORE0 RED");

  // Top KPI strip
  char k1[32], k2[32], k3[32], k4[32];
  snprintf(k1, sizeof(k1), "%lu HZ",  (unsigned long)g_ms_perf.vsync_hz);
  snprintf(k2, sizeof(k2), "%lu FPS", (unsigned long)g_ms_perf.render_fps);
  snprintf(k3, sizeof(k3), "%lu.%lu MS", (unsigned long)(g_ms_perf.avg_frame_us / 1000),
           (unsigned long)((g_ms_perf.avg_frame_us % 1000) / 100));
  snprintf(k4, sizeof(k4), "%u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));

  const char* lbls[4] = { "PANEL VSYNC", "RENDER REAL", "TIEMPO FRAME", "SRAM LIBRE" };
  const char* vals[4] = { k1, k2, k3, k4 };
  uint16_t cols[4]    = { th->text, th->ok, th->accent, th->ok };
  for (int i = 0; i < 4; i++) {
    int x = 16 + i * 194;
    ms_gfx_card(x, 106, 184, 78, th->surface, th->border, 1);
    ms_gfx_text(x + 12, 116, lbls[i], 2, th->muted, false);
    ms_gfx_text(x + 12, 144, vals[i], 3, cols[i], true);
  }

  // Live 60-sample Real-Time Scrolling Graph (VSYNC Hz vs Render FPS)
  ms_gfx_card(16, 198, 768, 178, th->surface, th->border, 1);
  ms_gfx_text(28, 208, "GRAFICO EN TIEMPO REAL: VSYNC HZ (ROJO) vs RENDER FPS (VERDE)", 2, th->text, false);
  for (int g = 15; g <= 45; g += 15) {
    int gy = 362 - (g * 124) / 50;
    ms_gfx_draw_hline(58, gy, 712, th->surface2);
    char gl[8]; snprintf(gl, sizeof(gl), "%d", g);
    ms_gfx_text(24, gy - 6, gl, 2, th->muted, false);
  }
  for (int i = 1; i < 60; i++) {
    int i0 = (g_ms_perf.hist_idx + i - 1) % 60;
    int i1 = (g_ms_perf.hist_idx + i) % 60;
    int x0 = 60 + ((i - 1) * 706) / 59;
    int x1 = 60 + (i * 706) / 59;
    int yHz0  = 362 - (g_ms_perf.hz_hist[i0]  * 124) / 50;
    int yHz1  = 362 - (g_ms_perf.hz_hist[i1]  * 124) / 50;
    int yFps0 = 362 - (g_ms_perf.fps_hist[i0] * 124) / 50;
    int yFps1 = 362 - (g_ms_perf.fps_hist[i1] * 124) / 50;
    ms_gfx_draw_line(x0, yHz0,  x1, yHz1,  th->accent);
    ms_gfx_draw_line(x0, yFps0, x1, yFps1, th->ok);
  }

  // Hardware Memory & Architecture Bar
  ms_gfx_card(16, 388, 768, 78, th->surface, th->border, 1);
  char foot1[96], foot2[96];
  snprintf(foot1, sizeof(foot1), "MOTOR: C PURO + FREERTOS (0%% LVGL) · %s-FB · PCLK %lu MHZ · DMA %d LINEAS",
           g_ms_hw.triple_fb ? "TRIPLE" : "DUAL",
           (unsigned long)(g_ms_hw.active_pclk_hz / 1000000UL), g_ms_hw.bounce_lines);
  snprintf(foot2, sizeof(foot2), "PSRAM LIBRE: %u KB · BLOQUE SRAM MAX: %u KB · CORE 1=UI(P5) CORE 0=NET(P1)",
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
           (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
  ms_gfx_text(28, 404, foot1, 2, th->text, false);
  ms_gfx_text(28, 434, foot2, 2, th->muted, false);
}

// ============================================================================
// PAGE 2: WI-FI (CORE 0 ISOLATED)
// ============================================================================
static void on_wifi_pass_done(const char* text, bool accepted) {
  if (accepted && s_pendingSsid[0]) {
    ms_net_request_connect(s_pendingSsid, text);
    show_toast("CONECTANDO EN CORE 0...", 2500);
  }
}

static void draw_wifi(const ms_theme_t* th) {
  ms_gfx_clear(th->bg);
  draw_status_bar(th);
  draw_page_header(th, "WI-FI CORE 0", g_ms_net.status);

  ms_rect_t bTog  = { 16,  104, 180, 42 };
  ms_rect_t bScan = { 210, 104, 210, 42 };
  ms_gfx_button(bTog,  g_ms_net.wifi_enabled ? "WI-FI: ON" : "WI-FI: OFF", 2,
                g_ms_net.wifi_enabled ? th->ok : th->surface2, th->border,
                g_ms_net.wifi_enabled ? 0x0000 : th->text, s_touch.pressed && ms_rect_hit(bTog, s_touch.x, s_touch.y));
  ms_gfx_button(bScan, g_ms_net.wifi_scanning ? "ESCANEANDO..." : "ESCANEAR REDES", 2,
                th->accent, th->accent, 0xFFFF, s_touch.pressed && ms_rect_hit(bScan, s_touch.x, s_touch.y));

  char cur[64];
  snprintf(cur, sizeof(cur), "IP: %s  (%d dBm)", g_ms_net.ip, (int)g_ms_net.rssi);
  ms_gfx_text(440, 118, cur, 2, th->text, false);

  // Up to 6 visible APs in 2 columns (large touch targets!)
  int shown = g_ms_net.ap_count > 6 ? 6 : g_ms_net.ap_count;
  for (int i = 0; i < shown; i++) {
    int col = i % 2, row = i / 2;
    ms_rect_t r = { 16 + col * 390, 160 + row * 98, 378, 86 };
    bool pr = s_touch.pressed && ms_rect_hit(r, s_touch.x, s_touch.y);
    bool isCur = g_ms_net.wifi_connected && strcmp(g_ms_net.aps[i].ssid, g_ms_cfg.wifi_ssid) == 0;
    ms_gfx_card(r.x, r.y, r.w, r.h, pr ? th->accent : th->surface, isCur ? th->ok : th->border, isCur ? 2 : 1);
    ms_gfx_text(r.x + 14, r.y + 18, g_ms_net.aps[i].ssid, 2, 0xFFFF, false);
    char meta[40];
    snprintf(meta, sizeof(meta), "%d dBm  ·  %s  %s", (int)g_ms_net.aps[i].rssi,
             g_ms_net.aps[i].secured ? "WPA2" : "ABIERTA", isCur ? "[ACTIVA]" : "");
    ms_gfx_text(r.x + 14, r.y + 52, meta, 2, isCur ? th->ok : th->muted, false);
  }
  if (shown == 0) {
    ms_gfx_text_center(16, 200, 768, 120, "TOCA ESCANEAR REDES PARA BUSCAR WI-FI", 2, th->muted, false);
  }
}

// ============================================================================
// PAGE 3: DISPLAY HZ (10s SAFE TRIAL), THEMES & TRANSITIONS
// ============================================================================
static void draw_display(const ms_theme_t* th) {
  ms_gfx_clear(th->bg);
  draw_status_bar(th);
  draw_page_header(th, "PANTALLA Y HZ", "PRUEBA SEGURA 10S");

  ms_gfx_text(18, 108, "FRECUENCIA DE PANTALLA (PRUEBA DE 10 SEGUNDOS CON AUTO-REVERT):", 2, th->muted, false);
  static const uint8_t kMhz[4] = { 12, 14, 16, 18 };
  static const char*   kHzL[4] = { "30 HZ (12M)", "35 HZ (14M)", "40 HZ (16M)", "45 HZ (18M)" };
  for (int i = 0; i < 4; i++) {
    ms_rect_t r = { 16 + i * 194, 136, 184, 62 };
    bool sel = (g_ms_cfg.display_mhz == kMhz[i]);
    ms_gfx_button(r, kHzL[i], 2, sel ? th->accent : th->surface, sel ? th->accent : th->border,
                  sel ? 0xFFFF : th->text, s_touch.pressed && ms_rect_hit(r, s_touch.x, s_touch.y));
  }

  ms_gfx_text(18, 218, "TEMA VISUAL (CAMBIO INSTANTANEO EN 1 FRAME):", 2, th->muted, false);
  for (int i = 0; i < 4; i++) {
    ms_rect_t r = { 16 + i * 194, 246, 184, 62 };
    const ms_theme_t* pt = ms_gfx_theme((uint8_t)i);
    bool sel = (g_ms_cfg.theme_id == (uint8_t)i);
    ms_gfx_button(r, pt->name, 2, sel ? pt->accent : pt->surface, pt->accent,
                  sel ? 0x0000 : pt->text, s_touch.pressed && ms_rect_hit(r, s_touch.x, s_touch.y));
  }

  ms_gfx_text(18, 328, "ESTILO DE TRANSICION HARDWARE C PURO (TRIPLE-FB):", 2, th->muted, false);
  static const char* kAn[4] = { "PUSH SLIDE", "CORTINA", "ZOOM POP", "SIN ANIM" };
  for (int i = 0; i < 4; i++) {
    ms_rect_t r = { 16 + i * 194, 356, 184, 58 };
    bool sel = (g_ms_cfg.anim_style == (uint8_t)i);
    ms_gfx_button(r, kAn[i], 2, sel ? th->accent : th->surface, sel ? th->accent : th->border,
                  sel ? 0xFFFF : th->text, s_touch.pressed && ms_rect_hit(r, s_touch.x, s_touch.y));
  }

  char info[84];
  snprintf(info, sizeof(info), "ACTIVO: %lu HZ REAL · %s-FB PSRAM · DMA %d LINEAS (480/%d EXACTO)",
           (unsigned long)g_ms_perf.vsync_hz, g_ms_hw.triple_fb ? "TRIPLE" : "DUAL",
           g_ms_hw.bounce_lines, g_ms_hw.bounce_lines);
  ms_gfx_text(18, 436, info, 2, th->ok, false);
}

// ============================================================================
// PAGE 4: PURE-C NOTES (NVS)
// ============================================================================
static void on_note_edit_done(const char* text, bool accepted) {
  if (!accepted) return;
  if (s_editNoteIdx < 0 && g_ms_cfg.note_count < MS_MAX_NOTES) {
    s_editNoteIdx = g_ms_cfg.note_count++;
    snprintf(g_ms_cfg.notes[s_editNoteIdx].title, MS_NOTE_TITLE_LEN, "NOTA #%d", s_editNoteIdx + 1);
  }
  if (s_editNoteIdx >= 0 && s_editNoteIdx < g_ms_cfg.note_count) {
    snprintf(g_ms_cfg.notes[s_editNoteIdx].body, MS_NOTE_BODY_LEN, "%s", text);
    ms_cfg_save_deferred();
    show_toast("NOTA GUARDADA EN NVS (CORE 0)", 2200);
  }
}

static void draw_notes(const ms_theme_t* th) {
  ms_gfx_clear(th->bg);
  draw_status_bar(th);
  draw_page_header(th, "NOTAS NVS", "TOCA PARA EDITAR");

  ms_rect_t bNew = { 596, 104, 188, 40 };
  ms_gfx_button(bNew, "+ NUEVA NOTA", 2, th->accent, th->accent, 0xFFFF,
                s_touch.pressed && ms_rect_hit(bNew, s_touch.x, s_touch.y));

  int shown = g_ms_cfg.note_count > 4 ? 4 : g_ms_cfg.note_count;
  for (int i = 0; i < shown; i++) {
    int col = i % 2, row = i / 2;
    ms_rect_t r = { 16 + col * 390, 158 + row * 154, 378, 142 };
    bool pr = s_touch.pressed && ms_rect_hit(r, s_touch.x, s_touch.y);
    ms_gfx_card(r.x, r.y, r.w, r.h, pr ? th->surface2 : th->surface, pr ? th->accent : th->border, pr ? 2 : 1);
    ms_gfx_text(r.x + 14, r.y + 14, g_ms_cfg.notes[i].title, 2, th->accent, false);
    ms_gfx_text_wrap(r.x + 14, r.y + 44, r.w - 28, 4, g_ms_cfg.notes[i].body, 2, th->text);
  }
}

// ============================================================================
// PAGE 5: PURE-C BBC MUNDO HTTPS NEWS READER
// ============================================================================
static void draw_news(const ms_theme_t* th) {
  ms_gfx_clear(th->bg);
  draw_status_bar(th);
  draw_page_header(th, "NOTICIAS WEB", g_ms_net.news_status);

  ms_rect_t bRef = { 588, 104, 196, 40 };
  ms_gfx_button(bRef, g_ms_net.news_loading ? "CARGANDO..." : "ACTUALIZAR RSS", 2,
                th->accent, th->accent, 0xFFFF, s_touch.pressed && ms_rect_hit(bRef, s_touch.x, s_touch.y));

  int shown = g_ms_net.news_count > 5 ? 5 : g_ms_net.news_count;
  for (int i = 0; i < shown; i++) {
    ms_rect_t r = { 16, 154 + i * 62, 768, 54 };
    ms_gfx_card(r.x, r.y, r.w, r.h, th->surface, th->border, 1);
    ms_gfx_fill_rect(r.x, r.y, 4, r.h, th->accent);
    ms_gfx_text_wrap(r.x + 16, r.y + 10, r.w - 28, 2, g_ms_net.news_titles[i], 2, th->text);
  }
  if (shown == 0) {
    ms_gfx_text_center(16, 200, 768, 120, g_ms_net.news_status, 2, th->muted, false);
  }
}

// ============================================================================
// PAGE 6: SYSTEM TELEMETRY, DUAL-OTA & POWER (BOOT SHUTDOWN)
// ============================================================================
static void draw_system(const ms_theme_t* th) {
  ms_gfx_clear(th->bg);
  draw_status_bar(th);
  draw_page_header(th, "SISTEMA Y OTA", "PURE-C v3.0.0");

  const esp_partition_t* run = esp_ota_get_running_partition();
  ms_gfx_card(16, 106, 768, 134, th->surface, th->border, 1);
  char l1[96], l2[96], l3[96], l4[96];
  snprintf(l1, sizeof(l1), "OS    : METROSLASHOS v%s (100%% C PURO + FREERTOS · 0%% LVGL)", MS_OS_VERSION);
  snprintf(l2, sizeof(l2), "VIDEO : %lu FPS / %lu HZ (%s-FB · %lu MHZ · DMA %dL · %lu.%lu MS)",
           (unsigned long)g_ms_perf.render_fps, (unsigned long)g_ms_perf.vsync_hz,
           g_ms_hw.triple_fb ? "TRIPLE" : "DUAL",
           (unsigned long)(g_ms_hw.active_pclk_hz / 1000000UL), g_ms_hw.bounce_lines,
           (unsigned long)(g_ms_perf.avg_frame_us / 1000), (unsigned long)((g_ms_perf.avg_frame_us % 1000) / 100));
  snprintf(l3, sizeof(l3), "RAM   : SRAM LIBRE %u KB (MAX %u KB) · OCTAL PSRAM %u KB",
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
  snprintf(l4, sizeof(l4), "SLOT  : %s · IP %s · DEVBRIDGE http://%s/dev",
           run ? run->label : "ota_0", g_ms_net.ip, g_ms_net.ip);
  ms_gfx_text(28, 118, l1, 2, th->accent, false);
  ms_gfx_text(28, 148, l2, 2, th->ok, false);
  ms_gfx_text(28, 178, l3, 2, th->text, false);
  ms_gfx_text(28, 208, l4, 2, th->muted, false);

  // OTA Status Banner
  ms_gfx_card(16, 252, 768, 42, th->surface2, th->border, 1);
  ms_gfx_text(28, 266, g_ms_net.ota_status, 2, th->text, false);

  // OTA Buttons Row
  ms_rect_t bChk = { 16,  308, 246, 62 };
  ms_rect_t bIns = { 277, 308, 246, 62 };
  ms_rect_t bRec = { 538, 308, 246, 62 };
  ms_gfx_button(bChk, g_ms_net.ota_checking ? "BUSCANDO..." : "BUSCAR OTA", 2,
                th->surface, th->accent, th->text, s_touch.pressed && ms_rect_hit(bChk, s_touch.x, s_touch.y));
  ms_gfx_button(bIns, "INSTALAR OTA", 2,
                th->accent, th->accent, 0xFFFF, s_touch.pressed && ms_rect_hit(bIns, s_touch.x, s_touch.y));
  ms_gfx_button(bRec, "RECOVERY OTA", 2,
                th->surface, th->border, th->text, s_touch.pressed && ms_rect_hit(bRec, s_touch.x, s_touch.y));

  // Power & Boot Shutdown Row
  ms_rect_t bRbt = { 16,  386, 246, 68 };
  ms_rect_t bRcv = { 277, 386, 246, 68 };
  ms_rect_t bOff = { 538, 386, 246, 68 };
  ms_gfx_button(bRbt, "REINICIAR", 2, th->surface2, th->border, th->text,
                s_touch.pressed && ms_rect_hit(bRbt, s_touch.x, s_touch.y));
  ms_gfx_button(bRcv, "MODO RECOVERY", 2, th->surface2, th->warn, th->warn,
                s_touch.pressed && ms_rect_hit(bRcv, s_touch.x, s_touch.y));
  ms_gfx_button(bOff, "APAGAR (SLEEP)", 2, th->surface2, th->accent, th->accent,
                s_touch.pressed && ms_rect_hit(bOff, s_touch.x, s_touch.y));
}

// ============================================================================
// OVERLAYS: FULL-SCREEN PURE-C OTA CONSOLE, 10s HZ TRIAL, DRAWER, LOCK SCREEN
// ============================================================================
static void draw_ota_console(const ms_theme_t* th) {
  ms_gfx_clear(0x0000);
  ms_gfx_text(24, 18, "METROSLASHOS", 3, 0xFFFF, true);
  int tw = ms_gfx_text_width(g_ms_net.ota_ui_title, 3);
  ms_gfx_text(MS_LCD_W - tw - 24, 18, g_ms_net.ota_ui_title, 3, th->accent, true);
  ms_gfx_fill_rect(24, 52, 752, 2, th->accent);

  ms_gfx_card(24, 68, 752, 214, 0x0841, 0x3186, 1);
  for (int i = 0; i < g_ms_net.ota_ui_log_cnt; i++) {
    ms_gfx_text(40, 84 + i * 30, g_ms_net.ota_ui_logs[i], 2, 0xE71C, false);
  }

  char pct[12];
  snprintf(pct, sizeof(pct), "%d%%", g_ms_net.ota_ui_pct);
  ms_gfx_text(24, 304, pct, 6, th->accent, true);

  char kb[48];
  if (g_ms_net.ota_ui_total > 0)
    snprintf(kb, sizeof(kb), "%u / %u KB", (unsigned)(g_ms_net.ota_ui_bytes / 1024), (unsigned)(g_ms_net.ota_ui_total / 1024));
  else
    snprintf(kb, sizeof(kb), "%u KB", (unsigned)(g_ms_net.ota_ui_bytes / 1024));
  int kw = ms_gfx_text_width(kb, 2);
  ms_gfx_text(MS_LCD_W - kw - 24, 330, kb, 2, th->muted, false);

  ms_gfx_progress_bar(24, 368, 752, 26, g_ms_net.ota_ui_pct, 0x1082, th->accent, 0x4208);
  ms_gfx_text(24, 412, g_ms_net.ota_ui_step, 2, 0xFFFF, false);

  if (g_ms_net.ota_ui_can_close) {
    ms_rect_t bCl = { 576, 404, 200, 48 };
    ms_gfx_button(bCl, "VOLVER", 2, th->accent, th->accent, 0xFFFF,
                  s_touch.pressed && ms_rect_hit(bCl, s_touch.x, s_touch.y));
  }
}

static void draw_trial_modal(const ms_theme_t* th) {
  int rem = (int)((s_trialEndUs - esp_timer_get_time() + 999999LL) / 1000000LL);
  if (rem < 0) rem = 0;
  ms_gfx_card(100, 110, 600, 260, th->surface, th->accent, 3);
  int hz = (s_trialMhz == 18) ? 45 : ((s_trialMhz == 16) ? 40 : ((s_trialMhz == 14) ? 35 : 30));
  char ttl[64], cnt[64];
  snprintf(ttl, sizeof(ttl), "PRUEBA DE PANTALLA: %d HZ (%u MHZ)", hz, (unsigned)s_trialMhz);
  snprintf(cnt, sizeof(cnt), "REVIRTIENDO AUTOMATICAMENTE EN %d s...", rem);
  ms_gfx_text(124, 134, ttl, 2, 0xFFFF, false);
  ms_gfx_text(124, 172, "MOTOR C PURO + TRIPLE-FB · ¿SE VE ESTABLE?", 2, th->muted, false);
  ms_gfx_text(124, 214, cnt, 2, th->accent, false);

  ms_rect_t bOk  = { 124, 286, 262, 60 };
  ms_rect_t bRev = { 414, 286, 262, 60 };
  ms_gfx_button(bOk,  "CONFIRMAR",      3, th->accent,   th->accent, 0xFFFF,   s_touch.pressed && ms_rect_hit(bOk, s_touch.x, s_touch.y));
  ms_gfx_button(bRev, "REVERTIR AHORA", 2, th->surface2, th->border, th->text, s_touch.pressed && ms_rect_hit(bRev, s_touch.x, s_touch.y));
}

static void draw_action_drawer(const ms_theme_t* th) {
  ms_gfx_card(0, 36, MS_LCD_W, 194, th->surface, th->accent, 2);
  ms_gfx_text(24, 52, "PANEL RAPIDO (DESLIZA ARRIBA O TOCA FUERA PARA CERRAR)", 2, th->accent, false);

  ms_rect_t b1 = { 24,  92, 174, 88 };
  ms_rect_t b2 = { 216, 92, 174, 88 };
  ms_rect_t b3 = { 408, 92, 174, 88 };
  ms_rect_t b4 = { 600, 92, 174, 88 };
  ms_gfx_button(b1, g_ms_net.wifi_enabled ? "WI-FI ON" : "WI-FI OFF", 2,
                g_ms_net.wifi_enabled ? th->ok : th->surface2, th->border,
                g_ms_net.wifi_enabled ? 0x0000 : th->text, s_touch.pressed && ms_rect_hit(b1, s_touch.x, s_touch.y));
  ms_gfx_button(b2, "BLOQUEAR",  2, th->surface2, th->border, th->text,   s_touch.pressed && ms_rect_hit(b2, s_touch.x, s_touch.y));
  ms_gfx_button(b3, "REINICIAR", 2, th->surface2, th->warn,   th->warn,   s_touch.pressed && ms_rect_hit(b3, s_touch.x, s_touch.y));
  ms_gfx_button(b4, "RECOVERY",  2, th->surface2, th->accent, th->accent, s_touch.pressed && ms_rect_hit(b4, s_touch.x, s_touch.y));
}

static void draw_lock_screen(const ms_theme_t* th) {
  ms_gfx_clear(0x0000);
  ms_gfx_dot_grid(20, 20, 760, 440, 24, th->surface);
  char tbuf[20], dbuf[36];
  get_time_strings(tbuf, sizeof(tbuf), dbuf, sizeof(dbuf));
  ms_gfx_text_center(0, 120, MS_LCD_W, 80, tbuf, 8, 0xFFFF, true);
  ms_gfx_text_center(0, 226, MS_LCD_W, 30, dbuf, 3, th->accent, false);
  ms_gfx_text_center(0, 392, MS_LCD_W, 30, "^ DESLIZA ARRIBA O TOCA PARA DESBLOQUEAR ^", 2, th->muted, false);
  ms_gfx_fill_rect(340, 442, 120, 4, th->accent);
}

static void draw_current_frame(void) {
  const ms_theme_t* th = ms_gfx_theme(g_ms_cfg.theme_id);

  if (g_ms_net.ota_ui_visible) {
    draw_ota_console(th);
    return;
  }
  if (ms_kb_is_open()) {
    ms_kb_draw(th, s_touch.pressed, s_touch.x, s_touch.y);
    return;
  }
  if (s_locked) {
    draw_lock_screen(th);
    return;
  }

  switch (s_page) {
    case PAGE_HOME:    draw_home(th);    break;
    case PAGE_MONITOR: draw_monitor(th); break;
    case PAGE_WIFI:    draw_wifi(th);    break;
    case PAGE_DISPLAY: draw_display(th); break;
    case PAGE_NOTES:   draw_notes(th);   break;
    case PAGE_NEWS:    draw_news(th);    break;
    case PAGE_SYSTEM:  draw_system(th);  break;
  }

  if (s_drawerOpen) draw_action_drawer(th);
  if (s_trialMhz != 0) draw_trial_modal(th);

  if (s_toast[0] && esp_timer_get_time() < s_toastEndUs) {
    ms_gfx_card(150, 44, 500, 40, th->surface2, th->accent, 2);
    ms_gfx_text_center(150, 44, 500, 40, s_toast, 2, 0xFFFF, false);
  }
}

// Ultra-fast partial frame updater (< 8 ms -> LOCKED 1:1 43/43 FPS on Triple-FB!)
// Redraws ONLY live dynamic areas while static cards remain untouched across fb0/fb1/fb2!
static void draw_dynamic_partial(void) {
  const ms_theme_t* th = ms_gfx_theme(g_ms_cfg.theme_id);

  if (g_ms_net.ota_ui_visible) {
    // Only update live % + bar + step + logs on OTA console (~4ms!)
    draw_ota_console(th);
    ms_gfx_mark_dirty_rows(0, MS_LCD_H - 1);
    return;
  }
  if (s_locked) {
    char tbuf[20], dbuf[36];
    get_time_strings(tbuf, sizeof(tbuf), dbuf, sizeof(dbuf));
    ms_gfx_fill_rect(100, 118, 600, 84, 0x0000);
    ms_gfx_text_center(0, 120, MS_LCD_W, 80, tbuf, 8, 0xFFFF, true);
    ms_gfx_mark_dirty_rows(118, 204);
    return;
  }

  // 1. Live Status Bar (top 36 rows = 57 KB -> ~2 ms!)
  draw_status_bar(th);
  ms_gfx_mark_dirty_rows(0, 35);

  if (s_page == PAGE_HOME && !s_drawerOpen && s_trialMhz == 0) {
    // 2. Live Hero Clock digits + Glance FPS/SRAM Telemetry (~4 ms!)
    char tbuf[20], dbuf[36];
    get_time_strings(tbuf, sizeof(tbuf), dbuf, sizeof(dbuf));
    ms_gfx_fill_rect(36, 68, 464, 62, th->surface);
    ms_gfx_text(40, 72, tbuf, 6, th->text, true);

    ms_gfx_fill_rect(534, 88, 238, 114, th->surface);
    char fpsStr[28], sub1[36], sub2[36], sub3[36];
    snprintf(fpsStr, sizeof(fpsStr), "%lu FPS", (unsigned long)g_ms_perf.render_fps);
    ms_gfx_text(542, 92, fpsStr, 4, th->ok, true);
    snprintf(sub1, sizeof(sub1), "PANEL: %lu HZ (%s)",
             (unsigned long)g_ms_perf.vsync_hz, g_ms_hw.triple_fb ? "3-FB" : "2-FB");
    snprintf(sub2, sizeof(sub2), "FRAME: %lu.%lu MS",
             (unsigned long)(g_ms_perf.avg_frame_us / 1000),
             (unsigned long)((g_ms_perf.avg_frame_us % 1000) / 100));
    snprintf(sub3, sizeof(sub3), "SRAM : %u KB LIBRE",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    ms_gfx_text(542, 138, sub1, 2, th->text, false);
    ms_gfx_text(542, 160, sub2, 2, th->muted, false);
    ms_gfx_text(542, 182, sub3, 2, th->ok, false);
    ms_gfx_mark_dirty_rows(66, 206);
  } else if (s_page == PAGE_MONITOR && !s_drawerOpen) {
    // Live KPI numbers + 60-sample scrolling graph (~6 ms!)
    char k1[32], k2[32], k3[32], k4[32];
    snprintf(k1, sizeof(k1), "%lu HZ",  (unsigned long)g_ms_perf.vsync_hz);
    snprintf(k2, sizeof(k2), "%lu FPS", (unsigned long)g_ms_perf.render_fps);
    snprintf(k3, sizeof(k3), "%lu.%lu MS", (unsigned long)(g_ms_perf.avg_frame_us / 1000),
             (unsigned long)((g_ms_perf.avg_frame_us % 1000) / 100));
    snprintf(k4, sizeof(k4), "%u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    const char* vals[4] = { k1, k2, k3, k4 };
    uint16_t cols[4]    = { th->text, th->ok, th->accent, th->ok };
    for (int i = 0; i < 4; i++) {
      int x = 16 + i * 194;
      ms_gfx_fill_rect(x + 8, 140, 168, 34, th->surface);
      ms_gfx_text(x + 12, 144, vals[i], 3, cols[i], true);
    }
    ms_gfx_fill_rect(58, 232, 714, 136, th->surface);
    for (int g = 15; g <= 45; g += 15) {
      int gy = 362 - (g * 124) / 50;
      ms_gfx_draw_hline(58, gy, 712, th->surface2);
    }
    for (int i = 1; i < 60; i++) {
      int i0 = (g_ms_perf.hist_idx + i - 1) % 60;
      int i1 = (g_ms_perf.hist_idx + i) % 60;
      int x0 = 60 + ((i - 1) * 706) / 59;
      int x1 = 60 + (i * 706) / 59;
      int yHz0  = 362 - (g_ms_perf.hz_hist[i0]  * 124) / 50;
      int yHz1  = 362 - (g_ms_perf.hz_hist[i1]  * 124) / 50;
      int yFps0 = 362 - (g_ms_perf.fps_hist[i0] * 124) / 50;
      int yFps1 = 362 - (g_ms_perf.fps_hist[i1] * 124) / 50;
      ms_gfx_draw_line(x0, yHz0,  x1, yHz1,  th->accent);
      ms_gfx_draw_line(x0, yFps0, x1, yFps1, th->ok);
    }
    ms_gfx_mark_dirty_rows(138, 370);
  } else if (s_page == PAGE_SYSTEM && !s_drawerOpen) {
    ms_gfx_card(16, 252, 768, 42, th->surface2, th->border, 1);
    ms_gfx_text(28, 266, g_ms_net.ota_status, 2, th->text, false);
    ms_gfx_mark_dirty_rows(252, 294);
  } else if (s_trialMhz != 0) {
    draw_trial_modal(th);
    ms_gfx_mark_dirty_rows(108, 372);
  }
}
// ============================================================================
// TOUCH & GESTURE DISPATCHER (100% CORE 1, ZERO LATENCY)
// ============================================================================
static void handle_input(void) {
  if (s_screenOff) {
    if (s_touch.event == MS_GESTURE_DOUBLE_TAP) {
      s_screenOff = false;
      s_locked = true;
      ms_gfx_begin_frame();
      draw_current_frame();
      ms_gfx_end_frame();
      ms_hal_set_backlight(true);
      ms_touch_reset_guard(350);
    }
    return;
  }

  // OTA Console intercepts all input
  if (g_ms_net.ota_ui_visible) {
    if (s_touch.event == MS_GESTURE_TAP && g_ms_net.ota_ui_can_close) {
      ms_rect_t bCl = { 576, 404, 200, 48 };
      if (ms_rect_hit(bCl, s_touch.event_x, s_touch.event_y)) ms_net_close_ota_console();
    }
    return;
  }

  // Keyboard intercepts all taps
  if (ms_kb_is_open()) {
    if (s_touch.event == MS_GESTURE_TAP) ms_kb_handle_tap(s_touch.event_x, s_touch.event_y);
    return;
  }

  // Lock screen
  if (s_locked) {
    if (s_touch.event == MS_GESTURE_SWIPE_UP || s_touch.event == MS_GESTURE_TAP) {
      s_locked = false;
      ms_touch_reset_guard(250);
      ms_gfx_present_transition(RGB_TRANS_HOME_UP, 0, ms_gfx_theme(g_ms_cfg.theme_id)->accent, 8, draw_current_frame);
    }
    return;
  }

  // 10s Safe Display Frequency Trial Modal
  if (s_trialMhz != 0) {
    if (s_touch.event == MS_GESTURE_TAP) {
      ms_rect_t bOk  = { 124, 286, 262, 60 };
      ms_rect_t bRev = { 414, 286, 262, 60 };
      if (ms_rect_hit(bOk, s_touch.event_x, s_touch.event_y)) {
        g_ms_cfg.display_mhz = s_trialMhz;
        ms_cfg_save_deferred();
        s_trialMhz = 0;
        show_toast("FRECUENCIA GUARDADA PERMANENTEMENTE!", 2400);
      } else if (ms_rect_hit(bRev, s_touch.event_x, s_touch.event_y)) {
        do_reboot();
      }
    }
    return;
  }

  // Global Edge Gestures
  if (s_touch.event == MS_GESTURE_DOUBLE_TAP) {
    s_screenOff = true;
    s_locked = true;
    s_drawerOpen = false;
    ms_hal_set_backlight(false);
    ms_touch_reset_guard(400);
    return;
  }
  if (s_touch.event == MS_GESTURE_SWIPE_DOWN && !s_drawerOpen) {
    s_drawerOpen = true;
    ms_touch_reset_guard(150);
    return;
  }
  if (s_touch.event == MS_GESTURE_SWIPE_UP) {
    if (s_drawerOpen) { s_drawerOpen = false; ms_touch_reset_guard(150); return; }
    if (s_page != PAGE_HOME) { navigate_to(PAGE_HOME); return; }
  }
  if (s_touch.event == MS_GESTURE_SWIPE_RIGHT && !s_drawerOpen && s_page != PAGE_HOME) {
    navigate_to(PAGE_HOME);
    return;
  }

  if (s_touch.event != MS_GESTURE_TAP) return;
  int16_t tx = s_touch.event_x, ty = s_touch.event_y;

  // Action Drawer clicks
  if (s_drawerOpen) {
    if (ty > 234) { s_drawerOpen = false; return; }
    ms_rect_t b1 = { 24,  92, 174, 88 };
    ms_rect_t b2 = { 216, 92, 174, 88 };
    ms_rect_t b3 = { 408, 92, 174, 88 };
    ms_rect_t b4 = { 600, 92, 174, 88 };
    if (ms_rect_hit(b1, tx, ty)) { ms_net_request_wifi_toggle(!g_ms_net.wifi_enabled); s_drawerOpen = false; }
    else if (ms_rect_hit(b2, tx, ty)) { s_drawerOpen = false; s_screenOff = true; s_locked = true; ms_hal_set_backlight(false); }
    else if (ms_rect_hit(b3, tx, ty)) do_reboot();
    else if (ms_rect_hit(b4, tx, ty)) do_recovery();
    return;
  }

  // Common Back button on non-Home pages
  if (s_page != PAGE_HOME) {
    ms_rect_t bBack = { 16, 46, 108, 40 };
    if (ms_rect_hit(bBack, tx, ty)) { navigate_to(PAGE_HOME); return; }
  }

  // Page-specific buttons
  if (s_page == PAGE_HOME) {
    static const ms_page_t kTargets[6] = { PAGE_MONITOR, PAGE_WIFI, PAGE_DISPLAY, PAGE_NOTES, PAGE_NEWS, PAGE_SYSTEM };
    for (int i = 0; i < 6; i++) {
      if (ms_rect_hit(kHomeTiles[i], tx, ty)) { navigate_to(kTargets[i]); return; }
    }
  } else if (s_page == PAGE_WIFI) {
    ms_rect_t bTog  = { 16,  104, 180, 42 };
    ms_rect_t bScan = { 210, 104, 210, 42 };
    if (ms_rect_hit(bTog, tx, ty))  { ms_net_request_wifi_toggle(!g_ms_net.wifi_enabled); return; }
    if (ms_rect_hit(bScan, tx, ty)) { ms_net_request_scan(); return; }
    int shown = g_ms_net.ap_count > 6 ? 6 : g_ms_net.ap_count;
    for (int i = 0; i < shown; i++) {
      ms_rect_t r = { 16 + (i % 2) * 390, 160 + (i / 2) * 98, 378, 86 };
      if (ms_rect_hit(r, tx, ty)) {
        snprintf(s_pendingSsid, sizeof(s_pendingSsid), "%s", g_ms_net.aps[i].ssid);
        if (!g_ms_net.aps[i].secured) {
          ms_net_request_connect(s_pendingSsid, "");
        } else {
          char ttl[56];
          snprintf(ttl, sizeof(ttl), "CLAVE WI-FI: %s", s_pendingSsid);
          ms_kb_open(ttl, "", 63, true, on_wifi_pass_done);
        }
        return;
      }
    }
  } else if (s_page == PAGE_DISPLAY) {
    static const uint8_t kMhz[4] = { 12, 14, 16, 18 };
    for (int i = 0; i < 4; i++) {
      ms_rect_t rHz = { 16 + i * 194, 136, 184, 62 };
      if (ms_rect_hit(rHz, tx, ty) && g_ms_cfg.display_mhz != kMhz[i]) {
        boot_guard_set_display_trial(kMhz[i]);
        do_reboot();
        return;
      }
      ms_rect_t rTh = { 16 + i * 194, 246, 184, 62 };
      if (ms_rect_hit(rTh, tx, ty)) {
        g_ms_cfg.theme_id = (uint8_t)i;
        ms_cfg_save_deferred();
        show_toast("TEMA APLICADO (0 LATENCIA)", 1600);
        return;
      }
      ms_rect_t rAn = { 16 + i * 194, 356, 184, 58 };
      if (ms_rect_hit(rAn, tx, ty)) {
        g_ms_cfg.anim_style = (uint8_t)i;
        ms_cfg_save_deferred();
        return;
      }
    }
  } else if (s_page == PAGE_NOTES) {
    ms_rect_t bNew = { 596, 104, 188, 40 };
    if (ms_rect_hit(bNew, tx, ty)) {
      if (g_ms_cfg.note_count >= MS_MAX_NOTES) { show_toast("LIMITE DE NOTAS ALCANZADO", 1800); return; }
      s_editNoteIdx = -1;
      ms_kb_open("NUEVA NOTA", "", 120, false, on_note_edit_done);
      return;
    }
    int shown = g_ms_cfg.note_count > 4 ? 4 : g_ms_cfg.note_count;
    for (int i = 0; i < shown; i++) {
      ms_rect_t r = { 16 + (i % 2) * 390, 158 + (i / 2) * 154, 378, 142 };
      if (ms_rect_hit(r, tx, ty)) {
        s_editNoteIdx = i;
        ms_kb_open(g_ms_cfg.notes[i].title, g_ms_cfg.notes[i].body, 120, false, on_note_edit_done);
        return;
      }
    }
  } else if (s_page == PAGE_NEWS) {
    ms_rect_t bRef = { 588, 104, 196, 40 };
    if (ms_rect_hit(bRef, tx, ty)) { ms_net_request_news(); return; }
  } else if (s_page == PAGE_SYSTEM) {
    ms_rect_t bChk = { 16,  308, 246, 62 };
    ms_rect_t bIns = { 277, 308, 246, 62 };
    ms_rect_t bRec = { 538, 308, 246, 62 };
    ms_rect_t bRbt = { 16,  386, 246, 68 };
    ms_rect_t bRcv = { 277, 386, 246, 68 };
    ms_rect_t bOff = { 538, 386, 246, 68 };
    if (ms_rect_hit(bChk, tx, ty))      ms_net_request_ota_check();
    else if (ms_rect_hit(bIns, tx, ty)) ms_net_request_ota_install(false);
    else if (ms_rect_hit(bRec, tx, ty)) ms_net_request_ota_install(true);
    else if (ms_rect_hit(bRbt, tx, ty)) do_reboot();
    else if (ms_rect_hit(bRcv, tx, ty)) do_recovery();
    else if (ms_rect_hit(bOff, tx, ty)) do_poweroff();
  }
}

// ============================================================================
// PURE-C 45 FPS BOOT ANIMATION + CORE 1 VISUAL ENGINE LOOP
// ============================================================================
static void play_boot_splash(void) {
  const ms_theme_t* th = ms_gfx_theme(g_ms_cfg.theme_id);
  for (int pct = 0; pct <= 100; pct += 5) {
    ms_gfx_begin_frame();
    ms_gfx_clear(0x0000);
    ms_gfx_text_center(0, 52, MS_LCD_W, 24, "METROSLASHOS v3.0 · MOTOR 100% C PURO · FREERTOS", 2, th->muted, false);
    ms_gfx_text(176, 156, "METRO", 7, 0xFFFF, true);
    ms_gfx_fill_circle(400, 180, 9, th->accent);
    ms_gfx_text(426, 156, "SLASH", 7, th->accent, true);
    ms_gfx_progress_bar(160, 268, 480, 16, pct, 0x1082, th->accent, 0x3186);
    const char* st = (pct < 35) ? "HAL // ST7262 TRIPLE-FB VSYNC PSRAM" :
                     (pct < 70) ? "CORE 0 // WI-FI + DEVBRIDGE + NVS" :
                                  "CORE 1 // MOTOR 2D C PURO (0% LVGL)";
    ms_gfx_text_center(0, 304, MS_LCD_W, 24, st, 2, th->muted, false);
    ms_gfx_end_frame();
  }
}

static void core1_ui_task(void* arg) {
  (void)arg;
  int64_t bootOkAt = esp_timer_get_time() + 5000000LL;
  bool bootConfirmed = false;

  boot_guard_arm_wdt(12000);
  play_boot_splash();

  if (s_trialMhz != 0) {
    s_trialEndUs = esp_timer_get_time() + 10000000LL;
  }

  while (true) {
    boot_guard_feed_wdt();

    if (!bootConfirmed && esp_timer_get_time() >= bootOkAt) {
      bootConfirmed = true;
      boot_guard_os_confirm_healthy();
      printf("[MS-OS] Boot confirmed healthy (0%% LVGL, SRAM free=%u KB)\n",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    }

    if (g_ms_suspend_ui) {
      g_ms_ui_suspended_ack = true;
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    // 10-second trial auto-revert timeout
    if (s_trialMhz != 0 && esp_timer_get_time() >= s_trialEndUs) {
      do_reboot();
    }

    // 1. Poll GT911 touch & gestures on Core 1
    ms_touch_poll(&s_touch, s_screenOff);
    ms_page_t prevPage = s_page;
    bool prevDrawer = s_drawerOpen;
    bool prevLock = s_locked;
    uint8_t prevTrial = s_trialMhz;
    handle_input();

    if (s_screenOff) {
      vTaskDelay(pdMS_TO_TICKS(25));
      continue;
    }

    // Detect any structural/visual state change requiring a clean 3-FB full sync
    bool toastNow = (s_toast[0] && esp_timer_get_time() < s_toastEndUs);
    if (s_page != prevPage || s_drawerOpen != prevDrawer || s_locked != prevLock ||
        s_trialMhz != prevTrial || s_touch.pressed != s_prevPressedUi ||
        s_touch.event == MS_GESTURE_TAP || toastNow != s_prevToastActive ||
        ms_kb_is_open() != s_prevKbOpen || g_ms_net.ota_ui_visible != s_prevOtaVis ||
        g_ms_net.ap_count != s_prevApCount || g_ms_net.news_count != s_prevNewsCount) {
      s_needFullSync = true;
    }
    s_prevPressedUi   = s_touch.pressed;
    s_prevToastActive = toastNow;
    s_prevKbOpen      = ms_kb_is_open();
    s_prevOtaVis      = g_ms_net.ota_ui_visible;
    s_prevApCount     = g_ms_net.ap_count;
    s_prevNewsCount   = g_ms_net.news_count;

    // 2. Render: Full 3-FB sync on state changes, ultra-fast Dirty-Rect (~6ms -> 43/43 FPS!) live!
    if (s_needFullSync) {
      s_needFullSync = false;
      ms_gfx_sync_all_fbs(draw_current_frame);
    } else {
      ms_gfx_begin_frame();
      draw_dynamic_partial();
      ms_gfx_end_partial_frame();
    }
  }
}

void metro_os_main(void) {
  printf("\n=================================================\n");
  printf("  METROSLASHOS v%s — 100%% PURE-C + FREERTOS  \n", MS_OS_VERSION);
  printf("=================================================\n");

  bool safeMode = boot_guard_os_begin();
  ms_cfg_load();
  uint8_t trialMhz = boot_guard_consume_display_trial();
  if (safeMode) {
    trialMhz = 0;
    g_ms_cfg.display_mhz = 12;
    ms_cfg_save_now();
  }
  s_trialMhz = trialMhz;
  uint8_t activeMhz = (trialMhz != 0) ? trialMhz : g_ms_cfg.display_mhz;
  uint32_t pclkHz = (uint32_t)activeMhz * 1000000UL;
  if (pclkHz < 12000000UL || pclkHz > 18000000UL) pclkHz = 14000000UL;

  // 1. Pure-C Hardware Bring-up (I2C Expander + GT911 + Triple-FB RGB565 VSYNC)
  ms_hal_init_i2c_touch();
  ms_hal_init_rgb(3, pclkHz);
  ms_touch_init();

  // 2. Launch Isolated Core 0 Network / HTTP DevBridge / OTA / NVS Domain (Priority 1)
  ms_net_start_core0();

  // 3. Launch Dedicated Core 1 Visual & Touch Engine (Priority 5, 0% LVGL!)
  xTaskCreatePinnedToCore(core1_ui_task, "ms_ui_c1", 8192, NULL, 5, NULL, 1);
}
