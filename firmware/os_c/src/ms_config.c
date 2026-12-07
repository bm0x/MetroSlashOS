#include "ms_config.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_timer.h"
#include <string.h>
#include <stdio.h>

ms_config_t g_ms_cfg;
static volatile bool s_dirty = false;
static volatile int64_t s_saveAtUs = 0;

static void read_str(nvs_handle_t h, const char* key, char* dst, size_t max_len, const char* def) {
  size_t len = max_len;
  if (nvs_get_str(h, key, dst, &len) != ESP_OK) {
    strncpy(dst, def, max_len - 1);
    dst[max_len - 1] = '\0';
  }
}

void ms_cfg_load(void) {
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    nvs_flash_erase();
    nvs_flash_init();
  }

  memset(&g_ms_cfg, 0, sizeof(g_ms_cfg));
  strcpy(g_ms_cfg.owner, "RAFAEL");
  g_ms_cfg.wifi_auto = true;
  g_ms_cfg.theme_id = 0;
  g_ms_cfg.display_mhz = 14; // 35Hz default crisp & glitch-free
  g_ms_cfg.anim_style = 0;
  g_ms_cfg.tz_offset = -3;
  g_ms_cfg.format_24h = true;
  g_ms_cfg.auto_lock_s = 60;

  nvs_handle_t h;
  if (nvs_open("nmetro", NVS_READONLY, &h) == ESP_OK) {
    read_str(h, "w_ssid", g_ms_cfg.wifi_ssid, sizeof(g_ms_cfg.wifi_ssid), "");
    read_str(h, "w_pass", g_ms_cfg.wifi_pass, sizeof(g_ms_cfg.wifi_pass), "");
    read_str(h, "owner",  g_ms_cfg.owner,     sizeof(g_ms_cfg.owner),     "RAFAEL");
    uint8_t u8 = 0;
    int8_t  i8 = -3;
    uint16_t u16 = 60;
    if (nvs_get_u8(h, "w_auto", &u8) == ESP_OK) g_ms_cfg.wifi_auto = (u8 != 0);
    if (nvs_get_u8(h, "theme", &u8) == ESP_OK && u8 <= 3) g_ms_cfg.theme_id = u8;
    if (nvs_get_u8(h, "d_mhz", &u8) == ESP_OK &&
        (u8 == 12 || u8 == 14 || u8 == 16 || u8 == 18)) g_ms_cfg.display_mhz = u8;
    if (nvs_get_u8(h, "d_anim", &u8) == ESP_OK && u8 <= 3) g_ms_cfg.anim_style = u8;
    if (nvs_get_i8(h, "tz", &i8) == ESP_OK && i8 >= -12 && i8 <= 12) g_ms_cfg.tz_offset = i8;
    if (nvs_get_u8(h, "f24h", &u8) == ESP_OK) g_ms_cfg.format_24h = (u8 != 0);
    if (nvs_get_u16(h, "alock", &u16) == ESP_OK) g_ms_cfg.auto_lock_s = u16;
    nvs_close(h);
  }

  // Load pure-C Notes from "msnotes"
  if (nvs_open("msnotes", NVS_READONLY, &h) == ESP_OK) {
    uint8_t cnt = 0;
    if (nvs_get_u8(h, "cnt", &cnt) == ESP_OK) {
      if (cnt > MS_MAX_NOTES) cnt = MS_MAX_NOTES;
      g_ms_cfg.note_count = (int)cnt;
      for (int i = 0; i < g_ms_cfg.note_count; i++) {
        char kt[12], kb[12];
        snprintf(kt, sizeof(kt), "nt%d", i);
        snprintf(kb, sizeof(kb), "nb%d", i);
        read_str(h, kt, g_ms_cfg.notes[i].title, MS_NOTE_TITLE_LEN, "NOTA");
        read_str(h, kb, g_ms_cfg.notes[i].body,  MS_NOTE_BODY_LEN,  "");
      }
    }
    nvs_close(h);
  }
  if (g_ms_cfg.note_count == 0) {
    g_ms_cfg.note_count = 2;
    strcpy(g_ms_cfg.notes[0].title, "METROSLASHOS V3.0");
    strcpy(g_ms_cfg.notes[0].body,  "MOTOR 100% C PURO SOBRE FREERTOS Y TRIPLE-FB VSYNC SIN LVGL.");
    strcpy(g_ms_cfg.notes[1].title, "PENDIENTES");
    strcpy(g_ms_cfg.notes[1].body,  "PROBAR 40-45 FPS EN MONITOR Y ACTUALIZACION OTA POR WI-FI.");
  }
}

void ms_cfg_save_now(void) {
  nvs_handle_t h;
  if (nvs_open("nmetro", NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_str(h, "w_ssid", g_ms_cfg.wifi_ssid);
    nvs_set_str(h, "w_pass", g_ms_cfg.wifi_pass);
    nvs_set_str(h, "owner",  g_ms_cfg.owner);
    nvs_set_u8(h,  "w_auto", g_ms_cfg.wifi_auto ? 1 : 0);
    nvs_set_u8(h,  "theme",  g_ms_cfg.theme_id);
    nvs_set_u8(h,  "d_mhz",  g_ms_cfg.display_mhz);
    nvs_set_u8(h,  "d_anim", g_ms_cfg.anim_style);
    nvs_set_i8(h,  "tz",     g_ms_cfg.tz_offset);
    nvs_set_u8(h,  "f24h",   g_ms_cfg.format_24h ? 1 : 0);
    nvs_set_u16(h, "alock",  g_ms_cfg.auto_lock_s);
    nvs_commit(h);
    nvs_close(h);
  }
  if (nvs_open("msnotes", NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_u8(h, "cnt", (uint8_t)g_ms_cfg.note_count);
    for (int i = 0; i < g_ms_cfg.note_count; i++) {
      char kt[12], kb[12];
      snprintf(kt, sizeof(kt), "nt%d", i);
      snprintf(kb, sizeof(kb), "nb%d", i);
      nvs_set_str(h, kt, g_ms_cfg.notes[i].title);
      nvs_set_str(h, kb, g_ms_cfg.notes[i].body);
    }
    nvs_commit(h);
    nvs_close(h);
  }
  s_dirty = false;
}

void ms_cfg_save_deferred(void) {
  s_saveAtUs = esp_timer_get_time() + 500000LL; // 500ms after last UI tap
  s_dirty = true;
}

void ms_cfg_flush_core0(void) {
  if (!s_dirty) return;
  if (esp_timer_get_time() < s_saveAtUs) return;
  ms_cfg_save_now();
}
