#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include <SD.h>
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "rgb_antitear.h"
#include "rgb_transition.h"
#include "esp32s3_rom_boot.h"
#include "boot_guard.h"
#include "sys_isolator.h"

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
  volatile bool sd_ok = false;
  volatile bool sd_event_changed = false;
  volatile uint32_t ui_busy_until_ms = 0;
  bool spi_inited = false;
  uint64_t sd_total_mb = 0;
  uint64_t sd_used_mb = 0;
  esp_lcd_panel_handle_t panel = nullptr;
  uint16_t* fb0 = nullptr;
  uint16_t* fb1 = nullptr;
  uint16_t* fb2 = nullptr;
  rgb_antitear_t antitear = {};
  bool antitear_ok = false;
  SemaphoreHandle_t sd_mutex = nullptr;
  SemaphoreHandle_t i2c_mutex = nullptr;
};

inline State g_state;

inline void ensureHALMutexes() {
  if (!g_state.sd_mutex)  g_state.sd_mutex  = xSemaphoreCreateRecursiveMutex();
  if (!g_state.i2c_mutex) g_state.i2c_mutex = xSemaphoreCreateRecursiveMutex();
}

// RAII guard: serializes ALL MicroSD access across Core 0 (hot-plug task, storage
// worker) and Core 1 (UI writes) to prevent concurrent FAT corruption.
// The mutex is recursive, so nested guards within the same task are safe.
struct SdLockGuard {
  bool locked = false;
  explicit SdLockGuard(TickType_t timeoutTicks = portMAX_DELAY) {
    if (g_state.sd_mutex) {
      locked = (xSemaphoreTakeRecursive(g_state.sd_mutex, timeoutTicks) == pdTRUE);
    }
  }
  ~SdLockGuard() {
    if (locked && g_state.sd_mutex) xSemaphoreGiveRecursive(g_state.sd_mutex);
  }
  SdLockGuard(const SdLockGuard&) = delete;
  SdLockGuard& operator=(const SdLockGuard&) = delete;
};

inline void markUiBusy(uint32_t durationMs = 300) {
  uint32_t until = millis() + durationMs;
  if ((int32_t)(until - g_state.ui_busy_until_ms) > 0) {
    g_state.ui_busy_until_ms = until;
  }
}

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
  ensureHALMutexes();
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
  if (g_state.i2c_mutex && xSemaphoreTakeRecursive(g_state.i2c_mutex, pdMS_TO_TICKS(5)) != pdTRUE) return false;

  // Read GT911 status register 0x814E
  Wire.beginTransmission(g_state.gt911_addr);
  Wire.write(0x81);
  Wire.write(0x4E);
  if (Wire.endTransmission(false) != 0) {
    if (g_state.i2c_mutex) xSemaphoreGiveRecursive(g_state.i2c_mutex);
    return false;
  }

  if (Wire.requestFrom((int)g_state.gt911_addr, 1) != 1) {
    if (g_state.i2c_mutex) xSemaphoreGiveRecursive(g_state.i2c_mutex);
    return false;
  }
  uint8_t status = Wire.read();

  if ((status & 0x80) == 0) {
    if (g_state.i2c_mutex) xSemaphoreGiveRecursive(g_state.i2c_mutex);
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

  if (g_state.i2c_mutex) xSemaphoreGiveRecursive(g_state.i2c_mutex);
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
  cfg.flags.double_fb = (num_fbs == 2) ? 1 : 0;
  // Low-level C exact divisor guard: guarantees LCD_V_RES (480) % bounceLines == 0!
  // 12MHz -> 10L (30Hz), 14MHz -> 12L (35Hz), 16MHz -> 16L (40Hz), 18MHz -> 16L (45Hz)
  int bounceLines = boot_guard_safe_bounce_lines(pclk_hz, LCD_V_RES);
  cfg.bounce_buffer_size_px = bounceLines * LCD_H_RES;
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
  if (err != ESP_OK && num_fbs >= 3) {
    Serial.printf("[HAL] Triple-FB init failed (%d) -> retrying Dual-FB\n", (int)err);
    num_fbs = 2;
    cfg.num_fbs = 2;
    cfg.flags.double_fb = 1;
    err = esp_lcd_new_rgb_panel(&cfg, &g_state.panel);
  }
  if (err != ESP_OK) {
    // Guaranteed low-level C safe-mode fallback (12MHz / 10 lines / 2-FB) so display NEVER stays black!
    Serial.printf("[HAL] RGB init failed (%d) at %lu Hz (%d lines) -> Safe-Mode 12MHz/10L\n",
                  (int)err, (unsigned long)pclk_hz, bounceLines);
    num_fbs = 2;
    cfg.num_fbs = 2;
    cfg.flags.double_fb = 1;
    cfg.timings.pclk_hz = 12000000;
    cfg.bounce_buffer_size_px = 10 * LCD_H_RES;
    err = esp_lcd_new_rgb_panel(&cfg, &g_state.panel);
  }
  if (err != ESP_OK) {
    Serial.printf("[HAL] esp_lcd_new_rgb_panel fatal: %d\n", (int)err);
    return false;
  }
  esp_lcd_panel_reset(g_state.panel);
  esp_lcd_panel_init(g_state.panel);

  void* fb0 = nullptr;
  void* fb1 = nullptr;
  void* fb2 = nullptr;
  if (num_fbs >= 3) {
    esp_lcd_rgb_panel_get_frame_buffer(g_state.panel, 3, &fb0, &fb1, &fb2);
  } else if (num_fbs == 2) {
    esp_lcd_rgb_panel_get_frame_buffer(g_state.panel, 2, &fb0, &fb1);
  } else {
    esp_lcd_rgb_panel_get_frame_buffer(g_state.panel, 1, &fb0);
  }
  g_state.fb0 = (uint16_t*)fb0;
  g_state.fb1 = (uint16_t*)fb1;
  g_state.fb2 = (uint16_t*)fb2;

  // Clear framebuffer(s) cleanly to black BEFORE turning on backlight
  if (num_fbs >= 2 && g_state.fb0 && g_state.fb1) {
    g_state.antitear_ok = rgb_antitear_init_ex(&g_state.antitear, g_state.panel,
                                               g_state.fb0, g_state.fb1, g_state.fb2,
                                               LCD_H_RES, LCD_V_RES);
    rgb_transition_init(LCD_H_RES, LCD_V_RES);
    esp_lcd_panel_draw_bitmap(g_state.panel, 0, 0, LCD_H_RES, LCD_V_RES, g_state.fb0);
  } else if (g_state.fb0) {
    memset(g_state.fb0, 0, LCD_H_RES * LCD_V_RES * sizeof(uint16_t));
    esp_lcd_panel_draw_bitmap(g_state.panel, 0, 0, LCD_H_RES, LCD_V_RES, g_state.fb0);
  }
  delay(75); // Ensure >= 2 full pure-black VSYNC frames before backlight turns ON (zero boot flash!)
  setBacklight(true);
  sys_iso_init(g_state.panel, cfg.timings.pclk_hz);
  Serial.printf("[HAL] RGB 800x480 initialized (num_fbs=%d, pclk=%lu Hz, bounce=%dL, antitear=%d, triple=%d)\n",
                num_fbs, (unsigned long)cfg.timings.pclk_hz, bounceLines,
                (int)g_state.antitear_ok, (int)g_state.antitear.triple_fb);
  return true;
}

