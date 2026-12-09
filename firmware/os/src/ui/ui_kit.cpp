#include "ui_kit.h"
#include "../fonts/fonts.h"
#include "../core/os_config.h"
#include "../core/theme_engine.h"
#include <Waveshare7HAL.h>
#include <Preferences.h>
#include "esp_ota_ops.h"
#include "esp_partition.h"

namespace UIKit {

static lv_obj_t* s_keyboard = nullptr;
static lv_obj_t* s_modalOverlay = nullptr;
static lv_obj_t* s_kbTargetTa = nullptr;
static KbDoneFn  s_kbReadyCb = nullptr;
static uint8_t   s_kbMode = 0; // 0=lower, 1=upper, 2=symbols

static lv_obj_t* s_toast = nullptr;
static uint32_t  s_toastHideAt = 0;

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

static constexpr lv_buttonmatrix_ctrl_t K1   = (lv_buttonmatrix_ctrl_t)1;
static constexpr lv_buttonmatrix_ctrl_t K5   = (lv_buttonmatrix_ctrl_t)5;
static constexpr lv_buttonmatrix_ctrl_t KACT = (lv_buttonmatrix_ctrl_t)(2 | LV_BUTTONMATRIX_CTRL_CHECKED);

static const lv_buttonmatrix_ctrl_t KB_CTRL_MAP[] = {
  K1,K1,K1,K1,K1,K1,K1,K1,K1,K1, KACT,
  K1,K1,K1,K1,K1,K1,K1,K1,K1,K1,
  K1,K1,K1,K1,K1,K1,K1,K1,K1,K1,K1,
  KACT, K1,K1,K1,K1,K1,K1,K1,K1,K1, KACT,
  KACT, K1, K5, K1, KACT
};

void styleFlatBox(lv_obj_t* obj, uint32_t bg, uint32_t border, int radius) {
  lv_obj_set_style_bg_color(obj, C(bg), 0);
  lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(obj, C(border), 0);
  lv_obj_set_style_border_width(obj, border == 0xFFFFFFFF ? 0 : 1, 0);
  lv_obj_set_style_radius(obj, radius, 0);
  lv_obj_set_style_shadow_width(obj, 0, 0);
  lv_obj_set_style_outline_width(obj, 0, 0);
}

// Only re-sets the label text (and triggers an invalidate + realloc) when the
// text actually changed. Use this for 1 Hz status/live widgets: LVGL's
// lv_label_set_text() invalidates unconditionally, so calling it every tick
// with an identical string wastes CPU, heap churn and a full redraw.
void setLabelIfChanged(lv_obj_t* label, const char* text) {
  if (!label || !text) return;
  const char* cur = lv_label_get_text(label);
  if (!cur || strcmp(cur, text) != 0) {
    lv_label_set_text(label, text);
  }
}

lv_obj_t* createMetroTile(lv_obj_t* parent, int x, int y, int w, int h,
                          uint32_t bg, uint32_t border, const char* tag,
                          const char* title, const char* sub,
                          lv_obj_t** outSubLbl, lv_event_cb_t onClick,
                          void* userData, bool accentBarLeft) {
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

lv_obj_t* createAppHeader(lv_obj_t* parent, const char* title, lv_event_cb_t onBack) {
  const auto& th = ThemeEngine::current();
  lv_obj_t* top = lv_obj_create(parent);
  lv_obj_set_size(top, 800, 54);
  lv_obj_align(top, LV_ALIGN_TOP_MID, 0, 0);
  styleFlatBox(top, th.bg, th.border, 0);
  lv_obj_set_style_border_side(top, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_pad_hor(top, 14, 0);
  lv_obj_remove_flag(top, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* back = lv_btn_create(top);
  lv_obj_set_size(back, 106, 34);
  lv_obj_align(back, LV_ALIGN_LEFT_MID, 0, 0);
  styleFlatBox(back, th.surface2, th.border, 2);
  lv_obj_t* bl = lv_label_create(back);
  lv_label_set_text(bl, "<- INICIO");
  lv_obj_set_style_text_font(bl, &font_sm_12, 0);
  lv_obj_set_style_text_color(bl, C(th.text), 0);
  lv_obj_center(bl);
  if (onBack) lv_obj_add_event_cb(back, onBack, LV_EVENT_CLICKED, nullptr);

  if (title && title[0]) {
    lv_obj_t* ttl = lv_label_create(top);
    lv_label_set_text(ttl, title);
    lv_obj_set_style_text_font(ttl, &font_doto_28, 0);
    lv_obj_set_style_text_color(ttl, C(th.text), 0);
    lv_obj_align(ttl, LV_ALIGN_LEFT_MID, 122, 0);
  }
  return top;
}

static void applyKeyboardMap() {
  if (!s_keyboard) return;
  if (s_kbMode == 0)      lv_buttonmatrix_set_map(s_keyboard, KB_MAP_LOWER);
  else if (s_kbMode == 1) lv_buttonmatrix_set_map(s_keyboard, KB_MAP_UPPER);
  else                    lv_buttonmatrix_set_map(s_keyboard, KB_MAP_SYM);
  lv_buttonmatrix_set_ctrl_map(s_keyboard, KB_CTRL_MAP);
}

void closeModalAndKeyboard() {
  if (s_keyboard)     { lv_obj_delete(s_keyboard); s_keyboard = nullptr; }
  if (s_modalOverlay) { lv_obj_delete(s_modalOverlay); s_modalOverlay = nullptr; }
  s_kbTargetTa = nullptr;
  s_kbReadyCb = nullptr;
}

lv_obj_t* createModalContainer(int height, bool alignTop) {
  closeModalAndKeyboard();
  const auto& th = ThemeEngine::current();
  s_modalOverlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_modalOverlay, 800, height);
  lv_obj_align(s_modalOverlay, alignTop ? LV_ALIGN_TOP_MID : LV_ALIGN_CENTER, 0, 0);
  styleFlatBox(s_modalOverlay, th.bg, th.border, 0);
  lv_obj_set_style_pad_all(s_modalOverlay, 12, 0);
  lv_obj_remove_flag(s_modalOverlay, LV_OBJ_FLAG_SCROLLABLE);
  return s_modalOverlay;
}

void attachKeyboard(lv_obj_t* ta, KbDoneFn onReadyCb) {
  if (s_keyboard) { lv_obj_delete(s_keyboard); s_keyboard = nullptr; }
  const auto& th = ThemeEngine::current();

  s_kbTargetTa = ta;
  s_kbReadyCb = onReadyCb;
  s_kbMode = 0;

  // UAF guard: if the target textarea is destroyed while the keyboard is open
  // (e.g. lv_obj_clean() during a page rebuild), drop the raw pointer and close
  // the keyboard instead of dereferencing freed memory on the next key press.
  lv_obj_add_event_cb(ta, [](lv_event_t* e) {
    if ((lv_obj_t*)lv_event_get_target(e) == s_kbTargetTa) {
      s_kbTargetTa = nullptr;
      s_kbReadyCb = nullptr;
      if (s_keyboard) { lv_obj_delete(s_keyboard); s_keyboard = nullptr; }
    }
  }, LV_EVENT_DELETE, nullptr);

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

  lv_obj_set_style_bg_color(s_keyboard, C(th.surface), LV_PART_ITEMS);
  lv_obj_set_style_bg_opa(s_keyboard, LV_OPA_COVER, LV_PART_ITEMS);
  lv_obj_set_style_text_color(s_keyboard, C(th.text), LV_PART_ITEMS);
  lv_obj_set_style_border_color(s_keyboard, C(th.border), LV_PART_ITEMS);
  lv_obj_set_style_border_width(s_keyboard, 1, LV_PART_ITEMS);
  lv_obj_set_style_radius(s_keyboard, 2, LV_PART_ITEMS);
  lv_obj_set_style_text_font(s_keyboard, &font_sg_16, LV_PART_ITEMS);

  lv_obj_set_style_bg_color(s_keyboard, C(th.surface2), LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_set_style_border_color(s_keyboard, C(th.accent), LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_set_style_text_color(s_keyboard, C(th.accent), LV_PART_ITEMS | LV_STATE_CHECKED);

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
      s_kbMode = 1; applyKeyboardMap();
    } else if (strcmp(txt, "abc") == 0) {
      s_kbMode = 0; applyKeyboardMap();
    } else if (strcmp(txt, "SYM") == 0) {
      s_kbMode = 2; applyKeyboardMap();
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

void showToast(const char* text, uint32_t durationMs) {
  if (s_toast) { lv_obj_delete(s_toast); s_toast = nullptr; }
  const auto& th = ThemeEngine::current();

  s_toast = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_toast, 460, 42);
  lv_obj_align(s_toast, LV_ALIGN_TOP_MID, 0, 42);
  styleFlatBox(s_toast, th.surface2, th.accent, 2);
  lv_obj_set_style_border_width(s_toast, 2, 0);
  lv_obj_remove_flag(s_toast, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(s_toast, LV_OBJ_FLAG_CLICKABLE);

  lv_obj_t* l = lv_label_create(s_toast);
  lv_label_set_text(l, text);
  lv_obj_set_style_text_font(l, &font_sm_14, 0);
  lv_obj_set_style_text_color(l, C(th.text), 0);
  lv_obj_center(l);

  s_toastHideAt = millis() + durationMs;
}

void tickToast() {
  if (s_toast && millis() >= s_toastHideAt) {
    lv_obj_delete(s_toast);
    s_toast = nullptr;
  }
}

static void animSetXCb(void* obj, int32_t val) {
  lv_obj_set_x((lv_obj_t*)obj, val);
}

static void animSetYCb(void* obj, int32_t val) {
  lv_obj_set_y((lv_obj_t*)obj, val);
}

static void animSetWidthCb(void* obj, int32_t val) {
  lv_obj_set_width((lv_obj_t*)obj, val);
}

static void animDeleteObjDoneCb(lv_anim_t* a) {
  if (a && a->var) {
    lv_obj_delete((lv_obj_t*)a->var);
  }
}

void animateSlideIn(lv_obj_t* target, int dir, uint32_t durationMs) {
  if (!target) return;
  BoardHAL::markUiBusy(durationMs + 150);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, target);
  lv_anim_set_values(&a, dir >= 0 ? 32 : -32, 0);
  lv_anim_set_duration(&a, durationMs > 120 ? 110 : durationMs);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_exec_cb(&a, animSetXCb);
  lv_anim_start(&a);
}

void animateSlideVertical(lv_obj_t* target, int32_t fromY, int32_t toY, uint32_t durationMs) {
  if (!target) return;
  BoardHAL::markUiBusy(durationMs + 150);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, target);
  lv_anim_set_values(&a, fromY, toY);
  lv_anim_set_duration(&a, durationMs);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_exec_cb(&a, animSetYCb);
  lv_anim_start(&a);
}

// Ultra-fluid Metro Pivot Choreography:
// Keeps the 800x444 background stationary (zero full-screen redraw stutter!) while
// sweeping a crisp 3px Nothing Red accent line across the top and gliding only the
// top foreground header (<15% dirty area -> locked 35-39 FPS!).
void animateMetroEntrance(lv_obj_t* container, int dir) {
  if (!container) return;
  BoardHAL::markUiBusy(260);
  const auto& th = ThemeEngine::current();

  // 1. Sleek 3px Nothing-Red Metro sweep accent bar at top of content
  lv_obj_t* bar = lv_obj_create(container);
  lv_obj_set_pos(bar, dir >= 0 ? 0 : 799, 0);
  lv_obj_set_size(bar, 1, 3);
  styleFlatBox(bar, th.accent, th.accent, 0);
  lv_obj_remove_flag(bar, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

  lv_anim_t ab;
  lv_anim_init(&ab);
  lv_anim_set_var(&ab, bar);
  lv_anim_set_values(&ab, 1, 800);
  lv_anim_set_duration(&ab, 150);
  lv_anim_set_path_cb(&ab, lv_anim_path_ease_out);
  lv_anim_set_exec_cb(&ab, animSetWidthCb);
  lv_anim_set_completed_cb(&ab, animDeleteObjDoneCb);
  lv_anim_start(&ab);

  if (dir < 0) {
    lv_anim_t ax;
    lv_anim_init(&ax);
    lv_anim_set_var(&ax, bar);
    lv_anim_set_values(&ax, 799, 0);
    lv_anim_set_duration(&ax, 150);
    lv_anim_set_path_cb(&ax, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ax, animSetXCb);
    lv_anim_start(&ax);
  }

  // 2. Gently glide the lightweight first header child if present (zero full-screen overdraw)
  uint32_t cnt = lv_obj_get_child_count(container);
  if (cnt >= 2) {
    lv_obj_t* first = lv_obj_get_child(container, 0);
    if (first && lv_obj_get_height(first) <= 64) {
      lv_anim_t ah;
      lv_anim_init(&ah);
      lv_anim_set_var(&ah, first);
      lv_anim_set_values(&ah, -12, 0);
      lv_anim_set_duration(&ah, 120);
      lv_anim_set_path_cb(&ah, lv_anim_path_ease_out);
      lv_anim_set_exec_cb(&ah, animSetYCb);
      lv_anim_start(&ah);
    }
  }
}

void getFormattedTime(char* timeBuf, size_t tLen, char* dateBuf, size_t dLen, struct tm* outTm) {
  time_t now = time(nullptr);
  struct tm ti;
  localtime_r(&now, &ti);

  if (ti.tm_year < 120) {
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

static inline uint16_t themeAccent565() {
  uint32_t hex = ThemeEngine::current().accent;
  uint8_t r = (uint8_t)((hex >> 16) & 0xFF);
  uint8_t g = (uint8_t)((hex >> 8) & 0xFF);
  uint8_t b = (uint8_t)(hex & 0xFF);
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

void systemReboot() {
  // Play pure-C Boot Shutdown curtain -> pure black -> backlight off -> RGB teardown!
  BoardHAL::cleanShutdownDisplay(true, themeAccent565());
  g_cfg.flushNowIfDirty();
  esp_restart();
}

void systemPowerOff() {
  BoardHAL::cleanShutdownDisplay(true, themeAccent565());
  g_cfg.flushNowIfDirty();
  delay(80);
  esp_deep_sleep_start();
}

void rebootToRecovery() {
  // CRITICAL: Run Boot Shutdown & stop RGB DMA FIRST so NVS/OTA Flash writes
  // NEVER cause SPI1 bus-stall graphical glitches on screen!
  BoardHAL::cleanShutdownDisplay(true, themeAccent565());
  g_cfg.flushNowIfDirty();

  sys_iso_flash_begin(); // NVS + otadata write: keep the bus quiet even post-DMA
  Preferences prefs;
  prefs.begin("bootcfg", false);
  prefs.putBool("enter_rec", true);
  prefs.end();

  const esp_partition_t* factory = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
  if (factory) {
    esp_ota_set_boot_partition(factory);
  }
  sys_iso_flash_end();
  esp_restart();
}

} // namespace UIKit
