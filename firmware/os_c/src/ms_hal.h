#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "rgb_antitear.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MS_LCD_W 800
#define MS_LCD_H 480

typedef struct {
  esp_lcd_panel_handle_t panel;
  uint16_t* fb0;
  uint16_t* fb1;
  uint16_t* fb2;
  rgb_antitear_t antitear;
  bool antitear_ok;
  bool triple_fb;
  uint32_t active_pclk_hz;
  int bounce_lines;
  uint8_t expander_type; // 0=none, 1=CH422G, 2=CH32V003
  uint8_t exio_state;
  uint8_t gt911_addr;
  bool gt911_ok;
  bool backlight_on;
} ms_hw_t;

extern ms_hw_t g_ms_hw;

bool ms_hal_init_i2c_touch(void);
bool ms_hal_init_rgb(int num_fbs, uint32_t pclk_hz);
void ms_hal_set_backlight(bool on);
bool ms_hal_read_touch(int16_t* out_x, int16_t* out_y);
void ms_hal_shutdown_display(bool play_curtain, uint16_t accent_rgb565);

#ifdef __cplusplus
}
#endif
