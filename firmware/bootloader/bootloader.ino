#include <Arduino.h>
#include <Preferences.h>
#include <Wire.h>
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "esp_chip_info.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"
#include <Waveshare7HAL.h>

// ============================================================================
// NOTHING // METRO RECOVERY v2.6.0 (16MB Flash Factory Partition @ 0x10000)
// ============================================================================
// Full Touch Recovery Environment for Waveshare ESP32-S3-Touch-LCD-7:
//  - Boot OS (ota_0 / ota_1 slot inspection)
//  - Flash OS from MicroSD (/os/nothing_metro.bin) with live progress bar
//  - Hardware Diagnostics (CPU, PSRAM test, I2C scan, Partitions, SD check)
//  - Interactive Display Color Test & Live GT911 Touch Crosshair Test
//  - Reboot to Hardware USB ROM Boot/Download Mode (no buttons needed!)
//  - Factory Reset (Erase NVS settings/Wi-Fi/PIM fallback with confirmation)
//  - Clean Reboot & Deep Sleep Power-Off
// ============================================================================

static constexpr uint16_t RGB565(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static constexpr uint16_t COL_BG      = RGB565(0, 0, 0);
static constexpr uint16_t COL_CARD    = RGB565(18, 18, 18);
static constexpr uint16_t COL_CARD2   = RGB565(28, 28, 28);
static constexpr uint16_t COL_BORDER  = RGB565(52, 52, 52);
static constexpr uint16_t COL_TEXT    = RGB565(245, 245, 245);
static constexpr uint16_t COL_MUTED   = RGB565(146, 146, 146);
static constexpr uint16_t COL_ACCENT  = RGB565(215, 25, 33);   // Nothing Red #D71921
static constexpr uint16_t COL_OK      = RGB565(46, 213, 115);
static constexpr uint16_t COL_WARN    = RGB565(255, 165, 2);
static constexpr uint16_t COL_CYAN    = RGB565(0, 180, 216);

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

// ---- Live FPS telemetry (panel VSYNC + rendered presents) ----
static uint32_t s_presentCount = 0;
static uint32_t s_fpsLastMs = 0, s_fpsVsync0 = 0, s_fpsPresent0 = 0;
static uint32_t s_panelFps = 0, s_renderFps = 0;

static void updateFpsStats() {
  uint32_t nowMs = millis();
  if (s_fpsLastMs == 0) {
    s_fpsLastMs = nowMs;
    s_fpsVsync0 = BoardHAL::g_state.antitear.vsync_count;
    s_fpsPresent0 = s_presentCount;
    return;
  }
  uint32_t dt = nowMs - s_fpsLastMs;
  if (dt < 1000) return;
  uint32_t vs = BoardHAL::g_state.antitear.vsync_count;
  s_panelFps  = (uint32_t)(((vs - s_fpsVsync0) * 1000ULL) / dt);
  s_renderFps = (uint32_t)(((s_presentCount - s_fpsPresent0) * 1000ULL) / dt);
  s_fpsVsync0 = vs;
  s_fpsPresent0 = s_presentCount;
  s_fpsLastMs = nowMs;
}

// ---- Cache-Coherent Staging Canvas Drawing Primitives ----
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
  if (!BoardHAL::g_state.panel || !s_canvas) return;
  if (BoardHAL::g_state.antitear_ok) {
    uint16_t* dst = rgb_antitear_pick_free_fb(&BoardHAL::g_state.antitear);
    if (dst) {
      memcpy(dst, s_canvas, (size_t)BoardHAL::LCD_H_RES * (size_t)BoardHAL::LCD_V_RES * sizeof(uint16_t));
      rgb_antitear_mark_dirty(&BoardHAL::g_state.antitear, 0, BoardHAL::LCD_V_RES - 1);
      rgb_antitear_commit_frame(&BoardHAL::g_state.antitear, dst);
      s_presentCount++; updateFpsStats();
      return;
    }
  }
  esp_lcd_panel_draw_bitmap(BoardHAL::g_state.panel, 0, 0,
                            BoardHAL::LCD_H_RES, BoardHAL::LCD_V_RES, s_canvas);
  s_presentCount++; updateFpsStats();
}

static inline void drawBorderRect(int x, int y, int w, int h, uint16_t color, int thick = 1) {
  fillRect(x, y, w, thick, color);
  fillRect(x, y + h - thick, w, thick, color);
  fillRect(x, y, thick, h, color);
  fillRect(x + w - thick, y, thick, h, color);
}

