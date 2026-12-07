#include "ms_hal.h"
#include "boot_guard.h"
#include "rgb_transition.h"
#include "driver/i2c.h"
#include "driver/gpio.h"
#include "esp_cache.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <string.h>
#include <stdio.h>

#define I2C_PORT        I2C_NUM_0
#define PIN_I2C_SDA     8
#define PIN_I2C_SCL     9
#define PIN_TP_IRQ      4

#define EXIO_TP_RST     (1 << 1)
#define EXIO_LCD_BL     (1 << 2)
#define EXIO_LCD_RST    (1 << 3)
#define EXIO_SD_CS      (1 << 4)
#define CH422G_MODE     0x24
#define CH422G_OUT      0x38

ms_hw_t g_ms_hw;
static SemaphoreHandle_t s_i2cMutex = NULL;

static bool i2c_probe(uint8_t addr) {
  i2c_cmd_handle_t cmd = i2c_cmd_link_create();
  i2c_master_start(cmd);
  i2c_master_write_byte(cmd, (uint8_t)((addr << 1) | I2C_MASTER_WRITE), true);
  i2c_master_stop(cmd);
  esp_err_t err = i2c_master_cmd_begin(I2C_PORT, cmd, pdMS_TO_TICKS(30));
  i2c_cmd_link_delete(cmd);
  return (err == ESP_OK);
}

static void expander_write(void) {
  if (g_ms_hw.expander_type == 1) {
    uint8_t mode = 0x01;
    i2c_master_write_to_device(I2C_PORT, CH422G_MODE, &mode, 1, pdMS_TO_TICKS(30));
    i2c_master_write_to_device(I2C_PORT, CH422G_OUT, &g_ms_hw.exio_state, 1, pdMS_TO_TICKS(30));
  } else if (g_ms_hw.expander_type == 2) {
    uint8_t m[2] = {0x02, 0xFF};
    uint8_t o[2] = {0x03, g_ms_hw.exio_state};
    i2c_master_write_to_device(I2C_PORT, 0x24, m, 2, pdMS_TO_TICKS(30));
    i2c_master_write_to_device(I2C_PORT, 0x24, o, 2, pdMS_TO_TICKS(30));
  }
}

void ms_hal_set_backlight(bool on) {
  if (s_i2cMutex) xSemaphoreTake(s_i2cMutex, pdMS_TO_TICKS(50));
  if (on) g_ms_hw.exio_state |= EXIO_LCD_BL;
  else    g_ms_hw.exio_state &= (uint8_t)~EXIO_LCD_BL;
  expander_write();
  if (g_ms_hw.expander_type == 2) {
    uint8_t p[2] = {0x05, on ? 0 : 100};
    i2c_master_write_to_device(I2C_PORT, 0x24, p, 2, pdMS_TO_TICKS(30));
  }
  g_ms_hw.backlight_on = on;
  if (s_i2cMutex) xSemaphoreGive(s_i2cMutex);
}

bool ms_hal_init_i2c_touch(void) {
  memset(&g_ms_hw, 0, sizeof(g_ms_hw));
  if (!s_i2cMutex) s_i2cMutex = xSemaphoreCreateMutex();

  i2c_config_t icfg = {
    .mode = I2C_MODE_MASTER,
    .sda_io_num = PIN_I2C_SDA,
    .scl_io_num = PIN_I2C_SCL,
    .sda_pullup_en = GPIO_PULLUP_ENABLE,
    .scl_pullup_en = GPIO_PULLUP_ENABLE,
    .master = { .clk_speed = 400000 },
    .clk_flags = 0
  };
  i2c_param_config(I2C_PORT, &icfg);
  i2c_driver_install(I2C_PORT, I2C_MODE_MASTER, 0, 0, 0);
  vTaskDelay(pdMS_TO_TICKS(20));

  if (i2c_probe(CH422G_OUT)) {
    g_ms_hw.expander_type = 1;
    printf("[MS-HAL] Expander: CH422G\n");
  } else if (i2c_probe(0x24)) {
    g_ms_hw.expander_type = 2;
    printf("[MS-HAL] Expander: CH32V003\n");
  }

  // GT911 hardware reset to latch 0x5D cleanly (backlight stays OFF!)
  gpio_set_direction(PIN_TP_IRQ, GPIO_MODE_OUTPUT);
  gpio_set_level(PIN_TP_IRQ, 0);

  g_ms_hw.exio_state = EXIO_SD_CS;
  expander_write();
  vTaskDelay(pdMS_TO_TICKS(70));

  g_ms_hw.exio_state = EXIO_TP_RST | EXIO_LCD_RST | EXIO_SD_CS;
  expander_write();
  vTaskDelay(pdMS_TO_TICKS(110));

  gpio_set_direction(PIN_TP_IRQ, GPIO_MODE_INPUT);
  vTaskDelay(pdMS_TO_TICKS(25));

  if (i2c_probe(0x5D)) {
    g_ms_hw.gt911_addr = 0x5D;
    g_ms_hw.gt911_ok = true;
    printf("[MS-HAL] GT911 Touch ready @ 0x5D\n");
  } else if (i2c_probe(0x14)) {
    g_ms_hw.gt911_addr = 0x14;
    g_ms_hw.gt911_ok = true;
    printf("[MS-HAL] GT911 Touch ready @ 0x14\n");
  } else {
    printf("[MS-HAL] WARNING: GT911 not detected\n");
  }
  return g_ms_hw.gt911_ok;
}

