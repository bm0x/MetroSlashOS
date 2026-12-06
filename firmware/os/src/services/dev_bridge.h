#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <SD.h>
#include <WebServer.h>
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include <Waveshare7HAL.h>
#include "net_services.h"
#include "ota_updater.h"
#include "web_engine.h"
#include "notif_center.h"
#include "../ui/ui_shell.h"
#include "../ui/ui_kit.h"

extern volatile uint32_t g_osCurrentFps;

// ============================================================================
// METROSLASHOS DEVBRIDGE — LIVE TELEMETRY, REMOTE CONTROL & BMP SCREENSHOTS
// ============================================================================
// Works over BOTH USB Serial (115200 baud) and Wi-Fi HTTP (/api/telemetry,
// /api/screenshot.bmp, /api/dev?cmd=...) so the PC can inspect live memory,
// TLS errors, navigate screens, and capture pixel-perfect 800x480 screenshots!
// ============================================================================

namespace DevBridge {

inline String g_serialLine = "";

// Builds a standard 66-byte Windows BMP header (16-bit RGB565 BI_BITFIELDS, top-down)
inline void fillRgb565BmpHeader(uint8_t hdr[66], int32_t w, int32_t h) {
  memset(hdr, 0, 66);
  uint32_t imgBytes = (uint32_t)w * (uint32_t)h * 2;
  uint32_t fileBytes = 66 + imgBytes;
  int32_t negH = -h; // Top-down scanlines match front_fb directly!

  // BITMAPFILEHEADER (14 bytes)
  hdr[0] = 'B'; hdr[1] = 'M';
  memcpy(hdr + 2,  &fileBytes, 4);
  uint32_t off = 66;
  memcpy(hdr + 10, &off, 4);

  // BITMAPINFOHEADER (40 bytes) + 12-byte RGB565 bitmasks immediately after
  uint32_t dibSize = 40;
  memcpy(hdr + 14, &dibSize, 4);
  memcpy(hdr + 18, &w, 4);
  memcpy(hdr + 22, &negH, 4);
  uint16_t planes = 1;
  uint16_t bpp = 16;
  uint32_t comp = 3; // BI_BITFIELDS
  memcpy(hdr + 26, &planes, 2);
  memcpy(hdr + 28, &bpp, 2);
  memcpy(hdr + 30, &comp, 4);
  memcpy(hdr + 34, &imgBytes, 4);

  // RGB565 bitfields masks (R=0xF800, G=0x07E0, B=0x001F)
  uint32_t rMask = 0x0000F800;
  uint32_t gMask = 0x000007E0;
  uint32_t bMask = 0x0000001F;
  memcpy(hdr + 54, &rMask, 4);
  memcpy(hdr + 58, &gMask, 4);
  memcpy(hdr + 62, &bMask, 4);
}

inline String buildTelemetryJson() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  char buf[512];
  String otaEsc = OtaUpdater::getStatusText();
  otaEsc.replace("\"", "'");
  snprintf(buf, sizeof(buf),
    "{\"os\":\"MetroSlashOS\",\"ver\":\"%s\",\"slot\":\"%s\",\"fps\":%lu,\"vsync\":%lu,"
    "\"sram_free_kb\":%u,\"sram_max_kb\":%u,\"psram_free_kb\":%u,"
    "\"wifi\":%s,\"ip\":\"%s\",\"rssi\":%d,\"ntp\":%s,\"epoch\":%ld,"
    "\"ble\":%s,\"sd\":%s,\"sd_mb\":%llu,\"screen_off\":%s,"
    "\"unread\":%d,\"tls_err\":%d,\"tls_stack\":%d,\"ota\":\"%s\"}",
    OtaUpdater::CURRENT_VERSION,
    running ? running->label : "ota_0",
    (unsigned long)g_osCurrentFps,
    (unsigned long)BoardHAL::g_state.antitear.vsync_count,
    (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
    (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
    (unsigned)(ESP.getFreePsram() / 1024),
    (WiFi.status() == WL_CONNECTED) ? "true" : "false",
    (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString().c_str() : "0.0.0.0",
    (WiFi.status() == WL_CONNECTED) ? (int)WiFi.RSSI() : 0,
    NetServices::g_ntpSynced ? "true" : "false",
    (long)time(nullptr),
    g_cfg.bleEnabled ? "true" : "false",
    BoardHAL::g_state.sd_ok ? "true" : "false",
    (unsigned long long)BoardHAL::g_state.sd_total_mb,
    UIShell::isScreenOff() ? "true" : "false",
    NotifCenter::unreadCount(),
    OtaUpdater::g_lastTlsEspErr,
    OtaUpdater::g_lastTlsStackErr,
    otaEsc.c_str());
  return String(buf);
}

inline bool saveScreenshotToSD(String& outPath) {
  if (!BoardHAL::g_state.sd_ok || !BoardHAL::g_state.antitear.front_fb) return false;
  if (BoardHAL::g_state.sd_mutex && xSemaphoreTakeRecursive(BoardHAL::g_state.sd_mutex, pdMS_TO_TICKS(200)) != pdTRUE) {
    return false;
  }
  if (!SD.exists("/screenshots")) SD.mkdir("/screenshots");
  char p[48];
  snprintf(p, sizeof(p), "/screenshots/shot_%lu.bmp", (unsigned long)(millis() / 1000));
  outPath = p;

  File f = SD.open(p, FILE_WRITE);
  bool ok = false;
  if (f) {
    uint8_t hdr[66];
    fillRgb565BmpHeader(hdr, BoardHAL::LCD_H_RES, BoardHAL::LCD_V_RES);
    f.write(hdr, 66);
    const uint8_t* px = (const uint8_t*)BoardHAL::g_state.antitear.front_fb;
    size_t total = (size_t)BoardHAL::LCD_H_RES * BoardHAL::LCD_V_RES * 2;
    size_t written = 0;
    while (written < total) {
      size_t chunk = min((size_t)8192, total - written);
      f.write(px + written, chunk);
      written += chunk;
      taskYIELD();
    }
    f.close();
    ok = true;
  }
  if (BoardHAL::g_state.sd_mutex) xSemaphoreGiveRecursive(BoardHAL::g_state.sd_mutex);
  return ok;
}

inline void streamBmpToHttp(WebServer& srv) {
  const uint8_t* px = (const uint8_t*)BoardHAL::g_state.antitear.front_fb;
  if (!px) {
    srv.send(503, "text/plain", "Framebuffer unavailable");
    return;
  }
  uint8_t hdr[66];
  fillRgb565BmpHeader(hdr, BoardHAL::LCD_H_RES, BoardHAL::LCD_V_RES);
  size_t imgBytes = (size_t)BoardHAL::LCD_H_RES * BoardHAL::LCD_V_RES * 2;
  srv.setContentLength(66 + imgBytes);
  srv.send(200, "image/bmp", "");
  WiFiClient c = srv.client();
  c.write(hdr, 66);
  size_t sent = 0;
  while (sent < imgBytes && c.connected()) {
    size_t chunk = min((size_t)4096, imgBytes - sent);
    size_t w = c.write(px + sent, chunk);
    if (w == 0) break;
    sent += w;
    taskYIELD();
  }
}

inline void streamBmpToSerial() {
  const uint8_t* px = (const uint8_t*)BoardHAL::g_state.antitear.front_fb;
  if (!px) { Serial.println("DEV:ERR NO_FB"); return; }
  uint8_t hdr[66];
  fillRgb565BmpHeader(hdr, BoardHAL::LCD_H_RES, BoardHAL::LCD_V_RES);
  size_t total = 66 + (size_t)BoardHAL::LCD_H_RES * BoardHAL::LCD_V_RES * 2;
  Serial.printf("<<BMP_BEGIN:%u>>\n", (unsigned)total);
  Serial.flush();
  Serial.write(hdr, 66);
  size_t imgBytes = (size_t)BoardHAL::LCD_H_RES * BoardHAL::LCD_V_RES * 2;
  size_t sent = 0;
  while (sent < imgBytes) {
    size_t chunk = min((size_t)2048, imgBytes - sent);
    Serial.write(px + sent, chunk);
    sent += chunk;
    taskYIELD();
  }
  Serial.flush();
  Serial.println("\n<<BMP_END>>");
}

inline String executeCommand(const String& cmdRaw) {
  String cmd = cmdRaw;
  cmd.trim();
  if (cmd == "STAT") {
    return buildTelemetryJson();
  } else if (cmd == "SCREEN") {
    streamBmpToSerial();
    return "OK";
  } else if (cmd == "SCREEN_SD") {
    String path;
    if (saveScreenshotToSD(path)) {
      UIKit::showToast(("CAPTURA GUARDADA: " + path).c_str());
      return "OK:" + path;
    }
    return "ERR:NO_SD";
  } else if (cmd.startsWith("NAV ")) {
    UIShell::unlockScreen();
    String dst = cmd.substring(4); dst.trim(); dst.toLowerCase();
    if (dst == "home")        UIShell::navigateTo(UIShell::Page::START_TILES);
    else if (dst == "apps")   UIShell::navigateTo(UIShell::Page::APP_LIST);
    else if (dst == "wifi")   UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::WIFI);
    else if (dst == "ble")    UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::BLUETOOTH);
    else if (dst == "themes") UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::THEMES);
    else if (dst == "appscfg")UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::APP_CONFIG);
    else if (dst == "sys")    UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::SYSTEM_SD);
    else if (dst == "ytm")    UIShell::navigateTo(UIShell::Page::YOUTUBE_MUSIC);
    else if (dst == "web")    UIShell::navigateTo(UIShell::Page::WEB_BROWSER);
    else if (dst == "cal")    UIShell::navigateTo(UIShell::Page::CALENDAR_EVENTS);
    else if (dst == "notes")  UIShell::navigateTo(UIShell::Page::NOTES);
    else return "ERR:UNKNOWN_PAGE";
    return "OK:NAV:" + dst;
  } else if (cmd.startsWith("WEB ")) {
    UIShell::unlockScreen();
    String url = cmd.substring(4); url.trim();
    UIShell::navigateTo(UIShell::Page::WEB_BROWSER);
    WebEngine::openUrl(url);
    return "OK:WEB:" + url;
  } else if (cmd == "BACK") {
    UIShell::unlockScreen();
    UIShell::navigateBack();
    return "OK:BACK";
  } else if (cmd == "LOCK") {
    UIShell::lockScreen(true);
    return "OK:LOCK";
  } else if (cmd == "WAKE") {
    UIShell::wakeToLockScreen();
    return "OK:WAKE";
  } else if (cmd == "UNLOCK") {
    UIShell::unlockScreen();
    return "OK:UNLOCK";
  } else if (cmd == "OTA_CHECK") {
    OtaUpdater::checkForUpdate();
    return "OK:OTA_CHECK_STARTED";
  } else if (cmd == "REBOOT") {
    UIKit::systemReboot();
    return "OK:REBOOT";
  } else if (cmd == "RECOVERY") {
    UIKit::rebootToRecovery();
    return "OK:RECOVERY";
  }
  return "ERR:UNKNOWN_CMD";
}

inline void pollSerial() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      g_serialLine.trim();
      if (g_serialLine.startsWith("DEV:")) {
        String resp = executeCommand(g_serialLine.substring(4));
        if (resp != "OK") {
          Serial.print("DEV:RESP ");
          Serial.println(resp);
        }
      }
      g_serialLine = "";
    } else if (g_serialLine.length() < 96) {
      g_serialLine += c;
    }
  }
}

} // namespace DevBridge