static void drawText(int x, int y, const char* str, int scale, uint16_t color, bool dotMatrix = false) {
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

struct RectBtn {
  int x, y, w, h;
  bool hit(int tx, int ty) const {
    return (tx >= x && tx <= x + w && ty >= y && ty <= y + h);
  }
  void draw(const char* tag, const char* title, const char* sub,
            uint16_t bg, uint16_t border, uint16_t tagCol, uint16_t titleCol, uint16_t subCol) const {
    fillRect(x, y, w, h, bg);
    drawBorderRect(x, y, w, h, border, (border == COL_ACCENT) ? 2 : 1);
    if (tag && tag[0])     drawText(x + 14, y + 12, tag,   1, tagCol, false);
    if (title && title[0]) drawText(x + 14, y + 34, title, 2, titleCol, false);
    if (sub && sub[0])     drawText(x + 14, y + 62, sub,   1, subCol, false);
  }
};

// Wait for touch release: 10 ms polling + double-sample debounce (max 1.5 s).
static void waitTouchRelease() {
  int16_t tx = 0, ty = 0;
  uint32_t start = millis();
  while (millis() - start < 1500) {
    updateFpsStats();
    if (!BoardHAL::readTouch(tx, ty)) {
      delay(20);
      if (!BoardHAL::readTouch(tx, ty)) return;
    }
    delay(10);
  }
}

// Wait for a single clean tap: 10 ms polling (100 Hz input) + 2-sample debounce
// for a snappier, phantom-free response than the old 20 ms single-sample loop.
static bool waitTap(int16_t& outX, int16_t& outY, uint32_t timeoutMs = 0) {
  uint32_t start = millis();
  while (timeoutMs == 0 || (millis() - start < timeoutMs)) {
    updateFpsStats();
    int16_t x = 0, y = 0;
    if (BoardHAL::readTouch(x, y)) {
      delay(8);
      if (BoardHAL::readTouch(outX, outY)) {
        waitTouchRelease();
        return true;
      }
    }
    delay(10);
  }
  return false;
}

// ---- Boot Console Helpers ----
static int g_logLine = 0;
static void drawConsoleFrame(const char* headerRight) {
  fillRect(0, 0, BoardHAL::LCD_H_RES, BoardHAL::LCD_V_RES, COL_BG);
  drawText(40, 24, "METROSLASHOS // RECOVERY V2.6", 2, COL_MUTED, false);
  if (headerRight) drawText(540, 24, headerRight, 2, COL_ACCENT, false);
  fillRect(746, 26, 12, 12, COL_ACCENT);

  drawText(40, 64, "METRO", 5, COL_TEXT, true);
  drawText(214, 64, "SLASH", 5, COL_ACCENT, true);
  drawText(394, 64, "REC", 5, COL_MUTED, true);
  fillRect(40, 118, 720, 1, COL_BORDER);

  fillRect(40, 136, 720, 224, COL_CARD);
  drawBorderRect(40, 136, 720, 224, COL_BORDER);
  g_logLine = 0;
  presentScreen();
}

static void bootLog(const char* tag, const char* msg, uint16_t tagColor = COL_OK) {
  Serial.printf("[%s] %s\n", tag, msg);
  if (g_logLine >= 9) {
    fillRect(42, 138, 716, 220, COL_CARD);
    g_logLine = 0;
  }
  int y = 148 + g_logLine * 22;
  char tagBuf[16];
  snprintf(tagBuf, sizeof(tagBuf), "[%s]", tag);
  drawText(54, y, tagBuf, 2, tagColor, false);
  drawText(142, y, msg, 2, COL_TEXT, false);
  g_logLine++;
  presentScreen();
}

static void drawProgressBar(int pct, const char* subtitle) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  fillRect(40, 380, 720, 76, COL_BG);

  drawBorderRect(40, 384, 720, 24, COL_BORDER);
  int totalSegs = 70;
  int litSegs = (pct * totalSegs) / 100;
  for (int i = 0; i < totalSegs; i++) {
    uint16_t c = (i < litSegs) ? COL_ACCENT : RGB565(28, 28, 28);
    fillRect(46 + i * 10, 390, 7, 12, c);
  }

  char pctBuf[16];
  snprintf(pctBuf, sizeof(pctBuf), "%3d%%", pct);
  drawText(40, 420, subtitle, 2, COL_MUTED, false);
  drawText(696, 420, pctBuf, 2, COL_TEXT, false);
  presentScreen();
}

// ---- Partition & Firmware Helpers (Low-Level C SHA-256 + Segment Verification!) ----
static bool hasValidApp(const esp_partition_t* part) {
  return part && boot_guard_verify_partition_image(part);
}

// SHA-256 verification of 6 MB partitions takes seconds: cache the result so
// redrawing a menu/screen never re-verifies the same partitions repeatedly.
static bool s_ota0Valid = false, s_ota1Valid = false;
static uint32_t s_otaValidMs = 0;
static void refreshOtaValidity(const esp_partition_t* ota0, const esp_partition_t* ota1, bool force = false) {
  uint32_t now = millis();
  if (!force && s_otaValidMs != 0 && (now - s_otaValidMs) < 2000) return;
  s_ota0Valid = hasValidApp(ota0);
  s_ota1Valid = hasValidApp(ota1);
  s_otaValidMs = now ? now : 1;
}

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