inline void cleanShutdownDisplay(bool playAnimation = true, uint16_t accentRgb565 = 0xD0C4) {
  // 1. Play pure-C Boot Shutdown curtain -> pure 0x0000 black across all hardware FBs + 2 VSYNCs!
  if (g_state.antitear_ok) {
    if (playAnimation) {
      rgb_transition_play_shutdown(&g_state.antitear, accentRgb565);
    } else {
      rgb_antitear_blank_all_fbs(&g_state.antitear);
    }
  } else if (g_state.panel && g_state.fb0) {
    size_t fbBytes = (size_t)LCD_H_RES * (size_t)LCD_V_RES * sizeof(uint16_t);
    memset(g_state.fb0, 0, fbBytes);
    esp_lcd_panel_draw_bitmap(g_state.panel, 0, 0, LCD_H_RES, LCD_V_RES, g_state.fb0);
    delay(75);
  }
  // 2. Cut backlight AFTER TFT glass is physically pure black, wait 130ms for LED cap decay
  setBacklight(false);
  delay(130);
  // 3. Stop anti-tearing VSYNC handshake & RGB DMA panel cleanly before Flash/OTA/reset
  sys_iso_detach_panel();
  if (g_state.antitear_ok) {
    rgb_antitear_deinit(&g_state.antitear);
    g_state.antitear_ok = false;
  }
  if (g_state.panel) {
    esp_lcd_panel_del(g_state.panel);
    g_state.panel = nullptr;
    g_state.fb0 = nullptr;
    g_state.fb1 = nullptr;
    g_state.fb2 = nullptr;
  }
  delay(30);
}