bool ms_hal_read_touch(int16_t* out_x, int16_t* out_y) {
  if (!g_ms_hw.gt911_ok || !out_x || !out_y) return false;
  if (s_i2cMutex && xSemaphoreTake(s_i2cMutex, pdMS_TO_TICKS(5)) != pdTRUE) return false;

  const uint8_t reg_st[2] = {0x81, 0x4E};
  uint8_t buf[7] = {0};
  // Read 7 bytes in ONE single I2C transaction: [0]=status, [1]=track, [2..3]=X, [4..5]=Y!
  esp_err_t err = i2c_master_write_read_device(
      I2C_PORT, g_ms_hw.gt911_addr, reg_st, 2, buf, 7, pdMS_TO_TICKS(8));
  if (err != ESP_OK || (buf[0] & 0x80) == 0) {
    if (s_i2cMutex) xSemaphoreGive(s_i2cMutex);
    return false;
  }

  uint8_t pts = buf[0] & 0x0F;
  bool pressed = false;
  if (pts > 0 && pts <= 5) {
    int16_t tx = (int16_t)(buf[2] | ((uint16_t)buf[3] << 8));
    int16_t ty = (int16_t)(buf[4] | ((uint16_t)buf[5] << 8));
    if (tx >= 0 && tx < MS_LCD_W && ty >= 0 && ty < MS_LCD_H) {
      *out_x = tx;
      *out_y = ty;
      pressed = true;
    }
  }

  const uint8_t clr[3] = {0x81, 0x4E, 0x00};
  i2c_master_write_to_device(I2C_PORT, g_ms_hw.gt911_addr, clr, 3, pdMS_TO_TICKS(8));

  if (s_i2cMutex) xSemaphoreGive(s_i2cMutex);
  return pressed;
}

