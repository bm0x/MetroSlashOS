#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MS_MAX_NOTES 6
#define MS_NOTE_TITLE_LEN 32
#define MS_NOTE_BODY_LEN  128

typedef struct {
  char title[MS_NOTE_TITLE_LEN];
  char body[MS_NOTE_BODY_LEN];
} ms_note_t;

typedef struct {
  char wifi_ssid[36];
  char wifi_pass[68];
  bool wifi_auto;
  uint8_t theme_id;     // 0=Nothing Red, 1=Metro Cyan, 2=Matrix Green, 3=Amber Dot
  uint8_t display_mhz;  // 12(30Hz), 14(35Hz), 16(40Hz), 18(45Hz)
  uint8_t anim_style;   // 0=PUSH, 1=CORTINA, 2=ZOOM, 3=OFF
  int8_t  tz_offset;    // -3 default
  bool    format_24h;
  uint16_t auto_lock_s; // 0=OFF, 30, 60, 300
  char    owner[24];
  ms_note_t notes[MS_MAX_NOTES];
  int     note_count;
} ms_config_t;

extern ms_config_t g_ms_cfg;

void ms_cfg_load(void);
void ms_cfg_save_deferred(void);
void ms_cfg_save_now(void);
void ms_cfg_flush_core0(void);

#ifdef __cplusplus
}
#endif