static bool flashFromSDToOta0(const char* path, const esp_partition_t* ota0) {
  File f = SD.open(path, FILE_READ);
  if (!f) {
    bootLog("ERR", "NO SE PUDO ABRIR EL ARCHIVO BIN", COL_ACCENT);
    return false;
  }

  size_t fileSize = f.size();
  if (fileSize < 32768 || fileSize > ota0->size) {
    bootLog("ERR", "TAMANO DE BINARIO INVALIDO", COL_ACCENT);
    f.close();
    return false;
  }

  uint8_t magic = f.read();
  f.seek(0);
  if (magic != 0xE9) {
    bootLog("ERR", "CABECERA ESP32 INVALIDA (NO 0XE9)", COL_ACCENT);
    f.close();
    return false;
  }

  uint32_t fingerprint = computeFileFingerprint(f, fileSize);
  char msg[64];
  snprintf(msg, sizeof(msg), "IMAGEN VALIDA: %u KB (VERIFICANDO...)", (unsigned)(fileSize / 1024));
  bootLog("SD", msg, COL_WARN);
  bootLog("LCD", "APAGANDO PANTALLA ~15S PARA ESCRITURA SIN GLITCH", COL_CYAN);
  bootLog("SYS", "NO APAGAR - SE REINICIARA AL TERMINAR", COL_OK);
  drawProgressBar(15, "ESCRIBIENDO OTA_0 EN FLASH...");
  Serial.printf("[SD-FLASH] Shutting down RGB DMA cleanly before flashing %u bytes...\n", (unsigned)fileSize);
  Serial.flush();
  delay(1300);

  // CRITICAL ESP32-S3 FIX: SPI1 Flash erase/write stalls PSRAM for 40-300ms per block!
  // Stopping RGB DMA & backlight BEFORE esp_ota_begin() eliminates 100% of screen glitches!
  BoardHAL::cleanShutdownDisplay();

  esp_ota_handle_t handle = 0;
  esp_err_t err = esp_ota_begin(ota0, fileSize, &handle);
  if (err != ESP_OK) {
    f.close();
    BoardHAL::initRGBDisplay(1, 12000000);
    drawConsoleFrame("ERROR");
    bootLog("ERR", "FALLO ESP_OTA_BEGIN", COL_ACCENT);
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
      BoardHAL::initRGBDisplay(1, 12000000);
      drawConsoleFrame("ERROR");
      bootLog("ERR", "ERROR DE ESCRITURA EN FLASH", COL_ACCENT);
      return false;
    }

    written += n;
    int pct = (int)((written * 100ULL) / fileSize);
    if (pct != lastPct && (pct % 10 == 0 || pct == 100)) {
      lastPct = pct;
      Serial.printf("[SD-FLASH] %d%% (%u / %u KB)\n", pct, (unsigned)(written / 1024), (unsigned)(fileSize / 1024));
    }
  }
  f.close();

  if (written != fileSize) {
    esp_ota_abort(handle);
    BoardHAL::initRGBDisplay(1, 12000000);
    drawConsoleFrame("ERROR");
    bootLog("ERR", "LECTURA INCOMPLETA DESDE MICROSD", COL_ACCENT);
    return false;
  }

  err = esp_ota_end(handle);
  if (err != ESP_OK) {
    BoardHAL::initRGBDisplay(1, 12000000);
    drawConsoleFrame("ERROR");
    bootLog("ERR", "VERIFICACION OTA FALLIDA", COL_ACCENT);
    return false;
  }

  Preferences prefs;
  prefs.begin("bootcfg", false);
  prefs.putUInt("sd_fp", fingerprint);
  prefs.putUInt("sd_sz", (uint32_t)fileSize);
  prefs.end();

  // Boot directly into freshly flashed MetroSlashOS (display stays clean black until OS starts!)
  Serial.println("[SD-FLASH] 100% Verified! Booting MetroSlashOS (ota_0)...");
  Serial.flush();
  esp_ota_set_boot_partition(ota0);
  delay(150);
  esp_restart();
  return true;
}

static void bootIntoPartition(const esp_partition_t* part, const char* label) {
  if (!hasValidApp(part)) {
    drawConsoleFrame("ERROR");
    bootLog("ERR", "PARTICION VACIA O SIN FIRMWARE VALIDO", COL_ACCENT);
    drawProgressBar(0, "TOCA LA PANTALLA PARA VOLVER");
    int16_t tx, ty;
    waitTap(tx, ty);
    return;
  }
  drawConsoleFrame("ARRANQUE");
  char msg[64];
  snprintf(msg, sizeof(msg), "INICIANDO %s...", label);
  bootLog("OK", msg, COL_OK);
  drawProgressBar(100, "TRANSFIRIENDO CONTROL AL OS...");
  delay(200);
  // Shutdown & blank RGB DMA FIRST so esp_ota_set_boot_partition() Flash write causes ZERO glitches!
  BoardHAL::cleanShutdownDisplay(true, COL_ACCENT);
  esp_ota_set_boot_partition(part);
  esp_restart();
}

// ---- Hardware USB/UART Mask ROM Boot/Download Mode (Pure C System Reset) ----
static void enterUsbBootDownloadMode() {
  drawConsoleFrame("BOOT MODE");
  bootLog("SYS", "PROGRAMANDO REGISTRO RTC FORCE_DOWNLOAD_BOOT", COL_WARN);
  bootLog("ROM", "EJECUTANDO ESP_ROM_SOFTWARE_RESET_SYSTEM()", COL_CYAN);
  bootLog("USB", "LA PANTALLA SE APAGARA: NORMAL EN MODO ROM", COL_TEXT);
  bootLog("OK",  "LISTO PARA ESPTOOL POR USB/UART (RESET PARA SALIR)", COL_OK);
  drawProgressBar(100, "REINICIANDO A MODO DOWNLOAD ROM...");
  Serial.println("[RECOVERY] Entering ESP32-S3 Mask ROM Download Boot Mode via SW_SYS_RST...");
  Serial.flush();
  delay(1600);

  BoardHAL::cleanShutdownDisplay();
  esp32s3_force_rom_download_boot();
}

// ---- Confirmation Modal ----
static bool showConfirmModal(const char* title, const char* line1, const char* line2, const char* confirmTxt) {
  fillRect(0, 0, 800, 480, COL_BG);
  fillRect(110, 96, 580, 288, COL_CARD);
  drawBorderRect(110, 96, 580, 288, COL_ACCENT, 2);

  drawText(140, 124, title, 3, COL_ACCENT, false);
  fillRect(140, 162, 520, 1, COL_BORDER);
  drawText(140, 186, line1, 2, COL_TEXT, false);
  drawText(140, 218, line2, 2, COL_MUTED, false);

  RectBtn btnCancel = {140, 286, 230, 68};
  RectBtn btnOk     = {430, 286, 230, 68};

  btnCancel.draw("SEGURIDAD", "CANCELAR", "VOLVER AL MENU", COL_CARD2, COL_BORDER, COL_MUTED, COL_TEXT, COL_MUTED);
  btnOk.draw("ACCION", confirmTxt, "TOCA PARA CONFIRMAR", COL_ACCENT, COL_ACCENT, COL_TEXT, COL_TEXT, COL_TEXT);
  presentScreen();

  int16_t tx = 0, ty = 0;
  while (true) {
    if (waitTap(tx, ty)) {
      if (btnCancel.hit(tx, ty)) return false;
      if (btnOk.hit(tx, ty))     return true;
    }
  }
}

