#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include <Waveshare7HAL.h>

// ============================================================================
// METROSLASHOS AUTOMATIC ZERO-URL GITHUB RELEASES DUAL-OTA (ota_0 <-> ota_1)
// Checks: https://github.com/bm0x/MetroSlashOS/releases/latest/download/latest.json
// Cleanly stops RGB DMA during Flash write so the display NEVER glitches!
// ============================================================================

namespace OtaUpdater {

static constexpr const char* CURRENT_VERSION   = "2.1.0";
static constexpr const char* GITHUB_MANIFEST   = "https://github.com/bm0x/MetroSlashOS/releases/latest/download/latest.json";
static constexpr const char* GITHUB_DIRECT_BIN = "https://github.com/bm0x/MetroSlashOS/releases/latest/download/metroslash_os.bin";

inline volatile bool g_checking = false;
inline volatile bool g_running = false;
inline volatile bool g_updateAvailable = false;
inline volatile int  g_progressPct = 0;
inline volatile bool g_dirty = false;
inline String g_latestVersion = "";
inline String g_latestUrl = GITHUB_DIRECT_BIN;
inline String g_statusText = "MetroSlashOS v2.1.0 · Toca 'BUSCAR OTA'";

inline void setStatus(const String& txt, int pct = -1) {
  g_statusText = txt;
  if (pct >= 0) g_progressPct = pct;
  g_dirty = true;
}

// Compare semver strings ("2.2.0" > "2.1.0")
inline bool isVersionNewer(const String& remote, const String& local) {
  int r1 = 0, r2 = 0, r3 = 0, l1 = 0, l2 = 0, l3 = 0;
  sscanf(remote.c_str(), "%d.%d.%d", &r1, &r2, &r3);
  sscanf(local.c_str(),  "%d.%d.%d", &l1, &l2, &l3);
  if (r1 != l1) return r1 > l1;
  if (r2 != l2) return r2 > l2;
  return r3 > l3;
}

inline void checkTask(void*) {
  if (WiFi.status() != WL_CONNECTED) {
    setStatus("Conecta Wi-Fi para comprobar GitHub Releases", 0);
    g_checking = false;
    vTaskDelete(nullptr);
    return;
  }

  setStatus("Consultando GitHub (bm0x/MetroSlashOS)...", 0);
  HTTPClient http;
  http.setTimeout(10000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setUserAgent("MetroSlashOS/2.1.0 (ESP32-S3)");

  WiFiClientSecure sec;
  sec.setInsecure();
  if (!http.begin(sec, GITHUB_MANIFEST)) {
    setStatus("Error conectando con GitHub Releases", 0);
    g_checking = false;
    vTaskDelete(nullptr);
    return;
  }

  int code = http.GET();
  if (code == 200) {
    String payload = http.getString();
    JsonDocument doc;
    if (deserializeJson(doc, payload) == DeserializationError::Ok) {
      String remVer = doc["version"] | "";
      String remUrl = doc["url"] | GITHUB_DIRECT_BIN;
      if (remVer.startsWith("v") || remVer.startsWith("V")) remVer = remVer.substring(1);
      g_latestVersion = remVer;
      g_latestUrl = remUrl;

      if (remVer.length() > 0 && isVersionNewer(remVer, CURRENT_VERSION)) {
        g_updateAvailable = true;
        setStatus("¡Nueva v" + remVer + " disponible en GitHub! Toca INSTALAR", 0);
      } else if (remVer.length() > 0) {
        g_updateAvailable = false;
        setStatus("Al día: instalada v" + String(CURRENT_VERSION) + " (GitHub: v" + remVer + ")", 100);
      } else {
        setStatus("Manifest leído sin versión válida", 0);
      }
    } else {
      setStatus("Error leyendo JSON de GitHub Release", 0);
    }
  } else if (code == 404) {
    setStatus("Aún no hay Release publicado en bm0x/MetroSlashOS", 0);
  } else {
    setStatus("Error HTTP " + String(code) + " al consultar GitHub", 0);
  }

  http.end();
  g_checking = false;
  vTaskDelete(nullptr);
}

inline void checkForUpdate() {
  if (g_checking || g_running) return;
  g_checking = true;
  xTaskCreatePinnedToCore(checkTask, "ota_chk", 10240, nullptr, 1, nullptr, 0);
}

inline void otaTask(void* param) {
  String* urlPtr = (String*)param;
  String url = *urlPtr;
  delete urlPtr;

  if (WiFi.status() != WL_CONNECTED) {
    setStatus("Error: conecta Wi-Fi primero", 0);
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  const esp_partition_t* target = esp_ota_get_next_update_partition(nullptr);
  if (!target) {
    setStatus("Error: sin partición OTA destino", 0);
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  setStatus("Conectando a GitHub OTA (" + String(target->label) + ")...", 5);
  HTTPClient http;
  http.setTimeout(15000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setUserAgent("MetroSlashOS/2.1.0 (ESP32-S3)");

  WiFiClientSecure sec;
  bool began = false;
  if (url.startsWith("https://")) {
    sec.setInsecure();
    began = http.begin(sec, url);
  } else {
    if (!url.startsWith("http://")) url = "http://" + url;
    began = http.begin(url);
  }

  if (!began) {
    setStatus("Error: URL OTA inválida", 0);
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  int code = http.GET();
  if (code != 200) {
    setStatus("Error HTTP " + String(code) + " descargando binario", 0);
    http.end();
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  int totalLen = http.getSize();
  if (totalLen > 0 && (size_t)totalLen > target->size) {
    setStatus("Error: binario excede 6 MB", 0);
    http.end();
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  // Inform user and cleanly stop RGB DMA BEFORE Flash erase/write so screen NEVER glitches!
  setStatus("Instalando OTA en " + String(target->label) + " (pantalla se apaga ~20s)...", 10);
  vTaskDelay(pdMS_TO_TICKS(1400));
  BoardHAL::cleanShutdownDisplay();

  WiFiClient* stream = http.getStreamPtr();
  static uint8_t buf[2048];
  size_t written = 0;
  esp_ota_handle_t handle = 0;
  bool otaStarted = false;
  uint32_t lastDataMs = millis();

  while (http.connected() && (totalLen <= 0 || (int)written < totalLen)) {
    size_t avail = stream->available();
    if (avail == 0) {
      if (millis() - lastDataMs > 12000) break;
      vTaskDelay(pdMS_TO_TICKS(5));
      continue;
    }
    lastDataMs = millis();
    int r = stream->readBytes(buf, min(avail, sizeof(buf)));
    if (r <= 0) break;

    if (!otaStarted) {
      if (buf[0] != 0xE9) {
        http.end();
        esp_restart(); // Safely reboot back into intact current slot
      }
      if (esp_ota_begin(target, (totalLen > 0) ? (size_t)totalLen : OTA_SIZE_UNKNOWN, &handle) != ESP_OK) {
        http.end();
        esp_restart();
      }
      otaStarted = true;
    }

    if (esp_ota_write(handle, buf, r) != ESP_OK) {
      esp_ota_abort(handle);
      http.end();
      esp_restart();
    }

    written += r;
    taskYIELD();
  }
  http.end();

  if (otaStarted && (totalLen <= 0 || (int)written == totalLen) && esp_ota_end(handle) == ESP_OK) {
    esp_ota_set_boot_partition(target);
    Serial.printf("[OTA] MetroSlashOS written to %s (%u bytes). Rebooting!\n", target->label, (unsigned)written);
    Serial.flush();
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
  }

  if (otaStarted) esp_ota_abort(handle);
  Serial.println("[OTA] Failed or incomplete; rebooting safely to existing slot.");
  esp_restart();
}

inline void installLatest() {
  if (g_running || g_checking) return;
  g_running = true;
  String targetUrl = g_latestUrl.length() > 8 ? g_latestUrl : String(GITHUB_DIRECT_BIN);
  String* arg = new String(targetUrl);
  xTaskCreatePinnedToCore(otaTask, "ota_wifi", 12288, arg, 1, nullptr, 0);
}

} // namespace OtaUpdater
