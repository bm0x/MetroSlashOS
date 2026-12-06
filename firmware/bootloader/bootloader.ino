#include <Arduino.h>
#include <Preferences.h>
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include <Waveshare7HAL.h>

// ============================================================================
// NOTHING // METRO — MINI-BOOTLOADER (16MB Flash Factory -> MicroSD / OTA_0)
// ============================================================================
// Partition layout (partitions.csv):
//   factory (app0 @ 0x10000,  2MB) : This Mini-Bootloader
//   ota_0   (app1 @ 0x210000, 6MB) : Nothing-Metro OS (updatable from MicroSD)
//   ota_1   (app2 @ 0x810000, 6MB) : Backup OTA slot
// ============================================================================

static constexpr uint16_t RGB565(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static constexpr uint16_t COL_BG      = RGB565(0, 0, 0);
static constexpr uint16_t COL_CARD    = RGB565(17, 17, 17);
static constexpr uint16_t COL_BORDER  = RGB565(42, 42, 42);
static constexpr uint16_t COL_TEXT    = RGB565(245, 245, 245);
static constexpr uint16_t COL_MUTED   = RGB565(138, 138, 138);
static constexpr uint16_t COL_ACCENT  = RGB565(215, 25, 33);   // Nothing Red #D71921
static constexpr uint16_t COL_OK      = RGB565(46, 213, 115);
static constexpr uint16_t COL_WARN    = RGB565(255, 165, 2);

// Compact 5x7 ASCII bitmap font (0x20..0x5F, uppercase + symbols + digits)
static const uint8_t FONT5X7[64][5] = {
  {0x00,0x00,0x00,0x00,0x00}, // ' '
  {0x00,0x00,0x5F,0x00,0x00}, // '!'
  {0x00,0x07,0x00,0x07,0x00}, // '"'
  {0x14,0x7F,0x14,0x7F,0x14}, // '#'
  {0x24,0x2A,0x7F,0x2A,0x12}, // '$'
  {0x23,0x13,0x08,0x64,0x62}, // '%'
  {0x36,0x49,0x55,0x22,0x50}, // '&'
  {0x00,0x05,0x03,0x00,0x00}, // '''
  {0x00,0x1C,0x22,0x41,0x00}, // '('
  {0x00,0x41,0x22,0x1C,0x00}, // ')'
  {0x14,0x08,0x3E,0x08,0x14}, // '*'
  {0x08,0x08,0x3E,0x08,0x08}, // '+'
  {0x00,0x50,0x30,0x00,0x00}, // ','
  {0x08,0x08,0x08,0x08,0x08}, // '-'
  {0x00,0x60,0x60,0x00,0x00}, // '.'
  {0x20,0x10,0x08,0x04,0x02}, // '/'
  {0x3E,0x51,0x49,0x45,0x3E}, // '0'
  {0x00,0x42,0x7F,0x40,0x00}, // '1'
  {0x42,0x61,0x51,0x49,0x46}, // '2'
  {0x21,0x41,0x45,0x4B,0x31}, // '3'
  {0x18,0x14,0x12,0x7F,0x10}, // '4'
  {0x27,0x45,0x45,0x45,0x39}, // '5'
  {0x3C,0x4A,0x49,0x49,0x30}, // '6'
  {0x01,0x71,0x09,0x05,0x03}, // '7'
  {0x36,0x49,0x49,0x49,0x36}, // '8'
  {0x06,0x49,0x49,0x29,0x1E}, // '9'
  {0x00,0x36,0x36,0x00,0x00}, // ':'
  {0x00,0x56,0x36,0x00,0x00}, // ';'
  {0x08,0x14,0x22,0x41,0x00}, // '<'
  {0x14,0x14,0x14,0x14,0x14}, // '='
  {0x00,0x41,0x22,0x14,0x08}, // '>'
  {0x02,0x01,0x51,0x09,0x06}, // '?'
  {0x32,0x49,0x79,0x41,0x3E}, // '@'
  {0x7E,0x11,0x11,0x11,0x7E}, // 'A'
  {0x7F,0x49,0x49,0x49,0x36}, // 'B'
  {0x3E,0x41,0x41,0x41,0x22}, // 'C'
  {0x7F,0x41,0x41,0x22,0x1C}, // 'D'
  {0x7F,0x49,0x49,0x49,0x41}, // 'E'
  {0x7F,0x09,0x09,0x09,0x01}, // 'F'
  {0x3E,0x41,0x49,0x49,0x7A}, // 'G'
  {0x7F,0x08,0x08,0x08,0x7F}, // 'H'
  {0x00,0x41,0x7F,0x41,0x00}, // 'I'
  {0x20,0x40,0x41,0x3F,0x01}, // 'J'
  {0x7F,0x08,0x14,0x22,0x41}, // 'K'
  {0x7F,0x40,0x40,0x40,0x40}, // 'L'
  {0x7F,0x02,0x0C,0x02,0x7F}, // 'M'
  {0x7F,0x04,0x08,0x10,0x7F}, // 'N'
  {0x3E,0x41,0x41,0x41,0x3E}, // 'O'
  {0x7F,0x09,0x09,0x09,0x06}, // 'P'
  {0x3E,0x41,0x51,0x21,0x5E}, // 'Q'
  {0x7F,0x09,0x19,0x29,0x46}, // 'R'
  {0x46,0x49,0x49,0x49,0x31}, // 'S'
  {0x01,0x01,0x7F,0x01,0x01}, // 'T'
  {0x3F,0x40,0x40,0x40,0x3F}, // 'U'
  {0x1F,0x20,0x40,0x20,0x1F}, // 'V'
  {0x3F,0x40,0x38,0x40,0x3F}, // 'W'
  {0x63,0x14,0x08,0x14,0x63}, // 'X'
  {0x07,0x08,0x70,0x08,0x07}, // 'Y'
  {0x61,0x51,0x49,0x45,0x43}, // 'Z'
  {0x00,0x7F,0x41,0x41,0x00}, // '['
  {0x02,0x04,0x08,0x10,0x20}, // '\'
  {0x00,0x41,0x41,0x7F,0x00}, // ']'
  {0x04,0x02,0x01,0x02,0x04}, // '^'
  {0x40,0x40,0x40,0x40,0x40}  // '_'
};

static uint16_t* s_canvas = nullptr;

// Direct staging buffer drawing helpers (flushed cache-coherently via esp_lcd_panel_draw_bitmap!)
static inline void fillRect(int x, int y, int w, int h, uint16_t color) {
  if (!s_canvas) return;
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > BoardHAL::LCD_H_RES) w = BoardHAL::LCD_H_RES - x;
  if (y + h > BoardHAL::LCD_V_RES) h = BoardHAL::LCD_V_RES - y;
  if (w <= 0 || h <= 0) return;
  for (int row = y; row < y + h; row++) {
    uint16_t* dst = s_canvas + row * BoardHAL::LCD_H_RES + x;
    for (int col = 0; col < w; col++) dst[col] = color;
  }
}