// ---- Interactive Display Color Test ----
static void runDisplayColorTest() {
  struct TestPattern { const char* name; uint16_t color; bool bars; };
  static const TestPattern PATTERNS[] = {
    {"ROJO PURO (R5)",   RGB565(255, 0, 0),   false},
    {"VERDE PURO (G6)",  RGB565(0, 255, 0),   false},
    {"AZUL PURO (B5)",   RGB565(0, 0, 255),   false},
    {"BLANCO PURO",      RGB565(255, 255, 255), false},
    {"NEGRO PURO",       RGB565(0, 0, 0),     false},
    {"BARRAS RGB + GRIS", 0,                  true}
  };

  for (size_t i = 0; i < sizeof(PATTERNS) / sizeof(PATTERNS[0]); i++) {
    if (!PATTERNS[i].bars) {
      fillRect(0, 0, 800, 480, PATTERNS[i].color);
    } else {
      const uint16_t barCols[8] = {
        RGB565(255,255,255), RGB565(255,255,0), RGB565(0,255,255), RGB565(0,255,0),
        RGB565(255,0,255),   RGB565(255,0,0),   RGB565(0,0,255),   RGB565(32,32,32)
      };
      for (int b = 0; b < 8; b++) fillRect(b * 100, 0, 100, 480, barCols[b]);
    }
    fillRect(160, 408, 480, 48, COL_BG);
    drawBorderRect(160, 408, 480, 48, COL_BORDER);
    drawText(180, 424, PATTERNS[i].name, 2, COL_TEXT, false);
    drawText(490, 424, "TOCA -> SIG.", 2, COL_ACCENT, false);
    presentScreen();

    int16_t tx, ty;
    waitTap(tx, ty);
  }
}

// ---- Interactive GT911 Touch Crosshair Test ----
static void runTouchDigitizerTest() {
  fillRect(0, 0, 800, 480, COL_BG);
  // Subtle calibration grid
  for (int x = 0; x < 800; x += 80) fillRect(x, 0, 1, 480, RGB565(24, 24, 24));
  for (int y = 0; y < 480; y += 80) fillRect(0, y, 800, 1, RGB565(24, 24, 24));

  RectBtn exitBtn = {640, 16, 144, 48};
  fillRect(16, 16, 460, 48, COL_CARD);
  drawBorderRect(16, 16, 460, 48, COL_BORDER);
  drawText(28, 32, "TEST TACTIL GT911: DIBUJA EN PANTALLA", 1, COL_TEXT, false);

  fillRect(exitBtn.x, exitBtn.y, exitBtn.w, exitBtn.h, COL_ACCENT);
  drawText(exitBtn.x + 28, exitBtn.y + 16, "SALIR X", 2, COL_TEXT, false);
  presentScreen();

  int16_t tx = 0, ty = 0;
  int16_t lastX = -100, lastY = -100;
  uint32_t samples = 0;
  while (true) {
    updateFpsStats();
    if (BoardHAL::readTouch(tx, ty)) {
      if (exitBtn.hit(tx, ty)) {
        waitTouchRelease();
        return;
      }
      // Redraw only on real movement (or every 10th sample for the HUD):
      // a 768 KB presentScreen per 15 ms sample was pure overdraw.
      bool moved = abs(tx - lastX) > 2 || abs(ty - lastY) > 2;
      if (moved || (samples % 10) == 0) {
        samples++;
        lastX = tx; lastY = ty;
        fillRect(tx - 5, ty - 5, 11, 11, COL_ACCENT);
        fillRect(tx - 2, ty - 2, 5, 5, COL_TEXT);

        // Live coordinates + FPS HUD
        fillRect(16, 16, 460, 48, COL_CARD);
        drawBorderRect(16, 16, 460, 48, COL_ACCENT);
        char hud[80];
        snprintf(hud, sizeof(hud), "X:%03d Y:%03d N:%lu FPS:%lu", (int)tx, (int)ty,
                 (unsigned long)samples, (unsigned long)s_renderFps);
        drawText(28, 32, hud, 2, COL_OK, false);
        presentScreen();
      }
    }
    delay(10); // 100 Hz touch sampling
  }
}

