#include "ui_shell.h"
#include "../fonts/fonts.h"
#include "../core/os_config.h"
#include "../core/theme_engine.h"
#include "../core/pim_storage.h"
#include "../services/net_services.h"
#include "../services/web_engine.h"
#include <Waveshare7HAL.h>
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include <time.h>

extern volatile uint32_t g_osCurrentFps;

namespace UIShell {

// Root layers
static lv_obj_t* s_root = nullptr;
static lv_obj_t* s_statusBar = nullptr;
static lv_obj_t* s_content = nullptr;
static lv_obj_t* s_actionDrawer = nullptr;
static lv_obj_t* s_modalOverlay = nullptr;
static lv_obj_t* s_keyboard = nullptr;
static lv_obj_t* s_bootOverlay = nullptr;

// Status bar labels
static lv_obj_t* s_sbDot = nullptr;
static lv_obj_t* s_sbClock = nullptr;
static lv_obj_t* s_sbThemeTag = nullptr;
static lv_obj_t* s_sbWifi = nullptr;
static lv_obj_t* s_sbBle = nullptr;
static lv_obj_t* s_sbSd = nullptr;

// Dynamic live-tile / page pointers
static Page s_currentPage = Page::BOOT;
static SettingsTab s_settingsTab = SettingsTab::WIFI;
static lv_obj_t* s_tileClock = nullptr;
static lv_obj_t* s_tileDate = nullptr;
static lv_obj_t* s_tileWifiSub = nullptr;
static lv_obj_t* s_tileBleSub = nullptr;
static lv_obj_t* s_tileYtmSub = nullptr;
static lv_obj_t* s_tileSysSub = nullptr;

// Settings dynamic containers
static lv_obj_t* s_wifiListBox = nullptr;
static lv_obj_t* s_wifiStatusLbl = nullptr;
static lv_obj_t* s_bleListBox = nullptr;
static lv_obj_t* s_bleStatusLbl = nullptr;

// Web browser widgets (MetroNet Engine v1.5)
static lv_obj_t* s_webUrlTa = nullptr;
static lv_obj_t* s_webStatsLbl = nullptr;
static lv_obj_t* s_webViewBox = nullptr;

// Calendar & Notes state
static int s_calYear = 2026;
static int s_calMonth = 12;
static int s_calSelDay = 5;
static bool s_calInitDone = false;
static uint32_t s_activeNoteId = 1;
static lv_obj_t* s_noteTitleTa = nullptr;
static lv_obj_t* s_noteBodyTa = nullptr;

// YouTube Music widgets
static lv_obj_t* s_ytmTitleLbl = nullptr;
static lv_obj_t* s_ytmArtistLbl = nullptr;
static lv_obj_t* s_ytmPlayBtnLbl = nullptr;
static lv_obj_t* s_ytmBar = nullptr;
static int s_ytmTrackIdx = 0;

// Bootscreen state
static lv_obj_t* s_bootBar = nullptr;
static lv_obj_t* s_bootStepLbl = nullptr;
static lv_obj_t* s_bootPctLbl = nullptr;
static int s_bootProgress = 0;
static bool s_bootFinished = false;
static bool s_autoThemeApplied = false;

// Seasonal particles
static constexpr int PARTICLE_COUNT = 12;
static lv_obj_t* s_particles[PARTICLE_COUNT] = {nullptr};
static int s_pX[PARTICLE_COUNT];
static int s_pY[PARTICLE_COUNT];
static int s_pSpeed[PARTICLE_COUNT];

// Wi-Fi password modal target
static String s_pendingWifiSsid = "";

// Demo/Fallback playlists for YouTube Music Hub
struct DemoTrack { const char* title; const char* artist; const char* album; };
static const DemoTrack DEMO_TRACKS[] = {
  {"Nothing (Ambient Mix)", "Nothing Sound Lab", "YouTube Music · Companion"},
  {"Midnight Metro 10",     "Synthwave Collective", "Focus & Code Playlist"},
  {"Noche de Paz (Lo-Fi)",  "Winter Beats",         "Especial Navidad"},
  {"Neon Countdown 2026",   "Electro Pulse",        "Año Nuevo Mix"}
};
static constexpr int DEMO_TRACK_COUNT = sizeof(DEMO_TRACKS) / sizeof(DEMO_TRACKS[0]);

// ============================================================================
// Helpers: Styling & Time
// ============================================================================
static inline lv_color_t C(uint32_t hex) { return lv_color_hex(hex); }

static void styleFlatBox(lv_obj_t* obj, uint32_t bg, uint32_t border, int radius = 2) {
  lv_obj_set_style_bg_color(obj, C(bg), 0);
  lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(obj, C(border), 0);
  lv_obj_set_style_border_width(obj, border == 0xFFFFFFFF ? 0 : 1, 0);
  lv_obj_set_style_radius(obj, radius, 0);
  lv_obj_set_style_shadow_width(obj, 0, 0);
  lv_obj_set_style_outline_width(obj, 0, 0);
}

static void getFormattedTime(char* timeBuf, size_t tLen, char* dateBuf, size_t dLen, struct tm* outTm = nullptr) {
  time_t now = time(nullptr);
  struct tm ti;
  localtime_r(&now, &ti);

  if (ti.tm_year < 120) {
    // Before NTP sync: show uptime-seeded fallback time (2026-12-05 20:00 + uptime)
    uint32_t mins = (millis() / 60000UL);
    int hh = (20 + (int)(mins / 60)) % 24;
    int mm = (int)(mins % 60);
    if (!g_cfg.format24h) {
      const char* ap = (hh >= 12) ? "PM" : "AM";
      int h12 = hh % 12; if (h12 == 0) h12 = 12;
      snprintf(timeBuf, tLen, "%02d:%02d %s", h12, mm, ap);
    } else {
      snprintf(timeBuf, tLen, "%02d:%02d", hh, mm);
    }
    snprintf(dateBuf, dLen, "SINCRONIZANDO NTP · WI-FI");
    if (outTm) { memset(outTm, 0, sizeof(*outTm)); outTm->tm_mon = 11; outTm->tm_mday = 5; }
    return;
  }

  if (outTm) *outTm = ti;
  int hh = ti.tm_hour;
  if (!g_cfg.format24h) {
    const char* ap = (hh >= 12) ? "PM" : "AM";
    int h12 = hh % 12; if (h12 == 0) h12 = 12;
    snprintf(timeBuf, tLen, "%02d:%02d %s", h12, ti.tm_min, ap);
  } else {
    snprintf(timeBuf, tLen, "%02d:%02d", hh, ti.tm_min);
  }

  static const char* MONTHS[] = {"ENE","FEB","MAR","ABR","MAY","JUN","JUL","AGO","SEP","OCT","NOV","DIC"};
  static const char* DAYS[]   = {"DOM","LUN","MAR","MIÉ","JUE","VIE","SÁB"};
  snprintf(dateBuf, dLen, "%s %02d %s %d", DAYS[ti.tm_wday % 7], ti.tm_mday, MONTHS[ti.tm_mon % 12], ti.tm_year + 1900);
}

static void rebootToSDBootloader() {
  const esp_partition_t* factory = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
  if (factory) {
    esp_ota_set_boot_partition(factory);
  }
  BoardHAL::cleanShutdownDisplay();
  esp_restart();
}

// ============================================================================
// Custom 5-Row Nothing-Metro Touch Keyboard (Dedicated Numbers 1-0, Zero Broken Glyphs!)
// ============================================================================
using KbDoneFn = void (*)(lv_obj_t*);
static lv_obj_t* s_kbTargetTa = nullptr;
static KbDoneFn s_kbReadyCb = nullptr;
static uint8_t s_kbMode = 0; // 0=lower, 1=upper, 2=symbols

static const char* const KB_MAP_LOWER[] = {
  "1","2","3","4","5","6","7","8","9","0","DEL","\n",
  "q","w","e","r","t","y","u","i","o","p","\n",
  "a","s","d","f","g","h","j","k","l","-","_","\n",
  "MAY","z","x","c","v","b","n","m",".","@","SYM","\n",
  "CERRAR","/","ESPACIO",":","OK",""
};

static const char* const KB_MAP_UPPER[] = {
  "1","2","3","4","5","6","7","8","9","0","DEL","\n",
  "Q","W","E","R","T","Y","U","I","O","P","\n",
  "A","S","D","F","G","H","J","K","L","-","_","\n",
  "abc","Z","X","C","V","B","N","M",".","@","SYM","\n",
  "CERRAR","/","ESPACIO",":","OK",""
};

static const char* const KB_MAP_SYM[] = {
  "1","2","3","4","5","6","7","8","9","0","DEL","\n",
  "!","@","#","$","%","^","&","*","(",")","\n",
  "-","_","=","+","[","]","{","}",";",":","~","\n",
  "abc","'","\"",",",".","/","?","\\","|","<","MAY","\n",
  "CERRAR",">","ESPACIO","*","OK",""
};

static constexpr lv_buttonmatrix_ctrl_t K1 = (lv_buttonmatrix_ctrl_t)1;
static constexpr lv_buttonmatrix_ctrl_t K5 = (lv_buttonmatrix_ctrl_t)5;
static constexpr lv_buttonmatrix_ctrl_t KACT = (lv_buttonmatrix_ctrl_t)(2 | LV_BUTTONMATRIX_CTRL_CHECKED);

static const lv_buttonmatrix_ctrl_t KB_CTRL_MAP[] = {
  K1,K1,K1,K1,K1,K1,K1,K1,K1,K1, KACT,
  K1,K1,K1,K1,K1,K1,K1,K1,K1,K1,
  K1,K1,K1,K1,K1,K1,K1,K1,K1,K1,K1,
  KACT, K1,K1,K1,K1,K1,K1,K1,K1,K1, KACT,
  KACT, K1, K5, K1, KACT
};

static void closeModalAndKeyboard() {
  if (s_keyboard) { lv_obj_delete(s_keyboard); s_keyboard = nullptr; }
  if (s_modalOverlay) { lv_obj_delete(s_modalOverlay); s_modalOverlay = nullptr; }
  s_kbTargetTa = nullptr;
  s_kbReadyCb = nullptr;
}

static void applyKeyboardMap() {
  if (!s_keyboard) return;
  if (s_kbMode == 0)      lv_buttonmatrix_set_map(s_keyboard, KB_MAP_LOWER);
  else if (s_kbMode == 1) lv_buttonmatrix_set_map(s_keyboard, KB_MAP_UPPER);
  else                    lv_buttonmatrix_set_map(s_keyboard, KB_MAP_SYM);
  lv_buttonmatrix_set_ctrl_map(s_keyboard, KB_CTRL_MAP);
}

static void attachKeyboard(lv_obj_t* ta, KbDoneFn onReadyCb = nullptr) {
  if (s_keyboard) { lv_obj_delete(s_keyboard); s_keyboard = nullptr; }
  const auto& th = ThemeEngine::current();

  s_kbTargetTa = ta;
  s_kbReadyCb = onReadyCb;
  s_kbMode = 0;

  s_keyboard = lv_buttonmatrix_create(lv_layer_top());
  lv_obj_set_size(s_keyboard, 800, 272);
  lv_obj_align(s_keyboard, LV_ALIGN_BOTTOM_MID, 0, 0);
  applyKeyboardMap();

  styleFlatBox(s_keyboard, th.bg, th.accent, 0);
  lv_obj_set_style_border_side(s_keyboard, LV_BORDER_SIDE_TOP, 0);
  lv_obj_set_style_border_width(s_keyboard, 2, 0);
  lv_obj_set_style_pad_all(s_keyboard, 6, 0);
  lv_obj_set_style_pad_row(s_keyboard, 5, 0);
  lv_obj_set_style_pad_column(s_keyboard, 5, 0);

  // Regular keys
  lv_obj_set_style_bg_color(s_keyboard, C(th.surface), LV_PART_ITEMS);
  lv_obj_set_style_bg_opa(s_keyboard, LV_OPA_COVER, LV_PART_ITEMS);
  lv_obj_set_style_text_color(s_keyboard, C(th.text), LV_PART_ITEMS);
  lv_obj_set_style_border_color(s_keyboard, C(th.border), LV_PART_ITEMS);
  lv_obj_set_style_border_width(s_keyboard, 1, LV_PART_ITEMS);
  lv_obj_set_style_radius(s_keyboard, 2, LV_PART_ITEMS);
  lv_obj_set_style_text_font(s_keyboard, &font_sg_16, LV_PART_ITEMS);

  // Special action keys (DEL / MAY / SYM / CERRAR / OK)
  lv_obj_set_style_bg_color(s_keyboard, C(th.surface2), LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_set_style_border_color(s_keyboard, C(th.accent), LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_set_style_text_color(s_keyboard, C(th.accent), LV_PART_ITEMS | LV_STATE_CHECKED);

  // Pressed feedback
  lv_obj_set_style_bg_color(s_keyboard, C(th.accent), LV_PART_ITEMS | LV_STATE_PRESSED);
  lv_obj_set_style_text_color(s_keyboard, C(0xFFFFFF), LV_PART_ITEMS | LV_STATE_PRESSED);

  lv_obj_add_event_cb(s_keyboard, [](lv_event_t* e) {
    lv_obj_t* bm = (lv_obj_t*)lv_event_get_target(e);
    uint32_t id = lv_buttonmatrix_get_selected_button(bm);
    if (id == LV_BUTTONMATRIX_BUTTON_NONE) return;
    const char* txt = lv_buttonmatrix_get_button_text(bm, id);
    if (!txt) return;

    if (strcmp(txt, "DEL") == 0) {
      if (s_kbTargetTa) lv_textarea_delete_char(s_kbTargetTa);
    } else if (strcmp(txt, "ESPACIO") == 0) {
      if (s_kbTargetTa) lv_textarea_add_char(s_kbTargetTa, ' ');
    } else if (strcmp(txt, "MAY") == 0) {
      s_kbMode = 1;
      applyKeyboardMap();
    } else if (strcmp(txt, "abc") == 0) {
      s_kbMode = 0;
      applyKeyboardMap();
    } else if (strcmp(txt, "SYM") == 0) {
      s_kbMode = 2;
      applyKeyboardMap();
    } else if (strcmp(txt, "CERRAR") == 0) {
      if (s_keyboard) { lv_obj_delete(s_keyboard); s_keyboard = nullptr; }
    } else if (strcmp(txt, "OK") == 0) {
      KbDoneFn cb = s_kbReadyCb;
      lv_obj_t* target = s_kbTargetTa;
      if (s_keyboard) { lv_obj_delete(s_keyboard); s_keyboard = nullptr; }
      if (cb) cb(target);
    } else {
      if (s_kbTargetTa) lv_textarea_add_text(s_kbTargetTa, txt);
    }
  }, LV_EVENT_VALUE_CHANGED, nullptr);
}

static void openWifiPasswordModal(const String& ssid) {
  closeModalAndKeyboard();
  s_pendingWifiSsid = ssid;
  const auto& th = ThemeEngine::current();

  // Solid opaque dark backdrop above keyboard (zero expensive 800x480 alpha blending!)
  s_modalOverlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_modalOverlay, 800, 208);
  lv_obj_align(s_modalOverlay, LV_ALIGN_TOP_MID, 0, 0);
  styleFlatBox(s_modalOverlay, th.bg, th.border, 0);
  lv_obj_set_style_pad_all(s_modalOverlay, 12, 0);
  lv_obj_remove_flag(s_modalOverlay, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* card = lv_obj_create(s_modalOverlay);
  lv_obj_set_size(card, 772, 184);
  lv_obj_center(card);
  styleFlatBox(card, th.surface, th.accent, 2);
  lv_obj_set_style_pad_all(card, 14, 0);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* title = lv_label_create(card);
  String t = "CONECTAR WI-FI: " + ssid;
  lv_label_set_text(title, t.c_str());
  lv_obj_set_style_text_font(title, &font_sg_20, 0);
  lv_obj_set_style_text_color(title, C(th.text), 0);
  lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

  lv_obj_t* sub = lv_label_create(card);
  lv_label_set_text(sub, "USA LA FILA SUPERIOR 1-0 PARA NÚMEROS · PULSA OK O CONECTAR");
  lv_obj_set_style_text_font(sub, &font_sm_12, 0);
  lv_obj_set_style_text_color(sub, C(th.muted), 0);
  lv_obj_align(sub, LV_ALIGN_TOP_LEFT, 0, 26);

  lv_obj_t* ta = lv_textarea_create(card);
  lv_obj_set_size(ta, 740, 44);
  lv_obj_align(ta, LV_ALIGN_TOP_LEFT, 0, 50);
  lv_textarea_set_one_line(ta, true);
  lv_textarea_set_password_mode(ta, false);
  lv_textarea_set_placeholder_text(ta, "Escribe la contraseña Wi-Fi...");
  styleFlatBox(ta, th.bg, th.accent, 2);
  lv_obj_set_style_text_color(ta, C(th.text), 0);
  lv_obj_set_style_text_font(ta, &font_sg_20, 0);

  // Buttons
  lv_obj_t* btnCancel = lv_btn_create(card);
  lv_obj_set_size(btnCancel, 160, 40);
  lv_obj_align(btnCancel, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  styleFlatBox(btnCancel, th.surface2, th.border, 2);
  lv_obj_t* lc = lv_label_create(btnCancel);
  lv_label_set_text(lc, "CANCELAR");
  lv_obj_set_style_text_font(lc, &font_sm_14, 0);
  lv_obj_set_style_text_color(lc, C(th.text), 0);
  lv_obj_center(lc);
  lv_obj_add_event_cb(btnCancel, [](lv_event_t*) { closeModalAndKeyboard(); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* btnClear = lv_btn_create(card);
  lv_obj_set_size(btnClear, 140, 40);
  lv_obj_align(btnClear, LV_ALIGN_BOTTOM_LEFT, 174, 0);
  styleFlatBox(btnClear, th.surface2, th.border, 2);
  lv_obj_t* lcl = lv_label_create(btnClear);
  lv_label_set_text(lcl, "LIMPIAR");
  lv_obj_set_style_text_font(lcl, &font_sm_14, 0);
  lv_obj_set_style_text_color(lcl, C(th.muted), 0);
  lv_obj_center(lcl);
  lv_obj_add_event_cb(btnClear, [](lv_event_t* e) {
    lv_obj_t* input = (lv_obj_t*)lv_event_get_user_data(e);
    if (input) lv_textarea_set_text(input, "");
  }, LV_EVENT_CLICKED, ta);

  lv_obj_t* btnConn = lv_btn_create(card);
  lv_obj_set_size(btnConn, 200, 40);
  lv_obj_align(btnConn, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
  styleFlatBox(btnConn, th.accent, th.accent, 2);
  lv_obj_t* lo = lv_label_create(btnConn);
  lv_label_set_text(lo, "CONECTAR ->");
  lv_obj_set_style_text_font(lo, &font_sm_14, 0);
  lv_obj_set_style_text_color(lo, C(0xFFFFFF), 0);
  lv_obj_center(lo);

  auto submitWifi = [](lv_obj_t* input) {
    if (!input) return;
    String pass = lv_textarea_get_text(input);
    NetServices::connectWifi(s_pendingWifiSsid, pass);
    closeModalAndKeyboard();
  };
  lv_obj_add_event_cb(btnConn, [](lv_event_t* e) {
    lv_obj_t* input = (lv_obj_t*)lv_event_get_user_data(e);
    if (!input) return;
    String pass = lv_textarea_get_text(input);
    NetServices::connectWifi(s_pendingWifiSsid, pass);
    closeModalAndKeyboard();
  }, LV_EVENT_CLICKED, ta);
  attachKeyboard(ta, submitWifi);
}

// ============================================================================
// Action Center Drawer (Centro de Acciones)
// ============================================================================
static void closeActionDrawer() {
  if (s_actionDrawer) { lv_obj_delete(s_actionDrawer); s_actionDrawer = nullptr; }
}

static void toggleActionDrawer() {
  if (s_actionDrawer) { closeActionDrawer(); return; }
  const auto& th = ThemeEngine::current();

  s_actionDrawer = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_actionDrawer, 800, 444);
  lv_obj_align(s_actionDrawer, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_set_style_bg_color(s_actionDrawer, C(th.bg), 0);
  lv_obj_set_style_bg_opa(s_actionDrawer, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(s_actionDrawer, 0, 0);
  lv_obj_set_style_pad_all(s_actionDrawer, 20, 0);
  lv_obj_remove_flag(s_actionDrawer, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* hdr = lv_label_create(s_actionDrawer);
  lv_label_set_text(hdr, "CENTRO DE ACCIONES");
  lv_obj_set_style_text_font(hdr, &font_doto_28, 0);
  lv_obj_set_style_text_color(hdr, C(th.text), 0);
  lv_obj_align(hdr, LV_ALIGN_TOP_LEFT, 0, 0);

  lv_obj_t* closeBtn = lv_btn_create(s_actionDrawer);
  lv_obj_set_size(closeBtn, 110, 36);
  lv_obj_align(closeBtn, LV_ALIGN_TOP_RIGHT, 0, 0);
  styleFlatBox(closeBtn, th.surface2, th.border, 2);
  lv_obj_t* cl = lv_label_create(closeBtn);
  lv_label_set_text(cl, "CERRAR X");
  lv_obj_set_style_text_font(cl, &font_sm_12, 0);
  lv_obj_set_style_text_color(cl, C(th.text), 0);
  lv_obj_center(cl);
  lv_obj_add_event_cb(closeBtn, [](lv_event_t*) { closeActionDrawer(); }, LV_EVENT_CLICKED, nullptr);

  // 6 Quick Metro Toggle Tiles
  auto makeQuickTile = [&](int col, int row, const char* title, const char* state, bool active, lv_event_cb_t cb) {
    lv_obj_t* t = lv_btn_create(s_actionDrawer);
    lv_obj_set_size(t, 240, 108);
    lv_obj_set_pos(t, col * 258, 56 + row * 124);
    styleFlatBox(t, active ? th.accent : th.surface, active ? th.accent : th.border, 2);
    lv_obj_set_style_pad_all(t, 14, 0);

    lv_obj_t* lt = lv_label_create(t);
    lv_label_set_text(lt, title);
    lv_obj_set_style_text_font(lt, &font_sg_20, 0);
    lv_obj_set_style_text_color(lt, C(active ? 0xFFFFFF : th.text), 0);
    lv_obj_align(lt, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t* ls = lv_label_create(t);
    lv_label_set_text(ls, state);
    lv_obj_set_style_text_font(ls, &font_sm_12, 0);
    lv_obj_set_style_text_color(ls, C(active ? 0xF0F0F0 : th.muted), 0);
    lv_obj_align(ls, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    lv_obj_add_event_cb(t, cb, LV_EVENT_CLICKED, nullptr);
  };

  bool wifiOn = NetServices::g_wifiEnabled;
  makeQuickTile(0, 0, "Wi-Fi", wifiOn ? (WiFi.status() == WL_CONNECTED ? WiFi.SSID().c_str() : "ENCENDIDO") : "APAGADO", wifiOn,
    [](lv_event_t*) {
      NetServices::setWifiEnabled(!NetServices::g_wifiEnabled);
      closeActionDrawer();
      toggleActionDrawer();
    });

  makeQuickTile(1, 0, "Bluetooth LE", g_cfg.bleEnabled ? "ACTIVO (BLE 5.0)" : "APAGADO", g_cfg.bleEnabled,
    [](lv_event_t*) {
      NetServices::setBleEnabled(!g_cfg.bleEnabled);
      closeActionDrawer();
      toggleActionDrawer();
    });

  makeQuickTile(2, 0, "Cambiar Tema", th.name, true,
    [](lv_event_t*) {
      uint8_t next = (ThemeEngine::g_activeId + 1) % THEME_COUNT;
      g_cfg.themeId = next;
      g_cfg.save();
      ThemeEngine::set(next);
      closeActionDrawer();
      applyThemeAndRefresh();
    });

  makeQuickTile(0, 1, "Ajustes", "WI-FI · BLE · APPS", false,
    [](lv_event_t*) { closeActionDrawer(); navigateTo(Page::SETTINGS, SettingsTab::WIFI); });

  makeQuickTile(1, 1, "Lista de Apps", "VISTA ALFABÉTICA", false,
    [](lv_event_t*) { closeActionDrawer(); navigateTo(Page::APP_LIST); });

  makeQuickTile(2, 1, "SD Bootloader", "ACTUALIZAR DESDE SD", false,
    [](lv_event_t*) { rebootToSDBootloader(); });

  // Live Hardware Telemetry Footer
  lv_obj_t* foot = lv_obj_create(s_actionDrawer);
  lv_obj_set_size(foot, 756, 84);
  lv_obj_align(foot, LV_ALIGN_BOTTOM_MID, 0, 0);
  styleFlatBox(foot, th.surface, th.border, 2);
  lv_obj_set_style_pad_all(foot, 12, 0);
  lv_obj_remove_flag(foot, LV_OBJ_FLAG_SCROLLABLE);

  char statBuf[220];
  snprintf(statBuf, sizeof(statBuf),
           "HARDWARE // ESP32-S3 240MHZ  ·  PSRAM LIBRE: %u KB  ·  HEAP: %u KB\n"
           "RED // IP: %s  ·  MICROSD: %s (%llu MB)",
           (unsigned)(ESP.getFreePsram() / 1024),
           (unsigned)(ESP.getFreeHeap() / 1024),
           WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "0.0.0.0",
           BoardHAL::g_state.sd_ok ? "MONTADA" : "NO DETECTADA",
           (unsigned long long)BoardHAL::g_state.sd_total_mb);

  lv_obj_t* fl = lv_label_create(foot);
  lv_label_set_text(fl, statBuf);
  lv_obj_set_style_text_font(fl, &font_sm_14, 0);
  lv_obj_set_style_text_color(fl, C(th.muted), 0);
  lv_obj_align(fl, LV_ALIGN_LEFT_MID, 4, 0);
}

// ============================================================================
// Persistent Status Bar (36px)
// ============================================================================
static void buildStatusBar() {
  const auto& th = ThemeEngine::current();
  if (s_statusBar) lv_obj_delete(s_statusBar);

  s_statusBar = lv_obj_create(s_root);
  lv_obj_set_size(s_statusBar, 800, 36);
  lv_obj_align(s_statusBar, LV_ALIGN_TOP_MID, 0, 0);
  styleFlatBox(s_statusBar, th.bg, th.border, 0);
  lv_obj_set_style_border_side(s_statusBar, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_pad_hor(s_statusBar, 14, 0);
  lv_obj_set_style_pad_ver(s_statusBar, 0, 0);
  lv_obj_remove_flag(s_statusBar, LV_OBJ_FLAG_SCROLLABLE);

  // Left: Home trigger (Dot + NOTHING // METRO)
  lv_obj_t* homeArea = lv_obj_create(s_statusBar);
  lv_obj_set_size(homeArea, 210, 32);
  lv_obj_align(homeArea, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_set_style_bg_opa(homeArea, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(homeArea, 0, 0);
  lv_obj_set_style_pad_all(homeArea, 0, 0);
  lv_obj_remove_flag(homeArea, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(homeArea, [](lv_event_t*) {
    closeActionDrawer();
    closeModalAndKeyboard();
    navigateTo(Page::START_TILES);
  }, LV_EVENT_CLICKED, nullptr);

  s_sbDot = lv_obj_create(homeArea);
  lv_obj_set_size(s_sbDot, 10, 10);
  lv_obj_align(s_sbDot, LV_ALIGN_LEFT_MID, 0, 0);
  styleFlatBox(s_sbDot, th.accent, th.accent, LV_RADIUS_CIRCLE);

  lv_obj_t* brand = lv_label_create(homeArea);
  lv_label_set_text(brand, "NOTHING // METRO");
  lv_obj_set_style_text_font(brand, &font_sm_12, 0);
  lv_obj_set_style_text_color(brand, C(th.text), 0);
  lv_obj_align(brand, LV_ALIGN_LEFT_MID, 18, 0);

  // Center: Clock + Theme Tag
  s_sbClock = lv_label_create(s_statusBar);
  lv_label_set_text(s_sbClock, "20:00");
  lv_obj_set_style_text_font(s_sbClock, &font_sm_14, 0);
  lv_obj_set_style_text_color(s_sbClock, C(th.text), 0);
  lv_obj_align(s_sbClock, LV_ALIGN_CENTER, -36, 0);

  s_sbThemeTag = lv_label_create(s_statusBar);
  lv_label_set_text(s_sbThemeTag, th.code);
  lv_obj_set_style_text_font(s_sbThemeTag, &font_sm_12, 0);
  lv_obj_set_style_text_color(s_sbThemeTag, C(th.accent), 0);
  lv_obj_align(s_sbThemeTag, LV_ALIGN_CENTER, 34, 0);

  // Right: Status badges + Action Center button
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
  lv_obj_set_style_text_color(s_sbSd, C(BoardHAL::g_state.sd_ok ? th.text : th.muted), 0);

  s_sbBle = lv_label_create(rightBox);
  lv_label_set_text(s_sbBle, g_cfg.bleEnabled ? "BLE" : "BLE-");
  lv_obj_set_style_text_font(s_sbBle, &font_sm_12, 0);
  lv_obj_set_style_text_color(s_sbBle, C(g_cfg.bleEnabled ? th.accent2 : th.muted), 0);

  s_sbWifi = lv_label_create(rightBox);
  lv_label_set_text(s_sbWifi, "WI-FI");
  lv_obj_set_style_text_font(s_sbWifi, &font_sm_12, 0);
  lv_obj_set_style_text_color(s_sbWifi, C(th.muted), 0);

  lv_obj_t* menuBtn = lv_btn_create(rightBox);
  lv_obj_set_size(menuBtn, 62, 24);
  styleFlatBox(menuBtn, th.surface2, th.border, 2);
  lv_obj_t* ml = lv_label_create(menuBtn);
  lv_label_set_text(ml, "MENU");
  lv_obj_set_style_text_font(ml, &font_sm_12, 0);
  lv_obj_set_style_text_color(ml, C(th.text), 0);
  lv_obj_center(ml);
  lv_obj_add_event_cb(menuBtn, [](lv_event_t*) { toggleActionDrawer(); }, LV_EVENT_CLICKED, nullptr);
}

// ============================================================================
// Seasonal Particles on Start Screen
// ============================================================================
static void clearParticles() {
  for (int i = 0; i < PARTICLE_COUNT; i++) s_particles[i] = nullptr;
}

static void spawnSeasonalParticles(lv_obj_t* parent) {
  clearParticles();
  const auto& th = ThemeEngine::current();
  if (!th.particles) return;

  for (int i = 0; i < PARTICLE_COUNT; i++) {
    lv_obj_t* p = lv_obj_create(parent);
    int sz = (i % 3 == 0) ? 6 : 4;
    lv_obj_set_size(p, sz, sz);
    uint32_t col = (i % 2 == 0) ? th.accent2 : th.accent;
    lv_obj_set_style_bg_color(p, C(col), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_60, 0);
    lv_obj_set_style_border_width(p, 0, 0);
    lv_obj_set_style_radius(p, 0, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_CLICKABLE);
    s_pX[i] = (i * 67 + 20) % 780;
    s_pY[i] = (i * 39) % 420;
    s_pSpeed[i] = 2 + (i % 3);
    lv_obj_set_pos(p, s_pX[i], s_pY[i]);
    s_particles[i] = p;
  }
}

// ============================================================================
// PAGE 1: START SCREEN (METRO MOSAICOS / LIVE TILES)
// ============================================================================
static lv_obj_t* createMetroTile(lv_obj_t* parent, int x, int y, int w, int h,
                                 uint32_t bg, uint32_t border, const char* tag,
                                 const char* title, const char* sub,
                                 lv_obj_t** outSubLbl, lv_event_cb_t onClick, void* userData = nullptr,
                                 bool accentBarLeft = false) {
  const auto& th = ThemeEngine::current();
  lv_obj_t* tile = lv_btn_create(parent);
  lv_obj_set_pos(tile, x, y);
  lv_obj_set_size(tile, w, h);
  styleFlatBox(tile, bg, border, 2);
  lv_obj_set_style_bg_color(tile, C(th.surface2), LV_STATE_PRESSED);
  lv_obj_set_style_pad_all(tile, 14, 0);
  lv_obj_remove_flag(tile, LV_OBJ_FLAG_SCROLLABLE);

  if (accentBarLeft) {
    lv_obj_t* bar = lv_obj_create(tile);
    lv_obj_set_size(bar, 4, h - 28);
    lv_obj_align(bar, LV_ALIGN_LEFT_MID, -6, 0);
    styleFlatBox(bar, th.accent, th.accent, 0);
  }

  bool isSolidAccent = (bg == th.accent);
  uint32_t titleCol = isSolidAccent ? 0xFFFFFF : th.text;
  uint32_t subCol   = isSolidAccent ? 0xEFEFEF : th.muted;
  uint32_t tagCol   = isSolidAccent ? 0xFFFFFF : th.accent;

  if (tag && tag[0]) {
    lv_obj_t* lt = lv_label_create(tile);
    lv_label_set_text(lt, tag);
    lv_obj_set_style_text_font(lt, &font_sm_12, 0);
    lv_obj_set_style_text_color(lt, C(tagCol), 0);
    lv_obj_align(lt, LV_ALIGN_TOP_LEFT, accentBarLeft ? 8 : 0, 0);
  }

  lv_obj_t* lTitle = lv_label_create(tile);
  lv_label_set_text(lTitle, title);
  lv_obj_set_style_text_font(lTitle, &font_sg_20, 0);
  lv_obj_set_style_text_color(lTitle, C(titleCol), 0);
  lv_obj_align(lTitle, LV_ALIGN_BOTTOM_LEFT, accentBarLeft ? 8 : 0, sub ? -22 : 0);

  if (sub) {
    lv_obj_t* lSub = lv_label_create(tile);
    lv_label_set_text(lSub, sub);
    lv_obj_set_style_text_font(lSub, &font_sm_12, 0);
    lv_obj_set_style_text_color(lSub, C(subCol), 0);
    lv_obj_set_width(lSub, w - 34);
    lv_label_set_long_mode(lSub, LV_LABEL_LONG_DOT);
    lv_obj_align(lSub, LV_ALIGN_BOTTOM_LEFT, accentBarLeft ? 8 : 0, 0);
    if (outSubLbl) *outSubLbl = lSub;
  }

  if (onClick) lv_obj_add_event_cb(tile, onClick, LV_EVENT_CLICKED, userData);
  return tile;
}

static void buildStartTiles() {
  const auto& th = ThemeEngine::current();
  s_tileClock = s_tileDate = s_tileWifiSub = s_tileBleSub = s_tileYtmSub = s_tileSysSub = nullptr;

  lv_obj_t* grid = lv_obj_create(s_content);
  lv_obj_set_size(grid, 800, 444);
  lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(grid, 0, 0);
  lv_obj_set_style_pad_all(grid, 0, 0);
  lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE);

  // ---- COLUMN 1 (x=14, w=304): Hero Clock Live Tile + YouTube Music Wide Live Tile ----
  lv_obj_t* clockTile = lv_btn_create(grid);
  lv_obj_set_pos(clockTile, 14, 14);
  lv_obj_set_size(clockTile, 304, 212);
  styleFlatBox(clockTile, th.surface, th.border, 2);
  lv_obj_set_style_pad_all(clockTile, 18, 0);
  lv_obj_remove_flag(clockTile, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(clockTile, [](lv_event_t*) { navigateTo(Page::CALENDAR_EVENTS); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* banner = lv_label_create(clockTile);
  lv_label_set_text(banner, th.banner);
  lv_obj_set_style_text_font(banner, &font_sm_12, 0);
  lv_obj_set_style_text_color(banner, C(th.accent), 0);
  lv_obj_set_width(banner, 268);
  lv_label_set_long_mode(banner, LV_LABEL_LONG_DOT);
  lv_obj_align(banner, LV_ALIGN_TOP_LEFT, 0, 0);

  char tBuf[24], dBuf[48];
  getFormattedTime(tBuf, sizeof(tBuf), dBuf, sizeof(dBuf));

  s_tileClock = lv_label_create(clockTile);
  lv_label_set_text(s_tileClock, tBuf);
  lv_obj_set_style_text_font(s_tileClock, &font_doto_48, 0);
  lv_obj_set_style_text_color(s_tileClock, C(th.text), 0);
  lv_obj_align(s_tileClock, LV_ALIGN_LEFT_MID, 0, -6);

  s_tileDate = lv_label_create(clockTile);
  lv_label_set_text(s_tileDate, dBuf);
  lv_obj_set_style_text_font(s_tileDate, &font_sm_14, 0);
  lv_obj_set_style_text_color(s_tileDate, C(th.muted), 0);
  lv_obj_align(s_tileDate, LV_ALIGN_BOTTOM_LEFT, 0, -20);

  lv_obj_t* ownerLbl = lv_label_create(clockTile);
  String hi = "HOLA, " + g_cfg.ownerName + " · CALENDARIO >";
  lv_label_set_text(ownerLbl, hi.c_str());
  lv_obj_set_style_text_font(ownerLbl, &font_sm_12, 0);
  lv_obj_set_style_text_color(ownerLbl, C(th.accent2), 0);
  lv_obj_align(ownerLbl, LV_ALIGN_BOTTOM_LEFT, 0, 0);

  // YouTube Music Wide Live Tile
  createMetroTile(grid, 14, 238, 304, 192, th.surface, th.border,
                  "YOUTUBE MUSIC // HUB", NetServices::g_ytm.title.c_str(),
                  NetServices::g_ytm.artist.c_str(), &s_tileYtmSub,
                  [](lv_event_t*) { navigateTo(Page::YOUTUBE_MUSIC); }, nullptr, true);

  // Big dot-matrix play glyph inside YT Music tile
  lv_obj_t* musicTag = lv_label_create(grid);
  lv_label_set_text(musicTag, "MÚSICA");
  lv_obj_set_style_text_font(musicTag, &font_doto_28, 0);
  lv_obj_set_style_text_color(musicTag, C(th.accent), 0);
  lv_obj_set_pos(musicTag, 38, 286);
  lv_obj_remove_flag(musicTag, LV_OBJ_FLAG_CLICKABLE);

  // ---- COLUMN 2 (x=330, w=224): Wi-Fi, Bluetooth LE, Navegador Web ----
  String wifiSub = (WiFi.status() == WL_CONNECTED)
      ? (WiFi.SSID() + " (" + String(WiFi.RSSI()) + " dBm)")
      : NetServices::g_wifiStatusText;
  createMetroTile(grid, 330, 14, 224, 132, th.surface, th.border,
                  "RED // 2.4GHZ", "Wi-Fi", wifiSub.c_str(), &s_tileWifiSub,
                  [](lv_event_t*) { navigateTo(Page::SETTINGS, SettingsTab::WIFI); });

  String bleSub = g_cfg.bleEnabled
      ? ("BLE 5.0 · " + String(NetServices::g_bleList.size()) + " disp.")
      : "Desactivado";
  createMetroTile(grid, 330, 158, 224, 132, th.surface, th.border,
                  "RADIO // BLE 5.0", "Bluetooth", bleSub.c_str(), &s_tileBleSub,
                  [](lv_event_t*) { navigateTo(Page::SETTINGS, SettingsTab::BLUETOOTH); });

  createMetroTile(grid, 330, 302, 224, 128, th.surface, th.border,
                  "METRONET // v1.5", "Navegador", "HTML · XML · RSS · SD", nullptr,
                  [](lv_event_t*) { navigateTo(Page::WEB_BROWSER); });

  // ---- COLUMN 3 (x=566, w=220): Temas, Ajustes + Notas, Sistema + Lista Apps ----
  createMetroTile(grid, 566, 14, 220, 132, th.accent, th.accent,
                  th.code, "Temas", th.name, nullptr,
                  [](lv_event_t*) { navigateTo(Page::SETTINGS, SettingsTab::THEMES); });

  createMetroTile(grid, 566, 158, 104, 132, th.surface, th.border,
                  "CFG", "Ajustes", "Wi-Fi·BLE", nullptr,
                  [](lv_event_t*) { navigateTo(Page::SETTINGS, SettingsTab::WIFI); });

  char notesSub[24];
  snprintf(notesSub, sizeof(notesSub), "%u notas", (unsigned)PIMStorage::g_notes.size());
  createMetroTile(grid, 682, 158, 104, 132, th.surface, th.border,
                  "PIM", "Notas", notesSub, nullptr,
                  [](lv_event_t*) { navigateTo(Page::NOTES); });

  // Bottom Split: Sistema (left) + All Apps Arrow (right)
  char sysBuf[32];
  snprintf(sysBuf, sizeof(sysBuf), "PSRAM %uM", (unsigned)(ESP.getFreePsram() / (1024 * 1024)));
  createMetroTile(grid, 566, 302, 104, 128, th.surface, th.border,
                  "SD", "Sistema", sysBuf, &s_tileSysSub,
                  [](lv_event_t*) { navigateTo(Page::SETTINGS, SettingsTab::SYSTEM_SD); });

  lv_obj_t* appsBtn = lv_btn_create(grid);
  lv_obj_set_pos(appsBtn, 682, 302);
  lv_obj_set_size(appsBtn, 104, 128);
  styleFlatBox(appsBtn, th.surface2, th.accent, 2);
  lv_obj_remove_flag(appsBtn, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(appsBtn, [](lv_event_t*) { navigateTo(Page::APP_LIST); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* arrow = lv_label_create(appsBtn);
  lv_label_set_text(arrow, "->");
  lv_obj_set_style_text_font(arrow, &font_doto_28, 0);
  lv_obj_set_style_text_color(arrow, C(th.accent), 0);
  lv_obj_align(arrow, LV_ALIGN_TOP_LEFT, 6, 8);

  lv_obj_t* appsLbl = lv_label_create(appsBtn);
  lv_label_set_text(appsLbl, "Lista\nApps");
  lv_obj_set_style_text_font(appsLbl, &font_sg_16, 0);
  lv_obj_set_style_text_color(appsLbl, C(th.text), 0);
  lv_obj_align(appsLbl, LV_ALIGN_BOTTOM_LEFT, 6, -4);

  // Subtle seasonal particles on top (non-clickable)
  spawnSeasonalParticles(grid);
}

// ============================================================================
// PAGE 2: APP LIST (WINDOWS 10 MOBILE ALPHABETICAL LIST)
// ============================================================================
struct AppEntry {
  const char* letter;
  const char* name;
  const char* desc;
  Page page;
  SettingsTab tab;
};

static const AppEntry ALL_APPS[] = {
  {"A", "Ajustes",             "Configuración estilo Metro del sistema",   Page::SETTINGS, SettingsTab::WIFI},
  {"A", "Ajustes de Apps",     "URLs de YouTube Music, Web, reloj y cumple", Page::SETTINGS, SettingsTab::APP_CONFIG},
  {"B", "Bluetooth LE",        "Escáner en vivo y conexión BLE 5.0",       Page::SETTINGS, SettingsTab::BLUETOOTH},
  {"C", "Calendario",          "Vista mensual, eventos y recordatorios",   Page::CALENDAR_EVENTS, SettingsTab::WIFI},
  {"N", "Navegador MetroNet",  "Parser HTML/XML/RSS + enlaces + MicroSD",  Page::WEB_BROWSER, SettingsTab::WIFI},
  {"N", "Notas",               "Bloc de notas persistente en SD y NVS",    Page::NOTES, SettingsTab::WIFI},
  {"S", "Sistema y MicroSD",   "Diagnóstico ESP32-S3, FPS y SD Boot",      Page::SETTINGS, SettingsTab::SYSTEM_SD},
  {"T", "Temas",               "Motor estacional NothingOS x Metro UI",    Page::SETTINGS, SettingsTab::THEMES},
  {"W", "Wi-Fi",               "Escaneo, teclado numérico y conexión NVS", Page::SETTINGS, SettingsTab::WIFI},
  {"Y", "YouTube Music",       "Hub multimedia y Companion de Google",     Page::YOUTUBE_MUSIC, SettingsTab::WIFI}
};

static void buildAppList() {
  const auto& th = ThemeEngine::current();

  lv_obj_t* top = lv_obj_create(s_content);
  lv_obj_set_size(top, 800, 58);
  lv_obj_align(top, LV_ALIGN_TOP_MID, 0, 0);
  styleFlatBox(top, th.bg, th.border, 0);
  lv_obj_set_style_border_side(top, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_pad_hor(top, 18, 0);
  lv_obj_remove_flag(top, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* backBtn = lv_btn_create(top);
  lv_obj_set_size(backBtn, 146, 36);
  lv_obj_align(backBtn, LV_ALIGN_LEFT_MID, 0, 0);
  styleFlatBox(backBtn, th.surface2, th.border, 2);
  lv_obj_t* bl = lv_label_create(backBtn);
  lv_label_set_text(bl, "<- MOSAICOS");
  lv_obj_set_style_text_font(bl, &font_sm_12, 0);
  lv_obj_set_style_text_color(bl, C(th.text), 0);
  lv_obj_center(bl);
  lv_obj_add_event_cb(backBtn, [](lv_event_t*) { navigateTo(Page::START_TILES); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* ttl = lv_label_create(top);
  lv_label_set_text(ttl, "TODAS LAS APPS");
  lv_obj_set_style_text_font(ttl, &font_doto_28, 0);
  lv_obj_set_style_text_color(ttl, C(th.text), 0);
  lv_obj_align(ttl, LV_ALIGN_LEFT_MID, 166, 0);

  lv_obj_t* list = lv_obj_create(s_content);
  lv_obj_set_size(list, 800, 386);
  lv_obj_align(list, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(list, 0, 0);
  lv_obj_set_style_pad_all(list, 18, 0);
  lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(list, 10, 0);

  const char* prevLetter = "";
  for (size_t i = 0; i < sizeof(ALL_APPS) / sizeof(ALL_APPS[0]); i++) {
    const auto& app = ALL_APPS[i];
    if (strcmp(prevLetter, app.letter) != 0) {
      prevLetter = app.letter;
      lv_obj_t* badge = lv_obj_create(list);
      lv_obj_set_size(badge, 42, 42);
      styleFlatBox(badge, th.accent, th.accent, 2);
      lv_obj_remove_flag(badge, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_t* blt = lv_label_create(badge);
      lv_label_set_text(blt, app.letter);
      lv_obj_set_style_text_font(blt, &font_doto_28, 0);
      lv_obj_set_style_text_color(blt, C(0xFFFFFF), 0);
      lv_obj_center(blt);
    }

    lv_obj_t* row = lv_btn_create(list);
    lv_obj_set_size(row, 744, 62);
    styleFlatBox(row, th.surface, th.border, 2);
    lv_obj_set_style_pad_hor(row, 16, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* iconSq = lv_obj_create(row);
    lv_obj_set_size(iconSq, 36, 36);
    lv_obj_align(iconSq, LV_ALIGN_LEFT_MID, 0, 0);
    styleFlatBox(iconSq, th.surface2, th.accent, 2);
    lv_obj_remove_flag(iconSq, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* il = lv_label_create(iconSq);
    lv_label_set_text(il, app.letter);
    lv_obj_set_style_text_font(il, &font_sm_14, 0);
    lv_obj_set_style_text_color(il, C(th.accent), 0);
    lv_obj_center(il);

    lv_obj_t* nm = lv_label_create(row);
    lv_label_set_text(nm, app.name);
    lv_obj_set_style_text_font(nm, &font_sg_20, 0);
    lv_obj_set_style_text_color(nm, C(th.text), 0);
    lv_obj_align(nm, LV_ALIGN_LEFT_MID, 52, -10);

    lv_obj_t* ds = lv_label_create(row);
    lv_label_set_text(ds, app.desc);
    lv_obj_set_style_text_font(ds, &font_sm_12, 0);
    lv_obj_set_style_text_color(ds, C(th.muted), 0);
    lv_obj_align(ds, LV_ALIGN_LEFT_MID, 52, 12);

    lv_obj_add_event_cb(row, [](lv_event_t* e) {
      size_t idx = (size_t)(uintptr_t)lv_event_get_user_data(e);
      navigateTo(ALL_APPS[idx].page, ALL_APPS[idx].tab);
    }, LV_EVENT_CLICKED, (void*)(uintptr_t)i);
  }
}

// ============================================================================
// PAGE 3: METRO SETTINGS (WI-FI, BLUETOOTH, TEMAS, APPS, SISTEMA)
// ============================================================================
static void refreshWifiListUI() {
  if (!s_wifiListBox || s_currentPage != Page::SETTINGS || s_settingsTab != SettingsTab::WIFI) return;
  const auto& th = ThemeEngine::current();
  lv_obj_clean(s_wifiListBox);

  if (s_wifiStatusLbl) {
    String st = NetServices::g_wifiScanning ? "Escaneando redes 2.4 GHz..." : NetServices::g_wifiStatusText;
    lv_label_set_text(s_wifiStatusLbl, st.c_str());
  }

  std::vector<WifiNetInfo> copy;
  if (xSemaphoreTake(NetServices::g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    copy = NetServices::g_wifiList;
    xSemaphoreGive(NetServices::g_mutex);
  }

  if (copy.empty()) {
    lv_obj_t* empty = lv_label_create(s_wifiListBox);
    lv_label_set_text(empty, NetServices::g_wifiScanning ? "Buscando redes cercanas..." : "Pulsa 'ESCANEAR REDES' para buscar Wi-Fi.");
    lv_obj_set_style_text_font(empty, &font_sg_16, 0);
    lv_obj_set_style_text_color(empty, C(th.muted), 0);
    return;
  }

  for (size_t i = 0; i < copy.size(); i++) {
    const auto& net = copy[i];
    bool isConnected = (WiFi.status() == WL_CONNECTED && WiFi.SSID() == net.ssid);

    lv_obj_t* row = lv_btn_create(s_wifiListBox);
    lv_obj_set_size(row, 530, 56);
    styleFlatBox(row, isConnected ? th.surface2 : th.surface, isConnected ? th.accent : th.border, 2);
    lv_obj_set_style_pad_hor(row, 14, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* ln = lv_label_create(row);
    lv_label_set_text(ln, net.ssid.c_str());
    lv_obj_set_style_text_font(ln, &font_sg_16, 0);
    lv_obj_set_style_text_color(ln, C(th.text), 0);
    lv_obj_align(ln, LV_ALIGN_LEFT_MID, 0, -8);

    char meta[64];
    snprintf(meta, sizeof(meta), "%d dBm  ·  %s%s", (int)net.rssi,
             net.secured ? "SEGURA" : "ABIERTA",
             isConnected ? "  ·  CONECTADA" : "");
    lv_obj_t* lm = lv_label_create(row);
    lv_label_set_text(lm, meta);
    lv_obj_set_style_text_font(lm, &font_sm_12, 0);
    lv_obj_set_style_text_color(lm, C(isConnected ? th.accent : th.muted), 0);
    lv_obj_align(lm, LV_ALIGN_LEFT_MID, 0, 12);

    char* ssidDup = strdup(net.ssid.c_str());
    lv_obj_add_event_cb(row, [](lv_event_t* e) {
      const char* s = (const char*)lv_event_get_user_data(e);
      if (s) openWifiPasswordModal(String(s));
    }, LV_EVENT_CLICKED, ssidDup);
    lv_obj_add_event_cb(row, [](lv_event_t* e) {
      free(lv_event_get_user_data(e));
    }, LV_EVENT_DELETE, ssidDup);
  }
}

static void refreshBleListUI() {
  if (!s_bleListBox || s_currentPage != Page::SETTINGS || s_settingsTab != SettingsTab::BLUETOOTH) return;
  const auto& th = ThemeEngine::current();
  lv_obj_clean(s_bleListBox);

  if (s_bleStatusLbl) {
    if (!g_cfg.bleEnabled) {
      lv_label_set_text(s_bleStatusLbl, "Bluetooth 5.0 LE desactivado");
    } else if (NetServices::g_bleConnecting) {
      lv_label_set_text(s_bleStatusLbl, "Conectando y leyendo nombre GAP...");
    } else if (NetServices::g_bleScanning) {
      char buf[96];
      snprintf(buf, sizeof(buf), "ESCANEANDO EN VIVO · %u disp. (resolviendo nombres...)", (unsigned)NetServices::g_bleList.size());
      lv_label_set_text(s_bleStatusLbl, buf);
    } else if (NetServices::g_bleConnected) {
      String st = "CONECTADO A: " + NetServices::g_bleConnectedName;
      lv_label_set_text(s_bleStatusLbl, st.c_str());
    } else if (NetServices::g_bleStatusNote.length() > 0) {
      lv_label_set_text(s_bleStatusLbl, NetServices::g_bleStatusNote.c_str());
    } else {
      char buf[80];
      snprintf(buf, sizeof(buf), "BLE 5.0 ACTIVO · %u dispositivos encontrados", (unsigned)NetServices::g_bleList.size());
      lv_label_set_text(s_bleStatusLbl, buf);
    }
  }

  std::vector<BleDevInfo> copy;
  if (xSemaphoreTake(NetServices::g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    copy = NetServices::g_bleList;
    xSemaphoreGive(NetServices::g_mutex);
  }

  if (copy.empty()) {
    lv_obj_t* empty = lv_label_create(s_bleListBox);
    lv_label_set_text(empty, NetServices::g_bleScanning ? "Buscando dispositivos y nombres BLE..." : "Pulsa 'ESCANEAR BLE' para buscar dispositivos cercanos.");
    lv_obj_set_style_text_font(empty, &font_sg_16, 0);
    lv_obj_set_style_text_color(empty, C(th.muted), 0);
    return;
  }

  for (const auto& d : copy) {
    bool isConn = (NetServices::g_bleConnected && NetServices::g_bleConnectedMac == d.mac);

    lv_obj_t* row = lv_btn_create(s_bleListBox);
    lv_obj_set_size(row, 534, 58);
    styleFlatBox(row, isConn ? th.surface2 : th.surface, isConn ? th.accent : th.border, 2);
    lv_obj_set_style_pad_hor(row, 14, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* ln = lv_label_create(row);
    lv_label_set_text(ln, d.name.c_str());
    lv_obj_set_width(ln, 380);
    lv_label_set_long_mode(ln, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(ln, &font_sg_16, 0);
    lv_obj_set_style_text_color(ln, C(d.hasRealName || isConn ? th.text : th.muted), 0);
    lv_obj_align(ln, LV_ALIGN_LEFT_MID, 0, -9);

    char meta[96];
    if (d.vendor.length() > 0 && d.hasRealName) {
      snprintf(meta, sizeof(meta), "%s  ·  %s  ·  %d dBm", d.vendor.c_str(), d.mac.c_str(), d.rssi);
    } else {
      snprintf(meta, sizeof(meta), "%s  ·  %d dBm", d.mac.c_str(), d.rssi);
    }
    lv_obj_t* lm = lv_label_create(row);
    lv_label_set_text(lm, meta);
    lv_obj_set_style_text_font(lm, &font_sm_12, 0);
    lv_obj_set_style_text_color(lm, C(isConn ? th.accent : th.muted), 0);
    lv_obj_align(lm, LV_ALIGN_LEFT_MID, 0, 12);

    // Right action badge (CONECTAR / CONECTADO)
    lv_obj_t* badge = lv_label_create(row);
    lv_label_set_text(badge, isConn ? "CONECTADO" : "CONECTAR >");
    lv_obj_set_style_text_font(badge, &font_sm_12, 0);
    lv_obj_set_style_text_color(badge, C(isConn ? th.accent2 : th.accent), 0);
    lv_obj_align(badge, LV_ALIGN_RIGHT_MID, 0, 0);

    char* macDup = strdup(d.mac.c_str());
    lv_obj_add_event_cb(row, [](lv_event_t* e) {
      const char* m = (const char*)lv_event_get_user_data(e);
      if (m) NetServices::connectBleDevice(String(m));
    }, LV_EVENT_CLICKED, macDup);
    lv_obj_add_event_cb(row, [](lv_event_t* e) {
      free(lv_event_get_user_data(e));
    }, LV_EVENT_DELETE, macDup);
  }
}

static void buildSettingsPane(lv_obj_t* pane) {
  const auto& th = ThemeEngine::current();
  s_wifiListBox = s_wifiStatusLbl = s_bleListBox = s_bleStatusLbl = nullptr;

  if (s_settingsTab == SettingsTab::WIFI) {
    lv_obj_t* h = lv_label_create(pane);
    lv_label_set_text(h, "WI-FI Y RED");
    lv_obj_set_style_text_font(h, &font_doto_28, 0);
    lv_obj_set_style_text_color(h, C(th.text), 0);

    s_wifiStatusLbl = lv_label_create(pane);
    lv_label_set_text(s_wifiStatusLbl, NetServices::g_wifiStatusText.c_str());
    lv_obj_set_style_text_font(s_wifiStatusLbl, &font_sm_12, 0);
    lv_obj_set_style_text_color(s_wifiStatusLbl, C(th.accent), 0);

    // Controls row
    lv_obj_t* row = lv_obj_create(pane);
    lv_obj_set_size(row, 540, 46);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 12, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* sw = lv_switch_create(row);
    if (NetServices::g_wifiEnabled) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, C(th.accent), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, [](lv_event_t* e) {
      bool on = lv_obj_has_state((lv_obj_t*)lv_event_get_target(e), LV_STATE_CHECKED);
      NetServices::setWifiEnabled(on);
      refreshWifiListUI();
    }, LV_EVENT_VALUE_CHANGED, nullptr);

    lv_obj_t* scanBtn = lv_btn_create(row);
    lv_obj_set_size(scanBtn, 190, 38);
    styleFlatBox(scanBtn, th.accent, th.accent, 2);
    lv_obj_t* sl = lv_label_create(scanBtn);
    lv_label_set_text(sl, "ESCANEAR REDES");
    lv_obj_set_style_text_font(sl, &font_sm_12, 0);
    lv_obj_set_style_text_color(sl, C(0xFFFFFF), 0);
    lv_obj_center(sl);
    lv_obj_add_event_cb(scanBtn, [](lv_event_t*) {
      NetServices::startWifiScan();
      refreshWifiListUI();
    }, LV_EVENT_CLICKED, nullptr);

    s_wifiListBox = lv_obj_create(pane);
    lv_obj_set_size(s_wifiListBox, 548, 290);
    lv_obj_set_style_bg_opa(s_wifiListBox, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_wifiListBox, 0, 0);
    lv_obj_set_style_pad_all(s_wifiListBox, 0, 0);
    lv_obj_set_flex_flow(s_wifiListBox, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_wifiListBox, 8, 0);

    if (NetServices::g_wifiList.empty() && NetServices::g_wifiEnabled) {
      NetServices::startWifiScan();
    }
    refreshWifiListUI();

  } else if (s_settingsTab == SettingsTab::BLUETOOTH) {
    lv_obj_t* h = lv_label_create(pane);
    lv_label_set_text(h, "BLUETOOTH 5.0 LE");
    lv_obj_set_style_text_font(h, &font_doto_28, 0);
    lv_obj_set_style_text_color(h, C(th.text), 0);

    s_bleStatusLbl = lv_label_create(pane);
    lv_label_set_text(s_bleStatusLbl, g_cfg.bleEnabled ? "BLE 5.0 activo" : "Desactivado");
    lv_obj_set_style_text_font(s_bleStatusLbl, &font_sm_12, 0);
    lv_obj_set_style_text_color(s_bleStatusLbl, C(th.accent), 0);

    // Hardware note card (transparent technical honesty!)
    lv_obj_t* note = lv_obj_create(pane);
    lv_obj_set_size(note, 544, 58);
    styleFlatBox(note, th.surface2, th.accent, 2);
    lv_obj_set_style_pad_all(note, 8, 0);
    lv_obj_remove_flag(note, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* nl = lv_label_create(note);
    lv_label_set_text(nl, "HARDWARE ESP32-S3: Soporta Bluetooth 5.0 LE (teclados, sensores, controles). No incluye BT Classic A2DP para bocinas de audio.");
    lv_obj_set_width(nl, 524);
    lv_obj_set_style_text_font(nl, &font_sm_12, 0);
    lv_obj_set_style_text_color(nl, C(th.muted), 0);

    lv_obj_t* row = lv_obj_create(pane);
    lv_obj_set_size(row, 540, 44);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 12, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* sw = lv_switch_create(row);
    if (g_cfg.bleEnabled) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, C(th.accent), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, [](lv_event_t* e) {
      bool on = lv_obj_has_state((lv_obj_t*)lv_event_get_target(e), LV_STATE_CHECKED);
      NetServices::setBleEnabled(on);
      refreshBleListUI();
    }, LV_EVENT_VALUE_CHANGED, nullptr);

    lv_obj_t* scanBtn = lv_btn_create(row);
    lv_obj_set_size(scanBtn, 190, 38);
    styleFlatBox(scanBtn, th.accent, th.accent, 2);
    lv_obj_t* sl = lv_label_create(scanBtn);
    lv_label_set_text(sl, "ESCANEAR BLE");
    lv_obj_set_style_text_font(sl, &font_sm_12, 0);
    lv_obj_set_style_text_color(sl, C(0xFFFFFF), 0);
    lv_obj_center(sl);
    lv_obj_add_event_cb(scanBtn, [](lv_event_t*) {
      NetServices::startBleScan(true);
      refreshBleListUI();
    }, LV_EVENT_CLICKED, nullptr);

    s_bleListBox = lv_obj_create(pane);
    lv_obj_set_size(s_bleListBox, 548, 224);
    lv_obj_set_style_bg_opa(s_bleListBox, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_bleListBox, 0, 0);
    lv_obj_set_style_pad_all(s_bleListBox, 0, 0);
    lv_obj_set_flex_flow(s_bleListBox, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_bleListBox, 8, 0);

    // Auto-start continuous active name-resolving scan when opening Bluetooth settings
    if (g_cfg.bleEnabled && !NetServices::g_bleScanning && !NetServices::g_bleConnecting) {
      NetServices::startBleScan(false);
    }
    refreshBleListUI();

  } else if (s_settingsTab == SettingsTab::THEMES) {
    lv_obj_t* h = lv_label_create(pane);
    lv_label_set_text(h, "TEMAS Y FESTIVIDADES");
    lv_obj_set_style_text_font(h, &font_doto_28, 0);
    lv_obj_set_style_text_color(h, C(th.text), 0);

    // Auto-theme switch
    lv_obj_t* autoRow = lv_obj_create(pane);
    lv_obj_set_size(autoRow, 544, 42);
    styleFlatBox(autoRow, th.surface, th.border, 2);
    lv_obj_set_style_pad_hor(autoRow, 12, 0);
    lv_obj_remove_flag(autoRow, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* al = lv_label_create(autoRow);
    lv_label_set_text(al, "Activar tema automáticamente por fecha (NTP)");
    lv_obj_set_style_text_font(al, &font_sg_16, 0);
    lv_obj_set_style_text_color(al, C(th.text), 0);
    lv_obj_align(al, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t* asw = lv_switch_create(autoRow);
    if (g_cfg.autoThemeByDate) lv_obj_add_state(asw, LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(asw, C(th.accent), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_align(asw, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(asw, [](lv_event_t* e) {
      g_cfg.autoThemeByDate = lv_obj_has_state((lv_obj_t*)lv_event_get_target(e), LV_STATE_CHECKED);
      g_cfg.save();
    }, LV_EVENT_VALUE_CHANGED, nullptr);

    // 2x3 Grid of Theme Cards
    lv_obj_t* grid = lv_obj_create(pane);
    lv_obj_set_size(grid, 550, 270);
    lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(grid, 0, 0);
    lv_obj_set_style_pad_all(grid, 0, 0);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(grid, 10, 0);
    lv_obj_set_style_pad_row(grid, 10, 0);
    lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE);

    for (uint8_t i = 0; i < THEME_COUNT; i++) {
      const auto& p = ThemeEngine::get(i);
      bool sel = (i == ThemeEngine::g_activeId);
      lv_obj_t* card = lv_btn_create(grid);
      lv_obj_set_size(card, 266, 80);
      styleFlatBox(card, p.surface, sel ? p.accent : p.border, 2);
      lv_obj_set_style_border_width(card, sel ? 2 : 1, 0);
      lv_obj_set_style_pad_all(card, 10, 0);
      lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

      lv_obj_t* sw1 = lv_obj_create(card);
      lv_obj_set_size(sw1, 18, 56);
      lv_obj_align(sw1, LV_ALIGN_LEFT_MID, 0, 0);
      styleFlatBox(sw1, p.accent, p.accent, 0);

      lv_obj_t* sw2 = lv_obj_create(card);
      lv_obj_set_size(sw2, 6, 56);
      lv_obj_align(sw2, LV_ALIGN_LEFT_MID, 22, 0);
      styleFlatBox(sw2, p.accent2, p.accent2, 0);

      lv_obj_t* ln = lv_label_create(card);
      lv_label_set_text(ln, p.name);
      lv_obj_set_style_text_font(ln, &font_sg_16, 0);
      lv_obj_set_style_text_color(ln, C(p.text), 0);
      lv_obj_align(ln, LV_ALIGN_TOP_LEFT, 36, 4);

      lv_obj_t* ls = lv_label_create(card);
      lv_label_set_text(ls, p.code);
      lv_obj_set_style_text_font(ls, &font_sm_12, 0);
      lv_obj_set_style_text_color(ls, C(p.accent), 0);
      lv_obj_align(ls, LV_ALIGN_BOTTOM_LEFT, 36, -4);

      lv_obj_add_event_cb(card, [](lv_event_t* e) {
        uint8_t id = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
        g_cfg.themeId = id;
        g_cfg.save();
        ThemeEngine::set(id);
        applyThemeAndRefresh();
      }, LV_EVENT_CLICKED, (void*)(uintptr_t)i);
    }

  } else if (s_settingsTab == SettingsTab::APP_CONFIG) {
    lv_obj_t* h = lv_label_create(pane);
    lv_label_set_text(h, "AJUSTES POR APP");
    lv_obj_set_style_text_font(h, &font_doto_28, 0);
    lv_obj_set_style_text_color(h, C(th.text), 0);

    // YouTube Music Companion URL
    lv_obj_t* l1 = lv_label_create(pane);
    lv_label_set_text(l1, "YOUTUBE MUSIC // SERVIDOR COMPANION URL");
    lv_obj_set_style_text_font(l1, &font_sm_12, 0);
    lv_obj_set_style_text_color(l1, C(th.muted), 0);

    lv_obj_t* taYtm = lv_textarea_create(pane);
    lv_obj_set_size(taYtm, 540, 40);
    lv_textarea_set_one_line(taYtm, true);
    lv_textarea_set_text(taYtm, g_cfg.ytmCompanionUrl.c_str());
    styleFlatBox(taYtm, th.surface, th.border, 2);
    lv_obj_set_style_text_color(taYtm, C(th.text), 0);
    lv_obj_set_style_text_font(taYtm, &font_sm_14, 0);
    lv_obj_add_event_cb(taYtm, [](lv_event_t* e) {
      lv_obj_t* t = (lv_obj_t*)lv_event_get_target(e);
      attachKeyboard(t, [](lv_obj_t* input) {
        if (!input) return;
        g_cfg.ytmCompanionUrl = lv_textarea_get_text(input);
        g_cfg.save();
      });
    }, LV_EVENT_FOCUSED, nullptr);

    // Browser Home URL
    lv_obj_t* l2 = lv_label_create(pane);
    lv_label_set_text(l2, "NAVEGADOR WEB // PÁGINA DE INICIO");
    lv_obj_set_style_text_font(l2, &font_sm_12, 0);
    lv_obj_set_style_text_color(l2, C(th.muted), 0);

    lv_obj_t* taWeb = lv_textarea_create(pane);
    lv_obj_set_size(taWeb, 540, 40);
    lv_textarea_set_one_line(taWeb, true);
    lv_textarea_set_text(taWeb, g_cfg.browserHomeUrl.c_str());
    styleFlatBox(taWeb, th.surface, th.border, 2);
    lv_obj_set_style_text_color(taWeb, C(th.text), 0);
    lv_obj_set_style_text_font(taWeb, &font_sm_14, 0);
    lv_obj_add_event_cb(taWeb, [](lv_event_t* e) {
      lv_obj_t* t = (lv_obj_t*)lv_event_get_target(e);
      attachKeyboard(t, [](lv_obj_t* input) {
        if (!input) return;
        g_cfg.browserHomeUrl = lv_textarea_get_text(input);
        g_cfg.save();
      });
    }, LV_EVENT_FOCUSED, nullptr);

    // Clock 24h & Timezone row
    lv_obj_t* rowCfg = lv_obj_create(pane);
    lv_obj_set_size(rowCfg, 540, 48);
    styleFlatBox(rowCfg, th.surface, th.border, 2);
    lv_obj_set_style_pad_hor(rowCfg, 12, 0);
    lv_obj_remove_flag(rowCfg, LV_OBJ_FLAG_SCROLLABLE);

    char tzBuf[48];
    snprintf(tzBuf, sizeof(tzBuf), "RELOJ NTP  ·  UTC %+d", (int)g_cfg.tzOffsetHours);
    lv_obj_t* lb = lv_label_create(rowCfg);
    lv_label_set_text(lb, tzBuf);
    lv_obj_set_style_text_font(lb, &font_sm_14, 0);
    lv_obj_set_style_text_color(lb, C(th.text), 0);
    lv_obj_align(lb, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t* tzBtn = lv_btn_create(rowCfg);
    lv_obj_set_size(tzBtn, 92, 32);
    lv_obj_align(tzBtn, LV_ALIGN_RIGHT_MID, -102, 0);
    styleFlatBox(tzBtn, th.surface2, th.border, 2);
    lv_obj_t* tzl = lv_label_create(tzBtn);
    lv_label_set_text(tzl, "UTC +1");
    lv_obj_set_style_text_font(tzl, &font_sm_12, 0);
    lv_obj_set_style_text_color(tzl, C(th.text), 0);
    lv_obj_center(tzl);
    lv_obj_add_event_cb(tzBtn, [](lv_event_t*) {
      g_cfg.tzOffsetHours = (g_cfg.tzOffsetHours >= 12) ? -12 : (g_cfg.tzOffsetHours + 1);
      g_cfg.save();
      NetServices::syncNtpTime();
      navigateTo(Page::SETTINGS, SettingsTab::APP_CONFIG);
    }, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* h24Btn = lv_btn_create(rowCfg);
    lv_obj_set_size(h24Btn, 92, 32);
    lv_obj_align(h24Btn, LV_ALIGN_RIGHT_MID, 0, 0);
    styleFlatBox(h24Btn, th.accent, th.accent, 2);
    lv_obj_t* hl = lv_label_create(h24Btn);
    lv_label_set_text(hl, g_cfg.format24h ? "24 HORAS" : "12 HORAS");
    lv_obj_set_style_text_font(hl, &font_sm_12, 0);
    lv_obj_set_style_text_color(hl, C(0xFFFFFF), 0);
    lv_obj_center(hl);
    lv_obj_add_event_cb(h24Btn, [](lv_event_t*) {
      g_cfg.format24h = !g_cfg.format24h;
      g_cfg.save();
      navigateTo(Page::SETTINGS, SettingsTab::APP_CONFIG);
    }, LV_EVENT_CLICKED, nullptr);

    // Birthday Configurator Row
    lv_obj_t* rowBday = lv_obj_create(pane);
    lv_obj_set_size(rowBday, 540, 48);
    styleFlatBox(rowBday, th.surface, th.border, 2);
    lv_obj_set_style_pad_hor(rowBday, 12, 0);
    lv_obj_remove_flag(rowBday, LV_OBJ_FLAG_SCROLLABLE);

    char bdayBuf[48];
    if (g_cfg.bdayMonth == 0 || g_cfg.bdayDay == 0) snprintf(bdayBuf, sizeof(bdayBuf), "CUMPLEAÑOS: DESACTIVADO");
    else snprintf(bdayBuf, sizeof(bdayBuf), "CUMPLEAÑOS: %02d / %02d", g_cfg.bdayDay, g_cfg.bdayMonth);
    lv_obj_t* lbd = lv_label_create(rowBday);
    lv_label_set_text(lbd, bdayBuf);
    lv_obj_set_style_text_font(lbd, &font_sm_14, 0);
    lv_obj_set_style_text_color(lbd, C(th.text), 0);
    lv_obj_align(lbd, LV_ALIGN_LEFT_MID, 0, 0);

    auto makeSmallBtn = [&](int rightOff, int w, const char* txt, bool acc, lv_event_cb_t cb) {
      lv_obj_t* b = lv_btn_create(rowBday);
      lv_obj_set_size(b, w, 32);
      lv_obj_align(b, LV_ALIGN_RIGHT_MID, rightOff, 0);
      styleFlatBox(b, acc ? th.accent : th.surface2, acc ? th.accent : th.border, 2);
      lv_obj_t* l = lv_label_create(b);
      lv_label_set_text(l, txt);
      lv_obj_set_style_text_font(l, &font_sm_12, 0);
      lv_obj_set_style_text_color(l, C(acc ? 0xFFFFFF : th.text), 0);
      lv_obj_center(l);
      lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
    };

    makeSmallBtn(-156, 70, "DÍA +", false, [](lv_event_t*) {
      if (g_cfg.bdayMonth == 0) g_cfg.bdayMonth = 1;
      g_cfg.bdayDay = (g_cfg.bdayDay >= 31) ? 1 : (g_cfg.bdayDay + 1);
      g_cfg.save();
      navigateTo(Page::SETTINGS, SettingsTab::APP_CONFIG);
    });
    makeSmallBtn(-78, 70, "MES +", false, [](lv_event_t*) {
      if (g_cfg.bdayDay == 0) g_cfg.bdayDay = 1;
      g_cfg.bdayMonth = (g_cfg.bdayMonth >= 12) ? 1 : (g_cfg.bdayMonth + 1);
      g_cfg.save();
      navigateTo(Page::SETTINGS, SettingsTab::APP_CONFIG);
    });
    makeSmallBtn(0, 70, "OFF", true, [](lv_event_t*) {
      g_cfg.bdayDay = 0; g_cfg.bdayMonth = 0;
      g_cfg.save();
      navigateTo(Page::SETTINGS, SettingsTab::APP_CONFIG);
    });

  } else {
    // SYSTEM & MICROSD
    lv_obj_t* h = lv_label_create(pane);
    lv_label_set_text(h, "SISTEMA Y MICROSD");
    lv_obj_set_style_text_font(h, &font_doto_28, 0);
    lv_obj_set_style_text_color(h, C(th.text), 0);

    const esp_partition_t* running = esp_ota_get_running_partition();
    char info[460];
    snprintf(info, sizeof(info),
      "OS       : NOTHING // METRO OS v1.5 (LVGL 9.2 · %lu FPS)\n"
      "HARDWARE : WAVESHARE ESP32-S3-TOUCH-LCD-7 (800x480 @ 18MHz)\n"
      "CPU      : XTENSA LX7 DUAL-CORE @ %lu MHZ (SRAM RENDER)\n"
      "MEMORIA  : PSRAM %u / %u KB  ·  HEAP %u KB\n"
      "FLASH    : %u MB (PARTICIÓN: %s · DUAL OTA A/B LISTO)\n"
      "MICROSD  : %s (%llu MB TOTALES)\n"
      "RED      : IP %s  ·  MAC %s",
      (unsigned long)g_osCurrentFps,
      (unsigned long)ESP.getCpuFreqMHz(),
      (unsigned)(ESP.getFreePsram() / 1024),
      (unsigned)(ESP.getPsramSize() / 1024),
      (unsigned)(ESP.getFreeHeap() / 1024),
      (unsigned)(ESP.getFlashChipSize() / (1024 * 1024)),
      running ? running->label : "ota_0",
      BoardHAL::g_state.sd_ok ? "MONTADA OK" : "SIN TARJETA",
      (unsigned long long)BoardHAL::g_state.sd_total_mb,
      WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "0.0.0.0",
      WiFi.macAddress().c_str());

    lv_obj_t* box = lv_obj_create(pane);
    lv_obj_set_size(box, 544, 210);
    styleFlatBox(box, th.surface, th.border, 2);
    lv_obj_set_style_pad_all(box, 14, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* li = lv_label_create(box);
    lv_label_set_text(li, info);
    lv_obj_set_style_text_font(li, &font_sm_14, 0);
    lv_obj_set_style_text_color(li, C(th.text), 0);

    lv_obj_t* sdBtn = lv_btn_create(pane);
    lv_obj_set_size(sdBtn, 320, 48);
    styleFlatBox(sdBtn, th.accent, th.accent, 2);
    lv_obj_t* sbl = lv_label_create(sdBtn);
    lv_label_set_text(sbl, "REINICIAR A SD BOOTLOADER");
    lv_obj_set_style_text_font(sbl, &font_sm_14, 0);
    lv_obj_set_style_text_color(sbl, C(0xFFFFFF), 0);
    lv_obj_center(sbl);
    lv_obj_add_event_cb(sdBtn, [](lv_event_t*) { rebootToSDBootloader(); }, LV_EVENT_CLICKED, nullptr);
  }
}

static void buildSettings() {
  const auto& th = ThemeEngine::current();

  // Left Metro Sidebar (216px)
  lv_obj_t* rail = lv_obj_create(s_content);
  lv_obj_set_size(rail, 216, 444);
  lv_obj_align(rail, LV_ALIGN_LEFT_MID, 0, 0);
  styleFlatBox(rail, th.surface, th.border, 0);
  lv_obj_set_style_border_side(rail, LV_BORDER_SIDE_RIGHT, 0);
  lv_obj_set_style_pad_all(rail, 12, 0);
  lv_obj_set_flex_flow(rail, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(rail, 8, 0);
  lv_obj_remove_flag(rail, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* back = lv_btn_create(rail);
  lv_obj_set_size(back, 190, 36);
  styleFlatBox(back, th.surface2, th.border, 2);
  lv_obj_t* bl = lv_label_create(back);
  lv_label_set_text(bl, "<- INICIO");
  lv_obj_set_style_text_font(bl, &font_sm_12, 0);
  lv_obj_set_style_text_color(bl, C(th.text), 0);
  lv_obj_center(bl);
  lv_obj_add_event_cb(back, [](lv_event_t*) { navigateTo(Page::START_TILES); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* ttl = lv_label_create(rail);
  lv_label_set_text(ttl, "AJUSTES");
  lv_obj_set_style_text_font(ttl, &font_doto_28, 0);
  lv_obj_set_style_text_color(ttl, C(th.text), 0);

  struct TabItem { SettingsTab tab; const char* name; const char* sub; };
  static const TabItem TABS[] = {
    {SettingsTab::WIFI,       "Wi-Fi",       "Redes e Internet"},
    {SettingsTab::BLUETOOTH,  "Bluetooth",   "BLE 5.0 Escáner"},
    {SettingsTab::THEMES,     "Temas",       "Estaciones y color"},
    {SettingsTab::APP_CONFIG, "Apps y Uso",  "URLs y reloj"},
    {SettingsTab::SYSTEM_SD,  "Sistema",     "Hardware y SD Boot"}
  };

  for (const auto& item : TABS) {
    bool active = (item.tab == s_settingsTab);
    lv_obj_t* btn = lv_btn_create(rail);
    lv_obj_set_size(btn, 190, 56);
    styleFlatBox(btn, active ? th.surface2 : th.bg, active ? th.accent : th.border, 2);
    lv_obj_set_style_pad_hor(btn, 12, 0);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);

    if (active) {
      lv_obj_t* ind = lv_obj_create(btn);
      lv_obj_set_size(ind, 4, 38);
      lv_obj_align(ind, LV_ALIGN_LEFT_MID, -8, 0);
      styleFlatBox(ind, th.accent, th.accent, 0);
    }

    lv_obj_t* ln = lv_label_create(btn);
    lv_label_set_text(ln, item.name);
    lv_obj_set_style_text_font(ln, &font_sg_16, 0);
    lv_obj_set_style_text_color(ln, C(th.text), 0);
    lv_obj_align(ln, LV_ALIGN_LEFT_MID, active ? 6 : 0, -9);

    lv_obj_t* ls = lv_label_create(btn);
    lv_label_set_text(ls, item.sub);
    lv_obj_set_style_text_font(ls, &font_sm_12, 0);
    lv_obj_set_style_text_color(ls, C(active ? th.accent : th.muted), 0);
    lv_obj_align(ls, LV_ALIGN_LEFT_MID, active ? 6 : 0, 11);

    lv_obj_add_event_cb(btn, [](lv_event_t* e) {
      SettingsTab t = (SettingsTab)(uintptr_t)lv_event_get_user_data(e);
      navigateTo(Page::SETTINGS, t);
    }, LV_EVENT_CLICKED, (void*)(uintptr_t)item.tab);
  }

  // Right Content Pane (584px)
  lv_obj_t* pane = lv_obj_create(s_content);
  lv_obj_set_size(pane, 584, 444);
  lv_obj_align(pane, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_obj_set_style_bg_opa(pane, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(pane, 0, 0);
  lv_obj_set_style_pad_all(pane, 18, 0);
  lv_obj_set_flex_flow(pane, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(pane, 10, 0);
  buildSettingsPane(pane);
}

// ============================================================================
// PAGE 4: YOUTUBE MUSIC HUB
// ============================================================================
static void updateYtmWidgets() {
  if (s_currentPage != Page::YOUTUBE_MUSIC) return;
  if (s_ytmTitleLbl) lv_label_set_text(s_ytmTitleLbl, NetServices::g_ytm.title.c_str());
  if (s_ytmArtistLbl) {
    String sub = NetServices::g_ytm.artist + " · " + NetServices::g_ytm.album;
    lv_label_set_text(s_ytmArtistLbl, sub.c_str());
  }
  if (s_ytmPlayBtnLbl) lv_label_set_text(s_ytmPlayBtnLbl, NetServices::g_ytm.playing ? "PAUSA" : "PLAY");
  if (s_ytmBar) lv_bar_set_value(s_ytmBar, NetServices::g_ytm.progressPct, LV_ANIM_ON);
}

static void buildYouTubeMusic() {
  const auto& th = ThemeEngine::current();
  s_ytmTitleLbl = s_ytmArtistLbl = s_ytmPlayBtnLbl = s_ytmBar = nullptr;

  lv_obj_t* top = lv_obj_create(s_content);
  lv_obj_set_size(top, 800, 56);
  lv_obj_align(top, LV_ALIGN_TOP_MID, 0, 0);
  styleFlatBox(top, th.bg, th.border, 0);
  lv_obj_set_style_border_side(top, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_pad_hor(top, 18, 0);
  lv_obj_remove_flag(top, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* back = lv_btn_create(top);
  lv_obj_set_size(back, 118, 34);
  lv_obj_align(back, LV_ALIGN_LEFT_MID, 0, 0);
  styleFlatBox(back, th.surface2, th.border, 2);
  lv_obj_t* bl = lv_label_create(back);
  lv_label_set_text(bl, "<- INICIO");
  lv_obj_set_style_text_font(bl, &font_sm_12, 0);
  lv_obj_set_style_text_color(bl, C(th.text), 0);
  lv_obj_center(bl);
  lv_obj_add_event_cb(back, [](lv_event_t*) { navigateTo(Page::START_TILES); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* ttl = lv_label_create(top);
  lv_label_set_text(ttl, "YOUTUBE MUSIC");
  lv_obj_set_style_text_font(ttl, &font_doto_28, 0);
  lv_obj_set_style_text_color(ttl, C(th.text), 0);
  lv_obj_align(ttl, LV_ALIGN_LEFT_MID, 138, 0);

  lv_obj_t* syncBtn = lv_btn_create(top);
  lv_obj_set_size(syncBtn, 160, 34);
  lv_obj_align(syncBtn, LV_ALIGN_RIGHT_MID, 0, 0);
  styleFlatBox(syncBtn, th.accent, th.accent, 2);
  lv_obj_t* sl = lv_label_create(syncBtn);
  lv_label_set_text(sl, "SYNC COMPANION");
  lv_obj_set_style_text_font(sl, &font_sm_12, 0);
  lv_obj_set_style_text_color(sl, C(0xFFFFFF), 0);
  lv_obj_center(sl);
  lv_obj_add_event_cb(syncBtn, [](lv_event_t*) { NetServices::sendYtmCommand("/status"); }, LV_EVENT_CLICKED, nullptr);

  // Left: Industrial NothingOS Album Disc Card
  lv_obj_t* art = lv_obj_create(s_content);
  lv_obj_set_pos(art, 24, 78);
  lv_obj_set_size(art, 230, 230);
  styleFlatBox(art, th.surface, th.border, 2);
  lv_obj_remove_flag(art, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* ring = lv_obj_create(art);
  lv_obj_set_size(ring, 168, 168);
  lv_obj_center(ring);
  styleFlatBox(ring, th.bg, th.accent, LV_RADIUS_CIRCLE);
  lv_obj_set_style_border_width(ring, 3, 0);

  lv_obj_t* core = lv_obj_create(ring);
  lv_obj_set_size(core, 48, 48);
  lv_obj_center(core);
  styleFlatBox(core, th.accent, th.accent, LV_RADIUS_CIRCLE);

  lv_obj_t* ytLbl = lv_label_create(art);
  lv_label_set_text(ytLbl, "YTM // HUB");
  lv_obj_set_style_text_font(ytLbl, &font_sm_12, 0);
  lv_obj_set_style_text_color(ytLbl, C(th.muted), 0);
  lv_obj_align(ytLbl, LV_ALIGN_BOTTOM_MID, 0, -4);

  // Right: Track info + transport controls
  lv_obj_t* infoBox = lv_obj_create(s_content);
  lv_obj_set_pos(infoBox, 274, 78);
  lv_obj_set_size(infoBox, 502, 230);
  styleFlatBox(infoBox, th.surface, th.border, 2);
  lv_obj_set_style_pad_all(infoBox, 18, 0);
  lv_obj_remove_flag(infoBox, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* accLbl = lv_label_create(infoBox);
  String acc = "CUENTA: " + g_cfg.ytmAccountEmail + "  ·  " + g_cfg.ytmCompanionUrl;
  lv_label_set_text(accLbl, acc.c_str());
  lv_obj_set_width(accLbl, 464);
  lv_label_set_long_mode(accLbl, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_font(accLbl, &font_sm_12, 0);
  lv_obj_set_style_text_color(accLbl, C(th.accent), 0);

  s_ytmTitleLbl = lv_label_create(infoBox);
  lv_obj_set_style_text_font(s_ytmTitleLbl, &font_sg_20, 0);
  lv_obj_set_style_text_color(s_ytmTitleLbl, C(th.text), 0);
  lv_obj_align(s_ytmTitleLbl, LV_ALIGN_TOP_LEFT, 0, 28);

  s_ytmArtistLbl = lv_label_create(infoBox);
  lv_obj_set_style_text_font(s_ytmArtistLbl, &font_sm_14, 0);
  lv_obj_set_style_text_color(s_ytmArtistLbl, C(th.muted), 0);
  lv_obj_align(s_ytmArtistLbl, LV_ALIGN_TOP_LEFT, 0, 58);

  s_ytmBar = lv_bar_create(infoBox);
  lv_obj_set_size(s_ytmBar, 464, 10);
  lv_obj_align(s_ytmBar, LV_ALIGN_TOP_LEFT, 0, 96);
  lv_obj_set_style_bg_color(s_ytmBar, C(th.bg), LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_ytmBar, C(th.accent), LV_PART_INDICATOR);
  lv_obj_set_style_radius(s_ytmBar, 0, LV_PART_MAIN);
  lv_obj_set_style_radius(s_ytmBar, 0, LV_PART_INDICATOR);

  auto makeCtrlBtn = [&](int x, int w, const char* txt, bool primary, lv_obj_t** outLbl, lv_event_cb_t cb) {
    lv_obj_t* b = lv_btn_create(infoBox);
    lv_obj_set_pos(b, x, 132);
    lv_obj_set_size(b, w, 54);
    styleFlatBox(b, primary ? th.accent : th.surface2, primary ? th.accent : th.border, 2);
    lv_obj_t* l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, &font_sm_14, 0);
    lv_obj_set_style_text_color(l, C(primary ? 0xFFFFFF : th.text), 0);
    lv_obj_center(l);
    if (outLbl) *outLbl = l;
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
  };

  makeCtrlBtn(0, 120, "|< ANT", false, nullptr, [](lv_event_t*) {
    s_ytmTrackIdx = (s_ytmTrackIdx + DEMO_TRACK_COUNT - 1) % DEMO_TRACK_COUNT;
    NetServices::g_ytm.title  = DEMO_TRACKS[s_ytmTrackIdx].title;
    NetServices::g_ytm.artist = DEMO_TRACKS[s_ytmTrackIdx].artist;
    NetServices::g_ytm.album  = DEMO_TRACKS[s_ytmTrackIdx].album;
    NetServices::g_ytm.progressPct = 5;
    NetServices::sendYtmCommand("/prev");
    updateYtmWidgets();
  });

  makeCtrlBtn(134, 196, "PLAY", true, &s_ytmPlayBtnLbl, [](lv_event_t*) {
    NetServices::g_ytm.playing = !NetServices::g_ytm.playing;
    NetServices::sendYtmCommand(NetServices::g_ytm.playing ? "/play" : "/pause");
    updateYtmWidgets();
  });

  makeCtrlBtn(344, 120, "SIG >|", false, nullptr, [](lv_event_t*) {
    s_ytmTrackIdx = (s_ytmTrackIdx + 1) % DEMO_TRACK_COUNT;
    NetServices::g_ytm.title  = DEMO_TRACKS[s_ytmTrackIdx].title;
    NetServices::g_ytm.artist = DEMO_TRACKS[s_ytmTrackIdx].artist;
    NetServices::g_ytm.album  = DEMO_TRACKS[s_ytmTrackIdx].album;
    NetServices::g_ytm.progressPct = 5;
    NetServices::sendYtmCommand("/next");
    updateYtmWidgets();
  });

  // Bottom quick playlist strip
  lv_obj_t* plBar = lv_obj_create(s_content);
  lv_obj_set_pos(plBar, 24, 326);
  lv_obj_set_size(plBar, 752, 98);
  styleFlatBox(plBar, th.surface, th.border, 2);
  lv_obj_set_style_pad_all(plBar, 12, 0);
  lv_obj_set_flex_flow(plBar, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(plBar, 10, 0);
  lv_obj_remove_flag(plBar, LV_OBJ_FLAG_SCROLLABLE);

  for (int i = 0; i < DEMO_TRACK_COUNT; i++) {
    lv_obj_t* card = lv_btn_create(plBar);
    lv_obj_set_size(card, 174, 72);
    styleFlatBox(card, th.surface2, th.border, 2);
    lv_obj_set_style_pad_all(card, 8, 0);
    lv_obj_t* lt = lv_label_create(card);
    lv_label_set_text(lt, DEMO_TRACKS[i].title);
    lv_obj_set_width(lt, 156);
    lv_label_set_long_mode(lt, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(lt, &font_sm_14, 0);
    lv_obj_set_style_text_color(lt, C(th.text), 0);
    lv_obj_align(lt, LV_ALIGN_TOP_LEFT, 0, 2);

    lv_obj_t* la = lv_label_create(card);
    lv_label_set_text(la, DEMO_TRACKS[i].artist);
    lv_obj_set_width(la, 156);
    lv_label_set_long_mode(la, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(la, &font_sm_12, 0);
    lv_obj_set_style_text_color(la, C(th.muted), 0);
    lv_obj_align(la, LV_ALIGN_BOTTOM_LEFT, 0, -2);

    lv_obj_add_event_cb(card, [](lv_event_t* e) {
      int idx = (int)(uintptr_t)lv_event_get_user_data(e);
      s_ytmTrackIdx = idx;
      NetServices::g_ytm.title  = DEMO_TRACKS[idx].title;
      NetServices::g_ytm.artist = DEMO_TRACKS[idx].artist;
      NetServices::g_ytm.album  = DEMO_TRACKS[idx].album;
      NetServices::g_ytm.playing = true;
      NetServices::g_ytm.progressPct = 10;
      updateYtmWidgets();
    }, LV_EVENT_CLICKED, (void*)(uintptr_t)i);
  }

  updateYtmWidgets();
}

// ============================================================================
// PAGE 5: METRONET ENGINE v1.5 (STREAMING HTML / XML / RSS + LINKS + MICROSD)
// ============================================================================
static void updateWebUI() {
  if (s_currentPage != Page::WEB_BROWSER || !s_webViewBox) return;
  const auto& th = ThemeEngine::current();
  lv_obj_clean(s_webViewBox);

  String url, title, stats;
  std::vector<WebBlock> blocks;
  WebEngine::ensureMutex();
  if (xSemaphoreTake(WebEngine::g_mutex, pdMS_TO_TICKS(80)) == pdTRUE) {
    url    = WebEngine::g_currentUrl;
    title  = WebEngine::g_pageTitle;
    stats  = WebEngine::g_pageStats;
    blocks = WebEngine::g_blocks;
    xSemaphoreGive(WebEngine::g_mutex);
  }

  if (s_webUrlTa && url.length() > 0) lv_textarea_set_text(s_webUrlTa, url.c_str());
  if (s_webStatsLbl) lv_label_set_text(s_webStatsLbl, stats.c_str());

  lv_obj_t* h = lv_label_create(s_webViewBox);
  lv_label_set_text(h, title.c_str());
  lv_obj_set_width(h, 730);
  lv_obj_set_style_text_font(h, &font_sg_20, 0);
  lv_obj_set_style_text_color(h, C(th.accent), 0);

  if (blocks.empty()) {
    lv_obj_t* hint = lv_label_create(s_webViewBox);
    lv_label_set_text(hint, "Escribe una URL o cualquier búsqueda arriba (ej. 'ESP32') para buscar en DuckDuckGo Lite, o toca un marcador RSS/Wikipedia/MicroSD.");
    lv_obj_set_width(hint, 730);
    lv_obj_set_style_text_font(hint, &font_sg_16, 0);
    lv_obj_set_style_text_color(hint, C(th.muted), 0);
    return;
  }

  for (const auto& blk : blocks) {
    if (blk.type == WebBlockType::LINK && blk.href.length() > 0) {
      lv_obj_t* btn = lv_btn_create(s_webViewBox);
      lv_obj_set_width(btn, 730);
      lv_obj_set_height(btn, LV_SIZE_CONTENT);
      styleFlatBox(btn, th.surface2, th.accent, 2);
      lv_obj_set_style_pad_hor(btn, 12, 0);
      lv_obj_set_style_pad_ver(btn, 8, 0);

      String lbl = "> " + blk.text;
      lv_obj_t* l = lv_label_create(btn);
      lv_label_set_text(l, lbl.c_str());
      lv_obj_set_width(l, 700);
      lv_obj_set_style_text_font(l, &font_sg_16, 0);
      lv_obj_set_style_text_color(l, C(th.text), 0);

      char* hrefDup = strdup(blk.href.c_str());
      lv_obj_add_event_cb(btn, [](lv_event_t* e) {
        const char* u = (const char*)lv_event_get_user_data(e);
        if (u && s_webStatsLbl) lv_label_set_text(s_webStatsLbl, "STREAMING DESDE RED / SD...");
        if (u) WebEngine::openUrl(String(u));
      }, LV_EVENT_CLICKED, hrefDup);
      lv_obj_add_event_cb(btn, [](lv_event_t* e) {
        free(lv_event_get_user_data(e));
      }, LV_EVENT_DELETE, hrefDup);
    } else if (blk.type == WebBlockType::HEADING) {
      lv_obj_t* l = lv_label_create(s_webViewBox);
      lv_label_set_text(l, blk.text.c_str());
      lv_obj_set_width(l, 730);
      lv_obj_set_style_text_font(l, &font_sg_20, 0);
      lv_obj_set_style_text_color(l, C(th.accent2), 0);
    } else {
      lv_obj_t* l = lv_label_create(s_webViewBox);
      String txt = (blk.type == WebBlockType::LIST_ITEM) ? ("- " + blk.text) : blk.text;
      lv_label_set_text(l, txt.c_str());
      lv_obj_set_width(l, 730);
      lv_obj_set_style_text_font(l, &font_sg_16, 0);
      lv_obj_set_style_text_color(l, C(th.text), 0);
    }
  }
}

static void openSDFilesBrowserModal() {
  closeModalAndKeyboard();
  const auto& th = ThemeEngine::current();
  WebEngine::refreshSDFileList();

  s_modalOverlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_modalOverlay, 800, 480);
  styleFlatBox(s_modalOverlay, th.bg, th.border, 0);
  lv_obj_set_style_pad_all(s_modalOverlay, 18, 0);
  lv_obj_remove_flag(s_modalOverlay, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* h = lv_label_create(s_modalOverlay);
  lv_label_set_text(h, "ARCHIVOS LOCALES MICROSD (/web/saved)");
  lv_obj_set_style_text_font(h, &font_doto_28, 0);
  lv_obj_set_style_text_color(h, C(th.text), 0);

  lv_obj_t* closeBtn = lv_btn_create(s_modalOverlay);
  lv_obj_set_size(closeBtn, 110, 36);
  lv_obj_align(closeBtn, LV_ALIGN_TOP_RIGHT, 0, 0);
  styleFlatBox(closeBtn, th.surface2, th.border, 2);
  lv_obj_t* cl = lv_label_create(closeBtn);
  lv_label_set_text(cl, "CERRAR X");
  lv_obj_set_style_text_font(cl, &font_sm_12, 0);
  lv_obj_set_style_text_color(cl, C(th.text), 0);
  lv_obj_center(cl);
  lv_obj_add_event_cb(closeBtn, [](lv_event_t*) { closeModalAndKeyboard(); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* list = lv_obj_create(s_modalOverlay);
  lv_obj_set_pos(list, 0, 52);
  lv_obj_set_size(list, 764, 386);
  lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(list, 0, 0);
  lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(list, 8, 0);

  if (WebEngine::g_sdFiles.empty()) {
    lv_obj_t* emp = lv_label_create(list);
    lv_label_set_text(emp, BoardHAL::g_state.sd_ok
      ? "No hay archivos en /web/saved/. Pulsa 'GUARDAR' en cualquier página o copia archivos .html/.xml/.json ahí."
      : "No se detectó tarjeta MicroSD en FAT32.");
    lv_obj_set_width(emp, 720);
    lv_obj_set_style_text_font(emp, &font_sg_16, 0);
    lv_obj_set_style_text_color(emp, C(th.muted), 0);
    return;
  }

  for (const auto& fpath : WebEngine::g_sdFiles) {
    lv_obj_t* row = lv_btn_create(list);
    lv_obj_set_size(row, 740, 48);
    styleFlatBox(row, th.surface, th.border, 2);
    lv_obj_set_style_pad_hor(row, 14, 0);
    lv_obj_t* fl = lv_label_create(row);
    lv_label_set_text(fl, fpath.c_str());
    lv_obj_set_style_text_font(fl, &font_sg_16, 0);
    lv_obj_set_style_text_color(fl, C(th.text), 0);
    lv_obj_align(fl, LV_ALIGN_LEFT_MID, 0, 0);

    String sdUrl = "sd://" + fpath;
    char* uDup = strdup(sdUrl.c_str());
    lv_obj_add_event_cb(row, [](lv_event_t* e) {
      const char* u = (const char*)lv_event_get_user_data(e);
      if (u) WebEngine::openUrl(String(u));
      closeModalAndKeyboard();
    }, LV_EVENT_CLICKED, uDup);
    lv_obj_add_event_cb(row, [](lv_event_t* e) { free(lv_event_get_user_data(e)); }, LV_EVENT_DELETE, uDup);
  }
}

static void buildWebBrowser() {
  const auto& th = ThemeEngine::current();
  s_webUrlTa = s_webStatsLbl = s_webViewBox = nullptr;

  lv_obj_t* bar = lv_obj_create(s_content);
  lv_obj_set_size(bar, 800, 54);
  lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 0);
  styleFlatBox(bar, th.surface, th.border, 0);
  lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_pad_hor(bar, 10, 0);
  lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* homeBtn = lv_btn_create(bar);
  lv_obj_set_size(homeBtn, 68, 36);
  lv_obj_align(homeBtn, LV_ALIGN_LEFT_MID, 0, 0);
  styleFlatBox(homeBtn, th.surface2, th.border, 2);
  lv_obj_t* hl = lv_label_create(homeBtn);
  lv_label_set_text(hl, "HOME");
  lv_obj_set_style_text_font(hl, &font_sm_12, 0);
  lv_obj_set_style_text_color(hl, C(th.text), 0);
  lv_obj_center(hl);
  lv_obj_add_event_cb(homeBtn, [](lv_event_t*) { closeModalAndKeyboard(); navigateTo(Page::START_TILES); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* backBtn = lv_btn_create(bar);
  lv_obj_set_size(backBtn, 46, 36);
  lv_obj_align(backBtn, LV_ALIGN_LEFT_MID, 74, 0);
  styleFlatBox(backBtn, th.surface2, th.border, 2);
  lv_obj_t* bl = lv_label_create(backBtn);
  lv_label_set_text(bl, "<");
  lv_obj_set_style_text_font(bl, &font_sm_14, 0);
  lv_obj_set_style_text_color(bl, C(th.text), 0);
  lv_obj_center(bl);
  lv_obj_add_event_cb(backBtn, [](lv_event_t*) {
    if (WebEngine::canGoBack()) {
      if (s_webStatsLbl) lv_label_set_text(s_webStatsLbl, "VOLVIENDO...");
      WebEngine::goBack();
    }
  }, LV_EVENT_CLICKED, nullptr);

  s_webUrlTa = lv_textarea_create(bar);
  lv_obj_set_size(s_webUrlTa, 434, 36);
  lv_obj_align(s_webUrlTa, LV_ALIGN_LEFT_MID, 126, 0);
  lv_textarea_set_one_line(s_webUrlTa, true);
  lv_textarea_set_placeholder_text(s_webUrlTa, "URL o búsqueda (DuckDuckGo)...");
  lv_textarea_set_text(s_webUrlTa, WebEngine::g_currentUrl.length() ? WebEngine::g_currentUrl.c_str() : g_cfg.browserHomeUrl.c_str());
  styleFlatBox(s_webUrlTa, th.bg, th.border, 2);
  lv_obj_set_style_text_color(s_webUrlTa, C(th.text), 0);
  lv_obj_set_style_text_font(s_webUrlTa, &font_sm_14, 0);

  lv_obj_add_event_cb(s_webUrlTa, [](lv_event_t* e) {
    lv_obj_t* t = (lv_obj_t*)lv_event_get_target(e);
    attachKeyboard(t, [](lv_obj_t* input) {
      if (input) {
        if (s_webStatsLbl) lv_label_set_text(s_webStatsLbl, "CONECTANDO Y PARSEANDO...");
        WebEngine::openUrl(String(lv_textarea_get_text(input)));
      }
    });
  }, LV_EVENT_FOCUSED, nullptr);

  lv_obj_t* goBtn = lv_btn_create(bar);
  lv_obj_set_size(goBtn, 62, 36);
  lv_obj_align(goBtn, LV_ALIGN_RIGHT_MID, -148, 0);
  styleFlatBox(goBtn, th.accent, th.accent, 2);
  lv_obj_t* gl = lv_label_create(goBtn);
  lv_label_set_text(gl, "IR");
  lv_obj_set_style_text_font(gl, &font_sm_14, 0);
  lv_obj_set_style_text_color(gl, C(0xFFFFFF), 0);
  lv_obj_center(gl);
  lv_obj_add_event_cb(goBtn, [](lv_event_t*) {
    if (!s_webUrlTa) return;
    if (s_webStatsLbl) lv_label_set_text(s_webStatsLbl, "CONECTANDO Y PARSEANDO...");
    WebEngine::openUrl(String(lv_textarea_get_text(s_webUrlTa)));
  }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* saveBtn = lv_btn_create(bar);
  lv_obj_set_size(saveBtn, 72, 36);
  lv_obj_align(saveBtn, LV_ALIGN_RIGHT_MID, -70, 0);
  styleFlatBox(saveBtn, th.surface2, th.border, 2);
  lv_obj_t* svl = lv_label_create(saveBtn);
  lv_label_set_text(svl, "GUARDAR");
  lv_obj_set_style_text_font(svl, &font_sm_12, 0);
  lv_obj_set_style_text_color(svl, C(th.text), 0);
  lv_obj_center(svl);
  lv_obj_add_event_cb(saveBtn, [](lv_event_t*) {
    bool ok = WebEngine::saveCurrentCacheToSD();
    if (s_webStatsLbl) lv_label_set_text(s_webStatsLbl, ok ? "GUARDADO EN /web/saved/" : "SIN MICROSD O CACHÉ VACÍA");
  }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* sdBtn = lv_btn_create(bar);
  lv_obj_set_size(sdBtn, 64, 36);
  lv_obj_align(sdBtn, LV_ALIGN_RIGHT_MID, 0, 0);
  styleFlatBox(sdBtn, th.surface2, th.accent, 2);
  lv_obj_t* sdl = lv_label_create(sdBtn);
  lv_label_set_text(sdl, "SD");
  lv_obj_set_style_text_font(sdl, &font_sm_12, 0);
  lv_obj_set_style_text_color(sdl, C(th.accent), 0);
  lv_obj_center(sdl);
  lv_obj_add_event_cb(sdBtn, [](lv_event_t*) { openSDFilesBrowserModal(); }, LV_EVENT_CLICKED, nullptr);

  // Dynamic Bookmarks Strip (loaded from MicroSD /web/bookmarks.json or defaults)
  lv_obj_t* bm = lv_obj_create(s_content);
  lv_obj_set_pos(bm, 12, 60);
  lv_obj_set_size(bm, 776, 38);
  lv_obj_set_style_bg_opa(bm, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(bm, 0, 0);
  lv_obj_set_style_pad_all(bm, 0, 0);
  lv_obj_set_flex_flow(bm, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(bm, 8, 0);

  for (size_t i = 0; i < WebEngine::g_bookmarks.size(); i++) {
    lv_obj_t* b = lv_btn_create(bm);
    lv_obj_set_size(b, 148, 32);
    styleFlatBox(b, th.surface, th.border, 2);
    lv_obj_t* l = lv_label_create(b);
    lv_label_set_text(l, WebEngine::g_bookmarks[i].name.c_str());
    lv_obj_set_style_text_font(l, &font_sm_12, 0);
    lv_obj_set_style_text_color(l, C(th.text), 0);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, [](lv_event_t* e) {
      size_t idx = (size_t)(uintptr_t)lv_event_get_user_data(e);
      if (idx < WebEngine::g_bookmarks.size()) {
        if (s_webStatsLbl) lv_label_set_text(s_webStatsLbl, "CARGANDO STREAM...");
        WebEngine::openUrl(WebEngine::g_bookmarks[idx].url);
      }
    }, LV_EVENT_CLICKED, (void*)(uintptr_t)i);
  }

  // Stats Telemetry Bar
  s_webStatsLbl = lv_label_create(s_content);
  lv_obj_set_pos(s_webStatsLbl, 14, 102);
  lv_label_set_text(s_webStatsLbl, WebEngine::g_pageStats.c_str());
  lv_obj_set_style_text_font(s_webStatsLbl, &font_sm_12, 0);
  lv_obj_set_style_text_color(s_webStatsLbl, C(th.muted), 0);

  // Semantic Blocks Reader Viewport
  s_webViewBox = lv_obj_create(s_content);
  lv_obj_set_pos(s_webViewBox, 12, 120);
  lv_obj_set_size(s_webViewBox, 776, 314);
  styleFlatBox(s_webViewBox, th.surface, th.border, 2);
  lv_obj_set_style_pad_all(s_webViewBox, 14, 0);
  lv_obj_set_flex_flow(s_webViewBox, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(s_webViewBox, 8, 0);

  updateWebUI();
}

// ============================================================================
// PAGE 6: CALENDARIO MENSUAL INTERACTIVO + EVENTOS (MicroSD + NVS)
// ============================================================================
static void openAddEventModal() {
  closeModalAndKeyboard();
  const auto& th = ThemeEngine::current();

  s_modalOverlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_modalOverlay, 800, 208);
  lv_obj_align(s_modalOverlay, LV_ALIGN_TOP_MID, 0, 0);
  styleFlatBox(s_modalOverlay, th.bg, th.border, 0);
  lv_obj_set_style_pad_all(s_modalOverlay, 12, 0);
  lv_obj_remove_flag(s_modalOverlay, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* card = lv_obj_create(s_modalOverlay);
  lv_obj_set_size(card, 772, 184);
  lv_obj_center(card);
  styleFlatBox(card, th.surface, th.accent, 2);
  lv_obj_set_style_pad_all(card, 14, 0);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

  char hdr[64];
  snprintf(hdr, sizeof(hdr), "NUEVO EVENTO // %02d/%02d/%04d", s_calSelDay, s_calMonth, s_calYear);
  lv_obj_t* title = lv_label_create(card);
  lv_label_set_text(title, hdr);
  lv_obj_set_style_text_font(title, &font_sg_20, 0);
  lv_obj_set_style_text_color(title, C(th.text), 0);

  lv_obj_t* ta = lv_textarea_create(card);
  lv_obj_set_size(ta, 740, 44);
  lv_obj_align(ta, LV_ALIGN_TOP_LEFT, 0, 42);
  lv_textarea_set_one_line(ta, true);
  lv_textarea_set_placeholder_text(ta, "Escribe el recordatorio o punto importante...");
  styleFlatBox(ta, th.bg, th.accent, 2);
  lv_obj_set_style_text_color(ta, C(th.text), 0);
  lv_obj_set_style_text_font(ta, &font_sg_20, 0);

  lv_obj_t* cancelBtn = lv_btn_create(card);
  lv_obj_set_size(cancelBtn, 150, 40);
  lv_obj_align(cancelBtn, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  styleFlatBox(cancelBtn, th.surface2, th.border, 2);
  lv_obj_t* lc = lv_label_create(cancelBtn);
  lv_label_set_text(lc, "CANCELAR");
  lv_obj_set_style_text_font(lc, &font_sm_14, 0);
  lv_obj_set_style_text_color(lc, C(th.text), 0);
  lv_obj_center(lc);
  lv_obj_add_event_cb(cancelBtn, [](lv_event_t*) { closeModalAndKeyboard(); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* saveBtn = lv_btn_create(card);
  lv_obj_set_size(saveBtn, 200, 40);
  lv_obj_align(saveBtn, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
  styleFlatBox(saveBtn, th.accent, th.accent, 2);
  lv_obj_t* ls = lv_label_create(saveBtn);
  lv_label_set_text(ls, "GUARDAR EVENTO");
  lv_obj_set_style_text_font(ls, &font_sm_14, 0);
  lv_obj_set_style_text_color(ls, C(0xFFFFFF), 0);
  lv_obj_center(ls);

  auto submitEv = [](lv_obj_t* input) {
    if (!input) return;
    String txt = lv_textarea_get_text(input);
    PIMStorage::addEvent((uint16_t)s_calYear, (uint8_t)s_calMonth, (uint8_t)s_calSelDay, txt);
    closeModalAndKeyboard();
    navigateTo(Page::CALENDAR_EVENTS);
  };
  lv_obj_add_event_cb(saveBtn, [](lv_event_t* e) {
    lv_obj_t* input = (lv_obj_t*)lv_event_get_user_data(e);
    if (!input) return;
    PIMStorage::addEvent((uint16_t)s_calYear, (uint8_t)s_calMonth, (uint8_t)s_calSelDay, String(lv_textarea_get_text(input)));
    closeModalAndKeyboard();
    navigateTo(Page::CALENDAR_EVENTS);
  }, LV_EVENT_CLICKED, ta);
  attachKeyboard(ta, submitEv);
}

static void buildCalendarEvents() {
  const auto& th = ThemeEngine::current();

  // Seed calendar with current NTP date once
  time_t now = time(nullptr);
  struct tm ti;
  localtime_r(&now, &ti);
  int todayY = (ti.tm_year >= 120) ? (ti.tm_year + 1900) : 2026;
  int todayM = (ti.tm_year >= 120) ? (ti.tm_mon + 1)     : 12;
  int todayD = (ti.tm_year >= 120) ? ti.tm_mday          : 5;
  if (!s_calInitDone) {
    s_calYear = todayY; s_calMonth = todayM; s_calSelDay = todayD;
    s_calInitDone = true;
  }

  static const char* MONTH_NAMES[] = {
    "ENERO","FEBRERO","MARZO","ABRIL","MAYO","JUNIO",
    "JULIO","AGOSTO","SEPTIEMBRE","OCTUBRE","NOVIEMBRE","DICIEMBRE"
  };

  lv_obj_t* top = lv_obj_create(s_content);
  lv_obj_set_size(top, 800, 54);
  lv_obj_align(top, LV_ALIGN_TOP_MID, 0, 0);
  styleFlatBox(top, th.bg, th.border, 0);
  lv_obj_set_style_border_side(top, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_pad_hor(top, 14, 0);
  lv_obj_remove_flag(top, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* back = lv_btn_create(top);
  lv_obj_set_size(back, 102, 34);
  lv_obj_align(back, LV_ALIGN_LEFT_MID, 0, 0);
  styleFlatBox(back, th.surface2, th.border, 2);
  lv_obj_t* bl = lv_label_create(back);
  lv_label_set_text(bl, "<- INICIO");
  lv_obj_set_style_text_font(bl, &font_sm_12, 0);
  lv_obj_set_style_text_color(bl, C(th.text), 0);
  lv_obj_center(bl);
  lv_obj_add_event_cb(back, [](lv_event_t*) { navigateTo(Page::START_TILES); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* prevM = lv_btn_create(top);
  lv_obj_set_size(prevM, 40, 34);
  lv_obj_align(prevM, LV_ALIGN_LEFT_MID, 114, 0);
  styleFlatBox(prevM, th.surface2, th.border, 2);
  lv_obj_t* pml = lv_label_create(prevM);
  lv_label_set_text(pml, "<");
  lv_obj_set_style_text_font(pml, &font_sm_14, 0);
  lv_obj_set_style_text_color(pml, C(th.text), 0);
  lv_obj_center(pml);
  lv_obj_add_event_cb(prevM, [](lv_event_t*) {
    s_calMonth--; if (s_calMonth < 1) { s_calMonth = 12; s_calYear--; }
    s_calSelDay = 1;
    navigateTo(Page::CALENDAR_EVENTS);
  }, LV_EVENT_CLICKED, nullptr);

  char mTitle[32];
  snprintf(mTitle, sizeof(mTitle), "%s %d", MONTH_NAMES[(s_calMonth - 1) % 12], s_calYear);
  lv_obj_t* ttl = lv_label_create(top);
  lv_label_set_text(ttl, mTitle);
  lv_obj_set_style_text_font(ttl, &font_doto_28, 0);
  lv_obj_set_style_text_color(ttl, C(th.text), 0);
  lv_obj_align(ttl, LV_ALIGN_LEFT_MID, 166, 0);

  lv_obj_t* nextM = lv_btn_create(top);
  lv_obj_set_size(nextM, 40, 34);
  lv_obj_align(nextM, LV_ALIGN_RIGHT_MID, -252, 0);
  styleFlatBox(nextM, th.surface2, th.border, 2);
  lv_obj_t* nml = lv_label_create(nextM);
  lv_label_set_text(nml, ">");
  lv_obj_set_style_text_font(nml, &font_sm_14, 0);
  lv_obj_set_style_text_color(nml, C(th.text), 0);
  lv_obj_center(nml);
  lv_obj_add_event_cb(nextM, [](lv_event_t*) {
    s_calMonth++; if (s_calMonth > 12) { s_calMonth = 1; s_calYear++; }
    s_calSelDay = 1;
    navigateTo(Page::CALENDAR_EVENTS);
  }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* addBtn = lv_btn_create(top);
  lv_obj_set_size(addBtn, 134, 34);
  lv_obj_align(addBtn, LV_ALIGN_RIGHT_MID, -108, 0);
  styleFlatBox(addBtn, th.accent, th.accent, 2);
  lv_obj_t* adl = lv_label_create(addBtn);
  lv_label_set_text(adl, "+ EVENTO");
  lv_obj_set_style_text_font(adl, &font_sm_12, 0);
  lv_obj_set_style_text_color(adl, C(0xFFFFFF), 0);
  lv_obj_center(adl);
  lv_obj_add_event_cb(addBtn, [](lv_event_t*) { openAddEventModal(); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* thBtn = lv_btn_create(top);
  lv_obj_set_size(thBtn, 98, 34);
  lv_obj_align(thBtn, LV_ALIGN_RIGHT_MID, 0, 0);
  styleFlatBox(thBtn, th.surface2, th.accent, 2);
  lv_obj_t* thl = lv_label_create(thBtn);
  lv_label_set_text(thl, "TEMAS");
  lv_obj_set_style_text_font(thl, &font_sm_12, 0);
  lv_obj_set_style_text_color(thl, C(th.accent), 0);
  lv_obj_center(thl);
  lv_obj_add_event_cb(thBtn, [](lv_event_t*) { navigateTo(Page::SETTINGS, SettingsTab::THEMES); }, LV_EVENT_CLICKED, nullptr);

  // LEFT: 7-Column Monthly Grid (452 x 372)
  lv_obj_t* calBox = lv_obj_create(s_content);
  lv_obj_set_pos(calBox, 14, 64);
  lv_obj_set_size(calBox, 452, 368);
  styleFlatBox(calBox, th.surface, th.border, 2);
  lv_obj_set_style_pad_all(calBox, 10, 0);
  lv_obj_remove_flag(calBox, LV_OBJ_FLAG_SCROLLABLE);

  static const char* DOW[7] = {"LU","MA","MI","JU","VI","SA","DO"};
  for (int c = 0; c < 7; c++) {
    lv_obj_t* dl = lv_label_create(calBox);
    lv_label_set_text(dl, DOW[c]);
    lv_obj_set_style_text_font(dl, &font_sm_12, 0);
    lv_obj_set_style_text_color(dl, C(c >= 5 ? th.accent : th.muted), 0);
    lv_obj_set_pos(dl, 18 + c * 62, 4);
  }

  int startCol = PIMStorage::firstWeekdayMon0(s_calYear, s_calMonth);
  int numDays  = PIMStorage::daysInMonth(s_calYear, s_calMonth);
  for (int d = 1; d <= numDays; d++) {
    int slot = startCol + (d - 1);
    int col = slot % 7;
    int row = slot / 7;
    bool isToday = (s_calYear == todayY && s_calMonth == todayM && d == todayD);
    bool isSel   = (d == s_calSelDay);
    bool hasEv   = PIMStorage::dayHasEvents(s_calYear, s_calMonth, d);

    lv_obj_t* cell = lv_btn_create(calBox);
    lv_obj_set_pos(cell, 4 + col * 62, 28 + row * 52);
    lv_obj_set_size(cell, 56, 46);
    styleFlatBox(cell, isSel ? th.accent : th.bg, isToday ? th.accent2 : (isSel ? th.accent : th.border), 2);
    lv_obj_set_style_border_width(cell, isToday ? 2 : 1, 0);
    lv_obj_remove_flag(cell, LV_OBJ_FLAG_SCROLLABLE);

    char numBuf[4];
    snprintf(numBuf, sizeof(numBuf), "%d", d);
    lv_obj_t* nl = lv_label_create(cell);
    lv_label_set_text(nl, numBuf);
    lv_obj_set_style_text_font(nl, &font_sg_16, 0);
    lv_obj_set_style_text_color(nl, C(isSel ? 0xFFFFFF : th.text), 0);
    lv_obj_align(nl, LV_ALIGN_CENTER, 0, hasEv ? -4 : 0);

    if (hasEv) {
      lv_obj_t* dot = lv_obj_create(cell);
      lv_obj_set_size(dot, 6, 6);
      lv_obj_align(dot, LV_ALIGN_BOTTOM_MID, 0, -3);
      styleFlatBox(dot, isSel ? 0xFFFFFF : th.accent, isSel ? 0xFFFFFF : th.accent, LV_RADIUS_CIRCLE);
      lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);
    }

    lv_obj_add_event_cb(cell, [](lv_event_t* e) {
      s_calSelDay = (int)(uintptr_t)lv_event_get_user_data(e);
      navigateTo(Page::CALENDAR_EVENTS);
    }, LV_EVENT_CLICKED, (void*)(uintptr_t)d);
  }

  // RIGHT: Selected Day Events Panel (308 x 368)
  lv_obj_t* evBox = lv_obj_create(s_content);
  lv_obj_set_pos(evBox, 478, 64);
  lv_obj_set_size(evBox, 308, 368);
  styleFlatBox(evBox, th.surface, th.border, 2);
  lv_obj_set_style_pad_all(evBox, 14, 0);
  lv_obj_set_flex_flow(evBox, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(evBox, 8, 0);

  char dayHdr[48];
  snprintf(dayHdr, sizeof(dayHdr), "DÍA %02d / %02d / %04d", s_calSelDay, s_calMonth, s_calYear);
  lv_obj_t* dh = lv_label_create(evBox);
  lv_label_set_text(dh, dayHdr);
  lv_obj_set_style_text_font(dh, &font_sm_14, 0);
  lv_obj_set_style_text_color(dh, C(th.accent), 0);

  int shown = 0;
  for (size_t i = 0; i < PIMStorage::g_events.size(); i++) {
    const auto& ev = PIMStorage::g_events[i];
    if (ev.month == s_calMonth && ev.day == s_calSelDay && (ev.year == 0 || ev.year == s_calYear)) {
      shown++;
      lv_obj_t* item = lv_obj_create(evBox);
      lv_obj_set_size(item, 276, 52);
      styleFlatBox(item, th.surface2, th.border, 2);
      lv_obj_set_style_pad_hor(item, 10, 0);
      lv_obj_remove_flag(item, LV_OBJ_FLAG_SCROLLABLE);

      lv_obj_t* el = lv_label_create(item);
      lv_label_set_text(el, ev.title.c_str());
      lv_obj_set_width(el, 212);
      lv_label_set_long_mode(el, LV_LABEL_LONG_DOT);
      lv_obj_set_style_text_font(el, &font_sg_16, 0);
      lv_obj_set_style_text_color(el, C(th.text), 0);
      lv_obj_align(el, LV_ALIGN_LEFT_MID, 0, 0);

      lv_obj_t* del = lv_btn_create(item);
      lv_obj_set_size(del, 34, 34);
      lv_obj_align(del, LV_ALIGN_RIGHT_MID, 0, 0);
      styleFlatBox(del, th.bg, th.accent, 2);
      lv_obj_t* dl = lv_label_create(del);
      lv_label_set_text(dl, "X");
      lv_obj_set_style_text_font(dl, &font_sm_12, 0);
      lv_obj_set_style_text_color(dl, C(th.accent), 0);
      lv_obj_center(dl);
      lv_obj_add_event_cb(del, [](lv_event_t* e) {
        size_t idx = (size_t)(uintptr_t)lv_event_get_user_data(e);
        PIMStorage::deleteEventAt(idx);
        navigateTo(Page::CALENDAR_EVENTS);
      }, LV_EVENT_CLICKED, (void*)(uintptr_t)i);
    }
  }

  if (shown == 0) {
    lv_obj_t* emp = lv_label_create(evBox);
    lv_label_set_text(emp, "Sin eventos anotados este día.\nPulsa '+ EVENTO' arriba para guardar un punto importante.");
    lv_obj_set_width(emp, 274);
    lv_obj_set_style_text_font(emp, &font_sg_16, 0);
    lv_obj_set_style_text_color(emp, C(th.muted), 0);
  }
}

// ============================================================================
// PAGE 7: SISTEMA DE NOTAS (PERSISTENTE EN MICROSD + NVS)
// ============================================================================
static void buildNotesApp() {
  const auto& th = ThemeEngine::current();
  s_noteTitleTa = s_noteBodyTa = nullptr;

  if (PIMStorage::g_notes.empty()) {
    s_activeNoteId = PIMStorage::createNote("Nueva nota", "");
  }
  NoteItem* active = nullptr;
  for (auto& n : PIMStorage::g_notes) {
    if (n.id == s_activeNoteId) { active = &n; break; }
  }
  if (!active) {
    active = &PIMStorage::g_notes[0];
    s_activeNoteId = active->id;
  }

  lv_obj_t* top = lv_obj_create(s_content);
  lv_obj_set_size(top, 800, 54);
  lv_obj_align(top, LV_ALIGN_TOP_MID, 0, 0);
  styleFlatBox(top, th.bg, th.border, 0);
  lv_obj_set_style_border_side(top, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_pad_hor(top, 14, 0);
  lv_obj_remove_flag(top, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* back = lv_btn_create(top);
  lv_obj_set_size(back, 102, 34);
  lv_obj_align(back, LV_ALIGN_LEFT_MID, 0, 0);
  styleFlatBox(back, th.surface2, th.border, 2);
  lv_obj_t* bl = lv_label_create(back);
  lv_label_set_text(bl, "<- INICIO");
  lv_obj_set_style_text_font(bl, &font_sm_12, 0);
  lv_obj_set_style_text_color(bl, C(th.text), 0);
  lv_obj_center(bl);
  lv_obj_add_event_cb(back, [](lv_event_t*) { closeModalAndKeyboard(); navigateTo(Page::START_TILES); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* ttl = lv_label_create(top);
  lv_label_set_text(ttl, "NOTAS");
  lv_obj_set_style_text_font(ttl, &font_doto_28, 0);
  lv_obj_set_style_text_color(ttl, C(th.text), 0);
  lv_obj_align(ttl, LV_ALIGN_LEFT_MID, 118, 0);

  lv_obj_t* newBtn = lv_btn_create(top);
  lv_obj_set_size(newBtn, 116, 34);
  lv_obj_align(newBtn, LV_ALIGN_RIGHT_MID, -228, 0);
  styleFlatBox(newBtn, th.surface2, th.accent, 2);
  lv_obj_t* nl = lv_label_create(newBtn);
  lv_label_set_text(nl, "+ NUEVA");
  lv_obj_set_style_text_font(nl, &font_sm_12, 0);
  lv_obj_set_style_text_color(nl, C(th.accent), 0);
  lv_obj_center(nl);
  lv_obj_add_event_cb(newBtn, [](lv_event_t*) {
    s_activeNoteId = PIMStorage::createNote("Nota nueva", "");
    navigateTo(Page::NOTES);
  }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* saveBtn = lv_btn_create(top);
  lv_obj_set_size(saveBtn, 112, 34);
  lv_obj_align(saveBtn, LV_ALIGN_RIGHT_MID, -108, 0);
  styleFlatBox(saveBtn, th.accent, th.accent, 2);
  lv_obj_t* sl = lv_label_create(saveBtn);
  lv_label_set_text(sl, "GUARDAR");
  lv_obj_set_style_text_font(sl, &font_sm_12, 0);
  lv_obj_set_style_text_color(sl, C(0xFFFFFF), 0);
  lv_obj_center(sl);
  lv_obj_add_event_cb(saveBtn, [](lv_event_t*) {
    if (s_noteTitleTa && s_noteBodyTa) {
      PIMStorage::updateNote(s_activeNoteId, String(lv_textarea_get_text(s_noteTitleTa)), String(lv_textarea_get_text(s_noteBodyTa)));
      closeModalAndKeyboard();
      navigateTo(Page::NOTES);
    }
  }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* delBtn = lv_btn_create(top);
  lv_obj_set_size(delBtn, 98, 34);
  lv_obj_align(delBtn, LV_ALIGN_RIGHT_MID, 0, 0);
  styleFlatBox(delBtn, th.surface2, th.border, 2);
  lv_obj_t* dl = lv_label_create(delBtn);
  lv_label_set_text(dl, "BORRAR");
  lv_obj_set_style_text_font(dl, &font_sm_12, 0);
  lv_obj_set_style_text_color(dl, C(th.muted), 0);
  lv_obj_center(dl);
  lv_obj_add_event_cb(delBtn, [](lv_event_t*) {
    PIMStorage::deleteNote(s_activeNoteId);
    s_activeNoteId = 0;
    navigateTo(Page::NOTES);
  }, LV_EVENT_CLICKED, nullptr);

  // LEFT: Saved Notes List (248 x 368)
  lv_obj_t* list = lv_obj_create(s_content);
  lv_obj_set_pos(list, 14, 64);
  lv_obj_set_size(list, 248, 368);
  styleFlatBox(list, th.surface, th.border, 2);
  lv_obj_set_style_pad_all(list, 8, 0);
  lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(list, 6, 0);

  for (const auto& n : PIMStorage::g_notes) {
    bool sel = (n.id == s_activeNoteId);
    lv_obj_t* row = lv_btn_create(list);
    lv_obj_set_size(row, 226, 56);
    styleFlatBox(row, sel ? th.surface2 : th.bg, sel ? th.accent : th.border, 2);
    lv_obj_set_style_pad_hor(row, 10, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* lt = lv_label_create(row);
    lv_label_set_text(lt, n.title.c_str());
    lv_obj_set_width(lt, 202);
    lv_label_set_long_mode(lt, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(lt, &font_sg_16, 0);
    lv_obj_set_style_text_color(lt, C(sel ? th.accent : th.text), 0);
    lv_obj_align(lt, LV_ALIGN_TOP_LEFT, 0, 6);

    lv_obj_t* lp = lv_label_create(row);
    lv_label_set_text(lp, n.body.length() ? n.body.c_str() : "(Nota vacía)");
    lv_obj_set_width(lp, 202);
    lv_label_set_long_mode(lp, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(lp, &font_sm_12, 0);
    lv_obj_set_style_text_color(lp, C(th.muted), 0);
    lv_obj_align(lp, LV_ALIGN_BOTTOM_LEFT, 0, -6);

    lv_obj_add_event_cb(row, [](lv_event_t* e) {
      s_activeNoteId = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
      navigateTo(Page::NOTES);
    }, LV_EVENT_CLICKED, (void*)(uintptr_t)n.id);
  }

  // RIGHT: Note Editor (512 x 368)
  lv_obj_t* editor = lv_obj_create(s_content);
  lv_obj_set_pos(editor, 274, 64);
  lv_obj_set_size(editor, 512, 368);
  styleFlatBox(editor, th.surface, th.border, 2);
  lv_obj_set_style_pad_all(editor, 12, 0);
  lv_obj_remove_flag(editor, LV_OBJ_FLAG_SCROLLABLE);

  s_noteTitleTa = lv_textarea_create(editor);
  lv_obj_set_size(s_noteTitleTa, 484, 44);
  lv_obj_align(s_noteTitleTa, LV_ALIGN_TOP_LEFT, 0, 0);
  lv_textarea_set_one_line(s_noteTitleTa, true);
  lv_textarea_set_placeholder_text(s_noteTitleTa, "Título de la nota...");
  lv_textarea_set_text(s_noteTitleTa, active->title.c_str());
  styleFlatBox(s_noteTitleTa, th.bg, th.border, 2);
  lv_obj_set_style_text_color(s_noteTitleTa, C(th.accent), 0);
  lv_obj_set_style_text_font(s_noteTitleTa, &font_sg_20, 0);
  lv_obj_add_event_cb(s_noteTitleTa, [](lv_event_t* e) {
    lv_obj_t* t = (lv_obj_t*)lv_event_get_target(e);
    attachKeyboard(t, [](lv_obj_t*) {
      if (s_noteTitleTa && s_noteBodyTa) {
        PIMStorage::updateNote(s_activeNoteId, String(lv_textarea_get_text(s_noteTitleTa)), String(lv_textarea_get_text(s_noteBodyTa)));
      }
    });
  }, LV_EVENT_FOCUSED, nullptr);

  s_noteBodyTa = lv_textarea_create(editor);
  lv_obj_set_size(s_noteBodyTa, 484, 290);
  lv_obj_align(s_noteBodyTa, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  lv_textarea_set_placeholder_text(s_noteBodyTa, "Toca aquí para escribir tu nota...");
  lv_textarea_set_text(s_noteBodyTa, active->body.c_str());
  styleFlatBox(s_noteBodyTa, th.bg, th.border, 2);
  lv_obj_set_style_text_color(s_noteBodyTa, C(th.text), 0);
  lv_obj_set_style_text_font(s_noteBodyTa, &font_sg_16, 0);
  lv_obj_add_event_cb(s_noteBodyTa, [](lv_event_t* e) {
    lv_obj_t* t = (lv_obj_t*)lv_event_get_target(e);
    attachKeyboard(t, [](lv_obj_t*) {
      if (s_noteTitleTa && s_noteBodyTa) {
        PIMStorage::updateNote(s_activeNoteId, String(lv_textarea_get_text(s_noteTitleTa)), String(lv_textarea_get_text(s_noteBodyTa)));
      }
    });
  }, LV_EVENT_FOCUSED, nullptr);
}

// ============================================================================
// BOOTSCREEN (CARGA DE ENTORNO NOTHING // METRO v1.5)
// ============================================================================
static void buildBootScreen() {
  const auto& th = ThemeEngine::current();
  s_bootOverlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_bootOverlay, 800, 480);
  styleFlatBox(s_bootOverlay, 0x000000, 0x000000, 0);
  lv_obj_remove_flag(s_bootOverlay, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* topTag = lv_label_create(s_bootOverlay);
  lv_label_set_text(topTag, "NOTHING // METRO OS v1.5  ·  METRONET + PIM + 30 FPS");
  lv_obj_set_style_text_font(topTag, &font_sm_12, 0);
  lv_obj_set_style_text_color(topTag, C(0x666666), 0);
  lv_obj_align(topTag, LV_ALIGN_TOP_MID, 0, 32);

  lv_obj_t* hero1 = lv_label_create(s_bootOverlay);
  lv_label_set_text(hero1, "NOTHING");
  lv_obj_set_style_text_font(hero1, &font_doto_48, 0);
  lv_obj_set_style_text_color(hero1, C(0xFFFFFF), 0);
  lv_obj_align(hero1, LV_ALIGN_CENTER, -120, -48);

  lv_obj_t* hero2 = lv_label_create(s_bootOverlay);
  lv_label_set_text(hero2, "METRO");
  lv_obj_set_style_text_font(hero2, &font_doto_48, 0);
  lv_obj_set_style_text_color(hero2, C(th.accent), 0);
  lv_obj_align(hero2, LV_ALIGN_CENTER, 132, -48);

  lv_obj_t* dot = lv_obj_create(s_bootOverlay);
  lv_obj_set_size(dot, 12, 12);
  lv_obj_align(dot, LV_ALIGN_CENTER, 16, -48);
  styleFlatBox(dot, th.accent, th.accent, LV_RADIUS_CIRCLE);

  s_bootBar = lv_bar_create(s_bootOverlay);
  lv_obj_set_size(s_bootBar, 480, 12);
  lv_obj_align(s_bootBar, LV_ALIGN_CENTER, 0, 38);
  lv_bar_set_range(s_bootBar, 0, 100);
  lv_bar_set_value(s_bootBar, 5, LV_ANIM_OFF);
  lv_obj_set_style_bg_color(s_bootBar, C(0x1E1E1E), LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_bootBar, C(th.accent), LV_PART_INDICATOR);
  lv_obj_set_style_radius(s_bootBar, 0, LV_PART_MAIN);
  lv_obj_set_style_radius(s_bootBar, 0, LV_PART_INDICATOR);

  s_bootStepLbl = lv_label_create(s_bootOverlay);
  lv_label_set_text(s_bootStepLbl, "CARGANDO ENTORNO NOTHING-METRO v1.5...");
  lv_obj_set_style_text_font(s_bootStepLbl, &font_sm_14, 0);
  lv_obj_set_style_text_color(s_bootStepLbl, C(0xAAAAAA), 0);
  lv_obj_align(s_bootStepLbl, LV_ALIGN_CENTER, 0, 74);

  s_bootPctLbl = lv_label_create(s_bootOverlay);
  lv_label_set_text(s_bootPctLbl, "00%");
  lv_obj_set_style_text_font(s_bootPctLbl, &font_sm_12, 0);
  lv_obj_set_style_text_color(s_bootPctLbl, C(th.accent), 0);
  lv_obj_align(s_bootPctLbl, LV_ALIGN_BOTTOM_MID, 0, -28);
}

// ============================================================================
// Navigation & Public Lifecycle
// ============================================================================
void navigateTo(Page page, SettingsTab tab) {
  s_currentPage = page;
  s_settingsTab = tab;
  closeModalAndKeyboard();
  clearParticles();

  lv_obj_clean(s_content);
  switch (page) {
    case Page::START_TILES:     buildStartTiles();     break;
    case Page::APP_LIST:        buildAppList();        break;
    case Page::SETTINGS:        buildSettings();       break;
    case Page::YOUTUBE_MUSIC:   buildYouTubeMusic();   break;
    case Page::WEB_BROWSER:     buildWebBrowser();     break;
    case Page::CALENDAR_EVENTS: buildCalendarEvents(); break;
    case Page::NOTES:           buildNotesApp();       break;
    default:                    buildStartTiles();     break;
  }
}

void applyThemeAndRefresh() {
  const auto& th = ThemeEngine::current();
  lv_obj_set_style_bg_color(s_root, C(th.bg), 0);
  buildStatusBar();
  if (s_bootFinished) {
    navigateTo(s_currentPage, s_settingsTab);
  }
}

void init() {
  const auto& th = ThemeEngine::current();
  s_root = lv_screen_active();
  lv_obj_set_style_bg_color(s_root, C(th.bg), 0);
  lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
  lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);

  buildStatusBar();

  s_content = lv_obj_create(s_root);
  lv_obj_set_size(s_content, 800, 444);
  lv_obj_align(s_content, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_set_style_bg_opa(s_content, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(s_content, 0, 0);
  lv_obj_set_style_pad_all(s_content, 0, 0);
  lv_obj_remove_flag(s_content, LV_OBJ_FLAG_SCROLLABLE);

  buildBootScreen();
}

void tick() {
  static uint32_t lastBootStep = 0;
  static uint32_t lastUiRefresh = 0;
  static uint32_t lastParticleTick = 0;
  uint32_t now = millis();

  // 1. Animated Bootscreen Sequence (~2.2s smooth load)
  if (!s_bootFinished) {
    if (now - lastBootStep >= 65) {
      lastBootStep = now;
      s_bootProgress += 4;
      if (s_bootProgress > 100) s_bootProgress = 100;
      if (s_bootBar) lv_bar_set_value(s_bootBar, s_bootProgress, LV_ANIM_ON);
      if (s_bootPctLbl) {
        char pb[16];
        snprintf(pb, sizeof(pb), "%02d%%", s_bootProgress);
        lv_label_set_text(s_bootPctLbl, pb);
      }
      if (s_bootStepLbl) {
        if (s_bootProgress < 25)      lv_label_set_text(s_bootStepLbl, "HAL // DISPLAY 800x480 & GT911 TOUCH OK");
        else if (s_bootProgress < 50) lv_label_set_text(s_bootStepLbl, BoardHAL::g_state.sd_ok ? "STORAGE // MICROSD & NVS MONTADOS" : "STORAGE // FLASH NVS LISTO");
        else if (s_bootProgress < 75) lv_label_set_text(s_bootStepLbl, "UI // TIPOGRAFÍA NOTHINGOS & TEMAS LISTOS");
        else if (s_bootProgress < 96) lv_label_set_text(s_bootStepLbl, "NET // INICIANDO WI-FI & BLUETOOTH 5.0 LE");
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

  // 2. Smooth 30 FPS seasonal particle drift on Start Screen
  if (s_currentPage == Page::START_TILES && (now - lastParticleTick >= 33)) {
    lastParticleTick = now;
    for (int i = 0; i < PARTICLE_COUNT; i++) {
      if (!s_particles[i]) continue;
      s_pY[i] += s_pSpeed[i];
      if (s_pY[i] > 436) { s_pY[i] = -6; s_pX[i] = (s_pX[i] + 53) % 780; }
      lv_obj_set_pos(s_particles[i], s_pX[i], s_pY[i]);
    }
  }

  // 3. Async data dirty updates (Wi-Fi list, BLE list, Web page, YTM)
  if (NetServices::g_wifiListDirty) {
    NetServices::g_wifiListDirty = false;
    refreshWifiListUI();
  }
  if (NetServices::g_bleListDirty) {
    NetServices::g_bleListDirty = false;
    refreshBleListUI();
  }
  if (WebEngine::g_dirty) {
    WebEngine::g_dirty = false;
    updateWebUI();
  }
  if (NetServices::g_ytmDirty) {
    NetServices::g_ytmDirty = false;
    updateYtmWidgets();
  }

  // 4. Periodic 1-second live telemetry & clock refresh
  if (now - lastUiRefresh >= 1000) {
    lastUiRefresh = now;
    const auto& th = ThemeEngine::current();

    char tBuf[24], dBuf[48];
    struct tm ti;
    getFormattedTime(tBuf, sizeof(tBuf), dBuf, sizeof(dBuf), &ti);

    if (s_sbClock) lv_label_set_text(s_sbClock, tBuf);
    if (s_sbWifi) {
      if (!NetServices::g_wifiEnabled) {
        lv_label_set_text(s_sbWifi, "WIFI-");
        lv_obj_set_style_text_color(s_sbWifi, C(th.muted), 0);
      } else if (WiFi.status() == WL_CONNECTED) {
        char wb[20];
        snprintf(wb, sizeof(wb), "WF %d", (int)WiFi.RSSI());
        lv_label_set_text(s_sbWifi, wb);
        lv_obj_set_style_text_color(s_sbWifi, C(th.text), 0);
      } else {
        lv_label_set_text(s_sbWifi, "WI-FI");
        lv_obj_set_style_text_color(s_sbWifi, C(th.muted), 0);
      }
    }

    // Auto seasonal theme once NTP synchronizes real calendar date
    if (!s_autoThemeApplied && g_cfg.autoThemeByDate && NetServices::g_ntpSynced && ti.tm_year >= 120) {
      s_autoThemeApplied = true;
      int holiday = ThemeEngine::detectSeasonalTheme(ti.tm_mon + 1, ti.tm_mday, g_cfg.bdayMonth, g_cfg.bdayDay);
      if (holiday >= 0 && holiday != ThemeEngine::g_activeId) {
        ThemeEngine::set((uint8_t)holiday);
        applyThemeAndRefresh();
        return;
      }
    }

    // Update live tiles on Start Screen
    if (s_currentPage == Page::START_TILES) {
      if (s_tileClock) lv_label_set_text(s_tileClock, tBuf);
      if (s_tileDate)  lv_label_set_text(s_tileDate, dBuf);
      if (s_tileWifiSub) {
        String ws = (WiFi.status() == WL_CONNECTED)
            ? (WiFi.SSID() + " (" + String(WiFi.RSSI()) + " dBm)")
            : NetServices::g_wifiStatusText;
        lv_label_set_text(s_tileWifiSub, ws.c_str());
      }
      if (s_tileBleSub) {
        String bs;
        if (!g_cfg.bleEnabled) bs = "Desactivado";
        else if (NetServices::g_bleConnected) bs = "Conectado: " + NetServices::g_bleConnectedName;
        else bs = "BLE 5.0 · " + String(NetServices::g_bleList.size()) + " disp.";
        lv_label_set_text(s_tileBleSub, bs.c_str());
      }
    }

    // Simulate playback progress smoothly when Playing in YT Music
    if (NetServices::g_ytm.playing) {
      NetServices::g_ytm.progressPct = (NetServices::g_ytm.progressPct + 2) % 100;
      if (s_currentPage == Page::YOUTUBE_MUSIC && s_ytmBar) {
        lv_bar_set_value(s_ytmBar, NetServices::g_ytm.progressPct, LV_ANIM_ON);
      }
    }
  }
}

} // namespace UIShell