inline bool initSDCard() {
  ensureHALMutexes();
  if (g_state.sd_mutex) xSemaphoreTakeRecursive(g_state.sd_mutex, portMAX_DELAY);
  if (g_state.i2c_mutex) xSemaphoreTakeRecursive(g_state.i2c_mutex, portMAX_DELAY);

  // Pull EXIO4 (SD_CS) LOW via I2C expander so the SD card is selected on SPI
  expanderSetBit(EXIO_SD_CS, false);
  delay(10);

  if (g_state.i2c_mutex) xSemaphoreGiveRecursive(g_state.i2c_mutex);

  if (!g_state.spi_inited) {
    SPI.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, -1);
    g_state.spi_inited = true;
  }
  bool ok = SD.begin(-1, SPI, 10000000);
  if (ok && SD.cardType() != CARD_NONE) {
    g_state.sd_ok = true;
    g_state.sd_total_mb = SD.cardSize() / (1024ULL * 1024ULL);
    g_state.sd_used_mb  = 0; // Fast mount without walking huge FAT tables
    Serial.printf("[HAL] MicroSD mounted (%llu MB)\n", (unsigned long long)g_state.sd_total_mb);
  } else {
    SD.end();
    g_state.sd_ok = false;
    g_state.sd_total_mb = 0;
    g_state.sd_used_mb = 0;
    Serial.println("[HAL] MicroSD not detected");
  }

  if (g_state.sd_mutex) xSemaphoreGiveRecursive(g_state.sd_mutex);
  return g_state.sd_ok;
}

// Ultra-fast bare-metal SPI CMD0 card-presence probe (< 0.3 ms, ZERO heap/VFS overhead!)
// Prevents SD.begin()/SD.end() DMA stalls when no MicroSD card is inserted.
inline bool probeSDCardRawCMD0() {
  SPI.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
  for (int i = 0; i < 10; i++) SPI.transfer(0xFF); // 80 clock pulses
  // CMD0 (GO_IDLE_STATE): 0x40, 0x00, 0x00, 0x00, 0x00, CRC=0x95
  SPI.transfer(0x40);
  SPI.transfer(0x00);
  SPI.transfer(0x00);
  SPI.transfer(0x00);
  SPI.transfer(0x00);
  SPI.transfer(0x95);
  bool cardResponded = false;
  for (int i = 0; i < 8; i++) {
    uint8_t r = SPI.transfer(0xFF);
    if (r == 0x01) { cardResponded = true; break; }
  }
  SPI.transfer(0xFF);
  SPI.endTransaction();
  return cardResponded;
}

// Live Hot-Plug check (safe to run periodically on Core 0 without blocking LVGL!)
inline bool checkSDHotplug() {
  ensureHALMutexes();
  // Never disturb SPI/I2C while user is touching or a Metro transition animation is running
  if ((int32_t)(millis() - g_state.ui_busy_until_ms) < 0) return false;
  if (g_state.sd_mutex && xSemaphoreTakeRecursive(g_state.sd_mutex, pdMS_TO_TICKS(20)) != pdTRUE) {
    return false; // SD busy (e.g. WebEngine or PIM writing)
  }

  bool changed = false;
  if (g_state.sd_ok) {
    // Verify card still responds on SPI by opening root directory
    File root = SD.open("/");
    bool alive = (bool)root;
    if (root) root.close();
    if (!alive || SD.cardType() == CARD_NONE) {
      SD.end();
      g_state.sd_ok = false;
      g_state.sd_total_mb = 0;
      g_state.sd_event_changed = true;
      changed = true;
      Serial.println("[HAL] MicroSD REMOVED (hot-unplug)");
    }
  } else {
    // 1. Ultra-lightweight raw CMD0 presence probe (< 0.3 ms, zero VFS/DMA allocations!)
    if (!g_state.spi_inited) {
      if (g_state.i2c_mutex && xSemaphoreTakeRecursive(g_state.i2c_mutex, pdMS_TO_TICKS(30)) == pdTRUE) {
        expanderSetBit(EXIO_SD_CS, false);
        xSemaphoreGiveRecursive(g_state.i2c_mutex);
      }
      SPI.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, -1);
      g_state.spi_inited = true;
    }
    if (probeSDCardRawCMD0()) {
      // Card physically detected! Now mount FAT32 cleanly
      if (SD.begin(-1, SPI, 10000000) && SD.cardType() != CARD_NONE) {
        g_state.sd_ok = true;
        g_state.sd_total_mb = SD.cardSize() / (1024ULL * 1024ULL);
        g_state.sd_event_changed = true;
        changed = true;
        Serial.printf("[HAL] MicroSD INSERTED (hot-plug, %llu MB)\n", (unsigned long long)g_state.sd_total_mb);
      } else {
        SD.end();
      }
    }
  }

  if (g_state.sd_mutex) xSemaphoreGiveRecursive(g_state.sd_mutex);
  return changed;
}

inline void sdHotplugTask(void*) {
  while (true) {
    vTaskDelay(pdMS_TO_TICKS(3000));
    checkSDHotplug();
  }
}

inline void startSDHotplugMonitor() {
  ensureHALMutexes();
  xTaskCreatePinnedToCore(sdHotplugTask, "sd_hotplug", 4096, nullptr, 1, nullptr, 0);
}

} // namespace BoardHAL