// ---- System Hardware Diagnostics Screen ----
static void runSystemDiagnostics() {
  while (true) {
    fillRect(0, 0, 800, 480, COL_BG);
    drawText(24, 18, "DIAGNOSTICO DE HARDWARE // RECOVERY V2.2", 2, COL_TEXT, false);
    fillRect(764, 20, 12, 12, COL_ACCENT);
    fillRect(24, 44, 752, 1, COL_BORDER);

    // 1. Live PSRAM Read/Write Integrity Test (256 KB pattern check)
    bool psramOk = false;
    uint32_t* testBuf = (uint32_t*)heap_caps_malloc(256 * 1024, MALLOC_CAP_SPIRAM);
    if (testBuf) {
      psramOk = true;
      for (size_t i = 0; i < 65536; i++) testBuf[i] = (uint32_t)(i ^ 0xA55A5AA5UL);
      for (size_t i = 0; i < 65536; i++) {
        if (testBuf[i] != (uint32_t)(i ^ 0xA55A5AA5UL)) { psramOk = false; break; }
      }
      free(testBuf);
    }

    // 2. I2C Bus Scan
    char i2cList[80] = "";
    int i2cFound = 0;
    for (uint8_t addr = 0x08; addr <= 0x77; addr++) {
      Wire.beginTransmission(addr);
      if (Wire.endTransmission() == 0) {
        char hx[8];
        snprintf(hx, sizeof(hx), "%s0X%02X", i2cFound ? " " : "", addr);
        if (strlen(i2cList) + strlen(hx) < 40) strcat(i2cList, hx);
        i2cFound++;
      }
    }
    if (i2cFound == 0) strcpy(i2cList, "NINGUNO");

    // 3. Re-probe MicroSD
    bool sdOk = BoardHAL::initSDCard();
    bool sdHasBin = sdOk && (SD.exists("/os/metroslash_os.bin") || SD.exists("/os/nothing_metro.bin") ||
                             SD.exists("/metroslash_os.bin") || SD.exists("/nothing_metro.bin"));

    // 4. Inspect Chip & Partitions
    esp_chip_info_t ci;
    esp_chip_info(&ci);
    const esp_partition_t* ota0 = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
    const esp_partition_t* ota1 = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, nullptr);
    const esp_partition_t* running = esp_ota_get_running_partition();
    refreshOtaValidity(ota0, ota1, true);

    // Draw Diagnostic Cards
    fillRect(24, 56, 752, 314, COL_CARD);
    drawBorderRect(24, 56, 752, 314, COL_BORDER);

    char line[96];
    int y = 66;
    auto drawDiagRow = [&](const char* k, const char* v, uint16_t vc) {
      drawText(40, y, k, 2, COL_MUTED, false);
      drawText(236, y, v, 2, vc, false);
      y += 24;
    };

    snprintf(line, sizeof(line), "ESP32-S3 REV %d.%d | %d CORES @ %lu MHZ",
             ci.revision / 100, ci.revision % 100, ci.cores, (unsigned long)ESP.getCpuFreqMHz());
    drawDiagRow("CPU      :", line, COL_TEXT);

    snprintf(line, sizeof(line), "ESP32-S3-WROOM-1 N%uR%u | PSRAM OPI",
             (unsigned)(ESP.getFlashChipSize() / (1024 * 1024)),
             (unsigned)(ESP.getPsramSize() / (1024 * 1024)));
    drawDiagRow("MODELO   :", line, COL_TEXT);

    const char* fm = "?";
    switch (ESP.getFlashChipMode()) {
      case FM_QIO: fm = "QIO"; break;
      case FM_QOUT: fm = "QOUT"; break;
      case FM_DIO: fm = "DIO"; break;
      case FM_DOUT: fm = "DOUT"; break;
      case FM_FAST_READ: fm = "FAST"; break;
      case FM_SLOW_READ: fm = "SLOW"; break;
      default: break;
    }
    snprintf(line, sizeof(line), "%u MB @ %lu MHZ %s",
             (unsigned)(ESP.getFlashChipSize() / (1024 * 1024)),
             (unsigned long)(ESP.getFlashChipSpeed() / 1000000UL), fm);
    drawDiagRow("FLASH    :", line, COL_TEXT);

    snprintf(line, sizeof(line), "%u KB LIBRES / %u KB (%s)",
             (unsigned)(ESP.getFreePsram() / 1024),
             (unsigned)(ESP.getPsramSize() / 1024),
             psramOk ? "TEST 256KB OK" : "ERROR");
    drawDiagRow("PSRAM OPI:", line, psramOk ? COL_OK : COL_ACCENT);

    snprintf(line, sizeof(line), "%u KB LIBRES / MAYOR %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
    drawDiagRow("SRAM INT :", line, COL_TEXT);

    const char* expName = (BoardHAL::g_state.expander == BoardHAL::ExpanderType::CH422G) ? "CH422G" :
                          (BoardHAL::g_state.expander == BoardHAL::ExpanderType::CH32V003) ? "CH32V003" : "NINGUNO";
    snprintf(line, sizeof(line), "%s | GT911: %s (0X%02X)",
             expName, BoardHAL::g_state.gt911_ok ? "OK" : "ERROR", BoardHAL::g_state.gt911_addr);
    drawDiagRow("EXP/TOUCH:", line, BoardHAL::g_state.gt911_ok ? COL_OK : COL_WARN);

    snprintf(line, sizeof(line), "%d DISP: %s", i2cFound, i2cList);
    drawDiagRow("BUS I2C  :", line, COL_CYAN);

    snprintf(line, sizeof(line), "RGB 800X480 ST7262 | VSYNC %lu HZ | RND %lu FPS",
             (unsigned long)s_panelFps, (unsigned long)s_renderFps);
    drawDiagRow("PANTALLA :", line, COL_OK);

    if (sdOk) {
      snprintf(line, sizeof(line), "MONTADA %llu MB | BIN OS: %s",
               (unsigned long long)BoardHAL::g_state.sd_total_mb, sdHasBin ? "DETECTADO" : "NO HALLADO");
    } else {
      snprintf(line, sizeof(line), "NO INSERTADA (SPI CS=EXIO4)");
    }
    drawDiagRow("MICROSD  :", line, sdOk ? COL_OK : COL_WARN);

    snprintf(line, sizeof(line), "OTA0:%s OTA1:%s FAC:OK RUN:%s",
             s_ota0Valid ? "OK" : "--",
             s_ota1Valid ? "OK" : "--",
             running ? running->label : "?");
    drawDiagRow("PARTICION:", line, s_ota0Valid ? COL_OK : COL_WARN);

    const char* rst = "DESCONOCIDO";
    switch (esp_reset_reason()) {
      case ESP_RST_POWERON: rst = "POWER-ON"; break;
      case ESP_RST_EXT: rst = "PIN EXTERNO"; break;
      case ESP_RST_SW: rst = "REINICIO SW"; break;
      case ESP_RST_PANIC: rst = "PANIC (CRASH)"; break;
      case ESP_RST_INT_WDT: rst = "WATCHDOG INT"; break;
      case ESP_RST_TASK_WDT: rst = "WATCHDOG TASK"; break;
      case ESP_RST_WDT: rst = "WATCHDOG"; break;
      case ESP_RST_DEEPSLEEP: rst = "DEEP SLEEP"; break;
      case ESP_RST_BROWNOUT: rst = "BROWNOUT (VOLTAJE)"; break;
      case ESP_RST_SDIO: rst = "SDIO"; break;
      default: break;
    }
    drawDiagRow("ULTIMO ARR:", rst, COL_MUTED);

    snprintf(line, sizeof(line), "MAC %012llX | IDF %s",
             (unsigned long long)ESP.getEfuseMac(), esp_get_idf_version());
    drawDiagRow("ID PLACA :", line, COL_MUTED);

    // Bottom Interactive Action Bar
    RectBtn bColor  = {24,  386, 178, 76};
    RectBtn bTouch  = {215, 386, 178, 76};
    RectBtn bRescan = {406, 386, 178, 76};
    RectBtn bBack   = {597, 386, 179, 76};

    bColor.draw("TEST 01", "PANTALLA", "COLORES RGB",     COL_CARD2, COL_BORDER, COL_CYAN,   COL_TEXT, COL_MUTED);
    bTouch.draw("TEST 02", "TACTIL",   "CRUCETA GT911",   COL_CARD2, COL_BORDER, COL_CYAN,   COL_TEXT, COL_MUTED);
    bRescan.draw("ACTUALIZAR", "RE-ESCANEAR", "I2C Y SD", COL_CARD2, COL_BORDER, COL_WARN,   COL_TEXT, COL_MUTED);
    bBack.draw("RECOVERY", "VOLVER",   "MENU PRINCIPAL",  COL_ACCENT, COL_ACCENT, COL_TEXT,  COL_TEXT, COL_TEXT);
    presentScreen();

    int16_t tx = 0, ty = 0;
    while (true) {
      if (waitTap(tx, ty)) {
        if (bColor.hit(tx, ty))  { runDisplayColorTest(); break; }
        if (bTouch.hit(tx, ty))  { runTouchDigitizerTest(); break; }
        if (bRescan.hit(tx, ty)) { break; }
        if (bBack.hit(tx, ty))   { return; }
      }
    }
  }
}

