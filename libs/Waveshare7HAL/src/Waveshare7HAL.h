#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include <SD.h>
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"

// ============================================================================
// Waveshare ESP32-S3-Touch-LCD-7 (800x480 ST7262 RGB565 + GT911 + CH422G)
// ============================================================================
namespace BoardHAL {

static constexpr int LCD_H_RES = 800;
static constexpr int LCD_V_RES = 480;

// I2C Bus (shared by CH422G/CH32V003 expander, GT911 touch, external HY2.0 I2C)
static constexpr int PIN_I2C_SDA = 8;
static constexpr int PIN_I2C_SCL = 9;
static constexpr int PIN_TP_IRQ  = 4;

// SPI Bus for MicroSD (CS is on Expander EXIO4!)
static constexpr int PIN_SD_SCK  = 12;
static constexpr int PIN_SD_MISO = 13;
static constexpr int PIN_SD_MOSI = 11;

// Expander Bits
static constexpr uint8_t EXIO_TP_RST  = (1 << 1); // EXIO1
static constexpr uint8_t EXIO_LCD_BL  = (1 << 2); // EXIO2
static constexpr uint8_t EXIO_LCD_RST = (1 << 3); // EXIO3
static constexpr uint8_t EXIO_SD_CS   = (1 << 4); // EXIO4 (Active LOW)
static constexpr uint8_t EXIO_USB_SEL = (1 << 5); // EXIO5 (LOW=USB, HIGH=CAN)

// Expander I2C addresses
static constexpr uint8_t CH422G_ADDR_MODE = 0x24;
static constexpr uint8_t CH422G_ADDR_OUT  = 0x38;

enum class ExpanderType : uint8_t {
  NONE = 0,
  CH422G,
  CH32V003
};

struct State {
  ExpanderType expander = ExpanderType::NONE;
  uint8_t exio_state = EXIO_TP_RST | EXIO_LCD_BL | EXIO_LCD_RST | EXIO_SD_CS; // USB_SEL=0, SD_CS=1
  uint8_t gt911_addr = 0x5D;
  bool gt911_ok = false;
  bool sd_ok = false;
  uint64_t sd_total_mb = 0;
  uint64_t sd_used_mb = 0;
  esp_lcd_panel_handle_t panel = nullptr;
  uint16_t* fb0 = nullptr;
  uint16_t* fb1 = nullptr;
};

inline State g_state;

inline bool i2cProbe(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

inline void expanderWriteState() {
  if (g_state.expander == ExpanderType::CH422G) {
    Wire.beginTransmission(CH422G_ADDR_MODE);
    Wire.write(0x01); // IO_OE = 1 (push-pull outputs on IO0..IO7)
    Wire.endTransmission();

    Wire.beginTransmission(CH422G_ADDR_OUT);
    Wire.write(g_state.exio_state);
    Wire.endTransmission();
  } else if (g_state.expander == ExpanderType::CH32V003) {
    // Waveshare CH32V003 IO_EXTENSION at 0x24: reg 0x02=mode, 0x03=output
    Wire.beginTransmission(0x24);
    Wire.write(0x02);
    Wire.write(0xFF);
    Wire.endTransmission();

    Wire.beginTransmission(0x24);
    Wire.write(0x03);
    Wire.write(g_state.exio_state);
    Wire.endTransmission();
  }
}

inline void expanderSetBit(uint8_t mask, bool high) {
  if (high) g_state.exio_state |= mask;
  else      g_state.exio_state &= ~mask;
  expanderWriteState();
}

inline void setBacklight(bool on) {
  expanderSetBit(EXIO_LCD_BL, on);
  if (g_state.expander == ExpanderType::CH32V003) {
    Wire.beginTransmission(0x24);
    Wire.write(0x05); // PWM register on CH32V003
    Wire.write(on ? 0 : 100);
    Wire.endTransmission();
  }
}

inline bool initExpanderAndTouch() {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000);
  delay(20);

  if (i2cProbe(CH422G_ADDR_OUT)) {
    g_state.expander = ExpanderType::CH422G;
    Serial.println("[HAL] Expander detected: CH422G (0x24/0x38)");
  } else if (i2cProbe(0x24)) {
    g_state.expander = ExpanderType::CH32V003;
    Serial.println("[HAL] Expander detected: CH32V003 IO_EXT (0x24)");
  } else {
    g_state.expander = ExpanderType::NONE;
    Serial.println("[HAL] WARNING: No I2C expander detected!");
  }

  // GT911 reset sequence to latch 0x5D (hold TP_IRQ LOW while releasing TP_RST)
  pinMode(PIN_TP_IRQ, OUTPUT);
  digitalWrite(PIN_TP_IRQ, LOW);

  // Pull TP_RST and LCD_RST LOW, keep SD_CS HIGH, BL OFF briefly
  g_state.exio_state = EXIO_SD_CS;
  expanderWriteState();
  delay(80);

  // Release LCD_RST and TP_RST, keep Backlight OFF until RGB framebuffer is cleared & clocked!
  g_state.exio_state = EXIO_TP_RST | EXIO_LCD_RST | EXIO_SD_CS;
  expanderWriteState();
  delay(120);

  pinMode(PIN_TP_IRQ, INPUT);
  delay(30);

  if (i2cProbe(0x5D)) {
    g_state.gt911_addr = 0x5D;
    g_state.gt911_ok = true;
    Serial.println("[HAL] GT911 touch ready at 0x5D");
  } else if (i2cProbe(0x14)) {
    g_state.gt911_addr = 0x14;
    g_state.gt911_ok = true;
    Serial.println("[HAL] GT911 touch ready at 0x14");
  } else {
    g_state.gt911_ok = false;
    Serial.println("[HAL] WARNING: GT911 touch not detected!");
  }

  return g_state.gt911_ok;
}

inline bool readTouch(int16_t& x, int16_t& y) {
  if (!g_state.gt911_ok) return false;

  // Read GT911 status register 0x814E
  Wire.beginTransmission(g_state.gt911_addr);
  Wire.write(0x81);
  Wire.write(0x4E);
  if (Wire.endTransmission(false) != 0) return false;

  if (Wire.requestFrom((int)g_state.gt911_addr, 1) != 1) return false;
  uint8_t status = Wire.read();

  if ((status & 0x80) == 0) {
    return false;
  }

  uint8_t points = status & 0x0F;
  bool pressed = false;

  if (points > 0 && points <= 5) {
    Wire.beginTransmission(g_state.gt911_addr);
    Wire.write(0x81);
    Wire.write(0x4F);
    if (Wire.endTransmission(false) == 0 && Wire.requestFrom((int)g_state.gt911_addr, 6) == 6) {
      uint8_t buf[6];
      for (int i = 0; i < 6; i++) buf[i] = Wire.read();
      int16_t tx = (int16_t)(buf[1] | (buf[2] << 8));
      int16_t ty = (int16_t)(buf[3] | (buf[4] << 8));
      if (tx >= 0 && tx < LCD_H_RES && ty >= 0 && ty < LCD_V_RES) {
        x = tx;
        y = ty;
        pressed = true;
      }
    }
  }

  // Clear GT911 status flag (must always be written back to 0)
  Wire.beginTransmission(g_state.gt911_addr);
  Wire.write(0x81);
  Wire.write(0x4E);
  Wire.write(0x00);
  Wire.endTransmission();

  return pressed;
}

inline bool initRGBDisplay(int num_fbs = 2, uint32_t pclk_hz = 16000000) {
  esp_lcd_rgb_panel_config_t cfg = {};
  cfg.clk_src = LCD_CLK_SRC_DEFAULT;
  cfg.timings.pclk_hz = pclk_hz;
  cfg.timings.h_res = LCD_H_RES;
  cfg.timings.v_res = LCD_V_RES;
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
  cfg.num_fbs = num_fbs;
  cfg.bounce_buffer_size_px = 10 * LCD_H_RES;
  cfg.dma_burst_size = 64;

  cfg.hsync_gpio_num = (gpio_num_t)46;
  cfg.vsync_gpio_num = (gpio_num_t)3;
  cfg.de_gpio_num    = (gpio_num_t)5;
  cfg.pclk_gpio_num  = (gpio_num_t)7;
  cfg.disp_gpio_num  = GPIO_NUM_NC;

  // RGB565 LSB -> MSB: B3..B7, G2..G7, R3..R7
  const gpio_num_t data_pins[16] = {
    (gpio_num_t)14, (gpio_num_t)38, (gpio_num_t)18, (gpio_num_t)17, (gpio_num_t)10, // Blue (5 bits)
    (gpio_num_t)39, (gpio_num_t)0,  (gpio_num_t)45, (gpio_num_t)48, (gpio_num_t)47, (gpio_num_t)21, // Green (6 bits)
    (gpio_num_t)1,  (gpio_num_t)2,  (gpio_num_t)42, (gpio_num_t)41, (gpio_num_t)40  // Red (5 bits)
  };
  for (int i = 0; i < 16; i++) cfg.data_gpio_nums[i] = data_pins[i];

  cfg.flags.fb_in_psram = 1;

  esp_err_t err = esp_lcd_new_rgb_panel(&cfg, &g_state.panel);
  if (err != ESP_OK) {
    Serial.printf("[HAL] esp_lcd_new_rgb_panel failed: %d\n", (int)err);
    return false;
  }
  esp_lcd_panel_reset(g_state.panel);
  esp_lcd_panel_init(g_state.panel);

  void* fb0 = nullptr;
  void* fb1 = nullptr;
  if (num_fbs >= 2) {
    esp_lcd_rgb_panel_get_frame_buffer(g_state.panel, 2, &fb0, &fb1);
  } else {
    esp_lcd_rgb_panel_get_frame_buffer(g_state.panel, 1, &fb0);
  }
  g_state.fb0 = (uint16_t*)fb0;
  g_state.fb1 = (uint16_t*)fb1;

  // Clear framebuffer cleanly to black BEFORE turning on backlight (eliminates boot static/lines!)
  if (g_state.fb0) {
    memset(g_state.fb0, 0, LCD_H_RES * LCD_V_RES * sizeof(uint16_t));
    esp_lcd_panel_draw_bitmap(g_state.panel, 0, 0, LCD_H_RES, LCD_V_RES, g_state.fb0);
  }
  delay(40);
  setBacklight(true);
  Serial.printf("[HAL] RGB 800x480 initialized (num_fbs=%d, pclk=%lu Hz)\n", num_fbs, (unsigned long)pclk_hz);
  return true;
}

inline void cleanShutdownDisplay() {
  // 1. Cut backlight FIRST so user sees clean black instead of floating RGB static
  setBacklight(false);
  delay(50);
  // 2. Stop RGB DMA panel cleanly before esp_restart()
  if (g_state.panel) {
    esp_lcd_panel_del(g_state.panel);
    g_state.panel = nullptr;
    g_state.fb0 = nullptr;
    g_state.fb1 = nullptr;
  }
  delay(30);
}

inline bool initSDCard() {
  // Pull EXIO4 (SD_CS) LOW via I2C expander so the SD card is selected on SPI
  expanderSetBit(EXIO_SD_CS, false);
  delay(15);

  SPI.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, -1);
  // Use CS = -1 because CS is held LOW via CH422G EXIO4
  if (!SD.begin(-1, SPI, 16000000)) {
    Serial.println("[HAL] MicroSD not mounted (no card or unsupported format)");
    g_state.sd_ok = false;
    return false;
  }

  g_state.sd_ok = true;
  g_state.sd_total_mb = SD.totalBytes() / (1024ULL * 1024ULL);
  g_state.sd_used_mb  = SD.usedBytes()  / (1024ULL * 1024ULL);
  Serial.printf("[HAL] MicroSD mounted: %llu MB used / %llu MB total\n",
                (unsigned long long)g_state.sd_used_mb,
                (unsigned long long)g_state.sd_total_mb);
  return true;
}

} // namespace BoardHAL