static inline void presentScreen() {
  if (BoardHAL::g_state.panel && s_canvas) {
    esp_lcd_panel_draw_bitmap(BoardHAL::g_state.panel, 0, 0,
                              BoardHAL::LCD_H_RES, BoardHAL::LCD_V_RES, s_canvas);
  }
}

static inline void drawBorderRect(int x, int y, int w, int h, uint16_t color) {
  fillRect(x, y, w, 1, color);
  fillRect(x, y + h - 1, w, 1, color);
  fillRect(x, y, 1, h, color);
  fillRect(x + w - 1, y, 1, h, color);
}

// Draws authentic dot-matrix glyphs (circular/spaced pixels when dotMatrix=true)
static void drawText(int x, int y, const char* str, int scale, uint16_t color, bool dotMatrix = true) {
  int cx = x;
  while (*str) {
    char ch = *str++;
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
    if (ch < 0x20 || ch > 0x5F) ch = ' ';
    const uint8_t* glyph = FONT5X7[ch - 0x20];
    int dotSize = (dotMatrix && scale >= 3) ? (scale - 1) : scale;
    for (int col = 0; col < 5; col++) {
      uint8_t bits = glyph[col];
      for (int row = 0; row < 7; row++) {
        if (bits & (1 << row)) {
          fillRect(cx + col * scale, y + row * scale, dotSize, dotSize, color);
        }
      }
    }
    cx += 6 * scale;
  }
}