// ---- Manual SD Flash Action ----
static void runManualSDFlash() {
  drawConsoleFrame("SD FLASHER");
  bootLog("SD", "MONTANDO TARJETA MICROSD...", COL_WARN);
  if (!BoardHAL::initSDCard()) {
    bootLog("ERR", "NO SE DETECTO MICROSD EN LA RANURA", COL_ACCENT);
    drawProgressBar(0, "INSERTA MICROSD FAT32 - TOCA PARA VOLVER");
    int16_t tx, ty;
    waitTap(tx, ty);
    return;
  }

  char sdMsg[64];
  snprintf(sdMsg, sizeof(sdMsg), "MICROSD OK (%llu MB)", (unsigned long long)BoardHAL::g_state.sd_total_mb);
  bootLog("OK", sdMsg, COL_OK);

  const char* sdBinPath = nullptr;
  if (SD.exists("/os/metroslash_os.bin"))      sdBinPath = "/os/metroslash_os.bin";
  else if (SD.exists("/os/nothing_metro.bin")) sdBinPath = "/os/nothing_metro.bin";
  else if (SD.exists("/metroslash_os.bin"))    sdBinPath = "/metroslash_os.bin";
  else if (SD.exists("/nothing_metro.bin"))    sdBinPath = "/nothing_metro.bin";

  if (!sdBinPath) {
    bootLog("ERR", "FALTA /OS/METROSLASH_OS.BIN EN LA SD", COL_ACCENT);
    drawProgressBar(0, "COPIA EL BINARIO Y REINTENTA - TOCA");
    int16_t tx, ty;
    waitTap(tx, ty);
    return;
  }

  const esp_partition_t* ota0 = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
  const esp_partition_t* ota1 = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, nullptr);
  if (flashFromSDToOta0(sdBinPath, ota0)) {
    bootIntoPartition(ota0, "METROSLASHOS (OTA_0)");
  } else {
    drawProgressBar(0, "ERROR AL FLASHEAR - TOCA PARA VOLVER");
    int16_t tx, ty;
    waitTap(tx, ty);
  }
}

// ---- Factory Reset Action ----
static void runFactoryReset() {
  bool ok = showConfirmModal(
      "FACTORY RESET (NVS)",
      "BORRARA WI-FI, TEMAS, CONFIGURACION",
      "Y NOTAS GUARDADAS EN MEMORIA INTERNA.",
      "BORRAR NVS");
  if (!ok) return;

  drawConsoleFrame("RESET");
  bootLog("SYS", "BORRANDO PARTICION NVS...", COL_WARN);
  drawProgressBar(40, "FORMATEANDO NVS INTERNO...");
  esp_err_t err = nvs_flash_erase();
  nvs_flash_init();
  if (err == ESP_OK) {
    bootLog("OK", "NVS BORRADO A VALORES DE FABRICA", COL_OK);
    drawProgressBar(100, "FACTORY RESET COMPLETADO - TOCA");
  } else {
    bootLog("ERR", "FALLO AL BORRAR NVS", COL_ACCENT);
    drawProgressBar(0, "ERROR EN FACTORY RESET - TOCA");
  }
  int16_t tx, ty;
  waitTap(tx, ty);
}

// ---- Boot Slot Persistence (Shared between Dual-OTA Wi-Fi and Recovery v2.4) ----
static uint8_t getActiveOtaSlot() {
  Preferences p;
  p.begin("bootcfg", true);
  uint8_t slot = p.getUChar("ota_slot", 0);
  p.end();
  return (slot == 1) ? 1 : 0;
}

static void saveActiveOtaSlot(uint8_t slot) {
  Preferences p;
  p.begin("bootcfg", false);
  p.putUChar("ota_slot", (slot == 1) ? 1 : 0);
  p.end();
}