bool ms_hal_init_rgb(int num_fbs, uint32_t pclk_hz) {
  esp_lcd_rgb_panel_config_t cfg;
  memset(&cfg, 0, sizeof(cfg));
  cfg.clk_src = LCD_CLK_SRC_DEFAULT;
  cfg.timings.pclk_hz = pclk_hz;
  cfg.timings.h_res = MS_LCD_W;
  cfg.timings.v_res = MS_LCD_H;
  cfg.timings.hsync_pulse_width = 4;
  cfg.timings.hsync_back_porch  = 8;
  cfg.timings.hsync_front_porch = 8;
  cfg.timings.vsync_pulse_width = 4;
  cfg.timings.vsync_back_porch  = 8;
  cfg.timings.vsync_front_porch = 8;
  cfg.timings.flags.pclk_active_neg = 1;

  cfg.data_width = 16;
  cfg.in_color_format  = LCD_COLOR_FMT_RGB565;
  cfg.out_color_format = LCD_COLOR_FMT_RGB565;
  cfg.num_fbs = (size_t)num_fbs;
  cfg.flags.double_fb = (num_fbs == 2) ? 1 : 0;
  int bounceLines = boot_guard_safe_bounce_lines(pclk_hz, MS_LCD_H);
  cfg.bounce_buffer_size_px = (size_t)bounceLines * MS_LCD_W;
  cfg.dma_burst_size = 64;

  cfg.hsync_gpio_num = (gpio_num_t)46;
  cfg.vsync_gpio_num = (gpio_num_t)3;
  cfg.de_gpio_num    = (gpio_num_t)5;
  cfg.pclk_gpio_num  = (gpio_num_t)7;
  cfg.disp_gpio_num  = GPIO_NUM_NC;

  const gpio_num_t pins[16] = {
    (gpio_num_t)14, (gpio_num_t)38, (gpio_num_t)18, (gpio_num_t)17, (gpio_num_t)10,
    (gpio_num_t)39, (gpio_num_t)0,  (gpio_num_t)45, (gpio_num_t)48, (gpio_num_t)47, (gpio_num_t)21,
    (gpio_num_t)1,  (gpio_num_t)2,  (gpio_num_t)42, (gpio_num_t)41, (gpio_num_t)40
  };
  for (int i = 0; i < 16; i++) cfg.data_gpio_nums[i] = pins[i];
  cfg.flags.fb_in_psram = 1;

  esp_err_t err = esp_lcd_new_rgb_panel(&cfg, &g_ms_hw.panel);
  if (err != ESP_OK && num_fbs >= 3) {
    num_fbs = 2;
    cfg.num_fbs = 2;
    cfg.flags.double_fb = 1;
    err = esp_lcd_new_rgb_panel(&cfg, &g_ms_hw.panel);
  }
  if (err != ESP_OK) {
    num_fbs = 2;
    bounceLines = 10;
    cfg.num_fbs = 2;
    cfg.flags.double_fb = 1;
    cfg.timings.pclk_hz = 12000000;
    cfg.bounce_buffer_size_px = 10 * MS_LCD_W;
    err = esp_lcd_new_rgb_panel(&cfg, &g_ms_hw.panel);
  }
  if (err != ESP_OK) return false;

  esp_lcd_panel_reset(g_ms_hw.panel);
  esp_lcd_panel_init(g_ms_hw.panel);

  void *fb0 = NULL, *fb1 = NULL, *fb2 = NULL;
  if (num_fbs >= 3) esp_lcd_rgb_panel_get_frame_buffer(g_ms_hw.panel, 3, &fb0, &fb1, &fb2);
  else              esp_lcd_rgb_panel_get_frame_buffer(g_ms_hw.panel, 2, &fb0, &fb1);

  g_ms_hw.fb0 = (uint16_t*)fb0;
  g_ms_hw.fb1 = (uint16_t*)fb1;
  g_ms_hw.fb2 = (uint16_t*)fb2;
  g_ms_hw.active_pclk_hz = cfg.timings.pclk_hz;
  g_ms_hw.bounce_lines = bounceLines;

  g_ms_hw.antitear_ok = rgb_antitear_init_ex(&g_ms_hw.antitear, g_ms_hw.panel,
                                             g_ms_hw.fb0, g_ms_hw.fb1, g_ms_hw.fb2,
                                             MS_LCD_W, MS_LCD_H);
  g_ms_hw.triple_fb = g_ms_hw.antitear.triple_fb;
  rgb_transition_init(MS_LCD_W, MS_LCD_H);
  esp_lcd_panel_draw_bitmap(g_ms_hw.panel, 0, 0, MS_LCD_W, MS_LCD_H, g_ms_hw.fb0);

  vTaskDelay(pdMS_TO_TICKS(75));
  ms_hal_set_backlight(true);
  printf("[MS-HAL] Pure-C RGB 800x480 ready: pclk=%lu Hz, fbs=%d, bounce=%dL, triple=%d\n",
         (unsigned long)g_ms_hw.active_pclk_hz, num_fbs, bounceLines, (int)g_ms_hw.triple_fb);
  return true;
}

void ms_hal_shutdown_display(bool play_curtain, uint16_t accent_rgb565) {
  if (g_ms_hw.antitear_ok) {
    if (play_curtain) rgb_transition_play_shutdown(&g_ms_hw.antitear, accent_rgb565);
    else              rgb_antitear_blank_all_fbs(&g_ms_hw.antitear);
  }
  ms_hal_set_backlight(false);
  vTaskDelay(pdMS_TO_TICKS(130));
  if (g_ms_hw.antitear_ok) {
    rgb_antitear_deinit(&g_ms_hw.antitear);
    g_ms_hw.antitear_ok = false;
  }
  if (g_ms_hw.panel) {
    esp_lcd_panel_del(g_ms_hw.panel);
    g_ms_hw.panel = NULL;
    g_ms_hw.fb0 = g_ms_hw.fb1 = g_ms_hw.fb2 = NULL;
  }
  vTaskDelay(pdMS_TO_TICKS(30));
}