static int g_logLine = 0;
static void bootLog(const char* tag, const char* msg, uint16_t tagColor = COL_OK) {
  Serial.printf("[%s] %s\n", tag, msg);
  if (g_logLine >= 7) {
    fillRect(62, 202, 676, 156, COL_CARD);
    g_logLine = 0;
  }
  int y = 212 + g_logLine * 22;
  char tagBuf[16];
  snprintf(tagBuf, sizeof(tagBuf), "[%s]", tag);
  drawText(76, y, tagBuf, 2, tagColor, false);
  drawText(164, y, msg, 2, COL_TEXT, false);
  g_logLine++;
  presentScreen();
}

static void drawProgressBar(int pct, const char* subtitle) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  fillRect(60, 382, 680, 62, COL_BG);

  // Dot-matrix progress bar segments
  drawBorderRect(60, 386, 680, 22, COL_BORDER);
  int totalSegs = 66;
  int litSegs = (pct * totalSegs) / 100;
  for (int i = 0; i < totalSegs; i++) {
    uint16_t c = (i < litSegs) ? COL_ACCENT : RGB565(28, 28, 28);
    fillRect(66 + i * 10, 391, 7, 12, c);
  }

  char pctBuf[16];
  snprintf(pctBuf, sizeof(pctBuf), "%3d%%", pct);
  drawText(60, 418, subtitle, 2, COL_MUTED, false);
  drawText(672, 418, pctBuf, 2, COL_TEXT, false);
  presentScreen();
}

static void drawBootChrome() {
  fillRect(0, 0, BoardHAL::LCD_H_RES, BoardHAL::LCD_V_RES, COL_BG);

  // Top telemetry strip
  drawText(60, 28, "NOTHING // METRO BOOTLOADER V1.5", 2, COL_MUTED, false);
  fillRect(724, 30, 12, 12, COL_ACCENT); // Nothing Red status dot

  // Hero Dot-Matrix Logo
  drawText(60, 74, "NOTHING", 6, COL_TEXT, true);
  drawText(344, 74, "METRO", 6, COL_ACCENT, true);
  drawText(60, 134, "ESP32-S3-7  240MHZ  8MB PSRAM  16MB FLASH  800X480", 2, COL_MUTED, false);

  // Divider line
  fillRect(60, 168, 680, 1, COL_BORDER);

  // Console frame
  fillRect(60, 198, 680, 166, COL_CARD);
  drawBorderRect(60, 198, 680, 166, COL_BORDER);
  presentScreen();
}

// Compute fast fingerprint (file size + CRC32 of head + tail)
static uint32_t computeFileFingerprint(File& f, size_t& outSize) {
  outSize = f.size();
  uint32_t crc = (uint32_t)outSize;
  uint8_t buf[1024];

  f.seek(0);
  int n = f.read(buf, sizeof(buf));
  if (n > 0) crc = esp_rom_crc32_le(crc, buf, n);

  if (outSize > sizeof(buf) * 2) {
    f.seek(outSize / 2);
    n = f.read(buf, sizeof(buf));
    if (n > 0) crc = esp_rom_crc32_le(crc, buf, n);

    f.seek(outSize - sizeof(buf));
    n = f.read(buf, sizeof(buf));
    if (n > 0) crc = esp_rom_crc32_le(crc, buf, n);
  }
  f.seek(0);
  return crc;
}