// ---- Full Interactive Recovery Main Menu ----
static void drawRecoveryMainMenu(const esp_partition_t* ota0, const esp_partition_t* ota1, uint8_t activeSlot) {
  fillRect(0, 0, 800, 480, COL_BG);

  // Header strip
  drawText(24, 16, "METROSLASHOS", 3, COL_TEXT, true);
  drawText(278, 16, "RECOVERY V2.6.0", 3, COL_ACCENT, true);
  fillRect(764, 22, 12, 12, COL_ACCENT);

  refreshOtaValidity(ota0, ota1);
  esp_chip_info_t ci; esp_chip_info(&ci);
  char sub[112];
  snprintf(sub, sizeof(sub), "ESP32-S3 REV %d.%d 240MHZ | PSRAM:%uMB | SD:%s | %s | OTA0:%s OTA1:%s | FPS:%lu",
           ci.revision / 100, ci.revision % 100,
           (unsigned)(ESP.getPsramSize() / (1024 * 1024)),
           BoardHAL::g_state.sd_ok ? "OK" : "NO",
           activeSlot == 1 ? "ACTIVO:OTA_1" : "ACTIVO:OTA_0",
           s_ota0Valid ? "OK" : "--",
           s_ota1Valid ? "OK" : "--",
           (unsigned long)s_renderFps);
  drawText(24, 48, sub, 1, COL_MUTED, false);
  fillRect(24, 64, 752, 1, COL_BORDER);

  // 2 Columns x 4 Rows of Metro Recovery Tiles
  RectBtn tBootActive = {24,  78,  368, 88};
  RectBtn tFlashSD    = {408, 78,  368, 88};
  RectBtn tDiag       = {24,  178, 368, 88};
  RectBtn tBootMode   = {408, 178, 368, 88};
  RectBtn tReset      = {24,  278, 368, 88};
  RectBtn tSwapSlot   = {408, 278, 368, 88};
  RectBtn tReboot     = {24,  378, 368, 84};
  RectBtn tPowerOff   = {408, 378, 368, 84};

  bool curValid = (activeSlot == 1) ? s_ota1Valid : s_ota0Valid;
  bool altValid = (activeSlot == 1) ? s_ota0Valid : s_ota1Valid;

  tBootActive.draw(activeSlot == 1 ? "SLOT ACTIVO: OTA_1 (APP2)" : "SLOT ACTIVO: OTA_0 (APP1)",
                   "INICIAR OS",
                   curValid
                       ? (activeSlot == 1 ? "ARRANCAR METROSLASHOS (OTA_1)" : "ARRANCAR METROSLASHOS (OTA_0)")
                       : "SLOT ACTIVO SIN FIRMWARE",
                   COL_ACCENT, COL_ACCENT, COL_TEXT, COL_TEXT, COL_TEXT);

  tFlashSD.draw("ACTUALIZACION MICROSD", "FLASHEAR DESDE SD",
                "INSTALAR /OS/METROSLASH_OS.BIN",
                COL_CARD, COL_BORDER, COL_WARN, COL_TEXT, COL_MUTED);

  tDiag.draw("AUTO-TEST COMPLETO", "DIAGNOSTICOS",
             "CPU, PSRAM, I2C, PANTALLA, TACTIL",
             COL_CARD, COL_CYAN, COL_CYAN, COL_TEXT, COL_MUTED);

  tBootMode.draw("FLASH USB / ESPTOOL", "MODO BOOT (ROM)",
                 "REINICIAR EN DOWNLOAD MODE USB",
                 COL_CARD, COL_BORDER, COL_WARN, COL_TEXT, COL_MUTED);

  tReset.draw("RESTAURACION", "FACTORY RESET",
              "BORRAR NVS, WI-FI Y AJUSTES",
              COL_CARD, COL_BORDER, COL_ACCENT, COL_TEXT, COL_MUTED);

  tSwapSlot.draw("CAMBIAR SLOT DUAL-OTA",
                 activeSlot == 1 ? "ARRANCAR OTA_0" : "ARRANCAR OTA_1",
                 altValid
                     ? (activeSlot == 1 ? "FIJAR Y ARRANCAR OTA_0 (APP1)" : "FIJAR Y ARRANCAR OTA_1 (APP2)")
                     : "SLOT ALTERNATIVO VACIO",
                 COL_CARD, COL_CYAN, COL_CYAN, COL_TEXT, COL_MUTED);

  tReboot.draw("ENERGIA", "REINICIAR",
               "REINICIO LIMPIO DE LA PLACA",
               COL_CARD2, COL_BORDER, COL_MUTED, COL_TEXT, COL_MUTED);

  tPowerOff.draw("ENERGIA", "APAGAR",
                 "APAGAR PANTALLA Y DEEP SLEEP",
                 COL_CARD2, COL_BORDER, COL_MUTED, COL_TEXT, COL_MUTED);

  presentScreen();
}

static void runRecoveryLoop() {
  const esp_partition_t* ota0 = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
  const esp_partition_t* ota1 = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, nullptr);

  RectBtn tBootActive = {24,  78,  368, 88};
  RectBtn tFlashSD    = {408, 78,  368, 88};
  RectBtn tDiag       = {24,  178, 368, 88};
  RectBtn tBootMode   = {408, 178, 368, 88};
  RectBtn tReset      = {24,  278, 368, 88};
  RectBtn tSwapSlot   = {408, 278, 368, 88};
  RectBtn tReboot     = {24,  378, 368, 84};
  RectBtn tPowerOff   = {408, 378, 368, 84};

  while (true) {
    uint8_t activeSlot = getActiveOtaSlot();
    drawRecoveryMainMenu(ota0, ota1, activeSlot);
    int16_t tx = 0, ty = 0;
    if (!waitTap(tx, ty)) continue;

    if (tBootActive.hit(tx, ty)) {
      refreshOtaValidity(ota0, ota1, true);
      if (activeSlot == 1 && s_ota1Valid) {
        bootIntoPartition(ota1, "METROSLASHOS (OTA_1)");
      } else {
        saveActiveOtaSlot(0);
        bootIntoPartition(ota0, "METROSLASHOS (OTA_0)");
      }
    } else if (tFlashSD.hit(tx, ty)) {
      saveActiveOtaSlot(0);
      runManualSDFlash();
    } else if (tDiag.hit(tx, ty)) {
      runSystemDiagnostics();
    } else if (tBootMode.hit(tx, ty)) {
      if (showConfirmModal("MODO BOOT USB ROM",
                           "REINICIARA EN DOWNLOAD MODE PARA",
                           "FLASHEAR POR USB SIN BOTONES.",
                           "MODO BOOT")) {
        enterUsbBootDownloadMode();
      }
    } else if (tReset.hit(tx, ty)) {
      runFactoryReset();
    } else if (tSwapSlot.hit(tx, ty)) {
      uint8_t nextSlot = (activeSlot == 1) ? 0 : 1;
      const esp_partition_t* nextPart = (nextSlot == 1) ? ota1 : ota0;
      refreshOtaValidity(ota0, ota1, true);
      bool nextValid = (nextSlot == 1) ? s_ota1Valid : s_ota0Valid;
      if (nextValid) {
        saveActiveOtaSlot(nextSlot);
        bootIntoPartition(nextPart, nextSlot == 1 ? "METROSLASHOS (OTA_1)" : "METROSLASHOS (OTA_0)");
      }
    } else if (tReboot.hit(tx, ty)) {
      BoardHAL::cleanShutdownDisplay();
      esp_restart();
    } else if (tPowerOff.hit(tx, ty)) {
      BoardHAL::cleanShutdownDisplay();
      delay(80);
      esp_deep_sleep_start();
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(150);
  Serial.println("\n=== METROSLASHOS RECOVERY v2.6.0 (BOOT SHUTDOWN C) ===");

  BoardHAL::initExpanderAndTouch();
  BoardHAL::initRGBDisplay(2, 12000000); // Dual-FB 12MHz PCLK -> enables silky pure-C Boot Shutdown curtain!
  s_canvas = (uint16_t*)heap_caps_calloc(BoardHAL::LCD_H_RES * BoardHAL::LCD_V_RES, sizeof(uint16_t), MALLOC_CAP_SPIRAM);

  // Check if OS explicitly requested Recovery Menu
  Preferences prefs;
  prefs.begin("bootcfg", false);
  bool enterRecovery = prefs.getBool("enter_rec", false);
  if (enterRecovery) {
    prefs.putBool("enter_rec", false);
  }
  uint32_t savedFp = prefs.getUInt("sd_fp", 0);
  prefs.end();

  BoardHAL::initSDCard();

  if (enterRecovery) {
    runRecoveryLoop();
    return;
  }

  // Normal cold-boot splash: check MicroSD update + allow 2-second touch tap to enter Recovery!
  drawConsoleFrame("BOOT");
  bootLog("OK", "DISPLAY 800X480 ST7262 READY", COL_OK);
  bootLog("OK", BoardHAL::g_state.gt911_ok ? "GT911 CAPACITIVE TOUCH READY" : "TOUCH NOT DETECTED",
          BoardHAL::g_state.gt911_ok ? COL_OK : COL_WARN);

  const esp_partition_t* ota0 = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
  const esp_partition_t* ota1 = esp_partition_find_first(
      ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, nullptr);

  if (BoardHAL::g_state.sd_ok) {
    char sdMsg[64];
    snprintf(sdMsg, sizeof(sdMsg), "MICROSD MOUNTED (%llu MB)", (unsigned long long)BoardHAL::g_state.sd_total_mb);
    bootLog("OK", sdMsg, COL_OK);

    const char* sdBinPath = nullptr;
    if (SD.exists("/os/metroslash_os.bin"))      sdBinPath = "/os/metroslash_os.bin";
    else if (SD.exists("/os/nothing_metro.bin")) sdBinPath = "/os/nothing_metro.bin";
    else if (SD.exists("/metroslash_os.bin"))    sdBinPath = "/metroslash_os.bin";
    else if (SD.exists("/nothing_metro.bin"))    sdBinPath = "/nothing_metro.bin";

    if (sdBinPath) {
      File f = SD.open(sdBinPath, FILE_READ);
      size_t sz = 0;
      uint32_t fp = computeFileFingerprint(f, sz);
      f.close();

      if (!hasValidApp(ota0) || fp != savedFp) {
        bootLog("SD", "NUEVA IMAGEN OS DETECTADA EN MICROSD", COL_WARN);
        if (flashFromSDToOta0(sdBinPath, ota0)) {
          saveActiveOtaSlot(0);
          bootIntoPartition(ota0, "METROSLASHOS (OTA_0)");
        }
      }
    }
  } else {
    bootLog("SYS", "SIN MICROSD - USANDO FLASH INTERNA", COL_MUTED);
  }

  // Brief 2-second window: tap anywhere on screen to open full Recovery v2.5.1!
  bootLog("REC", "TOCA LA PANTALLA PARA ABRIR RECOVERY V2.5.1", COL_CYAN);
  int16_t tx = 0, ty = 0;
  for (int i = 0; i < 40; i++) {
    int pct = 20 + (i * 2);
    if (i % 5 == 0) drawProgressBar(pct, "TOCA PARA RECOVERY - ARRANCANDO OS...");
    if (BoardHAL::readTouch(tx, ty)) {
      waitTouchRelease();
      runRecoveryLoop();
      return;
    }
    delay(45);
  }

  // Low-level C Boot Guard: SHA-256 verifies slots & auto-rolls back failed OTAs/boot-loops!
  bool didRollback = false;
  uint8_t activeSlot = boot_guard_recovery_resolve_slot(ota0, ota1, &didRollback);
  if (didRollback) {
    bootLog("WARN", "ROLLBACK AUTOMATICO: RESTAURANDO SLOT SANO!", COL_WARN);
    delay(1200);
  }
  if (activeSlot == 1 && hasValidApp(ota1)) {
    bootIntoPartition(ota1, "METROSLASHOS (OTA_1)");
  } else if (hasValidApp(ota0)) {
    bootIntoPartition(ota0, "METROSLASHOS (OTA_0)");
  } else if (hasValidApp(ota1)) {
    bootIntoPartition(ota1, "METROSLASHOS (OTA_1)");
  }

  // No valid OS in OTA_0 -> fall into interactive Recovery Menu!
  runRecoveryLoop();
}

void loop() {
  delay(100);
}