static bool hasValidOta0(const esp_partition_t* ota0) {
  if (!ota0) return false;
  uint8_t magic = 0;
  if (esp_partition_read(ota0, 0, &magic, 1) != ESP_OK) return false;
  return (magic == 0xE9); // ESP32 app binary magic byte
}

static bool flashFromSDToOta0(const char* path, const esp_partition_t* ota0) {
  File f = SD.open(path, FILE_READ);
  if (!f) return false;

  size_t fileSize = f.size();
  if (fileSize < 32768 || fileSize > ota0->size) {
    bootLog("ERR", "INVALID SD BINARY SIZE", COL_ACCENT);
    f.close();
    return false;
  }

  // Verify ESP32 image magic byte (0xE9)
  uint8_t magic = f.read();
  f.seek(0);
  if (magic != 0xE9) {
    bootLog("ERR", "INVALID ESP32 BINARY HEADER", COL_ACCENT);
    f.close();
    return false;
  }

  uint32_t fingerprint = computeFileFingerprint(f, fileSize);
  char msg[64];
  snprintf(msg, sizeof(msg), "FLASHING %u KB FROM MICROSD...", (unsigned)(fileSize / 1024));
  bootLog("SD", msg, COL_WARN);
  drawProgressBar(2, "ERASING OTA_0 PARTITION...");

  esp_ota_handle_t handle = 0;
  esp_err_t err = esp_ota_begin(ota0, fileSize, &handle);
  if (err != ESP_OK) {
    bootLog("ERR", "ESP_OTA_BEGIN FAILED", COL_ACCENT);
    f.close();
    return false;
  }

  static uint8_t chunk[4096];
  size_t written = 0;
  int lastPct = -1;

  while (written < fileSize) {
    size_t toRead = min((size_t)sizeof(chunk), fileSize - written);
    int n = f.read(chunk, toRead);
    if (n <= 0) break;

    err = esp_ota_write(handle, chunk, n);
    if (err != ESP_OK) {
      esp_ota_abort(handle);
      f.close();
      bootLog("ERR", "FLASH WRITE ERROR", COL_ACCENT);
      return false;
    }

    written += n;
    int pct = (int)((written * 100ULL) / fileSize);
    if (pct != lastPct && (pct % 2 == 0 || pct == 100)) {
      lastPct = pct;
      snprintf(msg, sizeof(msg), "WRITING OTA_0 (%u / %u KB)", (unsigned)(written / 1024), (unsigned)(fileSize / 1024));
      drawProgressBar(pct, msg);
    }
  }
  f.close();

  if (written != fileSize) {
    esp_ota_abort(handle);
    bootLog("ERR", "INCOMPLETE READ FROM SD", COL_ACCENT);
    return false;
  }

  err = esp_ota_end(handle);
  if (err != ESP_OK) {
    bootLog("ERR", "OTA VERIFY FAILED", COL_ACCENT);
    return false;
  }

  Preferences prefs;
  prefs.begin("bootcfg", false);
  prefs.putUInt("sd_fp", fingerprint);
  prefs.putUInt("sd_sz", (uint32_t)fileSize);
  prefs.end();

  drawProgressBar(100, "MICROSD OS INSTALLED SUCCESSFULLY");
  bootLog("OK", "OS VERIFIED & READY TO BOOT", COL_OK);
  delay(500);
  return true;
}

static void bootIntoOta0(const esp_partition_t* ota0) {
  bootLog("OK", "HANDING OFF TO NOTHING-METRO OS...", COL_OK);
  drawProgressBar(100, "STARTING NOTHING-METRO OS V1.5...");
  delay(350);
  esp_ota_set_boot_partition(ota0);
  BoardHAL::cleanShutdownDisplay();
  esp_restart();
}

void setup() {
  Serial.begin(115200);
  delay(150);
  Serial.println("\n=== NOTHING // METRO MINI-BOOTLOADER v1.5 ===");

  BoardHAL::initExpanderAndTouch();
  BoardHAL::initRGBDisplay(1, 12000000); // 12MHz rock-solid PCLK during SD OTA flash
  s_canvas = (uint16_t*)heap_caps_calloc(BoardHAL::LCD_H_RES * BoardHAL::LCD_V_RES, sizeof(uint16_t), MALLOC_CAP_SPIRAM);
  drawBootChrome();

  bootLog("OK", "DISPLAY 800X480 ST7262 READY", COL_OK);
  bootLog("OK", BoardHAL::g_state.gt911_ok ? "GT911 CAPACITIVE TOUCH READY" : "TOUCH NOT DETECTED",
          BoardHAL::g_state.gt911_ok ? COL_OK : COL_WARN);

  // Check if user is holding touch during startup to force SD flash
  bool forceSD = false;
  int16_t tx = 0, ty = 0;
  drawProgressBar(15, "CHECKING MICROSD & BOOT PARTITION...");
  for (int i = 0; i < 15; i++) {
    if (BoardHAL::readTouch(tx, ty)) {
      forceSD = true;
      break;
    }
    delay(40);
  }
  if (forceSD) {
    bootLog("SYS", "TOUCH HELD -> FORCING SD UPDATE MODE", COL_WARN);
  }

  const esp_partition_t* ota0 = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);

  bool sdMounted = BoardHAL::initSDCard();
  if (sdMounted) {
    char sdMsg[64];
    snprintf(sdMsg, sizeof(sdMsg), "MICROSD MOUNTED (%llu MB)", (unsigned long long)BoardHAL::g_state.sd_total_mb);
    bootLog("OK", sdMsg, COL_OK);

    const char* sdBinPath = nullptr;
    if (SD.exists("/os/nothing_metro.bin")) sdBinPath = "/os/nothing_metro.bin";
    else if (SD.exists("/nothing_metro.bin")) sdBinPath = "/nothing_metro.bin";

    if (sdBinPath) {
      File f = SD.open(sdBinPath, FILE_READ);
      size_t sz = 0;
      uint32_t fp = computeFileFingerprint(f, sz);
      f.close();

      Preferences prefs;
      prefs.begin("bootcfg", true);
      uint32_t savedFp = prefs.getUInt("sd_fp", 0);
      prefs.end();

      bool otaValid = hasValidOta0(ota0);
      if (forceSD || !otaValid || fp != savedFp) {
        bootLog("SD", "NEW OS IMAGE DETECTED ON MICROSD", COL_WARN);
        if (flashFromSDToOta0(sdBinPath, ota0)) {
          bootIntoOta0(ota0);
        }
      } else {
        bootLog("OK", "MICROSD OS MATCHES FLASH IMAGE", COL_OK);
        bootIntoOta0(ota0);
      }
    } else {
      bootLog("SYS", "NO /OS/NOTHING_METRO.BIN ON MICROSD", COL_MUTED);
    }
  } else {
    bootLog("SYS", "NO MICROSD DETECTED - USING INTERNAL FLASH", COL_MUTED);
  }

  if (hasValidOta0(ota0)) {
    bootIntoOta0(ota0);
  }

  // Recovery screen if neither SD nor OTA_0 has an OS image
  bootLog("ERR", "NO OS FOUND IN FLASH OR MICROSD", COL_ACCENT);
  drawProgressBar(0, "INSERT MICROSD WITH /OS/NOTHING_METRO.BIN - TAP TO RETRY");
}

void loop() {
  int16_t tx = 0, ty = 0;
  if (BoardHAL::readTouch(tx, ty)) {
    delay(150);
    BoardHAL::cleanShutdownDisplay();
    esp_restart();
  }
  delay(100);
}
